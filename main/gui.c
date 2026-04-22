#include "gui.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"

#include "config.h"

static const char *TAG = "gui";

extern SemaphoreHandle_t display_get_mutex(void);
/* Recursive: gui_set_reflow_on() can be invoked from inside an LVGL event
 * callback (where lv_timer_handler already holds this mutex) as well as
 * from a worker task that does not. */
#define LV_LOCK()   xSemaphoreTakeRecursive(display_get_mutex(), portMAX_DELAY)
#define LV_UNLOCK() xSemaphoreGiveRecursive(display_get_mutex())

struct gui_s {
    app_config_t *cfg;
    profile_loader_t *profiles;
    pid_ctrl_t *pid;
    thermocouple_t *sensor;
    oven_control_t *oven;

    lv_obj_t *scr;
    lv_obj_t *title_label;
    lv_obj_t *profile_cont;
    lv_obj_t *profile_text;
    lv_obj_t *timer_cont;
    lv_obj_t *timer_text;
    lv_obj_t *temp_cont;
    lv_obj_t *temp_text;
    lv_obj_t *alloy_dd;
    lv_obj_t *start_btn;
    lv_obj_t *start_label;
    lv_obj_t *settings_btn;
    lv_obj_t *settings_label;
    lv_obj_t *stage_cont;
    lv_obj_t *stage_label;
    lv_obj_t *led;
    lv_obj_t *chart;
    lv_chart_series_t *chart_series;
    lv_obj_t *line;
    lv_obj_t *dashed_cont;

    lv_group_t *nav_group;
    lv_indev_t *enc_indev;

    lv_point_precise_t line_points[PROFILE_MAX_POINTS];
    int line_point_count;
    int point_count;

    bool has_started;
    void *proc_ctx;
    gui_start_cb_t start_cb;
    gui_stop_cb_t stop_cb;
};

static gui_t S;

/* --- Encoder (BOOT button) pseudo-indev ---
 *
 * LVGL's encoder processor treats a PR->REL sequence as a short-press click
 * only if PR is observed for at least a couple of read cycles. Reporting
 * state=PR exactly once (which the first pass did) was racy: sometimes LVGL
 * saw only the REL and the click never fired. Hold the press for several
 * indev read cycles so LVGL has a stable press to detect. */
static volatile int s_enc_diff = 0;
static volatile int s_enc_press_hold = 0;  /* >0 = report PR, counts down per read */

#define ENC_PRESS_READS 6   /* with 5 ms LVGL tick ~= 30 ms press */

static void enc_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    (void)indev;
    data->enc_diff = s_enc_diff;
    s_enc_diff = 0;
    if (s_enc_press_hold > 0) {
        data->state = LV_INDEV_STATE_PRESSED;
        s_enc_press_hold--;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

void gui_nav_encoder_rotate(int diff) { s_enc_diff += diff; }
void gui_nav_encoder_click(void)      { s_enc_press_hold = ENC_PRESS_READS; }

/* --- Forward decls --- */
static void profile_detail_rebuild(void);
static void popup_settings(void);
static void popup_pid_params(void);
static void popup_confirm_stop(void);
static void set_start_to_stop(void);
static void set_start_to_start(void);
static void show_stage_hide_settings(void);
static void show_settings_hide_stage(void);
static void chart_clear(void);

/* --- Helpers --- */
static void style_medium_font(lv_obj_t *obj) {
    lv_obj_set_style_text_font(obj, &lv_font_montserrat_22, 0);
}
static void style_title_font(lv_obj_t *obj) {
    lv_obj_set_style_text_font(obj, &lv_font_montserrat_28, 0);
}

/* Landscape layout (320x240, USB on the left):
 *
 *  +-- left control column (140 wide) ---+-- chart column (176 wide) ---+
 *  | uReflow Oven                   LED  |                              |
 *  | Profile:  [N/A            ]         |                              |
 *  | Time:     [00:00          ]         |        reflow chart          |
 *  | Temp(C):  [- - -          ]         |                              |
 *  | [Sn63/Pb37                 ▼]       |                              |
 *  | [  ▶ Start            ]             |                              |
 *  | [  ⚙ Settings / Stage ]             |                              |
 *  +-------------------------------------+------------------------------+
 */

#define LEFT_COL_W 140
#define VAL_CONT_X 58   /* x-pos of each 80-wide value container */
#define VAL_CONT_W 80
#define ROW_H      22

/* --- Widget builders --- */
static void build_title(void) {
    S.title_label = lv_label_create(S.scr);
    lv_obj_set_style_text_font(S.title_label, &lv_font_montserrat_16, 0);
    lv_label_set_text(S.title_label, S.cfg->title);
    lv_obj_align(S.title_label, LV_ALIGN_TOP_LEFT, 4, 4);
}

/* Small label+value row in the left column at a given y. */
static void build_info_row(const char *label_text, int y,
                           lv_obj_t **cont_out, lv_obj_t **text_out,
                           const char *initial_value) {
    lv_obj_t *lbl = lv_label_create(S.scr);
    lv_label_set_text(lbl, label_text);
    lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, 4, y + 3);

    lv_obj_t *cont = lv_obj_create(S.scr);
    lv_obj_set_size(cont, VAL_CONT_W, ROW_H);
    lv_obj_set_style_pad_all(cont, 1, 0);
    /* Explicit border; the managed-component default theme strips it. */
    lv_obj_set_style_border_width(cont, 1, 0);
    lv_obj_set_style_border_color(cont, lv_color_hex(0x888888), 0);
    lv_obj_set_style_radius(cont, 3, 0);
    lv_obj_align(cont, LV_ALIGN_TOP_LEFT, VAL_CONT_X, y);
    lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *txt = lv_label_create(cont);
    lv_label_set_text(txt, initial_value);
    lv_obj_center(txt);

    *cont_out = cont;
    *text_out = txt;
}

