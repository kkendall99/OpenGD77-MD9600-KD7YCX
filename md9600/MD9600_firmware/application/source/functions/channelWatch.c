/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * Channel Watch: one saved channel that the radio goes to when a signal
 * comes up on it, whatever else it is doing, and leaves again when the
 * channel has gone quiet.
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

// ---------------------------------------------------------------------------
// The MD-9600 has two receivers, one for VHF and one for UHF, each with its
// own synthesiser and its own squelch (noise) voltage, and both are powered
// whenever the radio receives. The firmware only ever uses the one of the
// band it is on. That gives two ways to see a signal on the watched channel:
//
//   The other band's receiver. When the watched channel is on the band the
//   radio is NOT on, the idle receiver is set to it once and its squelch
//   voltage read 40 times a second. The radio's own receiver is not touched,
//   so this goes on while it plays FM or a DMR call.
//
//   A look. When both are on the same band there is one receiver for the two,
//   and it has to leave the radio's channel to look: there, wait for the
//   reading, and back, a few times a second, and only while the radio's own
//   channel is quiet, so nothing that is being heard is cut into. A look
//   holds the main loop up for as long as it takes (40 ms, 80 for a DMR
//   channel, whose signal may come in bursts).
//
// Both see a carrier, nothing more. Whether it has the channel's tone, or the
// right colour code and talk group, only the radio on that channel can tell:
// so it goes there and listens, and comes back at once when the speaker has
// stayed shut. The channel is then left alone until it has been quiet for a
// while, or every over of somebody else's conversation would pull the radio
// across again.
//
// When the radio arrives and finds no carrier at all, there is nothing to
// leave alone: it goes back and may be sent again two seconds later. Nobody
// has used the idle receiver before on this radio, and this is how one that
// shows what is not there gets found out: three such visits running, without
// ten quiet seconds from it in between, and it is not believed any more;
// looks are then used on both bands. And while it gives no reading at all (a
// scan across both bands keeps taking its synthesiser), looks fill in.
//
// The radio is never moved from under somebody: not while it transmits, not
// from a screen that holds unfinished work, not while digits are being typed
// (kissRadioCanMove(), the rule the PC is held to as well).
//
// A repeater's channel is two frequencies: its output, which the channel
// receives, and its input, which the stations using it send on. Both are
// watched, turn and turn about (the idle receiver a moment on each, every
// other look to each), and a signal on either brings the radio to the
// channel: a station near enough is heard on the input whether or not the
// repeater is. On the channel the radio listens to the output, as the channel
// always does. What came for the input is then looked for from there: found,
// the radio stays while either frequency is busy and ten seconds more; not
// found, with nothing on the output either, the visit had no ground. A
// carrier on the output that the speaker stays shut for still sends the
// radio back, whatever is on the input.
//
// The tone scans (set from the PC, one tick each in its Channel Watch window):
// the watched channel's output tone, the one the repeater sends, which
// becomes the channel's receive tone; and its input tone, the one stations
// send the repeater on the channel's transmit frequency, which becomes the
// transmit tone. Each stays wanted, kept in the settings with the channel,
// until its tone has been heard and written to the channel; nothing else
// gives it up, as a tone on a crowded channel may take days to catch. The
// output is scanned first.
//
// Nothing happens until a station comes up on the watched channel. The radio
// then goes there (or is there already), and each scan works only while its
// own frequency has a signal: the output's while a station is on the output,
// the input's while one is on the input. With none there is nothing to try a
// tone against, and going through the tones would only pass the right one
// by: the radio does nothing but wait until it has a signal to work with.
//
// A station heard through the repeater is often too far away to be heard on
// the input. Then nothing happens at all: the radio is on the output and
// plays the repeater, the input's scan still wanted. For the station that is
// near enough the input has to be looked at, as one receiver cannot be on
// both frequencies: a few times a second while the channel is quiet, as
// ever, and every two seconds while the repeater is being heard, for the
// input's scan only, the audio shut for the twentieth of a second a look
// takes (trxWatchLook()). A station found there, the scan takes the receiver
// to the input and tries tones for as long as the station is on it; a second
// and a half after it has gone the scan is put aside and the receiver is on
// the output again. The next station on the input carries on from the tone
// that one had reached, never from the top.
//
// The output's scan is on the frequency the radio would be on anyway, and
// waits there on its tone while the output is quiet: ten quiet seconds and
// the radio goes back (or, on the channel already, the scan is put aside),
// and the next time carries on likewise. With both wanted, the input goes
// first when it has a station, as one near enough to be heard there is the
// rarer: it is looked at before the output's scan starts, and again as soon
// as the output's tone is found. A key at the radio puts a scan aside until
// the next time; a scan that will not start, or is ended by anything else,
// is tried again a second later, and why it would not start is told to the
// PC.
// ---------------------------------------------------------------------------

