/*
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * The USB link's view of the rest of the radio: its zones and channels, where
 * it is, its location, changing channel for the PC, the mode, power and
 * squelch of the channel it is on, a channel's scan skip, and new zones and
 * channels written to the codeplug. Modelled on the zone list (menuZoneList.c)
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
#include "functions/decodeListen.h"
#include "functions/aprs.h"
#include "functions/bandScan.h"
#include "functions/channelWatch.h"
#include "functions/codeplug.h"
#include "functions/crossband.h"
#include "functions/dmrData.h"
#include "functions/settings.h"
#include "functions/trx.h"
#include "hardware/HR-C6000.h"
#include "interfaces/adc.h"
#include "io/LEDs.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/uiUtilities.h"
#include <string.h>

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
	ch->rxTone = data.rxTone;
	ch->txTone = data.txTone;
	ch->cc = data.txColor;
	ch->slot = ((codeplugChannelGetFlag(&data, CHANNEL_FLAG_TIMESLOT_TWO) != 0) ? 2 : 1);
	ch->tgList = data.rxGroupList;
	ch->power = data.libreDMR_Power;
	ch->tg = 0;
	if (data.contact != 0)
	{
		struct_codeplugContact_t contact;

		if (codeplugContactGetDataForIndex(data.contact, &contact))
		{
			ch->tg = contact.tgNumber;
		}
	}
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

const uint16_t kissPowerLevels[KISS_POWER_LEVELS] = { 100, 250, 500, 750, 1000, 5000, 10000, 25000, 40000 };

#define KISS_METER_REST_DBM  (-130) // under S0

void kissRadioMeter(bool *rx, bool *tx, int *dBm, int *milliwatts)
{
	uint8_t level = trxGetPowerLevel();

	*rx = (LedRead(LED_GREEN) != 0);
	*tx = (LedRead(LED_RED) != 0);
	// While the band scan has the receiver, there is no reading of the
	// radio's own channel: the meter rests, and does not stay where it was.
	*dBm = (bandScanHasReceiver() ? KISS_METER_REST_DBM : trxGetRSSIdBm(RADIO_DEVICE_PRIMARY));
	*milliwatts = ((level < KISS_POWER_LEVELS) ? kissPowerLevels[level] : 0);
}

int kissRadioTemperature(void)
{
	return getTemperature();
}

bool kissRadioWide(void)
{
	return trxGetBandwidthIs25kHz(); // what the header of the radio's own screen goes by
}

// The talker is the head of the Last Heard list, which lastHeardListUpdate()
// fills from each call's LC, while voice is coming (HR-C6000.c) and the call
// being received is still theirs: the DMR code clears the ID it received when
// the signal goes and when the radio transmits.
bool kissRadioDmrTalker(uint32_t *id, uint32_t *to, bool *privateCall, int *slot, char *name)
{
	LinkItem_t *head = LinkHead;
	const char *text;

	if ((trxGetMode() != RADIO_MODE_DIGITAL) || trxTransmissionEnabled || trxIsTransmitting || (settingsUsbMode == USB_MODE_HOTSPOT) ||
			(HRC6000VoiceIsRecent() == false) || (head == NULL) || (head->id == 0) || ((head->talkGroupOrPcId & 0xFFFFFFU) == 0) ||
			((HRC6000GetReceivedSrcId() & 0xFFFFFFU) != (head->id & 0xFFFFFFU)))
	{
		return false;
	}

	*id = (head->id & 0xFFFFFFU);
	*to = (head->talkGroupOrPcId & 0xFFFFFFU);
	*privateCall = ((head->talkGroupOrPcId >> 24) == PC_CALL_FLAG);
	*slot = (((dmrMonitorCapturedTS != -1) ? dmrMonitorCapturedTS : trxGetDMRTimeSlot()) + 1); // as lastHeardListUpdate() takes it

	// The choice the radio's own screen makes: the contact, or the talker
	// alias when the contact is only "ID:" and the number.
	text = head->contact;
	if ((strncmp(text, "ID:", 3) == 0) && (head->talkerAlias[0] != 0))
	{
		text = head->talkerAlias;
	}
	if (strncmp(text, "ID:", 3) == 0)
	{
		text = "";
	}
	// One line, without the spaces a talker alias is padded with.
	int n = 0;

	for (; (text[n] != 0) && (n < (KISS_RADIO_TALKER_NAME_SIZE - 1)); n++)
	{
		name[n] = ((((uint8_t) text[n]) < 32) || (text[n] == 127)) ? ' ' : text[n];
	}
	while ((n > 0) && (name[n - 1] == ' '))
	{
		n--;
	}
	name[n] = 0;
	return true;
}

uint32_t kissRadioOwnDmrId(void)
{
	return (trxDMRID & 0xFFFFFFU);
}

uint32_t kissRadioUserDmrId(void)
{
	// A codeplug never given one can hold anything there.
	return ((uiDataGlobal.userDMRId <= MAX_TG_OR_PC_VALUE) ? uiDataGlobal.userDMRId : 0);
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

// What the radio is using, which a colour code found on a DMR signal may have
// changed from the channel's (HR-C6000.c, when the CC filter is off).
int kissRadioColourCode(void)
{
	return ((trxGetMode() == RADIO_MODE_DIGITAL) ? (int) trxGetDMRColourCode() : -1);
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

// The scan for a tone, on the VFO or a channel, which keeps moving until a tone is heard.
bool kissRadioToneScanning(void)
{
	return uiDataGlobal.Scan.toneActive;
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

// The radio's zone read again from the codeplug, as the channel screen will
// hold it (sorted by distance when that option is on, which moves a channel's
// place in it), with channel as its last-used channel: after a change of zone,
// or a channel added to the zone the radio is on.
static void kissRadioReadZoneOn(int channel)
{
	int position = 0;

	uiChannelInitializeCurrentZone();
	if (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
	{
		codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, (int16_t) channel);
		return;
	}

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

const char *kissRadioSelect(int zone, int channel)
{
	struct_codeplugZone_t z;
	int position = -1;

	if (crossbandHoldsRadio())
	{
		return "crossband";
	}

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

	kissRadioReadZoneOn(channel);

	// The channel screen reloads the channel when it starts (rxFreq 0 says so),
	// and it starts at once: the radio is on the new channel when this returns.
	// The settings are saved by the main loop a little later, as after a turn
	// of the knob: not here, where a flash write would hold up the link.
	channelScreenChannelData.rxFreq = 0x00;
	menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, true);
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	return NULL;
}

static uint32_t kissToneScanInput; // SCAN tone in=: the repeater input the tone scan listens on, codeplug units; 0 for the channel's own
static uint16_t kissToneScanFrom = CODEPLUG_CSS_TONE_NONE; // Channel Watch's: the tone to carry on from
static uint8_t  kissToneScanSets = TONE_SCAN_SETS_BOTH;    // which tone the one found becomes (uiVFOModeToneScanStart())
static bool     kissToneScanOwnPair = false;               // SCAN tone on=: the side asked for of the channel the radio is on, whichever way round it is on it

// The PC's Scan, Nuisance and Continue buttons. The scan is the channel
// screen's own, worked as its keys work it (uiChannelMode.c): the zone the
// radio is on, the channels the codeplug does not mark to be skipped. A scan
// of the VFO's can be seen and stopped from the PC, not started or moved on;
// the scan for a tone is started on the VFO or a channel.
const char *kissRadioScan(int ask)
{
	bool scanning = (kissRadioScanState() != KISS_SCAN_OFF);
	bool vfo = (menuSystemGetRootMenuNumber() == UI_VFO_MODE);
	bool onChannelScreen = (menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE);

	if (crossbandHoldsRadio() && (ask != KISS_SCAN_ASK_STOP))
	{
		return "crossband";
	}

	switch (ask)
	{
		case KISS_SCAN_ASK_START:
		case KISS_SCAN_ASK_RESUME:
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

			return (uiChannelModeScanStart(ask == KISS_SCAN_ASK_RESUME) ? NULL : "too few channels");

		case KISS_SCAN_ASK_STOP:
			if (scanning)
			{
				channelWatchScanPause(); // one of Channel Watch's: until the next time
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

		// The VFO quick menu's Tone scan, for every tone: the receiver waits
		// for each in turn, and stops on the one a signal heard sends, which
		// becomes the tone the VFO, or the channel, sends and waits for (on a
		// channel, written to the codeplug: uiChannelMode.c). Stopped before
		// that, it keeps the tone it had. On a repeater's input
		// (kissRadioToneScan()), the tone sent only.
		case KISS_SCAN_ASK_TONE:
			if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE))
			{
				return "transmitting";
			}

			if (scanning)
			{
				return "scanning";
			}

			if (kissRadioScreenCanBeLeft(menuSystemGetCurrentMenuNumber()) == false)
			{
				return "menu open";
			}

			if (trxGetMode() != RADIO_MODE_ANALOG)
			{
				return "not FM";
			}

			if (kissRadioTyping())
			{
				return "typing";
			}

			if (vfo == false)
			{
				if (menuSystemGetRootMenuNumber() != UI_CHANNEL_MODE)
				{
					return "menu open";
				}

				// A channel the radio is not really on, or whose tone it does not use.
				if (currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone == 0)
				{
					return "zone empty";
				}

				if (codeplugChannelGetFlag(&channelScreenChannelData, CHANNEL_FLAG_OUT_OF_BAND) != 0)
				{
					return "out of band";
				}

				if (channelScreenChannelData.aprsConfigIndex != 0)
				{
					return "APRS channel";
				}
			}

			if (menuSystemGetCurrentMenuNumber() != menuSystemGetRootMenuNumber())
			{
				menuSystemPopAllAndDisplaySpecificRootMenu(menuSystemGetRootMenuNumber(), true);
			}

			// SCAN tone on=in, on=out: the channel's own input or output,
			// also with reverse repeater on (the Input key). For the input
			// the receiver is then there already. For the output it goes
			// back first, here, after everything that could refuse the scan:
			// reverse repeater ends, and the radio is where it listens.
			if (kissToneScanOwnPair)
			{
				if (kissToneScanSets == TONE_SCAN_SETS_TX)
				{
					kissToneScanInput = currentChannelData->txFreq;
				}
				else if (kissRadioReversed())
				{
					if (vfo)
					{
						uiVFOModeSetReverse(false);
					}
					else
					{
						uiChannelModeSetReverse(false);
					}
				}
			}
			else if (kissRadioReversed())
			{
				if (kissToneScanSets == TONE_SCAN_SETS_BOTH)
				{
					// A plain SCAN tone with the radio on the input: what it
					// hears there is the tone stations send the repeater.
					kissToneScanSets = TONE_SCAN_SETS_TX;
				}
				else if (kissToneScanSets == TONE_SCAN_SETS_RX_FILL)
				{
					// Channel Watch's scan of the output: the receiver there
					// for the scan and back after, reverse repeater left on.
					kissToneScanInput = currentChannelData->rxFreq;
				}
			}

			return (uiVFOModeToneScanStart(kissToneScanInput, kissToneScanSets, kissToneScanFrom) ? NULL : "not FM");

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

		// The way the scan goes, which the Left key turns round at the radio:
		// the Companion's channel keys while the radio scans. Stopped on a
		// channel, or on a frequency of the VFO's scan, it goes on from there
		// that way, and the channel stays in the scan (what Continue did). A
		// scan for a tone goes up or down its list. The VFO's dual watch and
		// its sweep have no way to go.
		case KISS_SCAN_ASK_UP:
		case KISS_SCAN_ASK_DOWN:
			if (scanning == false)
			{
				return "not scanning";
			}

			if (vfo && (uiVFOModeScanHasDirection() == false))
			{
				return "no direction";
			}

			uiDataGlobal.Scan.direction = ((ask == KISS_SCAN_ASK_UP) ? 1 : -1);
			if (uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state == SCAN_STATE_PAUSED))
			{
				if (vfo)
				{
					if (menuSystemGetCurrentMenuNumber() == UI_VFO_MODE)
					{
						(void) uiVFOModeScanMoveOn();
					}
				}
				else if (onChannelScreen)
				{
					(void) uiChannelModeScanMoveOn(false);
				}
			}
			return NULL;

		default:
			return "bad request";
	}
}

int kissRadioScanDirection(void)
{
	return (((kissRadioScanState() != KISS_SCAN_OFF) && (uiDataGlobal.Scan.direction < 0)) ? -1 : 1);
}

// SCAN tone, with in= the repeater input to listen on (Hz; 0 for the
// channel's or the VFO's own receive frequency): what kissRadioScan() says.
const char *kissRadioToneScan(uint32_t inputHz)
{
	const char *why;

	if ((inputHz != 0) && (trxGetBandFromFrequency(inputHz / 10) == FREQUENCY_OUT_OF_BAND))
	{
		return "input out of band";
	}

	kissToneScanInput = inputHz / 10; // as the codeplug counts it
	if ((inputHz != 0) && (kissToneScanSets == TONE_SCAN_SETS_BOTH))
	{
		kissToneScanSets = TONE_SCAN_SETS_TX; // heard on the input: the tone sent, wherever the receiver was
	}
	why = kissRadioScan(KISS_SCAN_ASK_TONE);
	kissToneScanInput = 0;
	kissToneScanSets = TONE_SCAN_SETS_BOTH;
	return why;
}

// SCAN tone on=in, SCAN tone on=out (link version 21): the scan of one side of
// the channel or VFO the radio is on, the frequencies its own. On the input,
// the frequency it transmits on, the tone found becomes the tone sent and
// nothing else; on the output, the tone waited for and nothing else. So the
// two tones of a repeater are found, and set, each by itself. On a simplex
// channel both listen on its one frequency.
const char *kissRadioToneScanSide(bool input)
{
	const char *why;

	if (input && (trxGetBandFromFrequency(currentChannelData->txFreq) == FREQUENCY_OUT_OF_BAND))
	{
		return "input out of band";
	}

	kissToneScanOwnPair = true;
	kissToneScanSets = (input ? TONE_SCAN_SETS_TX : TONE_SCAN_SETS_RX);
	why = kissRadioToneScan(0);
	kissToneScanOwnPair = false;
	return why;
}

// The side the tone scan that runs is for: 'i' the input, 'o' the output,
// 0 for a scan that sets both tones, or none running.
char kissRadioToneScanSideNow(void)
{
	switch (uiVFOModeToneScanSets())
	{
		case TONE_SCAN_SETS_TX:
			return 'i';

		case TONE_SCAN_SETS_RX:
		case TONE_SCAN_SETS_RX_FILL:
			return 'o';

		default:
			return 0;
	}
}

// Channel Watch's tone scan (channelWatch.c), on the watched channel the radio
// has just gone to: the PC's, carried on from the tone the last visit reached.
const char *kissRadioWatchToneScan(uint32_t inputHz, uint16_t fromTone)
{
	const char *why;

	kissToneScanFrom = fromTone;
	kissToneScanSets = ((inputHz == 0) ? TONE_SCAN_SETS_RX_FILL : TONE_SCAN_SETS_TX); // the output's tone is the receive tone: the transmit tone typed stays
	why = kissRadioToneScan(inputHz);
	kissToneScanFrom = CODEPLUG_CSS_TONE_NONE;
	return why;
}

uint16_t kissRadioToneScanAt(void)
{
	return uiVFOModeToneScanAt();
}

uint8_t kissRadioToneScanFound(void)
{
	return uiVFOModeToneScanFoundCount();
}

void kissRadioWatchToneScanEnd(void)
{
	if (kissRadioToneScanning())
	{
		kissRadioStopAnyScan();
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

	if (crossbandHoldsRadio())
	{
		return "crossband"; // it stays where the crossband has it until that is stopped
	}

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

// Reverse repeater as the radio has it now: the VFO's when the radio is on its
// VFO, else the channel screen's, which stays on from channel to channel.
bool kissRadioReversed(void)
{
	int root = menuSystemGetRootMenuNumber();

	if (root == UI_VFO_MODE)
	{
		return uiVFOModeReverseIsOn();
	}

	return ((root == UI_CHANNEL_MODE) && uiDataGlobal.reverseRepeaterChannel);
}

// INPUT on, INPUT off: the Input key of the OpenGD77 Companion. The radio's
// own reverse repeater, switched as # held switches it on a channel; on the
// VFO, where the radio has it only while SK1 and SK2 are held, kept on. A
// scan is stopped first and the radio stays where the scan was, as a key at
// the radio would have it.
const char *kissRadioReverse(bool on)
{
	const char *why = kissRadioChangeRefused(false);
	int root = menuSystemGetRootMenuNumber();

	if (why != NULL)
	{
		return why;
	}

	if (on == kissRadioReversed())
	{
		return NULL; // it is so already
	}

	if (on)
	{
		if (currentChannelData->txFreq == currentChannelData->rxFreq)
		{
			return "simplex";
		}

		if ((trxGetBandFromFrequency(currentChannelData->rxFreq) == FREQUENCY_OUT_OF_BAND) || (trxGetBandFromFrequency(currentChannelData->txFreq) == FREQUENCY_OUT_OF_BAND))
		{
			return "out of band";
		}
	}

	if (kissRadioScanState() != KISS_SCAN_OFF)
	{
		why = kissRadioScan(KISS_SCAN_ASK_STOP);
		if (why != NULL)
		{
			return why;
		}
	}

	if (menuSystemGetCurrentMenuNumber() != root)
	{
		kissRadioShow(root);
	}

	if (root == UI_VFO_MODE)
	{
		uiVFOModeSetReverse(on);
	}
	else
	{
		uiChannelModeSetReverse(on);
	}
	return NULL;
}

// Talkaround as the radio has it now: on the VFO its own check, since tuning
// the VFO ends it there; on a channel the channel screen's.
bool kissRadioTalkaround(void)
{
	int root = menuSystemGetRootMenuNumber();

	if (root == UI_VFO_MODE)
	{
		return uiVFOModeTalkaroundIsOn();
	}

	return ((root == UI_CHANNEL_MODE) && uiDataGlobal.talkaround && (currentChannelData->txFreq != currentChannelData->rxFreq));
}

// TALKAROUND on, TALKAROUND off: the Talk around tick of the OpenGD77
// Companion. The radio's own talkaround, which its Quick Menu has on a
// channel, and here on the VFO as well: it transmits on the frequency it
// listens on, a repeater's output. Refused where the radio may not transmit
// there (the band limits of its Options). A scan is stopped first and the
// radio stays where the scan was, as for INPUT.
const char *kissRadioSetTalkaround(bool on)
{
	const char *why = kissRadioChangeRefused(false);
	int root = menuSystemGetRootMenuNumber();

	if (why != NULL)
	{
		return why;
	}

	if (on == kissRadioTalkaround())
	{
		return NULL; // it is so already
	}

	if (on)
	{
		if (currentChannelData->txFreq == currentChannelData->rxFreq)
		{
			return "simplex";
		}

		if ((trxGetBandFromFrequency(currentChannelData->rxFreq) == FREQUENCY_OUT_OF_BAND) || (trxGetBandFromFrequency(currentChannelData->txFreq) == FREQUENCY_OUT_OF_BAND) ||
				((nonVolatileSettings.txFreqLimited != BAND_LIMITS_NONE) && (trxCheckFrequencyInAmateurBand(currentChannelData->rxFreq) == false)))
		{
			return "out of band";
		}
	}

	if (kissRadioScanState() != KISS_SCAN_OFF)
	{
		why = kissRadioScan(KISS_SCAN_ASK_STOP);
		if (why != NULL)
		{
			return why;
		}
	}

	if (menuSystemGetCurrentMenuNumber() != root)
	{
		kissRadioShow(root);
	}

	if (root == UI_VFO_MODE)
	{
		uiVFOModeSetTalkaround(on);
	}
	else
	{
		uiChannelModeSetTalkaround(on);
	}
	return NULL;
}

// The time slot set as star sets it, held over the contact's own until star
// is held down. The pick is noted before the slot is set: with the TS filter
// off, the resync that comes with the slot then locks on the slot asked for
// and stays there (hrc6000TimeSlotIsHeld() in HR-C6000.c), where it used to
// swap to whichever slot the radio was not listening to.
static void kissRadioHoldSlot(Channel_t which, int slot)
{
	if ((slot - 1) != trxGetDMRTimeSlot())
	{
		tsSetManualOverride(which, (int8_t) slot);
		trxSetDMRTimeSlot((slot - 1), true);
		if ((nonVolatileSettings.overrideTG == 0) && ((currentContactData.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00))
		{
			tsSetContactHasBeenOverriden(which, true);
		}
		disableAudioAmp(AUDIO_AMP_MODE_RF);
		lastHeardClearLastID();
	}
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

	kissRadioHoldSlot(which, slot);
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

// The colour code as the channel's details set it (menuChannelDetails.c), and
// as the GD77S's CC key does on the channel screen (uiChannelMode.c): in the
// copy the radio works from, which a change of channel reads afresh. A colour
// code held from a signal is let go, as after a frequency typed in.
const char *kissRadioSetColourCode(int cc)
{
	const char *why = kissRadioChangeRefused(true);
	int root = menuSystemGetRootMenuNumber();

	if ((cc < 0) || (cc > 15))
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

	currentChannelData->txColor = (uint8_t) cc;
	trxSetDMRColourCode(currentChannelData->txColor);
	HRC6000ClearColorCodeSynchronisation();
	lastHeardClearLastID();
	if (root == UI_VFO_MODE)
	{
		settingsSetVFODirty();
	}

	announceItem(PROMPT_SEQUENCE_CC, PROMPT_THRESHOLD_3);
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

// What the radio calls on DMR when its PTT is pressed: a talk group, or with
// its top byte not 0 (PC_CALL_FLAG, HR-C6000.h) the ID of a private call. 0
// on FM.
uint32_t kissRadioTalkGroup(void)
{
	return ((trxGetMode() == RADIO_MODE_DIGITAL) ? trxTalkGroupOrPcId : 0);
}

// SELECT with the time slot, colour code and talk group a DMR station was
// heard on (link version 24), so that one request puts the radio where the
// station is: the channel as kissRadioSelect() sets it; then the talk group,
// as Left and Right pick it when the channel's TG list holds it, and as one
// typed in (Hash) when not; the colour code as CC sets it; and the time slot
// held as star holds it. The talk group is put first: the channel screen
// shown again to take it sets the colour code and the slot from the channel.
// Asked of an FM channel, the radio is left where it is: "FM".
const char *kissRadioSelectDmr(int zone, int channel, int slot, int cc, int tg)
{
	const char *why;
	bool asked = ((slot != 0) || (cc >= 0) || (tg != 0));

	if ((slot < 0) || (slot > 2) || (cc < -1) || (cc > 15) || (tg < 0) || (tg > MAX_TG_OR_PC_VALUE))
	{
		return "bad request";
	}

	if (asked)
	{
		struct_codeplugChannel_t data;

		if (uiDataGlobal.dmrDisabled)
		{
			return "no DMR";
		}

		if ((channel >= CODEPLUG_CHANNELS_MIN) && (channel <= CODEPLUG_CHANNELS_MAX) && codeplugAllChannelsIndexIsInUse(channel))
		{
			codeplugChannelGetDataForIndex(channel, &data);
			if (data.chMode != RADIO_MODE_DIGITAL)
			{
				return "FM";
			}
		}
	}

	why = kissRadioSelect(zone, channel);
	if ((why != NULL) || (asked == false))
	{
		return why;
	}

	if ((tg != 0) && (trxTalkGroupOrPcId != (uint32_t) tg))
	{
		struct_codeplugContact_t contact;
		int place = -1;

		for (int i = 0; i < currentRxGroupData.NOT_IN_CODEPLUG_numTGsInGroup; i++)
		{
			if ((currentRxGroupData.NOT_IN_CODEPLUG_contactsTG[i] == (uint32_t) tg) &&
					codeplugContactGetDataForIndex(currentRxGroupData.contacts[i], &contact) && (contact.callType == CONTACT_CALLTYPE_TG))
			{
				place = i;
				break;
			}
		}

		if (place >= 0)
		{
			settingsSet(nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE], (int16_t) place);
			settingsSet(nonVolatileSettings.overrideTG, 0);
		}
		else
		{
			setOverrideTGorPC((uint32_t) tg, false);
		}
		menuPrivateCallClear();
		kissRadioShow(UI_CHANNEL_MODE);
	}

	if ((cc >= 0) && ((currentChannelData->txColor != (uint8_t) cc) || (trxGetDMRColourCode() != (uint8_t) cc)))
	{
		currentChannelData->txColor = (uint8_t) cc;
		trxSetDMRColourCode(currentChannelData->txColor);
		HRC6000ClearColorCodeSynchronisation();
	}

	if (slot != 0)
	{
		kissRadioHoldSlot(CHANNEL_CHANNEL, slot);
	}

	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	uiChannelModeUpdateScreen(0);
	return NULL;
}

// Whether the radio has a tone: none, one of its CTCSS tones, or one of its
// DCS codes (inverted or not). KISS_TONE_KEEP is not a tone.
static bool kissRadioHasTone(int tone)
{
	if (tone == CODEPLUG_CSS_TONE_NONE)
	{
		return true;
	}

	if ((tone > 0) && ((tone & CSS_TYPE_DCS_MASK) == 0))
	{
		for (int i = 0; i < TRX_NUM_CTCSS; i++)
		{
			if (TRX_CTCSSTones[i] == tone)
			{
				return true;
			}
		}
		return false;
	}

	if ((tone > 0) && (tone & CSS_TYPE_DCS))
	{
		for (int i = 0; i < TRX_NUM_DCS; i++)
		{
			if (TRX_DCSCodes[i] == (tone & ~CSS_TYPE_DCS_MASK))
			{
				return true;
			}
		}
	}
	return false;
}

// A frequency typed in by hand, as on the VFO screen's keypad, with the mode
// and the squelch that go with it. The radio receives and transmits on it
// unless the PC gives a frequency to transmit on (txHz): without one, a shift
// left in the VFO from an earlier repeater would put the transmitter somewhere
// the PC does not show. The tones are set when the PC gives them (a repeater
// named in an APRS packet); otherwise the VFO's stay. So do its colour code
// and time slot unless the PC gives them (a DMR repeater), and its talk group
// unless the PC gives one (tg, link version 24: a DMR station heard on the
// VFO), which is set as one typed in on the radio (Hash).
const char *kissRadioTune(int hz, int mode, int squelch, int txHz, int txTone, int rxTone, int cc, int slot, int tg)
{
	const char *why = kissRadioChangeRefused(false);
	Channel_t which;
	struct_codeplugChannel_t *vfo;
	uint32_t frequency = (uint32_t)(hz / 10); // as the codeplug counts it
	uint32_t txFrequency = ((txHz != 0) ? (uint32_t)(txHz / 10) : frequency);

	if ((hz <= 0) || (txHz < 0) || (mode < KISS_MODE_FM) || (mode > KISS_MODE_DMR) ||
			((squelch != 0) && ((squelch < CODEPLUG_MIN_VARIABLE_SQUELCH) || (squelch > CODEPLUG_MAX_VARIABLE_SQUELCH))) ||
			((txTone != KISS_TONE_KEEP) && (kissRadioHasTone(txTone) == false)) ||
			((rxTone != KISS_TONE_KEEP) && (kissRadioHasTone(rxTone) == false)) ||
			(cc < -1) || (cc > 15) || (slot < 0) || (slot > 2) || (tg < 0) || (tg > MAX_TG_OR_PC_VALUE))
	{
		return "bad request";
	}

	if (why != NULL)
	{
		return why;
	}

	if ((trxGetBandFromFrequency(frequency) == FREQUENCY_OUT_OF_BAND) || (trxGetBandFromFrequency(txFrequency) == FREQUENCY_OUT_OF_BAND))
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
	which = (Channel_t)(CHANNEL_VFO_A + nonVolatileSettings.currentVFONumber);
	vfo = &settingsVFOChannel[nonVolatileSettings.currentVFONumber];

	vfo->rxFreq = frequency;
	vfo->txFreq = txFrequency;
	if (txTone != KISS_TONE_KEEP)
	{
		vfo->txTone = (uint16_t) txTone;
	}
	if (rxTone != KISS_TONE_KEEP)
	{
		vfo->rxTone = (uint16_t) rxTone;
	}
	kissRadioPutMode(vfo, mode);

	// A repeater (a tone, or a frequency to transmit on of its own) is for
	// talking: a VFO with APRS on has its tones wiped each time it is loaded
	// (uiVFOModeLoadChannelData()), and would send its beacons into the
	// repeater, so APRS comes off the VFO. A simplex frequency without a
	// tone keeps it: the VFO may be set for APRS on 144.390.
	if ((mode != KISS_MODE_DMR) &&
			(((txTone != KISS_TONE_KEEP) && (txTone != CODEPLUG_CSS_TONE_NONE)) ||
			 ((rxTone != KISS_TONE_KEEP) && (rxTone != CODEPLUG_CSS_TONE_NONE)) ||
			 (txFrequency != frequency)))
	{
		vfo->aprsConfigIndex = 0;
	}

	if ((squelch != 0) && (mode != KISS_MODE_DMR))
	{
		vfo->sql = (uint8_t) squelch;
	}
	if ((cc >= 0) && (mode == KISS_MODE_DMR))
	{
		vfo->txColor = (uint8_t) cc;
	}
	if ((slot != 0) && (mode == KISS_MODE_DMR))
	{
		codeplugChannelSetFlag(vfo, CHANNEL_FLAG_TIMESLOT_TWO, ((slot == 2) ? 1 : 0));
	}
	if ((tg != 0) && (mode == KISS_MODE_DMR))
	{
		setOverrideTGorPC((uint32_t) tg, false); // the VFO screen takes it when it starts, below
		menuPrivateCallClear();
	}

	// The VFO screen sets the radio from the VFO when it starts, and marks the
	// VFO to be saved with the settings, as after a frequency typed on it.
	menuSystemPopAllAndDisplaySpecificRootMenu(UI_VFO_MODE, true);
	HRC6000ClearColorCodeSynchronisation(); // as after a frequency typed on the keypad: a colour code held from the last frequency is let go

	// A colour code still held from the last frequency kept the screen from
	// setting the VFO's; and the time slot the VFO's contact gives, or one
	// held from before, would win over the VFO's own: both set as asked.
	if (mode == KISS_MODE_DMR)
	{
		if (cc >= 0)
		{
			trxSetDMRColourCode(vfo->txColor);
		}
		if (slot != 0)
		{
			kissRadioHoldSlot(which, slot);
		}
	}
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	if ((mode == KISS_MODE_DMR) && ((cc >= 0) || (slot != 0)))
	{
		uiVFOModeUpdateScreen(0);
	}
	return NULL;
}

// The PC following a satellite (TRACK), every few seconds through a pass, as
// calculateActiveSatelliteData() of the radio's own Satellite screen moves
// its receiver: the two frequencies into the VFO and into the receiver, the
// signal reading held off for the moment the receiver is disturbed, and the
// VFO screen drawn again when it is the one showing. Unlike TUNE no screen is
// started again, so whatever the person at the radio has open stays open,
// and a packet of the PC's that waits for a quiet moment is not in the way:
// it is for the satellite, and goes out on the frequency of the moment it
// leaves. The tone sent is read from the VFO each time the radio is keyed
// (uiTxScreen.c), so it only has to be put there.
const char *kissRadioTrack(int rxHz, int txHz, int txTone)
{
	struct_codeplugChannel_t *vfo = &settingsVFOChannel[nonVolatileSettings.currentVFONumber];
	uint32_t rx = (uint32_t)((rxHz + 5) / 10); // as the codeplug counts it
	uint32_t tx = (uint32_t)((txHz + 5) / 10);

	if ((rxHz <= 0) || (txHz <= 0) || ((txTone != KISS_TONE_KEEP) && (kissRadioHasTone(txTone) == false)))
	{
		return "bad request";
	}

	if (crossbandHoldsRadio())
	{
		return "crossband";
	}

	// On a stored channel, or with a screen in front that has taken the
	// receiver for itself (the radio's own Satellite screen works from a
	// channel of its own).
	if ((menuSystemGetRootMenuNumber() != UI_VFO_MODE) || (currentChannelData != vfo))
	{
		return "not VFO";
	}

	if ((vfo->chMode != RADIO_MODE_ANALOG) || (trxGetMode() != RADIO_MODE_ANALOG))
	{
		return "not FM";
	}

	// A transmission ends on the frequency it began on, as on the radio's
	// own Satellite screen.
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE) || (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN))
	{
		return "transmitting";
	}

	if (kissRadioScanState() != KISS_SCAN_OFF)
	{
		return "scanning";
	}

	if ((trxGetBandFromFrequency(rx) == FREQUENCY_OUT_OF_BAND) || (trxGetBandFromFrequency(tx) == FREQUENCY_OUT_OF_BAND))
	{
		return "out of band";
	}

	if (txTone != KISS_TONE_KEEP)
	{
		vfo->txTone = (uint16_t) txTone;
	}

	if ((vfo->rxFreq != rx) || (vfo->txFreq != tx))
	{
		vfo->rxFreq = rx;
		vfo->txFreq = tx;
		trxSetFrequency(rx, tx, DMR_MODE_AUTO);
		trxPostponeReadRSSIAndNoise(100);

		// Not over digits half typed: they are drawn where the frequency is.
		if ((menuSystemGetCurrentMenuNumber() == UI_VFO_MODE) && (uiDataGlobal.FreqEnter.index == 0))
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			uiVFOModeUpdateScreen(0);
		}
	}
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

const char *kissRadioSetSsid(int ssid)
{
	codeplugAPRS_Config_t config;
	char name[] = "APRS1";
	int index = currentChannelData->aprsConfigIndex;

	if ((ssid < 0) || (ssid > 15))
	{
		return "bad request";
	}

	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE))
	{
		return "transmitting";
	}

	if (kissRadioScreenCanBeLeft(menuSystemGetCurrentMenuNumber()) == false)
	{
		return "menu open"; // its APRS settings may be open, and would write their copy back
	}

	// The configuration aprsGetSender() reads: the channel's, else the first.
	if ((index == 0) || (codeplugAPRSGetDataForIndex(index, &config) == false))
	{
		index = 1;
		if ((codeplugAPRSConfigGetCount() == 0) || (codeplugAPRSGetDataForIndex(1, &config) == false))
		{
			// None yet: the one the radio's menu would make, which sends what
			// the radio sends without one (WIDE1-1,WIDE2-1), with this SSID.
			memset(&config, 0, sizeof(config));
			codeplugUtilConvertStringToBuf(name, config.name, 8);
			memcpy(config.paths[0].name, "WIDE1", 5);
			config.paths[0].SSID = 1;
			memcpy(config.paths[1].name, "WIDE2", 5);
			config.paths[1].SSID = 1;
			config.iconTable = 0;
			config.iconIndex = (uint8_t) ('[' - '!');
			config.senderSSID = 0xFF; // written below, whatever the SSID
		}
	}

	if (config.senderSSID != (uint8_t) ssid)
	{
		config.senderSSID = (uint8_t) ssid;
		if (codeplugAPRSSetDataForIndex(index, &config) == false)
		{
			return "write failed";
		}
		aprsBeaconingResetTimers(); // the beacon re-reads its channel's config, in case it is this one
	}

	return NULL;
}

// ---------------------------------------------------------------------------
// The PC's New key: a zone or a channel added to the codeplug, as Radio Setup's
// New zone and New channel add them (menuChannelZone.c, TA8BMO).
// ---------------------------------------------------------------------------

// A codeplug write for the PC: not while the radio transmits, nor from under a
// screen holding work of its own, as for SKIP.
static const char *kissRadioWriteRefused(void)
{
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE))
	{
		return "transmitting";
	}

	if (kissRadioScreenCanBeLeft(menuSystemGetCurrentMenuNumber()) == false)
	{
		return "menu open";
	}

	return NULL;
}

// A name the radio can show: 1 to 16 of the characters of its font.
static bool kissRadioNameIsGood(const char *name)
{
	size_t n = strlen(name);

	if ((n == 0) || (n > 16))
	{
		return false;
	}

	for (size_t i = 0; i < n; i++)
	{
		if ((name[i] < ' ') || (name[i] > '~'))
		{
			return false;
		}
	}
	return true;
}

const char *kissRadioSetCallsign(const char *call)
{
	const char *why = kissRadioWriteRefused(); // Radio Setup's own Callsign may be open
	size_t n = strlen(call);
	char wanted[9];
	char kept[9];

	if ((n == 0) || (n > 8))
	{
		return "bad request";
	}

	for (size_t i = 0; i <= n; i++)
	{
		char c = call[i];

		if ((c >= 'a') && (c <= 'z'))
		{
			c = (char) (c - 'a' + 'A');
		}
		if ((i < n) && (((c < 'A') || (c > 'Z')) && ((c < '0') || (c > '9'))))
		{
			return "bad request";
		}
		wanted[i] = c;
	}

	if (why != NULL)
	{
		return why;
	}

	codeplugGetRadioName(kept);
	if ((strcmp(kept, wanted) != 0) && (codeplugSetRadioName(wanted) == false))
	{
		return "write failed";
	}
	return NULL;
}

const char *kissRadioSetDmrId(int id)
{
	const char *why = kissRadioWriteRefused();
	uint32_t channelId = 0;

	if ((id < 1) || (id > MAX_TG_OR_PC_VALUE))
	{
		return "bad request";
	}

	if (why != NULL)
	{
		return why;
	}

	if (codeplugGetUserDMRID() != (uint32_t) id)
	{
		codeplugSetUserDMRID((uint32_t) id);
		if (codeplugGetUserDMRID() != (uint32_t) id)
		{
			return "write failed";
		}
	}
	uiDataGlobal.userDMRId = (uint32_t) id;

	// In use at once, as the channel and VFO screens choose it when they set
	// the radio up: the channel's own, when it has one.
	uiDataGlobal.manualOverrideDMRId = 0;
	if (trxGetMode() != RADIO_MODE_ANALOG)
	{
		channelId = codeplugChannelGetOptionalDMRID(currentChannelData);
	}
	trxDMRID = ((channelId != 0) ? channelId : uiDataGlobal.userDMRId);
	return NULL;
}

// After a write, a screen that only shows something (the zone list among them,
// which counts the zones when it opens) gives way to the channel or VFO
// screen, as Radio Setup goes back to it after a change.
static void kissRadioBackToRoot(void)
{
	int root = menuSystemGetRootMenuNumber();

	if (menuSystemGetCurrentMenuNumber() != root)
	{
		kissRadioShow(root);
	}
}

bool kissRadioTgListName(int n, char *name)
{
	struct_codeplugRxGroup_t group;

	if ((n < 1) || (n > KISS_RADIO_TG_LISTS) || (codeplugRxGroupGetDataForIndex(n, &group) == false))
	{
		return false;
	}
	codeplugUtilConvertBufToString(group.name, name, 16);
	return true;
}

// Member i (from 0) of TG list n: its talk group and its contact's name.
bool kissRadioTgListMember(int n, int i, uint32_t *tg, char *name)
{
	struct_codeplugRxGroup_t group;
	struct_codeplugContact_t contact;

	if ((n < 1) || (n > KISS_RADIO_TG_LISTS) || (i < 0) || (codeplugRxGroupGetDataForIndex(n, &group) == false) ||
			(i >= group.NOT_IN_CODEPLUG_numTGsInGroup) || (codeplugContactGetDataForIndex(group.contacts[i], &contact) == false))
	{
		return false;
	}
	*tg = contact.tgNumber;
	codeplugUtilConvertBufToString(contact.name, name, 16);
	return true;
}

// The DMR channels whose TG list is n: one pass over the channels in use.
int kissRadioTgListUsers(int n)
{
	struct_codeplugChannel_t data;
	int users = 0;

	for (int index = CODEPLUG_CHANNELS_MIN; index <= CODEPLUG_CHANNELS_MAX; index++)
	{
		if (codeplugAllChannelsIndexIsInUse(index))
		{
			codeplugChannelGetDataForIndex(index, &data);
			if ((data.chMode == RADIO_MODE_DIGITAL) && (data.rxGroupList == n))
			{
				users++;
			}
		}
	}
	return users;
}

const char *kissRadioNewZone(const char *name)
{
	char existing[KISS_RADIO_NAME_SIZE];
	int realZones = (codeplugZonesGetCount() - 1); // the last is All Channels
	const char *why = kissRadioWriteRefused();

	if (kissRadioNameIsGood(name) == false)
	{
		return "bad request";
	}

	if (why != NULL)
	{
		return why;
	}

	for (int n = 0; n < realZones; n++)
	{
		if (kissRadioZoneName(n, existing) && (strcmp(existing, name) == 0))
		{
			return "name exists";
		}
	}

	// It goes after the last zone, so the others keep their numbers; All
	// Channels moves up one, and the radio with it when it is on it.
	if (codeplugZoneCreate(name) < 0)
	{
		return "no room";
	}

	uiChannelInitializeCurrentZone();
	kissRadioBackToRoot();
	return NULL;
}

// The contact for a talk group: one already in the codeplug for it, or one
// made for it, named given (NULL: "TG 3100", as the radio's own contact
// details would offer). 0 when there is no room for one, -1 when the write
// failed.
static int kissRadioContactNamed(int tg, const char *given)
{
	struct_codeplugContact_t contact;
	int index;
	char name[KISS_RADIO_NAME_SIZE];

	if (codeplugContactIndexByTGorPC((uint32_t) tg, CONTACT_CALLTYPE_TG, &contact, 0) >= 0)
	{
		return contact.NOT_IN_CODEPLUGDATA_indexNumber;
	}

	// codeplugContactGetFreeIndex() looks before the start of its table when
	// the codeplug has no contacts at all.
	index = (((codeplugContactsGetCount(0) + codeplugContactsGetCount(1) + codeplugContactsGetCount(2)) == 0) ? 1 : codeplugContactGetFreeIndex());
	if (index <= 0)
	{
		return 0;
	}

	memset(&contact, 0xFF, sizeof(contact));
	if (given != NULL)
	{
		snprintf(name, sizeof(name), "%s", given);
	}
	else
	{
		snprintf(name, sizeof(name), "TG %d", tg);
	}
	codeplugUtilConvertStringToBuf(name, contact.name, 16);
	contact.tgNumber = (uint32_t) tg;
	contact.callType = CONTACT_CALLTYPE_TG;
	contact.callRxTone = 0;
	contact.ringStyle = 0;
	contact.reserve1 = 0xFF; // no time slot of its own: the channel's
	return ((codeplugContactSaveDataForIndex(index, &contact) != 0) ? index : -1);
}

// The contact a new DMR channel transmits to.
static int kissRadioContactFor(int tg)
{
	return kissRadioContactNamed(tg, NULL);
}

// The PC's name for a talk group: the group-call contact for it renamed (not
// written when it has that name already), or made with that name.
const char *kissRadioNameTalkGroup(int tg, const char *name)
{
	struct_codeplugContact_t contact;
	char was[KISS_RADIO_NAME_SIZE];
	int index;
	const char *why;

	if ((tg < 1) || (tg > 16777215) || (kissRadioNameIsGood(name) == false))
	{
		return "bad request";
	}

	why = kissRadioWriteRefused();
	if (why != NULL)
	{
		return why;
	}

	if (codeplugContactIndexByTGorPC((uint32_t) tg, CONTACT_CALLTYPE_TG, &contact, 0) >= 0)
	{
		codeplugUtilConvertBufToString(contact.name, was, 16);
		if (strcmp(was, name) == 0)
		{
			return NULL;
		}
		index = contact.NOT_IN_CODEPLUGDATA_indexNumber;
		codeplugUtilConvertStringToBuf((char *) name, contact.name, 16);
		if (codeplugContactSaveDataForIndex(index, &contact) == 0)
		{
			return "write failed";
		}
	}
	else
	{
		index = kissRadioContactNamed(tg, name);
		if (index == 0)
		{
			return "contacts full";
		}
		if (index < 0)
		{
			return "write failed";
		}
	}

	// The radio showing that talk group: its name read again with the channel.
	if ((currentContactData.callType == CONTACT_CALLTYPE_TG) && (currentContactData.tgNumber == (uint32_t) tg) &&
			(menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && (uiDataGlobal.Scan.active == false) && (kissRadioTyping() == false))
	{
		channelScreenChannelData.rxFreq = 0x00;
		kissRadioShow(UI_CHANNEL_MODE);
		return NULL;
	}

	kissRadioBackToRoot();
	return NULL;
}

// The PC's talk groups for a channel: TG list n written with these talk
// groups, in this order, and this name. Everything is checked before anything
// is written; contacts are found or made first, the list written last, so a
// refusal or a failed contact leaves the list as it was.
const char *kissRadioSetTgList(int n, const uint32_t *tgs, int count, const char *name)
{
	struct_codeplugContact_t contact;
	uint16_t contacts[KISS_RADIO_TG_LIST_SIZE];
	int need = 0;
	const char *why;

	if ((n < 1) || (n > KISS_RADIO_TG_LISTS) || (count < 1) || (count > KISS_RADIO_TG_LIST_SIZE) || (kissRadioNameIsGood(name) == false))
	{
		return "bad request";
	}
	for (int i = 0; i < count; i++)
	{
		if ((tgs[i] < 1) || (tgs[i] > 16777215))
		{
			return "bad request";
		}
	}

	why = kissRadioWriteRefused();
	if (why != NULL)
	{
		return why;
	}
	if (kissRadioTyping())
	{
		return "typing"; // the channel screen may be read again under the digits
	}

	for (int i = 0; i < count; i++)
	{
		if (codeplugContactIndexByTGorPC(tgs[i], CONTACT_CALLTYPE_TG, &contact, 0) < 0)
		{
			need++;
		}
	}
	if (need > (CODEPLUG_CONTACTS_MAX - (codeplugContactsGetCount(0) + codeplugContactsGetCount(1) + codeplugContactsGetCount(2))))
	{
		return "contacts full";
	}

	for (int i = 0; i < count; i++)
	{
		int index = kissRadioContactFor((int) tgs[i]);

		if (index == 0)
		{
			return "contacts full";
		}
		if (index < 0)
		{
			return "write failed";
		}
		contacts[i] = (uint16_t) index;
	}

	if (codeplugRxGroupSaveDataForIndex(n, name, contacts, count) == false)
	{
		return "write failed";
	}

	// The radio's own copy of the list, when it holds this one: read again,
	// now on the channel screen (not while it scans: each channel is read as
	// the scan comes to it), at the next channel otherwise.
	if (lastLoadedRxGroup == n)
	{
		lastLoadedRxGroup = -1;
		if ((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && (uiDataGlobal.Scan.active == false))
		{
			channelScreenChannelData.rxFreq = 0x00;
			kissRadioShow(UI_CHANNEL_MODE);
			return NULL;
		}
	}

	kissRadioBackToRoot();
	return NULL;
}

// What NEWCH and EDITCH both refuse, in the order they refuse it: a channel
// that cannot be, then the radio's state, then a frequency it cannot use.
static const char *kissRadioChannelRefused(const kissRadioNewChannel_t *ch)
{
	bool dmr = (ch->mode == KISS_MODE_DMR);
	const char *why = kissRadioWriteRefused();

	if ((kissRadioNameIsGood(ch->name) == false) || (ch->rxHz <= 0) || (ch->txHz <= 0) ||
			(ch->mode < KISS_MODE_FM) || (ch->mode > KISS_MODE_DMR) ||
			((dmr == false) && ((kissRadioHasTone(ch->rxTone) == false) || (kissRadioHasTone(ch->txTone) == false))) ||
			(dmr && ((ch->cc < 0) || (ch->cc > 15) || (ch->slot < 1) || (ch->slot > 2) ||
					(ch->tg < 0) || (ch->tg > 16777215) || (ch->tgList < 0) || (ch->tgList > KISS_RADIO_TG_LISTS))))
	{
		return "bad request";
	}

	if (why != NULL)
	{
		return why;
	}

	if (kissRadioTyping())
	{
		return "typing"; // the channel screen may be read again under the digits
	}

	if ((trxGetBandFromFrequency((uint32_t)(ch->rxHz / 10)) == FREQUENCY_OUT_OF_BAND) || (trxGetBandFromFrequency((uint32_t)(ch->txHz / 10)) == FREQUENCY_OUT_OF_BAND))
	{
		return "out of band";
	}

	return NULL;
}

// Everything is checked before anything is written, so a refusal leaves the
// codeplug as it was. Then, as menuChannelZone.c does: the contact if one is
// needed, the channel, its in-use bit, the zone.
const char *kissRadioNewChannel(const kissRadioNewChannel_t *ch)
{
	struct_codeplugZone_t zone;
	struct_codeplugRxGroup_t group;
	struct_codeplugChannel_t data;
	bool dmr = (ch->mode == KISS_MODE_DMR);
	uint32_t rx = (uint32_t)(ch->rxHz / 10); // as the codeplug counts it
	uint32_t tx = (uint32_t)(ch->txHz / 10);
	bool intoZone;
	bool onAll;
	int contact = 0;
	int index;
	const char *why = kissRadioChannelRefused(ch);

	if (why != NULL)
	{
		return why;
	}

	if ((ch->zone < 0) || (ch->zone >= codeplugZonesGetCount()) || (codeplugZoneGetDataForNumber(ch->zone, &zone) == false))
	{
		return "no such zone";
	}

	intoZone = (CODEPLUG_ZONE_IS_ALLCHANNELS(zone) == false);
	if (intoZone && ((zone.NOT_IN_CODEPLUGDATA_indexNumber < 0) || (zone.NOT_IN_CODEPLUGDATA_numChannelsInZone >= codeplugChannelsPerZone)))
	{
		return "zone full";
	}

	if (dmr && (ch->tgList != 0) && (codeplugRxGroupGetDataForIndex(ch->tgList, &group) == false))
	{
		return "no such TG list";
	}

	for (index = CODEPLUG_CHANNELS_MIN; index <= CODEPLUG_CHANNELS_MAX; index++)
	{
		if (codeplugAllChannelsIndexIsInUse(index) == false)
		{
			break;
		}
	}

	if (index > CODEPLUG_CHANNELS_MAX)
	{
		return "no room";
	}

	if (dmr && (ch->tg != 0))
	{
		contact = kissRadioContactFor(ch->tg);
		if (contact == 0)
		{
			return "contacts full";
		}
		if (contact < 0)
		{
			return "write failed";
		}
	}

	// Master power, master squelch, no time-out, no APRS: as a new channel on
	// the radio itself.
	memset(&data, 0, sizeof(data));
	codeplugUtilConvertStringToBuf((char *) ch->name, data.name, 16);
	data.rxFreq = rx;
	data.txFreq = tx;
	data.NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 = -1;
	if (dmr)
	{
		data.chMode = RADIO_MODE_DIGITAL;
		data.rxTone = CODEPLUG_CSS_TONE_NONE;
		data.txTone = CODEPLUG_CSS_TONE_NONE;
		data.txColor = (uint8_t) ch->cc;
		data.contact = (uint16_t) contact;
		data.rxGroupList = (uint8_t) ch->tgList;
		codeplugChannelSetFlag(&data, CHANNEL_FLAG_TIMESLOT_TWO, ((ch->slot == 2) ? 1 : 0));
	}
	else
	{
		data.chMode = RADIO_MODE_ANALOG;
		data.rxTone = (uint16_t) ch->rxTone;
		data.txTone = (uint16_t) ch->txTone;
		data.txColor = 1;
		data.flag4 = ((ch->mode == KISS_MODE_FM) ? CODEPLUG_CHANNEL_FLAG4_BW_25K : 0);
	}
	if (ch->power > 0)
	{
		data.libreDMR_Power = (uint8_t) ch->power;
	}
	if (ch->rxOnly > 0)
	{
		codeplugChannelSetFlag(&data, CHANNEL_FLAG_RX_ONLY, 1);
	}

	if (codeplugChannelSaveDataForIndex(index, &data) == false)
	{
		return "write failed";
	}
	codeplugAllChannelsIndexSetUsed(index);

	if (intoZone && (codeplugZoneAddChannelToZoneAndSave(index, &zone) == false))
	{
		return "write failed"; // the channel is in All Channels, not in the zone
	}

	// The radio's own copy of the zone it is on, when the channel went into
	// it (every channel goes into All Channels): read again, so that the knob
	// reaches the new channel and the VFO's New channel adds to the zone as it
	// is now. A scan under way counts its channels again and goes on; without
	// one the channel screen starts again on the channel it was on.
	onAll = (nonVolatileSettings.currentZone == (codeplugZonesGetCount() - 1));
	if (onAll || (intoZone && (ch->zone == nonVolatileSettings.currentZone)))
	{
		kissRadioReadZoneOn(uiDataGlobal.currentSelectedChannelNumber);
		if (menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE)
		{
			if (uiDataGlobal.Scan.active)
			{
				uiChannelModeScanSkipChanged(index, false);
			}
			else
			{
				channelScreenChannelData.rxFreq = 0x00;
				kissRadioShow(UI_CHANNEL_MODE);
				return NULL;
			}
		}
	}

	kissRadioBackToRoot();
	return NULL;
}

// The channel is read, changed in what the New key's window sets, and written
// back, as its details screen does (menuChannelDetails.c): squelch, APRS, the
// skip flags and the rest stay, and the power and receive only when not said. On FM the colour code, contact and
// TG list are left as they were, for a channel turned back to DMR.
const char *kissRadioEditChannel(int channel, const kissRadioNewChannel_t *ch)
{
	struct_codeplugRxGroup_t group;
	struct_codeplugChannel_t data;
	bool dmr = (ch->mode == KISS_MODE_DMR);
	const char *why = kissRadioChannelRefused(ch);

	if (why != NULL)
	{
		return why;
	}

	if ((channel < CODEPLUG_CHANNELS_MIN) || (channel > CODEPLUG_CHANNELS_MAX) || (codeplugAllChannelsIndexIsInUse(channel) == false))
	{
		return "no such channel";
	}

	if (dmr && (ch->tgList != 0) && (codeplugRxGroupGetDataForIndex(ch->tgList, &group) == false))
	{
		return "no such TG list";
	}

	// A tone scan on the channel would go on over what is written here.
	if (kissRadioToneScanning())
	{
		kissRadioStopAnyScan();
	}

	codeplugChannelGetDataForIndex(channel, &data);

	if (dmr)
	{
		struct_codeplugContact_t contact;
		bool same = false;

		// The contact it has is kept when it is for that number already (a
		// private call among them): a new one only for another talk group.
		if ((ch->tg != 0) && (data.contact != 0) && codeplugContactGetDataForIndex(data.contact, &contact))
		{
			same = (contact.tgNumber == (uint32_t) ch->tg);
		}

		if (same == false)
		{
			int index = ((ch->tg != 0) ? kissRadioContactFor(ch->tg) : 0);

			if ((ch->tg != 0) && (index == 0))
			{
				return "contacts full";
			}
			if (index < 0)
			{
				return "write failed";
			}
			data.contact = (uint16_t) index;
		}

		data.chMode = RADIO_MODE_DIGITAL;
		data.rxTone = CODEPLUG_CSS_TONE_NONE;
		data.txTone = CODEPLUG_CSS_TONE_NONE;
		data.txColor = (uint8_t) ch->cc;
		data.rxGroupList = (uint8_t) ch->tgList;
		codeplugChannelSetFlag(&data, CHANNEL_FLAG_TIMESLOT_TWO, ((ch->slot == 2) ? 1 : 0));
	}
	else
	{
		data.chMode = RADIO_MODE_ANALOG;
		data.rxTone = (uint16_t) ch->rxTone;
		data.txTone = (uint16_t) ch->txTone;
		data.flag4 = (uint8_t)((ch->mode == KISS_MODE_FM) ? (data.flag4 | CODEPLUG_CHANNEL_FLAG4_BW_25K) : (data.flag4 & ~CODEPLUG_CHANNEL_FLAG4_BW_25K));
	}

	codeplugUtilConvertStringToBuf((char *) ch->name, data.name, 16);
	data.rxFreq = (uint32_t)(ch->rxHz / 10);
	data.txFreq = (uint32_t)(ch->txHz / 10);
	if (ch->power >= 0)
	{
		data.libreDMR_Power = (uint8_t) ch->power; // read again below on the channel the radio is on: trxSetFrequency() takes it
	}
	if (ch->rxOnly >= 0)
	{
		codeplugChannelSetFlag(&data, CHANNEL_FLAG_RX_ONLY, (uint8_t) ch->rxOnly); // the transmit screen reads it from the channel loaded again below
	}

	if (codeplugChannelSaveDataForIndex(channel, &data) == false)
	{
		return "write failed";
	}

	// The radio on that very channel: its screen reads it again, as after its
	// own details screen, so that it receives and transmits as now written.
	// A scan under way reads each channel as it comes to it.
	if ((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && (channel == uiDataGlobal.currentSelectedChannelNumber) &&
			(uiDataGlobal.Scan.active == false))
	{
		channelScreenChannelData.rxFreq = 0x00;
		kissRadioShow(UI_CHANNEL_MODE);
		return NULL;
	}

	if ((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && (channel == uiDataGlobal.currentSelectedChannelNumber))
	{
		channelScreenChannelData = data; // its quick menu writes this copy back: it is to hold what was written
	}

	kissRadioBackToRoot();
	return NULL;
}

// ---------------------------------------------------------------------------
// The PC's Delete key, the zones a channel is in, and a zone renamed or
// deleted (link version 23): the codeplug work is Radio Setup's own
// (menuChannelZone.c and codeplug.c, TA8BMO).
// ---------------------------------------------------------------------------

// What all of them refuse first: a codeplug write, and the channel screen is
// read again afterwards, which would take digits half typed from under the
// person at the radio.
static const char *kissRadioListRefused(void)
{
	const char *why = kissRadioWriteRefused();

	if (why != NULL)
	{
		return why;
	}

	return (kissRadioTyping() ? "typing" : NULL);
}

// The zone and the channel the radio is on read again from the codeplug, as
// after a change made in Radio Setup: the channel screen's copies were taken
// before it. On the VFO the channel screen reads them when it next starts.
// The radio stays on the channel it was on while its zone still holds it,
// wherever that now is in the zone (All Channels holds every channel: a radio
// whose zone was deleted keeps its channel there); otherwise it is on the one
// the codeplug has moved it to, the next of the zone.
static void kissRadioReadAgain(void)
{
	int was = uiDataGlobal.currentSelectedChannelNumber;

	uiChannelInitializeCurrentZone();
	if (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone))
	{
		if ((was >= CODEPLUG_CHANNELS_MIN) && (was <= CODEPLUG_CHANNELS_MAX) && codeplugAllChannelsIndexIsInUse(was))
		{
			codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, (int16_t) was);
		}
	}
	else
	{
		for (int i = 0; i < currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone; i++)
		{
			if (currentZone.channels[i] == was)
			{
				codeplugSetLastUsedChannelInZone(currentZone.NOT_IN_CODEPLUGDATA_indexNumber, (int16_t) i);
				break;
			}
		}
	}
	channelScreenChannelData.rxFreq = 0x00;
	if (menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE)
	{
		kissRadioShow(UI_CHANNEL_MODE);
	}
	else
	{
		kissRadioBackToRoot();
	}
}

// A scan of the zone goes by channels counted when it began, and a visit of
// Channel Watch's goes back to a zone and channel by their numbers: both end
// before a channel or a zone goes.
static void kissRadioBeforeRemoval(void)
{
	if (menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE)
	{
		kissRadioStopAnyScan();
	}

	if (channelWatchIsVisiting())
	{
		channelWatchSet(channelWatchChannel(), channelWatchWanted()); // the radio stays where it is
	}
}

bool kissRadioZoneHolds(int zone, int channel)
{
	struct_codeplugZone_t z;

	// All Channels, the last, holds every channel and is not a zone one is put in.
	if ((zone < 0) || (zone >= (codeplugZonesGetCount() - 1)) || (codeplugZoneGetDataForNumber(zone, &z) == false))
	{
		return false;
	}

	for (int i = 0; i < z.NOT_IN_CODEPLUGDATA_numChannelsInZone; i++)
	{
		if (z.channels[i] == channel)
		{
			return true;
		}
	}
	return false;
}

const char *kissRadioZoneChannel(int zone, int channel, bool add)
{
	struct_codeplugZone_t z;
	const char *why = kissRadioListRefused();
	bool on = (zone == nonVolatileSettings.currentZone);

	if (why != NULL)
	{
		return why;
	}

	if ((zone < 0) || (zone >= (codeplugZonesGetCount() - 1)) || (codeplugZoneGetDataForNumber(zone, &z) == false))
	{
		return "no such zone";
	}

	if ((channel < CODEPLUG_CHANNELS_MIN) || (channel > CODEPLUG_CHANNELS_MAX) || (codeplugAllChannelsIndexIsInUse(channel) == false))
	{
		return "no such channel";
	}

	// As asked already: nothing is written, so that it can be asked again.
	if (kissRadioZoneHolds(zone, channel) == add)
	{
		return NULL;
	}

	if (add)
	{
		if (z.NOT_IN_CODEPLUGDATA_numChannelsInZone >= codeplugChannelsPerZone)
		{
			return "zone full";
		}

		if (codeplugZoneAddChannelToZoneAndSave(channel, &z) == false)
		{
			return "write failed";
		}

		// The radio in that zone: its copy read again, as for a new channel
		// (kissRadioNewChannel()), the radio staying on the channel it is on.
		if (on)
		{
			kissRadioReadZoneOn(uiDataGlobal.currentSelectedChannelNumber);
			if (menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE)
			{
				if (uiDataGlobal.Scan.active)
				{
					uiChannelModeScanSkipChanged(channel, false);
				}
				else
				{
					channelScreenChannelData.rxFreq = 0x00;
					kissRadioShow(UI_CHANNEL_MODE);
					return NULL;
				}
			}
		}
		kissRadioBackToRoot();
		return NULL;
	}

	if (on)
	{
		kissRadioBeforeRemoval();
	}

	if (codeplugZoneRemoveChannel(zone, channel) == false)
	{
		return "write failed";
	}

	// The radio in that zone: on the channel taken out, it is on the next of
	// the zone now (an empty zone says so on the radio's screen).
	if (on)
	{
		kissRadioReadAgain();
	}
	else
	{
		kissRadioBackToRoot();
	}
	return NULL;
}

const char *kissRadioDeleteChannel(int channel)
{
	const char *why = kissRadioListRefused();
	int left = 0;

	if (why != NULL)
	{
		return why;
	}

	if ((channel < CODEPLUG_CHANNELS_MIN) || (channel > CODEPLUG_CHANNELS_MAX) || (codeplugAllChannelsIndexIsInUse(channel) == false))
	{
		return "no such channel";
	}

	// A radio without a channel has nothing to show on its channel screen.
	for (int index = CODEPLUG_CHANNELS_MIN; (index <= CODEPLUG_CHANNELS_MAX) && (left < 2); index++)
	{
		if (codeplugAllChannelsIndexIsInUse(index))
		{
			left++;
		}
	}
	if (left < 2)
	{
		return "last channel";
	}

	kissRadioBeforeRemoval();
	if (channelWatchChannel() == channel)
	{
		channelWatchSet(0, false); // Channel Watch kept it: none kept now
	}

	if (codeplugChannelDelete(channel) == false)
	{
		kissRadioReadAgain(); // it may have left some zones before it failed
		return "write failed";
	}

	// On that channel the radio is on the next of its zone now; on another,
	// that one may have moved up a place in the zone.
	kissRadioReadAgain();
	return NULL;
}

const char *kissRadioRenameZone(int zone, const char *name)
{
	char existing[KISS_RADIO_NAME_SIZE];
	int realZones = (codeplugZonesGetCount() - 1); // the last is All Channels
	const char *why;

	if (kissRadioNameIsGood(name) == false)
	{
		return "bad request";
	}

	why = kissRadioListRefused();
	if (why != NULL)
	{
		return why;
	}

	if ((zone < 0) || (zone >= realZones))
	{
		return "no such zone";
	}

	for (int n = 0; n < realZones; n++)
	{
		if (kissRadioZoneName(n, existing) && (strcmp(existing, name) == 0))
		{
			return ((n == zone) ? NULL : "name exists");
		}
	}

	if (codeplugZoneRename(zone, name) == false)
	{
		return "write failed";
	}

	// The radio in that zone shows its name: read again, the radio staying
	// on the channel it is on.
	if (zone == nonVolatileSettings.currentZone)
	{
		uiChannelInitializeCurrentZone();
		if ((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) && (uiDataGlobal.Scan.active == false))
		{
			kissRadioShow(UI_CHANNEL_MODE);
			return NULL;
		}
	}
	kissRadioBackToRoot();
	return NULL;
}

const char *kissRadioDeleteZone(int zone)
{
	const char *why = kissRadioListRefused();
	bool on = (zone == nonVolatileSettings.currentZone);

	if (why != NULL)
	{
		return why;
	}

	if ((zone < 0) || (zone >= (codeplugZonesGetCount() - 1)))
	{
		return "no such zone";
	}

	// The zones after it move down one number, and the radio's own with them
	// (codeplugZoneDelete()); in the zone deleted, it goes to All Channels.
	kissRadioBeforeRemoval();
	if (codeplugZoneDelete(zone) == false)
	{
		return "write failed";
	}

	if (on)
	{
		// As the zone list does on a change of zone.
		settingsSet(nonVolatileSettings.overrideTG, 0);
		settingsSet(nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE], 0);
	}
	kissRadioReadAgain();
	return NULL;
}

// ---------------------------------------------------------------------------
// Channel Watch (channelWatch.c) moves the radio as the PC does, and is held
// to the PC's rules: these are its hands on the codeplug and the screens.
// ---------------------------------------------------------------------------

// Nobody is keyed, half way through typing, or in a screen that holds
// unfinished work: what kissRadioSelect() refuses, asked beforehand.
bool kissRadioCanMove(void)
{
	// Nor while a DMR transmission of the PC's waits for the channel or goes
	// out (dmrData.c): it was made for this one.
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE) || (settingsUsbMode == USB_MODE_HOTSPOT) || dmrDataJobInHand() || crossbandHoldsRadio())
	{
		return false;
	}

	return (kissRadioScreenCanBeLeft(menuSystemGetCurrentMenuNumber()) && (kissRadioTyping() == false));
}

// The band scan (bandScan.c) borrows a receiver, which a scan of the radio's
// own would take back with every channel. The caller has seen that the radio
// can be moved.
void kissRadioEndScans(void)
{
	kissRadioStopAnyScan();
}

const char *kissRadioSetWatch(int channel, bool on, int scan)
{
	channelWatchTarget_t target;

	if ((channel < CODEPLUG_CHANNELS_MIN) || (channel > CODEPLUG_CHANNELS_MAX) || (codeplugAllChannelsIndexIsInUse(channel) == false))
	{
		return "no such channel";
	}

	if ((on || (scan > 0)) && (kissRadioWatchTarget(channel, &target) == false))
	{
		return "out of band";
	}

	if (scan > 0)
	{
		if (target.digital)
		{
			return "not FM";
		}

		if (scan & CHANNEL_WATCH_SCAN_IN)
		{
			if (target.txFreq == target.rxFreq)
			{
				return "no input";
			}

			if (trxGetBandFromFrequency(target.txFreq) == FREQUENCY_OUT_OF_BAND)
			{
				return "input out of band";
			}
		}
	}

	channelWatchSet(channel, on);
	if (scan >= 0)
	{
		channelWatchScanSet((uint8_t) scan);
	}
	return NULL;
}

// The receive side of a channel, read from the codeplug as it is now.
bool kissRadioWatchTarget(int channel, channelWatchTarget_t *target)
{
	struct_codeplugChannel_t data;

	if ((channel < CODEPLUG_CHANNELS_MIN) || (channel > CODEPLUG_CHANNELS_MAX) || (codeplugAllChannelsIndexIsInUse(channel) == false))
	{
		return false;
	}

	codeplugChannelGetDataForIndex(channel, &data);
	if (((data.chMode != RADIO_MODE_ANALOG) && (data.chMode != RADIO_MODE_DIGITAL)) || (trxGetBandFromFrequency(data.rxFreq) == FREQUENCY_OUT_OF_BAND))
	{
		return false;
	}

	target->rxFreq = data.rxFreq;
	target->txFreq = data.txFreq;
	target->digital = (data.chMode == RADIO_MODE_DIGITAL);
	target->wide = (codeplugChannelGetFlag(&data, CHANNEL_FLAG_BW_25K) != 0);
	target->squelch = trxWatchSquelch(target->digital, data.sql, data.rxFreq);
	target->hasInput = ((data.txFreq != data.rxFreq) && (trxGetBandFromFrequency(data.txFreq) != FREQUENCY_OUT_OF_BAND));
	target->inputSquelch = trxWatchSquelch(target->digital, data.sql, data.txFreq);
	return true;
}

// The zone to show a channel in: the one the radio is on when that holds it
// (All Channels holds every channel), else the first that does.
static int kissRadioZoneHolding(int channel)
{
	struct_codeplugZone_t z;
	int count = codeplugZonesGetCount();
	int all = -1;

	for (int pass = -1; pass < count; pass++)
	{
		int zone = ((pass < 0) ? nonVolatileSettings.currentZone : pass);

		if ((zone < 0) || (zone >= count) || (codeplugZoneGetDataForNumber(zone, &z) == false))
		{
			continue;
		}

		if (CODEPLUG_ZONE_IS_ALLCHANNELS(z))
		{
			if (pass < 0)
			{
				return zone;
			}
			all = zone;
			continue;
		}

		for (int i = 0; i < z.NOT_IN_CODEPLUGDATA_numChannelsInZone; i++)
		{
			if (z.channels[i] == channel)
			{
				return zone;
			}
		}
	}

	return all;
}

static bool kissTalkaroundBack; // talkaround was on where Channel Watch took the radio from: on again when it is back

const char *kissRadioGoToChannel(int channel)
{
	int zone = kissRadioZoneHolding(channel);
	bool reversed = uiDataGlobal.reverseRepeaterChannel;
	bool talkaround = kissRadioTalkaround();
	const char *why;

	if (zone < 0)
	{
		return "no such channel";
	}

	// Channel Watch goes to the channel as it is stored, where the signal
	// was seen, not to its input: reverse repeater ends with the visit.
	uiDataGlobal.reverseRepeaterChannel = false;
	why = kissRadioSelect(zone, channel);
	if (why != NULL)
	{
		uiDataGlobal.reverseRepeaterChannel = reversed; // the radio has not moved
	}
	else
	{
		// Talkaround is not for the watched channel (the channel screen ends
		// it, on another channel), but it is for the place left: it is on
		// again when the radio is back there (kissRadioGoBack()).
		kissTalkaroundBack = talkaround;
	}
	return why;
}

// Back to where the radio was before it went to the watched channel: the VFO
// (zone -1), or a channel, with the zone's scan started again if one was
// running, the channels left out of it (the Right key) still out.
const char *kissRadioGoBack(int zone, int channel, bool scan)
{
	const char *refusal;
	bool talkaround = kissTalkaroundBack;

	kissTalkaroundBack = false;
	if (zone < 0)
	{
		if (kissRadioCanMove() == false)
		{
			return "menu open";
		}

		kissRadioStopAnyScan();
		kissRadioShow(UI_VFO_MODE);
		if (talkaround)
		{
			kissRadioSetTalkaround(true); // as it was when the radio left
		}
		return NULL;
	}

	refusal = kissRadioSelect(zone, channel);
	if ((refusal == NULL) && scan)
	{
		refusal = kissRadioScan(KISS_SCAN_ASK_RESUME);
	}
	else if ((refusal == NULL) && talkaround)
	{
		kissRadioSetTalkaround(true); // as it was when the radio left
	}

	return refusal;
}

// ---------------------------------------------------------------------------
// The crossband repeater (crossband.c) works on the VFO in use. Where the
// radio was and that VFO are put by before, and put back after.
// ---------------------------------------------------------------------------
__attribute__((section(".ccmbuffers"))) static struct
{
	struct_codeplugChannel_t vfo;
	int  vfoNumber;
	int  zone;
	int  channel;
	bool talkaround;
} kissPlace; // nothing in it before kissRadioCrossbandKeep()

const char *kissRadioCrossbandRefused(const crossbandAsk_t *ask)
{
	const char *why = kissRadioChangeRefused(false);

	for (int i = 0; i < (ask->both ? 2 : 1); i++)
	{
		const crossbandLeg_t *leg = &ask->leg[i];

		if ((kissRadioHasTone(leg->rxTone) == false) || (kissRadioHasTone(leg->txTone) == false))
		{
			return "bad request";
		}

		if (trxGetBandFromFrequency(leg->rx) == FREQUENCY_OUT_OF_BAND)
		{
			return "out of band";
		}

		// Where the transmit screen would refuse to key (uiTxScreen.c).
		if ((trxGetBandFromFrequency(leg->tx) == FREQUENCY_OUT_OF_BAND) ||
				((nonVolatileSettings.txFreqLimited != BAND_LIMITS_NONE) && (trxCheckFrequencyInAmateurBand(leg->tx) == false)))
		{
			return "TX out of band";
		}
	}

	return (((why == NULL) && (kissRadioCanMove() == false)) ? "menu open" : why);
}

void kissRadioCrossbandKeep(void)
{
	char name[KISS_RADIO_NAME_SIZE];

	kissRadioStopAnyScan();
	kissRadioWhere(&kissPlace.zone, &kissPlace.channel, name);
	kissPlace.talkaround = kissRadioTalkaround();
	kissPlace.vfoNumber = nonVolatileSettings.currentVFONumber;
	memcpy(&kissPlace.vfo, &settingsVFOChannel[kissPlace.vfoNumber], sizeof(kissPlace.vfo));
}

const char *kissRadioCrossbandGo(const crossbandLeg_t *leg, uint8_t squelch)
{
	const char *why;

	if (leg->power >= 0)
	{
		settingsVFOChannel[nonVolatileSettings.currentVFONumber].libreDMR_Power = (uint8_t) leg->power;
	}

	uiDataGlobal.VoicePrompts.inhibitInitial = true; // both ways it moves with every station: not said each time
	why = kissRadioTune((int) (leg->rx * 10U), (leg->rxWide ? KISS_MODE_FM : KISS_MODE_FMN), squelch, (int) (leg->tx * 10U), leg->txTone, leg->rxTone, -1, 0, 0);
	uiDataGlobal.VoicePrompts.inhibitInitial = false;
	return why;
}

const char *kissRadioCrossbandPutBack(bool move)
{
	const char *why = NULL;

	if (move && (kissRadioCanMove() == false))
	{
		return "menu open";
	}

	memcpy(&settingsVFOChannel[kissPlace.vfoNumber], &kissPlace.vfo, sizeof(kissPlace.vfo));
	settingsSetVFODirty();
	if (move == false)
	{
		return NULL;
	}

	uiDataGlobal.VoicePrompts.inhibitInitial = true;
	if (kissPlace.zone < 0)
	{
		kissRadioShow(UI_VFO_MODE);
	}
	else
	{
		why = kissRadioSelect(kissPlace.zone, kissPlace.channel);
	}
	uiDataGlobal.VoicePrompts.inhibitInitial = false;

	if ((why == NULL) && kissPlace.talkaround)
	{
		(void) kissRadioSetTalkaround(true);
	}
	return why;
}

// ---------------------------------------------------------------------------
// Decode Channel (decodeListen.c): the receiver taken from FM to DMR and back
// as the monitor button takes it, the channel in memory left as it is.
// ---------------------------------------------------------------------------
static bool kissDecodeReversed;   // what showing the channel again may switch off, put by
static bool kissDecodeTalkaround;

const char *kissRadioDecodeRefused(void)
{
	const char *why = kissRadioChangeRefused(false);

	if ((why == NULL) && (kissRadioCanMove() == false))
	{
		why = "menu open";
	}

	if (why == NULL)
	{
		// A scan that has stopped on a signal is where this is wanted most:
		// the scan ends, and the radio stays on the channel.
		kissRadioStopAnyScan();
		bandScanStop("decoding");
		kissDecodeReversed = kissRadioReversed();
		kissDecodeTalkaround = kissRadioTalkaround();
	}
	return why;
}

void kissRadioDecodeOpen(bool dmr)
{
	if (dmr)
	{
		uint32_t rx;
		uint32_t tx;

		trxSetModeAndBandwidth(RADIO_MODE_DIGITAL, false);
		if (kissRadioReversed())
		{
			// On a repeater's input the stations are heard direct.
			trxGetFrequencies(&rx, &tx);
			trxSetFrequency(rx, tx, DMR_MODE_DMO);
		}
		HRC6000ResetTimeSlotDetection();
		HRC6000ClearActiveDMRID();
		HRC6000ClearColorCodeSynchronisation();
		lastHeardClearLastID();
		HRC6000InitDigitalDmrRx();
		disableAudioAmp(AUDIO_AMP_MODE_RF);
	}
	else
	{
		// A DMR channel says nothing of a width for FM: the wide one passes both.
		bool wide = ((currentChannelData->chMode != RADIO_MODE_ANALOG) || (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K) != 0));

		if ((trxGetMode() != RADIO_MODE_ANALOG) || (trxGetBandwidthIs25kHz() != wide))
		{
			trxSetModeAndBandwidth(RADIO_MODE_ANALOG, wide);
		}
		trxSetRxCSS(RADIO_DEVICE_PRIMARY, CODEPLUG_CSS_TONE_NONE);
	}
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	headerRowIsDirty = true;
}

bool kissRadioDecodeHasDmr(void)
{
	return (uiDataGlobal.dmrDisabled == false);
}

bool kissRadioDecodePutBack(void)
{
	if (kissRadioCanMove() == false)
	{
		return false;
	}

	HRC6000ClearColorCodeSynchronisation(); // the channel's own colour code again, not the one found
	kissRadioShow(menuSystemGetRootMenuNumber());

	if (kissDecodeReversed && (kissRadioReversed() == false))
	{
		(void) kissRadioReverse(true);
	}
	if (kissDecodeTalkaround && (kissRadioTalkaround() == false))
	{
		(void) kissRadioSetTalkaround(true);
	}
	return true;
}
