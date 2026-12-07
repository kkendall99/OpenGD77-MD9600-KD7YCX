/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * A freeze or a crash recorded, and the radio restarted: see hangRecorder.c.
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

#ifndef _OPENGD77_HANG_RECORDER_H_
#define _OPENGD77_HANG_RECORDER_H_

#include <stdint.h>
#include <stdbool.h>

// What stopped the radio.
#define HANG_KIND_STALL      1U // the main loop did not come round for HANG_STALL_MS
#define HANG_KIND_HARD       2U // the processor's fault handlers
#define HANG_KIND_MEM        3U
#define HANG_KIND_BUS        4U
#define HANG_KIND_USAGE      5U

#define HANG_STALL_MS        10000U

typedef struct
{
	uint32_t kind;
	uint32_t pc;    // where the processor was: the stalled code, or the instruction that faulted
	uint32_t lr;    // where that code was called from, roughly
	uint32_t cfsr;  // the fault status registers, for a fault
	uint32_t hfsr;
	uint32_t addr;  // the address a bus or memory fault was about, when the processor says
	uint32_t count; // records made since the last clear
} hangRecord_t;

// Main loop, once a pass. The first call arms the stall check.
void hangRecorderMainLoopPass(void);

// The HAL's 1ms timer interrupt (TIM14), with the stack frame of whatever it
// interrupted. Records and restarts the radio when the main loop has stalled.
void hangRecorderTick(const uint32_t *frame);

// The processor's fault handlers. Records and restarts the radio.
void hangRecorderFault(const uint32_t *frame, uint32_t kind) __attribute__((noreturn));

// The last record, kept in the battery-backed RAM across the restart. False
// when there is none.
bool hangRecorderGet(hangRecord_t *record);
void hangRecorderClear(void);

#endif // _OPENGD77_HANG_RECORDER_H_
