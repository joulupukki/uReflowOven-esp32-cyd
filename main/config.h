#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int heater;
    bool heater_active_low;
} heater_pins_t;

typedef struct {
    int miso;
    int mosi;
    int sck;
    int cs;
    int dc;
    int rst;
    int acc;
    int led;
    bool acc_active_low;
    bool led_active_low;
    bool is_portrait;
} tft_pins_t;

typedef struct {
    int miso;
    int mosi;
    int sck;
    int cs;
    int interrupt;
} touch_pins_t;

typedef struct {
    int hwspi;
    int cs;
    int miso;
    int sck;
    int mosi;
} sensor_pins_t;

typedef struct {
    double kp;
    double ki;
    double kd;
} pid_params_t;

typedef struct {
    double preheat_until;
    double previsioning;
    double overshoot_comp;
} advanced_tuning_t;

typedef enum {
    SENSOR_MAX31855 = 0,
    SENSOR_MAX6675,
    SENSOR_MOCK,
} sensor_type_t;

typedef struct {
    char title[64];
    char default_alloy[64];
    char touch_cali_file[64];

    heater_pins_t heater_pins;
    tft_pins_t tft_pins;
    touch_pins_t touch_pins;
    sensor_pins_t sensor_pins;

    int buzzer_pin;
    sensor_type_t sensor_type;
    double sensor_offset;

    double sampling_hz;
    double display_refresh_hz;

    pid_params_t pid;
    advanced_tuning_t advanced;
} app_config_t;

/** Load config from /spiffs/config.json. Returns 0 on success. */
int config_load(app_config_t *out);

/** Write the current config back to /spiffs/config.json. Returns 0 on success. */
int config_save(const app_config_t *cfg);

#ifdef __cplusplus
}
#endif
