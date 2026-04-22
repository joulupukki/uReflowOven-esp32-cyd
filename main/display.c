#include "display.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_ili9341.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "disp";

#define LCD_HOST    VSPI_HOST
#define LCD_PIXEL_CLK_HZ (40 * 1000 * 1000)
#define LCD_CMD_BITS 8
#define LCD_PARAM_BITS 8

static int s_w = 240;
static int s_h = 320;

static esp_lcd_panel_io_handle_t s_io = NULL;
static esp_lcd_panel_handle_t s_panel = NULL;
static lv_display_t *s_lv_disp = NULL;
static SemaphoreHandle_t s_lv_mutex = NULL;

static bool on_color_trans_done(esp_lcd_panel_io_handle_t io,
                                esp_lcd_panel_io_event_data_t *edata,
                                void *user_ctx) {
    (void)io;
    (void)edata;
    lv_display_t *disp = (lv_display_t *)user_ctx;
    lv_display_flush_ready(disp);
    return false;
}

static void lv_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    (void)disp;
    int x1 = area->x1, y1 = area->y1, x2 = area->x2 + 1, y2 = area->y2 + 1;
    /* esp_lcd writes 16-bit pixels big-endian; LVGL produces them in native
     * (little-endian) order on ESP32. Swap before handing them to the panel. */
    uint32_t pixels = (uint32_t)((x2 - x1) * (y2 - y1));
    lv_draw_sw_rgb565_swap(px_map, pixels);
    esp_lcd_panel_draw_bitmap(s_panel, x1, y1, x2, y2, px_map);
}

static void lv_tick_task(void *arg) {
    (void)arg;
    while (1) {
        lv_tick_inc(5);
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

static void lv_loop_task(void *arg) {
    (void)arg;
    while (1) {
        if (xSemaphoreTakeRecursive(s_lv_mutex, portMAX_DELAY) == pdTRUE) {
            uint32_t t = lv_timer_handler();
            xSemaphoreGiveRecursive(s_lv_mutex);
            vTaskDelay(pdMS_TO_TICKS(t < 5 ? 5 : (t > 50 ? 50 : t)));
        }
    }
}

SemaphoreHandle_t display_get_mutex(void);
SemaphoreHandle_t display_get_mutex(void) { return s_lv_mutex; }

int display_init(const app_config_t *cfg) {
    const tft_pins_t *p = &cfg->tft_pins;
    s_w = p->is_portrait ? 240 : 320;
    s_h = p->is_portrait ? 320 : 240;

    /* Backlight pin (optional) */
    if (p->led >= 0) {
        gpio_reset_pin(p->led);
        gpio_set_direction(p->led, GPIO_MODE_OUTPUT);
        gpio_set_level(p->led, p->led_active_low ? 0 : 1);
    }

    spi_bus_config_t buscfg = {
        .miso_io_num = p->miso,
        .mosi_io_num = p->mosi,
        .sclk_io_num = p->sck,
        .quadhd_io_num = -1,
        .quadwp_io_num = -1,
        .max_transfer_sz = s_w * 40 * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = p->cs,
        .dc_gpio_num = p->dc,
        .spi_mode = 0,
        .pclk_hz = LCD_PIXEL_CLK_HZ,
        .trans_queue_depth = 10,
        .lcd_cmd_bits = LCD_CMD_BITS,
        .lcd_param_bits = LCD_PARAM_BITS,
        .on_color_trans_done = on_color_trans_done,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &s_io));

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = p->rst,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_ili9341(s_io, &panel_cfg, &s_panel));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    /* With RGB565 byte-swap applied in the flush callback, the ILI9341 on
     * the CYD renders colors correctly with INVON off. Turning it on here
     * produces the "photo-negative" look: yellow buttons instead of blue,
     * dark screen instead of light. */
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, false));
    if (p->is_portrait) {
        esp_lcd_panel_swap_xy(s_panel, false);
        esp_lcd_panel_mirror(s_panel, true, false);
    } else {
        /* Landscape with USB port on the left: rotate 90° CCW from the
         * portrait orientation above. */
        esp_lcd_panel_swap_xy(s_panel, true);
        esp_lcd_panel_mirror(s_panel, true, true);
    }
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));

    /* LVGL init */
    lv_init();

    s_lv_disp = lv_display_create(s_w, s_h);

    /* Force the light theme. Without this LVGL's managed-component default
     * leaves the screen in dark mode, so the white MicroPython look becomes
     * charcoal-grey on the hardware. */
    lv_theme_t *theme = lv_theme_default_init(s_lv_disp,
                                              lv_palette_main(LV_PALETTE_BLUE),
                                              lv_palette_main(LV_PALETTE_RED),
                                              false,  /* dark = false */
                                              LV_FONT_DEFAULT);
    lv_display_set_theme(s_lv_disp, theme);

    size_t buf_px = s_w * 40;
    lv_color_t *buf1 = heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_DMA);
    lv_color_t *buf2 = heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_DMA);
    if (!buf1 || !buf2) {
        ESP_LOGE(TAG, "OOM allocating LVGL draw buffers");
        return -1;
    }
    lv_display_set_buffers(s_lv_disp, buf1, buf2, buf_px * sizeof(lv_color_t),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(s_lv_disp, lv_flush_cb);
    lv_display_set_user_data(s_lv_disp, NULL);

    /* Hook the flush-done ISR to this specific display. */
    esp_lcd_panel_io_callbacks_t cbs = {
        .on_color_trans_done = on_color_trans_done,
    };
    esp_lcd_panel_io_register_event_callbacks(s_io, &cbs, s_lv_disp);

    /* Recursive so a task already holding the mutex (e.g. the LVGL timer
     * task during an event callback) can re-enter when gui_set_reflow_on()
     * is called from inside an event handler. */
    s_lv_mutex = xSemaphoreCreateRecursiveMutex();

    xTaskCreate(lv_tick_task, "lv_tick", 2048, NULL, 10, NULL);

    ESP_LOGI(TAG, "display ready %dx%d", s_w, s_h);
    return 0;
}

void display_start_loop(void) {
    xTaskCreate(lv_loop_task, "lv_loop", 8 * 1024, NULL, 3, NULL);
}
