/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The USB link's view of the rest of the radio: its zones and channels, where
 * it is, its location, changing channel for the PC, the mode, power and
 * squelch of the channel it is on, and a channel's scan skip. Modelled on the zone list (menuZoneList.c)
 * and the keys of the channel and VFO screens (uiChannelMode.c, uiVFOMode.c).
 * Not under the PC test, which has a stand-in codeplug instead: see
 * aprsKissRadio.h.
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

#include "functions/aprsKissRadio.h"
#include "functions/aprs.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "functions/trx.h"
#include "hardware/HR-C6000.h"
#include "io/LEDs.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/uiUtilities.h"

int kissRadioZoneCount(void)
{
	return codeplugZonesGetCount();
}

bool kissRadioZoneName(int zone, char *name)
{
	struct_codeplugZone_t z;

	if ((zone < 0) || (zone >= codeplugZonesGetCount()) || (codeplugZoneGetDataForNumber(zone, &z) == false))
	{
		return false;
	}
	codeplugUtilConvertBufToString(z.name, name, 16);
	return true;
}

int kissRadioChannelAt(int zone, int *cursor, kissRadioChannel_t *ch)
{
	struct_codeplugZone_t z;
	struct_codeplugChannel_t data;
	int number = 0;

	if ((zone < 0) || (zone >= codeplugZonesGetCount()) || (codeplugZoneGetDataForNumber(zone, &z) == false))
	{
		return 0;
	}

	if (CODEPLUG_ZONE_IS_ALLCHANNELS(z))
	{
		// The cursor is the last channel number given; the next in use follows it.
		for (int i = ((*cursor > 0) ? (*cursor + 1) : CODEPLUG_CHANNELS_MIN); i <= CODEPLUG_CHANNELS_MAX; i++)
		{
			if (codeplugAllChannelsIndexIsInUse(i))
			{
				number = i;
				break;
			}
		}
		*cursor = ((number != 0) ? number : CODEPLUG_CHANNELS_MAX);
	}
	else
	{
		// The cursor is how many of the zone's channels have been given.
		if ((*cursor < 0) || (*cursor >= z.NOT_IN_CODEPLUGDATA_numChannelsInZone))
		{
			return 0;
		}
		number = z.channels[*cursor];
		(*cursor)++;
	}

	if ((number < CODEPLUG_CHANNELS_MIN) || (number > CODEPLUG_CHANNELS_MAX))
	{
		return 0;
	}

	codeplugChannelGetDataForIndex(number, &data);
	codeplugUtilConvertBufToString(data.name, ch->name, 16);
	ch->rxFreq = data.rxFreq;
	ch->txFreq = data.txFreq;
	ch->fm = (data.chMode == RADIO_MODE_ANALOG);
	ch->wide = (codeplugChannelGetFlag(&data, CHANNEL_FLAG_BW_25K) != 0);
	ch->aprs = (data.aprsConfigIndex != 0);
	ch->rxOnly = (codeplugChannelGetFlag(&data, CHANNEL_FLAG_RX_ONLY) != 0);
	ch->skip = (codeplugChannelGetFlag(&data, (CODEPLUG_ZONE_IS_ALLCHANNELS(z) ? CHANNEL_FLAG_ALL_SKIP : CHANNEL_FLAG_ZONE_SKIP)) != 0); // the flag the scan of this zone reads
	return number;
}

void kissRadioWhere(int *zone, int *channel, char *name)
{
	if (menuSystemGetRootMenuNumber() == UI_VFO_MODE)
	{
		*zone = -1;
		*channel = 0;
		snprintf(name, KISS_RADIO_NAME_SIZE, "VFO %c", ((nonVolatileSettings.currentVFONumber == 0) ? 'A' : 'B'));
		return;
	}

	*zone = nonVolatileSettings.currentZone;
	*channel = uiDataGlobal.currentSelectedChannelNumber;
	codeplugUtilConvertBufToString(channelScreenChannelData.name, name, 16);
}

bool kissRadioLocation(uint32_t *lat, uint32_t *lon)
{
	if (nonVolatileSettings.locationLat == SETTINGS_UNITIALISED_LOCATION_LAT)
	{
		return false;
	}

	*lat = nonVolatileSettings.locationLat;
	*lon = nonVolatileSettings.locationLon;
	return true;
}

