/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The APRS link over USB: KISS frames on the radio's USB serial port, so that a
 * program on a PC can use the radio as its packet modem. The agreement with the
 * PC is written down in the OpenGD77 Companion's docs/development.md, section 4.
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
//
// How it works
//
//  From the PC. CDC_Receive_FS() hands every USB packet that starts with C0, or
//  continues a frame already started, to aprsKissUsbReceive(), in interrupt
//  context. That unescapes the bytes as they come:
//    - data frames (command 0) go into a queue of whole frames, to be sent on
//      the air one at a time by the main loop;
//    - the companion's own messages (command 6) go into a small buffer of
//      their own, so that a HELLO is never stuck behind a frame that is
//      waiting for the channel;
//    - persistence and slot time (commands 2 and 3) are kept; the other
//      settings of a classic modem are ignored.
//
//  To the PC. The main loop sends one thing per pass: the answer about the
//  last frame put on the air, the answer to SELECT or SCAN, INFO, the last packet
//  decoded, STAT, then the next line of a list of zones or channels. If the PC does
//  not collect what was sent before for 100ms, the item is dropped and
//  counted, never waited for: nobody may be reading the port at all. A list
//  is given up altogether: the companion asks again.
//
//  Zones and channels. The companion asks for the zones (ZONES), the channels
//  of one zone (CHANNELS zone=n) and a change of channel (SELECT zone=n ch=m).
//  What that needs from the rest of the radio is in aprsKissRadio.c.
//
//  The scan. The companion starts and stops the radio's channel scan and moves
//  it on from a channel it has stopped on (SCAN start, stop, nuisance,
//  continue). STAT says whether the radio is scanning, and while it is INFO
//  follows the channel four times a second, and at once when the scan stops
//  on a channel or ends.
//
//  The lights and the meter. During a HELLO session the radio's green and red
//  lights, its signal meter and its power setting are looked at every 25ms and
//  sent as STAT: at once when a light changes, ten times a second while the
//  meter moves, once a second when nothing does. Each ends with the radio's
//  temperature (t=, tenths of a degree Celsius). Never while the CPS is asking
//  for something, and only a change while a packet of the radio's own goes out.
//
//  Who is talking on DMR. During a HELLO session the talker the radio's own
//  screen shows is looked at with the lights, every 25ms, and told as CALL:
//  when they come up, when their ID, talk group, slot or name changes (the
//  name their radio sends comes a second or so in), and CALL end when they
//  stop. It is the newest state, not a queue: what goes when the port is free
//  is who is talking then. After INFO, so that the channel a scan has stopped
//  on is told first, and before packets and sound.
//
//  The radio's sound. The companion asks for it (AUDIO on) and is sent what
//  the radio is playing, FM or DMR, as frames of a command of their own (7): a
//  number that goes up by one a frame, where the samples came from, and 160
//  samples, 20ms, a byte each. usbAudio.c collects them in interrupt context;
//  here they go out one a pass, after an answer, INFO or a packet and before
//  STAT and the lists, which can wait. Only during a HELLO session, and not
//  while the CPS is asking for something.
//
//  The PC's sound on the air. The companion's PTT key says PTT on and PTT off;
//  in between it sends its sound as frames of a command of their own (8), the
//  same shape as the radio's sound going the other way. They go straight from
//  the USB interrupt to pcTx.c, which keys the radio, plays them on the beep
//  pin and unkeys; a transmission the PC leaves on is ended there too.
//
//  The band scan. The companion asks for a range of frequencies to be read for
//  signal strength, over and over (SWEEP start), for its waterfall. bandScan.c
//  does it; the readings go out here as frames of a command of their own (9),
//  after the radio's sound and before STAT. It ends with SWEEP stop, with the
//  session, and by itself when the radio is wanted for something else, which
//  the companion is told (SWEEP end and why).
//
//  The crossband repeater. XBAND start says two frequencies, one on each band,
//  with their tones, widths and power, and whether the way back is wanted too;
//  crossband.c listens on one and sends what it hears out on the other. STAT
//  says what it is doing (xb=). It ends with XBAND stop, with the session, and
//  by itself when the radio is wanted at its own keys, which the companion is
//  told (XBAND end and why). Meanwhile whatever would move the radio, and the
//  PC's packets, are refused with "crossband".
//
//  Decode Channel. DECODE on, dmr, fm and off (decodeListen.c): the filters
//  open and the receiver taken between FM and DMR while the companion finds out
//  what is being sent. STAT says where it is (dec=). It ends as the crossband
//  does (DECODE end and why).
//
//  The link is on while a program has said HELLO in the last 35 seconds (the
//  companion repeats it every ten), or while the USB KISS setting is on. It is
//  off in hotspot mode, and the setting's link pauses from the CPS's C 0 or
//  C 254 until its C 7, or ten seconds after its last request.

#include <stdlib.h>
#include "functions/aprsKiss.h"
#include "functions/aprsKissRadio.h"
#include "functions/decodeListen.h"
#include "functions/aprs.h"
#include "functions/aprsDecode.h"
#include "functions/bandScan.h"
#include "functions/channelWatch.h"
#include "functions/crossband.h"
#include "functions/dmrData.h"
#include "functions/heardCodes.h"
#include "functions/settings.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "functions/txLimit.h"
#include "functions/usbAudio.h"
#include "functions/pcTx.h"
#include "usb/usb_com.h"

#define KISS_FEND               0xC0
#define KISS_FESC               0xDB
#define KISS_TFEND              0xDC
#define KISS_TFESC              0xDD

#define KISS_CMD_DATA           0x00
#define KISS_CMD_PERSIST        0x02
#define KISS_CMD_SLOT_TIME      0x03
#define KISS_CMD_COMPANION      0x06
#define KISS_CMD_AUDIO          0x07  // to the PC only: what the radio is playing (usbAudio.h)
#define KISS_CMD_PC_SOUND       0x08  // from the PC only: its sound, for the transmitter (pcTx.h)
#define KISS_CMD_SWEEP          0x09  // to the PC only: readings of the band scan (bandScan.h)
#define KISS_CMD_DMR_HEARD      0x0A  // to the PC only: DMR data bursts heard (dmrData.h)
#define KISS_CMD_DMR_SEND       0x0B  // from the PC only: DMR data bursts to send (dmrData.h)
#define KISS_CMD_RETURN         0xFF

#define KISS_QUEUE_SIZE         512U  // frames from the PC waiting to go on the air
#define KISS_FRAME_MAX          254   // the longest frame either way: the decoder's limit without the checksum
#define KISS_TOO_LONG           255   // a queued frame's length when it was longer than that; its bytes are not kept
#define KISS_TRACK_HOLD_MS      15000U // the radio counts as followed (TRACK) this long after the last one: the companion repeats it every 5 seconds
#define KISS_CTL_SIZE           336   // a companion message from the PC: the longest, a TGLISTSET of 32 talk groups of 8 figures and a name of 16, is 328

#define KISS_RX_STALE_MS        1000U  // a frame left unfinished this long is thrown away
#define KISS_HELLO_LIFE_MS      35000U // a HELLO session ends this long after the last HELLO
#define KISS_CPS_QUIET_MS       10000U // the setting's link resumes this long after the CPS's last request
#define KISS_USB_PATIENCE_MS    100U   // how long one item waits for the PC to collect the one before
#define KISS_TX_PATIENCE_MS     30000U // how long a frame from the PC waits for a clear channel
#define KISS_INFO_CHECK_MS      1000U  // how often the channel is compared with what INFO last said
#define KISS_INFO_SCAN_MS       250U   // the same while the radio scans: the PC shows the channels going by
#define KISS_STAT_SAMPLE_MS     25U    // how often the lights and the meter are looked at: as often as the radio reads its meter
#define KISS_STAT_CHANGE_MS     50U    // the soonest one STAT follows another, when a light or the power has changed
#define KISS_STAT_METER_MS      100U   // the same when only the meter has moved
// The meter's readings of the last 3.2 seconds, the strongest of each 50 ms,
// so that a packet decoded can be given the strength it came in at: the
// strongest reading while it was on the air (SIG, before the packet).
#define KISS_METER_SLOT_MS      50U
#define KISS_METER_SLOTS        64U    // longer than the longest frame takes, 1.8 s
#define KISS_METER_NONE         (-128) // a slot with no reading in it
#define KISS_DBM_NONE           (-32768)
#define KISS_STAT_REFRESH_MS    1000U  // and when nothing has: a STAT the PC missed is put right within a second
#define KISS_STAT_CPS_QUIET_MS  1000U  // no STAT this long after a CPS request, so that its answer does not find the port busy
#define KISS_AUDIO_AWAY_MS      200U   // the main loop away this long: the sound that waited is too old to send
#define KISS_CALL_HOLD_MS       200U   // a talker gone this long has stopped: the Last Heard list takes a pass of the main loop to follow a new one

#define KISS_PERSIST_DEFAULT    63     // the KISS defaults: transmit in a free slot with probability 64/256,
#define KISS_SLOT_DEFAULT       10     // slots of 100ms

typedef enum
{
	RX_IDLE = 0, // between frames: a packet that does not start with C0 is not ours
	RX_OPEN,     // after a C0 that opens a frame
	RX_BODY,     // the command byte has come
	RX_ESCAPE,   // after DB
	RX_CLOSED    // a frame has just ended; the rest of this USB packet may start another
} kissRxState_t;

typedef enum
{
	RX_TO_NOWHERE = 0,
	RX_TO_QUEUE,
	RX_TO_CTL,
	RX_TO_PARAM,
	RX_TO_BYE,    // a companion message while the last is unread: only BYE is taken
	RX_TO_SOUND,  // the PC's sound: byte by byte to pcTx.c
	RX_TO_DMR     // DMR data bursts to send: byte by byte to dmrData.c
} kissRxTarget_t;

typedef enum
{
	LIST_NONE = 0,
	LIST_ZONES,
	LIST_CHANNELS,
	LIST_TGLISTS
} kissList_t;

typedef enum
{
	KTX_IDLE = 0,
	KTX_WAIT_CLEAR,
	KTX_SENDING
} kissTxState_t;

// Who is talking on DMR, as CALL tells it.
typedef struct
{
	uint32_t id;    // the caller's DMR ID
	uint32_t to;    // the talk group, or the ID a private call is for
	uint32_t name;  // kissNameHash() of the name the radio gives them
	uint8_t  slot;  // 1 or 2
	bool     pc;    // a private call
	bool     up;    // false: nobody, CALL end
} kissCall_t;

// Everything starts at zero, so that none of it adds to the image (dev-instructions 3.3).

// Written by the interrupt
static volatile uint8_t  kissQueue[KISS_QUEUE_SIZE]; // records of [length][frame], length KISS_TOO_LONG has no frame
static volatile uint16_t kissQueueHead;              // after the last whole record; written by the interrupt only
static volatile uint16_t kissQueueTail;              // the oldest record; written by the main loop only
static volatile uint8_t  kissRxState;
static uint8_t           kissRxTarget;
static uint8_t           kissRxCmd;
static uint16_t          kissRxCount;                // body bytes so far, the command byte not counted
static uint16_t          kissRxWrite;                // where the next byte of a queued frame goes
static bool              kissRxNoRoom;
static uint8_t           kissRxParam;
static volatile uint8_t  kissCtl[KISS_CTL_SIZE];
static volatile uint16_t kissCtlLen;
static volatile bool     kissCtlReady;
static volatile bool     kissByeWaiting;             // a BYE that came while kissCtl was full
static volatile uint32_t kissRxPackets;              // USB packets taken; the main loop watches it move
static volatile uint32_t kissRxDropped;              // frames from the PC with no room for them
static volatile uint8_t  kissPersist;
static volatile uint8_t  kissSlotTime;
static volatile bool     kissPersistSet;
static volatile bool     kissSlotTimeSet;

