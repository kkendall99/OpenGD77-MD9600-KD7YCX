/*
 * Copyright (C) 2026 TA8BMO
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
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
// Five-tone (Select-5 / ANI) receive decoder: CCIR, CCIR-70, ZVEI-1, ZVEI-2,
// PZVEI and EIA.
//
// (MD-9600 port) This is the detector from TA8BMO's fiveToneDecode.c, with the
// standards table, the Goertzel filters and the burst logic exactly as he wrote
// them. What is NOT here is the other half of his file, the part that takes
// over the HR-C6000 codec and runs the I2S capture: on the MD-9600 that job is
// done by fmAudioTap.c, which has two ways of getting at the receive audio and
// hands the samples to this decoder, the DTMF decoder, the Morse decoder and
// the APRS decoder alike.
//
// Also not here: the automatic five-tone answer. It needs the five-tone
// transmit code, which this build does not have.
//
// The tones are found with one Goertzel filter per frequency. 256-sample blocks
// give 32ms and 31.25Hz of resolution; the closest pair of CCIR digit tones,
// 1124 and 1197Hz, are 73Hz apart, so they come apart cleanly.
// ---------------------------------------------------------------------------
#include <math.h>
#include <string.h>
#include "functions/fiveToneDecode.h"
#include "functions/callLog.h"
#include "functions/dtmfDecode.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "functions/trx.h"
#include "functions/ticks.h"
#include "user_interface/uiGlobals.h"

#define FT_SAMPLE_RATE       8000.0f
#define FT_TONE_COUNT        16
#define FT_REPEAT_TONE_IDX   14     // 'E' in every standard, sent in place of a repeated digit

#define FT_MIN_BLOCKS        2      // a tone must hold for 2 blocks to count
#define FT_BURST_GAP_MS      250    // silence this long ends a burst

// (MD-9600) The winning tone must also hold at least this share of the block's
// energy. A loud tone that is not one of the sixteen - Morse on 700Hz, say -
// spills a little into every filter; the handheld's fixed silence floor keeps
// that out at the levels its codec delivers, but the level on this radio's ADC
// input is not known in advance and may be several times higher. On a fixed
// floor the spill of a strong tone then counts as a tone itself, hops between
// the two nearest filters, and passes for a five-tone sequence - which also
// silences the Morse decoder. A real tone holds nearly all of the energy of
// its block, the spill a few thousandths, so a tenth separates them at any
// level. It is the test the DTMF decoder already makes.
#define FT_ENERGY_SHARE      0.10f

// The standards, in the order General Options lists them. Frequencies as the
// Wikipedia selcall table and the Signal Identification Wiki agree on them
// (ZVEI-3 and DZVEI are left out: the two disagree on their digits, and EEA's
// 40ms tones on CCIR's 73Hz spacing are too much for this decoder).
//
// The block size has to let two blocks fit inside one tone even when the tone
// starts half way through a block, so roughly a third of the tone or less: 32ms
// for CCIR's 100ms, 20ms for CCIR-70 (still fine enough for its 73Hz spacing),
// 16ms for the ZVEI family (100Hz apart), 10ms for EIA's 33ms tones (141Hz apart).
static const fiveToneStandard_t FIVE_TONE_STANDARDS[FIVETONE_STANDARD_COUNT] =
{
	{ "CCIR",    { 1981, 1124, 1197, 1275, 1358, 1446, 1540, 1640, 1747, 1860,  2400,  930, 2247,  991, 2110, 1055 }, 100, 256 },
	{ "CCIR-70", { 1981, 1124, 1197, 1275, 1358, 1446, 1540, 1640, 1747, 1860,  2400,  930, 2247,  991, 2110, 1055 },  70, 160 },
	{ "ZVEI-1",  { 2400, 1060, 1160, 1270, 1400, 1530, 1670, 1830, 2000, 2200,  2800,  810,  970,  885, 2600,  680 },  70, 128 },
	{ "ZVEI-2",  { 2400, 1060, 1160, 1270, 1400, 1530, 1670, 1830, 2000, 2200,   885,  825,  740,  680,  970, 2600 },  70, 128 },
	{ "PZVEI",   { 2400, 1060, 1160, 1270, 1400, 1530, 1670, 1830, 2000, 2200,   970,  810, 2800,  885, 2600,  680 },  70, 128 },
	{ "EIA",     {  600,  741,  882, 1023, 1164, 1305, 1446, 1587, 1728, 1869,  2151, 2433, 2010, 2292,  459, 1091 },  33,  80 },
};

// Kept in the settings' spare UNUSED_1 field as 0xA500 + index: older firmware
// may have left something there, so anything without the 0xA5 mark means CCIR.
#define FT_STANDARD_MARK     0xA500

int fiveToneStandardIndex(void)
{
	uint16_t v = (uint16_t) nonVolatileSettings.UNUSED_1;

	return ((((v & 0xFF00) == FT_STANDARD_MARK) && ((v & 0x00FF) < FIVETONE_STANDARD_COUNT)) ? (v & 0x00FF) : 0);
}

const fiveToneStandard_t *fiveToneStandard(void)
{
	return &FIVE_TONE_STANDARDS[fiveToneStandardIndex()];
}

const char *fiveToneStandardName(int index)
{
	return FIVE_TONE_STANDARDS[((index >= 0) && (index < FIVETONE_STANDARD_COUNT)) ? index : 0].name;
}

void fiveToneSetStandardIndex(int index)
{
	if ((index >= 0) && (index < FIVETONE_STANDARD_COUNT))
	{
		settingsSet(nonVolatileSettings.UNUSED_1, (int16_t) (FT_STANDARD_MARK | index));
	}
}

static const char ftToneChar[FT_TONE_COUNT + 1] = "0123456789ABCDEF";

// Taken from the chosen standard each time the capture starts, so a new choice
// applies from the next opening of the squelch.
static const uint16_t *ftToneFreq = FIVE_TONE_STANDARDS[0].toneFreq;
static int     ftBlockN = 256;
static float   ftMinMag = 5.0e8f; // the silence floor, which grows with the square of the block size

static float   ftCoeff[FT_TONE_COUNT];
static float   ftS1[FT_TONE_COUNT];
static float   ftS2[FT_TONE_COUNT];
static int     ftCoeffStandard = -1; // which standard ftCoeff[] was worked out for
static int     ftBlockPos = 0;
static float   ftSum = 0.0f;     // of the block's samples, for its DC
static float   ftSumSq = 0.0f;

static volatile int   ftBestIdx = -1;
static volatile int   ftBestRatio = 0;

static int      ftCandidateIdx = -1;
static int      ftCandidateRuns = 0;
static int      ftStableIdx = -1;

static uint8_t  ftBurst[FIVETONE_TRACE_LEN];
static int      ftBurstLen = 0;
static uint32_t ftLastToneMs = 0;

// A real sequence changes tone from one to the next - the sender puts the
// repeat tone in place of a doubled digit, so it never sends the same tone
// twice running. Morse, on one pitch, is the same tone again and again. Our own
// radio sends it at 700Hz, which ZVEI-1 and PZVEI read as their 680Hz tone and
// EIA as its 741Hz digit 1: every element was logged as a tone, so the Morse
// decoder stood down for two seconds after each one and decoded nothing, and on
// EIA the elements even added up to a false "11111" code. So only a change of
// tone counts as five-tone activity, and a burst with no change in it is no code.
static uint32_t ftSequenceMs = 0;  // when the last change of tone was heard
static int      ftPrevPushIdx = -1;
static bool     ftBurstChanged = false;

static char     ftTrace[FIVETONE_TRACE_LEN + 1] = "";
static int      ftTraceLen = 0;

static char     ftLastCode[FIVETONE_CODE_LEN + 1] = "";
static bool     ftHaveCode = false;
static uint32_t ftLastCodeMs = 0;
static volatile bool ftBurstPending = false; // set by the ISR, consumed by the tick

static void ftResetDetector(void)
{
	for (int i = 0; i < FT_TONE_COUNT; i++)
	{
		ftS1[i] = 0.0f;
		ftS2[i] = 0.0f;
	}

	ftBlockPos = 0;
	ftSum = 0.0f;
	ftSumSq = 0.0f;
	ftBestIdx = -1;
	ftBestRatio = 0;
	ftCandidateIdx = -1;
	ftCandidateRuns = 0;
	ftStableIdx = -1;
	ftBurstLen = 0;
	ftPrevPushIdx = -1;
	ftBurstChanged = false;
}

// Turn the collected tones into digits. The transmitter substitutes the repeat
// tone whenever a digit would repeat the previous one, so undo that here. The
// last five tones are used, which drops any leading group tone.
static void ftFinishBurst(void)
{
	int start;
	char out[FIVETONE_CODE_LEN + 1];
	int prev = -1;
	bool changed = ftBurstChanged;

	ftBurstChanged = false;
	ftPrevPushIdx = -1;

	if ((ftBurstLen < FIVETONE_CODE_LEN) || (changed == false)) // one tone throughout is Morse, not a code
	{
		ftBurstLen = 0;
		return;
	}

	start = (ftBurstLen - FIVETONE_CODE_LEN);

	for (int i = 0; i < FIVETONE_CODE_LEN; i++)
	{
		int t = (int) ftBurst[start + i];

		if (t == FT_REPEAT_TONE_IDX)
		{
			if (prev < 0)
			{
				ftBurstLen = 0; // repeat tone with nothing to repeat - not a valid code
				return;
			}
			t = prev;
		}

		if (t > 9)
		{
			ftBurstLen = 0; // only plain digits make up an ANI code
			return;
		}

		out[i] = (char)('0' + t);
		prev = t;
	}
	out[FIVETONE_CODE_LEN] = 0;

	memcpy(ftLastCode, out, sizeof(out));
	ftHaveCode = true;
	ftLastCodeMs = ticksGetMillis();
	ftBurstPending = true;
	ftBurstLen = 0;
}

static void ftPushTone(int toneIdx)
{
	if (ftBurstLen < FIVETONE_TRACE_LEN)
	{
		ftBurst[ftBurstLen++] = (uint8_t) toneIdx;
	}
	else
	{
		for (int i = 0; i < (FIVETONE_TRACE_LEN - 1); i++)
		{
			ftBurst[i] = ftBurst[i + 1];
		}
		ftBurst[FIVETONE_TRACE_LEN - 1] = (uint8_t) toneIdx;
	}

	if (ftTraceLen >= FIVETONE_TRACE_LEN)
	{
		for (int i = 0; i < (FIVETONE_TRACE_LEN - 1); i++)
		{
			ftTrace[i] = ftTrace[i + 1];
		}
		ftTraceLen = (FIVETONE_TRACE_LEN - 1);
	}
	ftTrace[ftTraceLen++] = ftToneChar[toneIdx];
	ftTrace[ftTraceLen] = 0;

	{
		uint32_t now = ticksGetMillis();

		if ((ftPrevPushIdx >= 0) && (toneIdx != ftPrevPushIdx) && ((uint32_t)(now - ftLastToneMs) <= FT_BURST_GAP_MS))
		{
			ftSequenceMs = now;
			ftBurstChanged = true;
		}
		ftPrevPushIdx = toneIdx;
		ftLastToneMs = now;
	}
}

// End of one analysis block. Interrupt context - kept to plain arithmetic.
static void ftEndBlock(void)
{
	float bestMag = 0.0f;
	float secondMag = 0.0f;
	int bestIdx = -1;
	int detected = -1;
	// The block's energy without its DC.
	float energy = (ftSumSq - ((ftSum * ftSum) / (float) ftBlockN));

	ftSum = 0.0f;
	ftSumSq = 0.0f;

	for (int i = 0; i < FT_TONE_COUNT; i++)
	{
		float m = ((ftS1[i] * ftS1[i]) + (ftS2[i] * ftS2[i])) - (ftCoeff[i] * ftS1[i] * ftS2[i]);

		ftS1[i] = 0.0f;
		ftS2[i] = 0.0f;

		if (m > bestMag)
		{
			secondMag = bestMag;
			bestMag = m;
			bestIdx = i;
		}
		else if (m > secondMag)
		{
			secondMag = m;
		}
	}

	// Noise spreads its energy over every bin, so requiring the winner to stand
	// well clear of the runner-up rejects it without needing an absolute level
	// that would have to be calibrated per radio. The floor just keeps silence
	// from producing a winner at all.
	ftBestIdx = bestIdx;
	ftBestRatio = (int)((secondMag > 1.0f) ? (bestMag / secondMag) : 999.0f);

	// Nothing counts while DTMF is on the air: 1209, 1477 and 1633Hz are within
	// a bin of the CCIR tones for 2, 5 and 7, so a DTMF string would otherwise
	// leave a false five-tone code behind it.
	if ((bestIdx >= 0) && (bestMag > ftMinMag) && (bestMag > (secondMag * 5.0f)) &&
			(bestMag > (FT_ENERGY_SHARE * ((float) ftBlockN / 2.0f) * energy)) && (dtmfDecodeToneRecentlyActive() == false))
	{
		detected = bestIdx;
	}

	if ((detected >= 0) && (detected == ftCandidateIdx))
	{
		ftCandidateRuns++;
	}
	else
	{
		ftCandidateIdx = detected;
		ftCandidateRuns = 1;
	}

	if ((ftCandidateIdx >= 0) && (ftCandidateRuns == FT_MIN_BLOCKS) && (ftCandidateIdx != ftStableIdx))
	{
		ftStableIdx = ftCandidateIdx;
		ftPushTone(ftStableIdx);
	}
	else if (detected < 0)
	{
		ftStableIdx = -1; // silence, so an identical tone next time still counts
	}
}

// 8kHz samples from the capture. Interrupt context.
void fiveToneDecodeAudioSamples(const int16_t *samples, int count)
{
	if (ftCoeffStandard < 0)
	{
		return; // the capture always starts through fiveToneDecodeCaptureStart(); only a guard
	}

	for (int i = 0; i < count; i++)
	{
		float x = (float) samples[i];

		ftSum += x;
		ftSumSq += (x * x);

		for (int t = 0; t < FT_TONE_COUNT; t++)
		{
			float s0 = ((ftCoeff[t] * ftS1[t]) - ftS2[t]) + x;

			ftS2[t] = ftS1[t];
			ftS1[t] = s0;
		}

		if (++ftBlockPos >= ftBlockN)
		{
			ftBlockPos = 0;
			ftEndBlock();
		}
	}
}

// The capture is about to start (or to change its source): take the standard
// now in force and clear the filters. The caller makes sure no samples arrive
// while this runs.
void fiveToneDecodeCaptureStart(void)
{
	if (ftCoeffStandard != fiveToneStandardIndex())
	{
		const fiveToneStandard_t *std = fiveToneStandard();

		ftToneFreq = std->toneFreq;
		ftBlockN = std->decodeBlockN;
		ftMinMag = (5.0e8f * (((float) ftBlockN * (float) ftBlockN) / (256.0f * 256.0f))); // 5e8 was set for 256 samples
		for (int i = 0; i < FT_TONE_COUNT; i++)
		{
			ftCoeff[i] = 2.0f * cosf((2.0f * (float) M_PI * (float) ftToneFreq[i]) / FT_SAMPLE_RATE);
		}
		ftCoeffStandard = fiveToneStandardIndex();
	}

	ftResetDetector();
	dtmfDecodeReset();
}

// The capture has stopped: close out anything still in progress.
void fiveToneDecodeCaptureStop(void)
{
	if (ftBurstLen >= FIVETONE_CODE_LEN)
	{
		ftFinishBurst();
	}
}

void fiveToneDecodeTick(bool hasSignal)
{
	(void) hasSignal;

	// Drop the displayed code when the operator moves somewhere else. Keying off
	// the tuned frequency catches a channel step, a zone change and a hop to VFO
	// alike, without having to hook each of those paths.
	if (currentChannelData != NULL)
	{
		static uint32_t ftWatchedRxFreq = 0;

		if (currentChannelData->rxFreq != ftWatchedRxFreq)
		{
			ftWatchedRxFreq = currentChannelData->rxFreq;
			fiveToneDecodeClearLast();
			dtmfDecodeClearLast();
		}
	}

	// A burst ends on silence rather than on a tone count, so a leading group
	// tone does not shift the code.
	if ((ftBurstLen > 0) && ((uint32_t)(ticksGetMillis() - ftLastToneMs) > FT_BURST_GAP_MS))
	{
		ftFinishBurst();
	}

	dtmfDecodeTick();

	if (ftBurstPending)
	{
		ftBurstPending = false;
		callLogAdd(CALL_LOG_TYPE_5T, ftLastCode, ((currentChannelData != NULL) ? currentChannelData->rxFreq : 0U)); // here, not where the code lands: that is an interrupt
	}
}

bool fiveToneDecodeGetLast(char code[FIVETONE_CODE_LEN + 1], uint32_t *ageMs)
{
	if (!ftHaveCode)
	{
		return false;
	}

	memcpy(code, ftLastCode, (FIVETONE_CODE_LEN + 1));
	if (ageMs != NULL)
	{
		*ageMs = (uint32_t)(ticksGetMillis() - ftLastCodeMs);
	}
	return true;
}

// Called when the operator moves to another channel: the displayed code belongs
// to the channel it arrived on, so it should not follow them around.
void fiveToneDecodeClearLast(void)
{
	ftHaveCode = false;
	ftLastCode[0] = 0;
	ftBurstLen = 0;
}

const char *fiveToneDecodeGetTrace(void)
{
	return ftTrace;
}

void fiveToneDecodeClearTrace(void)
{
	ftTrace[0] = 0;
	ftTraceLen = 0;
}

void fiveToneDecodeGetLevels(int *toneIndex, uint16_t *toneFreq, int *ratio)
{
	int idx = ftBestIdx;

	if (toneIndex != NULL)
	{
		*toneIndex = idx;
	}
	if (toneFreq != NULL)
	{
		*toneFreq = ((idx >= 0) ? ftToneFreq[idx] : 0);
	}
	if (ratio != NULL)
	{
		*ratio = ftBestRatio;
	}
}

bool fiveToneDecodeToneRecentlyActive(void)
{
	// A change of tone, not just a tone: see ftSequenceMs.
	return ((ftSequenceMs != 0) && ((uint32_t)(ticksGetMillis() - ftSequenceMs) < 2000));
}

