#include "config.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "cJSON.h"
#include "esp_log.h"

static const char *TAG = "config";
static const char *CFG_PATH = "/spiffs/config.json";

static void copy_str(char *dst, size_t dst_sz, const cJSON *node) {
    if (node && cJSON_IsString(node) && node->valuestring) {
        strncpy(dst, node->valuestring, dst_sz - 1);
        dst[dst_sz - 1] = '\0';
    }
}

static int get_int(const cJSON *node, int fallback) {
    if (node && cJSON_IsNumber(node)) return (int)node->valuedouble;
    return fallback;
}

static double get_num(const cJSON *node, double fallback) {
    if (node && cJSON_IsNumber(node)) return node->valuedouble;
    return fallback;
}

static bool get_bool(const cJSON *node, bool fallback) {
    if (node && cJSON_IsBool(node)) return cJSON_IsTrue(node);
    return fallback;
}

int config_load(app_config_t *out) {
    if (!out) return -1;
    memset(out, 0, sizeof(*out));

    FILE *f = fopen(CFG_PATH, "r");
    if (!f) {
        ESP_LOGE(TAG, "Could not open %s", CFG_PATH);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 16384) {
        fclose(f);
        return -1;
    }
    char *buf = (char *)malloc(sz + 1);
    if (!buf) { fclose(f); return -1; }
    fread(buf, 1, sz, f);
    buf[sz] = '\0';
    fclose(f);

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        ESP_LOGE(TAG, "Bad JSON in %s", CFG_PATH);
        return -1;
    }

    copy_str(out->title, sizeof(out->title), cJSON_GetObjectItem(root, "title"));
    copy_str(out->default_alloy, sizeof(out->default_alloy), cJSON_GetObjectItem(root, "default_alloy"));
    copy_str(out->touch_cali_file, sizeof(out->touch_cali_file), cJSON_GetObjectItem(root, "touch_cali_file"));

    cJSON *hp = cJSON_GetObjectItem(root, "heater_pins");
    out->heater_pins.heater = get_int(cJSON_GetObjectItem(hp, "heater"), 21);
    out->heater_pins.heater_active_low = get_bool(cJSON_GetObjectItem(hp, "heater_active_low"), false);

    cJSON *tp = cJSON_GetObjectItem(root, "tft_pins");
    out->tft_pins.miso = get_int(cJSON_GetObjectItem(tp, "miso"), 12);
    out->tft_pins.mosi = get_int(cJSON_GetObjectItem(tp, "mosi"), 13);
    out->tft_pins.sck = get_int(cJSON_GetObjectItem(tp, "sck"), 14);
    out->tft_pins.cs = get_int(cJSON_GetObjectItem(tp, "cs"), 15);
    out->tft_pins.dc = get_int(cJSON_GetObjectItem(tp, "dc"), 2);
    out->tft_pins.rst = get_int(cJSON_GetObjectItem(tp, "rst"), -1);
    out->tft_pins.acc = get_int(cJSON_GetObjectItem(tp, "acc"), -1);
    out->tft_pins.led = get_int(cJSON_GetObjectItem(tp, "led"), -1);
    out->tft_pins.acc_active_low = get_bool(cJSON_GetObjectItem(tp, "acc_active_low"), false);
    out->tft_pins.led_active_low = get_bool(cJSON_GetObjectItem(tp, "led_active_low"), false);
    out->tft_pins.is_portrait = get_bool(cJSON_GetObjectItem(tp, "is_portrait"), true);

    cJSON *touch = cJSON_GetObjectItem(root, "touch_pins");
    out->touch_pins.miso = get_int(cJSON_GetObjectItem(touch, "miso"), 39);
    out->touch_pins.mosi = get_int(cJSON_GetObjectItem(touch, "mosi"), 32);
    out->touch_pins.sck = get_int(cJSON_GetObjectItem(touch, "sck"), 25);
    out->touch_pins.cs = get_int(cJSON_GetObjectItem(touch, "cs"), 33);
    out->touch_pins.interrupt = get_int(cJSON_GetObjectItem(touch, "interrupt"), 36);

    cJSON *sp = cJSON_GetObjectItem(root, "sensor_pins");
    out->sensor_pins.hwspi = get_int(cJSON_GetObjectItem(sp, "hwspi"), 0);
    out->sensor_pins.cs = get_int(cJSON_GetObjectItem(sp, "cs"), 22);
    out->sensor_pins.miso = get_int(cJSON_GetObjectItem(sp, "miso"), 35);
    out->sensor_pins.sck = get_int(cJSON_GetObjectItem(sp, "sck"), 27);
    out->sensor_pins.mosi = get_int(cJSON_GetObjectItem(sp, "mosi"), 23);

    out->buzzer_pin = get_int(cJSON_GetObjectItem(root, "buzzer_pin"), 26);

    const cJSON *stype = cJSON_GetObjectItem(root, "sensor_type");
    if (stype && cJSON_IsString(stype) && stype->valuestring) {
        if (strcmp(stype->valuestring, "MAX6675") == 0) out->sensor_type = SENSOR_MAX6675;
        else if (strcmp(stype->valuestring, "MOCK") == 0) out->sensor_type = SENSOR_MOCK;
        else out->sensor_type = SENSOR_MAX31855;
    } else {
        out->sensor_type = SENSOR_MAX31855;
    }

    out->sensor_offset = get_num(cJSON_GetObjectItem(root, "sensor_offset"), 0.0);
    out->sampling_hz = get_num(cJSON_GetObjectItem(root, "sampling_hz"), 5.0);
    out->display_refresh_hz = get_num(cJSON_GetObjectItem(root, "display_refresh_hz"), 2.5);

    cJSON *pid = cJSON_GetObjectItem(root, "pid");
    out->pid.kp = get_num(cJSON_GetObjectItem(pid, "kp"), 0.1);
    out->pid.ki = get_num(cJSON_GetObjectItem(pid, "ki"), 0.03);
    out->pid.kd = get_num(cJSON_GetObjectItem(pid, "kd"), 300.0);

    cJSON *adv = cJSON_GetObjectItem(root, "advanced_temp_tuning");
    out->advanced.preheat_until = get_num(cJSON_GetObjectItem(adv, "preheat_until"), 75);
    out->advanced.previsioning = get_num(cJSON_GetObjectItem(adv, "previsioning"), 0);
    out->advanced.overshoot_comp = get_num(cJSON_GetObjectItem(adv, "overshoot_comp"), 0);

    cJSON_Delete(root);
    return 0;
}