// Main loop
static uint32_t          kissRxSeen;
static uint32_t          kissRxSeenAt;
static bool              kissHello;
static uint32_t          kissHelloAt;
static bool              kissCpsPaused;
static uint32_t          kissCpsAt;
static uint8_t           kissTxState;
static uint32_t          kissTxSince;
static uint32_t          kissNextSlotAt;
static uint32_t          kissRandom;
static const char       *kissTxAnswer;               // "ok" or a refusal, waiting to go to the companion
static bool              kissInfoPending;
static uint32_t          kissInfoCheckAt;
static uint32_t          kissInfoFreq;
static int               kissInfoMode;
static uint8_t           kissInfoConfig;
static char              kissInfoCall[8];
static uint8_t           kissInfoSsid;
static char              kissInfoPath[24];
static int               kissInfoZone;
static int               kissInfoChannel;
static char              kissInfoName[KISS_RADIO_NAME_SIZE];
static bool              kissInfoWide;               // 25kHz: FM on the radio's screen, not FMN
static uint8_t           kissInfoSquelch;            // 1 to 21 as the radio counts it; 0 on DMR
static uint8_t           kissInfoSlot;               // the DMR time slot, 1 or 2; 0 on FM
static int8_t            kissInfoColour;             // the DMR colour code, 0 to 15; -1 on FM
static int16_t           kissInfoShown;              // the channel's number as the radio's screen gives it; 0 in the VFO
static uint32_t          kissInfoTx;                 // the frequency it transmits on, as rxFreq: a repeater's offset
static uint16_t          kissInfoRxTone;             // its tones, as the codeplug holds them
static uint16_t          kissInfoTxTone;
static bool              kissInfoToneScan;           // the VFO's scan for a tone is running
static uint8_t           kissInfoToneFound;          // the tones its scans have found, counted round (tfound=)
static bool              kissInfoReversed;           // reverse repeater is on: the radio listens where it would transmit
static bool              kissInfoTalkaround;         // talkaround is on: the radio transmits where it listens
static bool              kissInfoLatch;              // the PTT latch is on (it is set in the radio's own Radio options too)
static int16_t           kissInfoWatch;              // Channel Watch's channel, less than 0 when it is off; 0: none
static uint8_t           kissInfoWatchScan;          // and its tone scans wanted
static const char       *kissInfoWatchWhy;           // why the last would not start, NULL: it did
static uint32_t          kissInfoMyId;               // the radio's own DMR ID, on DMR; 0 on FM
static uint32_t          kissInfoTalkGroup;          // what it calls on DMR, as kissRadioTalkGroup() gives it; 0 on FM
static uint8_t           kissScanSeen;               // the scan as the last look for a new INFO found it
static kissCall_t        kissCallTold;               // who the companion was last told is talking
static bool              kissCallPending;            // and it is due a CALL: that has changed
static uint32_t          kissCallUpAt;               // when a talker was last seen
static const char       *kissAnswer;                 // "ok" or a refusal, waiting to go to the companion,
static const char       *kissAnswerTo;               // and the request it answers: SELECT, SCAN, MODE, POWER, SQUELCH, SLOT, TUNE, SKIP, NEWZONE, NEWCH, EDITCH, ZONEADD, ZONEDROP, DELCH, ZONENAME, DELZONE, TGLISTSET, TGNAME, AUDIO or PTT
static bool              kissTracked;                // the radio obeyed a TRACK,
static uint32_t          kissTrackedAt;              // then: it counts as followed for KISS_TRACK_HOLD_MS after
static const char       *kissPttEnded;               // why the radio ended a transmission of the PC's by itself, to be told
static bool               kissPttDonePending;         // kissPttDone is to be told
static const char       *kissSweepEnded;             // why the radio ended a band scan by itself, to be told
static pcTxReport_t       kissPttDone;                // what became of the PC's last transmission
static uint8_t           kissStatDecode;             // DECODE_LISTEN_OFF to _HEARD
static uint8_t           kissStatSentDecode;
static const char       *kissDecodeEnded;            // why the radio ended Decode Channel by itself, to be told
static const char       *kissXbandEnded;             // why the radio ended the crossband by itself, to be told
static uint32_t          kissStatSampleAt;
static bool              kissStatPending;            // the companion is due a STAT
static bool              kissStatRx;                 // the lights and the power as last looked at
static bool              kissStatTx;
static int32_t           kissStatPower;
static uint8_t           kissStatScan;               // KISS_SCAN_OFF, _MOVING or _STOPPED, with KISS_STAT_SCAN_DOWN while the scan goes downwards
#define KISS_STAT_SCAN_DOWN 0x10U
static int16_t           kissStatDbm;                // the strongest reading since the last STAT went
static bool              kissStatDbmHeld;
static int16_t           kissStatDbmNow;             // the last reading
static bool              kissStatSentAny;            // what the last STAT said, and when
static bool              kissStatSentRx;
static bool              kissStatSentTx;
static int32_t           kissStatSentPower;
static uint8_t           kissStatSentScan;
static uint8_t           kissStatXband;              // CROSSBAND_OFF to _TIMED_OUT
static uint8_t           kissStatSentXband;
static int16_t           kissStatSentDbm;
static uint32_t          kissStatSentAt;
static bool              kissStatCpsQuiet;           // the CPS asked for something a moment ago: no STAT
static uint32_t          kissTickAt;                 // when the main loop was last here
static uint8_t           kissListWhat;               // a list being sent, line by line
static int               kissListZone;               // CHANNELS: the zone listed. ZONES: the channel whose zones are listed, 0 for every zone
static int               kissListCursor;
static int               kissListCount;              // lines sent so far
static uint8_t           kissHeld[KISS_FRAME_MAX];   // the last packet decoded, waiting to go to the PC
static uint16_t          kissHeldLen;
static int16_t           kissHeldDbm;                // its strength, KISS_DBM_NONE when not known
static int8_t            kissMeterSlot[KISS_METER_SLOTS]; // see KISS_METER_SLOT_MS
static uint32_t          kissMeterLastSlot;          // the slot the last reading went in (milliseconds / 50)
static bool              kissMeterAny;               // the slots have been cleared and hold readings
static bool              kissUsbWaiting;
static uint32_t          kissUsbWaitingSince;
static uint32_t          kissToPc;
static uint32_t          kissFromPc;
static uint32_t          kissLost;

// ---------------------------------------------------------------------------
// From the PC, in interrupt context
// ---------------------------------------------------------------------------

static uint16_t kissQueueNext(uint16_t i)
{
	return (uint16_t)((i + 1U) % KISS_QUEUE_SIZE);
}

static void kissRxStartBody(uint8_t cmd)
{
	kissRxCmd = cmd;
	kissRxCount = 0;
	kissRxNoRoom = false;
	kissRxState = RX_BODY;

	if (cmd == KISS_CMD_RETURN)
	{
		kissRxTarget = RX_TO_NOWHERE;
		return;
	}

	switch (cmd & 0x0F) // the port number in the high half is ignored: there is one
	{
		case KISS_CMD_DATA:
			kissRxTarget = RX_TO_QUEUE;
			// The record's length byte goes at the head; the frame follows it.
			if (kissQueueNext(kissQueueHead) == kissQueueTail)
			{
				kissRxNoRoom = true;
			}
			kissRxWrite = kissQueueNext(kissQueueHead);
			break;

		case KISS_CMD_COMPANION:
			// One message is kept at a time. While the last is unread another is
			// dropped, all but BYE: a program that is closing does not say it twice.
			kissRxTarget = (kissCtlReady ? RX_TO_BYE : RX_TO_CTL);
			break;

		case KISS_CMD_PERSIST:
		case KISS_CMD_SLOT_TIME:
			kissRxTarget = RX_TO_PARAM;
			break;

		case KISS_CMD_PC_SOUND:
			kissRxTarget = RX_TO_SOUND;
			pcTxFrameBegin();
			break;

		case KISS_CMD_DMR_SEND:
			// Only from the companion, in its session: never from another
			// program on the setting's link.
			if (kissHello)
			{
				kissRxTarget = RX_TO_DMR;
				dmrDataRxBegin();
			}
			else
			{
				kissRxTarget = RX_TO_NOWHERE;
			}
			break;

		default:
			kissRxTarget = RX_TO_NOWHERE;
			break;
	}
}

static void kissRxStore(uint8_t b)
{
	switch (kissRxTarget)
	{
		case RX_TO_QUEUE:
			if ((kissRxCount < KISS_FRAME_MAX) && (kissRxNoRoom == false))
			{
				if (kissQueueNext(kissRxWrite) == kissQueueTail)
				{
					kissRxNoRoom = true;
				}
				else
				{
					kissQueue[kissRxWrite] = b;
					kissRxWrite = kissQueueNext(kissRxWrite);
				}
			}
			break;

		case RX_TO_CTL:
			if (kissRxCount < KISS_CTL_SIZE)
			{
				kissCtl[kissRxCount] = b;
			}
			break;

		case RX_TO_PARAM:
			if (kissRxCount == 0)
			{
				kissRxParam = b;
			}
			break;

		case RX_TO_BYE:
			if ((kissRxCount >= 3) || (b != (uint8_t) "BYE"[kissRxCount]))
			{
				kissRxTarget = RX_TO_NOWHERE; // some other message: dropped
			}
			break;

		case RX_TO_SOUND:
			pcTxFrameByte(kissRxCount, b);
			break;

		case RX_TO_DMR:
			dmrDataRxByte(kissRxCount, b);
			break;

		default:
			break;
	}

	if (kissRxCount < 0xFFFF)
	{
		kissRxCount++;
	}
}

static void kissRxEndFrame(void)
{
	switch (kissRxTarget)
	{
		case RX_TO_QUEUE:
			if (kissRxCount == 0)
			{
				break; // C0 00 C0: nothing to send
			}

			if (kissRxNoRoom)
			{
				kissRxDropped++;
			}
			else if (kissRxCount > KISS_FRAME_MAX)
			{
				// Kept as a record without its bytes, so that the PC is told why
				// nothing was sent.
				kissQueue[kissQueueHead] = KISS_TOO_LONG;
				kissQueueHead = kissQueueNext(kissQueueHead);
			}
			else
			{
				kissQueue[kissQueueHead] = (uint8_t) kissRxCount;
				kissQueueHead = kissRxWrite;
			}
			break;

		case RX_TO_CTL:
			kissCtlLen = (uint16_t)((kissRxCount < KISS_CTL_SIZE) ? kissRxCount : KISS_CTL_SIZE);
			kissCtlReady = true;
			break;

		case RX_TO_BYE:
			if (kissRxCount == 3)
			{
				kissByeWaiting = true;
			}
			break;

		case RX_TO_SOUND:
			pcTxFrameEnd(kissRxCount);
			break;

		case RX_TO_DMR:
			dmrDataRxEnd(kissRxCount);
			break;

		case RX_TO_PARAM:
			if (kissRxCount > 0)
			{
				if ((kissRxCmd & 0x0F) == KISS_CMD_PERSIST)
				{
					kissPersist = kissRxParam;
					kissPersistSet = true;
				}
				else
				{
					kissSlotTime = kissRxParam;
					kissSlotTimeSet = true;
				}
			}
			break;

		default:
			break;
	}

	kissRxState = RX_CLOSED;
}

static void kissRxByte(uint8_t b)
{
	switch (kissRxState)
	{
		case RX_IDLE:
		case RX_CLOSED:
			if (b == KISS_FEND)
			{
				kissRxState = RX_OPEN;
			}
			else if (kissRxState == RX_CLOSED)
			{
				kissRxStartBody(b); // a sender that puts one C0 between frames
			}
			break;

		case RX_OPEN:
			if (b != KISS_FEND) // C0 C0 is an empty frame: still open
			{
				kissRxStartBody(b);
			}
			break;

		case RX_BODY:
			if (b == KISS_FEND)
			{
				kissRxEndFrame();
			}
			else if (b == KISS_FESC)
			{
				kissRxState = RX_ESCAPE;
			}
			else
			{
				kissRxStore(b);
			}
			break;

		case RX_ESCAPE:
			if (b == KISS_FEND) // FESC FEND is not valid; end the frame there all the same
			{
				kissRxEndFrame();
			}
			else
			{
				kissRxState = RX_BODY;
				kissRxStore((b == KISS_TFEND) ? KISS_FEND : ((b == KISS_TFESC) ? KISS_FESC : b));
			}
			break;

		default:
			kissRxState = RX_IDLE;
			break;
	}
}

bool aprsKissUsbReceive(const uint8_t *buf, uint32_t len)
{
	if ((len == 0) || ((kissRxState == RX_IDLE) && (buf[0] != KISS_FEND)))
	{
		return false;
	}

	for (uint32_t i = 0; i < len; i++)
	{
		kissRxByte(buf[i]);
	}

	// A frame that ended with this packet leaves the next packet to be routed
	// by its own first byte: it may be the CPS's. One that is still open (even
	// with only its C0 so far) carries on in the next packet.
	if (kissRxState == RX_CLOSED)
	{
		kissRxState = RX_IDLE;
	}

	kissRxPackets++;
	return true;
}

// ---------------------------------------------------------------------------
// The link
// ---------------------------------------------------------------------------

bool aprsKissLinkIsOn(void)
{
	if (settingsUsbMode == USB_MODE_HOTSPOT)
	{
		return false;
	}

	if (kissHello)
	{
		return true;
	}

	return (settingsIsOptionBitSet(BIT_USB_KISS) && (kissCpsPaused == false));
}

// The radio is being kept on a satellite by the companion (TRACK).
bool aprsKissIsTracked(void)
{
	return (kissHello && kissTracked && ((ticksGetMillis() - kissTrackedAt) < KISS_TRACK_HOLD_MS));
}

bool aprsKissCompanionIsOn(void)
{
	return ((settingsUsbMode != USB_MODE_HOTSPOT) && kissHello);
}

const char *aprsKissStateName(void)
{
	if (settingsUsbMode == USB_MODE_HOTSPOT)
	{
		return "HS";
	}

	if (kissHello)
	{
		return "PC";
	}

	if (kissCpsPaused)
	{
		return "CPS";
	}

	return (settingsIsOptionBitSet(BIT_USB_KISS) ? "on" : "off");
}

void aprsKissGetCounts(uint32_t *toPc, uint32_t *fromPc, uint32_t *lost)
{
	*toPc = kissToPc;
	*fromPc = kissFromPc;
	*lost = kissLost;
}

void aprsKissCpsBegin(void)
{
	kissHello = false; // the CPS has the port now: whoever said HELLO has closed it
	kissCpsPaused = true;
	kissCpsAt = ticksGetMillis();
	kissStatCpsQuiet = true;
	kissInfoPending = false;
	kissStatPending = false;
	kissTxAnswer = NULL;
	kissAnswer = NULL;
	kissPttEnded = NULL;
	kissPttDonePending = false;
	kissListWhat = LIST_NONE;
	kissHeldLen = 0;
}

void aprsKissCpsEnd(void)
{
	kissCpsPaused = false;
}

void aprsKissCpsActivity(void)
{
	kissCpsAt = ticksGetMillis();
	kissStatCpsQuiet = true;
}

// A reading of the meter, kept in the slot of its 50 ms. Slots passed over
// since the last reading are emptied on the way.
static void kissMeterNote(uint32_t now, int dBm)
{
	uint32_t slot = (now / KISS_METER_SLOT_MS);
	int reading = ((dBm < -127) ? -127 : ((dBm > 127) ? 127 : dBm));
	int8_t *at;

	if ((kissMeterAny == false) || ((slot - kissMeterLastSlot) >= KISS_METER_SLOTS))
	{
		memset(kissMeterSlot, KISS_METER_NONE, sizeof(kissMeterSlot));
	}
	else
	{
		while (kissMeterLastSlot != slot)
		{
			kissMeterLastSlot++;
			kissMeterSlot[kissMeterLastSlot % KISS_METER_SLOTS] = KISS_METER_NONE;
		}
	}
	kissMeterAny = true;
	kissMeterLastSlot = slot;
	at = &kissMeterSlot[slot % KISS_METER_SLOTS];
	if ((*at == KISS_METER_NONE) || (reading > *at))
	{
		*at = (int8_t) reading;
	}
}

// The strongest reading from `from` to `to` (milliseconds), KISS_DBM_NONE when
// the meter was not read then (no session: nobody to tell).
static int kissMeterPeak(uint32_t from, uint32_t to)
{
	uint32_t first = (from / KISS_METER_SLOT_MS);
	uint32_t last = (to / KISS_METER_SLOT_MS);
	int best = KISS_DBM_NONE;

	if (kissMeterAny == false)
	{
		return KISS_DBM_NONE;
	}
	if ((last - first) >= KISS_METER_SLOTS)
	{
		first = (last - (KISS_METER_SLOTS - 1U));
	}
	for (uint32_t slot = first; slot != (last + 1U); slot++)
	{
		if ((kissMeterLastSlot - slot) >= KISS_METER_SLOTS)
		{
			continue; // not read yet, or so long ago that the slot holds a later one
		}
		int reading = kissMeterSlot[slot % KISS_METER_SLOTS];
		if ((reading != KISS_METER_NONE) && ((best == KISS_DBM_NONE) || (reading > best)))
		{
			best = reading;
		}
	}
	return best;
}

