/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * FM transmit audio test page, Logs > FM TX Test. A test image only: it tries
 * the ways processor audio might reach the FM transmitter, one per row, so that
 * a single flash covers them all. docs/fm-audio-input.md has the reasoning, the
 * candidates (the row names start with their IDs) and the log of results.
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
// What a test does
//
// Ent on a row starts it. A transmitting test keys the radio at the lowest
// power setting on the channel it is on (FM only; refused where the APRS
// sender would refuse), sets that row's registers, feeds a 1 kHz tone its way
// for five seconds, then unkeys and puts every register it changed back. Any
// key stops it early, as do PTT and leaving the screen (fmTxTestTick(), from
// the main loop, so the radio is unkeyed even if this page is never called
// again). The person listens on another radio and notes what they hear.
//
// The read tests (R0a, R0b) watch the C6000's FM data area for three seconds:
// the first eight bytes of each half, in the receive RAM and in the transmit
// RAM, and register 0x82. At 1.5 s they copy one half (512 bytes) and look at
// it four ways (16-bit high byte first or low byte first, 8-bit signed or
// offset). Up/Down on the result shows those bytes in hex.
//
// Nothing here touches the codeplug or the settings.
// ---------------------------------------------------------------------------
#include <string.h>
#include <stdio.h>
#include "main.h"
#include "functions/aprs.h"
#include "functions/pcTx.h"
#include "functions/fmAudioTap.h"
#include "functions/rxPowerSaving.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "hardware/HR-C6000.h"
#include "interfaces/hr-c6000_spi.h"
#include "interfaces/i2s.h"
#include "io/buttons.h"
#include "io/keyboard.h"
#include "io/LEDs.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/menuFmTxTest.h"

typedef enum
{
	FT_RX_READ = 0,  // watch the RAM while receiving; no transmission
	FT_TX_READ,      // watch the RAM during an ordinary transmission from the microphone
	FT_PIN_LOCAL,    // 1 kHz square wave on the beep pin, receiving: does the MD-9600's own speaker beep?
	FT_PWM,          // the tone as PWM on a pin, transmitting
	FT_RAM,          // the tone written into the FM data area, transmitting
	FT_MELODY,       // the beep task's tone (OpenMusic, page 3), transmitting
	FT_I2S           // the tone over the I2S audio link, transmitting
} ftKind_t;

typedef struct
{
	const char *row;  // list row, 16 characters at most, starting with the candidate's ID
	uint8_t kind;
	uint8_t e0;       // codec register 0xE0 while it runs; 0 = as transmit set it (0xC9, microphone on)
	uint8_t r10;      // register 0x10; 0 = as transmit set it (0x80)
	uint8_t r06;      // bits set in register 0x06
	uint8_t r36;      // bits set in register 0x36
	uint8_t r60;      // register 0x60 to restart the transmitter with; 0 = 0x80
	uint8_t pin;      // FT_PWM: PC7 or PC8
	uint8_t sine;     // FT_PWM: 1 sine-wave PWM, not a square wave; 2 the sine as the PC's sound is sent (pcTx.c: DMA); 3 a square wave that way
	uint8_t carrier;  // FT_PWM, sine 2 or 3: PC_TX_CARRIER_...
} ftTest_t;

// 0xE0: bit 6 is the microphone's input (Line in 1), bit 1 the C6000's other
// analogue input (Mic_p), where TYT's handhelds wire the beep pin (OpenRTX).
static const ftTest_t ftTests[] =
{
	{ "D1 DMA sine in2",  FT_PWM,       0x8B, 0,    0,    0,    0,    8, 2, PC_TX_CARRIER_64K },
	{ "D2 DMA sine no2",  FT_PWM,       0x89, 0,    0,    0,    0,    8, 2, PC_TX_CARRIER_64K },
	{ "R0a RX RAM read",  FT_RX_READ,   0,    0,    0,    0,    0,    0, 0 },
	{ "R0b TX RAM read",  FT_TX_READ,   0,    0,    0,    0,    0,    0, 0 },
	{ "P0 beep pin, RX",  FT_PIN_LOCAL, 0,    0,    0,    0,    0,    8, 0 },
	{ "P1a pin8 sq in2",  FT_PWM,       0x8B, 0,    0,    0,    0,    8, 0 },
	{ "P1b pin8 sq +mic", FT_PWM,       0xCB, 0,    0,    0,    0,    8, 0 },
	{ "P1c pin8 sine",    FT_PWM,       0x8B, 0,    0,    0,    0,    8, 1 },
	{ "P2 pin7 square",   FT_PWM,       0x89, 0,    0,    0,    0,    7, 0 },
	{ "F1 RAM plain",     FT_RAM,       0x89, 0,    0,    0,    0,    0, 0 },
	{ "R1a RAM 10=84",    FT_RAM,       0x89, 0x84, 0,    0,    0,    0, 0 },
	{ "R1b RAM 10=88",    FT_RAM,       0x89, 0x88, 0,    0,    0,    0, 0 },
	{ "R1c RAM 10=8C",    FT_RAM,       0x89, 0x8C, 0,    0,    0,    0, 0 },
	{ "F2 RAM 06 b2",     FT_RAM,       0x89, 0,    0x04, 0,    0,    0, 0 },
	{ "F3a RAM 60=C0",    FT_RAM,       0x89, 0,    0,    0,    0xC0, 0, 0 },
	{ "F3b RAM 60=40",    FT_RAM,       0x89, 0,    0,    0,    0x40, 0, 0 },
	{ "F4 RAM 36 b1",     FT_RAM,       0x89, 0,    0,    0x02, 0,    0, 0 },
	{ "F5 OpenMusic",     FT_MELODY,    0x89, 0,    0,    0,    0,    0, 0 },
	{ "F6 I2S 06 b2",     FT_I2S,       0x89, 0,    0x04, 0,    0,    0, 0 },
	{ "F7 I2S 06 b4",     FT_I2S,       0x89, 0,    0x10, 0,    0,    0, 0 },
};

