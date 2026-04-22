#include "oven_control.h"

#include <stdio.h>
#include <string.h>

#include "buzzer.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "oven";

static void *s_cb_ctx = NULL;
static oven_stage_cb_t s_stage_cb = NULL;
static oven_temp_cb_t s_time_cb = NULL;
static oven_chart_cb_t s_chart_cb = NULL;
static oven_finished_cb_t s_finished_cb = NULL;
static oven_emergency_cb_t s_emergency_cb = NULL;

static int64_t now_us(void) { return esp_timer_get_time(); }
static int64_t now_s(void)  { return now_us() / 1000000; }

static void oven_reset(oven_control_t *o) {
    o->reflow_start_us = 0;
    heater_off(o->heater);
    thermocouple_notify_heater(o->sensor, false);
}

static void enable_heater(oven_control_t *o, bool on) {
    if (on) {
        heater_on(o->heater);
    } else {
        heater_off(o->heater);
    }
    thermocouple_notify_heater(o->sensor, on);
}

static double read_temp_safe(oven_control_t *o) {
    double t = thermocouple_read(o->sensor);
    if (o->sensor->last_status != TC_OK) {
        ESP_LOGW(TAG, "Emergency off: %s", thermocouple_status_str(o->sensor->last_status));
        heater_off(o->heater);
        o->has_started = false;
        if (s_emergency_cb) {
            char buf[64];
            snprintf(buf, sizeof(buf), "Emergency stop:\nthermocouple %s",
                     thermocouple_status_str(o->sensor->last_status));
            s_emergency_cb(s_cb_ctx, buf);
        }
        return 0.0;
    }
    return t;
}

const char *oven_state_recolor_text(oven_state_t s) {
    switch (s) {
        case OVEN_READY:   return "#003399 Ready#";
        case OVEN_START:   return "#009900 Starting#";
        case OVEN_PREHEAT: return "#FF6600 Preheat#";
        case OVEN_SOAK:    return "#FF0066 Soak#";
        case OVEN_REFLOW:  return "#FF0000 Reflow#";
        case OVEN_COOL:
        case OVEN_WAIT:    return "#0000FF Cool Down, Open Door#";
        default:           return "";
    }
}

static const char *state_beep(oven_state_t s) {
    switch (s) {
        case OVEN_START:  return "Start";
        case OVEN_COOL:   return "SMBwater";
        case OVEN_WAIT:   return "TAG";
        case OVEN_READY:  return NULL;
        default:          return "Next";
    }
}

static void state_change_alert(oven_control_t *o) {
    if (o->state == OVEN_REFLOW && o->last_state != OVEN_REFLOW) {
        o->reflow_start_us = now_us();
    }
    if (o->state == OVEN_START && (o->last_state == OVEN_READY || o->last_state == OVEN_WAIT)) {
        o->timer_start_us = now_us();
    }
    if (o->state != o->last_state) {
        const char *song = state_beep(o->state);
        if (song) buzzer_activate(song);
        if (s_stage_cb) s_stage_cb(s_cb_ctx, oven_state_recolor_text(o->state));
        o->last_state = o->state;
    }
}

static void set_state(oven_control_t *o, oven_state_t s) {
    o->state = s;
    state_change_alert(o);
}

static void reflow_temp_control(oven_control_t *o) {
    const reflow_profile_t *p = profiles_current(o->profiles);
    if (!p) return;

    double temp = read_temp_safe(o);
    if (!o->has_started) return;

    if (o->state == OVEN_READY) enable_heater(o, false);

    if (o->state == OVEN_WAIT) {
        enable_heater(o, false);
        if (temp < 50) set_state(o, OVEN_START);
    }
    if (o->state == OVEN_START) enable_heater(o, true);
    if (o->state == OVEN_START && temp >= p->preheat[1])
        set_state(o, OVEN_PREHEAT);
    if (o->state == OVEN_PREHEAT && temp >= p->soak[1])
        set_state(o, OVEN_SOAK);
    if (o->state == OVEN_SOAK && temp >= p->reflow[1])
        set_state(o, OVEN_REFLOW);
    if (o->state == OVEN_REFLOW
        && o->reflow_start_us > 0
        && (now_us() - o->reflow_start_us) / 1000000
            >= (p->cool[0] - p->reflow[0] - 15)) {
        /* Time-based only. The MicroPython original also gated on
         * `temp >= cool[1]`, but that gate would leave the state machine
         * pinned in REFLOW whenever the TC momentarily read below the melt
         * point (PID chatter on the mock, a brief draft on real hardware).
         *
         * The 15-second early-cool margin is retained from the upstream
         * oven_control.py; the MicroPython author tuned it in experimentally
         * (0 -> 20 -> 15 across two commits) to compensate for the heating
         * element's thermal inertia: dropping the SSR 15 s before the
         * profile's cool breakpoint lets the element stop radiating in time
         * for the actual bead temperature to track the intended peak. */
        set_state(o, OVEN_COOL);
    }
    if (o->state == OVEN_COOL) {
        enable_heater(o, false);
    }
    int expected_point_count = p->time_range[1];
    if (o->state == OVEN_COOL && o->temp_point_count >= expected_point_count) {
        buzzer_activate("Stop");
        o->has_started = false;
        if (s_finished_cb) s_finished_cb(s_cb_ctx);
    }

    if (o->state == OVEN_START || o->state == OVEN_PREHEAT ||
        o->state == OVEN_SOAK  || o->state == OVEN_REFLOW) {
        if (o->stage_start_us) {
            o->stage_timediff_s = (int)((now_us() - o->stage_start_us) / 1000000);
        }
        double current_temp = read_temp_safe(o);
        int target_sec = o->stage_timediff_s + (int)o->config->advanced.previsioning;
        double set_temp = profiles_temp_at(p, target_sec);

        if (current_temp < o->config->advanced.preheat_until) {
            enable_heater(o, true);
        } else {
            pid_ki_enable(o->pid, o->state == OVEN_REFLOW);
            double pid_out = pid_update(o->pid, current_temp, set_temp);
            double target_temp = set_temp + pid_out;
            if (current_temp > set_temp - o->config->advanced.overshoot_comp) {
                enable_heater(o, false);
            } else if (current_temp < target_temp) {
                enable_heater(o, true);
            } else {
                enable_heater(o, false);
            }
        }
    }
}

