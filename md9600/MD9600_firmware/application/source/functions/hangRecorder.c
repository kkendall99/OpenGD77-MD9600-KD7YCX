/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * A freeze or a crash recorded, and the radio restarted.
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
// The radio has no watchdog, and its power key is read by the software: when
// the software stops, only cutting the power brings it back, and nothing is
// left to say where it stopped. This puts both right.
//
//   Stall   The main loop says it has come round (hangRecorderMainLoopPass()).
//           The HAL's 1ms timer interrupt, TIM14, counts the milliseconds
//           since. It runs at priority 3, above the mask FreeRTOS uses for its
//           critical sections (5), so it goes on counting when a task is stuck
//           in one with every other interrupt held off. After HANG_STALL_MS
//           it takes the address the processor was at from the stack frame of
//           what it interrupted, records it, and restarts the radio. The
//           longest wait the main loop is known to make is 2 seconds (the
//           beacon's wait for a clear channel, HAL.md section 15).
//
//   Fault   The processor's fault handlers, which looped for ever, record the
//           instruction that faulted and the fault registers, and restart.
//
// The record goes in the last 32 bytes of the battery-backed RAM, which
// survives a restart but not a loss of power. The standby flag (offset 0) and
// the settings (offset 2) are at its other end. The Firmware info screen shows
// the record; Green there clears it.
//
// A stall or fault that happens inside an interrupt of priority 3 or higher,
// or with every interrupt off, still freezes the radio: the timer cannot run.
// ---------------------------------------------------------------------------
#include "main.h"
#include "functions/hangRecorder.h"
#include "functions/settings.h"

#define HANG_BKP_OFFSET  0x0FE0U
#define HANG_MAGIC       0x474E4148U // "HANG"

typedef struct
{
	uint32_t   magic;
	hangRecord_t record;
} hangStore_t;

_Static_assert((HANG_BKP_OFFSET + sizeof(hangStore_t)) <= 0x1000U, "the record must fit the 4KB of battery-backed RAM");
_Static_assert((2U + sizeof(settingsStruct_t)) <= HANG_BKP_OFFSET, "the record must not overlap the settings kept in the battery-backed RAM");

#define HANG_STORE  ((volatile hangStore_t *)(BKPSRAM_BASE + HANG_BKP_OFFSET))

static volatile bool     hrArmed;
static volatile uint32_t hrStallMs;

void hangRecorderMainLoopPass(void)
{
	hrStallMs = 0;
	hrArmed = true;
}

// A stack frame is eight words: r0-r3, r12, lr, pc, xPSR. Only one that lies
// in RAM is read, so that a corrupt stack pointer cannot fault again here.
static bool hrFrameIsReadable(const uint32_t *frame)
{
	uint32_t a = (uint32_t) frame;

	return (((a & 3U) == 0) &&
			(((a >= 0x20000000U) && (a <= (0x20020000U - 32U))) ||
			 ((a >= 0x10000000U) && (a <= (0x10010000U - 32U)))));
}

static void hrRecord(const uint32_t *frame, uint32_t kind, uint32_t cfsr, uint32_t hfsr, uint32_t addr)
{
	volatile hangStore_t *store = HANG_STORE;
	uint32_t count = ((store->magic == HANG_MAGIC) ? store->record.count : 0U);

	store->record.kind = kind;
	store->record.pc = (hrFrameIsReadable(frame) ? frame[6] : 0U);
	store->record.lr = (hrFrameIsReadable(frame) ? frame[5] : 0U);
	store->record.cfsr = cfsr;
	store->record.hfsr = hfsr;
	store->record.addr = addr;
	store->record.count = count + 1U;
	store->magic = HANG_MAGIC;
}

void hangRecorderTick(const uint32_t *frame)
{
	if (hrArmed && (++hrStallMs >= HANG_STALL_MS))
	{
		hrArmed = false;
		hrRecord(frame, HANG_KIND_STALL, 0U, 0U, 0U);
		NVIC_SystemReset();
	}
}

void hangRecorderFault(const uint32_t *frame, uint32_t kind)
{
	uint32_t cfsr = SCB->CFSR;
	uint32_t addr = 0;

	if (cfsr & SCB_CFSR_BFARVALID_Msk)
	{
		addr = SCB->BFAR;
	}
	else if (cfsr & SCB_CFSR_MMARVALID_Msk)
	{
		addr = SCB->MMFAR;
	}

	hrRecord(frame, kind, cfsr, SCB->HFSR, addr);
	NVIC_SystemReset();

	for (;;)
	{
	}
}

bool hangRecorderGet(hangRecord_t *record)
{
	volatile hangStore_t *store = HANG_STORE;

	if (store->magic != HANG_MAGIC)
	{
		return false;
	}

	record->kind = store->record.kind;
	record->pc = store->record.pc;
	record->lr = store->record.lr;
	record->cfsr = store->record.cfsr;
	record->hfsr = store->record.hfsr;
	record->addr = store->record.addr;
	record->count = store->record.count;
	return true;
}

void hangRecorderClear(void)
{
	HANG_STORE->magic = 0;
}
