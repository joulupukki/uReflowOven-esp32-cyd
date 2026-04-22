#include "touch.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>   /* qsort */
#include <string.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "lvgl.h"

static const char *TAG = "touch";

/* Control byte for XPT2046 single-ended read, 12-bit, differential, PD=0.
 * Upper bits pick which channel to convert. */
#define XPT2046_CMD_X 0xD0
#define XPT2046_CMD_Y 0x90

#define TOUCH_SAMPLES 3     /* median of N raw samples per LVGL poll */

/* Empirical raw ADC values from the MicroPython driver when the panel is
 * tapped at the calibration extremes in PORTRAIT orientation. The CYDs
 * that ship with a resistive panel vary slightly batch-to-batch, so
 * anyone with a working panel should treat these as defaults and tweak. */
#define DEFAULT_CAL_X0 3783  /* raw reading when touching left edge   */
#define DEFAULT_CAL_X1 242   /* raw reading when touching right edge  */
#define DEFAULT_CAL_Y0 3948  /* raw reading when touching top edge    */
#define DEFAULT_CAL_Y1 423   /* raw reading when touching bottom edge */

/* Bit-bang clock half-period. XPT2046 tolerates up to ~2 MHz, so a 2 us
 * high / 2 us low phase (250 kHz effective) is comfortable and leaves
 * plenty of slack for GPIO matrix routing. */
#define BITBANG_HALF_US 2

typedef struct {
    int pin_cs, pin_sck, pin_mosi, pin_miso, pin_irq;
    int scr_w, scr_h;
    int cal_x0, cal_x1, cal_y0, cal_y1;
    bool swap_xy;
    bool mirror_x;
    bool mirror_y;
    bool configured;   /* set if GPIO init succeeded -- read_cb no-ops otherwise */
    int last_x, last_y;
} touch_ctx_t;

static touch_ctx_t s_t = {
    .pin_cs = -1, .pin_sck = -1, .pin_mosi = -1, .pin_miso = -1, .pin_irq = -1,
    .cal_x0 = DEFAULT_CAL_X0, .cal_x1 = DEFAULT_CAL_X1,
    .cal_y0 = DEFAULT_CAL_Y0, .cal_y1 = DEFAULT_CAL_Y1,
};

static inline void delay_half(void) { esp_rom_delay_us(BITBANG_HALF_US); }

/* SPI mode 0 exchange, MSB first. XPT2046 samples MOSI on rising SCK and
 * presents MISO after falling SCK, same as a standard CPOL=0/CPHA=0 bus. */
static uint8_t bitbang_txrx(uint8_t tx) {
    uint8_t rx = 0;
    for (int i = 7; i >= 0; i--) {
        gpio_set_level(s_t.pin_mosi, (tx >> i) & 1);
        delay_half();
        gpio_set_level(s_t.pin_sck, 1);
        rx = (uint8_t)((rx << 1) | (gpio_get_level(s_t.pin_miso) & 1));
        delay_half();
        gpio_set_level(s_t.pin_sck, 0);
    }
    return rx;
}

/* One 12-bit channel conversion. Two trailing zero bytes clock the result
 * out; the chip returns it MSB-first with a leading zero bit we strip. */
static int read_channel(uint8_t cmd) {
    gpio_set_level(s_t.pin_cs, 0);
    (void)bitbang_txrx(cmd);
    uint8_t hi = bitbang_txrx(0);
    uint8_t lo = bitbang_txrx(0);
    gpio_set_level(s_t.pin_cs, 1);
    return (int)(((hi << 8) | lo) >> 3);
}

static int cmp_int(const void *a, const void *b) {
    int ai = *(const int *)a, bi = *(const int *)b;
    return ai - bi;
}

static bool is_pressed(void) {
    /* IRQ is pulled low while the panel is being touched. If the panel is
     * electrically open (the common CYD defect) the line floats high via
     * the internal pull-up and we never enter the read path. */
    if (s_t.pin_irq < 0) return true;   /* no IRQ wiring: always sample */
    return gpio_get_level(s_t.pin_irq) == 0;
}

static void sample_raw(int *out_x, int *out_y) {
    int xs[TOUCH_SAMPLES], ys[TOUCH_SAMPLES];
    for (int i = 0; i < TOUCH_SAMPLES; i++) {
        xs[i] = read_channel(XPT2046_CMD_X);
        ys[i] = read_channel(XPT2046_CMD_Y);
    }
    qsort(xs, TOUCH_SAMPLES, sizeof(int), cmp_int);
    qsort(ys, TOUCH_SAMPLES, sizeof(int), cmp_int);
    *out_x = xs[TOUCH_SAMPLES / 2];
    *out_y = ys[TOUCH_SAMPLES / 2];
}

