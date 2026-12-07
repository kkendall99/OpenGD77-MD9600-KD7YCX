/*
 * Copyright (C) 2019 Kai Ludwig, DG4KLU
 *           (C) 2020-2024 Roger Clark, VK3KYY / G4KYF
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

#include "dmr_codec/codec.h"
#include "functions/voicePrompts.h"
#include <string.h>

__attribute__((aligned(8))) static uint16_t bitbuffer_encode[72]; // (MD-9600 port) aligned for the codec, as its buffers (codec.c)

// (MD-9600 port) The codec is TYT's code at fixed addresses, called with its
// arguments in r0 to r3 and on the stack as below. The stock code put r0 to r2
// in local register variables that the asm statements did not name as
// operands. GCC only keeps such a variable in its register for an asm that
// uses it as an operand; GCC 14, which builds this port, dropped the
// assignments as dead, and the codec was handed whatever the registers last
// held as its output, input and work buffers. Every DMR call crashed the
// radio inside the decoder (HardFault at 0x0808145C, recorded by
// hangRecorder.c, 6 December 2026), and transmitting would have encoded
// garbage. Here the arguments are operands, and everything a call may change
// is declared: r0 to r3, r12, lr, the flags, memory and the FPU registers.
// R4 to R11 are saved around the call as the stock code did.
#define CODEC_CALL_CLOBBERS "r12", "lr", "cc", "memory", \
	"s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "s12", "s13", "s14", "s15", \
	"s16", "s17", "s18", "s19", "s20", "s21", "s22", "s23", "s24", "s25", "s26", "s27", "s28", "s29", "s30", "s31"

// One half of a 20ms block: 80 samples into wave from 49 bits.
static void codecCallDecode(volatile uint8_t *wave, uint16_t *bits, uint32_t half)
{
	register uint32_t a0 asm ("r0") = (uint32_t) wave;
	register uint32_t a1 asm ("r1") = (uint32_t) ambebuffer_decode;
	register uint32_t a2 asm ("r2") = (uint32_t) bits;
	register uint32_t a3 asm ("r3") = half;

	asm volatile (
		"PUSH {R4-R11}\n"
		"SUB SP, SP, #0x10\n"
		"STR R1, [SP, #0x08]\n"
		"STR R3, [SP, #0x04]\n"
		"LDR R1, =0\n"
		"STR R1, [SP, #0x00]\n"
		"LDR R3, =0\n"
		"LDR R1, =80\n"
		"LDR R12, =" QU(AMBE_DECODE) "\n"
		"BLX R12\n"
		"ADD SP, SP, #0x10\n"
		"POP {R4-R11}\n"
		: "+r" (a0), "+r" (a1), "+r" (a2), "+r" (a3)
		:
		: CODEC_CALL_CLOBBERS
	);
}

// One half of a 20ms block: 80 samples from wave into bits.
static void codecCallEncode(uint16_t *bits, volatile uint8_t *wave, uint32_t half, uint32_t mode)
{
	register uint32_t a0 asm ("r0") = (uint32_t) bits;
	register uint32_t a1 asm ("r1") = (uint32_t) ambebuffer_encode;
	register uint32_t a2 asm ("r2") = (uint32_t) wave;
	register uint32_t a3 asm ("r3") = half;

	asm volatile (
		"PUSH {R4-R11}\n"
		"SUB SP, SP, #0x14\n"
		"STR R1, [SP, #0x0C]\n"
		"LDR R1, =0x00002000\n"
		"STR R1, [SP, #0x08]\n"
		"STR R3, [SP, #0x04]\n"
		"STR %[mode], [SP, #0x00]\n"
		"LDR R3, =80\n"
		"LDR R1, =0\n"
		"LDR R12, =" QU(AMBE_ENCODE) "\n"
		"BLX R12\n"
		"ADD SP, SP, #0x14\n"
		"POP {R4-R11}\n"
		: "+r" (a0), "+r" (a1), "+r" (a2), "+r" (a3)
		: [mode] "r" (mode)
		: CODEC_CALL_CLOBBERS
	);
}

// The error correction bits of an encoded frame, in place.
static void codecCallEncodeEcc(uint16_t *bits)
{
	register uint32_t a0 asm ("r0") = (uint32_t) bits;
	register uint32_t a1 asm ("r1") = (uint32_t) ambebuffer_encode_ecc;
	register uint32_t a2 asm ("r2") = 0;
	register uint32_t a3 asm ("r3") = 0;

	asm volatile (
		"PUSH {R4-R11}\n"
		"SUB SP, SP, #0x14\n"
		"MOV R3, R1\n"
		"LDR R2, =0\n"
		"MOV R1, R0\n"
		"LDR R12, =" QU(AMBE_ENCODE_ECC) "\n"
		"BLX R12\n"
		"ADD SP, SP, #0x14\n"
		"POP {R4-R11}\n"
		: "+r" (a0), "+r" (a1), "+r" (a2), "+r" (a3)
		:
		: CODEC_CALL_CLOBBERS
	);
}

void codecDecode(uint8_t *indata_ptr, int numbBlocks)
{
	__attribute__((aligned(8))) uint16_t bitbuffer_decode[49];

	for (int idx = 0; idx < numbBlocks; idx++)
	{
		initFrame(indata_ptr, bitbuffer_decode);
		indata_ptr += 9;

		soundSetupBuffer(); // sets currentWaveBuffer
		codecCallDecode(currentWaveBuffer, bitbuffer_decode, 0);
		soundStoreBuffer();

		soundSetupBuffer();
		codecCallDecode(currentWaveBuffer, bitbuffer_decode, 1);
		soundStoreBuffer();
	}
}

void codecEncodeBlock(uint8_t *outdata_ptr)
{
	memset((uint8_t *)outdata_ptr, 0, 9);// fills with zeros
	memset(bitbuffer_encode, 0, sizeof(bitbuffer_encode));// faster to call memset as it will be compiled as optimised code

	soundRetrieveBuffer(); // sets currentWaveBuffer, the encoder's input
	codecCallEncode(bitbuffer_encode, currentWaveBuffer, 0, 0x00001840);

	soundRetrieveBuffer();
	codecCallEncode(bitbuffer_encode, currentWaveBuffer, 1, 0x00000800);

	codecCallEncodeEcc(bitbuffer_encode);

	for (int i = 0; i < 72; i++)
	{
		if (bitbuffer_encode[i] & 1)
		{
			outdata_ptr[i >> 3] |= 128 >> (i & 7);
		}
	}
}
