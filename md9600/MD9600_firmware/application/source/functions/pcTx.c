/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The PC's sound on the air: the OpenGD77 Companion's PTT key.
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
// How the PC's sound gets on the air (docs/fm-audio-input.md, section 10)
//
// The C6000 takes no sound from the processor on FM: its "FM data area" only
// records. What does reach the transmitter is the beep pin, PC8, with the
// codec register 0xE0 set to 0x8B (microphone off, the C6000's second
// analogue input on). A PWM on that pin, its width changed 8000 times a
// second, is a sound the radio's own filters smooth (pcTxPwm.c): 64kHz, with
// which a WAV file from the companion went out perfectly (user, 7 December
// 2026). The test page can try others (pcTx.h).
//
// The companion says "PTT on" (aprsKiss.c), and the PC's PTT is held as the
// radio's PTT button would be (pcTxPttHeld(), merged with the buttons in
// applicationMain.c as VOX is): the radio's own transmit screen keys it, with
// the channel's CTCSS or DCS tone, the talk timer and the time-out, and once
// it has keyed the pin's sound takes the microphone's place. Until 7 December
// 2026 FM was keyed here directly, as an APRS packet keys the radio, and that
// put out no power on a channel the radio had not first been keyed on by its
// own PTT since the channel was chosen (the fan ran, nothing went out, no
// talk timer: user, 7 December 2026). The transmit screen's keying is the one
// that always works. The PC sends its sound as KISS frames of command 8: a number,
// a kind, 160 samples of 20ms a byte each, mu-law, as the radio's own sound
// goes the other way. The USB interrupt puts the samples in a ring of 512ms;
// the DMA interrupt takes them out at 8000 a second. Nothing plays until
// 150ms have come, so that the PC's unevenness (a frame late here, three at
// once there) is not heard. A ring that runs dry while still keyed plays
// silence and waits for 60ms more; one that holds more than 400ms skips back
// to 150ms. "PTT off" plays what has come, then the radio unkeys.
//
// At the start the pin's average rises from nothing to the middle over 70ms,
// and at the end it falls again, so that the step is not a thump on the air.
//
// A transmission the PC has left on is ended by the radio: no sound for a
// second and a half (the program has stopped, the cable is out), the
// time-out timer (the radio's own, or the channel's when shorter: txLimit.h), the end
// of the companion's session, or the first touch of the radio's own keys,
// PTT or knob: the person at the radio always wins.
//
// On a DMR channel (7 December 2026) the same ring feeds the AMBE encoder in place
// of the microphone: the C6000 sends the microphone to the processor over I2S,
// and the I2S interrupt (soundReceiveRefillData(), sound.c) takes the PC's
// samples instead, at the same 8000 a second, paced by the C6000's clock as the
// PWM is paced by the radio's own timer. The transmit screen makes the call as
// it does for the radio's own PTT: contact, timeslot, colour code, time-out,
// the end of the over. Its mic level meter shows the PC's
// level. Samples are halved on the way: the companion's level at 50% then fills
// that meter as loud speech into the radio's microphone does (sqrt(peak) x 1.5
// across the header: full at about 7300).
//
// The crossband repeater (crossband.c) goes the same way: pcTxRelayOn() holds
// the PTT, and what the receiver of the other band hears is put in the ring
// from the receive audio's interrupt (pcTxRelaySamples()) instead of the
// PC's. It is never silent for long enough to be taken for a PC that has
// stopped, so that rule is not for it. FM only.
//
// One writer each: the USB interrupt moves ptHead, the DMA interrupt ptTail,
// and both are 32-bit counts read whole. The main loop sets them only while
// neither interrupt can touch them (before the PWM starts and frames are
// taken).
// ---------------------------------------------------------------------------
#include "main.h"
#include "functions/settings.h"
#include "functions/rxPowerSaving.h"
#include "functions/aprs.h"
#include "functions/fmAudioTap.h"
#include "functions/pcTx.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "functions/txLimit.h"
#include "functions/usbAudio.h"
#include "hardware/HR-C6000.h"
#include "interfaces/hr-c6000_spi.h"
#include "user_interface/menuSystem.h"