void aprsKissOfferDecoded(const uint8_t *frame, int len, uint32_t endedAt)
{
	if ((aprsKissLinkIsOn() == false) || (len <= 0) || (len > KISS_FRAME_MAX))
	{
		return;
	}

	if (kissHeldLen > 0)
	{
		kissLost++; // the one before has not gone yet
		return;
	}

	memcpy(kissHeld, frame, (size_t) len);
	kissHeldLen = (uint16_t) len;

	// On the air for its bytes, the checksum and a flag, 8 bits each at 1200
	// baud: 6.7 ms a byte, taken as 7 for bits stuffed in. A little early
	// falls in its own preamble, never in the transmission before it.
	uint32_t onAir = ((uint32_t) (len + 3) * 7U);
	kissHeldDbm = (int16_t) kissMeterPeak((endedAt - onAir), endedAt);
}

// Channel Watch as INFO says it: the channel kept, made negative when the
// watch is off; 0 when no channel is kept.
static int16_t kissWatchNow(void)
{
	int channel = channelWatchChannel();

	return (int16_t) (channelWatchWanted() ? channel : -channel);
}

// The channel and sender as INFO reports them, read when INFO is due.
static void kissInfoSnapshot(void)
{
	aprsGetSender(kissInfoCall, sizeof(kissInfoCall), &kissInfoSsid, kissInfoPath, sizeof(kissInfoPath));
	kissInfoFreq = currentChannelData->rxFreq;
	kissInfoTx = currentChannelData->txFreq;
	kissInfoRxTone = currentChannelData->rxTone;
	kissInfoTxTone = currentChannelData->txTone;
	kissInfoToneScan = kissRadioToneScanning();
	kissInfoToneFound = kissRadioToneScanFound();
	kissInfoReversed = kissRadioReversed();
	kissInfoTalkaround = kissRadioTalkaround();
	kissInfoLatch = settingsIsOptionBitSet(BIT_PTT_LATCH);
	kissInfoMode = trxGetMode();
	kissInfoMyId = ((kissInfoMode != RADIO_MODE_ANALOG) ? kissRadioOwnDmrId() : 0);
	kissInfoTalkGroup = kissRadioTalkGroup();
	kissInfoConfig = currentChannelData->aprsConfigIndex;
	kissInfoWide = kissRadioWide();
	kissInfoSquelch = (uint8_t) kissRadioSquelch();
	kissInfoSlot = (uint8_t) kissRadioSlot();
	kissInfoColour = (int8_t) kissRadioColourCode();
	kissInfoShown = (int16_t) kissRadioChannelShown();
	kissInfoWatch = kissWatchNow();
	kissInfoWatchScan = channelWatchScanWanted();
	kissInfoWatchWhy = channelWatchScanWhy();
	kissRadioWhere(&kissInfoZone, &kissInfoChannel, kissInfoName);
	kissInfoPending = true;
}

// Whether the radio is not where the last INFO said: another channel or
// zone, mode, width, squelch, slot, tones, watch, DMR ID or talk group.
static bool kissInfoChanged(void)
{
	int zone;
	int channel;
	char name[KISS_RADIO_NAME_SIZE];
	int mode = trxGetMode();

	kissRadioWhere(&zone, &channel, name);
	return ((currentChannelData->rxFreq != kissInfoFreq) || (mode != kissInfoMode) || (currentChannelData->aprsConfigIndex != kissInfoConfig) ||
			(currentChannelData->txFreq != kissInfoTx) || (currentChannelData->rxTone != kissInfoRxTone) || (currentChannelData->txTone != kissInfoTxTone) ||
			(kissRadioToneScanning() != kissInfoToneScan) || (kissRadioToneScanFound() != kissInfoToneFound) || (kissRadioReversed() != kissInfoReversed) || (kissRadioTalkaround() != kissInfoTalkaround) || (settingsIsOptionBitSet(BIT_PTT_LATCH) != kissInfoLatch) ||
			(kissRadioWide() != kissInfoWide) || (kissRadioSquelch() != kissInfoSquelch) ||
			(kissRadioSlot() != kissInfoSlot) || (kissRadioColourCode() != kissInfoColour) || (kissRadioChannelShown() != kissInfoShown) || (kissWatchNow() != kissInfoWatch) || (channelWatchScanWanted() != kissInfoWatchScan) || (channelWatchScanWhy() != kissInfoWatchWhy) ||
			(((mode != RADIO_MODE_ANALOG) ? kissRadioOwnDmrId() : 0) != kissInfoMyId) ||
			(kissRadioTalkGroup() != kissInfoTalkGroup) ||
			(zone != kissInfoZone) || (channel != kissInfoChannel) || (strcmp(name, kissInfoName) != 0));
}

// What follows " key=" in a message from the companion: it ends at the next
// space or the end of the message. NULL when the key is not there.
static const char *kissFieldText(const char *text, const char *key)
{
	size_t n = strlen(key);

	for (const char *p = strchr(text, ' '); p != NULL; p = strchr(p + 1, ' '))
	{
		if ((strncmp(p + 1, key, n) == 0) && (p[1 + n] == '='))
		{
			return (p + 2 + n);
		}
	}
	return NULL;
}

// The number after " key=". False when it is not there or is not a whole number.
static bool kissField(const char *text, const char *key, int *value)
{
	const char *start = kissFieldText(text, key);
	char *end;
	long v;

	if (start == NULL)
	{
		return false;
	}

	v = strtol(start, &end, 10);
	if ((end == start) || ((*end != 0) && (*end != ' ')))
	{
		return false;
	}
	*value = (int) v;
	return true;
}

// A tone after " key=", as the codeplug's channels hold it once read: "0" none
// (CODEPLUG_CSS_TONE_NONE), a CTCSS tone in tenths of a hertz ("1072"), or a
// DCS code as D and its three octal figures ("D023"), with I after them when
// inverted ("D023I"). *tone is left as it is when the key is not there. False
// when it is there and cannot be read; whether the radio has that tone is
// kissRadioTune()'s to say.
static bool kissToneField(const char *text, const char *key, int *tone)
{
	const char *p = kissFieldText(text, key);
	int code = 0;

	if (p == NULL)
	{
		return true;
	}

	if (*p == 'D')
	{
		for (int i = 1; i <= 3; i++)
		{
			if ((p[i] < '0') || (p[i] > '7'))
			{
				return false;
			}
			code = (code << 4) | (p[i] - '0'); // as the codeplug writes it: 023 is 0x023
		}
		p += 4;
		code |= CSS_TYPE_DCS;
		if (*p == 'I')
		{
			code |= CSS_TYPE_DCS_INVERTED;
			p++;
		}
		if ((*p != 0) && (*p != ' '))
		{
			return false;
		}
		*tone = code;
		return true;
	}

	if ((kissField(text, key, &code) == false) || (code < 0) || (code > 3000))
	{
		return false;
	}
	*tone = ((code == 0) ? CODEPLUG_CSS_TONE_NONE : code);
	return true;
}

// A tone as kissToneField() reads it: "0", "1072", "D023", "D023I".
static void kissToneText(uint16_t tone, char *text)
{
	if ((tone == CODEPLUG_CSS_TONE_NONE) || (tone == 0))
	{
		strcpy(text, "0");
	}
	else if (tone & CSS_TYPE_DCS)
	{
		snprintf(text, 8, "D%03X%s", (unsigned) (tone & 0x0FFF), ((tone & CSS_TYPE_DCS_INVERTED) ? "I" : ""));
	}
	else
	{
		snprintf(text, 8, "%u", (unsigned) tone);
	}
}

static bool kissIsWord(const char *text, const char *word)
{
	size_t n = strlen(word);

	return ((strncmp(text, word, n) == 0) && ((text[n] == 0) || (text[n] == ' ')));
}

// The name a NEWZONE, NEWCH or EDITCH ends with: all that follows " name=", spaces
// included, 1 to 16 characters. The message is cut where the name begins, so
// that nothing in the name can be read as another field. False without one.
static bool kissTakeName(char *text, char *name)
{
	char *p = strstr(text, " name=");
	size_t n;

	if (p == NULL)
	{
		return false;
	}

	n = strlen(p + 6);
	if ((n == 0) || (n >= KISS_RADIO_NAME_SIZE))
	{
		return false;
	}
	memcpy(name, p + 6, n + 1);
	*p = 0;
	return true;
}

// FM, FMN or DMR, as the radio's own screen says them: one of KISS_MODE_, or
// -1 for anything else, and for no word at all.
static int kissModeOf(const char *word)
{
	if (word == NULL)
	{
		return -1;
	}

	if (kissIsWord(word, "FM"))
	{
		return KISS_MODE_FM;
	}

	if (kissIsWord(word, "FMN"))
	{
		return KISS_MODE_FMN;
	}

	return (kissIsWord(word, "DMR") ? KISS_MODE_DMR : -1);
}

// A channel's power as the link says it (CHANNEL's pw=, NEWCH's and EDITCH's):
// "radio" for the radio's own setting (Master on its screen), the milliwatts
// of one of its levels, or "+W-". As the codeplug holds it: 0, 1 to 9, 10
// (its levels start at CODEPLUG_MIN_PER_CHANNEL_POWER, 1).
static void kissPowerText(int power, char *text)
{
	int level = power - 1;

	if (power == 0)
	{
		strcpy(text, "radio");
	}
	else if ((level >= 0) && (level < KISS_POWER_LEVELS))
	{
		snprintf(text, 8, "%u", kissPowerLevels[level]);
	}
	else
	{
		strcpy(text, "+W-");
	}
}

// The power after " pw=", as the codeplug holds it: -1 when it is not there,
// -2 when it is none of the words.
static int kissPowerOf(const char *text, const char *key)
{
	const char *p = kissFieldText(text, key);
	int milliwatts;

	if (p == NULL)
	{
		return -1;
	}

	if (kissIsWord(p, "radio"))
	{
		return 0;
	}

	if (kissIsWord(p, "+W-"))
	{
		return (KISS_POWER_LEVELS + 1);
	}

	if (kissField(text, key, &milliwatts))
	{
		for (int i = 0; i < KISS_POWER_LEVELS; i++)
		{
			if (kissPowerLevels[i] == milliwatts)
			{
				return (i + 1);
			}
		}
	}
	return -2;
}

static int kissPowerField(const char *text)
{
	return kissPowerOf(text, "pw");
}

// A frame from the PC is going out or waiting to: it was written for the
// channel as it is now. So is a DMR transmission of the PC's (dmrData.c).
static bool kissFrameInHand(void)
{
	return ((kissTxState != KTX_IDLE) || (kissQueueTail != kissQueueHead) || dmrDataJobInHand());
}

// The answer to a request that changes the radio: ok, or why not. INFO follows
// a change that was made, with the radio as it is now.
static void kissAnswerWith(const char *why)
{
	kissAnswer = ((why != NULL) ? why : "ok");
	if (why == NULL)
	{
		kissInfoSnapshot();
	}
}

// The companion is closing. Nothing more is sent to it, so that the next
// program to open the port (the CPS) finds it quiet; a frame of its own still
// waiting for the channel is not sent either.
static void kissBye(void)
{
	kissHello = false;
	kissInfoPending = false;
	kissStatPending = false;
	kissCallPending = false;
	kissTxAnswer = NULL;
	kissAnswer = NULL;
	kissPttEnded = NULL;
	kissPttDonePending = false;
	kissListWhat = LIST_NONE;
	kissTracked = false;
	bandScanStop(NULL);
	kissSweepEnded = NULL;
	crossbandStop(NULL);
	kissXbandEnded = NULL;
	decodeListenStop(NULL);
	kissDecodeEnded = NULL;
}

// XBAND start, as it came: started, or why not.
static const char *kissXbandStart(char *text)
{
	static const char *const keys[2][5] = { { "rx", "tx", "rxtone", "txtone", "pw" }, { "rx2", "tx2", "rxtone2", "txtone2", "pw2" } };
	crossbandAsk_t ask;
	int inWidth = kissModeOf(kissFieldText(text, "rxmode"));
	int outWidth = kissModeOf(kissFieldText(text, "txmode"));
	int both = 0;
	int squelch = 0;
	int level = CROSSBAND_LEVEL_USUAL;
	int hang = 0;
	const char *why;

	memset(&ask, 0, sizeof(ask));
	kissField(text, "both", &both);
	kissField(text, "level", &level);
	kissField(text, "hang", &hang);
	if ((kissField(text, "sq", &squelch) == false) || (squelch < 0) || (squelch > 255) || (level < 0) || (level > 255) || (hang < 0) || (hang > 0xFFFF) ||
			((inWidth != KISS_MODE_FM) && (inWidth != KISS_MODE_FMN)) || ((outWidth != KISS_MODE_FM) && (outWidth != KISS_MODE_FMN)))
	{
		return "bad request";
	}

	for (int i = 0; i < ((both != 0) ? 2 : 1); i++)
	{
		crossbandLeg_t *leg = &ask.leg[i];
		int rx = 0;
		int tx = 0;

		leg->rxTone = CODEPLUG_CSS_TONE_NONE;
		leg->txTone = CODEPLUG_CSS_TONE_NONE;
		if ((kissField(text, keys[i][0], &rx) == false) || (kissField(text, keys[i][1], &tx) == false) || (rx <= 0) || (tx <= 0) ||
				(kissToneField(text, keys[i][2], &leg->rxTone) == false) || (kissToneField(text, keys[i][3], &leg->txTone) == false))
		{
			return "bad request";
		}
		leg->rx = ((uint32_t) rx / 10U);
		leg->tx = ((uint32_t) tx / 10U);
		leg->rxWide = (((i == 0) ? inWidth : outWidth) == KISS_MODE_FM);
		leg->txWide = (((i == 0) ? outWidth : inWidth) == KISS_MODE_FM);

		// Its own power for each direction, "radio" or milliwatts; not said: as the VFO has it.
		if (kissFieldText(text, keys[i][4]) != NULL)
		{
			leg->power = kissPowerOf(text, keys[i][4]);
			if ((leg->power < 0) || (leg->power > KISS_POWER_LEVELS))
			{
				return "bad request";
			}
		}
		else
		{
			leg->power = -1;
		}
	}

	if (kissFrameInHand())
	{
		return "sending"; // a frame from the PC would go out on the crossband's output
	}

	ask.both = (both != 0);
	ask.squelch = (uint8_t) squelch;
	ask.level = (uint8_t) level;
	ask.hangMs = (uint16_t) hang;
	bandScanStop(NULL);
	why = crossbandStart(&ask);
	kissXbandEnded = NULL;
	if (why == NULL)
	{
		kissInfoSnapshot(); // the radio as it is now
	}
	return ((why != NULL) ? why : "ok");
}

