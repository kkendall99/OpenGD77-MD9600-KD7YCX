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
// What pcTx.c asks after a DMR over the transmit screen ended by itself.
enum WakingMode { WAKING_MODE_NONE, WAKING_MODE_WAITING, WAKING_MODE_AWAKEN, WAKING_MODE_FAILED };
int HRC6000GetIsWakingState(void);
// What dmrData.c asks before sending: a station talking on the slot.
bool HRC6000VoiceIsRecent(void);
#endif
