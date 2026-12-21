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
	uint16_t rxTone;  // FM: as the codeplug holds them, CODEPLUG_CSS_TONE_NONE for none
	uint16_t txTone;
	uint8_t  cc;      // DMR: the colour code
	uint8_t  slot;    // 1 or 2
	uint32_t tg;      // the talk group (or private call) of its contact, 0 for none
	uint8_t  tgList;  // its TG list, 0 for none
	uint8_t  power;   // as the codeplug holds it: 0 the radio's own setting (Master), 1 to 9 its levels, 10 +W-
} kissRadioChannel_t;

// The radio's power levels in milliwatts, lowest first (POWER_LEVELS in
// uiGlobals.c). The level after these is +W-, set by hand and without a number.
#define KISS_POWER_LEVELS 9
extern const uint16_t kissPowerLevels[KISS_POWER_LEVELS];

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

// The radio's temperature in tenths of a degree Celsius, as its own
// Temperature page (Radio info) shows it, the calibration of the Options
// menu included: the processor's built-in sensor, the only one the radio has.
int kissRadioTemperature(void);

// Whether the radio is set 25kHz wide now, as its screen says FM (true) or FMN
// (false) on an FM channel.
bool kissRadioWide(void);

// Who is talking on DMR now, as the radio's own screen and its Last Heard list
// have them: the caller's DMR ID; the talk group, or for a private call
// (*privateCall) the ID called; the time slot, 1 or 2; and the name the radio's
// screen gives them (its contacts, its DMR ID list, or the name their radio
// sends), "" when it has nothing but the number. False when nobody is: on FM,
// while the radio transmits, in hotspot mode, and a second after the voice
// stops, as the radio's caller beeps go by.
#define KISS_RADIO_TALKER_NAME_SIZE 33 // 32 characters and the end
bool kissRadioDmrTalker(uint32_t *id, uint32_t *to, bool *privateCall, int *slot, char *name);

// The radio's own DMR ID, 0 when it has none.
uint32_t kissRadioOwnDmrId(void);

// The DMR ID the radio is set up with, on FM as well: what kissRadioOwnDmrId()
// gives unless the channel has one of its own or another was typed in on the
// radio. 0 when it has none.
uint32_t kissRadioUserDmrId(void);

// Whether the radio is scanning: not at all, moving through its channels (or
// looking at one for half a second to see whether the signal there is real),
// or stopped on a channel that has a signal.
#define KISS_SCAN_OFF      0
#define KISS_SCAN_MOVING   1
#define KISS_SCAN_STOPPED  2
int kissRadioScanState(void);
bool kissRadioToneScanning(void); // the VFO's scan for a tone (KISS_SCAN_ASK_TONE) is running

// What the PC asks of the scan: the keys of the radio's own channel screen.
#define KISS_SCAN_ASK_START     0 // scan the zone the radio is on, as Up held does
#define KISS_SCAN_ASK_STOP      1 // end the scan and stay on the channel, as any other key does
#define KISS_SCAN_ASK_NUISANCE  2 // leave the channel it has stopped on out of this scan and go on: the Right key
#define KISS_SCAN_ASK_CONTINUE  3 // go on from the channel it has stopped on, which stays in the scan
#define KISS_SCAN_ASK_TONE      4 // on FM, on the VFO or a channel: find a signal's tone, as the VFO quick menu's Tone scan does
#define KISS_SCAN_ASK_RESUME    5 // not from the PC: START, with the channels left out of the last scan still out (Channel Watch going back)
#define KISS_SCAN_ASK_UP        6 // the scan goes up its channels, frequencies or tones from here, and on from a channel it has stopped on, which stays in the scan
#define KISS_SCAN_ASK_DOWN      7 // the same, downwards
// NULL when done; otherwise why not, in a few words for the PC.
const char *kissRadioScan(int ask);

// The way the scan goes: 1 up, -1 down (the Left key turns it round at the
// radio). 1 when the radio is not scanning.
int kissRadioScanDirection(void);

