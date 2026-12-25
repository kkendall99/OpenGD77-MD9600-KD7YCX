/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * DTMF and Morse decoded, waiting for the OpenGD77 Companion: heardCodes.h.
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

#include "functions/heardCodes.h"
#include "functions/ticks.h"
#include "user_interface/uiGlobals.h"
#include <string.h>

// CCM RAM: only the processor reaches it, and main RAM is short. Neither is
// read where it was not written first.
__attribute__((section(".ccmbuffers"))) static heardCode_t hcRing[HEARD_CODES_KEPT];
__attribute__((section(".ccmbuffers"))) static heardCode_t hcOpen[HEARD_CODE_KINDS]; // being taken down

static bool    hcIsOpen[HEARD_CODE_KINDS];
static uint8_t hcFirst;  // the oldest waiting
static uint8_t hcCount;

void heardCodesHearing(heardCodeKind_t kind)
{
	heardCode_t *code = &hcOpen[kind];
	bool rx;
	bool tx;
	int dBm;
	int milliwatts;

	kissRadioMeter(&rx, &tx, &dBm, &milliwatts);

	if (hcIsOpen[kind] == false)
	{
		int zone;
		int channel;

		kissRadioWhere(&zone, &channel, code->name);
		code->startedAt = ticksGetMillis();
		code->rxFreq = ((currentChannelData != NULL) ? currentChannelData->rxFreq : 0U);
		code->zone = (int16_t) zone;
		code->channel = (int16_t) channel;
		code->kind = (uint8_t) kind;
		code->dBm = (int16_t) dBm;
		hcIsOpen[kind] = true;
	}
	else if (dBm > code->dBm)
	{
		code->dBm = (int16_t) dBm;
	}
}

void heardCodesKeep(heardCodeKind_t kind, const char *text)
{
	heardCode_t *code = &hcOpen[kind];
	size_t len;

	if (hcIsOpen[kind] == false)
	{
		heardCodesHearing(kind);
	}
	hcIsOpen[kind] = false;

	strncpy(code->text, text, (HEARD_CODES_TEXT_SIZE - 1));
	code->text[HEARD_CODES_TEXT_SIZE - 1] = 0;
	len = strlen(code->text);
	while ((len > 0) && (code->text[len - 1] == ' ')) // the Morse decoder ends with the word space that followed
	{
		code->text[--len] = 0;
	}
	if (len == 0)
	{
		return;
	}

	if (hcCount >= HEARD_CODES_KEPT)
	{
		heardCodesTaken(); // the oldest gives way
	}
	hcRing[(hcFirst + hcCount) % HEARD_CODES_KEPT] = *code;
	hcCount++;
}

void heardCodesDrop(heardCodeKind_t kind)
{
	hcIsOpen[kind] = false;
}

uint32_t heardCodesFrequency(heardCodeKind_t kind)
{
	return (hcIsOpen[kind] ? hcOpen[kind].rxFreq : ((currentChannelData != NULL) ? currentChannelData->rxFreq : 0U));
}

const heardCode_t *heardCodesPeek(void)
{
	return ((hcCount > 0) ? &hcRing[hcFirst] : NULL);
}

void heardCodesTaken(void)
{
	if (hcCount > 0)
	{
		hcFirst = (uint8_t) ((hcFirst + 1U) % HEARD_CODES_KEPT);
		hcCount--;
	}
}
