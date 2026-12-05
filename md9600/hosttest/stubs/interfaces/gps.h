#ifndef HOSTTEST_GPS_H
#define HOSTTEST_GPS_H
#include "main.h"
#define GPS_STATUS_HAS_FIX (1 << 0)
typedef struct { uint32_t Status; double LatitudeHiRes; double LongitudeHiRes; time_t_custom Time; } gpsData_t;
extern gpsData_t gpsData;
#endif
