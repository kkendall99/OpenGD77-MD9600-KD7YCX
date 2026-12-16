/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The radio's own time-out timer.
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

#ifndef _OPENGD77_TX_LIMIT_H_
#define _OPENGD77_TX_LIMIT_H_

// ---------------------------------------------------------------------------
// The longest a transmission may last (KD7YCX, 16 December 2026).
//
// Stock OpenGD77 has a time-out timer for each channel and none for the
// radio: a channel whose timer is off transmits for as long as the PTT is
// down, and its PTT latch refuses to work there for that reason. This is a
// timer of the radio's own, one to five minutes, that cannot be switched off:
// every transmission made with a PTT (the microphone's, latched or held, VOX,
// the OpenGD77 Companion's) ends at it, with the time-out screen and melody.
// A channel's own timer still counts when it is the shorter of the two. With
// it the PTT latch works on every channel.
//
// Kept in two of the settings' option bits, read as one figure: 0 is five
// minutes, which is what a radio that was never told has, and 1 to 3 are
// that many minutes. Set from the Companion's Settings page (TXLIMIT,
// aprsKiss.c). Here as functions in a header so that the PC test runs the
// very same lines.
// ---------------------------------------------------------------------------
#include "functions/settings.h"

#define TX_LIMIT_SHIFT        25U // BIT_TX_LIMIT_LOW
#define TX_LIMIT_MASK         ((uint32_t) BIT_TX_LIMIT_LOW | (uint32_t) BIT_TX_LIMIT_HIGH)
#define TX_LIMIT_LONGEST_SECS 300U

// The radio's own timer, in seconds: 60, 120, 180 or 300.
static inline uint16_t txLimitSeconds(void)
{
	uint32_t kept = ((nonVolatileSettings.bitfieldOptions & TX_LIMIT_MASK) >> TX_LIMIT_SHIFT);

	return (uint16_t) ((kept == 0U) ? TX_LIMIT_LONGEST_SECS : (kept * 60U));
}

// Sets it. False, and nothing changed, for a figure that is not one of the four.
static inline bool txLimitSetSeconds(uint32_t seconds)
{
	uint32_t kept;
	uint32_t options;

	switch (seconds)
	{
		case 60U:
			kept = 1U;
			break;
		case 120U:
			kept = 2U;
			break;
		case 180U:
			kept = 3U;
			break;
		case TX_LIMIT_LONGEST_SECS:
			kept = 0U;
			break;
		default:
			return false;
	}

	options = ((nonVolatileSettings.bitfieldOptions & ~TX_LIMIT_MASK) | (kept << TX_LIMIT_SHIFT));
	if (options != nonVolatileSettings.bitfieldOptions)
	{
		settingsSet(nonVolatileSettings.bitfieldOptions, options);
	}

	return true;
}

// How long a transmission may last on the channel the radio is on, in
// seconds: the channel's own timer when it has one and it is the shorter.
static inline uint16_t txLimitNow(void)
{
	uint16_t limit = txLimitSeconds();
	uint16_t own = (uint16_t) (currentChannelData->tot * 15U);

	return (((own != 0U) && (own < limit)) ? own : limit);
}

#endif
