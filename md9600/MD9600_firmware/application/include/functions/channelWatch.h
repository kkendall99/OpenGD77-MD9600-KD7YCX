/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * Channel Watch: one saved channel that the radio goes to when a signal
 * comes up on it. See channelWatch.c.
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

#ifndef _OPENGD77_CHANNEL_WATCH_H_
#define _OPENGD77_CHANNEL_WATCH_H_

#include "main.h"

// What is looked for: the watched channel's receive side, as its codeplug
// entry and the radio's squelch settings give it.
typedef struct
{
	uint32_t rxFreq;  // in tens of hertz, as the codeplug holds it
	uint32_t txFreq;  // where it transmits: a repeater's input
	bool     digital; // a DMR channel: its signal may come in bursts
	bool     wide;    // 25 kHz
	uint8_t  squelch; // the noise reading below which a signal is there
	bool     hasInput;     // it transmits on another frequency, one the radio can receive: watched as well
	uint8_t  inputSquelch; // the same reading for that frequency
} channelWatchTarget_t;

#define CHANNEL_WATCH_IS_VHF(f)  ((f) < 30000000U) // the radio's two receivers: below 300 MHz, and above

// --- For the screens and the main loop ------------------------------------

void channelWatchTick(bool ownSignal, bool touched); // every pass of the main loop: the radio's own channel has a signal; a key, a button or the knob was used
bool channelWatchIsOn(void);       // on, with a channel that can be watched
bool channelWatchIsVisiting(void); // on the watched channel because of a signal there, to go back when it has gone quiet
int  channelWatchChannel(void);    // the channel kept (its number in the codeplug), on or off; 0: none
bool channelWatchWanted(void);     // turned on, whether or not the channel kept can be watched now (the setting, as the PC shows it)
void channelWatchSet(int channel, bool on); // a new channel ends the tone scans wanted

// The tone scans: the output's (the receive tone) and the input's (the
// transmit tone, heard on the transmit frequency), each wanted until its tone
// is heard and written to the channel. Kept in the settings.
#define CHANNEL_WATCH_SCAN_OUT 1U
#define CHANNEL_WATCH_SCAN_IN  2U
void        channelWatchScanSet(uint8_t wanted); // CHANNEL_WATCH_SCAN_ bits; one wanted already carries on from where it was
uint8_t     channelWatchScanWanted(void);
const char *channelWatchScanWhy(void);           // why the last one would not start, NULL when it did
void        channelWatchScanPause(void);         // STOP from the PC: put aside until the next time

// For the diagnostics page: one line, CHANNEL_WATCH_DIAG_SIZE bytes at most.
#define CHANNEL_WATCH_DIAG_SIZE 22
void channelWatchDiagLine(char *line);

// --- What it needs from the rest of the firmware --------------------------

// aprsKissRadio.c: the codeplug and the screens.
bool        kissRadioWatchTarget(int channel, channelWatchTarget_t *target); // false: no such channel, or not one this radio receives
bool        kissRadioCanMove(void);                          // nobody is keyed, typing, or in a screen with unfinished work
const char *kissRadioGoToChannel(int channel);               // in the zone the radio is on if that holds it, else the first zone that does
const char *kissRadioGoBack(int zone, int channel, bool scan); // zone -1: the VFO; scan: start the zone's scan again
const char *kissRadioWatchToneScan(uint32_t inputHz, uint16_t fromTone); // the tone scan on the channel the radio is on, on inputHz when not 0, carried on from fromTone (CODEPLUG_CSS_TONE_NONE: the first); NULL, or why not
uint16_t    kissRadioToneScanAt(void);                       // the tone the scan is trying, CODEPLUG_CSS_TONE_NONE when none runs
uint8_t     kissRadioToneScanFound(void);                    // tones the tone scan has found and written, counted round
void        kissRadioWatchToneScanEnd(void);                 // the tone scan ended, the channel's tones as they were

// trx.c: the two receivers.
bool     trxWatchReceiversOff(void);  // transmitting, or about to
uint32_t trxWatchOwnFrequency(void);  // where the radio itself is listening
bool     trxWatchOwnQuiet(bool ownSignal); // nothing is being received and nothing is playing: the receiver can be borrowed
bool     trxWatchOwnFree(void);       // nothing is playing, and no scan has the receiver: it can be borrowed from what is being received, whose audio the look takes for its moment
bool     trxWatchHearing(void);       // the speaker is on for the receiver
bool     trxWatchCarrier(void);       // a signal above the squelch on the radio's own channel, whatever its tone
bool     trxWatchSignal(void);        // the same, as the main loop last found it, where the receiver is (the input, for its tone scan)
bool     trxWatchLook(const channelWatchTarget_t *target, uint8_t *noise);      // the radio's own receiver taken there and back; holds the main loop up meanwhile
bool     trxWatchIdleReady(const channelWatchTarget_t *target);                 // the other band's receiver is on the frequency and has settled
uint8_t  trxWatchIdleNoise(const channelWatchTarget_t *target);

#endif
