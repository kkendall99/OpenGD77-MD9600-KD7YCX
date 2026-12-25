/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The PC's sound on the air: see pcTx.c.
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

#ifndef _OPENGD77_PC_TX_H_
#define _OPENGD77_PC_TX_H_

#include "main.h"

#define PC_TX_FRAME_SAMPLES  160U // 20ms at 8000 samples a second, one byte a sample, mu-law: as the radio's own sound goes the other way
#define PC_TX_HEADER_SIZE    2U   // a frame's number, then what kind of samples follow
#define PC_TX_FRAME_SIZE     (PC_TX_HEADER_SIZE + PC_TX_FRAME_SAMPLES)
#define PC_TX_KIND_MULAW     0x00U // the only kind so far

// The carriers the beep pin can be driven at: 72MHz / top, a new sample every
// `periods` periods. top x periods is 9000 for each, so there are always 8000
// samples a second. PTT always uses PC_TX_CARRIER_DEFAULT, 64kHz, with which
// a WAV file from the companion went out perfectly (user, 7 December 2026);
// the others are for the FM TX Test page.
#define PC_TX_CARRIER_32K     0U   // top 2250, 4 periods
#define PC_TX_CARRIER_64K     1U   // top 1125, 8 periods: proven on the air
#define PC_TX_CARRIER_144K    2U   // top 500, 18 periods
#define PC_TX_CARRIER_288K    3U   // top 250, 36 periods: near the 328kHz OpenRTX uses on this route on TYT's handhelds
#define PC_TX_CARRIERS        4U
#define PC_TX_CARRIER_DEFAULT PC_TX_CARRIER_64K

// The test page's tones (pcTxTestTone()).
#define PC_TX_TONE_OFF        0U
#define PC_TX_TONE_SINE       1U   // 1kHz at 80%
#define PC_TX_TONE_SQUARE     2U   // 1kHz, the widths at their ends: as near a plain square wave as the PWM makes

// What became of one transmission of the PC's, for the companion's Details.
typedef struct
{
	uint32_t frames;  // taken into the ring
	uint32_t lost;    // thrown away when they came: no room, or not whole
	uint32_t missed;  // never came: steps in the frames' numbers
	uint32_t gaps;    // times the ring ran dry while still keyed (heard as a break)
	uint32_t skips;   // times more than 400ms waited and was skipped
	uint16_t khz;     // the carrier
} pcTxReport_t;

// Interrupt context, from the KISS link's receiver (aprsKiss.c): a frame of the
// PC's sound (KISS command 8) has begun, one byte of it (counted from 0, the
// frame's number), and its end with the number of bytes it had. A frame is
// kept only whole, only while the PC has the radio keyed, and only when there
// is room for all of it.
void pcTxFrameBegin(void);
void pcTxFrameByte(uint16_t index, uint8_t b);
void pcTxFrameEnd(uint16_t count);

// Main loop, the companion's PTT on: NULL when the PTT is taken (the radio's
// transmit screen keys it on the next pass) or already was, otherwise why not.
// PTT off: the sound that has come is played to its end, then the PTT is let
// go and the radio unkeys. sending is true while a packet from the PC waits or
// goes out.
const char *pcTxOn(bool sending);
void pcTxOff(void);

// True from the PC's PTT on until the radio has unkeyed again.
bool pcTxIsOn(void);

// Main loop, every pass (from aprsKissTick()). Unkeys when the sound has played
// out, and ends a transmission the PC has left on: no sound for a second and a
// half, the channel's time-out timer (five minutes when it has none), the end
// of the companion's session (sessionOn false).
void pcTxTick(uint32_t now, bool sessionOn);

// Main loop: why the radio ended a transmission of the PC's by itself, once,
// for the companion to be told ("time out", "no sound", "radio", "not keyed",
// and on DMR "no repeater"); NULL when
// there is nothing to tell. Not set when the PC's own PTT off ended it.
const char *pcTxTakeEnded(void);

// Main loop, right after the keys and buttons have been read. touched: a key,
// button or the knob has just been pressed or turned; held: one is still
// down. The first touch of the radio itself ends a transmission of the PC's.
// True while what was read must be thrown away: while the PC has the radio
// keyed, and after a touch that ended it until everything has been let go,
// so that the touch does nothing else (the PTT that ended it does not key the
// radio again).
bool pcTxRadioTouched(bool touched, bool held);

// The crossband repeater's transmissions (crossband.c), keyed and fed as the
// PC's are, on FM, with what the receiver of the other band hears. Main loop:
// on (NULL, or why not), the input gone (the newest `forget` samples are noise
// and are thrown away; the transmitter stays on), there again, let go once
// what has come has played, let go at once, whether one is going, and why the
// last ended by itself ("time out", "not keyed", "radio"; NULL: it was let go).
// pcTxRelaySamples() is for the receive audio's interrupt.
const char *pcTxRelayOn(void);
void pcTxRelayPause(uint32_t forget);
void pcTxRelayResume(void);
void pcTxRelayOff(void);
void pcTxRelayCut(void);
bool pcTxRelayIsOn(void);
const char *pcTxRelayWhy(void);
void pcTxRelaySamples(const int16_t *samples, int count);

// For the FM TX Test page: a steady 1kHz tone (PC_TX_TONE_SINE or _SQUARE)
// instead of the PC's sound, on that carrier, while the page keys the radio
// itself; PC_TX_TONE_OFF stops it.
void pcTxTestTone(uint8_t tone, uint8_t carrier);

// The carrier in use or to be used: its period in timer counts, the periods
// to a sample, and its frequency.
uint16_t pcTxPwmTop(void);
uint8_t pcTxPwmPeriods(void);
uint16_t pcTxCarrierKhz(void);

// The beep pin (PC8) as the transmitter's sound input, in pcTxPwm.c: TIM8 makes
// a PWM on it whose width the DMA changes 8000 times a second, from
// pcTxFill(), which it calls from its interrupt for each half of its buffer.
// Start and stop are for the main loop.
void pcTxPwmStart(void);
void pcTxPwmStop(void);
void pcTxFill(volatile uint16_t *widths, int count);

// Main loop: the report on the transmission that has just ended, once; false
// when there is none to give.
bool pcTxTakeReport(pcTxReport_t *report);

// On FM and on DMR the radio is keyed by its own transmit screen, as the PTT
// button keys it (on FM the channel's CTCSS or DCS tone, on DMR the call and
// the timeslot; the talk timer, the time-out, the end of the over).
//
// Main loop, after the PTT button has been read: true while the PC holds PTT,
// for the main loop to add to the buttons as VOX does.
bool pcTxPttHeld(void);

// On a DMR channel the PC's sound goes where the microphone's would: the C6000
// hands the processor the microphone over I2S and the AMBE encoder takes it
// from there, so the PC's samples are put in its place.

// Interrupt context, the I2S receive interrupt (soundReceiveRefillData() in
// sound.c): true while the encoder is to be fed the PC's sound rather than the
// microphone's, from the PC's PTT on until the radio has stopped transmitting;
// then one sample at a time, at 8000 a second, in the microphone's units.
bool pcTxDmrFeeding(void);
int16_t pcTxDmrSample(void);

#endif // _OPENGD77_PC_TX_H_
