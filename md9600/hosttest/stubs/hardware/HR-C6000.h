#ifndef HOSTTEST_HRC6000_H
#define HOSTTEST_HRC6000_H
#include "main.h"
#include "functions/trx.h"
#include "functions/ticks.h"
#include "functions/sound.h"
#include "interfaces/hr-c6000_spi.h"
// What aprs.c asks of the C6000 around a transmission.
void HRC6000SetMic(bool isOn);
void HRC6000ClearIsWakingState(void);
#endif
