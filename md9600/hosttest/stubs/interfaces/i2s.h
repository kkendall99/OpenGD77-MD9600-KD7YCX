#ifndef HOSTTEST_I2S_H
#define HOSTTEST_I2S_H
#include "main.h"
#define NUM_I2S_BUFFERS 2
#ifndef WAV_BUFFER_SIZE
#define WAV_BUFFER_SIZE 160
#endif
extern uint16_t i2s_Tx_Buffer[NUM_I2S_BUFFERS][2][WAV_BUFFER_SIZE];
extern uint16_t i2s_Rx_Buffer[NUM_I2S_BUFFERS][2][WAV_BUFFER_SIZE];
extern volatile bool isSending;
extern volatile bool isReceiving;
void I2STerminateTransfers(void);
extern void (*i2sRxTapCallback)(uint32_t bufNum);
#endif
