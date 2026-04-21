#include "heater.h"

#include "driver/gpio.h"

void heater_init(heater_t *h, const app_config_t *cfg) {
    h->pin = cfg->heater_pins.heater;
    h->active_low = cfg->heater_pins.heater_active_low;
    h->on = false;
    gpio_reset_pin(h->pin);
    gpio_set_direction(h->pin, GPIO_MODE_OUTPUT);
    gpio_set_level(h->pin, h->active_low ? 1 : 0);
}

void heater_on(heater_t *h) {
    h->on = true;
    gpio_set_level(h->pin, h->active_low ? 0 : 1);
}

void heater_off(heater_t *h) {
    h->on = false;
    gpio_set_level(h->pin, h->active_low ? 1 : 0);
}

bool heater_is_on(const heater_t *h) { return h->on; }
