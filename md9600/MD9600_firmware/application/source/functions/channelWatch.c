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
// ---------------------------------------------------------------------------

#include <stdio.h>
#include "functions/channelWatch.h"
#include "functions/aprsKissRadio.h"
#include "functions/settings.h"
#include "functions/ticks.h"

// The setting: one spare 16-bit field. A mark in the top five bits tells a
// channel kept from what a radio that never ran this holds there.
#define WATCH_KEPT_MARK       0xA800U
#define WATCH_KEPT_MARK_MASK  0xF800U
#define WATCH_KEPT_ON         0x0400U
#define WATCH_KEPT_CHANNEL    0x03FFU // the channel's number less one
#define WATCH_CHANNEL_MAX     1024

#define WATCH_REFRESH_MS       2000U  // the channel is read from the codeplug again this often: it is the user's to change
#define WATCH_IDLE_PERIOD_MS   25U    // the idle receiver's squelch voltage is read this often, as the radio's own is
#define WATCH_IDLE_NEEDED      2      // readings running that must show a signal
#define WATCH_IDLE_STARVED_MS  1000U  // no reading from the idle receiver for this long: look instead
#define WATCH_IDLE_STRIKES     3      // signals from the idle receiver that the radio found no carrier for, running
#define WATCH_QUIET_MS         300U   // the radio's own channel must have been quiet this long before a look
#define WATCH_LOOK_FM_MS       300U   // from the end of one look to the next
#define WATCH_LOOK_DMR_MS      400U
#define WATCH_CARRIER_AFTER_MS 60U    // after arriving, before the radio's own squelch reading means anything
#define WATCH_HEARD_FM_MS      700U   // the speaker must open within this of arriving (a tone takes a while to be known)
#define WATCH_HEARD_DMR_MS     1600U  // as the scan allows a DMR call
#define WATCH_STAY_MS          10000U // quiet for this long on the watched channel: back to where the radio was
#define WATCH_HOLD_MS          10000U // a channel left alone must be quiet this long before it is gone to again
#define WATCH_UNFOUNDED_MS     2000U  // after a visit that found no carrier, before the next

static struct
{
	bool     loaded;
	bool     on;
	bool     valid;      // the channel is there and the radio can receive it
	uint16_t channel;    // its number in the codeplug, 0: none
	channelWatchTarget_t target;
	uint32_t refreshedAt;

	// Looking for a signal.
	uint32_t idleNext;
	uint32_t idleLastReading;
	uint8_t  idleLow;
	uint8_t  idleStrikes;
	bool     idleDistrusted;
	uint32_t nextLook;
	uint32_t lastNotQuiet;
	uint32_t lastBusy;   // when the watched channel last had a signal
	bool     hold;       // left alone until it has been quiet
	uint32_t notBefore;  // no visit before this: the last one found nothing

	// On the watched channel because of a signal.
	bool     visiting;
	bool     byIdle;
	bool     heard;
	bool     carrierSeen;
	uint32_t arrivedAt;
	uint32_t lastActivity;
	int16_t  backZone;
	int16_t  backChannel;
	bool     backScan;

	// For the diagnostics page.
	char     method;
	uint8_t  lastNoise;
	uint16_t jumps;
	uint16_t unfounded;
} cw;

static void watchRearm(uint32_t now)
{
	cw.idleLow = 0;
	cw.idleNext = now;
	cw.idleLastReading = now;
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
	}
	cw.refreshedAt = now - WATCH_REFRESH_MS;
	cw.notBefore = now;
	watchRearm(now);
}

