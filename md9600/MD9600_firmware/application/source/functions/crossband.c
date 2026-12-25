/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The crossband repeater: what is heard on one band sent out on the other at
 * the same moment, set up from the OpenGD77 Companion.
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
// The radio has two receivers and two synthesisers, one of each for a band,
// and one transmitter that works on either. So it can hear one band and send
// on the other at the same moment, and never the same band.
//
// Between transmissions the VFO is on the input, with the input's tone, and
// the radio's own squelch and tone detector decide what opens it. When it
// opens, the transmit screen is keyed as for the PC's sound (pcTx.c): the
// output's tone, its power, the talk timer and the time-out timer are the
// radio's own. The input's receiver keeps its supply (radioSetTx()), and what
// it hears goes from the processor's converter (rxAudioAdc.c, fmAudioTap.c)
// through crossbandAudio() to the beep pin, the transmitter's second input,
// about a sixth of a second later. The PC gets the same sound as when the
// speaker plays it, and may record it.
//
// While the radio transmits the HR-C6000 does not receive, so the input's
// tone cannot be looked for then: once open, the crossband goes by the
// input's noise and strength alone, as a carrier squelch does. A station
// that comes back within XB_SAME_MS is taken for the same one. Later than
// that, on an input with a tone, the transmitter is let go first and the tone
// looked for afresh.
//
// Both ways: the receiver of the band the VFO is not on waits on the other
// direction's frequency (as Channel Watch uses it). It can see a carrier and
// no tone, so the VFO goes there, and the radio's own squelch decides. The
// VFO stays on the direction last used. A carrier that did not open that
// direction is left alone until it has gone.
//
// The person at the radio comes first: any key, the knob or the PTT ends it,
// and does nothing else. It ends too with the companion's session, since then
// nobody is left to stop it. The radio then goes back to where it was, with
// the VFO as it was.
//
// One thing the hardware does not give: the converter output that tunes the
// VHF receiver's front end also sets the transmitter's power. With VHF as the
// input the receiver is off its tuning while the radio transmits, and hears
// less well; with UHF as the input nothing changes for it.
// ---------------------------------------------------------------------------

#include <string.h>
#include "functions/crossband.h"
#include "functions/aprs.h"
#include "functions/aprsKissRadio.h"
#include "functions/channelWatch.h"
#include "functions/codeplug.h"
#include "functions/pcTx.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "functions/usbAudio.h"
#include "interfaces/rxAudioAdc.h"
#include "user_interface/menuSystem.h"

#define XB_OPEN_MS         60U  // the squelch open this long before the radio is keyed: a click does not key it
#define XB_LOOK_MS         25U  // between readings of a receiver, as the radio's own squelch
#define XB_KEYED_MS        80U  // after keying, before the input's readings mean anything
#define XB_GONE_LOOKS      3    // readings on end without a carrier: the station has stopped
#define XB_BACK_LOOKS      2    // and with one: it is there again
#define XB_TAIL_SAMPLES    1000U // the last 125 ms heard before that are the noise of a squelch closing
#define XB_LEAST_HANG_MS   250U // what has come still plays that long: the transmitter is not let go sooner
#define XB_SAME_MS         500U // back within this, it is the same station, tone or no tone
#define XB_CLEAR_MS        1000U // after a time-out: quiet this long before it listens again
#define XB_TONE_MS         700U // a carrier this long without the tone does not have it
#define XB_STAY_MS         300U // on a direction, before the other may have the VFO
#define XB_PUT_BACK_MS     3000U // the longest it tries to put the radio back
#define XB_SQUELCH_HIST    12   // over the opening level before it counts as closed, as trx.c

// A loud station pushes the noise up on its peaks: trx.c's rule for that
// (trxSquelchHoldThroughPeak()), by the strength, about two counts a dB.
#define XB_HOLD_ABOVE      30   // over the band's own strength: a station strong enough to tell
#define XB_HOLD_DROP       20   // as strong as it was, but for this
#define XB_HOLD_LOOKS      120  // three seconds on end