#define FT_COUNT         ((int)(sizeof(ftTests) / sizeof(ftTests[0])))
#define FT_RUN_MS        5000U  // a transmitting test
#define FT_READ_MS       3000U  // a read test, and the speaker test
#define FT_WAIT_MS        150U  // before anything starts: lets a key beep finish
#define FT_SETTLE_MS      200U  // after keying, before the row's own settings
#define FT_POLL_MS          2U
#define FT_REFILL_MS      250U  // the FM data area is written again at least this often
#define FT_SNAP_AT_MS    1500U
#define FT_SNAP_BYTES     512   // one half of the FM data area
#define FT_CHUNK           64   // bytes per transfer: each is made with interrupts held off
#define FT_HEX_BYTES       48   // per page of the hex dump: six lines of eight
#define FT_HEX_PAGES     ((FT_SNAP_BYTES + FT_HEX_BYTES - 1) / FT_HEX_BYTES)
#define FT_PWM_TOP       1125U  // 72 MHz / 1125 = 64 kHz carrier; a new sample every 8 periods = 8 kHz
#define FT_LINE_CHARS      21

// 1 kHz at 8,000 samples a second: eight samples a cycle, so both halves of the
// FM data area (256 samples each) and every I2S buffer hold whole cycles, and
// whichever part the chip reads, the tone runs on unbroken.
static const int16_t ftTone[8] = { 0, 8485, 12000, 8485, 0, -8485, -12000, -8485 };
static const int16_t ftMelody[] = { 1000, 4500, -1, -1 };

typedef enum
{
	FT_IDLE = 0,  // the list
	FT_WAIT,
	FT_SETTLE,
	FT_RUN,
	FT_DONE       // the result
} ftState_t;

extern volatile bool SPI0inUse; // spi.c

// Everything starts at zero (dev-instructions.md 3.3).
static ftState_t   ftState;
static int         ftSel;
static int         ftCur;
static int         ftPage;
static uint32_t    ftT0;
static uint32_t    ftRunStart;
static uint32_t    ftRunMs;
static uint32_t    ftLastPoll;
static uint32_t    ftLastFill;
static uint32_t    ftLastDraw;
static uint32_t    ftIgnoreKeysUntil;
static bool        ftStopReq;
static bool        ftStopByKey;
static bool        ftStopByPtt;
static bool        ftDirty;
static bool        ftKeyed;
static bool        ftPwmOn;
static bool        ftDmaOn;
static bool        ftI2sOn;
static bool        ftI2sOk;
static bool        ftMelodyOn;
static bool        ftAmpOn;
static bool        ftRegsSaved;
static const char *ftRefusal;
static uint8_t     ftSaved06;
static uint8_t     ftSaved36;
static uint8_t     ftSaved81;
static uint8_t     ftSavedPower;
static uint8_t     ftOr82;
static uint16_t    ftN7;
static uint16_t    ftN1;
static uint16_t    ftFills;
static uint16_t    ftFillFails;

// The read tests watch four places: the start of each half of the FM data
// area, in the receive RAM (slots 0, 1) and the transmit RAM (slots 2, 3).
static uint8_t     ftPrev[4][8];
static bool        ftHavePrev[4];
static uint16_t    ftChanges[4];
static uint32_t    ftLastChange[4];
static uint32_t    ftSumInterval[4];
static uint16_t    ftIntervals[4];
static uint8_t     ftSnap[FT_SNAP_BYTES];
static bool        ftSnapDone;
static bool        ftSnapFlat;
static int         ftRatio[4];  // roughness under each reading of the bytes, x100: the right reading is the smoothest
static int         ftPeak;
static int         ftFreq;

static volatile uint8_t ftSineIdx;
static volatile uint8_t ftPwmPin;
static uint16_t    ftSineCcr[8];

static void ftDraw(void);

// ---------------------------------------------------------------------------
// The C6000
// ---------------------------------------------------------------------------
static bool ftWrite(uint8_t reg, uint8_t val)
{
	for (int i = 0; i < 20; i++)
	{
		if (SPI0WritePageRegByte(0x04, reg, val) == 0)
		{
			return true;
		}
		vTaskDelay((1 / portTICK_PERIOD_MS));
	}

	return false;
}

static bool ftRead(uint8_t reg, uint8_t *val)
{
	volatile uint8_t v = 0;

	for (int i = 0; i < 20; i++)
	{
		if (SPI0ReadPageRegByte(0x04, reg, &v) == 0)
		{
			*val = v;
			return true;
		}
		vTaskDelay((1 / portTICK_PERIOD_MS));
	}

	return false;
}

