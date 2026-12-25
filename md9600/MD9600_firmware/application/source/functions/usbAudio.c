/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * What the radio is playing, for the PC: the sound of the receiver, or of a
 * DMR call, queued a fiftieth of a second at a time for the USB link to send
 * to the OpenGD77 Companion. The agreement with the PC is written down in the
 * OpenGD77 Companion's docs/development.md, section 4.7.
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
// The radio's speaker is fed by an analogue path on FM and by the C6000's
// converter on DMR; neither is anything the PC could be given. But both
// sounds exist as samples in the processor all the same, 8000 a second:
//
//   FM    the samples the decoders are fed (fmAudioTap.c), while the speaker
//         is on for the receiver: with a tone squelch that is only when the
//         tone is right, as for the speaker.
//   DMR   the samples of a call on their way to the C6000's converter
//         (sound.c). Voice prompts go the same way and are left out.
//
// Both arrive in interrupt context, 160 samples every 20ms. Each sample is
// squeezed into one byte, as a telephone exchange does it (G.711 mu-law: about
// thirteen bits' worth of range, which is more than the twelve the receiver's
// samples have), and the 160 bytes wait here as one frame until the main loop
// has sent them (aprsKiss.c).
//
// Four frames wait at most, 80ms: main RAM is short (dev-instructions 3.3),
// and a main loop that stays away longer than that is saving a setting to
// flash, which no queue this radio can afford would bridge. A frame that
// finds no room is counted and dropped, and the numbers the frames carry
// show the PC the gap.
//
// One writer each: the interrupts fill a slot and then move uaWritten on, the
// main loop moves uaRead on. Both are single bytes, so neither side ever
// reads half of a change, and no interrupt needs holding off. The two
// interrupts that put samples in (the ADC's or the I2S link's on FM, the I2S
// link's on DMR) have the same priority and never run inside one another.
// The first two buffers of a DMR call are put in by the task that starts the
// playing, not by an interrupt (soundFillData() in sound.c): both of its
// callers are inside a critical section there, which holds every interrupt
// of that priority off, so that counts as the same writer.
// ---------------------------------------------------------------------------
#include "functions/usbAudio.h"

#define UA_SLOTS      4U   // a power of two that divides 256: the counters wrap as the slots do
#define UA_SLOT_SIZE  (USB_AUDIO_HEADER_SIZE + USB_AUDIO_FRAME_SAMPLES)

// Everything starts at zero, so that none of it adds to the image (dev-instructions 3.3).
static volatile uint8_t  uaSlot[UA_SLOTS][UA_SLOT_SIZE];
static volatile uint8_t  uaWritten;  // whole frames put in; the interrupt's
static volatile uint8_t  uaRead;     // whole frames taken out; the main loop's
static volatile bool     uaOn;
static volatile uint32_t uaLost;     // frames that found no room

// The interrupt's own
static uint8_t           uaSeq;      // the number the next frame carries
static uint8_t           uaFill;     // samples in the frame being filled
static uint8_t           uaSource;   // where they came from
static bool              uaNoRoom;   // the frame being filled has no slot: it is counted, not kept

// One sample as one byte. The standard's own method: the sign, three bits for
// which of eight ranges the size falls in (each twice as wide as the one
// below), four bits for where in that range, and all of it inverted.
uint8_t usbAudioMuLaw(int32_t s)
{
	uint8_t sign = 0;
	uint32_t range = 7;

	if (s < 0)
	{
		s = -s;
		sign = 0x80;
	}

	if (s > 32635)
	{
		s = 32635;
	}
	s += 132;

	for (int32_t top = 0x4000; (range > 0) && ((s & top) == 0); top >>= 1)
	{
		range--;
	}

	return (uint8_t) ~(sign | (range << 4) | ((uint32_t)(s >> (range + 3)) & 0x0FU));
}

// Before the first sample of a frame, and before the first from a new source:
// is there a slot for it?
static void uaStart(uint8_t source)
{
	uaFill = 0;
	uaSource = source;
	uaNoRoom = ((uint8_t)(uaWritten - uaRead) >= UA_SLOTS);

	if (uaNoRoom == false)
	{
		volatile uint8_t *slot = uaSlot[uaWritten % UA_SLOTS];

		slot[0] = uaSeq;
		slot[1] = source;
	}
}

static void uaStore(int32_t sample)
{
	if (uaNoRoom == false)
	{
		uaSlot[uaWritten % UA_SLOTS][USB_AUDIO_HEADER_SIZE + uaFill] = usbAudioMuLaw(sample);
	}

	if (++uaFill >= USB_AUDIO_FRAME_SAMPLES)
	{
		if (uaNoRoom)
		{
			uaLost++;
		}
		else
		{
			uaWritten++; // the frame is whole: the main loop may have it
		}
		uaSeq++;         // a dropped frame takes its number with it, so that the PC sees the gap
		uaFill = 0;
	}
}

// True when samples from this source are wanted now.
static bool uaTakes(uint8_t source)
{
	if (uaOn == false)
	{
		uaFill = 0; // half a frame from before is not finished later
		return false;
	}

	if ((uaFill != 0) && (source != uaSource))
	{
		uaFill = 0; // nor with samples from somewhere else
	}

	return true;
}

void usbAudioPutSamples(uint8_t source, const int16_t *samples, int count)
{
	if (uaTakes(source) == false)
	{
		return;
	}

	for (int i = 0; i < count; i++)
	{
		if (uaFill == 0)
		{
			uaStart(source);
		}
		uaStore(samples[i]);
	}
}

void usbAudioPutBytes(uint8_t source, const volatile uint8_t *bytes, int count)
{
	if (uaTakes(source) == false)
	{
		return;
	}

	for (int i = 0; i < count; i++)
	{
		if (uaFill == 0)
		{
			uaStart(source);
		}
		uaStore((int16_t)(uint16_t)(bytes[2 * i] | ((uint16_t) bytes[(2 * i) + 1] << 8)));
	}
}

void usbAudioSetOn(bool on)
{
	if (on == uaOn)
	{
		return;
	}

	uaOn = false;
	uaRead = uaWritten; // nothing from before a change is worth sending
	uaOn = on;
}

bool usbAudioIsOn(void)
{
	return uaOn;
}

void usbAudioFlush(void)
{
	uaRead = uaWritten;
}

int usbAudioPeek(uint8_t *out)
{
	const volatile uint8_t *slot = uaSlot[uaRead % UA_SLOTS];

	if (uaRead == uaWritten)
	{
		return 0;
	}

	for (unsigned int i = 0; i < UA_SLOT_SIZE; i++)
	{
		out[i] = slot[i];
	}
	return (int) UA_SLOT_SIZE;
}

void usbAudioTaken(void)
{
	if (uaRead != uaWritten)
	{
		uaRead++;
	}
}

uint32_t usbAudioGetLost(void)
{
	return uaLost;
}