typedef enum
{
	XB_OFF = 0,
	XB_LISTEN,
	XB_RELAY,   // keyed, or about to be
	XB_LET_GO,  // the input has gone: what has come plays out, and the radio unkeys
	XB_CLEAR,   // timed out: waiting for the station to stop
	XB_ENDING   // stopped: the radio unkeys and goes back
} xbState_t;

// All that starts at zero, in main RAM: the rest means nothing until a start.
static volatile uint8_t xbState;
static bool             xbMoving;    // the crossband itself moves the radio just now
static bool             xbTouchHeld; // the key that ended it has not been let go
static const char      *xbEnded;     // why the radio ended it, until the PC has been told

// Not in main RAM, which is short (crossbandStart() clears it).
__attribute__((section(".ccmbuffers"))) static struct
{
	crossbandAsk_t ask;
	uint8_t  way;          // the direction the VFO is on
	uint8_t  squelch[2];   // the noise below which a direction's input has a carrier
	bool     moved;        // something took the radio elsewhere: it is not put back
	uint32_t since;        // this state began
	uint32_t lookAt;

	// Listening
	bool     opening;
	uint32_t openAt;
	uint32_t wayAt;        // the VFO came to this direction
	bool     carrier;      // one on the VFO's input, since carrierAt
	uint32_t carrierAt;
	bool     proved;       // the VFO's own receiver has seen a carrier since it came here, or it did not come for one
	bool     passedOver[2]; // a carrier there did not open that direction, and has not gone since
	uint8_t  otherLooks;

	// Relaying
	bool     keyed;
	uint32_t keyedAt;
	uint8_t  floor;        // the band's own strength
	uint8_t  station;      // the station's, a mean
	uint8_t  goneLooks;
	uint8_t  backLooks;
	uint8_t  holdLooks;
	bool     hanging;      // the input has gone, the transmitter is still on
	uint32_t hangAt;
} xb;

// The sound, all of it the interrupt's own but what crossbandStart() sets.
__attribute__((section(".ccmbuffers"))) static struct
{
	float   hum[2][2];
	float   soft;
	float   loud;          // how loud the station is: the peaks, let down slowly
	float   gain;          // where the last block left it
	float   target;
	uint8_t heard;         // blocks with sound in them since the over began, to XA_NEW_BLOCKS
	int16_t out[RX_AUDIO_ADC_BLOCK];
} xa;

static volatile bool xbToAir; // the input is there: what is heard goes out

// Two second-order sections, together a fourth-order Butterworth high-pass at
// 300 Hz: the tone the input's stations send is not to go out beside the
// output's own (3 dB down at 300 Hz, 38 at 100).
static const float xaHumB[2] = { 0.81122392f, 0.90530861f };    // b0 and b2; b1 is twice that, negative
static const float xaHumA1[2] = { -1.59971967f, -1.78525306f };
static const float xaHumA2[2] = { 0.64517602f, 0.83598137f };

// A transmitter lifts the treble from 212 Hz up, and the receiver's sound
// comes to the converter with that still in it. Taken down here, because the
// HR-C6000 lifts it again. 1 kHz comes out as loud as it went in.
#define XA_SOFT_STEP       0.15338092f
#define XA_SOFT_MAKE_UP    4.69900887f

#define XA_LOUD_FIRST      3000.0f // before anything has been heard
#define XA_LOUD_LEAST      1000.0f // nothing quieter is lifted any further
#define XA_QUIET           300.0f  // a block no louder says nothing about the station
#define XA_LET_DOWN        0.99f   // a block of 20 ms: about 4 dB a second
#define XA_LET_DOWN_NEW    0.96f   // 18 dB a second, in the first second of an over: another station, perhaps a quieter one
#define XA_NEW_BLOCKS      50

static bool xbTransmitting(void)
{
	return (trxTransmissionEnabled || trxIsTransmitting || (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN));
}

