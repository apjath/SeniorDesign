#include "app_config.h"
#include "cellular.h"
#include "sensors.h"
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#ifndef CONFIG_TRUSTED_EXECUTION_NONSECURE
#error "Build for nrf9151dk/nrf9151/ns: the cellular modem requires the non-secure target"
#endif

int main(void)
{
    printk("\nBlueSense: DS18B20 P0.02 + SEN0189 A0/P0.14 + cellular TCP\n");
    printk("DK configuration required: VDD=3.3 V, VCOM0 connected, VCOM0 HWFC off\n");
    sensors_init();
    uint32_t sequence = 0;
    while (true) {
        int64_t start = k_uptime_get();
        struct sensor_reading reading = { .sequence = ++sequence, .uptime_ms = start };
        char message[TELEMETRY_MAX_SIZE];
        sensors_read(&reading);
        cellular_publish(&reading);
        if (telemetry_format(&reading, message, sizeof(message)) > 0) {
            printk("[SENSOR] %s", message);
        }
        int64_t remaining = SAMPLE_INTERVAL_MS - (k_uptime_get() - start);
        if (remaining > 0) {
            k_msleep((int32_t)remaining);
        }
    }
    return 0;
}