// One transfer to or from the C6000's RAM, with the long (11-bit) address the
// RAM above 0xFF needs: bit 6 of the command, then the address low byte first,
// as SPI0WritePageRegByteExtended() sends it. Commands (manual table 5.1):
// 0x42 writes the transmit RAM, 0xC2 reads the receive RAM, 0xC6 reads the
// transmit RAM. False, having done nothing, if the link is busy.
static bool ftRamXfer(uint8_t cmd, uint16_t addr, uint8_t *data, int len)
{
	uint8_t tx[3 + FT_CHUNK];
	uint8_t rx[3 + FT_CHUNK];
	UBaseType_t saved;

	if ((len <= 0) || (len > FT_CHUNK) || SPI0inUse)
	{
		return false;
	}

	SPI0inUse = true;
	saved = taskENTER_CRITICAL_FROM_ISR();

	tx[0] = cmd;
	tx[1] = (uint8_t)(addr & 0xFF);
	tx[2] = (uint8_t)((addr >> 8) & 0x07);

	if (cmd & 0x80)
	{
		memset(tx + 3, 0xFF, len);
		SPI0Read(tx, rx, (uint8_t)(len + 3));
	}
	else
	{
		memcpy(tx + 3, data, len);
		SPI0Write(tx, (uint8_t)(len + 3));
	}

	SPI0inUse = false;
	taskEXIT_CRITICAL_FROM_ISR(saved);

	if (cmd & 0x80)
	{
		memcpy(data, rx + 3, len);
	}

	return true;
}

static bool ftRam(uint8_t cmd, uint16_t addr, uint8_t *data, int len)
{
	while (len > 0)
	{
		int n = ((len > FT_CHUNK) ? FT_CHUNK : len);
		int tries = 0;

		while (ftRamXfer(cmd, addr, data, n) == false)
		{
			if (++tries >= 20)
			{
				return false;
			}
			vTaskDelay((1 / portTICK_PERIOD_MS));
		}

		addr += n;
		data += n;
		len -= n;
	}

	return true;
}

// Both halves of the FM data area (transmit RAM 0x030 to 0x42F) with the tone:
// 16-bit samples, high byte first, as the HR-C7000 manual has them.
static void ftFillRam(void)
{
	uint8_t chunk[FT_CHUNK];
	bool ok = true;

	for (int i = 0; i < FT_CHUNK; i += 2)
	{
		uint16_t s = (uint16_t)ftTone[(i / 2) & 7];

		chunk[i] = (uint8_t)(s >> 8);
		chunk[i + 1] = (uint8_t)(s & 0xFF);
	}

	for (uint16_t a = 0x030; a < 0x430; a += FT_CHUNK)
	{
		if (ftRam(0x42, a, chunk, FT_CHUNK) == false)
		{
			ok = false;
			break;
		}
	}

	if (ok)
	{
		ftFills++;
	}
	else
	{
		ftFillFails++;
	}
}

// Reads register 0x82 (interrupt status), keeps what it showed, and clears it.
// In FM mode nothing else reads it: the C6000 interrupt handlers act only in
// DMR mode (HAL_GPIO_EXTI_Callback).
static uint8_t ftPoll82(void)
{
	volatile uint8_t v = 0;

	if (SPI0ReadPageRegByte(0x04, 0x82, &v) != 0)
	{
		return 0;
	}

	if (v != 0)
	{
		ftOr82 |= v;
		if (v & 0x80)
		{
			ftN7++;
		}
		if (v & 0x02)
		{
			ftN1++;
		}
		(void) SPI0WritePageRegByte(0x04, 0x83, v);
	}

	return v;
}

// ---------------------------------------------------------------------------
// PWM on PC8 (BEEP_PWM) or PC7 (CTC_DCS_PWM): TIM8 channel 3 or 2, both on
// alternate function 3. TIM8 is otherwise unused (HAL.md section 11). Its
// timer clock is 72 MHz.
// ---------------------------------------------------------------------------
static void ftPwmStart(uint8_t pin, bool sine)
{
	GPIO_InitTypeDef g = { 0 };
	uint32_t ccr;

	ftPwmPin = pin;
	__HAL_RCC_TIM8_CLK_ENABLE();
	TIM8->CR1 = 0;
	TIM8->DIER = 0;
	TIM8->CCER = 0;

	if (sine)
	{
		for (int k = 0; k < 8; k++)
		{
			ftSineCcr[k] = (uint16_t)((FT_PWM_TOP / 2) + ((ftTone[k] * 500) / 12000));
		}
		ftSineIdx = 0;
		TIM8->PSC = 0;
		TIM8->ARR = FT_PWM_TOP - 1;
		TIM8->RCR = 7;   // an update, and a new sample, every 8 periods
		ccr = ftSineCcr[0];
	}
	else
	{
		TIM8->PSC = 71;  // 1 MHz
		TIM8->ARR = 999; // 1 kHz
		TIM8->RCR = 0;
		ccr = 500;       // square
	}

	if (pin == 8)
	{
		TIM8->CCMR2 = (TIM_CCMR2_OC3M_2 | TIM_CCMR2_OC3M_1 | TIM_CCMR2_OC3PE); // PWM mode 1, preloaded
		TIM8->CCR3 = ccr;
		TIM8->CCER = TIM_CCER_CC3E;
	}
	else
	{
		TIM8->CCMR1 = (TIM_CCMR1_OC2M_2 | TIM_CCMR1_OC2M_1 | TIM_CCMR1_OC2PE);
		TIM8->CCR2 = ccr;
		TIM8->CCER = TIM_CCER_CC2E;
	}
	TIM8->BDTR = TIM_BDTR_MOE; // an advanced timer's outputs stay off without it
	TIM8->EGR = TIM_EGR_UG;
	TIM8->SR = 0;

	// Each pin driven the way main.c drives it: PC8 push-pull, PC7 open drain.
	g.Pin = ((pin == 8) ? BEEP_PWM_Pin : CTC_DCS_PWM_Pin);
	g.Mode = ((pin == 8) ? GPIO_MODE_AF_PP : GPIO_MODE_AF_OD);
	g.Pull = GPIO_NOPULL;
	g.Speed = GPIO_SPEED_FREQ_HIGH;
	g.Alternate = GPIO_AF3_TIM8;
	HAL_GPIO_Init(GPIOC, &g);

	if (sine)
	{
		TIM8->DIER = TIM_DIER_UIE;
		HAL_NVIC_SetPriority(TIM8_UP_TIM13_IRQn, 5, 0);
		HAL_NVIC_EnableIRQ(TIM8_UP_TIM13_IRQn);
	}

	TIM8->CR1 = (TIM_CR1_ARPE | TIM_CR1_CEN);
	ftPwmOn = true;
}

