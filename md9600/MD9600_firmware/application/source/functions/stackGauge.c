/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * How much of each stack has never been used since switch-on, for the
 * diagnostics page (Logs > APRS Log, hold Ent).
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
// Three stacks, and how deep each has been:
//
//   i  The gap between the variables (end) and the top of main RAM (_estack).
//      main() runs on it before the tasks start; then FreeRTOS gives it to the
//      interrupts, the audio decoders among them. It is filled with a mark at
//      start-up, and the mark still there, counted from the bottom, is what
//      no interrupt has reached. The C library's heap would grow up into it
//      from the same end (Core/Src/sysmem.c); nothing here allocates.
//   m  The main loop's task, defaultTask (Core/Src/main.c): every screen, the
//      USB link.
//   c  The DMR chip's task (HR-C6000.c).
//
// m and c are FreeRTOS's own reading (uxTaskGetStackHighWaterMark()); their
// stacks come out of FreeRTOS's heap, not out of the gap. The beep task is
// stock and small, and left out.
// ---------------------------------------------------------------------------

#include <stdio.h>
#include "main.h"
#include "cmsis_os.h"
#include "FreeRTOS.h"
#include "task.h"
#include "functions/stackGauge.h"
#include "interfaces/wdog.h"
#include "hardware/HR-C6000.h"

#define STACK_GAUGE_MARK   0xC5A5C5A5U
#define STACK_GAUGE_MARGIN 64U // left untouched under the stack in use while filling

extern uint32_t end;     // the linker script
extern uint32_t _estack;
extern osThreadId_t defaultTaskHandle;

static uint32_t *stackGaugeBottom(void)
{
	return (uint32_t *) ((((uint32_t) &end) + 3U) & ~3U);
}

void stackGaugeFill(void)
{
	uint32_t *p = stackGaugeBottom();
	uint32_t *top = (uint32_t *) ((__get_MSP() - STACK_GAUGE_MARGIN) & ~3U);

	while (p < top)
	{
		*p++ = STACK_GAUGE_MARK;
	}
}

static int stackGaugeTask(TaskHandle_t task)
{
	return ((task != NULL) ? (int) (uxTaskGetStackHighWaterMark(task) * sizeof(StackType_t)) : 0);
}

void stackGaugeLine(char *text, int size)
{
	const uint32_t *p = stackGaugeBottom();
	const uint32_t *top = (const uint32_t *) &_estack;
	int i;
	int m = stackGaugeTask((TaskHandle_t) defaultTaskHandle);
	int c = stackGaugeTask(hrc6000Task.Handle);

	while ((p < top) && (*p == STACK_GAUGE_MARK))
	{
		p++;
	}
	i = (int) ((p - stackGaugeBottom()) * sizeof(uint32_t));

	snprintf(text, (size_t) size, "Stk i%d m%d c%d", ((i > 9999) ? 9999 : i), ((m > 9999) ? 9999 : m), ((c > 9999) ? 9999 : c));
}
