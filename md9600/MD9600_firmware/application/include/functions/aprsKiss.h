/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The APRS link over USB: KISS frames on the radio's USB serial port, so that a
 * program on a PC can use the radio as its packet modem. The agreement with the
 * PC is written down in the OpenGD77 Companion's docs/development.md, section 4.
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

#ifndef _OPENGD77_APRS_KISS_H_
#define _OPENGD77_APRS_KISS_H_

#include "main.h"

// The version of the companion's own messages this firmware speaks. 1: HELLO,
// INFO, TX. 2: also ZONES, CHANNELS and SELECT, and INFO says which zone and
// channel and where the radio is. 3: also STAT, the radio's two lights, its
// signal meter and its power setting several times a second, and BYE. 4: also
// SCAN (the channel scan started, stopped and moved on from the PC), STAT says
// whether the radio is scanning, and INFO and CHANNEL say how wide an FM
// channel is (bw: FM or FMN on the radio's screen). 5: also MODE, POWER and
// SQUELCH (the mode, the power setting and the squelch of the channel the
// radio is on, set from the PC as the radio's keys set them) and TUNE (the VFO
// tuned to a frequency typed on the PC), and INFO says the squelch (sq).
// 6: also AUDIO (what the radio is playing, FM or DMR, sent to the PC as
// frames of their own while the companion asks for it), and INFO says whether
// it is on (au). 7: also PTT (the radio keyed for the PC's sound, which the PC
// sends as frames of their own, pcTx.c), and PTT end when the radio ended such
// a transmission by itself. 8: also SKIP (a channel's Scan-skip, written to the
// codeplug), and CHANNEL says whether the channel is skipped (skip). 9: TUNE
// also takes the frequency to transmit on (tx) and the tones to send and to
// open on (txtone, rxtone), so that a repeater a station names in its APRS
// packets is set up whole, and on DMR its colour code and time slot (cc, ts);
// CC sets the colour code, and INFO says it on DMR (cc); SSID sets the
// sender's SSID in the APRS configuration the radio sends with now. 10:
// NEWZONE and NEWCH add a zone or a channel to the codeplug, and TGLISTS lists
// the TG lists a new DMR channel may use. 11: TGLISTS also sends each list's
// talk groups (TGMEMBER) and how many channels use it (used), TGLISTSET
// writes a list and TGNAME names a talk group (its contact), so that the PC
// sets a channel's talk groups. 12: SWEEP (the band scan, readings in
// command 09), SCAN tone in= (on a repeater's input), and CHANNEL, NEWCH and
// EDITCH say a channel's transmit power (pw). 13: WATCH sets Channel Watch's
// channel and whether it is on (channelWatch.c), and the tone scans wanted
// (scan), and INFO says them (watch, watchon, watchscan, watchwhy). 14: CALL
// says who is talking on DMR (id, tg or pc, ts, name) and CALL end when they
// stop, and INFO says the radio's own DMR ID on DMR (myid). 15: DMR data
// bursts, the stuff of text messages: every one the radio hears goes to the PC
// (command 0A), and the bursts the PC hands over (command 0B) are sent on the
// channel, answered with DMRTX (dmrData.c). 16: DCON sets whether the radio
// starts by itself when its DC supply comes back, and INFO says so when it
// does (dcon=1). 17: TRACK moves the VFO the radio is on to a receive and a
// transmit frequency and touches nothing else, for the PC following a
// satellite's Doppler shift; Channel Watch stands down while it is followed.
// 18: INPUT switches reverse repeater on and off (the radio on a repeater's
// input, as # held does) and INFO says so while it is on (rev=1); SCAN up and
// SCAN down set which way a scan goes and move it on from a channel it has
// stopped on, and STAT says when it goes downwards (dir=-1). 19: TOT sets the
// radio's own time-out timer (60, 120, 180 or 300 seconds, never off:
// functions/txLimit.h) and LATCH the PTT latch, and INFO says both (tot,
// latch=1). 20: STAT ends with the radio's temperature (t=, tenths of a
// degree Celsius). 21: SCAN tone on=in and on=out scan one side of the
// channel the radio is on, its input for the tone sent or its output for the
// tone waited for, each setting that tone alone, and INFO says which runs
// (tside=in, tside=out) and counts the tones found (tfound=); a tone scan goes by a squelch no looser than 45%,
// so that an open squelch does not count as a station (trx.c). 22: NEWCH and
// EDITCH set whether the channel is receive only (rxonly), as CHANNEL says it.
// 23: DELCH deletes a channel; ZONES ch= lists the zones a channel is in, and
// ZONEADD and ZONEDROP put it in one or take it out; ZONENAME renames a zone
// and DELZONE deletes one. 24: SELECT takes the time slot, the colour code
// and the talk group a DMR station was heard on (ts, cc, tg), TUNE the talk
// group (tg), and INFO says what the radio calls on DMR (tg, or pc for a
// private call). 25: TALKAROUND switches the radio's talkaround, on a channel
// or the VFO (it transmits on the frequency it listens on), and INFO says it
// while it is on (ta=1). 26: CALLSIGN and DMRID write the radio's callsign and
// its own DMR ID, and INFO always says that ID (dmrid=, 0 for none), where
// myid= is the one in use on DMR, which a channel can have of its own. 27:
// CODE hands over DTMF and Morse the radio decoded on FM, each with when it
// began, its signal and its channel; those decoded with no companion on the
// link wait for one (heardCodes.h). 28: XBAND makes the radio a crossband
// repeater (crossband.c): what it hears on one band goes out on the other;
// STAT says what it is doing (xb=) and XBAND end why the radio ended it. While
// it is on, what would move the radio is refused ("crossband"). 29: DECODE
// opens the radio's filters on the channel it is on and takes the receiver
// between FM and DMR while the PC finds out what is being sent
// (decodeListen.c); STAT says where it is (dec=) and DECODE end why the radio
// ended it. Nothing is transmitted meanwhile ("decoding").
#define APRS_KISS_LINK_VERSION 29

