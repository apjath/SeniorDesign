#ifndef TELEMETRY_H
#define TELEMETRY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct sensor_reading {
    uint32_t sequence;
    int64_t uptime_ms;
    int32_t temperature_mc;
    int temperature_error;
    int32_t pin_mv;
    int32_t sensor_mv;
    int turbidity_error;
};

int32_t sensor_mv_from_pin(int32_t pin_mv);
bool turbidity_estimate(int32_t sensor_mv, int *ntu);
/* Returns byte count (including newline, excluding NUL), or a negative errno. */
int telemetry_format(const struct sensor_reading *r, char *buffer, size_t size);

#endif
