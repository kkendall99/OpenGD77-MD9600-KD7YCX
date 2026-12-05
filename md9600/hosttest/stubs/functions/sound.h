#ifndef HOSTTEST_SOUND_H
#define HOSTTEST_SOUND_H
#include "main.h"
#define WAV_BUFFER_SIZE 160
extern const int16_t MELODY_ACK_BEEP[];
void soundSetMelody(const int16_t *melody);
void soundStartDMA(void);
#endif
