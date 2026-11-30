#include "telemetry.h"
#include "app_config.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    assert(sensor_mv_from_pin(1110) == 3552);
    assert(sensor_mv_from_pin(0) == 0);
    int ntu;
    assert(turbidity_estimate(3552, &ntu) && ntu >= 1906 && ntu <= 1908);
    assert(!turbidity_estimate(2208, &ntu));
    assert(!turbidity_estimate(4500, &ntu));
    struct sensor_reading r = {
        .sequence = 42, .uptime_ms = 1234567890123LL,
        .temperature_mc = 22562, .pin_mv = 1110, .sensor_mv = 3552,
    };
    char buffer[TELEMETRY_MAX_SIZE];
    int len = telemetry_format(&r, buffer, sizeof(buffer));
    assert(len > 0 && (size_t)len == strlen(buffer) && buffer[len-1] == '\n');
    assert(strstr(buffer, "\"temperature_c\":22.562"));
    assert(strstr(buffer, "\"uptime_ms\":1234567890123"));
    assert(strstr(buffer, "\"turbidity_sensor_mv\":3552"));
    fputs(buffer, stdout); /* The Python integration test sends this exact record. */
    r.temperature_mc = -62;
    assert(telemetry_format(&r, buffer, sizeof(buffer)) > 0);
    assert(strstr(buffer, "\"temperature_c\":-0.062"));
    r.temperature_mc = -55000;
    assert(telemetry_format(&r, buffer, sizeof(buffer)) > 0);
    assert(strstr(buffer, "\"temperature_c\":-55.000"));
    r.temperature_error = -19;
    r.turbidity_error = -5;
    assert(telemetry_format(&r, buffer, sizeof(buffer)) > 0);
    assert(strstr(buffer, "\"temperature_c\":null"));
    assert(strstr(buffer, "\"turbidity_sensor_mv\":null"));
    assert(strstr(buffer, "\"turbidity_ntu_estimate\":null"));
    assert(strstr(buffer, "\"temperature_error\":-19"));
    r.turbidity_error = 0;
    r.sensor_mv = 2208;
    assert(telemetry_format(&r, buffer, sizeof(buffer)) > 0);
    assert(strstr(buffer, "\"turbidity_sensor_mv\":2208"));
    assert(strstr(buffer, "\"turbidity_ntu_estimate\":null"));
    char short_buffer[8];
    assert(telemetry_format(&r, short_buffer, sizeof(short_buffer)) == -ENOSPC);
    assert(telemetry_format(&r, NULL, 0) == -ENOSPC);
    return 0;
}