#define PT_RING_SIZE      4096U  // samples, a power of two: 512ms
#define PT_RING_MASK      (PT_RING_SIZE - 1U)
#define PT_PRIME_FIRST    1200U  // 150ms gathered before the first sample plays
#define PT_PRIME_AGAIN     480U  // 60ms after the ring ran dry
#define PT_HIGH           3200U  // 400ms waiting: skip back to PT_PRIME_FIRST
#define PT_RAMP            560U  // samples for the pin's average to rise to the middle, or fall: 70ms
#define PT_SILENT_MS      1500U  // no frame this long: the PC has stopped
#define PT_STOP_MS        1000U  // the longest a stop may take before the radio unkeys regardless
#define PT_CODEC_E0       0x8BU  // microphone off (bit 6), the C6000's second input on (bit 1)
#define PT_START_MS       1000U  // the transmit screen not up and keyed by then: the PTT was not taken
#define PT_DMR_SHIFT         1   // DMR: the PC's samples halved, to the microphone's level (header comment)

typedef enum
{
	PT_OFF = 0, // not started; the pin is not driven by the timer
	PT_RISE,    // the pin's average rising to the middle
	PT_PRIME,   // waiting for enough sound
	PT_PLAY,
	PT_TONE,    // the test page's tone
	PT_FALL,    // the pin's average falling to nothing
	PT_DONE     // fallen: the main loop may unkey
} ptPlay_t;

// The sound waiting to play. CCM RAM: only the processor reaches it, and it
// is the only thing there (HAL.md section 3); main RAM is short. Not cleared
// at start: no byte is read from it that was not written first.
__attribute__((section(".ccmbuffers"))) static uint8_t ptRing[PT_RING_SIZE];

// Everything else starts at zero, so that none of it adds to the image (dev-instructions 3.3).
static volatile uint32_t ptHead;        // samples put in: the USB interrupt's
static volatile uint32_t ptTail;        // samples played: the DMA interrupt's
static volatile bool     ptAccepting;   // frames are taken: the PC has the radio keyed and has not let go
static volatile uint32_t ptFramesIn;
static volatile uint32_t ptFramesDropped;
static bool              ptFrameKeep;   // the frame coming in is being kept

static volatile uint8_t  ptPlay;        // ptPlay_t: the DMA interrupt's once the PWM runs
static volatile bool     ptDrain;       // the main loop's: play what has come, then fall
static volatile bool     ptCut;         // the main loop's: fall now, and throw away what has come
static volatile bool     ptTone;
static volatile uint32_t ptGaps;
static volatile uint32_t ptSkips;
static volatile uint32_t ptMissed;
static uint8_t           ptLastNumber;
static bool              ptNumbered;    // ptLastNumber holds a frame's number
static uint16_t          ptRamp;        // 0 to PT_RAMP: the pin's average, as a share of the middle
static uint16_t          ptPrimeAt;
static uint8_t           ptToneStep;
static uint8_t           ptToneKind;    // PC_TX_TONE_SINE or _SQUARE
static uint8_t           ptCarrierSet;  // 0: the default, PTT's; otherwise the test page's carrier + 1, while its tone plays
static uint16_t          ptTop;         // the carrier's period in timer counts, while it runs
static uint16_t          ptMid;         // the pin's average with no sound
static uint16_t          ptSwing;       // the largest sample's distance from it
static bool              ptReportReady;
static pcTxReport_t      ptReport;

