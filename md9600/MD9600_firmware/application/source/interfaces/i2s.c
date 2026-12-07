/*
 * Copyright (C) 2019      Kai Ludwig, DG4KLU
 * Copyright (C) 2019-2024 Roger Clark, VK3KYY / G4KYF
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
#include "main.h"
#include "interfaces/i2s.h"

volatile bool g_TX_SAI_in_use = false;
volatile bool isSending = false;
volatile bool isReceiving = false;

volatile bool stopOnNextI2SDMAInterrupt = false;

// Optional listener on the receive stream. Set it to have a half-buffer of
// freshly captured samples handed over as soon as the DMA finishes it, without
// disturbing what the sound system does with the same data. Runs in interrupt
// context - keep whatever it points at short.
void (*i2sRxTapCallback)(uint32_t bufNum) = NULL;

uint16_t i2s_Tx_Buffer[NUM_I2S_BUFFERS][2][WAV_BUFFER_SIZE];
uint16_t i2s_Rx_Buffer[NUM_I2S_BUFFERS][2][WAV_BUFFER_SIZE];

static void clearI2SBuffersAndFlags(void)
{
	memset(i2s_Tx_Buffer, 0x00, (NUM_I2S_BUFFERS * 2 * (WAV_BUFFER_SIZE * sizeof(uint16_t))));
	memset(i2s_Rx_Buffer, 0x00, (NUM_I2S_BUFFERS * 2 * (WAV_BUFFER_SIZE * sizeof(uint16_t))));
	stopOnNextI2SDMAInterrupt = false;
	isSending = false;
	isReceiving = false;
	 HAL_I2S_DMAStop(&hi2s3);
	 __HAL_I2SEXT_FLUSH_RX_DR(&hi2s3);
	g_TX_SAI_in_use = false;
	soundInit();
}

void HAL_I2SEx_TxRxHalfCpltCallback(I2S_HandleTypeDef *hi2s)
{
	if (!stopOnNextI2SDMAInterrupt)
	{
		if (isSending)
		{
			g_TX_SAI_in_use = soundRefillData(0);
		}
		else if(isReceiving)
		{
			soundReceiveRefillData(0);
		}

		if (i2sRxTapCallback != NULL)
		{
			i2sRxTapCallback(0);
		}
	}
	else
	{
		clearI2SBuffersAndFlags();
	}
}

void HAL_I2SEx_TxRxCpltCallback(I2S_HandleTypeDef *hi2s)
{
	if (!stopOnNextI2SDMAInterrupt)
	{
		if (isSending)
		{
			g_TX_SAI_in_use = soundRefillData(1);
		}
		else if(isReceiving)
		{
			soundReceiveRefillData(1);
		}

		if (i2sRxTapCallback != NULL)
		{
			i2sRxTapCallback(1);
		}
	}
	else
	{
		clearI2SBuffersAndFlags();
	}
}

// (MD-9600 port) The start waits for the word clock, which the C6000 makes.
// The stock code waited in three loops with no way out, and one of its callers
// is the C6000 task with every interrupt that FreeRTOS manages held off
// (soundTickRXBuffer() in a critical section, HR-C6000.c): a word clock that
// was not moving then froze the whole radio, display and power key included,
// until the power was cut. Each wait now gives up after 2 to 3ms; the word
// clock changes every 62.5us when it runs. The HAL's millisecond counter is
// kept by TIM14 at a priority above FreeRTOS's mask, so it goes on counting in
// a critical section; the count of passes is a second limit, for a caller with
// every interrupt off.
volatile uint32_t i2sStartFailures;

#define I2S_WS_WAIT_MS      3U
#define I2S_WS_WAIT_PASSES  400000U

static bool i2sWaitForWordClock(GPIO_PinState level)
{
	uint32_t start = HAL_GetTick();
	uint32_t passes = 0;

	while (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_15) != level)
	{
		if (((HAL_GetTick() - start) >= I2S_WS_WAIT_MS) || (++passes >= I2S_WS_WAIT_PASSES))
		{
			return false;
		}
	}

	return true;
}

bool I2SStartDMA(uint16_t *txbuff, uint16_t *rxbuff, size_t bufferLen)
{
	// Need to wait for WS line has just toggled from logic low to high
	if ((i2sWaitForWordClock(GPIO_PIN_SET) == false) ||
			(i2sWaitForWordClock(GPIO_PIN_RESET) == false) ||
			(i2sWaitForWordClock(GPIO_PIN_SET) == false))
	{
		i2sStartFailures++;
		return false;
	}
	stopOnNextI2SDMAInterrupt = false;
	HAL_I2SEx_TransmitReceive_DMA(&hi2s3, txbuff, rxbuff, bufferLen);
	return true;
}

void I2SReset(void)
{

}

void I2STerminateTransfers(void)
{
	stopOnNextI2SDMAInterrupt = true;
}

void init_I2S(void)
{

}