#include <stdio.h>
#include "functions/channelWatch.h"
#include "functions/aprsKissRadio.h"
#include "functions/aprsKiss.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "functions/ticks.h"

// The setting: one spare 16-bit field. A mark in the top three bits tells a
// channel kept from what a radio that never ran this holds there. Until the
// tone scans the mark was five bits, 0xA800 under 0xF800: its last two are
// now the scans, the input's turned over, so that a value written then reads
// as no scan wanted.
#define WATCH_KEPT_MARK       0xA000U
#define WATCH_KEPT_MARK_MASK  0xE000U
#define WATCH_KEPT_SCAN_OUT   0x1000U // the output's tone is wanted
#define WATCH_KEPT_NO_SCAN_IN 0x0800U // the input's tone is NOT wanted
#define WATCH_KEPT_ON         0x0400U
#define WATCH_KEPT_CHANNEL    0x03FFU // the channel's number less one
#define WATCH_CHANNEL_MAX     1024

#define WATCH_REFRESH_MS       2000U  // the channel is read from the codeplug again this often: it is the user's to change
#define WATCH_IDLE_PERIOD_MS   25U    // the idle receiver's squelch voltage is read this often, as the radio's own is
#define WATCH_IDLE_NEEDED      2      // readings running that must show a signal
#define WATCH_IDLE_DWELL_MS    160U   // with an input to watch as well, the idle receiver stays this long on each: it settles, and four readings
#define WATCH_IDLE_STARVED_MS  1000U  // no reading from the idle receiver for this long: look instead
#define WATCH_IDLE_STRIKES     3      // signals from the idle receiver that the radio found no carrier for, running
#define WATCH_QUIET_MS         300U   // the radio's own channel must have been quiet this long before a look
#define WATCH_LOOK_FM_MS       300U   // from the end of one look to the next
#define WATCH_LOOK_DMR_MS      400U
#define WATCH_CARRIER_AFTER_MS 60U    // after arriving, before the radio's own squelch reading means anything
#define WATCH_VISIT_LOOK_MS    100U   // after arriving, before the first look at the input from the channel
#define WATCH_HEARD_FM_MS      700U   // the speaker must open within this of arriving (a tone takes a while to be known)
#define WATCH_HEARD_DMR_MS     1600U  // as the scan allows a DMR call
#define WATCH_STAY_MS          10000U // quiet for this long on the watched channel: back to where the radio was
#define WATCH_HOLD_MS          10000U // a channel left alone must be quiet this long before it is gone to again
#define WATCH_UNFOUNDED_MS     2000U  // after a visit that found no carrier, before the next
#define WATCH_SCAN_RETRY_MS    1000U  // a tone scan that would not start, or was ended by something else, is tried again after this
#define WATCH_BUSY_LOOK_MS     2000U  // while the repeater is being heard, from one look at its input to the next: each takes the audio for its moment
#define WATCH_INPUT_GONE_MS    1500U  // nobody on the input for this long: its scan is put aside, the receiver back on the output

static struct
{
	bool     loaded;
	bool     on;
	bool     valid;      // the channel is there and the radio can receive it
	uint16_t channel;    // its number in the codeplug, 0: none
	channelWatchTarget_t target;
	channelWatchTarget_t input; // its input as a place to listen: rxFreq is where the channel transmits
	bool     hasInput;
	uint32_t refreshedAt;

	// Looking for a signal.
	uint32_t idleNext;
	uint32_t idleLastReading;
	uint32_t idleSince;  // the idle receiver went to the frequency it is on
	uint8_t  idleSpot;   // which that is: 0 the output, 1 the input
	uint8_t  lookSpot;   // and which the next look goes to
	uint8_t  idleLow;
	uint8_t  idleStrikes;
	bool     idleDistrusted;
	uint32_t nextLook;
	uint32_t busyLookAt; // the last look at the input made while the channel was not quiet
	uint32_t lastNotQuiet;
	uint32_t lastBusy;   // when the watched channel last had a signal
	bool     hold;       // left alone until it has been quiet
	uint32_t notBefore;  // no visit before this: the last one found nothing

	// On the watched channel because of a signal.
	bool     visiting;
	bool     byIdle;
	bool     byInput;    // the signal was on the input
	bool     inputLooked; // the input has been looked at from the channel, or a scan started: what was seen of it before arriving is old
	bool     heard;
	bool     carrierSeen;
	uint32_t arrivedAt;
	uint32_t lastActivity;
	int16_t  backZone;
	int16_t  backChannel;
	bool     backScan;

