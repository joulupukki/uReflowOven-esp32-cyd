#pragma once

#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bring up SPI, ILI9341 panel, LVGL display, and the backlight. */
int display_init(const app_config_t *cfg);

/** Start the LVGL task loop. Call once after all UI creation is complete. */
void display_start_loop(void);

#ifdef __cplusplus
}
#endif