static void xbGoTo(xbState_t state)
{
	xbState = (uint8_t) state;
	xb.since = ticksGetMillis();
}

static void xbListen(void)
{
	xbToAir = false;
	xb.opening = false;
	xb.carrier = false;
	xb.otherLooks = 0;
	xb.wayAt = ticksGetMillis();
	xbGoTo(XB_LISTEN);
}

// The VFO on one direction.
static const char *xbTune(uint8_t way)
{
	const char *why;

	xbMoving = true;
	why = kissRadioCrossbandGo(&xb.ask.leg[way], xb.ask.squelch);
	xbMoving = false;
	xb.way = way;
	return why;
}

const char *crossbandStart(const crossbandAsk_t *ask)
{
	const char *why;

	if (xbState != XB_OFF)
	{
		return "crossband"; // on already, or not yet back from the last
	}

	if ((ask->squelch < CODEPLUG_MIN_VARIABLE_SQUELCH) || (ask->squelch > CODEPLUG_MAX_VARIABLE_SQUELCH) ||
			(ask->level < CROSSBAND_LEVEL_MIN) || (ask->level > CROSSBAND_LEVEL_MAX) || (ask->hangMs > CROSSBAND_HANG_MAX))
	{
		return "bad request";
	}

	for (int i = 0; i < (ask->both ? 2 : 1); i++)
	{
		if (CROSSBAND_IS_VHF(ask->leg[i].rx) == CROSSBAND_IS_VHF(ask->leg[i].tx))
		{
			return "same band";
		}
	}

	// The way back listens on the output's band, with the receiver the input leaves free.
	if (ask->both && (CROSSBAND_IS_VHF(ask->leg[1].rx) == CROSSBAND_IS_VHF(ask->leg[0].rx)))
	{
		return "same band";
	}

	why = kissRadioCrossbandRefused(ask);
	if (why != NULL)
	{
		return why;
	}

	memset(&xb, 0, sizeof(xb));
	memset(&xa, 0, sizeof(xa));
	xb.ask = *ask;
	xb.squelch[0] = trxWatchSquelch(false, ask->squelch, ask->leg[0].rx);
	xb.squelch[1] = trxWatchSquelch(false, ask->squelch, ask->leg[1].rx);
	xa.loud = XA_LOUD_FIRST;
	xa.target = (327.67f * (float) ask->level);

	kissRadioCrossbandKeep();
	why = xbTune(0);
	if (why != NULL)
	{
		(void) kissRadioCrossbandPutBack(false);
		return why;
	}

	xb.proved = true;
	xbEnded = NULL;
	xbListen();
	return NULL;
}

void crossbandStop(const char *why)
{
	if ((xbState == XB_OFF) || (xbState == XB_ENDING))
	{
		return;
	}

	xbToAir = false;
	xbEnded = why;
	pcTxRelayCut();
	xbGoTo(XB_ENDING);
}

int crossbandState(void)
{
	switch (xbState)
	{
		case XB_OFF:
			return CROSSBAND_OFF;

		case XB_RELAY:
		case XB_LET_GO:
			return ((xb.way == 0) ? CROSSBAND_OUT : CROSSBAND_BACK);

		case XB_CLEAR:
			return CROSSBAND_TIMED_OUT;

		default:
			return CROSSBAND_LISTENING;
	}
}

bool crossbandIsOn(void)
{
	return (xbState != XB_OFF);
}

bool crossbandHoldsRadio(void)
{
	return ((xbState != XB_OFF) && (xbMoving == false));
}

const char *crossbandTakeEnded(void)
{
	const char *why = NULL;

	if (xbState == XB_OFF) // told once the radio is back, and can be asked for something else
	{
		why = xbEnded;
		xbEnded = NULL;
	}
	return why;
}