	// The tone scans (CHANNEL_WATCH_SCAN_OUT, _IN): wanted, kept in the settings,
	uint8_t  scanWanted;
	uint16_t fromOut;    // and the tone each had reached, carried on from next time
	uint16_t fromIn;
	uint8_t  scanning;   // the one this file started and follows, 0: none
	uint8_t  foundAt;    // the tone scan's count of tones found, when it started
	uint32_t scanHeardAt; // its frequency last had a signal
	uint32_t retryAt;    // not started before this
	bool     scanPaused; // a key at the radio ended it: not again until the next time
	const char *scanWhy; // why it would not start last time, NULL: it did

	// For the diagnostics page.
	char     method;
	uint8_t  lastNoise;
	uint16_t jumps;
	uint16_t unfounded;
} cw;

// The two frequencies of the watched channel: 0 its output, 1 its input.
#define WATCH_SPOT(i)  (((i) == 0) ? &cw.target : &cw.input)

static void watchRearm(uint32_t now)
{
	cw.idleLow = 0;
	cw.idleNext = now;
	cw.idleLastReading = now;
	cw.idleSince = now;
	cw.nextLook = now + WATCH_LOOK_FM_MS;
	cw.lastNotQuiet = now;
}

static void watchLoad(uint32_t now)
{
	uint16_t kept = (uint16_t) nonVolatileSettings.UNUSED_2;

	cw.loaded = true;
	if ((kept & WATCH_KEPT_MARK_MASK) == WATCH_KEPT_MARK)
	{
		cw.channel = (uint16_t) ((kept & WATCH_KEPT_CHANNEL) + 1U);
		cw.on = ((kept & WATCH_KEPT_ON) != 0);
		cw.scanWanted = (uint8_t) (((kept & WATCH_KEPT_SCAN_OUT) ? CHANNEL_WATCH_SCAN_OUT : 0) | ((kept & WATCH_KEPT_NO_SCAN_IN) ? 0 : CHANNEL_WATCH_SCAN_IN));
	}
	cw.fromOut = cw.fromIn = CODEPLUG_CSS_TONE_NONE;
	cw.refreshedAt = now - WATCH_REFRESH_MS;
	cw.notBefore = now;
	watchRearm(now);
}

static void watchRefresh(uint32_t now)
{
	bool was = cw.valid;
	uint32_t freq = cw.target.rxFreq;
	uint32_t inputFreq = (cw.hasInput ? cw.input.rxFreq : 0U);

	cw.refreshedAt = now;
	cw.valid = ((cw.channel != 0) && kissRadioWatchTarget(cw.channel, &cw.target));
	cw.hasInput = (cw.valid && cw.target.hasInput);
	if (cw.hasInput)
	{
		cw.input = cw.target;
		cw.input.rxFreq = cw.target.txFreq;
		cw.input.squelch = cw.target.inputSquelch;
	}

	if (cw.valid && ((was == false) || (cw.target.rxFreq != freq) || ((cw.hasInput ? cw.input.rxFreq : 0U) != inputFreq)))
	{
		watchRearm(now);
	}
}

bool channelWatchIsOn(void)
{
	// A screen may ask before the main loop's first pass here: the header's mark.
	if (cw.loaded == false)
	{
		uint32_t now = ticksGetMillis();

		watchLoad(now);
		if (cw.on)
		{
			watchRefresh(now);
		}
	}

	return (cw.on && cw.valid);
}

bool channelWatchIsVisiting(void)
{
	return (cw.on && cw.valid && cw.visiting);
}

int channelWatchChannel(void)
{
	if (cw.loaded == false)
	{
		watchLoad(ticksGetMillis());
	}

	return cw.channel;
}

bool channelWatchWanted(void)
{
	if (cw.loaded == false)
	{
		watchLoad(ticksGetMillis());
	}

	return (cw.on && (cw.channel != 0));
}

// The setting written, as it now is.
static void watchSave(void)
{
	uint16_t kept = 0;

	if (cw.channel != 0)
	{
		kept = (uint16_t) (WATCH_KEPT_MARK | ((cw.scanWanted & CHANNEL_WATCH_SCAN_OUT) ? WATCH_KEPT_SCAN_OUT : 0U) |
				((cw.scanWanted & CHANNEL_WATCH_SCAN_IN) ? 0U : WATCH_KEPT_NO_SCAN_IN) | (cw.on ? WATCH_KEPT_ON : 0U) | (uint16_t) (cw.channel - 1U));
	}

	if (nonVolatileSettings.UNUSED_2 != (int16_t) kept)
	{
		settingsSet(nonVolatileSettings.UNUSED_2, (int16_t) kept);
	}
}

