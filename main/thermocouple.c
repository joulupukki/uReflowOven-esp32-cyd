#include "thermocouple.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "tc";

/* Mock parameters. A first-order thermal model can't match both the
 * aggressive early ramp (25 -> 100 in 30s) and the gentler soak plateau of
 * a real reflow profile with a single tau; these values are the best
 * compromise for a credible end-to-end Sn63/Pb37 demo:
 *   - TAU_HEAT 80s lets the mock climb fast enough in preheat to keep up
 *     with the profile, with a small overshoot.
 *   - MAX 280 C gives headroom so PID can drive through the reflow peak
 *     (235 C) without the first-order ceiling clamping it.
 *   - TAU_COOL 250s reflects the door-open cool-down rate of a small oven
 *     so the cooling tail tracks the profile's descent. */
#define MOCK_AMBIENT   25.0
#define MOCK_MAX       280.0
#define MOCK_TAU_HEAT  80.0
#define MOCK_TAU_COOL  250.0

static spi_device_handle_t s_spi = NULL;
static int s_cs_pin = -1;
static spi_host_device_t s_host = HSPI_HOST;
static sensor_type_t s_type = SENSOR_MOCK;
static bool s_spi_ready = false;

static int64_t now_us(void) { return esp_timer_get_time(); }

const char *thermocouple_status_str(tc_status_t s) {
    switch (s) {
        case TC_OK: return "OK";
        case TC_ERR_NC: return "NC";
        case TC_ERR_GND: return "X_GND";
        case TC_ERR_PWR: return "X_PWR";
        case TC_ERR_FAULT: return "ERR";
        case TC_ERR_BUS: return "BUS";
        default: return "?";
    }
}

static esp_err_t init_spi(const app_config_t *cfg) {
    s_cs_pin = cfg->sensor_pins.cs;

    gpio_reset_pin(s_cs_pin);
    gpio_set_direction(s_cs_pin, GPIO_MODE_OUTPUT);
    gpio_set_level(s_cs_pin, 1);

    /* Use HSPI for sensor bus (independent from TFT VSPI). */
    spi_bus_config_t buscfg = {
        .miso_io_num = cfg->sensor_pins.miso,
        .mosi_io_num = cfg->sensor_pins.mosi,
        .sclk_io_num = cfg->sensor_pins.sck,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 32,
    };
    s_host = HSPI_HOST;
    esp_err_t err = spi_bus_initialize(s_host, &buscfg, SPI_DMA_DISABLED);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "spi_bus_initialize failed: %d", err);
        return err;
    }

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 1 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = -1, /* manual CS */
        .queue_size = 1,
        .flags = SPI_DEVICE_HALFDUPLEX,
    };
    err = spi_bus_add_device(s_host, &devcfg, &s_spi);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_add_device failed: %d", err);
        return err;
    }
    s_spi_ready = true;
    return ESP_OK;
}

static esp_err_t spi_read_bytes(uint8_t *buf, size_t n) {
    if (!s_spi_ready) return ESP_FAIL;
    spi_transaction_t t = {
        .length = 0,
        .rxlength = n * 8,
        .rx_buffer = buf,
    };
    gpio_set_level(s_cs_pin, 0);
    /* tiny settling time */
    esp_rom_delay_us(1);
    esp_err_t err = spi_device_polling_transmit(s_spi, &t);
    gpio_set_level(s_cs_pin, 1);
    return err;
}

int thermocouple_init(thermocouple_t *tc, const app_config_t *cfg) {
    memset(tc, 0, sizeof(*tc));
    tc->type = cfg->sensor_type;
    tc->offset = cfg->sensor_offset;
    double hz = cfg->sampling_hz > 0 ? cfg->sampling_hz : 5.0;
    tc->cache_us = (int)(1000000.0 / hz);
    tc->last_status = TC_OK;
    tc->mock_temp = MOCK_AMBIENT;
    tc->mock_last_update_us = now_us();
    s_type = tc->type;

    if (tc->type == SENSOR_MOCK) {
        return 0;
    }
    if (init_spi(cfg) != ESP_OK) {
        return -1;
    }
    return 0;
}