// As pcTxRadioTouched(): the first touch ends it, and that key does nothing
// else, not even when it is let go.
bool crossbandTouched(bool touched, bool held)
{
	if ((xbState != XB_OFF) && (xbState != XB_ENDING) && touched)
	{
		crossbandStop("radio");
		xbTouchHeld = held;
		return true;
	}

	if (xbState == XB_ENDING)
	{
		xbTouchHeld = held;
		return true; // on its way back: a key now would be for a screen about to go
	}

	if (xbTouchHeld)
	{
		xbTouchHeld = held;
		return true;
	}
	return false;
}

bool crossbandIsRelaying(void)
{
	return (xbState == XB_RELAY);
}

bool crossbandKeepsReceiver(bool vhf)
{
	return ((xbState == XB_RELAY) && (CROSSBAND_IS_VHF(xb.ask.leg[xb.way].rx) == vhf));
}

bool crossbandTxWide(bool wide)
{
	return ((xbState == XB_RELAY) ? xb.ask.leg[xb.way].txWide : wide);
}

// ---------------------------------------------------------------------------
// The sound
// ---------------------------------------------------------------------------

void crossbandAudio(const int16_t *samples, int count)
{
	float loudest = 0.0f;
	float want;
	float gain;
	float step;

	if ((xbToAir == false) || (count > RX_AUDIO_ADC_BLOCK))
	{
		return;
	}

	// The PC's, as the speaker would play it. Until the radio is keyed the
	// speaker does play it, and fmAudioTap.c sends it.
	if (trxTransmissionEnabled || trxIsTransmitting)
	{
		usbAudioPutSamples(USB_AUDIO_SOURCE_FM, samples, count);
	}

	static float work[RX_AUDIO_ADC_BLOCK] __attribute__((section(".ccmbuffers")));

	for (int i = 0; i < count; i++)
	{
		float v = (float) samples[i];
		float size;

		for (int s = 0; s < 2; s++)
		{
			float y = ((xaHumB[s] * v) + xa.hum[s][0]);

			xa.hum[s][0] = (((-2.0f * xaHumB[s]) * v) - (xaHumA1[s] * y) + xa.hum[s][1]);
			xa.hum[s][1] = ((xaHumB[s] * v) - (xaHumA2[s] * y));
			v = y;
		}

		xa.soft += (XA_SOFT_STEP * (v - xa.soft));
		v = (xa.soft * XA_SOFT_MAKE_UP);
		work[i] = v;
		size = ((v < 0.0f) ? -v : v);
		if (size > loudest)
		{
			loudest = size;
		}
	}

	// Every station goes out about as loud: up to the level at once, down
	// slowly, and a pause between words changes nothing.
	if (loudest > xa.loud)
	{
		xa.loud = loudest;
	}
	else if (loudest > XA_QUIET)
	{
		xa.loud *= ((xa.heard < XA_NEW_BLOCKS) ? XA_LET_DOWN_NEW : XA_LET_DOWN);
		if (xa.heard < XA_NEW_BLOCKS)
		{
			xa.heard++;
		}
		if (xa.loud < loudest)
		{
			xa.loud = loudest;
		}
		if (xa.loud < XA_LOUD_LEAST)
		{
			xa.loud = XA_LOUD_LEAST;
		}
	}

	want = (xa.target / xa.loud);
	gain = (((xa.gain == 0.0f) || (want < xa.gain)) ? want : xa.gain); // down before the loud part, up across the block
	step = ((want - gain) / (float) count);
	for (int i = 0; i < count; i++)
	{
		float v = (work[i] * gain);

		xa.out[i] = (int16_t) ((v > 32000.0f) ? 32000.0f : ((v < -32000.0f) ? -32000.0f : v));
		gain += step;
	}
	xa.gain = want;

	pcTxRelaySamples(xa.out, count);
}

// ---------------------------------------------------------------------------
// The main loop
// ---------------------------------------------------------------------------

