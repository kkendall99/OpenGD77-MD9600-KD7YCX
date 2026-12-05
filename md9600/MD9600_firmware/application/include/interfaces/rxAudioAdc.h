/*
 * Copyright (C) 2026 TA8BMO
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * MD-9600 port of the FM receive audio capture. The method, and the code it is
 * derived from, are TA8BMO's (fiveToneDecode.c in the MD-UV380 firmware).
 *
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
 *    in the documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * 4. Use of this source code or binary releases for commercial purposes is strictly forbidden. This includes, without limitation,
 *    incorporation in a commercial product or incorporation into a product or project which allows commercial use.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
 * USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */

#ifndef _OPENGD77_RX_AUDIO_ADC_H_
#define _OPENGD77_RX_AUDIO_ADC_H_

#include "main.h"

// Receive audio straight from the receiver, through the processor's own ADC.
// See rxAudioAdc.c for the wiring this relies on.

#define RX_AUDIO_ADC_BLOCK 160 // samples per callback: 20ms at 8kHz

// Called from the DMA interrupt with one block of raw conversions: 12 bits,
// right aligned, the DC level of the pin still on them.
typedef void (*rxAudioAdcCallback_t)(const uint16_t *raw, int count);

// Starts sampling at 8kHz. Returns false if the hardware would not start.
bool rxAudioAdcStart(rxAudioAdcCallback_t callback);
void rxAudioAdcStop(void);
bool rxAudioAdcIsRunning(void);

// True if the converter overran or the DMA reported an error since the start.
// The capture is then stuck and has to be stopped and started again.
bool rxAudioAdcHasFault(void);

#endif /* _OPENGD77_RX_AUDIO_ADC_H_ */
