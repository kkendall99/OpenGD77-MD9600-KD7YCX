/*
 * Copyright (C) 2026 TA8BMO
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * MD-9600 port of the Logs menu: the way into the APRS Log, and the Call Log and
 * Morse Log screens. What is logged and what each screen shows are TA8BMO's
 * (uiTxScreen.c in the MD-UV380 firmware); the drawing is redone for a 128x64
 * mono display.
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
// Logs (Menu > Logs), on the MD-9600.
//
// As on the MD-UV380 this one screen is the way into every log:
//
//   APRS Log    stations heard on packet (menuAPRSLog.c)
//   Call Log    every 5-Tone and DTMF code received, newest first, by name
//               where a 5T contact has the code; kept through power-off
//               (callLog.c). Green opens one call.
//   Morse Log   what the Morse decoder copied, with the frequency it was on,
//               and what it is copying right now; kept through power-off
//               (morseDecode.c).
//
// The MD-UV380's fourth entry, the receive recorder, is not in this build.
//
// Keys: Up/Down or the channel knob move, Green opens, Red goes back. In the
// Call Log and the Morse Log, Green held (or # held on the microphone) asks
// whether to delete everything; Green then confirms, Red cancels.
//
// The lists are drawn like every other menu on this radio - three rows of the
// 8x16 font, sixteen characters each - and the detail pages use the 6x8 font,
// twenty-one characters a line.
// ---------------------------------------------------------------------------
#include <string.h>
#include "functions/callLog.h"
#include "functions/morseDecode.h"
#include "functions/aprsDecode.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "io/keyboard.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/menuFmTxTest.h" // test image: Logs > FM TX Test

#define LOG_ROW_CHARS   16 // the 8x16 font across 128 pixels
#define LOG_LINE_CHARS  21 // the 6x8 font
#define LOG_TEXT_Y      16 // first 6x8 line under the title and its rule
#define LOG_TEXT_PITCH  8

typedef enum
{
	LOG_MODE_HUB = 0,
	LOG_MODE_APRS,
	LOG_MODE_CALLS,
	LOG_MODE_CALL_DETAIL,
	LOG_MODE_MORSE,
	LOG_MODE_CONFIRM_CALLS,
	LOG_MODE_CONFIRM_MORSE,
	LOG_MODE_FMTEST
} logMode_t;

enum
{
	LOG_ITEM_APRS = 0,
	LOG_ITEM_CALLS,
	LOG_ITEM_MORSE,
	LOG_ITEM_FMTEST,
	LOG_ITEM_COUNT
};

static logMode_t logMode = LOG_MODE_HUB;
static int       logMorseIndex = 0;   // the entry on show, 0 = newest
static uint32_t  logLastDraw = 0;
static int       logLastCount = -1;

// A list row, cut to what a row holds: menuDisplayEntry() copies it into a
// buffer of exactly that size.
static void logEntry(int loopOffset, int item, const char *text, int32_t optStart)
{
	char row[LOG_ROW_CHARS + 1];

	snprintf(row, sizeof(row), "%s", text);
	menuDisplayEntry(loopOffset, item, row, ((optStart > LOG_ROW_CHARS) ? LOG_ROW_CHARS : optStart),
			THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
}

static void logLine(int line, const char *text)
{
	char cut[LOG_LINE_CHARS + 1];

	snprintf(cut, sizeof(cut), "%s", text);
	displayPrintAt(1, (LOG_TEXT_Y + (line * LOG_TEXT_PITCH)), cut, FONT_SIZE_1);
}

// Local time of a call: the timezone set in the radio, or UTC when none is.
// Dashes if the clock was not set when the call came in.
static void logFormatTime(uint32_t utc, char *out, size_t len, bool withDate)
{
	struct tm t;
	time_t_custom local;

	if (utc < 1577836800U) // 2020-01-01
	{
		snprintf(out, len, "%s", (withDate ? "----------- --:--" : "--:--"));
		return;
	}

	local = (time_t_custom) utc;
	if (nonVolatileSettings.timezone & 0x80)
	{
		local += (((int)(nonVolatileSettings.timezone & 0x7F) - 64) * (15 * 60));
	}
	gmtime_r_Custom(&local, &t);

	if (withDate)
	{
		snprintf(out, len, "%04u-%02u-%02u %02u:%02u", (unsigned) (t.tm_year + 1900), (unsigned) (t.tm_mon + 1), (unsigned) t.tm_mday,
				(unsigned) t.tm_hour, (unsigned) t.tm_min);
	}
	else
	{
		snprintf(out, len, "%02u:%02u", (unsigned) t.tm_hour, (unsigned) t.tm_min);
	}
}

// ---------------------------------------------------------------------------
// The list of logs
// ---------------------------------------------------------------------------
static void logDrawHub(void)
{
	static const char * const labels[LOG_ITEM_COUNT] = { "APRS Log", "Call Log", "Morse Log", "FM TX Test" };
	int counts[LOG_ITEM_COUNT];
	char row[32];

	counts[LOG_ITEM_APRS] = aprsDecodeGetCount();
	counts[LOG_ITEM_CALLS] = callLogCount();
	counts[LOG_ITEM_MORSE] = morseDecodeGetStoredCount();
	counts[LOG_ITEM_FMTEST] = 0;

	displayClearBuf();
	menuDisplayTitle("Logs");

	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		int mNum = menuGetMenuOffset(LOG_ITEM_COUNT, i);

		if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
		{
			continue;
		}
		else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
		{
			break;
		}

		// The name, and how many entries it holds at the right-hand edge.
		if (mNum == LOG_ITEM_FMTEST)
		{
			snprintf(row, sizeof(row), "%s", labels[mNum]); // a test page, nothing to count
		}
		else
		{
			snprintf(row, sizeof(row), "%-12s%4d", labels[mNum], counts[mNum]);
		}
		logEntry(i, mNum, row, 12);
	}

	displayRender();
}

static void logBackToHub(int item)
{
	logMode = LOG_MODE_HUB;
	menuDataGlobal.numItems = LOG_ITEM_COUNT;
	menuDataGlobal.currentItemIndex = item;
	logDrawHub();
}

// ---------------------------------------------------------------------------
// The call log
// ---------------------------------------------------------------------------
static void logDrawCalls(void)
{
	uint8_t slots[CALL_LOG_ENTRIES];
	int count = callLogSortedSlots(slots);
	callLogEntry_t entry;
	char row[40];
	char time[8];
	char name[17];

	logLastCount = count;
	menuDataGlobal.numItems = count;
	if (menuDataGlobal.currentItemIndex >= count)
	{
		menuDataGlobal.currentItemIndex = ((count > 0) ? (count - 1) : 0);
	}

	displayClearBuf();
	menuDisplayTitle("Call Log");

	if (count == 0)
	{
		displayPrintCentered(24, "No calls", FONT_SIZE_3);
		displayPrintCentered(48, "5-Tone and DTMF codes", FONT_SIZE_1);
		displayPrintCentered(56, "received appear here", FONT_SIZE_1);
		displayRender();
		return;
	}

	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		int mNum = menuGetMenuOffset(count, i);

		if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
		{
			continue;
		}
		else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
		{
			break;
		}

		if (callLogReadSlot(slots[mNum], &entry) == false)
		{
			continue;
		}

		// "14:32 5T Ahmet": the time, then what it was and who.
		logFormatTime(entry.time, time, sizeof(time), false);
		snprintf(row, sizeof(row), "%s %s %s", time, ((entry.type == CALL_LOG_TYPE_5T) ? "5T" : "DT"),
				(codeplugDTMFContactFindNameForCode(entry.code, name) ? name : entry.code));
		logEntry(i, mNum, row, 6);
	}

	displayRender();
}

static void logDrawCallDetail(void)
{
	uint8_t slots[CALL_LOG_ENTRIES];
	int count = callLogSortedSlots(slots);
	int n = menuDataGlobal.currentItemIndex;
	callLogEntry_t entry;
	char buf[40];
	char name[17];

	if ((n < 0) || (n >= count) || (callLogReadSlot(slots[n], &entry) == false))
	{
		logMode = LOG_MODE_CALLS;
		logDrawCalls();
		return;
	}

	displayClearBuf();
	snprintf(buf, (LOG_ROW_CHARS + 1), "Call %d/%d", (n + 1), count);
	menuDisplayTitle(buf);

	snprintf(buf, (LOG_LINE_CHARS + 1), "%s  %u.%04u MHz", ((entry.type == CALL_LOG_TYPE_5T) ? "5-Tone" : "DTMF"),
			(unsigned) (entry.rxFreq / 100000U), (unsigned) ((entry.rxFreq % 100000U) / 10U));
	displayPrintCentered(16, buf, FONT_SIZE_1);

	snprintf(buf, (LOG_ROW_CHARS + 1), "%s", entry.code);
	displayPrintCentered(26, buf, FONT_SIZE_3);

	snprintf(buf, (LOG_LINE_CHARS + 1), "%s", (codeplugDTMFContactFindNameForCode(entry.code, name) ? name : "-"));
	displayPrintCentered(44, buf, FONT_SIZE_1);

	logFormatTime(entry.time, buf, (LOG_LINE_CHARS + 1), true);
	displayPrintCentered(55, buf, FONT_SIZE_1);

	displayRender();
}

// ---------------------------------------------------------------------------
// The Morse log
// ---------------------------------------------------------------------------
static void logDrawMorse(void)
{
	char buf[40];
	const char *live = morseDecodeGetLive();
	int count = morseDecodeGetStoredCount();
	int liveLen = (int) strlen(live);

	logLastCount = count;

	displayClearBuf();
	menuDisplayTitle("Morse Log");

	// Whatever is being copied right now, before it has been stored: the end of
	// it, which is the part still moving.
	if (liveLen > 0)
	{
		const int room = (LOG_LINE_CHARS - 5);

		snprintf(buf, sizeof(buf), "Now: %s", (live + ((liveLen > room) ? (liveLen - room) : 0)));
	}
	else
	{
		snprintf(buf, sizeof(buf), "Now: -");
	}
	logLine(0, buf);

	if (count == 0)
	{
		displayPrintCentered(32, "No entries", FONT_SIZE_3);
		displayRender();
		return;
	}

	if (logMorseIndex >= count)
	{
		logMorseIndex = (count - 1);
	}

	{
		uint32_t freq = 0;
		const char *txt = morseDecodeGetStoredText(logMorseIndex, &freq);
		int len = (int) strlen(txt);
		int pos = 0;

		snprintf(buf, sizeof(buf), "%d/%d  %u.%04u MHz", (logMorseIndex + 1), count,
				(unsigned) (freq / 100000U), (unsigned) ((freq % 100000U) / 10U));
		logLine(1, buf);

		// Fifty-five characters at most: three lines of twenty-one hold them all.
		for (int line = 2; (line < 5) && (pos < len); line++)
		{
			snprintf(buf, (LOG_LINE_CHARS + 1), "%s", (txt + pos));
			logLine(line, buf);
			pos += LOG_LINE_CHARS;
		}
	}

	logLine(5, "Hold Green: clear all");
	displayRender();
}

static void logDrawConfirm(const char *title)
{
	displayClearBuf();
	menuDisplayTitle(title);
	displayPrintCentered(20, "Delete all?", FONT_SIZE_3);
	displayPrintCentered(44, "Green: yes", FONT_SIZE_1);
	displayPrintCentered(54, "Red: no", FONT_SIZE_1);
	displayRender();
}

static void logRedraw(uiEvent_t *ev)
{
	switch (logMode)
	{
		case LOG_MODE_APRS:
			(void) aprsLogPageHandle(ev); // it takes the redraw request itself
			break;
		case LOG_MODE_CALLS:
			logDrawCalls();
			break;
		case LOG_MODE_CALL_DETAIL:
			logDrawCallDetail();
			break;
		case LOG_MODE_MORSE:
			logDrawMorse();
			break;
		case LOG_MODE_CONFIRM_CALLS:
			logDrawConfirm("Call Log");
			break;
		case LOG_MODE_CONFIRM_MORSE:
			logDrawConfirm("Morse Log");
			break;
		default:
			logDrawHub();
			break;
	}
}

// The beep that says a log was cleared. The main loop beeps for a key after
// the screen has seen it, and that beep would replace this one; it does not for
// an event with the key taken out.
static void logConfirmBeep(uiEvent_t *ev)
{
	soundSetMelody(MELODY_ACK_BEEP);
	ev->keys.key = 0;
	ev->keys.event = 0;
}

static void logHandleKeys(uiEvent_t *ev)
{
	// In a menu screen the front panel's Up/Down arrive as UP/DOWN, the channel
	// knob and the microphone's B/C as RIGHT/LEFT. Both move through a list.
	bool down = (KEYCHECK_PRESS(ev->keys, KEY_DOWN) || KEYCHECK_PRESS(ev->keys, KEY_FRONT_DOWN) ||
			KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_ROTARY_INCREMENT));
	bool up = (KEYCHECK_PRESS(ev->keys, KEY_UP) || KEYCHECK_PRESS(ev->keys, KEY_FRONT_UP) ||
			KEYCHECK_PRESS(ev->keys, KEY_LEFT) || KEYCHECK_PRESS(ev->keys, KEY_ROTARY_DECREMENT));
	bool green = KEYCHECK_SHORTUP(ev->keys, KEY_GREEN);
	bool red = KEYCHECK_SHORTUP(ev->keys, KEY_RED);
	// Held, not pressed: these logs are kept through power-off, so they should
	// not go on a slip of the thumb - and then only after a question.
	bool clear = (KEYCHECK_LONGDOWN(ev->keys, KEY_GREEN) || KEYCHECK_LONGDOWN(ev->keys, KEY_HASH));

	switch (logMode)
	{
		case LOG_MODE_HUB:
			if (down || up)
			{
				if (down)
				{
					menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, LOG_ITEM_COUNT);
				}
				else
				{
					menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, LOG_ITEM_COUNT);
				}
				logDrawHub();
			}
			else if (green)
			{
				switch (menuDataGlobal.currentItemIndex)
				{
					case LOG_ITEM_APRS:
						logMode = LOG_MODE_APRS;
						aprsLogPageOpen(ev);
						break;
					case LOG_ITEM_FMTEST:
						logMode = LOG_MODE_FMTEST;
						fmTxTestOpen();
						break;
					case LOG_ITEM_CALLS:
						logMode = LOG_MODE_CALLS;
						menuDataGlobal.currentItemIndex = 0; // the newest call
						logDrawCalls();
						break;
					default:
						logMode = LOG_MODE_MORSE;
						logMorseIndex = 0;
						logDrawMorse();
						break;
				}
			}
			else if (red)
			{
				menuSystemPopPreviousMenu();
			}
			break;

		case LOG_MODE_CALLS:
		{
			int count = menuDataGlobal.numItems;

			if ((down || up) && (count > 0))
			{
				if (down)
				{
					menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, count);
				}
				else
				{
					menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, count);
				}
				logDrawCalls();
			}
			else if (green && (count > 0))
			{
				logMode = LOG_MODE_CALL_DETAIL;
				logDrawCallDetail();
			}
			else if (clear && (count > 0))
			{
				logMode = LOG_MODE_CONFIRM_CALLS;
				logDrawConfirm("Call Log");
			}
			else if (red)
			{
				logBackToHub(LOG_ITEM_CALLS);
			}
			break;
		}

		case LOG_MODE_CALL_DETAIL:
		{
			int count = menuDataGlobal.numItems;

			if (down && (menuDataGlobal.currentItemIndex < (count - 1)))
			{
				menuDataGlobal.currentItemIndex++;
				logDrawCallDetail();
			}
			else if (up && (menuDataGlobal.currentItemIndex > 0))
			{
				menuDataGlobal.currentItemIndex--;
				logDrawCallDetail();
			}
			else if (red)
			{
				logMode = LOG_MODE_CALLS;
				logDrawCalls();
			}
			break;
		}

		case LOG_MODE_MORSE:
		{
			int count = morseDecodeGetStoredCount();

			if (down && (logMorseIndex < (count - 1)))
			{
				logMorseIndex++;
				logDrawMorse();
			}
			else if (up && (logMorseIndex > 0))
			{
				logMorseIndex--;
				logDrawMorse();
			}
			else if (clear && (count > 0))
			{
				logMode = LOG_MODE_CONFIRM_MORSE;
				logDrawConfirm("Morse Log");
			}
			else if (red)
			{
				logBackToHub(LOG_ITEM_MORSE);
			}
			break;
		}

		case LOG_MODE_CONFIRM_CALLS:
			if (green)
			{
				callLogClear();
				logConfirmBeep(ev);
			}
			if (green || red)
			{
				logMode = LOG_MODE_CALLS;
				menuDataGlobal.currentItemIndex = 0;
				logDrawCalls();
			}
			break;

		case LOG_MODE_CONFIRM_MORSE:
			if (green)
			{
				morseDecodeClearAll();
				logConfirmBeep(ev);
			}
			if (green || red)
			{
				logMode = LOG_MODE_MORSE;
				logMorseIndex = 0;
				logDrawMorse();
			}
			break;

		default:
			break;
	}
}

// The menu system knows this screen as UI_APRS_LOG, and by this name, because
// that is what it is called on the MD-UV380, where it grew out of the APRS log.
menuStatus_t menuAPRSLog(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		keypadAlphaEnable = false; // plain keys: only the message pages type text, and they switch the letters on themselves
		logMode = LOG_MODE_HUB;
		logLastDraw = ev->time;
		logLastCount = -1;
		menuDataGlobal.numItems = LOG_ITEM_COUNT;

		if ((menuDataGlobal.currentItemIndex < 0) || (menuDataGlobal.currentItemIndex >= LOG_ITEM_COUNT))
		{
			menuDataGlobal.currentItemIndex = 0;
		}

		logDrawHub();
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}

	// The APRS log looks after itself: its keys, and its own repaint timer.
	if (logMode == LOG_MODE_APRS)
	{
		if (aprsLogPageHandle(ev) == false)
		{
			logBackToHub(LOG_ITEM_APRS);
		}
		return MENU_STATUS_SUCCESS;
	}

	// So does the FM transmit test page (menuFmTxTest.c).
	if (logMode == LOG_MODE_FMTEST)
	{
		if (fmTxTestHandle(ev) == false)
		{
			logBackToHub(LOG_ITEM_FMTEST);
		}
		return MENU_STATUS_SUCCESS;
	}

	if (ev->hasEvent)
	{
		if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
		{
			logRedraw(ev);
			return MENU_STATUS_SUCCESS;
		}

		if (ev->events & KEY_EVENT)
		{
			logHandleKeys(ev);
			logLastDraw = ev->time;
			return MENU_STATUS_SUCCESS;
		}
	}

	// Repaint on a timer: the Morse log twice a second, so the text being
	// copied moves; the others every two seconds, and only if something new
	// has arrived - reading the call log means reading the flash.
	if (logMode == LOG_MODE_MORSE)
	{
		if ((uint32_t)(ev->time - logLastDraw) >= 500U)
		{
			logLastDraw = ev->time;
			logDrawMorse();
		}
	}
	else if ((logMode == LOG_MODE_HUB) || (logMode == LOG_MODE_CALLS))
	{
		if ((uint32_t)(ev->time - logLastDraw) >= 2000U)
		{
			logLastDraw = ev->time;

			if (logMode == LOG_MODE_HUB)
			{
				logDrawHub();
			}
			else if (callLogCount() != logLastCount)
			{
				logDrawCalls();
			}
		}
	}

	return MENU_STATUS_SUCCESS;
}
