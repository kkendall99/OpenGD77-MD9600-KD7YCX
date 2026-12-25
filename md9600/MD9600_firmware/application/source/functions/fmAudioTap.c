/*
 * Copyright (C) 2026 TA8BMO
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * MD-9600 port of the FM receive audio capture. The method, and the code it is
 * derived from, are TA8BMO's (fiveToneDecode.c in the MD-UV380 firmware).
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
// FM receive audio capture: where the APRS, five-tone, DTMF and Morse decoders
// get their samples from on the MD-9600.
//
// On the MD-UV380 this job is done inside fiveToneDecode.c, and there is one
// way to do it: the HR-C6000's codec digitises the receiver's audio and sends
// it to the processor over I2S once bit 7 of C6000 register 0x04/0xE0 is set.
//
// The MD-9600 is a different radio around the same two chips. Its receiver is
// built from discrete parts and its FM audio goes to the speaker on an
// analogue path, so the codec may hear nothing of it. What this radio does
// have is the receiver's audio on a processor pin (PC3, "RX_2T/5T"), put
// there by TYT for tone signalling and left unused by OpenGD77.
//
// So there are two routes here, and both are run:
//
//   ADC     PC3 sampled at 8kHz by the processor's own converter
//           (interfaces/rxAudioAdc.c). Takes nothing away from the rest of
//           the firmware.
//   Codec   the MD-UV380 method, exactly as there: set bit 7 of the codec
//           register, clear bit 6 so the microphone is off its input, check
//           the I2S word clock is toggling (i2s.c waits for it in a loop with
//           no way out), start the DMA, and put the register back afterwards.
//
// The decoders listen to one of them at a time. Which one is settled from
// what the routes deliver, not assumed:
//
//   - a route that stays silent while the other has audio is left;
//   - when both have audio, they take turns, one opening of the squelch each,
//     until something is decoded for certain (a packet with a good checksum, a
//     selective call, a DTMF sequence) - and the route that carried it is kept;
//   - once the ADC route is the one kept, the codec is left alone altogether.
//
// The choice can also be made by hand on the diagnostics page (Menu > Logs >
// APRS Log, hold Green), which shows the level on each route.
//
// As on the MD-UV380, capture runs only while the FM squelch is open and never
// during transmit or DMR; the codec route also lets go for a voice prompt,
// which needs the I2S link.
// ---------------------------------------------------------------------------
#include <stdlib.h>
#include "functions/fmAudioTap.h"
#include "functions/aprsDecode.h"
#include "functions/crossband.h"
#include "functions/dtmfDecode.h"
#include "functions/fiveToneDecode.h"
#include "functions/morseDecode.h"
#include "functions/trx.h"
#include "functions/sound.h"
#include "functions/usbAudio.h"
#include "functions/ticks.h"
#include "functions/voicePrompts.h"
#include "hardware/HR-C6000.h"
#include "interfaces/hr-c6000_spi.h"
#include "interfaces/i2s.h"
#include "interfaces/rxAudioAdc.h"

#define TAP_C6000_PAGE        0x04
#define TAP_C6000_CODEC_REG   0xE0
#define TAP_CODEC_CPU_BIT     0x80   // "CPU Controls Codec" - starts the codec and the I2S clock
#define TAP_CODEC_MIC_BIT     0x40   // "Mic Input to Line in 1" - off to hear the receiver
#define TAP_CODEC_BIT5        0x20   // undocumented; diagnostics only
#define TAP_CODEC_BIT4        0x10   // undocumented; diagnostics only

#define TAP_WS_PROBE_MS       6      // I2S word clock check, one frame is 125us
#define TAP_METER_BLOCKS      5      // 5 x 20ms: the meters are refreshed every 100ms

// Levels are the mean of |sample| on the 16-bit scale. A route counts as
// having audio above the first, and as silent below the second: one count of
// the 12-bit ADC is 16 here, so "silent" is a pin that does not move by more
// than its own noise.
#define TAP_ALIVE_LEVEL       96U
#define TAP_DEAD_LEVEL        32U
#define TAP_DEAD_WINDOWS      3      // 300ms of silence from the start, before a route is left mid-reception
#define TAP_IDLE_SWITCH_MS    200U   // a route that is not running at all is left after this long
#define TAP_NOTE_GUARD_MS     400U   // a decode this soon after the squelch opened belongs to the opening before

#if (WAV_BUFFER_SIZE != FM_TAP_BLOCK_SAMPLES) || (RX_AUDIO_ADC_BLOCK != FM_TAP_BLOCK_SAMPLES)
#error "Both routes must deliver FM_TAP_BLOCK_SAMPLES samples at a time"
#endif

// One route's level meter. The first group is the interrupt's own; the rest is
// read by the main loop, each field a single aligned word or less, and a
// reading that is one block stale does not matter.
typedef struct
{
	int32_t  accSum;      // signed sum, for the DC offset
	uint32_t accAbs;      // sum of |sample - DC|
	uint16_t accPeak;
	uint16_t accPeakR;
	int      accBlocks;
	int16_t  dcEstimate;  // from the previous 100ms; an offset does not move quickly

	volatile uint16_t level;
	volatile uint16_t peak;
	volatile uint16_t peakR;
	volatile int16_t  dc;
	volatile uint32_t blocks;

	// Since the squelch opened.
	volatile uint32_t sessionSum;     // of the 100ms levels
	volatile uint16_t sessionWindows;
	volatile uint16_t sessionMax;
} tapMeter_t;

static tapMeter_t tapMeter[FM_TAP_ROUTE_COUNT];

// Which route the decoders are fed from.
static volatile fmAudioTapSource_t tapSource = FM_TAP_SOURCE_AUTO;
static volatile fmAudioTapRoute_t  tapPrimary = FM_TAP_ROUTE_ADC;
static volatile bool     tapProven = false;
static volatile uint32_t tapSwitches = 0;
static volatile bool     tapEverAlive[FM_TAP_ROUTE_COUNT] = { false, false };
static bool     tapPrevAlive[FM_TAP_ROUTE_COUNT] = { false, false }; // main loop only, as is the rest of this block
static bool     tapHavePrev = false;
static bool     tapSessionOpen = false;
static uint32_t tapSessionStartMs = 0;
static bool     tapRestartSession = false;

static volatile bool tapForce = false;

// The codec route.
static bool     tapRunning = false;
static uint8_t  tapSavedE0 = 0;
static bool     tapHaveSavedE0 = false;
static volatile fmAudioTapInput_t tapInput = FM_TAP_INPUT_RX;
static fmAudioTapInput_t tapRunningInput = FM_TAP_INPUT_RX; // what the running capture was started with
static volatile uint32_t tapStartFailures = 0;
static volatile bool     tapClockSeen = false;
static bool              tapLastStartFailed = false; // main loop only
static volatile bool     tapHaveCodecReg = false;
static volatile uint8_t  tapCodecRegFound = 0;
static volatile uint8_t  tapCodecRegSet = 0;
static int16_t  tapCodecSamples[FM_TAP_BLOCK_SAMPLES];

// The ADC route.
static int16_t  tapAdcSamples[FM_TAP_BLOCK_SAMPLES];
static int32_t  tapAdcDcQ = 0;        // the pin's DC level, in 1/256 of a count
static bool     tapAdcDcPrimed = false;
static uint32_t tapAdcRawSum = 0;
static int      tapAdcRawBlocks = 0;
static volatile uint16_t tapAdcRawDc = 0;
static volatile uint32_t tapAdcFaults = 0;

static fmAudioTapRoute_t tapOtherRoute(fmAudioTapRoute_t route)
{
	return ((route == FM_TAP_ROUTE_ADC) ? FM_TAP_ROUTE_CODEC : FM_TAP_ROUTE_ADC);
}

static void tapMeterClearReading(tapMeter_t *m)
{
	// Nothing is being measured any more, so the meter must not keep showing
	// the last signal.
	m->level = 0;
	m->peak = 0;
	m->peakR = 0;
	m->dc = 0;
}

static void tapMeterRestart(tapMeter_t *m)
{
	m->accSum = 0;
	m->accAbs = 0;
	m->accPeak = 0;
	m->accPeakR = 0;
	m->accBlocks = 0;
}

// Interrupt context, after a route has finished a 100ms window.
//
// The one change made in the middle of a reception: the route being listened
// to has been silent since the squelch opened, has never carried anything, and
// the other one has audio. A packet starts with a few hundred milliseconds of
// flags, so there is still time to catch it. A route that has ever shown life
// is not left like this - a quiet start to a transmission would be enough to
// throw away a good route.
static void tapAutoMidSession(void)
{
	fmAudioTapRoute_t primary = tapPrimary;
	fmAudioTapRoute_t other = tapOtherRoute(primary);
	const tapMeter_t *p = &tapMeter[primary];
	const tapMeter_t *o = &tapMeter[other];

	if ((tapSource == FM_TAP_SOURCE_AUTO) && (tapEverAlive[primary] == false) &&
			(p->sessionWindows >= TAP_DEAD_WINDOWS) && (p->sessionMax < TAP_DEAD_LEVEL) &&
			(o->sessionWindows >= 1) && (o->level >= TAP_ALIVE_LEVEL))
	{
		tapPrimary = other;
		tapProven = false;
		tapSwitches++;
		fiveToneDecodeCaptureStart(); // the tone filters start clean on the new route
	}
}

// One block from one route: measure it, and if it is the route being listened
// to, decode it. Interrupt context. The two routes' interrupts have the same
// priority, so one never interrupts the other in here.
static void tapDeliver(fmAudioTapRoute_t route, const int16_t *samples, uint16_t peakR)
{
	tapMeter_t *m = &tapMeter[route];

	for (int i = 0; i < FM_TAP_BLOCK_SAMPLES; i++)
	{
		int32_t s = (int32_t) samples[i];
		uint32_t a = (uint32_t) abs(s - (int32_t) m->dcEstimate);

		m->accSum += s;
		m->accAbs += a;

		if (a > m->accPeak)
		{
			m->accPeak = (uint16_t)((a > 0xFFFFU) ? 0xFFFFU : a);
		}
	}

	if (peakR > m->accPeakR)
	{
		m->accPeakR = peakR;
	}

	if (++m->accBlocks >= TAP_METER_BLOCKS)
	{
		const int32_t n = (TAP_METER_BLOCKS * FM_TAP_BLOCK_SAMPLES);

		m->dcEstimate = (int16_t)(m->accSum / n);
		m->dc = m->dcEstimate;
		m->level = (uint16_t)(m->accAbs / (uint32_t) n);
		m->peak = m->accPeak;
		m->peakR = m->accPeakR;
		tapMeterRestart(m);

		if (m->sessionWindows < 0xFFFFU)
		{
			m->sessionSum += m->level;
			m->sessionWindows++;
		}
		if (m->level > m->sessionMax)
		{
			m->sessionMax = m->level;
		}
		if (m->level >= TAP_ALIVE_LEVEL)
		{
			tapEverAlive[route] = true;
		}

		tapAutoMidSession();
	}

	m->blocks++;

	// While the radio transmits the capture runs for the crossband alone
	// (crossband.c): the decoders have been told that the signal has ended.
	if ((route == tapPrimary) && (trxTransmissionEnabled == false) && (trxIsTransmitting == false))
	{
		dtmfDecodeAudioSamples(samples, FM_TAP_BLOCK_SAMPLES); // first, so the others already know if this is DTMF
		morseDecodeAudioSamples(samples, FM_TAP_BLOCK_SAMPLES);
		aprsDecodeAudioSamples(samples, FM_TAP_BLOCK_SAMPLES);
		fiveToneDecodeAudioSamples(samples, FM_TAP_BLOCK_SAMPLES);

		// And to the PC, when the OpenGD77 Companion is listening: what the
		// speaker has. The capture runs whenever the squelch is open, but with
		// a tone squelch the speaker stays off until the tone is right, and so
		// does this. Not once the radio transmits: the microphone's button
		// takes effect in the middle of a pass of the main loop, and until the
		// next pass has stopped the capture and switched the speaker off, a
		// block that completes here is the microphone's, or the receiver's as
		// its power goes.
		if (((getAudioAmpStatus() & AUDIO_AMP_MODE_RF) != 0) && (trxTransmissionEnabled == false) && (trxIsTransmitting == false))
		{
			usbAudioPutSamples(USB_AUDIO_SOURCE_FM, samples, FM_TAP_BLOCK_SAMPLES);
		}
	}
}

// ---------------------------------------------------------------------------
// The ADC route
// ---------------------------------------------------------------------------

// One block of raw conversions. The pin sits at some DC level with the audio
// on top of it; the decoders want the audio alone, on the 16-bit scale. A
// one-pole high-pass with its corner at 20Hz takes the DC off, and the twelve
// bits are moved up to the top of sixteen. Interrupt context.
static void tapAdcBlock(const uint16_t *raw, int count)
{
	uint32_t sum = 0;

	if (count != FM_TAP_BLOCK_SAMPLES)
	{
		return;
	}

	for (int i = 0; i < FM_TAP_BLOCK_SAMPLES; i++)
	{
		sum += (uint32_t)(raw[i] & 0x0FFFU);
	}

	if (!tapAdcDcPrimed)
	{
		// Start the filter at the level the pin is at, not at zero: otherwise
		// every capture would begin with a step the size of the bias.
		tapAdcDcQ = (int32_t)((sum << 8) / FM_TAP_BLOCK_SAMPLES);
		tapAdcDcPrimed = true;
	}

	for (int i = 0; i < FM_TAP_BLOCK_SAMPLES; i++)
	{
		int32_t q = ((int32_t)(raw[i] & 0x0FFFU) << 8);
		int32_t v;

		tapAdcDcQ += ((q - tapAdcDcQ) / 64);
		v = ((q - tapAdcDcQ) / 16); // out of 1/256 counts and up four bits

		if (v > 32767)
		{
			v = 32767;
		}
		else if (v < -32768)
		{
			v = -32768;
		}

		tapAdcSamples[i] = (int16_t) v;
	}

	tapAdcRawSum += sum;
	if (++tapAdcRawBlocks >= TAP_METER_BLOCKS)
	{
		tapAdcRawDc = (uint16_t)(tapAdcRawSum / (uint32_t)(TAP_METER_BLOCKS * FM_TAP_BLOCK_SAMPLES));
		tapAdcRawSum = 0;
		tapAdcRawBlocks = 0;
	}

	tapDeliver(FM_TAP_ROUTE_ADC, tapAdcSamples, 0);
	crossbandAudio(tapAdcSamples, FM_TAP_BLOCK_SAMPLES);
}

static void tapAdcStop(void)
{
	if (rxAudioAdcIsRunning())
	{
		rxAudioAdcStop();
	}

	tapMeterClearReading(&tapMeter[FM_TAP_ROUTE_ADC]);
	tapAdcRawDc = 0;
}

static void tapAdcStart(void)
{
	tapMeterRestart(&tapMeter[FM_TAP_ROUTE_ADC]);
	tapMeter[FM_TAP_ROUTE_ADC].dcEstimate = 0;
	tapAdcDcPrimed = false;
	tapAdcRawSum = 0;
	tapAdcRawBlocks = 0;

	(void) rxAudioAdcStart(tapAdcBlock);
}

// ---------------------------------------------------------------------------
// The codec route
// ---------------------------------------------------------------------------

// I2S receive tap: one call is WAV_BUFFER_SIZE left-channel samples, 20ms, in
// two halves with the right channel between them. Interrupt context.
static void tapCodecBlock(uint32_t bufNum)
{
	uint16_t peakR = 0;
	int n = 0;

	for (int h = 0; h < 2; h++)
	{
		for (int i = 0; i < WAV_BUFFER_SIZE; i += 2)
		{
			uint32_t ar = (uint32_t) abs((int32_t)(int16_t) i2s_Rx_Buffer[bufNum][h][i + 1]);

			tapCodecSamples[n++] = (int16_t) i2s_Rx_Buffer[bufNum][h][i];

			if (ar > peakR)
			{
				peakR = (uint16_t)((ar > 0xFFFFU) ? 0xFFFFU : ar);
			}
		}
	}

	tapDeliver(FM_TAP_ROUTE_CODEC, tapCodecSamples, peakR);
}

// i2s.c waits for the word clock in an unbounded loop before starting its DMA,
// which would hang the radio if the C6000 is not clocking. Check it first.
// (PA15 is I2S3_WS on the MD-9600 as on the MD-UV380.)
static bool tapI2SClockIsRunning(void)
{
	GPIO_PinState first = HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_15);
	uint32_t start = ticksGetMillis();

	while ((uint32_t)(ticksGetMillis() - start) < TAP_WS_PROBE_MS)
	{
		if (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_15) != first)
		{
			return true;
		}
	}

	return false;
}

// Puts the codec register back as it was found. The SPI link to the C6000 is
// shared with the C6000's own task, and a write is refused if that task is in
// the middle of one; a refused write stays owed and is tried again on a later
// pass, so the register cannot be left as the capture set it.
//
// It is put back only while the radio is still receiving FM, which is when it
// was saved. Going to transmit writes this register itself (HRC6000SetFMTx:
// 0xC9, microphone on), and so does a change to DMR, and both happen before
// the capture's next pass. Writing the saved receive value over that switched
// the microphone off for the whole transmission whenever PTT was pressed with
// the squelch open and this route running. What was saved is stale by then,
// and is dropped.
static bool tapRestoreCodecReg(void)
{
	if (tapHaveSavedE0)
	{
		if ((trxTransmissionEnabled == false) && (trxIsTransmitting == false) && (trxGetMode() == RADIO_MODE_ANALOG))
		{
			if (SPI0WritePageRegByte(TAP_C6000_PAGE, TAP_C6000_CODEC_REG, tapSavedE0) != 0)
			{
				return false;
			}
		}
		tapHaveSavedE0 = false;
	}

	return true;
}

static void tapStop(void)
{
	if (!tapRunning)
	{
		return;
	}

	i2sRxTapCallback = NULL;
	I2STerminateTransfers();
	(void) tapRestoreCodecReg();

	tapRunning = false;
	tapMeterClearReading(&tapMeter[FM_TAP_ROUTE_CODEC]);
}

static void tapStart(void)
{
	volatile uint8_t cur = 0;
	uint8_t want;
	fmAudioTapInput_t input = tapInput;

	if (tapRunning)
	{
		return;
	}

	// A restore still owed from the last capture comes first: until it is done
	// the register holds the capture's value, not the radio's.
	if (!tapRestoreCodecReg())
	{
		return;
	}

	if (SPI0ReadPageRegByte(TAP_C6000_PAGE, TAP_C6000_CODEC_REG, &cur) != 0)
	{
		return; // link busy - the next pass tries again
	}

	tapSavedE0 = (uint8_t) cur;

	// Run the codec, and take the microphone off its input so what gets
	// digitised is the receiver rather than the operator. The other choices are
	// for finding out how this radio is wired, and only ever set from the
	// diagnostics page.
	want = (uint8_t)((tapSavedE0 | TAP_CODEC_CPU_BIT) & (uint8_t)~TAP_CODEC_MIC_BIT);
	switch (input)
	{
		case FM_TAP_INPUT_MIC:
			want |= TAP_CODEC_MIC_BIT;
			break;
		case FM_TAP_INPUT_BIT5:
			want |= TAP_CODEC_BIT5;
			break;
		case FM_TAP_INPUT_BIT4:
			want |= TAP_CODEC_BIT4;
			break;
		default:
			break;
	}

	if (SPI0WritePageRegByte(TAP_C6000_PAGE, TAP_C6000_CODEC_REG, want) != 0)
	{
		return; // link busy, register untouched - the next pass tries again
	}
	tapHaveSavedE0 = true;

	tapCodecRegFound = tapSavedE0;
	tapCodecRegSet = want;
	tapHaveCodecReg = true;

	if (!tapI2SClockIsRunning())
	{
		// Codec did not come up - put the register back and try again later.
		(void) tapRestoreCodecReg();
		tapClockSeen = false;
		tapLastStartFailed = true;
		tapStartFailures++;
		return;
	}

	tapClockSeen = true;
	tapLastStartFailed = false;

	// Both flags clear so the sound system's own callbacks leave the data alone;
	// the transmit half is cleared so nothing stale is sent back to the C6000.
	isSending = false;
	isReceiving = false;
	memset((void *)i2s_Rx_Buffer, 0, sizeof(i2s_Rx_Buffer));
	memset((void *)i2s_Tx_Buffer, 0, sizeof(i2s_Tx_Buffer));

	tapMeterRestart(&tapMeter[FM_TAP_ROUTE_CODEC]);

	soundStartDMA();
	i2sRxTapCallback = tapCodecBlock;
	tapRunningInput = input;
	tapRunning = true;
}

// The codec route, for one pass of the main loop.
static void tapCodecTick(bool wanted)
{
	if (wanted)
	{
		if (!tapRunning)
		{
			// A start that fails costs TAP_WS_PROBE_MS of this loop, which runs
			// every millisecond. On a radio whose codec never clocks that would
			// be most of the CPU, so a start that follows a failed one waits.
			static uint32_t lastAttempt = 0;
			uint32_t now = ticksGetMillis();

			if ((tapLastStartFailed == false) || ((uint32_t)(now - lastAttempt) >= 250U))
			{
				lastAttempt = now;
				tapStart();
			}
		}
		else if (tapRunningInput != tapInput)
		{
			tapStop(); // picked up again, with the new input, on the next pass
		}
		else
		{
			// The C6000 stopped clocking, most likely because it was powered
			// down and re-initialised. Drop everything and pick it up again.
			// Checked every 100ms rather than every pass: the check itself
			// reads the pin for as long as it takes to see an edge.
			static uint32_t lastClockCheck = 0;
			uint32_t now = ticksGetMillis();

			if ((uint32_t)(now - lastClockCheck) >= 100U)
			{
				lastClockCheck = now;

				if (!tapI2SClockIsRunning())
				{
					tapClockSeen = false;
					tapStop();
				}
			}
		}
	}
	else
	{
		if (tapRunning)
		{
			tapStop();
		}
		else
		{
			(void) tapRestoreCodecReg(); // does nothing unless a restore is still owed
		}
	}
}

// ---------------------------------------------------------------------------
// Choosing the route
// ---------------------------------------------------------------------------

// The squelch has just opened and nothing is being captured yet: decide which
// route the decoders listen to this time.
static void tapSessionBegin(void)
{
	fmAudioTapSource_t source = tapSource;

	if (source == FM_TAP_SOURCE_ADC)
	{
		tapPrimary = FM_TAP_ROUTE_ADC;
	}
	else if (source == FM_TAP_SOURCE_CODEC)
	{
		tapPrimary = FM_TAP_ROUTE_CODEC;
	}
	else if ((tapProven == false) && tapHavePrev)
	{
		if (tapPrevAlive[FM_TAP_ROUTE_ADC] && tapPrevAlive[FM_TAP_ROUTE_CODEC])
		{
			// Both carried something last time and neither has decoded
			// anything yet: take turns until one does.
			tapPrimary = tapOtherRoute(tapPrimary);
			tapSwitches++;
		}
		else if (tapPrevAlive[FM_TAP_ROUTE_ADC] != tapPrevAlive[FM_TAP_ROUTE_CODEC])
		{
			fmAudioTapRoute_t alive = (tapPrevAlive[FM_TAP_ROUTE_ADC] ? FM_TAP_ROUTE_ADC : FM_TAP_ROUTE_CODEC);

			if (tapPrimary != alive)
			{
				tapPrimary = alive;
				tapSwitches++;
			}
		}
	}

	for (int r = 0; r < FM_TAP_ROUTE_COUNT; r++)
	{
		tapMeter[r].sessionSum = 0;
		tapMeter[r].sessionWindows = 0;
		tapMeter[r].sessionMax = 0;
	}

	tapSessionStartMs = ticksGetMillis();
	fiveToneDecodeCaptureStart(); // takes the five-tone standard now chosen, clears the tone filters
}

// The squelch has closed and both captures are stopped: remember what each
// route delivered, for the choice at the next opening.
static void tapSessionEnd(void)
{
	bool alive[FM_TAP_ROUTE_COUNT];
	bool measured = false;

	for (int r = 0; r < FM_TAP_ROUTE_COUNT; r++)
	{
		const tapMeter_t *m = &tapMeter[r];

		alive[r] = ((m->sessionWindows >= 2U) && ((m->sessionSum / m->sessionWindows) >= TAP_ALIVE_LEVEL));
		if (m->sessionWindows >= 2U)
		{
			measured = true;
		}
	}

	if (measured) // an opening too short to measure says nothing either way
	{
		fmAudioTapRoute_t primary = tapPrimary;

		tapPrevAlive[FM_TAP_ROUTE_ADC] = alive[FM_TAP_ROUTE_ADC];
		tapPrevAlive[FM_TAP_ROUTE_CODEC] = alive[FM_TAP_ROUTE_CODEC];
		tapHavePrev = true;

		// A route that decoded once and has now gone silent while the other
		// has audio is no longer taken on trust.
		if (tapProven && (alive[primary] == false) && alive[tapOtherRoute(primary)])
		{
			tapProven = false;
		}
	}

	fiveToneDecodeCaptureStop();
}

void fmAudioTapTick(bool hasSignal)
{
	fmAudioTapSource_t source = tapSource;
	bool allowed = ((hasSignal || tapForce) &&
			(trxGetMode() == RADIO_MODE_ANALOG) &&
			(trxTransmissionEnabled == false) &&
			(trxIsTransmitting == false));
	bool relaying = crossbandIsRelaying(); // the ADC route goes on while the radio transmits: it is what is sent
	bool wantAdc;
	bool wantCodec;

	allowed = (allowed || relaying);
	if (tapRestartSession)
	{
		tapRestartSession = false;
		allowed = false; // this pass closes what is open; the next one starts again
	}

	if (allowed && (tapSessionOpen == false))
	{
		tapSessionBegin();
		tapSessionOpen = true;
	}

	wantAdc = (allowed && (relaying || (source != FM_TAP_SOURCE_CODEC)));

	// The codec is left alone when it is not asked for, once the ADC route has
	// proved itself, and whenever a voice prompt needs the I2S link.
	wantCodec = (allowed && (relaying == false) && (source != FM_TAP_SOURCE_ADC) && (voicePromptsIsPlaying() == false) &&
			((source == FM_TAP_SOURCE_CODEC) || (tapProven == false) || (tapPrimary == FM_TAP_ROUTE_CODEC)));

	if (wantAdc)
	{
		if (rxAudioAdcIsRunning() && rxAudioAdcHasFault())
		{
			tapAdcStop(); // overrun: started afresh on the next pass
			tapAdcFaults++;
		}
		else if (!rxAudioAdcIsRunning())
		{
			tapAdcStart();
		}
	}
	else
	{
		tapAdcStop();
	}

	tapCodecTick(wantCodec);

	if (tapSessionOpen)
	{
		if (!allowed)
		{
			tapSessionEnd();
			tapSessionOpen = false;
		}
		else if ((source == FM_TAP_SOURCE_AUTO) && (tapProven == false) &&
				((uint32_t)(ticksGetMillis() - tapSessionStartMs) >= TAP_IDLE_SWITCH_MS))
		{
			// The route being listened to is not running at all - a codec that
			// will not clock, say - and the other one is: listen to that.
			fmAudioTapRoute_t primary = tapPrimary;
			bool primaryRunning = ((primary == FM_TAP_ROUTE_ADC) ? rxAudioAdcIsRunning() : tapRunning);
			bool otherRunning = ((primary == FM_TAP_ROUTE_ADC) ? tapRunning : rxAudioAdcIsRunning());

			if ((primaryRunning == false) && otherRunning && (tapMeter[primary].sessionWindows == 0U))
			{
				__disable_irq(); // not between two blocks of the route being switched to
				tapPrimary = tapOtherRoute(primary);
				tapSwitches++;
				fiveToneDecodeCaptureStart();
				__enable_irq();
			}
		}
	}
}

// Stops both captures and closes the session now, rather than on the next pass
// of the main loop. For code that is about to key the transmitter and then
// holds the loop up while it does: the codec is handed back while the radio is
// still receiving, and no decoder is run during the first bits of a packet.
void fmAudioTapRelease(void)
{
	tapAdcStop();
	tapCodecTick(false);

	if (tapSessionOpen)
	{
		tapSessionEnd();
		tapSessionOpen = false;
	}
}

void fmAudioTapNoteDecode(void)
{
	// What was just decoded came in on the route being listened to - unless the
	// squelch has opened again since, in which case that may have changed.
	if ((tapSource == FM_TAP_SOURCE_AUTO) &&
			((tapSessionOpen == false) || ((uint32_t)(ticksGetMillis() - tapSessionStartMs) >= TAP_NOTE_GUARD_MS)))
	{
		tapProven = true;
	}
}

void fmAudioTapGetStatus(fmAudioTapStatus_t *status)
{
	const tapMeter_t *codec = &tapMeter[FM_TAP_ROUTE_CODEC];
	const tapMeter_t *adc = &tapMeter[FM_TAP_ROUTE_ADC];

	status->running = tapRunning;
	status->clockSeen = tapClockSeen;
	status->haveCodecReg = tapHaveCodecReg;
	status->codecRegFound = tapCodecRegFound;
	status->codecRegSet = tapCodecRegSet;
	status->levelL = codec->level;
	status->peakL = codec->peak;
	status->peakR = codec->peakR;
	status->dcL = codec->dc;
	status->blocks = codec->blocks;
	status->startFailures = tapStartFailures;

	status->adcRunning = rxAudioAdcIsRunning();
	status->adcLevel = adc->level;
	status->adcPeak = adc->peak;
	status->adcDc = tapAdcRawDc;
	status->adcBlocks = adc->blocks;
	status->adcFaults = tapAdcFaults;

	status->source = tapSource;
	status->primary = tapPrimary;
	status->proven = tapProven;
	status->switches = tapSwitches;
}

void fmAudioTapSetSource(fmAudioTapSource_t source)
{
	if ((source < FM_TAP_SOURCE_COUNT) && (source != tapSource))
	{
		tapSource = source;
		tapRestartSession = true; // whatever is running is closed and started again under the new choice

		// Auto starts its working-out from the beginning, on the ADC route.
		tapProven = false;
		tapHavePrev = false;
		tapEverAlive[FM_TAP_ROUTE_ADC] = false;
		tapEverAlive[FM_TAP_ROUTE_CODEC] = false;
		if (source == FM_TAP_SOURCE_AUTO)
		{
			tapPrimary = FM_TAP_ROUTE_ADC;
		}
	}
}

fmAudioTapSource_t fmAudioTapGetSource(void)
{
	return tapSource;
}

void fmAudioTapSetInput(fmAudioTapInput_t input)
{
	if (input < FM_TAP_INPUT_COUNT)
	{
		tapInput = input;
	}
}

fmAudioTapInput_t fmAudioTapGetInput(void)
{
	return tapInput;
}

void fmAudioTapSetForce(bool force)
{
	tapForce = force;
}

bool fmAudioTapGetForce(void)
{
	return tapForce;
}
