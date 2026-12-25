#ifndef HOSTTEST_TRX_H
#define HOSTTEST_TRX_H
#include "main.h"
#include "functions/settings.h"
#define RADIO_MODE_ANALOG  1
#define RADIO_MODE_DIGITAL 2
int trxGetMode(void);
extern volatile bool trxTransmissionEnabled;
extern volatile bool trxIsTransmitting;
#define RSSI_NOISE_SAMPLE_PERIOD_PIT 25U
#define RADIO_DEVICE_PRIMARY         0
#define AT1846_VOICE_CHANNEL_MIC     0
void trxSetTX(void);
void trxActivateRx(bool critical);
void trxSetRxCSS(int device, uint16_t tone);
void trxSetTone1(int toneFreq);
void trxDTMFoff(bool enableMic);
void trxSelectVoiceChannel(uint8_t channel);
bool trxCheckFrequencyInAmateurBand(uint32_t frequency);
bool trxCheckAnalogSquelch(void);
uint8_t trxWatchSquelch(bool digital, uint8_t sql, uint32_t rxFreq);
void trxSquelchHoldGetDiag(uint8_t *floor, uint8_t *station, uint16_t *holds, uint16_t *dropouts, char *why, int16_t *drop);
#endif
