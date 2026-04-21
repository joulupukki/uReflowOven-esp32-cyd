#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TC_OK = 0,
    TC_ERR_NC = 1,        /* not connected */
    TC_ERR_GND = 2,       /* short to GND */
    TC_ERR_PWR = 3,       /* short to VCC */
    TC_ERR_FAULT = 4,     /* generic fault bit */
    TC_ERR_BUS = 5,       /* SPI / comm failure */
} tc_status_t;

typedef struct {
    sensor_type_t type;
    double offset;
    double last_reading;
    int64_t last_read_us;
    int cache_us;
    tc_status_t last_status;
    bool heater_active;
    /* Mock only */
    double mock_temp;
    int64_t mock_last_update_us;
} thermocouple_t;

int thermocouple_init(thermocouple_t *tc, const app_config_t *cfg);

/** Force a read now; writes status to tc->last_status. Returns the temp (C). */
double thermocouple_read(thermocouple_t *tc);

/** Returns cached value if within cache window; else re-reads. */
double thermocouple_get(thermocouple_t *tc);

void thermocouple_set_offset(thermocouple_t *tc, double offset);
double thermocouple_get_offset(const thermocouple_t *tc);

/** For MOCK sensor: tell it whether the heater is currently energized. */
void thermocouple_notify_heater(thermocouple_t *tc, bool on);

/** Human-readable error string for a non-zero status. */
const char *thermocouple_status_str(tc_status_t s);

#ifdef __cplusplus
}
#endif
