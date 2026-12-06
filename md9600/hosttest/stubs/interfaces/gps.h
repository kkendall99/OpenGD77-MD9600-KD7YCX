#ifndef HOSTTEST_GPS_H
#define HOSTTEST_GPS_H
#include "main.h"
#define GPS_STATUS_HAS_FIX      (1 << 0)
#define GPS_STATUS_HAS_POSITION (1 << 1)
#define GPS_STATUS_HAS_SPEED    (1 << 4)
#define GPS_STATUS_HAS_TIME     (1 << 6)
#define GPS_SPEED_THRESHOLD_MIN 53U
typedef struct { uint32_t Status; double LatitudeHiRes; double LongitudeHiRes; time_t_custom Time; uint16_t SpeedInHundredthKn; uint16_t CourseInHundredthDeg; } gpsData_t;
void gpsDataInputStartStop(bool enable);
extern gpsData_t gpsData;
#endif