// The radio's names for its power levels (POWER_LEVELS in uiGlobals.c), as
// numbers. The level after these is +W-, set by hand and without a name.
static const uint16_t kissPowerLevels[] = { 100, 250, 500, 750, 1000, 5000, 10000, 25000, 40000 };
#define KISS_POWER_LEVELS ((int)(sizeof(kissPowerLevels) / sizeof(kissPowerLevels[0])))

void kissRadioMeter(bool *rx, bool *tx, int *dBm, int *milliwatts)
{
	uint8_t level = trxGetPowerLevel();

	*rx = (LedRead(LED_GREEN) != 0);
	*tx = (LedRead(LED_RED) != 0);
	*dBm = trxGetRSSIdBm(RADIO_DEVICE_PRIMARY);
	*milliwatts = ((level < KISS_POWER_LEVELS) ? kissPowerLevels[level] : 0);
}

bool kissRadioWide(void)
{
	return trxGetBandwidthIs25kHz(); // what the header of the radio's own screen goes by
}

// As the radio's own screen says it (SQL: in the channel's details): a channel
// that has no squelch of its own takes the one set for its band.
int kissRadioSquelch(void)
{
	if (trxGetMode() != RADIO_MODE_ANALOG)
	{
		return 0;
	}

	return ((currentChannelData->sql != 0) ? currentChannelData->sql : nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]]);
}

int kissRadioSlot(void)
{
	return ((trxGetMode() == RADIO_MODE_DIGITAL) ? (trxGetDMRTimeSlot() + 1) : 0);
}

// As uiChannelMode.c writes it on the zone's line.
int kissRadioChannelShown(void)
{
	if (menuSystemGetRootMenuNumber() == UI_VFO_MODE)
	{
		return 0;
	}

	return (codeplugGetLastUsedChannelInCurrentZone() + (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) ? 0 : 1));
}

// The channel scan and the VFO's scans share one flag; the VFO has a scan for
// a channel's tone as well. A scan counts as stopped only when the radio has
// found a signal and is staying on it: the half second it spends on a carrier
// to see whether it is one is still moving.
int kissRadioScanState(void)
{
	if (uiDataGlobal.Scan.active)
	{
		return ((uiDataGlobal.Scan.state == SCAN_STATE_PAUSED) ? KISS_SCAN_STOPPED : KISS_SCAN_MOVING);
	}

	return (uiDataGlobal.Scan.toneActive ? KISS_SCAN_MOVING : KISS_SCAN_OFF);
}

// Screens that only show something, and the channel and VFO screens: leaving
// them loses nothing. Any other (Radio Setup, a channel's or contact's details,
// an options page, a dialog, the transmit screen) holds work the person at the
// radio has not finished, and the PC is refused.
static bool kissRadioScreenCanBeLeft(int screen)
{
	switch (screen)
	{
		case UI_CHANNEL_MODE:
		case UI_VFO_MODE:
		case MENU_MAIN_MENU:
		case MENU_ZONE_LIST:
		case MENU_LAST_HEARD:
		case MENU_RADIO_INFOS:
		case MENU_FIRMWARE_INFO:
		case MENU_RSSI_SCREEN:
		case UI_CHANNEL_QUICK_MENU:
		case UI_VFO_QUICK_MENU:
		case UI_USER_MANUAL:
			return true;

		case UI_APRS_LOG:
			return (aprsLogIsComposing() == false); // a message half typed on the microphone would be lost

		default:
			return false;
	}
}