static bool              ptKeyed;       // the radio is keyed for the PC
static bool              ptStopping;
static bool              ptCodecSet;    // 0xE0 has been written for this transmission
static bool              ptTouchHeld;
static uint32_t          ptKeyedAt;
static uint32_t          ptStopAt;
static uint32_t          ptLastFrameAt;
static uint32_t          ptFramesSeen;
static const char       *ptEndWhy;      // why the radio is ending it, for the companion
static const char       *ptEndPending;

static bool              ptDmr;         // this transmission is on DMR: the encoder, not the pin, takes the sound
static bool              ptPttHeld;     // the PC's PTT, held for the main loop to merge with the buttons (FM and DMR)
static bool              ptTxKeyed;     // the transmit screen has been seen keyed for it
static volatile bool     ptDmrFeed;     // the encoder takes the PC's sound: until the radio stops transmitting
static bool              ptRelay;       // this transmission is the crossband's (crossband.c), not the PC's
static volatile bool     ptRelayTakes;  // and what the receiver hears goes in the ring
static const char       *ptRelayWhy;    // why the last one ended by itself; NULL when it was let go

// 1kHz at 8000 samples a second, at 80% of the largest sample.
static const int16_t ptToneWave[8] = { 0, 18536, 26214, 18536, 0, -18536, -26214, -18536 };

static const uint16_t ptTops[PC_TX_CARRIERS]    = { 2250U, 1125U, 500U, 250U };
static const uint8_t  ptPeriods[PC_TX_CARRIERS] = { 4U, 8U, 18U, 36U };

static uint8_t ptCarrier(void)
{
	return ((ptCarrierSet != 0U) ? (uint8_t)(ptCarrierSet - 1U) : (uint8_t) PC_TX_CARRIER_DEFAULT);
}

uint16_t pcTxPwmTop(void)
{
	return ptTops[ptCarrier()];
}

uint8_t pcTxPwmPeriods(void)
{
	return ptPeriods[ptCarrier()];
}

uint16_t pcTxCarrierKhz(void)
{
	return (uint16_t)(72000U / ptTops[ptCarrier()]);
}

// ---------------------------------------------------------------------------
// From the PC, in interrupt context
// ---------------------------------------------------------------------------

void pcTxFrameBegin(void)
{
	ptFrameKeep = (ptAccepting && ((PT_RING_SIZE - (ptHead - ptTail)) >= PC_TX_FRAME_SAMPLES));
}

void pcTxFrameByte(uint16_t index, uint8_t b)
{
	if ((index == 0U) && ptAccepting)
	{
		// The PC numbers its frames: a step is frames that never arrived.
		if (ptNumbered && (b != (uint8_t)(ptLastNumber + 1U)))
		{
			ptMissed += (uint8_t)(b - (uint8_t)(ptLastNumber + 1U));
		}
		ptLastNumber = b;
		ptNumbered = true;
	}

	if (ptFrameKeep == false)
	{
		return;
	}

	if (index == 1U)
	{
		ptFrameKeep = (b == PC_TX_KIND_MULAW); // a kind not known here is passed over
	}
	else if ((index >= PC_TX_HEADER_SIZE) && (index < PC_TX_FRAME_SIZE))
	{
		ptRing[(ptHead + (index - PC_TX_HEADER_SIZE)) & PT_RING_MASK] = b; // past the head: not playable until the frame is whole
	}
}

void pcTxFrameEnd(uint16_t count)
{
	if (ptFrameKeep && (count == PC_TX_FRAME_SIZE))
	{
		ptHead = (ptHead + PC_TX_FRAME_SAMPLES);
		ptFramesIn++;
	}
	else if (ptAccepting)
	{
		ptFramesDropped++;
	}
	ptFrameKeep = false;
}

