#pragma once

#include <stdbool.h>

#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Bring up an XPT2046 resistive touch controller over bit-banged SPI and
 *  register it as an LVGL pointer-type indev.
 *
 *  The CYD variant this firmware was developed on has the touch panel
 *  electrically open -- the IRQ line never goes low, so the read callback
 *  always reports RELEASED and no touch events reach LVGL. The BOOT-button
 *  encoder indev handles navigation. On a CYD with a working touch panel,
 *  this indev coexists with the encoder and lets the user tap widgets
 *  directly in addition to navigating via the button.
 *
 *  `screen_width` / `screen_height` must match the LVGL display's rotated
 *  dimensions (320x240 in landscape). `swap_xy` / `mirror_x` / `mirror_y`
 *  mirror the matching panel flags in display.c so raw touch coordinates
 *  map onto the same pixel geometry LVGL is drawing to.
 *
 *  Returns 0 on success; non-zero if any GPIO couldn't be configured. */
int touch_init(const app_config_t *cfg,
               int screen_width, int screen_height,
               bool swap_xy, bool mirror_x, bool mirror_y);

#ifdef __cplusplus
}
#endif
