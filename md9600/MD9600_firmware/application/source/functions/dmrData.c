/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * DMR data bursts for the OpenGD77 Companion (link version 15). The plan is
 * docs/DMR-SMS.md; this is its design, in short:
 *
 * The radio passes bursts; the PC does everything that makes them a text. A
 * text message on DMR is a short transmission on one time slot, of bursts 60ms
 * apart as voice is: control blocks that say data is coming (the lead-in), a
 * data header, the blocks that hold the message. Which of the forms in use a
 * text is in, receipts, tries, all of it is the PC's, so that what has to
 * change after a test on the air is changed in the Companion without a flash.
 *
 * Heard: HR-C6000.c hands every data burst the chip decodes on the radio's
 * colour code (its kind, its time slot, its bytes) to dmrDataHeard(), while a
 * Companion's session is on. They wait in a ring of 32 in CCM RAM and go to the
 * PC as command 0A, several to a frame, each with a number one more than the
 * last (a step in the numbers is a burst the PC did not get) and the radio's
 * count of time slots (a gap there is a burst not heard). A header, control
 * block or terminator the chip's checksum says is wrong is counted and not
 * handed over; a block goes whatever its flag says: what that flag means for a
 * block is one of the things a test on the air is to show.
 *
 * Sent: the PC hands over a transmission as command 0B, in up to six parts:
 * its number, the part, flags, then each burst's value for register 0x50, its
 * length and its bytes, up to 1,536 bytes in all. The radio checks the lengths
 * and that every header, control block and terminator carries its own DMR ID
 * as sender, and nothing else in the bytes. Then it waits for the channel: not
 * on FM, not scanning, not RX only, not out of band (refused at once, as for a
 * packet); not while it transmits or a station talks on the slot or other data
 * was heard in the last 100ms (waited out, up to 30 seconds). It keys as an
 * APRS packet does, without the transmit screen; the time slot state machine
 * (HR-C6000.c) wakes the repeater and finds the slot as for voice, then sends
 * the bursts in place of a voice call, one every other slot, and goes back to
 * receive without a voice terminator. DMRTX tells the PC what became of it.
 *
 * A write to the chip from the time slot interrupt fails when the main program
 * is using the chip's link at that moment (a trap the forks ran into): each is
 * counted (spi= in DMRTX ok) so that the PC can send again, and a burst whose
 * first write failed goes in the slot after next.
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

#include <stdio.h>
#include <string.h>
#include "main.h"
#include "functions/dmrData.h"
#include "functions/aprs.h"
#include "functions/aprsKissRadio.h"
#include "functions/bandScan.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "hardware/HR-C6000.h"
#include "user_interface/menuSystem.h"

#define DD_RING             32U    // bursts heard waiting for the PC; a power of two
#define DD_RING_MASK        (DD_RING - 1U)
#define DD_JOB_SIZE         1536   // the bursts of one transmission: twice the longest text
#define DD_PARTS_MAX        6
#define DD_PART_STALE_MS    2000U  // a transmission whose next part has not come by then is dropped
#define DD_WAIT_MS          30000U // how long a transmission waits for the channel
#define DD_QUIET_MS         100U   // data heard this lately: somebody else's still going (bursts come every 60ms)
#define DD_KEYED_MAX_MS     15000U // keyed this long and not done (the repeater's wake-up and the slot included): given up
#define DD_ENDING_MAX_MS    3000U  // given up, and the DMR code not back on receive by then: let go regardless
#define DD_FIRST_TRIES      4      // a burst the chip would not take goes again this many times at most

typedef enum
{
	DD_NONE = 0,
	DD_RECEIVING, // parts coming from the PC
	DD_READY,     // all come, not looked at yet
	DD_WAITING,   // for the channel
	DD_KEYED,     // the radio keyed for it; the time slot interrupt sends the bursts
	DD_ENDING     // given up, the DMR code going back to receive
} ddJob_t;

typedef struct
{
	uint8_t number;
	uint8_t kindFlags; // the kind in the high half, DMR_DATA_HEARD_ flags in the low
	uint8_t count;
	uint8_t len;
	uint8_t bytes[DMR_DATA_BURST_MAX];
} ddHeard_t;