void channelWatchSet(int channel, bool on)
{
	uint32_t now = ticksGetMillis();

	cw.loaded = true;
	if ((channel < 1) || (channel > WATCH_CHANNEL_MAX))
	{
		channel = 0;
		on = false;
	}

	if (channel != (int) cw.channel)
	{
		cw.scanWanted = 0; // the scans were for the channel before
	}

	if ((cw.scanning != 0) && ((on == false) || (channel != (int) cw.channel)))
	{
		cw.scanning = 0;
		kissRadioWatchToneScanEnd(); // the radio stays where it is, as when the watch is turned off on a visit
	}

	cw.channel = (uint16_t) channel;
	cw.on = on;
	cw.visiting = false;
	cw.hold = false;
	cw.notBefore = now;
	cw.idleStrikes = 0;
	cw.idleDistrusted = false;
	watchSave();

	watchRefresh(now);
	watchRearm(now);
}

// A scan wanted already keeps the tone it has reached: saving the window
// again does not begin the list again from the top. One newly wanted begins
// there (the user's way to have another go, after a tone of the wrong
// repeater was caught).
void channelWatchScanSet(uint8_t wanted)
{
	wanted &= (CHANNEL_WATCH_SCAN_OUT | CHANNEL_WATCH_SCAN_IN);
	if ((cw.scanWanted & CHANNEL_WATCH_SCAN_OUT) == 0)
	{
		cw.fromOut = CODEPLUG_CSS_TONE_NONE;
	}
	if ((cw.scanWanted & CHANNEL_WATCH_SCAN_IN) == 0)
	{
		cw.fromIn = CODEPLUG_CSS_TONE_NONE;
	}

	cw.scanWanted = ((cw.channel != 0) ? wanted : 0);
	if ((cw.scanning != 0) && ((cw.scanWanted & cw.scanning) == 0))
	{
		cw.scanning = 0;
		kissRadioWatchToneScanEnd(); // unticked while it ran: the channel keeps the tone it had
	}
	cw.scanPaused = false;
	cw.scanWhy = NULL;
	cw.retryAt = ticksGetMillis();
	watchSave();
}

uint8_t channelWatchScanWanted(void)
{
	if (cw.loaded == false)
	{
		watchLoad(ticksGetMillis());
	}

	return cw.scanWanted;
}

const char *channelWatchScanWhy(void)
{
	return cw.scanWhy;
}

// STOP from the PC on a tone scan: one of the watch's is put aside until the next time, as by a key.
void channelWatchScanPause(void)
{
	if (cw.scanning != 0)
	{
		cw.scanPaused = true;
	}
}

// The input looked at from the watched channel, the radio's receiver there
// and back.
static bool watchLookAtInput(uint32_t *now, bool busy)
{
	bool found = trxWatchLook(&cw.input, &cw.lastNoise);

	*now = ticksGetMillis(); // the look took a while
	cw.nextLook = *now + (cw.target.digital ? WATCH_LOOK_DMR_MS : WATCH_LOOK_FM_MS);
	if (busy)
	{
		cw.busyLookAt = *now;
	}
	cw.inputLooked = true;
	if (found)
	{
		cw.lastBusy = *now;
	}
	return found;
}

// When it is due. While the channel is quiet a look costs nothing. While the
// repeater is being heard it takes the audio for its moment, and is made only
// for the input's tone scan (forScan), every two seconds: a station near
// enough to be heard on the input is found that way, and one too far away
// leaves the radio playing the repeater, nothing else happening.
static bool watchInputLook(uint32_t *now, bool quiet, bool forScan)
{
	if ((cw.hasInput == false) || (cw.scanning != 0) || kissRadioToneScanning() || trxWatchReceiversOff() ||
			((int32_t) (*now - cw.nextLook) < 0) || (kissRadioCanMove() == false))
	{
		return false;
	}

	if (quiet == false)
	{
		if ((forScan == false) || cw.target.digital || ((*now - cw.busyLookAt) < WATCH_BUSY_LOOK_MS) || (trxWatchOwnFree() == false))
		{
			return false;
		}
	}

	return watchLookAtInput(now, (quiet == false));
}