// Digits half typed on the radio: a channel number on the channel screen, a
// frequency or a scan limit on the VFO screen. Like a message half typed they
// are the work of the person at the radio, and the PC does not move the radio
// from under them: Back on the radio takes them away. The channel screen
// keeps its number while a quick menu or another screen is in front of it, so
// it is asked whenever it is the screen underneath. The VFO's digits are in a
// buffer that other screens type into as well, and the VFO screen throws them
// away each time it starts: they count only while it is in front. (A scan
// started from the PC is not refused: the radio's own scan key clears a
// channel number half typed, and so does this.)
static bool kissRadioTyping(void)
{
	if ((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && uiChannelModeIsEnteringNumber())
	{
		return true;
	}

	return ((menuSystemGetCurrentMenuNumber() == UI_VFO_MODE) && (uiDataGlobal.FreqEnter.index != 0));
}

// Any key on the radio would stop a scan; so does a change of channel or of
// frequency from the PC. The channel's scan and the VFO's share one flag, and
// each screen ends its own: the VFO's stop is also what takes the VFO out of
// dual watch and out of sweep, and it draws the VFO screen, so that screen is
// put in front first. Which one, by the screen the radio is on, as for the
// PTT (applicationMain.c). The caller has seen that the screen may be left.
static void kissRadioStopAnyScan(void)
{
	if (kissRadioScanState() == KISS_SCAN_OFF)
	{
		return;
	}

	if (menuSystemGetRootMenuNumber() == UI_VFO_MODE)
	{
		if (menuSystemGetCurrentMenuNumber() != UI_VFO_MODE)
		{
			menuSystemPopAllAndDisplaySpecificRootMenu(UI_VFO_MODE, true);
		}
		uiVFOModeStopScanning();
	}
	else
	{
		uiChannelModeStopScanning();
	}
}

const char *kissRadioSelect(int zone, int channel)
{
	struct_codeplugZone_t z;
	int position = -1;

	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE))
	{
		return "transmitting";
	}

	if (kissRadioScreenCanBeLeft(menuSystemGetCurrentMenuNumber()) == false)
	{
		return "menu open";
	}

	if (kissRadioTyping())
	{
		return "typing";
	}

	if ((zone < 0) || (zone >= codeplugZonesGetCount()) || (codeplugZoneGetDataForNumber(zone, &z) == false))
	{
		return "no such zone";
	}

	if (CODEPLUG_ZONE_IS_ALLCHANNELS(z))
	{
		if ((channel < CODEPLUG_CHANNELS_MIN) || (channel > CODEPLUG_CHANNELS_MAX) || (codeplugAllChannelsIndexIsInUse(channel) == false))
		{
			return "no such channel";
		}
	}
	else
	{
		for (int i = 0; i < z.NOT_IN_CODEPLUGDATA_numChannelsInZone; i++)
		{
			if (z.channels[i] == channel)
			{
				position = i;
				break;
			}
		}

		if (position < 0)
		{
			return "no such channel";
		}
	}

	kissRadioStopAnyScan();

	// A new zone as the zone list sets one.
	if (zone != nonVolatileSettings.currentZone)
	{
		settingsSet(nonVolatileSettings.overrideTG, 0);
		settingsSet(nonVolatileSettings.currentZone, (int16_t) zone);
		settingsSet(nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE], 0);
	}

	// The zone as the channel screen will hold it: sorted by distance when that
	// option is on, which moves the channel's position in it.
	uiChannelInitializeCurrentZone();
	if (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
	{
		codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, (int16_t) channel);
	}
	else
	{
		position = 0;
		for (int i = 0; i < currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone; i++)
		{
			if (currentZone.channels[i] == channel)
			{
				position = i;
				break;
			}
		}
		codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, (int16_t) position);
	}

	// The channel screen reloads the channel when it starts (rxFreq 0 says so),
	// and it starts at once: the radio is on the new channel when this returns.
	// The settings are saved by the main loop a little later, as after a turn
	// of the knob: not here, where a flash write would hold up the link.
	channelScreenChannelData.rxFreq = 0x00;
	menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, true);
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	return NULL;
}

// The PC's Scan, Nuisance and Continue buttons. The scan is the channel
// screen's own, worked as its keys work it (uiChannelMode.c): the zone the
// radio is on, the channels the codeplug does not mark to be skipped. A scan
// of the VFO's can be seen and stopped from the PC, not started or moved on.
const char *kissRadioScan(int ask)
{
	bool scanning = (kissRadioScanState() != KISS_SCAN_OFF);
	bool vfo = (menuSystemGetRootMenuNumber() == UI_VFO_MODE);
	bool onChannelScreen = (menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE);

	switch (ask)
	{
		case KISS_SCAN_ASK_START:
			if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE))
			{
				return "transmitting";
			}

			if (scanning)
			{
				return NULL; // it is scanning already
			}

			if (kissRadioScreenCanBeLeft(menuSystemGetCurrentMenuNumber()) == false)
			{
				return "menu open";
			}

			if (menuSystemGetRootMenuNumber() != UI_CHANNEL_MODE)
			{
				return (vfo ? "VFO mode" : "menu open");
			}

			// From a screen that only shows something, back to the channel
			// screen first: the scan runs there and nowhere else.
			if (onChannelScreen == false)
			{
				menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, true);
			}

			return (uiChannelModeScanStart() ? NULL : "too few channels");

		case KISS_SCAN_ASK_STOP:
			if (scanning)
			{
				if (vfo)
				{
					// The VFO's own stop draws the VFO screen. With another
					// screen in front of it, that one is left first, if it
					// holds nothing unfinished.
					if (menuSystemGetCurrentMenuNumber() != UI_VFO_MODE)
					{
						if (kissRadioScreenCanBeLeft(menuSystemGetCurrentMenuNumber()) == false)
						{
							return "menu open";
						}
						menuSystemPopAllAndDisplaySpecificRootMenu(UI_VFO_MODE, true);
					}

					if (uiVFOModeIsScanning())
					{
						uiVFOModeStopScanning();
					}
				}
				else if (onChannelScreen)
				{
					uiChannelModeScanStop();
				}
				else
				{
					uiChannelModeStopScanning(); // another screen is in front: the scan ends, nothing is drawn
				}
			}
			return NULL;

		case KISS_SCAN_ASK_NUISANCE:
		case KISS_SCAN_ASK_CONTINUE:
			if (uiDataGlobal.Scan.active == false)
			{
				return "not scanning";
			}

			if (vfo)
			{
				return "VFO mode";
			}

			if (onChannelScreen == false)
			{
				return "menu open";
			}

			return (uiChannelModeScanMoveOn(ask == KISS_SCAN_ASK_NUISANCE) ? NULL : "not stopped");

		default:
			return "bad request";
	}
}

