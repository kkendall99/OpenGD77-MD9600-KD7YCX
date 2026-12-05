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
// Receive audio through the processor's ADC (MD-9600 only).
//
// The MD-9600's receiver is not inside a chip, as it is on the handhelds: the
// demodulated audio is an ordinary analogue signal on the board, and TYT ran a
// copy of it to the processor for their own tone signalling. In the CubeMX
// project this firmware is built from, that pin is PC3 and is labelled
// "RX_2T/5T" - receive, two-tone / five-tone - and it is set up as input 13 of
// ADC2. Stock OpenGD77 initialises ADC2 and then never uses it.
//
// So nothing has to be taken away from anybody to listen on it. This samples
// PC3 at 8kHz:
//
//   TIM2      counts the 8kHz. Its update event is the ADC's trigger, so the
//             sample clock is exact and does not depend on how busy the
//             processor is. TIM2 is otherwise unused.
//   ADC2      one conversion of input 13 per trigger, 12 bits.
//   DMA2 S3   moves each result into a buffer of two 20ms halves, round and
//             round, with an interrupt at the middle and at the end. Stream 3
//             channel 1 is one of ADC2's two request lines; the other, stream
//             2, is USART1's receiver here.
//
// The registers are written directly rather than through the HAL: the HAL's
// ADC2 handle stays as main.c left it, and its interrupt handler, which runs
// for ADC1 as well, finds none of ADC2's interrupts enabled and does nothing.
//
// What this cannot know is the level and the DC bias the signal has on that
// pin; fmAudioTap.c measures both and shows them on the diagnostics page.
// ---------------------------------------------------------------------------
#include "interfaces/rxAudioAdc.h"

#define RXA_ADC             ADC2
#define RXA_ADC_INPUT       13U               // PC3
#define RXA_TIMER           TIM2
#define RXA_STREAM          DMA2_Stream3
#define RXA_STREAM_IRQ      DMA2_Stream3_IRQn
#define RXA_SAMPLE_RATE     8000U

#define RXA_DMA_FLAGS       (DMA_LISR_TCIF3 | DMA_LISR_HTIF3 | DMA_LISR_TEIF3 | DMA_LISR_DMEIF3 | DMA_LISR_FEIF3)

// 144 ADC clock cycles of sampling: 35us at the 4.5MHz the ADCs run at, long
// enough for a source of some tens of kilohms, and with the 12 cycles of
// conversion still well inside the 125us between triggers.
#define RXA_SAMPLE_TIME     6U

static uint16_t rxaBuffer[2][RX_AUDIO_ADC_BLOCK];
static volatile rxAudioAdcCallback_t rxaCallback = NULL;
static volatile bool rxaRunning = false;
static volatile bool rxaFault = false;

// TIM2 is on APB1. A timer there is clocked at twice the bus frequency unless
// the bus runs undivided.
static uint32_t rxaTimerClock(void)
{
	uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();

	return (((RCC->CFGR & RCC_CFGR_PPRE1) == 0U) ? pclk1 : (pclk1 * 2U));
}

static void rxaStreamOff(void)
{
	RXA_STREAM->CR &= ~(DMA_SxCR_EN | DMA_SxCR_TCIE | DMA_SxCR_HTIE | DMA_SxCR_TEIE | DMA_SxCR_DMEIE);

	// The enable bit reads back as set until the transfer in hand has finished.
	for (int i = 0; (i < 10000) && ((RXA_STREAM->CR & DMA_SxCR_EN) != 0U); i++)
	{
	}

	DMA2->LIFCR = RXA_DMA_FLAGS; // the clear bits sit at the same positions as the flags
}