static void build_profile(void) {
    build_info_row("Profile:", 28, &S.profile_cont, &S.profile_text, "N/A");
}

static void build_timer(void) {
    build_info_row("Time:", 52, &S.timer_cont, &S.timer_text, "00:00");
}

static void build_temp(void) {
    build_info_row("Temp(C):", 76, &S.temp_cont, &S.temp_text, "- - -");
}

static void alloy_selector_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
        int sel = lv_dropdown_get_selected(S.alloy_dd);
        profiles_select(S.profiles, sel);
        profile_detail_rebuild();
    }
}

static void build_alloy_selector(void) {
    char options[PROFILE_MAX_ALLOYS * (PROFILE_NAME_LEN + 1)] = {0};
    size_t off = 0;
    for (int i = 0; i < S.profiles->count; i++) {
        if (i > 0 && off < sizeof(options) - 1) options[off++] = '\n';
        const char *a = S.profiles->profiles[i].alloy;
        size_t n = strlen(a);
        if (off + n >= sizeof(options)) n = sizeof(options) - off - 1;
        memcpy(options + off, a, n);
        off += n;
    }

    S.alloy_dd = lv_dropdown_create(S.scr);
    lv_dropdown_set_options(S.alloy_dd, options);
    lv_dropdown_set_selected(S.alloy_dd, S.profiles->default_index);
    lv_obj_set_size(S.alloy_dd, LEFT_COL_W - 8, 28);
    lv_obj_align(S.alloy_dd, LV_ALIGN_TOP_LEFT, 4, 104);
    lv_obj_add_event_cb(S.alloy_dd, alloy_selector_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

static void start_btn_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    ESP_LOGI(TAG, "start button clicked (has_started=%d)", (int)S.has_started);
    if (S.has_started) {
        popup_confirm_stop();
    } else {
        gui_set_reflow_on(true);
    }
}

static void build_start_btn(void) {
    S.start_btn = lv_button_create(S.scr);
    lv_obj_set_size(S.start_btn, LEFT_COL_W - 8, 38);
    lv_obj_align(S.start_btn, LV_ALIGN_TOP_LEFT, 4, 140);
    lv_obj_add_event_cb(S.start_btn, start_btn_cb, LV_EVENT_CLICKED, NULL);
    S.start_label = lv_label_create(S.start_btn);
    lv_obj_set_style_text_font(S.start_label, &lv_font_montserrat_18, 0);
    lv_label_set_text(S.start_label, LV_SYMBOL_PLAY " Start");
    lv_obj_center(S.start_label);
}

static void settings_btn_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) popup_settings();
}

static void build_settings_btn(void) {
    S.settings_btn = lv_button_create(S.scr);
    lv_obj_set_size(S.settings_btn, LEFT_COL_W - 8, 36);
    lv_obj_align(S.settings_btn, LV_ALIGN_TOP_LEFT, 4, 184);
    lv_obj_add_event_cb(S.settings_btn, settings_btn_cb, LV_EVENT_CLICKED, NULL);
    S.settings_label = lv_label_create(S.settings_btn);
    lv_label_set_text(S.settings_label, LV_SYMBOL_SETTINGS " Settings");
    lv_obj_center(S.settings_label);
}