// ---------------------------------------------------------------------------
// The mode, the power and the squelch of the channel the radio is on, and the
// VFO tuned by hand, for the PC. Each is what a key of the channel or the VFO
// screen does (uiChannelMode.c, uiVFOMode.c): the channel the radio works
// from is changed, in memory, and the channel in the codeplug stays as it is.
// ---------------------------------------------------------------------------

// What all of them need first. The person at the radio comes first: a screen
// that holds unfinished work is not left, and nothing is changed under a
// transmission, a scan (the channel would be gone the next moment) or the
// monitor button, which holds the squelch open and puts it back when let go.
static const char *kissRadioChangeRefused(bool scanToo)
{
	int root = menuSystemGetRootMenuNumber();

	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE))
	{
		return "transmitting";
	}

	if ((kissRadioScreenCanBeLeft(menuSystemGetCurrentMenuNumber()) == false) || ((root != UI_CHANNEL_MODE) && (root != UI_VFO_MODE)))
	{
		return "menu open";
	}

	if (kissRadioTyping())
	{
		return "typing";
	}

	if (monitorModeData.isEnabled)
	{
		return "monitoring";
	}

	if (scanToo && (kissRadioScanState() != KISS_SCAN_OFF))
	{
		return "scanning";
	}

	return NULL;
}

// The channel the radio works from: the channel screen's copy of its channel,
// or the VFO in use.
static struct_codeplugChannel_t *kissRadioChannelData(void)
{
	return ((menuSystemGetRootMenuNumber() == UI_VFO_MODE) ? &settingsVFOChannel[nonVolatileSettings.currentVFONumber] : &channelScreenChannelData);
}

// The channel or the VFO screen again. Both set the radio from the channel in
// memory when they start, as they do after a menu: that is what makes a change
// to it take effect. The voice does not say the channel's name again.
static void kissRadioShow(int screen)
{
	uiDataGlobal.VoicePrompts.inhibitInitial = true;
	menuSystemPopAllAndDisplaySpecificRootMenu(screen, true);
	uiDataGlobal.VoicePrompts.inhibitInitial = false;
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
}

static void kissRadioPutMode(struct_codeplugChannel_t *data, int mode)
{
	if (mode == KISS_MODE_DMR)
	{
		data->chMode = RADIO_MODE_DIGITAL;
	}
	else
	{
		data->chMode = RADIO_MODE_ANALOG;
		codeplugChannelSetFlag(data, CHANNEL_FLAG_BW_25K, ((mode == KISS_MODE_FM) ? 1 : 0));
	}
}

// SK2 and star (FM or DMR), and the bandwidth of the channel's options.
const char *kissRadioSetMode(int mode)
{
	const char *why = kissRadioChangeRefused(true);
	int root = menuSystemGetRootMenuNumber();

	if ((mode < KISS_MODE_FM) || (mode > KISS_MODE_DMR))
	{
		return "bad request";
	}

	if (why != NULL)
	{
		return why;
	}

	if ((mode == KISS_MODE_DMR) && uiDataGlobal.dmrDisabled)
	{
		return "no DMR"; // a radio flashed for FM only: the receiver would stay on FM whatever the channel says
	}

	kissRadioPutMode(kissRadioChannelData(), mode);
	kissRadioShow(root);
	announceItem(PROMPT_SEQUENCE_MODE, PROMPT_THRESHOLD_1);
	return NULL;
}