// Reverse repeater, the radio's own (# held on a channel, SK1 and SK2 held on
// the VFO): it listens on the frequency it transmits on, a repeater's input,
// and transmits on the one it listened on. kissRadioReverse() switches it on
// or off for the PC (INPUT): on the VFO it then stays on until switched off
// or the VFO is tuned; a scan is stopped first, as a key at the radio stops
// it. NULL when done, else why not: transmitting, menu open, typing,
// monitoring, simplex, out of band.
bool kissRadioReversed(void);
const char *kissRadioReverse(bool on);
// Talkaround, the radio's own (its Quick Menu, on a channel), and for the PC
// on the VFO as well: it transmits on the frequency it listens on, a
// repeater's output, for the stations listening there when the repeater is
// down. kissRadioSetTalkaround() switches it on or off for the PC
// (TALKAROUND): it stays on until switched off, the radio is on another
// channel or the VFO is tuned; reverse repeater ends with it; Channel Watch
// puts it back after a visit. NULL when done, else why not: transmitting,
// menu open, typing, monitoring, simplex, out of band.
bool kissRadioTalkaround(void);
const char *kissRadioSetTalkaround(bool on);
// The scan for a tone, listening on inputHz, a repeater's input, when it is
// not 0: the tone found becomes the one sent only. As kissRadioScan().
const char *kissRadioToneScan(uint32_t inputHz);
// The scan of one side of the channel the radio is on (link version 21): its
// input, for the tone sent only, or its output, for the tone waited for only.
const char *kissRadioToneScanSide(bool input);
char kissRadioToneScanSideNow(void); // 'i' or 'o' while such a scan runs, else 0

// Changes to channel number channel (as kissRadioChannelAt() gives it) in zone
// zone, as the knob or the zone list would, and shows the channel screen.
// NULL when done; otherwise why not, in a few words for the PC. Not while
// digits are half typed on the radio ("typing"): a channel number, a frequency.
const char *kissRadioSelect(int zone, int channel);

// The same, and on a DMR channel the time slot (1 or 2), the colour code (0
// to 15) and the talk group a station was heard on (link version 24); 0, -1
// and 0 leave each as the channel has it. The talk group is picked from the
// channel's TG list when the list holds it, and set as one typed in on the
// radio when not. "FM" when any is given for an FM channel: the radio stays
// where it is.
const char *kissRadioSelectDmr(int zone, int channel, int slot, int cc, int tg);

// What the radio calls on DMR when its PTT is pressed: a talk group, or with
// its top byte not 0 (PC_CALL_FLAG, HR-C6000.h) the ID of a private call. 0
// on FM.
uint32_t kissRadioTalkGroup(void);

// How far the squelch of what the radio is on is closed, as the radio counts
// it: 1 (0%, open) to 21 (100%), 5% a step. 0 on DMR, which has none.
int kissRadioSquelch(void);

// The time slot of what the radio is on, 1 or 2, as its screen says TS1 or
// TS2. 0 on FM, which has none.
int kissRadioSlot(void);

// The DMR colour code of what the radio is on, 0 to 15, as its channel
// details give it; -1 on FM, which has none.
int kissRadioColourCode(void);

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

// The colour code, 0 to 15, of the DMR channel or VFO the radio is on: in the
// copy of the channel the radio works from, until the channel changes, or in
// the VFO. "FM" on FM; otherwise refused as the requests above.
const char *kissRadioSetColourCode(int cc);

// Tunes the VFO the radio last used to a frequency in Hz, to receive and to
// transmit on, in a mode (KISS_MODE_) and with a squelch (0: as the VFO has
// it), and shows the VFO screen. txHz, when not 0, is the frequency to
// transmit on (a repeater's input). txTone and rxTone are the tones to send
// and to open on, as the codeplug's channels hold them once read
// (CODEPLUG_CSS_TONE_NONE, a CTCSS tone in tenths of a hertz, or a DCS code
// with its CSS_TYPE_ flags); KISS_TONE_KEEP leaves the VFO's. The rest of the
// VFO stays as it is. On DMR, cc is the colour code (0 to 15), slot the
// time slot (1 or 2) and tg the talk group; -1, 0 and 0 leave the VFO's.
#define KISS_TONE_KEEP (-1)
const char *kissRadioTune(int hz, int mode, int squelch, int txHz, int txTone, int rxTone, int cc, int slot, int tg);