static void build_stage(void) {
    S.stage_cont = lv_obj_create(S.scr);
    lv_obj_set_size(S.stage_cont, LEFT_COL_W - 8, 36);
    lv_obj_align(S.stage_cont, LV_ALIGN_TOP_LEFT, 4, 184);
    lv_obj_set_style_pad_all(S.stage_cont, 2, 0);
    lv_obj_clear_flag(S.stage_cont, LV_OBJ_FLAG_SCROLLABLE);
    S.stage_label = lv_label_create(S.stage_cont);
    lv_obj_set_style_text_font(S.stage_label, &lv_font_montserrat_16, 0);
    /* Give the label a fixed width smaller than its container and enable
     * back-and-forth scroll so long stage text ("Cool Down, Open Door")
     * cycles into view. LVGL only scrolls when the text overflows the
     * label's set width. */
    lv_obj_set_width(S.stage_label, LEFT_COL_W - 16);
    lv_label_set_long_mode(S.stage_label, LV_LABEL_LONG_SCROLL);
    lv_label_set_text(S.stage_label, "");
    lv_obj_center(S.stage_label);
    lv_obj_add_flag(S.stage_cont, LV_OBJ_FLAG_HIDDEN);
}

/* Strip the "#RRGGBB text#" recolor markup that the Python code used; LVGL 9
 * removed label recolor. Extracts both the hex color and the trailing text. */
static void parse_recolor(const char *in, uint32_t *color_out, char *text_out, size_t out_sz) {
    *color_out = 0xFFFFFF;
    if (!in || *in != '#') {
        strncpy(text_out, in ? in : "", out_sz - 1);
        text_out[out_sz - 1] = '\0';
        return;
    }
    const char *p = in + 1;
    uint32_t c = 0;
    int n = 0;
    while (*p && *p != ' ' && n < 6) {
        char ch = *p++;
        int v = 0;
        if (ch >= '0' && ch <= '9') v = ch - '0';
        else if (ch >= 'A' && ch <= 'F') v = ch - 'A' + 10;
        else if (ch >= 'a' && ch <= 'f') v = ch - 'a' + 10;
        else { break; }
        c = (c << 4) | v;
        n++;
    }
    if (n == 6) *color_out = c;
    while (*p == ' ') p++;
    const char *end = p + strlen(p);
    while (end > p && (*(end - 1) == '#' || *(end - 1) == ' ')) end--;
    size_t len = (size_t)(end - p);
    if (len >= out_sz) len = out_sz - 1;
    memcpy(text_out, p, len);
    text_out[len] = '\0';
}

static void build_led(void) {
    S.led = lv_led_create(S.scr);
    lv_led_set_color(S.led, lv_color_hex(0xB50F04));
    lv_obj_set_size(S.led, 14, 14);
    /* Corner of the left column, out of the way of text. */
    lv_obj_align(S.led, LV_ALIGN_TOP_LEFT, LEFT_COL_W - 20, 5);
    lv_led_off(S.led);
}

