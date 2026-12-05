/*
 * Copyright (C) 2026 TA8BMO
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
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

#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"
#include "io/keyboard.h"
#include "user_interface/userManualText.h"
#include <string.h>

// ---------------------------------------------------------------------------
// User manual (Menu > User Manual). MD-9600 port of TA8BMO's screen.
//
// Two levels: the topic list, drawn exactly like every other list menu, and a
// topic page - the text of one topic, scrolled a line at a time with Up/Down
// (held, they repeat) and a screen at a time with the channel knob, with a
// scroll bar down the right-hand edge.
//
// The text is in userManualText.h, generated from usermanual/manual_en.txt by
// usermanual/gen_user_manual.py. Edit the .txt and run the script rather than
// editing the header.
//
// What differs from the MD-UV380: the page is six lines of twenty characters
// (128x64, 6x8 font) rather than twelve of twenty-five, and the text is English
// only and describes this radio.
// ---------------------------------------------------------------------------
#define UM_BODY_TOP    16  // first text row, clear of the title and its rule
#define UM_LINE_PITCH  8   // the 6x8 font, rows touching: six of them fit
#define UM_BODY_LINES  6   // rows 16..63
#define UM_BAR_X       (DISPLAY_SIZE_X - 3)

static bool umReading = false; // false: the topic list; true: one topic's text
static int  umScroll  = 0;     // first line of the topic that is on screen

static const char *umLine(int n)
{
	return (umText + umOffs[n]);
}

static int umMaxScroll(int topic)
{
	int over = ((int) umTopics[topic].count - UM_BODY_LINES);

	return ((over > 0) ? over : 0);
}

static void umDrawList(void)
{
	displayClearBuf();
	menuDisplayTitle("USER MANUAL");

	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		int mNum = menuGetMenuOffset(UM_TOPIC_COUNT, i);

		if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
		{
			continue;
		}
		else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
		{
			break;
		}

		menuDisplayEntry(i, mNum, umTopics[mNum].name, -1, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
	}

	displayRender();
}

static void umDrawPage(void)
{
	int t = menuDataGlobal.currentItemIndex;
	int count = umTopics[t].count;
	int maxScroll = umMaxScroll(t);

	displayClearBuf();
	menuDisplayTitle(umTopics[t].name);

	for (int i = 0; (i < UM_BODY_LINES) && ((umScroll + i) < count); i++)
	{
		displayPrintAt(0, (UM_BODY_TOP + (i * UM_LINE_PITCH)), (char *) umLine(umTopics[t].first + umScroll + i), FONT_SIZE_1);
	}

	// Scroll bar: a thin track with a thumb sized to the share of the topic that
	// is on screen. Only when the topic runs past one screen - a short topic has
	// nothing to scroll and the bar would only suggest otherwise.
	if (maxScroll > 0)
	{
		int trackH = (DISPLAY_SIZE_Y - UM_BODY_TOP);
		int thumbH = ((trackH * UM_BODY_LINES) / count);
		int thumbY;

		if (thumbH < 6)
		{
			thumbH = 6;
		}
		thumbY = (UM_BODY_TOP + (((trackH - thumbH) * umScroll) / maxScroll));

		displayDrawFastVLine((UM_BAR_X + 1), UM_BODY_TOP, trackH, true);
		displayFillRect(UM_BAR_X, thumbY, 3, thumbH, false);
	}

	displayRender();
}

static void umRedraw(void)
{
	if (umReading)
	{
		umDrawPage();
	}
	else
	{
		umDrawList();
	}
}

menuStatus_t menuUserManual(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		keypadAlphaEnable = false; // plain keys: nothing here types text
		menuDataGlobal.numItems = UM_TOPIC_COUNT;

		if ((menuDataGlobal.currentItemIndex < 0) || (menuDataGlobal.currentItemIndex >= UM_TOPIC_COUNT))
		{
			menuDataGlobal.currentItemIndex = 0;
		}

		umReading = false;
		umScroll = 0;
		umDrawList();
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}

	if (ev->hasEvent == false)
	{
		return MENU_STATUS_SUCCESS;
	}

	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		umRedraw();
		return MENU_STATUS_SUCCESS;
	}

	// Up/Down act on press, so holding one keeps scrolling. In a menu screen the
	// channel knob and the microphone's B/C arrive as RIGHT/LEFT, one per click.
	bool down  = (KEYCHECK_PRESS(ev->keys, KEY_DOWN) || KEYCHECK_PRESS(ev->keys, KEY_FRONT_DOWN));
	bool up    = (KEYCHECK_PRESS(ev->keys, KEY_UP) || KEYCHECK_PRESS(ev->keys, KEY_FRONT_UP));
	bool right = (KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_ROTARY_INCREMENT));
	bool left  = (KEYCHECK_PRESS(ev->keys, KEY_LEFT) || KEYCHECK_PRESS(ev->keys, KEY_ROTARY_DECREMENT));

	if (umReading)
	{
		if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			umReading = false;
			umDrawList();
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{
			// On to the next topic, so the manual can be read straight through.
			menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, UM_TOPIC_COUNT);
			umScroll = 0;
			umDrawPage();
		}
		else if (down || up || right || left)
		{
			int maxScroll = umMaxScroll(menuDataGlobal.currentItemIndex);
			int step = ((right || left) ? (UM_BODY_LINES - 1) : 1); // a screen, keeping one line for context

			umScroll += ((down || right) ? step : -step);

			if (umScroll > maxScroll)
			{
				umScroll = maxScroll;
			}
			if (umScroll < 0)
			{
				umScroll = 0;
			}
			umDrawPage();
		}
		return MENU_STATUS_SUCCESS;
	}

	if (down || right)
	{
		menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, UM_TOPIC_COUNT);
		umDrawList();
	}
	else if (up || left)
	{
		menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, UM_TOPIC_COUNT);
		umDrawList();
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		umReading = true;
		umScroll = 0;
		umDrawPage();
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		menuSystemPopPreviousMenu();
	}

	return MENU_STATUS_SUCCESS;
}