// Is the station still there? Only asked while the radio transmits.
static bool xbStationThere(uint8_t noise, uint8_t signal)
{
	if (noise <= (xb.squelch[xb.way] + XB_SQUELCH_HIST))
	{
		xb.holdLooks = 0;
		xb.station = ((xb.station == 0) ? signal : (uint8_t) (((xb.station * 3) + signal + 2) / 4));
		return true;
	}

	// The noise is up with the strength where it was: a loud voice.
	if ((xb.station >= (xb.floor + XB_HOLD_ABOVE)) && ((signal + XB_HOLD_DROP) >= xb.station) && (xb.holdLooks < XB_HOLD_LOOKS))
	{
		xb.holdLooks++;
		return true;
	}
	return false;
}

static void xbRelayTick(uint32_t now)
{
	uint8_t noise;
	uint8_t signal;

	if (pcTxRelayIsOn() == false)
	{
		// The radio unkeyed by itself.
		const char *why = pcTxRelayWhy();

		xbToAir = false;
		trxCrossbandReadDone();
		if ((why != NULL) && (strcmp(why, "time out") == 0))
		{
			xbGoTo(XB_CLEAR);
		}
		else
		{
			crossbandStop((why != NULL) ? why : "not keyed");
		}
		return;
	}

	if (trxIsTransmitting == false)
	{
		return; // the transmit screen comes up on the next pass
	}

	if (xb.keyed == false)
	{
		xb.keyed = true;
		xb.keyedAt = now;
		xb.lookAt = now;
	}

	if (((now - xb.keyedAt) < XB_KEYED_MS) || ((now - xb.lookAt) < XB_LOOK_MS))
	{
		return;
	}
	xb.lookAt = now;
	trxCrossbandRead(CROSSBAND_IS_VHF(xb.ask.leg[xb.way].rx), &noise, &signal);

	if (xb.hanging == false)
	{
		if (xbStationThere(noise, signal))
		{
			xb.goneLooks = 0;
		}
		else if (++xb.goneLooks >= XB_GONE_LOOKS)
		{
			xbToAir = false;
			pcTxRelayPause(XB_TAIL_SAMPLES);
			xb.hanging = true;
			xb.hangAt = now;
			xb.backLooks = 0;
		}
		return;
	}

	xb.backLooks = ((noise < xb.squelch[xb.way]) ? (uint8_t) (xb.backLooks + 1) : 0);
	if (xb.backLooks >= XB_BACK_LOOKS)
	{
		if ((xb.ask.leg[xb.way].rxTone == CODEPLUG_CSS_TONE_NONE) || ((now - xb.hangAt) < XB_SAME_MS))
		{
			xb.hanging = false;
			xb.goneLooks = 0;
			xb.holdLooks = 0;
			pcTxRelayResume();
			xbToAir = true;
			return;
		}
	}
	else if ((now - xb.hangAt) < ((xb.ask.hangMs > XB_LEAST_HANG_MS) ? xb.ask.hangMs : XB_LEAST_HANG_MS))
	{
		return;
	}

	// Quiet for long enough, or somebody whose tone has to be heard first.
	pcTxRelayOff();
	xbGoTo(XB_LET_GO);
}

// Both ways: the direction the VFO is not on, with the other band's receiver.
static void xbWatchOther(uint32_t now)
{
	uint8_t other = (uint8_t) (1U - xb.way);
	channelWatchTarget_t target;
	uint8_t noise;

	memset(&target, 0, sizeof(target));
	target.rxFreq = xb.ask.leg[other].rx;
	target.txFreq = xb.ask.leg[other].tx;
	target.wide = xb.ask.leg[other].rxWide;
	target.squelch = xb.squelch[other];

	if (trxWatchIdleReady(&target) == false)
	{
		xb.otherLooks = 0;
		return;
	}

	noise = trxWatchIdleNoise(&target);
	if (noise >= target.squelch)
	{
		xb.otherLooks = 0;
		if (noise > (target.squelch + XB_SQUELCH_HIST))
		{
			xb.passedOver[other] = false;
		}
		return;
	}

	if ((++xb.otherLooks < XB_GONE_LOOKS) || xb.passedOver[other] || ((now - xb.wayAt) < XB_STAY_MS))
	{
		return;
	}

	// A carrier here as well has first to show that it lacks the tone.
	if (xb.carrier && ((now - xb.carrierAt) < XB_TONE_MS))
	{
		return;
	}

	// What is here did not open it, or was never here: not to be come back for until it has gone.
	xb.passedOver[xb.way] = (xb.carrier || (xb.proved == false));
	if (xbTune(other) == NULL)
	{
		xb.proved = false;
		xbListen();
	}
	else
	{
		crossbandStop("menu open");
	}
}

