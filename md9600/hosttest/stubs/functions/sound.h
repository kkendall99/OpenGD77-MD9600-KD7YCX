#ifndef HOSTTEST_SOUND_H
#define HOSTTEST_SOUND_H
#include "main.h"
#define WAV_BUFFER_SIZE 160
extern const int16_t MELODY_ACK_BEEP[];
extern const int16_t MELODY_NACK_BEEP[];
extern const int16_t MELODY_ERROR_BEEP[];
#define AUDIO_AMP_MODE_RF 0x02
uint8_t getAudioAmpStatus(void);
void soundSetMelody(const int16_t *melody);
bool soundMelodyIsPlaying(void);
void soundStartDMA(void);
#endif
