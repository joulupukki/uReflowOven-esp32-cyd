#include "buzzer.h"

#include <string.h>

#include "driver/ledc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "rtttl.h"
#include "songs.h"

static const char *TAG = "buzzer";

#define BUZZ_TIMER      LEDC_TIMER_0
#define BUZZ_CHANNEL    LEDC_CHANNEL_0
#define BUZZ_MODE       LEDC_LOW_SPEED_MODE
#define BUZZ_RES        LEDC_TIMER_10_BIT   /* duty range 0..1023 */
#define BUZZ_DUTY       900                 /* matches volume=900 in py */

static int s_pin = -1;
static bool s_inited = false;
static QueueHandle_t s_queue = NULL;
static volatile bool s_mute_current = false;

static void tone_on(int freq_hz) {
    ledc_set_freq(BUZZ_MODE, BUZZ_TIMER, freq_hz);
    ledc_set_duty(BUZZ_MODE, BUZZ_CHANNEL, BUZZ_DUTY);
    ledc_update_duty(BUZZ_MODE, BUZZ_CHANNEL);
}

static void tone_off(void) {
    ledc_set_duty(BUZZ_MODE, BUZZ_CHANNEL, 0);
    ledc_update_duty(BUZZ_MODE, BUZZ_CHANNEL);
}

static void play_tone(double freq, double msec) {
    int on_ms = (int)(msec * 0.9);
    int off_ms = (int)(msec * 0.1);
    if (freq > 0.0) {
        tone_on((int)freq);
    } else {
        tone_off();
    }
    if (on_ms > 0) vTaskDelay(pdMS_TO_TICKS(on_ms));
    tone_off();
    if (off_ms > 0) vTaskDelay(pdMS_TO_TICKS(off_ms));
}

static void buzzer_task(void *arg) {
    (void)arg;
    char name[32];
    while (1) {
        if (xQueueReceive(s_queue, name, portMAX_DELAY) == pdTRUE) {
            const char *song = songs_find(name);
            if (!song) {
                ESP_LOGW(TAG, "song not found: %s", name);
                continue;
            }
            rtttl_t r;
            if (rtttl_init(&r, song) != 0) continue;
            s_mute_current = false;
            double f, ms;
            while (rtttl_next(&r, &f, &ms) == 0) {
                if (s_mute_current) {
                    tone_off();
                    break;
                }
                play_tone(f, ms);
            }
            tone_off();
            s_mute_current = false;
        }
    }
}

void buzzer_init(int pin) {
    if (s_inited) return;
    s_pin = pin;

    ledc_timer_config_t tcfg = {
        .speed_mode = BUZZ_MODE,
        .duty_resolution = BUZZ_RES,
        .timer_num = BUZZ_TIMER,
        .freq_hz = 440,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&tcfg);

    ledc_channel_config_t ccfg = {
        .gpio_num = pin,
        .speed_mode = BUZZ_MODE,
        .channel = BUZZ_CHANNEL,
        .timer_sel = BUZZ_TIMER,
        .duty = 0,
        .hpoint = 0,
        .intr_type = LEDC_INTR_DISABLE,
    };
    ledc_channel_config(&ccfg);

    s_queue = xQueueCreate(4, 32);
    xTaskCreate(buzzer_task, "buzzer", 4096, NULL, 4, NULL);
    s_inited = true;
}

void buzzer_activate(const char *song_name) {
    if (!s_inited || !song_name) return;
    char buf[32] = {0};
    strncpy(buf, song_name, sizeof(buf) - 1);
    /* Request the currently-playing tune to cut short, then enqueue the new one. */
    s_mute_current = true;
    xQueueSend(s_queue, buf, 0);
}
