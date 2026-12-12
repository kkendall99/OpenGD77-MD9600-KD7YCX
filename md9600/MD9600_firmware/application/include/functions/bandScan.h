/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The band scan: a range of frequencies read for signal strength as fast as
 * the receiver allows, for the Companion's waterfall. See bandScan.c.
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

#ifndef _OPENGD77_BAND_SCAN_H_
#define _OPENGD77_BAND_SCAN_H_

#include "main.h"

// What the PC asks for (SWEEP start). Frequencies in tens of hertz, as the
// rest of the firmware holds them.
typedef struct
{
	uint8_t  id;     // the PC's own number for this scan, sent back with every reading
	uint32_t lo;     // the first frequency read
	uint32_t hi;     // nothing above this is read
	uint32_t step;   // from one reading to the next
	bool     wide;   // the 25 kHz filter
	uint8_t  waitMs; // from tuning to the reading
	bool     idle;   // with the receiver of the band the radio is not on, which goes on listening
} bandScanAsk_t;

#define BAND_SCAN_WAIT_MIN   2U     // the reading is the newest conversion, which may be a millisecond old
#define BAND_SCAN_WAIT_MAX   50U
#define BAND_SCAN_STEP_MIN   100U   // 1 kHz
#define BAND_SCAN_LOOKS_MAX  40000U // readings to one pass of the range

// A frame of readings for the PC: the scan's number, the pass its first
// reading belongs to (0 to 255 and round), that reading's place in the pass
// (two bytes, high first), then a byte for each reading in turn, which run on
// into the next pass after the last of this one.
#define BAND_SCAN_FRAME_HEAD   4
#define BAND_SCAN_FRAME_LOOKS  240
#define BAND_SCAN_FRAME_SIZE   (BAND_SCAN_FRAME_HEAD + BAND_SCAN_FRAME_LOOKS)

// A reading as it is sent: dBm + 160, 1 to 255. The PC keeps 0 for a
// frequency it has no reading of.
#define BAND_SCAN_LEVEL_OFFSET 160

// --- For the USB link and the main loop -----------------------------------

const char *bandScanStart(const bandScanAsk_t *ask); // NULL: started; else why not
void        bandScanStop(const char *why);           // why: told to the PC as SWEEP end; NULL: it asked, or has gone
void        bandScanTick(void);                      // every pass of the main loop
void        bandScanTouched(void);                   // a key, a button, the knob or the PTT at the radio, before anything acts on it
bool        bandScanIsRunning(void);
bool        bandScanHasReceiver(void);               // the radio's own receiver is away scanning: what it reads is not its channel's squelch
bool        bandScanJustBack(void);                  // it is back on the channel, too lately for the squelch to have said anything
void        bandScanGiveBack(void);                  // before a packet of the radio's own: the receiver back on its channel and its squelch true again; waits for that
int         bandScanPeekFrame(uint8_t *frame);       // a frame that is due, BAND_SCAN_FRAME_SIZE bytes at most; 0: none
void        bandScanFrameTaken(void);                // it has gone to the PC, or been given up
const char *bandScanTakeEnded(void);                 // why the radio ended the scan by itself, once

// --- What it needs from the rest of the firmware --------------------------

// trx.c: the receivers.
bool     trxBandScanCanTune(uint32_t lo, uint32_t hi);     // both ends are on one band this radio receives
void     trxBandScanBegin(bool vhf, bool wide, bool idle); // its own receiver: the speaker shut and DMR stood down. The other band's: nothing yet
void     trxBandScanTune(uint32_t freq, bool wide, bool idle);
uint8_t  trxBandScanRead(bool vhf);                        // the newest reading of that band's signal strength, as it is sent
void     trxBandScanEnd(bool idle);                        // its own receiver: back to where the radio is now
void     trxBandScanSettle(void);                          // waits until the squelch of the radio's channel means something again
bool     trxBandScanTransmitting(void);
uint32_t trxBandScanOwnFrequency(void);
int      trxBandScanOwnMode(void);

// aprsKissRadio.c: the screens and the radio's own scans.
bool kissRadioCanMove(void);
void kissRadioEndScans(void);

#endif