// The PC following a satellite's Doppler shift (TRACK): the VFO the radio is
// on moved to a frequency to receive on and one to transmit on, in Hz, and
// nothing else about the radio touched. No screen is left, so it works with a
// menu open over the VFO screen; nothing is written to flash. txTone, when
// not KISS_TONE_KEEP, becomes the tone sent (a satellite's arm tone, and its
// access tone again after). NULL when done; otherwise "bad request", "not
// VFO" (the radio is on a stored channel, or a screen of its own has the
// receiver), "not FM", "transmitting", "scanning" (a scan of the VFO's or for
// a tone runs) or "out of band".
const char *kissRadioTrack(int rxHz, int txHz, int txTone);

// The PC's Scan-skip box: channel number channel (as kissRadioChannelAt() gives
// it) left out of the radio's scan, or put back. Unlike the requests above this
// writes the codeplug: the channel's Zone skip and All skip flags together, the
// two the channel's details show on the radio. A scan under way takes it at its
// next step. NULL when done; otherwise "transmitting", "menu open", "no such
// channel" or "write failed".
const char *kissRadioSetSkip(int channel, bool skip);

// The PC's Channel Watch: the channel watched (its number in the codeplug) and
// whether the watch is on, as the channel screen's quick menu sets them, kept
// in the radio's settings. Turned off, the channel is kept. NULL when done;
// otherwise "no such channel", or "out of band" for a channel this radio
// cannot receive, which cannot be watched. scan: the tone scans wanted
// (CHANNEL_WATCH_SCAN_OUT, _IN, channelWatch.c), -1 as they were. Refused
// "not FM" (a DMR channel), "no input" (simplex) or "input out of band".
const char *kissRadioSetWatch(int channel, bool on, int scan);

// The PC's SSID setting: the sender's SSID, 0 to 15, written to the APRS
// configuration the radio sends its messages with now (the channel's, else the
// first in the codeplug), as the radio's own APRS settings write it. With no
// configuration in the codeplug a first one is made, with the settings the
// radio's menu gives a new one. NULL when done; otherwise "bad request",
// "transmitting", "menu open" or "write failed".
const char *kissRadioSetSsid(int ssid);

// The PC's Callsign setting: the radio's callsign written as Radio Setup's
// Callsign writes it, 1 to 8 letters and digits, made upper case. APRS sends
// the first six. It is read afresh wherever it is used, so it counts at once.
// NULL when done; otherwise as kissRadioSetSsid().
const char *kissRadioSetCallsign(const char *call);

// The PC's DMR ID setting, 1 to 16777215, written as the radio's own DMR ID
// entry writes it (Contacts, SK2 and Green), and used from now on in place of
// one typed in on the radio for the time being. A channel with a DMR ID of its
// own keeps it. NULL when done; otherwise as kissRadioSetSsid().
const char *kissRadioSetDmrId(int id);

// The PC's New key: a zone or a channel added to the codeplug, as Radio Setup's
// New zone and New channel add them (menuChannelZone.c). Both write the
// codeplug. NULL when done; otherwise why not, in a few words for the PC.

// The name of TG list number n, 1 to KISS_RADIO_TG_LISTS, for the PC's choice
// of a DMR channel's TG list. False when the codeplug has none at n.
#define KISS_RADIO_TG_LISTS 76
bool kissRadioTgListName(int n, char *name);

// Member i (from 0) of TG list n: its talk group and its contact's name (17
// bytes). False past the list's last, and for a list not in use.
#define KISS_RADIO_TG_LIST_SIZE 32
bool kissRadioTgListMember(int n, int i, uint32_t *tg, char *name);

// How many DMR channels use TG list n.
int kissRadioTgListUsers(int n);

// TG list n (1 to KISS_RADIO_TG_LISTS, in use or not) written with count talk
// groups (1 to KISS_RADIO_TG_LIST_SIZE), in that order, and name (1 to 16
// characters). A talk group with no contact gets one made, as for NEWCH. The
// radio on a channel with that list reads it again. "bad request",
// "transmitting", "menu open", "typing", "contacts full" (no room for the
// contacts it needs), "write failed".
const char *kissRadioSetTgList(int n, const uint32_t *tgs, int count, const char *name);

