/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * FM transmit audio test page (Logs > FM TX Test). See docs/fm-audio-input.md.
 *
 * Use of this source code or binary releases for commercial purposes is strictly forbidden.
 * The full licence text is at the top of menuLogs.c.
 */
#ifndef _MENU_FM_TX_TEST_H_
#define _MENU_FM_TX_TEST_H_

#include <stdbool.h>
#include "user_interface/menuSystem.h"

// The Logs screen hands over to the test page with fmTxTestOpen(), then passes
// every call to fmTxTestHandle() until it returns false (Back on the list).
void fmTxTestOpen(void);
bool fmTxTestHandle(uiEvent_t *ev);

// Called from the main loop on every pass. Runs a test that has been started,
// and ends it (unkeying the radio) after its time, on PTT, or as soon as the
// Logs screen is no longer showing, however it was left.
void fmTxTestTick(uiEvent_t *ev);

#endif