// SK2 and Left or Right, which go one level at a time: this goes to the level
// asked for. increasePowerLevel() in uiUtilities.c is the model.
const char *kissRadioSetPower(int milliwatts)
{
	const char *why = kissRadioChangeRefused(true);
	int root = menuSystemGetRootMenuNumber();
	int level = -1;

	for (int i = 0; i < KISS_POWER_LEVELS; i++)
	{
		if (kissPowerLevels[i] == milliwatts)
		{
			level = i;
		}
	}

	if (level < 0)
	{
		return "bad request";
	}

	if (why != NULL)
	{
		return why;
	}

	// The notice is drawn over the channel or the VFO screen.
	if (menuSystemGetCurrentMenuNumber() != root)
	{
		kissRadioShow(root);
	}

	if (currentChannelData->libreDMR_Power != 0x00)
	{
		currentChannelData->libreDMR_Power = (uint8_t)(level + CODEPLUG_MIN_PER_CHANNEL_POWER); // the channel has a power of its own
	}
	else
	{
		settingsSet(nonVolatileSettings.txPowerLevel, (uint8_t) level);
	}
	trxSetPowerFromLevel((uint8_t) level);

	announceItem(PROMPT_SEQUENCE_POWER, PROMPT_THRESHOLD_3);
	uiNotificationShow(NOTIFICATION_TYPE_POWER, NOTIFICATION_ID_POWER, 1000, NULL, true);
	uiUtilityRedrawHeaderOnly(false, false);
	return NULL;
}

// Left and Right on an FM channel, which go 5% at a time: this goes to the
// squelch asked for.
const char *kissRadioSetSquelch(int squelch)
{
	const char *why = kissRadioChangeRefused(true);
	int root = menuSystemGetRootMenuNumber();

	if ((squelch < CODEPLUG_MIN_VARIABLE_SQUELCH) || (squelch > CODEPLUG_MAX_VARIABLE_SQUELCH))
	{
		return "bad request";
	}

	if (why != NULL)
	{
		return why;
	}

	if (trxGetMode() != RADIO_MODE_ANALOG)
	{
		return "DMR";
	}

	if (menuSystemGetCurrentMenuNumber() != root)
	{
		kissRadioShow(root);
	}

	currentChannelData->sql = (uint8_t) squelch; // the receiver reads it from here every time it looks at the signal
	if (root == UI_VFO_MODE)
	{
		settingsSetVFODirty();
	}

	announceItem(PROMPT_SQUENCE_SQUELCH, PROMPT_THRESHOLD_3);
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	uiNotificationShow(NOTIFICATION_TYPE_SQUELCH, NOTIFICATION_ID_SQUELCH, 1000, NULL, false);
	if (root == UI_VFO_MODE)
	{
		uiVFOModeUpdateScreen(0);
	}
	else
	{
		uiChannelModeUpdateScreen(0);
	}
	return NULL;
}