static int clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void raw_to_screen(int raw_x, int raw_y, int *sx, int *sy) {
    /* Linear map on each axis. In landscape we swap the axes first so the
     * panel's "horizontal" travels along the wider screen dimension. */
    int rx = raw_x, ry = raw_y;
    if (s_t.swap_xy) {
        rx = raw_y;
        ry = raw_x;
    }
    int dx = s_t.cal_x1 - s_t.cal_x0;
    int dy = s_t.cal_y1 - s_t.cal_y0;
    if (dx == 0) dx = 1;
    if (dy == 0) dy = 1;
    int mapped_x = (rx - s_t.cal_x0) * s_t.scr_w / dx;
    int mapped_y = (ry - s_t.cal_y0) * s_t.scr_h / dy;
    if (s_t.mirror_x) mapped_x = s_t.scr_w - 1 - mapped_x;
    if (s_t.mirror_y) mapped_y = s_t.scr_h - 1 - mapped_y;
    *sx = clamp(mapped_x, 0, s_t.scr_w - 1);
    *sy = clamp(mapped_y, 0, s_t.scr_h - 1);
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    (void)indev;
    if (!s_t.configured || !is_pressed()) {
        data->point.x = s_t.last_x;
        data->point.y = s_t.last_y;
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    int raw_x, raw_y;
    sample_raw(&raw_x, &raw_y);
    int sx, sy;
    raw_to_screen(raw_x, raw_y, &sx, &sy);
    s_t.last_x = sx;
    s_t.last_y = sy;
    data->point.x = sx;
    data->point.y = sy;
    data->state = LV_INDEV_STATE_PRESSED;
}

static esp_err_t configure_pin(int pin, gpio_mode_t mode, bool pull_up) {
    if (pin < 0) return ESP_OK;
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << pin,
        .mode = mode,
        .pull_up_en = pull_up ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&cfg);
}

int touch_init(const app_config_t *cfg,
               int screen_width, int screen_height,
               bool swap_xy, bool mirror_x, bool mirror_y) {
    s_t.pin_cs   = cfg->touch_pins.cs;
    s_t.pin_sck  = cfg->touch_pins.sck;
    s_t.pin_mosi = cfg->touch_pins.mosi;
    s_t.pin_miso = cfg->touch_pins.miso;
    s_t.pin_irq  = cfg->touch_pins.interrupt;
    s_t.scr_w = screen_width;
    s_t.scr_h = screen_height;
    s_t.swap_xy = swap_xy;
    s_t.mirror_x = mirror_x;
    s_t.mirror_y = mirror_y;

    if (s_t.pin_cs < 0 || s_t.pin_sck < 0 ||
        s_t.pin_mosi < 0 || s_t.pin_miso < 0) {
        ESP_LOGI(TAG, "touch pins not configured; skipping XPT2046");
        return 0;
    }

    /* Input pins need pull-ups (IRQ especially: floats high when idle). */
    if (configure_pin(s_t.pin_cs,   GPIO_MODE_OUTPUT, false) != ESP_OK) goto fail;
    if (configure_pin(s_t.pin_sck,  GPIO_MODE_OUTPUT, false) != ESP_OK) goto fail;
    if (configure_pin(s_t.pin_mosi, GPIO_MODE_OUTPUT, false) != ESP_OK) goto fail;
    if (configure_pin(s_t.pin_miso, GPIO_MODE_INPUT,  true)  != ESP_OK) goto fail;
    if (configure_pin(s_t.pin_irq,  GPIO_MODE_INPUT,  true)  != ESP_OK) goto fail;

    gpio_set_level(s_t.pin_cs, 1);
    gpio_set_level(s_t.pin_sck, 0);
    gpio_set_level(s_t.pin_mosi, 0);

    s_t.configured = true;

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read_cb);

    ESP_LOGI(TAG, "XPT2046 touch ready (cs=%d sck=%d mosi=%d miso=%d irq=%d) %dx%d",
             s_t.pin_cs, s_t.pin_sck, s_t.pin_mosi, s_t.pin_miso, s_t.pin_irq,
             screen_width, screen_height);
    return 0;

fail:
    ESP_LOGW(TAG, "could not configure XPT2046 GPIOs; touch disabled");
    s_t.configured = false;
    return -1;
}
