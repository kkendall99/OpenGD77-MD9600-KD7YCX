#ifndef HOSTTEST_UIUTILITIES_H
#define HOSTTEST_UIUTILITIES_H
#include "main.h"
#include "user_interface/uiGlobals.h"
double latLongFixed32ToDouble(uint32_t fixedVal);
double latLongFixed24ToDouble(uint32_t fixedVal);
struct tm *gmtime_r_Custom(const time_t_custom *tim_p, struct tm *res);
#endif
