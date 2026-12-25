/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The crossband repeater: what is heard on one band sent out on the other at
 * the same moment, set up from the OpenGD77 Companion.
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

#ifndef _OPENGD77_CROSSBAND_H_
#define _OPENGD77_CROSSBAND_H_

#include "main.h"

// One direction: listened to on rx, sent out on tx, on the other band.
// Frequencies in tens of hertz, tones as the codeplug's channels hold them
// once read, as the rest of the firmware has them.
typedef struct
{
	uint32_t rx;
	uint32_t tx;
	int      rxTone;  // needed to open it; CODEPLUG_CSS_TONE_NONE: any signal does
	int      txTone;
	bool     rxWide;  // 25 kHz
	bool     txWide;
	int      power;   // a channel's own power as the codeplug holds it (0: the radio's setting), -1: as the VFO has it
} crossbandLeg_t;

// What the PC asks for (XBAND start).
typedef struct
{
	crossbandLeg_t leg[2];  // from the input to the output, and the way back
	bool           both;    // the way back as well
	uint8_t        squelch; // 1 (open) to 21, as a channel's
	uint8_t        level;   // how loud it goes out, in hundredths of the most the transmitter takes
	uint16_t       hangMs;  // the transmitter stays on this long after the input has gone quiet
} crossbandAsk_t;

#define CROSSBAND_LEVEL_MIN   10U
#define CROSSBAND_LEVEL_MAX   100U
#define CROSSBAND_LEVEL_USUAL 50U   // as the PC's own sound goes out (pcTx.c)
#define CROSSBAND_HANG_MAX    5000U

#define CROSSBAND_IS_VHF(f)   ((f) < 30000000U) // the radio's two receivers: below 300 MHz, and above

// What it is doing, as STAT says it (xb=).
#define CROSSBAND_OFF         0
#define CROSSBAND_LISTENING   1
#define CROSSBAND_OUT         2 // the input is going out
#define CROSSBAND_BACK        3 // the other direction is
#define CROSSBAND_TIMED_OUT   4 // the time-out timer ended it: it waits until that station has stopped

// --- For the USB link and the main loop -----------------------------------

const char *crossbandStart(const crossbandAsk_t *ask); // NULL: started; else why not
void        crossbandStop(const char *why);            // why: told to the PC as XBAND end; NULL: it asked, or has gone
void        crossbandTick(void);                       // every pass of the main loop, after the screen has had its keys
bool        crossbandTouched(bool touched, bool held); // the keys, the buttons, the knob and the PTT at the radio, as read: true, throw them away
int         crossbandState(void);                      // CROSSBAND_OFF to _TIMED_OUT
bool        crossbandIsOn(void);                       // until the radio is back where it was
bool        crossbandHoldsRadio(void);                 // nothing else may move the radio (true but while the crossband moves it itself)
const char *crossbandTakeEnded(void);                  // why the radio ended it by itself, once

// --- For the receiver, the transmitter and the audio -----------------------

bool crossbandIsRelaying(void);               // the receiver is wanted while the radio transmits
bool crossbandKeepsReceiver(bool vhf);        // that band's receiver stays powered while the other band transmits
bool crossbandTxWide(bool wide);              // the width to transmit with; wide: the one the radio receives with
void crossbandAudio(const int16_t *samples, int count); // interrupt context (fmAudioTap.c): what the receiver hears, at 8000 a second

// --- What it needs from the rest of the firmware --------------------------

// trx.c: the input's receiver read while the radio transmits on the other
// band: its noise, as the squelch has it, and its strength.
void trxCrossbandRead(bool vhf, uint8_t *noise, uint8_t *signal);
void trxCrossbandReadDone(void); // the readings are forgotten: the squelch starts from its own

// aprsKissRadio.c: the VFO and the screens.
const char *kissRadioCrossbandRefused(const crossbandAsk_t *ask);        // why the radio cannot do that now, or at all
void        kissRadioCrossbandKeep(void);                                // where the radio is, and the VFO, put by
const char *kissRadioCrossbandGo(const crossbandLeg_t *leg, uint8_t squelch); // the VFO on one direction
const char *kissRadioCrossbandPutBack(bool move);                        // the VFO as it was, and with move the radio where it was; not NULL: not yet

#endif