static void kissHandleCompanionMessage(uint32_t now)
{
	char text[KISS_CTL_SIZE + 1];
	int len = kissCtlLen;

	for (int i = 0; i < len; i++)
	{
		text[i] = (char) kissCtl[i];
	}
	text[len] = 0;
	kissCtlReady = false; // the interrupt may fill it again from here on

	if (kissIsWord(text, "HELLO"))
	{
		if (kissHello == false)
		{
			// Nothing from before belongs to this program.
			kissTxAnswer = NULL;
			kissAnswer = NULL;
			kissPttEnded = NULL;
			kissPttDonePending = false;
			kissSweepEnded = NULL;
			kissXbandEnded = NULL;
			kissListWhat = LIST_NONE;
			kissStatDbmHeld = false;
		}
		kissHello = true;
		kissHelloAt = now;
		// Every HELLO is answered with how the lights stand as well as INFO:
		// the program may have lost the cable and found it again inside one
		// session, and shows nothing until it is told.
		kissStatSentAny = false;
		kissCallTold.up = false; // and who is talking, which a CALL the same as the last does not change
		kissCallPending = false;
		kissCpsPaused = false; // a program that says HELLO has the port, so the CPS has gone
		kissStatCpsQuiet = false; // and the request just before was its own: asking the radio what it is
		kissInfoSnapshot();
		return;
	}

	// The rest is for the companion alone, during its session.
	if (kissHello == false)
	{
		return;
	}

	if (kissIsWord(text, "BYE"))
	{
		kissBye();
		return;
	}

	if (kissIsWord(text, "ZONES"))
	{
		int channel = 0;

		// ZONES ch=12 (link version 23): only the zones that hold that
		// channel, All Channels never among them.
		kissField(text, "ch", &channel);
		kissListWhat = LIST_ZONES;
		kissListZone = ((channel > 0) ? channel : 0);
		kissListCursor = 0;
		kissListCount = 0;
	}
	else if (kissIsWord(text, "CHANNELS"))
	{
		int zone = -1;

		kissField(text, "zone", &zone); // no zone, or a wrong one, gives an empty list
		kissListWhat = LIST_CHANNELS;
		kissListZone = zone;
		kissListCursor = 0;
		kissListCount = 0;
	}
	else if (kissIsWord(text, "TGLISTS"))
	{
		kissListWhat = LIST_TGLISTS;
		kissListCursor = 0;
		kissListCount = 0;
	}
	else if (kissIsWord(text, "TGLISTSET"))
	{
		char name[KISS_RADIO_NAME_SIZE];
		uint32_t tgs[KISS_RADIO_TG_LIST_SIZE];
		int count = 0;
		int n = 0;
		bool good;
		const char *p;

		// A channel's talk groups (link version 11): TGLISTSET n=7
		// tgs=3104,91,93 name=Phoenix. TG list n written with them, in that
		// order; contacts made for those that have none.
		kissAnswerTo = "TGLISTSET";
		good = (kissTakeName(text, name) && kissField(text, "n", &n));
		p = kissFieldText(text, "tgs");
		good = (good && (p != NULL));
		while (good && (*p != 0) && (*p != ' '))
		{
			char *end;
			unsigned long tg = strtoul(p, &end, 10);

			if ((end == p) || (count >= KISS_RADIO_TG_LIST_SIZE) || ((*end != ',') && (*end != ' ') && (*end != 0)))
			{
				good = false;
				break;
			}
			tgs[count++] = (uint32_t) tg;
			p = ((*end == ',') ? (end + 1) : end);
		}

		if ((good == false) || (count == 0))
		{
			kissAnswer = "bad request";
		}
		else
		{
			kissAnswerWith(kissRadioSetTgList(n, tgs, count, name));
		}
	}
	else if (kissIsWord(text, "TGNAME"))
	{
		char name[KISS_RADIO_NAME_SIZE];
		int tg = 0;

		// A talk group's name (link version 11): TGNAME tg=5003106 name=TGIF
		// 3106. The radio's contact for it renamed, or made.
		kissAnswerTo = "TGNAME";
		if ((kissTakeName(text, name) == false) || (kissField(text, "tg", &tg) == false))
		{
			kissAnswer = "bad request";
		}
		else
		{
			kissAnswerWith(kissRadioNameTalkGroup(tg, name));
		}
	}
	else if (kissIsWord(text, "NEWZONE"))
	{
		char name[KISS_RADIO_NAME_SIZE];

		// The New key's zone: NEWZONE name=Mesa. Written to the codeplug; INFO
		// follows, for All Channels has moved up one.
		kissAnswerTo = "NEWZONE";
		if (kissTakeName(text, name) == false)
		{
			kissAnswer = "bad request";
		}
		else
		{
			kissAnswerWith(kissRadioNewZone(name));
		}
	}
	else if (kissIsWord(text, "ZONEADD") || kissIsWord(text, "ZONEDROP"))
	{
		bool add = (text[4] == 'A');
		int zone;
		int channel;

		// The zones a channel is in (link version 23): ZONEADD zone=3 ch=12
		// puts it in the zone, at its end; ZONEDROP zone=3 ch=12 takes it out.
		// The channel stays in the codeplug either way. INFO follows: the
		// radio on a channel taken out of its zone is on the zone's next.
		kissAnswerTo = (add ? "ZONEADD" : "ZONEDROP");
		if ((kissField(text, "zone", &zone) == false) || (kissField(text, "ch", &channel) == false))
		{
			kissAnswer = "bad request";
		}
		else if ((add == false) && kissFrameInHand())
		{
			kissAnswer = "sending"; // a frame from the PC could go out on the channel the radio moves to
		}
		else
		{
			kissAnswerWith(kissRadioZoneChannel(zone, channel, add));
		}
	}
	else if (kissIsWord(text, "DELCH"))
	{
		int channel;

		// The Delete key of a channel (link version 23): DELCH ch=12. Out of
		// every zone, and out of the codeplug.
		kissAnswerTo = "DELCH";
		if (kissField(text, "ch", &channel) == false)
		{
			kissAnswer = "bad request";
		}
		else if (kissFrameInHand())
		{
			kissAnswer = "sending";
		}
		else
		{
			kissAnswerWith(kissRadioDeleteChannel(channel));
		}
	}
	else if (kissIsWord(text, "ZONENAME"))
	{
		char name[KISS_RADIO_NAME_SIZE];
		int zone;

		// A zone's name changed (link version 23): ZONENAME zone=3 name=Mesa.
		kissAnswerTo = "ZONENAME";
		if ((kissTakeName(text, name) == false) || (kissField(text, "zone", &zone) == false))
		{
			kissAnswer = "bad request";
		}
		else
		{
			kissAnswerWith(kissRadioRenameZone(zone, name));
		}
	}
	else if (kissIsWord(text, "DELZONE"))
	{
		int zone;

		// A zone deleted (link version 23): DELZONE zone=3. Its channels
		// stay; the zones after it move down one number.
		kissAnswerTo = "DELZONE";
		if (kissField(text, "zone", &zone) == false)
		{
			kissAnswer = "bad request";
		}
		else if (kissFrameInHand())
		{
			kissAnswer = "sending";
		}
		else
		{
			kissAnswerWith(kissRadioDeleteZone(zone));
		}
	}
	else if (kissIsWord(text, "NEWCH") || kissIsWord(text, "EDITCH"))
	{
		kissRadioNewChannel_t ch;
		bool edit = (text[0] == 'E');
		int number = 0;
		bool good;

		// The New key's channel: NEWCH zone=3 rx=446150000 tx=441150000
		// mode=FMN rxtone=1000 txtone=1000 pw=5000 rxonly=1 name=T-Bird, or on DMR cc=
		// ts= tg= list= in place of the tones. Written to the codeplug. A double click
		// on a channel: EDITCH ch=43 and the same fields less the zone, the
		// channel written again.
		memset(&ch, 0, sizeof(ch));
		ch.rxTone = CODEPLUG_CSS_TONE_NONE;
		ch.txTone = CODEPLUG_CSS_TONE_NONE;
		ch.cc = 1;
		ch.slot = 1;
		ch.rxOnly = -1; // rxonly= (link version 22): not said, the channel's own is kept
		kissAnswerTo = (edit ? "EDITCH" : "NEWCH");
		good = kissTakeName(text, ch.name); // first: what follows name= is the name's, whatever it holds
		ch.mode = kissModeOf(kissFieldText(text, "mode"));
		ch.power = kissPowerField(text); // pw= (link version 12): not said, the channel's own is kept
		if ((good == false) || (ch.mode < 0) || (ch.power < -1) || (kissField(text, "rx", &ch.rxHz) == false) ||
				(edit ? (kissField(text, "ch", &number) == false) : (kissField(text, "zone", &ch.zone) == false)) ||
				((kissFieldText(text, "tx") != NULL) && (kissField(text, "tx", &ch.txHz) == false)) ||
				(kissToneField(text, "rxtone", &ch.rxTone) == false) || (kissToneField(text, "txtone", &ch.txTone) == false) ||
				((kissFieldText(text, "cc") != NULL) && (kissField(text, "cc", &ch.cc) == false)) ||
				((kissFieldText(text, "ts") != NULL) && (kissField(text, "ts", &ch.slot) == false)) ||
				((kissFieldText(text, "tg") != NULL) && (kissField(text, "tg", &ch.tg) == false)) ||
				((kissFieldText(text, "list") != NULL) && (kissField(text, "list", &ch.tgList) == false)) ||
				((kissFieldText(text, "rxonly") != NULL) && ((kissField(text, "rxonly", &ch.rxOnly) == false) || (ch.rxOnly < 0) || (ch.rxOnly > 1))))
		{
			kissAnswer = "bad request";
		}
		else
		{
			if (ch.txHz == 0)
			{
				ch.txHz = ch.rxHz; // simplex
			}
			kissAnswerWith(edit ? kissRadioEditChannel(number, &ch) : kissRadioNewChannel(&ch));
		}
	}
	else if (kissIsWord(text, "SELECT"))
	{
		int zone;
		int channel;
		int slot = 0; // not said: the channel's time slot,
		int cc = -1;  // its colour code
		int tg = 0;   // and its talk group

		// ts=, cc= and tg= (link version 24): where a DMR station was heard.
		kissAnswerTo = "SELECT";
		if ((kissField(text, "zone", &zone) == false) || (kissField(text, "ch", &channel) == false) ||
				((kissFieldText(text, "ts") != NULL) && (kissField(text, "ts", &slot) == false)) ||
				((kissFieldText(text, "cc") != NULL) && (kissField(text, "cc", &cc) == false)) ||
				((kissFieldText(text, "tg") != NULL) && (kissField(text, "tg", &tg) == false)))
		{
			kissAnswer = "bad request";
		}
		else if (kissFrameInHand())
		{
			kissAnswer = "sending"; // a frame from the PC would go out on the new channel
		}
		else
		{
			kissAnswerWith(kissRadioSelectDmr(zone, channel, slot, cc, tg)); // the radio is on the new channel already
		}
	}
	else if (kissIsWord(text, "MODE"))
	{
		const char *what = &text[4];
		int mode;

		while (*what == ' ')
		{
			what++;
		}
		mode = kissModeOf(what);

		kissAnswerTo = "MODE";
		if (mode < 0)
		{
			kissAnswer = "bad request";
		}
		else if (kissFrameInHand())
		{
			kissAnswer = "sending"; // a frame from the PC would go out in the new mode, or not at all
		}
		else
		{
			kissAnswerWith(kissRadioSetMode(mode));
		}
	}
	else if (kissIsWord(text, "POWER"))
	{
		int milliwatts;

		kissAnswerTo = "POWER";
		if (kissField(text, "mw", &milliwatts) == false)
		{
			kissAnswer = "bad request";
		}
		else
		{
			const char *why = kissRadioSetPower(milliwatts); // STAT says the new power: it is not in INFO

			kissAnswer = ((why != NULL) ? why : "ok");
		}
	}
	else if (kissIsWord(text, "SQUELCH"))
	{
		int squelch;

		kissAnswerTo = "SQUELCH";
		if (kissField(text, "sq", &squelch) == false)
		{
			kissAnswer = "bad request";
		}
		else
		{
			kissAnswerWith(kissRadioSetSquelch(squelch));
		}
	}
	else if (kissIsWord(text, "SLOT"))
	{
		int slot;

		// The DMR time slot: SLOT ts=2. INFO follows, and says it.
		kissAnswerTo = "SLOT";
		if (kissField(text, "ts", &slot) == false)
		{
			kissAnswer = "bad request";
		}
		else
		{
			kissAnswerWith(kissRadioSetSlot(slot));
		}
	}
	else if (kissIsWord(text, "CC"))
	{
		int cc;

		// The DMR colour code: CC cc=1. INFO follows, and says it.
		kissAnswerTo = "CC";
		if (kissField(text, "cc", &cc) == false)
		{
			kissAnswer = "bad request";
		}
		else
		{
			kissAnswerWith(kissRadioSetColourCode(cc));
		}
	}
	else if (kissIsWord(text, "SSID"))
	{
		int ssid;

		// This station's SSID: SSID ssid=7, written to the codeplug's APRS
		// configuration in use. INFO follows, and says it.
		kissAnswerTo = "SSID";
		if (kissField(text, "ssid", &ssid) == false)
		{
			kissAnswer = "bad request";
		}
		else
		{
			kissAnswerWith(kissRadioSetSsid(ssid));
		}
	}
	else if (kissIsWord(text, "CALLSIGN"))
	{
		const char *call = kissFieldText(text, "call");

		// This station's callsign: CALLSIGN call=KD7YCX, the last field,
		// written to the codeplug. INFO follows, and says it.
		kissAnswerTo = "CALLSIGN";
		if (call == NULL)
		{
			kissAnswer = "bad request";
		}
		else if (kissFrameInHand())
		{
			kissAnswer = "sending"; // that frame has the callsign as it was
		}
		else
		{
			kissAnswerWith(kissRadioSetCallsign(call));
		}
	}
	else if (kissIsWord(text, "DMRID"))
	{
		int id;

		// This station's DMR ID: DMRID id=3186234, written to the codeplug.
		// INFO follows, and says it (dmrid=).
		kissAnswerTo = "DMRID";
		if (kissField(text, "id", &id) == false)
		{
			kissAnswer = "bad request";
		}
		else if (kissFrameInHand())
		{
			kissAnswer = "sending"; // a DMR text of the PC's is from the ID as it was
		}
		else
		{
			kissAnswerWith(kissRadioSetDmrId(id));
		}
	}
	else if (kissIsWord(text, "TUNE"))
	{
		int hz;
		int squelch = 0; // not said: as the VFO has it
		int txHz = 0;    // not said: on the frequency it receives on
		int txTone = KISS_TONE_KEEP, rxTone = KISS_TONE_KEEP;
		int cc = -1;     // not said: the VFO's colour code
		int slot = 0;    // not said: the VFO's time slot
		int tg = 0;      // not said: the VFO's talk group (link version 24)
		int mode = kissModeOf(kissFieldText(text, "mode"));

		kissAnswerTo = "TUNE";
		if ((kissField(text, "freq", &hz) == false) || (mode < 0) ||
				((kissFieldText(text, "sq") != NULL) && (kissField(text, "sq", &squelch) == false)) ||
				((kissFieldText(text, "tx") != NULL) && (kissField(text, "tx", &txHz) == false)) ||
				(kissToneField(text, "txtone", &txTone) == false) || (kissToneField(text, "rxtone", &rxTone) == false) ||
				((kissFieldText(text, "cc") != NULL) && (kissField(text, "cc", &cc) == false)) ||
				((kissFieldText(text, "ts") != NULL) && (kissField(text, "ts", &slot) == false)) ||
				((kissFieldText(text, "tg") != NULL) && (kissField(text, "tg", &tg) == false)))
		{
			kissAnswer = "bad request";
		}
		else if (kissFrameInHand())
		{
			kissAnswer = "sending"; // a frame from the PC would go out on the new frequency
		}
		else
		{
			kissAnswerWith(kissRadioTune(hz, mode, squelch, txHz, txTone, rxTone, cc, slot, tg));
		}
	}
	else if (kissIsWord(text, "TRACK"))
	{
		int rxHz;
		int txHz;
		int txTone = KISS_TONE_KEEP; // not said: the tone the VFO sends stays

		// The PC following a satellite's Doppler shift: TRACK rx=437805200
		// tx=145987300, with txtone=744 for a satellite's arm tone. The VFO the
		// radio is on goes to the two frequencies and nothing else changes
		// (kissRadioTrack()). Unlike TUNE it is not refused while a frame of
		// the PC's waits for a quiet moment: that frame is for the satellite,
		// and is to go out on the frequency of the moment it leaves. INFO
		// follows when the frequencies or the tone have changed.
		kissAnswerTo = "TRACK";
		if ((kissField(text, "rx", &rxHz) == false) || (kissField(text, "tx", &txHz) == false) || (kissToneField(text, "txtone", &txTone) == false))
		{
			kissAnswer = "bad request";
		}
		else
		{
			const char *why = kissRadioTrack(rxHz, txHz, txTone);

			kissAnswer = ((why != NULL) ? why : "ok");
			if (why == NULL)
			{
				kissTracked = true;
				kissTrackedAt = ticksGetMillis();
				if (kissInfoChanged())
				{
					kissInfoSnapshot();
				}
			}
		}
	}
	else if (kissIsWord(text, "SKIP"))
	{
		const char *what = &text[4];
		int channel;

		while (*what == ' ')
		{
			what++;
		}

		// The Scan-skip box of a channel: SKIP on ch=12, SKIP off ch=12. The
		// codeplug is written; INFO says nothing of it, so none follows.
		kissAnswerTo = "SKIP";
		if ((kissIsWord(what, "on") == false) && (kissIsWord(what, "off") == false))
		{
			kissAnswer = "bad request";
		}
		else if (kissField(text, "ch", &channel) == false)
		{
			kissAnswer = "bad request";
		}
		else
		{
			const char *why = kissRadioSetSkip(channel, (what[1] == 'n'));

			kissAnswer = ((why != NULL) ? why : "ok");
		}
	}
	else if (kissIsWord(text, "WATCH"))
	{
		const char *what = &text[5];
		int channel;
		int scan = -1;

		while (*what == ' ')
		{
			what++;
		}

		// Channel Watch: WATCH on ch=12, WATCH off ch=12. Kept in the radio's
		// settings; INFO follows, and says it. scan= the tone scans wanted:
		// 1 the output's, 2 the input's, 3 both, 0 none; left out, as they were.
		kissAnswerTo = "WATCH";
		if (((kissIsWord(what, "on") == false) && (kissIsWord(what, "off") == false)) || (kissField(text, "ch", &channel) == false) ||
				(kissField(text, "scan", &scan) && ((scan < 0) || (scan > 3))))
		{
			kissAnswer = "bad request";
		}
		else
		{
			kissAnswerWith(kissRadioSetWatch(channel, (what[1] == 'n'), scan));
		}
	}
	else if (kissIsWord(text, "INPUT"))
	{
		const char *what = &text[5];

		while (*what == ' ')
		{
			what++;
		}

		// Link version 18. The radio's own reverse repeater: it listens on the
		// frequency it transmits on, a repeater's input, and transmits on the
		// one it listened on. INPUT on, INPUT off; INFO follows, and says it (rev).
		kissAnswerTo = "INPUT";
		if (kissIsWord(what, "on") || kissIsWord(what, "off"))
		{
			kissAnswerWith(kissRadioReverse(what[1] == 'n'));
		}
		else
		{
			kissAnswer = "bad request";
		}
	}
	else if (kissIsWord(text, "TALKAROUND"))
	{
		const char *what = &text[10];

		while (*what == ' ')
		{
			what++;
		}

		// Link version 25. The radio's own talkaround, on a channel or the
		// VFO: it transmits on the frequency it listens on, a repeater's
		// output. TALKAROUND on, TALKAROUND off; INFO follows, and says it (ta).
		kissAnswerTo = "TALKAROUND";
		if (kissIsWord(what, "on") || kissIsWord(what, "off"))
		{
			kissAnswerWith(kissRadioSetTalkaround(what[1] == 'n'));
		}
		else
		{
			kissAnswer = "bad request";
		}
	}
	else if (kissIsWord(text, "DCON"))
	{
		const char *what = &text[4];

		while (*what == ' ')
		{
			what++;
		}

		// The radio starting by itself when its DC supply comes back, even when
		// it was switched off with its power key before the supply went: DCON on,
		// DCON off. Kept in the radio's settings; INFO follows, and says it (dcon).
		kissAnswerTo = "DCON";
		if (kissIsWord(what, "on") || kissIsWord(what, "off"))
		{
			settingsSetOptionBit(BIT_POWER_ON_WITH_DC, (what[1] == 'n'));
			kissAnswerWith(NULL);
		}
		else
		{
			kissAnswer = "bad request";
		}
	}
	else if (kissIsWord(text, "LATCH"))
	{
		const char *what = &text[5];

		while (*what == ' ')
		{
			what++;
		}

		// The PTT latch (link version 19): LATCH on, LATCH off. The radio's own
		// option (Radio options, PTT latch): one press of the PTT starts a
		// transmission and the next ends it. Kept in the radio's settings;
		// INFO follows, and says it (latch=1). Switched off while a latched
		// transmission is going, the main loop ends that transmission.
		kissAnswerTo = "LATCH";
		if (kissIsWord(what, "on") || kissIsWord(what, "off"))
		{
			settingsSetOptionBit(BIT_PTT_LATCH, (what[1] == 'n'));
			kissAnswerWith(NULL);
		}
		else
		{
			kissAnswer = "bad request";
		}
	}
	else if (kissIsWord(text, "TOT"))
	{
		int seconds;

		// The radio's own time-out timer (link version 19, functions/txLimit.h):
		// TOT s=180, one of 60, 120, 180 and 300. There is no off. Kept in the
		// radio's settings; INFO follows, and says it (tot). A transmission
		// already going keeps the time it started with.
		kissAnswerTo = "TOT";
		if ((kissField(text, "s", &seconds) == false) || (seconds < 0) || (txLimitSetSeconds((uint32_t) seconds) == false))
		{
			kissAnswer = "bad request";
		}
		else
		{
			kissAnswerWith(NULL);
		}
	}
	else if (kissIsWord(text, "AUDIO"))
	{
		const char *what = &text[5];

		while (*what == ' ')
		{
			what++;
		}

		// What the radio is playing, sent to the PC or not. Nothing about the
		// radio changes: its speaker plays as before.
		kissAnswerTo = "AUDIO";
		if (kissIsWord(what, "on") || kissIsWord(what, "off"))
		{
			usbAudioSetOn(what[1] == 'n');
			kissAnswerWith(NULL); // INFO follows, and says how it stands
		}
		else
		{
			kissAnswer = "bad request";
		}
	}
	else if (kissIsWord(text, "PTT"))
	{
		const char *what = &text[3];

		while (*what == ' ')
		{
			what++;
		}

		// The companion's PTT key: the radio keyed for the PC's sound, and
		// let go again once what has come has played (pcTx.c).
		kissAnswerTo = "PTT";
		if (kissIsWord(what, "on"))
		{
			const char *why = pcTxOn(kissFrameInHand());

			kissAnswer = ((why != NULL) ? why : "ok");
		}
		else if (kissIsWord(what, "off"))
		{
			pcTxOff();
			kissAnswer = "ok";
		}
		else
		{
			kissAnswer = "bad request";
		}
	}
	else if (kissIsWord(text, "SWEEP"))
	{
		const char *what = &text[5];

		while (*what == ' ')
		{
			what++;
		}

		// The waterfall's band scan (link version 12): SWEEP start id=7
		// lo=144000000 hi=148000000 step=12500 wide=1 wait=4 listen=1, and
		// SWEEP stop. Every step from lo to hi is read for signal strength,
		// wait milliseconds after tuning to it, through the 25 kHz filter
		// (wide=1) or the 12.5 kHz one, again and again; listen=1 asks for the
		// receiver of the band the radio is not on, when the range is on that
		// band, so that the radio goes on hearing its channel.
		kissAnswerTo = "SWEEP";
		if (kissIsWord(what, "stop"))
		{
			bandScanStop(NULL);
			kissSweepEnded = NULL;
			kissAnswer = "ok";
		}
		else if (kissIsWord(what, "start"))
		{
			bandScanAsk_t ask;
			int id = 0;
			int lo = 0;
			int hi = 0;
			int step = 0;
			int wide = 1;
			int wait = 0;
			int listen = 0;

			kissField(text, "id", &id);
			kissField(text, "wide", &wide);
			kissField(text, "listen", &listen);
			if ((kissField(text, "lo", &lo) == false) || (kissField(text, "hi", &hi) == false) || (kissField(text, "step", &step) == false) ||
					(kissField(text, "wait", &wait) == false) || (lo <= 0) || (hi < lo) || (step <= 0) || (wait < 0) || (wait > 255))
			{
				kissAnswer = "bad request";
			}
			else if (kissFrameInHand())
			{
				kissAnswer = "sending"; // a frame from the PC is waiting to go out: it needs the receiver on its channel
			}
			else if (crossbandIsOn())
			{
				kissAnswer = "crossband"; // it needs both receivers
			}
			else
			{
				const char *why;

				ask.id = (uint8_t) id;
				ask.lo = ((uint32_t) lo / 10U);
				ask.hi = ((uint32_t) hi / 10U);
				ask.step = ((uint32_t) step / 10U);
				ask.wide = (wide != 0);
				ask.waitMs = (uint8_t) wait;
				ask.idle = (listen != 0);
				why = bandScanStart(&ask);
				kissSweepEnded = NULL;
				kissAnswer = ((why != NULL) ? why : "ok");
			}
		}
		else
		{
			kissAnswer = "bad request";
		}
	}
	else if (kissIsWord(text, "DECODE"))
	{
		const char *what = &text[6];

		while (*what == ' ')
		{
			what++;
		}

		// Decode Channel (link version 29, decodeListen.c): DECODE on opens the
		// radio's filters on the channel it is on; DECODE dmr look=500 has it
		// listen on DMR, and go back to FM by itself when none is heard in
		// that many milliseconds (left out: it stays); DECODE fm; DECODE off
		// has the radio as its channel says again.
		kissAnswerTo = "DECODE";
		if (kissIsWord(what, "on"))
		{
			if (kissFrameInHand())
			{
				kissAnswer = "sending";
			}
			else
			{
				kissDecodeEnded = NULL;
				kissAnswerWith(decodeListenStart());
			}
		}
		else if (kissIsWord(what, "off"))
		{
			decodeListenStop(NULL);
			kissDecodeEnded = NULL;
			kissAnswer = "ok";
		}
		else if (kissIsWord(what, "dmr"))
		{
			int look = 0;

			kissField(text, "look", &look);
			kissAnswerWith(decodeListenDmr(look));
		}
		else if (kissIsWord(what, "fm"))
		{
			kissAnswerWith(decodeListenFm());
		}
		else
		{
			kissAnswer = "bad request";
		}
	}
	else if (kissIsWord(text, "XBAND"))
	{
		const char *what = &text[5];

		while (*what == ' ')
		{
			what++;
		}

		// The crossband repeater (link version 28, crossband.c): XBAND start
		// rx=446000000 tx=146340000 rxtone=1000 txtone=D023 rxmode=FMN
		// txmode=FM pw=25000 sq=10 level=50 hang=500, and for the way back as
		// well both=1 rx2=146940000 tx2=446000000 rxtone2=0 txtone2=1000
		// pw2=5000. What is heard on rx with rxtone (0: any signal) goes out on
		// tx with txtone, on the other band. rxmode is the width used on rx's
		// band, both ways, txmode that on tx's. XBAND stop puts the radio back
		// where it was.
		kissAnswerTo = "XBAND";
		if (kissIsWord(what, "stop"))
		{
			crossbandStop(NULL);
			kissXbandEnded = NULL;
			kissAnswer = "ok";
		}
		else if (kissIsWord(what, "start"))
		{
			kissAnswer = kissXbandStart(text);
		}
		else
		{
			kissAnswer = "bad request";
		}
	}
	else if (kissIsWord(text, "SCAN"))
	{
		const char *what = &text[4];
		int ask = -1;

		while (*what == ' ')
		{
			what++;
		}

		if (kissIsWord(what, "start"))
		{
			ask = KISS_SCAN_ASK_START;
		}
		else if (kissIsWord(what, "stop"))
		{
			ask = KISS_SCAN_ASK_STOP;
		}
		else if (kissIsWord(what, "nuisance"))
		{
			ask = KISS_SCAN_ASK_NUISANCE;
		}
		else if (kissIsWord(what, "continue"))
		{
			ask = KISS_SCAN_ASK_CONTINUE;
		}
		else if (kissIsWord(what, "tone"))
		{
			ask = KISS_SCAN_ASK_TONE;
		}
		else if (kissIsWord(what, "up"))
		{
			ask = KISS_SCAN_ASK_UP; // link version 18: the way the scan goes, and on from a channel it has stopped on
		}
		else if (kissIsWord(what, "down"))
		{
			ask = KISS_SCAN_ASK_DOWN;
		}

		kissAnswerTo = "SCAN";
		if (ask < 0)
		{
			kissAnswer = "bad request";
		}
		else if ((ask == KISS_SCAN_ASK_START) && kissFrameInHand())
		{
			kissAnswer = "sending"; // a frame from the PC is waiting to go out: a scanning radio would refuse it
		}
		else if (ask == KISS_SCAN_ASK_TONE)
		{
			// SCAN tone in=467725000: listen on a repeater's input (Hz).
			// SCAN tone on=in, on=out (link version 21): the input or the
			// output of the channel the radio is on, each for its own tone.
			int inputHz = 0;
			const char *side = kissFieldText(text, "on");

			if (side != NULL)
			{
				if ((kissFieldText(text, "in") != NULL) || ((kissIsWord(side, "in") == false) && (kissIsWord(side, "out") == false)))
				{
					kissAnswer = "bad request";
				}
				else
				{
					const char *why = kissRadioToneScanSide(kissIsWord(side, "in"));

					kissAnswer = ((why != NULL) ? why : "ok");
				}
			}
			else if ((kissFieldText(text, "in") != NULL) && ((kissField(text, "in", &inputHz) == false) || (inputHz <= 0)))
			{
				kissAnswer = "bad request";
			}
			else
			{
				const char *why = kissRadioToneScan((uint32_t) inputHz);

				kissAnswer = ((why != NULL) ? why : "ok");
			}
		}
		else
		{
			const char *why = kissRadioScan(ask);

			kissAnswer = ((why != NULL) ? why : "ok");
		}
	}
}