static void build_chart(void) {
    S.chart = lv_chart_create(S.scr);
    lv_obj_set_size(S.chart, GUI_CHART_WIDTH, GUI_CHART_HEIGHT);
    /* Right column, with a small gap from the left pane. */
    lv_obj_align(S.chart, LV_ALIGN_TOP_LEFT, LEFT_COL_W + 4, 10);
    lv_chart_set_type(S.chart, LV_CHART_TYPE_LINE);
    S.chart_series = lv_chart_add_series(S.chart, lv_color_hex(0xFF0000),
                                         LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_set_style_line_width(S.chart, 2, LV_PART_ITEMS);
    /* Zero inner padding: the profile-line overlay uses chart coords that
     * assume (0,0) is the very top-left of the chart's content. */
    lv_obj_set_style_pad_all(S.chart, 0, 0);
    lv_obj_set_style_border_width(S.chart, 1, 0);
    lv_obj_set_style_border_color(S.chart, lv_color_hex(0x666666), 0);
    lv_obj_set_style_radius(S.chart, 2, 0);
    /* Don't scroll or shift: we set every point explicitly from the control
     * task and the point count matches the profile's total duration. */
    lv_chart_set_update_mode(S.chart, LV_CHART_UPDATE_MODE_CIRCULAR);
    lv_obj_clear_flag(S.chart, LV_OBJ_FLAG_SCROLLABLE);
}

static void draw_profile_line(void) {
    const reflow_profile_t *p = profiles_current(S.profiles);
    if (!p) return;
    chart_point_t pts[PROFILE_MAX_POINTS];
    int n = profiles_chart_points(p, GUI_CHART_WIDTH, GUI_CHART_HEIGHT,
                                  GUI_CHART_TOP_PAD, pts, PROFILE_MAX_POINTS);

    S.line_point_count = n;
    for (int i = 0; i < n; i++) {
        S.line_points[i].x = pts[i].x;
        /* Invert Y so higher temp is higher on screen inside the chart. */
        S.line_points[i].y = GUI_CHART_HEIGHT - pts[i].y;
    }

    if (S.line) {
        lv_obj_del(S.line);
        S.line = NULL;
    }
    S.line = lv_line_create(S.chart);
    lv_line_set_points(S.line, S.line_points, n);
    lv_obj_set_style_line_color(S.line, lv_color_hex(0x008000), 0);
    lv_obj_set_style_line_width(S.line, 2, 0);
    lv_obj_set_style_line_rounded(S.line, true, 0);
    lv_obj_set_style_line_opa(S.line, LV_OPA_50, 0);
    /* With chart pad=0, (0,0) is the top-left of the plotting area. Our
     * points already span 0..CHART_WIDTH on x and 0..CHART_HEIGHT on y after
     * the top-bottom inversion above, so anchor at top-left. */
    lv_obj_align(S.line, LV_ALIGN_TOP_LEFT, 0, 0);
}

static lv_obj_t *s_melt_label = NULL;

static void draw_melting_line(void) {
    const reflow_profile_t *p = profiles_current(S.profiles);
    if (!p) return;
    int y_from_bottom = profiles_melting_y(p, GUI_CHART_WIDTH, GUI_CHART_HEIGHT, GUI_CHART_TOP_PAD);

    if (S.dashed_cont) {
        lv_obj_del(S.dashed_cont);
        S.dashed_cont = NULL;
    }
    if (s_melt_label) {
        lv_obj_del(s_melt_label);
        s_melt_label = NULL;
    }

    /* Single horizontal line with LVGL 9 dash style. Parented to the chart
     * so it scrolls with it. y=0 on the chart's content area is the top;
     * use (chart_h - y_from_bottom) to invert. */
    static lv_point_precise_t pts[2];
    pts[0].x = 0;
    pts[0].y = GUI_CHART_HEIGHT - y_from_bottom;
    pts[1].x = GUI_CHART_WIDTH;
    pts[1].y = GUI_CHART_HEIGHT - y_from_bottom;

    S.dashed_cont = lv_line_create(S.chart);
    lv_line_set_points(S.dashed_cont, pts, 2);
    lv_obj_set_style_line_color(S.dashed_cont, lv_color_hex(0xFF6833), 0);
    lv_obj_set_style_line_width(S.dashed_cont, 2, 0);
    lv_obj_set_style_line_dash_width(S.dashed_cont, 10, 0);
    lv_obj_set_style_line_dash_gap(S.dashed_cont, 6, 0);
    lv_obj_align(S.dashed_cont, LV_ALIGN_TOP_LEFT, 0, 0);

    s_melt_label = lv_label_create(S.chart);
    lv_obj_set_style_text_color(s_melt_label, lv_color_hex(0xFF6833), 0);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", p->melting_point);
    lv_label_set_text(s_melt_label, buf);
    lv_obj_align(s_melt_label, LV_ALIGN_TOP_LEFT, 8,
                 GUI_CHART_HEIGHT - y_from_bottom - 16);
}

static void chart_clear(void) {
    if (!S.chart || !S.chart_series) return;
    int pc = S.point_count > 0 ? S.point_count : 1;
    for (int i = 0; i < pc; i++) {
        lv_chart_set_next_value(S.chart, S.chart_series, LV_CHART_POINT_NONE);
    }
}

static void profile_detail_rebuild(void) {
    const reflow_profile_t *p = profiles_current(S.profiles);
    if (!p) return;

    lv_label_set_text(S.profile_text, p->title);

    draw_profile_line();
    draw_melting_line();

    lv_chart_set_range(S.chart, LV_CHART_AXIS_PRIMARY_Y,
                       p->temp_range[0], p->temp_range[1] + GUI_CHART_TOP_PAD);
    S.point_count = p->time_range[1];
    lv_chart_set_point_count(S.chart, S.point_count);
    chart_clear();
}

/* --- Popup groups --- */
static lv_group_t *s_popup_group = NULL;

/* Add `focus_target` to a fresh popup navigation group. Call
 * popup_group_add() for each additional focusable button so encoder rotation
 * can cycle between them. */
static void open_popup_group(lv_obj_t *focus_target) {
    if (!S.enc_indev) return;
    s_popup_group = lv_group_create();
    lv_group_set_wrap(s_popup_group, true);
    lv_group_add_obj(s_popup_group, focus_target);
    lv_indev_set_group(S.enc_indev, s_popup_group);
    lv_group_focus_obj(focus_target);
    /* Non-editing mode so single-press rotates focus between buttons. */
    lv_group_set_editing(s_popup_group, false);
}

static void popup_group_add(lv_obj_t *obj) {
    if (!s_popup_group) return;
    lv_group_add_obj(s_popup_group, obj);
}

static void close_popup_group(void) {
    if (!S.enc_indev) return;
    lv_indev_set_group(S.enc_indev, S.nav_group);
    if (s_popup_group) {
        lv_group_del(s_popup_group);
        s_popup_group = NULL;
    }
}

/* --- Confirm stop popup --- */
static void confirm_stop_ok(lv_event_t *e) {
    lv_obj_t *mbox = (lv_obj_t *)lv_event_get_user_data(e);
    gui_set_reflow_on(false);
    close_popup_group();
    lv_msgbox_close(mbox);
}

static void confirm_stop_cancel(lv_event_t *e) {
    lv_obj_t *mbox = (lv_obj_t *)lv_event_get_user_data(e);
    close_popup_group();
    lv_msgbox_close(mbox);
}

static void popup_confirm_stop(void) {
    lv_obj_t *mbox = lv_msgbox_create(NULL);
    lv_msgbox_add_title(mbox, "Stop?");
    lv_msgbox_add_text(mbox, "Do you really want to stop the soldering process?");
    lv_obj_t *ok = lv_msgbox_add_footer_button(mbox, "OK");
    lv_obj_t *cancel = lv_msgbox_add_footer_button(mbox, "Cancel");
    lv_obj_add_event_cb(ok, confirm_stop_ok, LV_EVENT_CLICKED, mbox);
    lv_obj_add_event_cb(cancel, confirm_stop_cancel, LV_EVENT_CLICKED, mbox);
    lv_obj_center(mbox);
    open_popup_group(ok);
    popup_group_add(cancel);
}

static void error_close_cb(lv_event_t *e) {
    lv_obj_t *mbox = (lv_obj_t *)lv_event_get_user_data(e);
    close_popup_group();
    lv_msgbox_close(mbox);
}

void gui_show_error(const char *msg) {
    LV_LOCK();
    lv_obj_t *mbox = lv_msgbox_create(NULL);
    lv_msgbox_add_title(mbox, "Error");
    lv_msgbox_add_text(mbox, msg ? msg : "");
    lv_obj_t *ok = lv_msgbox_add_footer_button(mbox, "OK");
    lv_obj_add_event_cb(ok, error_close_cb, LV_EVENT_CLICKED, mbox);
    lv_obj_center(mbox);
    open_popup_group(ok);
    LV_UNLOCK();
}

/* --- Settings popup ---
 * Custom dialog (not lv_msgbox) because msgbox won't grow wide enough on a
 * 320x240 canvas to fit three long footer button labels without truncating. */
static lv_obj_t *s_settings_bg = NULL;

static void settings_dismiss(void) {
    close_popup_group();
    if (s_settings_bg) {
        lv_obj_del(s_settings_bg);
        s_settings_bg = NULL;
    }
}

static void settings_open_pid(lv_event_t *e) {
    (void)e;
    settings_dismiss();
    popup_pid_params();
}

static void settings_close(lv_event_t *e) {
    (void)e;
    settings_dismiss();
}

/* Toggle between the MAX31855 driver and the mock thermal model, persist
 * to /spiffs/config.json, then reboot so the sensor re-initializes. */
static void settings_toggle_sensor(lv_event_t *e) {
    (void)e;
    if (S.cfg->sensor_type == SENSOR_MOCK) {
        S.cfg->sensor_type = SENSOR_MAX31855;
    } else {
        S.cfg->sensor_type = SENSOR_MOCK;
    }
    config_save(S.cfg);
    settings_dismiss();
    esp_restart();
}

static lv_obj_t *settings_make_button(lv_obj_t *parent, const char *text,
                                      int y, lv_event_cb_t cb) {
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 230, 34);
    lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text);
    lv_obj_center(lbl);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    /* Same orange focus ring used on the main screen so navigation looks
     * consistent inside the dialog. */
    lv_obj_set_style_outline_width(btn, 3, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_color(btn, lv_color_hex(0xFF6600), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_opa(btn, LV_OPA_COVER, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_pad(btn, 2, LV_STATE_FOCUS_KEY);
    return btn;
}

static void popup_settings(void) {
    /* Full-screen dim overlay. */
    s_settings_bg = lv_obj_create(S.scr);
    lv_obj_set_size(s_settings_bg, 320, 240);
    lv_obj_set_pos(s_settings_bg, 0, 0);
    lv_obj_set_style_bg_color(s_settings_bg, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_settings_bg, LV_OPA_60, 0);
    lv_obj_set_style_border_width(s_settings_bg, 0, 0);
    lv_obj_set_style_pad_all(s_settings_bg, 0, 0);
    lv_obj_clear_flag(s_settings_bg, LV_OBJ_FLAG_SCROLLABLE);

    /* Card */
    lv_obj_t *card = lv_obj_create(s_settings_bg);
    lv_obj_set_size(card, 260, 210);
    lv_obj_center(card);
    lv_obj_set_style_pad_all(card, 8, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    /* Title */
    lv_obj_t *title = lv_label_create(card);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_18, 0);
    lv_label_set_text(title, "Settings");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 0);

    /* Three stacked buttons. */
    const char *sensor_label = (S.cfg->sensor_type == SENSOR_MOCK)
        ? "Use Real Sensor" : "Use Mock Sensor";
    lv_obj_t *pid_btn =    settings_make_button(card, "Set PID Params", 30,  settings_open_pid);
    lv_obj_t *sensor_btn = settings_make_button(card, sensor_label,     72,  settings_toggle_sensor);
    lv_obj_t *close_btn =  settings_make_button(card, "Close",          114, settings_close);

    open_popup_group(pid_btn);
    popup_group_add(sensor_btn);
    popup_group_add(close_btn);
}

/* --- PID popup --- */
typedef struct {
    lv_obj_t *kp_ta;
    lv_obj_t *ki_ta;
    lv_obj_t *kd_ta;
    lv_obj_t *offset_ta;
    lv_obj_t *kb;
    lv_obj_t *bg;
} pid_popup_t;

static pid_popup_t s_pp;

static void ta_event_cb(lv_event_t *e) {
    lv_obj_t *ta = lv_event_get_target(e);
    if (lv_event_get_code(e) == LV_EVENT_FOCUSED) {
        lv_keyboard_set_textarea(s_pp.kb, ta);
        lv_obj_remove_flag(s_pp.kb, LV_OBJ_FLAG_HIDDEN);
    }
}

static void pid_btn_event_cb(lv_event_t *e) {
    lv_obj_t *btn = lv_event_get_target(e);
    const char *txt = lv_label_get_text(lv_obj_get_child(btn, 0));
    if (txt && strcmp(txt, "Save") == 0) {
        double kp = atof(lv_textarea_get_text(s_pp.kp_ta));
        double ki = atof(lv_textarea_get_text(s_pp.ki_ta));
        double kd = atof(lv_textarea_get_text(s_pp.kd_ta));
        double off = atof(lv_textarea_get_text(s_pp.offset_ta));
        S.cfg->pid.kp = kp;
        S.cfg->pid.ki = ki;
        S.cfg->pid.kd = kd;
        S.cfg->sensor_offset = off;
        pid_reset(S.pid, kp, ki, kd);
        thermocouple_set_offset(S.sensor, off);
        config_save(S.cfg);
    }
    close_popup_group();
    if (s_pp.bg) {
        lv_obj_del(s_pp.bg);
        s_pp.bg = NULL;
    }
}

static lv_obj_t *make_labeled_ta(lv_obj_t *parent, const char *label_text,
                                 int y_off, double value) {
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, label_text);
    lv_obj_set_pos(lbl, 10, y_off + 4);

    lv_obj_t *ta = lv_textarea_create(parent);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_accepted_chars(ta, "0123456789.+-");
    char buf[32];
    snprintf(buf, sizeof(buf), "%g", value);
    lv_textarea_set_text(ta, buf);
    lv_obj_set_size(ta, 120, 32);
    lv_obj_set_pos(ta, 70, y_off);
    lv_obj_add_event_cb(ta, ta_event_cb, LV_EVENT_FOCUSED, NULL);
    return ta;
}