// What the crossband's receiver hears, in the receive audio's interrupt. That
// one and the USB's and the pin's have the same priority and never run inside
// one another, and the PC's frames are not taken meanwhile: one writer still.
void pcTxRelaySamples(const int16_t *samples, int count)
{
	uint32_t head = ptHead;

	if ((ptRelayTakes == false) || ((PT_RING_SIZE - (head - ptTail)) < (uint32_t) count))
	{
		return;
	}

	for (int i = 0; i < count; i++)
	{
		ptRing[(head + (uint32_t) i) & PT_RING_MASK] = usbAudioMuLaw(samples[i]);
	}
	ptHead = (head + (uint32_t) count);
	ptFramesIn++;
}

// ---------------------------------------------------------------------------
// To the pin, in the DMA's interrupt
// ---------------------------------------------------------------------------

// One byte back to a sample: G.711 mu-law, as usbAudio.c makes them.
static int32_t ptMuLaw(uint8_t u)
{
	int32_t t;

	u = (uint8_t) ~u;
	t = ((int32_t)((u & 0x0FU) << 3) + 0x84) << ((u & 0x70U) >> 4);
	return ((u & 0x80U) ? (0x84 - t) : (t - 0x84));
}

// The next sample of what is to go out, -32768 to 32767, and the pin's average
// (ptRamp) moved one step: for the PWM's interrupt on FM, the I2S receive
// interrupt on DMR (never both).
static int32_t ptNextSample(void)
{
	int32_t s = 0;

	switch (ptPlay)
	{
		case PT_RISE:
			if (ptCut)
			{
				ptPlay = PT_FALL;
			}
			else if (ptRamp < PT_RAMP)
			{
				ptRamp++;
			}
			else
			{
				ptPlay = (ptTone ? PT_TONE : PT_PRIME);
			}
			break;

		case PT_PRIME:
			{
				uint32_t have = (ptHead - ptTail);

				if (ptCut)
				{
					ptTail = ptHead;
					ptPlay = PT_FALL;
				}
				else if ((have >= ptPrimeAt) || (ptDrain && (have > 0U)))
				{
					ptPlay = PT_PLAY;
				}
				else if (ptDrain)
				{
					ptPlay = PT_FALL;
				}
			}
			break;

		case PT_PLAY:
			{
				uint32_t head = ptHead;
				uint32_t tail = ptTail;

				if (ptCut)
				{
					ptTail = head;
					ptPlay = PT_FALL;
				}
				else if (head == tail)
				{
					if (ptDrain)
					{
						ptPlay = PT_FALL;
					}
					else
					{
						ptGaps++;
						ptPrimeAt = PT_PRIME_AGAIN;
						ptPlay = PT_PRIME;
					}
				}
				else
				{
					if ((head - tail) > PT_HIGH)
					{
						tail = (head - PT_PRIME_FIRST);
						ptSkips++;
					}
					s = ptMuLaw(ptRing[tail & PT_RING_MASK]);
					ptTail = (tail + 1U);
				}
			}
			break;

		case PT_TONE:
			if (ptToneKind == PC_TX_TONE_SQUARE)
			{
				s = ((ptToneStep & 4U) ? -32768 : 32767);
			}
			else
			{
				s = ptToneWave[ptToneStep & 7U];
			}
			ptToneStep++;
			break;

		case PT_FALL:
			if (ptRamp > 0U)
			{
				ptRamp--;
			}
			else
			{
				ptPlay = PT_DONE;
			}
			break;

		default:
			break;
	}

	return s;
}

void pcTxFill(volatile uint16_t *widths, int count)
{
	for (int i = 0; i < count; i++)
	{
		int32_t s = ptNextSample();
		int32_t w;

		w = ((((int32_t) ptMid * (int32_t) ptRamp) / (int32_t) PT_RAMP) + ((s * (int32_t) ptSwing) / 32768));
		if (w < 0)
		{
			w = 0;
		}
		else if (w > (int32_t)(ptTop - 1U))
		{
			w = (int32_t)(ptTop - 1U);
		}
		widths[i] = (uint16_t) w;
	}
}

// ---------------------------------------------------------------------------
// To the AMBE encoder on DMR, in the I2S receive interrupt
// ---------------------------------------------------------------------------