static void ftPwmStop(void)
{
	GPIO_InitTypeDef g = { 0 };

	HAL_NVIC_DisableIRQ(TIM8_UP_TIM13_IRQn);
	TIM8->DIER = 0;
	TIM8->CR1 = 0;
	TIM8->CCER = 0;
	TIM8->BDTR = 0;
	__HAL_RCC_TIM8_CLK_DISABLE();

	// Back as main.c left them: PC8 an output held low, PC7 an open-drain
	// output, released.
	if (ftPwmPin == 8)
	{
		HAL_GPIO_WritePin(BEEP_PWM_GPIO_Port, BEEP_PWM_Pin, GPIO_PIN_RESET);
		g.Pin = BEEP_PWM_Pin;
		g.Mode = GPIO_MODE_OUTPUT_PP;
	}
	else
	{
		HAL_GPIO_WritePin(CTC_DCS_PWM_GPIO_Port, CTC_DCS_PWM_Pin, GPIO_PIN_SET);
		g.Pin = CTC_DCS_PWM_Pin;
		g.Mode = GPIO_MODE_OUTPUT_OD;
	}
	g.Pull = GPIO_NOPULL;
	g.Speed = GPIO_SPEED_FREQ_LOW;
	HAL_GPIO_Init(GPIOC, &g);

	ftPwmOn = false;
}

// 8,000 times a second while P1c runs: the next sample of the sine.
void TIM8_UP_TIM13_IRQHandler(void)
{
	if (TIM8->SR & TIM_SR_UIF)
	{
		uint8_t i = (uint8_t)((ftSineIdx + 1) & 7);

		TIM8->SR = ~TIM_SR_UIF;
		ftSineIdx = i;

		if (ftPwmPin == 8)
		{
			TIM8->CCR3 = ftSineCcr[i];
		}
		else
		{
			TIM8->CCR2 = ftSineCcr[i];
		}
	}
}

// ---------------------------------------------------------------------------
// The tone over I2S, in every buffer, left and right alike. The start waits for
// the C6000's word clock (PA15), so look for it first, as fmAudioTap.c does.
// ---------------------------------------------------------------------------
static bool ftI2sStart(void)
{
	GPIO_PinState first = HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_15);
	uint32_t start = ticksGetMillis();
	bool moving = false;
	uint16_t *w = &i2s_Tx_Buffer[0][0][0];
	int n = (int)(sizeof(i2s_Tx_Buffer) / sizeof(uint16_t));

	while ((uint32_t)(ticksGetMillis() - start) < 3U)
	{
		if (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_15) != first)
		{
			moving = true;
			break;
		}
	}

	if (moving == false)
	{
		return false;
	}

	// Both flags clear, so the sound system's callbacks leave the buffers alone.
	isSending = false;
	isReceiving = false;

	for (int i = 0; i < n; i++)
	{
		w[i] = (uint16_t)ftTone[(i >> 1) & 7];
	}

	return I2SStartDMA((uint16_t *)i2s_Tx_Buffer, (uint16_t *)i2s_Rx_Buffer, (NUM_I2S_BUFFERS * 2 * WAV_BUFFER_SIZE));
}

// ---------------------------------------------------------------------------
// The read tests
// ---------------------------------------------------------------------------
static void ftWatch(int slot, uint8_t cmd, uint16_t addr, uint32_t now)
{
	uint8_t b[8];

	if (ftRamXfer(cmd, addr, b, sizeof(b)) == false)
	{
		return; // link busy: next pass
	}

	if (ftHavePrev[slot] && (memcmp(b, ftPrev[slot], sizeof(b)) != 0))
	{
		ftChanges[slot]++;
		if (ftLastChange[slot] != 0)
		{
			ftSumInterval[slot] += (now - ftLastChange[slot]);
			ftIntervals[slot]++;
		}
		ftLastChange[slot] = now;
	}

	memcpy(ftPrev[slot], b, sizeof(b));
	ftHavePrev[slot] = true;
}