// Interrupt context, from CDC_Receive_FS(), for every USB packet that is not for
// the hotspot and does not continue a CPS request. Returns true when the packet
// belongs to KISS (it starts with C0, or continues a frame already started) and
// has been taken; false leaves it to the CPS code. Copies bytes, nothing more.
bool aprsKissUsbReceive(const uint8_t *buf, uint32_t len);

// Main loop: sends what is waiting for the PC, puts frames from the PC on the
// air when the channel is clear, and answers the companion. Never blocks,
// except for the 50ms between keying and the first bit that every APRS
// transmission on this radio has.
void aprsKissTick(void);

// From aprsDecodeTick(): a packet just decoded, as the raw AX.25 frame without
// its checksum, and when its last flag came (ticksGetMillis()). Passed to the
// PC while the link is on; the companion gets its signal strength before it.
void aprsKissOfferDecoded(const uint8_t *frame, int len, uint32_t endedAt);

// From usb_com.c, at the points where the firmware already stops and restarts
// the GPS's NMEA output for the CPS: C 0 or C 254 (begin), C 7 (end), and every
// request the CPS makes (activity).
void aprsKissCpsBegin(void);
void aprsKissCpsEnd(void);
void aprsKissCpsActivity(void);

// True while packets go to the PC and are taken from it. gps.c holds its NMEA
// lines back while this is true, so that they do not land between KISS frames.
bool aprsKissLinkIsOn(void);

// (MD-9600 port) True while the OpenGD77 Companion holds the link (it said
// HELLO within the last 35 seconds). It acknowledges the messages addressed to
// this station itself, so the radio leaves that to it.
bool aprsKissCompanionIsOn(void);

// (MD-9600 port) True for 15 seconds after each TRACK the radio obeyed: the
// companion is following a satellite with the radio and repeats the request
// at least every 5 seconds. Channel Watch makes no visit while this is true:
// one would take the radio off the satellite in the middle of a pass.
bool aprsKissIsTracked(void);

// For the diagnostics page: "off", "on" (by the USB KISS setting), "PC" (a
// program said HELLO), "CPS" (paused for the CPS) or "HS" (hotspot mode); and
// packets sent to the PC, taken from the PC and put on the air, and lost on the
// way to the PC because it was not reading.
const char *aprsKissStateName(void);
void aprsKissGetCounts(uint32_t *toPc, uint32_t *fromPc, uint32_t *lost);

#endif // _OPENGD77_APRS_KISS_H_
