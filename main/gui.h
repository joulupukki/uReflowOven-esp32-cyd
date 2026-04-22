#pragma once

#include <stdbool.h>

#include "config.h"
#include "oven_control.h"
#include "pid.h"
#include "profiles.h"
#include "thermocouple.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Landscape: chart fills the right ~half of the 320x240 display; controls
 * stack on the left. The profile-line and melting-line math keys off these. */
#define GUI_CHART_WIDTH   172
#define GUI_CHART_HEIGHT  220
#define GUI_CHART_TOP_PAD 10

typedef struct gui_s gui_t;

typedef void (*gui_start_cb_t)(void *ctx);
typedef void (*gui_stop_cb_t)(void *ctx);

void gui_init(app_config_t *cfg, profile_loader_t *profiles, pid_ctrl_t *pid,
              thermocouple_t *sensor, oven_control_t *oven);

void gui_set_process_callbacks(void *ctx, gui_start_cb_t start_cb, gui_stop_cb_t stop_cb);

/* Thread-safe updates (called from control / sensor tasks). */
void gui_update_temp(double temp);
void gui_update_temp_status(const char *text);
void gui_update_timer(int elapsed_sec);
void gui_update_stage(const char *recolor_text);
void gui_update_chart(const int *temp_points, int count);
void gui_update_led(bool on);
void gui_set_reflow_on(bool on);
void gui_show_error(const char *msg);

/* Invoked from BOOT button task */
void gui_nav_encoder_rotate(int diff);
void gui_nav_encoder_click(void);

#ifdef __cplusplus
}
#endif