// Sample i of the copied half, read as: 0 16-bit high byte first, 1 16-bit low
// byte first, 2 8-bit signed, 3 8-bit offset by 128.
static int32_t ftSample(int f, int i)
{
	switch (f)
	{
		case 0:
			return (int16_t)((ftSnap[2 * i] << 8) | ftSnap[(2 * i) + 1]);
		case 1:
			return (int16_t)((ftSnap[(2 * i) + 1] << 8) | ftSnap[2 * i]);
		case 2:
			return (int8_t)ftSnap[i];
		default:
			return ((int32_t)ftSnap[i] - 128);
	}
}

// Audio at 8,000 samples a second changes little from one sample to the next;
// the same bytes read the wrong way look like noise. So the smallest ratio of
// sample-to-sample change to level marks the right reading.
static void ftAnalyse(void)
{
	ftSnapFlat = true;
	for (int i = 1; i < FT_SNAP_BYTES; i++)
	{
		if (ftSnap[i] != ftSnap[0])
		{
			ftSnapFlat = false;
			break;
		}
	}

	for (int f = 0; f < 4; f++)
	{
		int n = ((f < 2) ? (FT_SNAP_BYTES / 2) : FT_SNAP_BYTES);
		int32_t sum = 0;
		int32_t absSum = 0;
		int32_t diffSum = 0;
		int32_t peak = 0;
		int crossings = 0;

		for (int i = 0; i < n; i++)
		{
			sum += ftSample(f, i);
		}

		int32_t mean = sum / n;
		int32_t prev = ftSample(f, 0) - mean;

		for (int i = 0; i < n; i++)
		{
			int32_t x = ftSample(f, i) - mean;
			int32_t a = ((x < 0) ? -x : x);

			absSum += a;
			if (a > peak)
			{
				peak = a;
			}

			if (i > 0)
			{
				int32_t d = x - prev;

				diffSum += ((d < 0) ? -d : d);
				if ((x < 0) != (prev < 0))
				{
					crossings++;
				}
			}
			prev = x;
		}

		ftRatio[f] = ((absSum > 0) ? (int)(((int64_t)diffSum * 100) / absSum) : 0);

		if (f == 0)
		{
			ftPeak = (int)peak;
			ftFreq = (crossings * 8000) / (2 * n);
		}
	}
}

// ---------------------------------------------------------------------------
// Running a test
// ---------------------------------------------------------------------------
static bool ftTransmits(const ftTest_t *t)
{
	return ((t->kind != FT_RX_READ) && (t->kind != FT_PIN_LOCAL));
}

static bool ftIsRead(const ftTest_t *t)
{
	return ((t->kind == FT_RX_READ) || (t->kind == FT_TX_READ));
}

static uint32_t ftDuration(const ftTest_t *t)
{
	return ((ftIsRead(t) || (t->kind == FT_PIN_LOCAL)) ? FT_READ_MS : FT_RUN_MS);
}

static bool ftRunning(void)
{
	return ((ftState == FT_WAIT) || (ftState == FT_SETTLE) || (ftState == FT_RUN));
}

static void ftStart(int index)
{
	const ftTest_t *t = &ftTests[index];

	ftCur = index;
	ftPage = 0;
	ftRunMs = 0;
	ftStopReq = false;
	ftStopByKey = false;
	ftStopByPtt = false;
	ftI2sOk = false;
	ftRefusal = NULL;
	ftOr82 = 0;
	ftN7 = 0;
	ftN1 = 0;
	ftFills = 0;
	ftFillFails = 0;
	ftSnapDone = false;
	memset(ftHavePrev, 0, sizeof(ftHavePrev));
	memset(ftChanges, 0, sizeof(ftChanges));
	memset(ftLastChange, 0, sizeof(ftLastChange));
	memset(ftSumInterval, 0, sizeof(ftSumInterval));
	memset(ftIntervals, 0, sizeof(ftIntervals));

	if (ftTransmits(t))
	{
		ftRefusal = aprsSendCheck(); // DMR, receive only, out of band, scanning, already transmitting
	}
	else if (trxGetMode() != RADIO_MODE_ANALOG)
	{
		ftRefusal = "FM only";
	}

	ftState = ((ftRefusal != NULL) ? FT_DONE : FT_WAIT);
	ftT0 = ticksGetMillis();
	ftDirty = true;
}

static void ftFinish(void)
{
	const ftTest_t *t = &ftTests[ftCur];

	if (ftPwmOn)
	{
		ftPwmStop();
	}
	if (ftDmaOn)
	{
		pcTxTestTone(PC_TX_TONE_OFF, 0);
		ftDmaOn = false;
	}
	if (ftI2sOn)
	{
		I2STerminateTransfers(); // the DMA stops at its next interrupt
		ftI2sOn = false;
	}
	if (ftMelodyOn)
	{
		soundSetMelody(NULL);
		ftMelodyOn = false;
	}
	if (ftAmpOn)
	{
		disableAudioAmp(AUDIO_AMP_MODE_BEEP);
		ftAmpOn = false;
	}

	if (ftKeyed)
	{
		// As the APRS sender ends a packet (aprsBeaconingTxStateTick()).
		// Receive writes 0x10, 0x60 and 0xE0 back (HRC6000SetFMRx()).
		trxTransmissionEnabled = false;
		LedWrite(LED_RED, 0);
		trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
		trxActivateRx(true);
		trxIsTransmitting = false;
		trxSetPowerFromLevel(ftSavedPower);
		ftKeyed = false;
	}

	if (ftRegsSaved)
	{
		(void) ftWrite(0x06, (uint8_t)(ftSaved06 & ~0x02)); // bit 1 (OpenMusic) is the beep task's to set
		(void) ftWrite(0x36, ftSaved36);
		(void) ftWrite(0x81, ftSaved81);
		(void) ftWrite(0x83, 0xFF);
		ftRegsSaved = false;
	}

	if (ftIsRead(t) && ftSnapDone)
	{
		ftAnalyse();
	}

	ftState = FT_DONE;
	ftPage = 0;
	ftDirty = true;
}