static void xbListenTick(uint32_t now)
{
	if (xbTransmitting())
	{
		// The PC's own PTT, on the output: afterwards the receiver starts again.
		xbListen();
		return;
	}

	if (trxWatchHearing())
	{
		if (xb.opening == false)
		{
			xb.opening = true;
			xb.openAt = now;
		}

		if ((now - xb.openAt) >= XB_OPEN_MS)
		{
			const char *why;
			uint8_t station;
			uint16_t holds;
			uint16_t dropouts;
			char holdWhy;
			int16_t drop;

			trxSquelchHoldGetDiag(&xb.floor, &station, &holds, &dropouts, &holdWhy, &drop);
			why = pcTxRelayOn();
			if (why != NULL)
			{
				crossbandStop(why);
				return;
			}
			xb.keyed = false;
			xb.hanging = false;
			xb.goneLooks = 0;
			xb.holdLooks = 0;
			xb.station = 0; // read afresh: the transmitter may take some of it away
			xb.passedOver[xb.way] = false;
			xb.proved = true;
			memset(xa.hum, 0, sizeof(xa.hum));
			xa.soft = 0.0f;
			xa.heard = 0;
			xbGoTo(XB_RELAY);
			xbToAir = true;
		}
		return;
	}
	xb.opening = false;

	if (xb.ask.both == false)
	{
		return;
	}

	if (trxWatchSignal() != xb.carrier)
	{
		xb.carrier = (xb.carrier == false);
		xb.carrierAt = now;
		xb.proved = true;
	}

	if ((now - xb.lookAt) >= XB_LOOK_MS)
	{
		xb.lookAt = now;
		xbWatchOther(now);
	}
}

void crossbandTick(void)
{
	uint32_t now = ticksGetMillis();

	if (xbState == XB_OFF)
	{
		return;
	}

	if (xbState == XB_ENDING)
	{
		const char *why;

		if (pcTxRelayIsOn() || xbTransmitting())
		{
			return;
		}
		trxCrossbandReadDone();
		xbMoving = true;
		why = kissRadioCrossbandPutBack(xb.moved == false);
		xbMoving = false;
		if ((why == NULL) || ((now - xb.since) >= XB_PUT_BACK_MS))
		{
			xbState = XB_OFF;
		}
		return;
	}

	// Something else has the radio after all.
	if (kissRadioScanState() != KISS_SCAN_OFF)
	{
		crossbandStop("scanning");
		return;
	}
	if ((trxWatchOwnFrequency() != xb.ask.leg[xb.way].rx) || (trxGetMode() != RADIO_MODE_ANALOG))
	{
		xb.moved = true;
		crossbandStop("moved");
		return;
	}

	switch (xbState)
	{
		case XB_LISTEN:
			xbListenTick(now);
			break;

		case XB_RELAY:
			xbRelayTick(now);
			break;

		case XB_LET_GO:
			if ((pcTxRelayIsOn() == false) && (xbTransmitting() == false))
			{
				trxCrossbandReadDone();
				xbListen();
			}
			break;

		case XB_CLEAR:
			if (xbTransmitting() || trxWatchSignal())
			{
				xb.since = now;
			}
			else if ((now - xb.since) >= XB_CLEAR_MS)
			{
				xbListen();
			}
			break;

		default:
			break;
	}
}
