#include "telemetry.h"
#include "app_config.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>

int32_t sensor_mv_from_pin(int32_t pin_mv)
{
    return (int32_t)((int64_t)pin_mv * (R_TOP_OHMS + R_BOTTOM_OHMS) / R_BOTTOM_OHMS);
}

bool turbidity_estimate(int32_t sensor_mv, int *ntu)
{
    /* Preserve the working project's curve, but do not invent an NTU value
     * outside its useful range. This is an estimate, not a calibration. */
    if (sensor_mv < 2500 || sensor_mv > 4200) {
        return false;
    }
    float v = sensor_mv / 1000.0f;
    float result = -1120.4f * v * v + 5742.3f * v - 4352.9f;
    *ntu = result < 0 ? 0 : (int)result;
    return true;
}

int telemetry_format(const struct sensor_reading *r, char *buffer, size_t size)
{
    char temperature[24] = "null";
    char pin[24] = "null";
    char sensor[24] = "null";
    char ntu[24] = "null";
    int estimate;

    if (!r->temperature_error) {
        int64_t magnitude = r->temperature_mc;
        if (magnitude < 0) {
            magnitude = -magnitude;
        }
        snprintf(temperature, sizeof(temperature), "%s%" PRId64 ".%03" PRId64,
                 r->temperature_mc < 0 ? "-" : "", magnitude / 1000, magnitude % 1000);
    }
    if (!r->turbidity_error) {
        snprintf(pin, sizeof(pin), "%" PRId32, r->pin_mv);
        snprintf(sensor, sizeof(sensor), "%" PRId32, r->sensor_mv);
        if (turbidity_estimate(r->sensor_mv, &estimate)) {
            snprintf(ntu, sizeof(ntu), "%d", estimate);
        }
    }

    int len = snprintf(buffer, size,
        "{\"sequence\":%" PRIu32 ",\"uptime_ms\":%" PRId64
        ",\"temperature_c\":%s,\"temperature_error\":%d"
        ",\"turbidity_pin_mv\":%s,\"turbidity_sensor_mv\":%s"
        ",\"turbidity_ntu_estimate\":%s,\"turbidity_error\":%d}\n",
        r->sequence, r->uptime_ms, temperature, r->temperature_error,
        pin, sensor, ntu, r->turbidity_error);
    if (len < 0) {
        return -EIO;
    }
    return (size_t)len >= size ? -ENOSPC : len;
}
