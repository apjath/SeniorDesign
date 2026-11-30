#ifndef SENSORS_H
#define SENSORS_H
#include "telemetry.h"
void sensors_init(void);
void sensors_read(struct sensor_reading *reading);
#endif
