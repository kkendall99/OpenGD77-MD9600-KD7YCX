/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * What the radio is playing, for the PC: see usbAudio.c.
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

#ifndef _OPENGD77_USB_AUDIO_H_
#define _OPENGD77_USB_AUDIO_H_

#include "main.h"

#define USB_AUDIO_FRAME_SAMPLES  160U // 20ms at 8000 samples a second: what both sources deliver at a time
#define USB_AUDIO_HEADER_SIZE    2U   // a frame's number, then where its samples came from
#define USB_AUDIO_FRAME_SIZE     (USB_AUDIO_HEADER_SIZE + USB_AUDIO_FRAME_SAMPLES)

// Where a frame's samples came from: the second byte of the frame. All of them
// so far are 8000 samples a second, one byte a sample, mu-law. A reader passes
// over a frame whose source it does not know.
#define USB_AUDIO_SOURCE_FM      0x00U // the receiver on FM, as the decoders are fed it
#define USB_AUDIO_SOURCE_DMR     0x01U // a DMR call, as it goes to the speaker

// Main loop. Off: samples are passed over, and what was waiting is dropped.
void usbAudioSetOn(bool on);
bool usbAudioIsOn(void);

// Interrupt context: samples as they are played, signed 16 bits, 8000 a
// second. Does nothing while off. The second form takes them as bytes, low
// byte first, as sound.c keeps a DMR call's.
void usbAudioPutSamples(uint8_t source, const int16_t *samples, int count);

// One sample as a byte, G.711 mu-law: the crossband's sound waits so (pcTx.c).
uint8_t usbAudioMuLaw(int32_t s);
void usbAudioPutBytes(uint8_t source, const volatile uint8_t *bytes, int count);

// Main loop. The oldest whole frame, copied to out (USB_AUDIO_FRAME_SIZE
// bytes: its number, its source, 160 samples); the length, or 0 when none is
// waiting. It stays the oldest until usbAudioTaken().
int usbAudioPeek(uint8_t *out);
void usbAudioTaken(void);

// Main loop: drops what is waiting.
void usbAudioFlush(void);

// Frames dropped because four were already waiting.
uint32_t usbAudioGetLost(void);

#endif // _OPENGD77_USB_AUDIO_H_