static void chart_update(oven_control_t *o) {
    const reflow_profile_t *p = profiles_current(o->profiles);
    if (!p) return;
    double t = read_temp_safe(o);
    if (t >= p->temp_range[0]) {
        if (o->temp_point_count < (int)(sizeof(o->temp_points)/sizeof(o->temp_points[0]))) {
            o->temp_points[o->temp_point_count++] = (int)t;
            if (s_chart_cb) s_chart_cb(s_cb_ctx, o->temp_points, o->temp_point_count);
            if (o->temp_point_count == 1) {
                o->stage_start_us = now_us();
            }
        }
    }
}

static void elapsed_timer_update(oven_control_t *o) {
    o->timer_timediff_s = (int)((now_us() - o->timer_start_us) / 1000000);
    if (s_time_cb) s_time_cb(s_cb_ctx, o->timer_timediff_s);
}

static void control_task(void *arg) {
    oven_control_t *o = (oven_control_t *)arg;
    double hz = o->config->sampling_hz > 0 ? o->config->sampling_hz : 5.0;
    int interval_ms = (int)(1000.0 / hz);
    int64_t last_sec_tick = 0;
    while (o->has_started) {
        reflow_temp_control(o);
        int64_t ms = now_us() / 1000;
        if (last_sec_tick == 0) last_sec_tick = ms;
        if (ms - last_sec_tick >= 1000) {
            if (o->state == OVEN_START || o->state == OVEN_PREHEAT ||
                o->state == OVEN_SOAK  || o->state == OVEN_REFLOW ||
                o->state == OVEN_COOL) {
                chart_update(o);
                elapsed_timer_update(o);
            }
            last_sec_tick = ms;
        }
        vTaskDelay(pdMS_TO_TICKS(interval_ms));
    }
    if (s_finished_cb) s_finished_cb(s_cb_ctx);
    vTaskDelete(NULL);
}

void oven_control_init(oven_control_t *o,
                       heater_t *heater,
                       thermocouple_t *sensor,
                       pid_ctrl_t *pid,
                       profile_loader_t *profiles,
                       app_config_t *config) {
    memset(o, 0, sizeof(*o));
    o->heater = heater;
    o->sensor = sensor;
    o->pid = pid;
    o->profiles = profiles;
    o->config = config;
    o->state = OVEN_READY;
    o->last_state = OVEN_READY;
    oven_reset(o);
}

void oven_control_start(oven_control_t *o) {
    o->temp_point_count = 0;
    o->has_started = true;
    o->stage_start_us = 0;
    o->reflow_start_us = 0;
    o->stage_timediff_s = 0;
    o->timer_timediff_s = 0;
    double t = thermocouple_read(o->sensor);
    if (o->sensor->last_status != TC_OK) {
        if (s_emergency_cb) {
            char buf[64];
            snprintf(buf, sizeof(buf), "Cannot start:\nthermocouple %s",
                     thermocouple_status_str(o->sensor->last_status));
            s_emergency_cb(s_cb_ctx, buf);
        }
        o->has_started = false;
        return;
    }
    if (t >= 50) set_state(o, OVEN_WAIT);
    else set_state(o, OVEN_START);
    oven_control_spawn_task(o);
}

void oven_control_stop(oven_control_t *o) {
    o->has_started = false;
    oven_reset(o);
    o->timer_timediff_s = 0;
    if (s_time_cb) s_time_cb(s_cb_ctx, 0);
    if (s_stage_cb) s_stage_cb(s_cb_ctx, "");
    set_state(o, OVEN_READY);
}

oven_state_t oven_control_state(const oven_control_t *o) { return o->state; }

double oven_current_temp(oven_control_t *o) {
    return thermocouple_get(o->sensor);
}

int oven_current_temp_int(oven_control_t *o) {
    return (int)oven_current_temp(o);
}

void oven_control_spawn_task(oven_control_t *o) {
    xTaskCreate(control_task, "oven_ctrl", 6 * 1024, o, 6, NULL);
}

void oven_control_set_callbacks(oven_control_t *o,
                                void *ctx,
                                oven_stage_cb_t stage_cb,
                                oven_temp_cb_t time_cb,
                                oven_chart_cb_t chart_cb,
                                oven_finished_cb_t finished_cb,
                                oven_emergency_cb_t emergency_cb) {
    (void)o;
    s_cb_ctx = ctx;
    s_stage_cb = stage_cb;
    s_time_cb = time_cb;
    s_chart_cb = chart_cb;
    s_finished_cb = finished_cb;
    s_emergency_cb = emergency_cb;
}
