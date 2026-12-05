#ifndef HOSTTEST_TRX_H
#define HOSTTEST_TRX_H
#include "main.h"
#include "functions/settings.h"
#define RADIO_MODE_ANALOG  1
#define RADIO_MODE_DIGITAL 2
int trxGetMode(void);
extern volatile bool trxTransmissionEnabled;
extern volatile bool trxIsTransmitting;
#endif