// ---------------------------------------------------------------------------
// Frames from the PC onto the air
// ---------------------------------------------------------------------------

static uint8_t kissQueueAt(uint16_t from, uint16_t offset)
{
	return kissQueue[(from + offset) % KISS_QUEUE_SIZE];
}

static void kissQueueDropOldest(void)
{
	uint16_t tail = kissQueueTail;
	uint8_t len = kissQueue[tail];

	kissQueueTail = (uint16_t)((tail + 1U + ((len == KISS_TOO_LONG) ? 0U : len)) % KISS_QUEUE_SIZE);
}

// A UI frame or any other AX.25 frame: two to ten addresses of seven bytes, the
// last one marked, then at least a control byte.
static bool kissFrameLooksValid(uint16_t start, int len)
{
	for (int a = 0; a < 10; a++)
	{
		int last = ((a * 7) + 6);

		if (last >= len)
		{
			return false;
		}

		if (kissQueueAt(start, (uint16_t) last) & 0x01)
		{
			return ((a >= 1) && ((last + 1) < len));
		}
	}
	return false;
}

// Only the companion is told what became of a frame; other programs are not
// sent anything but packets.
static void kissTxFinish(const char *answer)
{
	kissQueueDropOldest();
	kissTxAnswer = (kissHello ? answer : NULL);
	kissTxState = KTX_IDLE;
}

