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

#ifndef _OPENGD77_FM_AUDIO_TAP_H_
#define _OPENGD77_FM_AUDIO_TAP_H_

#include "main.h"

#define FM_TAP_BLOCK_SAMPLES 160 // what the decoders are handed at a time: 20ms at 8kHz

// The two ways this radio has of getting at the received audio. See fmAudioTap.c.
typedef enum
{
	FM_TAP_ROUTE_ADC = 0, // the receiver's audio on PC3, through the processor's ADC
	FM_TAP_ROUTE_CODEC,   // the HR-C6000 codec over I2S, as on the MD-UV380
	FM_TAP_ROUTE_COUNT
} fmAudioTapRoute_t;

// Which of them the decoders listen to. Auto works it out; the other two are
// for the diagnostics page and go back to Auto at power-on.
typedef enum
{
	FM_TAP_SOURCE_AUTO = 0,
	FM_TAP_SOURCE_ADC,
	FM_TAP_SOURCE_CODEC,
	FM_TAP_SOURCE_COUNT
} fmAudioTapSource_t;

// What the C6000 codec is asked to digitise. RX is the one that matters; the
// others exist to find out how this radio is wired, from the diagnostics page,
// and are never kept: the choice goes back to RX at power-on.
typedef enum
{
	FM_TAP_INPUT_RX = 0, // microphone off its input: what the MD-UV380 method uses
	FM_TAP_INPUT_MIC,    // microphone on: proves the codec-to-MCU path on its own
	FM_TAP_INPUT_BIT5,   // microphone off, codec register bit 5 set (undocumented)
	FM_TAP_INPUT_BIT4,   // microphone off, codec register bit 4 set (undocumented)
	FM_TAP_INPUT_COUNT
} fmAudioTapInput_t;

typedef struct
{
	// The codec route.
	bool     running;        // the codec capture is running right now
	bool     clockSeen;      // the C6000 was clocking I2S the last time it was checked
	bool     haveCodecReg;   // the two fields below have been read at least once
	uint8_t  codecRegFound;  // page 0x04 register 0xE0 as it was found
	uint8_t  codecRegSet;    // and as the capture set it
	uint16_t levelL;         // left channel, mean of |sample - DC| over the last 100ms
	uint16_t peakL;          // left channel, largest |sample - DC| in the same 100ms
	uint16_t peakR;          // right channel, largest |sample| (the C6000 is not expected to use it)
	int16_t  dcL;            // left channel DC offset
	uint32_t blocks;         // 20ms blocks captured since power-on
	uint32_t startFailures;  // times the I2S clock did not come up

	// The ADC route. Level and peak are on the same 16-bit scale as the codec's.
	bool     adcRunning;
	uint16_t adcLevel;
	uint16_t adcPeak;
	uint16_t adcDc;          // the DC level of the pin, as the converter reads it: 0..4095
	uint32_t adcBlocks;
	uint32_t adcFaults;      // times the converter had to be restarted

	// Which one the decoders are listening to.
	fmAudioTapSource_t source;  // as chosen
	fmAudioTapRoute_t  primary; // as it is right now
	bool     proven;            // something has been decoded from it
	uint32_t switches;          // times Auto changed its mind
} fmAudioTapStatus_t;

// Called once per pass of the main application loop with the FM squelch state.
// Captures the received audio while a signal is being received in FM, and
// stops otherwise.
void fmAudioTapTick(bool hasSignal);

// Stops the capture at once, instead of on the next pass. Called before the
// transmitter is keyed by code that then blocks the main loop (an APRS message).
void fmAudioTapRelease(void);

void fmAudioTapGetStatus(fmAudioTapStatus_t *status);

// A decoder calls this (from the main loop) when it has decoded something for
// certain: a packet with a good checksum, a selective call, a DTMF sequence.
// The route that carried it is then the one to stay on.
void fmAudioTapNoteDecode(void);

void fmAudioTapSetSource(fmAudioTapSource_t source);
fmAudioTapSource_t fmAudioTapGetSource(void);

// Diagnostics only. Force keeps the capture running with the squelch closed.
void fmAudioTapSetInput(fmAudioTapInput_t input);
fmAudioTapInput_t fmAudioTapGetInput(void);
void fmAudioTapSetForce(bool force);
bool fmAudioTapGetForce(void);

#endif /* _OPENGD77_FM_AUDIO_TAP_H_ */
