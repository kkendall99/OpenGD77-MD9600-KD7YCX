/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * Decode Channel: the radio opened up for the OpenGD77 Companion to find out
 * what is being sent on its channel. See decodeListen.c.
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

#ifndef _OPENGD77_DECODE_LISTEN_H_
#define _OPENGD77_DECODE_LISTEN_H_

#include <stdbool.h>
#include <stdint.h>

// What it is doing, as STAT says it (dec=).
#define DECODE_LISTEN_OFF    0
#define DECODE_LISTEN_FM     1 // listening on FM, the tone squelch open
#define DECODE_LISTEN_DMR    2 // listening on DMR, none heard in the last second
#define DECODE_LISTEN_HEARD  3 // listening on DMR, and it is there

#define DECODE_LISTEN_LOOK_MIN  100   // milliseconds a look at DMR may last
#define DECODE_LISTEN_LOOK_MAX  5000

// --- For the USB link and the main loop -----------------------------------

const char *decodeListenStart(void);          // NULL: started, in the mode the radio was in; else why not
const char *decodeListenDmr(int lookMs);      // to DMR; back to FM by itself when none is heard in lookMs. 0: stays
const char *decodeListenFm(void);             // to FM
void        decodeListenStop(const char *why); // the radio as its channel has it. why: told to the PC as DECODE end; NULL: it asked, or has gone
void        decodeListenTick(void);           // every pass of the main loop
bool        decodeListenTouched(bool touched, bool held); // the keys, the knob and the PTT at the radio, as read: true, throw them away
int         decodeListenState(void);          // DECODE_LISTEN_OFF to _HEARD
const char *decodeListenTakeEnded(void);      // why the radio ended it by itself, once

// --- For the rest of the firmware -----------------------------------------

bool decodeListenIsOn(void);   // every DMR filter counts as off (HR-C6000.c), Channel Watch waits, and nothing is transmitted

// --- What it needs from it ------------------------------------------------

// HR-C6000.c: DMR frames with a good checksum since the radio was switched on.
uint32_t HRC6000GoodFrames(void);

// aprsKissRadio.c: the receiver and the screens.
const char *kissRadioDecodeRefused(void);     // why the radio cannot be used for it now
void        kissRadioDecodeOpen(bool dmr);    // the receiver on its frequency, in that mode, with nothing to keep a signal out
bool        kissRadioDecodeHasDmr(void);      // false: a radio flashed for FM only
bool        kissRadioDecodePutBack(void);     // the radio as its channel or VFO has it; false: not yet

#endif // _OPENGD77_DECODE_LISTEN_H_