static void ftBegin(void)
{
	const ftTest_t *t = &ftTests[ftCur];

	ftRegsSaved = (ftRead(0x06, &ftSaved06) && ftRead(0x36, &ftSaved36) && ftRead(0x81, &ftSaved81));
	if (ftRegsSaved == false)
	{
		ftRefusal = "C6000 link busy";
		ftFinish();
		return;
	}

	if (ftTransmits(t))
	{
		// As the APRS sender keys (aprsKeyAndStart()), at the lowest power.
		fmAudioTapRelease();
		rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);
		ftSavedPower = trxGetPowerLevel();
		trxSetPowerFromLevel(0);
		LedWrite(LED_GREEN, 0);
		LedWrite(LED_RED, 1);
		HRC6000ClearIsWakingState();
		trxSetTX();
		ftKeyed = true;
	}

	ftState = FT_SETTLE;
	ftT0 = ticksGetMillis();
}

static void ftApply(void)
{
	const ftTest_t *t = &ftTests[ftCur];

	(void) ftWrite(0x81, 0xFF); // every interrupt shows in 0x82 (FM receive leaves the mask at 0x19)
	(void) ftWrite(0x83, 0xFF); // and starts clear

	if (t->e0 != 0)
	{
		(void) ftWrite(0xE0, t->e0);
	}
	if (t->r06 != 0)
	{
		(void) ftWrite(0x06, (uint8_t)((ftSaved06 & ~0x02) | t->r06));
	}
	if (t->r36 != 0)
	{
		(void) ftWrite(0x36, (uint8_t)(ftSaved36 | t->r36));
	}
	if (t->r10 != 0)
	{
		(void) ftWrite(0x10, t->r10);
	}

	switch (t->kind)
	{
		case FT_RAM:
			ftFillRam();
			// Restart the transmitter so that it takes up the settings, as
			// HRC6000SetDTMF() does to send a code.
			(void) ftWrite(0x60, 0x00);
			(void) ftWrite(0x60, ((t->r60 != 0) ? t->r60 : 0x80));
			ftLastFill = ticksGetMillis();
			break;

		case FT_PWM:
			if (t->sine >= 2)
			{
				// The PC's own path: TIM8 fed by DMA, on the row's carrier.
				pcTxTestTone(((t->sine == 3) ? PC_TX_TONE_SQUARE : PC_TX_TONE_SINE), t->carrier);
				ftDmaOn = true;
			}
			else
			{
				ftPwmStart(t->pin, (t->sine != 0));
			}
			break;

		case FT_PIN_LOCAL:
			enableAudioAmp(AUDIO_AMP_MODE_BEEP);
			ftAmpOn = true;
			ftPwmStart(8, false);
			break;

		case FT_MELODY:
			soundSetMelody(ftMelody);
			ftMelodyOn = true;
			break;

		case FT_I2S:
			ftI2sOk = ftI2sStart();
			ftI2sOn = ftI2sOk;
			break;

		default: // the read tests change nothing
			break;
	}
}

static void ftPollRun(uint32_t now)
{
	const ftTest_t *t = &ftTests[ftCur];
	uint8_t v;

	if ((uint32_t)(now - ftLastPoll) < FT_POLL_MS)
	{
		return;
	}
	ftLastPoll = now;

	if (ftIsRead(t))
	{
		ftWatch(0, 0xC2, 0x030, now);
		ftWatch(1, 0xC2, 0x230, now);
		ftWatch(2, 0xC6, 0x030, now);
		ftWatch(3, 0xC6, 0x230, now);

		if ((ftSnapDone == false) && ((uint32_t)(now - ftRunStart) >= FT_SNAP_AT_MS))
		{
			ftSnapDone = ftRam(((t->kind == FT_RX_READ) ? 0xC2 : 0xC6), 0x030, ftSnap, FT_SNAP_BYTES);
		}
	}

	v = ftPoll82();

	// Written again when the chip asks (0x82 bit 7, "FM mode: sending data
	// request") and in any case every 250 ms.
	if ((t->kind == FT_RAM) && ((v & 0x80) || ((uint32_t)(now - ftLastFill) >= FT_REFILL_MS)))
	{
		ftFillRam();
		ftLastFill = now;
	}
}

void fmTxTestTick(uiEvent_t *ev)
{
	uint32_t now;

	if (ftRunning() == false)
	{
		return;
	}

	now = ticksGetMillis();

	if (menuSystemGetCurrentMenuNumber() != UI_APRS_LOG)
	{
		ftStopReq = true;
	}
	if (ev->buttons & BUTTON_PTT)
	{
		ftStopReq = true;
		ftStopByPtt = true;
	}

	switch (ftState)
	{
		case FT_WAIT:
			if (ftStopReq)
			{
				ftFinish();
			}
			else if ((uint32_t)(now - ftT0) >= FT_WAIT_MS)
			{
				ftBegin();
			}
			break;

		case FT_SETTLE:
			if (ftStopReq)
			{
				ftFinish();
			}
			else if ((uint32_t)(now - ftT0) >= FT_SETTLE_MS)
			{
				ftApply();
				ftRunStart = ticksGetMillis();
				ftLastPoll = ftRunStart - FT_POLL_MS;
				ftState = FT_RUN;
				ftDirty = true;
			}
			break;

		case FT_RUN:
			ftPollRun(now);
			ftRunMs = (now - ftRunStart);
			if (ftStopReq || (ftRunMs >= ftDuration(&ftTests[ftCur])))
			{
				ftFinish();
			}
			break;

		default:
			break;
	}
}