static bool kissTxSlotWon(void)
{
	kissRandom = ((kissRandom * 1664525U) + 1013904223U + ticksGetMillis());
	return (((kissRandom >> 24) & 0xFF) <= (kissPersistSet ? kissPersist : KISS_PERSIST_DEFAULT));
}

static void kissTxTick(uint32_t now, bool linkOn)
{
	switch (kissTxState)
	{
		case KTX_IDLE:
			if ((kissQueueTail == kissQueueHead) || (kissTxAnswer != NULL))
			{
				break; // nothing to send, or the PC has not been told about the last one
			}

			if (linkOn == false)
			{
				kissQueueTail = kissQueueHead; // taken while nobody had the link: not ours to send
				break;
			}

			{
				uint16_t tail = kissQueueTail;
				uint8_t len = kissQueue[tail];

				if (len == KISS_TOO_LONG)
				{
					kissTxFinish("too long");
				}
				else if (kissFrameLooksValid(kissQueueNext(tail), len) == false)
				{
					kissTxFinish("bad frame");
				}
				else
				{
					kissTxState = KTX_WAIT_CLEAR;
					kissTxSince = now;
					kissNextSlotAt = now;
				}
			}
			break;

		case KTX_WAIT_CLEAR:
			if (linkOn == false)
			{
				kissQueueTail = kissQueueHead;
				kissTxState = KTX_IDLE;
				break;
			}

			// Not on the crossband's output, among those who use it.
			if (crossbandIsOn())
			{
				kissTxFinish("crossband");
				break;
			}

			// A band scan for the PC ends here: the receiver back on the channel,
			// and its squelch given time to say what is on it.
			if (bandScanIsRunning())
			{
				bandScanStop("packet");
			}

			if (aprsRadioIsBusy() || aprsChannelIsBusy() || bandScanJustBack())
			{
				// Another transmission of this radio is waited out as a busy channel is.
				uint32_t slot = ((kissSlotTimeSet ? kissSlotTime : KISS_SLOT_DEFAULT) * 10U);

				kissNextSlotAt = (now + ((slot > 0U) ? slot : 10U));
				if ((now - kissTxSince) >= KISS_TX_PATIENCE_MS)
				{
					kissTxFinish("chan. busy");
				}
				break;
			}

			{
				const char *why = aprsSendCheck();

				if (why != NULL)
				{
					kissTxFinish(why);
					break;
				}
			}

			if ((int32_t)(now - kissNextSlotAt) < 0)
			{
				break;
			}

			{
				uint32_t slot = ((kissSlotTimeSet ? kissSlotTime : KISS_SLOT_DEFAULT) * 10U);

				kissNextSlotAt = (now + ((slot > 0U) ? slot : 10U));
			}

			if (kissTxSlotWon() == false)
			{
				if ((now - kissTxSince) >= KISS_TX_PATIENCE_MS)
				{
					kissTxFinish("chan. busy");
				}
				break;
			}

			{
				uint16_t tail = kissQueueTail;
				uint16_t start = kissQueueNext(tail);
				int len = kissQueue[tail];
				int first = ((start + len) <= (int) KISS_QUEUE_SIZE) ? len : (int)(KISS_QUEUE_SIZE - start);

				if (aprsSendRawFrame((const uint8_t *) &kissQueue[start], first, (const uint8_t *) &kissQueue[0], (len - first)))
				{
					kissQueueDropOldest();
					kissFromPc++;
					kissTxState = KTX_SENDING;
				}
				else
				{
					kissTxFinish(aprsSendInfoFieldRefusal());
				}
			}
			break;

		case KTX_SENDING:
			if (aprsTxProgress == APRS_TX_IDLE)
			{
				kissTxAnswer = (kissHello ? "ok" : NULL);
				kissTxState = KTX_IDLE;
			}
			break;

		default:
			kissTxState = KTX_IDLE;
			break;
	}
}

// ---------------------------------------------------------------------------
// To the PC
// ---------------------------------------------------------------------------

static int kissPut(uint8_t *out, int pos, uint8_t b)
{
	if (b == KISS_FEND)
	{
		out[pos++] = KISS_FESC;
		out[pos++] = KISS_TFEND;
	}
	else if (b == KISS_FESC)
	{
		out[pos++] = KISS_FESC;
		out[pos++] = KISS_TFESC;
	}
	else
	{
		out[pos++] = b;
	}
	return pos;
}

static int kissFrame(uint8_t *out, uint8_t cmd, const uint8_t *data, int len)
{
	int pos = 0;

	out[pos++] = KISS_FEND;
	out[pos++] = cmd;
	for (int i = 0; i < len; i++)
	{
		pos = kissPut(out, pos, data[i]);
	}
	out[pos++] = KISS_FEND;
	return pos;
}

// A latitude or longitude as the settings keep it (a sign bit, 8 bits of
// degrees, 23 of fraction) as a decimal to six places: -111.987654. Integer
// arithmetic: no double is needed for this.
static int kissDegrees(char *text, int size, uint32_t fixed)
{
	// As latLongFixed32ToDouble() reads it: whole degrees above bit 23, and
	// below them the fraction in hundred-thousandths of a degree.
	uint32_t degrees = ((fixed & 0x7FFFFFFFU) >> 23);
	uint32_t part = (fixed & 0x7FFFFFU);

	degrees += (part / 100000U);
	uint32_t millionths = ((part % 100000U) * 10U);
	return snprintf(text, size, "%s%lu.%06lu", ((fixed & 0x80000000U) ? "-" : ""), (unsigned long) degrees, (unsigned long) millionths);
}

// The channel's name goes last: it may have spaces in it.
static int kissInfoText(char *text, int size)
{
	uint32_t good = 0;
	uint32_t lat;
	uint32_t lon;
	int n;

	aprsDecodeGetStats(NULL, &good, NULL, NULL, NULL);

	// bw, an FM channel's width in kHz, is what the radio's own screen calls
	// FM (25) or FMN (12.5).
	// tot (link version 19) is the radio's own time-out timer, in seconds.
	// dmrid (link version 26) is the DMR ID the radio is set up with, on FM
	// too, 0 for none; myid is another when the channel has its own.
	n = snprintf(text, size, "INFO v=%d fw=%s call=%s ssid=%u path=%s freq=%lu mode=%s heard=%lu good=%lu lost=%lu tot=%u dmrid=%lu zone=%d ch=%d",
			APRS_KISS_LINK_VERSION, EDITION_VERSION, kissInfoCall, (unsigned) kissInfoSsid, kissInfoPath,
			(unsigned long) (kissInfoFreq * 10U), ((kissInfoMode != RADIO_MODE_ANALOG) ? "DMR" : (kissInfoWide ? "FM bw=25" : "FM bw=12.5")),
			(unsigned long) aprsDecodeGetHeard(), (unsigned long) good, (unsigned long) kissLost, (unsigned) txLimitSeconds(), (unsigned long) kissRadioUserDmrId(),
			kissInfoZone, kissInfoChannel);

	// The time slot, on DMR; and the channel's number as the radio's screen
	// says it (Ch:), its place in the zone where ch is its codeplug number.
	if ((kissInfoSlot != 0) && (n < (size - 8)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " ts=%u", (unsigned) kissInfoSlot);
	}
	if ((kissInfoShown > 0) && (n < (size - 12)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " num=%d", (int) kissInfoShown);
	}

	// The colour code, on DMR: 0 to 15.
	if ((kissInfoColour >= 0) && (n < (size - 8)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " cc=%d", (int) kissInfoColour);
	}

	// The radio's own DMR ID, on DMR: a private call for this station is one to it.
	if ((kissInfoMyId != 0) && (n < (size - 16)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " myid=%lu", (unsigned long) kissInfoMyId);
	}

	// What the radio calls on DMR (link version 24): the talk group, or the
	// ID of a private call.
	if ((kissInfoTalkGroup != 0) && (n < (size - 16)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " %s=%lu", (((kissInfoTalkGroup >> 24) != 0) ? "pc" : "tg"),
				(unsigned long) (kissInfoTalkGroup & 0x00FFFFFFU));
	}

	// The squelch, on FM: 1 to 21 as the radio counts it, 0% to 100%.
	if ((kissInfoSquelch != 0) && (n < (size - 8)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " sq=%u", (unsigned) kissInfoSquelch);
	}

	// Whether the radio's sound is being sent to the PC.
	if (n < (size - 8))
	{
		n += snprintf(&text[n], (size_t)(size - n), " au=%d", (usbAudioIsOn() ? 1 : 0));
	}

	// The radio starts by itself when its DC supply comes back: said only when
	// it does.
	if (settingsIsOptionBitSet(BIT_POWER_ON_WITH_DC) && (n < (size - 8)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " dcon=1");
	}

	// The PTT latch (link version 19): said only while it is on.
	if (kissInfoLatch && (n < (size - 9)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " latch=1");
	}

	// The frequency it transmits on, when it is not the one it listens on
	// (a repeater's offset), and on FM the tones it has: absent when there
	// is none, as kissToneText() writes them otherwise.
	if ((kissInfoTx != 0) && (kissInfoTx != kissInfoFreq) && (n < (size - 16)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " tx=%lu", (unsigned long) (kissInfoTx * 10U));
	}
	// Reverse repeater is on (link version 18): freq and tx are the channel's
	// as it is stored, and the radio listens on tx and transmits on freq.
	if (kissInfoReversed && (n < (size - 8)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " rev=1");
	}
	// Talkaround is on (link version 25): the radio transmits on freq, where
	// it listens, and not on tx.
	if (kissInfoTalkaround && (n < (size - 7)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " ta=1");
	}
	if (kissInfoMode == RADIO_MODE_ANALOG)
	{
		char tone[8];

		if ((kissInfoRxTone != CODEPLUG_CSS_TONE_NONE) && (kissInfoRxTone != 0) && (n < (size - 16)))
		{
			kissToneText(kissInfoRxTone, tone);
			n += snprintf(&text[n], (size_t)(size - n), " rxtone=%s", tone);
		}
		if ((kissInfoTxTone != CODEPLUG_CSS_TONE_NONE) && (kissInfoTxTone != 0) && (n < (size - 16)))
		{
			kissToneText(kissInfoTxTone, tone);
			n += snprintf(&text[n], (size_t)(size - n), " txtone=%s", tone);
		}
		// The VFO's scan for a tone: rxtone= is the tone it is trying.
		if (kissInfoToneScan && (n < (size - 24)))
		{
			char side = kissRadioToneScanSideNow();

			// tside= (link version 21): the scan is of the input, for the
			// tone sent, or of the output, for the tone waited for.
			n += snprintf(&text[n], (size_t)(size - n), " tscan=1%s", ((side == 'i') ? " tside=in" : ((side == 'o') ? " tside=out" : "")));
		}
		// tfound= (link version 21): the tones the scans have found since the
		// radio was switched on, counted round to 255. A scan that ends with
		// this one more has found its tone; one that ends without was stopped.
		if ((kissInfoToneFound != 0) && (n < (size - 16)))
		{
			n += snprintf(&text[n], (size_t)(size - n), " tfound=%u", (unsigned) kissInfoToneFound);
		}
	}

	// Channel Watch: the channel kept, and whether the watch is on.
	if ((kissInfoWatch != 0) && (n < (size - 24)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " watch=%d watchon=%d", (int) ((kissInfoWatch > 0) ? kissInfoWatch : -kissInfoWatch), ((kissInfoWatch > 0) ? 1 : 0));
		if ((kissInfoWatchScan != 0) && (n < (size - 12)))
		{
			n += snprintf(&text[n], (size_t)(size - n), " watchscan=%u", (unsigned) kissInfoWatchScan);
		}

		// Why a scan would not start, a word with _ for spaces ("menu_open").
		if ((kissInfoWatchScan != 0) && (kissInfoWatchWhy != NULL) && (n < (size - 34)))
		{
			n += snprintf(&text[n], (size_t)(size - n), " watchwhy=");
			for (const char *c = kissInfoWatchWhy; (*c != 0) && (n < (size - 2)); c++)
			{
				text[n++] = (char) ((*c == ' ') ? '_' : *c);
			}
			text[n] = 0;
		}
	}

	if (kissRadioLocation(&lat, &lon) && (n < (size - 40)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " lat=");
		n += kissDegrees(&text[n], (size - n), lat);
		n += snprintf(&text[n], (size_t)(size - n), " lon=");
		n += kissDegrees(&text[n], (size - n), lon);
	}

	if (n < (size - 24))
	{
		n += snprintf(&text[n], (size_t)(size - n), " name=%s", kissInfoName);
	}
	return n;
}

