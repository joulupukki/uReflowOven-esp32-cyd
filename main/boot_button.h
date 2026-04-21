#pragma once

/* Polls the BOOT button (GPIO0, active-low) and dispatches single-click,
 * double-click, and long-press callbacks. The callbacks are invoked from
 * the button's own FreeRTOS task so they must be fast and thread-safe. */

typedef void (*boot_button_cb_t)(void);

void boot_button_start(int pin,
                       boot_button_cb_t on_single,
                       boot_button_cb_t on_double,
                       boot_button_cb_t on_long);
