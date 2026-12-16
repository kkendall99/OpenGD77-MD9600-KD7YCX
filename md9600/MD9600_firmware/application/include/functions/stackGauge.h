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

#ifndef _OPENGD77_STACK_GAUGE_H_
#define _OPENGD77_STACK_GAUGE_H_

#include <stdint.h>

// In main(), before the tasks start: fills the main RAM left over between the
// program's variables and the stack main() is on (end to _estack, the "main
// RAM free" of dev-instructions 3.3) with a mark. Once the tasks run, that is
// the stack every interrupt uses.
void stackGaugeFill(void);

// The line for the diagnostics page, 21 characters at the most:
// "Stk i3120 m5210 c2100", bytes never used since switch-on of the interrupts'
// stack (the mark untouched, counted from end), of the main loop's task and
// of the DMR chip's task.
#define STACK_GAUGE_LINE_SIZE 24
void stackGaugeLine(char *text, int size);

#endif // _OPENGD77_STACK_GAUGE_H_
