/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The band scan: a range of frequencies read for signal strength as fast as
 * the receiver allows, for the OpenGD77 Companion's waterfall.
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
// This radio has no wide receiver: a 12.5 or 25 kHz filter and one signal
// strength voltage for each band. A band is therefore seen one frequency at a
// time: tune, wait for the synthesiser and the strength voltage, read, on to
// the next. Nothing is drawn and nothing is sent to the radio's display
// meanwhile; the readings go to the PC, which draws them.
//
// The PC says where (SWEEP start, aprsKiss.c): the first and last frequency,
// the step, the filter and the wait. Every frequency of the range is read in
// turn, pass after pass, until the PC says stop or the radio is wanted for
// something else. The wait is the PC's to choose because nobody has measured
// what this receiver needs: it is found by lowering it until a steady signal
// starts to read low.
//
// Which receiver. The radio has two, one for each band, both powered.
//   - Its own: the one it is listening with. It is taken off its channel,
//     the speaker is shut and the squelch is not looked at, until the scan
//     ends and the receiver is put back where the radio is. Nothing else
//     about the radio changes: its channel, its screen, its settings.
//   - The other band's, when the PC asks for that and the range is on the
//     band the radio is not on: the radio goes on listening to its channel
//     while the idle receiver scans (as Channel Watch uses it).
//
// The radio is given back at once, with the reason told to the PC (SWEEP
// end): at a key, a button, the knob or the PTT; when anything moves the
// radio (the PC's own requests, Channel Watch); when one of the radio's own
// scans starts; and before any transmission. A packet of the radio's own
// (its beacon, a message, an acknowledgement, a frame from the PC) first
// gets the receiver back on the channel and waits for its squelch, so that
// it does not go out over somebody.
// ---------------------------------------------------------------------------

#include <string.h>
#include "functions/bandScan.h"
#include "functions/aprs.h"
#include "functions/aprsKissRadio.h"
#include "functions/ticks.h"

#define SCAN_FRAME_AGE_MS   50U // a reading waits no longer than this for its frame to fill
#define SCAN_FRAME_ENOUGH   60  // readings that make a frame at once
#define SCAN_SETTLE_MS      60U // after the radio's own receiver is back, before its squelch says anything

#define SCAN_IS_VHF(f)      ((f) < 30000000U) // the radio's two receivers: below 300 MHz, and above

static struct
{
	bool        running;
	bool        idle;      // with the other band's receiver: the radio's own is left alone
	bool        vhf;
	bool        wide;
	uint8_t     id;
	uint8_t     waitMs;
	uint32_t    lo;
	uint32_t    step;
	uint16_t    looks;     // readings to one pass of the range
	uint16_t    at;        // the reading the receiver is tuned for
	uint8_t     pass;
	uint32_t    tunedAt;
	uint32_t    ownFreq;   // where the radio was, and in what mode, when its receiver was taken
	int         ownMode;

	// Readings waiting to go to the PC: outLen of them, the first being
	// reading outFirst of pass outPass, the rest following on.
	uint16_t    outFirst;
	uint8_t     outPass;
	uint16_t    outLen;
	uint32_t    outSince;
	bool        outBroken; // a reading found no room: the next starts a new frame

	const char *ended;     // why the radio ended it, until the PC has been told
	bool        settling;  // the radio's own receiver is only just back
	uint32_t    backAt;
} bs;

// Not in main RAM, which is short. Neither loaded nor cleared: only the first
// outLen bytes mean anything.
__attribute__((section(".ccmbuffers"))) static uint8_t bsOut[BAND_SCAN_FRAME_LOOKS];

static uint32_t scanFrequency(uint16_t look)
{
	return (bs.lo + ((uint32_t) look * bs.step));
}

static void scanKeep(uint8_t level)
{
	if (bs.outLen == 0)
	{
		bs.outFirst = bs.at;
		bs.outPass = bs.pass;
		bs.outSince = ticksGetMillis();
		bs.outBroken = false;
	}
	else if (bs.outBroken || (bs.outLen >= BAND_SCAN_FRAME_LOOKS))
	{
		// The PC is not collecting. What waits is kept, this one is lost,
		// and the readings after it cannot follow on from what waits.
		bs.outBroken = true;
		return;
	}

	bsOut[bs.outLen++] = level;
}

