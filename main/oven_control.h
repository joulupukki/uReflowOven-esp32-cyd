#pragma once

#include <stdbool.h>

#include "config.h"
#include "heater.h"
#include "pid.h"
#include "profiles.h"
#include "thermocouple.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    OVEN_READY = 0,
    OVEN_WAIT,
    OVEN_START,
    OVEN_PREHEAT,
    OVEN_SOAK,
    OVEN_REFLOW,
    OVEN_COOL,
} oven_state_t;

typedef struct {
    heater_t *heater;
    thermocouple_t *sensor;
    pid_ctrl_t *pid;
    profile_loader_t *profiles;
    app_config_t *config;

    oven_state_t state;
    oven_state_t last_state;

    int64_t timer_start_us;
    int64_t stage_start_us;
    int64_t reflow_start_us;
    int stage_timediff_s;
    int timer_timediff_s;

    int temp_points[400];
    int temp_point_count;

    bool has_started;
} oven_control_t;

void oven_control_init(oven_control_t *o,
                       heater_t *heater,
                       thermocouple_t *sensor,
                       pid_ctrl_t *pid,
                       profile_loader_t *profiles,
                       app_config_t *config);

void oven_control_start(oven_control_t *o);
void oven_control_stop(oven_control_t *o);

oven_state_t oven_control_state(const oven_control_t *o);
const char *oven_state_recolor_text(oven_state_t s);
int oven_current_temp_int(oven_control_t *o);

/** Returns the currently measured temperature (C). */
double oven_current_temp(oven_control_t *o);

/** Launch the background control task. Must be called once after init. */
void oven_control_spawn_task(oven_control_t *o);

/* GUI callbacks invoked from the control task -- wrap in UI thread safe calls. */
typedef void (*oven_stage_cb_t)(void *ctx, const char *recolor_text);
typedef void (*oven_temp_cb_t)(void *ctx, int elapsed_sec);
typedef void (*oven_chart_cb_t)(void *ctx, const int *points, int count);
typedef void (*oven_finished_cb_t)(void *ctx);
typedef void (*oven_emergency_cb_t)(void *ctx, const char *msg);

void oven_control_set_callbacks(oven_control_t *o,
                                void *ctx,
                                oven_stage_cb_t stage_cb,
                                oven_temp_cb_t time_cb,
                                oven_chart_cb_t chart_cb,
                                oven_finished_cb_t finished_cb,
                                oven_emergency_cb_t emergency_cb);

#ifdef __cplusplus
}
#endif