bool pcTxDmrFeeding(void)
{
	return ptDmrFeed;
}

int16_t pcTxDmrSample(void)
{
	return (int16_t)(ptNextSample() >> PT_DMR_SHIFT); // silence once the player is off: the over's last frames
}

// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------

// The pin's sound in, the microphone out. The SPI link may be busy: tried
// again on the next pass until it takes.
static bool ptSetCodec(void)
{
	return (SPI0WritePageRegByte(0x04, 0xE0, PT_CODEC_E0) == 0);
}

// The player from silence, for a transmission or the test page's tone.
static void ptPlayerReset(bool tone)
{
	ptAccepting = false;
	ptRelayTakes = false;
	if (tone == false)
	{
		ptCarrierSet = 0; // PTT: always the default carrier
	}
	ptHead = 0;
	ptTail = 0;
	ptRamp = 0;
	ptTop = pcTxPwmTop();
	ptMid = (uint16_t)(ptTop / 2U);
	ptSwing = (uint16_t)(ptMid - 2U);
	ptPrimeAt = PT_PRIME_FIRST;
	ptDrain = false;
	ptCut = false;
	ptTone = tone;
	ptToneStep = 0;
	ptFramesIn = 0;
	ptFramesDropped = 0;
	ptGaps = 0;
	ptSkips = 0;
	ptMissed = 0;
	ptNumbered = false;
	ptPlay = PT_RISE;
}

static void ptUnkey(void);

static void ptStop(bool cut, const char *why)
{
	if (ptKeyed == false)
	{
		return;
	}

	ptAccepting = false;
	ptRelayTakes = false;
	if (cut)
	{
		ptCut = true;
	}
	else
	{
		ptDrain = true;
	}

	if (ptStopping == false)
	{
		ptStopping = true;
		ptStopAt = ticksGetMillis();
	}

	if ((why != NULL) && (ptEndWhy == NULL))
	{
		ptEndWhy = why;
	}

	// The PTT let go now: on DMR, and on FM before the transmit screen has keyed
	// (nothing has gone out). Keyed on FM, the pin's average falls first.
	if (cut && (ptDmr || (ptTxKeyed == false)))
	{
		ptUnkey();
	}
}

// The PTT let go, and the transmit screen ends the over as for the radio's own
// PTT: on FM it unkeys at once and hands the codec back to the receiver; on DMR
// the encoder is fed silence until it has (pcTxTick()).
static void ptUnkey(void)
{
	ptAccepting = false;
	ptRelayTakes = false;
	ptPlay = PT_OFF;

	if ((ptDmr == false) && ptTxKeyed)
	{
		pcTxPwmStop();
	}
	ptPttHeld = false;
	ptTxKeyed = false;

	ptKeyed = false;
	ptStopping = false;
	if (ptRelay)
	{
		ptRelay = false;
		ptRelayWhy = ptEndWhy; // the crossband's to know, not the PC's
		ptEndWhy = NULL;
		return;
	}
	ptEndPending = ptEndWhy;
	ptEndWhy = NULL;

	ptReport.frames = ptFramesIn;
	ptReport.lost = ptFramesDropped;
	ptReport.missed = ptMissed;
	ptReport.gaps = ptGaps;
	ptReport.skips = ptSkips;
	ptReport.khz = (ptDmr ? 0U : pcTxCarrierKhz());
	ptReportReady = true;
}

bool pcTxTakeReport(pcTxReport_t *report)
{
	if (ptReportReady == false)
	{
		return false;
	}
	*report = ptReport;
	ptReportReady = false;
	return true;
}

