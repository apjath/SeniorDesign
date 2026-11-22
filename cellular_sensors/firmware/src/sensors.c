#include "sensors.h"
#include "app_config.h"

#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/sys/printk.h>

static const struct adc_dt_spec adc_chan = ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 0);
static const struct device *const temp_dev = DEVICE_DT_GET(DT_NODELABEL(ds18b20));
static int16_t adc_raw;
static struct adc_sequence adc_seq = { .buffer = &adc_raw, .buffer_size = sizeof(adc_raw) };
static int adc_init_error;

void sensors_init(void)
{
    adc_init_error = -ENODEV;
    if (adc_is_ready_dt(&adc_chan)) {
        adc_init_error = adc_channel_setup_dt(&adc_chan);
        if (!adc_init_error) {
            adc_init_error = adc_sequence_init_dt(&adc_chan, &adc_seq);
        }
    }
    printk("[SENSOR] ADC init=%d; DS18B20 ready=%d\n",
           adc_init_error, device_is_ready(temp_dev));
}

void sensors_read(struct sensor_reading *r)
{
    /* Each sample starts fresh; a failed sensor never reuses an old value. */
    r->temperature_error = -ENODEV;
    if (device_is_ready(temp_dev)) {
        struct sensor_value val;
        r->temperature_error = sensor_sample_fetch(temp_dev);
        if (!r->temperature_error) {
            r->temperature_error = sensor_channel_get(temp_dev, SENSOR_CHAN_AMBIENT_TEMP, &val);
            if (!r->temperature_error) {
                r->temperature_mc = (int32_t)sensor_value_to_milli(&val);
            }
        }
    }

    r->turbidity_error = adc_init_error;
    if (adc_init_error) {
        return;
    }
    int32_t sum = 0;
    for (int i = 0; i < NUM_ADC_SAMPLES; ++i) {
        r->turbidity_error = adc_read_dt(&adc_chan, &adc_seq);
        if (r->turbidity_error) {
            return;
        }
        sum += adc_raw < 0 ? 0 : adc_raw;
    }
    r->pin_mv = sum / NUM_ADC_SAMPLES;
    r->turbidity_error = adc_raw_to_millivolts_dt(&adc_chan, &r->pin_mv);
    if (!r->turbidity_error) {
        r->sensor_mv = sensor_mv_from_pin(r->pin_mv);
    }
}