// The next line of the list being sent, from *cursor (a copy: the list moves
// on only once the line has gone). *ended when this is the closing line.
static void kissListText(char *text, int size, int *cursor, bool *ended)
{
	*ended = false;

	if (kissListWhat == LIST_ZONES)
	{
		char name[KISS_RADIO_NAME_SIZE];

		// Asked for one channel's zones: the others are passed over.
		while ((kissListZone > 0) && (*cursor < kissRadioZoneCount()) && (kissRadioZoneHolds(*cursor, kissListZone) == false))
		{
			(*cursor)++;
		}

		if ((*cursor < kissRadioZoneCount()) && kissRadioZoneName(*cursor, name))
		{
			snprintf(text, size, "ZONE n=%d name=%s", *cursor, name);
			(*cursor)++;
			return;
		}
		snprintf(text, size, "ZONES done n=%d", kissListCount);
	}
	else if (kissListWhat == LIST_TGLISTS)
	{
		char name[KISS_RADIO_NAME_SIZE];
		int list = (*cursor >> 6); // the list being sent, 0 before the first
		int step = (*cursor & 63); // 0 its own line next, then 1 for its first member

		// Each list, then a line for each of its talk groups (link version
		// 11), with how many channels use it: the PC edits a channel's talk
		// groups through its list.
		if ((list >= 1) && (step >= 1))
		{
			uint32_t tg;

			if (kissRadioTgListMember(list, (step - 1), &tg, name))
			{
				snprintf(text, size, "TGMEMBER n=%d tg=%lu name=%s", list, (unsigned long) tg, name);
				*cursor = ((list << 6) | (step + 1));
				return;
			}
		}
		while (list < KISS_RADIO_TG_LISTS)
		{
			list++;
			if (kissRadioTgListName(list, name))
			{
				snprintf(text, size, "TGLIST n=%d used=%d name=%s", list, kissRadioTgListUsers(list), name);
				*cursor = ((list << 6) | 1);
				return;
			}
		}
		snprintf(text, size, "TGLISTS done n=%d", kissListCount);
	}
	else
	{
		kissRadioChannel_t ch;
		int number = kissRadioChannelAt(kissListZone, cursor, &ch);

		if (number != 0)
		{
			char rxTone[8];
			char txTone[8];
			char power[8];
			char details[48];

			// What the window that edits it needs (link version 10): the
			// tones, as TUNE and EDITCH take them, or the DMR settings.
			if (ch.fm)
			{
				kissToneText(ch.rxTone, rxTone);
				kissToneText(ch.txTone, txTone);
				snprintf(details, sizeof(details), "rxtone=%s txtone=%s", rxTone, txTone);
			}
			else
			{
				snprintf(details, sizeof(details), "cc=%u ts=%u tg=%lu list=%u", ch.cc, ch.slot, (unsigned long) ch.tg, ch.tgList);
			}
			kissPowerText(ch.power, power); // link version 12
			snprintf(text, size, "CHANNEL zone=%d n=%d ch=%d rx=%lu tx=%lu mode=%s aprs=%d rxonly=%d skip=%d pw=%s %s name=%s",
					kissListZone, (kissListCount + 1), number, (unsigned long)(ch.rxFreq * 10U), (unsigned long)(ch.txFreq * 10U),
					((ch.fm == false) ? "DMR" : (ch.wide ? "FM bw=25" : "FM bw=12.5")), (ch.aprs ? 1 : 0), (ch.rxOnly ? 1 : 0), (ch.skip ? 1 : 0), power, details, ch.name);
			return;
		}
		snprintf(text, size, "CHANNELS done zone=%d n=%d", kissListZone, kissListCount);
	}
	*ended = true;
}

// Looks at the radio's lights and meter, and decides whether the companion is
// due a STAT. The meter is the strongest reading since the last STAT, so that
// a packet half a second long shows at its full strength; the last reading is
// compared as well, so that a signal that has gone is not held for a second.
static void kissStatSample(uint32_t now)
{
	uint32_t since = (now - kissStatSentAt);
	int dBm;
	int power;

	kissStatSampleAt = now;
	kissRadioMeter(&kissStatRx, &kissStatTx, &dBm, &power);
	// A transmission on a satellite does not use up the hold: the PC sends
	// no TRACK while the radio transmits, and Channel Watch is not to take
	// the radio away in the moment after a long over.
	if (kissStatTx && aprsKissIsTracked())
	{
		kissTrackedAt = now;
	}
	kissStatPower = power;
	kissStatScan = (uint8_t) (kissRadioScanState() | ((kissRadioScanDirection() < 0) ? KISS_STAT_SCAN_DOWN : 0U));
	kissStatXband = (uint8_t) crossbandState();
	kissStatDecode = (uint8_t) decodeListenState();
	kissStatDbmNow = (int16_t) dBm;
	kissMeterNote(now, dBm);
	if ((kissStatDbmHeld == false) || (dBm > kissStatDbm))
	{
		kissStatDbm = (int16_t) dBm;
		kissStatDbmHeld = true;
	}

	if (kissStatSentAny == false)
	{
		kissStatPending = true;
	}
	else if ((kissStatRx != kissStatSentRx) || (kissStatTx != kissStatSentTx) || (kissStatPower != kissStatSentPower) || (kissStatScan != kissStatSentScan) || (kissStatXband != kissStatSentXband) || (kissStatDecode != kissStatSentDecode))
	{
		kissStatPending = (kissStatPending || (since >= KISS_STAT_CHANGE_MS));
	}
	else if (aprsTxProgress == APRS_TX_IDLE)
	{
		// Not while a packet of the radio's own goes out: nothing moves then,
		// and the PC was told the red light is on when it began.
		kissStatPending = (kissStatPending || (since >= KISS_STAT_REFRESH_MS) ||
				((since >= KISS_STAT_METER_MS) && ((kissStatDbm != kissStatSentDbm) || (kissStatDbmNow != kissStatSentDbm))));
	}
}

// A name in 32 bits, to see that it has changed without keeping it.
static uint32_t kissNameHash(const char *text)
{
	uint32_t h = 2166136261U; // FNV-1a

	while (*text != 0)
	{
		h = ((h ^ (uint8_t) *text++) * 16777619U);
	}
	return h;
}

// Who is talking now, as the companion is to be told: 1, a talker, in *call and
// name; 0, nobody; -1, nobody for less than KISS_CALL_HOLD_MS after a talker
// the companion was told of, which stands until then. In that moment the DMR
// code has a new ID that the Last Heard list has not taken yet, and a change
// of talker is a new CALL with no CALL end between.
static int kissCallNow(uint32_t now, kissCall_t *call, char *name)
{
	int slot = 0;

	memset(call, 0, sizeof(*call));
	name[0] = 0;
	if (kissRadioDmrTalker(&call->id, &call->to, &call->pc, &slot, name))
	{
		call->up = true;
		call->slot = (uint8_t) slot;
		call->name = kissNameHash(name);
		kissCallUpAt = now;
		return 1;
	}
	name[0] = 0;
	return ((kissCallTold.up && ((now - kissCallUpAt) < KISS_CALL_HOLD_MS)) ? -1 : 0);
}

static bool kissCallDiffers(const kissCall_t *a, const kissCall_t *b)
{
	return ((a->up != b->up) ||
			(a->up && ((a->id != b->id) || (a->to != b->to) || (a->pc != b->pc) || (a->slot != b->slot) || (a->name != b->name))));
}

// Looked at with the lights, every 25ms: is the companion due a CALL.
static void kissCallSample(uint32_t now)
{
	kissCall_t call;
	char name[KISS_RADIO_TALKER_NAME_SIZE];
	bool due;

	if (kissCallNow(now, &call, name) < 0)
	{
		return; // as it was told, for a moment more
	}

	due = kissCallDiffers(&call, &kissCallTold);
	if (due && call.up && (kissCallPending == false) && (kissInfoPending == false) && kissInfoChanged())
	{
		// A scan or Channel Watch has just brought the radio here, and the
		// look once a second has not seen it yet: the channel first, so that
		// the call is listed under it.
		kissInfoSnapshot();
	}
	kissCallPending = due;
}

// The CALL due, as text, and in *call what it tells; 0 when none is due after
// all: who is talking has gone back to what was told, or has only just gone.
static int kissCallText(uint32_t now, char *text, int size, kissCall_t *call)
{
	char name[KISS_RADIO_TALKER_NAME_SIZE];
	int n;

	if (kissCallNow(now, call, name) < 0)
	{
		return 0; // still pending: told when the moment has passed
	}
	if (kissCallDiffers(call, &kissCallTold) == false)
	{
		kissCallPending = false;
		return 0;
	}
	if (call->up == false)
	{
		return snprintf(text, (size_t) size, "CALL end");
	}

	n = snprintf(text, (size_t) size, "CALL id=%lu %s=%lu ts=%u", (unsigned long) call->id, (call->pc ? "pc" : "tg"), (unsigned long) call->to, (unsigned) call->slot);
	if ((name[0] != 0) && (n < (size - 8)))
	{
		n += snprintf(&text[n], (size_t)(size - n), " name=%s", name); // last: it may have spaces in it
	}
	return n;
}

// CODE (link version 27): DTMF or Morse the radio decoded (heardCodes.h). age
// is how long ago it began, in milliseconds, so that the PC's clock dates it
// and the radio's need not be set. Spaces in the text go as underscores, which
// neither decoder gives; the channel's name goes last, as everywhere.
static int kissCodeText(uint32_t now, const heardCode_t *code, char *text, int size)
{
	char heard[HEARD_CODES_TEXT_SIZE];
	int i = 0;

	for (; (code->text[i] != 0) && (i < (HEARD_CODES_TEXT_SIZE - 1)); i++)
	{
		heard[i] = ((code->text[i] == ' ') ? '_' : code->text[i]);
	}
	heard[i] = 0;
	return snprintf(text, (size_t) size, "CODE kind=%s age=%lu s=%d freq=%lu zone=%d ch=%d text=%s name=%s", ((code->kind == HEARD_CODE_MORSE) ? "morse" : "dtmf"),
			(unsigned long) (now - code->startedAt), (int) code->dBm, (unsigned long) (code->rxFreq * 10U), (int) code->zone, (int) code->channel, heard, code->name);
}

typedef enum
{
	OUT_NOTHING = 0,
	OUT_TX_ANSWER,
	OUT_DMR_ANSWER,
	OUT_ANSWER,
	OUT_PTT_ENDED,
	OUT_PTT_DONE,
	OUT_SWEEP_ENDED,
	OUT_XBAND_ENDED,
	OUT_DECODE_ENDED,
	OUT_INFO,
	OUT_CALL,
	OUT_CODE,
	OUT_DMR_DATA,
	OUT_PACKET,
	OUT_AUDIO,
	OUT_SWEEP,
	OUT_STAT,
	OUT_LIST
} kissOut_t;

