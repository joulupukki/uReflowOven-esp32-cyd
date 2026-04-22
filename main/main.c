#include <stdio.h>
#include <string.h>

#include "boot_button.h"
#include "buzzer.h"
#include "config.h"
#include "display.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_spiffs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "gui.h"
#include "heater.h"
#include "nvs_flash.h"
#include "oven_control.h"
#include "pid.h"
#include "profiles.h"
#include "thermocouple.h"
#include "touch.h"

static const char *TAG = "app";

static app_config_t s_cfg;
static profile_loader_t s_profiles;
static pid_ctrl_t s_pid;
static thermocouple_t s_tc;
static heater_t s_heater;
static oven_control_t s_oven;

static void mount_spiffs(void) {
    esp_vfs_spiffs_conf_t cfg = {
        .base_path = "/spiffs",
        .partition_label = "storage",
        .max_files = 8,
        .format_if_mount_failed = false,
    };
    esp_err_t r = esp_vfs_spiffs_register(&cfg);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "SPIFFS mount failed: %d", r);
        return;
    }
    size_t total = 0, used = 0;
    esp_spiffs_info(cfg.partition_label, &total, &used);
    ESP_LOGI(TAG, "SPIFFS mounted: %u used / %u total", (unsigned)used, (unsigned)total);
}

/* CYD back-panel RGB LED (active-low): GPIO 4 = Red, 16 = Green, 17 = Blue.
 * Held high = element off. */
#define CYD_LED_R GPIO_NUM_4
#define CYD_LED_G GPIO_NUM_16
#define CYD_LED_B GPIO_NUM_17

static void cyd_rgb_led_init(void) {
    const gpio_num_t pins[] = { CYD_LED_R, CYD_LED_G, CYD_LED_B };
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        gpio_reset_pin(pins[i]);
        gpio_set_direction(pins[i], GPIO_MODE_OUTPUT);
        gpio_set_level(pins[i], 1);  /* off */
    }
}

static void cyd_rgb_set(bool r, bool g, bool b) {
    gpio_set_level(CYD_LED_R, r ? 0 : 1);
    gpio_set_level(CYD_LED_G, g ? 0 : 1);
    gpio_set_level(CYD_LED_B, b ? 0 : 1);
}

/* Background task continually reads the sensor and pushes to the GUI. */
static void sensor_display_task(void *arg) {
    (void)arg;
    double hz = s_cfg.display_refresh_hz > 0 ? s_cfg.display_refresh_hz : 2.5;
    int period_ms = (int)(1000.0 / hz);
    while (1) {
        double t = thermocouple_get(&s_tc);
        if (s_tc.last_status == TC_OK) {
            gui_update_temp(t);
        } else {
            gui_update_temp_status(thermocouple_status_str(s_tc.last_status));
        }
        vTaskDelay(pdMS_TO_TICKS(period_ms));
    }
}

/* --- Oven control callbacks into GUI --- */
static void on_stage(void *ctx, const char *recolor) { (void)ctx; gui_update_stage(recolor); }
static void on_timer(void *ctx, int s) { (void)ctx; gui_update_timer(s); }
static void on_chart(void *ctx, const int *pts, int n) { (void)ctx; gui_update_chart(pts, n); }
static void on_finished(void *ctx) { (void)ctx; gui_set_reflow_on(false); }
static void on_emergency(void *ctx, const char *msg) { (void)ctx; gui_show_error(msg); }

/* LED sync: track heater state and reflect on both the on-screen LED and
 * the CYD back-panel RGB LED (red when heating). */
static void led_task(void *arg) {
    (void)arg;
    bool last = false;
    while (1) {
        bool on = heater_is_on(&s_heater);
        if (on != last) {
            gui_update_led(on);
            cyd_rgb_set(on, false, false);
            last = on;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

/* GUI Start/Stop callbacks */
static void gui_start_cb(void *ctx) { (void)ctx; oven_control_start(&s_oven); }
static void gui_stop_cb(void *ctx)  { (void)ctx; oven_control_stop(&s_oven); }

/* BOOT-button callbacks -> encoder indev */
static void on_btn_single(void) { gui_nav_encoder_rotate(+1); }
static void on_btn_double(void) { gui_nav_encoder_rotate(-1); }
static void on_btn_long(void)   { gui_nav_encoder_click(); }

void app_main(void) {
    ESP_LOGI(TAG, "uReflow Oven starting up");

    cyd_rgb_led_init();

    esp_err_t nvs_ret = nvs_flash_init();
    if (nvs_ret == ESP_ERR_NVS_NO_FREE_PAGES || nvs_ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    mount_spiffs();

    if (config_load(&s_cfg) != 0) {
        ESP_LOGE(TAG, "config load failed");
        return;
    }

    if (profiles_load(&s_profiles, s_cfg.default_alloy) != 0) {
        ESP_LOGE(TAG, "profiles load failed");
        return;
    }

    /* Hardware up */
    heater_init(&s_heater, &s_cfg);
    thermocouple_init(&s_tc, &s_cfg);
    pid_init(&s_pid, s_cfg.pid.kp, s_cfg.pid.ki, s_cfg.pid.kd);
    buzzer_init(s_cfg.buzzer_pin);

    /* Display + LVGL */
    if (display_init(&s_cfg) != 0) {
        ESP_LOGE(TAG, "display init failed");
        return;
    }

    /* Oven control + GUI */
    oven_control_init(&s_oven, &s_heater, &s_tc, &s_pid, &s_profiles, &s_cfg);
    gui_init(&s_cfg, &s_profiles, &s_pid, &s_tc, &s_oven);
    gui_set_process_callbacks(NULL, gui_start_cb, gui_stop_cb);
    oven_control_set_callbacks(&s_oven, NULL,
                               on_stage, on_timer, on_chart,
                               on_finished, on_emergency);

    /* BOOT button -> encoder navigation. On CYDs where the touch panel is
     * electrically open the encoder is the only input; on CYDs with a
     * working XPT2046 panel the two indevs coexist. */
    boot_button_start(0, on_btn_single, on_btn_double, on_btn_long);

    /* XPT2046 resistive touch. Mirror the display's landscape orientation
     * flags so tap coordinates land on the pixel the user actually poked. */
    bool is_landscape = !s_cfg.tft_pins.is_portrait;
    int scr_w = is_landscape ? 320 : 240;
    int scr_h = is_landscape ? 240 : 320;
    touch_init(&s_cfg, scr_w, scr_h,
               is_landscape,   /* swap_xy to match display landscape rotate */
               true,           /* mirror_x to match display mirror */
               true);          /* mirror_y to match display mirror */

    /* Background tasks */
    xTaskCreate(sensor_display_task, "sensor", 4096, NULL, 5, NULL);
    xTaskCreate(led_task, "led", 2048, NULL, 3, NULL);

    /* Start LVGL timer handler loop */
    display_start_loop();

    ESP_LOGI(TAG, "ready.");
}
