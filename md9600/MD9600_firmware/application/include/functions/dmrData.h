/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * DMR data bursts for the OpenGD77 Companion: the radio hands every data burst
 * it hears to the PC (KISS command 0A) and sends the bursts the PC gives it
 * (command 0B), and knows nothing of what is in them. The PC makes and reads
 * the text messages they carry. The design is in docs/DMR-SMS.md; the
 * agreement with the PC in the Companion's docs/development.md, section 4.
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

#ifndef _OPENGD77_DMR_DATA_H_
#define _OPENGD77_DMR_DATA_H_

#include "main.h"

#define DMR_DATA_BURST_MAX       24   // the longest burst: a full-rate block

// The flags dmrDataHeard() takes, as command 0A carries them in the low half
// of a burst's second byte.
#define DMR_DATA_HEARD_TS2       0x01 // on time slot 2
#define DMR_DATA_HEARD_CRC_BAD   0x02 // the chip's checksum flag said wrong
#define DMR_DATA_HEARD_REPEATER  0x04 // a repeater's signal, not a radio's

// ---------------------------------------------------------------------------
// From the HR-C6000's interrupts (HR-C6000.c)
// ---------------------------------------------------------------------------

// How many bytes a burst of this kind (register 0x51's data type) holds at page
// 2 address 0: 12 for a terminator (2), a control block (3), a data header (6)
// and a half-rate block (7), 18 for a three-quarter-rate block (8), 24 for a
// full-rate block (10). 0 for every other kind: not data.
uint8_t dmrDataBurstLength(int kind);

// True for the kinds that are data and never voice: 3, 6, 7, 8 and 10. Their
// bytes are not a voice call's LC.
bool dmrDataKindIsData(int kind);

// Whether bursts heard are wanted: a Companion's session, not hotspot mode.
bool dmrDataIsListening(void);

// A burst heard, its bytes as the chip decoded them (dmrDataBurstLength(kind)
// of them); count: the radio's count of time slots, low byte.
void dmrDataHeard(uint8_t kind, uint8_t flags, uint8_t count, const uint8_t *bytes);

// The Companion's transmission: true while it is keyed and has bursts left to
// go. The time slot state machine sends them in place of a voice call.
bool dmrDataTxIsOn(void);

// The next burst to go: its value for register 0x50, its bytes and how many.
// False when none is left, or the transmission was given up.
bool dmrDataTxBurst(uint8_t *reg50, const uint8_t **bytes, uint8_t *len);

// Whether the PC made the checksums of headers and control blocks itself: the
// chip is to leave them (register 0x40 bit 3, for this transmission).
bool dmrDataTxPcChecksums(void);

// What became of the burst dmrDataTxBurst() gave: started is false when the
// chip did not take the first write (it goes again in the slot after next),
// whole is false when it took the first and not all the rest. Either is
// counted (spi= in the answer).
void dmrDataTxWritten(bool started, bool whole);

// A write between two bursts the chip did not take: counted the same way.
void dmrDataTxMissedWrite(void);

// ---------------------------------------------------------------------------
// From the USB link (aprsKiss.c)
// ---------------------------------------------------------------------------

// Each pass of the main loop, with whether a Companion's session is on (and
// not hotspot mode): the bursts heard go to it, and its transmission waits for
// the channel, goes out and is answered.
void dmrDataTick(uint32_t now, bool sessionOn);

// Command 0B, in interrupt context, byte by byte as it arrives: begin, each
// byte with its place in the frame (from 0, after the command byte), end with
// how many there were.
void dmrDataRxBegin(void);
void dmrDataRxByte(uint16_t index, uint8_t b);
void dmrDataRxEnd(uint16_t count);

// The bursts heard, as the body of one command 0A frame: as many as fit in
// size bytes. 0 when none is waiting. They stay waiting until
// dmrDataFrameTaken() says the frame has gone (or was given up).
int dmrDataPeekFrame(uint8_t *out, int size);
void dmrDataFrameTaken(void);

// The answer about a transmission, "DMRTX ok id=7 n=38 spi=0" or "DMRTX no
// id=7 FM": true when there is one. It waits until dmrDataAnswerTaken() says
// it has gone to the PC, or was given up.
bool dmrDataPeekAnswer(char *text, int size);
void dmrDataAnswerTaken(void);

// A transmission of the PC's is waiting for the channel, or going out: the
// requests that move the radio are answered "sending".
bool dmrDataJobInHand(void);

// The radio is keyed for it: the radio's own PTT waits.
bool dmrDataIsKeyed(void);

// For the diagnostics: bursts handed to the PC, dropped for want of room,
// headers and control blocks not handed over because their checksum was wrong.
void dmrDataGetCounts(uint32_t *heard, uint32_t *dropped, uint32_t *bad);

#endif // _OPENGD77_DMR_DATA_H_