static void watchRefresh(uint32_t now)
{
	bool was = cw.valid;
	uint32_t freq = cw.target.rxFreq;

	cw.refreshedAt = now;
	cw.valid = ((cw.channel != 0) && kissRadioWatchTarget(cw.channel, &cw.target));
	if (cw.valid && ((was == false) || (cw.target.rxFreq != freq)))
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

void channelWatchSet(int channel, bool on)
{
	uint32_t now = ticksGetMillis();
	uint16_t kept = 0;

	cw.loaded = true;
	if ((channel < 1) || (channel > WATCH_CHANNEL_MAX))
	{
		channel = 0;
		on = false;
	}
	else
	{
		kept = (uint16_t) (WATCH_KEPT_MARK | (on ? WATCH_KEPT_ON : 0U) | (uint16_t) (channel - 1));
	}

	cw.channel = (uint16_t) channel;
	cw.on = on;
	cw.visiting = false;
	cw.hold = false;
	cw.notBefore = now;
	cw.idleStrikes = 0;
	cw.idleDistrusted = false;
	if (nonVolatileSettings.UNUSED_2 != (int16_t) kept)
	{
		settingsSet(nonVolatileSettings.UNUSED_2, (int16_t) kept);
	}

	watchRefresh(now);
	watchRearm(now);
}

// The radio goes to the watched channel, and remembers where it was.
static void watchGo(bool byIdle)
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
	cw.heard = false;
	cw.carrierSeen = false;
	cw.arrivedAt = ticksGetMillis();
	cw.lastActivity = cw.arrivedAt;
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

	// Somebody at the radio, or the PC, has moved it: it is theirs now. If the
	// channel they left is still busy, it does not pull the radio back.
	kissRadioWhere(&zone, &channel, name);
	if ((zone < 0) || (channel != (int) cw.channel))
	{
		cw.visiting = false;
		cw.hold = true;
		watchRearm(now);
		return;
	}

	if (hearing || ownSignal)
	{
		cw.lastBusy = now;
	}

	if (hearing || keyed || touched)
	{
		cw.lastActivity = now;
	}

	if (cw.heard == false)
	{
		if (hearing || keyed || touched)
		{
			cw.heard = true; // heard, or taken up by the person at the radio
			if (hearing)
			{
				cw.idleStrikes = 0;
			}
			return;
		}

		if ((cw.carrierSeen == false) && ((now - cw.arrivedAt) >= WATCH_CARRIER_AFTER_MS) && trxWatchCarrier())
		{
			cw.carrierSeen = true;
		}

		if ((now - cw.arrivedAt) >= (cw.target.digital ? WATCH_HEARD_DMR_MS : WATCH_HEARD_FM_MS))
		{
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
	bool otherBand;
	bool found = false;
	bool checked = false;
	bool byIdle = false;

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

	otherBand = (CHANNEL_WATCH_IS_VHF(own) != CHANNEL_WATCH_IS_VHF(cw.target.rxFreq));

	// The other band's receiver.
	if (otherBand && (cw.idleDistrusted == false))
	{
		if (trxWatchIdleReady(&cw.target))
		{
			if ((int32_t) (now - cw.idleNext) >= 0)
			{
				cw.idleNext = now + WATCH_IDLE_PERIOD_MS;
				cw.idleLastReading = now;
				cw.lastNoise = trxWatchIdleNoise(&cw.target);
				if (cw.lastNoise < cw.target.squelch)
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
				}
			}
		}
		else
		{
			cw.idleLow = 0;
		}
	}

	// A look with the radio's own receiver.
	if (trxWatchOwnQuiet(ownSignal) == false)
	{
		cw.lastNotQuiet = now;
	}

	if ((found == false) &&
			((otherBand == false) || cw.idleDistrusted || ((now - cw.idleLastReading) > WATCH_IDLE_STARVED_MS)) &&
			((now - cw.lastNotQuiet) >= WATCH_QUIET_MS) && ((int32_t) (now - cw.nextLook) >= 0) && kissRadioCanMove())
	{
		found = trxWatchLook(&cw.target, &cw.lastNoise);
		now = ticksGetMillis(); // the look took a while
		cw.nextLook = now + (cw.target.digital ? WATCH_LOOK_DMR_MS : WATCH_LOOK_FM_MS);
		cw.method = 'L';
		checked = true;
	}

	if (found)
	{
		cw.lastBusy = now;
		if ((cw.hold == false) && ((int32_t) (now - cw.notBefore) >= 0) && kissRadioCanMove())
		{
			watchGo(byIdle);
		}
	}
	else if (checked && cw.hold && ((now - cw.lastBusy) >= WATCH_HOLD_MS))
	{
		cw.hold = false;
	}
}

// "WI  n 98< 60 j12 f0": how it is looking (I the idle receiver, L looks, V on
// the watched channel, = the radio is on it anyway, T transmitting), h while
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