static void popup_pid_params(void) {
    /* Full-screen dim overlay sized to the landscape screen. */
    s_pp.bg = lv_obj_create(S.scr);
    lv_obj_set_size(s_pp.bg, 320, 240);
    lv_obj_set_pos(s_pp.bg, 0, 0);
    lv_obj_set_style_bg_color(s_pp.bg, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_pp.bg, LV_OPA_50, 0);
    lv_obj_clear_flag(s_pp.bg, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *card = lv_obj_create(s_pp.bg);
    lv_obj_set_size(card, 300, 220);
    lv_obj_center(card);
    lv_obj_set_style_pad_all(card, 4, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(card);
    lv_label_set_text(title, "Set PID Params");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 2);

    /* Two columns: Kp/Ki on the left, Kd/Offset on the right. */
    s_pp.kp_ta = make_labeled_ta(card, "Kp:", 28, S.pid->kp);
    s_pp.ki_ta = make_labeled_ta(card, "Ki:", 68, S.pid->ki);
    s_pp.kd_ta = make_labeled_ta(card, "Kd:", 108, S.pid->kd);
    s_pp.offset_ta = make_labeled_ta(card, "Offset:", 148, S.cfg->sensor_offset);

    lv_obj_t *save_btn = lv_button_create(card);
    lv_obj_set_size(save_btn, 80, 28);
    lv_obj_align(save_btn, LV_ALIGN_BOTTOM_LEFT, 8, -4);
    lv_obj_t *save_lbl = lv_label_create(save_btn);
    lv_label_set_text(save_lbl, "Save");
    lv_obj_center(save_lbl);
    lv_obj_add_event_cb(save_btn, pid_btn_event_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *cancel_btn = lv_button_create(card);
    lv_obj_set_size(cancel_btn, 80, 28);
    lv_obj_align(cancel_btn, LV_ALIGN_BOTTOM_RIGHT, -8, -4);
    lv_obj_t *cancel_lbl = lv_label_create(cancel_btn);
    lv_label_set_text(cancel_lbl, "Cancel");
    lv_obj_center(cancel_lbl);
    lv_obj_add_event_cb(cancel_btn, pid_btn_event_cb, LV_EVENT_CLICKED, NULL);

    s_pp.kb = lv_keyboard_create(s_pp.bg);
    lv_keyboard_set_mode(s_pp.kb, LV_KEYBOARD_MODE_NUMBER);
    lv_keyboard_set_textarea(s_pp.kb, s_pp.kp_ta);
    lv_obj_add_flag(s_pp.kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(s_pp.kb, LV_PCT(100), 110);
    lv_obj_align(s_pp.kb, LV_ALIGN_BOTTOM_MID, 0, 0);

    open_popup_group(save_btn);
    popup_group_add(cancel_btn);
    popup_group_add(s_pp.kp_ta);
    popup_group_add(s_pp.ki_ta);
    popup_group_add(s_pp.kd_ta);
    popup_group_add(s_pp.offset_ta);
}

/* --- Start/Stop state helpers --- */
static void set_start_to_stop(void) {
    lv_label_set_text(S.start_label, LV_SYMBOL_STOP " Stop");
}

static void set_start_to_start(void) {
    lv_label_set_text(S.start_label, LV_SYMBOL_PLAY " Start");
}

static void show_stage_hide_settings(void) {
    lv_obj_remove_flag(S.stage_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(S.settings_btn, LV_OBJ_FLAG_HIDDEN);
}

static void show_settings_hide_stage(void) {
    lv_obj_add_flag(S.stage_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.settings_btn, LV_OBJ_FLAG_HIDDEN);
}

static void save_default_alloy(void) {
    const reflow_profile_t *p = profiles_current(S.profiles);
    if (!p) return;
    strncpy(S.cfg->default_alloy, p->alloy, sizeof(S.cfg->default_alloy) - 1);
    S.cfg->default_alloy[sizeof(S.cfg->default_alloy) - 1] = '\0';
    config_save(S.cfg);
}

void gui_set_reflow_on(bool on) {
    LV_LOCK();
    if (on) {
        S.has_started = true;
        set_start_to_stop();
        lv_obj_add_state(S.alloy_dd, LV_STATE_DISABLED);
        show_stage_hide_settings();
        chart_clear();
        save_default_alloy();
        LV_UNLOCK();
        if (S.start_cb) S.start_cb(S.proc_ctx);
    } else {
        S.has_started = false;
        set_start_to_start();
        lv_obj_remove_state(S.alloy_dd, LV_STATE_DISABLED);
        show_settings_hide_stage();
        LV_UNLOCK();
        if (S.stop_cb) S.stop_cb(S.proc_ctx);
    }
}

/* --- Thread-safe updaters --- */
void gui_update_temp(double t) {
    LV_LOCK();
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f", t);
    lv_label_set_text(S.temp_text, buf);
    LV_UNLOCK();
}

void gui_update_temp_status(const char *text) {
    LV_LOCK();
    lv_label_set_text(S.temp_text, text);
    LV_UNLOCK();
}

void gui_update_timer(int sec) {
    LV_LOCK();
    char buf[16];
    int m = sec / 60;
    int s = sec % 60;
    snprintf(buf, sizeof(buf), "%02d:%02d", m, s);
    lv_label_set_text(S.timer_text, buf);
    LV_UNLOCK();
}

void gui_update_stage(const char *recolor) {
    LV_LOCK();
    char text[64];
    uint32_t color = 0xFFFFFF;
    parse_recolor(recolor, &color, text, sizeof(text));
    lv_label_set_text(S.stage_label, text);
    lv_obj_set_style_text_color(S.stage_label, lv_color_hex(color), 0);
    LV_UNLOCK();
}

void gui_update_chart(const int *points, int count) {
    LV_LOCK();
    if (S.chart && S.chart_series && S.point_count > 0) {
        /* Clear existing then append all. Simpler than tracking incremental. */
        for (int i = 0; i < S.point_count; i++) {
            lv_chart_set_value_by_id(S.chart, S.chart_series, i, LV_CHART_POINT_NONE);
        }
        int n = count < S.point_count ? count : S.point_count;
        for (int i = 0; i < n; i++) {
            lv_chart_set_value_by_id(S.chart, S.chart_series, i, points[i]);
        }
        lv_chart_refresh(S.chart);
    }
    LV_UNLOCK();
}

void gui_update_led(bool on) {
    LV_LOCK();
    if (on) lv_led_on(S.led);
    else    lv_led_off(S.led);
    LV_UNLOCK();
}

void gui_set_process_callbacks(void *ctx, gui_start_cb_t start_cb, gui_stop_cb_t stop_cb) {
    S.proc_ctx = ctx;
    S.start_cb = start_cb;
    S.stop_cb = stop_cb;
}

void gui_init(app_config_t *cfg, profile_loader_t *profiles, pid_ctrl_t *pid,
              thermocouple_t *sensor, oven_control_t *oven) {
    memset(&S, 0, sizeof(S));
    S.cfg = cfg;
    S.profiles = profiles;
    S.pid = pid;
    S.sensor = sensor;
    S.oven = oven;

    LV_LOCK();
    S.scr = lv_obj_create(NULL);
    lv_scr_load(S.scr);

    build_title();
    build_profile();
    build_timer();
    build_temp();
    build_led();
    build_chart();
    build_alloy_selector();
    build_start_btn();
    build_settings_btn();
    build_stage();
    profile_detail_rebuild();
    show_settings_hide_stage();

    /* Encoder indev */
    S.nav_group = lv_group_create();
    lv_group_set_wrap(S.nav_group, true);
    lv_group_add_obj(S.nav_group, S.alloy_dd);
    lv_group_add_obj(S.nav_group, S.start_btn);
    lv_group_add_obj(S.nav_group, S.settings_btn);
    lv_group_focus_obj(S.start_btn);

    /* Make the focus ring obvious. LVGL 9 distinguishes pointer focus
     * (LV_STATE_FOCUSED) from keyboard/encoder focus (LV_STATE_FOCUS_KEY).
     * With a BOOT-button encoder as our only indev, FOCUS_KEY is the state
     * that matters; without this override the theme draws a faint blue
     * border that's hard to see against the button fill. */
    lv_obj_t *focus_targets[] = { S.alloy_dd, S.start_btn, S.settings_btn };
    for (unsigned i = 0; i < sizeof(focus_targets) / sizeof(focus_targets[0]); i++) {
        lv_obj_t *obj = focus_targets[i];
        lv_obj_set_style_outline_width(obj, 4, LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_color(obj, lv_color_hex(0xFF6600), LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_opa(obj, LV_OPA_COVER, LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_pad(obj, 2, LV_STATE_FOCUS_KEY);
        /* Mirror the same style to FOCUSED for consistency when the object
         * is also hovered/pointed at. */
        lv_obj_set_style_outline_width(obj, 4, LV_STATE_FOCUSED);
        lv_obj_set_style_outline_color(obj, lv_color_hex(0xFF6600), LV_STATE_FOCUSED);
        lv_obj_set_style_outline_opa(obj, LV_OPA_COVER, LV_STATE_FOCUSED);
        lv_obj_set_style_outline_pad(obj, 2, LV_STATE_FOCUSED);
    }

    S.enc_indev = lv_indev_create();
    lv_indev_set_type(S.enc_indev, LV_INDEV_TYPE_ENCODER);
    lv_indev_set_read_cb(S.enc_indev, enc_read_cb);
    lv_indev_set_group(S.enc_indev, S.nav_group);
    LV_UNLOCK();

    ESP_LOGI(TAG, "gui ready");
}