// A talk group's name (1 to 16 characters): the group-call contact for talk
// group tg renamed, or made with that name when there is none. Every channel
// and TG list with that talk group shows the new name. "bad request",
// "transmitting", "menu open", "contacts full", "write failed".
const char *kissRadioNameTalkGroup(int tg, const char *name);

// An empty zone named name (1 to 16 characters). "bad request", "transmitting",
// "menu open", "name exists" (a zone has it already), "no room" (every zone
// slot is taken, or the write failed).
const char *kissRadioNewZone(const char *name);

typedef struct
{
	char name[KISS_RADIO_NAME_SIZE];
	int  zone;    // as kissRadioZoneCount() numbers them; All Channels, the last, for no zone of its own
	int  rxHz;
	int  txHz;
	int  mode;    // KISS_MODE_
	int  rxTone;  // FM: as kissRadioTune() takes them, CODEPLUG_CSS_TONE_NONE for none
	int  txTone;
	int  cc;      // DMR: the colour code, 0 to 15
	int  slot;    // 1 or 2
	int  tg;      // the talk group to transmit to, 0 for none: found among the contacts, or made one
	int  tgList;  // the TG list, 1 to KISS_RADIO_TG_LISTS, 0 for none
	int  power;   // as kissRadioChannel_t has it; -1 not said: Master for a new channel, kept by an edit
	int  rxOnly;  // 1 receive only, 0 not; -1 not said: not for a new channel, kept by an edit
} kissRadioNewChannel_t;

// A channel, in All Channels and in the zone asked for. Power, squelch and the
// rest as the codeplug's neutral values: the radio's own settings. "bad
// request", "transmitting", "menu open", "typing", "out of band", "no such
// zone", "zone full", "no such TG list", "no room" (all 1024 channels are in
// use), "contacts full" (a talk group with no contact, and no room for one),
// "write failed".
const char *kissRadioNewChannel(const kissRadioNewChannel_t *ch);

// Channel number channel (1 to 1024) of the codeplug written again with what
// ch says (its zone is not read: the channel stays in the zones it is in).
// The rest of the channel (squelch, APRS, the skip flags and so on) is kept,
// and its power and receive only when ch does not say them. "no such channel" for one not in use; otherwise as kissRadioNewChannel(),
// less "no such zone", "zone full" and "no room".
const char *kissRadioEditChannel(int channel, const kissRadioNewChannel_t *ch);

// Whether zone number zone holds channel number channel (1 to 1024). All
// Channels, the last zone, holds every channel and is never said to.
bool kissRadioZoneHolds(int zone, int channel);

// A channel put in a zone, at its end, or taken out of it; the channel itself
// stays, in All Channels and its other zones. Already as asked: nothing is
// written. The radio in that zone has it read again: on the channel taken
// out, it is on the zone's next. "transmitting", "menu open", "typing", "no
// such zone" (All Channels among them), "no such channel", "zone full",
// "write failed".
const char *kissRadioZoneChannel(int zone, int channel, bool add);

// A channel deleted: out of every zone, its place in the codeplug free. The
// radio on it goes to the next of its zone; Channel Watch keeping it keeps
// none. A scan of the zone is stopped first. "transmitting", "menu open",
// "typing", "no such channel", "last channel" (the radio keeps one), "write
// failed".
const char *kissRadioDeleteChannel(int channel);

// A zone's name changed (1 to 16 characters). "bad request", "transmitting",
// "menu open", "typing", "no such zone", "name exists" (another zone has
// it), "write failed".
const char *kissRadioRenameZone(int zone, const char *name);

// A zone deleted. Its channels stay, in All Channels and their other zones.
// The zones after it move down one number; the radio in it goes to All
// Channels. "transmitting", "menu open", "typing", "no such zone", "write
// failed".
const char *kissRadioDeleteZone(int zone);

#endif // _OPENGD77_APRS_KISS_RADIO_H_