// The tone scans, on the watched channel, each pass while the radio is on it
// (visiting, or there already): followed while they run, and started for a
// station on the air. outBusy, inBusy: one is on the output, on the input, as
// far as is known. Each scan starts only for a station on its own frequency.
static void watchScanTick(uint32_t now, bool touched, bool outBusy, bool inBusy)
{
	bool running = kissRadioToneScanning();
	uint8_t choice = 0;

	if (cw.scanning != 0)
	{
		if (kissRadioToneScanFound() != cw.foundAt)
		{
			// Heard, and written to the channel by its screen: that scan is
			// done. The other, if wanted, starts when its own frequency has a
			// station: the input is looked at at once, the next pass.
			cw.scanWanted &= (uint8_t) ~cw.scanning;
			cw.scanning = 0;
			watchSave();
			cw.nextLook = now;
			cw.busyLookAt = now - WATCH_BUSY_LOOK_MS;
			return;
		}
		else if (running == false)
		{
			cw.scanning = 0; // ended by a key at the radio, STOP from the PC (channelWatchScanPause()), or the screen reading the channel again
			if (touched)
			{
				cw.scanPaused = true;
			}
			cw.retryAt = now + WATCH_SCAN_RETRY_MS;
			return;
		}
		else
		{
			if (cw.scanning == CHANNEL_WATCH_SCAN_OUT)
			{
				cw.fromOut = kissRadioToneScanAt();
			}
			else
			{
				cw.fromIn = kissRadioToneScanAt();
			}

			if (trxWatchSignal())
			{
				cw.scanHeardAt = now;
			}
			else if (cw.scanning == CHANNEL_WATCH_SCAN_IN)
			{
				// Nobody on the input any more: there is nothing to try a tone
				// against. The scan is put aside, the tone it had reached kept,
				// and the receiver is on the output again, where the repeater
				// may still be heard. Still wanted: the next station on the
				// input carries on.
				if ((now - cw.scanHeardAt) >= WATCH_INPUT_GONE_MS)
				{
					cw.scanning = 0;
					kissRadioWatchToneScanEnd();
					cw.busyLookAt = now;
				}
			}
			else if ((cw.visiting == false) && ((now - cw.scanHeardAt) >= WATCH_STAY_MS))
			{
				// On the channel already: quiet for a while, the scan is put
				// aside and the speaker is the user's again, until the next
				// signal.
				cw.scanning = 0;
				kissRadioWatchToneScanEnd();
			}
			return;
		}
	}

	if ((cw.scanWanted & CHANNEL_WATCH_SCAN_IN) && inBusy)
	{
		choice = CHANNEL_WATCH_SCAN_IN;
	}
	else if ((cw.scanWanted & CHANNEL_WATCH_SCAN_OUT) && outBusy)
	{
		choice = CHANNEL_WATCH_SCAN_OUT;
	}

	if ((choice == 0) || cw.scanPaused || running || ((int32_t) (now - cw.retryAt) < 0) || trxWatchReceiversOff())
	{
		return;
	}

	// Both wanted, and the output's about to start: the input is looked at
	// first, and its scan is the one that starts if a station is on it.
	if ((choice == CHANNEL_WATCH_SCAN_OUT) && (cw.scanWanted & CHANNEL_WATCH_SCAN_IN) && cw.hasInput)
	{
		if (cw.visiting && ((now - cw.arrivedAt) < WATCH_VISIT_LOOK_MS))
		{
			return; // a moment after arriving
		}

		if (kissRadioCanMove() && trxWatchOwnFree())
		{
			if (watchLookAtInput(&now, true))
			{
				choice = CHANNEL_WATCH_SCAN_IN;
			}
		}
	}

	cw.scanning = choice;
	if ((cw.scanning == CHANNEL_WATCH_SCAN_IN) && (cw.target.txFreq == cw.target.rxFreq))
	{
		cw.scanning = 0;
		cw.scanWhy = "no input"; // the channel has been made simplex since
		return;
	}
	cw.foundAt = kissRadioToneScanFound();
	cw.scanWhy = kissRadioWatchToneScan(((cw.scanning == CHANNEL_WATCH_SCAN_IN) ? (cw.target.txFreq * 10U) : 0U),
			((cw.scanning == CHANNEL_WATCH_SCAN_IN) ? cw.fromIn : cw.fromOut));
	if (cw.scanWhy != NULL)
	{
		cw.scanning = 0;
		cw.retryAt = now + WATCH_SCAN_RETRY_MS;
		return;
	}
	cw.scanHeardAt = now;
	cw.inputLooked = true;
}

