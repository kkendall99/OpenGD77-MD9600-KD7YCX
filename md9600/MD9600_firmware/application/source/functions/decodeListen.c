/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * Decode Channel: the radio opened up for the OpenGD77 Companion to find out
 * what is being sent on its channel.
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
// The Companion's Decode Channel window works out what a signal is. Most of it
// is done from the radio's sound on FM: the decoders here (APRS, DTMF, Morse)
// and those on the PC. DMR is the exception: the HR-C6000 hears it only when it
// is set to DMR. So the PC says when to go and look (DECODE dmr), and here:
//
//   - on FM the channel's tone squelch is open, so that a signal without the
//     tone is heard as well;
//   - on DMR every filter counts as off (colour code, time slot, talk group):
//     HR-C6000.c asks decodeListenIsOn(). The settings themselves are not
//     touched, so there is nothing to put back if the supply is cut;
//   - a look at DMR ends by itself, back on FM, when no DMR has been heard in
//     the time the PC gave it. Heard means frames with a good checksum, as
//     the stock monitor button judges it.
//
// The channel in memory is not changed either: the radio goes back by showing
// its channel or VFO again, which sets it from that. It ends with DECODE off,
// with the session however that ended, and at the first touch of a key, the
// knob or the PTT at the radio. That key does nothing else: a PTT pressed
// during a look would otherwise transmit in the wrong mode. For the same
// reason nothing at all is transmitted meanwhile (aprsSendCheckChannel(), and
// the PTT is masked in applicationMain.c, which covers VOX).
// ---------------------------------------------------------------------------
#include "main.h"
#include "functions/decodeListen.h"
#include "functions/aprsKissRadio.h"
#include "functions/channelWatch.h"
#include "functions/settings.h"
#include "functions/ticks.h"
#include "functions/trx.h"

#define DL_HEARD_MS      1000U // DMR is there for this long after its last good frame
#define DL_FRAMES_WANTED 2U    // one good checksum can be chance
#define DL_PUT_BACK_MS   5000U // given up after this: the next change of channel sets the radio anyway

static bool        dlOn = false;
static bool        dlEnding = false;
static bool        dlTouchHeld = false;
static bool        dlDmr;
static bool        dlHeardAny;     // DMR heard since the radio went to it
static uint32_t    dlFrequency;
static uint32_t    dlFrames;       // the count of good frames, as last looked at,
static uint32_t    dlFramesFrom;   // and when the radio went to DMR
static uint32_t    dlHeardAt;
static uint32_t    dlLookMs;       // 0: no look is running
static uint32_t    dlLookAt;
static uint32_t    dlEndingAt;
static const char *dlEnded = NULL;

static void dlGo(bool dmr, uint32_t lookMs)
{
	dlDmr = dmr;
	dlHeardAny = false;
	kissRadioDecodeOpen(dmr);
	dlFrames = dlFramesFrom = HRC6000GoodFrames();
	dlLookMs = lookMs;
	dlLookAt = ticksGetMillis();
}

const char *decodeListenStart(void)
{
	const char *why;

	if (dlEnding)
	{
		return "radio busy";
	}

	if (dlOn)
	{
		return NULL; // asked twice, the first answer lost
	}

	why = kissRadioDecodeRefused();
	if (why != NULL)
	{
		return why;
	}

	dlOn = true; // first: the filters are to be off when the receiver starts
	dlEnded = NULL;
	dlFrequency = trxWatchOwnFrequency();
	dlGo((trxGetMode() == RADIO_MODE_DIGITAL), 0U);
	return NULL;
}

const char *decodeListenDmr(int lookMs)
{
	if ((dlOn == false) || dlEnding)
	{
		return "not decoding";
	}

	if ((lookMs != 0) && ((lookMs < DECODE_LISTEN_LOOK_MIN) || (lookMs > DECODE_LISTEN_LOOK_MAX)))
	{
		return "bad request";
	}

	if (kissRadioDecodeHasDmr() == false)
	{
		return "no DMR"; // a radio flashed for FM only
	}

	if (dlDmr == false)
	{
		dlGo(true, (uint32_t) lookMs);
	}
	return NULL;
}

const char *decodeListenFm(void)
{
	if ((dlOn == false) || dlEnding)
	{
		return "not decoding";
	}

	if (dlDmr)
	{
		dlGo(false, 0U);
	}
	return NULL;
}

void decodeListenStop(const char *why)
{
	if ((dlOn == false) || dlEnding)
	{
		return;
	}

	dlEnded = why;
	dlEnding = true;
	dlEndingAt = ticksGetMillis();
}

bool decodeListenIsOn(void)
{
	return dlOn;
}

int decodeListenState(void)
{
	if (dlOn == false)
	{
		return DECODE_LISTEN_OFF;
	}

	if (dlDmr == false)
	{
		return DECODE_LISTEN_FM;
	}

	return ((dlHeardAny && ((ticksGetMillis() - dlHeardAt) < DL_HEARD_MS)) ? DECODE_LISTEN_HEARD : DECODE_LISTEN_DMR);
}

const char *decodeListenTakeEnded(void)
{
	const char *why = NULL;

	if (dlOn == false) // told once the radio is back
	{
		why = dlEnded;
		dlEnded = NULL;
	}
	return why;
}

// As crossbandTouched().
bool decodeListenTouched(bool touched, bool held)
{
	if (dlOn && (dlEnding == false) && touched)
	{
		decodeListenStop("radio");
		dlTouchHeld = held;
		return true;
	}

	if (dlEnding || dlTouchHeld)
	{
		dlTouchHeld = held;
		return true;
	}
	return false;
}

void decodeListenTick(void)
{
	uint32_t now = ticksGetMillis();
	uint32_t frames;

	if (dlOn == false)
	{
		return;
	}

	if (dlEnding)
	{
		// Off first: the channel is to be set up with its filters.
		dlOn = false;
		if (kissRadioDecodePutBack() || ((now - dlEndingAt) >= DL_PUT_BACK_MS))
		{
			dlEnding = false;
		}
		else
		{
			dlOn = true;
		}
		return;
	}

	// Something else has set the receiver: a channel picked from the PC, a
	// scan. The radio is as that left it.
	if ((trxWatchOwnFrequency() != dlFrequency) || (trxGetMode() != (dlDmr ? RADIO_MODE_DIGITAL : RADIO_MODE_ANALOG)) ||
			(kissRadioScanState() != KISS_SCAN_OFF))
	{
		dlOn = false;
		dlEnded = "moved";
		return;
	}

	if (dlDmr == false)
	{
		return;
	}

	frames = HRC6000GoodFrames();
	if (frames != dlFrames)
	{
		dlFrames = frames;
		if ((frames - dlFramesFrom) >= DL_FRAMES_WANTED)
		{
			dlHeardAny = true;
			dlHeardAt = now;
			dlLookMs = 0U; // found: it stays until the PC says otherwise
		}
	}

	if ((dlLookMs != 0U) && ((now - dlLookAt) >= dlLookMs))
	{
		dlGo(false, 0U);
	}
}
