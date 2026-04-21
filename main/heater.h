#pragma once

#include <stdbool.h>

#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int pin;
    bool active_low;
    bool on;
} heater_t;

void heater_init(heater_t *h, const app_config_t *cfg);
void heater_on(heater_t *h);
void heater_off(heater_t *h);
bool heater_is_on(const heater_t *h);

#ifdef __cplusplus
}
#endif