// The radio goes to the watched channel, and remembers where it was.
static void watchGo(bool byIdle, bool byInput)
{
	char name[KISS_RADIO_NAME_SIZE];
	int zone;
	int channel;
	bool scan;

	kissRadioWhere(&zone, &channel, name);
	scan = ((zone >= 0) && (kissRadioScanState() != KISS_SCAN_OFF) && (kissRadioToneScanning() == false));

	cw.visiting = true; // before the move: the channel screen draws the header's mark on the way
	if (kissRadioGoToChannel(cw.channel) != NULL)
	{
		cw.visiting = false;
		return; // refused. If the signal is still there on a later pass, it is tried again
	}

	cw.backZone = (int16_t) zone;
	cw.backChannel = (int16_t) channel;
	cw.backScan = scan;
	cw.byIdle = byIdle;
	cw.byInput = byInput;
	cw.inputLooked = false;
	cw.heard = false;
	cw.carrierSeen = false;
	cw.scanPaused = false;
	cw.arrivedAt = ticksGetMillis();
	cw.lastActivity = cw.arrivedAt;
	cw.nextLook = cw.arrivedAt + WATCH_VISIT_LOOK_MS;
	cw.busyLookAt = cw.arrivedAt - WATCH_BUSY_LOOK_MS; // the first look whatever is being heard
	if (cw.jumps < 0xFFFFU)
	{
		cw.jumps++;
	}
}

// Back to where the radio was. leaveAlone: there is a signal, but not one the
// speaker opens for, so the channel is left until it has been quiet.
// unfounded: there was no carrier at all, so the next visit waits a little.
static void watchGoBack(bool leaveAlone, bool unfounded)
{
	uint32_t now;

	if (kissRadioCanMove() == false)
	{
		return; // somebody is in a screen with work in it: when they are out of it
	}

	cw.visiting = false; // before the move, for the header's mark
	cw.scanning = 0; // the move ends it, the tone it had reached kept (watchScanTick())
	kissRadioGoBack(cw.backZone, cw.backChannel, cw.backScan); // if that place has gone meanwhile, the radio stays here
	now = ticksGetMillis();
	cw.hold = leaveAlone;
	if (leaveAlone)
	{
		cw.lastBusy = now;
	}
	cw.notBefore = (unfounded ? (now + WATCH_UNFOUNDED_MS) : now);
	watchRearm(now);
}

static void watchVisit(uint32_t now, bool ownSignal, bool touched)
{
	char name[KISS_RADIO_NAME_SIZE];
	int zone;
	int channel;
	bool hearing = trxWatchHearing();
	bool keyed = trxWatchReceiversOff();
	bool settled = ((now - cw.arrivedAt) >= WATCH_CARRIER_AFTER_MS);
	bool inputNow = false;
	bool carrier;

	// Somebody at the radio, or the PC, has moved it: it is theirs now. If the
	// channel they left is still busy, it does not pull the radio back.
	kissRadioWhere(&zone, &channel, name);
	if ((zone < 0) || (channel != (int) cw.channel))
	{
		cw.visiting = false;
		cw.scanning = 0;
		cw.hold = true;
		watchRearm(now);
		return;
	}

	// The input, looked at from here while no tone scan has the receiver: a
	// station on it keeps the radio on the channel, and is what the input's
	// tone scan works on. While the repeater is being heard, for that scan only.
	inputNow = watchInputLook(&now, trxWatchOwnQuiet(ownSignal), ((cw.scanWanted & CHANNEL_WATCH_SCAN_IN) && (cw.scanPaused == false)));

	// A visit made for the output starts that scan on arriving, as the signal
	// was there a moment ago. One made for the input has its station on the
	// input, seen from where the radio was, until the input has been looked at
	// from here; the output's scan waits for the receiver to say the output
	// is busy as well.
	if (cw.byInput)
	{
		if (settled)
		{
			watchScanTick(now, touched, (ownSignal || cw.carrierSeen), (inputNow || (cw.inputLooked == false)));
		}
	}
	else
	{
		watchScanTick(now, touched, true, inputNow);
	}

	// While a tone scan runs the speaker is shut: a signal where it listens
	// is what is heard.
	carrier = ((cw.scanning != 0) && settled && trxWatchSignal());
	if (carrier)
	{
		cw.carrierSeen = true;
	}

	if (hearing || ownSignal)
	{
		cw.lastBusy = now;
	}

	if (hearing || keyed || touched || carrier || inputNow)
	{
		cw.lastActivity = now;
	}

	if (cw.heard == false)
	{
		if (hearing || keyed || touched || carrier || inputNow)
		{
			cw.heard = true; // heard, or taken up by the person at the radio
			if (hearing || inputNow || (carrier && ((cw.scanning == CHANNEL_WATCH_SCAN_OUT) || cw.byInput)))
			{
				cw.idleStrikes = 0;
			}
			return;
		}

		if ((cw.carrierSeen == false) && settled && trxWatchCarrier())
		{
			cw.carrierSeen = true;
		}

		if ((now - cw.arrivedAt) >= (cw.target.digital ? WATCH_HEARD_DMR_MS : WATCH_HEARD_FM_MS))
		{
			// Made for the input, with nothing on the output: no verdict until
			// the input has been looked at from here (a voice prompt may be
			// keeping the receiver), or the scan on it has listened.
			if (cw.byInput && (cw.carrierSeen == false) && (cw.inputLooked == false) && (cw.scanning == 0))
			{
				return;
			}

			if (cw.carrierSeen)
			{
				cw.idleStrikes = 0; // a signal, though not one for this channel's speaker
			}
			else
			{
				if (cw.unfounded < 0xFFFFU)
				{
					cw.unfounded++;
				}

				if (cw.byIdle && (++cw.idleStrikes >= WATCH_IDLE_STRIKES))
				{
					cw.idleDistrusted = true;
				}
			}
			watchGoBack(cw.carrierSeen, (cw.carrierSeen == false));
		}
		return;
	}

	if ((now - cw.lastActivity) >= WATCH_STAY_MS)
	{
		watchGoBack(false, false);
	}
}