// CCM RAM: only the processor reaches it, and main RAM is short. Neither is
// read where it was not written first.
__attribute__((section(".ccmbuffers"))) static ddHeard_t ddRing[DD_RING];
__attribute__((section(".ccmbuffers"))) static uint8_t ddBuf[DD_JOB_SIZE];

// Everything else starts at zero, so that none of it adds to the image (dev-instructions 3.3).

// Heard: the interrupt writes the head and the number, the main loop the tail.
static volatile uint8_t  ddHead;
static volatile uint8_t  ddTail;
static uint8_t           ddPeekEnd;
static volatile uint8_t  ddNumber;
static volatile bool     ddListening;
static volatile uint32_t ddHeardAt;
static volatile bool     ddHeardAny;
static volatile uint32_t ddDropped;
static volatile uint32_t ddBad;
static uint32_t          ddToPc;

// The transmission. The USB interrupt fills it while DD_RECEIVING; the time
// slot interrupt reads it while DD_KEYED.
static volatile uint8_t  ddJob;
static volatile uint8_t  ddJobId;
static volatile uint8_t  ddJobFlags;
static volatile uint8_t  ddJobParts;     // parts taken so far
static volatile uint16_t ddJobLen;
static volatile bool     ddJobTooLong;
static volatile uint32_t ddJobPartAt;
static uint32_t          ddSince;        // waiting for the channel since; keyed since; ending since

// The frame now arriving (USB interrupt).
static uint8_t           ddRxId;
static bool              ddRxTake;      // its bytes go into the transmission
static bool              ddRxLast;
static const char       *ddRxWhy;       // refused, and why
static volatile uint8_t  ddRefuseId;    // a refusal the interrupt made, for the main loop to tell
static const char * volatile ddRefuseWhy;

// Going out (time slot interrupt).
static volatile uint16_t ddTxPos;
static volatile uint16_t ddTxSent;
static volatile uint16_t ddTxSpi;
static volatile uint8_t  ddTxTries;
static volatile bool     ddTxDone;
static volatile bool     ddTxGiveUp;

// The answer waiting for the PC: kept as its parts, written out when sent.
static bool              ddAnswerWaiting;
static uint8_t           ddAnswerId;
static const char       *ddAnswerWhy;   // NULL: ok
static uint16_t          ddAnswerSent;
static uint16_t          ddAnswerSpi;

// ---------------------------------------------------------------------------
// Heard
// ---------------------------------------------------------------------------

uint8_t dmrDataBurstLength(int kind)
{
	switch (kind)
	{
		case 2:  // a terminator
		case 3:  // a control block
		case 6:  // a data header
		case 7:  // a half-rate block
			return 12;
		case 8:  // a three-quarter-rate block
			return 18;
		case 10: // a full-rate block
			return 24;
		default:
			return 0;
	}
}

bool dmrDataKindIsData(int kind)
{
	return ((kind != 2) && (dmrDataBurstLength(kind) != 0));
}

bool dmrDataIsListening(void)
{
	return ddListening;
}

void dmrDataHeard(uint8_t kind, uint8_t flags, uint8_t count, const uint8_t *bytes)
{
	uint8_t len = dmrDataBurstLength(kind);
	uint8_t head = ddHead;
	ddHeard_t *e;

	if ((ddListening == false) || (len == 0))
	{
		return;
	}

	ddHeardAt = ticksGetMillis();
	ddHeardAny = true;

	// A header, a control block or a terminator has a checksum of its own: one
	// that is wrong is somebody's burst garbled, not worth the PC's time.
	if (((kind == 2) || (kind == 3) || (kind == 6)) && (flags & DMR_DATA_HEARD_CRC_BAD))
	{
		ddBad++;
		return;
	}

	e = &ddRing[head];
	e->number = ddNumber++; // a burst with no room goes, and its number with it
	if (((head + 1U) & DD_RING_MASK) == ddTail)
	{
		ddDropped++;
		return;
	}

	e->kindFlags = (uint8_t)((kind << 4) | (flags & 0x0F));
	e->count = count;
	e->len = len;
	memcpy(e->bytes, bytes, len);
	__asm volatile ("" ::: "memory"); // the burst whole before the main loop can see it
	ddHead = (uint8_t)((head + 1U) & DD_RING_MASK);
}

