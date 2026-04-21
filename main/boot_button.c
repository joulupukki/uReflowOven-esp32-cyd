#include "boot_button.h"

#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static int s_pin = 0;
static boot_button_cb_t s_single = NULL;
static boot_button_cb_t s_double = NULL;
static boot_button_cb_t s_long = NULL;

#define DEBOUNCE_MS 20
#define DOUBLE_GAP_MS 300
#define LONG_MS 750
#define POLL_MS 10

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static bool pressed(void) {
    return gpio_get_level(s_pin) == 0;
}

static void safe_call(boot_button_cb_t cb) {
    if (cb) cb();
}

static void button_task(void *arg) {
    (void)arg;
    int64_t pending = -1;
    while (1) {
        if (pressed()) {
            int64_t t0 = now_ms();
            bool long_fired = false;
            while (pressed()) {
                int64_t held = now_ms() - t0;
                if (!long_fired && held >= LONG_MS) {
                    safe_call(s_long);
                    long_fired = true;
                }
                vTaskDelay(pdMS_TO_TICKS(15));
            }
            vTaskDelay(pdMS_TO_TICKS(DEBOUNCE_MS));

            if (long_fired) {
                pending = -1;
                continue;
            }

            int64_t now = now_ms();
            if (pending >= 0 && (now - pending) <= DOUBLE_GAP_MS) {
                safe_call(s_double);
                pending = -1;
            } else {
                pending = now;
            }
        } else {
            if (pending >= 0 && (now_ms() - pending) > DOUBLE_GAP_MS) {
                safe_call(s_single);
                pending = -1;
            }
            vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        }
    }
}

void boot_button_start(int pin,
                       boot_button_cb_t on_single,
                       boot_button_cb_t on_double,
                       boot_button_cb_t on_long) {
    s_pin = pin;
    s_single = on_single;
    s_double = on_double;
    s_long = on_long;

    gpio_config_t io = {
        .pin_bit_mask = 1ULL << pin,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);

    xTaskCreate(button_task, "btn", 3072, NULL, 5, NULL);
}