void channelWatchTick(bool ownSignal, bool touched)
{
	uint32_t now = ticksGetMillis();
	uint32_t own;
	int spots;
	bool starved;
	bool forIdle[2];
	bool forLook[2];
	bool found = false;
	bool checked = false;
	bool byIdle = false;
	bool byInput = false;

	if (cw.loaded == false)
	{
		watchLoad(now);
	}

	if (cw.on == false)
	{
		cw.visiting = false;
		return;
	}

	if (((now - cw.refreshedAt) >= WATCH_REFRESH_MS) && kissRadioCanMove())
	{
		watchRefresh(now);
	}

	if (cw.valid == false)
	{
		cw.visiting = false;
		return;
	}

	if (cw.visiting)
	{
		cw.method = 'V';
		watchVisit(now, ownSignal, touched);
		return;
	}

	if (trxWatchReceiversOff())
	{
		cw.idleLow = 0;
		cw.lastNotQuiet = now;
		cw.method = 'T';
		return;
	}

	// The PC is keeping the radio on a satellite (TRACK, aprsKiss.c): a visit
	// would take the radio off it in the middle of a pass, so the watch
	// stands down until 15 seconds after the last TRACK.
	if (aprsKissIsTracked())
	{
		cw.idleLow = 0;
		cw.lastNotQuiet = now;
		cw.method = 'S';
		return;
	}

	// On the watched channel already, by the user's choice: the tone scans
	// start there with a signal on it. While one runs on the input the
	// receiver is elsewhere, so the channel is known by its number.
	if (cw.scanWanted != 0)
	{
		char name[KISS_RADIO_NAME_SIZE];
		int zone;
		int channel;

		kissRadioWhere(&zone, &channel, name);
		if ((zone >= 0) && (channel == (int) cw.channel))
		{
			if (ownSignal || trxWatchHearing())
			{
				cw.lastBusy = now;
				cw.hold = true;
			}
			else if (cw.scanPaused && (cw.scanning == 0) && ((now - cw.lastBusy) >= WATCH_STAY_MS))
			{
				cw.scanPaused = false; // put aside by a key: the next signal after a quiet while is the next time
			}

			// The input's scan is wanted: only a station on the input starts
			// it, so the input is looked at from here (watchInputLook()).
			if (trxWatchOwnQuiet(ownSignal) == false)
			{
				cw.lastNotQuiet = now;
			}

			if ((cw.scanWanted & CHANNEL_WATCH_SCAN_IN) && (cw.scanPaused == false))
			{
				found = watchInputLook(&now, ((now - cw.lastNotQuiet) >= WATCH_QUIET_MS), true);
				if (found)
				{
					cw.hold = true;
				}
			}

			watchScanTick(now, touched, (ownSignal && kissRadioCanMove()), found);
			cw.method = '=';
			return;
		}
		cw.scanning = 0;
	}

	own = trxWatchOwnFrequency();
	if (own == cw.target.rxFreq)
	{
		// The radio is listening there itself. Left while somebody is talking,
		// it is not pulled straight back.
		if (ownSignal || trxWatchHearing())
		{
			cw.lastBusy = now;
			cw.hold = true;
		}
		cw.idleLow = 0;
		cw.lastNotQuiet = now;
		cw.method = '=';
		return;
	}

	// The frequencies to look for: the output, and the input when the channel
	// has one (and the radio is not listening there itself).
	spots = ((cw.hasInput && (own != cw.input.rxFreq)) ? 2 : 1);
	starved = ((now - cw.idleLastReading) > WATCH_IDLE_STARVED_MS);
	for (int i = 0; i < 2; i++)
	{
		bool otherBand = (CHANNEL_WATCH_IS_VHF(own) != CHANNEL_WATCH_IS_VHF(WATCH_SPOT(i)->rxFreq));

		forIdle[i] = ((i < spots) && otherBand && (cw.idleDistrusted == false));
		forLook[i] = ((i < spots) && ((otherBand == false) || cw.idleDistrusted || starved));
	}

	// The other band's receiver, a while on each when both are for it.
	if (forIdle[0] || forIdle[1])
	{
		const channelWatchTarget_t *spot;

		if ((forIdle[cw.idleSpot] == false) || (forIdle[cw.idleSpot ^ 1U] && ((now - cw.idleSince) >= WATCH_IDLE_DWELL_MS)))
		{
			cw.idleSpot ^= 1U;
			cw.idleSince = now;
			cw.idleLow = 0;
		}

		spot = WATCH_SPOT(cw.idleSpot);
		if (trxWatchIdleReady(spot))
		{
			if ((int32_t) (now - cw.idleNext) >= 0)
			{
				cw.idleNext = now + WATCH_IDLE_PERIOD_MS;
				cw.idleLastReading = now;
				cw.lastNoise = trxWatchIdleNoise(spot);
				if (cw.lastNoise < spot->squelch)
				{
					if (cw.idleLow < 0xFFU)
					{
						cw.idleLow++;
					}
				}
				else
				{
					cw.idleLow = 0;
					if ((cw.idleStrikes != 0) && ((now - cw.lastBusy) >= WATCH_HOLD_MS))
					{
						cw.idleStrikes = 0; // it has shown ten quiet seconds: it is not stuck
					}
				}

				cw.method = 'I';
				checked = true;
				if (cw.idleLow >= WATCH_IDLE_NEEDED)
				{
					found = true;
					byIdle = true;
					byInput = (cw.idleSpot != 0);
				}
			}
		}
		else
		{
			cw.idleLow = 0;
		}
	}
	else
	{
		cw.idleLow = 0;
	}

	// A look with the radio's own receiver, every other one to each when both are for it.
	if (trxWatchOwnQuiet(ownSignal) == false)
	{
		cw.lastNotQuiet = now;
	}

	if ((found == false) && (forLook[0] || forLook[1]) &&
			((now - cw.lastNotQuiet) >= WATCH_QUIET_MS) && ((int32_t) (now - cw.nextLook) >= 0) && kissRadioCanMove())
	{
		bool both = (forLook[0] && forLook[1]);
		uint32_t wait = (cw.target.digital ? WATCH_LOOK_DMR_MS : WATCH_LOOK_FM_MS);

		if (forLook[cw.lookSpot] == false)
		{
			cw.lookSpot ^= 1U;
		}

		found = trxWatchLook(WATCH_SPOT(cw.lookSpot), &cw.lastNoise);
		byInput = (cw.lookSpot != 0);
		if (both)
		{
			cw.lookSpot ^= 1U;
			wait = ((wait * 2U) / 3U); // two to look at: a little oftener, so that each is seen twice a second
		}
		now = ticksGetMillis(); // the look took a while
		cw.nextLook = now + wait;
		cw.method = 'L';
		checked = true;
	}

	if (found)
	{
		cw.lastBusy = now;
		if ((cw.hold == false) && ((int32_t) (now - cw.notBefore) >= 0) && kissRadioCanMove())
		{
			watchGo(byIdle, byInput);
		}
	}
	else if (checked && cw.hold && ((now - cw.lastBusy) >= WATCH_HOLD_MS))
	{
		cw.hold = false;
	}
}

// "WI  n 98< 60 j12 f0": how it is looking (I the idle receiver, L looks, V on
// the watched channel, = the radio is on it anyway, T transmitting, S stood
// down while the PC keeps the radio on a satellite), h while
// the channel is left alone or ! when the idle receiver is not believed, the
// last noise reading against the squelch it must fall below, how often the
// radio went there, and how often it found no carrier when it did.
void channelWatchDiagLine(char *line)
{
	if (cw.on == false)
	{
		snprintf(line, CHANNEL_WATCH_DIAG_SIZE, "Watch off");
		return;
	}

	if (cw.valid == false)
	{
		snprintf(line, CHANNEL_WATCH_DIAG_SIZE, "Watch: no channel");
		return;
	}

	snprintf(line, CHANNEL_WATCH_DIAG_SIZE, "W%c%c n%3u<%3u j%u f%u", ((cw.method != 0) ? cw.method : '-'),
			(cw.idleDistrusted ? '!' : (cw.hold ? 'h' : ' ')), (unsigned) cw.lastNoise, (unsigned) cw.target.squelch,
			(unsigned) (cw.jumps % 1000U), (unsigned) (cw.unfounded % 100U));
}