// Star on a DMR channel or VFO, which goes from one time slot to the other
// (uiChannelMode.c, uiVFOMode.c): this goes to the one asked for, and holds
// it as star does, until the channel changes or star is held down.
const char *kissRadioSetSlot(int slot)
{
	const char *why = kissRadioChangeRefused(true);
	int root = menuSystemGetRootMenuNumber();
	Channel_t which = ((root == UI_VFO_MODE) ? (Channel_t)(CHANNEL_VFO_A + nonVolatileSettings.currentVFONumber) : CHANNEL_CHANNEL);

	if ((slot < 1) || (slot > 2))
	{
		return "bad request";
	}

	if (why != NULL)
	{
		return why;
	}

	if (trxGetMode() != RADIO_MODE_DIGITAL)
	{
		return "FM";
	}

	if (menuSystemGetCurrentMenuNumber() != root)
	{
		kissRadioShow(root);
	}

	if ((slot - 1) != trxGetDMRTimeSlot())
	{
		trxSetDMRTimeSlot((slot - 1), true);
		tsSetManualOverride(which, (int8_t) slot);
		if ((nonVolatileSettings.overrideTG == 0) && ((currentContactData.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00))
		{
			tsSetContactHasBeenOverriden(which, true);
		}
		disableAudioAmp(AUDIO_AMP_MODE_RF);
		lastHeardClearLastID();
	}

	announceItem(PROMPT_SEQUENCE_TS, PROMPT_THRESHOLD_3);
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	if (root == UI_VFO_MODE)
	{
		uiVFOModeUpdateScreen(0);
	}
	else
	{
		uiChannelModeUpdateScreen(0);
	}
	return NULL;
}

// A frequency typed in by hand, as on the VFO screen's keypad, with the mode
// and the squelch that go with it. The radio receives and transmits on it:
// the PC shows one frequency, and a shift left in the VFO from an earlier
// repeater would put the transmitter somewhere the PC does not show. The
// VFO's tone, colour code and talk group stay as they are.
const char *kissRadioTune(int hz, int mode, int squelch)
{
	const char *why = kissRadioChangeRefused(false);
	struct_codeplugChannel_t *vfo;
	uint32_t frequency = (uint32_t)(hz / 10); // as the codeplug counts it

	if ((hz <= 0) || (mode < KISS_MODE_FM) || (mode > KISS_MODE_DMR) ||
			((squelch != 0) && ((squelch < CODEPLUG_MIN_VARIABLE_SQUELCH) || (squelch > CODEPLUG_MAX_VARIABLE_SQUELCH))))
	{
		return "bad request";
	}

	if (why != NULL)
	{
		return why;
	}

	if (trxGetBandFromFrequency(frequency) == FREQUENCY_OUT_OF_BAND)
	{
		return "out of band";
	}

	if ((mode == KISS_MODE_DMR) && uiDataGlobal.dmrDisabled)
	{
		return "no DMR";
	}

	// The VFO in use once a scan has ended: a dual watch goes from one to the
	// other, and stays on the one it is on when it is stopped.
	kissRadioStopAnyScan();
	vfo = &settingsVFOChannel[nonVolatileSettings.currentVFONumber];

	vfo->rxFreq = frequency;
	vfo->txFreq = frequency;
	kissRadioPutMode(vfo, mode);
	if ((squelch != 0) && (mode != KISS_MODE_DMR))
	{
		vfo->sql = (uint8_t) squelch;
	}

	// The VFO screen sets the radio from the VFO when it starts, and marks the
	// VFO to be saved with the settings, as after a frequency typed on it.
	menuSystemPopAllAndDisplaySpecificRootMenu(UI_VFO_MODE, true);
	HRC6000ClearColorCodeSynchronisation(); // as after a frequency typed on the keypad: a colour code held from the last frequency is let go
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	return NULL;
}

// The PC's Scan-skip box. The radio's scan leaves out a channel whose Zone skip
// flag is set when it scans a zone, and one whose All skip flag is set when it
// scans All Channels (uiChannelMode.c); the PC has one box, which sets or
// clears both. The channel is read from the codeplug and written back with
// only those two bits changed, as its details screen does
// (menuChannelDetails.c), and not written when they are as asked already. A
// screen holding unfinished work is not left, and refuses: a channel's details
// open on the radio would write its own copy over this one.
const char *kissRadioSetSkip(int channel, bool skip)
{
	const uint8_t both = (CODEPLUG_CHANNEL_FLAG4_ZONE_SKIP | CODEPLUG_CHANNEL_FLAG4_ALL_SKIP);
	struct_codeplugChannel_t data;

	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE))
	{
		return "transmitting";
	}

	if (kissRadioScreenCanBeLeft(menuSystemGetCurrentMenuNumber()) == false)
	{
		return "menu open";
	}

	if ((channel < CODEPLUG_CHANNELS_MIN) || (channel > CODEPLUG_CHANNELS_MAX) || (codeplugAllChannelsIndexIsInUse(channel) == false))
	{
		return "no such channel";
	}

	codeplugChannelGetDataForIndex(channel, &data);
	if ((data.flag4 & both) != (skip ? both : 0))
	{
		data.flag4 = (uint8_t)(skip ? (data.flag4 | both) : (data.flag4 & ~both));
		if (codeplugChannelSaveDataForIndex(channel, &data) == false)
		{
			return "write failed";
		}
	}

	// The channel screen's copy of the channel it is on: its quick menu
	// writes that copy back to the codeplug, which would undo this.
	if ((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && (channel == uiDataGlobal.currentSelectedChannelNumber))
	{
		channelScreenChannelData.flag4 = (uint8_t)(skip ? (channelScreenChannelData.flag4 | both) : (channelScreenChannelData.flag4 & ~both));
	}

	uiChannelModeScanSkipChanged(channel, skip);
	return NULL;
}