// ---------------------------------------------------------------------------
// The page
// ---------------------------------------------------------------------------
static void ftLine(int line, const char *text)
{
	char cut[FT_LINE_CHARS + 1];

	snprintf(cut, sizeof(cut), "%s", text);
	displayPrintAt(1, (16 + (line * 8)), cut, FONT_SIZE_1);
}

static unsigned ftAvg(int slot)
{
	return ((ftIntervals[slot] > 0) ? (unsigned)(ftSumInterval[slot] / ftIntervals[slot]) : 0U);
}

static void ftDrawList(void)
{
	char row[17];

	menuDisplayTitle("FM TX Test");
	menuDataGlobal.numItems = FT_COUNT;
	menuDataGlobal.currentItemIndex = ftSel;

	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		int mNum = menuGetMenuOffset(FT_COUNT, i);

		if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
		{
			continue;
		}
		else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
		{
			break;
		}

		snprintf(row, sizeof(row), "%s", ftTests[mNum].row);
		menuDisplayEntry(i, mNum, row, -1, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
	}
}

static void ftDrawRunning(const ftTest_t *t)
{
	char s[40];

	menuDisplayTitle(t->row);

	if (ftState == FT_RUN)
	{
		uint32_t left = ftDuration(t) - ((ftRunMs < ftDuration(t)) ? ftRunMs : ftDuration(t));

		snprintf(s, sizeof(s), "%s %us", (ftTransmits(t) ? "TRANSMITTING" : "LISTENING"), (unsigned)((left + 999U) / 1000U));
		ftLine(0, s);
	}
	else
	{
		ftLine(0, "Starting...");
	}

	switch (t->kind)
	{
		case FT_RX_READ:
			ftLine(1, "UV390: talk or hum");
			break;
		case FT_TX_READ:
			ftLine(1, "Talk/hum into mic");
			break;
		case FT_PIN_LOCAL:
			ftLine(1, "Listen to MD-9600");
			break;
		default:
			ftLine(1, "Listen on the UV390");
			break;
	}

	if (ftTransmits(t))
	{
		ftLine(2, "Lowest power");
	}

	snprintf(s, sizeof(s), "0x82 seen %02X", ftOr82);
	ftLine(3, s);

	if (ftIsRead(t))
	{
		snprintf(s, sizeof(s), "chg %u %u %u %u", ftChanges[0], ftChanges[1], ftChanges[2], ftChanges[3]);
		ftLine(4, s);
	}
	else if (t->kind == FT_RAM)
	{
		snprintf(s, sizeof(s), "fills %u fail %u", ftFills, ftFillFails);
		ftLine(4, s);
	}

	ftLine(5, "Any key stops");
}

static void ftDrawReadResult(const ftTest_t *t)
{
	char s[40];

	if (ftPage == 0)
	{
		menuDisplayTitle(t->row);
		// Changes seen at the start of each half, and the average time between them.
		snprintf(s, sizeof(s), "RX %3u/%-3u %3u/%-3u", ftChanges[0], ftAvg(0), ftChanges[1], ftAvg(1));
		ftLine(0, s);
		snprintf(s, sizeof(s), "TX %3u/%-3u %3u/%-3u", ftChanges[2], ftAvg(2), ftChanges[3], ftAvg(3));
		ftLine(1, s);
		snprintf(s, sizeof(s), "82 %02X b7 %u b1 %u", ftOr82, ftN7, ftN1);
		ftLine(2, s);

		if (ftSnapDone == false)
		{
			ftLine(3, "no copy made");
		}
		else if (ftSnapFlat)
		{
			snprintf(s, sizeof(s), "copy: all %02X", ftSnap[0]);
			ftLine(3, s);
		}
		else
		{
			snprintf(s, sizeof(s), "B%d L%d s%d u%d", ftRatio[0], ftRatio[1], ftRatio[2], ftRatio[3]);
			ftLine(3, s);
			snprintf(s, sizeof(s), "pk %d ~%dHz", ftPeak, ftFreq);
			ftLine(4, s);
		}

		ftLine(5, (ftSnapDone ? "Up/Dn: hex Ent: list" : "Ent: list"));
	}
	else
	{
		int first = (ftPage - 1) * FT_HEX_BYTES;

		snprintf(s, sizeof(s), "%s hex %d/%d", ((t->kind == FT_RX_READ) ? "RX" : "TX"), ftPage, FT_HEX_PAGES);
		menuDisplayTitle(s);

		for (int line = 0; line < 6; line++)
		{
			int at = first + (line * 8);
			char *p = s;

			if (at >= FT_SNAP_BYTES)
			{
				break;
			}

			p += snprintf(p, sizeof(s), "%03X ", (unsigned)(0x030 + at));
			for (int k = 0; (k < 8) && ((at + k) < FT_SNAP_BYTES); k++)
			{
				p += snprintf(p, (size_t)(sizeof(s) - (size_t)(p - s)), "%02X", ftSnap[at + k]);
			}
			ftLine(line, s);
		}
	}
}

