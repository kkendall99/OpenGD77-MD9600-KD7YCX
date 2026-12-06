#ifndef HOSTTEST_TICKS_H
#define HOSTTEST_TICKS_H
#include "main.h"
uint32_t ticksGetMillis(void);
typedef struct
{
	uint32_t start;
	uint32_t timeout;
} ticksTimer_t;
void ticksTimerStart(ticksTimer_t *timer, uint32_t timeout);
bool ticksTimerHasExpired(ticksTimer_t *timer);
void ticksTimerReset(ticksTimer_t *timer);
#endif
