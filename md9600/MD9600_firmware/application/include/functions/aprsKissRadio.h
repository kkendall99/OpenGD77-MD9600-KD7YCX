/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * What the USB link needs from the rest of the radio to list its zones and
 * channels, to change channel for the PC, and to set the mode, the power and
 * the squelch of the channel it is on (the OpenGD77 Companion's docs/development.md,
 * section 4.2). Kept apart from aprsKiss.c so that the link's logic can be
 * tested on the PC against a stand-in codeplug (md9600/hosttest).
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
#ifndef _OPENGD77_APRS_KISS_RADIO_H_
#define _OPENGD77_APRS_KISS_RADIO_H_

#include "main.h"

#define KISS_RADIO_NAME_SIZE 17 // a zone or channel name: 16 characters and the end

typedef struct
{
	char     name[KISS_RADIO_NAME_SIZE];
	uint32_t rxFreq;  // in 10 Hz, as the codeplug has it
	uint32_t txFreq;
	bool     fm;      // false: DMR
	bool     wide;    // an FM channel 25kHz wide (FM on the radio's screen); false: 12.5kHz (FMN)
	bool     aprs;    // the channel has an APRS configuration
	bool     rxOnly;
	bool     skip;    // left out of the scan of the zone it was listed for: the codeplug's All skip in All Channels, Zone skip in any other
} kissRadioChannel_t;

// How many zones the radio has, the virtual All Channels zone included: it is
// always the last, as on the radio's zone list.
int kissRadioZoneCount(void);

// The name of zone number zone (0 is the first). False when there is no such zone.
bool kissRadioZoneName(int zone, char *name);

// The channels of a zone, in the order the radio steps through them with the
// knob. *cursor starts at 0 and is passed back unchanged each time. Returns the
// channel's number in the codeplug (1 to 1024) and fills *ch, or 0 after the
// last channel.
int kissRadioChannelAt(int zone, int *cursor, kissRadioChannel_t *ch);

// Where the radio is: in channel mode the zone and the channel's number in the
// codeplug, in VFO mode zone -1 and channel 0. name is the channel's, or VFO A
// or VFO B.
void kissRadioWhere(int *zone, int *channel, char *name);

// The radio's location setting (Radio Setup, or the GPS), as the settings keep
// it: a sign bit, 8 bits of degrees and 23 of fraction. False when none is set.
bool kissRadioLocation(uint32_t *lat, uint32_t *lon);

// What the radio's two lights and its signal meter say now: the green light
// (the squelch is open, or a DMR signal is being received), the red light (the
// radio is transmitting), the signal strength in dBm as the radio's own meter
// takes it, and the transmit power the radio is set to, in milliwatts: 0 for
// the +W- level, which has no number. The radio does not measure the power
// it puts out; this is the level it has been told to use.
void kissRadioMeter(bool *rx, bool *tx, int *dBm, int *milliwatts);

// Whether the radio is set 25kHz wide now, as its screen says FM (true) or FMN
// (false) on an FM channel.
bool kissRadioWide(void);

// Whether the radio is scanning: not at all, moving through its channels (or
// looking at one for half a second to see whether the signal there is real),
// or stopped on a channel that has a signal.
#define KISS_SCAN_OFF      0
#define KISS_SCAN_MOVING   1
#define KISS_SCAN_STOPPED  2
int kissRadioScanState(void);

// What the PC asks of the scan: the keys of the radio's own channel screen.
#define KISS_SCAN_ASK_START     0 // scan the zone the radio is on, as Up held does
#define KISS_SCAN_ASK_STOP      1 // end the scan and stay on the channel, as any other key does
#define KISS_SCAN_ASK_NUISANCE  2 // leave the channel it has stopped on out of this scan and go on: the Right key
#define KISS_SCAN_ASK_CONTINUE  3 // go on from the channel it has stopped on, which stays in the scan
// NULL when done; otherwise why not, in a few words for the PC.
const char *kissRadioScan(int ask);

// Changes to channel number channel (as kissRadioChannelAt() gives it) in zone
// zone, as the knob or the zone list would, and shows the channel screen.
// NULL when done; otherwise why not, in a few words for the PC. Not while
// digits are half typed on the radio ("typing"): a channel number, a frequency.
const char *kissRadioSelect(int zone, int channel);

// How far the squelch of what the radio is on is closed, as the radio counts
// it: 1 (0%, open) to 21 (100%), 5% a step. 0 on DMR, which has none.
int kissRadioSquelch(void);

// The time slot of what the radio is on, 1 or 2, as its screen says TS1 or
// TS2. 0 on FM, which has none.
int kissRadioSlot(void);

// The channel's number as the radio's own screen gives it ("Ch:" after the
// zone's name): its place in the zone, from 1, or in All Channels its number
// in the codeplug. 0 in the VFO.
int kissRadioChannelShown(void);

// What the PC changes on the channel the radio is on, each as the radio's own
// keys change it: in the copy of the channel the radio works from, or in the
// VFO. The channel in the codeplug is not written. NULL when done; otherwise
// why not, in a few words for the PC: "transmitting", "menu open", "typing"
// (digits half typed on the radio), "monitoring" (the monitor button is held),
// "scanning" (not for a frequency, which ends a scan), "no DMR" (a radio
// flashed for FM only), "DMR" (the squelch), "out of band", "bad request".
#define KISS_MODE_FM   0 // FM, 25kHz wide
#define KISS_MODE_FMN  1 // FM, 12.5kHz
#define KISS_MODE_DMR  2
const char *kissRadioSetMode(int mode);

// The transmit power: one of the radio's nine settings, in milliwatts (100,
// 250, 500, 750, 1000, 5000, 10000, 25000, 40000). The channel's own power
// when it has one, the radio's otherwise, as with the radio's power keys.
const char *kissRadioSetPower(int milliwatts);

// The squelch, 1 to 21 as kissRadioSquelch() gives it. FM only.
const char *kissRadioSetSquelch(int squelch);

// The time slot, 1 or 2, of the DMR channel or VFO the radio is on, as the
// radio's star key changes it: held until the channel changes. "FM" on FM;
// otherwise refused as the requests above.
const char *kissRadioSetSlot(int slot);

// Tunes the VFO the radio last used to a frequency in Hz, to receive and to
// transmit on, in a mode (KISS_MODE_) and with a squelch (0: as the VFO has
// it), and shows the VFO screen. The rest of the VFO stays as it is.
const char *kissRadioTune(int hz, int mode, int squelch);

// The PC's Scan-skip box: channel number channel (as kissRadioChannelAt() gives
// it) left out of the radio's scan, or put back. Unlike the requests above this
// writes the codeplug: the channel's Zone skip and All skip flags together, the
// two the channel's details show on the radio. A scan under way takes it at its
// next step. NULL when done; otherwise "transmitting", "menu open", "no such
// channel" or "write failed".
const char *kissRadioSetSkip(int channel, bool skip);

#endif // _OPENGD77_APRS_KISS_RADIO_H_