static double read_max31855(thermocouple_t *tc) {
    uint8_t data[4] = {0};
    if (spi_read_bytes(data, 4) != ESP_OK) {
        tc->last_status = TC_ERR_BUS;
        return tc->last_reading;
    }
    /* All-zero or all-0xFF means no connection. */
    if ((data[0] | data[1] | data[2] | data[3]) == 0) {
        tc->last_status = TC_ERR_NC;
        return tc->last_reading;
    }
    if (data[0] == 0xFF && data[1] == 0xFF && data[2] == 0xFF && data[3] == 0xFF) {
        tc->last_status = TC_ERR_NC;
        return tc->last_reading;
    }
    if (data[3] & 0x01) { tc->last_status = TC_ERR_NC;  return tc->last_reading; }
    if (data[3] & 0x02) { tc->last_status = TC_ERR_GND; return tc->last_reading; }
    if (data[3] & 0x04) { tc->last_status = TC_ERR_PWR; return tc->last_reading; }
    if (data[1] & 0x01) { tc->last_status = TC_ERR_FAULT; return tc->last_reading; }

    int16_t raw = ((int16_t)data[0] << 8) | data[1];
    raw >>= 2;                /* 14-bit signed thermocouple value */
    double temp = raw * 0.25 + tc->offset;
    tc->last_status = TC_OK;
    tc->last_reading = temp;
    tc->last_read_us = now_us();
    return temp;
}

static double read_max6675(thermocouple_t *tc) {
    uint8_t data[2] = {0};
    if (spi_read_bytes(data, 2) != ESP_OK) {
        tc->last_status = TC_ERR_BUS;
        return tc->last_reading;
    }
    if (data[1] & 0x04) {
        tc->last_status = TC_ERR_NC;
        return tc->last_reading;
    }
    uint16_t raw = ((uint16_t)data[0] << 8) | data[1];
    raw >>= 3;
    double temp = raw * 0.25 + tc->offset;
    tc->last_status = TC_OK;
    tc->last_reading = temp;
    tc->last_read_us = now_us();
    return temp;
}

static double read_mock(thermocouple_t *tc) {
    int64_t n = now_us();
    double dt = (n - tc->mock_last_update_us) / 1000000.0;
    tc->mock_last_update_us = n;
    double target, tau;
    if (tc->heater_active) { target = MOCK_MAX; tau = MOCK_TAU_HEAT; }
    else                   { target = MOCK_AMBIENT; tau = MOCK_TAU_COOL; }
    if (dt > 0) {
        tc->mock_temp += (target - tc->mock_temp) * (dt / tau);
    }
    tc->last_status = TC_OK;
    tc->last_reading = tc->mock_temp + tc->offset;
    tc->last_read_us = n;
    return tc->last_reading;
}

double thermocouple_read(thermocouple_t *tc) {
    switch (tc->type) {
        case SENSOR_MAX6675:  return read_max6675(tc);
        case SENSOR_MOCK:     return read_mock(tc);
        case SENSOR_MAX31855:
        default:              return read_max31855(tc);
    }
}

double thermocouple_get(thermocouple_t *tc) {
    int64_t dt = now_us() - tc->last_read_us;
    if (dt >= 0 && dt < tc->cache_us) {
        return tc->last_reading;
    }
    return thermocouple_read(tc);
}

void thermocouple_set_offset(thermocouple_t *tc, double offset) { tc->offset = offset; }
double thermocouple_get_offset(const thermocouple_t *tc) { return tc->offset; }

void thermocouple_notify_heater(thermocouple_t *tc, bool on) {
    if (tc->type != SENSOR_MOCK) return;
    if (tc->heater_active != on) {
        ESP_LOGI(TAG, "[mock] heater -> %s temp=%.1f",
                 on ? "ON" : "OFF", tc->mock_temp);
    }
    tc->heater_active = on;
}
