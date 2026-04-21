/**
 * LVGL 9.2 configuration for uReflow Oven firmware.
 * RGB565, 16-bit color, 240x320 portrait on ILI9341.
 */

#ifndef LV_CONF_H
#define LV_CONF_H

#include <stdint.h>

#define LV_COLOR_DEPTH 16
#define LV_COLOR_16_SWAP 1

#define LV_USE_OS LV_OS_FREERTOS

#define LV_MEM_SIZE (64 * 1024)

#define LV_DEF_REFR_PERIOD 20
#define LV_TICK_CUSTOM 0

#define LV_USE_PERF_MONITOR 0
#define LV_USE_MEM_MONITOR 0

/* Fonts */
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_16 1
#define LV_FONT_MONTSERRAT_18 1
#define LV_FONT_MONTSERRAT_22 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14

/* Widgets */
#define LV_USE_LABEL 1
#define LV_USE_BUTTON 1
#define LV_USE_BTN 1
#define LV_USE_IMAGE 1
#define LV_USE_LINE 1
#define LV_USE_CHART 1
#define LV_USE_DROPDOWN 1
#define LV_USE_LED 1
#define LV_USE_MSGBOX 1
#define LV_USE_KEYBOARD 1
#define LV_USE_TEXTAREA 1
#define LV_USE_BAR 1
#define LV_USE_CANVAS 1
#define LV_USE_ARC 1
#define LV_USE_SCALE 1

#define LV_USE_SYSMON 0
#define LV_USE_FS_FATFS 0

/* Themes */
#define LV_USE_THEME_DEFAULT 1
#define LV_THEME_DEFAULT_DARK 0
#define LV_USE_FLEX 1
#define LV_USE_GRID 1

#define LV_USE_LOG 0

#define LV_USE_ASSERT_NULL 1
#define LV_USE_ASSERT_MALLOC 1

/* Extra sprintf for float support */
#define LV_SPRINTF_USE_FLOAT 1

/* Drawing */
#define LV_DRAW_SW_COMPLEX 1
#define LV_USE_DRAW_SW 1

#endif /* LV_CONF_H */