bool rxAudioAdcStart(rxAudioAdcCallback_t callback)
{
	if (rxaRunning)
	{
		return true;
	}

	__HAL_RCC_ADC2_CLK_ENABLE();
	__HAL_RCC_DMA2_CLK_ENABLE();
	__HAL_RCC_TIM2_CLK_ENABLE();

	// Everything stopped first, whatever state it was left in.
	RXA_TIMER->CR1 = 0U;
	RXA_ADC->CR2 = 0U;
	rxaStreamOff();

	memset(rxaBuffer, 0, sizeof(rxaBuffer));
	rxaCallback = callback;
	rxaFault = false;

	// The sample clock.
	RXA_TIMER->PSC = 0U;
	RXA_TIMER->ARR = ((rxaTimerClock() / RXA_SAMPLE_RATE) - 1U);
	RXA_TIMER->CNT = 0U;
	RXA_TIMER->DIER = 0U;
	RXA_TIMER->EGR = TIM_EGR_UG;          // load the period now (the ADC is still off, so this triggers nothing)
	RXA_TIMER->SR = 0U;
	RXA_TIMER->CR2 = TIM_CR2_MMS_1;       // the update event is the trigger output

	// The DMA: ADC2's data register to the buffer, 16 bits at a time, circular.
	RXA_STREAM->PAR = (uint32_t) &RXA_ADC->DR;
	RXA_STREAM->M0AR = (uint32_t) rxaBuffer;
	RXA_STREAM->NDTR = (2U * RX_AUDIO_ADC_BLOCK);
	RXA_STREAM->FCR = 0U;                 // direct mode, no FIFO
	RXA_STREAM->CR = (DMA_SxCR_CHSEL_0 |  // channel 1: ADC2
			DMA_SxCR_PL_0 |               // medium priority
			DMA_SxCR_MSIZE_0 | DMA_SxCR_PSIZE_0 | // 16 bits both ends
			DMA_SxCR_MINC | DMA_SxCR_CIRC |
			DMA_SxCR_TCIE | DMA_SxCR_HTIE | DMA_SxCR_TEIE);

	HAL_NVIC_SetPriority(RXA_STREAM_IRQ, 5, 0); // as the I2S DMA, which does the same kind of work
	HAL_NVIC_EnableIRQ(RXA_STREAM_IRQ);
	RXA_STREAM->CR |= DMA_SxCR_EN;

	// The converter: input 13 alone, started by TIM2's trigger output, with a
	// DMA request after every conversion.
	RXA_ADC->CR1 = 0U;                    // 12 bits, no scan, no interrupts
	RXA_ADC->SMPR1 = ((RXA_ADC->SMPR1 & ~ADC_SMPR1_SMP13) | (RXA_SAMPLE_TIME << ADC_SMPR1_SMP13_Pos));
	RXA_ADC->SQR1 = 0U;                   // a sequence of one
	RXA_ADC->SQR3 = RXA_ADC_INPUT;
	RXA_ADC->SR = 0U;
	RXA_ADC->CR2 = (ADC_CR2_ADON | ADC_CR2_DMA | ADC_CR2_DDS |
			ADC_CR2_EXTEN_0 |                         // on the rising edge of...
			(ADC_CR2_EXTSEL_2 | ADC_CR2_EXTSEL_1));   // ...TIM2's trigger output

	rxaRunning = true;
	RXA_TIMER->CR1 = TIM_CR1_CEN;

	return true;
}

void rxAudioAdcStop(void)
{
	if (!rxaRunning)
	{
		return;
	}

	rxaRunning = false;

	RXA_TIMER->CR1 = 0U;
	RXA_ADC->CR2 = 0U; // powered down, as it was before the start
	rxaStreamOff();
	HAL_NVIC_DisableIRQ(RXA_STREAM_IRQ);
	rxaCallback = NULL;
}

bool rxAudioAdcIsRunning(void)
{
	return rxaRunning;
}

bool rxAudioAdcHasFault(void)
{
	return (rxaRunning && (rxaFault || ((RXA_ADC->SR & ADC_SR_OVR) != 0U)));
}

// Half way round the buffer, and at its end. The half just completed is handed
// on while the DMA fills the other.
void DMA2_Stream3_IRQHandler(void)
{
	uint32_t flags = (DMA2->LISR & RXA_DMA_FLAGS);
	rxAudioAdcCallback_t callback = rxaCallback;

	DMA2->LIFCR = flags;

	if ((flags & (DMA_LISR_TEIF3 | DMA_LISR_DMEIF3)) != 0U)
	{
		rxaFault = true;
	}

	if (rxaRunning && (callback != NULL))
	{
		if ((flags & DMA_LISR_HTIF3) != 0U)
		{
			callback(rxaBuffer[0], RX_AUDIO_ADC_BLOCK);
		}
		if ((flags & DMA_LISR_TCIF3) != 0U)
		{
			callback(rxaBuffer[1], RX_AUDIO_ADC_BLOCK);
		}
	}
}