// The PTT held for the main loop; the transmit screen keys the radio as for
// its own PTT, and pcTxTick() sees it keyed.
static void ptHold(uint32_t now)
{
	ptPlayerReset(false);
	ptDmr = (trxGetMode() == RADIO_MODE_DIGITAL);
	ptTxKeyed = false;
	ptPttHeld = true;
	ptReportReady = false;
	ptKeyed = true;
	ptStopping = false;
	ptEndWhy = NULL;
	ptEndPending = NULL;
	ptKeyedAt = now;
	ptLastFrameAt = now;
	ptFramesSeen = ptFramesIn;
}

const char *pcTxOn(bool sending)
{
	const char *why;
	uint32_t now = ticksGetMillis();

	if (ptKeyed && ptRelay)
	{
		return "crossband"; // somebody is going through it: on with the PC's when they have finished
	}

	if (ptKeyed)
	{
		// Let go and pressed again while what had come was still playing:
		// it goes on as if never let go. Once falling it is too late.
		if (ptStopping && (ptCut == false) && ((ptPlay == PT_RISE) || (ptPlay == PT_PRIME) || (ptPlay == PT_PLAY)))
		{
			ptDrain = false;
			ptStopping = false;
			ptEndWhy = NULL;
			ptLastFrameAt = now;
			ptAccepting = true;
		}
		return (ptStopping ? "radio busy" : NULL);
	}

	if (sending)
	{
		return "sending"; // a packet from the PC is waiting for the channel, or going out
	}

	// Transmitting (a packet, the radio's own PTT), the transmit screen still up,
	// or the encoder still fed: the last over is still ending.
	if (aprsRadioIsBusy() || ptDmrFeed || (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN))
	{
		return "radio busy";
	}

	why = aprsSendCheckChannel(); // scanning, RX only, out of band
	if (why != NULL)
	{
		return why;
	}

	ptHold(now);
	if (ptDmr)
	{
		ptRamp = PT_RAMP; // no pin's average to raise: straight to the sound
		ptDmrFeed = true;
		ptCodecSet = true;
	}
	else
	{
		fmAudioTapRelease(); // the receive capture lets go of the codec before the radio keys
		ptCodecSet = false;  // written once keyed: HRC6000SetFMTx() turns the microphone on
	}

	ptAccepting = true;
	return NULL;
}

void pcTxOff(void)
{
	if (ptRelay == false)
	{
		ptStop(false, NULL);
	}
}

// ---------------------------------------------------------------------------
// The crossband's transmissions (crossband.c)
// ---------------------------------------------------------------------------

const char *pcTxRelayOn(void)
{
	const char *why;

	if (ptKeyed || aprsRadioIsBusy() || ptDmrFeed || (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN))
	{
		return "radio busy";
	}

	why = aprsSendCheckChannel();
	if (why != NULL)
	{
		return why;
	}

	// The receive capture goes on: it is what is sent (fmAudioTap.c lets go of
	// the codec by itself before the transmit screen keys).
	ptHold(ticksGetMillis());
	ptCodecSet = false;
	ptRelay = true;
	ptRelayWhy = NULL;
	ptRelayTakes = true;
	return NULL;
}

// The input has gone: nothing more is taken, and the last of what came, the
// noise as the station stopped, is forgotten. The transmitter stays on.
void pcTxRelayPause(uint32_t forget)
{
	uint32_t have;

	if ((ptKeyed == false) || (ptRelay == false))
	{
		return;
	}

	ptRelayTakes = false;
	taskENTER_CRITICAL();
	have = (ptHead - ptTail);
	ptHead -= ((forget < have) ? forget : have);
	taskEXIT_CRITICAL();
}

void pcTxRelayResume(void)
{
	if (ptKeyed && ptRelay && (ptStopping == false))
	{
		ptRelayTakes = true;
	}
}

void pcTxRelayOff(void)
{
	if (ptRelay)
	{
		ptStop(false, NULL);
	}
}

void pcTxRelayCut(void)
{
	if (ptRelay)
	{
		ptStop(true, NULL);
	}
}

bool pcTxRelayIsOn(void)
{
	return (ptKeyed && ptRelay);
}

