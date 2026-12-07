/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The beep pin as the transmitter's sound input: see pcTx.c.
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
// TIM8 channel 3 drives the beep pin (PC8, alternate function 3) with a PWM
// of 64kHz: 72MHz counted to 1125 (pcTx.h has the test page's others). The
// repetition counter makes an update every 8 periods, 8000 a second, and
// each update asks DMA2 stream 1
// (channel 7, TIM8_UP) for the next width, which it copies from a buffer of
// two halves into the compare register, round and round. The timer's preload
// holds each new width until the next update, so a width always lasts its
// whole periods. Each time a half has been copied its interrupt fills
// it again from the PC's sound (pcTxFill()): 64 samples, 8ms to do it in.
//
// The buffer is in main RAM: the DMA cannot reach CCM RAM. Nothing else uses
// TIM8 or this DMA stream; the FM TX Test page's own rows use TIM8 too, never
// at the same time.
// ---------------------------------------------------------------------------
#include "functions/pcTx.h"

#define PW_HALF  64U

static volatile uint16_t pwWidths[2U * PW_HALF];

void pcTxPwmStart(void)
{
	GPIO_InitTypeDef g = { 0 };

	pcTxFill(&pwWidths[0], (int)(2U * PW_HALF)); // both halves, before the first request

	__HAL_RCC_TIM8_CLK_ENABLE();
	__HAL_RCC_DMA2_CLK_ENABLE(); // already on for the GPS's serial port; said for clarity

	TIM8->CR1 = 0;
	TIM8->DIER = 0;
	TIM8->CCER = 0;
	TIM8->PSC = 0;
	TIM8->ARR = (uint32_t)(pcTxPwmTop() - 1U);
	TIM8->RCR = (uint32_t)(pcTxPwmPeriods() - 1U);
	TIM8->CCMR2 = (TIM_CCMR2_OC3M_2 | TIM_CCMR2_OC3M_1 | TIM_CCMR2_OC3PE); // PWM mode 1, preloaded
	TIM8->CCR3 = pwWidths[0];
	TIM8->CCER = TIM_CCER_CC3E;
	TIM8->BDTR = TIM_BDTR_MOE; // an advanced timer's outputs stay off without it
	TIM8->EGR = TIM_EGR_UG;    // loads the period, the repetition count and the first width
	TIM8->SR = 0;

	DMA2_Stream1->CR = 0;
	while (DMA2_Stream1->CR & DMA_SxCR_EN)
	{
	}
	DMA2->LIFCR = (DMA_LIFCR_CTCIF1 | DMA_LIFCR_CHTIF1 | DMA_LIFCR_CTEIF1 | DMA_LIFCR_CDMEIF1 | DMA_LIFCR_CFEIF1);
	DMA2_Stream1->PAR = (uint32_t) &TIM8->CCR3;
	DMA2_Stream1->M0AR = (uint32_t) pwWidths;
	DMA2_Stream1->NDTR = (2U * PW_HALF);
	DMA2_Stream1->FCR = 0; // direct: a request, a half-word
	DMA2_Stream1->CR = (DMA_SxCR_CHSEL |                    // channel 7: TIM8_UP
			DMA_SxCR_PL_1 |                                  // high priority
			DMA_SxCR_MSIZE_0 | DMA_SxCR_PSIZE_0 |            // half-words both sides
			DMA_SxCR_MINC | DMA_SxCR_CIRC | DMA_SxCR_DIR_0 | // memory to the timer, round and round
			DMA_SxCR_HTIE | DMA_SxCR_TCIE);
	HAL_NVIC_SetPriority(DMA2_Stream1_IRQn, 5, 0);
	HAL_NVIC_EnableIRQ(DMA2_Stream1_IRQn);
	DMA2_Stream1->CR |= DMA_SxCR_EN;

	g.Pin = BEEP_PWM_Pin;
	g.Mode = GPIO_MODE_AF_PP; // push-pull, as main.c drives this pin
	g.Pull = GPIO_NOPULL;
	g.Speed = GPIO_SPEED_FREQ_HIGH;
	g.Alternate = GPIO_AF3_TIM8;
	HAL_GPIO_Init(BEEP_PWM_GPIO_Port, &g);

	TIM8->DIER = TIM_DIER_UDE;
	TIM8->CR1 = (TIM_CR1_ARPE | TIM_CR1_CEN);
}

void pcTxPwmStop(void)
{
	GPIO_InitTypeDef g = { 0 };

	TIM8->DIER = 0;
	TIM8->CR1 = 0;

	HAL_NVIC_DisableIRQ(DMA2_Stream1_IRQn);
	DMA2_Stream1->CR &= ~DMA_SxCR_EN;
	while (DMA2_Stream1->CR & DMA_SxCR_EN)
	{
	}
	DMA2->LIFCR = (DMA_LIFCR_CTCIF1 | DMA_LIFCR_CHTIF1 | DMA_LIFCR_CTEIF1 | DMA_LIFCR_CDMEIF1 | DMA_LIFCR_CFEIF1);

	TIM8->CCER = 0;
	TIM8->BDTR = 0;
	__HAL_RCC_TIM8_CLK_DISABLE();

	// Back as main.c left it: an output held low.
	HAL_GPIO_WritePin(BEEP_PWM_GPIO_Port, BEEP_PWM_Pin, GPIO_PIN_RESET);
	g.Pin = BEEP_PWM_Pin;
	g.Mode = GPIO_MODE_OUTPUT_PP;
	g.Pull = GPIO_NOPULL;
	g.Speed = GPIO_SPEED_FREQ_LOW;
	HAL_GPIO_Init(BEEP_PWM_GPIO_Port, &g);
}

void DMA2_Stream1_IRQHandler(void)
{
	uint32_t flags = DMA2->LISR;

	DMA2->LIFCR = (flags & (DMA_LISR_TCIF1 | DMA_LISR_HTIF1 | DMA_LISR_TEIF1 | DMA_LISR_DMEIF1 | DMA_LISR_FEIF1));

	if (flags & DMA_LISR_HTIF1)
	{
		pcTxFill(&pwWidths[0], (int) PW_HALF); // the first half has gone: the second is being copied
	}

	if (flags & DMA_LISR_TCIF1)
	{
		pcTxFill(&pwWidths[PW_HALF], (int) PW_HALF);
	}
}