int dmrDataPeekFrame(uint8_t *out, int size)
{
	uint8_t t = ddTail;
	uint8_t head = ddHead;
	int n = 0;

	__asm volatile ("" ::: "memory");
	while (t != head)
	{
		const ddHeard_t *e = &ddRing[t];

		if ((n + 3 + e->len) > size)
		{
			break;
		}
		out[n++] = e->number;
		out[n++] = e->kindFlags;
		out[n++] = e->count;
		memcpy(&out[n], e->bytes, e->len);
		n += e->len;
		t = (uint8_t)((t + 1U) & DD_RING_MASK);
	}
	ddPeekEnd = t;
	return n;
}

void dmrDataFrameTaken(void)
{
	uint8_t t = ddTail;

	while (t != ddPeekEnd)
	{
		ddToPc++;
		t = (uint8_t)((t + 1U) & DD_RING_MASK);
	}
	ddTail = ddPeekEnd;
}

void dmrDataGetCounts(uint32_t *heard, uint32_t *dropped, uint32_t *bad)
{
	*heard = ddToPc;
	*dropped = ddDropped;
	*bad = ddBad;
}

// ---------------------------------------------------------------------------
// From the PC: command 0B, in the USB interrupt
// ---------------------------------------------------------------------------

void dmrDataRxBegin(void)
{
	ddRxId = 0;
	ddRxTake = false;
	ddRxLast = false;
	ddRxWhy = NULL;
}

void dmrDataRxByte(uint16_t index, uint8_t b)
{
	if (index == 0)
	{
		ddRxId = b;
		return;
	}

	if (index == 1)
	{
		uint8_t part = (b & 0x7F);

		ddRxLast = ((b & 0x80) != 0);
		if (part == 0)
		{
			if ((ddJob != DD_NONE) && (ddJob != DD_RECEIVING))
			{
				ddRxWhy = "sending"; // one transmission at a time
				return;
			}
			// A new transmission; one left half sent by the PC is dropped.
			ddJob = DD_RECEIVING;
			ddJobId = ddRxId;
			ddJobFlags = 0;
			ddJobParts = 0;
			ddJobLen = 0;
			ddJobTooLong = false;
			ddRxTake = true;
		}
		else if ((ddJob == DD_RECEIVING) && (ddRxId == ddJobId) && (part == ddJobParts) && (part < DD_PARTS_MAX))
		{
			ddRxTake = true;
		}
		else
		{
			ddRxWhy = (((ddJob == DD_NONE) || (ddJob == DD_RECEIVING)) ? "bad frame" : "sending");
			if ((ddJob == DD_RECEIVING) && (ddRxId == ddJobId))
			{
				ddJob = DD_NONE; // a part missing: the whole of it is no use
			}
		}
		return;
	}

	if (ddRxTake == false)
	{
		return;
	}

	if ((index == 2) && (ddJobParts == 0))
	{
		ddJobFlags = b;
		return;
	}

	if (ddJobLen < DD_JOB_SIZE)
	{
		ddBuf[ddJobLen] = b;
		ddJobLen++;
	}
	else
	{
		ddJobTooLong = true;
	}
}

void dmrDataRxEnd(uint16_t count)
{
	if (count < 2)
	{
		if (count == 1)
		{
			ddRxWhy = "bad frame";
		}
	}
	else if (ddRxTake)
	{
		ddJobParts++;
		ddJobPartAt = ticksGetMillis();
		if (ddRxLast)
		{
			ddJob = DD_READY;
		}
		else if (ddJobParts >= DD_PARTS_MAX)
		{
			ddJob = DD_NONE;
			ddRxWhy = "bad frame";
		}
	}

	if ((ddRxWhy != NULL) && (ddRxId != 0))
	{
		ddRefuseId = ddRxId;
		ddRefuseWhy = ddRxWhy;
	}
}

// ---------------------------------------------------------------------------
// The transmission, in the main loop
// ---------------------------------------------------------------------------

static uint32_t ddIdAt(const volatile uint8_t *b)
{
	return (((uint32_t) b[0] << 16) | ((uint32_t) b[1] << 8) | (uint32_t) b[2]);
}