int config_save(const app_config_t *cfg) {
    if (!cfg) return -1;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "touch_cali_file", cfg->touch_cali_file);
    cJSON_AddStringToObject(root, "default_alloy", cfg->default_alloy);
    cJSON_AddStringToObject(root, "title", cfg->title);

    cJSON *hp = cJSON_AddObjectToObject(root, "heater_pins");
    cJSON_AddNumberToObject(hp, "heater", cfg->heater_pins.heater);
    cJSON_AddBoolToObject(hp, "heater_active_low", cfg->heater_pins.heater_active_low);

    cJSON *tp = cJSON_AddObjectToObject(root, "tft_pins");
    cJSON_AddNumberToObject(tp, "miso", cfg->tft_pins.miso);
    cJSON_AddNumberToObject(tp, "mosi", cfg->tft_pins.mosi);
    cJSON_AddNumberToObject(tp, "sck", cfg->tft_pins.sck);
    cJSON_AddNumberToObject(tp, "cs", cfg->tft_pins.cs);
    cJSON_AddNumberToObject(tp, "dc", cfg->tft_pins.dc);
    cJSON_AddNumberToObject(tp, "rst", cfg->tft_pins.rst);
    cJSON_AddNumberToObject(tp, "acc", cfg->tft_pins.acc);
    cJSON_AddNumberToObject(tp, "led", cfg->tft_pins.led);
    cJSON_AddBoolToObject(tp, "acc_active_low", cfg->tft_pins.acc_active_low);
    cJSON_AddBoolToObject(tp, "led_active_low", cfg->tft_pins.led_active_low);
    cJSON_AddBoolToObject(tp, "is_portrait", cfg->tft_pins.is_portrait);

    cJSON *touch = cJSON_AddObjectToObject(root, "touch_pins");
    cJSON_AddNumberToObject(touch, "miso", cfg->touch_pins.miso);
    cJSON_AddNumberToObject(touch, "mosi", cfg->touch_pins.mosi);
    cJSON_AddNumberToObject(touch, "sck", cfg->touch_pins.sck);
    cJSON_AddNumberToObject(touch, "cs", cfg->touch_pins.cs);
    cJSON_AddNumberToObject(touch, "interrupt", cfg->touch_pins.interrupt);

    cJSON_AddNumberToObject(root, "buzzer_pin", cfg->buzzer_pin);

    const char *stype = "MAX31855";
    if (cfg->sensor_type == SENSOR_MAX6675) stype = "MAX6675";
    else if (cfg->sensor_type == SENSOR_MOCK) stype = "MOCK";
    cJSON_AddStringToObject(root, "sensor_type", stype);
    cJSON_AddNumberToObject(root, "sensor_offset", cfg->sensor_offset);

    cJSON *sp = cJSON_AddObjectToObject(root, "sensor_pins");
    cJSON_AddNumberToObject(sp, "hwspi", cfg->sensor_pins.hwspi);
    cJSON_AddNumberToObject(sp, "cs", cfg->sensor_pins.cs);
    cJSON_AddNumberToObject(sp, "miso", cfg->sensor_pins.miso);
    cJSON_AddNumberToObject(sp, "sck", cfg->sensor_pins.sck);
    cJSON_AddNumberToObject(sp, "mosi", cfg->sensor_pins.mosi);

    cJSON_AddNumberToObject(root, "sampling_hz", cfg->sampling_hz);
    cJSON_AddNumberToObject(root, "display_refresh_hz", cfg->display_refresh_hz);

    cJSON *pid = cJSON_AddObjectToObject(root, "pid");
    cJSON_AddNumberToObject(pid, "kp", cfg->pid.kp);
    cJSON_AddNumberToObject(pid, "ki", cfg->pid.ki);
    cJSON_AddNumberToObject(pid, "kd", cfg->pid.kd);

    cJSON *adv = cJSON_AddObjectToObject(root, "advanced_temp_tuning");
    cJSON_AddNumberToObject(adv, "preheat_until", cfg->advanced.preheat_until);
    cJSON_AddNumberToObject(adv, "previsioning", cfg->advanced.previsioning);
    cJSON_AddNumberToObject(adv, "overshoot_comp", cfg->advanced.overshoot_comp);

    char *txt = cJSON_Print(root);
    cJSON_Delete(root);
    if (!txt) return -1;

    FILE *f = fopen(CFG_PATH, "w");
    if (!f) { free(txt); return -1; }
    fputs(txt, f);
    fclose(f);
    free(txt);
    return 0;
}