static void kissUsbOut(uint32_t now)
{
	uint8_t *out = (uint8_t *) usbComSendBuf; // free between requests: CDC_Transmit_FS() copies it before returning
	kissOut_t what = OUT_NOTHING;
	char text[352]; // the longest is INFO
	int len = 0;
	int listCursor = kissListCursor;
	bool listEnded = false;
	int sweepLen = 0;
	int callLen = 0;
	int dmrLen = 0;
	kissCall_t call;
	uint8_t result;

	memset(&call, 0, sizeof(call));

	if (kissHello && (kissTxAnswer != NULL))
	{
		what = OUT_TX_ANSWER;
		snprintf(text, sizeof(text), "TX %s%s", ((strcmp(kissTxAnswer, "ok") == 0) ? "" : "no "), kissTxAnswer);
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else if (kissHello && dmrDataPeekAnswer(text, (int) sizeof(text)))
	{
		what = OUT_DMR_ANSWER;
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else if (kissHello && (kissAnswer != NULL))
	{
		what = OUT_ANSWER;
		snprintf(text, sizeof(text), "%s %s%s", kissAnswerTo, ((strcmp(kissAnswer, "ok") == 0) ? "" : "no "), kissAnswer);
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else if (kissHello && (kissPttEnded != NULL))
	{
		what = OUT_PTT_ENDED;
		snprintf(text, sizeof(text), "PTT end %s", kissPttEnded);
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else if (kissHello && kissPttDonePending)
	{
		what = OUT_PTT_DONE;
		snprintf(text, sizeof(text), "PTT done frames=%lu lost=%lu missed=%lu gaps=%lu skips=%lu khz=%u",
				(unsigned long) kissPttDone.frames, (unsigned long) kissPttDone.lost, (unsigned long) kissPttDone.missed,
				(unsigned long) kissPttDone.gaps, (unsigned long) kissPttDone.skips, (unsigned) kissPttDone.khz);
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else if (kissHello && (kissSweepEnded != NULL))
	{
		what = OUT_SWEEP_ENDED;
		snprintf(text, sizeof(text), "SWEEP end %s", kissSweepEnded);
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else if (kissHello && (kissXbandEnded != NULL))
	{
		what = OUT_XBAND_ENDED;
		snprintf(text, sizeof(text), "XBAND end %s", kissXbandEnded);
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else if (kissHello && (kissDecodeEnded != NULL))
	{
		what = OUT_DECODE_ENDED;
		snprintf(text, sizeof(text), "DECODE end %s", kissDecodeEnded);
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else if (kissHello && kissInfoPending)
	{
		what = OUT_INFO;
		kissInfoText(text, sizeof(text));
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else if (kissHello && kissCallPending && ((callLen = kissCallText(now, text, (int) sizeof(text), &call)) > 0))
	{
		what = OUT_CALL;
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, callLen);
	}
	else if (kissHello && (heardCodesPeek() != NULL))
	{
		what = OUT_CODE;
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, kissCodeText(now, heardCodesPeek(), text, (int) sizeof(text)));
	}
	else if (kissHello && ((dmrLen = dmrDataPeekFrame((uint8_t *) text, (int) sizeof(text))) > 0))
	{
		// DMR data bursts heard, as many as fit: before packets and sound.
		what = OUT_DMR_DATA;
		len = kissFrame(out, KISS_CMD_DMR_HEARD, (const uint8_t *) text, dmrLen);
	}
	else if (kissHeldLen > 0)
	{
		what = OUT_PACKET;
		if (kissHello && (kissHeldDbm != KISS_DBM_NONE))
		{
			// Its strength first, in the same write, so that the two cannot be
			// parted. Other programs (the setting's link) get the packet alone.
			snprintf(text, sizeof(text), "SIG s=%d", (int) kissHeldDbm);
			len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
		}
		len += kissFrame(&out[len], KISS_CMD_DATA, kissHeld, kissHeldLen);
	}
	else if (kissHello && (kissStatCpsQuiet == false) && (usbAudioPeek((uint8_t *) text) > 0))
	{
		// A frame of the radio's sound, the oldest waiting. It stays the
		// oldest until it has gone.
		what = OUT_AUDIO;
		len = kissFrame(out, KISS_CMD_AUDIO, (const uint8_t *) text, (int) USB_AUDIO_FRAME_SIZE);
	}
	else if (kissHello && (kissStatCpsQuiet == false) && ((sweepLen = bandScanPeekFrame((uint8_t *) text)) > 0))
	{
		// Readings of the band scan, as many as are waiting.
		what = OUT_SWEEP;
		len = kissFrame(out, KISS_CMD_SWEEP, (const uint8_t *) text, sweepLen);
	}
	else if (kissHello && kissStatPending && (kissStatCpsQuiet == false))
	{
		what = OUT_STAT;
		// dir=-1 (link version 18): the scan goes downwards; not said while it goes up.
		// t= (link version 20): the temperature in tenths of a degree Celsius,
		// as it is when the STAT goes; a change of it alone sends none, the
		// STAT of every second carries it.
		// dec= (link version 29): what Decode Channel is doing (decodeListen.h);
		// not said while it is off.
		// xb= (link version 28): what the crossband is doing (crossband.h); not
		// said while it is off.
		char xband[8] = "";
		char decode[8] = "";

		if (kissStatDecode != DECODE_LISTEN_OFF)
		{
			snprintf(decode, sizeof(decode), " dec=%u", (unsigned) kissStatDecode);
		}

		if (kissStatXband != CROSSBAND_OFF)
		{
			snprintf(xband, sizeof(xband), " xb=%u", (unsigned) kissStatXband);
		}
		snprintf(text, sizeof(text), "STAT rx=%d tx=%d s=%d pw=%ld scan=%d%s%s%s t=%d", (kissStatRx ? 1 : 0), (kissStatTx ? 1 : 0), (int) kissStatDbm, (long) kissStatPower,
				(int) (kissStatScan & ~KISS_STAT_SCAN_DOWN), (((kissStatScan & KISS_STAT_SCAN_DOWN) != 0) ? " dir=-1" : ""), xband, decode, kissRadioTemperature());
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else if (kissHello && (kissListWhat != LIST_NONE))
	{
		what = OUT_LIST;
		kissListText(text, sizeof(text), &listCursor, &listEnded);
		len = kissFrame(out, KISS_CMD_COMPANION, (const uint8_t *) text, strlen(text));
	}
	else
	{
		// Nobody to tell: the setting's link, or a session that has ended.
		kissTxAnswer = NULL;
		kissAnswer = NULL;
		kissPttEnded = NULL;
		kissPttDonePending = false;
		kissSweepEnded = NULL;
		kissXbandEnded = NULL;
		kissListWhat = LIST_NONE;
		kissUsbWaiting = false;
		return;
	}

	result = CDC_Transmit_FS(out, (uint16_t) len);

	if ((result == USBD_BUSY) && (kissUsbWaiting == false))
	{
		kissUsbWaiting = true;
		kissUsbWaitingSince = now;
		return;
	}

	if ((result == USBD_BUSY) && ((now - kissUsbWaitingSince) < KISS_USB_PATIENCE_MS))
	{
		return;
	}

	// Sent, or dropped: the PC is not reading, or there is no PC.
	kissUsbWaiting = false;
	switch (what)
	{
		case OUT_TX_ANSWER:
			kissTxAnswer = NULL;
			break;

		case OUT_ANSWER:
			kissAnswer = NULL;
			break;

		case OUT_DMR_ANSWER:
			dmrDataAnswerTaken();
			break;

		case OUT_PTT_ENDED:
			kissPttEnded = NULL;
			break;

		case OUT_PTT_DONE:
			kissPttDonePending = false;
			break;

		case OUT_SWEEP_ENDED:
			kissSweepEnded = NULL;
			break;

		case OUT_XBAND_ENDED:
			kissXbandEnded = NULL;
			break;

		case OUT_DECODE_ENDED:
			kissDecodeEnded = NULL;
			break;

		case OUT_SWEEP:
			bandScanFrameTaken(); // gone, or given up: the next readings are newer
			break;

		case OUT_DMR_DATA:
			dmrDataFrameTaken(); // gone, or given up: the numbers tell the PC what it missed
			break;

		case OUT_INFO:
			kissInfoPending = false;
			break;

		case OUT_CALL:
			kissCallPending = false;
			if (result == USBD_OK)
			{
				kissCallTold = call;
			}
			// Not collected: the next look finds a CALL still due, and it
			// tells who is talking then.
			break;

		case OUT_CODE:
			if (result == USBD_OK)
			{
				heardCodesTaken(); // not collected: it waits for the next time
			}
			break;

		case OUT_STAT:
			kissStatPending = false;
			kissStatSentAny = true;
			kissStatSentRx = kissStatRx;
			kissStatSentTx = kissStatTx;
			kissStatSentPower = kissStatPower;
			kissStatSentScan = kissStatScan;
			kissStatSentXband = kissStatXband;
			kissStatSentDecode = kissStatDecode;
			kissStatSentDbm = kissStatDbm;
			kissStatSentAt = now;
			kissStatDbmHeld = false; // the meter's strongest reading is taken afresh
			break;

		case OUT_LIST:
			if ((result != USBD_OK) || listEnded)
			{
				kissListWhat = LIST_NONE; // done, or given up: a list with a gap in it is no use
			}
			else
			{
				kissListCursor = listCursor;
				kissListCount++;
			}
			break;

		case OUT_AUDIO:
			if (result == USBD_OK)
			{
				usbAudioTaken();
			}
			else
			{
				usbAudioFlush(); // the PC is not collecting: what is waiting is old by now
			}
			break;

		case OUT_PACKET:
			kissHeldLen = 0;
			if (result == USBD_OK)
			{
				kissToPc++;
			}
			else
			{
				kissLost++;
			}
			break;

		default:
			break;
	}
}

// ---------------------------------------------------------------------------

void aprsKissTick(void)
{
	uint32_t now = ticksGetMillis();
	bool linkOn;

	// A frame left unfinished is thrown away, so that it cannot swallow the
	// CPS's next request.
	if (kissRxPackets != kissRxSeen)
	{
		kissRxSeen = kissRxPackets;
		kissRxSeenAt = now;
	}
	else if ((kissRxState != RX_IDLE) && ((now - kissRxSeenAt) >= KISS_RX_STALE_MS))
	{
		__disable_irq();
		if (kissRxPackets == kissRxSeen)
		{
			kissRxState = RX_IDLE;
		}
		__enable_irq();
	}

	if (kissCtlReady)
	{
		kissHandleCompanionMessage(now);
	}

	if (kissByeWaiting)
	{
		// It came behind a message that had not been read: that one first.
		kissByeWaiting = false;
		if (kissHello)
		{
			kissBye();
		}
	}

	if (kissHello && ((now - kissHelloAt) >= KISS_HELLO_LIFE_MS))
	{
		kissHello = false;
		kissInfoPending = false;
		kissStatPending = false;
		kissCallPending = false;
		kissListWhat = LIST_NONE;
	}

	if (kissCpsPaused && ((now - kissCpsAt) >= KISS_CPS_QUIET_MS))
	{
		kissCpsPaused = false;
	}

	if (kissStatCpsQuiet && ((now - kissCpsAt) >= KISS_STAT_CPS_QUIET_MS))
	{
		kissStatCpsQuiet = false;
	}

	// The radio's sound goes to the program that asked for it and to nobody
	// else: it ends with the session, however that ended (BYE, no HELLO for 35
	// seconds, the CPS, hotspot mode). While the CPS is being answered none is
	// sent, and what would have been is not kept for later. Nor is what
	// waited while the main loop was somewhere else: the radio's own beacon
	// waits up to two seconds for a clear channel without coming back here
	// (aprs.c), a setting saved to flash takes a while too, and the four
	// frames that were waiting when it left are that old when it returns.
	if ((kissHello == false) || (settingsUsbMode == USB_MODE_HOTSPOT))
	{
		usbAudioSetOn(false);
	}
	else if (kissStatCpsQuiet || ((now - kissTickAt) >= KISS_AUDIO_AWAY_MS))
	{
		usbAudioFlush();
	}
	kissTickAt = now;

	linkOn = aprsKissLinkIsOn();
	if (linkOn == false)
	{
		kissHeldLen = 0;
	}

	// The PC's transmission, which ends with the session however that ended:
	// nobody is left to let go of the key.
	pcTxTick(now, (kissHello && (settingsUsbMode != USB_MODE_HOTSPOT)));
	if (kissPttEnded == NULL)
	{
		kissPttEnded = pcTxTakeEnded();
	}
	if ((kissPttDonePending == false) && pcTxTakeReport(&kissPttDone))
	{
		kissPttDonePending = kissHello; // told only to a companion still there
	}

	// The band scan is for the program that asked for it, and ends with its
	// session however that ended. What the radio ended by itself is told.
	if ((kissHello == false) || (settingsUsbMode == USB_MODE_HOTSPOT))
	{
		bandScanStop(NULL);
		crossbandStop(NULL); // and so is the crossband: a transmitter that keys itself is not left without a hand on it
	}
	if (kissSweepEnded == NULL)
	{
		kissSweepEnded = bandScanTakeEnded();
	}
	if ((kissHello == false) || (settingsUsbMode == USB_MODE_HOTSPOT))
	{
		decodeListenStop(NULL); // the radio is not left with its filters open
	}
	if (kissDecodeEnded == NULL)
	{
		kissDecodeEnded = decodeListenTakeEnded();
	}
	if (kissXbandEnded == NULL)
	{
		kissXbandEnded = crossbandTakeEnded();
	}

	kissTxTick(now, linkOn);

	// DMR data bursts, heard and to send: the companion's session only.
	dmrDataTick(now, (kissHello && (settingsUsbMode != USB_MODE_HOTSPOT)));

	// INFO again when the channel, the mode, the width or the squelch changes: by the knob,
	// the zone list, or two channels on one frequency. Looked at once a second;
	// four times a second while the radio scans, so that the PC shows the
	// channels going by; and at once when the scan stops on a channel, moves on
	// or ends, because the channel it has stopped on is the one to read.
	if (kissHello)
	{
		uint8_t scan = (uint8_t) kissRadioScanState();

		if ((scan != kissScanSeen) || ((now - kissInfoCheckAt) >= ((scan != KISS_SCAN_OFF) ? KISS_INFO_SCAN_MS : KISS_INFO_CHECK_MS)))
		{
			kissScanSeen = scan;
			kissInfoCheckAt = now;
			if (kissInfoChanged())
			{
				kissInfoSnapshot();
			}
		}
	}

	// The lights and the meter, for the companion's display.
	if (kissHello && ((now - kissStatSampleAt) >= KISS_STAT_SAMPLE_MS))
	{
		kissStatSample(now);
		kissCallSample(now); // who is talking on DMR
	}

	if (settingsUsbMode != USB_MODE_HOTSPOT)
	{
		kissUsbOut(now);
	}
}