// The bursts add up, are of kinds that are data, and every one that names a
// sender names this radio. NULL when all is well.
static const char *ddCheck(void)
{
	uint32_t me = kissRadioOwnDmrId();
	int pos = 0;
	int n = 0;

	if (ddJobTooLong)
	{
		return "too long";
	}

	while (pos < ddJobLen)
	{
		uint8_t reg = ddBuf[pos];
		int len = ((pos + 1) < ddJobLen) ? ddBuf[pos + 1] : 0;
		const volatile uint8_t *b = &ddBuf[pos + 2];
		int from;

		if ((len < 1) || (len > DMR_DATA_BURST_MAX) || ((pos + 2 + len) > ddJobLen))
		{
			return "bad frame";
		}

		switch (reg >> 4)
		{
			case 2:  // a terminator: an LC, the sender in bytes 6 to 8
				from = 6;
				break;
			case 3:  // a control block: bytes 7 to 9
				from = 7;
				break;
			case 6:  // a data header: bytes 5 to 7
				from = 5;
				break;
			case 7:
			case 8:
			case 10: // blocks: no sender of their own
				from = -1;
				break;
			default:
				return "bad frame"; // voice, or nothing the radio knows
		}

		if (from >= 0)
		{
			if (len < (from + 3))
			{
				return "bad frame";
			}
			if ((me == 0) || (ddIdAt(&b[from]) != me))
			{
				return "not my id"; // the radio will not send under another station's ID
			}
		}

		pos += (2 + len);
		n++;
	}

	return ((n > 0) ? NULL : "bad frame");
}

static void ddAnswerFor(uint8_t id, const char *why)
{
	ddAnswerId = id;
	ddAnswerWhy = why;
	ddAnswerSent = ddTxSent;
	ddAnswerSpi = ddTxSpi;
	ddAnswerWaiting = true;
}

static void ddAnswerWith(const char *why)
{
	ddAnswerFor(ddJobId, why);
}

static bool ddChannelBusy(uint32_t now)
{
	return (aprsRadioIsBusy() || (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN) || bandScanJustBack() ||
			HRC6000VoiceIsRecent() || (ddHeardAny && ((now - ddHeardAt) < DD_QUIET_MS)));
}

static void ddKey(uint32_t now)
{
	ddTxPos = 0;
	ddTxSent = 0;
	ddTxSpi = 0;
	ddTxTries = 0;
	ddTxDone = false;
	ddTxGiveUp = false;

	LedWrite(LED_GREEN, 0);
	LedWrite(LED_RED, 1);
	HRC6000ClearIsWakingState();
	ddSince = now;
	ddJob = DD_KEYED; // before keying: the time slot interrupt looks for it at the start
	trxSetTX();       // DMR: trxTransmissionEnabled, which the DMR task starts the transmission from
}

// Back on receive: what the transmit screen does after a DMR over.
static void ddLetGo(void)
{
	trxTransmissionEnabled = false;
	LedWrite(LED_RED, 0);
	HRC6000ClearIsWakingState();
	ddJob = DD_NONE;
}