static void ftDrawResult(const ftTest_t *t)
{
	char s[40];

	if (ftRefusal != NULL)
	{
		menuDisplayTitle(t->row);
		ftLine(0, "Not run:");
		ftLine(1, ftRefusal);
		ftLine(5, "Ent: list");
		return;
	}

	if (ftIsRead(t))
	{
		ftDrawReadResult(t);
		return;
	}

	menuDisplayTitle(t->row);

	if (ftStopByPtt)
	{
		ftLine(0, "Stopped by PTT");
	}
	else
	{
		snprintf(s, sizeof(s), "%s %u.%us", (ftStopByKey ? "Stopped at" : "Ran"), (unsigned)(ftRunMs / 1000U), (unsigned)((ftRunMs % 1000U) / 100U));
		ftLine(0, s);
	}

	snprintf(s, sizeof(s), "82 %02X b7 %u b1 %u", ftOr82, ftN7, ftN1);
	ftLine(1, s);

	switch (t->kind)
	{
		case FT_RAM:
			snprintf(s, sizeof(s), "RAM fills %u fail %u", ftFills, ftFillFails);
			ftLine(2, s);
			break;
		case FT_I2S:
			ftLine(2, (ftI2sOk ? "I2S tone sent" : "No I2S clock"));
			break;
		default:
			break;
	}

	if (t->kind == FT_PIN_LOCAL)
	{
		ftLine(3, "Did the MD-9600's");
		ftLine(4, "own speaker beep?");
	}
	else
	{
		ftLine(3, "What did the UV390");
		ftLine(4, "hear? Note it down.");
	}

	ftLine(5, "Ent: list");
}

static void ftDraw(void)
{
	ftLastDraw = ticksGetMillis();
	ftDirty = false;

	displayClearBuf();

	if (ftState == FT_IDLE)
	{
		ftDrawList();
	}
	else if (ftState == FT_DONE)
	{
		ftDrawResult(&ftTests[ftCur]);
	}
	else
	{
		ftDrawRunning(&ftTests[ftCur]);
	}

	displayRender();
}

void fmTxTestOpen(void)
{
	if (ftRunning() == false)
	{
		ftState = FT_IDLE;
	}

	if ((ftSel < 0) || (ftSel >= FT_COUNT))
	{
		ftSel = 0;
	}

	ftDraw();
}

bool fmTxTestHandle(uiEvent_t *ev)
{
	if (ev->hasEvent && (ev->events & KEY_EVENT))
	{
		// No key beeps while a test runs or just after: the beep task works
		// register 0x06 and the C6000 link (dev-instructions.md 5.8).
		if (ftRunning())
		{
			if (ev->keys.key != 0)
			{
				ftStopReq = true;
				ftStopByKey = true;
				ftIgnoreKeysUntil = ev->time + 800U; // the release of the key that stopped it
			}
			ev->keys.key = 0;
			ev->keys.event = 0;
			return true;
		}

		if ((int32_t)(ftIgnoreKeysUntil - ev->time) > 0)
		{
			ev->keys.key = 0;
			ev->keys.event = 0;
			return true;
		}

		bool down = (KEYCHECK_PRESS(ev->keys, KEY_DOWN) || KEYCHECK_PRESS(ev->keys, KEY_FRONT_DOWN) ||
				KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_ROTARY_INCREMENT));
		bool up = (KEYCHECK_PRESS(ev->keys, KEY_UP) || KEYCHECK_PRESS(ev->keys, KEY_FRONT_UP) ||
				KEYCHECK_PRESS(ev->keys, KEY_LEFT) || KEYCHECK_PRESS(ev->keys, KEY_ROTARY_DECREMENT));
		bool green = KEYCHECK_SHORTUP(ev->keys, KEY_GREEN);
		bool red = KEYCHECK_SHORTUP(ev->keys, KEY_RED);

		if (ftState == FT_DONE)
		{
			int pages = ((ftIsRead(&ftTests[ftCur]) && ftSnapDone && (ftRefusal == NULL)) ? FT_HEX_PAGES : 0);

			if ((down || up) && (pages > 0))
			{
				ftPage = (down ? ((ftPage + 1) % (pages + 1)) : ((ftPage + pages) % (pages + 1)));
				ftDraw();
			}
			else if (green || red)
			{
				ftState = FT_IDLE;
				ftDraw();
			}
			return true;
		}

		if (down)
		{
			ftSel = ((ftSel + 1) % FT_COUNT);
			ftDraw();
		}
		else if (up)
		{
			ftSel = ((ftSel + FT_COUNT - 1) % FT_COUNT);
			ftDraw();
		}
		else if (green)
		{
			ev->keys.key = 0; // no beep as the test starts
			ev->keys.event = 0;
			ftStart(ftSel);
			ftDraw();
		}
		else if (red)
		{
			return false;
		}
		return true;
	}

	if (ev->hasEvent && (ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		ftDraw();
		return true;
	}

	if (ftDirty || (ftRunning() && ((uint32_t)(ticksGetMillis() - ftLastDraw) >= 250U)))
	{
		ftDraw();
	}

	return true;
}
