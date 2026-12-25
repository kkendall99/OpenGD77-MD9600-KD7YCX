/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * DTMF and Morse decoded, waiting for the OpenGD77 Companion.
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

#ifndef _OPENGD77_HEARD_CODES_H_
#define _OPENGD77_HEARD_CODES_H_

#include "main.h"
#include "functions/aprsKissRadio.h"
#include "functions/morseDecode.h"

// ---------------------------------------------------------------------------
// The Companion keeps a DTMF log and a Morse log for each channel (KD7YCX,
// 21 December 2026). Each code the radio's decoders finish is put here with
// when it began, the strongest signal while it came in and the channel it came
// in on, and goes to the PC as CODE (aprsKiss.c, link version 27). With no
// Companion on the link they wait, the newest 64, until one says HELLO or the
// radio is switched off. The radio's own Call Log and Morse Log are apart from
// this and as they were.
//
// Everything here is called from the main loop.
// ---------------------------------------------------------------------------

#define HEARD_CODES_KEPT       64
#define HEARD_CODES_TEXT_SIZE  (CW_LOG_TEXT_LEN + 1) // Morse is the longer: a DTMF string has 16 digits at most

typedef enum
{
	HEARD_CODE_DTMF = 0,
	HEARD_CODE_MORSE,
	HEARD_CODE_KINDS
} heardCodeKind_t;

typedef struct
{
	uint32_t startedAt;  // ticksGetMillis() when its first character was decoded
	uint32_t rxFreq;     // the frequency of the channel it came in on, 10 Hz units
	int16_t  zone;       // as INFO says them: zone -1 and channel 0 on the VFO
	int16_t  channel;
	int16_t  dBm;        // the strongest reading while it came in
	uint8_t  kind;       // heardCodeKind_t
	char     name[KISS_RADIO_NAME_SIZE];
	char     text[HEARD_CODES_TEXT_SIZE];
} heardCode_t;

// A decoder is taking down a code. The first call notes when and where; each
// call reads the meter.
void heardCodesHearing(heardCodeKind_t kind);

// It is over: a code, or nothing worth keeping.
void heardCodesKeep(heardCodeKind_t kind, const char *text);
void heardCodesDrop(heardCodeKind_t kind);

// The frequency of the channel the code being taken down came in on, which the
// radio may have left since. That of the channel it is on when there is none.
uint32_t heardCodesFrequency(heardCodeKind_t kind);

// For the link: the oldest code waiting, NULL for none; and it has gone.
const heardCode_t *heardCodesPeek(void);
void heardCodesTaken(void);

#endif // _OPENGD77_HEARD_CODES_H_
