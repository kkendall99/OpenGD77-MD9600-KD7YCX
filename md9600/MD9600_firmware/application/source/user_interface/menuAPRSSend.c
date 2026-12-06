/*
 * Copyright (C) 2026 TA8BMO
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * MD-9600 port of the APRS message, WhatsApp and e-mail composers. What is sent,
 * and the way the keys work, are TA8BMO's (uiTxScreen.c in the MD-UV380
 * firmware); the screens are redone for a 128x64 mono display.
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
// Sending over APRS, on the MD-9600: a message to a station, a WhatsApp message
// (through the WTSAPP gateway) and an e-mail (through EMAIL-2).
//
// These are three pages of the APRS log (menuAPRSLog.c), which opens them with
// aprsSendPageOpen() and hands them every pass with aprsSendPageHandle(). On
// the MD-UV380 each is a screen of its own; here every entry in the menu
// tables costs main RAM, so they are pages.
//
// Reached with * (P4 on the front panel) from the APRS log. If the highlighted
// packet was a message to this station, its sender goes in as the addressee,
// so replying is one key. * again goes on to WhatsApp, then e-mail, then back
// to the message.
//
// Every page has two fields: who it goes to, and what it says.
//
//   Up / Down, knob      the other field
//   microphone keypad    types, as on a telephone: 2 is a, b, c, 2, A, B, C.
//                        A letter is taken after a second, by the next key,
//                        or at once with #. In a callsign the 1 key is 1 and
//                        then the dash; in a WhatsApp number, twice at the
//                        start is the plus sign
//   Back / A             deletes one character. With both fields empty it
//                        goes back to the APRS log
//   A held               wipes both fields. (Back held on the front panel never
//                        gets here: the main loop takes it, in every menu, to
//                        go straight to the channel screen. What was typed is
//                        kept.)
//   Ent / green          sends
//   P1 / D               (message page) adds the GPS position to the text
//
// The frame is built and sent by aprsSendInfoField() in aprs.c, which uses the
// beacon's encoder and transmit path. Nothing here touches the radio.
//
// The 6x8 font gives 21 characters a line: an inverse header, then six lines.
// The first column of a field's lines is kept for the marker that shows which
// field the keys type into, which leaves 20 for the text.
// ---------------------------------------------------------------------------
#include <string.h>
#include "functions/aprs.h"
#include "functions/aprsDecode.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "io/keyboard.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "interfaces/gps.h" // after uiUtilities.h, which has the time type it uses

#define SEND_LINE_CHARS     21
#define SEND_FIELD_CHARS    20  // one line of a field: the first column is the marker
#define SEND_ROW_HEIGHT     9
#define SEND_BODY_Y         11  // first line under the header
#define SEND_STATUS_ROW     5

// APRS allows 67 characters of message text after the addressee. Everything a
// page sends has to fit in that, whatever it puts in front of or after the
// text that was typed.
#define SEND_APRS_TEXT_MAX  67

#define MSG_CALL_MAX        9   // BASECALL-SS
#define MSG_TEXT_MAX        60
#define MSG_POSITION_LEN    19  // " 89.9999N 179.9999W", the longest it gets

#define WA_NUM_MAX          16  // a plus sign and the fifteen digits E.164 allows
#define WA_TEXT_MAX         (SEND_APRS_TEXT_MAX - 18) // "@+", fifteen digits and a space go in front

#define EMAIL_ADDR_MAX      40
#define EMAIL_TEXT_MAX      50

typedef enum
{
	SEND_PAGE_MESSAGE = 0,
	SEND_PAGE_WHATSAPP,
	SEND_PAGE_EMAIL,
	SEND_PAGE_COUNT
} sendPage_t;

// What the bottom line says.
typedef enum
{
	SEND_STATUS_KEYS = 0, // nothing to report: what the keys do
	SEND_STATUS_SENDING,
	SEND_STATUS_SENT,
	SEND_STATUS_REFUSED,  // aprsSendInfoField() sent nothing, and knows why
	SEND_STATUS_NOTE      // something this screen has to say
} sendStatus_t;

// What has been typed is kept until the radio is switched off, as on the
// MD-UV380: leaving a page, or pressing PTT in the middle of one, loses nothing.
static char msgTo[MSG_CALL_MAX + 1] = "";
static char msgText[MSG_TEXT_MAX + 1] = "";
static char waNum[WA_NUM_MAX + 1] = "";
static char waText[WA_TEXT_MAX + 1] = "";
static char emailAddr[EMAIL_ADDR_MAX + 1] = "";
static char emailText[EMAIL_TEXT_MAX + 1] = "";

static uint8_t     sendPage = SEND_PAGE_MESSAGE;
static bool        sendOnText = false;       // the field the keys type into: false = who to, true = the text
static bool        sendWithPosition = false; // message page: the GPS position goes after the text
static uint8_t     sendCount[SEND_PAGE_COUNT] = { 0, 0, 0 }; // sent since power-on
static uint8_t     sendMsgCount = 0;         // one count for all three pages, so two sent close together never share a number
static uint8_t     sendStatus = SEND_STATUS_KEYS;
static const char *sendNote = NULL;

// Everything above starts as zero on purpose. A variable that starts as
// anything else is stored in the image after the codec area, and makes the
// .bin longer than the 769,804 bytes every release so far has been.

// The number a message carries, 1 to 99 and round again.
static int sendMsgId(void)
{
	return ((int) sendMsgCount + 1);
}

// Set while a key is being handled, when the main loop must not beep for it.
//
// After a screen has seen a key the main loop plays the key beep, and that
// does two kinds of harm here. It replaces a beep this page has just started
// for the same key, so a refusal would sound like any other key. And on this
// radio a beep is samples written to the C6000 over SPI, the same link the
// transmit interrupt sets the tone of every bit through: a beep while a packet
// goes out costs the packet bits. The main loop beeps only for an event that
// still has its key, so aprsSendPageHandle() takes the key out.
static bool sendQuietKey = false;

// A beep of this page's own, in place of the key's.
static void sendBeep(const int16_t *melody)
{
	soundSetMelody(melody);
	sendQuietKey = true;
}

static char *sendFieldText(bool text)
{
	switch (sendPage)
	{
		case SEND_PAGE_WHATSAPP:
			return (text ? waText : waNum);
		case SEND_PAGE_EMAIL:
			return (text ? emailText : emailAddr);
		default:
			return (text ? msgText : msgTo);
	}
}

// How much can be typed into a field of the page on show.
static int sendFieldMax(bool text)
{
	int room;

	switch (sendPage)
	{
		case SEND_PAGE_WHATSAPP:
			return (text ? WA_TEXT_MAX : WA_NUM_MAX);

		case SEND_PAGE_EMAIL:
			if (text == false)
			{
				return EMAIL_ADDR_MAX;
			}
			// The address and a space go in front of the text, so a long address
			// leaves less room for it.
			room = (SEND_APRS_TEXT_MAX - ((int) strlen(emailAddr) + 1));
			return ((room > EMAIL_TEXT_MAX) ? EMAIL_TEXT_MAX : ((room < 0) ? 0 : room));

		default:
			if (text == false)
			{
				return MSG_CALL_MAX;
			}
			// The position, when it is added, goes after the text.
			return (sendWithPosition ? (SEND_APRS_TEXT_MAX - MSG_POSITION_LEN) : MSG_TEXT_MAX);
	}
}

// Chooses the field the keys type into. The keypad gives letters everywhere
// except in the WhatsApp number, which is digits: with multi-tap on, a digit
// key there would turn into a letter.
static void sendSetField(bool text)
{
	sendOnText = text;
	keypadAlphaEnable = (text || (sendPage != SEND_PAGE_WHATSAPP));
}

// A character as the field being typed into keeps it. Callsigns are upper
// case, and the addressee has to match exactly for the far station to see the
// message. The only other character a callsign has is the dash of its SSID,
// which the keypad has sixth on the 1 key; its second, the full stop, is no
// use here, so that gives the dash instead: 1 twice.
static char sendFold(char c)
{
	if ((sendPage == SEND_PAGE_MESSAGE) && (sendOnText == false))
	{
		if ((c >= 'a') && (c <= 'z'))
		{
			c -= 32;
		}
		else if (c == '.')
		{
			c = '-';
		}
	}

	return c;
}

// A live GPS fix, if the receiver is there and switched on.
static bool sendPositionIsAvailable(void)
{
#if defined(HAS_GPS)
	return ((nonVolatileSettings.gps > GPS_MODE_OFF) && ((gpsData.Status & GPS_STATUS_HAS_FIX) == GPS_STATUS_HAS_FIX));
#else
	return false;
#endif
}

// The position as readable degrees, to go after the text, or nothing.
//
// An APRS message has no place for coordinates - that is what a position
// report is for - so they go in the text, where the person reading it can see
// them. Integer arithmetic, because this build's printf has no floating point.
static void sendPositionText(char *out, size_t size)
{
	out[0] = 0;

#if defined(HAS_GPS)
	if (sendWithPosition && sendPositionIsAvailable())
	{
		double lat = gpsData.LatitudeHiRes;
		double lon = gpsData.LongitudeHiRes;
		char latHemi = ((lat < 0.0) ? 'S' : 'N');
		char lonHemi = ((lon < 0.0) ? 'W' : 'E');
		uint32_t latFixed, lonFixed; // ten-thousandths of a degree, rounded

		if (lat < 0.0)
		{
			lat = -lat;
		}
		if (lon < 0.0)
		{
			lon = -lon;
		}

		latFixed = (uint32_t)((lat * 10000.0) + 0.5);
		lonFixed = (uint32_t)((lon * 10000.0) + 0.5);

		snprintf(out, size, " %u.%04u%c %u.%04u%c", (unsigned int)(latFixed / 10000U), (unsigned int)(latFixed % 10000U), latHemi,
				(unsigned int)(lonFixed / 10000U), (unsigned int)(lonFixed % 10000U), lonHemi);
	}
#endif
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

static void sendDrawLine(int row, const char *text)
{
	char cut[SEND_LINE_CHARS + 1];

	snprintf(cut, sizeof(cut), "%s", text); // never past the right-hand edge
	displayPrintAt(1, (SEND_BODY_Y + (row * SEND_ROW_HEIGHT)), cut, FONT_SIZE_1);
}

// The header: the page's name, and how much of the text's room is used.
static void sendDrawHeader(const char *title)
{
	char counter[12];
	char buf[SEND_LINE_CHARS + 1];

	snprintf(counter, sizeof(counter), "%d/%d", (int) strlen(sendFieldText(true)), sendFieldMax(true));
	snprintf(buf, sizeof(buf), "%-*s%s", (SEND_LINE_CHARS - (int) strlen(counter)), title, counter);

	displayFillRect(0, 0, DISPLAY_SIZE_X, 9, false);
	displayPrintCore(1, 1, buf, FONT_SIZE_1, TEXT_ALIGN_LEFT, true);
}

// One field: its label and what has been typed, over the lines it has.
//
// The field being typed into has a marker in the first column and, after the
// text, either the character the key is on at the moment or a cursor. Multi-tap
// cannot be used without the first: the operator has to see which letter the
// key has reached before it is taken.
static void sendDrawField(bool text, int firstRow, int rows, const char *label, const char *placeholder, char preview)
{
	char shown[SEND_APRS_TEXT_MAX + 8];
	char line[SEND_LINE_CHARS + 1];
	const char *value = sendFieldText(text);
	bool focused = (sendOnText == text);
	bool room = ((int) strlen(value) < sendFieldMax(text));
	int len;

	if ((focused == false) || (room == false))
	{
		preview = 0;
	}

	if ((value[0] == 0) && (label[0] == 0) && (preview == 0))
	{
		len = snprintf(shown, sizeof(shown), "%s", placeholder); // says what goes here
	}
	else
	{
		len = snprintf(shown, sizeof(shown), "%s%s", label, value);

		if (preview != 0)
		{
			shown[len++] = sendFold(preview);
		}
		else if (focused && room)
		{
			shown[len++] = '_';
		}
		shown[len] = 0;
	}

	for (int r = 0; r < rows; r++)
	{
		int pos = (r * SEND_FIELD_CHARS);

		snprintf(line, sizeof(line), "%c%.*s", ((focused && (r == 0)) ? '>' : ' '), SEND_FIELD_CHARS, ((pos < len) ? (shown + pos) : ""));
		sendDrawLine((firstRow + r), line);
	}
}

// The bottom line: what happened to the last message, or what the keys do.
static void sendDrawStatus(const char *keys)
{
	char buf[SEND_LINE_CHARS + 1];

	switch (sendStatus)
	{
		case SEND_STATUS_SENDING:
			snprintf(buf, sizeof(buf), "Sending...");
			break;
		case SEND_STATUS_SENT:
			snprintf(buf, sizeof(buf), "Sent - %d in all", (int) sendCount[sendPage]);
			break;
		case SEND_STATUS_REFUSED:
			snprintf(buf, sizeof(buf), "Not sent: %s", aprsSendInfoFieldRefusal());
			break;
		case SEND_STATUS_NOTE:
			snprintf(buf, sizeof(buf), "%s", ((sendNote != NULL) ? sendNote : ""));
			break;
		default:
			snprintf(buf, sizeof(buf), "%s", keys);
			break;
	}

	sendDrawLine(SEND_STATUS_ROW, buf);
}

static void sendDraw(char preview)
{
	displayClearBuf();

	switch (sendPage)
	{
		case SEND_PAGE_WHATSAPP:
			sendDrawHeader("WHATSAPP");
			sendDrawField(false, 0, 1, "No:", "", preview);
			sendDrawField(true, 1, 3, "", "(message)", preview);
			if (sendOnText == false)
			{
				sendDrawLine(4, "Not US: 1 twice = +");
			}
			sendDrawStatus("Ent send  P4 E-mail");
			break;

		case SEND_PAGE_EMAIL:
			sendDrawHeader("E-MAIL");
			sendDrawField(false, 0, 2, "", "(e-mail address)", preview);
			sendDrawField(true, 2, 3, "", "(message)", preview);
			sendDrawStatus("Ent send  P4 Message");
			break;

		default:
			sendDrawHeader("SEND MESSAGE");
			sendDrawField(false, 0, 1, "To:", "", preview);
			sendDrawField(true, 1, 3, "", "(message)", preview);
			if (sendOnText == false)
			{
				sendDrawLine(4, "Dash: 1 twice = -");
			}
			else if (sendPositionIsAvailable() == false)
			{
				sendDrawLine(4, "Position: no GPS fix");
			}
			else
			{
				sendDrawLine(4, (sendWithPosition ? "Position added (P1)" : "P1 adds my position"));
			}
			sendDrawStatus("Ent send  P4 WhatsApp");
			break;
	}

	displayRender();
}

// After a key: the bottom line goes back to saying what the keys do.
static void sendShow(char preview)
{
	sendStatus = SEND_STATUS_KEYS;
	sendDraw(preview);
}

// Something the operator has to put right.
static void sendSay(const char *note)
{
	sendNote = note;
	sendStatus = SEND_STATUS_NOTE;
	sendBeep(MELODY_NACK_BEEP);
	sendDraw(0);
}

// ---------------------------------------------------------------------------
// Typing
// ---------------------------------------------------------------------------

// A character from the keypad into the field being typed into. Returns false
// if the field has no room for it or cannot hold it.
static bool sendType(char c)
{
	char *field = sendFieldText(sendOnText);
	int len = (int) strlen(field);

	c = sendFold(c);

	if (len >= sendFieldMax(sendOnText))
	{
		return false;
	}

	if (sendOnText)
	{
		// A message ends at a brace, where its number starts, and APRS keeps
		// the other two for itself.
		if ((c == '{') || (c == '|') || (c == '~'))
		{
			return false;
		}
	}
	else if (sendPage == SEND_PAGE_MESSAGE)
	{
		if ((((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '-')) == false)
		{
			return false; // not part of a callsign
		}
	}
	else if (c == ' ')
	{
		return false; // the gateway takes everything up to the first space as the address
	}

	field[len] = c;
	field[len + 1] = 0;

	// A longer address leaves less room for the message, so what is already
	// typed may no longer fit.
	if ((sendPage == SEND_PAGE_EMAIL) && (sendOnText == false) && ((int) strlen(emailText) > sendFieldMax(true)))
	{
		emailText[sendFieldMax(true)] = 0;
	}

	return true;
}

// A digit into the WhatsApp number.
//
// The 1 key gives the plus sign of a number outside the United States, the way
// a telephone does: pressed twice at the start, the 1 it typed becomes a plus.
// Decided from what is already typed, so it needs no timer. No country code is
// 11 and no United States number starts with it, so nothing real is lost.
static bool sendTypeDigit(char digit)
{
	int len = (int) strlen(waNum);

	if ((digit == '1') && (len == 1) && (waNum[0] == '1'))
	{
		waNum[0] = '+';
		return true;
	}

	if (len >= WA_NUM_MAX)
	{
		return false;
	}

	waNum[len] = digit;
	waNum[len + 1] = 0;
	return true;
}

// ---------------------------------------------------------------------------
// Sending
// ---------------------------------------------------------------------------

// The gateway takes an at sign and a telephone number in front of the text. A
// number with a plus sign is in full international form and goes as typed. One
// without is a United States number - that is the gateway's own rule - of ten
// digits, or eleven with the 1 in front, and it is sent in international form
// as well, so that nothing is left for the gateway to guess at. (The MD-UV380
// firmware assumes a Turkish number here instead.) Returns false for anything
// that cannot be a whole number yet.
static bool sendWhatsAppNumber(char *dest, size_t size)
{
	int len = (int) strlen(waNum);

	if (waNum[0] == '+')
	{
		if (len < 8) // seven digits after the plus is the least any country uses
		{
			return false;
		}
		snprintf(dest, size, "@%s", waNum);
		return true;
	}

	if ((len == 10) && (waNum[0] >= '2'))
	{
		snprintf(dest, size, "@+1%s", waNum);
		return true;
	}

	if ((len == 11) && (waNum[0] == '1') && (waNum[1] >= '2'))
	{
		snprintf(dest, size, "@+%s", waNum);
		return true;
	}

	return false;
}

// Enough to catch a half-typed address, not to validate one: an at sign that
// is not the first character, and a dot somewhere after it.
static bool sendEmailAddrLooksValid(void)
{
	const char *at = strchr(emailAddr, '@');

	return ((at != NULL) && (at != emailAddr) && (at[1] != 0) && (strchr(at, '.') != NULL));
}

static void sendNow(void)
{
	// ":ADDRESSEE:" then the text then "{99". The addressee is exactly nine
	// characters, padded with spaces: that is what makes the colon at offset
	// ten a reliable way of recognising a message.
	char info[11 + SEND_APRS_TEXT_MAX + 8];
	char front[WA_NUM_MAX + 4];

	switch (sendPage)
	{
		case SEND_PAGE_WHATSAPP:
			if (sendWhatsAppNumber(front, sizeof(front)) == false)
			{
				sendSay("Check the number");
				return;
			}
			if (waText[0] == 0)
			{
				sendSay("Type a message first");
				return;
			}
			snprintf(info, sizeof(info), ":%-9.9s:%s %s{%d", "WTSAPP", front, waText, sendMsgId());
			break;

		case SEND_PAGE_EMAIL:
			if (sendEmailAddrLooksValid() == false)
			{
				sendSay("Check the address");
				return;
			}
			if (emailText[0] == 0)
			{
				sendSay("Type a message first");
				return;
			}
			snprintf(info, sizeof(info), ":%-9.9s:%s %s{%d", "EMAIL-2", emailAddr, emailText, sendMsgId());
			break;

		default:
			if (msgTo[0] == 0)
			{
				sendSay("Type a callsign first");
				return;
			}
			if (msgText[0] == 0)
			{
				sendSay("Type a message first");
				return;
			}
			sendPositionText(front, sizeof(front));
			snprintf(info, sizeof(info), ":%-9.9s:%s%s{%d", msgTo, msgText, front, sendMsgId());
			break;
	}

	// Said before the radio is keyed: aprsSendInfoField() waits for the channel
	// to be clear, for up to two seconds, and the main loop stands still while
	// it does.
	sendStatus = SEND_STATUS_SENDING;
	sendDraw(0);

	if (aprsSendInfoField(info))
	{
		sendQuietKey = true; // the radio is keyed: no key beep over the start of the packet
		sendCount[sendPage]++;
		sendMsgCount = (uint8_t)((sendMsgCount + 1) % 99);
	}
	else
	{
		sendStatus = SEND_STATUS_REFUSED;
		sendBeep(MELODY_NACK_BEEP);
		sendDraw(0);
	}
}

// The packet is still going out when aprsSendInfoField() returns; the transmit
// state machine in aprs.c unkeys when it has gone. The beep waits until then,
// so that nothing else is going through the C6000 while it makes the tones.
static void sendWatchTransmit(void)
{
	if ((sendStatus == SEND_STATUS_SENDING) && (aprsTxProgress == APRS_TX_IDLE))
	{
		sendStatus = SEND_STATUS_SENT;
		sendBeep(MELODY_ACK_BEEP);
		sendDraw(0);
	}
}

// ---------------------------------------------------------------------------
// The pages, as the APRS log sees them
// ---------------------------------------------------------------------------

// Called from the received list so that a reply starts already addressed.
void uiAPRSMessagePresetTo(const char *call)
{
	snprintf(msgTo, sizeof(msgTo), "%.*s", MSG_CALL_MAX, ((call != NULL) ? call : ""));
}

// The page a field of which is already filled in opens on its text.
static void sendOpenPage(sendPage_t page)
{
	sendPage = (uint8_t) page;
	sendSetField(sendFieldText(false)[0] != 0);
	sendShow(0);
}

void aprsSendPageOpen(uiEvent_t *ev)
{
	(void) ev;
	sendOpenPage(SEND_PAGE_MESSAGE);
}

// One pass with a composer open. Returns false when Back was pressed with
// nothing typed: back to the APRS log, which then switches the keypad's
// letters off again.
static bool sendHandle(uiEvent_t *ev)
{
	char key = ev->keys.key;
	bool pressed = ((ev->keys.event & (KEY_MOD_PRESS | KEY_MOD_LONG)) == KEY_MOD_PRESS); // pressed, not held

	// The keypad's letters are set again on every pass, for the field being
	// typed into. They do not stay on by themselves: while a packet goes out on
	// a channel that has an APRS configuration the main loop resets the
	// keyboard, letters and all, and the next message would be typed in digits.
	sendSetField(sendOnText);

	sendWatchTransmit();

	if (ev->hasEvent == false)
	{
		return true;
	}

	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		sendDraw(0);
		return true;
	}

	if (aprsTxProgress != APRS_TX_IDLE)
	{
		sendQuietKey = true;
		return true; // a packet is going out: the keys wait for it, in silence
	}

	// P1, or D on the microphone: whether the position goes out with the message.
	if ((sendPage == SEND_PAGE_MESSAGE) && BUTTONCHECK_SHORTUP(ev, BUTTON_SK2))
	{
		if (sendPositionIsAvailable() == false)
		{
			sendSay("No GPS fix to add");
		}
		else if ((sendWithPosition == false) && ((int) strlen(msgText) > (SEND_APRS_TEXT_MAX - MSG_POSITION_LEN)))
		{
			sendSay("Text too long: 48 max"); // the position has to fit after it
		}
		else
		{
			sendWithPosition = !sendWithPosition;
			sendShow(0);
		}
		return true;
	}

	if ((ev->events & KEY_EVENT) == 0)
	{
		return true;
	}

	// A on the microphone, held, wipes both fields but stays on the page, so
	// the way out is always the same key: delete until empty, then once more.
	// (It arrives as Back. Back itself, held, is taken by the main loop.)
	if (KEYCHECK_LONGDOWN(ev->keys, KEY_RED))
	{
		sendFieldText(false)[0] = 0;
		sendFieldText(true)[0] = 0;
		sendSetField(false);
		sendShow(0);
		return true;
	}

	// Up and Down go to the other field. The knob, and B and C on the
	// microphone, arrive as Right and Left: clockwise is the text.
	if (pressed && ((key == KEY_UP) || (key == KEY_DOWN) || (key == KEY_FRONT_UP) || (key == KEY_FRONT_DOWN)))
	{
		sendSetField(!sendOnText);
		sendShow(0);
		return true;
	}

	if (pressed && ((key == KEY_RIGHT) || (key == KEY_LEFT) || (key == KEY_ROTARY_INCREMENT) || (key == KEY_ROTARY_DECREMENT)))
	{
		sendSetField((key == KEY_RIGHT) || (key == KEY_ROTARY_INCREMENT));
		sendShow(0);
		return true;
	}

	// Back deletes one character. With nothing left to delete it is the way
	// out, so there is no separate key to remember for that.
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		char *field = sendFieldText(sendOnText);
		int len = (int) strlen(field);

		if (len > 0)
		{
			field[len - 1] = 0;
		}
		else if (sendFieldText(!sendOnText)[0] != 0)
		{
			// This field is empty and the other is not: move to it rather than
			// leave, which would look like throwing away what is still typed.
			sendSetField(!sendOnText);
		}
		else
		{
			return false;
		}

		sendShow(0);
		return true;
	}

	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		sendNow();
		return true;
	}

	// * (P4 on the front panel) goes on to the next page. Acted on when the key
	// is released, and every other form of it swallowed, so it is never typed:
	// with the keypad's letters on, the driver hands it over as a character
	// too, a second after the key was pressed.
	if (key == KEY_STAR)
	{
		if (KEYCHECK_SHORTUP(ev->keys, KEY_STAR))
		{
			sendOpenPage((sendPage_t)((sendPage + 1) % SEND_PAGE_COUNT));
		}
		return true;
	}

	// # takes the letter the key is on at once, so that the next letter can
	// come from the same key without the wait. The driver has handed that
	// letter over already, as a key of its own; the # itself is not typed.
	if (key == KEY_HASH)
	{
		return true;
	}

	// The WhatsApp number: plain digits, on the release of the key.
	if ((sendPage == SEND_PAGE_WHATSAPP) && (sendOnText == false))
	{
		if (KEYCHECK_SHORTUP_NUMBER(ev->keys))
		{
			if (sendTypeDigit(key))
			{
				sendShow(0);
			}
			else
			{
				sendBeep(MELODY_NACK_BEEP);
			}
		}
		return true;
	}

	// Typing. The driver works out the multi-tap and hands back the character:
	// first as a preview, while the key can still change it, then for good.
	if ((key >= ' ') && (key < 127))
	{
		if (ev->keys.event & KEY_MOD_PREVIEW)
		{
			sendShow(key);
		}
		else if (ev->keys.event & KEY_MOD_PRESS)
		{
			if (sendType(key) == false)
			{
				sendBeep(MELODY_NACK_BEEP);
			}
			sendShow(0);
		}
	}

	return true;
}

bool aprsSendPageHandle(uiEvent_t *ev)
{
	bool stay;

	sendQuietKey = false;
	stay = sendHandle(ev);

	if (sendQuietKey)
	{
		ev->keys.key = 0;
		ev->keys.event = 0;
	}

	return stay;
}