void dmrDataTick(uint32_t now, bool sessionOn)
{
	ddListening = sessionOn;
	if (sessionOn == false)
	{
		ddTail = ddHead;
		ddAnswerWaiting = false;
		ddRefuseWhy = NULL;
	}

	if ((ddRefuseWhy != NULL) && (ddAnswerWaiting == false))
	{
		ddAnswerFor(ddRefuseId, (const char *) ddRefuseWhy);
		ddRefuseWhy = NULL;
	}

	switch (ddJob)
	{
		case DD_RECEIVING:
			if (sessionOn == false)
			{
				ddJob = DD_NONE;
			}
			else if ((now - ddJobPartAt) >= DD_PART_STALE_MS)
			{
				__disable_irq();
				if (ddJob == DD_RECEIVING)
				{
					ddJob = DD_NONE;
				}
				__enable_irq();
				if ((ddJob == DD_NONE) && (ddAnswerWaiting == false))
				{
					ddAnswerWith("bad frame");
				}
			}
			break;

		case DD_READY:
			if (sessionOn == false)
			{
				ddJob = DD_NONE;
			}
			else if (ddAnswerWaiting == false)
			{
				const char *why = ddCheck();

				if (why != NULL)
				{
					ddAnswerWith(why);
					ddJob = DD_NONE;
				}
				else
				{
					ddSince = now;
					ddJob = DD_WAITING;
				}
			}
			break;

		case DD_WAITING:
			{
				const char *why = NULL;

				if (sessionOn == false)
				{
					ddJob = DD_NONE; // nobody left to tell: not sent
					break;
				}

				if (ddAnswerWaiting)
				{
					break; // the last answer goes first
				}

				// Scanning first: a scanning radio is on FM channels as often as not.
				why = aprsSendCheckChannel(); // scanning, RX only, out of band
				if ((why == NULL) && (trxGetMode() != RADIO_MODE_DIGITAL))
				{
					why = "FM";
				}

				if (why != NULL)
				{
					ddAnswerWith(why);
					ddJob = DD_NONE;
					break;
				}

				// A band scan for the PC ends here, as for a packet: the
				// receiver back on the channel.
				if (bandScanIsRunning())
				{
					bandScanStop("packet");
				}

				if (ddChannelBusy(now))
				{
					if ((now - ddSince) >= DD_WAIT_MS)
					{
						ddAnswerWith("chan. busy");
						ddJob = DD_NONE;
					}
					break;
				}

				ddKey(now);
			}
			break;

		case DD_KEYED:
			if (HRC6000GetIsWakingState() == WAKING_MODE_FAILED)
			{
				ddTxGiveUp = true;
				trxTransmissionEnabled = false;
				ddAnswerWith("no repeater");
				ddSince = now;
				ddJob = DD_ENDING;
			}
			else if (ddTxDone && (trxIsTransmitting == false))
			{
				ddAnswerWith(NULL);
				ddLetGo();
			}
			else if ((now - ddSince) >= DD_KEYED_MAX_MS)
			{
				ddTxGiveUp = true;
				trxTransmissionEnabled = false;
				ddAnswerWith("radio busy");
				ddSince = now;
				ddJob = DD_ENDING;
			}
			break;

		case DD_ENDING:
			if ((trxIsTransmitting == false) || ((now - ddSince) >= DD_ENDING_MAX_MS))
			{
				ddLetGo();
			}
			break;

		default:
			break;
	}
}

bool dmrDataPeekAnswer(char *text, int size)
{
	if (ddAnswerWaiting == false)
	{
		return false;
	}
	if (ddAnswerWhy == NULL)
	{
		snprintf(text, (size_t) size, "DMRTX ok id=%u n=%u spi=%u", (unsigned) ddAnswerId, (unsigned) ddAnswerSent, (unsigned) ddAnswerSpi);
	}
	else
	{
		snprintf(text, (size_t) size, "DMRTX no id=%u %s", (unsigned) ddAnswerId, ddAnswerWhy);
	}
	return true;
}

void dmrDataAnswerTaken(void)
{
	ddAnswerWaiting = false;
}

bool dmrDataJobInHand(void)
{
	return (ddJob != DD_NONE);
}

bool dmrDataIsKeyed(void)
{
	return ((ddJob == DD_KEYED) || (ddJob == DD_ENDING));
}

// ---------------------------------------------------------------------------
// Going out, in the time slot interrupt
// ---------------------------------------------------------------------------

bool dmrDataTxIsOn(void)
{
	return ((ddJob == DD_KEYED) && (ddTxDone == false) && (ddTxGiveUp == false));
}

bool dmrDataTxPcChecksums(void)
{
	return ((ddJobFlags & 0x01) != 0);
}

bool dmrDataTxBurst(uint8_t *reg50, const uint8_t **bytes, uint8_t *len)
{
	uint16_t pos = ddTxPos;

	if ((ddJob != DD_KEYED) || ddTxGiveUp || ((pos + 2U) > ddJobLen))
	{
		ddTxDone = true;
		return false;
	}

	*reg50 = ddBuf[pos];
	*len = ddBuf[pos + 1U];
	*bytes = &ddBuf[pos + 2U];
	return true;
}

void dmrDataTxWritten(bool started, bool whole)
{
	uint16_t pos = ddTxPos;

	if (started == false)
	{
		ddTxSpi++;
		ddTxTries++;
		if (ddTxTries < DD_FIRST_TRIES)
		{
			return; // the same burst in the slot after next
		}
	}
	else
	{
		if (whole == false)
		{
			ddTxSpi++;
		}
		ddTxSent++;
	}

	ddTxTries = 0;
	pos = (uint16_t)(pos + 2U + ddBuf[pos + 1U]);
	ddTxPos = pos;
	if (pos >= ddJobLen)
	{
		ddTxDone = true;
	}
}

void dmrDataTxMissedWrite(void)
{
	ddTxSpi++;
}