const char *bandScanStart(const bandScanAsk_t *ask)
{
	uint32_t looks;
	bool vhf = SCAN_IS_VHF(ask->lo);

	if ((ask->step < BAND_SCAN_STEP_MIN) || (ask->hi < ask->lo) || (ask->waitMs < BAND_SCAN_WAIT_MIN) || (ask->waitMs > BAND_SCAN_WAIT_MAX))
	{
		return "bad request";
	}

	if (trxBandScanCanTune(ask->lo, ask->hi) == false)
	{
		return "out of band";
	}

	looks = (((ask->hi - ask->lo) / ask->step) + 1U);
	if (looks > BAND_SCAN_LOOKS_MAX)
	{
		return "too wide";
	}

	// A scan already running is replaced, when this one can start.
	if (trxBandScanTransmitting() || (aprsTxProgress != APRS_TX_IDLE))
	{
		return "transmitting";
	}

	if (kissRadioCanMove() == false)
	{
		return "menu open";
	}

	if (bs.running)
	{
		bandScanStop(NULL);
	}

	// A scan of the radio's own would take the receiver back with every channel.
	kissRadioEndScans();

	memset(&bs, 0, sizeof(bs));
	bs.vhf = vhf;
	bs.idle = (ask->idle && (SCAN_IS_VHF(trxBandScanOwnFrequency()) != vhf));
	bs.wide = ask->wide;
	bs.id = ask->id;
	bs.waitMs = ask->waitMs;
	bs.lo = ask->lo;
	bs.step = ask->step;
	bs.looks = (uint16_t) looks;
	bs.ownFreq = trxBandScanOwnFrequency();
	bs.ownMode = trxBandScanOwnMode();

	trxBandScanBegin(bs.vhf, bs.wide, bs.idle);
	trxBandScanTune(scanFrequency(0), bs.wide, bs.idle);
	bs.tunedAt = ticksGetMillis();
	bs.running = true;
	return NULL;
}

void bandScanStop(const char *why)
{
	if (bs.running == false)
	{
		return;
	}

	bs.running = false;
	bs.outLen = 0;
	bs.ended = why;
	trxBandScanEnd(bs.idle);
	if (bs.idle == false)
	{
		bs.settling = true;
		bs.backAt = ticksGetMillis();
	}
}

bool bandScanIsRunning(void)
{
	return bs.running;
}

bool bandScanHasReceiver(void)
{
	return (bs.running && (bs.idle == false));
}

bool bandScanJustBack(void)
{
	if (bs.settling && ((ticksGetMillis() - bs.backAt) >= SCAN_SETTLE_MS))
	{
		bs.settling = false;
	}

	return bs.settling;
}

// A key, a button, the knob or the PTT at the radio (the main loop, before
// the screen or the transmitter acts on it): somebody wants the radio.
void bandScanTouched(void)
{
	if (bs.running && (bs.idle == false))
	{
		bandScanStop("key");
	}
}

void bandScanGiveBack(void)
{
	if (bs.running)
	{
		bandScanStop("packet");
	}

	if (bandScanJustBack())
	{
		trxBandScanSettle(); // holds the main loop up: this is on the way to a transmission, which does too
		bs.settling = false;
	}
}

void bandScanTick(void)
{
	const char *why = NULL;
	uint32_t now;

	if (bs.running == false)
	{
		return;
	}

	// Is the radio wanted for something else?
	if (aprsTxProgress != APRS_TX_IDLE)
	{
		why = "packet";
	}
	else if (trxBandScanTransmitting())
	{
		why = "tx";
	}
	else if (kissRadioScanState() != KISS_SCAN_OFF)
	{
		why = "scanning";
	}
	else if (bs.idle)
	{
		// The radio has come to the band being scanned: one receiver for both.
		if (SCAN_IS_VHF(trxBandScanOwnFrequency()) == bs.vhf)
		{
			why = "moved";
		}
	}
	else if ((trxBandScanOwnFrequency() != bs.ownFreq) || (trxBandScanOwnMode() != bs.ownMode))
	{
		// Something tuned the radio, and with that its receiver.
		why = "moved";
	}

	if (why != NULL)
	{
		bandScanStop(why);
		return;
	}

	now = ticksGetMillis();
	if ((now - bs.tunedAt) < bs.waitMs)
	{
		return;
	}

	scanKeep(trxBandScanRead(bs.vhf));

	if (++bs.at >= bs.looks)
	{
		bs.at = 0;
		bs.pass++;
	}

	trxBandScanTune(scanFrequency(bs.at), bs.wide, bs.idle);
	bs.tunedAt = ticksGetMillis();
}

int bandScanPeekFrame(uint8_t *frame)
{
	if ((bs.running == false) || (bs.outLen == 0))
	{
		return 0;
	}

	if ((bs.outLen < SCAN_FRAME_ENOUGH) && ((ticksGetMillis() - bs.outSince) < SCAN_FRAME_AGE_MS))
	{
		return 0;
	}

	frame[0] = bs.id;
	frame[1] = bs.outPass;
	frame[2] = (uint8_t) (bs.outFirst >> 8);
	frame[3] = (uint8_t) (bs.outFirst & 0xFF);
	memcpy(&frame[BAND_SCAN_FRAME_HEAD], bsOut, bs.outLen);
	return (BAND_SCAN_FRAME_HEAD + (int) bs.outLen);
}

void bandScanFrameTaken(void)
{
	bs.outLen = 0;
}

const char *bandScanTakeEnded(void)
{
	const char *why = bs.ended;

	bs.ended = NULL;
	return why;
}