const char *pcTxRelayWhy(void)
{
	return ptRelayWhy;
}

bool pcTxIsOn(void)
{
	return ptKeyed;
}

bool pcTxPttHeld(void)
{
	return ptPttHeld;
}

void pcTxTick(uint32_t now, bool sessionOn)
{
	// DMR: the microphone is the encoder's again once the over has ended.
	if (ptDmrFeed && (ptKeyed == false) && (trxTransmissionEnabled == false) && (trxIsTransmitting == false) &&
			(menuSystemGetCurrentMenuNumber() != UI_TX_SCREEN))
	{
		ptDmrFeed = false;
	}

	if (ptKeyed == false)
	{
		return;
	}

	// The transmit screen has to take the PTT, and may end the over itself (its
	// time-out timer, a repeater that never answered).
	if (ptTxKeyed == false)
	{
		if (trxTransmissionEnabled && (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN))
		{
			ptTxKeyed = true;
			if (ptDmr == false)
			{
				// Keyed, with the microphone on (HRC6000SetFMTx()): the pin's sound in its place.
				ptCodecSet = ptSetCodec();
				pcTxPwmStart();
			}
		}
		else if (ptStopping)
		{
			ptUnkey(); // let go before the transmit screen took it: nothing went out
			return;
		}
		else if ((now - ptKeyedAt) >= PT_START_MS)
		{
			ptStop(true, "not keyed"); // a screen that keeps PTT for itself (Radio Setup, a message), or the keypad locked
			return;
		}
	}
	else if (trxTransmissionEnabled == false)
	{
		ptStop(true, (ptStopping ? NULL : ((HRC6000GetIsWakingState() == WAKING_MODE_FAILED) ? "no repeater" : "time out")));
		if (ptKeyed)
		{
			ptUnkey(); // FM: the transmitter is off already, so the pin stops now
		}
		return;
	}

	if (ptTxKeyed && (ptCodecSet == false))
	{
		ptCodecSet = ptSetCodec(); // tried again: the SPI link was busy
	}

	if (ptFramesIn != ptFramesSeen)
	{
		ptFramesSeen = ptFramesIn;
		ptLastFrameAt = now;
	}

	if (sessionOn == false)
	{
		ptStop(true, NULL); // nobody to tell
	}
	else if (ptStopping == false)
	{
		uint32_t longest = ((uint32_t) txLimitNow() * 1000U); // the radio's own time-out timer, or the channel's when it is shorter (txLimit.h)

		if ((now - ptKeyedAt) >= longest)
		{
			ptStop(true, "time out");
		}
		else if ((ptRelay == false) && ((now - ptLastFrameAt) >= PT_SILENT_MS))
		{
			ptStop(false, "no sound");
		}
	}

	if ((ptStopping && (ptPlay == PT_DONE)) || (ptStopping && ((now - ptStopAt) >= PT_STOP_MS)))
	{
		ptUnkey();
	}
}

const char *pcTxTakeEnded(void)
{
	const char *why = ptEndPending;

	ptEndPending = NULL;
	return why;
}

bool pcTxRadioTouched(bool touched, bool held)
{
	if ((ptKeyed == false) && (ptTouchHeld == false))
	{
		return false;
	}

	if (ptKeyed && touched)
	{
		ptStop(true, "radio");
	}
	ptTouchHeld = held;
	return true;
}

void pcTxTestTone(uint8_t tone, uint8_t carrier)
{
	if (tone != PC_TX_TONE_OFF)
	{
		ptCarrierSet = ((carrier < PC_TX_CARRIERS) ? (uint8_t)(carrier + 1U) : 0U);
		ptPlayerReset(true);
		ptToneKind = tone;
		pcTxPwmStart();
	}
	else
	{
		pcTxPwmStop();
		ptPlay = PT_OFF;
		ptTone = false;
		ptCarrierSet = 0;
	}
}
