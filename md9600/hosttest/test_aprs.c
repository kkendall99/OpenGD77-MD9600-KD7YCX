// Host test for the MD-9600 port of the TA8BMO edition's receive side.
//
// Copyright (C) 2026 KD7YCX. Part of OpenGD77-MD9600-KD7YCX and under the
// OpenGD77 licence: see license.txt. No commercial use.
//
// Builds the real decoders (APRS, five-tone, DTMF, Morse), the call log, the
// audio hub (fmAudioTap.c), the APRS transmitter (aprs.c) and the Logs and
// message screens for the PC, with the hardware replaced by the small
// stand-ins in stubs/ and below, then:
//
//   1. generates Bell 202 AFSK audio for known AX.25 packets, with a modulator
//      written separately from the decoder's own benchmark generator, and
//      five-tone, DTMF and Morse signals;
//   2. plays it into the hub the two ways the radio can: through a simulated
//      C6000 codec and I2S link (20ms half-buffers, left channel on the even
//      words), and through a simulated ADC on the receiver's audio pin (12
//      bits, on a DC bias) - together or one at a time, with silence or noise
//      on the other, to check the hub settles on the route that works;
//   3. checks what the decoders logged, and drives the Logs screens with key
//      presses, printing what each page would put on the 128x64 display;
//   4. types messages on a simulated microphone keypad, sends them through the
//      real transmit code, turns the tones that code asks the C6000 for into
//      audio, and plays that back into the decoder: what the radio would put
//      on the air is read by the same code that reads everybody else.
//
// It cannot say which of the two routes carries the receiver's audio on a real
// MD-9600. It does say that whichever does, this code finds it, decodes from
// it and displays the result.
#include <ctype.h>
#include <math.h>
#include "main.h"
#include "functions/aprs.h"
#include "functions/aprsDecode.h"
#include "functions/callLog.h"
#include "functions/dtmfDecode.h"
#include "functions/heardCodes.h"
#include "functions/fiveToneDecode.h"
#include "functions/morseDecode.h"
#include "functions/fmAudioTap.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "interfaces/i2s.h"
#include "interfaces/rxAudioAdc.h"
#include "hardware/EEPROM.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "interfaces/gps.h"
#include "interfaces/hr-c6000_spi.h"
#include "hardware/HR-C6000.h"
#include "functions/rxPowerSaving.h"
#include "functions/satellite.h"
#include "functions/aprsKiss.h"
#include "functions/channelWatch.h"
#include "functions/bandScan.h"
#include "functions/crossband.h"
#include "functions/decodeListen.h"
#include "functions/aprsKissRadio.h"
#include "functions/usbAudio.h"
#include "functions/pcTx.h"
#include "functions/txLimit.h"
#include "functions/dmrData.h"
#include "usb/usb_com.h"

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

// ---------------------------------------------------------------------------
// Stand-ins for the firmware
// ---------------------------------------------------------------------------
uint16_t i2s_Tx_Buffer[NUM_I2S_BUFFERS][2][WAV_BUFFER_SIZE];
uint16_t i2s_Rx_Buffer[NUM_I2S_BUFFERS][2][WAV_BUFFER_SIZE];
volatile bool isSending = false;
volatile bool isReceiving = false;
void (*i2sRxTapCallback)(uint32_t bufNum) = NULL;

const int16_t MELODY_ACK_BEEP[] = { 0 };
const int16_t MELODY_NACK_BEEP[] = { 0 };
const int16_t MELODY_ERROR_BEEP[] = { 0 };
static int  beeps = 0;     // every beep
static int  nackBeeps = 0; // the "no" beeps among them
static bool beepSinceKey = false;
void soundSetMelody(const int16_t *melody) { beeps++; beepSinceKey = true; if (melody == MELODY_NACK_BEEP) { nackBeeps++; } }
bool soundMelodyIsPlaying(void) { return false; } // a beep here is over at once

uiDataGlobal_t uiDataGlobal = { 0 };
settingsStruct_t nonVolatileSettings = { GPS_MODE_OFF, 0x7F000000, 0, 0, 0 };
static struct_codeplugChannel_t simChannel = { 14439000, 14439000, 0, 0 }; // 144.390 MHz simplex, in 10Hz units; no APRS configuration chosen
struct_codeplugChannel_t *currentChannelData = &simChannel;
volatile bool keypadAlphaEnable = false;
menuDataGlobal_t menuDataGlobal = { 0, 0 };
const uint32_t SETTINGS_UNITIALISED_LOCATION_LAT = 0x7F000000;
gpsData_t gpsData = { 0 };

static const char *simOwnCall = "KK7TST";
void codeplugGetRadioName(char *buf) { strcpy(buf, simOwnCall); }

// One 5T contact, so the call log has a name to show for one code.
bool codeplugDTMFContactFindNameForCode(const char *code, char *nameOut)
{
	if (strcmp(code, "12345") == 0) { strcpy(nameOut, "Base Station"); return true; }
	return false;
}

struct tm *gmtime_r_Custom(const time_t_custom *tim_p, struct tm *res)
{
	time_t t = (time_t) *tim_p;

	return gmtime_r(&t, res);
}

// The emulated EEPROM: the first 64K of the SPI flash.
static uint8_t simEeprom[0x10000];
static int     simEepromWrites = 0;
bool EEPROM_Read(int address, uint8_t *buf, int size) { memcpy(buf, &simEeprom[address], (size_t) size); return true; }
bool EEPROM_Write(int address, uint8_t *buf, int size) { memcpy(&simEeprom[address], buf, (size_t) size); simEepromWrites++; return true; }

double latLongFixed32ToDouble(uint32_t fixedVal) // as uiUtilities.c
{
	double inPart = (fixedVal & 0x7FFFFFFF) >> 23;
	double decimalPart = (fixedVal & 0x7FFFFF);

	if (fixedVal & 0x80000000)
	{
		inPart *= -1;
		decimalPart *= -1;
	}
	return inPart + (decimalPart / 100000.0); // LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32
}

static uint32_t doubleToFixed32(double v)
{
	uint32_t sign = ((v < 0) ? 0x80000000U : 0U);
	double a = fabs(v);
	uint32_t ip = (uint32_t) a;

	return (sign | (ip << 23) | (uint32_t) lround((a - ip) * 100000.0)); // as the radio stores it: hundred-thousandths
}

// Time. The capture polls the clock while it watches the I2S word clock pin, so
// the clock has to move even inside one pass of the simulated main loop.
static uint32_t simMillis = 0;
static uint32_t simPolls = 0;
uint32_t ticksGetMillis(void) { return simMillis + ((++simPolls) / 64U); }

// Radio state
static int simMode = RADIO_MODE_ANALOG;
int trxGetMode(void) { return simMode; }
volatile bool trxTransmissionEnabled = false;
volatile bool trxIsTransmitting = false;
static bool simPromptPlaying = false;
bool voicePromptsIsPlaying(void) { return simPromptPlaying; }

// The C6000 codec register, and the I2S word clock it drives when bit 7 is set.
static uint8_t simRegE0 = 0x89;
static bool    simCodecDead = false; // a codec that never clocks, whatever it is told
static int     simE0Writes = 0;
static int     simSpiBusy = 0;       // the next n transfers are refused, as when the C6000 task has the link
int SPI0WritePageRegByte(uint8_t page, uint8_t reg, uint8_t val)
{
	if (simSpiBusy > 0) { simSpiBusy--; return -1; }
	if ((page == 0x04) && (reg == 0xE0)) { simRegE0 = val; simE0Writes++; }
	return 0;
}
int SPI0ReadPageRegByte(uint8_t page, uint8_t reg, volatile uint8_t *val)
{
	if (simSpiBusy > 0) { simSpiBusy--; return -1; }
	*val = (((page == 0x04) && (reg == 0xE0)) ? simRegE0 : 0);
	return 0;
}
GPIO_PinState HAL_GPIO_ReadPin(void *port, uint16_t pin)
{
	static int phase = 0;

	(void) port; (void) pin;
	if (simCodecDead || ((simRegE0 & 0x80) == 0))
	{
		return GPIO_PIN_RESET;
	}
	return (((phase++) & 1) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

// The I2S DMA, as i2s.c runs it: circular over two buffers of two halves.
static bool simDmaRunning = false;
static bool simDmaStopRequested = false;
static int  simDmaNext = 0;
static int  simDmaStarts = 0;
void soundStartDMA(void) { simDmaStopRequested = false; if (!simDmaRunning) { simDmaRunning = true; simDmaNext = 0; simDmaStarts++; } }
void I2STerminateTransfers(void) { simDmaStopRequested = true; }

// The ADC on the receiver's audio pin, as rxAudioAdc.c runs it: a callback
// every 20ms with 160 raw 12-bit conversions.
static rxAudioAdcCallback_t simAdcCallback = NULL;
static bool simAdcRunning = false;
static bool simAdcFault = false;
static int  simAdcStarts = 0;
bool rxAudioAdcStart(rxAudioAdcCallback_t callback) { simAdcCallback = callback; simAdcFault = false; if (!simAdcRunning) { simAdcRunning = true; simAdcStarts++; } return true; }
void rxAudioAdcStop(void) { simAdcRunning = false; simAdcCallback = NULL; }
bool rxAudioAdcIsRunning(void) { return simAdcRunning; }
bool rxAudioAdcHasFault(void) { return (simAdcRunning && simAdcFault); }

// ---------------------------------------------------------------------------
// The transmit side, as far as aprs.c reaches for it
// ---------------------------------------------------------------------------
void aprsBeaconingTick(uiEvent_t *ev); // aprs.c; the firmware's main loop declares it for itself the same way
bool PTTToggledDown = false;
static const stringsTable_t simLanguage = { "APRS", "Location", "On", "Off" };
const stringsTable_t *currentLanguage = &simLanguage;
satelliteData_t satelliteDataNative[NUM_SATELLITES];
satelliteData_t *currentActiveSatellite = &satelliteDataNative[0];

static int simMenuNumber = UI_APRS_LOG; // UI_TX_SCREEN while the DMR transmit screen is up (simPcTxTick())
int  menuSystemGetCurrentMenuNumber(void) { return simMenuNumber; }
void uiNotificationShow(int type, int id, uint32_t durationInMs, const char *message, bool immediateRender) { (void) type; (void) id; (void) durationInMs; (void) message; (void) immediateRender; }
void displayThemeApply(themeItem_t fgItem, themeItem_t bgItem) { (void) fgItem; (void) bgItem; }
void displayThemeResetToDefault(void) { }
uint32_t buttonsRead(uint16_t *frontPanelButtons, bool sk2IsLatched) { (void) frontPanelButtons; (void) sk2IsLatched; return 0; }
void rxPowerSavingSetState(ecoPhase_t newState) { (void) newState; }
static int simWaking = WAKING_MODE_NONE;
void HRC6000ClearIsWakingState(void) { simWaking = WAKING_MODE_NONE; }
int HRC6000GetIsWakingState(void) { return simWaking; }

void ticksTimerStart(ticksTimer_t *timer, uint32_t timeout) { timer->start = ticksGetMillis(); timer->timeout = timeout; } // as ticks.c
bool ticksTimerHasExpired(ticksTimer_t *timer) { return ((ticksGetMillis() - timer->start) >= timer->timeout); }
void ticksTimerReset(ticksTimer_t *timer) { timer->start = 0; timer->timeout = 0; }

double latLongFixed24ToDouble(uint32_t fixedVal) // as uiUtilities.c
{
	double inPart = (fixedVal & 0x7FFFFF) >> 15;
	double decimalPart = (fixedVal & 0x7FFF);

	if (fixedVal & 0x800000)
	{
		inPart *= -1;
		decimalPart *= -1;
	}
	return inPart + (decimalPart / 32768.0);
}

// What the codeplug says about transmitting on the channel the radio is on.
static bool simChannelRxOnly = false;
static bool simChannelOutOfBandOk = false;
uint8_t codeplugChannelGetFlag(struct_codeplugChannel_t *channelBuf, ChannelFlag_t flag)
{
	(void) channelBuf;
	return (uint8_t)((flag == CHANNEL_FLAG_RX_ONLY) ? simChannelRxOnly : simChannelOutOfBandOk);
}
bool trxCheckFrequencyInAmateurBand(uint32_t f) // 2m and 70cm, in 10Hz units
{
	return (((f >= 14400000U) && (f <= 14800000U)) || ((f >= 42000000U) && (f <= 45000000U)));
}

// The radio's zones and channels as the USB link sees them (aprsKissRadio.h):
// three zones and All Channels, behind the same functions aprsKissRadio.c has on
// the radio. Changing channel sets the channel the rest of this test transmits
// and receives on.
typedef struct { int number; const char *name; uint32_t rx; uint32_t tx; bool fm; bool aprs; bool rxOnly; bool wide; } simCodeplugChannel_t;
static const simCodeplugChannel_t simCodeplug[] =
{
	{ 1,  "APRS",           14439000, 14439000, true,  true,  false, true  },
	{ 2,  "Simplex 52",     14652000, 14652000, true,  false, false, true  },
	{ 3,  "W7MOT Rptr",     14718000, 14778000, true,  false, false, false }, // 12.5kHz: FMN on the radio's screen
	{ 4,  "BM Phoenix",     44750000, 44250000, false, false, false, false },
	{ 7,  "NOAA WX1",       16255000, 16255000, true,  false, true,  true  },
	{ 12, "APRS 2",         14439000, 14439000, true,  true,  false, false }, // a second channel on the same frequency, and narrow
	{ 40, "Name of sixteen!", 14452000, 14452000, true, false, false, true },
};
#define SIM_CODEPLUG_CHANNELS ((int)(sizeof(simCodeplug) / sizeof(simCodeplug[0])))
static const struct { const char *name; int count; int channels[8]; } simZones[] =
{
	{ "Local",         5, { 1, 2, 3, 4, 40 } },
	{ "Weather & Sat", 2, { 7, 12 } },
	{ "Empty",         0, { 0 } },
};
#define SIM_ZONES ((int)(sizeof(simZones) / sizeof(simZones[0]))) // All Channels is zone SIM_ZONES
static int  simZone = 0;
static int  simChannelNumber = 1;
static bool simInVfo = false;
static bool simMenuOpen = false;  // a screen that holds unfinished work: Radio Setup, a details page
static int  simSelects = 0;       // channel changes made for the PC
static bool simWide = true;       // the radio is set 25kHz wide: FM on its screen, not FMN
#define SIM_SQUELCH_DEFAULT 10    // the squelch of the band, which a channel loaded afresh has: 45%
static int  simSquelch = SIM_SQUELCH_DEFAULT; // of the channel the radio is on, 1 to 21 as the radio counts it
static bool simMonitoring = false; // the radio's monitor button is held
static bool simTyping = false;    // digits half typed on the radio: a channel number, a frequency
static bool simNoDmr = false;     // a radio flashed for FM only
#define SIM_TALK_GROUP 3104U       // the talk group of every DMR channel's own contact
static uint32_t simTalkGroup = SIM_TALK_GROUP; // what the radio calls on DMR: a channel come to starts on its own
static int  simChanges = 0;       // changes of mode, power and squelch made for the PC
static int  simTunes = 0;         // and frequencies tuned for it
static bool simSkip[1025];        // Scan-skip of each channel number, as the codeplug's skip flags hold it
static int  simSkipWrites = 0;    // codeplug writes made for it

static const simCodeplugChannel_t *simCodeplugFind(int number)
{
	for (int i = 0; i < SIM_CODEPLUG_CHANNELS; i++)
	{
		if (simCodeplug[i].number == number) { return &simCodeplug[i]; }
	}
	return NULL;
}

int kissRadioZoneCount(void) { return (SIM_ZONES + 1); }

bool kissRadioZoneName(int zone, char *name)
{
	if ((zone < 0) || (zone > SIM_ZONES)) { return false; }
	snprintf(name, KISS_RADIO_NAME_SIZE, "%s", ((zone == SIM_ZONES) ? "All Channels" : simZones[zone].name));
	return true;
}

int kissRadioChannelAt(int zone, int *cursor, kissRadioChannel_t *ch) // the cursor as aprsKissRadio.c uses it
{
	const simCodeplugChannel_t *c = NULL;

	if ((zone < 0) || (zone > SIM_ZONES)) { return 0; }
	if (zone == SIM_ZONES)
	{
		for (int n = ((*cursor > 0) ? (*cursor + 1) : 1); (n <= 1024) && (c == NULL); n++) { c = simCodeplugFind(n); }
		*cursor = ((c != NULL) ? c->number : 1024);
	}
	else
	{
		if ((*cursor < 0) || (*cursor >= simZones[zone].count)) { return 0; }
		c = simCodeplugFind(simZones[zone].channels[*cursor]);
		(*cursor)++;
	}
	if (c == NULL) { return 0; }
	snprintf(ch->name, KISS_RADIO_NAME_SIZE, "%s", c->name);
	ch->rxFreq = c->rx;
	ch->txFreq = c->tx;
	ch->fm = c->fm;
	ch->wide = c->wide;
	ch->aprs = c->aprs;
	ch->rxOnly = c->rxOnly;
	ch->skip = simSkip[c->number];
	ch->rxTone = ((c->number == 3) ? 1000 : CODEPLUG_CSS_TONE_NONE); // the repeater opens on 100.0 Hz
	ch->txTone = ((c->number == 3) ? 1000 : CODEPLUG_CSS_TONE_NONE);
	ch->cc = 1;
	ch->slot = ((c->number == 4) ? 2 : 1);
	ch->tg = ((c->number == 4) ? 3100 : 0);
	ch->tgList = ((c->number == 4) ? 2 : 0);
	ch->power = ((c->number == 3) ? 8 : ((c->number == 4) ? 10 : 0)); // the repeater 25 W, the DMR channel +W-, the rest Master
	return c->number;
}

void kissRadioWhere(int *zone, int *channel, char *name)
{
	const simCodeplugChannel_t *c = simCodeplugFind(simChannelNumber);

	*zone = (simInVfo ? -1 : simZone);
	*channel = (simInVfo ? 0 : simChannelNumber);
	snprintf(name, KISS_RADIO_NAME_SIZE, "%s", (simInVfo ? "VFO A" : ((c != NULL) ? c->name : "")));
}

bool kissRadioLocation(uint32_t *lat, uint32_t *lon)
{
	if (nonVolatileSettings.locationLat == SETTINGS_UNITIALISED_LOCATION_LAT) { return false; }
	*lat = nonVolatileSettings.locationLat;
	*lon = nonVolatileSettings.locationLon;
	return true;
}

bool kissRadioWide(void) { return simWide; }

// The radio goes to a channel: by the knob, for the PC, or as its scan moves.
static void simTuneTo(const simCodeplugChannel_t *c)
{
	simChannelNumber = c->number;
	simChannel.rxFreq = c->rx;
	simChannel.txFreq = c->tx;
	simChannel.aprsConfigIndex = 0;
	simMode = (c->fm ? RADIO_MODE_ANALOG : RADIO_MODE_DIGITAL);
	simWide = c->wide;
	simChannelRxOnly = c->rxOnly;
	simSquelch = SIM_SQUELCH_DEFAULT; // the radio's copy of the channel is read from the codeplug again
	simTalkGroup = SIM_TALK_GROUP;
}

// The channel scan, as aprsKissRadio.c and the channel screen behind it work
// it on the radio: the channels of the zone the radio is on in turn, one every
// SIM_SCAN_STEP_MS; it stops on the channel that has a signal
// (simScanSignalOn) for as long as the signal is there, and passes over a
// channel marked as a nuisance until the scan is started again.
#define SIM_SCAN_STEP_MS 60U
static int      simScan = KISS_SCAN_OFF;
static bool     simScanIsVfo = false; // the scan running is one of the VFO's: the PC may stop it and no more
static int      simScanSignalOn = 0;  // the channel that has a signal; 0 for none
static uint32_t simScanStepAt = 0;
static int      simScanNuisance[8];
static int      simScanNuisances = 0;
static int      simScanStarts = 0;    // scans started and stopped for the PC
static int      simScanStops = 0;
static int      simScanDir = 1;       // the way the scan goes: 1 up the zone, -1 down (SCAN up, SCAN down)

int kissRadioScanState(void) { return simScan; }
int kissRadioScanDirection(void) { return (((simScan != KISS_SCAN_OFF) && (simScanDir < 0)) ? -1 : 1); }
static bool     simToneScan = false;      // Channel Watch's tone scan runs (section 20); otherwise the tone scan is not simulated
static bool     simToneInput = false;     // on the repeater's input
static uint16_t simToneAt = 0xFFFF;       // the tone it tries: here 1, 2, 3, ... for the tones of the list
static uint16_t simToneFrom = 0;          // the tone it was last started from
static uint16_t simToneOfStation = 0;     // the tone the repeater sends on the watched channel's output
static uint16_t simToneOfInput = 0;       // the tone the stations send it on its input
static uint32_t simToneDwell = 0;         // the milliseconds of signal the tone being tried has had
static uint8_t  simToneFound = 0;         // tones found and written
static uint16_t simToneRx = 0xFFFF;       // the watched channel's tones as written
static uint16_t simToneTx = 0xFFFF;
static bool     simInputAir = false;      // a station near enough is heard on the input
static int      simToneStarts = 0;
static const char *simToneRefuse = NULL;  // the tone scan refuses to start, with this
bool kissRadioToneScanning(void) { return simToneScan; }

static void simScanSet(int state)
{
	simScan = state;
	uiDataGlobal.Scan.active = (state != KISS_SCAN_OFF); // what the transmitter's checks look at
}

static int simZoneChannelCount(int zone)
{
	return ((zone == SIM_ZONES) ? SIM_CODEPLUG_CHANNELS : (((zone >= 0) && (zone < SIM_ZONES)) ? simZones[zone].count : 0));
}

static int simZoneChannelAt(int zone, int i)
{
	return ((zone == SIM_ZONES) ? simCodeplug[i].number : simZones[zone].channels[i]);
}

static bool simScanIsNuisance(int channel)
{
	for (int i = 0; i < simScanNuisances; i++)
	{
		if (simScanNuisance[i] == channel) { return true; }
	}
	return false;
}

// The scan goes to the next channel of the zone that is still in it.
static void simScanStep(void)
{
	int count = simZoneChannelCount(simZone);
	int at = 0;

	for (int i = 0; i < count; i++)
	{
		if (simZoneChannelAt(simZone, i) == simChannelNumber) { at = i; }
	}
	for (int i = 1; i <= count; i++)
	{
		int next = simZoneChannelAt(simZone, ((at + count + (i * simScanDir)) % count));

		if (simScanIsNuisance(next) == false)
		{
			simTuneTo(simCodeplugFind(next));
			break;
		}
	}
	simScanStepAt = simMillis;
}

// Every millisecond, from simPass().
static void simScanTick(void)
{
	if ((simScan == KISS_SCAN_OFF) || simScanIsVfo) { return; }

	if ((simScanSignalOn != 0) && (simScanSignalOn == simChannelNumber))
	{
		if ((simScan == KISS_SCAN_MOVING) && ((simMillis - simScanStepAt) >= 1U)) { simScanSet(KISS_SCAN_STOPPED); }
		return;
	}

	if (simScan == KISS_SCAN_STOPPED) { simScanSet(KISS_SCAN_MOVING); simScanStepAt = simMillis; } // the signal has gone
	if ((simMillis - simScanStepAt) >= SIM_SCAN_STEP_MS) { simScanStep(); }
}

const char *kissRadioToneScan(uint32_t inputHz) // as aprsKissRadio.c: the scan for a tone, perhaps on a repeater's input
{
	(void) inputHz;
	return kissRadioScan(KISS_SCAN_ASK_TONE);
}

static char simToneSide = 0; // SCAN tone on=: 'i' or 'o', the side last asked for and taken (link version 21)

const char *kissRadioToneScanSide(bool input) // as aprsKissRadio.c: one side of the channel the radio is on; the scan itself is not simulated
{
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if ((simScan != KISS_SCAN_OFF) || simToneScan) { return "scanning"; }
	if (simMenuOpen) { return "menu open"; }
	if (simMode != RADIO_MODE_ANALOG) { return "not FM"; }
	simToneSide = (input ? 'i' : 'o');
	return NULL;
}

char kissRadioToneScanSideNow(void) { return (kissRadioToneScanning() ? simToneSide : 0); }

const char *kissRadioScan(int ask) // the refusals of aprsKissRadio.c, in its order
{
	switch (ask)
	{
		case KISS_SCAN_ASK_START:
		case KISS_SCAN_ASK_RESUME:
			if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
			if (simScan != KISS_SCAN_OFF) { return NULL; }
			if (simMenuOpen) { return "menu open"; }
			if (simInVfo) { return "VFO mode"; }
			if (simZoneChannelCount(simZone) < 2) { return "too few channels"; }
			if (ask == KISS_SCAN_ASK_START) { simScanNuisances = 0; }
			simScanDir = 1; // every scan starts upwards
			simScanIsVfo = false;
			simScanStepAt = simMillis;
			simScanSet(KISS_SCAN_MOVING);
			simScanStarts++;
			return NULL;

		case KISS_SCAN_ASK_STOP:
			if ((simScan != KISS_SCAN_OFF) && simScanIsVfo && simMenuOpen) { return "menu open"; } // the VFO's stop draws its screen
			if (simScan != KISS_SCAN_OFF) { simScanSet(KISS_SCAN_OFF); simScanIsVfo = false; simScanStops++; }
			return NULL;

		case KISS_SCAN_ASK_NUISANCE:
		case KISS_SCAN_ASK_CONTINUE:
			if (simScan == KISS_SCAN_OFF) { return "not scanning"; }
			if (simScanIsVfo) { return "VFO mode"; }
			if (simMenuOpen) { return "menu open"; }
			if (simScan != KISS_SCAN_STOPPED) { return "not stopped"; }
			if (ask == KISS_SCAN_ASK_NUISANCE)
			{
				bool last = (simScanNuisances >= (simZoneChannelCount(simZone) - 2)); // two channels left: the scan ends on the other
				if (simScanNuisances < 8) { simScanNuisance[simScanNuisances++] = simChannelNumber; }
				simScanStep();
				simScanSet(last ? KISS_SCAN_OFF : KISS_SCAN_MOVING);
				return NULL;
			}
			simScanStep();
			simScanSet(KISS_SCAN_MOVING);
			return NULL;

		case KISS_SCAN_ASK_UP:
		case KISS_SCAN_ASK_DOWN:
			if (simScan == KISS_SCAN_OFF) { return "not scanning"; }
			simScanDir = ((ask == KISS_SCAN_ASK_UP) ? 1 : -1);
			if ((simScan == KISS_SCAN_STOPPED) && (simScanIsVfo == false) && (simMenuOpen == false)) { simScanStep(); simScanSet(KISS_SCAN_MOVING); }
			return NULL;

		default:
			return "bad request";
	}
}

const char *kissRadioSelect(int zone, int channel)
{
	const simCodeplugChannel_t *c = simCodeplugFind(channel);
	bool inZone = false;

	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	if (simTyping) { return "typing"; }
	if ((zone < 0) || (zone > SIM_ZONES)) { return "no such zone"; }
	for (int i = 0; (zone < SIM_ZONES) && (i < simZones[zone].count); i++) { inZone |= (simZones[zone].channels[i] == channel); }
	if ((c == NULL) || ((zone < SIM_ZONES) && (inZone == false))) { return "no such channel"; }

	simScanSet(KISS_SCAN_OFF); // any key on the radio would stop a scan; so does this
	simToneScan = false;
	simZone = zone;
	simInVfo = false;
	simTuneTo(c);
	simSelects++;
	return NULL;
}

// ---------------------------------------------------------------------------
// Channel Watch (channelWatch.c, section 20): its hands on the codeplug and
// the screens (aprsKissRadio.c on the radio) and the two receivers (trx.c),
// with the air they listen to.
// ---------------------------------------------------------------------------
static uint32_t simWatchAir = 0;          // a carrier on this frequency, 0: none
static bool     simWatchAirTone = true;   // it has the channel's tone: the speaker opens for it
static bool     simWatchOwnBusy = false;  // something is coming in on the channel the radio is on
static bool     simWatchIdleStuck = false; // the idle receiver shows a signal that is not there
static bool     simWatchGone = false;     // the watched channel has been deleted
static int      simWatchLooks = 0;        // looks made with the radio's own receiver
static int      simWatchBusyLooks = 0;    // of them, those made while the speaker was open: each takes the audio for its moment
#define SIM_WATCH_INPUT 14778000U         // the input of the repeater watched in section 20 (channel 3)
static int      simWatchIdleSets = 0;     // times the idle receiver was set to the frequency
static uint32_t simWatchIdleFreq = 0;
static uint32_t simWatchIdleSettled = 0;
static uint32_t simWatchVfo = 44600000;   // where the VFO is

bool kissRadioCanMove(void)
{
	return ((trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE) || simMenuOpen || simTyping || dmrDataJobInHand()) == false);
}

bool kissRadioWatchTarget(int channel, channelWatchTarget_t *target)
{
	const simCodeplugChannel_t *c = simCodeplugFind(channel);

	if ((c == NULL) || simWatchGone) { return false; }
	target->rxFreq = c->rx;
	target->txFreq = c->tx;
	target->digital = (c->fm == false);
	target->wide = c->wide;
	target->squelch = 60;
	target->hasInput = (c->tx != c->rx);
	target->inputSquelch = 60;
	return true;
}

const char *kissRadioGoToChannel(int channel)
{
	int zone = SIM_ZONES; // All Channels holds every channel

	for (int pass = -1; pass < SIM_ZONES; pass++)
	{
		int z = ((pass < 0) ? simZone : pass);
		bool holds = (z == SIM_ZONES);

		for (int i = 0; (z < SIM_ZONES) && (i < simZones[z].count); i++) { holds |= (simZones[z].channels[i] == channel); }
		if (holds) { zone = z; break; }
	}
	return kissRadioSelect(zone, channel);
}

const char *kissRadioGoBack(int zone, int channel, bool scan)
{
	const char *refusal;

	if (zone < 0)
	{
		if (kissRadioCanMove() == false) { return "menu open"; }
		simInVfo = true;
		simChannel.rxFreq = simChannel.txFreq = simWatchVfo;
		return NULL;
	}

	refusal = kissRadioSelect(zone, channel);
	if ((refusal == NULL) && scan) { refusal = kissRadioScan(KISS_SCAN_ASK_RESUME); }
	return refusal;
}

bool     trxWatchReceiversOff(void) { return (trxTransmissionEnabled || trxIsTransmitting); }
uint32_t trxWatchOwnFrequency(void) { return simChannel.rxFreq; }
// A carrier where the receiver is: on the repeater's input while the tone scan listens there.
static bool simWatchHere(void)
{
	if (simToneScan && simToneInput) { return (simInputAir || ((simChannel.txFreq == simWatchAir) && (simChannel.txFreq != simChannel.rxFreq))); }
	return ((simChannel.rxFreq == simWatchAir) || simWatchOwnBusy);
}
bool     trxWatchCarrier(void)      { return simWatchHere(); }
bool     trxWatchSignal(void)       { return simWatchHere(); }
// The speaker is shut while a tone scan runs.
bool     trxWatchHearing(void)      { return ((trxWatchReceiversOff() == false) && (simToneScan == false) && (((simChannel.rxFreq == simWatchAir) && simWatchAirTone) || simWatchOwnBusy)); }
bool     trxWatchOwnQuiet(bool ownSignal) { return ((ownSignal || trxWatchHearing()) == false); }
bool     trxWatchOwnFree(void)      { return (simToneScan == false); }
// A carrier on a frequency: the one on the air, or the station near enough on the repeater's input.
static bool simWatchOn(uint32_t freq) { return ((freq == simWatchAir) || (simInputAir && (freq == SIM_WATCH_INPUT))); }

bool trxWatchLook(const channelWatchTarget_t *target, uint8_t *noise)
{
	bool there = simWatchOn(target->rxFreq);

	simWatchLooks++;
	if (trxWatchHearing()) { simWatchBusyLooks++; }
	simMillis += (there ? 32U : (target->digital ? 80U : 40U)); // the main loop stands still meanwhile
	*noise = (there ? 20 : 100);
	return there;
}

bool trxWatchIdleReady(const channelWatchTarget_t *target)
{
	if (simWatchIdleFreq != target->rxFreq)
	{
		simWatchIdleFreq = target->rxFreq;
		simWatchIdleSets++;
		simWatchIdleSettled = (simMillis + 60U);
	}
	return ((int32_t) (simMillis - simWatchIdleSettled) >= 0);
}

uint8_t trxWatchIdleNoise(const channelWatchTarget_t *target)
{
	return ((simWatchOn(target->rxFreq) || simWatchIdleStuck) ? 20 : 100);
}

// The main loop with nothing in it but Channel Watch, for so many milliseconds.
static void watchRun(uint32_t ms, bool touched)
{
	uint32_t end = (simMillis + ms);

	while ((int32_t) (end - simMillis) > 0)
	{
		simMillis++;
		simPolls = 0;
		simScanTick();
		if (simToneScan && trxWatchSignal())
		{
			// As uiVFOModeToneScanStep(): a tone is tried only while a signal is there, where the scan listens, 150 ms each.
			if (simToneAt == (simToneInput ? simToneOfInput : simToneOfStation))
			{
				simToneScan = false; // heard: written to the channel
				simToneFound++;
				if (simToneInput)
				{
					simToneTx = simToneAt;
				}
				else
				{
					simToneRx = simToneAt;
					simWatchAirTone = true; // whose speaker now opens for the station
				}
			}
			else if (++simToneDwell >= 150)
			{
				simToneDwell = 0;
				simToneAt = (uint16_t) ((simToneAt % 154) + 1); // round the list again
			}
		}
		channelWatchTick(((trxWatchReceiversOff() == false) && simWatchHere()), touched);
		touched = false;
	}
}

// The knob at the radio: a channel of the zone it is on.
static void watchKnob(int channel)
{
	simInVfo = false;
	simTuneTo(simCodeplugFind(channel));
}

// ---------------------------------------------------------------------------
// The band scan (bandScan.c, section 21): the receivers (trx.c on the radio)
// and the air they are tuned across. A carrier is read on the steps within
// 7.5 kHz of it, the 25 kHz filter's half width, and the noise floor
// everywhere else; a reading taken sooner after tuning than the receiver
// needs reads half way, as a strength voltage that has not arrived does.
// ---------------------------------------------------------------------------
#define SIM_SWEEP_SIGNALS  6
#define SIM_SWEEP_FLOOR    (-120)
#define SIM_SWEEP_NEEDS_MS 3U
static uint32_t simSweepAirFreq[SIM_SWEEP_SIGNALS]; // tens of hertz, 0: none
static int      simSweepAirDbm[SIM_SWEEP_SIGNALS];
static uint32_t simSweepTuned = 0;       // where the scanning receiver is
static uint32_t simSweepTunedAt = 0;
static bool     simSweepIdle = false;    // the other band's receiver is the one scanning
static bool     simSweepWide = false;
static bool     simSweepOwnAway = false; // the radio's own receiver is off its channel
static int      simSweepBegins = 0;
static int      simSweepEnds = 0;
static int      simSweepEndsKeyed = 0;   // ended while the radio transmitted
static int      simSweepTunes = 0;
static int      simSweepReads = 0;
static int      simSweepSettles = 0;
static uint32_t simSweepLeastWait = 0;   // the shortest time from tuning to a reading
static uint32_t simSweepBackAt = 0;      // when the radio's own receiver came back

static void simSweepAir(int n, uint32_t hz, int dBm)
{
	simSweepAirFreq[n] = (hz / 10U);
	simSweepAirDbm[n] = dBm;
}

bool trxBandScanCanTune(uint32_t lo, uint32_t hi)
{
	bool vhf = ((lo >= 12700000U) && (hi <= 17800000U));
	bool uhf = ((lo >= 38000000U) && (hi <= 56400000U));

	return (vhf || uhf);
}

bool     trxBandScanTransmitting(void)  { return (trxTransmissionEnabled || trxIsTransmitting); }
uint32_t trxBandScanOwnFrequency(void)  { return simChannel.rxFreq; }
int      trxBandScanOwnMode(void)       { return ((simMode << 1) | (simWide ? 1 : 0)); }

void trxBandScanBegin(bool vhf, bool wide, bool idle)
{
	simSweepBegins++;
	simSweepLeastWait = 0xFFFFFFFFU;
	if (idle == false) { simSweepOwnAway = true; }
}

void trxBandScanTune(uint32_t freq, bool wide, bool idle)
{
	simSweepTuned = freq;
	simSweepTunedAt = simMillis;
	simSweepIdle = idle;
	simSweepWide = wide;
	simSweepTunes++;
}

uint8_t trxBandScanRead(bool vhf)
{
	uint32_t waited = (simMillis - simSweepTunedAt);
	int dBm = SIM_SWEEP_FLOOR;

	for (int i = 0; i < SIM_SWEEP_SIGNALS; i++)
	{
		uint32_t f = simSweepAirFreq[i];
		uint32_t off = ((f > simSweepTuned) ? (f - simSweepTuned) : (simSweepTuned - f));

		if ((f != 0) && (off <= (simSweepWide ? 750U : 375U)) && (simSweepAirDbm[i] > dBm)) { dBm = simSweepAirDbm[i]; }
	}
	if (waited < SIM_SWEEP_NEEDS_MS) { dBm = ((dBm + SIM_SWEEP_FLOOR) / 2); }
	if (waited < simSweepLeastWait) { simSweepLeastWait = waited; }
	simSweepReads++;
	return (uint8_t) (dBm + BAND_SCAN_LEVEL_OFFSET);
}

void trxBandScanEnd(bool idle)
{
	simSweepEnds++;
	if (trxBandScanTransmitting()) { simSweepEndsKeyed++; }
	if (idle == false) { simSweepOwnAway = false; simSweepBackAt = simMillis; }
}

void trxBandScanSettle(void)
{
	simSweepSettles++;
	simMillis += 75U; // the main loop stands still meanwhile
}

void kissRadioEndScans(void) { simScanSet(KISS_SCAN_OFF); }

// ---------------------------------------------------------------------------
// The crossband (crossband.c, section 25): the VFO and the screens
// (aprsKissRadio.c on the radio) and the input's receiver read while the
// radio transmits (trx.c). Its air is Channel Watch's (simWatchAir).
// ---------------------------------------------------------------------------
static bool     simXbKeptVfo = false;
static int      simXbKeptZone = 0;
static int      simXbKeptChannel = 0;
static int      simXbPower = -1;       // the VFO's own power, as the last direction set it
static int      simXbGoes = 0;
static int      simXbPutBacks = 0;
static bool     simXbLoud = false;     // the station's noise is up on a voice peak, its strength where it was

uint8_t trxWatchSquelch(bool digital, uint8_t sql, uint32_t rxFreq) { (void) digital; (void) sql; (void) rxFreq; return 60; }

const char *kissRadioCrossbandRefused(const crossbandAsk_t *ask)
{
	for (int i = 0; i < (ask->both ? 2 : 1); i++)
	{
		if (trxBandScanCanTune(ask->leg[i].rx, ask->leg[i].rx) == false) { return "out of band"; }
		if (trxBandScanCanTune(ask->leg[i].tx, ask->leg[i].tx) == false) { return "TX out of band"; }
	}
	return ((trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) ? "transmitting" : (kissRadioCanMove() ? NULL : "menu open"));
}

void kissRadioCrossbandKeep(void)
{
	simScanSet(KISS_SCAN_OFF);
	simXbKeptVfo = simInVfo;
	simXbKeptZone = simZone;
	simXbKeptChannel = simChannelNumber;
}

const char *kissRadioCrossbandGo(const crossbandLeg_t *leg, uint8_t squelch)
{
	simXbGoes++;
	simXbPower = leg->power;
	return kissRadioTune((int) (leg->rx * 10U), (leg->rxWide ? KISS_MODE_FM : KISS_MODE_FMN), squelch, (int) (leg->tx * 10U), leg->txTone, leg->rxTone, -1, 0, 0);
}

const char *kissRadioCrossbandPutBack(bool move)
{
	if (move == false) { return NULL; }
	if (kissRadioCanMove() == false) { return "menu open"; }
	simXbPutBacks++;
	if (simXbKeptVfo) { simChannel.rxFreq = simChannel.txFreq = simWatchVfo; return NULL; }
	return kissRadioSelect(simXbKeptZone, simXbKeptChannel);
}

void trxCrossbandRead(bool vhf, uint8_t *noise, uint8_t *signal)
{
	bool there = simWatchOn(simChannel.rxFreq);

	(void) vhf;
	*noise = ((there && (simXbLoud == false)) ? 20 : 100);
	*signal = (there ? 140 : 60);
}
void trxCrossbandReadDone(void) { }

// Decode Channel (decodeListen.c, section 26): the receiver's mode and the
// chip's count of good DMR frames.
static bool     simDmrOnAir = false;   // a DMR station on the frequency the radio is on
static uint32_t simGoodFrames = 0;
static int      simDecodeOwnMode;      // the channel's own
static int      simDecodeOpens = 0;
uint32_t HRC6000GoodFrames(void) { return simGoodFrames; }
static void simDecodeTick(void)
{
	if (simDmrOnAir && (simMode == RADIO_MODE_DIGITAL) && ((simMillis % 60U) == 0)) { simGoodFrames++; }
}
const char *kissRadioDecodeRefused(void)
{
	if (crossbandHoldsRadio()) { return "crossband"; }
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (kissRadioCanMove() == false) { return "menu open"; }
	simScanSet(KISS_SCAN_OFF);
	simDecodeOwnMode = simMode;
	return NULL;
}
void kissRadioDecodeOpen(bool dmr)
{
	simDecodeOpens++;
	simMode = (dmr ? RADIO_MODE_DIGITAL : RADIO_MODE_ANALOG);
}
bool kissRadioDecodeHasDmr(void) { return true; }
bool kissRadioDecodePutBack(void)
{
	if (kissRadioCanMove() == false) { return false; }
	CHECK(decodeListenIsOn() == false, "the channel was set up again with the filters still off");
	simMode = simDecodeOwnMode;
	return true;
}

// The mode, the power and the squelch of the channel the radio is on, and the
// VFO tuned by hand, as aprsKissRadio.c does them on the radio: its refusals,
// in its order. The power is the one kissRadioMeter() reports, below.
static int simPowerMw = 25000;

const uint16_t kissPowerLevels[KISS_POWER_LEVELS] = { 100, 250, 500, 750, 1000, 5000, 10000, 25000, 40000 };

int kissRadioSquelch(void) { return ((simMode == RADIO_MODE_ANALOG) ? simSquelch : 0); }

static const char *simChangeRefused(bool scanToo)
{
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	if (simTyping) { return "typing"; }
	if (simMonitoring) { return "monitoring"; }
	if (scanToo && (simScan != KISS_SCAN_OFF)) { return "scanning"; }
	return NULL;
}

static void simPutMode(int mode)
{
	simMode = ((mode == KISS_MODE_DMR) ? RADIO_MODE_DIGITAL : RADIO_MODE_ANALOG);
	if (mode != KISS_MODE_DMR) { simWide = (mode == KISS_MODE_FM); } // a DMR channel keeps the width it had as FM
}

const char *kissRadioSetMode(int mode)
{
	const char *why = simChangeRefused(true);

	if ((mode < KISS_MODE_FM) || (mode > KISS_MODE_DMR)) { return "bad request"; }
	if (why != NULL) { return why; }
	if ((mode == KISS_MODE_DMR) && simNoDmr) { return "no DMR"; }
	simPutMode(mode);
	simChanges++;
	return NULL;
}

const char *kissRadioSetPower(int milliwatts)
{
	static const int levels[] = { 100, 250, 500, 750, 1000, 5000, 10000, 25000, 40000 };
	const char *why = simChangeRefused(true);
	bool known = false;

	for (int i = 0; i < (int)(sizeof(levels) / sizeof(levels[0])); i++) { known |= (levels[i] == milliwatts); }
	if (known == false) { return "bad request"; }
	if (why != NULL) { return why; }
	simPowerMw = milliwatts;
	simChanges++;
	return NULL;
}

const char *kissRadioSetSquelch(int squelch)
{
	const char *why = simChangeRefused(true);

	if ((squelch < 1) || (squelch > 21)) { return "bad request"; }
	if (why != NULL) { return why; }
	if (simMode != RADIO_MODE_ANALOG) { return "DMR"; }
	simSquelch = squelch;
	simChanges++;
	return NULL;
}

// INPUT, as kissRadioReverse() in aprsKissRadio.c: the radio's own reverse
// repeater, with its refusals in its order. A scan is stopped first.
static bool simReversed = false;

bool kissRadioReversed(void) { return simReversed; }

const char *kissRadioReverse(bool on)
{
	const char *why = simChangeRefused(false);

	if (why != NULL) { return why; }
	if (on == simReversed) { return NULL; }
	if (on && (simChannel.txFreq == simChannel.rxFreq)) { return "simplex"; }
	if (simScan != KISS_SCAN_OFF)
	{
		why = kissRadioScan(KISS_SCAN_ASK_STOP);
		if (why != NULL) { return why; }
	}
	simReversed = on;
	simChanges++;
	return NULL;
}

// TALKAROUND, as kissRadioSetTalkaround() in aprsKissRadio.c: the radio's own
// talkaround, with its refusals in its order. A scan is stopped first, and
// reverse repeater ends with it.
static bool simTalkaround = false;

bool kissRadioTalkaround(void) { return simTalkaround; }

const char *kissRadioSetTalkaround(bool on)
{
	const char *why = simChangeRefused(false);

	if (why != NULL) { return why; }
	if (on == simTalkaround) { return NULL; }
	if (on && (simChannel.txFreq == simChannel.rxFreq)) { return "simplex"; }
	if (simScan != KISS_SCAN_OFF)
	{
		why = kissRadioScan(KISS_SCAN_ASK_STOP);
		if (why != NULL) { return why; }
	}
	simTalkaround = on;
	if (on) { simReversed = false; }
	simChanges++;
	return NULL;
}

// The DMR time slot, and the channel's number as the radio's screen gives it.
static int simSlot = 1;

int kissRadioSlot(void) { return ((simMode == RADIO_MODE_DIGITAL) ? simSlot : 0); }

int kissRadioChannelShown(void)
{
	if (simInVfo) { return 0; }
	if (simZone == SIM_ZONES) { return simChannelNumber; } // All Channels: the codeplug's number
	for (int i = 0; i < simZones[simZone].count; i++)
	{
		if (simZones[simZone].channels[i] == simChannelNumber) { return (i + 1); }
	}
	return 0;
}

static int simColour = 1;

int kissRadioColourCode(void) { return ((simMode == RADIO_MODE_DIGITAL) ? simColour : -1); }

const char *kissRadioSetColourCode(int cc)
{
	const char *why = simChangeRefused(true);

	if ((cc < 0) || (cc > 15)) { return "bad request"; }
	if (why != NULL) { return why; }
	if (simMode != RADIO_MODE_DIGITAL) { return "FM"; }
	simColour = cc;
	simChanges++;
	return NULL;
}

// What the radio calls on DMR, and SELECT with a station's time slot, colour
// code and talk group, as kissRadioSelectDmr() in aprsKissRadio.c: its
// refusals in its order, an FM channel left alone.
uint32_t kissRadioTalkGroup(void) { return ((simMode == RADIO_MODE_DIGITAL) ? simTalkGroup : 0); }

const char *kissRadioSelectDmr(int zone, int channel, int slot, int cc, int tg)
{
	const simCodeplugChannel_t *c = simCodeplugFind(channel);
	const char *why;
	bool asked = ((slot != 0) || (cc >= 0) || (tg != 0));

	if ((slot < 0) || (slot > 2) || (cc < -1) || (cc > 15) || (tg < 0) || (tg > 16777215)) { return "bad request"; }
	if (asked && simNoDmr) { return "no DMR"; }
	if (asked && (c != NULL) && c->fm) { return "FM"; }
	why = kissRadioSelect(zone, channel);
	if ((why != NULL) || (asked == false)) { return why; }
	if (tg != 0) { simTalkGroup = (uint32_t) tg; }
	if (cc >= 0) { simColour = cc; }
	if (slot != 0) { simSlot = slot; }
	return NULL;
}

const char *kissRadioSetSlot(int slot)
{
	const char *why = simChangeRefused(true);

	if ((slot < 1) || (slot > 2)) { return "bad request"; }
	if (why != NULL) { return why; }
	if (simMode != RADIO_MODE_DIGITAL) { return "FM"; }
	simSlot = slot;
	simChanges++;
	return NULL;
}

// A channel's Scan-skip, as aprsKissRadio.c sets it on the radio: its refusals,
// in its order, and no write when the flags are as asked already.
const char *kissRadioSetSkip(int channel, bool skip)
{
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	if ((channel < 1) || (channel > 1024) || (simCodeplugFind(channel) == NULL)) { return "no such channel"; }
	if (simSkip[channel] != skip) { simSkip[channel] = skip; simSkipWrites++; }
	return NULL;
}

// Channel Watch set by the PC, as aprsKissRadio.c sets it on the radio.
const char *kissRadioSetWatch(int channel, bool on, int scan)
{
	channelWatchTarget_t target;

	if ((channel < 1) || (channel > 1024) || (simCodeplugFind(channel) == NULL)) { return "no such channel"; }
	if ((on || (scan > 0)) && (kissRadioWatchTarget(channel, &target) == false)) { return "out of band"; }
	if ((scan > 0) && target.digital) { return "not FM"; }
	if ((scan & CHANNEL_WATCH_SCAN_IN) && (scan > 0) && (target.txFreq == target.rxFreq)) { return "no input"; }
	channelWatchSet(channel, on);
	if (scan >= 0) { channelWatchScanSet((uint8_t) scan); }
	return NULL;
}

// The tone scan on the channel the radio is on, as Channel Watch starts it:
// from the first tone, or carried on from fromTone; on the input when inputHz.
const char *kissRadioWatchToneScan(uint32_t inputHz, uint16_t fromTone)
{
	if (simToneRefuse != NULL) { return simToneRefuse; }
	simToneInput = (inputHz != 0);
	simToneFrom = fromTone;
	simToneAt = ((fromTone == 0xFFFF) ? 1 : fromTone);
	simToneDwell = 0;
	simToneScan = true;
	simToneStarts++;
	return NULL;
}

uint16_t kissRadioToneScanAt(void)     { return (simToneScan ? simToneAt : 0xFFFF); }
uint8_t  kissRadioToneScanFound(void)  { return simToneFound; }
void     kissRadioWatchToneScanEnd(void) { simToneScan = false; }

// The radio's tones, as kissRadioHasTone() in aprsKissRadio.c finds them in
// trx.c's tables: here only the few the tests use, and DCS 023.
static bool simHasTone(int tone)
{
	if (tone == CODEPLUG_CSS_TONE_NONE) { return true; }
	if ((tone > 0) && ((tone & CSS_TYPE_DCS_MASK) == 0)) { return (tone == 670) || (tone == 744) || (tone == 1000) || (tone == 1072) || (tone == 2541); }
	return (tone > 0) && ((tone & CSS_TYPE_DCS) != 0) && ((tone & ~CSS_TYPE_DCS_MASK) == 0x023);
}

static bool simOutOfBand(uint32_t f) // what the MD-9600 cannot be tuned to (RADIO_HARDWARE_FREQUENCY_BANDS in trx.c)
{
	return ((f < 12700000U) || (f > 17800000U)) && ((f < 38000000U) || (f > 56400000U));
}

const char *kissRadioTune(int hz, int mode, int squelch, int txHz, int txTone, int rxTone, int cc, int slot, int tg)
{
	const char *why = simChangeRefused(false);
	uint32_t f = (uint32_t)(hz / 10);
	uint32_t tf = (txHz != 0) ? (uint32_t)(txHz / 10) : f;

	if ((hz <= 0) || (txHz < 0) || (mode < KISS_MODE_FM) || (mode > KISS_MODE_DMR) || ((squelch != 0) && ((squelch < 1) || (squelch > 21))) ||
			((txTone != KISS_TONE_KEEP) && !simHasTone(txTone)) || ((rxTone != KISS_TONE_KEEP) && !simHasTone(rxTone)) ||
			(cc < -1) || (cc > 15) || (slot < 0) || (slot > 2) || (tg < 0) || (tg > 16777215)) { return "bad request"; }
	if (why != NULL) { return why; }
	if (simOutOfBand(f) || simOutOfBand(tf)) { return "out of band"; }
	if ((mode == KISS_MODE_DMR) && simNoDmr) { return "no DMR"; }

	simScanSet(KISS_SCAN_OFF); // any key on the radio would stop a scan; so does this
	simScanIsVfo = false;
	simInVfo = true;
	simChannel.rxFreq = f;
	simChannel.txFreq = tf;
	if (txTone != KISS_TONE_KEEP) { simChannel.txTone = (uint16_t) txTone; }
	if (rxTone != KISS_TONE_KEEP) { simChannel.rxTone = (uint16_t) rxTone; }
	simChannel.aprsConfigIndex = 0;
	simChannelRxOnly = false;
	simPutMode(mode);
	if ((squelch != 0) && (mode != KISS_MODE_DMR)) { simSquelch = squelch; }
	if ((cc >= 0) && (mode == KISS_MODE_DMR)) { simColour = cc; }
	if ((slot != 0) && (mode == KISS_MODE_DMR)) { simSlot = slot; }
	if ((tg != 0) && (mode == KISS_MODE_DMR)) { simTalkGroup = (uint32_t) tg; }
	simTunes++;
	return NULL;
}

// TRACK, as kissRadioTrack() in aprsKissRadio.c: the VFO the radio is on moved
// to two frequencies and nothing else; its refusals in its order. A menu open
// on the radio does not refuse it, nor a frame of the PC's that waits.
static int simTracks = 0;
const char *kissRadioTrack(int rxHz, int txHz, int txTone)
{
	uint32_t f = (uint32_t)((rxHz + 5) / 10);
	uint32_t tf = (uint32_t)((txHz + 5) / 10);

	if ((rxHz <= 0) || (txHz <= 0) || ((txTone != KISS_TONE_KEEP) && !simHasTone(txTone))) { return "bad request"; }
	if (simInVfo == false) { return "not VFO"; }
	if (simMode != RADIO_MODE_ANALOG) { return "not FM"; }
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if ((simScan != KISS_SCAN_OFF) || simToneScan) { return "scanning"; }
	if (simOutOfBand(f) || simOutOfBand(tf)) { return "out of band"; }

	if (txTone != KISS_TONE_KEEP) { simChannel.txTone = (uint16_t) txTone; }
	simChannel.rxFreq = f;
	simChannel.txFreq = tf;
	simTracks++;
	return NULL;
}

// The APRS configurations in the codeplug: none, until a test adds one.
static codeplugAPRS_Config_t simAprsConfig;
static int simAprsConfigCount = 0;
int codeplugAPRSConfigGetCount(void) { return simAprsConfigCount; }
bool codeplugAPRSGetDataForIndex(int index, codeplugAPRS_Config_t *APRS_Buf) // as codeplug.c: an index there is none for clears the buffer
{
	if ((index > 0) && (index <= simAprsConfigCount)) { memcpy(APRS_Buf, &simAprsConfig, sizeof(codeplugAPRS_Config_t)); return true; }
	memset(APRS_Buf, 0, sizeof(codeplugAPRS_Config_t));
	return false;
}

// This station's SSID, as aprsKissRadio.c writes it: its refusals in its order,
// the first config made when there is none, no write when it is as asked.
static int simAprsWrites = 0;
const char *kissRadioSetSsid(int ssid)
{
	if ((ssid < 0) || (ssid > 15)) { return "bad request"; }
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	if (simAprsConfigCount == 0)
	{
		memset(&simAprsConfig, 0, sizeof(simAprsConfig));
		memcpy(simAprsConfig.name, "APRS1", 5);
		memcpy(simAprsConfig.paths[0].name, "WIDE1", 5);
		simAprsConfig.paths[0].SSID = 1;
		memcpy(simAprsConfig.paths[1].name, "WIDE2", 5);
		simAprsConfig.paths[1].SSID = 1;
		simAprsConfig.senderSSID = 0xFF;
		simAprsConfigCount = 1;
	}
	if (simAprsConfig.senderSSID != ssid) { simAprsConfig.senderSSID = (uint8_t) ssid; simAprsWrites++; }
	return NULL;
}
int codeplugAPRSGetIndexOfName(char *configName) { (void) configName; return 0; }

// The New key: zones and channels added to the codeplug. The stand-in keeps
// what was asked, and refuses as aprsKissRadio.c does in its order, as far as
// the stand-in codeplug lets it (its lists are fixed: nothing new shows in them).
static char simNewZoneName[KISS_RADIO_NAME_SIZE];
static int  simNewZones = 0;
static kissRadioNewChannel_t simNewChannel;
static int  simNewChannels = 0;
bool kissRadioTgListName(int n, char *name)
{
	if ((n != 2) && (n != 5)) { return false; } // two lists, with a gap before each
	snprintf(name, KISS_RADIO_NAME_SIZE, "%s", ((n == 2) ? "BM Arizona" : "Local TGs"));
	return true;
}
// List 2 has two talk groups, list 5 one; list 2 is used by two channels.
bool kissRadioTgListMember(int n, int i, uint32_t *tg, char *name)
{
	static const uint32_t two[] = { 3104, 91 };
	if ((n == 2) && (i >= 0) && (i < 2)) { *tg = two[i]; snprintf(name, KISS_RADIO_NAME_SIZE, "%s", ((i == 0) ? "Arizona" : "Worldwide")); return true; }
	if ((n == 5) && (i == 0)) { *tg = 9; snprintf(name, KISS_RADIO_NAME_SIZE, "Local"); return true; }
	return false;
}
int kissRadioTgListUsers(int n) { return ((n == 2) ? 2 : 0); }
static int      simTgListN = 0;
static uint32_t simTgListTgs[KISS_RADIO_TG_LIST_SIZE];
static int      simTgListCount = 0;
static char     simTgListName[KISS_RADIO_NAME_SIZE];
static int      simTgListWrites = 0;
const char *kissRadioSetTgList(int n, const uint32_t *tgs, int count, const char *name)
{
	if ((n < 1) || (n > KISS_RADIO_TG_LISTS) || (count < 1) || (count > KISS_RADIO_TG_LIST_SIZE) || (strlen(name) == 0) || (strlen(name) > 16)) { return "bad request"; }
	for (int i = 0; i < count; i++) { if ((tgs[i] < 1) || (tgs[i] > 16777215)) { return "bad request"; } }
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	if (simTyping) { return "typing"; }
	simTgListN = n;
	memcpy(simTgListTgs, tgs, (size_t) count * sizeof(uint32_t));
	simTgListCount = count;
	snprintf(simTgListName, sizeof(simTgListName), "%s", name);
	simTgListWrites++;
	return NULL;
}
static int  simTgNameTg = 0;
static char simTgName[KISS_RADIO_NAME_SIZE];
static int  simTgNames = 0;
const char *kissRadioNameTalkGroup(int tg, const char *name)
{
	if ((tg < 1) || (tg > 16777215) || (strlen(name) == 0) || (strlen(name) > 16)) { return "bad request"; }
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	simTgNameTg = tg;
	snprintf(simTgName, sizeof(simTgName), "%s", name);
	simTgNames++;
	return NULL;
}
const char *kissRadioNewZone(const char *name)
{
	char existing[KISS_RADIO_NAME_SIZE];

	if ((strlen(name) == 0) || (strlen(name) > 16)) { return "bad request"; }
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	for (int n = 0; n < SIM_ZONES; n++) { if (kissRadioZoneName(n, existing) && (strcmp(existing, name) == 0)) { return "name exists"; } }
	snprintf(simNewZoneName, sizeof(simNewZoneName), "%s", name);
	simNewZones++;
	return NULL;
}
const char *kissRadioNewChannel(const kissRadioNewChannel_t *ch)
{
	bool dmr = (ch->mode == KISS_MODE_DMR);

	if ((strlen(ch->name) == 0) || (ch->rxHz <= 0) || (ch->txHz <= 0) || (ch->mode < KISS_MODE_FM) || (ch->mode > KISS_MODE_DMR) ||
			(!dmr && (!simHasTone(ch->rxTone) || !simHasTone(ch->txTone))) ||
			(dmr && ((ch->cc < 0) || (ch->cc > 15) || (ch->slot < 1) || (ch->slot > 2) || (ch->tg < 0) || (ch->tgList < 0) || (ch->tgList > KISS_RADIO_TG_LISTS)))) { return "bad request"; }
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	if (simTyping) { return "typing"; }
	if (simOutOfBand((uint32_t)(ch->rxHz / 10)) || simOutOfBand((uint32_t)(ch->txHz / 10))) { return "out of band"; }
	if ((ch->zone < 0) || (ch->zone > SIM_ZONES)) { return "no such zone"; }
	if ((ch->zone < SIM_ZONES) && (simZones[ch->zone].count >= 80)) { return "zone full"; }
	if (dmr && (ch->tgList != 0) && (ch->tgList != 2) && (ch->tgList != 5)) { return "no such TG list"; }
	simNewChannel = *ch;
	simNewChannels++;
	return NULL;
}

static kissRadioNewChannel_t simEditChannel;
static int  simEditNumber = 0;
static int  simEditChannels = 0;
const char *kissRadioEditChannel(int channel, const kissRadioNewChannel_t *ch)
{
	bool dmr = (ch->mode == KISS_MODE_DMR);

	if ((strlen(ch->name) == 0) || (ch->rxHz <= 0) || (ch->txHz <= 0) || (ch->mode < KISS_MODE_FM) || (ch->mode > KISS_MODE_DMR) ||
			(!dmr && (!simHasTone(ch->rxTone) || !simHasTone(ch->txTone))) ||
			(dmr && ((ch->cc < 0) || (ch->cc > 15) || (ch->slot < 1) || (ch->slot > 2) || (ch->tg < 0) || (ch->tgList < 0) || (ch->tgList > KISS_RADIO_TG_LISTS)))) { return "bad request"; }
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	if (simTyping) { return "typing"; }
	if (simOutOfBand((uint32_t)(ch->rxHz / 10)) || simOutOfBand((uint32_t)(ch->txHz / 10))) { return "out of band"; }
	if (simCodeplugFind(channel) == NULL) { return "no such channel"; }
	if (dmr && (ch->tgList != 0) && (ch->tgList != 2) && (ch->tgList != 5)) { return "no such TG list"; }
	simEditChannel = *ch;
	simEditNumber = channel;
	simEditChannels++;
	return NULL;
}

// The Delete key, the zones a channel is in, and a zone renamed or deleted
// (link version 23): what was asked is kept, the refusals are those of
// aprsKissRadio.c in its order, and the fixed lists stay as they are.
static int  simZoneChangeZone = -1;
static int  simZoneChangeChannel = 0;
static int  simZoneAdds = 0;
static int  simZoneDrops = 0;
static int  simDeletedChannel = 0;
static int  simDeletedChannels = 0;
static int  simRenamedZone = -1;
static char simRenamedZoneName[KISS_RADIO_NAME_SIZE];
static int  simRenamedZones = 0;
static int  simDeletedZone = -1;
static int  simDeletedZones = 0;
static const char *simListRefused(void)
{
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	if (simTyping) { return "typing"; }
	return NULL;
}
bool kissRadioZoneHolds(int zone, int channel)
{
	bool holds = false;

	for (int i = 0; (zone >= 0) && (zone < SIM_ZONES) && (i < simZones[zone].count); i++) { holds |= (simZones[zone].channels[i] == channel); }
	return holds;
}
const char *kissRadioZoneChannel(int zone, int channel, bool add)
{
	const char *why = simListRefused();

	if (why != NULL) { return why; }
	if ((zone < 0) || (zone >= SIM_ZONES)) { return "no such zone"; }
	if (simCodeplugFind(channel) == NULL) { return "no such channel"; }
	if (kissRadioZoneHolds(zone, channel) == add) { return NULL; } // as asked already: nothing written
	simZoneChangeZone = zone;
	simZoneChangeChannel = channel;
	if (add) { simZoneAdds++; } else { simZoneDrops++; }
	return NULL;
}
const char *kissRadioDeleteChannel(int channel)
{
	const char *why = simListRefused();

	if (why != NULL) { return why; }
	if (simCodeplugFind(channel) == NULL) { return "no such channel"; }
	simDeletedChannel = channel;
	simDeletedChannels++;
	return NULL;
}
const char *kissRadioRenameZone(int zone, const char *name)
{
	char existing[KISS_RADIO_NAME_SIZE];
	const char *why;

	if ((strlen(name) == 0) || (strlen(name) > 16)) { return "bad request"; }
	why = simListRefused();
	if (why != NULL) { return why; }
	if ((zone < 0) || (zone >= SIM_ZONES)) { return "no such zone"; }
	for (int n = 0; n < SIM_ZONES; n++) { if (kissRadioZoneName(n, existing) && (strcmp(existing, name) == 0)) { return ((n == zone) ? NULL : "name exists"); } }
	simRenamedZone = zone;
	snprintf(simRenamedZoneName, sizeof(simRenamedZoneName), "%s", name);
	simRenamedZones++;
	return NULL;
}
const char *kissRadioDeleteZone(int zone)
{
	const char *why = simListRefused();

	if (why != NULL) { return why; }
	if ((zone < 0) || (zone >= SIM_ZONES)) { return "no such zone"; }
	simDeletedZone = zone;
	simDeletedZones++;
	return NULL;
}

// Somebody else on the frequency: the squelch is open and the green LED is on.
// simBusyChecks makes it clear after that many looks at the squelch.
static bool simChannelBusy = false;
static int  simBusyChecks = 0;
static int  simLedRed = 0;
static bool simWatchdogOn = true;
static bool simGpsInputOn = true;
void watchdogRun(bool run) { simWatchdogOn = run; }
void gpsDataInputStartStop(bool enable) { simGpsInputOn = enable; }
void LedWrite(int led, int on) { if (led == LED_RED) { simLedRed = on; } }
int  LedRead(int led) { return ((led == LED_GREEN) ? (simChannelBusy ? 1 : 0) : simLedRed); }
uint8_t getAudioAmpStatus(void) { return (uint8_t)(simChannelBusy ? AUDIO_AMP_MODE_RF : 0); }

// The radio's two lights, its signal meter and its power setting, as
// aprsKissRadio.c reads them for STAT: the lights are the ones above, the
// meter and the power are what a test sets.
static int simRssiDbm = -121;
static int simMeterReads = 0;
void kissRadioMeter(bool *rx, bool *tx, int *dBm, int *milliwatts)
{
	simMeterReads++;
	*rx = (LedRead(LED_GREEN) != 0);
	*tx = (LedRead(LED_RED) != 0);
	*dBm = simRssiDbm;
	*milliwatts = simPowerMw;
}

// The radio's temperature, in tenths of a degree Celsius: what a test sets.
static int simTemperature = 312;
int kissRadioTemperature(void) { return simTemperature; }

// Who is talking on DMR, as aprsKissRadio.c reads it from the head of the
// radio's Last Heard list: what a test sets, and as there nobody on FM, while
// the radio transmits or in hotspot mode.
static bool     simTalkerUp = false;
static uint32_t simTalkerId = 0;
static uint32_t simTalkerTo = 0;
static bool     simTalkerPc = false;  // a private call: simTalkerTo is the ID called
static int      simTalkerSlot = 1;
static char     simTalkerName[KISS_RADIO_TALKER_NAME_SIZE] = ""; // "": the radio has only the number
static uint32_t simOwnDmrId = 3104555;
bool kissRadioDmrTalker(uint32_t *id, uint32_t *to, bool *privateCall, int *slot, char *name)
{
	if ((simTalkerUp == false) || (simMode != RADIO_MODE_DIGITAL) || trxTransmissionEnabled || trxIsTransmitting || (settingsUsbMode == USB_MODE_HOTSPOT))
	{
		return false;
	}
	*id = simTalkerId;
	*to = simTalkerTo;
	*privateCall = simTalkerPc;
	*slot = simTalkerSlot;
	snprintf(name, KISS_RADIO_TALKER_NAME_SIZE, "%s", simTalkerName);
	return true;
}
uint32_t kissRadioOwnDmrId(void) { return simOwnDmrId; }

// The callsign and the DMR ID set from the PC, as aprsKissRadio.c writes them:
// its refusals in its order, no write when it is as asked.
static char     simCallWritten[9];
static int      simCallWrites = 0;
static uint32_t simUserDmrId = 3104555;
static int      simDmrIdWrites = 0;
uint32_t kissRadioUserDmrId(void) { return simUserDmrId; }
const char *kissRadioSetCallsign(const char *call)
{
	char wanted[9];
	size_t n = strlen(call);

	if ((n == 0) || (n > 8)) { return "bad request"; }
	for (size_t i = 0; i <= n; i++)
	{
		wanted[i] = (char) toupper((unsigned char) call[i]);
		if ((i < n) && (isalnum((unsigned char) wanted[i]) == 0)) { return "bad request"; }
	}
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	if (strcmp(simOwnCall, wanted) != 0) { strcpy(simCallWritten, wanted); simOwnCall = simCallWritten; simCallWrites++; }
	return NULL;
}
const char *kissRadioSetDmrId(int id)
{
	if ((id < 1) || (id > 16777215)) { return "bad request"; }
	if (trxTransmissionEnabled || (aprsTxProgress != APRS_TX_IDLE)) { return "transmitting"; }
	if (simMenuOpen) { return "menu open"; }
	if (simUserDmrId != (uint32_t) id) { simUserDmrId = (uint32_t) id; simDmrIdWrites++; }
	simOwnDmrId = simUserDmrId;
	return NULL;
}
bool HRC6000VoiceIsRecent(void) { return (simTalkerUp && (simMode == RADIO_MODE_DIGITAL) && (trxTransmissionEnabled == false)); } // a station talking on the slot
bool trxCheckAnalogSquelch(void)
{
	if ((simBusyChecks > 0) && (--simBusyChecks == 0)) { simChannelBusy = false; }
	return simChannelBusy;
}
void trxSquelchHoldGetDiag(uint8_t *floor, uint8_t *station, uint16_t *holds, uint16_t *dropouts, char *why, int16_t *drop) { *floor = 60; *station = 140; *holds = 3; *dropouts = 1; *why = 'd'; *drop = 44; }
void stackGaugeLine(char *text, int size) { snprintf(text, (size_t) size, "Stk i4868 m8192 c5000"); } // the longest it can be
void vTaskDelay(uint32_t ticks) { simMillis += ticks; }

// Keying up, as trxSetTX() and HRC6000SetFMTx() do it: the codec register is
// written with the microphone on. The receive capture has to have let go, and
// handed the register back, before this - not on its next pass of the loop.
static int  simKeyUps = 0;
static bool simToneOn = false; // the C6000's tone generator is feeding the modulator
void trxSetTX(void)
{
	CHECK((i2sRxTapCallback == NULL) && (!simAdcRunning || crossbandIsRelaying()), "the radio was keyed with the receive capture still running"); // the crossband sends what it hears
	CHECK(simRegE0 == 0x09, "the radio was keyed with the codec register not handed back (E0=%02X)", simRegE0);
	trxTransmissionEnabled = true;
	trxIsTransmitting = true;
	simRegE0 = 0xC9;
	simKeyUps++;
}
void trxActivateRx(bool critical) { (void) critical; simRegE0 = 0x09; } // back to receive: the C6000 is set up for it again
void HRC6000SetMic(bool isOn) { simRegE0 = (uint8_t)(isOn ? (simRegE0 | 0x40) : (simRegE0 & 0xBF)); } // as HR-C6000.c: bit 6 of the same register
void trxSetTone1(int toneFreq) { (void) toneFreq; simToneOn = true; }
void trxDTMFoff(bool enableMic) { (void) enableMic; simToneOn = false; }
void trxSelectVoiceChannel(uint8_t channel) { (void) channel; }
void trxSetRxCSS(int device, uint16_t tone) { (void) device; (void) tone; }

// The C6000's tone generator: aprs.c writes the frequency of the next bit.
static uint8_t simToneHi = 0;
static uint8_t simToneLo = 0;
int SPI0WritePageRegByteExtended(uint8_t page, uint16_t reg, uint8_t val)
{
	if (page == 0x01)
	{
		if (reg == 0x11B) { simToneHi = val; }
		else if (reg == 0x11A) { simToneLo = val; }
	}
	return 0;
}

// TIM6, whose interrupt clocks the bits out.
TIM_HandleTypeDef htim6;
static bool simTim6Running = false;
HAL_StatusTypeDef HAL_TIM_Base_Init(TIM_HandleTypeDef *htim) { (void) htim; return HAL_OK; }
HAL_StatusTypeDef HAL_TIMEx_MasterConfigSynchronization(TIM_HandleTypeDef *htim, TIM_MasterConfigTypeDef *config) { (void) htim; (void) config; return HAL_OK; }
HAL_StatusTypeDef HAL_TIM_Base_Start_IT(TIM_HandleTypeDef *htim) { (void) htim; simTim6Running = true; return HAL_OK; }
HAL_StatusTypeDef HAL_TIM_Base_Stop_IT(TIM_HandleTypeDef *htim) { (void) htim; simTim6Running = false; return HAL_OK; }
void Error_Handler(void) { CHECK(false, "Error_Handler() was called"); }

// ---------------------------------------------------------------------------
// The USB serial port: the ST stack under usbd_cdc_if.c (which is compiled
// here as it is in the firmware), the CPS code that answers requests, and the
// PC at the other end of the cable.
// ---------------------------------------------------------------------------
volatile int com_request = 0;
volatile uint8_t com_requestbuffer[COM_REQUESTBUFFER_SIZE];
volatile uint8_t usbComSendBuf[COM_BUFFER_SIZE];
volatile int comRecvMMDVMIndexIn = 0;
volatile int comRecvMMDVMIndexOut = 0;
volatile int comRecvMMDVMFrameCount = 0;
volatile int settingsUsbMode = USB_MODE_CPS;
bool settingsIsOptionBitSet(bitfieldOptions_t bit) { return ((nonVolatileSettings.bitfieldOptions & (uint32_t) bit) != 0); }
void settingsSetOptionBit(bitfieldOptions_t bit, bool set) { if (set) { nonVolatileSettings.bitfieldOptions |= (uint32_t) bit; } else { nonVolatileSettings.bitfieldOptions &= ~(uint32_t) bit; } }

USBD_HandleTypeDef hUsbDeviceFS;
static USBD_CDC_HandleTypeDef simCdc;
static bool    simPcReading = true;  // the PC collects each transfer within the millisecond
static uint8_t simPcIn[262144];      // everything the PC has received, in order
static int     simPcInLen = 0;
static int     simCpsRequests = 0;
uint8_t USBD_CDC_SetTxBuffer(USBD_HandleTypeDef *pdev, uint8_t *pbuff, uint32_t length) { (void) pdev; simCdc.TxBuffer = pbuff; simCdc.TxLength = length; return USBD_OK; }
uint8_t USBD_CDC_SetRxBuffer(USBD_HandleTypeDef *pdev, uint8_t *pbuff) { (void) pdev; (void) pbuff; return USBD_OK; }
uint8_t USBD_CDC_ReceivePacket(USBD_HandleTypeDef *pdev) { (void) pdev; return USBD_OK; }
uint8_t USBD_LL_FlushEP(USBD_HandleTypeDef *pdev, uint8_t ep_addr) { (void) pdev; (void) ep_addr; return USBD_OK; }
uint8_t USBD_CDC_TransmitPacket(USBD_HandleTypeDef *pdev) { (void) pdev; simCdc.TxState = 1; return USBD_OK; }

// Once a millisecond: the PC collects the transfer in flight, if it is reading.
static void simUsbTick(void)
{
	if ((simCdc.TxState != 0) && simPcReading)
	{
		for (uint32_t i = 0; (i < simCdc.TxLength) && (simPcInLen < (int) sizeof(simPcIn)); i++)
		{
			simPcIn[simPcInLen++] = simCdc.TxBuffer[i];
		}
		simCdc.TxState = 0;
	}
}

// What tick_com_request() and handleCPSRequest() in usb_com.c do with a request,
// as far as the link is concerned: the radio-information read the companion uses
// to recognise an MD-9600, the CPS's C commands, and '-' for anything else.
static void simCpsTick(void)
{
	int n = 1;

	if ((com_request != 1) || (settingsUsbMode != USB_MODE_CPS))
	{
		return;
	}

	aprsKissCpsActivity();
	simCpsRequests++;
	usbComSendBuf[0] = '-';

	if ((com_requestbuffer[0] == 'R') && (com_requestbuffer[1] == 9))
	{
		uint8_t info[46] = { 3, 0, 0, 0, 5, 0, 0, 0 };

		memcpy(&info[8], "abc1234", 7);
		memcpy(&info[24], "20261205120000", 14);
		usbComSendBuf[0] = 'R';
		usbComSendBuf[1] = 0;
		usbComSendBuf[2] = sizeof(info);
		memcpy((uint8_t *) &usbComSendBuf[3], info, sizeof(info));
		n = 3 + sizeof(info);
	}
	else if (com_requestbuffer[0] == 'C')
	{
		if ((com_requestbuffer[1] == 0) || (com_requestbuffer[1] == 254))
		{
			aprsKissCpsBegin();
		}
		else if (com_requestbuffer[1] == 7)
		{
			aprsKissCpsEnd();
		}
	}

	com_request = 0;
	CDC_Transmit_FS((uint8_t *) usbComSendBuf, (uint16_t) n);
}

// The PC writes: cut into USB packets of 64 bytes at most, as the host does,
// each handed to the interface as its interrupt would.
static void usbFromPc(const uint8_t *bytes, int len, int packetSize, bool loopBetween);

// ---------------------------------------------------------------------------
// The display: every call is recorded, checked against the edges of the glass,
// and drawn into a character grid for the print-out.
// ---------------------------------------------------------------------------
#define GRID_COLS 21
#define GRID_ROWS 8
static char grid[GRID_ROWS][GRID_COLS + 1];
static bool rowInverse[GRID_ROWS];
static char bigText[4][24];
static int  bigCount = 0;
static char titleText[24] = "";
static int  renders = 0;

static int fontW(ucFont_t f) { return ((f == FONT_SIZE_1) || (f == FONT_SIZE_1_BOLD)) ? 6 : ((f == FONT_SIZE_4) ? 16 : 8); }
static int fontH(ucFont_t f) { return ((f == FONT_SIZE_3) ? 16 : ((f == FONT_SIZE_4) ? 32 : 8)); }

void displayClearBuf(void)
{
	for (int r = 0; r < GRID_ROWS; r++) { memset(grid[r], ' ', GRID_COLS); grid[r][GRID_COLS] = 0; rowInverse[r] = false; }
	bigCount = 0;
	titleText[0] = 0;
}
void displayRender(void) { renders++; }
void displayFillRect(int16_t x, int16_t y, int16_t w, int16_t h, bool inv)
{
	(void) inv;
	CHECK((x >= 0) && (y >= 0) && ((x + w) <= DISPLAY_SIZE_X) && ((y + h) <= DISPLAY_SIZE_Y), "fill rect off the display: %d,%d %dx%d", x, y, w, h);
}
int displayPrintCore(int16_t x, int16_t y, const char *s, ucFont_t f, ucTextAlign_t align, bool inv)
{
	int len = (int) strlen(s);
	int w = fontW(f);

	if (inv && ((y / 9) < GRID_ROWS)) { rowInverse[y / 9] = true; }
	if (align == TEXT_ALIGN_CENTER) { x = (int16_t)((DISPLAY_SIZE_X - (w * len)) / 2); }
	CHECK(((x + (w * len)) <= DISPLAY_SIZE_X) && (x >= 0), "text runs off the right edge (x=%d, %d chars of %dpx): \"%s\"", x, len, w, s);
	CHECK((y + fontH(f)) <= DISPLAY_SIZE_Y, "text runs off the bottom (y=%d): \"%s\"", y, s);

	if (f == FONT_SIZE_2) // only the menu title uses it: 8 pixels wide, in the band above the rule
	{
		CHECK(y <= 5, "menu-title font used at y=%d: \"%s\"", y, s);
		snprintf(titleText, sizeof(titleText), "%s", s);
		return 0;
	}

	if (f == FONT_SIZE_3)
	{
		if (bigCount < 4) { snprintf(bigText[bigCount++], sizeof(bigText[0]), "y=%-2d %s", y, s); }
		// it also occupies the grid, so text placed over it would show up
		for (int i = 0; i < len; i++)
		{
			int col = ((x + (i * w)) / 6);
			int row = (y / 9);
			if ((col < GRID_COLS) && (row < GRID_ROWS)) { grid[row][col] = '#'; if ((row + 1) < GRID_ROWS) { grid[row + 1][col] = '#'; } }
		}
		return 0;
	}

	for (int i = 0; i < len; i++)
	{
		int col = ((x + (i * w)) / 6);
		int row = (y / 9);

		if ((col < GRID_COLS) && (row < GRID_ROWS))
		{
			CHECK((grid[row][col] == ' ') || (grid[row][col] == '#' && 0), "text overlaps at row %d col %d: \"%s\"", row, col, s);
			grid[row][col] = s[i];
		}
	}
	return 0;
}
void displayPrintAt(uint16_t x, uint16_t y, const char *s, ucFont_t f) { displayPrintCore((int16_t) x, (int16_t) y, s, f, TEXT_ALIGN_LEFT, false); }
void displayPrintCentered(uint16_t y, const char *s, ucFont_t f) { displayPrintCore(0, (int16_t) y, s, f, TEXT_ALIGN_CENTER, false); }

// The list menu machinery, as menuSystem.c has it for three rows of the 8x16 font.
void menuDisplayTitle(const char *title)
{
	CHECK(strlen(title) <= 16, "menu title longer than 16 characters: \"%s\"", title);
	displayPrintCore(0, 3, title, FONT_SIZE_2, TEXT_ALIGN_CENTER, false);
}
void menuDisplayEntry(int loopOffset, int focusedItem, const char *entryText, int32_t optStart, themeItem_t fgItem, themeItem_t fgOptItem, themeItem_t bgItem)
{
	(void) fgItem; (void) fgOptItem; (void) bgItem;
	CHECK(strlen(entryText) <= 16, "menu row longer than the 16 characters its buffer holds: \"%s\"", entryText);
	CHECK(optStart <= 16, "menu row option start %d is past the row", (int) optStart);
	displayPrintCore(0, (int16_t)(32 + (loopOffset * 16)), entryText, FONT_SIZE_3, TEXT_ALIGN_LEFT, (focusedItem == menuDataGlobal.currentItemIndex));
}
int menuGetMenuOffset(int maxMenuItems, int loopOffset) // as menuSystem.c
{
	int offset = menuDataGlobal.currentItemIndex + loopOffset;
	int startOffset = 0;
	int iter = (loopOffset + (MENU_MAX_DISPLAYED_ENTRIES / 2) + ((MENU_MAX_DISPLAYED_ENTRIES & 0x01) ? 1 : 0));

	if (maxMenuItems < MENU_MAX_DISPLAYED_ENTRIES)
	{
		startOffset = (((MENU_MAX_DISPLAYED_ENTRIES - ((MENU_MAX_DISPLAYED_ENTRIES & 0x01) ? 0 : 1)) - maxMenuItems) / 2);
		if (iter <= startOffset) { return MENU_OFFSET_BEFORE_FIRST_ENTRY; }
		else if (iter > (startOffset + maxMenuItems)) { return MENU_OFFSET_AFTER_LAST_ENTRY; }
	}
	if (offset < 0)
	{
		if ((maxMenuItems == 1) && (maxMenuItems < MENU_MAX_DISPLAYED_ENTRIES)) { offset = MENU_MAX_DISPLAYED_ENTRIES - 1; }
		else { offset = maxMenuItems + offset; }
	}
	if (offset >= maxMenuItems) { offset = offset - maxMenuItems; }
	return offset;
}
void menuSystemMenuIncrement(int32_t *O, int32_t M) { *O = (((*O) + 1) % M); }
void menuSystemMenuDecrement(int32_t *O, int32_t M) { *O = (((*O) + M - 1) % M); }

static void showScreen(const char *title)
{
	printf("  --- %s ---\n", title);
	if (titleText[0] != 0) { printf("  title: %s\n", titleText); }
	printf("  +---------------------+\n");
	for (int r = 0; r < 7; r++) { printf("  |%s|%s\n", grid[r], (rowInverse[r] ? " <inverse" : "")); }
	printf("  +---------------------+\n");
	for (int i = 0; i < bigCount; i++) { printf("  large font: %s\n", bigText[i]); }
}

static bool gridHas(const char *text)
{
	for (int r = 0; r < GRID_ROWS; r++) { if (strstr(grid[r], text) != NULL) { return true; } }
	return false;
}

static bool popped = false;
void menuSystemPopPreviousMenu(void) { popped = true; }
void displayLightTrigger(bool fromKeyEvent) { (void) fromKeyEvent; }

// ---------------------------------------------------------------------------
// AX.25 / Bell 202 modulator
// ---------------------------------------------------------------------------
#define MAX_AUDIO (8000 * 20)
static int16_t audio[MAX_AUDIO];
static int     audioLen = 0;

static double modPhase = 0.0;
static bool   modTone2200 = false;
static double modSampleAcc = 0.0;
static double modMarkAmp = 8000.0;
static double modSpaceAmp = 8000.0;
static double modNoise = 0.0;
static uint32_t rng = 12345;

static double rnd(void) { rng = ((rng * 1664525U) + 1013904223U); return (((double)(rng >> 8) / 8388608.0) - 1.0); }

static void modBit(bool one)
{
	if (!one) { modTone2200 = !modTone2200; } // NRZI: a zero is a change of tone

	modSampleAcc += (8000.0 / 1200.0);
	while (modSampleAcc >= 1.0)
	{
		double f = (modTone2200 ? 2200.0 : 1200.0);
		double a = (modTone2200 ? modSpaceAmp : modMarkAmp);
		double v;

		modPhase += ((2.0 * M_PI * f) / 8000.0);
		v = ((a * sin(modPhase)) + (modNoise * a * rnd()));
		if (audioLen < MAX_AUDIO) { audio[audioLen++] = (int16_t) v; }
		modSampleAcc -= 1.0;
	}
}

static void modByte(uint8_t b, bool stuff, int *ones)
{
	for (int i = 0; i < 8; i++)
	{
		bool bit = ((b >> i) & 1);

		modBit(bit);
		if (stuff)
		{
			if (bit) { if (++(*ones) == 5) { modBit(false); *ones = 0; } }
			else { *ones = 0; }
		}
	}
}

static int putCall(uint8_t *f, const char *call, bool last)
{
	char base[7] = "      ";
	int ssid = 0;
	int n = 0;

	while (call[n] && (call[n] != '-') && (n < 6)) { base[n] = call[n]; n++; }
	if (call[n] == '-') { ssid = atoi(call + n + 1); }
	else if (call[n] == '*') { ssid = 0; }
	for (int i = 0; i < 6; i++) { f[i] = (uint8_t)(base[i] << 1); }
	f[6] = (uint8_t)(0x60 | (ssid << 1) | (strchr(call, '*') ? 0x80 : 0) | (last ? 1 : 0));
	return 7;
}

// Appends one transmission to the audio buffer: any AX.25 frame, its control
// byte given, and its PID unless pid < 0 (connected packet's SABM, UA, RR...).
static void modFrame(const char *from, const char *to, const char *digi, uint8_t control, int pid, const char *info)
{
	uint8_t f[300];
	int n = 0;
	uint16_t crc = 0xFFFF;
	int ones = 0;

	n += putCall(f + n, to, false);
	n += putCall(f + n, from, (digi == NULL));
	if (digi != NULL) { n += putCall(f + n, digi, true); }
	f[n++] = control;
	if (pid >= 0) { f[n++] = (uint8_t) pid; }
	for (const char *p = info; *p; p++) { f[n++] = (uint8_t) *p; }

	for (int i = 0; i < n; i++)
	{
		crc ^= f[i];
		for (int b = 0; b < 8; b++) { crc = ((crc & 1) ? ((crc >> 1) ^ 0x8408) : (crc >> 1)); }
	}
	crc ^= 0xFFFF;
	f[n++] = (uint8_t)(crc & 0xFF);
	f[n++] = (uint8_t)(crc >> 8);

	for (int i = 0; i < 400; i++) { if (audioLen < MAX_AUDIO) { audio[audioLen++] = (int16_t)(modNoise * 8000.0 * rnd()); } } // squelch opening
	for (int i = 0; i < 45; i++) { modByte(0x7E, false, &ones); } // 300ms of flags
	ones = 0;
	for (int i = 0; i < n; i++) { modByte(f[i], true, &ones); }
	for (int i = 0; i < 3; i++) { modByte(0x7E, false, &ones); }
	for (int i = 0; i < 400; i++) { if (audioLen < MAX_AUDIO) { audio[audioLen++] = 0; } }
}

// An APRS packet: a UI frame.
static void modPacket(const char *from, const char *to, const char *digi, const char *info)
{
	modFrame(from, to, digi, 0x03, 0xF0, info);
}

// ---------------------------------------------------------------------------
// Tone signals: five-tone, DTMF and Morse, appended to the same audio buffer.
// ---------------------------------------------------------------------------
static double tonePhaseA = 0.0;
static double tonePhaseB = 0.0;

static void genSilence(int ms)
{
	for (int i = 0; i < (ms * 8); i++) { if (audioLen < MAX_AUDIO) { audio[audioLen++] = 0; } }
}

// One or two tones together (fB = 0 for one), each at the given amplitude.
static void genTone(double fA, double fB, int ms, double amp)
{
	for (int i = 0; i < (ms * 8); i++)
	{
		double v;

		tonePhaseA += ((2.0 * M_PI * fA) / 8000.0);
		tonePhaseB += ((2.0 * M_PI * fB) / 8000.0);
		v = ((amp * sin(tonePhaseA)) + ((fB > 0.0) ? (amp * sin(tonePhaseB)) : 0.0));
		if (audioLen < MAX_AUDIO) { audio[audioLen++] = (int16_t) v; }
	}
}

static void genDtmf(const char *digits, int toneMs, int gapMs)
{
	static const char keys[] = "123A456B789C*0#D";
	static const double rows[] = { 697.0, 770.0, 852.0, 941.0 };
	static const double cols[] = { 1209.0, 1336.0, 1477.0, 1633.0 };

	genSilence(100);
	for (const char *p = digits; *p; p++)
	{
		const char *k = strchr(keys, *p);

		if (k != NULL)
		{
			genTone(rows[(k - keys) / 4], cols[(k - keys) % 4], toneMs, 4000.0);
			genSilence(gapMs);
		}
	}
	genSilence(100);
}

// A five-tone call as a transmitter sends it: the tones back to back, with the
// repeat tone (E) in place of a digit that repeats the one before.
static void genFiveTone(const char *digits, const uint16_t *toneFreq, int toneMs)
{
	char prev = 0;

	genSilence(150);
	for (const char *p = digits; *p; p++)
	{
		int idx = ((*p == prev) ? 14 : (*p - '0'));

		genTone((double) toneFreq[idx], 0.0, toneMs, 6000.0);
		prev = ((*p == prev) ? 0 : *p); // E then the digit again for a third in a row
	}
	genSilence(150);
}

static void genMorse(const char *text, int dotMs, double freq)
{
	static const char * const patterns[] =
	{
		".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---",
		"-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-",
		"..-", "...-", ".--", "-..-", "-.--", "--..",
		"-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----."
	};

	genSilence(300);
	for (const char *p = text; *p; p++)
	{
		const char *pat = NULL;

		if (*p == ' ') { genSilence(dotMs * 4); continue; } // with the three after the letter: a seven dot word gap
		if ((*p >= 'A') && (*p <= 'Z')) { pat = patterns[*p - 'A']; }
		else if ((*p >= '0') && (*p <= '9')) { pat = patterns[26 + (*p - '0')]; }
		if (pat == NULL) { continue; }

		for (const char *e = pat; *e; e++)
		{
			genTone(freq, 0.0, ((*e == '-') ? (dotMs * 3) : dotMs), 6000.0);
			genSilence(dotMs);
		}
		genSilence(dotMs * 2); // three dots between letters
	}
	genSilence(300);
}

// ---------------------------------------------------------------------------
// The simulated radio: one pass is one millisecond of the main loop, and every
// 20ms each capture that is running delivers a block, as on the radio.
//
// What each route carries is set separately: the receiver's audio, nothing, or
// noise that has nothing to do with the receiver.
// ---------------------------------------------------------------------------
typedef enum { FEED_AUDIO = 0, FEED_SILENT, FEED_NOISE } simFeed_t;

static int       playPos = 0;
static int       dcOffset = 0;        // on the codec's samples
static simFeed_t simCodecFeed = FEED_AUDIO;
static simFeed_t simAdcFeed = FEED_AUDIO;
static int       simAdcBias = 2048;   // the DC level of the pin, in ADC counts
static uint32_t  junkRng = 777;

static int16_t junk(void)
{
	junkRng = ((junkRng * 1664525U) + 1013904223U);
	return (int16_t)(((int32_t)((junkRng >> 16) & 0x1FFF)) - 4096); // +-4096, far louder than "silent"
}

// The transmitter. While TIM6 runs, its interrupt comes 1200 times a second and
// aprsBitStreamSender() sets the tone for the bit that follows. What the tone
// generator would put on the air goes into the audio buffer, at the
// frequencies aprs.c asked for and for as long as it asked, to be played back
// into the decoder afterwards. Separate from modBit() above on purpose: that
// one makes the audio from the bits, this one from what the radio was told.
static double   simTxPhase = 0.0;
static double   simTxSampleAcc = 0.0;
static uint32_t simTxBitAcc = 0;
static int      simTxBits = 0;
static int      simTxBadBits = 0; // sent with the radio not keyed, the tone off or the microphone on
static uint8_t  simTxLog[8192];    // the tone of every bit sent, 1 for 2200Hz: radiosim decodes it
static int      simTxLogLen = 0;

static void simTransmitTick(void) // one millisecond
{
	if (simTim6Running == false)
	{
		return;
	}

	simTxBitAcc += 1200U;
	while (simTim6Running && (simTxBitAcc >= 1000U))
	{
		double f;

		simTxBitAcc -= 1000U;
		aprsBitStreamSender();
		if (simTim6Running == false)
		{
			break; // that call found the frame finished, and stopped the timer
		}

		simTxBits++;
		if ((trxIsTransmitting == false) || (simToneOn == false) || ((simRegE0 & 0x40) != 0)) { simTxBadBits++; }

		f = ((double)((simToneHi << 8) | simToneLo) * 32000.0) / 65536.0;
		if (simTxLogLen < (int) sizeof(simTxLog)) { simTxLog[simTxLogLen++] = (uint8_t)(f > 1700.0); }
		simTxSampleAcc += (8000.0 / 1200.0);
		while (simTxSampleAcc >= 1.0)
		{
			simTxPhase += ((2.0 * M_PI * f) / 8000.0);
			if (audioLen < MAX_AUDIO) { audio[audioLen++] = (int16_t)(8000.0 * sin(simTxPhase)); }
			simTxSampleAcc -= 1.0;
		}
	}
}

// The beep pin's PWM and the DMA that feeds it (pcTxPwm.c). While it runs,
// simPcTxTick() takes eight widths a millisecond, as the DMA would, and keeps
// them as distances from the pin's middle: what the transmitter was fed.
static bool    simPwmOn = false;
static int     simPwmStarts = 0;
static int16_t simPwmLog[48000]; // six seconds
static int     simPwmLogLen = 0;
void pcTxPwmStart(void) { simPwmOn = true; simPwmStarts++; }
void pcTxPwmStop(void) { simPwmOn = false; }

// The transmit screen, as the PC's PTT held brings it up (applicationMain.c,
// uiTxScreen.c). On FM it keys as for the radio's own PTT (the red light,
// trxSetTX()) and unkeys at once when the PTT is let go or it has ended the
// transmission itself (trxActivateRx()). On DMR it is keyed at once, the
// microphone's samples are taken by the I2S interrupt from 120ms on
// (DMR_STATE_TX_START_4), and the over ends 60ms after the PTT is let go. What
// the encoder was given goes in the same log as the PWM's, in the same units,
// so one scale measures both. With simMenuOpen (Radio Setup, which keeps the
// PTT for itself) the transmit screen does not come up.
static bool     simTxOn = false;      // the transmit screen is up
static uint32_t simDmrAt;
static uint32_t simDmrEndAt;
static int      simDmrMicSamples;      // samples the encoder took from the microphone during the PC's over
static int      simTxScreenKeyUps = 0;

static void simTxScreenTick(void)
{
	bool held = pcTxPttHeld();

	if ((simTxOn == false) && held && (simMenuOpen == false) && (trxTransmissionEnabled == false))
	{
		simTxOn = true;
		simDmrAt = simMillis;
		simMenuNumber = UI_TX_SCREEN;
		simTxScreenKeyUps++;
		if (simMode == RADIO_MODE_DIGITAL)
		{
			trxTransmissionEnabled = true;
			trxIsTransmitting = true;
		}
		else
		{
			LedWrite(LED_RED, 1);
			trxSetTX(); // after trxSetTxCSS(): the channel's tone
		}
	}

	if (simTxOn == false)
	{
		return;
	}

	if (simMode != RADIO_MODE_DIGITAL)
	{
		if ((held == false) || (trxTransmissionEnabled == false))
		{
			trxTransmissionEnabled = false;
			LedWrite(LED_RED, 0);
			trxActivateRx(true);
			trxIsTransmitting = false;
			simMenuNumber = UI_APRS_LOG;
			simTxOn = false;
		}
		return;
	}

	if ((held == false) && trxTransmissionEnabled)
	{
		trxTransmissionEnabled = false;
		simDmrEndAt = simMillis;
	}

	if ((simMillis - simDmrAt) >= 120U)
	{
		for (int i = 0; i < 8; i++)
		{
			if (pcTxDmrFeeding())
			{
				int16_t s = pcTxDmrSample();

				if (simPwmLogLen < (int)(sizeof(simPwmLog) / sizeof(simPwmLog[0]))) { simPwmLog[simPwmLogLen++] = (int16_t)(((int) s * 561) / 32768); }
			}
			else
			{
				simDmrMicSamples++;
			}
		}
	}

	if ((trxTransmissionEnabled == false) && ((simMillis - simDmrEndAt) >= 60U))
	{
		trxIsTransmitting = false;
		simMenuNumber = UI_APRS_LOG;
		simTxOn = false;
	}
}

static void simPcTxTick(void) // one millisecond
{
	volatile uint16_t w[8];

	simTxScreenTick();

	if (simPwmOn == false)
	{
		return;
	}

	pcTxFill(w, 8);
	for (int i = 0; i < 8; i++)
	{
		// In the first build's counts (a period of 1125), whatever the carrier, so that one scale measures them all.
		if (simPwmLogLen < (int)(sizeof(simPwmLog) / sizeof(simPwmLog[0]))) { simPwmLog[simPwmLogLen++] = (int16_t)((((int) w[i] * 2) - (int) pcTxPwmTop()) * 1125 / (2 * (int) pcTxPwmTop())); }
	}
}

static int kbPending; // the simulated keypad, further down

// A block of samples on each route that is running, as the two audio
// interrupts deliver it: every 20ms, whatever the main loop is doing.
static void simDeliverBlock(bool hasSignal)
{
	{
		int16_t block[WAV_BUFFER_SIZE];

		for (int i = 0; i < WAV_BUFFER_SIZE; i++)
		{
			block[i] = ((hasSignal && (playPos < audioLen)) ? audio[playPos++] : 0);
		}

		if (simDmaRunning)
		{
			if (simDmaStopRequested)
			{
				simDmaRunning = false; // clearI2SBuffersAndFlags()
				simDmaStopRequested = false;
			}
			else
			{
				int buf = simDmaNext;
				int n = 0;

				for (int h = 0; h < 2; h++)
				{
					for (int i = 0; i < WAV_BUFFER_SIZE; i += 2)
					{
						int16_t a = ((simCodecFeed == FEED_AUDIO) ? block[n] : ((simCodecFeed == FEED_NOISE) ? junk() : 0));

						n++;
						i2s_Rx_Buffer[buf][h][i] = (uint16_t)(int16_t)(a + dcOffset); // left
						i2s_Rx_Buffer[buf][h][i + 1] = 0;                              // right: the C6000 does not use it
					}
				}
				simDmaNext ^= 1;

				if (i2sRxTapCallback != NULL)
				{
					i2sRxTapCallback((uint32_t) buf);
				}
			}
		}

		if (simAdcRunning && (simAdcCallback != NULL))
		{
			uint16_t raw[RX_AUDIO_ADC_BLOCK];

			for (int i = 0; i < RX_AUDIO_ADC_BLOCK; i++)
			{
				int a = ((simAdcFeed == FEED_AUDIO) ? block[i] : ((simAdcFeed == FEED_NOISE) ? junk() : 0));
				int v = (simAdcBias + (a / 16)); // twelve bits of the sixteen

				raw[i] = (uint16_t)((v < 0) ? 0 : ((v > 4095) ? 4095 : v));
			}
			simAdcCallback(raw, RX_AUDIO_ADC_BLOCK);
		}
	}
}

// ---------------------------------------------------------------------------
// DMR data bursts (dmrData.c, section 23): the HR-C6000's side of them, as
// HR-C6000.c plays it. Heard: what the chip's interrupt hands over
// (simDdHear()). Sent: the time slot state machine, every 30 ms, taking the
// PC's bursts one every other slot once the DMR task has seen the radio keyed
// (after the repeater's wake-up on a repeater's channel), and unkeying the
// radio itself after the last one.
// ---------------------------------------------------------------------------
enum { SIM_DD_IDLE = 0, SIM_DD_WAKE, SIM_DD_FIRST, SIM_DD_BURST, SIM_DD_BETWEEN, SIM_DD_END };
static int      simDdSlot = SIM_DD_IDLE;
static uint8_t  simDdSlotCount = 0;       // the chip's count of time slots
static bool     simDdRepeater = false;    // the channel is a repeater's: the wake-up first
static bool     simDdRepeaterAnswers = true;
static uint32_t simDdWakeAt = 0;
static int      simDdWakes = 0;
static int      simDdFailWrites = 0;      // the chip's link refuses the first write of this many bursts
static bool     simDdPcChecksums = false; // the last transmission asked the chip to leave its checksums
#define SIM_DD_SENT_MAX 80
static uint8_t  simDdSent[SIM_DD_SENT_MAX][2 + DMR_DATA_BURST_MAX]; // each burst on the air: reg 0x50, length, bytes
static uint32_t simDdSentAt[SIM_DD_SENT_MAX];
static int      simDdSentCount = 0;
static int      simDdKeyUps = 0;          // transmissions the DMR task started

static void simDdSendBurst(bool first)
{
	uint8_t reg50 = 0;
	uint8_t len = 0;
	const uint8_t *bytes = NULL;

	if (dmrDataTxBurst(&reg50, &bytes, &len) == false)
	{
		trxTransmissionEnabled = false;
		simDdSlot = SIM_DD_END;
		return;
	}
	if (first)
	{
		LedWrite(LED_RED, 1);
		trxIsTransmitting = true;
		simDdPcChecksums = dmrDataTxPcChecksums();
	}
	if (simDdFailWrites > 0)
	{
		simDdFailWrites--;
		dmrDataTxWritten(false, false);
		simDdSlot = SIM_DD_BETWEEN;
		return;
	}
	if (simDdSentCount < SIM_DD_SENT_MAX)
	{
		simDdSent[simDdSentCount][0] = reg50;
		simDdSent[simDdSentCount][1] = len;
		memcpy(&simDdSent[simDdSentCount][2], bytes, len);
		simDdSentAt[simDdSentCount] = simMillis;
		simDdSentCount++;
	}
	dmrDataTxWritten(true, true);
	if (dmrDataTxIsOn())
	{
		simDdSlot = SIM_DD_BETWEEN;
	}
	else
	{
		trxTransmissionEnabled = false;
		simDdSlot = SIM_DD_END;
	}
}

static void simDdSlotTick(void) // one millisecond
{
	if ((simMillis % 30U) != 0)
	{
		return;
	}
	simDdSlotCount++;

	switch (simDdSlot)
	{
		case SIM_DD_IDLE:
			// The DMR task: keyed, and no wake-up under way or failed.
			if (trxTransmissionEnabled && dmrDataTxIsOn() && (simWaking == WAKING_MODE_NONE))
			{
				simDdKeyUps++;
				if (simDdRepeater)
				{
					simWaking = WAKING_MODE_WAITING;
					simDdWakeAt = simMillis;
					simDdWakes++;
					trxIsTransmitting = true; // the wake-up is a transmission
					simDdSlot = SIM_DD_WAKE;
				}
				else
				{
					simDdSlot = SIM_DD_FIRST;
				}
			}
			break;

		case SIM_DD_WAKE:
			if ((simMillis - simDdWakeAt) >= 600U)
			{
				if (simDdRepeaterAnswers)
				{
					simWaking = WAKING_MODE_AWAKEN;
					simDdSlot = SIM_DD_FIRST;
				}
				else
				{
					simWaking = WAKING_MODE_FAILED;
					trxActivateRx(true);
					trxIsTransmitting = false;
					simDdSlot = SIM_DD_IDLE;
				}
			}
			break;

		case SIM_DD_FIRST:
			simDdSendBurst(true);
			break;

		case SIM_DD_BURST:
			simDdSendBurst(false);
			break;

		case SIM_DD_BETWEEN:
			simDdSlot = SIM_DD_BURST;
			break;

		case SIM_DD_END: // DMR_STATE_TX_END_2, and the callback that puts the receiver back
			trxActivateRx(true);
			trxIsTransmitting = false;
			if (simWaking == WAKING_MODE_AWAKEN)
			{
				simWaking = WAKING_MODE_NONE; // DMR_STATE_TX_END_3_RMO
			}
			simDdSlot = SIM_DD_IDLE;
			break;

		default:
			simDdSlot = SIM_DD_IDLE;
			break;
	}
}

// A burst the chip has decoded on the radio's colour code, as HR-C6000.c
// hands it over: only while dmrData.c listens, only on DMR.
static void simDdHear(int kind, uint8_t flags, const uint8_t *bytes)
{
	if ((simMode == RADIO_MODE_DIGITAL) && dmrDataIsListening() && (dmrDataBurstLength(kind) != 0))
	{
		dmrDataHeard((uint8_t) kind, flags, simDdSlotCount, bytes);
	}
}

static void simPass(bool hasSignal)
{
	uiEvent_t loopEv;

	bool heard = hasSignal;

	simMillis++;
	simPolls = 0;
	if (crossbandIsOn())
	{
		heard = simWatchOn(simChannel.rxFreq); // the input's receiver, whether or not the radio transmits
		hasSignal = trxWatchHearing();         // its squelch, which is shut while it does
	}
	uiDataGlobal.dateTimeSecs = (1796480000U + (simMillis / 1000U)); // 5 December 2026, and counting

	simUsbTick();
	simCpsTick(); // tick_com_request(), at the top of the main loop
	simScanTick();

	if ((simMillis % 20U) == 0)
	{
		simDeliverBlock(heard);
	}

	fmAudioTapTick(hasSignal);
	fiveToneDecodeTick(hasSignal);
	morseDecodeTick(hasSignal);
	aprsDecodeTick(hasSignal);
	aprsKissTick();

	simTransmitTick();
	simPcTxTick();
	simDdSlotTick();

	// While a packet goes out on a channel that has an APRS configuration, the
	// main loop does not read the keys: it calls keyboardReset() every pass
	// instead, and that switches the keypad's letters off.
	if ((currentChannelData->aprsConfigIndex != 0) && (aprsTxProgress != APRS_TX_IDLE))
	{
		keypadAlphaEnable = false;
		kbPending = 0;
	}

	memset(&loopEv, 0, sizeof(loopEv)); // PTT not pressed
	loopEv.time = simMillis;
	aprsBeaconingTick(&loopEv);
	simDecodeTick();
	decodeListenTick();
	crossbandTick();
	bandScanTick();
}

static void playAll(void)
{
	playPos = 0;
	for (int i = 0; i < 300; i++) { simPass(false); }          // squelch closed
	while (playPos < audioLen) { simPass(true); }              // a transmission
	for (int i = 0; i < 300; i++) { simPass(false); }
}

// After the screen has seen a key, the main loop beeps for it (keyBeepHandler()
// in applicationMain.c): on the release, and on a long press. Two things can go
// wrong there that no screen can see for itself:
//  - the key beep replaces a beep the screen has just started for the same key;
//  - on the MD-9600 a beep is samples written to the C6000 over SPI, the link
//    the transmit interrupt sets each bit's tone through. A beep during a
//    packet costs it bits.
// A screen avoids both by taking the key out of the event.
static int keyBeepsOverOwn = 0;
static int keyBeepsInPacket = 0;

static uiEvent_t ev;
static void key(char k, uint8_t event)
{
	memset(&ev, 0, sizeof(ev));
	ev.keys.key = k;
	ev.keys.event = event;
	ev.events = KEY_EVENT;
	ev.hasEvent = true;
	ev.time = simMillis;
	beepSinceKey = false;
	menuAPRSLog(&ev, false);

	if ((ev.keys.key != 0) &&
			((ev.keys.event & KEY_MOD_UP) || ((ev.keys.event & (KEY_MOD_LONG | KEY_MOD_PRESS)) == (KEY_MOD_LONG | KEY_MOD_PRESS)) ||
					((ev.keys.event & (KEY_MOD_LONG | KEY_MOD_DOWN)) == (KEY_MOD_LONG | KEY_MOD_DOWN))))
	{
		if (beepSinceKey) { keyBeepsOverOwn++; }
		if (aprsTxProgress != APRS_TX_IDLE) { keyBeepsInPacket++; }
	}
}
static void idle(uint32_t ms)
{
	for (uint32_t i = 0; i < ms; i++)
	{
		simPass(false);
		memset(&ev, 0, sizeof(ev));
		ev.time = simMillis;
		menuAPRSLog(&ev, false);
	}
}
#define SHORT_PRESS (KEY_MOD_UP)
#define ARROW       (KEY_MOD_PRESS)
#define HELD        (KEY_MOD_DOWN | KEY_MOD_LONG)
#define HELD_UP     (KEY_MOD_UP | KEY_MOD_LONG)

// ---------------------------------------------------------------------------
// The microphone keypad, as io/keyboard.c hands it over when a screen has
// switched its letters on (keypadAlphaEnable): the digit keys and * give the
// character the key has reached as a preview on every press, and that
// character for good a second after the last press - or at once when another
// key goes down, ahead of that key. Releases, and every key with the letters
// off, arrive as the key itself.
// ---------------------------------------------------------------------------
static const char * const kbMap[11] =
{
	"0 ", "1.!,@-:?()~/[]#<>=*+$%'`&|_^{}", "abc2ABC", "def3DEF", "ghi4GHI", "jkl5JKL", "mno6MNO", "pqrs7PQRS", "tuv8TUV", "wxyz9WXYZ", "*"
};
static int  kbPending = 0;   // the key a letter is waiting on, 1 to 11, or 0
static int  kbIndex = 0;
static bool kbUseHash = false; // take a letter with # rather than wait a second for it

static int kbAlphaKey(char k)
{
	return (((k >= '0') && (k <= '9')) ? ((k - '0') + 1) : ((k == KEY_STAR) ? 11 : 0));
}

// The second's wait running out: the letter is handed over.
static void kbTimeout(void)
{
	idle(1000);
	if (kbPending != 0)
	{
		char c = kbMap[kbPending - 1][kbIndex];

		kbPending = 0;
		key(c, KEY_MOD_PRESS);
	}
}

static void kbDown(char k)
{
	int alpha = kbAlphaKey(k);

	if (keypadAlphaEnable == false)
	{
		key(k, (KEY_MOD_DOWN | KEY_MOD_PRESS));
		return;
	}

	if (kbPending == 0)
	{
		if (alpha != 0) { kbPending = alpha; kbIndex = 0; }
	}
	else if (alpha == kbPending)
	{
		kbIndex++;
		if (kbMap[kbPending - 1][kbIndex] == 0) { kbIndex = 0; }
	}

	if (kbPending == 0)
	{
		key(k, (KEY_MOD_DOWN | KEY_MOD_PRESS));
	}
	else if (alpha == kbPending)
	{
		key(kbMap[kbPending - 1][kbIndex], KEY_MOD_PREVIEW);
	}
	else
	{
		// another key: the letter that was waiting first, then this key from the start
		char c = kbMap[kbPending - 1][kbIndex];

		kbPending = alpha;
		kbIndex = 0;
		key(c, KEY_MOD_PRESS);
		if (alpha != 0) { key(kbMap[alpha - 1][0], KEY_MOD_PREVIEW); }
		else { key(k, (KEY_MOD_DOWN | KEY_MOD_PRESS)); }
	}
}

static void press(char k) // a short press
{
	kbDown(k);
	key(k, KEY_MOD_UP);
}

// Held down for a second and a half. hold(KEY_RED) is A on the microphone,
// which the menu system hands over as Back; Back itself, held, never reaches a
// menu - the main loop takes it to leave them all.
static void hold(char k)
{
	kbDown(k);
	key(k, HELD);
	key(k, KEY_MOD_LONG);
	key(k, HELD_UP);
}

// Types text the way a person does: each character's key, as many times as it
// takes to reach it. Two characters running on the same key need the first to
// be taken before the second is started.
static void typeText(const char *text)
{
	for (const char *p = text; *p; p++)
	{
		int k = 0;
		int idx = -1;

		for (k = 0; k < 10; k++)
		{
			const char *at = strchr(kbMap[k], *p);

			if (at != NULL) { idx = (int)(at - kbMap[k]); break; }
		}
		CHECK(idx >= 0, "the test asked for a character the keypad does not have: '%c'", *p);
		if (idx < 0) { continue; }

		if (kbPending == (k + 1))
		{
			if (kbUseHash) { press(KEY_HASH); } else { kbTimeout(); }
		}
		for (int i = 0; i <= idx; i++) { press((char)('0' + k)); }
	}
	if (kbUseHash) { press(KEY_HASH); } else { kbTimeout(); }
}

// A front panel button or microphone key that arrives as a button, not a key.
static void button(uint32_t buttons)
{
	memset(&ev, 0, sizeof(ev));
	ev.buttons = buttons;
	ev.events = BUTTON_EVENT;
	ev.hasEvent = true;
	ev.time = simMillis;
	menuAPRSLog(&ev, false);
}

// Ent on a message page, with the recording started first.
static void sendKey(void)
{
	audioLen = 0;
	genSilence(50);
	press(KEY_GREEN);
}

// The main loop until the packet has gone and the radio is back on receive.
static void finishTransmission(void)
{
	int guard = 0;

	while ((aprsTxProgress != APRS_TX_IDLE) && (guard++ < 5000)) { simPass(false); }
	CHECK(aprsTxProgress == APRS_TX_IDLE, "the transmission never ended");
	idle(5); // the screen notices
	genSilence(50);
}

// What was just transmitted, played into the receiver as another radio would
// hear it: the text that radio would log, or a remark if it logged nothing.
static const char *heard(void)
{
	aprsDecodeClear();
	playAll();
	return ((aprsDecodeGetCount() == 1) ? aprsDecodeGetInfo(0) : "(nothing decoded)");
}

// The radio acknowledges a message to it by itself, with no PC on the link,
// once the channel has been clear for a moment (aprsDecode.c). Where a test is
// about something else: let that happen, and keep the acknowledgement out of
// the audio, so that what is played next is only what the test means.
static void letAckGo(void)
{
	int keyUps = simKeyUps;

	audioLen = 0;
	for (int i = 0; (i < 4000) && (simKeyUps == keyUps); i++) { simPass(false); }
	CHECK(simKeyUps == (keyUps + 1), "the radio did not acknowledge the message to it");
	finishTransmission();
	audioLen = 0;
}

// One whole message: Ent, the transmission, and what a receiver made of it.
static const char *sendAndHear(void)
{
	sendKey();
	finishTransmission();
	return heard();
}

static int findStation(const char *call)
{
	for (int i = 0; i < aprsDecodeGetCount(); i++)
	{
		if (strcmp(aprsDecodeGetFrom(i), call) == 0) { return i; }
	}
	return -1;
}

// Auto, from the beginning: as after power-on.
static void resetRouteChoice(void)
{
	fmAudioTapSetSource(FM_TAP_SOURCE_ADC);
	fmAudioTapSetSource(FM_TAP_SOURCE_AUTO);
	for (int i = 0; i < 50; i++) { simPass(false); }
}

// Sends n packets, one opening of the squelch each, and returns how many of
// them were decoded.
static int sendPackets(int n, const char *tag)
{
	int got = 0;

	for (int t = 0; t < n; t++)
	{
		char info[64];

		aprsDecodeClear();
		audioLen = 0;
		snprintf(info, sizeof(info), "!4736.36N/12219.92W>%s %d", tag, t);
		modPacket("KK7XYZ-9", "APRS", NULL, info);
		playAll();
		if ((aprsDecodeGetCount() == 1) && (strcmp(aprsDecodeGetInfo(0), info) == 0)) { got++; }
	}
	return got;
}

static bool callLogHas(callLogType_t type, const char *code)
{
	uint8_t slots[CALL_LOG_ENTRIES];
	int count = callLogSortedSlots(slots);
	callLogEntry_t e;

	for (int i = 0; i < count; i++)
	{
		if (callLogReadSlot(slots[i], &e) && (e.type == (uint8_t) type) && (strcmp(e.code, code) == 0)) { return true; }
	}
	return false;
}

static void typeDigits(const char *digits) // with the keypad's letters off: the WhatsApp number
{
	for (const char *p = digits; *p; p++) { press(*p); }
}

static const char *heardFrom(void)
{
	return ((aprsDecodeGetCount() == 1) ? aprsDecodeGetFrom(0) : "(nobody)");
}

// Ent, the transmission, and the check that a receiver logs exactly this
// text, with the number the message should carry on the end.
static int sendId = 1;
static void expectOnAir(const char *front)
{
	char want[128];
	char got[128];
	int keyUps = simKeyUps;

	snprintf(got, sizeof(got), "%s", sendAndHear());
	if ((aprsDecodeGetCount() == 1) && aprsDecodeIsMessageForMe(0))
	{
		// A message to this station is logged with its number taken off the text and kept beside it.
		snprintf(got + strlen(got), sizeof(got) - strlen(got), "{%s", aprsDecodeGetMessageId(0));
	}

	snprintf(want, sizeof(want), "%s{%d", front, sendId);
	CHECK(simKeyUps == (keyUps + 1), "Ent did not key the radio for '%s'", want);
	CHECK(strcmp(got, want) == 0, "on the air: '%s', expected '%s'", got, want);
	printf("  on the air: %s > %s\n", heardFrom(), got);
	sendId = ((sendId >= 99) ? 1 : (sendId + 1));
}

// Ent when the radio must not transmit: nothing keyed, the reason on the
// bottom line, the "no" beep, and everything left as it was found.
static void expectRefusal(const char *why)
{
	char line[40];
	int keyUps = simKeyUps;
	int nacks = nackBeeps;

	snprintf(line, sizeof(line), "Not sent: %s", why);
	sendKey();
	CHECK(simKeyUps == keyUps, "the radio was keyed when it should have refused (%s)", why);
	CHECK(gridHas(line), "the screen does not say '%s'", line);
	CHECK(nackBeeps == (nacks + 1), "no beep for '%s'", line);
	CHECK((aprsTxProgress == APRS_TX_IDLE) && !simTim6Running && simWatchdogOn && simGpsInputOn && (simLedRed == 0), "a refused message left something changed (%s)", why);
}

// Ent with something still to fill in: nothing keyed, and the screen says what.
static void expectNote(const char *note)
{
	int keyUps = simKeyUps;
	int nacks = nackBeeps;

	sendKey();
	CHECK(simKeyUps == keyUps, "the radio was keyed with '%s' still to put right", note);
	CHECK(gridHas(note), "the screen does not say '%s'", note);
	CHECK(nackBeeps == (nacks + 1), "no beep for '%s'", note);
}

// ---------------------------------------------------------------------------
// The PC's side of the USB link
// ---------------------------------------------------------------------------
static void usbFromPc(const uint8_t *bytes, int len, int packetSize, bool loopBetween)
{
	for (int pos = 0; pos < len; pos += packetSize)
	{
		uint8_t pkt[64];
		uint32_t n = (uint32_t)(((len - pos) < packetSize) ? (len - pos) : packetSize);

		memcpy(pkt, bytes + pos, n);
		USBD_Interface_fops_FS.Receive(pkt, &n);
		if (loopBetween)
		{
			simPass(false);
		}
	}
}

static int kissEncode(uint8_t *out, uint8_t cmd, const uint8_t *data, int len)
{
	int n = 0;

	out[n++] = 0xC0;
	out[n++] = cmd;
	for (int i = 0; i < len; i++)
	{
		if (data[i] == 0xC0) { out[n++] = 0xDB; out[n++] = 0xDC; }
		else if (data[i] == 0xDB) { out[n++] = 0xDB; out[n++] = 0xDD; }
		else { out[n++] = data[i]; }
	}
	out[n++] = 0xC0;
	return n;
}

static void pcSendKiss(uint8_t cmd, const uint8_t *data, int len)
{
	uint8_t buf[1200];

	usbFromPc(buf, kissEncode(buf, cmd, data, len), 64, false);
}

static void pcSay(const char *text) { pcSendKiss(0x06, (const uint8_t *) text, (int) strlen(text)); }

// A frame as a PC program hands it over: addresses, control, PID, information. No checksum.
static int axFrame(uint8_t *f, const char *from, const char *to, const char *digi, const char *info)
{
	int n = 0;

	n += putCall(f + n, to, false);
	n += putCall(f + n, from, (digi == NULL));
	if (digi != NULL) { n += putCall(f + n, digi, true); }
	f[n++] = 0x03;
	f[n++] = 0xF0;
	memcpy(f + n, info, strlen(info));
	return (n + (int) strlen(info));
}

static void pcSendFrame(const char *from, const char *to, const char *digi, const char *info)
{
	uint8_t f[600];

	pcSendKiss(0x00, f, axFrame(f, from, to, digi, info));
}

// The next whole KISS frame the PC has received, unescaped. Bytes outside
// frames are passed over. False when no whole frame is waiting.
static int pcRead = 0;
static bool pcFrame(uint8_t *cmd, uint8_t *data, int *len)
{
	int i = pcRead;
	int n = 0;
	bool esc = false;

	while ((i < simPcInLen) && (simPcIn[i] != 0xC0)) { i++; }
	while ((i < simPcInLen) && (simPcIn[i] == 0xC0)) { i++; }
	if (i >= simPcInLen) { return false; }
	*cmd = simPcIn[i++];
	for (; i < simPcInLen; i++)
	{
		uint8_t b = simPcIn[i];

		if (b == 0xC0) { *len = n; pcRead = (i + 1); return true; }
		if (esc) { data[n++] = ((b == 0xDC) ? 0xC0 : ((b == 0xDD) ? 0xDB : b)); esc = false; }
		else if (b == 0xDB) { esc = true; }
		else { data[n++] = b; }
	}
	return false;
}

// The main loop, for up to ms milliseconds, until the companion is sent one of
// its own messages; that message, or "" if none came. Packets passed to the PC
// on the way are counted.
// STAT, the lights and the meter, comes unasked several times a second: it is
// counted and kept, and passed over unless pcStatWanted.
static int pcPackets = 0;
static uint8_t pcLastPacket[600];
static int pcLastPacketLen = 0;
static int pcStats = 0;
static char pcLastStat[80];
static uint32_t pcLastStatAt = 0;
static bool pcStatWanted = false;
// SIG, a packet's strength, comes just before the packet in the same write:
// kept for the packet that follows (pcLastPacketSig), and passed over.
static char pcLastSig[40];
static bool pcSigWaiting = false;
static char pcLastPacketSig[40];
// Readings of the band scan (command 9) are kept as the companion keeps them:
// the newest reading of each step. Each frame must follow on from the one
// before, into the next pass after the last step of this one; where it does
// not, readings were lost on the way (pcSweepBreaks).
#define PC_SWEEP_MAX 4096
static uint8_t pcSweepLevel[PC_SWEEP_MAX]; // 0: no reading
static int pcSweepLooks = 0;     // steps to a pass, as the PC asked
static int pcSweepId = -1;       // of the last frame
static int pcSweepFrames = 0;
static int pcSweepReadings = 0;
static int pcSweepPasses = 0;    // passes begun
static int pcSweepBreaks = 0;
static int pcSweepBad = 0;       // a frame that cannot be: too short, a step past the end
static int pcSweepNextAt = -1;   // the step and the pass the next frame should begin with
static int pcSweepNextPass = -1;
static uint32_t pcSweepLastAt = 0;

static void pcSweepReset(int looks)
{
	memset(pcSweepLevel, 0, sizeof(pcSweepLevel));
	pcSweepLooks = looks;
	pcSweepId = -1;
	pcSweepFrames = pcSweepReadings = pcSweepPasses = pcSweepBreaks = pcSweepBad = 0;
	pcSweepNextAt = pcSweepNextPass = -1;
}

static void pcSweepFrame(const uint8_t *data, int len)
{
	int at;
	int pass;

	if ((len <= BAND_SCAN_FRAME_HEAD) || (len > BAND_SCAN_FRAME_SIZE) || (pcSweepLooks <= 0)) { pcSweepBad++; return; }
	at = ((data[2] << 8) | data[3]);
	pass = data[1];
	if (at >= pcSweepLooks) { pcSweepBad++; return; }
	if ((pcSweepNextAt >= 0) && ((at != pcSweepNextAt) || (pass != pcSweepNextPass))) { pcSweepBreaks++; }
	if (pcSweepFrames == 0) { pcSweepPasses = 1; }
	pcSweepId = data[0];
	pcSweepFrames++;
	pcSweepLastAt = simMillis;
	for (int i = BAND_SCAN_FRAME_HEAD; i < len; i++)
	{
		if (data[i] == 0) { pcSweepBad++; }
		pcSweepLevel[at] = data[i];
		pcSweepReadings++;
		if (++at >= pcSweepLooks) { at = 0; pass = ((pass + 1) & 0xFF); pcSweepPasses++; }
	}
	pcSweepNextAt = at;
	pcSweepNextPass = pass;
}

static const char *pcAwaitText(uint32_t ms)
{
	static char text[600];
	uint8_t cmd;
	uint8_t data[600];
	int len;

	for (uint32_t t = 0; t <= ms; t++)
	{
		while (pcFrame(&cmd, data, &len))
		{
			if (cmd == 0x09)
			{
				pcSweepFrame(data, len);
				continue;
			}
			if ((cmd == 0x06) && (len >= 5) && (memcmp(data, "STAT ", 5) == 0))
			{
				pcStats++;
				snprintf(pcLastStat, sizeof(pcLastStat), "%.*s", len, (const char *) data);
				pcLastStatAt = simMillis;
				if (pcStatWanted == false) { continue; }
			}
			if ((cmd == 0x06) && (len >= 4) && (memcmp(data, "SIG ", 4) == 0))
			{
				snprintf(pcLastSig, sizeof(pcLastSig), "%.*s", len, (const char *) data);
				pcSigWaiting = true;
				continue;
			}
			if (cmd == 0x06)
			{
				memcpy(text, data, (size_t) len);
				text[len] = 0;
				return text;
			}
			if (cmd == 0x00)
			{
				pcPackets++;
				memcpy(pcLastPacket, data, (size_t) len);
				pcLastPacketLen = len;
				snprintf(pcLastPacketSig, sizeof(pcLastPacketSig), "%s", pcSigWaiting ? pcLastSig : "");
				pcSigWaiting = false;
			}
		}
		simPass(false);
	}
	return "";
}

// The main loop for ms milliseconds; the number of packets the PC was passed.
static int pcAwaitPackets(uint32_t ms)
{
	int before = pcPackets;

	pcAwaitText(ms);
	return (pcPackets - before);
}

static void pcForget(void)
{
	pcRead = simPcInLen;
}

// Another station sends a packet, and the radio hears it.
static void airPacket(const char *from, const char *to, const char *digi, const char *info)
{
	audioLen = 0;
	modPacket(from, to, digi, info);
	playAll();
}

// The next answer about a frame ("TX ..."), passing over INFO, which is kept.
static char pcLastInfo[600];
static const char *pcAwaitTx(uint32_t ms)
{
	uint32_t end = (simMillis + ms);

	while ((int32_t)(end - simMillis) > 0)
	{
		const char *t = pcAwaitText(end - simMillis);

		if (strncmp(t, "INFO ", 5) == 0)
		{
			snprintf(pcLastInfo, sizeof(pcLastInfo), "%s", t);
			continue;
		}
		return t;
	}
	return "";
}

// A frame from the PC, all the way: the answer the companion gets, and what a
// receiver decodes from the recording of the transmission. The radio's own
// decoder hears the recording as well and passes it to the PC, so afterwards
// pcLastPacket is the frame exactly as it came back off the air.
static const char *pcTransmitRaw(const uint8_t *kiss, int kissLen, int packetSize, const char **answer)
{
	static char ans[64];
	const char *got;

	audioLen = 0;
	genSilence(50);
	usbFromPc(kiss, kissLen, packetSize, (packetSize < 64));
	snprintf(ans, sizeof(ans), "%s", pcAwaitTx(5000));
	*answer = ans;
	pcLastPacketLen = 0;
	got = heard();
	pcAwaitPackets(20);
	return got;
}

static const char *pcTransmit(const char *from, const char *to, const char *digi, const char *info, const char **answer)
{
	uint8_t f[600];
	uint8_t k[1200];

	return pcTransmitRaw(k, kissEncode(k, 0x00, f, axFrame(f, from, to, digi, info)), 64, answer);
}

// The companion's messages from the radio until one that starts with `until`,
// or for at most ms milliseconds; INFO is kept in pcLastInfo and not counted.
// Returns how many came, the last included.
#define PC_LINES 40
static char pcLines[PC_LINES][300];
static char pcLastPttDone[96];

static int pcCollect(const char *until, uint32_t ms)
{
	uint32_t end = (simMillis + ms);
	int count = 0;

	while ((int32_t)(end - simMillis) > 0)
	{
		const char *t = pcAwaitText(end - simMillis);

		if (t[0] == 0) { break; }
		if (strncmp(t, "INFO ", 5) == 0) { snprintf(pcLastInfo, sizeof(pcLastInfo), "%s", t); continue; }
		if (strncmp(t, "PTT done ", 9) == 0) { snprintf(pcLastPttDone, sizeof(pcLastPttDone), "%s", t); continue; } // the report after a transmission: checked where wanted
		if (count < PC_LINES) { snprintf(pcLines[count], sizeof(pcLines[count]), "%s", t); }
		count++;
		if (strncmp(t, until, strlen(until)) == 0) { break; }
	}
	return count;
}

// The next INFO within ms milliseconds, or "".
static const char *pcAwaitInfo(uint32_t ms)
{
	uint32_t end = (simMillis + ms);

	while ((int32_t)(end - simMillis) > 0)
	{
		const char *t = pcAwaitText(end - simMillis);

		if (t[0] == 0) { break; }
		if (strncmp(t, "INFO ", 5) == 0) { return t; }
	}
	return "";
}

// The next STAT within ms milliseconds, or "". Anything else on the way is passed over.
static const char *pcAwaitStat(uint32_t ms)
{
	uint32_t end = (simMillis + ms);
	const char *found = "";

	pcStatWanted = true;
	while ((int32_t)(end - simMillis) > 0)
	{
		const char *t = pcAwaitText(end - simMillis);

		if (t[0] == 0) { break; }
		if (strncmp(t, "STAT ", 5) == 0) { found = t; break; }
	}
	pcStatWanted = false;
	return found;
}

// How many STATs come in exactly ms milliseconds. Anything else that comes is passed over.
static int pcCountStats(uint32_t ms)
{
	int count = 0;
	uint8_t cmd;
	uint8_t data[600];
	int len;

	for (uint32_t t = 0; t < ms; t++) { simPass(false); }
	while (pcFrame(&cmd, data, &len))
	{
		if ((cmd == 0x06) && (len >= 5) && (memcmp(data, "STAT ", 5) == 0))
		{
			pcStats++;
			count++;
			snprintf(pcLastStat, sizeof(pcLastStat), "%.*s", len, (const char *) data);
		}
	}
	return count;
}

// The main loop for exactly ms milliseconds, then everything the PC was sent in
// them: the number of INFOs, the last of them in pcLastInfo, the last STAT in
// pcLastStat, and whether the last INFO came before the last STAT.
static bool pcInfoBeforeStat = false;
static int pcWatch(uint32_t ms)
{
	int infos = 0;
	int order = 0, infoAt = 0, statAt = 0;
	uint8_t cmd;
	uint8_t data[600];
	int len;

	for (uint32_t t = 0; t < ms; t++) { simPass(false); }
	while (pcFrame(&cmd, data, &len))
	{
		if (cmd != 0x06) { continue; }
		order++;
		if ((len >= 5) && (memcmp(data, "STAT ", 5) == 0))
		{
			pcStats++;
			statAt = order;
			snprintf(pcLastStat, sizeof(pcLastStat), "%.*s", len, (const char *) data);
		}
		else if ((len >= 5) && (memcmp(data, "INFO ", 5) == 0))
		{
			infos++;
			infoAt = order;
			snprintf(pcLastInfo, sizeof(pcLastInfo), "%.*s", len, (const char *) data);
		}
	}
	pcInfoBeforeStat = ((infoAt != 0) && (statAt != 0) && (infoAt < statAt));
	return infos;
}

// The main loop for exactly ms milliseconds, and the CALLs and INFOs the PC is
// sent in them, in order, in pcCalls; pcCallFirstAt: how many milliseconds in
// the first CALL came (0xFFFFFFFF: none did).
#define PC_CALLS 16
static char     pcCalls[PC_CALLS][320];
static int      pcCallCount = 0;
static uint32_t pcCallFirstAt = 0;
static void pcCallsFor(uint32_t ms)
{
	uint32_t start = simMillis;
	uint8_t cmd;
	uint8_t data[600];
	int len;

	pcCallCount = 0;
	pcCallFirstAt = 0xFFFFFFFFU;
	for (uint32_t t = 0; t < ms; t++)
	{
		simPass(false);
		while (pcFrame(&cmd, data, &len))
		{
			bool call = ((cmd == 0x06) && (len >= 4) && (memcmp(data, "CALL", 4) == 0));

			if ((call == false) && ((cmd != 0x06) || (len < 5) || (memcmp(data, "INFO ", 5) != 0)))
			{
				continue;
			}
			if (call && (pcCallFirstAt == 0xFFFFFFFFU))
			{
				pcCallFirstAt = (simMillis - start);
			}
			if (pcCallCount < PC_CALLS)
			{
				snprintf(pcCalls[pcCallCount], sizeof(pcCalls[0]), "%.*s", len, (const char *) data);
			}
			pcCallCount++;
		}
	}
}

// How many of pcCalls start with text.
static int pcCallsLike(const char *text)
{
	int n = 0;

	for (int i = 0; (i < pcCallCount) && (i < PC_CALLS); i++)
	{
		if (strncmp(pcCalls[i], text, strlen(text)) == 0) { n++; }
	}
	return n;
}

// The only CALL in pcCalls, or "" when there were none or more than one.
static const char *pcTheCall(void)
{
	const char *found = "";

	if (pcCallsLike("CALL") != 1) { return ""; }
	for (int i = 0; (i < pcCallCount) && (i < PC_CALLS); i++)
	{
		if (strncmp(pcCalls[i], "CALL", 4) == 0) { found = pcCalls[i]; }
	}
	return found;
}

// The main loop for ms milliseconds, and the CODEs the PC is sent in them.
#define PC_CODES 64
static char pcCodes[PC_CODES][200];
static int  pcCodeCount = 0;
static void pcCodesFor(uint32_t ms)
{
	uint8_t cmd;
	uint8_t data[600];
	int len;

	pcCodeCount = 0;
	memset(pcCodes, 0, sizeof(pcCodes));
	for (uint32_t t = 0; t < ms; t++)
	{
		simPass(false);
		while (pcFrame(&cmd, data, &len))
		{
			if ((cmd == 0x06) && (len >= 5) && (memcmp(data, "CODE ", 5) == 0))
			{
				if (pcCodeCount < PC_CODES)
				{
					snprintf(pcCodes[pcCodeCount], sizeof(pcCodes[0]), "%.*s", len, (const char *) data);
				}
				pcCodeCount++;
			}
		}
	}
}

static unsigned long codeAge(const char *text)
{
	const char *a = strstr(text, " age=");

	return ((a != NULL) ? strtoul((a + 5), NULL, 10) : 0UL);
}

// What the radio answers to a SCAN request, or "" when it says nothing in 300ms.
static const char *pcScan(const char *what)
{
	char text[40];

	snprintf(text, sizeof(text), "SCAN %s", what);
	pcSay(text);
	return ((pcCollect("SCAN", 300) >= 1) ? pcLines[0] : "");
}

// What the radio answers to a request (the answer starts with the word given),
// or "" when it says nothing in 300ms.
static const char *pcAsk(const char *request, const char *word)
{
	pcSay(request);
	return ((pcCollect(word, 300) >= 1) ? pcLines[0] : "");
}

// The 49 bytes of the radio-information read, starting at simPcIn[from]: an MD-9600.
static bool pcGotRadioInfo(int from)
{
	return ((simPcInLen >= (from + 49)) && (simPcIn[from] == 'R') && (simPcIn[from + 1] == 0) && (simPcIn[from + 2] == 46) &&
			(simPcIn[from + 3] == 3) && (simPcIn[from + 7] == 5));
}

static bool pcStreamHas(const uint8_t *bytes, int len)
{
	for (int i = 0; (i + len) <= simPcInLen; i++)
	{
		if (memcmp(&simPcIn[i], bytes, (size_t) len) == 0) { return true; }
	}
	return false;
}


// ---------------------------------------------------------------------------
// DMR data bursts, as the companion sees them (section 23, and radiosim):
// command 0A, the bursts the radio heard; command 0B, a transmission handed
// over; DMRTX, what became of it.
// ---------------------------------------------------------------------------
#define PC_DD_MAX 96
typedef struct
{
	uint8_t  number;
	uint8_t  kind;
	uint8_t  flags;
	uint8_t  count;
	uint8_t  len;
	uint8_t  bytes[DMR_DATA_BURST_MAX];
	uint32_t at;
} pcDdBurst_t;
static pcDdBurst_t pcDd[PC_DD_MAX];
static int      pcDdCount = 0;       // bursts collected
static int      pcDdBad = 0;         // bursts that did not parse
static int      pcDdInfoAt = -1;     // where among the bursts an INFO came (-1: none)
static char     pcDdAnswer[80];      // the last DMRTX
static int      pcDdAnswers = 0;
static uint32_t pcDdAnswerAt = 0;
static char     pcDdOther[300];      // the last other message of the companion's own

static void pcDdClear(void)
{
	pcDdCount = 0;
	pcDdBad = 0;
	pcDdInfoAt = -1;
	pcDdAnswer[0] = 0;
	pcDdAnswers = 0;
	pcDdOther[0] = 0;
}

static void pcDdTake(void)
{
	uint8_t cmd;
	uint8_t data[1200];
	int len;

	while (pcFrame(&cmd, data, &len))
	{
		if (cmd == 0x0A)
		{
			int i = 0;

			while (i < len)
			{
				int kind = (data[i + 1] >> 4);
				int blen = dmrDataBurstLength(kind);

				if ((blen == 0) || ((i + 3 + blen) > len))
				{
					pcDdBad++;
					break;
				}
				if (pcDdCount < PC_DD_MAX)
				{
					pcDdBurst_t *b = &pcDd[pcDdCount];

					b->number = data[i];
					b->kind = (uint8_t) kind;
					b->flags = (data[i + 1] & 0x0F);
					b->count = data[i + 2];
					b->len = (uint8_t) blen;
					memcpy(b->bytes, &data[i + 3], (size_t) blen);
					b->at = simMillis;
				}
				pcDdCount++;
				i += (3 + blen);
			}
		}
		else if (cmd == 0x06)
		{
			if ((len >= 6) && (memcmp(data, "DMRTX ", 6) == 0))
			{
				snprintf(pcDdAnswer, sizeof(pcDdAnswer), "%.*s", len, (const char *) data);
				pcDdAnswers++;
				pcDdAnswerAt = simMillis;
			}
			else if ((len >= 5) && (memcmp(data, "INFO ", 5) == 0))
			{
				if (pcDdInfoAt < 0) { pcDdInfoAt = pcDdCount; }
			}
			else if ((len < 5) || (memcmp(data, "STAT ", 5) != 0))
			{
				snprintf(pcDdOther, sizeof(pcDdOther), "%.*s", len, (const char *) data);
			}
		}
	}
}

// The main loop for ms milliseconds, collecting.
static void pcDdFor(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t++)
	{
		simPass(false);
		pcDdTake();
	}
}

// The main loop until a DMRTX comes, for at most ms milliseconds: the answer, or "".
static const char *pcDdAwait(uint32_t ms)
{
	int before = pcDdAnswers;

	for (uint32_t t = 0; (t < ms) && (pcDdAnswers == before); t++)
	{
		simPass(false);
		pcDdTake();
	}
	return ((pcDdAnswers != before) ? pcDdAnswer : "");
}

// A burst for a transmission: its value for register 0x50, its length, its bytes.
static int pcDdPut(uint8_t *out, int n, uint8_t reg, const uint8_t *bytes, int len)
{
	out[n++] = reg;
	out[n++] = (uint8_t) len;
	memcpy(&out[n], bytes, (size_t) len);
	return (n + len);
}

static void pcDdId(uint8_t *at, uint32_t id)
{
	at[0] = (uint8_t)(id >> 16);
	at[1] = (uint8_t)(id >> 8);
	at[2] = (uint8_t) id;
}

// A text as the PC would hand it over: lead-in control blocks counting down,
// a data header, half-rate blocks (12 bytes, the last one ending in what would
// be the checksum). Returns the bytes of the bursts.
static int pcDdText(uint8_t *out, uint32_t to, uint32_t from, int leadIn, int blocks)
{
	int n = 0;

	for (int k = 0; k < leadIn; k++)
	{
		uint8_t c[10] = { 0xBD, 0x00, 0x80, (uint8_t)(leadIn - 1 - k + blocks + 1) };

		pcDdId(&c[4], to);
		pcDdId(&c[7], from);
		n = pcDdPut(out, n, 0x30, c, 10);
	}
	{
		uint8_t h[10] = { 0x02, 0x40 };

		pcDdId(&h[2], to);
		pcDdId(&h[5], from);
		h[8] = (uint8_t)(0x80 | blocks);
		n = pcDdPut(out, n, 0x60, h, 10);
	}
	for (int k = 0; k < blocks; k++)
	{
		uint8_t b[12];

		for (int j = 0; j < 12; j++) { b[j] = (uint8_t)((k * 12) + j); }
		n = pcDdPut(out, n, 0x70, b, 12);
	}
	return n;
}

// Command 0B: the transmission's number, its flags, the bursts, in parts.
static void pcDdSend(uint8_t id, uint8_t flags, const uint8_t *bursts, int len, int parts)
{
	int per = ((len + parts - 1) / parts);

	for (int p = 0; p < parts; p++)
	{
		static uint8_t frame[2000];
		static uint8_t kiss[4100];
		int from = (p * per);
		int to = (((from + per) < len) ? (from + per) : len);
		int n = 0;

		frame[n++] = id;
		frame[n++] = (uint8_t)(p | ((p == (parts - 1)) ? 0x80 : 0));
		if (p == 0) { frame[n++] = flags; }
		memcpy(&frame[n], &bursts[from], (size_t)(to - from));
		n += (to - from);
		usbFromPc(kiss, kissEncode(kiss, 0x0B, frame, n), 64, false);
	}
}

// ---------------------------------------------------------------------------
// The radio's sound, as the PC receives it (section 17, and radiosim)
// ---------------------------------------------------------------------------

// One byte back to a sample: G.711's decoder, written from the standard and
// not from usbAudio.c.
static int16_t muLawDecode(uint8_t u)
{
	int t;

	u = (uint8_t) ~u;
	t = (((u & 0x0F) << 3) + 0x84);
	t <<= ((u & 0x70) >> 4);
	return (int16_t)((u & 0x80) ? (0x84 - t) : (t - 0x84));
}

// The standard's encoder as it has been printed since the 1980s, with its
// table of ranges: what usbAudio.c's own is compared with.
static uint8_t muLawReference(int16_t pcm)
{
	static uint8_t ranges[256];
	static bool made = false;
	int sample = pcm;
	int sign = ((sample >> 8) & 0x80);
	int range;

	if (made == false)
	{
		for (int v = 0; v < 256; v++)
		{
			int r = 0;

			while ((v >> (r + 1)) != 0) { r++; }
			ranges[v] = (uint8_t) r;
		}
		made = true;
	}

	if (sign != 0) { sample = -sample; }
	if (sample > 32635) { sample = 32635; }
	sample += 0x84;
	range = ranges[(sample >> 7) & 0xFF];
	return (uint8_t) ~(sign | (range << 4) | ((sample >> (range + 3)) & 0x0F));
}

// ---------------------------------------------------------------------------
// The PC's sound on the air (section 18, and radiosim)
// ---------------------------------------------------------------------------

// One frame of the PC's sound, KISS command 8: a number, the kind, 160
// samples of a tone, mu-law, as the companion sends it.
static uint8_t pttSeq = 0;
static double  pttPhase = 0.0;
static void pcSendSoundFrame(double hz, double amp)
{
	uint8_t f[PC_TX_FRAME_SIZE];

	f[0] = pttSeq++;
	f[1] = PC_TX_KIND_MULAW;
	for (int i = 0; i < (int) PC_TX_FRAME_SAMPLES; i++)
	{
		f[PC_TX_HEADER_SIZE + i] = muLawReference((int16_t)(amp * sin(pttPhase)));
		pttPhase += ((2.0 * M_PI * hz) / 8000.0);
	}
	pcSendKiss(0x08, f, (int) PC_TX_FRAME_SIZE);
}

// frames frames of a tone, one every 20ms, as a PC streams them.
static void pcStreamTone(int frames, double hz, double amp)
{
	for (int n = 0; n < frames; n++)
	{
		pcSendSoundFrame(hz, amp);
		for (int i = 0; i < 20; i++) { simPass(false); }
	}
}

// The tone the beep pin played, from simPwmLog: whole cycles (each a swing
// from under -100 to over +100, so that the pin's slow rise and fall at the
// ends count for nothing), and the largest swing above the middle.
static void pwmTone(int *cycles, int *peak)
{
	bool low = true;

	*cycles = 0;
	*peak = 0;
	for (int i = 0; i < simPwmLogLen; i++)
	{
		int v = simPwmLog[i];

		if (v > *peak) { *peak = v; }
		if (low && (v > 100)) { (*cycles)++; low = false; }
		else if (v < -100) { low = true; }
	}
}

#define SOUND_MAX (8000 * 12)
static int16_t soundPcm[SOUND_MAX]; // the samples of the frames of sound, in the order they came
static int     soundLen;
static int     soundFrames;         // frames of sound among what the PC received
static int     soundGaps;           // frames missing between them, by the numbers they carry
static int     soundBad;            // frames of the wrong length
static int     soundEscapes;        // bytes of sound that were C0 or DB and had to be escaped
static int     soundSource;         // where the last frame's samples came from; -1 for none
static int     soundMixed;          // frames whose source was not that of the frame before
static int     soundFirstSeq;
static int     soundLastSeq;
static int     soundSecondSeq; // the number of the second frame, -1 when there was none

// Reads what the PC received from simPcIn[from] up to simPcIn[to], and keeps
// the sound: command 7, a number, a source and 160 bytes. Nothing but whole
// KISS frames may lie in between (an answer to the CPS has no framing).
static void pcSound(int from, int to)
{
	int i = from;

	soundLen = soundFrames = soundGaps = soundBad = soundEscapes = soundMixed = 0;
	soundSource = -1;
	soundFirstSeq = soundLastSeq = soundSecondSeq = -1;

	for (;;)
	{
		uint8_t body[700];
		int n = 0;
		int escapes = 0;
		bool esc = false;

		while ((i < to) && (simPcIn[i] != 0xC0)) { i++; }
		while ((i < to) && (simPcIn[i] == 0xC0)) { i++; }
		for (; (i < to) && (simPcIn[i] != 0xC0); i++)
		{
			uint8_t b = simPcIn[i];

			if (esc) { b = ((b == 0xDC) ? 0xC0 : ((b == 0xDD) ? 0xDB : b)); esc = false; escapes++; }
			else if (b == 0xDB) { esc = true; continue; }
			if (n < (int) sizeof(body)) { body[n++] = b; }
		}
		if (i >= to) { break; } // no closing C0: not a whole frame

		if ((n == 0) || (body[0] != 0x07)) { continue; }
		if (n != (1 + (int) USB_AUDIO_FRAME_SIZE)) { soundBad++; continue; }

		if (soundFrames > 0)
		{
			if (soundFrames == 1) { soundSecondSeq = body[1]; }
			soundGaps += (int)(uint8_t)(body[1] - (uint8_t) soundLastSeq - 1U);
			if (body[2] != soundSource) { soundMixed++; }
		}
		else
		{
			soundFirstSeq = body[1];
		}
		soundLastSeq = body[1];
		soundSource = body[2];
		soundFrames++;
		soundEscapes += escapes;
		for (int k = 0; k < (int) USB_AUDIO_FRAME_SAMPLES; k++)
		{
			if (soundLen < SOUND_MAX) { soundPcm[soundLen++] = muLawDecode(body[3 + k]); }
		}
	}
}

// How much of a stretch of sound is one tone: 1.0 for nothing but that tone.
// *amplitude, when asked for, is the tone's.
static double toneShare(const int16_t *x, int n, double f, double *amplitude)
{
	double re = 0.0, im = 0.0, total = 0.0;

	for (int i = 0; i < n; i++)
	{
		double w = ((2.0 * M_PI * f * (double) i) / 8000.0);

		re += ((double) x[i] * cos(w));
		im += ((double) x[i] * sin(w));
		total += ((double) x[i] * (double) x[i]);
	}
	if (amplitude != NULL) { *amplitude = ((n > 0) ? ((2.0 * sqrt((re * re) + (im * im))) / (double) n) : 0.0); }
	return ((total > 0.0) ? (((2.0 * ((re * re) + (im * im))) / (double) n) / total) : 0.0);
}

// What is in the audio buffer, as one opening of the squelch. speaker: the
// radio's speaker is on for it; false is a channel with a tone squelch and a
// station that does not send the tone, which the decoders hear and the
// speaker does not.
static void playHeard(bool speaker)
{
	playPos = 0;
	for (int i = 0; i < 100; i++) { simPass(false); }
	simChannelBusy = speaker;
	while (playPos < audioLen) { simPass(true); }
	simChannelBusy = false;
	for (int i = 0; i < 100; i++) { simPass(false); }
}

// What is in the audio buffer, as a DMR call: every 20ms the I2S interrupt
// takes two buffers of 80 samples, low byte first, on their way to the
// C6000's converter, and sound.c passes each on as this does. (sound.c is not
// among the files under test: its two conditions, a DMR channel and no voice
// prompt, are read, not run.)
static void playDmrCall(void)
{
	playPos = 0;
	while (playPos < audioLen)
	{
		simPass(false);
		if ((simMillis % 20U) == 0)
		{
			for (int h = 0; h < 2; h++)
			{
				uint8_t bytes[WAV_BUFFER_SIZE];

				for (int i = 0; i < (WAV_BUFFER_SIZE / 2); i++)
				{
					int16_t a = ((playPos < audioLen) ? audio[playPos++] : 0);

					bytes[2 * i] = (uint8_t)(a & 0xFF);
					bytes[(2 * i) + 1] = (uint8_t)((a >> 8) & 0xFF);
				}
				usbAudioPutBytes(USB_AUDIO_SOURCE_DMR, bytes, (WAV_BUFFER_SIZE / 2));
			}
		}
	}
	for (int i = 0; i < 100; i++) { simPass(false); }
}

// The main loop for ms milliseconds with the band scan's readings collected
// (pcAwaitText() keeps them); the first of the companion's messages on the way
// that begins with `word`, or "". The rest are passed over.
static const char *sweepRun(uint32_t ms, const char *word)
{
	static char found[96];
	uint32_t end = (simMillis + ms);

	found[0] = 0;
	while ((int32_t)(end - simMillis) > 0)
	{
		const char *t = pcAwaitText(end - simMillis);

		if ((found[0] == 0) && (word != NULL) && (t[0] != 0) && (strncmp(t, word, strlen(word)) == 0))
		{
			snprintf(found, sizeof(found), "%s", t);
		}
	}
	return found;
}

static bool sweepLineSaid(int count, const char *line)
{
	for (int i = 0; (i < count) && (i < PC_LINES); i++)
	{
		if (strcmp(pcLines[i], line) == 0) { return true; }
	}
	return false;
}

#if defined(RADIOSIM)
#include "radiosim.c"
#else
int main(void)
{
	fmAudioTapStatus_t st;
	uint32_t flags, good, bad, plausible, preamble;

	memset(simEeprom, 0xFF, sizeof(simEeprom)); // erased flash

	// ------------------------------------------------------------------
	printf("1. Codec route: capture state machine\n");
	fmAudioTapSetSource(FM_TAP_SOURCE_CODEC); // the codec route on its own
	simAdcFeed = FEED_SILENT;
	simRegE0 = 0x09; // codec not under CPU control, as the MD-UV380 notes describe normal receive
	for (int i = 0; i < 50; i++) { simPass(false); }
	fmAudioTapGetStatus(&st);
	CHECK(!st.running && (simE0Writes == 0), "capture ran, or touched the codec, with the squelch closed");

	for (int i = 0; i < 50; i++) { simPass(true); }
	fmAudioTapGetStatus(&st);
	CHECK(st.running && st.clockSeen, "capture did not start on an open squelch");
	CHECK(simRegE0 == 0x89, "codec register is %02X, expected 89 (bit 7 set, bit 6 clear)", simRegE0);
	CHECK(st.codecRegFound == 0x09 && st.codecRegSet == 0x89, "status reports %02X>%02X", st.codecRegFound, st.codecRegSet);
	CHECK(i2sRxTapCallback != NULL, "tap not installed");

	// PTT with the squelch open. Going to transmit writes the codec register
	// itself (HRC6000SetFMTx: 0xC9, microphone on) before the capture's next
	// pass, so the capture must let go WITHOUT putting back the value it saved
	// during receive: that would switch the microphone off for the whole over.
	simRegE0 = 0xC9;
	trxTransmissionEnabled = true;
	trxIsTransmitting = true;
	simPass(true);
	fmAudioTapGetStatus(&st);
	CHECK(!st.running && (i2sRxTapCallback == NULL), "capture did not let go for transmit");
	CHECK(simRegE0 == 0xC9, "capture wrote the codec register during transmit: E0=%02X, the microphone is %s", simRegE0, ((simRegE0 & 0x40) ? "on" : "OFF"));
	for (int i = 0; i < 50; i++) { simPass(true); }
	CHECK(simRegE0 == 0xC9, "capture wrote the codec register later in the transmission (E0=%02X)", simRegE0);
	simRegE0 = 0x09; // back to receive: HRC6000SetFMRx writes the register again
	trxTransmissionEnabled = false;
	trxIsTransmitting = false;

	for (int i = 0; i < 50; i++) { simPass(true); }
	simPromptPlaying = true;
	simPass(true);
	fmAudioTapGetStatus(&st);
	CHECK(!st.running && (simRegE0 == 0x09), "capture did not let go for a voice prompt");
	simPromptPlaying = false;

	simMode = RADIO_MODE_DIGITAL;
	for (int i = 0; i < 50; i++) { simPass(true); }
	fmAudioTapGetStatus(&st);
	CHECK(!st.running, "capture ran in DMR mode");
	simMode = RADIO_MODE_ANALOG;

	for (int i = 0; i < 50; i++) { simPass(true); }
	for (int i = 0; i < 50; i++) { simPass(false); }
	fmAudioTapGetStatus(&st);
	CHECK(!st.running && (simRegE0 == 0x09), "capture did not hand the codec back when the squelch closed (E0=%02X)", simRegE0);

	// A codec that never clocks must not hang the radio or hog the loop.
	simCodecDead = true;
	{
		int writesBefore = simE0Writes;

		for (int i = 0; i < 2000; i++) { simPass(true); }
		fmAudioTapGetStatus(&st);
		CHECK(!st.running && !st.clockSeen && (st.startFailures > 0), "dead codec not reported");
		CHECK(st.startFailures <= 10, "dead codec retried %lu times in 2s - it should be spaced out", (unsigned long) st.startFailures);
		CHECK(simRegE0 == 0x09, "register not restored after a failed start (E0=%02X)", simRegE0);
		printf("  dead codec: %lu start attempts in 2s, %d register writes, register restored\n", (unsigned long) st.startFailures, (simE0Writes - writesBefore));
	}
	simCodecDead = false;
	for (int i = 0; i < 400; i++) { simPass(true); }
	fmAudioTapGetStatus(&st);
	CHECK(st.running, "capture did not recover once the codec clocked again");
	for (int i = 0; i < 50; i++) { simPass(false); }

	// Diagnostics inputs
	fmAudioTapSetForce(true);
	for (int i = 0; i < 50; i++) { simPass(false); }
	fmAudioTapGetStatus(&st);
	CHECK(st.running, "force did not start the capture with the squelch closed");
	fmAudioTapSetInput(FM_TAP_INPUT_MIC);
	for (int i = 0; i < 50; i++) { simPass(false); }
	CHECK(simRegE0 == 0xC9, "MIC input: register %02X, expected C9", simRegE0);
	fmAudioTapSetInput(FM_TAP_INPUT_BIT5);
	for (int i = 0; i < 50; i++) { simPass(false); }
	CHECK(simRegE0 == 0xA9, "B5 input: register %02X, expected A9", simRegE0);
	fmAudioTapSetInput(FM_TAP_INPUT_BIT4);
	for (int i = 0; i < 50; i++) { simPass(false); }
	CHECK(simRegE0 == 0x99, "B4 input: register %02X, expected 99", simRegE0);
	fmAudioTapSetInput(FM_TAP_INPUT_RX);
	fmAudioTapSetForce(false);
	for (int i = 0; i < 50; i++) { simPass(false); }
	fmAudioTapGetStatus(&st);
	CHECK(!st.running && (simRegE0 == 0x09), "register not back to 09 after the diagnostics (E0=%02X)", simRegE0);

	// The C6000 task holding the SPI link when the capture wants it.
	simSpiBusy = 5;
	for (int i = 0; i < 20; i++) { simPass(true); }
	fmAudioTapGetStatus(&st);
	CHECK(st.running && (simRegE0 == 0x89), "capture did not start once the SPI link was free (E0=%02X)", simRegE0);
	simSpiBusy = 3;
	simPass(false);
	fmAudioTapGetStatus(&st);
	CHECK(!st.running && (simRegE0 == 0x89), "expected the restore to be refused on this pass");
	for (int i = 0; i < 10; i++) { simPass(false); }
	CHECK(simRegE0 == 0x09, "a refused restore was never retried: register left at %02X", simRegE0);
	// ...and when the next start comes before the owed restore has gone through
	for (int i = 0; i < 20; i++) { simPass(true); }
	simSpiBusy = 1;
	simPass(false);          // restore refused
	simPass(true);           // start: restore first, then read 09 and set 89
	fmAudioTapGetStatus(&st);
	CHECK(st.running && (st.codecRegFound == 0x09) && (simRegE0 == 0x89), "start after an owed restore saved the wrong value (%02X>%02X)", st.codecRegFound, st.codecRegSet);
	for (int i = 0; i < 20; i++) { simPass(false); }
	CHECK(simRegE0 == 0x09, "register is %02X at the end of the capture tests", simRegE0);
	CHECK(simAdcStarts == 0, "the ADC was started %d times with the codec route chosen", simAdcStarts);
	printf("  %s\n", (failures ? "FAILED" : "ok"));

	// ------------------------------------------------------------------
	printf("2. Codec route: level meter\n");
	audioLen = 0;
	for (int i = 0; i < 8000; i++) { audio[audioLen++] = (int16_t)(10000.0 * sin((2.0 * M_PI * 990.0 * i) / 8000.0)); }
	dcOffset = 500;
	playPos = 0;
	for (int i = 0; i < 600; i++) { simPass(true); }
	fmAudioTapGetStatus(&st);
	printf("  990Hz sine, amplitude 10000, DC +500 -> level %u, peak %u, DC %d, right peak %u\n", st.levelL, st.peakL, st.dcL, st.peakR);
	CHECK((st.levelL > 6000) && (st.levelL < 6700), "level %u, expected about 6366 (2/pi of the amplitude)", st.levelL);
	CHECK((st.peakL > 9800) && (st.peakL < 10200), "peak %u, expected about 10000", st.peakL);
	CHECK((st.dcL > 480) && (st.dcL < 520), "DC %d, expected about 500", st.dcL);
	CHECK(st.peakR == 0, "right channel peak %u, expected 0", st.peakR);
	dcOffset = 0;
	for (int i = 0; i < 100; i++) { simPass(false); }
	fmAudioTapGetStatus(&st);
	CHECK((st.levelL == 0) && (st.peakL == 0) && (st.dcL == 0), "meter still shows a reading after the capture stopped");

	// ------------------------------------------------------------------
	printf("3. ADC route: capture and level meter\n");
	fmAudioTapSetSource(FM_TAP_SOURCE_ADC);
	simAdcFeed = FEED_AUDIO;
	simAdcBias = 2048;
	{
		int writesBefore = simE0Writes;

		for (int i = 0; i < 50; i++) { simPass(false); }
		fmAudioTapGetStatus(&st);
		CHECK(!st.adcRunning, "the ADC ran with the squelch closed");

		audioLen = 0;
		for (int i = 0; i < 8000; i++) { audio[audioLen++] = (int16_t)(10000.0 * sin((2.0 * M_PI * 990.0 * i) / 8000.0)); }
		playPos = 0;
		for (int i = 0; i < 600; i++) { simPass(true); }
		fmAudioTapGetStatus(&st);
		printf("  990Hz sine, amplitude 10000 of 32768 (625 ADC counts) on a bias of 2048 -> level %u, peak %u, DC %u\n", st.adcLevel, st.adcPeak, st.adcDc);
		CHECK(st.adcRunning && !st.running, "ADC route: adc %d, codec %d", (int) st.adcRunning, (int) st.running);
		CHECK((st.adcLevel > 6000) && (st.adcLevel < 6700), "ADC level %u, expected about 6366", st.adcLevel);
		CHECK((st.adcPeak > 9700) && (st.adcPeak < 10300), "ADC peak %u, expected about 10000", st.adcPeak);
		CHECK((st.adcDc > 2040) && (st.adcDc < 2056), "ADC DC %u, expected about 2048", st.adcDc);
		CHECK(simE0Writes == writesBefore, "the codec register was written with the ADC route chosen");

		trxTransmissionEnabled = true; // PTT
		simPass(true);
		fmAudioTapGetStatus(&st);
		CHECK(!st.adcRunning, "the ADC capture did not stop for transmit");
		trxTransmissionEnabled = false;

		for (int i = 0; i < 50; i++) { simPass(true); }
		simPromptPlaying = true;
		for (int i = 0; i < 50; i++) { simPass(true); }
		fmAudioTapGetStatus(&st);
		CHECK(st.adcRunning, "the ADC capture stopped for a voice prompt, which it has no need to");
		simPromptPlaying = false;

		// A converter overrun must be noticed and the capture restarted.
		{
			int startsBefore = simAdcStarts;

			simAdcFault = true;
			for (int i = 0; i < 5; i++) { simPass(true); }
			fmAudioTapGetStatus(&st);
			CHECK(st.adcRunning && (simAdcStarts == (startsBefore + 1)) && (st.adcFaults == 1), "an ADC overrun was not recovered from (starts +%d, faults %lu)", (simAdcStarts - startsBefore), (unsigned long) st.adcFaults);
		}

		simMode = RADIO_MODE_DIGITAL;
		for (int i = 0; i < 50; i++) { simPass(true); }
		fmAudioTapGetStatus(&st);
		CHECK(!st.adcRunning, "the ADC capture ran in DMR mode");
		simMode = RADIO_MODE_ANALOG;

		for (int i = 0; i < 100; i++) { simPass(false); }
		fmAudioTapGetStatus(&st);
		CHECK(!st.adcRunning && (st.adcLevel == 0) && (st.adcDc == 0), "ADC meter still shows a reading after the capture stopped");
	}

	// ------------------------------------------------------------------
	printf("4. Decoding, route on Auto, the receiver's audio on the ADC pin and the codec silent\n");
	resetRouteChoice();
	simAdcFeed = FEED_AUDIO;
	simCodecFeed = FEED_SILENT;
	simAdcBias = 1800;
	aprsDecodeClear();
	beeps = 0;
	audioLen = 0;
	modPacket("N7DEF-2", "APRS", NULL, ":W7ABC    :QSL? this one is for somebody else{3");
	playAll();
	audioLen = 0;
	modPacket("KK7XYZ-9", "APRS", "WIDE1-1*", "!4736.36N/12219.92W>MD9600 port test");
	playAll();
	audioLen = 0;
	modPacket("W7ABC", "APRS", NULL, "=/5L!!<*e7>7P[compressed");
	playAll();
	audioLen = 0;
	modPacket("N7DEF-1", "APRS", NULL, ">Testing status text");
	playAll();
	audioLen = 0;
	modPacket("W7MSG", "APRS", NULL, ":KK7TST   :Hello there{12");
	playAll();
	letAckGo();
	modPacket("KJ7MIC-7", "S32U6T", NULL, "`(_fn\"Oj/mic-e test");       // longitude offset off: 12 07.74W
	playAll();
	audioLen = 0;
	modPacket("KJ7MIC-8", "S32UVT", NULL, "`(_fn\"Oj/mic-e +100");       // longitude offset on: 112 07.74W
	playAll();
	audioLen = 0;
	modPacket("KK7XYZ-15", "APRS", "WIDE2-1", "!4712.50N/12227.00W-A long comment, to see how it wraps over the lines left");
	playAll();

	aprsDecodeGetStats(&flags, &good, &bad, &plausible, &preamble);
	printf("  8 packets sent: %d stations logged, good=%lu bad=%lu flags=%lu, tone confidence %d%%, beeps %d\n",
			aprsDecodeGetCount(), (unsigned long) good, (unsigned long) bad, (unsigned long) flags, aprsDecodeGetTonePeakPct(), beeps);
	for (int i = 0; i < aprsDecodeGetCount(); i++)
	{
		printf("  [%d] %-9s via '%s' %s info: %s\n", i, aprsDecodeGetFrom(i), aprsDecodeGetVia(i),
				(aprsDecodeIsMessageForMe(i) ? "(FOR ME)" : ""), aprsDecodeGetInfo(i));
	}
	CHECK(aprsDecodeGetCount() == 8, "expected 8 stations");
	CHECK(findStation("KK7XYZ-9") >= 0, "KK7XYZ-9 missing");
	CHECK(findStation("W7ABC") >= 0, "W7ABC missing");
	CHECK(findStation("N7DEF-1") >= 0, "N7DEF-1 missing");
	CHECK(findStation("KJ7MIC-7") >= 0, "KJ7MIC-7 missing");
	if (findStation("KJ7MIC-7") >= 0) { CHECK(strncmp(aprsDecodeGetInfo(findStation("KJ7MIC-7")), "!3325.64N/01207.74Wj", 20) == 0, "Mic-E position wrong"); }
	CHECK(findStation("KJ7MIC-8") >= 0, "KJ7MIC-8 missing");
	if (findStation("KJ7MIC-8") >= 0) { CHECK(strncmp(aprsDecodeGetInfo(findStation("KJ7MIC-8")), "!3325.64N/11207.74Wj", 20) == 0, "Mic-E +100 longitude wrong"); }
	CHECK(findStation("KK7XYZ-15") >= 0, "KK7XYZ-15 missing");
	if (findStation("KK7XYZ-9") >= 0)
	{
		CHECK(strcmp(aprsDecodeGetVia(findStation("KK7XYZ-9")), "WIDE1-1") == 0, "digipeater not reported for KK7XYZ-9");
		CHECK(strcmp(aprsDecodeGetInfo(findStation("KK7XYZ-9")), "!4736.36N/12219.92W>MD9600 port test") == 0, "info field altered");
	}
	if (findStation("W7MSG") >= 0)
	{
		int m = findStation("W7MSG");

		CHECK(aprsDecodeIsMessageForMe(m), "message to KK7TST not recognised as for this station");
		CHECK(strcmp(aprsDecodeGetMessageText(m), "Hello there") == 0, "message text is '%s'", aprsDecodeGetMessageText(m));
		CHECK(strcmp(aprsDecodeGetMessageId(m), "12") == 0, "message id is '%s'", aprsDecodeGetMessageId(m));
	}
	CHECK(beeps == 8, "expected one beep per packet");
	fmAudioTapGetStatus(&st);
	CHECK((st.primary == FM_TAP_ROUTE_ADC) && st.proven, "Auto did not settle on the ADC route (primary %d, proven %d)", (int) st.primary, (int) st.proven);
	{
		int writesBefore = simE0Writes;

		audioLen = 0; // the newest station once more, so the order of the list stays as it is
		modPacket("KK7XYZ-15", "APRS", "WIDE2-1", "!4712.50N/12227.00W-A long comment, to see how it wraps over the lines left");
		playAll();
		CHECK(simE0Writes == writesBefore, "the codec was still being taken over after the ADC route had proved itself");
		CHECK(simRegE0 == 0x09, "codec register left at %02X", simRegE0);
	}
	if (findStation("N7DEF-2") >= 0) { CHECK(!aprsDecodeIsMessageForMe(findStation("N7DEF-2")), "a message for W7ABC was taken as for this radio"); }

	// ------------------------------------------------------------------
	printf("5. Logs screen and APRS Log pages (own position 47.4502N 122.3088W)\n");
	nonVolatileSettings.locationLat = doubleToFixed32(47.4502);
	nonVolatileSettings.locationLon = doubleToFixed32(-122.3088);

	memset(&ev, 0, sizeof(ev));
	ev.time = simMillis;
	menuDataGlobal.currentItemIndex = 0;
	menuAPRSLog(&ev, true);
	showScreen("Menu > Logs");
	CHECK(bigCount == 3, "the Logs screen should list three logs, it lists %d", bigCount);
	CHECK((bigCount == 3) && (strstr(bigText[1], "APRS Log") != NULL) && (strstr(bigText[1], "8") != NULL), "APRS Log row, with its count of 8, not on the highlighted line");
	key(KEY_GREEN, SHORT_PRESS);
	showScreen("APRS Log: list");

	CHECK(gridHas("KK7XYZ-15") && !gridHas("KK7XYZ-9 "), "newest station not at the top, or 7 rows drawn on a 6 row list");

	for (int i = 0; i < 7; i++) { key(KEY_DOWN, ARROW); }
	showScreen("list, 7x Down: scrolled to the oldest");
	CHECK(gridHas("N7DEF-2") && !gridHas("KK7XYZ-15"), "list did not scroll to the oldest station");
	key(KEY_DOWN, ARROW);
	CHECK(rowInverse[6] || rowInverse[1], "no row highlighted after Down at the end of the list");
	for (int i = 0; i < 7; i++) { key(KEY_UP, ARROW); }
	for (int i = 0; i < 7; i++) { key(KEY_DOWN, ARROW); }
	key(KEY_GREEN, SHORT_PRESS);
	for (int i = 0; i < 8; i++)
	{
		const char *call = ((bigCount > 0) ? (bigText[0] + 5) : "");

		showScreen("station");
		if (strcmp(call, "N7DEF-2") == 0)   { CHECK(gridHas("8/8 direct") && gridHas("Message -> W7ABC") && gridHas("QSL?"), "message for another station"); }
		if (strcmp(call, "KK7XYZ-9") == 0)  { CHECK(gridHas("7/8 via WIDE1-1") && gridHas("17 km N 354") && gridHas("47.6060N 122.3320W") && gridHas("Car"), "plain position page"); }
		if (strcmp(call, "W7ABC") == 0)     { CHECK(gridHas("49.5000N 72.7500W"), "compressed position page"); }
		if (strcmp(call, "N7DEF-1") == 0)   { CHECK(gridHas("Status") && gridHas("Testing status text"), "status page"); }
		if (strcmp(call, "W7MSG") == 0)     { CHECK(gridHas("MESSAGE FOR YOU") && gridHas("Hello there") && gridHas("P4:reply"), "message page"); }
		if (strcmp(call, "N7DEF-2") == 0)   { CHECK(!gridHas("P4:reply"), "a message for somebody else offers a reply"); }
		if (strcmp(call, "KJ7MIC-7") == 0)  { CHECK(gridHas("33.4273N 12.1290W") && gridHas("Jeep"), "Mic-E page"); }
		if (strcmp(call, "KJ7MIC-8") == 0)  { CHECK(gridHas("33.4273N 112.1290W"), "Mic-E +100 page"); }
		if (strcmp(call, "KK7XYZ-15") == 0) { CHECK(gridHas("1/8") && gridHas("House") && gridHas("47.2083N 122.4500W"), "9 character callsign page"); }
		if (i == 7) { CHECK(strcmp(call, "KK7XYZ-15") == 0, "8 pages did not end on the newest station (%s)", call); }
		key(KEY_UP, ARROW);
	}

	// No position of our own: stations still show where they are.
	nonVolatileSettings.locationLat = SETTINGS_UNITIALISED_LOCATION_LAT;
	key(KEY_DOWN, ARROW);
	key(KEY_UP, ARROW);
	showScreen("station, with no position set in this radio");
	CHECK(gridHas("47.2083N 122.4500W"), "coordinates missing when own position is unknown");
	key(KEY_RED, SHORT_PRESS);
	showScreen("list, with no position set in this radio");
	key(KEY_GREEN, SHORT_PRESS);
	nonVolatileSettings.locationLat = doubleToFixed32(47.4502);
	key(KEY_RED, SHORT_PRESS);
	showScreen("back to the list (Red)");

	key(KEY_GREEN, (KEY_MOD_DOWN | KEY_MOD_LONG));
	key(KEY_GREEN, (KEY_MOD_UP | KEY_MOD_LONG)); // the release of a long press must not toggle anything
	CHECK(!fmAudioTapGetForce(), "releasing the long press switched Force on");
	showScreen("diagnostics (Green held)");
	CHECK(gridHas("Src Auto>ADC*"), "diagnostics do not show Auto settled on the ADC route");
	key(KEY_GREEN, SHORT_PRESS);
	key(KEY_RIGHT, ARROW);
	CHECK(fmAudioTapGetForce() && (fmAudioTapGetInput() == FM_TAP_INPUT_MIC), "diagnostics keys did not set force + MIC");
	key(KEY_DOWN, ARROW);
	key(KEY_DOWN, ARROW);
	CHECK(fmAudioTapGetSource() == FM_TAP_SOURCE_CODEC, "Down twice did not choose the codec route");
	simCodecFeed = FEED_AUDIO;
	audioLen = 0;
	for (int i = 0; i < 4000; i++) { audio[audioLen++] = (int16_t)(3000.0 * sin((2.0 * M_PI * 700.0 * i) / 8000.0)); }
	playPos = 0;
	for (int i = 0; i < 300; i++) { simPass(true); memset(&ev, 0, sizeof(ev)); ev.time = simMillis; menuAPRSLog(&ev, false); }
	showScreen("diagnostics, route Codec, Force on, input MIC, a 700Hz tone arriving");
	CHECK(gridHas("Src Cdc>Cdc") && gridHas("I2S ok E0 09>C9 MIC"), "diagnostics do not show the codec route with the microphone input");
	key(KEY_UP, ARROW);
	CHECK(fmAudioTapGetSource() == FM_TAP_SOURCE_ADC, "Up did not choose the ADC route");
	audioLen = 0;
	for (int i = 0; i < 4000; i++) { audio[audioLen++] = (int16_t)(3000.0 * sin((2.0 * M_PI * 700.0 * i) / 8000.0)); }
	playPos = 0;
	for (int i = 0; i < 300; i++) { simPass(true); memset(&ev, 0, sizeof(ev)); ev.time = simMillis; menuAPRSLog(&ev, false); }
	showScreen("diagnostics, route ADC, the same tone");
	CHECK(gridHas("Src ADC>ADC") && gridHas("dc 1800") && gridHas("Cdc off"), "diagnostics do not show the ADC route with its DC level and the codec off");
	key(KEY_UP, ARROW);
	CHECK(fmAudioTapGetSource() == FM_TAP_SOURCE_AUTO, "Up again did not go back to Auto");
	simCodecFeed = FEED_SILENT;
	key(KEY_RED, SHORT_PRESS);
	CHECK(!fmAudioTapGetForce() && (fmAudioTapGetInput() == FM_TAP_INPUT_RX), "leaving the diagnostics did not reset force / input");
	idle(100);
	CHECK(simRegE0 == 0x09, "codec register not restored after the diagnostics page (E0=%02X)", simRegE0);

	key(KEY_HASH, SHORT_PRESS);
	CHECK(aprsDecodeGetCount() == 0, "# did not clear the list");
	showScreen("empty list (after #)");
	CHECK(gridHas("P4: send a message") && gridHas("Hold Ent: diagnostics"), "the empty list does not say how to send a message or reach the diagnostics");
	key(KEY_RED, SHORT_PRESS);
	CHECK(!popped, "Red on the APRS list left the menu instead of going back to Logs");
	showScreen("back at Logs (Red)");
	CHECK((bigCount == 3) && (strstr(bigText[1], "APRS Log") != NULL), "not back on the Logs screen, on the APRS Log row");
	key(KEY_RED, SHORT_PRESS);
	CHECK(popped, "Red on the Logs screen did not leave the menu");
	popped = false;

	// ------------------------------------------------------------------
	printf("6. Decoding through the ADC route with noise, and with the space tone 5dB down (what de-emphasis does)\n");
	resetRouteChoice();
	simAdcFeed = FEED_AUDIO;
	simCodecFeed = FEED_SILENT;
	for (int tilt = 0; tilt < 2; tilt++)
	{
		static const double noiseLevels[] = { 0.0, 0.2, 0.4, 0.6 };

		for (unsigned int n = 0; n < (sizeof(noiseLevels) / sizeof(noiseLevels[0])); n++)
		{
			int got = 0;
			const int tries = 20;

			modSpaceAmp = (tilt ? (8000.0 * 0.55) : 8000.0);
			modNoise = noiseLevels[n];

			for (int t = 0; t < tries; t++)
			{
				char info[64];

				aprsDecodeClear();
				audioLen = 0;
				snprintf(info, sizeof(info), "!4736.36N/12219.92W>noise test %d", t);
				modPacket("KK7XYZ-9", "APRS", NULL, info);
				playAll();
				if ((aprsDecodeGetCount() == 1) && (strcmp(aprsDecodeGetInfo(0), info) == 0)) { got++; }
			}
			printf("  %s, noise %.1f: %2d/%d decoded\n", (tilt ? "space -5dB" : "flat      "), noiseLevels[n], got, tries);
			if (noiseLevels[n] <= 0.2) { CHECK(got == tries, "a clean or nearly clean packet was lost"); }
		}
	}
	modSpaceAmp = 8000.0;
	modNoise = 0.0;

	// ------------------------------------------------------------------
	printf("7. The decoder's own benchmark (TA8BMO's; the same figure the handheld shows)\n");
	aprsDecodeRunBenchmark();
	{
		int total = 0;

		printf("  ");
		for (int l = 0; l < aprsDecodeGetBenchLevels(); l++)
		{
			int s = aprsDecodeGetBenchScore(0, l);

			total += s;
			printf("%d/%d ", s, aprsDecodeGetBenchTotal());
		}
		printf(" total %d of %d\n", total, (aprsDecodeGetBenchLevels() * aprsDecodeGetBenchTotal()));
		CHECK(total > 0, "benchmark decoded nothing");
	}

	// ------------------------------------------------------------------
	printf("8. Auto: finding the route that carries the receiver's audio\n");
	{
		int got;

		// The other way round from section 4: the pin is dead, the codec has it.
		resetRouteChoice();
		simAdcFeed = FEED_SILENT; simAdcBias = 0; simCodecFeed = FEED_AUDIO;
		got = sendPackets(5, "codec only");
		fmAudioTapGetStatus(&st);
		printf("  ADC pin dead, audio on the codec:            %d/5 decoded, listening to %s%s\n", got, ((st.primary == FM_TAP_ROUTE_ADC) ? "ADC" : "codec"), (st.proven ? ", proven" : ""));
		CHECK((got >= 4) && (st.primary == FM_TAP_ROUTE_CODEC) && st.proven, "did not move to the codec route");

		// A pin held at some DC level with nothing on it is just as dead.
		resetRouteChoice();
		simAdcFeed = FEED_SILENT; simAdcBias = 3000; simCodecFeed = FEED_AUDIO;
		got = sendPackets(5, "codec only, biased pin");
		fmAudioTapGetStatus(&st);
		printf("  ADC pin at a steady 3000, audio on the codec: %d/5 decoded, listening to %s%s\n", got, ((st.primary == FM_TAP_ROUTE_ADC) ? "ADC" : "codec"), (st.proven ? ", proven" : ""));
		CHECK((got >= 4) && (st.primary == FM_TAP_ROUTE_CODEC) && st.proven, "did not move to the codec route");

		// A codec that never clocks: the ADC route carries on regardless.
		resetRouteChoice();
		simAdcFeed = FEED_AUDIO; simAdcBias = 2048; simCodecFeed = FEED_SILENT; simCodecDead = true;
		got = sendPackets(5, "no i2s clock");
		fmAudioTapGetStatus(&st);
		printf("  codec never clocks, audio on the ADC pin:    %d/5 decoded, listening to %s%s\n", got, ((st.primary == FM_TAP_ROUTE_ADC) ? "ADC" : "codec"), (st.proven ? ", proven" : ""));
		CHECK((got == 5) && (st.primary == FM_TAP_ROUTE_ADC) && st.proven, "a dead codec got in the ADC route's way");
		CHECK(simRegE0 == 0x09, "codec register left at %02X", simRegE0);
		simCodecDead = false;

		// The same audio on both.
		resetRouteChoice();
		simAdcFeed = FEED_AUDIO; simCodecFeed = FEED_AUDIO;
		got = sendPackets(5, "both");
		fmAudioTapGetStatus(&st);
		printf("  audio on both:                               %d/5 decoded, listening to %s%s\n", got, ((st.primary == FM_TAP_ROUTE_ADC) ? "ADC" : "codec"), (st.proven ? ", proven" : ""));
		CHECK((got == 5) && (st.primary == FM_TAP_ROUTE_ADC) && st.proven, "both routes good: expected to stay on the ADC route and lose nothing");

		// Noise on the pin (it is alive, but it is not the receiver), audio on the codec.
		resetRouteChoice();
		simAdcFeed = FEED_NOISE; simCodecFeed = FEED_AUDIO;
		got = sendPackets(5, "noise on pin");
		fmAudioTapGetStatus(&st);
		printf("  noise on the ADC pin, audio on the codec:    %d/5 decoded, listening to %s%s\n", got, ((st.primary == FM_TAP_ROUTE_ADC) ? "ADC" : "codec"), (st.proven ? ", proven" : ""));
		CHECK((got >= 4) && (st.primary == FM_TAP_ROUTE_CODEC) && st.proven, "did not find the codec route behind a noisy pin");

		// And the reverse: the codec digitising something else, audio on the pin.
		resetRouteChoice();
		simAdcFeed = FEED_AUDIO; simCodecFeed = FEED_NOISE;
		got = sendPackets(5, "noise on codec");
		fmAudioTapGetStatus(&st);
		printf("  noise on the codec, audio on the ADC pin:    %d/5 decoded, listening to %s%s\n", got, ((st.primary == FM_TAP_ROUTE_ADC) ? "ADC" : "codec"), (st.proven ? ", proven" : ""));
		CHECK((got == 5) && (st.primary == FM_TAP_ROUTE_ADC) && st.proven, "a noisy codec pulled Auto off a good ADC route");

		// The same, but the first thing heard is a bare carrier: the pin is
		// quiet, the codec is not, and Auto must not be fooled for long.
		resetRouteChoice();
		audioLen = 0;
		genSilence(1500);
		playAll();
		got = sendPackets(5, "carrier first");
		fmAudioTapGetStatus(&st);
		printf("  the same, after a bare carrier:              %d/5 decoded, listening to %s%s\n", got, ((st.primary == FM_TAP_ROUTE_ADC) ? "ADC" : "codec"), (st.proven ? ", proven" : ""));
		CHECK((got >= 4) && (st.primary == FM_TAP_ROUTE_ADC) && st.proven, "a bare carrier left Auto on the wrong route");

		simAdcFeed = FEED_AUDIO; simCodecFeed = FEED_SILENT; simAdcBias = 2048;
		resetRouteChoice();
	}

	// ------------------------------------------------------------------
	printf("9. Five-tone, DTMF and Morse, through the ADC route, into the logs\n");
	{
		char code[DTMF_DECODE_CODE_LEN + 1];
		uint32_t freq = 0;
		int writes;

		CHECK(callLogCount() == 0, "call log not empty on erased flash (%d)", callLogCount());
		CHECK(morseDecodeGetStoredCount() == 0, "Morse log not empty on erased flash");

		// CCIR, the default: 100ms tones, with a repeated digit.
		CHECK(fiveToneStandardIndex() == 0, "the five-tone standard does not default to CCIR");
		audioLen = 0;
		genFiveTone("12345", fiveToneStandard()->toneFreq, 100);
		playAll();
		for (int i = 0; i < 400; i++) { simPass(false); }
		CHECK(callLogHas(CALL_LOG_TYPE_5T, "12345"), "CCIR 12345 not in the call log");
		CHECK(fiveToneDecodeGetLast(code, NULL) && (strcmp(code, "12345") == 0), "last five-tone code is not 12345");

		audioLen = 0;
		genFiveTone("21139", fiveToneStandard()->toneFreq, 100);
		playAll();
		for (int i = 0; i < 400; i++) { simPass(false); }
		CHECK(callLogHas(CALL_LOG_TYPE_5T, "21139"), "CCIR 21139 (with the repeat tone) not in the call log");

		// ZVEI-1: other frequencies, 70ms tones. The choice is kept in the settings.
		fiveToneSetStandardIndex(2);
		CHECK((fiveToneStandardIndex() == 2) && (strcmp(fiveToneStandardName(2), "ZVEI-1") == 0), "could not choose ZVEI-1");
		audioLen = 0;
		genFiveTone("80655", fiveToneStandard()->toneFreq, 70);
		playAll();
		for (int i = 0; i < 400; i++) { simPass(false); }
		CHECK(callLogHas(CALL_LOG_TYPE_5T, "80655"), "ZVEI-1 80655 not in the call log");
		fiveToneSetStandardIndex(0);

		// DTMF: a hand-dialled string, and a fast PTT-ID of 40ms digits.
		audioLen = 0;
		genDtmf("147*0#", 100, 100);
		playAll();
		CHECK(dtmfDecodeGetLast(code, NULL) && (strcmp(code, "147*0#") == 0), "DTMF 147*0# read as '%s'", code);
		for (int i = 0; i < 2500; i++) { simPass(false); } // it is logged once the sequence is over
		CHECK(callLogHas(CALL_LOG_TYPE_DTMF, "147*0#"), "DTMF 147*0# not in the call log");
		CHECK(!callLogHas(CALL_LOG_TYPE_5T, "147*0#") && (callLogCount() == 4), "DTMF left something else in the call log (%d entries)", callLogCount());

		audioLen = 0;
		genDtmf("9D25538A", 40, 40);
		playAll();
		for (int i = 0; i < 2500; i++) { simPass(false); }
		CHECK(callLogHas(CALL_LOG_TYPE_DTMF, "9D25538A"), "fast DTMF 9D25538A not in the call log");

		// Morse at about 15 words a minute on 700Hz.
		audioLen = 0;
		genMorse("CQ CQ DE KK7TST", 80, 700.0);
		playAll();
		for (int i = 0; i < 400; i++) { simPass(false); }
		CHECK(morseDecodeGetStoredCount() == 1, "Morse log has %d entries, expected 1", morseDecodeGetStoredCount());
		printf("  Morse copied: \"%s\"\n", morseDecodeGetStoredText(0, &freq));
		CHECK(strncmp(morseDecodeGetStoredText(0, &freq), "CQ CQ DE KK7TST", 15) == 0, "Morse text wrong"); // the decoder adds the word space that follows
		CHECK(freq == 14439000U, "Morse entry frequency %lu", (unsigned long) freq);
		CHECK(callLogCount() == 5, "Morse left something in the call log (%d entries)", callLogCount());

		// Speech-like noise must leave nothing behind.
		simAdcFeed = FEED_NOISE;
		audioLen = 0;
		genSilence(3000);
		playAll();
		for (int i = 0; i < 2500; i++) { simPass(false); }
		simAdcFeed = FEED_AUDIO;
		CHECK((callLogCount() == 5) && (morseDecodeGetStoredCount() == 1), "noise was logged as a call or as Morse (%d calls, %d Morse)", callLogCount(), morseDecodeGetStoredCount());

		// Idle, the logs cost no flash writes.
		writes = simEepromWrites;
		for (int i = 0; i < 5000; i++) { simPass(false); }
		CHECK(simEepromWrites == writes, "%d flash writes while idle", (simEepromWrites - writes));
		printf("  call log: %d entries, Morse log: %d, flash writes so far: %d\n", callLogCount(), morseDecodeGetStoredCount(), simEepromWrites);
	}

	// ------------------------------------------------------------------
	printf("10. Logs screens: Call Log and Morse Log\n");
	aprsDecodeClear();
	memset(&ev, 0, sizeof(ev));
	ev.time = simMillis;
	menuDataGlobal.currentItemIndex = 0;
	menuAPRSLog(&ev, true);
	key(KEY_DOWN, ARROW);
	showScreen("Menu > Logs, Down");
	CHECK((bigCount == 3) && (strstr(bigText[1], "Call Log") != NULL) && (strstr(bigText[1], "5") != NULL), "Call Log row with its count of 5 not highlighted");
	key(KEY_GREEN, SHORT_PRESS);
	showScreen("Call Log");
	CHECK((bigCount == 3) && (strstr(bigText[1], "DT 9D25538") != NULL), "newest call (DTMF 9D25538A) not on the highlighted row");
	key(KEY_GREEN, SHORT_PRESS);
	showScreen("Call Log: newest call");
	CHECK(gridHas("DTMF  144.3900 MHz") && gridHas("2026-12-0"), "call detail lacks the kind, frequency or date");
	for (int i = 0; i < 4; i++) { key(KEY_DOWN, ARROW); }
	showScreen("Call Log: oldest call (4x Down)");
	CHECK(gridHas("5-Tone  144.3900 MHz") && gridHas("Base Station"), "the 5T contact's name is not shown for 12345");
	key(KEY_RED, SHORT_PRESS);
	showScreen("Call Log, back from the oldest call");
	CHECK((bigCount == 3) && (strstr(bigText[1], "5T Base St") != NULL), "the list does not show the contact name for 12345");
	key(KEY_GREEN, HELD);
	key(KEY_GREEN, HELD_UP);
	showScreen("Call Log: Green held");
	CHECK(callLogCount() == 5, "holding Green cleared the call log without asking");
	key(KEY_RED, SHORT_PRESS);
	CHECK(callLogCount() == 5, "Red at the question cleared the call log");
	key(KEY_HASH, HELD);
	key(KEY_HASH, HELD_UP);
	key(KEY_GREEN, SHORT_PRESS);
	CHECK(callLogCount() == 0, "Green at the question did not clear the call log");
	showScreen("Call Log, cleared");
	key(KEY_RED, SHORT_PRESS);
	key(KEY_DOWN, ARROW);
	key(KEY_GREEN, SHORT_PRESS);
	showScreen("Morse Log");
	CHECK(gridHas("1/1  144.3900 MHz") && gridHas("CQ CQ DE KK7TST"), "Morse log page lacks the entry");
	// Something being copied right now shows on the first line, before it is stored.
	audioLen = 0;
	genMorse("TEST", 80, 700.0);
	playPos = 0;
	for (int i = 0; i < 2600; i++) { simPass(true); memset(&ev, 0, sizeof(ev)); ev.time = simMillis; menuAPRSLog(&ev, false); }
	showScreen("Morse Log, while TEST is being sent");
	CHECK(gridHas("Now: TEST"), "text being copied is not shown live");
	idle(4000);
	showScreen("Morse Log, afterwards");
	CHECK(gridHas("1/2") && gridHas("TEST") && gridHas("Now: -"), "the finished transmission did not move into the log");
	key(KEY_DOWN, ARROW);
	CHECK(gridHas("2/2") && gridHas("CQ CQ DE KK7TST"), "Down did not show the older entry");
	key(KEY_GREEN, HELD);
	key(KEY_GREEN, HELD_UP);
	key(KEY_GREEN, SHORT_PRESS);
	CHECK(morseDecodeGetStoredCount() == 0, "the Morse log was not cleared");
	showScreen("Morse Log, cleared");
	key(KEY_RED, SHORT_PRESS);
	showScreen("back at Logs");
	CHECK((bigCount == 3) && (strstr(bigText[1], "Morse Log") != NULL), "not back on the Morse Log row");
	key(KEY_RED, SHORT_PRESS);
	CHECK(popped, "Red on the Logs screen did not leave the menu");

	// The logs are in flash: a restart must find what was there.
	audioLen = 0;
	genFiveTone("55555", fiveToneStandard()->toneFreq, 100);
	playAll();
	for (int i = 0; i < 400; i++) { simPass(false); }
	CHECK((callLogCount() == 1) && callLogHas(CALL_LOG_TYPE_5T, "55555"), "55555 (the repeat tone twice) not logged after the clear");

	// ------------------------------------------------------------------
	printf("11. Sending: the message, WhatsApp and e-mail pages, and what goes out on the air\n");
	{
		int keyUps, nacks;
		uint32_t t0;
		const char *got;

		CHECK(keyBeepsOverOwn == 0, "in the Logs screens, %d times a key beep would have replaced the screen's own beep", keyBeepsOverOwn);
		keyBeepsOverOwn = 0;
		keyBeepsInPacket = 0;

		resetRouteChoice();
		simAdcFeed = FEED_AUDIO;
		simCodecFeed = FEED_SILENT;
		modSpaceAmp = 8000.0;
		modNoise = 0.0;
		popped = false;
		aprsDecodeClear();
		audioLen = 0;
		modPacket("W7MSG", "APRS", NULL, ":KK7TST   :Are you there?{7");
		playAll();
		letAckGo();
		CHECK((aprsDecodeGetCount() == 1) && aprsDecodeIsMessageForMe(0), "set-up: the message to reply to was not received");

		memset(&ev, 0, sizeof(ev));
		ev.time = simMillis;
		menuDataGlobal.currentItemIndex = 0;
		menuAPRSLog(&ev, true);
		key(KEY_GREEN, SHORT_PRESS);
		showScreen("APRS Log: a message for this station at the top");
		key(KEY_GREEN, SHORT_PRESS);
		showScreen("the message opened");
		CHECK(gridHas("MESSAGE FOR YOU") && gridHas("Are you there?") && gridHas("P4:reply"), "the message page does not say how to answer");

		// --- The reply: one key, and it is addressed
		press(KEY_STAR);
		showScreen("P4 (or *): the reply, already addressed");
		CHECK(gridHas("SEND MESSAGE") && gridHas("0/60"), "the message page did not open");
		CHECK(gridHas(" To:W7MSG") && gridHas(">(message)"), "the reply is not addressed to the sender, with the keys starting in the text");
		CHECK(gridHas("Ent send  P4 WhatsApp"), "the bottom line does not say what the keys do");
		CHECK(keypadAlphaEnable, "the keypad's letters are not on");

		press('6');
		showScreen("6 once: m is shown, not yet taken");
		CHECK(gridHas(">m") && gridHas("0/60"), "the letter the key is on is not shown before it is taken");
		press('6');
		press('6');
		CHECK(gridHas(">o") && gridHas("0/60"), "the third press of 6 does not show o");
		typeText("k 73");
		showScreen("\"ok 73\" typed");
		CHECK(gridHas(">ok 73_") && gridHas("5/60"), "typing did not give \"ok 73\"");

		// --- Ent: the frame goes out
		keyUps = simKeyUps;
		simTxBits = 0;
		simTxBadBits = 0;
		beeps = 0;
		sendKey();
		showScreen("Ent");
		CHECK(gridHas("Sending..."), "the screen does not say the message is being sent");
		CHECK((simKeyUps == (keyUps + 1)) && trxIsTransmitting && trxTransmissionEnabled && simTim6Running && (simLedRed == 1), "the radio was not keyed");
		CHECK(simRegE0 == 0x89, "the microphone is not off for the packet (E0=%02X)", simRegE0);
		for (int i = 0; i < 200; i++) { simPass(false); }
		press(KEY_GREEN); // a second press while it is going out
		press('5');
		CHECK(simKeyUps == (keyUps + 1), "a key pressed during the packet started another");
		finishTransmission();
		showScreen("when the packet has gone");
		CHECK(gridHas("Sent - 1 in all"), "the screen does not say the message was sent");
		CHECK(gridHas("ok 73") && !gridHas("ok 73j"), "a key pressed during the packet was typed");
		CHECK(!trxIsTransmitting && !trxTransmissionEnabled && !simTim6Running && !simToneOn && (simLedRed == 0), "the radio did not go back to receive after the packet");
		CHECK(simRegE0 == 0x09, "codec register is %02X after the packet", simRegE0);
		CHECK(simWatchdogOn, "the watchdog was left off");
		CHECK(simTxBadBits == 0, "%d of %d bits went out with the radio not keyed, the tone off or the microphone on", simTxBadBits, simTxBits);
		CHECK((beeps == 1) && (nackBeeps == 0), "expected one beep, after the packet (%d beeps, %d of them the \"no\" beep)", beeps, nackBeeps);
		printf("  %d bits, %.2f seconds on the air\n", simTxBits, (simTxBits / 1200.0));
		CHECK((simTxBits > 500) && (simTxBits < 2048), "frame of %d bits", simTxBits);
		kbPending = 0; // the 5 pressed during the packet: the screen threw it away

		got = heard();
		printf("  on the air: %s > %s\n", heardFrom(), got);
		CHECK(strcmp(got, ":W7MSG    :ok 73{1") == 0, "on the air: '%s', expected ':W7MSG    :ok 73{1'", got);
		CHECK(strcmp(heardFrom(), "KK7TST") == 0, "sent as '%s', expected KK7TST", heardFrom());
		sendId = 2;

		// The text stays, so a message nobody answered can be sent again; the number moves on.
		expectOnAir(":W7MSG    :ok 73");
		CHECK(gridHas("Sent - 2 in all"), "the count of messages sent did not go up");

		// --- P1: the position after the text
		nacks = nackBeeps;
		button(BUTTON_SK2_SHORT_UP);
		CHECK(gridHas("No GPS fix to add") && gridHas("Position: no GPS fix") && (nackBeeps == (nacks + 1)), "P1 without a GPS fix does not say there is none");
		nonVolatileSettings.gps = GPS_MODE_ON;
		gpsData.Status = GPS_STATUS_HAS_FIX;
		gpsData.LatitudeHiRes = 47.4502;
		gpsData.LongitudeHiRes = -122.3088;
		press(KEY_UP);
		press(KEY_DOWN);
		CHECK(gridHas("P1 adds my position"), "with a GPS fix the page does not offer the position");
		button(BUTTON_SK2_SHORT_UP);
		showScreen("P1 with a GPS fix: the position will go after the text");
		CHECK(gridHas("Position added (P1)") && gridHas("5/48"), "P1 did not add the position, or the room for text did not shrink to 48");
		expectOnAir(":W7MSG    :ok 73 47.4502N 122.3088W");
		CHECK(simGpsInputOn, "the GPS input was left stopped after the packet");
		gpsData.LatitudeHiRes = -33.99996; // rounds up to the next whole degree; south and east
		gpsData.LongitudeHiRes = 151.2;
		expectOnAir(":W7MSG    :ok 73 34.0000S 151.2000E");
		gpsData.LatitudeHiRes = 47.4502;
		gpsData.LongitudeHiRes = -122.3088;
		button(BUTTON_SK2_SHORT_UP);
		CHECK(gridHas("P1 adds my position") && gridHas("5/60"), "P1 again did not take the position off");

		// --- When the radio must not transmit, it says why
		simChannelBusy = true;
		t0 = simMillis;
		expectRefusal("chan. busy");
		showScreen("Ent with somebody else on the frequency");
		CHECK(((simMillis - t0) >= 1900U) && ((simMillis - t0) <= 2200U), "waited %lums for the channel, expected two seconds", (unsigned long)(simMillis - t0));
		simChannelBusy = false;
		simMode = RADIO_MODE_DIGITAL;
		expectRefusal("FM only");
		simMode = RADIO_MODE_ANALOG;
		uiDataGlobal.Scan.active = true;
		expectRefusal("scanning");
		uiDataGlobal.Scan.active = false;
		simChannelRxOnly = true;
		expectRefusal("RX only");
		simChannelRxOnly = false;
		simChannel.txFreq = 0;
		expectRefusal("RX only");
		simChannel.txFreq = 15500000;
		nonVolatileSettings.txFreqLimited = BAND_LIMITS_ON_LEGACY_DEFAULT;
		expectRefusal("out of band");
		showScreen("Ent on a channel outside the amateur bands");
		simChannelOutOfBandOk = true; // the codeplug allows this channel
		expectOnAir(":W7MSG    :ok 73");
		simChannelOutOfBandOk = false;
		nonVolatileSettings.txFreqLimited = BAND_LIMITS_NONE;
		simChannel.txFreq = 14439000;
		simOwnCall = "";
		expectRefusal("no own call");
		simOwnCall = "KK7TST";
		trxTransmissionEnabled = true; // PTT is down
		expectRefusal("radio busy");
		trxTransmissionEnabled = false;
		nonVolatileSettings.gps = GPS_MODE_OFF;
		gpsData.Status = 0;

		// --- The channel clears while the radio waits, with the receive capture
		// still holding the codec: it has to let go before the radio is keyed.
		fmAudioTapSetSource(FM_TAP_SOURCE_CODEC);
		audioLen = 0;
		for (int i = 0; i < 50; i++) { simPass(true); }
		fmAudioTapGetStatus(&st);
		CHECK(st.running && (simRegE0 == 0x89), "set-up: the codec capture should be running (E0=%02X)", simRegE0);
		simChannelBusy = true;
		simBusyChecks = 10;
		t0 = simMillis;
		keyUps = simKeyUps;
		sendKey();
		CHECK(simKeyUps == (keyUps + 1), "the message was not sent once the channel cleared");
		CHECK(((simMillis - t0) >= 250U) && ((simMillis - t0) <= 400U), "keyed %lums after Ent, expected the 250ms the channel was busy and the 50ms settling time", (unsigned long)(simMillis - t0));
		fmAudioTapGetStatus(&st);
		CHECK(!st.running, "the capture is still running during the packet");
		finishTransmission();
		CHECK(simRegE0 == 0x09, "codec register is %02X after a packet sent with the capture running", simRegE0);
		fmAudioTapSetSource(FM_TAP_SOURCE_AUTO);
		got = heard();
		CHECK(strcmp(got, ":W7MSG    :ok 73{6") == 0, "on the air after waiting for the channel: '%s'", got);
		sendId = 7;

		// --- A callsign typed in
		hold(KEY_RED);
		showScreen("A held on the microphone: both fields wiped");
		CHECK(gridHas(">To:_") && gridHas(" (message)") && gridHas("0/60") && gridHas("Dash: 1 twice = -"), "A held did not wipe the page and go to the callsign");
		expectNote("Type a callsign first");
		typeText("kd7ycx.7"); // the full stop is the 1 key twice: in a callsign that is the dash
		showScreen("a callsign typed: lower case becomes upper, 1 twice is the dash");
		CHECK(gridHas(">To:KD7YCX-7_"), "typing the callsign did not give KD7YCX-7");
		nacks = nackBeeps;
		typeText("!");
		CHECK(gridHas(">To:KD7YCX-7_") && (nackBeeps == (nacks + 1)), "a character no callsign has was not refused");
		typeText("12");
		CHECK(gridHas(">To:KD7YCX-71") && !gridHas("KD7YCX-712") && (nackBeeps == (nacks + 2)), "a tenth character went into the callsign");
		press(KEY_RED);
		CHECK(gridHas(">To:KD7YCX-7_"), "Back did not delete one character");
		expectNote("Type a message first");
		press(KEY_DOWN);
		CHECK(gridHas(" To:KD7YCX-7") && gridHas(">(message)") && gridHas("Position: no GPS fix"), "Down did not go to the text");
		kbUseHash = true; // three letters from the same key, each taken with # instead of the wait
		typeText("cab");
		kbUseHash = false;
		CHECK(gridHas(">cab_") && !gridHas("#"), "c, a and b from the 2 key, taken with #, did not give \"cab\"");
		key(KEY_LEFT, (KEY_MOD_UP | KEY_MOD_PRESS)); // the knob, one click anticlockwise
		CHECK(gridHas(">To:KD7YCX-7_"), "the knob anticlockwise did not go to the callsign");
		key(KEY_RIGHT, (KEY_MOD_UP | KEY_MOD_PRESS));
		CHECK(gridHas(">cab_"), "the knob clockwise did not go to the text");
		nacks = nackBeeps;
		typeText("{");
		CHECK(gridHas(">cab_") && (nackBeeps == (nacks + 1)), "a brace, which would end the message early, was not refused");
		hold('5'); // a key held: one letter, when it is let go
		kbTimeout();
		CHECK(gridHas(">cabj_"), "a held key did not type its letter once");
		press(KEY_RED);
		expectOnAir(":KD7YCX-7 :cab");

		// --- As long as a message can be
		hold(KEY_RED);
		typeText("kk7xyz.15");
		press(KEY_DOWN);
		nacks = nackBeeps;
		typeText("the quick brown fox jumps over the lazy dog 0123456789 abcdefgh");
		showScreen("a message as long as it can be");
		CHECK(gridHas("60/60") && gridHas(">the quick brown fox ") && gridHas(" dog 0123456789 abcde"), "sixty characters do not fill the three lines");
		CHECK(nackBeeps == (nacks + 3), "the three characters past the sixtieth were not refused");
		expectOnAir(":KK7XYZ-15:the quick brown fox jumps over the lazy dog 0123456789 abcde");
		nonVolatileSettings.gps = GPS_MODE_ON;
		gpsData.Status = GPS_STATUS_HAS_FIX;
		button(BUTTON_SK2_SHORT_UP);
		CHECK(gridHas("Text too long: 48 max"), "the position was added to a text it does not fit after");
		for (int i = 0; i < 12; i++) { press(KEY_RED); }
		button(BUTTON_SK2_SHORT_UP);
		showScreen("48 characters and the position: the 67 an APRS message holds");
		CHECK(gridHas("48/48") && gridHas("Position added (P1)"), "the position was not added to a text of 48");
		expectOnAir(":KK7XYZ-15:the quick brown fox jumps over the lazy dog 0123 47.4502N 122.3088W");
		button(BUTTON_SK2_SHORT_UP);
		nonVolatileSettings.gps = GPS_MODE_OFF;
		gpsData.Status = 0;

		// --- With an APRS configuration in the codeplug: its SSID and path are
		// used. Sent to this radio's own address, so that what comes back is
		// what a station being written to would see. (Its own packet: not
		// acknowledged.)
		memset(&simAprsConfig, 0, sizeof(simAprsConfig));
		memcpy(simAprsConfig.name, "Mobile", 6);
		simAprsConfig.senderSSID = 9;
		memcpy(simAprsConfig.paths[0].name, "WIDE2", 5);
		simAprsConfig.paths[0].SSID = 2;
		simAprsConfigCount = 1;
		hold(KEY_RED);
		typeText("kk7tst-9");
		press(KEY_DOWN);
		typeText("test");
		expectOnAir(":KK7TST-9 :test");
		CHECK(strcmp(heardFrom(), "KK7TST-9") == 0, "sent as '%s', expected the configuration's SSID: KK7TST-9", heardFrom());
		CHECK((aprsDecodeGetCount() == 1) && aprsDecodeIsMessageForMe(0) && (strcmp(aprsDecodeGetMessageText(0), "test") == 0), "the station written to would not see it as a message for it");

		// The same with the configuration chosen by the channel. On such a
		// channel the main loop resets the keyboard while the packet goes out;
		// the keypad must still give letters afterwards.
		simChannel.aprsConfigIndex = 1;
		expectOnAir(":KK7TST-9 :test");
		CHECK(strcmp(heardFrom(), "KK7TST-9") == 0, "sent as '%s' on a channel with an APRS configuration, expected KK7TST-9", heardFrom());
		typeText("s");
		CHECK(gridHas(">tests_"), "after a packet on a channel with an APRS configuration the keypad no longer types letters");
		press(KEY_RED);
		simChannel.aprsConfigIndex = 0;
		simAprsConfigCount = 0;

		// --- Out, and back in on the message just "received"
		hold(KEY_RED);
		press(KEY_RED);
		showScreen("Back with nothing typed: the APRS log again");
		CHECK(gridHas("KK7TST-9") && !gridHas("SEND MESSAGE"), "Back with nothing typed did not return to the APRS log");
		CHECK(!keypadAlphaEnable, "the keypad's letters were left on outside the message pages");
		press(KEY_STAR);
		CHECK(gridHas(" To:KK7TST-9") && gridHas(">(message)"), "the reply to a station with an SSID is not addressed to it");
		press(KEY_RED); // nothing in the text: Back goes to what is still typed, it does not leave
		CHECK(gridHas(">To:KK7TST-9_"), "Back on an empty text did not go to the callsign");
		for (int i = 0; i < 8; i++) { press(KEY_RED); }
		CHECK(gridHas(">To:_"), "Back eight times did not empty the callsign");
		press(KEY_RED);
		CHECK(!gridHas("SEND MESSAGE") && !keypadAlphaEnable, "Back with both fields empty did not leave");

		// --- WhatsApp
		press(KEY_STAR);
		press(KEY_STAR);
		kbTimeout(); // the * key's own "letter" arrives a second later: it must not be typed
		showScreen("P4 again: WhatsApp");
		CHECK(gridHas("WHATSAPP") && gridHas(">No:_") && gridHas("0/49") && gridHas("Not US: 1 twice = +") && gridHas("Ent send  P4 E-mail"), "the WhatsApp page did not open on the number");
		CHECK(!keypadAlphaEnable, "the keypad's letters are on in the number");
		expectNote("Check the number");
		typeDigits("2065550123");
		CHECK(gridHas(">No:2065550123_"), "the digits did not go into the number");
		expectNote("Type a message first");
		press(KEY_DOWN);
		CHECK(keypadAlphaEnable && gridHas(" No:2065550123") && gridHas(">(message)") && !gridHas("Not US"), "Down did not go to the text");
		typeText("hi");
		showScreen("WhatsApp: a United States number as it is dialled, and a text");
		expectOnAir(":WTSAPP   :@+12065550123 hi");
		CHECK(gridHas("Sent - 1 in all"), "the WhatsApp page does not count its own messages");
		hold(KEY_RED);
		typeDigits("12065550123"); // the same number with its 1 in front
		press(KEY_DOWN);
		typeText("yo");
		expectOnAir(":WTSAPP   :@+12065550123 yo");
		hold(KEY_RED);
		typeDigits("11447911123456"); // 1 twice is the plus: a number outside the United States, in full
		showScreen("WhatsApp: 1 twice at the start is the plus sign");
		CHECK(gridHas(">No:+447911123456_"), "1 twice did not give the plus sign");
		press(KEY_DOWN);
		typeText("ok");
		expectOnAir(":WTSAPP   :@+447911123456 ok");
		{
			static const char * const wrong[] = { "555", "0205550123", "1205550123", "120655501234", "11123456" };

			for (unsigned int i = 0; i < (sizeof(wrong) / sizeof(wrong[0])); i++)
			{
				hold(KEY_RED);
				typeDigits(wrong[i]);
				expectNote("Check the number");
			}
		}
		hold(KEY_RED);
		nacks = nackBeeps;
		typeDigits("111234567890123456"); // the plus, fifteen digits, and one too many
		CHECK(gridHas(">No:+123456789012345") && !gridHas("+1234567890123456") && (nackBeeps == (nacks + 1)), "the number took more than a plus and fifteen digits");
		press(KEY_DOWN);
		typeText("the quick brown fox jumps over the lazy dog 0123456789");
		showScreen("WhatsApp: the longest number and the longest text");
		CHECK(gridHas("49/49"), "the WhatsApp text did not stop at 49");
		expectOnAir(":WTSAPP   :@+123456789012345 the quick brown fox jumps over the lazy dog 01234");

		// --- E-mail
		press(KEY_STAR);
		kbTimeout();
		showScreen("P4 again: e-mail");
		CHECK(gridHas("E-MAIL") && gridHas(">(e-mail address)") && gridHas(" (message)") && gridHas("0/50") && gridHas("Ent send  P4 Message"), "the e-mail page did not open on the address");
		expectNote("Check the address");
		typeText("ab");
		expectNote("Check the address");
		press(KEY_DOWN);
		typeText("abcdefghijklmnopqrstuvwxyz0123");
		CHECK(gridHas("30/50"), "thirty characters of text did not go in");
		press(KEY_UP);
		hold(KEY_RED);
		press(KEY_DOWN);
		typeText("abcdefghijklmnopqrstuvwxyz0123");
		press(KEY_UP);
		nacks = nackBeeps;
		typeText(" ");
		CHECK(nackBeeps == (nacks + 1), "a space, which would end the address early, was not refused");
		typeText("abcdefghijklmnopqrstuvwxy@abcdefghij.com");
		showScreen("e-mail: a forty character address leaves 26 for the text, and the text is cut to fit");
		CHECK(gridHas(">abcdefghijklmnopqrst") && gridHas(" uvwxy@abcdefghij.com") && gridHas("26/26"), "the long address did not cut the text to the room left");
		nacks = nackBeeps;
		typeText("x");
		CHECK(nackBeeps == (nacks + 1), "a forty-first character went into the address");
		expectOnAir(":EMAIL-2  :abcdefghijklmnopqrstuvwxy@abcdefghij.com abcdefghijklmnopqrstuvwxyz");
		hold(KEY_RED);
		typeText("a@b.co");
		press(KEY_DOWN);
		typeText("test");
		showScreen("e-mail: a short one");
		expectOnAir(":EMAIL-2  :a@b.co test");

		// --- Round to the message page again, and the number going from 99 back to 1
		press(KEY_STAR);
		kbTimeout();
		CHECK(gridHas("SEND MESSAGE") && gridHas(" To:KK7TST-9") && gridHas(">(message)"), "P4 on the e-mail page did not come round to the message page");
		hold(KEY_RED);
		typeText("w7abc");
		press(KEY_DOWN);
		typeText("id");
		while (sendId != 99)
		{
			sendKey();
			finishTransmission();
			sendId++;
		}
		expectOnAir(":W7ABC    :id");
		expectOnAir(":W7ABC    :id");
		CHECK(sendId == 2, "the message number did not go from 99 back to 1");

		// What was typed on the other pages is still there.
		press(KEY_STAR);
		kbTimeout();
		CHECK(gridHas("WHATSAPP") && gridHas(" No:+123456789012345") && gridHas(">the quick brown fox "), "the WhatsApp page lost what was typed, or did not open on its text");
		press(KEY_STAR);
		kbTimeout();
		CHECK(gridHas("E-MAIL") && gridHas(" a@b.co") && gridHas(">test_"), "the e-mail page lost what was typed");
		press(KEY_STAR);
		kbTimeout();

		hold(KEY_RED);
		press(KEY_RED);
		CHECK(!keypadAlphaEnable && !gridHas("SEND MESSAGE"), "did not leave the message page at the end");
		key(KEY_RED, SHORT_PRESS);
		key(KEY_RED, SHORT_PRESS);
		CHECK(popped, "Red on the Logs screen did not leave the menu");
		CHECK(simRegE0 == 0x09, "codec register is %02X at the end of the sending tests", simRegE0);
		CHECK(keyBeepsInPacket == 0, "%d key beeps would have sounded while a packet was going out, through the SPI link its tones are set through", keyBeepsInPacket);
		CHECK(keyBeepsOverOwn == 0, "%d times a key beep would have replaced the beep the message page had just started", keyBeepsOverOwn);
		aprsDecodeClear();
	}

	// ------------------------------------------------------------------
	printf("12. The APRS link over USB: KISS frames for the companion and for other programs\n");
	{
		static const uint8_t radioInfoRead[8] = { 'R', 9, 0, 0, 0, 0, 0, 0 };
		static const uint8_t cpsHello[2] = { 'C', 0 };
		static const uint8_t cpsPing[2] = { 'C', 254 };
		static const uint8_t cpsDone[2] = { 'C', 7 };
		uint8_t f[600];
		uint8_t k[1200];
		char want[300];
		char big[400];
		int len, n, keyUps, start, failuresBefore = failures;
		uint32_t t0, toPc, fromPc, lost, lost0, toPc0;
		const char *txt;
		const char *answer;
		const char *got;

		// The PC has opened the port and the USB stack is set up.
		hUsbDeviceFS.ep_out[0].maxpacket = 64;
		hUsbDeviceFS.pClassData = &simCdc;
		USBD_Interface_fops_FS.Init();
		simChannelBusy = false;
		simMode = RADIO_MODE_ANALOG;
		simOwnCall = "KK7TST";
		simAprsConfigCount = 0;
		pcForget();

		// --- With the link off, nothing goes either way
		CHECK(strcmp(aprsKissStateName(), "off") == 0, "the link is '%s' before anything asked for it", aprsKissStateName());
		airPacket("W7ABC-9", "APRS", NULL, "!4736.36N/12219.92W>link off");
		CHECK(aprsDecodeGetCount() == 1, "set-up: the packet was not decoded");
		CHECK(pcAwaitPackets(50) == 0, "with the link off, a decoded packet went to the PC");
		keyUps = simKeyUps;
		pcSendFrame("KK7TST", "APOG77", NULL, ":W7ABC    :link off{1");
		CHECK((pcAwaitText(3000)[0] == 0) && (simKeyUps == keyUps), "with the link off, a frame from the PC was transmitted or answered");
		CHECK(simCpsRequests == 0, "a KISS frame reached the CPS code");

		// --- How the companion recognises the radio: the CPS's radio-information read
		start = simPcInLen;
		usbFromPc(radioInfoRead, 8, 64, false);
		for (int i = 0; i < 5; i++) { simPass(false); }
		CHECK(pcGotRadioInfo(start) && (simPcInLen == (start + 49)), "the radio-information read was not answered with 49 bytes saying MD-9600");
		pcForget();

		// --- HELLO opens the link and is answered with INFO
		pcSay("HELLO v=1");
		txt = pcAwaitText(50);
		snprintf(want, sizeof(want), "INFO v=%d fw=%s call=KK7TST ssid=0 path=WIDE1-1,WIDE2-1 freq=144390000 mode=FM bw=25 heard=", APRS_KISS_LINK_VERSION, EDITION_VERSION);
		CHECK(strncmp(txt, want, strlen(want)) == 0, "HELLO was answered '%s'", txt);
		CHECK(strstr(txt, " lost=0 ") != NULL, "INFO does not have lost=0: '%s'", txt);
		printf("  HELLO > %s\n", txt);
		CHECK(strcmp(aprsKissStateName(), "PC") == 0, "the link is '%s' after HELLO, expected PC", aprsKissStateName());

		// --- What the decoders took down before anyone was on the link (sections 9 and 10) comes now, the oldest first
		{
			static const char * const codes[] = { " text=147*0# ", " text=9D25538A ", " text=CQ_CQ_DE_KK7TST ", " text=TEST " };
			unsigned int next = 0;
			unsigned long ageBefore = 0xFFFFFFFFUL;

			while ((txt = pcAwaitText(50))[0] != 0)
			{
				unsigned long age = 0;
				const char *a = strstr(txt, " age=");

				printf("  waiting > %s\n", txt);
				CHECK((strncmp(txt, "CODE kind=", 10) == 0) && (a != NULL) && (sscanf(a, " age=%lu", &age) == 1), "not a CODE: '%s'", txt);
				CHECK((age <= ageBefore) && (age > 0), "out of order: '%s'", txt);
				ageBefore = age;
				if ((next < 4) && (strstr(txt, codes[next]) != NULL)) { next++; }
			}
			CHECK(next == 4, "%u of the 4 codes that waited came to the PC", next);
			CHECK(heardCodesPeek() == NULL, "a code still waits after all have gone");
		}

		// --- A packet heard goes to the PC exactly as it was on the air, escapes and all
		airPacket("W7ABC-9", "APRS", "WIDE1-1", "!4736.36N/12219.92W>\xC0 and \xDB inside");
		CHECK(pcAwaitPackets(50) == 1, "the packet heard did not go to the PC once");
		len = axFrame(f, "W7ABC-9", "APRS", "WIDE1-1", "!4736.36N/12219.92W>\xC0 and \xDB inside");
		CHECK((pcLastPacketLen == len) && (memcmp(pcLastPacket, f, (size_t) len) == 0), "the PC was passed a different frame from the one on the air");
		CHECK(strcmp(pcLastPacketSig, "SIG s=-121") == 0, "the packet came with '%s', expected SIG s=-121", pcLastPacketSig);

		// --- Its strength is the strongest reading while it was on the air: not
		// a stronger station's just before it, nor what comes after
		audioLen = 0;
		modPacket("W7ABC-9", "APRS", "WIDE1-1", "!4736.36N/12219.92W>signal");
		playPos = 0;
		simRssiDbm = -60;
		for (int i = 0; i < 300; i++) { simPass(false); }
		simRssiDbm = -97;
		while (playPos < audioLen) { simPass(true); }
		simRssiDbm = -50;
		for (int i = 0; i < 300; i++) { simPass(false); }
		simRssiDbm = -121;
		CHECK(pcAwaitPackets(50) == 1, "the packet for the strength did not go to the PC once");
		CHECK(strcmp(pcLastPacketSig, "SIG s=-97") == 0, "the packet came with '%s', expected SIG s=-97", pcLastPacketSig);
		printf("  packet > %s\n", pcLastPacketSig);
		n = kissEncode(k, 0x00, f, len);
		CHECK(pcStreamHas(k, n), "the frame did not reach the PC escaped as KISS requires (C0 as DB DC, DB as DB DD)");

		// --- Connected packet (Winlink, BBSs): frames that are not APRS reach the PC
		// whole, a SABM's 15 bytes included, and stay out of the APRS log, unbeeped;
		// and the PC's SABM and an I frame of Winlink Express's 128 bytes go on the air
		{
			static char iText[129];
			int logged = aprsDecodeGetCount();
			int beepsBefore = beeps;

			for (int i = 0; i < 128; i++) { iText[i] = (char)('A' + (i % 26)); }
			iText[128] = 0;

			audioLen = 0;
			modFrame("W7ABC-9", "KK7TST", NULL, 0x3F, -1, ""); // SABM, poll bit set
			playAll();
			CHECK(pcAwaitPackets(50) == 1, "a SABM heard did not go to the PC once");
			n = putCall(f, "KK7TST", false);
			n += putCall(f + n, "W7ABC-9", true);
			f[n++] = 0x3F;
			CHECK((pcLastPacketLen == n) && (memcmp(pcLastPacket, f, (size_t) n) == 0), "the PC was passed %d bytes for a SABM of %d", pcLastPacketLen, n);

			audioLen = 0;
			modFrame("W7ABC-9", "KK7TST", NULL, 0x00, 0xF0, iText); // I frame, N(S) = N(R) = 0
			playAll();
			CHECK(pcAwaitPackets(50) == 1, "an I frame heard did not go to the PC once");
			n = putCall(f, "KK7TST", false);
			n += putCall(f + n, "W7ABC-9", true);
			f[n++] = 0x00;
			f[n++] = 0xF0;
			memcpy(f + n, iText, 128);
			n += 128;
			CHECK((pcLastPacketLen == n) && (memcmp(pcLastPacket, f, (size_t) n) == 0), "the PC was passed %d bytes for an I frame of %d", pcLastPacketLen, n);
			CHECK(aprsDecodeGetCount() == logged, "frames that are not APRS went into the APRS log (%d entries, was %d)", aprsDecodeGetCount(), logged);
			CHECK(beeps == beepsBefore, "frames that are not APRS beeped %d times", (beeps - beepsBefore));

			n = putCall(f, "W7ABC-9", false);
			n += putCall(f + n, "KK7TST", true);
			f[n++] = 0x3F;
			got = pcTransmitRaw(k, kissEncode(k, 0x00, f, n), 64, &answer);
			CHECK(strcmp(answer, "TX ok") == 0, "the PC's SABM was answered '%s'", answer);
			CHECK((pcLastPacketLen == n) && (memcmp(pcLastPacket, f, (size_t) n) == 0), "the PC's SABM did not come off the air as sent (%d bytes)", pcLastPacketLen);

			n = putCall(f, "W7ABC-9", false);
			n += putCall(f + n, "KK7TST", true);
			f[n++] = 0x22; // I frame, N(S) = 1, N(R) = 1
			f[n++] = 0xF0;
			memcpy(f + n, iText, 128);
			n += 128;
			got = pcTransmitRaw(k, kissEncode(k, 0x00, f, n), 64, &answer);
			CHECK(strcmp(answer, "TX ok") == 0, "the PC's I frame of 128 bytes was answered '%s'", answer);
			CHECK((pcLastPacketLen == n) && (memcmp(pcLastPacket, f, (size_t) n) == 0), "the PC's I frame did not come off the air as sent (%d bytes)", pcLastPacketLen);
			printf("  connected packet: SABM and a 128-byte I frame both ways\n");
		}

		// --- A frame from the PC goes on the air, and the companion is told
		got = pcTransmit("KK7TST-9", "APOG77", "WIDE1-1", ":W7ABC    :from the PC, long enough to need two USB packets{A1", &answer);
		CHECK(strcmp(answer, "TX ok") == 0, "the companion was told '%s' for a frame that should have gone", answer);
		CHECK(strcmp(got, ":W7ABC    :from the PC, long enough to need two USB packets{A1") == 0, "on the air: '%s'", got);
		CHECK(strcmp(heardFrom(), "KK7TST-9") == 0, "on the air from '%s', expected KK7TST-9", heardFrom());
		len = axFrame(f, "KK7TST-9", "APOG77", "WIDE1-1", ":W7ABC    :from the PC, long enough to need two USB packets{A1");
		CHECK((pcLastPacketLen == len) && (memcmp(pcLastPacket, f, (size_t) len) == 0), "what came off the air is not the frame the PC sent");
		printf("  from the PC > %s > on the air: %s > %s\n", answer, heardFrom(), got);

		// --- The same, cut anywhere: one byte to a USB packet with the main loop running
		// between, escapes split across packets, and no own callsign set in the radio
		simOwnCall = "";
		len = axFrame(f, "KK7TST-9", "APOG77", NULL, ":W7ABC    :one byte at a time \xC0\xDB{A2");
		n = kissEncode(k, 0x00, f, len);
		got = pcTransmitRaw(k, n, 1, &answer);
		CHECK(strcmp(answer, "TX ok") == 0, "a frame that came one byte at a time was answered '%s'", answer);
		CHECK((pcLastPacketLen == len) && (memcmp(pcLastPacket, f, (size_t) len) == 0), "a frame that came one byte at a time did not go out as sent");
		simOwnCall = "KK7TST";

		// --- CPS requests straight before and straight after a frame, with no pass of
		// the main loop in between, are still answered
		start = simPcInLen;
		usbFromPc(radioInfoRead, 8, 64, false);
		n = kissEncode(k, 0x00, f, axFrame(f, "KK7TST-9", "APOG77", NULL, ":W7ABC    :between two requests, again longer than one USB packet{A3"));
		usbFromPc(k, n, 64, false);
		for (int i = 0; i < 5; i++) { simPass(false); }
		CHECK(pcGotRadioInfo(start), "a CPS request straight before a KISS frame was not answered");
		pcRead = (start + 49);
		audioLen = 0;
		genSilence(50);
		txt = pcAwaitTx(5000);
		CHECK(strcmp(txt, "TX ok") == 0, "the frame after a CPS request was answered '%s'", txt);
		audioLen = 0;
		genSilence(50);
		n = kissEncode(k, 0x00, f, axFrame(f, "KK7TST-9", "APOG77", NULL, ":W7ABC    :and one straight before a request{A4"));
		usbFromPc(k, n, 64, false);
		start = simPcInLen;
		usbFromPc(radioInfoRead, 8, 64, false);
		for (int i = 0; i < 3; i++) { simPass(false); }
		CHECK(pcGotRadioInfo(start), "a CPS request straight after a KISS frame was not answered");
		pcRead = (start + 49);
		txt = pcAwaitTx(5000);
		CHECK(strcmp(txt, "TX ok") == 0, "the frame before a CPS request was answered '%s'", txt);
		CHECK(strcmp(heard(), ":W7ABC    :and one straight before a request{A4") == 0, "the frame before a CPS request did not go out as sent");
		pcAwaitPackets(20);

		// --- A frame left unfinished is thrown away after a second, and does not
		// swallow the CPS's next request
		{
			static const uint8_t part[3] = { 0xC0, 0x00, 0x82 };

			usbFromPc(part, 3, 64, false);
			for (int i = 0; i < 1100; i++) { simPass(false); }
			start = simPcInLen;
			usbFromPc(radioInfoRead, 8, 64, false);
			for (int i = 0; i < 3; i++) { simPass(false); }
			CHECK(pcGotRadioInfo(start), "a KISS frame left unfinished swallowed the next CPS request");
			pcForget();
		}

		// --- Refused, and the companion is told why; nothing keyed
		pcSay("HELLO v=1");
		pcAwaitText(50);
		keyUps = simKeyUps;
		simMode = RADIO_MODE_DIGITAL;
		pcSendFrame("KK7TST-9", "APOG77", NULL, ":W7ABC    :x{B1");
		txt = pcAwaitTx(3000);
		CHECK(strcmp(txt, "TX no FM only") == 0, "on a DMR channel the companion was told '%s'", txt);
		for (int i = 0; i < 1100; i++) { simPass(false); }
		pcAwaitTx(10);
		CHECK(strstr(pcLastInfo, " mode=DMR ") != NULL, "no INFO saying mode=DMR after the radio went to a DMR channel (last: '%s')", pcLastInfo);
		simMode = RADIO_MODE_ANALOG;
		uiDataGlobal.Scan.active = true;
		pcSendFrame("KK7TST-9", "APOG77", NULL, ":W7ABC    :x{B2");
		txt = pcAwaitTx(3000);
		CHECK(strcmp(txt, "TX no scanning") == 0, "while scanning the companion was told '%s'", txt);
		uiDataGlobal.Scan.active = false;
		simChannelRxOnly = true;
		pcSendFrame("KK7TST-9", "APOG77", NULL, ":W7ABC    :x{B3");
		txt = pcAwaitTx(3000);
		CHECK(strcmp(txt, "TX no RX only") == 0, "on a receive-only channel the companion was told '%s'", txt);
		simChannelRxOnly = false;
		simChannel.txFreq = 15500000;
		nonVolatileSettings.txFreqLimited = BAND_LIMITS_ON_LEGACY_DEFAULT;
		pcSendFrame("KK7TST-9", "APOG77", NULL, ":W7ABC    :x{B4");
		txt = pcAwaitTx(3000);
		CHECK(strcmp(txt, "TX no out of band") == 0, "out of band the companion was told '%s'", txt);
		nonVolatileSettings.txFreqLimited = BAND_LIMITS_NONE;
		simChannel.txFreq = 14439000;

		memset(big, 'x', sizeof(big));
		memcpy(big, ":W7ABC    :", 11);
		big[230] = 0; // fits the queue, not the transmitter's buffer
		pcSendFrame("KK7TST-9", "APOG77", "WIDE1-1", big);
		txt = pcAwaitTx(3000);
		CHECK(strcmp(txt, "TX no too long") == 0, "a frame too long for the transmitter was answered '%s'", txt);
		big[230] = 'x';
		big[300] = 0; // longer than any frame the radio takes
		pcSendFrame("KK7TST-9", "APOG77", "WIDE1-1", big);
		txt = pcAwaitTx(3000);
		CHECK(strcmp(txt, "TX no too long") == 0, "a frame longer than the radio takes was answered '%s'", txt);
		{
			static const uint8_t shortFrame[10] = { 0x82, 0xA0, 0x9E, 0x8E, 0x6E, 0x6E, 0x60, 0x03, 0xF0, 'x' };

			pcSendKiss(0x00, shortFrame, sizeof(shortFrame));
			txt = pcAwaitTx(3000);
			CHECK(strcmp(txt, "TX no bad frame") == 0, "a frame with one address was answered '%s'", txt);
		}
		CHECK(simKeyUps == keyUps, "a refused frame keyed the radio");

		// --- A busy channel: no keying, the main loop never held up, and after 30
		// seconds the companion is told
		pcSay("HELLO v=1");
		pcAwaitText(50);
		simChannelBusy = true;
		keyUps = simKeyUps;
		t0 = simMillis;
		pcSendFrame("KK7TST-9", "APOG77", NULL, ":W7ABC    :busy{C1");
		txt = pcAwaitTx(31000);
		CHECK(strcmp(txt, "TX no chan. busy") == 0, "on a channel busy for 30 seconds the companion was told '%s'", txt);
		CHECK(((simMillis - t0) >= 30000U) && ((simMillis - t0) <= 30200U), "gave up after %lums, expected 30 seconds", (unsigned long)(simMillis - t0));
		CHECK(simKeyUps == keyUps, "the radio was keyed on a busy channel");
		// one pass of the main loop is one millisecond of the simulation, unless something blocks
		{
			uint32_t m = simMillis;

			for (int i = 0; i < 1000; i++) { simPass(false); }
			CHECK((simMillis - m) == 1000U, "the main loop was held up %lums while the link waited", (unsigned long)((simMillis - m) - 1000U));
		}

		// The channel clears, and the frame goes out then
		audioLen = 0;
		genSilence(50);
		pcSendFrame("KK7TST-9", "APOG77", NULL, ":W7ABC    :after the busy spell{C2");
		for (int i = 0; i < 3000; i++) { simPass(false); }
		CHECK(simKeyUps == keyUps, "the radio was keyed on a busy channel");
		pcSay("HELLO v=1"); // every 10 seconds, as the companion does: the 30 s spell has used most of the session's 35
		simChannelBusy = false;
		txt = pcAwaitTx(5000);
		CHECK(strcmp(txt, "TX ok") == 0, "after the channel cleared the companion was told '%s'", txt);
		CHECK(strcmp(heard(), ":W7ABC    :after the busy spell{C2") == 0, "the frame did not go out once the channel cleared");
		pcAwaitPackets(20);

		// The radio's own transmission (PTT held) is waited out the same way. (A
		// HELLO first: the companion repeats it every ten seconds, and the last
		// one was before the 30 seconds of busy channel.)
		pcSay("HELLO v=1");
		pcAwaitText(50);
		trxTransmissionEnabled = true;
		keyUps = simKeyUps;
		audioLen = 0;
		genSilence(50);
		pcSendFrame("KK7TST-9", "APOG77", NULL, ":W7ABC    :after PTT{C3");
		for (int i = 0; i < 2000; i++) { simPass(false); }
		CHECK(simKeyUps == keyUps, "the frame was sent while PTT was held");
		trxTransmissionEnabled = false;
		txt = pcAwaitTx(5000);
		CHECK((strcmp(txt, "TX ok") == 0) && (strcmp(heard(), ":W7ABC    :after PTT{C3") == 0), "after PTT was let go the frame did not go out (told '%s')", txt);
		pcAwaitPackets(20);

		// --- INFO again when the channel changes
		pcSay("HELLO v=1");
		pcAwaitText(50);
		simChannel.rxFreq = 14505000;
		txt = pcAwaitText(1500);
		CHECK(strstr(txt, " freq=145050000 ") != NULL, "no INFO with the new frequency after a channel change (got '%s')", txt);
		simChannel.rxFreq = 14439000;
		pcAwaitText(1500);

		// --- The PC is not reading: nothing is held up, packets are dropped and counted
		aprsKissGetCounts(&toPc0, &fromPc, &lost0);
		simPcReading = false;
		t0 = simMillis;
		for (int p = 0; p < 3; p++)
		{
			airPacket("W7ABC-9", "APRS", NULL, "!4736.36N/12219.92W>nobody reading");
		}
		aprsKissGetCounts(&toPc, &fromPc, &lost);
		// One transfer stays in the cable until somebody reads. It is the first
		// thing sent after the PC stopped: a packet, or a STAT that was due first.
		CHECK((((toPc - toPc0) + (lost - lost0)) == 3) && ((toPc - toPc0) <= 1), "with the PC not reading: %lu more sent, %lu more lost; expected 3 in all, 1 at most sent (still in the cable)",
				(unsigned long)(toPc - toPc0), (unsigned long)(lost - lost0));
		simPcReading = true;
		pcForget();
		airPacket("W7ABC-9", "APRS", NULL, "!4736.36N/12219.92W>reading again");
		CHECK(pcAwaitPackets(50) >= 1, "once the PC read again, packets did not reach it");
		pcForget();

		// --- The CPS: C 0 ends the companion's session; nothing unasked goes to the
		// port until a program says HELLO again
		pcSay("HELLO v=1");
		pcAwaitText(50);
		usbFromPc(cpsHello, 2, 64, false);
		for (int i = 0; i < 5; i++) { simPass(false); }
		pcForget();
		CHECK(strcmp(aprsKissStateName(), "CPS") == 0, "after the CPS's C 0 the link is '%s'", aprsKissStateName());
		airPacket("W7ABC-9", "APRS", NULL, "!4736.36N/12219.92W>during the CPS");
		CHECK(pcAwaitPackets(50) == 0, "a packet went to the port while the CPS had it");
		usbFromPc(cpsDone, 2, 64, false);
		for (int i = 0; i < 5; i++) { simPass(false); }
		pcForget();
		CHECK(strcmp(aprsKissStateName(), "off") == 0, "after the CPS's C 7 the link is '%s', expected off until a new HELLO", aprsKissStateName());
		pcSay("HELLO v=1");
		CHECK(strncmp(pcAwaitText(50), "INFO ", 5) == 0, "HELLO after the CPS was not answered");

		// --- The session ends when HELLO stops coming
		for (int i = 0; i < 35100; i++) { simPass(false); }
		CHECK(strcmp(aprsKissStateName(), "off") == 0, "35 seconds after the last HELLO the link is '%s'", aprsKissStateName());
		pcForget();

		// --- The USB KISS setting, for other programs: packets both ways, nothing else
		nonVolatileSettings.bitfieldOptions |= BIT_USB_KISS;
		CHECK(strcmp(aprsKissStateName(), "on") == 0, "with USB KISS on the link is '%s'", aprsKissStateName());
		airPacket("W7ABC-9", "APRS", NULL, "!4736.36N/12219.92W>setting on");
		CHECK(pcAwaitPackets(50) == 1, "with USB KISS on, a packet heard did not go to the PC");
		CHECK(pcLastPacketSig[0] == 0, "with USB KISS on and no companion, a packet came with '%s'", pcLastPacketSig);
		keyUps = simKeyUps;
		audioLen = 0;
		genSilence(50);
		pcSendFrame("KK7TST-9", "APOG77", NULL, ":W7ABC    :from another program{D1");
		txt = pcAwaitText(5000);
		CHECK((txt[0] == 0) && (simKeyUps == (keyUps + 1)), "with USB KISS on, a frame from the PC was not sent, or the program was sent '%s'", txt);
		CHECK(strcmp(heard(), ":W7ABC    :from another program{D1") == 0, "the frame from another program did not go out as sent");
		pcAwaitPackets(20);
		usbFromPc(cpsPing, 2, 64, false);
		for (int i = 0; i < 5; i++) { simPass(false); }
		pcForget();
		CHECK(strcmp(aprsKissStateName(), "CPS") == 0, "after the CPS's C 254 the setting's link is '%s'", aprsKissStateName());
		airPacket("W7ABC-9", "APRS", NULL, "!4736.36N/12219.92W>paused");
		CHECK(pcAwaitPackets(50) == 0, "a packet went to the port while the CPS had it");
		usbFromPc(cpsDone, 2, 64, false);
		for (int i = 0; i < 5; i++) { simPass(false); }
		pcForget();
		CHECK(strcmp(aprsKissStateName(), "on") == 0, "after C 7 the setting's link is '%s'", aprsKissStateName());
		usbFromPc(cpsHello, 2, 64, false);
		for (int i = 0; i < 9000; i++) { simPass(false); }
		CHECK(strcmp(aprsKissStateName(), "CPS") == 0, "the link came back while the CPS was still busy");
		for (int i = 0; i < 1100; i++) { simPass(false); }
		CHECK(strcmp(aprsKissStateName(), "on") == 0, "ten seconds after the CPS's last request, without its C 7, the link is '%s'", aprsKissStateName());
		pcForget();

		// --- Hotspot mode has the port
		settingsUsbMode = USB_MODE_HOTSPOT;
		CHECK(!aprsKissLinkIsOn() && (strcmp(aprsKissStateName(), "HS") == 0), "in hotspot mode the link is '%s'", aprsKissStateName());
		airPacket("W7ABC-9", "APRS", NULL, "!4736.36N/12219.92W>hotspot");
		CHECK(pcAwaitPackets(50) == 0, "a packet went to the port in hotspot mode");
		settingsUsbMode = USB_MODE_CPS;
		nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;
		CHECK(strcmp(aprsKissStateName(), "off") == 0, "the link is '%s' at the end", aprsKissStateName());

		aprsKissGetCounts(&toPc, &fromPc, &lost);
		printf("  counts: %lu packets to the PC, %lu from it put on the air, %lu lost\n", (unsigned long) toPc, (unsigned long) fromPc, (unsigned long) lost);
		CHECK(simRegE0 == 0x09, "codec register is %02X at the end of the link tests", simRegE0);
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
		aprsDecodeClear();
	}

	printf("13. Zones and channels for the companion: ZONES, CHANNELS, SELECT, and what INFO says about them\n");
	{
		static const char *localZone[] =
		{
			"CHANNEL zone=0 n=1 ch=1 rx=144390000 tx=144390000 mode=FM bw=25 aprs=1 rxonly=0 skip=0 pw=radio rxtone=0 txtone=0 name=APRS",
			"CHANNEL zone=0 n=2 ch=2 rx=146520000 tx=146520000 mode=FM bw=25 aprs=0 rxonly=0 skip=0 pw=radio rxtone=0 txtone=0 name=Simplex 52",
			"CHANNEL zone=0 n=3 ch=3 rx=147180000 tx=147780000 mode=FM bw=12.5 aprs=0 rxonly=0 skip=0 pw=25000 rxtone=1000 txtone=1000 name=W7MOT Rptr",
			"CHANNEL zone=0 n=4 ch=4 rx=447500000 tx=442500000 mode=DMR aprs=0 rxonly=0 skip=0 pw=+W- cc=1 ts=2 tg=3100 list=2 name=BM Phoenix",
			"CHANNEL zone=0 n=5 ch=40 rx=144520000 tx=144520000 mode=FM bw=25 aprs=0 rxonly=0 skip=0 pw=radio rxtone=0 txtone=0 name=Name of sixteen!",
			"CHANNELS done zone=0 n=5"
		};
		static const int allNumbers[] = { 1, 2, 3, 4, 7, 12, 40 };
		int failuresBefore = failures;
		int n, keyUps, packets;
		const char *txt;
		char want[300];

		settingsUsbMode = USB_MODE_CPS;
		nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;
		simChannelBusy = false;
		simPcReading = true;
		simMode = RADIO_MODE_ANALOG;
		simChannel.rxFreq = simChannel.txFreq = 14439000;
		simChannel.aprsConfigIndex = 0;
		simOwnCall = "KK7TST";
		nonVolatileSettings.locationLat = SETTINGS_UNITIALISED_LOCATION_LAT;
		for (int i = 0; i < 36000; i++) { simPass(false); } // any HELLO session from before has ended
		pcForget();

		// --- Only the companion, during its session, is answered. (The radio keeps one
		// message from the companion at a time: a second that comes before the main
		// loop has taken the first is lost, so the companion waits between them.)
		pcSay("ZONES");
		for (int i = 0; i < 20; i++) { simPass(false); }
		pcSay("SELECT zone=1 ch=7");
		CHECK((pcAwaitText(500)[0] == 0) && (simSelects == 0), "without HELLO, ZONES or SELECT was answered or acted on");

		// --- INFO says where the radio is, and its name goes last
		pcSay("HELLO v=2");
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " v=29 ") != NULL, "INFO is not version 29: '%s'", txt);
		CHECK(strstr(txt, " zone=0 ch=1 num=1 sq=10 au=0 name=APRS") != NULL, "INFO does not end zone=0 ch=1 num=1 sq=10 au=0 name=APRS: '%s'", txt);
		CHECK(strstr(txt, " lat=") == NULL, "INFO has a location the radio does not have: '%s'", txt);
		printf("  HELLO > %s\n", txt);
		nonVolatileSettings.locationLat = doubleToFixed32(33.4484);
		nonVolatileSettings.locationLon = doubleToFixed32(-112.074);
		pcSay("HELLO v=2");
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " lat=33.448400 lon=-112.074000 name=APRS") != NULL, "INFO's location: '%s'", txt);
		nonVolatileSettings.locationLat = doubleToFixed32(-0.5);
		nonVolatileSettings.locationLon = doubleToFixed32(179.9999999);
		pcSay("HELLO v=2");
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " lat=-0.500000 lon=180.000000 ") != NULL, "INFO's location south of the equator, near 180: '%s'", txt);
		nonVolatileSettings.locationLat = doubleToFixed32(33.6522); // as typed on the radio: north Phoenix, not Maricopa
		nonVolatileSettings.locationLon = doubleToFixed32(-112.0981);
		pcSay("HELLO v=2");
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " lat=33.652200 lon=-112.098100 ") != NULL, "INFO's location, as the radio keeps it: '%s'", txt);
		nonVolatileSettings.locationLat = doubleToFixed32(33.4484);
		nonVolatileSettings.locationLon = doubleToFixed32(-112.074);

		// --- The zones, the All Channels zone last
		pcSay("ZONES");
		n = pcCollect("ZONES done", 2000);
		CHECK(n == 5, "ZONES was answered with %d lines, expected 5", n);
		if (n == 5)
		{
			CHECK(strcmp(pcLines[0], "ZONE n=0 name=Local") == 0, "first zone: '%s'", pcLines[0]);
			CHECK(strcmp(pcLines[1], "ZONE n=1 name=Weather & Sat") == 0, "second zone: '%s'", pcLines[1]);
			CHECK(strcmp(pcLines[3], "ZONE n=3 name=All Channels") == 0, "last zone: '%s'", pcLines[3]);
			CHECK(strcmp(pcLines[4], "ZONES done n=4") == 0, "the end of the zones: '%s'", pcLines[4]);
		}

		// --- The channels of a zone, of an empty one, of All Channels, of none
		pcSay("CHANNELS zone=0");
		n = pcCollect("CHANNELS done", 2000);
		CHECK(n == 6, "CHANNELS zone=0 was answered with %d lines, expected 6", n);
		for (int i = 0; (i < n) && (i < 6); i++)
		{
			CHECK(strcmp(pcLines[i], localZone[i]) == 0, "line %d: '%s', expected '%s'", i, pcLines[i], localZone[i]);
		}
		pcSay("CHANNELS zone=2");
		n = pcCollect("CHANNELS done", 1000);
		CHECK((n == 1) && (strcmp(pcLines[0], "CHANNELS done zone=2 n=0") == 0), "an empty zone: %d lines, '%s'", n, pcLines[0]);
		pcSay("CHANNELS zone=3");
		n = pcCollect("CHANNELS done", 2000);
		CHECK(n == 8, "All Channels was answered with %d lines, expected 8", n);
		for (int i = 0; (i < 7) && (i < n); i++)
		{
			snprintf(want, sizeof(want), "CHANNEL zone=3 n=%d ch=%d ", (i + 1), allNumbers[i]);
			CHECK(strncmp(pcLines[i], want, strlen(want)) == 0, "All Channels, line %d: '%s'", i, pcLines[i]);
		}
		pcSay("CHANNELS zone=9");
		n = pcCollect("CHANNELS done", 1000);
		CHECK((n == 1) && (strcmp(pcLines[0], "CHANNELS done zone=9 n=0") == 0), "a zone there is not: %d lines, '%s'", n, pcLines[0]);
		pcSay("CHANNELS");
		n = pcCollect("CHANNELS done", 1000);
		CHECK((n == 1) && (strcmp(pcLines[0], "CHANNELS done zone=-1 n=0") == 0), "CHANNELS without a zone: %d lines, '%s'", n, pcLines[0]);

		// --- A packet heard while a list goes out reaches the PC as well, and the list is whole
		pcSay("CHANNELS zone=3");
		packets = pcPackets;
		airPacket("W7ABC-9", "APRS", NULL, "!4736.36N/12219.92W>during a list");
		n = pcCollect("CHANNELS done", 2000);
		pcAwaitPackets(50);
		CHECK((n == 8) && ((pcPackets - packets) == 1), "a list with a packet heard: %d lines, %d packets", n, (pcPackets - packets));

		// --- A list the PC does not collect is given up, not sent with a gap. The first
		// line went into the USB stack's buffer before the PC stopped reading.
		simPcReading = false;
		pcSay("CHANNELS zone=0");
		for (int i = 0; i < 250; i++) { simPass(false); }
		simPcReading = true;
		n = pcCollect("CHANNELS done", 1000);
		CHECK((n == 1) && (strcmp(pcLines[0], localZone[0]) == 0), "a list the PC stopped reading carried on: %d lines, the last '%s'", n, pcLines[(n > 0) ? (n - 1) : 0]);

		// --- SELECT changes channel, and INFO follows with the new one
		pcSay("SELECT zone=1 ch=7");
		n = pcCollect("SELECT", 1000);
		CHECK((n == 1) && (strcmp(pcLines[0], "SELECT ok") == 0), "SELECT zone=1 ch=7 was answered '%s'", pcLines[0]);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " freq=162550000 ") && strstr(txt, " zone=1 ch=7 ") && strstr(txt, " name=NOAA WX1"), "INFO after SELECT: '%s'", txt);
		CHECK((simSelects == 1) && (simZone == 1) && (simChannelNumber == 7), "the radio is on zone %d channel %d", simZone, simChannelNumber);
		pcSay("SELECT zone=3 ch=4");
		n = pcCollect("SELECT", 1000);
		txt = pcAwaitInfo(100);
		CHECK((n == 1) && (strcmp(pcLines[0], "SELECT ok") == 0) && strstr(txt, " mode=DMR ") && strstr(txt, " zone=3 ch=4 ") && strstr(txt, " name=BM Phoenix"),
				"SELECT of a DMR channel in All Channels: '%s', then '%s'", pcLines[0], txt);
		CHECK(strstr(txt, " ts=1 num=4 ") != NULL, "INFO on a DMR channel in All Channels gives the time slot and the codeplug's number: '%s'", txt);

		// --- SLOT: the DMR time slot, which INFO then says
		pcSay("SLOT ts=2");
		n = pcCollect("SLOT", 1000);
		txt = pcAwaitInfo(100);
		CHECK((n == 1) && (strcmp(pcLines[0], "SLOT ok") == 0) && strstr(txt, " ts=2 "), "SLOT ts=2: '%s', then '%s'", pcLines[0], txt);
		pcSay("SLOT ts=3");
		CHECK((pcCollect("SLOT", 1000) == 1) && (strcmp(pcLines[0], "SLOT no bad request") == 0), "SLOT ts=3: '%s'", pcLines[0]);
		pcSay("SLOT ts=1");
		CHECK((pcCollect("SLOT", 1000) == 1) && (strcmp(pcLines[0], "SLOT ok") == 0) && (simSlot == 1), "SLOT ts=1: '%s'", pcLines[0]);
		pcAwaitInfo(100);

		// --- Refusals
		pcSay("SELECT zone=0 ch=7");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no no such channel") == 0), "a channel not in the zone: '%s'", pcLines[0]);
		pcSay("SELECT zone=9 ch=1");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no no such zone") == 0), "a zone there is not: '%s'", pcLines[0]);
		pcSay("SELECT zone=0");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no bad request") == 0), "SELECT without ch: '%s'", pcLines[0]);
		pcSay("SELECT zone=x ch=1");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no bad request") == 0), "SELECT zone=x: '%s'", pcLines[0]);
		simMenuOpen = true;
		pcSay("SELECT zone=0 ch=1");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no menu open") == 0), "with Radio Setup open: '%s'", pcLines[0]);
		simMenuOpen = false;
		CHECK((simSelects == 2) && (simZone == 3) && (simChannelNumber == 4), "a refused SELECT changed the channel");

		// --- SELECT with where a DMR station was heard (link version 24): its
		// time slot, colour code and talk group, which INFO then says; an FM
		// channel is not gone to; and a plain SELECT brings the channel's own back
		pcSay("SELECT zone=0 ch=1");
		pcCollect("SELECT", 1000);
		pcAwaitInfo(100);
		pcSay("SELECT zone=3 ch=4 ts=2 cc=7 tg=3100");
		n = pcCollect("SELECT", 1000);
		txt = pcAwaitInfo(100);
		CHECK((n == 1) && (strcmp(pcLines[0], "SELECT ok") == 0) && (simZone == 3) && (simChannelNumber == 4) && (simSlot == 2) && (simColour == 7) && (simTalkGroup == 3100U),
				"SELECT with ts, cc and tg: '%s', on zone %d channel %d, ts %d cc %d tg %lu", pcLines[0], simZone, simChannelNumber, simSlot, simColour, (unsigned long) simTalkGroup);
		CHECK(strstr(txt, " zone=3 ch=4 ts=2 num=4 cc=7 ") && strstr(txt, " tg=3100 ") && (strstr(txt, " pc=") == NULL), "INFO after it: '%s'", txt);
		simTalkGroup = 0x03000000U | 3186234U; // a private call picked at the radio
		aprsKissTick();
		txt = pcAwaitInfo(1500);
		CHECK(strstr(txt, " pc=3186234 ") && (strstr(txt, " tg=") == NULL), "INFO with a private call picked at the radio: '%s'", txt);
		pcSay("SELECT zone=3 ch=4 tg=91");
		n = pcCollect("SELECT", 1000);
		txt = pcAwaitInfo(100);
		CHECK((n == 1) && (strcmp(pcLines[0], "SELECT ok") == 0) && (simTalkGroup == 91U) && strstr(txt, " tg=91 "), "SELECT with a talk group alone: '%s', then '%s'", pcLines[0], txt);
		n = simSelects;
		pcSay("SELECT zone=0 ch=2 tg=3100");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no FM") == 0) && (simSelects == n) && (simChannelNumber == 4), "a talk group asked of an FM channel: '%s', on channel %d", pcLines[0], simChannelNumber);
		pcSay("SELECT zone=3 ch=4 ts=3");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no bad request") == 0), "SELECT ts=3: '%s'", pcLines[0]);
		pcSay("SELECT zone=3 ch=4 cc=16");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no bad request") == 0), "SELECT cc=16: '%s'", pcLines[0]);
		pcSay("SELECT zone=3 ch=4 tg=16777216");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no bad request") == 0), "SELECT tg=16777216: '%s'", pcLines[0]);
		pcSay("SELECT zone=3 ch=4 tg=");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no bad request") == 0) && (simSelects == n), "SELECT with an empty tg: '%s'", pcLines[0]);
		pcSay("SELECT zone=250 ch=1024 ts=2 cc=15 tg=16777215"); // the longest there is: 46 bytes
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no no such zone") == 0), "the longest SELECT: '%s'", pcLines[0]);
		simColour = 1;
		simSlot = 1;
		pcSay("SELECT zone=3 ch=4");
		n = pcCollect("SELECT", 1000);
		txt = pcAwaitInfo(100);
		CHECK((n == 1) && (strcmp(pcLines[0], "SELECT ok") == 0) && strstr(txt, " tg=3104 "), "a plain SELECT, the channel's own talk group: '%s', then '%s'", pcLines[0], txt);

		// --- SKIP: a channel's Scan-skip, which CHANNEL then says, in every zone it is in
		pcSay("SKIP on ch=3");
		CHECK((pcCollect("SKIP", 1000) == 1) && (strcmp(pcLines[0], "SKIP ok") == 0) && simSkip[3] && (simSkipWrites == 1), "SKIP on ch=3: '%s'", pcLines[0]);
		pcSay("CHANNELS zone=0");
		n = pcCollect("CHANNELS done", 2000);
		CHECK((n == 6) && (strstr(pcLines[2], " ch=3 ") != NULL) && (strstr(pcLines[2], " rxonly=0 skip=1 pw=25000 rxtone=1000 txtone=1000 name=W7MOT Rptr") != NULL) && (strstr(pcLines[1], " skip=0 ") != NULL),
				"CHANNELS after SKIP on ch=3: '%s'", pcLines[(n > 2) ? 2 : 0]);
		pcSay("SKIP on ch=3");
		CHECK((pcCollect("SKIP", 1000) == 1) && (strcmp(pcLines[0], "SKIP ok") == 0) && (simSkipWrites == 1), "SKIP on a channel skipped already wrote again: '%s'", pcLines[0]);
		pcSay("SKIP off ch=3");
		CHECK((pcCollect("SKIP", 1000) == 1) && (strcmp(pcLines[0], "SKIP ok") == 0) && !simSkip[3], "SKIP off ch=3: '%s'", pcLines[0]);
		pcSay("SKIP on ch=5");
		CHECK((pcCollect("SKIP", 1000) == 1) && (strcmp(pcLines[0], "SKIP no no such channel") == 0), "SKIP of a channel there is not: '%s'", pcLines[0]);
		pcSay("SKIP ch=3");
		CHECK((pcCollect("SKIP", 1000) == 1) && (strcmp(pcLines[0], "SKIP no bad request") == 0), "SKIP without on or off: '%s'", pcLines[0]);
		pcSay("SKIP on");
		CHECK((pcCollect("SKIP", 1000) == 1) && (strcmp(pcLines[0], "SKIP no bad request") == 0), "SKIP without ch: '%s'", pcLines[0]);
		simMenuOpen = true;
		pcSay("SKIP on ch=3");
		CHECK((pcCollect("SKIP", 1000) == 1) && (strcmp(pcLines[0], "SKIP no menu open") == 0) && !simSkip[3], "SKIP with a channel's details open: '%s'", pcLines[0]);
		simMenuOpen = false;

		// --- WATCH: Channel Watch's channel and whether it is on, which INFO then says; off keeps the channel
		pcSay("WATCH on ch=3");
		CHECK((pcCollect("WATCH", 1000) == 1) && (strcmp(pcLines[0], "WATCH ok") == 0) && channelWatchWanted() && (channelWatchChannel() == 3), "WATCH on ch=3: '%s'", pcLines[0]);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " watch=3 watchon=1 ") != NULL, "INFO after WATCH on ch=3: '%s'", txt);
		pcSay("WATCH off ch=3");
		CHECK((pcCollect("WATCH", 1000) == 1) && (strcmp(pcLines[0], "WATCH ok") == 0) && (channelWatchWanted() == false) && (channelWatchChannel() == 3), "WATCH off ch=3: '%s'", pcLines[0]);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " watch=3 watchon=0 ") != NULL, "INFO after WATCH off ch=3: '%s'", txt);
		pcSay("WATCH on ch=3 scan=3");
		CHECK((pcCollect("WATCH", 1000) == 1) && (strcmp(pcLines[0], "WATCH ok") == 0) && (channelWatchScanWanted() == 3), "WATCH on ch=3 scan=3: '%s'", pcLines[0]);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " watch=3 watchon=1 watchscan=3") != NULL, "INFO after WATCH scan=3: '%s'", txt);
		pcSay("WATCH on ch=3 scan=4");
		CHECK((pcCollect("WATCH", 1000) == 1) && (strcmp(pcLines[0], "WATCH no bad request") == 0), "WATCH scan=4: '%s'", pcLines[0]);
		pcSay("WATCH on ch=3 scan=0");
		CHECK((pcCollect("WATCH", 1000) == 1) && (channelWatchScanWanted() == 0), "WATCH scan=0: '%s'", pcLines[0]);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, "watchscan") == NULL, "INFO after WATCH scan=0: '%s'", txt);
		pcSay("WATCH on ch=5");
		CHECK((pcCollect("WATCH", 1000) == 1) && (strcmp(pcLines[0], "WATCH no no such channel") == 0) && (channelWatchChannel() == 3), "WATCH of a channel there is not: '%s'", pcLines[0]);
		pcSay("WATCH ch=3");
		CHECK((pcCollect("WATCH", 1000) == 1) && (strcmp(pcLines[0], "WATCH no bad request") == 0), "WATCH without on or off: '%s'", pcLines[0]);
		channelWatchSet(0, false);
		txt = pcAwaitInfo(1500);
		CHECK(strstr(txt, " watch=") == NULL, "INFO still says a watched channel: '%s'", txt);

		// A frame from the PC waiting for the channel would go out on the new one.
		pcSay("SELECT zone=0 ch=1");
		pcCollect("SELECT", 1000);
		pcAwaitInfo(100);
		simChannelBusy = true;
		keyUps = simKeyUps;
		pcSendFrame("KK7TST-9", "APOG77", NULL, ":W7ABC    :waits for the channel{S1");
		for (int i = 0; i < 300; i++) { simPass(false); }
		pcSay("SELECT zone=0 ch=2");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT no sending") == 0), "SELECT while a frame waits: '%s'", pcLines[0]);
		simChannelBusy = false;
		audioLen = 0;
		genSilence(50);
		txt = pcAwaitTx(5000);
		CHECK((strcmp(txt, "TX ok") == 0) && (simKeyUps == (keyUps + 1)) && (simChannelNumber == 1), "the waiting frame: '%s', on channel %d", txt, simChannelNumber);
		heard();
		pcAwaitPackets(20);

		// --- INFO follows a change made at the radio: a second channel on the same
		// frequency, and the VFO
		pcForget();
		simChannelNumber = 12;
		simZone = 1;
		txt = pcAwaitInfo(1500);
		CHECK(strstr(txt, " freq=144390000 ") && strstr(txt, " zone=1 ch=12 ") && strstr(txt, " name=APRS 2"), "INFO after the knob moved to another channel on 144.39: '%s'", txt);
		simInVfo = true;
		txt = pcAwaitInfo(1500);
		CHECK(strstr(txt, " zone=-1 ch=0 ") && strstr(txt, " name=VFO A"), "INFO in VFO mode: '%s'", txt);
		pcSay("SELECT zone=0 ch=2");
		CHECK((pcCollect("SELECT", 1000) == 1) && (strcmp(pcLines[0], "SELECT ok") == 0) && (simInVfo == false), "SELECT from VFO mode: '%s'", pcLines[0]);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " freq=146520000 ") && strstr(txt, " zone=0 ch=2 ") && strstr(txt, " name=Simplex 52"), "INFO after SELECT from VFO mode: '%s'", txt);

		// Back to 144.39, for whatever runs next.
		pcSay("SELECT zone=0 ch=1");
		pcCollect("SELECT", 1000);
		simChannel.rxFreq = simChannel.txFreq = 14439000;
		simMode = RADIO_MODE_ANALOG;
		simChannelRxOnly = false;
		nonVolatileSettings.locationLat = SETTINGS_UNITIALISED_LOCATION_LAT;
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("\n");
	printf("14. The lights and the meter for the companion: STAT, and BYE\n");
	{
		static const uint8_t radioInfoRead[8] = { 'R', 9, 0, 0, 0, 0, 0, 0 };
		static const uint8_t cpsBegin[8] = { 'C', 254, 0, 0, 0, 0, 0, 0 };
		const char *txt;
		const char *answer;
		const char *got;
		uint32_t at;
		int n, keyUps, reads, failuresBefore = failures;

		// A session left over from before is allowed to end.
		for (int i = 0; i < 36000; i++) { simPass(false); }
		pcForget();
		simChannelBusy = false;
		simRssiDbm = -121;
		simPowerMw = 25000;
		nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;

		// --- Nothing unasked for without a HELLO, and the meter is not even read
		reads = simMeterReads;
		n = pcCountStats(3000);
		CHECK((n == 0) && (simMeterReads == reads), "without HELLO: %d STATs, the meter read %d times", n, (simMeterReads - reads));

		// --- Nor for another APRS program, which has the link by the setting
		nonVolatileSettings.bitfieldOptions |= BIT_USB_KISS;
		simChannelBusy = true;
		n = pcCountStats(1500);
		simChannelBusy = false;
		CHECK((n == 0) && (simMeterReads == reads), "with the USB KISS setting alone: %d STATs", n);
		nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;
		pcAwaitPackets(100);
		pcForget();

		// --- HELLO: INFO first, then how the lights stand, within a quarter of a second
		pcSay("HELLO v=1");
		at = simMillis;
		pcStatWanted = true;
		txt = pcAwaitText(100);
		pcStatWanted = false;
		CHECK(strncmp(txt, "INFO v=29 ", 10) == 0, "the first thing after HELLO was '%s', expected INFO v=29", txt);
		txt = pcAwaitStat(250);
		CHECK(strcmp(txt, "STAT rx=0 tx=0 s=-121 pw=25000 scan=0 t=312") == 0, "the first STAT: '%s'", txt);
		printf("  HELLO > INFO > %s, %ums after HELLO\n", txt, (unsigned)(simMillis - at));

		// --- Nothing moves: once a second, no more
		n = pcCountStats(5000);
		CHECK((n >= 4) && (n <= 6), "with nothing changing, %d STATs in 5 seconds, expected 5", n);

		// --- The squelch opens: the green light within 100ms, and the meter with it
		pcAwaitStat(1100);
		simRssiDbm = -87;
		simChannelBusy = true;
		at = simMillis;
		txt = pcAwaitStat(500);
		CHECK((strcmp(txt, "STAT rx=1 tx=0 s=-87 pw=25000 scan=0 t=312") == 0) && ((simMillis - at) <= 100), "squelch open: '%s' after %ums", txt, (unsigned)(simMillis - at));

		// --- The meter moving: ten times a second, not forty
		n = 0;
		for (int i = 0; i < 2000; i++)
		{
			simRssiDbm = (-110 + (i / 25)); // another reading every 25ms, as the radio takes them
			n += pcCountStats(1);
		}
		CHECK((n >= 19) && (n <= 21), "a moving meter gave %d STATs in 2 seconds, expected 20", n);
		pcCountStats(300);
		CHECK(strcmp(pcLastStat, "STAT rx=1 tx=0 s=-31 pw=25000 scan=0 t=312") == 0, "the meter's last reading: '%s'", pcLastStat);

		// --- A signal that goes is not held: the meter is down again within 300ms
		simRssiDbm = -95;
		pcCountStats(300);
		CHECK(strcmp(pcLastStat, "STAT rx=1 tx=0 s=-95 pw=25000 scan=0 t=312") == 0, "300ms after a strong signal went: '%s', expected s=-95", pcLastStat);

		// --- A burst between two STATs is not lost: the strongest reading is the one sent
		pcCountStats(1500);
		pcAwaitStat(1100);           // a STAT has just gone, saying -95: the next is 100ms away
		simRssiDbm = -61;            // 40ms of a strong signal, gone before that
		for (int i = 0; i < 40; i++) { simPass(false); }
		simRssiDbm = -95;
		txt = pcAwaitStat(300);
		CHECK(strcmp(txt, "STAT rx=1 tx=0 s=-61 pw=25000 scan=0 t=312") == 0, "after a short strong signal: '%s', expected s=-61", txt);
		txt = pcAwaitStat(300);
		CHECK(strcmp(txt, "STAT rx=1 tx=0 s=-95 pw=25000 scan=0 t=312") == 0, "and after it: '%s', expected s=-95", txt);

		// --- The squelch closes
		simChannelBusy = false;
		simRssiDbm = -121;
		at = simMillis;
		txt = pcAwaitStat(500);
		CHECK((strncmp(txt, "STAT rx=0 tx=0 ", 15) == 0) && ((simMillis - at) <= 100), "squelch closed: '%s' after %ums", txt, (unsigned)(simMillis - at));

		// --- A squelch that chatters does not flood the port: 20 a second at most
		pcAwaitStat(1100);
		n = 0;
		for (int i = 0; i < 1000; i++)
		{
			simChannelBusy = (((i / 25) % 2) == 0);
			n += pcCountStats(1);
		}
		simChannelBusy = false;
		CHECK((n >= 10) && (n <= 20), "a chattering squelch gave %d STATs in a second, expected 20 at most", n);
		pcAwaitStat(300);

		// --- The power the radio is set to, the level without a number included
		simPowerMw = 5000;
		txt = pcAwaitStat(300);
		CHECK(strcmp(txt, "STAT rx=0 tx=0 s=-121 pw=5000 scan=0 t=312") == 0, "after the power was turned down: '%s'", txt);
		simPowerMw = 0;
		txt = pcAwaitStat(300);
		CHECK(strcmp(txt, "STAT rx=0 tx=0 s=-121 pw=0 scan=0 t=312") == 0, "at the +W- level: '%s'", txt);
		simPowerMw = 40000;
		txt = pcAwaitStat(300);
		CHECK(strcmp(txt, "STAT rx=0 tx=0 s=-121 pw=40000 scan=0 t=312") == 0, "at full power: '%s'", txt);

		// --- The temperature (link version 21): the STAT of every second carries it, below zero too
		simTemperature = 503;
		txt = pcAwaitStat(1100);
		CHECK(strcmp(txt, "STAT rx=0 tx=0 s=-121 pw=40000 scan=0 t=503") == 0, "a warmer radio, within a second: '%s'", txt);
		simTemperature = -45;
		txt = pcAwaitStat(1100);
		CHECK(strcmp(txt, "STAT rx=0 tx=0 s=-121 pw=40000 scan=0 t=-45") == 0, "a radio below freezing: '%s'", txt);
		simTemperature = 312;
		pcAwaitStat(1100);

		// --- PTT: the red light for as long as the over lasts, said again every second
		pcAwaitStat(1100);
		LedWrite(LED_RED, 1);
		trxTransmissionEnabled = true;
		at = simMillis;
		txt = pcAwaitStat(500);
		CHECK((strcmp(txt, "STAT rx=0 tx=1 s=-121 pw=40000 scan=0 t=312") == 0) && ((simMillis - at) <= 100), "PTT: '%s' after %ums", txt, (unsigned)(simMillis - at));
		n = pcCountStats(3000);
		CHECK((n >= 2) && (n <= 4), "during a three-second over, %d STATs, expected 3", n);
		LedWrite(LED_RED, 0);
		trxTransmissionEnabled = false;
		at = simMillis;
		txt = pcAwaitStat(500);
		CHECK((strcmp(txt, "STAT rx=0 tx=0 s=-121 pw=40000 scan=0 t=312") == 0) && ((simMillis - at) <= 100), "PTT released: '%s' after %ums", txt, (unsigned)(simMillis - at));

		// --- A packet from the PC: the red light as the radio keys, nothing more
		// while its bits go out, the light off when it has gone, and then TX ok
		{
			uint8_t f[600];
			uint8_t k[1200];
			int stats;
			int before;
			// 180 characters: two seconds on the air at 1,200 bits a second
			#define LONG_PACKET ":W7ABC    :with the red light on, and long enough to be on the air for two seconds, which is longer than the second after which the lights are said again when nothing has changed{A9"
			bool sawOn = false;
			bool sawOff = false;
			uint32_t keyedAt = 0;
			uint32_t onAt = 0;
			uint32_t offAt = 0;
			int during = 0;

			pcAwaitStat(1100);
			pcForget();
			audioLen = 0;
			genSilence(50);
			keyUps = simKeyUps;
			before = pcStats;
			usbFromPc(k, kissEncode(k, 0x00, f, axFrame(f, "KK7TST-9", "APOG77", "WIDE1-1", LONG_PACKET)), 64, false);
			pcStatWanted = true;
			answer = "";
			for (int i = 0; (i < 9000) && (answer[0] == 0); i++)
			{
				txt = pcAwaitText(0);
				if ((keyedAt == 0) && (simKeyUps > keyUps)) { keyedAt = simMillis; }
				if (strncmp(txt, "STAT ", 5) == 0)
				{
					during += ((aprsTxProgress != APRS_TX_IDLE) ? 1 : 0);
					if (strstr(txt, " tx=1 ") != NULL)
					{
						CHECK(sawOff == false, "the red light came on again during one packet: '%s'", txt);
						if (sawOn == false) { onAt = simMillis; }
						sawOn = true;
					}
					else if (sawOn)
					{
						CHECK(aprsTxProgress == APRS_TX_IDLE, "the red light was reported off with the packet still going out");
						if (sawOff == false) { offAt = simMillis; }
						sawOff = true;
					}
				}
				else if (strncmp(txt, "TX ", 3) == 0)
				{
					answer = txt;
				}
			}
			pcStatWanted = false;
			stats = (pcStats - before);
			CHECK(strcmp(answer, "TX ok") == 0, "the packet was answered '%s'", answer);
			CHECK(sawOn && (keyedAt != 0) && ((onAt - keyedAt) <= 150), "the red light was reported %s, %ums after keying", (sawOn ? "on" : "never"), (unsigned)(onAt - keyedAt));
			got = heard();
			CHECK((strlen(got) >= 80) && (strncmp(got, LONG_PACKET, strlen(got)) == 0), "on the air with STAT running: '%s'", got); // heard() keeps the first hundred characters
			CHECK((offAt - onAt) >= 1500, "set-up: the packet lasted %ums, too short to show a STAT in the middle of it", (unsigned)(offAt - onAt));
			CHECK(during == 1, "while the packet's bits went out the PC was sent %d STATs, expected the one that says the red light is on", during);
			txt = (sawOff ? "" : pcAwaitStat(300));
			CHECK(sawOff || (strncmp(txt, "STAT rx=0 tx=0 ", 15) == 0), "the red light was not reported off after the packet: '%s'", txt);
			if (sawOff == false) { offAt = simMillis; }
			printf("  a packet from the PC: red light on %ums after keying and for %ums, %d STATs until TX ok, %d of them while its bits went out\n",
					(unsigned)(onAt - keyedAt), (unsigned)(offAt - onAt), stats, during);
			pcAwaitPackets(50);
		}

		// --- With a list going to the PC the lights still get through, in among
		// its lines, and every list is whole
		{
			int inAmong = 0;
			int whole = 0;

			// The PC collects one transfer every 5ms here, so that a list of eight
			// lines lasts 40ms and the lights are looked at while it goes.
			for (int round = 0; round < 12; round++)
			{
				bool begun = false;
				bool among = false;

				pcForget();
				pcSay("CHANNELS zone=3");
				pcStatWanted = true;
				n = 0;
				for (int i = 0; i < 2000; i++)
				{
					simPcReading = ((simMillis % 5U) == 0U);
					txt = pcAwaitText(0);
					if (strncmp(txt, "STAT ", 5) == 0) { among = (among || begun); }
					else if (strncmp(txt, "CHANNEL zone=3 ", 15) == 0)
					{
						n++;
						if (begun == false) { simChannelBusy = (simChannelBusy == false); } // the squelch opens, or closes, as the list begins
						begun = true;
					}
					else if (strncmp(txt, "CHANNELS done", 13) == 0) { break; }
				}
				pcStatWanted = false;
				simPcReading = true;
				inAmong += (among ? 1 : 0);
				whole += (((n == SIM_CODEPLUG_CHANNELS) && (strcmp(txt, "CHANNELS done zone=3 n=7") == 0)) ? 1 : 0);
				for (int i = 0; i < 150; i++) { simPass(false); } // the companion's gap between two questions, and some
			}
			simChannelBusy = false;
			CHECK(whole == 12, "with the lights changing, %d of 12 lists came whole", whole);
			CHECK(inAmong == 12, "a change of the lights as a list began was reported before the list ended in %d lists of 12", inAmong);
			printf("  12 lists, the squelch opening or closing as each began: %d whole, the light reported in among the lines of %d\n", whole, inAmong);
		}
		pcAwaitStat(300);

		// --- The PC stops collecting: nothing waits for it, the main loop runs on,
		// and when it reads again it is told how the lights stand now
		simPcReading = false;
		simChannelBusy = true;
		at = simMillis;
		for (int i = 0; i < 3000; i++) { simPass(false); }
		CHECK((simMillis - at) == 3000, "the main loop was held up %ums by a PC that does not read", (unsigned)(simMillis - at - 3000));
		simChannelBusy = false;
		for (int i = 0; i < 500; i++) { simPass(false); }
		simPcReading = true;
		pcForget();
		for (int i = 0; i < 3; i++) { simPass(false); } // the one transfer that was stuck in the pipe arrives now
		pcForget();
		txt = pcAwaitStat(1200);
		CHECK(strncmp(txt, "STAT rx=0 tx=0 ", 15) == 0, "after the PC read again: '%s'", txt);

		// --- A request from the CPS: its answer comes whole, and no STAT for a second after
		pcAwaitStat(1100);
		for (int i = 0; i < 3; i++) { simPass(false); }
		pcForget();
		n = simPcInLen;
		usbFromPc(radioInfoRead, 8, 64, false);
		simChannelBusy = true; // a change that would be reported at once
		for (int i = 0; i < 900; i++) { simPass(false); }
		CHECK(pcGotRadioInfo(n) && (simPcInLen == (n + 49)), "in the 900ms after a CPS request the PC got %d bytes, expected the 49 of its answer", (simPcInLen - n));
		pcRead = (n + 49);
		txt = pcAwaitStat(400);
		CHECK(strncmp(txt, "STAT rx=1 tx=0 ", 15) == 0, "after the CPS went quiet: '%s', expected the green light", txt);
		simChannelBusy = false;
		pcAwaitStat(400);

		// --- BYE ends the session at once: nothing more, and a frame waiting is not sent
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		simChannelBusy = true; // the frame has to wait for the channel
		keyUps = simKeyUps;
		pcSendFrame("KK7TST", "APOG77", NULL, ":W7ABC    :not after BYE{B1");
		for (int i = 0; i < 300; i++) { simPass(false); }
		pcSay("BYE");
		for (int i = 0; i < 5; i++) { simPass(false); }
		CHECK(strcmp(aprsKissStateName(), "off") == 0, "the link is '%s' after BYE, expected off", aprsKissStateName());
		pcForget();
		simChannelBusy = false;
		n = simPcInLen;
		for (int i = 0; i < 5000; i++) { simPass(false); }
		CHECK(simPcInLen == n, "after BYE the PC was still sent %d bytes", (simPcInLen - n));
		CHECK(simKeyUps == keyUps, "a frame waiting at BYE was transmitted afterwards");

		// --- BYE without a session, and a HELLO after it: a new session, told everything again
		pcSay("BYE");
		for (int i = 0; i < 200; i++) { simPass(false); }
		CHECK(strcmp(aprsKissStateName(), "off") == 0, "BYE without a session left the link '%s'", aprsKissStateName());
		pcSay("HELLO v=1");
		txt = pcAwaitInfo(100);
		CHECK(txt[0] != 0, "no INFO for a HELLO after BYE");
		txt = pcAwaitStat(1200);
		CHECK(strncmp(txt, "STAT rx=0 tx=0 ", 15) == 0, "no STAT in the session after BYE: '%s'", txt);

		// --- A program that starts again straight away is told how the lights
		// stand at once, though nothing has changed since the last STAT
		pcAwaitStat(1100);
		pcSay("BYE");
		for (int i = 0; i < 5; i++) { simPass(false); }
		pcSay("HELLO v=1");
		at = simMillis;
		txt = pcAwaitStat(150);
		CHECK(strncmp(txt, "STAT rx=0 tx=0 ", 15) == 0, "a session begun straight after another was not told the lights within 150ms: '%s'", txt);

		// --- BYE straight behind another message, in the same USB packet, before
		// the main loop has read that one: it is kept, where any other is dropped
		pcAwaitStat(1100);
		{
			uint8_t two[64];
			int len = kissEncode(two, 0x06, (const uint8_t *) "HELLO v=1", 9);

			len += kissEncode(two + len, 0x06, (const uint8_t *) "BYE", 3);
			usbFromPc(two, len, 64, false);
			for (int i = 0; i < 5; i++) { simPass(false); }
			CHECK(strcmp(aprsKissStateName(), "off") == 0, "a BYE behind an unread HELLO left the link '%s', expected off", aprsKissStateName());
			pcForget();
			n = simPcInLen;
			for (int i = 0; i < 3000; i++) { simPass(false); }
			CHECK(simPcInLen == n, "after a BYE behind an unread HELLO the PC was still sent %d bytes", (simPcInLen - n));

			len = kissEncode(two, 0x06, (const uint8_t *) "HELLO v=1", 9);
			len += kissEncode(two + len, 0x06, (const uint8_t *) "BYE NOW", 7);
			usbFromPc(two, len, 64, false);
			for (int i = 0; i < 5; i++) { simPass(false); }
			CHECK(strcmp(aprsKissStateName(), "PC") == 0, "a message that only begins with BYE, behind an unread HELLO, left the link '%s', expected PC", aprsKissStateName());
			txt = pcAwaitStat(1200);
			CHECK(strncmp(txt, "STAT rx=0 tx=0 ", 15) == 0, "no STAT in the session that followed: '%s'", txt);
		}

		// --- The companion asks the radio what it is and then says HELLO: the
		// lights are told at once, not after the second kept quiet for the CPS
		pcSay("BYE");
		for (int i = 0; i < 1200; i++) { simPass(false); }
		pcForget();
		n = simPcInLen;
		usbFromPc(radioInfoRead, 8, 64, false);
		for (int i = 0; i < 30; i++) { simPass(false); }
		CHECK(pcGotRadioInfo(n), "the radio-information read before a HELLO was not answered");
		pcRead = (n + 49);
		pcSay("HELLO v=1");
		txt = pcAwaitStat(150);
		CHECK(strncmp(txt, "STAT rx=0 tx=0 ", 15) == 0, "after the radio-information read and a HELLO the lights were not told within 150ms: '%s'", txt);

		// --- A HELLO inside a session is answered with the lights as well: the
		// program may have lost the cable and found it again, and knows nothing
		pcAwaitStat(1100);
		for (int i = 0; i < 100; i++) { simPass(false); } // nothing changes: no STAT is due for most of a second
		pcSay("HELLO v=1");
		txt = pcAwaitStat(150);
		CHECK(strncmp(txt, "STAT rx=0 tx=0 ", 15) == 0, "a HELLO inside a session was not answered with the lights within 150ms: '%s'", txt);

		// --- The CPS takes the port: the session is over and STAT with it
		usbFromPc(cpsBegin, 8, 64, false);
		for (int i = 0; i < 5; i++) { simPass(false); }
		pcForget();
		CHECK(pcCountStats(3000) == 0, "STAT went on after the CPS announced itself");
		for (int i = 0; i < 11000; i++) { simPass(false); } // the CPS's quiet time, for whatever runs next

		simRssiDbm = -121;
		simPowerMw = 25000;
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("\n");
	printf("15. The scan for the companion: SCAN, what STAT and INFO say while the radio scans, and an FM channel's width\n");
	{
		const char *txt;
		const char *answer;
		int n, keyUps, failuresBefore = failures;

		for (int i = 0; i < 36000; i++) { simPass(false); } // a session left over from before is allowed to end
		simChannelBusy = false;
		simMenuOpen = false;
		simInVfo = false;
		simScanSet(KISS_SCAN_OFF);
		simScanIsVfo = false;
		simScanSignalOn = 0;
		simScanStarts = simScanStops = 0;
		simZone = 0;
		simTuneTo(simCodeplugFind(1));
		simOwnCall = "KK7TST";
		pcForget();

		// --- Only the companion, during its session, is answered or obeyed
		txt = pcScan("start");
		CHECK((txt[0] == 0) && (simScanStarts == 0) && (simScan == KISS_SCAN_OFF), "without HELLO, SCAN was answered ('%s') or acted on", txt);

		// --- The width of an FM channel: FM or FMN on the radio's screen
		pcSay("HELLO v=1");
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " mode=FM bw=25 ") != NULL, "INFO on a 25kHz channel: '%s'", txt);
		txt = pcAwaitStat(250);
		CHECK(strcmp(txt, "STAT rx=0 tx=0 s=-121 pw=25000 scan=0 t=312") == 0, "the first STAT: '%s'", txt);
		simTuneTo(simCodeplugFind(3)); // the knob: a 12.5kHz channel
		txt = pcAwaitInfo(1100);
		CHECK((strstr(txt, " mode=FM bw=12.5 ") != NULL) && (strstr(txt, " name=W7MOT Rptr") != NULL), "INFO on a 12.5kHz channel: '%s'", txt);
		printf("  a narrow channel > %s\n", txt);
		simWide = true; // the width alone, set on the radio: the channel is the same
		txt = pcAwaitInfo(1100);
		CHECK(strstr(txt, " mode=FM bw=25 ") != NULL, "no INFO when only the width changed: '%s'", txt);
		simTuneTo(simCodeplugFind(4)); // DMR has one width
		txt = pcAwaitInfo(1100);
		CHECK((strstr(txt, " mode=DMR ") != NULL) && (strstr(txt, " bw=") == NULL), "INFO on a DMR channel: '%s'", txt);
		simTuneTo(simCodeplugFind(1));
		pcAwaitInfo(1100);

		// --- SCAN tone on=in, on=out (link version 21): one side of the channel, and nothing else for a side
		simToneSide = 0;
		txt = pcScan("tone on=in");
		CHECK((strcmp(txt, "SCAN ok") == 0) && (simToneSide == 'i'), "SCAN tone on=in: '%s', side %d", txt, simToneSide);
		txt = pcScan("tone on=out");
		CHECK((strcmp(txt, "SCAN ok") == 0) && (simToneSide == 'o'), "SCAN tone on=out: '%s', side %d", txt, simToneSide);
		simToneSide = 0;
		txt = pcScan("tone on=both");
		CHECK((strcmp(txt, "SCAN no bad request") == 0) && (simToneSide == 0), "SCAN tone on=both: '%s', side %d", txt, simToneSide);
		txt = pcScan("tone on=in in=467725000");
		CHECK((strcmp(txt, "SCAN no bad request") == 0) && (simToneSide == 0), "SCAN tone with a side and a frequency: '%s', side %d", txt, simToneSide);

		// --- SCAN start: the radio scans, and says so
		pcWatch(1100);
		txt = pcScan("start");
		CHECK((strcmp(txt, "SCAN ok") == 0) && (simScanStarts == 1) && (simScan == KISS_SCAN_MOVING), "SCAN start: '%s', %d scans started", txt, simScanStarts);
		pcWatch(100);
		CHECK(strstr(pcLastStat, " scan=1") != NULL, "100ms after the scan started: '%s'", pcLastStat);
		txt = pcScan("start");
		CHECK((strcmp(txt, "SCAN ok") == 0) && (simScanStarts == 1), "SCAN start while scanning: '%s', %d scans started", txt, simScanStarts);

		// --- While it moves, INFO follows the channel four times a second: no more, and not once a second
		n = pcWatch(2000);
		CHECK((n >= 7) && (n <= 9), "%d INFOs in 2 seconds of scanning, expected 8", n);
		printf("  scanning: %d INFOs in 2 seconds, the last: %s\n", n, pcLastInfo);

		// --- It stops on a channel that has a signal: that channel at once, then the scan's state
		simScanSignalOn = 3;
		for (int i = 0; (i < 1000) && (simScan != KISS_SCAN_STOPPED); i++) { simPass(false); }
		pcForget();
		pcWatch(60);
		CHECK((simScan == KISS_SCAN_STOPPED) && (simChannelNumber == 3), "the scan did not stop on the channel with a signal (state %d, channel %d)", simScan, simChannelNumber);
		CHECK((strstr(pcLastInfo, " ch=3 ") != NULL) && (strstr(pcLastInfo, " bw=12.5 ") != NULL) && (strstr(pcLastInfo, " name=W7MOT Rptr") != NULL),
				"60ms after the scan stopped, the last INFO: '%s'", pcLastInfo);
		CHECK((strstr(pcLastStat, " scan=2") != NULL) && pcInfoBeforeStat, "60ms after the scan stopped: '%s' (the channel before it: %d)", pcLastStat, pcInfoBeforeStat);
		printf("  stopped > %s > %s\n", pcLastInfo, pcLastStat);
		n = pcWatch(3000);
		CHECK((n == 0) && (simScan == KISS_SCAN_STOPPED), "%d INFOs in 3 seconds stopped on one channel", n);

		// --- Nuisance: that channel is out of the scan, which goes on
		txt = pcScan("nuisance");
		CHECK((strcmp(txt, "SCAN ok") == 0) && (simScan == KISS_SCAN_MOVING) && (simChannelNumber != 3), "SCAN nuisance: '%s', state %d, channel %d", txt, simScan, simChannelNumber);
		pcWatch(100);
		CHECK(strstr(pcLastStat, " scan=1") != NULL, "100ms after Nuisance: '%s'", pcLastStat);
		n = 0;
		for (int i = 0; i < 3000; i++) { simPass(false); n += ((simChannelNumber == 3) ? 1 : 0); }
		CHECK((n == 0) && (simScan == KISS_SCAN_MOVING), "the nuisance channel was visited for %dms in 3 seconds, and the scan's state is %d", n, simScan);
		txt = pcScan("nuisance");
		CHECK(strcmp(txt, "SCAN no not stopped") == 0, "SCAN nuisance while the scan moves: '%s'", txt);
		txt = pcScan("continue");
		CHECK(strcmp(txt, "SCAN no not stopped") == 0, "SCAN continue while the scan moves: '%s'", txt);

		// --- Continue: the scan goes on, and the channel stays in it
		simScanSignalOn = 2;
		for (int i = 0; (i < 1000) && (simScan != KISS_SCAN_STOPPED); i++) { simPass(false); }
		CHECK((simScan == KISS_SCAN_STOPPED) && (simChannelNumber == 2), "the scan did not stop on channel 2 (state %d, channel %d)", simScan, simChannelNumber);
		txt = pcScan("continue");
		CHECK((strcmp(txt, "SCAN ok") == 0) && (simChannelNumber != 2), "SCAN continue: '%s', channel %d", txt, simChannelNumber);
		for (int i = 0; (i < 1000) && (simScan != KISS_SCAN_STOPPED); i++) { simPass(false); }
		CHECK((simScan == KISS_SCAN_STOPPED) && (simChannelNumber == 2), "after Continue the scan did not come round to channel 2 again (state %d, channel %d)", simScan, simChannelNumber);

		// --- SCAN up and SCAN down (link version 18): the way the scan goes. Stopped
		// on a channel it goes on that way and the channel stays in the scan, as
		// Continue did; STAT says when it goes downwards.
		{
			int up, down;

			txt = pcScan("up");
			up = simChannelNumber;
			CHECK((strcmp(txt, "SCAN ok") == 0) && (simScan == KISS_SCAN_MOVING) && (up != 2), "SCAN up, stopped on channel 2: '%s', state %d, channel %d", txt, simScan, up);
			pcWatch(100);
			CHECK((strstr(pcLastStat, " scan=") != NULL) && (strstr(pcLastStat, " dir=") == NULL), "STAT while the scan goes up: '%s'", pcLastStat);
			for (int i = 0; (i < 1000) && (simScan != KISS_SCAN_STOPPED); i++) { simPass(false); }
			CHECK((simScan == KISS_SCAN_STOPPED) && (simChannelNumber == 2), "after SCAN up the scan did not come round to channel 2 (state %d, channel %d)", simScan, simChannelNumber);
			txt = pcScan("down");
			down = simChannelNumber;
			CHECK((strcmp(txt, "SCAN ok") == 0) && (simScan == KISS_SCAN_MOVING) && (down != 2) && (down != up), "SCAN down, stopped on channel 2: '%s', state %d, channel %d (up went to %d)", txt, simScan, down, up);
			pcWatch(100);
			CHECK(strstr(pcLastStat, " dir=-1") != NULL, "STAT while the scan goes down: '%s'", pcLastStat);
			txt = pcScan("down");
			CHECK((strcmp(txt, "SCAN ok") == 0) && (simScan == KISS_SCAN_MOVING), "SCAN down while the scan moves: '%s', state %d", txt, simScan);
			for (int i = 0; (i < 1000) && (simScan != KISS_SCAN_STOPPED); i++) { simPass(false); }
			CHECK((simScan == KISS_SCAN_STOPPED) && (simChannelNumber == 2), "going down, the scan did not come round to channel 2 (state %d, channel %d)", simScan, simChannelNumber);
		}

		// --- A packet from the PC is refused while the radio scans, and nothing is keyed
		keyUps = simKeyUps;
		txt = pcTransmit("KK7TST", "APOG77", "WIDE1-1", ":W7ABC-9  :while scanning{A01", &answer);
		CHECK((strcmp(answer, "TX no scanning") == 0) && (simKeyUps == keyUps), "a frame from the PC while scanning: '%s'", answer);
		(void) txt;

		// --- SCAN stop: it stays on the channel it is on
		pcForget();
		txt = pcScan("stop");
		CHECK((strcmp(txt, "SCAN ok") == 0) && (simScan == KISS_SCAN_OFF) && (simScanStops == 1) && (simChannelNumber == 2), "SCAN stop: '%s', state %d, channel %d", txt, simScan, simChannelNumber);
		pcWatch(100);
		CHECK(strstr(pcLastStat, " scan=0") != NULL, "100ms after the scan was stopped: '%s'", pcLastStat);
		txt = pcScan("stop");
		CHECK((strcmp(txt, "SCAN ok") == 0) && (simScanStops == 1), "SCAN stop with no scan: '%s'", txt);
		txt = pcScan("down");
		CHECK(strcmp(txt, "SCAN no not scanning") == 0, "SCAN down with no scan: '%s'", txt);
		simScanSignalOn = 0;

		// --- Every refusal
		txt = pcScan("nuisance");
		CHECK(strcmp(txt, "SCAN no not scanning") == 0, "SCAN nuisance with no scan: '%s'", txt);
		txt = pcScan("continue");
		CHECK(strcmp(txt, "SCAN no not scanning") == 0, "SCAN continue with no scan: '%s'", txt);
		txt = pcScan("sideways");
		CHECK(strcmp(txt, "SCAN no bad request") == 0, "SCAN sideways: '%s'", txt);
		pcSay("SCAN");
		CHECK((pcCollect("SCAN", 300) == 1) && (strcmp(pcLines[0], "SCAN no bad request") == 0), "SCAN alone: '%s'", pcLines[0]);
		simMenuOpen = true;
		txt = pcScan("start");
		CHECK((strcmp(txt, "SCAN no menu open") == 0) && (simScan == KISS_SCAN_OFF), "SCAN start with a menu open: '%s'", txt);
		simMenuOpen = false;
		simInVfo = true;
		txt = pcScan("start");
		CHECK((strcmp(txt, "SCAN no VFO mode") == 0) && (simScan == KISS_SCAN_OFF), "SCAN start in VFO mode: '%s'", txt);
		simInVfo = false;
		simZone = 2; // the zone with no channels
		txt = pcScan("start");
		CHECK((strcmp(txt, "SCAN no too few channels") == 0) && (simScan == KISS_SCAN_OFF), "SCAN start in an empty zone: '%s'", txt);
		simZone = 0;
		simTuneTo(simCodeplugFind(1));
		LedWrite(LED_RED, 1); // the microphone's button
		trxTransmissionEnabled = true;
		txt = pcScan("start");
		CHECK((strcmp(txt, "SCAN no transmitting") == 0) && (simScan == KISS_SCAN_OFF), "SCAN start while transmitting: '%s'", txt);
		LedWrite(LED_RED, 0);
		trxTransmissionEnabled = false;

		// --- With a frame of the PC's waiting for the channel, a scan is not started: the frame would be refused
		pcAwaitInfo(1100);
		simChannelBusy = true;
		pcSendFrame("KK7TST", "APOG77", "WIDE1-1", ":W7ABC-9  :before the scan{A02");
		for (int i = 0; i < 300; i++) { simPass(false); }
		txt = pcScan("start");
		CHECK((strcmp(txt, "SCAN no sending") == 0) && (simScan == KISS_SCAN_OFF), "SCAN start with a frame waiting: '%s'", txt);
		simChannelBusy = false;
		answer = pcAwaitTx(8000);
		CHECK(strcmp(answer, "TX ok") == 0, "the waiting frame: '%s'", answer);
		finishTransmission();

		// --- A scan started at the radio is told as well, and SELECT ends it as a key would
		pcWatch(1100);
		kissRadioScan(KISS_SCAN_ASK_START); // Up held, at the radio
		pcWatch(100);
		CHECK(strstr(pcLastStat, " scan=1") != NULL, "100ms after a scan was started at the radio: '%s'", pcLastStat);
		pcSay("SELECT zone=1 ch=7");
		CHECK((pcCollect("SELECT", 500) == 1) && (strcmp(pcLines[0], "SELECT ok") == 0) && (simScan == KISS_SCAN_OFF) && (simChannelNumber == 7),
				"SELECT while scanning: '%s', scan state %d, channel %d", pcLines[0], simScan, simChannelNumber);
		pcWatch(100);
		CHECK(strstr(pcLastStat, " scan=0") != NULL, "100ms after SELECT ended the scan: '%s'", pcLastStat);

		// --- A scan of the VFO's is shown and can be stopped, no more
		simInVfo = true;
		simScanIsVfo = true;
		simScanSet(KISS_SCAN_STOPPED);
		pcWatch(100);
		CHECK(strstr(pcLastStat, " scan=2") != NULL, "100ms into a VFO scan stopped on a signal: '%s'", pcLastStat);
		txt = pcScan("nuisance");
		CHECK((strcmp(txt, "SCAN no VFO mode") == 0) && (simScan == KISS_SCAN_STOPPED), "SCAN nuisance on a VFO scan: '%s'", txt);
		// A refusal of SCAN stop is passed on too: the VFO's stop draws its
		// screen, and is not made over a screen that holds unfinished work.
		simMenuOpen = true;
		txt = pcScan("stop");
		CHECK((strcmp(txt, "SCAN no menu open") == 0) && (simScan == KISS_SCAN_STOPPED), "SCAN stop on a VFO scan with a menu open: '%s', state %d", txt, simScan);
		simMenuOpen = false;
		txt = pcScan("stop");
		CHECK((strcmp(txt, "SCAN ok") == 0) && (simScan == KISS_SCAN_OFF), "SCAN stop on a VFO scan: '%s'", txt);
		simInVfo = false;

		// --- When the program closes, a scan it started goes on: BYE does not touch the radio
		pcSay("SELECT zone=0 ch=1");
		pcCollect("SELECT", 500);
		txt = pcScan("start");
		CHECK(strcmp(txt, "SCAN ok") == 0, "SCAN start before BYE: '%s'", txt);
		pcSay("BYE");
		for (int i = 0; i < 500; i++) { simPass(false); }
		CHECK(simScan == KISS_SCAN_MOVING, "BYE changed the scan's state to %d", simScan);
		txt = pcScan("stop");
		CHECK((txt[0] == 0) && (simScan == KISS_SCAN_MOVING), "after BYE, SCAN stop was answered ('%s') or obeyed", txt);

		simScanSet(KISS_SCAN_OFF);
		simScanSignalOn = 0;
		simZone = 0;
		simTuneTo(simCodeplugFind(1));
		simWide = true;
		pcForget();
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("\n");
	printf("16. The channel set from the companion: MODE, POWER, SQUELCH and TUNE, and the squelch in INFO\n");
	{
		const char *txt;
		const char *answer;
		int failuresBefore = failures;

		for (int i = 0; i < 36000; i++) { simPass(false); } // a session left over from before is allowed to end
		simChannelBusy = false;
		simMenuOpen = false;
		simMonitoring = false;
		simInVfo = false;
		simScanSet(KISS_SCAN_OFF);
		simScanIsVfo = false;
		simScanSignalOn = 0;
		simZone = 0;
		simTuneTo(simCodeplugFind(1));
		simPowerMw = 25000;
		simChanges = simTunes = 0;
		simOwnCall = "KK7TST";
		pcForget();

		// --- Only the companion, during its session, is answered or obeyed
		txt = pcAsk("MODE DMR", "MODE");
		CHECK((txt[0] == 0) && (simMode == RADIO_MODE_ANALOG), "without HELLO, MODE was answered ('%s') or obeyed", txt);
		txt = pcAsk("POWER mw=5000", "POWER");
		CHECK((txt[0] == 0) && (simPowerMw == 25000), "without HELLO, POWER was answered ('%s') or obeyed", txt);
		txt = pcAsk("SQUELCH sq=3", "SQUELCH");
		CHECK((txt[0] == 0) && (simSquelch == SIM_SQUELCH_DEFAULT), "without HELLO, SQUELCH was answered ('%s') or obeyed", txt);
		txt = pcAsk("TUNE freq=449545000 mode=FM", "TUNE");
		CHECK((txt[0] == 0) && (simInVfo == false) && (simChanges == 0) && (simTunes == 0), "without HELLO, TUNE was answered ('%s') or obeyed", txt);

		// --- INFO says the link's version and the squelch of an FM channel
		pcSay("HELLO v=1");
		txt = pcAwaitInfo(100);
		CHECK(strncmp(txt, "INFO v=29 ", 10) == 0, "the link's version in INFO: '%s'", txt);
		CHECK(strstr(txt, " zone=0 ch=1 num=1 sq=10 au=0 name=APRS") != NULL, "the squelch in INFO, before the sound and the name: '%s'", txt);
		pcWatch(300);

		// --- MODE: FM, FMN and DMR, each as it is asked for, whatever went before
		txt = pcAsk("MODE FMN", "MODE");
		CHECK((strcmp(txt, "MODE ok") == 0) && (simMode == RADIO_MODE_ANALOG) && (simWide == false), "MODE FMN: '%s'", txt);
		txt = pcAwaitInfo(100);
		CHECK((strstr(txt, " mode=FM bw=12.5 ") != NULL) && (strstr(txt, " ch=1 num=1 sq=10 ") != NULL), "INFO straight after MODE FMN: '%s'", txt);
		txt = pcAsk("MODE FMN", "MODE");
		CHECK((strcmp(txt, "MODE ok") == 0) && (simWide == false) && (simMode == RADIO_MODE_ANALOG), "MODE FMN asked again: '%s'", txt);
		txt = pcAsk("MODE DMR", "MODE");
		CHECK((strcmp(txt, "MODE ok") == 0) && (simMode == RADIO_MODE_DIGITAL), "MODE DMR: '%s'", txt);
		txt = pcAwaitInfo(100);
		CHECK((strstr(txt, " mode=DMR ") != NULL) && (strstr(txt, " bw=") == NULL) && (strstr(txt, " sq=") == NULL) && (strstr(txt, " ch=1 ts=1 num=1 cc=1 myid=3104555 tg=3104 au=0 name=APRS") != NULL),
				"INFO on DMR has no width and no squelch, and has the colour code and the DMR ID: '%s'", txt);
		txt = pcAsk("MODE FM", "MODE");
		CHECK((strcmp(txt, "MODE ok") == 0) && (simMode == RADIO_MODE_ANALOG) && simWide, "MODE FM: '%s'", txt);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " mode=FM bw=25 ") != NULL, "INFO straight after MODE FM: '%s'", txt);
		CHECK(simChanges == 4, "%d changes were made for four MODE requests", simChanges);
		CHECK((simChannelNumber == 1) && (simZone == 0) && (simInVfo == false), "MODE moved the radio: zone %d channel %d vfo %d", simZone, simChannelNumber, (int) simInVfo);

		// What is not a mode
		txt = pcAsk("MODE", "MODE");
		CHECK(strcmp(txt, "MODE no bad request") == 0, "MODE with no mode: '%s'", txt);
		txt = pcAsk("MODE AM", "MODE");
		CHECK(strcmp(txt, "MODE no bad request") == 0, "MODE AM: '%s'", txt);
		txt = pcAsk("MODE FMX", "MODE");
		CHECK(strcmp(txt, "MODE no bad request") == 0, "MODE FMX: '%s'", txt);
		txt = pcAsk("MODE fm", "MODE");
		CHECK((strcmp(txt, "MODE no bad request") == 0) && (simChanges == 4), "MODE fm: '%s'", txt);

		// --- POWER: one of the radio's nine settings, and STAT says it
		pcWatch(1100);
		txt = pcAsk("POWER mw=5000", "POWER");
		CHECK((strcmp(txt, "POWER ok") == 0) && (simPowerMw == 5000), "POWER mw=5000: '%s', power %d", txt, simPowerMw);
		pcWatch(150);
		CHECK(strstr(pcLastStat, " pw=5000 ") != NULL, "STAT within 150ms of POWER: '%s'", pcLastStat);
		{
			static const int levels[] = { 100, 250, 500, 750, 1000, 5000, 10000, 25000, 40000 };
			int taken = 0;

			for (int i = 0; i < 9; i++)
			{
				char ask[32];

				snprintf(ask, sizeof(ask), "POWER mw=%d", levels[i]);
				txt = pcAsk(ask, "POWER");
				taken += (((strcmp(txt, "POWER ok") == 0) && (simPowerMw == levels[i])) ? 1 : 0);
			}
			CHECK(taken == 9, "%d of the radio's nine power settings were taken", taken);
		}
		txt = pcAsk("POWER mw=15000", "POWER");
		CHECK((strcmp(txt, "POWER no bad request") == 0) && (simPowerMw == 40000), "POWER mw=15000, which the radio has no setting for: '%s', power %d", txt, simPowerMw);
		txt = pcAsk("POWER mw=0", "POWER");
		CHECK((strcmp(txt, "POWER no bad request") == 0) && (simPowerMw == 40000), "POWER mw=0: '%s'", txt);
		txt = pcAsk("POWER", "POWER");
		CHECK(strcmp(txt, "POWER no bad request") == 0, "POWER with no number: '%s'", txt);
		txt = pcAsk("POWER mw=5W", "POWER");
		CHECK((strcmp(txt, "POWER no bad request") == 0) && (simPowerMw == 40000), "POWER mw=5W: '%s'", txt);
		pcAsk("POWER mw=25000", "POWER");

		// --- SQUELCH: 1 to 21, FM only, and INFO says it
		pcWatch(1100);
		txt = pcAsk("SQUELCH sq=15", "SQUELCH");
		CHECK((strcmp(txt, "SQUELCH ok") == 0) && (simSquelch == 15), "SQUELCH sq=15: '%s', squelch %d", txt, simSquelch);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " ch=1 num=1 sq=15 au=0 name=APRS") != NULL, "INFO straight after SQUELCH: '%s'", txt);
		txt = pcAsk("SQUELCH sq=1", "SQUELCH");
		CHECK((strcmp(txt, "SQUELCH ok") == 0) && (simSquelch == 1), "SQUELCH sq=1, open: '%s'", txt);
		txt = pcAsk("SQUELCH sq=21", "SQUELCH");
		CHECK((strcmp(txt, "SQUELCH ok") == 0) && (simSquelch == 21), "SQUELCH sq=21, 100%%: '%s'", txt);
		txt = pcAsk("SQUELCH sq=0", "SQUELCH");
		CHECK((strcmp(txt, "SQUELCH no bad request") == 0) && (simSquelch == 21), "SQUELCH sq=0: '%s'", txt);
		txt = pcAsk("SQUELCH sq=22", "SQUELCH");
		CHECK((strcmp(txt, "SQUELCH no bad request") == 0) && (simSquelch == 21), "SQUELCH sq=22: '%s'", txt);
		txt = pcAsk("SQUELCH", "SQUELCH");
		CHECK(strcmp(txt, "SQUELCH no bad request") == 0, "SQUELCH with no number: '%s'", txt);
		pcAsk("MODE DMR", "MODE");
		txt = pcAsk("SQUELCH sq=5", "SQUELCH");
		CHECK((strcmp(txt, "SQUELCH no DMR") == 0) && (simSquelch == 21), "SQUELCH on DMR: '%s', squelch %d", txt, simSquelch);
		pcAsk("MODE FM", "MODE");

		// A squelch changed with the radio's own keys is told within a second or so
		pcWatch(1100);
		simSquelch = 7;
		CHECK((pcWatch(1100) == 1) && (strstr(pcLastInfo, " sq=7 ") != NULL), "INFO after the squelch was changed at the radio: '%s'", pcLastInfo);
		CHECK(pcWatch(2500) == 0, "INFO was sent again with nothing changed: '%s'", pcLastInfo);

		// --- INPUT (link version 18): the radio's own reverse repeater. Refused on
		// a simplex channel; INFO says it, with the channel's frequencies as stored.
		txt = pcAsk("INPUT on", "INPUT");
		CHECK((strcmp(txt, "INPUT no simplex") == 0) && (simReversed == false), "INPUT on, on a simplex channel: '%s'", txt);
		pcSay("SELECT zone=0 ch=3");
		pcCollect("SELECT", 500);
		pcWatch(1100);
		CHECK(strstr(pcLastInfo, " rev=1") == NULL, "INFO says reverse repeater with it off: '%s'", pcLastInfo);
		txt = pcAsk("INPUT on", "INPUT");
		CHECK((strcmp(txt, "INPUT ok") == 0) && simReversed, "INPUT on, on a repeater: '%s'", txt);
		pcWatch(300);
		CHECK((strstr(pcLastInfo, " freq=147180000 ") != NULL) && (strstr(pcLastInfo, " tx=147780000 rev=1") != NULL), "INFO with reverse repeater on: '%s'", pcLastInfo);
		txt = pcAsk("INPUT on", "INPUT");
		CHECK((strcmp(txt, "INPUT ok") == 0) && simReversed, "INPUT on, already on: '%s'", txt);
		simMenuOpen = true;
		txt = pcAsk("INPUT off", "INPUT");
		CHECK((strcmp(txt, "INPUT no menu open") == 0) && simReversed, "INPUT off with a menu open: '%s'", txt);
		simMenuOpen = false;
		txt = pcAsk("INPUT off", "INPUT");
		CHECK((strcmp(txt, "INPUT ok") == 0) && (simReversed == false), "INPUT off: '%s'", txt);
		pcWatch(300);
		CHECK(strstr(pcLastInfo, " rev=1") == NULL, "INFO after INPUT off: '%s'", pcLastInfo);
		txt = pcAsk("INPUT", "INPUT");
		CHECK(strcmp(txt, "INPUT no bad request") == 0, "INPUT with no word: '%s'", txt);
		// Switched on at the radio (# held), it is told within a second or so.
		pcWatch(1100);
		simReversed = true;
		CHECK((pcWatch(1100) == 1) && (strstr(pcLastInfo, " rev=1") != NULL), "INFO after reverse repeater was switched on at the radio: '%s'", pcLastInfo);
		// A scan is stopped first, and the radio stays where the scan was.
		simReversed = false;
		pcWatch(1100);
		pcSay("SCAN start");
		pcCollect("SCAN", 300);
		simScanSignalOn = 3;
		for (int i = 0; (i < 1000) && (simScan != KISS_SCAN_STOPPED); i++) { simPass(false); }
		txt = pcAsk("INPUT on", "INPUT");
		CHECK((strcmp(txt, "INPUT ok") == 0) && simReversed && (simScan == KISS_SCAN_OFF) && (simChannelNumber == 3), "INPUT on with the scan stopped on a repeater: '%s', scan %d, channel %d", txt, simScan, simChannelNumber);
		simScanSignalOn = 0;
		pcAsk("INPUT off", "INPUT");

		// --- TALKAROUND (link version 25): the radio's own talkaround. INFO says
		// it, with the channel's frequencies as stored; reverse repeater ends with it.
		pcWatch(1100);
		CHECK(strstr(pcLastInfo, " ta=1") == NULL, "INFO says talkaround with it off: '%s'", pcLastInfo);
		txt = pcAsk("TALKAROUND on", "TALKAROUND");
		CHECK((strcmp(txt, "TALKAROUND ok") == 0) && simTalkaround, "TALKAROUND on, on a repeater: '%s'", txt);
		pcWatch(300);
		CHECK((strstr(pcLastInfo, " freq=147180000 ") != NULL) && (strstr(pcLastInfo, " tx=147780000 ta=1") != NULL), "INFO with talkaround on: '%s'", pcLastInfo);
		txt = pcAsk("TALKAROUND on", "TALKAROUND");
		CHECK((strcmp(txt, "TALKAROUND ok") == 0) && simTalkaround, "TALKAROUND on, already on: '%s'", txt);
		simMenuOpen = true;
		txt = pcAsk("TALKAROUND off", "TALKAROUND");
		CHECK((strcmp(txt, "TALKAROUND no menu open") == 0) && simTalkaround, "TALKAROUND off with a menu open: '%s'", txt);
		simMenuOpen = false;
		txt = pcAsk("TALKAROUND off", "TALKAROUND");
		CHECK((strcmp(txt, "TALKAROUND ok") == 0) && (simTalkaround == false), "TALKAROUND off: '%s'", txt);
		pcWatch(300);
		CHECK(strstr(pcLastInfo, " ta=1") == NULL, "INFO after TALKAROUND off: '%s'", pcLastInfo);
		txt = pcAsk("TALKAROUND", "TALKAROUND");
		CHECK(strcmp(txt, "TALKAROUND no bad request") == 0, "TALKAROUND with no word: '%s'", txt);
		pcAsk("INPUT on", "INPUT");
		txt = pcAsk("TALKAROUND on", "TALKAROUND");
		pcWatch(300);
		CHECK((strcmp(txt, "TALKAROUND ok") == 0) && simTalkaround && (simReversed == false) && (strstr(pcLastInfo, " rev=1") == NULL) && (strstr(pcLastInfo, " ta=1") != NULL),
				"TALKAROUND on with reverse repeater on: '%s', '%s'", txt, pcLastInfo);
		// Ended at the radio (another channel, its Quick Menu), it is told within a second or so.
		pcWatch(1100);
		simTalkaround = false;
		CHECK((pcWatch(1100) == 1) && (strstr(pcLastInfo, " ta=1") == NULL), "INFO after talkaround ended at the radio: '%s'", pcLastInfo);
		pcSay("SELECT zone=0 ch=1");
		pcCollect("SELECT", 500);
		pcWatch(1100);
		txt = pcAsk("TALKAROUND on", "TALKAROUND");
		CHECK((strcmp(txt, "TALKAROUND no simplex") == 0) && (simTalkaround == false), "TALKAROUND on, on a simplex channel: '%s'", txt);

		// The knob: the channel is read from the codeplug again, with its own squelch
		simTuneTo(simCodeplugFind(2));
		CHECK((pcWatch(1100) == 1) && (strstr(pcLastInfo, " ch=2 num=2 sq=10 au=0 name=Simplex 52") != NULL), "INFO after the knob: '%s'", pcLastInfo);

		// --- TUNE: the VFO, on the frequency, in the mode and with the squelch asked for
		txt = pcAsk("TUNE freq=449545000 mode=FMN sq=12", "TUNE");
		CHECK(strcmp(txt, "TUNE ok") == 0, "TUNE: '%s'", txt);
		CHECK(simInVfo && (simChannel.rxFreq == 44954500U) && (simChannel.txFreq == 44954500U), "after TUNE: vfo %d rx %lu tx %lu", (int) simInVfo, (unsigned long) simChannel.rxFreq, (unsigned long) simChannel.txFreq);
		CHECK((simMode == RADIO_MODE_ANALOG) && (simWide == false) && (simSquelch == 12) && (simTunes == 1), "after TUNE: mode %d wide %d squelch %d tunes %d", simMode, (int) simWide, simSquelch, simTunes);
		txt = pcAwaitInfo(100);
		CHECK((strstr(txt, " freq=449545000 mode=FM bw=12.5 ") != NULL) && (strstr(txt, " zone=-1 ch=0 sq=12 au=0 name=VFO A") != NULL), "INFO straight after TUNE: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM", "TUNE");
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simChannel.rxFreq == 14652000U) && simWide && (simSquelch == 12), "TUNE with no squelch keeps the VFO's: '%s', squelch %d", txt, simSquelch);
		txt = pcAsk("TUNE freq=446500000 mode=DMR sq=3", "TUNE");
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simMode == RADIO_MODE_DIGITAL) && (simChannel.rxFreq == 44650000U) && (simSquelch == 12), "TUNE to DMR: '%s', mode %d, squelch %d", txt, simMode, simSquelch);
		txt = pcAwaitInfo(100);
		CHECK((strstr(txt, " freq=446500000 mode=DMR ") != NULL) && (strstr(txt, " sq=") == NULL), "INFO after TUNE to DMR: '%s'", txt);
		// The longest request there can be fits in what the radio keeps of one
		txt = pcAsk("TUNE freq=1300000000 mode=FMN sq=21", "TUNE");
		CHECK(strcmp(txt, "TUNE no out of band") == 0, "TUNE to 1300 MHz: '%s'", txt);
		txt = pcAsk("TUNE freq=300000000 mode=FM sq=10", "TUNE");
		CHECK((strcmp(txt, "TUNE no out of band") == 0) && (simChannel.rxFreq == 44650000U) && (simMode == RADIO_MODE_DIGITAL), "TUNE between the bands: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with no mode: '%s'", txt);
		txt = pcAsk("TUNE mode=FM", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with no frequency: '%s'", txt);
		txt = pcAsk("TUNE freq=146.52 mode=FM", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with a frequency in MHz: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM sq=x", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with a squelch that is no number: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM sq=40", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with a squelch past 21: '%s'", txt);
		txt = pcAsk("TUNE freq=-5 mode=FM", "TUNE");
		CHECK((strcmp(txt, "TUNE no bad request") == 0) && (simTunes == 3), "TUNE below nothing: '%s', tunes %d", txt, simTunes);

		// TUNE with a shift and tones (link version 9): a repeater named in an APRS packet
		simChannel.txTone = 1000;
		simChannel.rxTone = 670;
		txt = pcAsk("TUNE freq=145310000 mode=FM tx=144710000 txtone=1072 rxtone=1072", "TUNE");
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simChannel.rxFreq == 14531000U) && (simChannel.txFreq == 14471000U) && (simChannel.txTone == 1072) && (simChannel.rxTone == 1072) && simWide,
				"TUNE to a repeater: '%s', rx %lu tx %lu tones %u/%u", txt, (unsigned long) simChannel.rxFreq, (unsigned long) simChannel.txFreq, simChannel.txTone, simChannel.rxTone);
		txt = pcAsk("TUNE freq=442440000 mode=FMN tx=447440000 txtone=D023I rxtone=0", "TUNE");
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simChannel.txFreq == 44744000U) && (simChannel.txTone == (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED | 0x023)) && (simChannel.rxTone == CODEPLUG_CSS_TONE_NONE),
				"TUNE with DCS and no tone to open on: '%s', tx %lu tones %04x/%04x", txt, (unsigned long) simChannel.txFreq, simChannel.txTone, simChannel.rxTone);
		txt = pcAsk("TUNE freq=146520000 mode=FM", "TUNE");
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simChannel.txFreq == 14652000U) && (simChannel.rxTone == CODEPLUG_CSS_TONE_NONE) && (simChannel.txTone == (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED | 0x023)),
				"TUNE without tx or tones: simplex, the VFO's tones kept: '%s', tx %lu", txt, (unsigned long) simChannel.txFreq);
		txt = pcAsk("TUNE freq=145310000 mode=FM txtone=1071", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with a tone the radio does not have: '%s'", txt);
		txt = pcAsk("TUNE freq=145310000 mode=FM txtone=D028", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with a DCS code that is not octal: '%s'", txt);
		txt = pcAsk("TUNE freq=145310000 mode=FM rxtone=107.2", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with a tone in hertz: '%s'", txt);
		txt = pcAsk("TUNE freq=145310000 mode=FM tx=300000000", "TUNE");
		CHECK((strcmp(txt, "TUNE no out of band") == 0) && (simChannel.rxFreq == 14652000U), "TUNE with a transmit frequency out of band: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM tx=", "TUNE");
		CHECK((strcmp(txt, "TUNE no bad request") == 0) && (simTunes == 6), "TUNE with an empty tx: '%s', tunes %d", txt, simTunes);
		txt = pcAsk("TUNE freq=449545000 mode=FMN sq=21 tx=444545000 txtone=D023I rxtone=D023I", "TUNE"); // the longest request there is: 73 bytes
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simChannel.rxTone == (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED | 0x023)), "the longest TUNE: '%s', rx tone %04x", txt, simChannel.rxTone);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " tx=444545000 rxtone=D023I txtone=D023I ") != NULL, "INFO gives the VFO's transmit frequency and tones: '%s'", txt);
		// A DMR repeater: its colour code and time slot ride along; without them the VFO's stay
		simColour = 1;
		simSlot = 1;
		txt = pcAsk("TUNE freq=447500000 mode=DMR tx=442500000 cc=7 ts=2", "TUNE");
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simMode == RADIO_MODE_DIGITAL) && (simChannel.txFreq == 44250000U) && (simColour == 7) && (simSlot == 2),
				"TUNE to a DMR repeater: '%s', tx %lu cc %d ts %d", txt, (unsigned long) simChannel.txFreq, simColour, simSlot);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " mode=DMR ") && strstr(txt, " ts=2 ") && strstr(txt, " cc=7 ") && strstr(txt, " tx=442500000 ") && (strstr(txt, "tone=") == NULL),
				"INFO after a DMR repeater gives its slot, colour code and transmit frequency, and no tones: '%s'", txt);
		txt = pcAsk("TUNE freq=446500000 mode=DMR", "TUNE"); // back where the tests below expect the VFO
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simColour == 7) && (simSlot == 2), "TUNE back to DMR, colour code and slot kept: '%s', cc %d ts %d", txt, simColour, simSlot);
		txt = pcAsk("TUNE freq=446500000 mode=DMR cc=16", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with colour code 16: '%s'", txt);
		txt = pcAsk("TUNE freq=446500000 mode=DMR ts=3", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with time slot 3: '%s'", txt);
		// The talk group a station was heard on rides along too (link version 24); without it the VFO's stays
		txt = pcAsk("TUNE freq=446500000 mode=DMR tg=3100", "TUNE");
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simTalkGroup == 3100U), "TUNE with a talk group: '%s', tg %lu", txt, (unsigned long) simTalkGroup);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " tg=3100 ") != NULL, "INFO after a talk group: '%s'", txt);
		txt = pcAsk("TUNE freq=446500000 mode=DMR", "TUNE");
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simTalkGroup == 3100U), "TUNE without a talk group kept the VFO's: '%s', tg %lu", txt, (unsigned long) simTalkGroup);
		txt = pcAsk("TUNE freq=446500000 mode=DMR tg=16777216", "TUNE");
		CHECK(strcmp(txt, "TUNE no bad request") == 0, "TUNE with talk group 16777216: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM tg=3100", "TUNE");
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simTalkGroup == 3100U), "a talk group with an FM frequency is not used: '%s'", txt);
		txt = pcAwaitInfo(100);
		CHECK((strstr(txt, " tg=") == NULL) && (strstr(txt, " pc=") == NULL), "INFO on FM says no talk group: '%s'", txt);
		txt = pcAsk("TUNE freq=446500000 mode=DMR", "TUNE");
		simTalkGroup = SIM_TALK_GROUP;
		pcAwaitInfo(100);

		// CC: the colour code of the DMR VFO, which INFO then says
		txt = pcAsk("CC cc=3", "CC");
		CHECK((strcmp(txt, "CC ok") == 0) && (simColour == 3), "CC cc=3: '%s'", txt);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " cc=3 ") != NULL, "INFO after CC: '%s'", txt);
		txt = pcAsk("CC cc=16", "CC");
		CHECK(strcmp(txt, "CC no bad request") == 0, "CC cc=16: '%s'", txt);
		txt = pcAsk("CC", "CC");
		CHECK(strcmp(txt, "CC no bad request") == 0, "CC without a number: '%s'", txt);
		txt = pcAsk("CC cc=1", "CC");
		CHECK((strcmp(txt, "CC ok") == 0) && (simColour == 1), "CC cc=1: '%s'", txt);
		simSlot = 1;
		pcAwaitInfo(100);

		// SSID: this station's SSID, written to the APRS config (made when there
		// is none), which INFO then says; the path stays the one sent without
		txt = pcAsk("SSID ssid=7", "SSID");
		CHECK((strcmp(txt, "SSID ok") == 0) && (simAprsConfigCount == 1) && (simAprsConfig.senderSSID == 7) && (simAprsWrites == 1), "SSID ssid=7: '%s'", txt);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " ssid=7 path=WIDE1-1,WIDE2-1 ") != NULL, "INFO after SSID: '%s'", txt);
		txt = pcAsk("SSID ssid=7", "SSID");
		CHECK((strcmp(txt, "SSID ok") == 0) && (simAprsWrites == 1), "SSID as it is already, not written again: '%s'", txt);
		pcAwaitInfo(100);
		txt = pcAsk("SSID ssid=16", "SSID");
		CHECK(strcmp(txt, "SSID no bad request") == 0, "SSID ssid=16: '%s'", txt);
		txt = pcAsk("SSID", "SSID");
		CHECK(strcmp(txt, "SSID no bad request") == 0, "SSID without a number: '%s'", txt);
		simMenuOpen = true;
		txt = pcAsk("SSID ssid=9", "SSID");
		CHECK((strcmp(txt, "SSID no menu open") == 0) && (simAprsConfig.senderSSID == 7), "SSID with a menu open: '%s'", txt);
		simMenuOpen = false;
		simAprsConfigCount = 0; // as the tests below expect
		simAprsWrites = 0;

		// CALLSIGN and DMRID (link version 26): this station's callsign and
		// DMR ID, written to the codeplug, which INFO then says
		{
			const char *callBefore = simOwnCall;

			txt = pcAsk("CALLSIGN call=w7abc", "CALLSIGN");
			CHECK((strcmp(txt, "CALLSIGN ok") == 0) && (strcmp(simOwnCall, "W7ABC") == 0) && (simCallWrites == 1), "CALLSIGN call=w7abc: '%s', '%s'", txt, simOwnCall);
			txt = pcAwaitInfo(100);
			CHECK(strstr(txt, " call=W7ABC ") != NULL, "INFO after CALLSIGN: '%s'", txt);
			txt = pcAsk("CALLSIGN call=W7ABC", "CALLSIGN");
			CHECK((strcmp(txt, "CALLSIGN ok") == 0) && (simCallWrites == 1), "CALLSIGN as it is already, not written again: '%s'", txt);
			pcAwaitInfo(100);
			txt = pcAsk("CALLSIGN call=W7ABC-9", "CALLSIGN");
			CHECK((strcmp(txt, "CALLSIGN no bad request") == 0) && (simCallWrites == 1), "CALLSIGN with an SSID: '%s'", txt);
			txt = pcAsk("CALLSIGN call=", "CALLSIGN");
			CHECK(strcmp(txt, "CALLSIGN no bad request") == 0, "CALLSIGN with nothing after call=: '%s'", txt);
			txt = pcAsk("CALLSIGN", "CALLSIGN");
			CHECK(strcmp(txt, "CALLSIGN no bad request") == 0, "CALLSIGN alone: '%s'", txt);
			simMenuOpen = true;
			txt = pcAsk("CALLSIGN call=N7XYZ", "CALLSIGN");
			CHECK((strcmp(txt, "CALLSIGN no menu open") == 0) && (strcmp(simOwnCall, "W7ABC") == 0), "CALLSIGN with a menu open: '%s'", txt);
			txt = pcAsk("DMRID id=3186234", "DMRID");
			CHECK((strcmp(txt, "DMRID no menu open") == 0) && (simUserDmrId == 3104555), "DMRID with a menu open: '%s'", txt);
			simMenuOpen = false;
			txt = pcAsk("DMRID id=3186234", "DMRID");
			CHECK((strcmp(txt, "DMRID ok") == 0) && (simUserDmrId == 3186234) && (simDmrIdWrites == 1), "DMRID id=3186234: '%s'", txt);
			txt = pcAwaitInfo(100);
			CHECK(strstr(txt, " dmrid=3186234 ") != NULL, "INFO after DMRID: '%s'", txt);
			txt = pcAsk("DMRID id=0", "DMRID");
			CHECK(strcmp(txt, "DMRID no bad request") == 0, "DMRID id=0: '%s'", txt);
			txt = pcAsk("DMRID id=16777216", "DMRID");
			CHECK(strcmp(txt, "DMRID no bad request") == 0, "DMRID id=16777216: '%s'", txt);
			txt = pcAsk("DMRID", "DMRID");
			CHECK((strcmp(txt, "DMRID no bad request") == 0) && (simUserDmrId == 3186234), "DMRID without a number: '%s'", txt);
			simOwnCall = callBefore;
			simUserDmrId = simOwnDmrId = 3104555;
		}

		// The New key: a zone, a channel, the TG lists for a DMR one
		txt = pcAsk("NEWZONE name=Mesa Rptrs", "NEWZONE");
		CHECK((strcmp(txt, "NEWZONE ok") == 0) && (simNewZones == 1) && (strcmp(simNewZoneName, "Mesa Rptrs") == 0), "NEWZONE: '%s'", txt);
		pcAwaitInfo(100);
		txt = pcAsk("NEWZONE name=Local", "NEWZONE");
		CHECK((strcmp(txt, "NEWZONE no name exists") == 0) && (simNewZones == 1), "NEWZONE with a zone's name: '%s'", txt);
		txt = pcAsk("NEWZONE name=Seventeen chars!!", "NEWZONE");
		CHECK(strcmp(txt, "NEWZONE no bad request") == 0, "NEWZONE with a name too long: '%s'", txt);
		txt = pcAsk("NEWZONE", "NEWZONE");
		CHECK(strcmp(txt, "NEWZONE no bad request") == 0, "NEWZONE without a name: '%s'", txt);
		txt = pcAsk("NEWCH zone=1 rx=446150000 tx=441150000 mode=FMN rxtone=1000 txtone=D023I name=TB tx=1 mode=DMR", "NEWCH");
		CHECK((strcmp(txt, "NEWCH ok") == 0) && (simNewChannels == 1) && (strcmp(simNewChannel.name, "TB tx=1 mode=DMR") == 0) &&
				(simNewChannel.zone == 1) && (simNewChannel.rxHz == 446150000) && (simNewChannel.txHz == 441150000) && (simNewChannel.mode == KISS_MODE_FMN) &&
				(simNewChannel.rxTone == 1000) && (simNewChannel.txTone == (0x023 | CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED)),
				"NEWCH on FMN, fields in the name not read: '%s' %s %d %d", txt, simNewChannel.name, simNewChannel.txHz, simNewChannel.mode);
		pcAwaitInfo(100);
		txt = pcAsk("NEWCH zone=3 rx=146520000 mode=FM name=Calling", "NEWCH");
		CHECK((strcmp(txt, "NEWCH ok") == 0) && (simNewChannels == 2) && (simNewChannel.txHz == 146520000) &&
				(simNewChannel.rxTone == CODEPLUG_CSS_TONE_NONE) && (simNewChannel.txTone == CODEPLUG_CSS_TONE_NONE), "NEWCH simplex into All Channels: '%s'", txt);
		pcAwaitInfo(100);
		txt = pcAsk("NEWCH zone=0 rx=447500000 tx=442500000 mode=DMR cc=7 ts=2 tg=3100 list=5 name=KM7KK DMR", "NEWCH");
		CHECK((strcmp(txt, "NEWCH ok") == 0) && (simNewChannels == 3) && (simNewChannel.mode == KISS_MODE_DMR) && (simNewChannel.cc == 7) &&
				(simNewChannel.slot == 2) && (simNewChannel.tg == 3100) && (simNewChannel.tgList == 5), "NEWCH on DMR: '%s'", txt);
		pcAwaitInfo(100);
		txt = pcAsk("NEWCH zone=0 rx=447500000 mode=DMR list=3 name=No list", "NEWCH");
		CHECK(strcmp(txt, "NEWCH no no such TG list") == 0, "NEWCH with a TG list there is none of: '%s'", txt);
		txt = pcAsk("NEWCH zone=9 rx=146520000 mode=FM name=Lost", "NEWCH");
		CHECK(strcmp(txt, "NEWCH no no such zone") == 0, "NEWCH into a zone there is none of: '%s'", txt);
		txt = pcAsk("NEWCH zone=0 rx=50000000 mode=FM name=Six", "NEWCH");
		CHECK(strcmp(txt, "NEWCH no out of band") == 0, "NEWCH out of band: '%s'", txt);
		txt = pcAsk("NEWCH zone=0 rx=146520000 mode=AM name=Air", "NEWCH");
		CHECK(strcmp(txt, "NEWCH no bad request") == 0, "NEWCH in a mode there is none of: '%s'", txt);
		txt = pcAsk("EDITCH ch=3 rx=147180000 tx=147780000 mode=FMN rxtone=0 txtone=D023 name=W7MOT ch=9", "EDITCH");
		CHECK((strcmp(txt, "EDITCH ok") == 0) && (simEditChannels == 1) && (simEditNumber == 3) && (strcmp(simEditChannel.name, "W7MOT ch=9") == 0) &&
				(simEditChannel.mode == KISS_MODE_FMN) && (simEditChannel.rxTone == CODEPLUG_CSS_TONE_NONE) && (simEditChannel.txTone == (0x023 | CSS_TYPE_DCS)) &&
				(simNewChannels == 3), "EDITCH on FMN, ch= in the name not read: '%s' %d %s", txt, simEditNumber, simEditChannel.name);
		txt = pcAsk("EDITCH ch=4 rx=447500000 tx=442500000 mode=DMR cc=3 ts=1 tg=31 list=5 name=BM Phoenix", "EDITCH");
		CHECK((strcmp(txt, "EDITCH ok") == 0) && (simEditChannels == 2) && (simEditNumber == 4) && (simEditChannel.cc == 3) &&
				(simEditChannel.slot == 1) && (simEditChannel.tg == 31) && (simEditChannel.tgList == 5), "EDITCH on DMR: '%s'", txt);
		CHECK((simNewChannel.power == -1) && (simEditChannel.power == -1), "NEWCH and EDITCH with no pw=: the power not said, %d %d", simNewChannel.power, simEditChannel.power);
		txt = pcAsk("EDITCH ch=3 rx=147180000 tx=147780000 mode=FM rxtone=1000 txtone=1000 pw=5000 name=W7MOT Rptr", "EDITCH");
		CHECK((strcmp(txt, "EDITCH ok") == 0) && (simEditChannel.power == 6), "EDITCH pw=5000 is level 6: '%s' %d", txt, simEditChannel.power);
		txt = pcAsk("EDITCH ch=3 rx=147180000 tx=147780000 mode=FM pw=radio name=W7MOT Rptr", "EDITCH");
		CHECK((strcmp(txt, "EDITCH ok") == 0) && (simEditChannel.power == 0), "EDITCH pw=radio is Master: '%s' %d", txt, simEditChannel.power);
		txt = pcAsk("NEWCH zone=0 rx=146520000 mode=FM pw=+W- name=Loud", "NEWCH");
		CHECK((strcmp(txt, "NEWCH ok") == 0) && (simNewChannel.power == 10), "NEWCH pw=+W- is 10: '%s' %d", txt, simNewChannel.power);
		txt = pcAsk("NEWCH zone=0 rx=146520000 mode=FM pw=2000 name=Two watts", "NEWCH");
		CHECK(strcmp(txt, "NEWCH no bad request") == 0, "NEWCH with a power the radio has no level for: '%s'", txt);
		CHECK((simNewChannel.rxOnly == -1) && (simEditChannel.rxOnly == -1), "NEWCH and EDITCH with no rxonly=: receive only not said, %d %d", simNewChannel.rxOnly, simEditChannel.rxOnly);
		txt = pcAsk("EDITCH ch=3 rx=162425000 mode=FM rxonly=1 name=Weather", "EDITCH");
		CHECK((strcmp(txt, "EDITCH ok") == 0) && (simEditChannel.rxOnly == 1), "EDITCH rxonly=1: '%s' %d", txt, simEditChannel.rxOnly);
		txt = pcAsk("EDITCH ch=3 rx=162425000 mode=FM rxonly=0 name=Weather", "EDITCH");
		CHECK((strcmp(txt, "EDITCH ok") == 0) && (simEditChannel.rxOnly == 0), "EDITCH rxonly=0: '%s' %d", txt, simEditChannel.rxOnly);
		txt = pcAsk("NEWCH zone=0 rx=146520000 mode=FM rxonly=2 name=Odd", "NEWCH");
		CHECK(strcmp(txt, "NEWCH no bad request") == 0, "NEWCH with rxonly= neither 0 nor 1: '%s'", txt);
		txt = pcAsk("EDITCH ch=3 rx=162425000 mode=FM rxonly=yes name=Weather", "EDITCH");
		CHECK(strcmp(txt, "EDITCH no bad request") == 0, "EDITCH with rxonly= not a number: '%s'", txt);
		txt = pcAsk("EDITCH ch=5 rx=146520000 mode=FM name=Gone", "EDITCH");
		CHECK(strcmp(txt, "EDITCH no no such channel") == 0, "EDITCH of a channel not in use: '%s'", txt);
		txt = pcAsk("EDITCH rx=146520000 mode=FM name=Which", "EDITCH");
		CHECK(strcmp(txt, "EDITCH no bad request") == 0, "EDITCH without ch=: '%s'", txt);

		// --- The zones a channel is in, a channel deleted, a zone renamed or deleted (link version 23)
		{
		int n;

		pcSay("ZONES ch=3");
		n = pcCollect("ZONES done", 2000);
		CHECK((n == 2) && (strcmp(pcLines[0], "ZONE n=0 name=Local") == 0) && (strcmp(pcLines[1], "ZONES done n=1") == 0), "the zones of channel 3: %d lines, '%s'", n, pcLines[0]);
		pcSay("ZONES ch=12");
		n = pcCollect("ZONES done", 2000);
		CHECK((n == 2) && (strcmp(pcLines[0], "ZONE n=1 name=Weather & Sat") == 0), "the zones of channel 12: %d lines, '%s'", n, pcLines[0]);
		pcSay("ZONES ch=5"); // not in use: in no zone, and All Channels is never said
		n = pcCollect("ZONES done", 2000);
		CHECK((n == 1) && (strcmp(pcLines[0], "ZONES done n=0") == 0), "the zones of a channel in none: %d lines, '%s'", n, pcLines[0]);
		pcSay("ZONES"); // every zone again, after one asked with ch=
		n = pcCollect("ZONES done", 2000);
		CHECK(n == 5, "ZONES after ZONES ch= was answered with %d lines, expected 5", n);
		}

		txt = pcAsk("ZONEADD zone=1 ch=3", "ZONEADD");
		CHECK((strcmp(txt, "ZONEADD ok") == 0) && (simZoneAdds == 1) && (simZoneChangeZone == 1) && (simZoneChangeChannel == 3), "ZONEADD: '%s' zone %d channel %d", txt, simZoneChangeZone, simZoneChangeChannel);
		txt = pcAsk("ZONEADD zone=0 ch=3", "ZONEADD");
		CHECK((strcmp(txt, "ZONEADD ok") == 0) && (simZoneAdds == 1), "ZONEADD of a channel the zone holds was written: '%s' %d", txt, simZoneAdds);
		txt = pcAsk("ZONEDROP zone=0 ch=3", "ZONEDROP");
		CHECK((strcmp(txt, "ZONEDROP ok") == 0) && (simZoneDrops == 1) && (simZoneChangeZone == 0) && (simZoneChangeChannel == 3), "ZONEDROP: '%s' zone %d channel %d", txt, simZoneChangeZone, simZoneChangeChannel);
		txt = pcAsk("ZONEDROP zone=1 ch=3", "ZONEDROP");
		CHECK((strcmp(txt, "ZONEDROP ok") == 0) && (simZoneDrops == 1), "ZONEDROP of a channel the zone does not hold was written: '%s' %d", txt, simZoneDrops);
		txt = pcAsk("ZONEADD zone=3 ch=3", "ZONEADD");
		CHECK(strcmp(txt, "ZONEADD no no such zone") == 0, "ZONEADD to All Channels: '%s'", txt);
		txt = pcAsk("ZONEADD zone=1 ch=5", "ZONEADD");
		CHECK(strcmp(txt, "ZONEADD no no such channel") == 0, "ZONEADD of a channel not in use: '%s'", txt);
		txt = pcAsk("ZONEDROP zone=1", "ZONEDROP");
		CHECK(strcmp(txt, "ZONEDROP no bad request") == 0, "ZONEDROP without ch=: '%s'", txt);

		txt = pcAsk("DELCH ch=40", "DELCH");
		CHECK((strcmp(txt, "DELCH ok") == 0) && (simDeletedChannels == 1) && (simDeletedChannel == 40), "DELCH: '%s' channel %d", txt, simDeletedChannel);
		txt = pcAsk("DELCH ch=5", "DELCH");
		CHECK((strcmp(txt, "DELCH no no such channel") == 0) && (simDeletedChannels == 1), "DELCH of a channel not in use: '%s'", txt);
		txt = pcAsk("DELCH", "DELCH");
		CHECK(strcmp(txt, "DELCH no bad request") == 0, "DELCH without ch=: '%s'", txt);

		txt = pcAsk("ZONENAME zone=1 name=Wx & Sats", "ZONENAME");
		CHECK((strcmp(txt, "ZONENAME ok") == 0) && (simRenamedZones == 1) && (simRenamedZone == 1) && (strcmp(simRenamedZoneName, "Wx & Sats") == 0), "ZONENAME: '%s' zone %d '%s'", txt, simRenamedZone, simRenamedZoneName);
		txt = pcAsk("ZONENAME zone=1 name=Local", "ZONENAME");
		CHECK((strcmp(txt, "ZONENAME no name exists") == 0) && (simRenamedZones == 1), "ZONENAME to another zone's name: '%s'", txt);
		txt = pcAsk("ZONENAME zone=3 name=Everything", "ZONENAME");
		CHECK(strcmp(txt, "ZONENAME no no such zone") == 0, "ZONENAME of All Channels: '%s'", txt);
		txt = pcAsk("ZONENAME zone=1", "ZONENAME");
		CHECK(strcmp(txt, "ZONENAME no bad request") == 0, "ZONENAME without a name: '%s'", txt);

		txt = pcAsk("DELZONE zone=2", "DELZONE");
		CHECK((strcmp(txt, "DELZONE ok") == 0) && (simDeletedZones == 1) && (simDeletedZone == 2), "DELZONE: '%s' zone %d", txt, simDeletedZone);
		txt = pcAsk("DELZONE zone=3", "DELZONE");
		CHECK((strcmp(txt, "DELZONE no no such zone") == 0) && (simDeletedZones == 1), "DELZONE of All Channels: '%s'", txt);

		simMenuOpen = true;
		txt = pcAsk("DELCH ch=40", "DELCH");
		CHECK((strcmp(txt, "DELCH no menu open") == 0) && (simDeletedChannels == 1), "DELCH with a menu open: '%s'", txt);
		txt = pcAsk("ZONEDROP zone=0 ch=2", "ZONEDROP");
		CHECK((strcmp(txt, "ZONEDROP no menu open") == 0) && (simZoneDrops == 1), "ZONEDROP with a menu open: '%s'", txt);
		simMenuOpen = false;
		simTyping = true;
		txt = pcAsk("DELZONE zone=2", "DELZONE");
		CHECK((strcmp(txt, "DELZONE no typing") == 0) && (simDeletedZones == 1), "DELZONE with digits half typed: '%s'", txt);
		simTyping = false;

		simMenuOpen = true;
		txt = pcAsk("NEWCH zone=0 rx=146520000 mode=FM name=Menu", "NEWCH");
		CHECK((strcmp(txt, "NEWCH no menu open") == 0) && (simNewChannels == 4), "NEWCH with a menu open: '%s'", txt);
		simMenuOpen = false;
		pcSay("TGLISTS");
		{
			int n = pcCollect("TGLISTS done", 1000);
			CHECK((n == 6) && (strcmp(pcLines[0], "TGLIST n=2 used=2 name=BM Arizona") == 0) && (strcmp(pcLines[1], "TGMEMBER n=2 tg=3104 name=Arizona") == 0) &&
					(strcmp(pcLines[2], "TGMEMBER n=2 tg=91 name=Worldwide") == 0) && (strcmp(pcLines[3], "TGLIST n=5 used=0 name=Local TGs") == 0) &&
					(strcmp(pcLines[4], "TGMEMBER n=5 tg=9 name=Local") == 0) && (strcmp(pcLines[5], "TGLISTS done n=5") == 0), "TGLISTS: %d lines, '%s' '%s'", n, pcLines[0], pcLines[1]);
		}

		// TGLISTSET: a channel's talk groups, the longest request there is
		txt = pcAsk("TGLISTSET n=7 tgs=3104,91,93 name=Phoenix n=1", "TGLISTSET");
		CHECK((strcmp(txt, "TGLISTSET ok") == 0) && (simTgListWrites == 1) && (simTgListN == 7) && (simTgListCount == 3) && (simTgListTgs[0] == 3104) &&
				(simTgListTgs[2] == 93) && (strcmp(simTgListName, "Phoenix n=1") == 0), "TGLISTSET: '%s' %d %d", txt, simTgListN, simTgListCount);
		pcAwaitInfo(100);
		{
			char ask[400];
			int n = snprintf(ask, sizeof(ask), "TGLISTSET n=76 tgs=");
			for (int i = 0; i < 32; i++) { n += snprintf(&ask[n], sizeof(ask) - (size_t) n, "%s%d", ((i == 0) ? "" : ","), 16777184 + i); }
			snprintf(&ask[n], sizeof(ask) - (size_t) n, " name=Sixteen chars!!");
			txt = pcAsk(ask, "TGLISTSET");
			CHECK((strcmp(txt, "TGLISTSET ok") == 0) && (simTgListWrites == 2) && (simTgListN == 76) && (simTgListCount == 32) && (simTgListTgs[31] == 16777215) &&
					(strcmp(simTgListName, "Sixteen chars!!") == 0), "TGLISTSET of 32 talk groups (%d bytes): '%s' %d", (int) strlen(ask), txt, simTgListCount);
			pcAwaitInfo(100);
			snprintf(&ask[n], sizeof(ask) - (size_t) n, ",5 name=Too many");
			txt = pcAsk(ask, "TGLISTSET");
			CHECK((strcmp(txt, "TGLISTSET no bad request") == 0) && (simTgListWrites == 2), "TGLISTSET of 33 talk groups: '%s'", txt);
		}
		txt = pcAsk("TGNAME tg=5003106 name=TGIF 3106 tg=9", "TGNAME");
		CHECK((strcmp(txt, "TGNAME ok") == 0) && (simTgNames == 1) && (simTgNameTg == 5003106) && (strcmp(simTgName, "TGIF 3106 tg=9") == 0),
				"TGNAME, tg= in the name not read: '%s' %d '%s'", txt, simTgNameTg, simTgName);
		pcAwaitInfo(100);
		txt = pcAsk("TGNAME tg=91 name=", "TGNAME");
		CHECK((strcmp(txt, "TGNAME no bad request") == 0) && (simTgNames == 1), "TGNAME without a name: '%s'", txt);
		txt = pcAsk("TGNAME name=Worldwide", "TGNAME");
		CHECK((strcmp(txt, "TGNAME no bad request") == 0) && (simTgNames == 1), "TGNAME without tg=: '%s'", txt);
		txt = pcAsk("TGLISTSET n=7 tgs=3104,,93 name=Gap", "TGLISTSET");
		CHECK(strcmp(txt, "TGLISTSET no bad request") == 0, "TGLISTSET with an empty talk group: '%s'", txt);
		txt = pcAsk("TGLISTSET n=7 name=Empty", "TGLISTSET");
		CHECK(strcmp(txt, "TGLISTSET no bad request") == 0, "TGLISTSET without talk groups: '%s'", txt);
		txt = pcAsk("TGLISTSET n=77 tgs=91 name=Past", "TGLISTSET");
		CHECK(strcmp(txt, "TGLISTSET no bad request") == 0, "TGLISTSET past the last list: '%s'", txt);
		simMenuOpen = true;
		txt = pcAsk("TGLISTSET n=7 tgs=91 name=Menu", "TGLISTSET");
		CHECK((strcmp(txt, "TGLISTSET no menu open") == 0) && (simTgListWrites == 2), "TGLISTSET with a menu open: '%s'", txt);
		simMenuOpen = false;

		// MODE and SQUELCH on the VFO
		txt = pcAsk("MODE FM", "MODE");
		CHECK((strcmp(txt, "MODE ok") == 0) && simInVfo && (simMode == RADIO_MODE_ANALOG) && (simChannel.rxFreq == 44650000U), "MODE on the VFO: '%s'", txt);
		txt = pcAsk("SQUELCH sq=4", "SQUELCH");
		CHECK((strcmp(txt, "SQUELCH ok") == 0) && (simSquelch == 4) && simInVfo, "SQUELCH on the VFO: '%s'", txt);

		// --- What the radio refuses, and nothing is changed
		pcAsk("SELECT zone=0 ch=1", "SELECT");
		pcWatch(1100);
		simChanges = simTunes = 0;
		simMenuOpen = true;
		txt = pcAsk("MODE DMR", "MODE");
		CHECK(strcmp(txt, "MODE no menu open") == 0, "MODE with a menu open: '%s'", txt);
		txt = pcAsk("POWER mw=5000", "POWER");
		CHECK(strcmp(txt, "POWER no menu open") == 0, "POWER with a menu open: '%s'", txt);
		txt = pcAsk("SQUELCH sq=5", "SQUELCH");
		CHECK(strcmp(txt, "SQUELCH no menu open") == 0, "SQUELCH with a menu open: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM", "TUNE");
		CHECK(strcmp(txt, "TUNE no menu open") == 0, "TUNE with a menu open: '%s'", txt);
		simMenuOpen = false;
		simMonitoring = true;
		txt = pcAsk("SQUELCH sq=5", "SQUELCH");
		CHECK(strcmp(txt, "SQUELCH no monitoring") == 0, "SQUELCH with the monitor button held: '%s'", txt);
		txt = pcAsk("MODE DMR", "MODE");
		CHECK(strcmp(txt, "MODE no monitoring") == 0, "MODE with the monitor button held: '%s'", txt);
		simMonitoring = false;

		// Digits half typed on the radio, a channel number or a frequency, are
		// the work of the person there: nothing moves the radio from under them.
		simTyping = true;
		txt = pcAsk("MODE FMN", "MODE");
		CHECK(strcmp(txt, "MODE no typing") == 0, "MODE with digits half typed on the radio: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM", "TUNE");
		CHECK(strcmp(txt, "TUNE no typing") == 0, "TUNE with digits half typed: '%s'", txt);
		txt = pcAsk("SELECT zone=0 ch=2", "SELECT");
		CHECK((strcmp(txt, "SELECT no typing") == 0) && (simChannelNumber == 1), "SELECT with digits half typed: '%s', channel %d", txt, simChannelNumber);
		simTyping = false;

		// A radio flashed for FM only stays on FM whatever its channel says.
		simNoDmr = true;
		txt = pcAsk("MODE DMR", "MODE");
		CHECK(strcmp(txt, "MODE no no DMR") == 0, "MODE DMR on a radio with no DMR: '%s'", txt);
		txt = pcAsk("TUNE freq=446500000 mode=DMR", "TUNE");
		CHECK(strcmp(txt, "TUNE no no DMR") == 0, "TUNE to DMR on a radio with no DMR: '%s'", txt);
		txt = pcAsk("MODE FMN", "MODE");
		CHECK((strcmp(txt, "MODE ok") == 0) && (simWide == false), "MODE FMN on a radio with no DMR: '%s'", txt);
		txt = pcAsk("MODE FM", "MODE");
		CHECK((strcmp(txt, "MODE ok") == 0) && simWide, "and FM again: '%s'", txt);
		simNoDmr = false;
		simChanges = 0;

		LedWrite(LED_RED, 1);
		trxTransmissionEnabled = true; // the microphone's button
		txt = pcAsk("MODE DMR", "MODE");
		CHECK(strcmp(txt, "MODE no transmitting") == 0, "MODE while the radio transmits: '%s'", txt);
		txt = pcAsk("POWER mw=5000", "POWER");
		CHECK(strcmp(txt, "POWER no transmitting") == 0, "POWER while the radio transmits: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM", "TUNE");
		CHECK(strcmp(txt, "TUNE no transmitting") == 0, "TUNE while the radio transmits: '%s'", txt);
		trxTransmissionEnabled = false;
		LedWrite(LED_RED, 0);
		CHECK((simChanges == 0) && (simTunes == 0) && (simMode == RADIO_MODE_ANALOG) && (simPowerMw == 25000) && (simSquelch == SIM_SQUELCH_DEFAULT) && (simInVfo == false),
				"a refused request changed the radio: %d changes, %d tunes, mode %d, power %d, squelch %d", simChanges, simTunes, simMode, simPowerMw, simSquelch);

		// While the radio scans: the channel would be gone the next moment.
		// TUNE ends the scan, as SELECT and any key do.
		txt = pcScan("start");
		CHECK(strcmp(txt, "SCAN ok") == 0, "SCAN start: '%s'", txt);
		txt = pcAsk("MODE DMR", "MODE");
		CHECK(strcmp(txt, "MODE no scanning") == 0, "MODE while the radio scans: '%s'", txt);
		txt = pcAsk("POWER mw=5000", "POWER");
		CHECK(strcmp(txt, "POWER no scanning") == 0, "POWER while the radio scans: '%s'", txt);
		txt = pcAsk("SQUELCH sq=5", "SQUELCH");
		CHECK((strcmp(txt, "SQUELCH no scanning") == 0) && (simScan != KISS_SCAN_OFF) && (simChanges == 0), "SQUELCH while the radio scans: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM sq=10", "TUNE");
		CHECK((strcmp(txt, "TUNE ok") == 0) && (simScan == KISS_SCAN_OFF) && simInVfo && (simChannel.rxFreq == 14652000U), "TUNE while the radio scans: '%s', scan %d", txt, simScan);
		pcAsk("SELECT zone=0 ch=1", "SELECT");

		// --- A frame of the PC's waiting for a busy channel goes out as it was written: MODE and TUNE wait their turn
		pcWatch(300);
		simChanges = simTunes = 0;
		simChannelBusy = true;
		pcSendFrame("KK7TST", "APOG77", NULL, ">before the change");
		for (int i = 0; i < 200; i++) { simPass(false); }
		txt = pcAsk("MODE DMR", "MODE");
		CHECK((strcmp(txt, "MODE no sending") == 0) && (simMode == RADIO_MODE_ANALOG), "MODE with a frame waiting: '%s'", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM", "TUNE");
		CHECK((strcmp(txt, "TUNE no sending") == 0) && (simInVfo == false), "TUNE with a frame waiting: '%s'", txt);
		// The power and the squelch are not what the frame was written for
		txt = pcAsk("POWER mw=10000", "POWER");
		CHECK((strcmp(txt, "POWER ok") == 0) && (simPowerMw == 10000), "POWER with a frame waiting: '%s'", txt);
		txt = pcAsk("SQUELCH sq=11", "SQUELCH");
		CHECK((strcmp(txt, "SQUELCH ok") == 0) && (simSquelch == 11), "SQUELCH with a frame waiting: '%s'", txt);
		simChannelBusy = false;
		answer = pcAwaitTx(8000);
		CHECK(strcmp(answer, "TX ok") == 0, "the waiting frame: '%s'", answer);
		finishTransmission();

		// --- TRACK (link version 17): the VFO the radio is on moved to two frequencies, and nothing else about it
		txt = pcAsk("TRACK rx=437805200 tx=145987300", "TRACK");
		CHECK((strcmp(txt, "TRACK no not VFO") == 0) && (aprsKissIsTracked() == false), "TRACK on a stored channel: '%s', followed %d", txt, (int) aprsKissIsTracked());
		txt = pcAsk("TUNE freq=437800000 mode=FM tx=145990000 txtone=670 rxtone=0", "TUNE");
		CHECK(strcmp(txt, "TUNE ok") == 0, "TUNE to a satellite: '%s'", txt);
		pcAwaitInfo(100);
		simTunes = simTracks = 0;
		txt = pcAsk("TRACK rx=437805200 tx=145987300", "TRACK");
		CHECK((strcmp(txt, "TRACK ok") == 0) && (simChannel.rxFreq == 43780520U) && (simChannel.txFreq == 14598730U) && (simChannel.txTone == 670) && (simTunes == 0) && (simTracks == 1) && simInVfo,
				"TRACK: '%s', rx %lu tx %lu tone %u, %d tunes, %d tracks", txt, (unsigned long) simChannel.rxFreq, (unsigned long) simChannel.txFreq, (unsigned) simChannel.txTone, simTunes, simTracks);
		CHECK(aprsKissIsTracked(), "the radio does not count as followed after a TRACK");
		txt = pcAwaitInfo(100);
		CHECK((strstr(txt, " freq=437805200 ") != NULL) && (strstr(txt, " tx=145987300 ") != NULL) && (strstr(txt, " txtone=670 ") != NULL), "INFO straight after TRACK: '%s'", txt);
		// The same figures again, as the PC repeats them every 5 seconds: obeyed, and no INFO for it
		txt = pcAsk("TRACK rx=437805200 tx=145987300", "TRACK");
		CHECK((strcmp(txt, "TRACK ok") == 0) && (simTracks == 2), "TRACK repeated: '%s'", txt);
		CHECK(pcWatch(1500) == 0, "an INFO followed a TRACK that changed nothing: '%s'", pcLastInfo);
		// A satellite's arm tone, and its access tone again
		txt = pcAsk("TRACK rx=437805200 tx=145987300 txtone=744", "TRACK");
		CHECK((strcmp(txt, "TRACK ok") == 0) && (simChannel.txTone == 744) && (simChannel.rxFreq == 43780520U), "TRACK with the arm tone: '%s', tone %u", txt, (unsigned) simChannel.txTone);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " txtone=744 ") != NULL, "INFO after the arm tone: '%s'", txt);
		txt = pcAsk("TRACK rx=437805200 tx=145987300 txtone=670", "TRACK");
		CHECK((strcmp(txt, "TRACK ok") == 0) && (simChannel.txTone == 670), "TRACK with the access tone again: '%s', tone %u", txt, (unsigned) simChannel.txTone);
		// A menu open on the radio does not stop it: no screen is left
		simMenuOpen = true;
		txt = pcAsk("TRACK rx=437805700 tx=145987100", "TRACK");
		CHECK((strcmp(txt, "TRACK ok") == 0) && (simChannel.rxFreq == 43780570U) && (simChannel.txFreq == 14598710U), "TRACK with a menu open: '%s'", txt);
		simMenuOpen = false;
		// What it refuses, the radio left as it was
		simTracks = 0;
		txt = pcAsk("TRACK rx=437805700", "TRACK");
		CHECK(strcmp(txt, "TRACK no bad request") == 0, "TRACK without tx: '%s'", txt);
		txt = pcAsk("TRACK rx=437805700 tx=145987100 txtone=999", "TRACK");
		CHECK(strcmp(txt, "TRACK no bad request") == 0, "TRACK with a tone the radio has not: '%s'", txt);
		txt = pcAsk("TRACK rx=300000000 tx=145987100", "TRACK");
		CHECK(strcmp(txt, "TRACK no out of band") == 0, "TRACK out of band: '%s'", txt);
		simMode = RADIO_MODE_DIGITAL;
		txt = pcAsk("TRACK rx=437806200 tx=145986900", "TRACK");
		CHECK(strcmp(txt, "TRACK no not FM") == 0, "TRACK on DMR: '%s'", txt);
		simMode = RADIO_MODE_ANALOG;
		simToneScan = true;
		txt = pcAsk("TRACK rx=437806200 tx=145986900", "TRACK");
		CHECK(strcmp(txt, "TRACK no scanning") == 0, "TRACK while a scan for a tone runs: '%s'", txt);
		simToneScan = false;
		trxTransmissionEnabled = true;
		txt = pcAsk("TRACK rx=437806200 tx=145986900", "TRACK");
		CHECK(strcmp(txt, "TRACK no transmitting") == 0, "TRACK while the radio is keyed: '%s'", txt);
		trxTransmissionEnabled = false;
		CHECK((simTracks == 0) && (simChannel.rxFreq == 43780570U) && (simChannel.txFreq == 14598710U), "a refused TRACK moved the radio: %d tracks, rx %lu", simTracks, (unsigned long) simChannel.rxFreq);
		// A frame of the PC's waiting for a quiet moment is for the satellite: TRACK is obeyed (TUNE is not), and
		// the frame goes out after it, on the frequency the radio is then on; while it goes out the radio stays put
		pcWatch(300);
		simChannelBusy = true;
		pcSendFrame("KK7TST", "APOG77", NULL, ">through the satellite");
		for (int i = 0; i < 200; i++) { simPass(false); }
		txt = pcAsk("TUNE freq=437800000 mode=FM tx=145990000", "TUNE");
		CHECK(strcmp(txt, "TUNE no sending") == 0, "TUNE with a frame waiting: '%s'", txt);
		txt = pcAsk("TRACK rx=437806200 tx=145986900", "TRACK");
		CHECK((strcmp(txt, "TRACK ok") == 0) && (simChannel.rxFreq == 43780620U) && (simChannel.txFreq == 14598690U), "TRACK with a frame waiting: '%s', tx %lu", txt, (unsigned long) simChannel.txFreq);
		simChannelBusy = false;
		for (int i = 0; (i < 8000) && (aprsTxProgress == APRS_TX_IDLE); i++) { simPass(false); }
		CHECK((aprsTxProgress != APRS_TX_IDLE) && (simChannel.txFreq == 14598690U), "the frame that waited through a TRACK did not go out");
		txt = pcAsk("TRACK rx=437806700 tx=145986700", "TRACK");
		CHECK((strcmp(txt, "TRACK no transmitting") == 0) && (simChannel.txFreq == 14598690U), "TRACK while the frame goes out: '%s', tx %lu", txt, (unsigned long) simChannel.txFreq);
		answer = pcAwaitTx(8000);
		CHECK(strcmp(answer, "TX ok") == 0, "the frame that waited through a TRACK: '%s'", answer);
		finishTransmission();
		txt = pcAsk("TRACK rx=437806700 tx=145986700", "TRACK");
		CHECK((strcmp(txt, "TRACK ok") == 0) && aprsKissIsTracked(), "TRACK after the frame: '%s'", txt);
		simInVfo = false; // the knob at the radio, to a channel
		simTuneTo(simCodeplugFind(1));

		// --- After BYE nothing is obeyed
		pcSay("BYE");
		for (int i = 0; i < 300; i++) { simPass(false); }
		CHECK(aprsKissIsTracked() == false, "after BYE the radio still counts as followed by the PC");
		txt = pcAsk("MODE DMR", "MODE");
		CHECK((txt[0] == 0) && (simMode == RADIO_MODE_ANALOG), "after BYE, MODE was answered ('%s') or obeyed", txt);
		txt = pcAsk("TUNE freq=146520000 mode=FM", "TUNE");
		CHECK((txt[0] == 0) && (simInVfo == false), "after BYE, TUNE was answered ('%s') or obeyed", txt);

		simZone = 0;
		simTuneTo(simCodeplugFind(1));
		simPowerMw = 25000;
		pcForget();
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("17. The radio's sound for the companion: AUDIO, the frames of sound, and what ends them\n");
	{
		static const uint8_t radioInfoRead[8] = { 'R', 9, 0, 0, 0, 0, 0, 0 };
		static const uint8_t cpsBegin[8] = { 'C', 254, 0, 0, 0, 0, 0, 0 };
		const char *txt;
		const char *answer;
		const char *got;
		uint8_t frame[USB_AUDIO_FRAME_SIZE];
		int16_t block[USB_AUDIO_FRAME_SAMPLES];
		double amp;
		double share;
		uint32_t lost;
		int start, mid, n, k, wrong, far, seq, failuresBefore = failures;

		for (int i = 0; i < 36000; i++) { simPass(false); } // a session left over from before is allowed to end
		simChannelBusy = false;
		simMenuOpen = false;
		simInVfo = false;
		simScanSet(KISS_SCAN_OFF);
		simZone = 0;
		simTuneTo(simCodeplugFind(1));
		simOwnCall = "KK7TST";
		simPcReading = true;
		nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;
		simAdcFeed = FEED_AUDIO;
		simCodecFeed = FEED_SILENT;
		simAdcBias = 2048;
		fmAudioTapSetSource(FM_TAP_SOURCE_ADC);
		for (int i = 0; i < 50; i++) { simPass(false); }
		pcForget();

		// --- The queue by itself. Every sample there is, against the standard's own encoder
		usbAudioSetOn(true);
		wrong = far = 0;
		for (int v = -32768; v <= 32767; )
		{
			for (int i = 0; i < (int) USB_AUDIO_FRAME_SAMPLES; i++) { block[i] = (int16_t)((v <= 32767) ? v++ : 0); }
			usbAudioPutSamples(USB_AUDIO_SOURCE_FM, block, USB_AUDIO_FRAME_SAMPLES);
			if (usbAudioPeek(frame) != (int) USB_AUDIO_FRAME_SIZE) { wrong += 1000; break; }
			usbAudioTaken();
			for (int i = 0; i < (int) USB_AUDIO_FRAME_SAMPLES; i++)
			{
				int was = block[i];
				int back = muLawDecode(frame[USB_AUDIO_HEADER_SIZE + i]);
				int size = ((was < 0) ? -was : was);

				if (frame[USB_AUDIO_HEADER_SIZE + i] != muLawReference(block[i])) { wrong++; }
				// A sample comes back within a sixteenth of its size: the step of the range it fell in
				if ((size <= 32635) && (abs(back - was) > (((size + 132) / 16) + 1))) { far++; }
			}
		}
		CHECK(wrong == 0, "%d samples were not encoded as G.711 mu-law says", wrong);
		CHECK(far == 0, "%d samples came back further off than mu-law allows", far);
		CHECK(usbAudioPeek(frame) == 0, "a frame was left in the queue after every one was taken");

		// Four frames wait, the fifth and sixth are dropped and counted, and their numbers go with them
		lost = usbAudioGetLost();
		for (int i = 0; i < (int) USB_AUDIO_FRAME_SAMPLES; i++) { block[i] = 1000; }
		usbAudioPutSamples(USB_AUDIO_SOURCE_FM, block, USB_AUDIO_FRAME_SAMPLES);
		usbAudioPeek(frame);
		seq = frame[0];
		for (int f = 1; f < 6; f++) { usbAudioPutSamples(USB_AUDIO_SOURCE_FM, block, USB_AUDIO_FRAME_SAMPLES); }
		CHECK(usbAudioGetLost() == (lost + 2U), "six frames into a queue of four: %lu dropped", (unsigned long)(usbAudioGetLost() - lost));
		n = 0;
		while (usbAudioPeek(frame) > 0)
		{
			CHECK(frame[0] == (uint8_t)(seq + n), "the frame in place %d has number %d, expected %d", n, frame[0], (uint8_t)(seq + n));
			usbAudioTaken();
			n++;
		}
		CHECK(n == 4, "%d frames waited, expected 4", n);
		usbAudioPutSamples(USB_AUDIO_SOURCE_FM, block, USB_AUDIO_FRAME_SAMPLES);
		CHECK((usbAudioPeek(frame) > 0) && (frame[0] == (uint8_t)(seq + 6)), "the frame after two dropped has number %d, expected %d", frame[0], (uint8_t)(seq + 6));
		usbAudioTaken();

		// Half a frame is never finished with samples from later, or from somewhere else
		for (int i = 0; i < (int) USB_AUDIO_FRAME_SAMPLES; i++) { block[i] = 1000; }
		usbAudioPutSamples(USB_AUDIO_SOURCE_FM, block, 80);
		usbAudioSetOn(false);
		usbAudioPutSamples(USB_AUDIO_SOURCE_FM, block, 80); // passed over: off
		usbAudioSetOn(true);
		CHECK(usbAudioPeek(frame) == 0, "samples put in while off made a frame");
		for (int i = 0; i < (int) USB_AUDIO_FRAME_SAMPLES; i++) { block[i] = -3000; }
		usbAudioPutSamples(USB_AUDIO_SOURCE_FM, block, USB_AUDIO_FRAME_SAMPLES);
		CHECK((usbAudioPeek(frame) > 0) && (muLawDecode(frame[USB_AUDIO_HEADER_SIZE]) < -2800) && (muLawDecode(frame[USB_AUDIO_FRAME_SIZE - 1]) < -2800),
				"half a frame from before switching off was finished afterwards");
		usbAudioTaken();
		CHECK(usbAudioPeek(frame) == 0, "the half frame made a frame of its own");
		for (int i = 0; i < (int) USB_AUDIO_FRAME_SAMPLES; i++) { block[i] = 1000; }
		usbAudioPutSamples(USB_AUDIO_SOURCE_FM, block, 80);
		{
			uint8_t bytes[2 * USB_AUDIO_FRAME_SAMPLES];

			for (int i = 0; i < (int) USB_AUDIO_FRAME_SAMPLES; i++) { bytes[2 * i] = 0x18; bytes[(2 * i) + 1] = 0xFC; } // -1000, low byte first
			usbAudioPutBytes(USB_AUDIO_SOURCE_DMR, bytes, USB_AUDIO_FRAME_SAMPLES);
		}
		CHECK((usbAudioPeek(frame) > 0) && (frame[1] == USB_AUDIO_SOURCE_DMR) && (abs(muLawDecode(frame[USB_AUDIO_HEADER_SIZE]) + 1000) < 64) && (abs(muLawDecode(frame[USB_AUDIO_FRAME_SIZE - 1]) + 1000) < 64),
				"a frame begun on FM was finished with a DMR call's samples, or the bytes were read the wrong way round");
		usbAudioTaken();

		// Switching off drops what waits
		usbAudioPutSamples(USB_AUDIO_SOURCE_FM, block, USB_AUDIO_FRAME_SAMPLES);
		usbAudioSetOn(false);
		usbAudioSetOn(true);
		CHECK(usbAudioPeek(frame) == 0, "a frame from before switching off was still waiting after");
		usbAudioSetOn(false);

		// --- Only the companion, during its session, is answered or sent any sound
		txt = pcAsk("AUDIO on", "AUDIO");
		CHECK((txt[0] == 0) && (usbAudioIsOn() == false), "without HELLO, AUDIO was answered ('%s') or obeyed", txt);
		nonVolatileSettings.bitfieldOptions |= BIT_USB_KISS; // another APRS program has the link by the setting
		txt = pcAsk("AUDIO on", "AUDIO");
		CHECK((txt[0] == 0) && (usbAudioIsOn() == false), "with the USB KISS setting alone, AUDIO was answered ('%s') or obeyed", txt);
		audioLen = 0;
		genTone(1000.0, 0.0, 500, 8000.0);
		start = simPcInLen;
		playHeard(true);
		pcSound(start, simPcInLen);
		CHECK(soundFrames == 0, "with the USB KISS setting alone, %d frames of sound went to the PC", soundFrames);
		nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;
		pcForget();

		// --- A session that has not asked gets none, and INFO says so
		pcSay("HELLO v=1");
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " au=0 ") != NULL, "INFO before the sound is asked for: '%s'", txt);
		start = simPcInLen;
		playHeard(true);
		pcSound(start, simPcInLen);
		CHECK(soundFrames == 0, "%d frames of sound went to a companion that had not asked", soundFrames);

		// --- DCON: the radio starting when its DC supply comes back, kept as an option bit and said in INFO only when on
		CHECK(strstr(txt, " dcon=") == NULL, "INFO says dcon before it was set: '%s'", txt);
		txt = pcAsk("DCON on", "DCON");
		CHECK((strcmp(txt, "DCON ok") == 0) && settingsIsOptionBitSet(BIT_POWER_ON_WITH_DC), "DCON on: '%s'", txt);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " dcon=1 ") != NULL, "INFO straight after DCON on: '%s'", txt);
		txt = pcAsk("DCON maybe", "DCON");
		CHECK((strcmp(txt, "DCON no bad request") == 0) && settingsIsOptionBitSet(BIT_POWER_ON_WITH_DC), "DCON maybe: '%s'", txt);
		txt = pcAsk("DCON off", "DCON");
		CHECK((strcmp(txt, "DCON ok") == 0) && (settingsIsOptionBitSet(BIT_POWER_ON_WITH_DC) == false), "DCON off: '%s'", txt);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " dcon=") == NULL, "INFO straight after DCON off: '%s'", txt);

		// --- TOT and LATCH (link version 19): the radio's own time-out timer, which is never off, and the PTT latch;
		//     both kept in the option bits and said in INFO, the latch only while it is on
		{
			static const int tots[] = { 60, 120, 180, 300 };
			static const char *bad[] = { "TOT", "TOT s=0", "TOT s=90", "TOT s=600", "TOT s=-60", "TOT s=five" };
			uint32_t others = (nonVolatileSettings.bitfieldOptions & ~TX_LIMIT_MASK);
			char want[16];

			CHECK((strstr(txt, " tot=300 ") != NULL) && (strstr(txt, " latch=") == NULL) && (txLimitSeconds() == 300U), "INFO before TOT or LATCH was asked: '%s'", txt);
			for (int k = 0; k < 4; k++)
			{
				snprintf(want, sizeof(want), "TOT s=%d", tots[k]);
				txt = pcAsk(want, "TOT");
				CHECK((strcmp(txt, "TOT ok") == 0) && (txLimitSeconds() == (uint16_t) tots[k]) && ((nonVolatileSettings.bitfieldOptions & ~TX_LIMIT_MASK) == others),
						"%s: '%s', the timer %u s, the other options %08lx", want, txt, (unsigned) txLimitSeconds(), (unsigned long) (nonVolatileSettings.bitfieldOptions & ~TX_LIMIT_MASK));
				txt = pcAwaitInfo(100);
				snprintf(want, sizeof(want), " tot=%d ", tots[k]);
				CHECK(strstr(txt, want) != NULL, "INFO straight after TOT s=%d: '%s'", tots[k], txt);
			}
			(void) pcAsk("TOT s=180", "TOT");
			(void) pcAwaitInfo(100);
			for (int k = 0; k < 6; k++)
			{
				txt = pcAsk(bad[k], "TOT");
				CHECK((strcmp(txt, "TOT no bad request") == 0) && (txLimitSeconds() == 180U), "%s: '%s', the timer %u s", bad[k], txt, (unsigned) txLimitSeconds());
			}

			// A channel's own timer counts when it is the shorter of the two.
			simChannel.tot = 4;  // 60 seconds
			CHECK(txLimitNow() == 60U, "a channel with a 60 s timer of its own, the radio's at 180 s: %u s", (unsigned) txLimitNow());
			simChannel.tot = 40; // ten minutes
			CHECK(txLimitNow() == 180U, "a channel with a ten-minute timer of its own, the radio's at 180 s: %u s", (unsigned) txLimitNow());
			simChannel.tot = 0;
			CHECK(txLimitNow() == 180U, "a channel without a timer of its own, the radio's at 180 s: %u s", (unsigned) txLimitNow());
			(void) pcAsk("TOT s=300", "TOT");
			(void) pcAwaitInfo(100);

			txt = pcAsk("LATCH on", "LATCH");
			CHECK((strcmp(txt, "LATCH ok") == 0) && settingsIsOptionBitSet(BIT_PTT_LATCH), "LATCH on: '%s'", txt);
			txt = pcAwaitInfo(100);
			CHECK((strstr(txt, " latch=1 ") != NULL) && (strstr(txt, " tot=300 ") != NULL), "INFO straight after LATCH on: '%s'", txt);
			txt = pcAsk("LATCH maybe", "LATCH");
			CHECK((strcmp(txt, "LATCH no bad request") == 0) && settingsIsOptionBitSet(BIT_PTT_LATCH), "LATCH maybe: '%s'", txt);
			settingsSetOptionBit(BIT_PTT_LATCH, false); // as the radio's own Radio options does
			txt = pcAwaitInfo(1500);
			CHECK((txt[0] != 0) && (strstr(txt, " latch=") == NULL), "the latch switched off at the radio: no INFO said so ('%s')", txt);
			txt = pcAsk("LATCH on", "LATCH");
			(void) pcAwaitInfo(100);
			txt = pcAsk("LATCH off", "LATCH");
			CHECK((strcmp(txt, "LATCH ok") == 0) && (settingsIsOptionBitSet(BIT_PTT_LATCH) == false), "LATCH off: '%s'", txt);
			txt = pcAwaitInfo(100);
			CHECK(strstr(txt, " latch=") == NULL, "INFO straight after LATCH off: '%s'", txt);
		}

		// --- AUDIO on: answered, INFO follows, and a tone the radio hears reaches the PC whole
		txt = pcAsk("AUDIO on", "AUDIO");
		CHECK((strcmp(txt, "AUDIO ok") == 0) && usbAudioIsOn(), "AUDIO on: '%s'", txt);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " au=1 ") != NULL, "INFO straight after AUDIO on: '%s'", txt);
		txt = pcAsk("AUDIO on", "AUDIO");
		CHECK((strcmp(txt, "AUDIO ok") == 0) && usbAudioIsOn(), "AUDIO on, asked again: '%s'", txt);

		audioLen = 0;
		genTone(1000.0, 0.0, 1000, 8000.0);
		lost = usbAudioGetLost();
		start = simPcInLen;
		playHeard(true);
		pcSound(start, simPcInLen);
		CHECK((soundFrames >= 49) && (soundFrames <= 50), "a second of sound came as %d frames, expected 50 (49 when the first block came before the capture)", soundFrames);
		CHECK((soundBad == 0) && (soundGaps == 0) && (soundMixed == 0) && (usbAudioGetLost() == lost), "the sound: %d frames of the wrong length, %d missing, %d dropped by the radio", soundBad, soundGaps, (int)(usbAudioGetLost() - lost));
		CHECK(soundSource == (int) USB_AUDIO_SOURCE_FM, "the sound says it came from %d, expected FM", soundSource);
		share = toneShare(&soundPcm[160], (soundLen - 320), 1000.0, &amp);
		CHECK((share > 0.99) && (amp > 7200.0) && (amp < 8800.0), "the tone as the PC has it: %.1f%% of the sound, amplitude %.0f (sent at 8000)", (share * 100.0), amp);
		CHECK(soundEscapes > 0, "no byte of the sound was C0 or DB: the escaping was not tried");
		CHECK(usbAudioPeek(frame) == 0, "sound was still waiting in the radio after the squelch closed");
		printf("  1kHz for a second: %d frames, %.2f%% of what arrived is the tone, amplitude %.0f, %d bytes escaped\n", soundFrames, (share * 100.0), amp, soundEscapes);

		// --- A tone squelch that does not open: the decoders hear it, the speaker does not, nor the PC
		fmAudioTapGetStatus(&st);
		n = (int) st.adcBlocks;
		start = simPcInLen;
		playHeard(false);
		pcSound(start, simPcInLen);
		fmAudioTapGetStatus(&st);
		CHECK(((int) st.adcBlocks - n) >= 45, "the capture did not run with the speaker off: %d blocks", ((int) st.adcBlocks - n));
		CHECK(soundFrames == 0, "%d frames of sound went to the PC while the radio's speaker was off", soundFrames);

		// --- A packet in the sound still reaches the PC as a packet, and STAT still comes
		audioLen = 0;
		modPacket("W7ABC-9", "APRS", NULL, ">a packet, and the sound of it");
		genTone(1200.0, 0.0, 600, 6000.0);
		pcAwaitPackets(1);
		pcForget();
		n = pcPackets;
		start = simPcInLen;
		playHeard(true);
		mid = pcCountStats(1);
		pcSound(start, simPcInLen);
		CHECK(mid >= 1, "no STAT in %d ms of sound", (audioLen / 8));
		CHECK((soundFrames >= ((audioLen / 160) - 1)) && (soundGaps == 0), "a packet and a tone: %d frames of sound of %d, %d missing", soundFrames, (audioLen / 160), soundGaps);
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		pcRead = start; // the packet came among the sound: look at it all again
		pcAwaitPackets(1);
		CHECK(pcPackets == (n + 1), "the packet heard with the sound on reached the PC %d times", (pcPackets - n));
		pcForget();

		// --- The PC stops collecting for 300ms in the middle: sound is lost, the radio does not wait, and the numbers show the gap
		audioLen = 0;
		genTone(700.0, 0.0, 1000, 8000.0);
		lost = usbAudioGetLost();
		start = simPcInLen;
		playPos = 0;
		simChannelBusy = true;
		mid = start;
		for (int ms = 0; playPos < audioLen; ms++)
		{
			simPcReading = ((ms < 300) || (ms >= 600));
			if (ms == 600) { mid = simPcInLen; } // the PC is back: what it is sent from here on
			simPass(true);
		}
		simPcReading = true;
		simChannelBusy = false;
		for (int i = 0; i < 100; i++) { simPass(false); }
		// One frame was already with the USB hardware when the PC went away,
		// and nothing takes it back: the PC gets that one first. What waited
		// in the radio behind it would be 300ms old by then, and is not sent:
		// the next frame is one of the last the radio made.
		pcSound(start, mid);
		n = soundLastSeq;
		pcSound(mid, simPcInLen);
		CHECK((soundFrames > 1) && ((int)(uint8_t)(soundFirstSeq - n) == 1) && ((int)(uint8_t)(soundSecondSeq - n) >= 10),
				"the PC came back to sound from before it went: the frames it was sent first are %d and %d after the last it had, of 15 made meanwhile",
				(int)(uint8_t)(soundFirstSeq - n), (int)(uint8_t)(soundSecondSeq - n));
		printf("  the frames sent first when the PC came back: %d and %d after the last before it went\n", (int)(uint8_t)(soundFirstSeq - n), (int)(uint8_t)(soundSecondSeq - n));
		pcSound(start, simPcInLen);
		CHECK((soundGaps >= 10) && (soundGaps <= 20) && (usbAudioGetLost() > lost), "300ms with the PC not collecting: %d frames missing by their numbers, %d dropped for want of room",
				soundGaps, (int)(usbAudioGetLost() - lost));
		CHECK(((soundFrames + soundGaps) >= 49) && ((soundFrames + soundGaps) <= 50) && (soundBad == 0), "after the PC came back: %d frames and %d missing do not make the second that was sent", soundFrames, soundGaps);
		printf("  the PC away for 300ms: %d frames arrived, %d lost\n", soundFrames, soundGaps);

		// --- The main loop away for two seconds while a station talks, as when the radio's own beacon waits for the channel
		// to clear: the interrupts go on making sound, four frames wait and the rest are dropped. The four are two
		// seconds old when the loop comes back, and are not sent then.
		audioLen = 0;
		genTone(600.0, 0.0, 3000, 8000.0);
		lost = usbAudioGetLost();
		start = simPcInLen;
		playPos = 0;
		simChannelBusy = true;
		for (int i = 0; i < 500; i++) { simPass(true); }
		pcSound(start, simPcInLen);
		n = soundLastSeq;
		mid = simPcInLen;
		for (int i = 0; i < 100; i++) { simMillis += 20U; simDeliverBlock(true); }
		CHECK((usbAudioGetLost() - lost) >= 95U, "the main loop away for 2s: %d frames dropped for want of room, expected 96", (int)(usbAudioGetLost() - lost));
		while (playPos < audioLen) { simPass(true); }
		simChannelBusy = false;
		for (int i = 0; i < 100; i++) { simPass(false); }
		pcSound(mid, simPcInLen);
		// (The frame made in the loop's last pass was with the USB hardware when it left, and comes first.)
		k = (((uint8_t)(soundFirstSeq - n) == 1U) ? soundSecondSeq : soundFirstSeq);
		CHECK((soundFrames > 20) && ((int)(uint8_t)(k - n) >= 97), "the main loop came back to sound from before it left: the first frame made while it was away that was sent is %d after the last, of 100 made meanwhile",
				(int)(uint8_t)(k - n));
		printf("  the main loop away for 2s: sound resumes %d frames on from the last before, %d dropped\n", (int)(uint8_t)(k - n), (int)(usbAudioGetLost() - lost));

		// --- The microphone's button between two passes of the main loop: the capture still runs and the speaker's
		// switch still says on until the next pass, and a block of samples that completes in between is not the receiver's
		audioLen = 0;
		genTone(900.0, 0.0, 1000, 8000.0);
		playPos = 0;
		simChannelBusy = true;
		for (int i = 0; i < 300; i++) { simPass(true); }
		CHECK(usbAudioPeek(frame) == 0, "sound was waiting in the radio although the PC collects");
		simDeliverBlock(true);
		CHECK(usbAudioPeek(frame) > 0, "a block of the receiver's sound between two passes was not kept for the PC");
		simPass(true);
		trxTransmissionEnabled = true; // uiTxScreen.c: trxSetTX(), in the middle of a pass
		simDeliverBlock(true);
		CHECK(usbAudioPeek(frame) == 0, "a block of samples from after the microphone's button was pressed was kept for the PC as the receiver's sound");
		trxTransmissionEnabled = false;
		trxIsTransmitting = true;
		simDeliverBlock(true);
		CHECK(usbAudioPeek(frame) == 0, "a block of samples from while the radio transmitted was kept for the PC as the receiver's sound");
		trxIsTransmitting = false;
		simChannelBusy = false;
		for (int i = 0; i < 200; i++) { simPass(false); }
		pcForget();

		// --- A DMR call, as sound.c hands it over
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		simMode = RADIO_MODE_DIGITAL;
		audioLen = 0;
		genTone(500.0, 0.0, 500, 6000.0);
		start = simPcInLen;
		playDmrCall();
		pcSound(start, simPcInLen);
		share = toneShare(soundPcm, soundLen, 500.0, &amp);
		CHECK((soundFrames == 25) && (soundGaps == 0) && (soundBad == 0), "half a second of a DMR call: %d frames, %d missing", soundFrames, soundGaps);
		CHECK((soundSource == (int) USB_AUDIO_SOURCE_DMR) && (soundMixed == 0), "the call's sound says it came from %d, expected DMR", soundSource);
		CHECK((share > 0.99) && (amp > 5700.0) && (amp < 6300.0), "the call's tone as the PC has it: %.1f%% of the sound, amplitude %.0f (sent at 6000)", (share * 100.0), amp);
		simMode = RADIO_MODE_ANALOG;
		for (int i = 0; i < 1200; i++) { simPass(false); } // INFO says FM again
		pcForget();

		// --- Five and a half seconds without a break: the frames' numbers go round past 255
		audioLen = 0;
		genTone(440.0, 0.0, 5500, 5000.0);
		start = simPcInLen;
		playHeard(true);
		pcSound(start, simPcInLen);
		CHECK((soundFrames >= 274) && (soundGaps == 0) && (soundBad == 0), "five and a half seconds of sound: %d frames, %d missing", soundFrames, soundGaps);
		CHECK(soundLastSeq != ((soundFirstSeq + soundFrames - 1)), "the numbers did not go round: first %d, last %d", soundFirstSeq, soundLastSeq);
		CHECK(soundLastSeq == ((soundFirstSeq + soundFrames - 1) & 0xFF), "the frames' numbers: first %d, last %d, %d frames", soundFirstSeq, soundLastSeq, soundFrames);
		share = toneShare(&soundPcm[160], (soundLen - 320), 440.0, &amp);
		CHECK((share > 0.99) && (amp > 4500.0) && (amp < 5500.0) && (soundEscapes >= 10), "the long tone as the PC has it: %.1f%% of the sound, amplitude %.0f (sent at 5000), %d bytes escaped", (share * 100.0), amp, soundEscapes);
		printf("  440Hz for five and a half seconds: %d frames, %.2f%% tone, amplitude %.0f, %d bytes escaped\n", soundFrames, (share * 100.0), amp, soundEscapes);

		// --- The CPS's request for what the radio is, in the middle of the sound: answered whole, and no sound for a second after
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		audioLen = 0;
		genTone(1000.0, 0.0, 2000, 8000.0);
		start = simPcInLen;
		mid = far = 0;
		playPos = 0;
		simChannelBusy = true;
		for (int ms = 0; playPos < audioLen; ms++)
		{
			if (ms == 400) { usbFromPc(radioInfoRead, 8, 64, false); }
			if (ms == 405) { mid = simPcInLen; }   // the answer has gone, and whatever was on its way before it
			if (ms == 1390) { far = simPcInLen; }
			simPass(true);
		}
		simChannelBusy = false;
		for (int i = 0; i < 100; i++) { simPass(false); }
		n = -1;
		for (int i = start; (i + 49) <= mid; i++) { if (pcGotRadioInfo(i)) { n = i; break; } }
		CHECK(n >= 0, "the radio-information read was not answered whole in the middle of the sound");
		pcSound(mid, far);
		CHECK(soundFrames == 0, "%d frames of sound in the second after a request from the CPS", soundFrames);
		pcSound(far, simPcInLen);
		CHECK(soundFrames >= 25, "the sound did not come back after the CPS's request: %d frames", soundFrames);
		share = toneShare(soundPcm, soundLen, 1000.0, &amp);
		CHECK((share > 0.99) && (soundGaps == 0), "the sound after the CPS's request: %.1f%% tone, %d missing", (share * 100.0), soundGaps);
		pcForget();

		// --- A frame from the PC goes out as before with the sound on, and none of it is sound of the radio's own transmission
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		start = simPcInLen;
		got = pcTransmit("KK7TST", "APOG77", NULL, ">sent with the sound on", &answer);
		CHECK((strcmp(answer, "TX ok") == 0) && (strcmp(got, ">sent with the sound on") == 0), "a frame from the PC with the sound on: '%s', heard '%s'", answer, got);
		pcSound(start, simPcInLen);
		CHECK(soundFrames == 0, "%d frames of sound while the radio sent a packet of the PC's", soundFrames);
		finishTransmission();
		pcForget();

		// --- The other route, when that is the one the decoders listen to
		simCodecFeed = FEED_AUDIO;
		simAdcFeed = FEED_SILENT;
		fmAudioTapSetSource(FM_TAP_SOURCE_CODEC);
		for (int i = 0; i < 50; i++) { simPass(false); }
		audioLen = 0;
		genTone(1000.0, 0.0, 600, 8000.0);
		start = simPcInLen;
		playHeard(true);
		pcSound(start, simPcInLen);
		share = toneShare(&soundPcm[160], (soundLen - 320), 1000.0, &amp);
		CHECK((soundFrames >= 28) && (soundGaps == 0) && (share > 0.99) && (amp > 7200.0) && (amp < 8800.0), "through the codec route: %d frames, %d missing, %.1f%% tone, amplitude %.0f", soundFrames, soundGaps, (share * 100.0), amp);
		simCodecFeed = FEED_SILENT;
		simAdcFeed = FEED_AUDIO;
		fmAudioTapSetSource(FM_TAP_SOURCE_ADC);
		for (int i = 0; i < 50; i++) { simPass(false); }
		pcForget();

		// --- Anything but on or off is refused, and changes nothing
		txt = pcAsk("AUDIO loud", "AUDIO");
		CHECK((strcmp(txt, "AUDIO no bad request") == 0) && usbAudioIsOn(), "AUDIO loud: '%s'", txt);
		txt = pcAsk("AUDIO", "AUDIO");
		CHECK((strcmp(txt, "AUDIO no bad request") == 0) && usbAudioIsOn(), "AUDIO with nothing after it: '%s'", txt);

		// --- AUDIO off
		txt = pcAsk("AUDIO off", "AUDIO");
		CHECK((strcmp(txt, "AUDIO ok") == 0) && (usbAudioIsOn() == false), "AUDIO off: '%s'", txt);
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " au=0 ") != NULL, "INFO straight after AUDIO off: '%s'", txt);
		audioLen = 0;
		genTone(1000.0, 0.0, 500, 8000.0);
		start = simPcInLen;
		playHeard(true);
		pcSound(start, simPcInLen);
		CHECK(soundFrames == 0, "%d frames of sound after AUDIO off", soundFrames);

		// --- The sound ends with the session: BYE, and the next program has to ask for itself
		pcAsk("AUDIO on", "AUDIO");
		CHECK(usbAudioIsOn(), "AUDIO on before BYE was not obeyed");
		pcSay("BYE");
		for (int i = 0; i < 50; i++) { simPass(false); }
		CHECK(usbAudioIsOn() == false, "the sound stayed on after BYE");
		start = simPcInLen;
		playHeard(true);
		pcSound(start, simPcInLen);
		CHECK((soundFrames == 0) && (simPcInLen == start), "after BYE: %d frames of sound, %d bytes in all", soundFrames, (simPcInLen - start));
		pcForget(); // the INFO that followed AUDIO on is from before
		pcSay("HELLO v=1");
		txt = pcAwaitInfo(100);
		CHECK((strstr(txt, " au=0 ") != NULL) && (usbAudioIsOn() == false), "the sound came back with the next HELLO: '%s'", txt);

		// --- The CPS announcing itself
		txt = pcAsk("AUDIO on", "AUDIO");
		CHECK(strcmp(txt, "AUDIO ok") == 0, "AUDIO on in the new session: '%s'", txt);
		CHECK(usbAudioIsOn(), "AUDIO on before the CPS was not obeyed");
		usbFromPc(cpsBegin, 8, 64, false);
		for (int i = 0; i < 50; i++) { simPass(false); }
		CHECK(usbAudioIsOn() == false, "the sound stayed on when the CPS announced itself");
		start = simPcInLen;
		playHeard(true);
		CHECK(simPcInLen == start, "%d bytes went to the PC while the CPS had the port and the radio heard something", (simPcInLen - start));

		// --- No HELLO for 35 seconds
		pcForget();
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		pcAsk("AUDIO on", "AUDIO");
		CHECK(usbAudioIsOn(), "AUDIO on before the silence was not obeyed");
		for (int i = 0; i < 34000; i++) { simPass(false); }
		CHECK(usbAudioIsOn(), "the sound went off before the session's 35 seconds were up");
		for (int i = 0; i < 2000; i++) { simPass(false); }
		CHECK(usbAudioIsOn() == false, "the sound stayed on after a session ended for want of a HELLO");

		// --- Hotspot mode
		pcForget();
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		pcAsk("AUDIO on", "AUDIO");
		settingsUsbMode = USB_MODE_HOTSPOT;
		for (int i = 0; i < 5; i++) { simPass(false); }
		CHECK(usbAudioIsOn() == false, "the sound stayed on in hotspot mode");
		settingsUsbMode = USB_MODE_CPS;
		pcSay("BYE");
		for (int i = 0; i < 300; i++) { simPass(false); }

		fmAudioTapSetSource(FM_TAP_SOURCE_AUTO);
		for (int i = 0; i < 50; i++) { simPass(false); }
		audioLen = 0;
		pcForget();
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("18. The PC's sound on the air: PTT, the frames of sound, and what ends a transmission\n");
	{
		int failuresBefore = failures;
		const char *txt;
		int cycles;
		int peak;
		int n;

		pcForget();
		pcSay("HELLO v=1");
		txt = pcAwaitInfo(100);
		CHECK(strstr(txt, " v=29 ") != NULL, "INFO does not say link version 29: '%s'", txt);
		simMode = RADIO_MODE_ANALOG;
		simChannelBusy = false;

		// --- Refused while a packet from the PC waits for the channel (DMR: further down)
		simChannelBusy = true;
		pcSendFrame("KD7YCX-9", "APRS", NULL, ">waiting");
		for (int i = 0; i < 20; i++) { simPass(false); }
		txt = pcAsk("PTT on", "PTT");
		CHECK((strcmp(txt, "PTT no sending") == 0) && (trxTransmissionEnabled == false), "PTT on with a packet waiting: '%s'", txt);
		simChannelBusy = false;
		txt = pcAwaitTx(5000);
		CHECK(strcmp(txt, "TX ok") == 0, "the packet that waited: '%s'", txt);
		for (int i = 0; i < 300; i++) { simPass(false); }
		txt = pcAsk("PTT bogus", "PTT");
		CHECK(strcmp(txt, "PTT no bad request") == 0, "PTT bogus: '%s'", txt);

		// --- PTT on keys the radio through its own transmit screen, as its PTT
		//     button does (on the air, keying it directly put out no power on a
		//     channel the radio's own PTT had not keyed first: user, 7 December
		//     2026), then the microphone is off and the beep pin's input on
		simPwmLogLen = 0;
		pttPhase = 0.0;
		n = simTxScreenKeyUps;
		txt = pcAsk("PTT on", "PTT");
		CHECK(strcmp(txt, "PTT ok") == 0, "PTT on: '%s'", txt);
		for (int i = 0; (i < 20) && (simPwmOn == false); i++) { simPass(false); }
		CHECK((simTxScreenKeyUps == (n + 1)) && (simMenuNumber == UI_TX_SCREEN) && pcTxPttHeld(), "on FM the PC's PTT did not key the radio through its transmit screen (screen keyed %d times, menu %d, held %d)",
				simTxScreenKeyUps - n, simMenuNumber, pcTxPttHeld());
		CHECK(trxTransmissionEnabled && (simLedRed == 1) && simPwmOn, "PTT on did not key the radio and start the pin (keyed %d, red %d, pin %d)", trxTransmissionEnabled, simLedRed, simPwmOn);
		CHECK(simRegE0 == 0x8B, "the codec register while the PC transmits is %02X, not 8B", simRegE0);
		txt = pcAsk("PTT on", "PTT");
		CHECK((strcmp(txt, "PTT ok") == 0) && pcTxIsOn(), "PTT on, asked again: '%s'", txt);

		// --- A second of a 1kHz tone, then PTT off: all of it is played, then the radio unkeys
		pcStreamTone(50, 1000.0, 16000.0);
		CHECK(trxTransmissionEnabled, "the radio unkeyed while the PC was still sending");
		txt = pcAsk("PTT off", "PTT");
		CHECK(strcmp(txt, "PTT ok") == 0, "PTT off: '%s'", txt);
		for (n = 0; (n < 1000) && trxTransmissionEnabled; n++) { simPass(false); }
		CHECK((trxTransmissionEnabled == false) && (trxIsTransmitting == false) && (simLedRed == 0) && (simPwmOn == false), "the radio was still keyed %d ms after PTT off", n);
		CHECK(n < 400, "the radio took %d ms to unkey after PTT off, with 150ms of sound waiting", n);
		CHECK(simRegE0 == 0x09, "the codec register after the PC's transmission is %02X, not as receive leaves it", simRegE0);
		pwmTone(&cycles, &peak);
		CHECK((cycles >= 999) && (cycles <= 1001), "a second of 1kHz played as %d cycles", cycles);
		CHECK((peak >= 255) && (peak <= 285), "a tone at half of full scale swung the pin by %d, not about 273", peak);
		CHECK(pcTxPwmTop() == 1125U, "PTT's carrier is a period of %u counts, not 1125 (64kHz)", (unsigned) pcTxPwmTop());
		pcLastPttDone[0] = 0;
		CHECK(pcCollect("PTT end", 300) == 0, "the radio said why it ended a transmission the PC's PTT off ended: '%s'", pcLines[0]);
		CHECK(strcmp(pcLastPttDone, "PTT done frames=50 lost=0 missed=0 gaps=0 skips=0 khz=64") == 0, "the report after the transmission: '%s'", pcLastPttDone);

		// --- Sound sent while the radio is not keyed for the PC is not kept for later
		pcStreamTone(5, 1000.0, 16000.0);
		simPwmLogLen = 0;
		pcAsk("PTT on", "PTT");
		for (int i = 0; i < 400; i++) { simPass(false); }
		pwmTone(&cycles, &peak);
		CHECK(cycles == 0, "sound sent before PTT on was played: %d cycles", cycles);

		// --- Let go and pressed again while the sound is still playing: it carries on
		pcStreamTone(20, 1000.0, 16000.0);
		pcAsk("PTT off", "PTT");
		txt = pcAsk("PTT on", "PTT");
		CHECK((strcmp(txt, "PTT ok") == 0) && trxTransmissionEnabled, "PTT on again straight after PTT off: '%s'", txt);
		pcStreamTone(10, 1000.0, 16000.0);
		pcAsk("PTT off", "PTT");
		for (n = 0; (n < 1000) && trxTransmissionEnabled; n++) { simPass(false); }
		pwmTone(&cycles, &peak);
		CHECK((trxTransmissionEnabled == false) && (cycles >= 599) && (cycles <= 601), "pressed again: %d cycles of 600, keyed %d", cycles, trxTransmissionEnabled);

		// --- The PC stops sending without letting go: the radio unkeys by itself, and says why
		pcAsk("PTT on", "PTT");
		pcStreamTone(10, 1000.0, 16000.0);
		n = pcCollect("PTT end", 3000);
		CHECK((n >= 1) && (strcmp(pcLines[n - 1], "PTT end no sound") == 0), "the PC went quiet: '%s'", ((n >= 1) ? pcLines[n - 1] : ""));
		CHECK(trxTransmissionEnabled == false, "the radio stayed keyed after the PC went quiet");

		// --- The channel's time-out timer
		simChannel.tot = 1; // 15 seconds
		pcAsk("PTT on", "PTT");
		pcStreamTone(740, 1000.0, 16000.0);
		CHECK(trxTransmissionEnabled, "the radio unkeyed before the time-out timer's 15 seconds");
		pcStreamTone(20, 1000.0, 16000.0);
		for (n = 0; (n < 200) && trxTransmissionEnabled; n++) { simPass(false); }
		CHECK(trxTransmissionEnabled == false, "the radio was still keyed after the time-out timer's 15 seconds");
		n = pcCollect("PTT end", 300);
		CHECK((n >= 1) && (strcmp(pcLines[n - 1], "PTT end time out") == 0), "the time-out timer: '%s'", ((n >= 1) ? pcLines[n - 1] : ""));
		simChannel.tot = 0;

		// --- The radio's own time-out timer, on a channel that has none (link version 19): set to a minute
		for (n = 0; n < 200; n++) { simPass(false); }
		CHECK(txLimitSetSeconds(60U) && (txLimitNow() == 60U), "the radio's own timer set to 60 s: %u s", (unsigned) txLimitNow());
		pcSay("HELLO"); // the session lasts 35 seconds from each
		(void) pcAwaitInfo(300);
		pcAsk("PTT on", "PTT");
		pcStreamTone(1000, 1000.0, 16000.0);
		pcSay("HELLO");
		pcStreamTone(1000, 1000.0, 16000.0);
		pcSay("HELLO");
		pcStreamTone(960, 1000.0, 16000.0);
		CHECK(trxTransmissionEnabled, "the radio unkeyed before its own time-out timer's 60 seconds, on a channel without one");
		pcStreamTone(60, 1000.0, 16000.0);
		for (n = 0; (n < 200) && trxTransmissionEnabled; n++) { simPass(false); }
		CHECK(trxTransmissionEnabled == false, "the radio was still keyed after its own time-out timer's 60 seconds, on a channel without one");
		n = pcCollect("PTT end", 300);
		CHECK((n >= 1) && (strcmp(pcLines[n - 1], "PTT end time out") == 0), "the radio's own time-out timer: '%s'", ((n >= 1) ? pcLines[n - 1] : ""));
		(void) txLimitSetSeconds(300U);

		// --- A touch of the radio itself ends it, and does nothing else until let go
		pcAsk("PTT on", "PTT");
		pcStreamTone(10, 1000.0, 16000.0);
		CHECK(pcTxRadioTouched(true, true), "the radio's PTT, pressed while the PC transmits, was not taken from the screen");
		for (n = 0; (n < 300) && trxTransmissionEnabled; n++) { simPass(false); CHECK(pcTxRadioTouched(false, true), "a key held after ending the PC's transmission reached the screen"); }
		CHECK(trxTransmissionEnabled == false, "the radio was still keyed for the PC after its own PTT was pressed");
		CHECK(pcTxRadioTouched(false, true) && pcTxRadioTouched(false, false), "the key's release reached the screen");
		CHECK(pcTxRadioTouched(true, true) == false, "a press after everything was let go did not reach the screen");
		n = pcCollect("PTT end", 300);
		CHECK((n >= 1) && (strcmp(pcLines[n - 1], "PTT end radio") == 0), "the radio's own key: '%s'", ((n >= 1) ? pcLines[n - 1] : ""));

		// --- Frames lost on the way are counted, by the steps in their numbers
		pcAsk("PTT on", "PTT");
		pcStreamTone(10, 1000.0, 16000.0);
		pttSeq += 3; // three frames the PC sent never arrived
		pcStreamTone(10, 1000.0, 16000.0);
		pcLastPttDone[0] = 0;
		pcAsk("PTT off", "PTT");
		for (n = 0; (n < 1000) && trxTransmissionEnabled; n++) { simPass(false); }
		pcCollect("PTT end", 300);
		CHECK(strcmp(pcLastPttDone, "PTT done frames=20 lost=0 missed=3 gaps=0 skips=0 khz=64") == 0, "three frames lost on the way: '%s'", pcLastPttDone);

		// --- The test page's tones on each carrier: a second of 1kHz on each,
		// and PTT keeps to its own
		{
			static const uint16_t tops[PC_TX_CARRIERS] = { 2250U, 1125U, 500U, 250U };

			for (uint8_t c = 0; c < PC_TX_CARRIERS; c++)
			{
				simPwmLogLen = 0;
				pcTxTestTone(PC_TX_TONE_SINE, c);
				for (int i = 0; i < 1100; i++) { simPass(false); }
				CHECK((pcTxPwmTop() == tops[c]) && ((pcTxPwmTop() * pcTxPwmPeriods()) == 9000U), "carrier %u: a period of %u counts and %u to a sample", (unsigned) c, (unsigned) pcTxPwmTop(), (unsigned) pcTxPwmPeriods());
				pcTxTestTone(PC_TX_TONE_OFF, 0);
				pwmTone(&cycles, &peak);
				CHECK((cycles >= 1000) && (cycles <= 1030) && (peak >= 420) && (peak <= 470), "carrier %u: the tone played as %d cycles, peak %d", (unsigned) c, cycles, peak);
			}
			simPwmLogLen = 0;
			pcTxTestTone(PC_TX_TONE_SQUARE, PC_TX_CARRIER_288K);
			for (int i = 0; i < 1100; i++) { simPass(false); }
			pcTxTestTone(PC_TX_TONE_OFF, 0);
			pwmTone(&cycles, &peak);
			CHECK((cycles >= 1000) && (cycles <= 1030) && (peak >= 540), "the square wave: %d cycles, peak %d", cycles, peak);
			CHECK(pcTxCarrierKhz() == 64U, "PTT's carrier after the test page: %u kHz", (unsigned) pcTxCarrierKhz());
		}

		// --- DMR: the PC's PTT is held for the transmit screen, which keys the
		//     radio; the encoder takes the PC's sound in place of the
		//     microphone's, halved, and the beep pin is left alone
		simMode = RADIO_MODE_DIGITAL;
		simPwmLogLen = 0;
		simDmrMicSamples = 0;
		pttPhase = 0.0;
		simRegE0 = 0x09;
		txt = pcAsk("PTT on", "PTT");
		CHECK((strcmp(txt, "PTT ok") == 0) && pcTxPttHeld() && pcTxDmrFeeding(), "PTT on on DMR: '%s' (held %d, feeding %d)", txt, pcTxPttHeld(), pcTxDmrFeeding());
		CHECK(simTxOn && trxTransmissionEnabled && (simPwmOn == false) && (simRegE0 == 0x09), "on DMR: transmit screen %d, keyed %d, pin %d, codec register %02X", simTxOn, trxTransmissionEnabled, simPwmOn, simRegE0);
		pcStreamTone(50, 1000.0, 16000.0);
		CHECK(trxTransmissionEnabled && pcTxPttHeld(), "on DMR the radio unkeyed while the PC was still sending");
		txt = pcAsk("PTT off", "PTT");
		CHECK(strcmp(txt, "PTT ok") == 0, "PTT off on DMR: '%s'", txt);
		for (n = 0; (n < 1500) && (simTxOn || pcTxDmrFeeding()); n++) { simPass(false); }
		CHECK((simTxOn == false) && (pcTxDmrFeeding() == false) && (pcTxPttHeld() == false) && (trxIsTransmitting == false), "on DMR the over was still going %d ms after PTT off", n);
		CHECK(n < 600, "on DMR the over took %d ms to end after PTT off", n);
		CHECK(simDmrMicSamples == 0, "the encoder took %d samples from the microphone during the PC's over", simDmrMicSamples);
		pwmTone(&cycles, &peak);
		CHECK((cycles >= 999) && (cycles <= 1001), "on DMR a second of 1kHz reached the encoder as %d cycles", cycles);
		CHECK((peak >= 127) && (peak <= 143), "on DMR a tone at half of full scale reached the encoder at %d, not about 137 (halved)", peak);
		pcLastPttDone[0] = 0;
		CHECK(pcCollect("PTT end", 300) == 0, "on DMR the radio said why it ended a transmission the PC's PTT off ended: '%s'", pcLines[0]);
		CHECK(strcmp(pcLastPttDone, "PTT done frames=50 lost=0 missed=0 gaps=0 skips=0 khz=0") == 0, "the report after the DMR over: '%s'", pcLastPttDone);
		for (int i = 0; i < 100; i++) { simPass(false); }
		CHECK(simDmrMicSamples == 0, "with the over ended, the microphone's samples were still replaced or counted (%d)", simDmrMicSamples);

		// --- Pressed again while the last over is still ending: busy, not keyed twice
		pcAsk("PTT on", "PTT");
		pcStreamTone(10, 1000.0, 16000.0);
		pcAsk("PTT off", "PTT");
		for (n = 0; (n < 1000) && pcTxIsOn(); n++) { simPass(false); }
		CHECK(simTxOn, "the transmit screen's end of the over is not there to test (%d ms)", n);
		txt = pcAsk("PTT on", "PTT");
		CHECK((strcmp(txt, "PTT no radio busy") == 0) && (pcTxPttHeld() == false), "PTT on while the DMR over was ending: '%s'", txt);
		for (int i = 0; i < 200; i++) { simPass(false); }

		// --- A touch of the radio itself lets go of the PTT at once
		pcAsk("PTT on", "PTT");
		pcStreamTone(10, 1000.0, 16000.0);
		CHECK(pcTxRadioTouched(true, true) && (pcTxPttHeld() == false), "on DMR the radio's own key did not let go of the PC's PTT at once");
		for (n = 0; (n < 300) && simTxOn; n++) { simPass(false); (void) pcTxRadioTouched(false, true); }
		(void) pcTxRadioTouched(false, false);
		CHECK(simTxOn == false, "on DMR the over went on after the radio's own key");
		n = pcCollect("PTT end", 300);
		CHECK((n >= 1) && (strcmp(pcLines[n - 1], "PTT end radio") == 0), "the radio's own key on DMR: '%s'", ((n >= 1) ? pcLines[n - 1] : ""));

		// --- The transmit screen ends the over itself: its time-out timer, a
		//     repeater that never woke. The PTT is let go and the PC told why.
		for (int k = 0; k < 2; k++)
		{
			for (int i = 0; i < 200; i++) { simPass(false); }
			pcAsk("PTT on", "PTT");
			pcStreamTone(10, 1000.0, 16000.0);
			simWaking = ((k == 0) ? WAKING_MODE_NONE : WAKING_MODE_FAILED);
			trxTransmissionEnabled = false; // as uiTxScreen.c does
			simDmrEndAt = simMillis;
			n = pcCollect("PTT end", 300);
			CHECK((n >= 1) && (strcmp(pcLines[n - 1], ((k == 0) ? "PTT end time out" : "PTT end no repeater")) == 0) && (pcTxPttHeld() == false),
					"the transmit screen ended the over (%s): '%s'", ((k == 0) ? "time-out" : "no repeater"), ((n >= 1) ? pcLines[n - 1] : ""));
			simWaking = WAKING_MODE_NONE;
		}

		// --- A screen that keeps the PTT for itself: not keyed, and said so
		for (int i = 0; i < 200; i++) { simPass(false); }
		simMenuOpen = true;
		txt = pcAsk("PTT on", "PTT");
		CHECK(strcmp(txt, "PTT ok") == 0, "PTT on on DMR with Radio Setup open: '%s'", txt);
		pcStreamTone(55, 1000.0, 16000.0);
		n = pcCollect("PTT end", 300);
		CHECK((n >= 1) && (strcmp(pcLines[n - 1], "PTT end not keyed") == 0) && (pcTxPttHeld() == false) && (trxTransmissionEnabled == false),
				"the transmit screen never came up: '%s'", ((n >= 1) ? pcLines[n - 1] : ""));
		simMenuOpen = false;
		for (int i = 0; i < 200; i++) { simPass(false); }
		CHECK(pcTxDmrFeeding() == false, "the encoder was left taking the PC's sound after an over that never started");

		// --- Refused on DMR as on FM: receive only; APRS packets stay FM only
		simChannelRxOnly = true;
		txt = pcAsk("PTT on", "PTT");
		CHECK((strcmp(txt, "PTT no RX only") == 0) && (pcTxPttHeld() == false), "PTT on on a receive-only DMR channel: '%s'", txt);
		simChannelRxOnly = false;
		CHECK((aprsSendCheck() != NULL) && (strcmp(aprsSendCheck(), "FM only") == 0), "APRS on DMR: '%s', not FM only", (aprsSendCheck() ? aprsSendCheck() : "(sent)"));
		simMode = RADIO_MODE_ANALOG;

		// --- The session ends: BYE, and the radio unkeys at once with nobody to tell
		pcAsk("PTT on", "PTT");
		pcStreamTone(5, 1000.0, 16000.0);
		pcSay("BYE");
		for (n = 0; (n < 300) && trxTransmissionEnabled; n++) { simPass(false); }
		CHECK(trxTransmissionEnabled == false, "the radio stayed keyed for the PC after BYE");
		txt = pcAsk("PTT on", "PTT");
		CHECK((txt[0] == 0) && (trxTransmissionEnabled == false), "without a session, PTT on was answered ('%s') or obeyed", txt);

		for (int i = 0; i < 300; i++) { simPass(false); }
		pcForget();
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("19. Acknowledgements: the radio answers a message to its own address by itself, unless the companion holds the link\n");
	{
		int failuresBefore = failures;
		const char *got;
		int keyUps;
		uint32_t heardAt;

		resetRouteChoice();
		simAdcFeed = FEED_AUDIO;
		simCodecFeed = FEED_SILENT;
		modSpaceAmp = 8000.0;
		modNoise = 0.0;
		simMode = RADIO_MODE_ANALOG;
		simChannelBusy = false;
		simChannel.aprsConfigIndex = 0;
		simAprsConfigCount = 0;
		simOwnCall = "KK7TST";
		for (int i = 0; i < 11000; i++) { simPass(false); } // whatever went before is well over

		// --- Answered after the digipeaters' copies have had their turn, from the radio's own address
		aprsDecodeClear();
		keyUps = simKeyUps;
		airPacket("W7MSG", "APRS", NULL, ":KK7TST   :Are you there?{7");
		CHECK((aprsDecodeGetCount() == 1) && aprsDecodeIsMessageForMe(0), "set-up: the message was not received");
		heardAt = simMillis;
		audioLen = 0;
		for (int i = 0; (i < 4000) && (simKeyUps == keyUps); i++) { simPass(false); }
		CHECK(simKeyUps == (keyUps + 1), "a message with an identifier was not acknowledged");
		CHECK((simMillis - heardAt) >= 1000U, "acknowledged %u ms after the message: before the digipeaters' copies", (unsigned)(simMillis - heardAt));
		finishTransmission();
		got = heard();
		CHECK((strcmp(got, ":W7MSG    :ack7") == 0) && (strcmp(heardFrom(), "KK7TST") == 0), "acknowledged with '%s' from '%s'", got, heardFrom());
		printf("  on the air: %s > %s\n", heardFrom(), got);

		// --- A copy straight after (a digipeater's): not answered again
		keyUps = simKeyUps;
		airPacket("W7MSG", "APRS", "WIDE1-1*", ":KK7TST   :Are you there?{7");
		audioLen = 0;
		for (int i = 0; i < 3000; i++) { simPass(false); }
		CHECK(simKeyUps == keyUps, "a digipeater's copy of a message already acknowledged was acknowledged again");

		// --- The "{MM}AA" form: the identifier ends at the second brace
		airPacket("W7MSG", "APRS", NULL, ":KK7TST   :and again{AB}CD");
		CHECK((aprsDecodeGetCount() >= 1) && (strcmp(aprsDecodeGetMessageId(0), "AB") == 0) && (strcmp(aprsDecodeGetMessageText(0), "and again") == 0),
				"'{AB}CD' read as identifier '%s', text '%s'", aprsDecodeGetMessageId(0), aprsDecodeGetMessageText(0));
		keyUps = simKeyUps;
		audioLen = 0;
		for (int i = 0; (i < 4000) && (simKeyUps == keyUps); i++) { simPass(false); }
		finishTransmission();
		got = heard();
		CHECK(strcmp(got, ":W7MSG    :ackAB") == 0, "'{AB}CD' acknowledged with '%s'", got);

		// --- A carriage return after the identifier (KJ7JC-9, 9 December): not part of it
		for (int i = 0; i < 11000; i++) { simPass(false); }
		airPacket("W7MSG", "APRS", NULL, ":KK7TST   :good{44\r");
		CHECK((aprsDecodeGetCount() >= 1) && (strcmp(aprsDecodeGetMessageId(0), "44") == 0),
				"'{44' and a carriage return read as identifier '%s'", aprsDecodeGetMessageId(0));
		keyUps = simKeyUps;
		audioLen = 0;
		for (int i = 0; (i < 4000) && (simKeyUps == keyUps); i++) { simPass(false); }
		finishTransmission();
		got = heard();
		CHECK(strcmp(got, ":W7MSG    :ack44") == 0, "'{44' and a carriage return acknowledged with '%s'", got);

		// --- No identifier: nothing to acknowledge
		for (int i = 0; i < 11000; i++) { simPass(false); }
		keyUps = simKeyUps;
		airPacket("W7MSG", "APRS", NULL, ":KK7TST   :no number on this one");
		audioLen = 0;
		for (int i = 0; i < 3000; i++) { simPass(false); }
		CHECK(simKeyUps == keyUps, "a message without an identifier was acknowledged");

		// --- With the SSID 9 from the APRS configuration: only KK7TST-9 is this radio
		memset(&simAprsConfig, 0, sizeof(simAprsConfig));
		memcpy(simAprsConfig.name, "Mobile", 6);
		simAprsConfig.senderSSID = 9;
		simAprsConfigCount = 1;
		aprsDecodeClear();
		keyUps = simKeyUps;
		airPacket("W7MSG", "APRS", NULL, ":KK7TST   :to the bare callsign{C1");
		airPacket("W7MSH", "APRS", NULL, ":KK7TST-7 :to another SSID{C2");
		CHECK((aprsDecodeGetCount() == 2) && !aprsDecodeIsMessageForMe(0) && !aprsDecodeIsMessageForMe(1), "a message to KK7TST or KK7TST-7 was taken as for KK7TST-9");
		audioLen = 0;
		for (int i = 0; i < 3000; i++) { simPass(false); }
		CHECK(simKeyUps == keyUps, "a message to another of this ham's stations was acknowledged");
		airPacket("W7MSG", "APRS", NULL, ":KK7TST-9 :to this one{C3");
		CHECK(aprsDecodeIsMessageForMe(0) && (strcmp(aprsDecodeGetMessageText(0), "to this one") == 0), "a message to KK7TST-9 was not taken as for this radio");
		audioLen = 0;
		for (int i = 0; (i < 4000) && (simKeyUps == keyUps); i++) { simPass(false); }
		finishTransmission();
		got = heard();
		CHECK((strcmp(got, ":W7MSG    :ackC3") == 0) && (strcmp(heardFrom(), "KK7TST-9") == 0), "KK7TST-9 acknowledged with '%s' from '%s'", got, heardFrom());

		// --- With the companion on the link it answers, so the radio does not
		pcForget();
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		CHECK(aprsKissCompanionIsOn(), "the companion's HELLO did not count as the companion on the link");
		keyUps = simKeyUps;
		airPacket("W7MSG", "APRS", NULL, ":KK7TST-9 :while the PC is on{C4");
		audioLen = 0;
		for (int i = 0; i < 3000; i++) { simPass(false); }
		CHECK(simKeyUps == keyUps, "the radio acknowledged a message while the companion held the link");
		pcSay("BYE");
		for (int i = 0; i < 300; i++) { simPass(false); }
		pcForget();
		simAprsConfigCount = 0;
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("\n20. Channel Watch: the radio goes to a saved channel when a signal comes up on it\n");
	{
		int failuresBefore = failures;
		int selects;
		int looks;
		int starts;
		char line[CHANNEL_WATCH_DIAG_SIZE];
		const uint32_t f52 = 14652000; // channel 2, Simplex 52

		simScanSet(KISS_SCAN_OFF);
		simMenuOpen = simTyping = false;
		simZone = 0;
		watchKnob(4); // a 70cm DMR channel: the watched channel is on the other band
		nonVolatileSettings.UNUSED_2 = 0;

		// --- Off: nothing moves
		simWatchAir = f52;
		watchRun(1500, false);
		CHECK((simChannelNumber == 4) && (channelWatchIsOn() == false) && (simWatchLooks == 0), "the radio moved, or looked, with Channel Watch off");
		simWatchAir = 0;

		// --- On, other band: the idle receiver sees it, the radio's own is never borrowed
		channelWatchSet(2, true);
		CHECK(channelWatchIsOn() && (channelWatchChannel() == 2) && ((uint16_t) nonVolatileSettings.UNUSED_2 == 0xAC01U), "the watched channel was not kept: %04X", (unsigned) (uint16_t) nonVolatileSettings.UNUSED_2);
		simWatchOwnBusy = true; // a DMR call is being heard on the radio's own channel all the while
		watchRun(3000, false);
		CHECK((simChannelNumber == 4) && (simWatchLooks == 0) && (simWatchIdleSets == 1), "quiet watched channel: on %d, %d looks, idle receiver set %d times", simChannelNumber, simWatchLooks, simWatchIdleSets);
		simWatchAir = f52;
		watchRun(200, false);
		CHECK((simChannelNumber == 2) && channelWatchIsVisiting() && (simWatchLooks == 0), "a signal on the other band did not bring the radio over while it was receiving: on %d, %d looks", simChannelNumber, simWatchLooks);
		simWatchOwnBusy = false;
		channelWatchDiagLine(line);
		printf("  diagnostics line: '%s'\n", line);
		CHECK((strlen(line) <= 21) && (strncmp(line, "WV", 2) == 0), "the diagnostics line is '%s'", line);

		// --- It stays while there is something to hear, and for 10 s after, then goes back
		watchRun(5000, false);
		simWatchAir = 0;
		watchRun(9800, false);
		CHECK((simChannelNumber == 2) && channelWatchIsVisiting(), "the radio left the watched channel before it had been quiet for 10 s");
		watchRun(400, false);
		CHECK((simChannelNumber == 4) && (simZone == 0) && (channelWatchIsVisiting() == false), "the radio did not go back after 10 s of quiet: on %d", simChannelNumber);

		// --- A key on the watched channel starts the 10 s again; so does transmitting there
		simWatchAir = f52;
		watchRun(200, false);
		simWatchAir = 0;
		watchRun(8000, false);
		watchRun(1, true);
		watchRun(8000, false);
		CHECK(simChannelNumber == 2, "a key on the watched channel did not keep the radio there");
		trxTransmissionEnabled = trxIsTransmitting = true;
		watchRun(4000, false);
		trxTransmissionEnabled = trxIsTransmitting = false;
		watchRun(9000, false);
		CHECK(simChannelNumber == 2, "an over on the watched channel did not keep the radio there");
		watchRun(1500, false);
		CHECK(simChannelNumber == 4, "the radio did not go back after the over");

		// --- Same band: looks, and only while the radio's own channel is quiet
		watchKnob(3); // 2m, as the watched channel is
		looks = simWatchLooks;
		watchRun(3000, false);
		CHECK(((simWatchLooks - looks) >= 6) && ((simWatchLooks - looks) <= 10) && (simChannelNumber == 3), "same band, quiet: %d looks in 3 s", (simWatchLooks - looks));
		simWatchOwnBusy = true;
		watchRun(400, false);
		looks = simWatchLooks;
		simWatchAir = f52;
		watchRun(5000, false);
		CHECK(((simWatchLooks - looks) == 0) && (simChannelNumber == 3), "same band: the receiver was borrowed (%d looks) while the radio was receiving", (simWatchLooks - looks));
		simWatchOwnBusy = false;
		watchRun(800, false);
		CHECK((simChannelNumber == 2) && channelWatchIsVisiting(), "same band: the radio did not go over once its own channel was quiet");
		simWatchAir = 0;
		watchRun(10500, false);
		CHECK(simChannelNumber == 3, "same band: the radio did not go back");

		// --- A carrier without the channel's tone: over, back within a second, and left alone while it lasts
		selects = simSelects;
		simWatchAirTone = false;
		simWatchAir = f52;
		watchRun(450, false);
		CHECK(simChannelNumber == 2, "the radio did not go to look at a carrier");
		watchRun(800, false);
		CHECK((simChannelNumber == 3) && ((simSelects - selects) == 2), "a carrier with the wrong tone did not send the radio back: on %d after %d moves", simChannelNumber, (simSelects - selects));
		watchRun(20000, false);
		CHECK((simSelects - selects) == 2, "the radio kept going over to a carrier it cannot hear: %d moves", (simSelects - selects));
		simWatchAir = 0; // an over ends, and 4 s later the next begins: still left alone
		watchRun(4000, false);
		simWatchAir = f52;
		watchRun(3000, false);
		CHECK((simSelects - selects) == 2, "the next over of the same conversation pulled the radio across");
		simWatchAir = 0; // quiet for more than 10 s: the next signal counts again
		watchRun(11000, false);
		simWatchAirTone = true;
		simWatchAir = f52;
		watchRun(500, false);
		CHECK(simChannelNumber == 2, "after 10 s of quiet a new signal did not bring the radio over");

		// --- Somebody turns the knob away while it is busy: it is not pulled back
		watchKnob(3);
		selects = simSelects;
		watchRun(6000, false);
		CHECK((simChannelNumber == 3) && (simSelects == selects) && (channelWatchIsVisiting() == false), "the radio was pulled back to a channel the user had just left");
		simWatchAir = 0;
		watchRun(11000, false);

		// --- Never from under somebody: a menu with work in it, digits half typed, the transmitter
		simMenuOpen = true;
		simWatchAir = f52;
		looks = simWatchLooks;
		watchRun(3000, false);
		CHECK((simChannelNumber == 3) && (simWatchLooks == looks), "the radio moved, or looked, with a menu open that holds work");
		simMenuOpen = false;
		simTyping = true;
		watchRun(1000, false);
		CHECK(simChannelNumber == 3, "the radio moved while digits were being typed");
		simTyping = false;
		trxTransmissionEnabled = trxIsTransmitting = true;
		watchRun(3000, false);
		CHECK(simChannelNumber == 3, "the radio moved while it was transmitting");
		trxTransmissionEnabled = trxIsTransmitting = false;
		watchRun(800, false);
		CHECK(simChannelNumber == 2, "the radio did not go over when the transmission ended");
		simWatchAir = 0;
		watchRun(10500, false);

		// --- From the VFO, and back to it; from a scan, which starts again
		simInVfo = true;
		simChannel.rxFreq = simChannel.txFreq = simWatchVfo; // 446 MHz: the other band
		simWatchAir = f52;
		watchRun(300, false);
		CHECK((simInVfo == false) && (simChannelNumber == 2), "the radio did not leave the VFO for the watched channel");
		simWatchAir = 0;
		watchRun(10500, false);
		CHECK(simInVfo && (simChannel.rxFreq == simWatchVfo), "the radio did not go back to the VFO");

		// --- The PC keeping the radio on a satellite (TRACK): no visit, and no look, until 15 s after the last one
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		{
			const char *answer = pcAsk("TRACK rx=437805200 tx=145987300", "TRACK");

			CHECK((strcmp(answer, "TRACK ok") == 0) && aprsKissIsTracked(), "TRACK from the VFO, the watch on: '%s'", answer);
		}
		selects = simSelects;
		looks = simWatchLooks;
		simWatchAir = f52;
		watchRun(14000, false);
		CHECK(simInVfo && (simSelects == selects) && (simWatchLooks == looks) && (channelWatchIsVisiting() == false),
				"the watch took the radio off a satellite: vfo %d, %d moves, %d looks", (int) simInVfo, (simSelects - selects), (simWatchLooks - looks));
		channelWatchDiagLine(line);
		CHECK(strncmp(line, "WS", 2) == 0, "the diagnostics line does not say the watch stands down: '%s'", line);
		// A long over on the satellite: the PC sends no TRACK while the radio
		// transmits, and 20 s of it do not use up the 15.
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		simWatchAir = 0;
		trxTransmissionEnabled = trxIsTransmitting = true;
		LedWrite(LED_RED, 1);
		for (int i = 0; i < 20000; i++) { simPass(false); }
		trxTransmissionEnabled = trxIsTransmitting = false;
		LedWrite(LED_RED, 0);
		CHECK(aprsKissIsTracked(), "20 s of transmitting on the satellite used up the hold");
		simWatchAir = f52;
		watchRun(1000, false);
		CHECK(simInVfo && (simSelects == selects) && (channelWatchIsVisiting() == false), "the watch took the radio the moment a long over ended");
		watchRun(15000, false);
		CHECK((simInVfo == false) && (simChannelNumber == 2), "16 s after the transmission and the last TRACK the watch did not go to its channel");
		simWatchAir = 0;
		watchRun(10500, false);
		CHECK(simInVfo, "the radio did not go back to the VFO after it");
		pcSay("BYE");
		for (int i = 0; i < 300; i++) { simPass(false); }
		simChannel.rxFreq = simChannel.txFreq = simWatchVfo;
		simInVfo = false;
		simZone = 1;
		watchKnob(7);
		kissRadioScan(KISS_SCAN_ASK_START);
		CHECK(simScan != KISS_SCAN_OFF, "the scan did not start");
		simWatchAir = f52;
		watchRun(600, false);
		CHECK((simChannelNumber == 2) && (simZone == 0) && (simScan == KISS_SCAN_OFF), "the radio did not leave the scan for the watched channel: on %d, zone %d", simChannelNumber, simZone);
		simWatchAir = 0;
		watchRun(10500, false);
		CHECK((simZone == 1) && (simScan != KISS_SCAN_OFF), "the scan did not start again in its zone: zone %d, scan %d", simZone, simScan);
		simScanSet(KISS_SCAN_OFF);
		simZone = 0;

		// --- An idle receiver that shows what is not there: three times, then it is not believed, and looks take over
		watchKnob(4);
		channelWatchSet(2, true);
		selects = simSelects;
		looks = simWatchLooks;
		simWatchIdleStuck = true;
		watchRun(60000, false);
		CHECK(((simSelects - selects) == 6) && (simChannelNumber == 4), "a stuck idle receiver moved the radio %d times (3 visits and back are 6)", (simSelects - selects));
		CHECK((simWatchLooks - looks) > 20, "looks did not take over from an idle receiver that is not believed: %d", (simWatchLooks - looks));
		channelWatchDiagLine(line);
		CHECK((strncmp(line, "WL!", 3) == 0) && (strstr(line, "f3") != NULL), "the diagnostics line does not show it: '%s'", line);
		simWatchAir = f52; // and the looks still find a real signal
		watchRun(600, false);
		CHECK(simChannelNumber == 2, "with the idle receiver not believed, a real signal did not bring the radio over");
		simWatchAir = 0;
		simWatchIdleStuck = false;
		watchRun(10500, false);

		// --- The tone scans: nothing until a station comes up; then tones tried on each visit, carried on from the last, until heard
		{
			uint16_t reached;
			const uint32_t f78 = 14718000; // channel 3, W7MOT Rptr: output 147.18, input 147.78

			watchKnob(4); // 70cm DMR: the watched channel on the other band
			channelWatchSet(3, true);
			simWatchAirTone = false; // the repeater's tone is not the channel's: the speaker stays shut
			simToneOfStation = 30;   // far down the list: 4.5 s of signal to reach it
			simToneOfInput = 12;
			simInputAir = false;
			CHECK((kissRadioSetWatch(3, true, 3) == NULL) && (channelWatchScanWanted() == 3), "both scans were not set");
			CHECK(((uint16_t) nonVolatileSettings.UNUSED_2 & 0x1800U) == 0x1000U, "the scans are not kept in the settings: %04X", (unsigned) (uint16_t) nonVolatileSettings.UNUSED_2);
			watchRun(3000, false);
			CHECK((simChannelNumber == 4) && (simToneScan == false), "a tone scan began with nobody on the air: on %d", simChannelNumber);
			simWatchAir = f78; // an over of 1.5 s, heard through the repeater only
			watchRun(1500, false);
			CHECK((simChannelNumber == 3) && simToneScan && !simToneInput && (simToneFrom == 0xFFFF) && channelWatchIsVisiting(), "a station did not bring the radio over to scan the output: on %d, scanning %d", simChannelNumber, simToneScan);
			simWatchAir = 0;
			watchRun(9000, false);
			CHECK((simChannelNumber == 3) && simToneScan, "the radio left during the 10 s after an over it could not hear");
			watchRun(1500, false);
			reached = simToneAt;
			CHECK((simChannelNumber == 4) && (simToneScan == false) && (channelWatchScanWanted() == 3) && (reached > 5), "after 10 s of quiet: on %d, wanted %d, tone %u", simChannelNumber, channelWatchScanWanted(), (unsigned) reached);
			CHECK(kissRadioSetWatch(3, true, 3) == NULL, "the window saved again was refused"); // as Save to radio again: no new start
			simWatchAir = f78;
			watchRun(1500, false);
			CHECK((simChannelNumber == 3) && simToneScan && (simToneFrom == reached), "the next visit did not carry on from tone %u: from %u", (unsigned) reached, (unsigned) simToneFrom);
			watchRun(3000, false);
			CHECK((simToneRx == 30) && (channelWatchScanWanted() == CHANNEL_WATCH_SCAN_IN), "the output's tone was not found, or the input's is not still wanted: rx %u, wanted %d", (unsigned) simToneRx, channelWatchScanWanted());
			// The station is too far away to be heard on the input: nothing happens at all. The radio plays the repeater, the scan still wanted.
			selects = simSelects;
			starts = simToneStarts;
			looks = simWatchBusyLooks;
			watchRun(66000, false);
			CHECK((simChannelNumber == 3) && (simToneScan == false) && (simToneStarts == starts) && (simSelects == selects) && trxWatchHearing() && (channelWatchScanWanted() == CHANNEL_WATCH_SCAN_IN) && (simToneTx == 0xFFFF),
					"with nobody heard on the input something happened: on %d after %d moves, scanning %d after %d starts, hearing %d, wanted %d, tx %u", simChannelNumber, (simSelects - selects), simToneScan, (simToneStarts - starts), trxWatchHearing(), channelWatchScanWanted(), (unsigned) simToneTx);
			CHECK(((simWatchBusyLooks - looks) >= 28) && ((simWatchBusyLooks - looks) <= 34), "while the repeater was heard its input was looked at %d times in 66 s, not every 2 s", (simWatchBusyLooks - looks));
			simInputAir = true; // a station near enough keys up, the repeater still heard: its scan has a signal to work with
			for (int i = 0; (i < 2100) && (simToneScan == false); i++) { watchRun(1, false); }
			CHECK(simToneScan && simToneInput && (simToneFrom == 0xFFFF) && (simChannelNumber == 3), "a station on the input did not start the input's scan within 2 s: scanning %d on the input %d", simToneScan, simToneInput);
			watchRun(600, false);
			reached = simToneAt;
			simInputAir = false; // it stops before its tone has come round: the scan is put aside, where it had got to, and the repeater is heard again
			watchRun(1400, false);
			CHECK(simToneScan && (simToneAt == reached), "a tone was tried, or the scan put aside at once, with the input just gone quiet: scanning %d at %u, was %u", simToneScan, (unsigned) simToneAt, (unsigned) reached);
			watchRun(300, false);
			CHECK((simToneScan == false) && trxWatchHearing() && (simChannelNumber == 3) && (channelWatchScanWanted() == CHANNEL_WATCH_SCAN_IN) && (reached > 2) && (reached < 12),
					"the input gone quiet: scanning %d, hearing %d, on %d, wanted %d, reached %u", simToneScan, trxWatchHearing(), simChannelNumber, channelWatchScanWanted(), (unsigned) reached);
			starts = simToneStarts;
			watchRun(20000, false);
			CHECK((simToneStarts == starts) && (simToneTx == 0xFFFF), "the input's scan ran again with nobody on the input");
			simInputAir = true; // and the next station on the input carries on from there
			for (int i = 0; (i < 2100) && (simToneScan == false); i++) { watchRun(1, false); }
			CHECK(simToneScan && simToneInput && (simToneFrom == reached), "the next station on the input did not carry on from tone %u: scanning %d from %u", (unsigned) reached, simToneScan, (unsigned) simToneFrom);
			watchRun(3000, false);
			CHECK((simToneTx == 12) && (channelWatchScanWanted() == 0) && (simToneScan == false), "the input's tone was not found: tx %u, wanted %d", (unsigned) simToneTx, channelWatchScanWanted());
			CHECK(((uint16_t) nonVolatileSettings.UNUSED_2 & 0x1800U) == 0x0800U, "the scans done are still kept in the settings: %04X", (unsigned) (uint16_t) nonVolatileSettings.UNUSED_2);
			simInputAir = false;
			simWatchAir = 0;
			watchRun(10500, false);
			CHECK(simChannelNumber == 4, "the radio did not go back after the tones were found");

			// Both wanted, and the station is near enough: the input goes first, then the output
			simWatchAirTone = false;
			simToneOfStation = 6;
			simToneOfInput = 4;
			simToneRx = simToneTx = 0xFFFF;
			kissRadioSetWatch(3, true, 3);
			simInputAir = true;
			simWatchAir = f78;
			for (int i = 0; (i < 900) && (simToneScan == false); i++) { watchRun(1, false); }
			CHECK((simChannelNumber == 3) && simToneScan && simToneInput, "both wanted, a station on both: the input's scan did not go first: on %d, scanning %d on the input %d", simChannelNumber, simToneScan, simToneInput);
			watchRun(3000, false);
			CHECK((simToneTx == 4) && (simToneRx == 6) && (channelWatchScanWanted() == 0), "both wanted, a station on both: tx %u, rx %u, wanted %d", (unsigned) simToneTx, (unsigned) simToneRx, channelWatchScanWanted());
			simInputAir = false;
			simWatchAir = 0;
			watchRun(10500, false);
			CHECK(simChannelNumber == 4, "the radio did not go back after both tones were found");

			// On the channel already: the scan starts with a signal there, and is put aside after a quiet while
			watchKnob(3);
			simWatchAirTone = false;
			simToneOfStation = 40;
			kissRadioSetWatch(3, true, CHANNEL_WATCH_SCAN_OUT);
			watchRun(2000, false);
			CHECK(simToneScan == false, "on the channel already, the scan began with nobody on the air");
			simWatchAir = f78;
			watchRun(1000, false);
			CHECK(simToneScan && !simToneInput && (simChannelNumber == 3), "on the channel already, a station did not start the scan");
			simWatchAir = 0;
			watchRun(10500, false);
			CHECK((simToneScan == false) && (channelWatchScanWanted() == CHANNEL_WATCH_SCAN_OUT), "on the channel already, the scan was not put aside after a quiet while");
			reached = simToneAt;

			// A scan that will not start is tried again, still wanted, and why is told
			simToneRefuse = "menu open";
			simWatchAir = f78;
			watchRun(2500, false);
			CHECK((simToneScan == false) && (channelWatchScanWanted() == CHANNEL_WATCH_SCAN_OUT) && (channelWatchScanWhy() != NULL) && (strcmp(channelWatchScanWhy(), "menu open") == 0), "a refused start gave the scan up, or did not say why");
			simToneRefuse = NULL;
			watchRun(1200, false);
			CHECK(simToneScan && (channelWatchScanWhy() == NULL), "the scan was not tried again once it could start");

			// A key at the radio puts it aside, still wanted; unticked, it ends
			simToneScan = false; // as the screen does on a key
			watchRun(1, true);
			watchRun(3000, false);
			CHECK((simToneScan == false) && (channelWatchScanWanted() == CHANNEL_WATCH_SCAN_OUT), "after a key the scan started again at once, or was given up");
			kissRadioSetWatch(3, true, 0);
			CHECK((channelWatchScanWanted() == 0) && (simToneScan == false), "unticked, the scan is still wanted");
			simWatchAir = 0;
			watchRun(11000, false);
			CHECK(strcmp(kissRadioSetWatch(4, true, 1), "not FM") == 0, "a tone scan was set on a DMR channel");
			CHECK(strcmp(kissRadioSetWatch(2, true, 2), "no input") == 0, "an input scan was set on a simplex channel");
			kissRadioSetWatch(3, true, 3);
			channelWatchSet(2, true);
			CHECK(channelWatchScanWanted() == 0, "another channel watched kept the scans");
			simWatchAirTone = true;
			watchKnob(4);
		}

		// --- A repeater's input is watched as its output is: a station heard there brings the radio over
		{
			const uint32_t f78in = 14778000; // channel 3, W7MOT Rptr: the stations send on 147.78

			watchKnob(4); // 70cm: both frequencies for the idle receiver, a while on each
			channelWatchSet(3, true);
			watchRun(3000, false);
			CHECK((simChannelNumber == 4) && (simWatchIdleFreq != 0), "a quiet repeater channel moved the radio: on %d", simChannelNumber);
			selects = simSelects;
			simWatchAir = f78in;
			watchRun(600, false);
			CHECK((simChannelNumber == 3) && channelWatchIsVisiting(), "other band: a station on the input did not bring the radio over: on %d", simChannelNumber);
			watchRun(15000, false);
			CHECK((simChannelNumber == 3) && ((simSelects - selects) == 1), "other band: the radio left while the input was busy: on %d after %d moves", simChannelNumber, (simSelects - selects));
			simWatchAir = 0;
			watchRun(9500, false);
			CHECK(simChannelNumber == 3, "the radio left before the input had been quiet for 10 s");
			watchRun(1200, false);
			CHECK(simChannelNumber == 4, "the radio did not go back 10 s after the input went quiet: on %d", simChannelNumber);

			watchKnob(2); // 2m simplex: both by looks, every other one to each
			simWatchAir = f78in;
			watchRun(900, false);
			CHECK((simChannelNumber == 3) && channelWatchIsVisiting(), "same band: a station on the input did not bring the radio over: on %d", simChannelNumber);
			simWatchAir = 0;
			watchRun(11000, false);
			CHECK(simChannelNumber == 2, "same band: the radio did not go back after the input went quiet: on %d", simChannelNumber);
			simWatchAir = 14718000; // and the output is still seen, with the looks shared
			watchRun(900, false);
			CHECK(simChannelNumber == 3, "same band: with an input to watch as well, the output was not seen");
			simWatchAir = 0;
			watchRun(11000, false);

			// The station gone by the time the radio is there, and nothing on the output: back within a second, no 10 s stay
			selects = simSelects;
			simWatchAir = f78in;
			for (int i = 0; (i < 1500) && (simChannelNumber != 3); i++) { watchRun(1, false); }
			CHECK(simChannelNumber == 3, "the radio did not go to look at the input's signal");
			simWatchAir = 0;
			watchRun(1000, false);
			CHECK((simChannelNumber == 2) && ((simSelects - selects) == 2), "a visit for an input that had gone quiet lasted: on %d after %d moves", simChannelNumber, (simSelects - selects));
			watchRun(11000, false);

			// A carrier on the output without the channel's tone still sends the radio back, with the input busy or not
			simWatchAirTone = false;
			simWatchAir = 14718000;
			watchRun(600, false);
			watchRun(800, false);
			CHECK(simChannelNumber == 2, "wrong tone on the output: the radio stayed on the repeater's channel");
			simWatchAir = 0;
			simWatchAirTone = true;
			watchRun(11000, false);

			// The input's scan wanted: the station on the input starts it, heard through the repeater or not
			simToneOfInput = 9;
			simToneTx = 0xFFFF;
			kissRadioSetWatch(3, true, CHANNEL_WATCH_SCAN_IN);
			simWatchAir = f78in;
			watchRun(900, false);
			CHECK((simChannelNumber == 3) && simToneScan && simToneInput, "a station on the input did not start the input's scan: on %d, scanning %d", simChannelNumber, simToneScan);
			watchRun(2500, false);
			CHECK((simToneTx == 9) && (channelWatchScanWanted() == 0), "the input's tone was not found from a station on the input: tx %u, wanted %d", (unsigned) simToneTx, channelWatchScanWanted());
			simWatchAir = 0;
			watchRun(11000, false);
			CHECK(simChannelNumber == 2, "the radio did not go back after the input's tone was found: on %d", simChannelNumber);

			// On the channel already: the same
			watchKnob(3);
			simToneOfInput = 11;
			kissRadioSetWatch(3, true, CHANNEL_WATCH_SCAN_IN);
			watchRun(2000, false);
			CHECK(simToneScan == false, "on the channel already, the input's scan began with nobody on the air");
			simWatchAir = f78in;
			watchRun(3500, false);
			CHECK((simToneTx == 11) && (channelWatchScanWanted() == 0) && (simChannelNumber == 3), "on the channel already, a station on the input did not get its tone found: tx %u", (unsigned) simToneTx);
			simWatchAir = 0;
			watchRun(11000, false);
			channelWatchSet(2, true);
			watchKnob(4);
		}

		// --- The channel deleted from the codeplug: no watch, and nothing moves; turned off: the channel is kept
		simWatchGone = true;
		watchRun(2500, false);
		CHECK(channelWatchIsOn() == false, "a deleted channel is still being watched");
		simWatchGone = false;
		watchRun(2500, false);
		CHECK(channelWatchIsOn(), "the channel came back and is not watched");
		channelWatchSet(channelWatchChannel(), false);
		simWatchAir = f52;
		watchRun(1500, false);
		CHECK((channelWatchIsOn() == false) && (channelWatchChannel() == 2) && (simChannelNumber == 4) && ((uint16_t) nonVolatileSettings.UNUSED_2 == 0xA801U), "turned off: on %d, kept %04X", simChannelNumber, (unsigned) (uint16_t) nonVolatileSettings.UNUSED_2);
		simWatchAir = 0;
		nonVolatileSettings.UNUSED_2 = 0;
		watchKnob(1);
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("\n21. The band scan for the companion's waterfall: SWEEP, and readings of every step\n");
	{
		int failuresBefore = failures;
		const char *start = "SWEEP start id=7 lo=144000000 hi=148000000 step=12500 wide=1 wait=4";
		const int looks = 321; // 144 to 148 MHz in steps of 12.5 kHz, both ends read
		const char *txt;
		int missing = 0;
		int n;
		int ends;
		int tunes;
		int frames;
		int stats;
		int keyUps;
		uint8_t always = 255;
		uint8_t usual = 63;

		simScanSet(KISS_SCAN_OFF);
		simMenuOpen = simTyping = false;
		simInVfo = false;
		simZone = 0;
		watchKnob(2); // Simplex 52, on 2 m: the range is on the band the radio is on
		simSweepAir(0, 146520000U, -70); // between two steps, 5 kHz from one and 7.5 kHz from the other
		simSweepAir(1, 147000000U, -95); // on a step
		simSweepAir(2, 446000000U, -60);
		pcForget();

		// --- Only for a companion that has said HELLO
		pcSay(start);
		txt = sweepRun(100, "SWEEP");
		CHECK((txt[0] == 0) && (bandScanIsRunning() == false), "without HELLO, SWEEP was answered ('%s') or obeyed", txt);
		pcSay("HELLO v=1");
		pcAwaitInfo(100);

		// --- What is refused, and why
		pcSay("SWEEP start id=7 lo=144000000 hi=148000000 step=12500");
		txt = sweepRun(50, "SWEEP");
		CHECK(strcmp(txt, "SWEEP no bad request") == 0, "SWEEP with no wait: '%s'", txt);
		pcSay("SWEEP start id=7 lo=144000000 hi=148000000 step=12500 wait=1");
		txt = sweepRun(50, "SWEEP");
		CHECK(strcmp(txt, "SWEEP no bad request") == 0, "SWEEP with a wait shorter than a conversion: '%s'", txt);
		pcSay("SWEEP start id=7 lo=148000000 hi=144000000 step=12500 wait=4");
		txt = sweepRun(50, "SWEEP");
		CHECK(strcmp(txt, "SWEEP no bad request") == 0, "SWEEP backwards: '%s'", txt);
		pcSay("SWEEP go");
		txt = sweepRun(50, "SWEEP");
		CHECK(strcmp(txt, "SWEEP no bad request") == 0, "SWEEP go: '%s'", txt);
		pcSay("SWEEP start id=7 lo=200000000 hi=210000000 step=12500 wait=4");
		txt = sweepRun(50, "SWEEP");
		CHECK(strcmp(txt, "SWEEP no out of band") == 0, "SWEEP between the bands: '%s'", txt);
		pcSay("SWEEP start id=7 lo=144000000 hi=446000000 step=12500 wait=4");
		txt = sweepRun(50, "SWEEP");
		CHECK(strcmp(txt, "SWEEP no out of band") == 0, "SWEEP across both bands: '%s'", txt);
		pcSay("SWEEP start id=7 lo=400000000 hi=520000000 step=1000 wait=4");
		txt = sweepRun(50, "SWEEP");
		CHECK(strcmp(txt, "SWEEP no too wide") == 0, "SWEEP of 120,001 steps: '%s'", txt);
		simMenuOpen = true;
		pcSay(start);
		txt = sweepRun(50, "SWEEP");
		CHECK(strcmp(txt, "SWEEP no menu open") == 0, "SWEEP with Radio Setup open: '%s'", txt);
		simMenuOpen = false;
		trxTransmissionEnabled = true;
		pcSay(start);
		txt = sweepRun(50, "SWEEP");
		CHECK(strcmp(txt, "SWEEP no transmitting") == 0, "SWEEP while the radio transmits: '%s'", txt);
		trxTransmissionEnabled = false;
		CHECK((simSweepBegins == 0) && (simSweepTunes == 0) && (bandScanIsRunning() == false), "a refused scan touched the receiver: %d begins, %d tunes", simSweepBegins, simSweepTunes);

		// --- It runs: every step read, in order, each after its wait, pass after pass
		pcSweepReset(looks);
		simScanIsVfo = true;
		simScanSet(KISS_SCAN_MOVING); // a scan of the radio's own would take the receiver back with every step
		pcSay(start);
		txt = sweepRun(50, "SWEEP");
		CHECK((strcmp(txt, "SWEEP ok") == 0) && bandScanIsRunning() && bandScanHasReceiver() && simSweepOwnAway && (simSweepIdle == false) && simSweepWide,
				"SWEEP start: '%s', running %d, own receiver away %d, idle %d, wide %d", txt, bandScanIsRunning(), simSweepOwnAway, simSweepIdle, simSweepWide);
		CHECK(simScan == KISS_SCAN_OFF, "the radio's own scan was left running under the band scan");
		simScanIsVfo = false;
		stats = pcStats;
		sweepRun(3000, NULL);
		for (int i = 0; i < looks; i++) { missing += ((pcSweepLevel[i] == 0) ? 1 : 0); }
		CHECK(missing == 0, "%d of %d steps were never read", missing, looks);
		CHECK((pcSweepLevel[0] == 40) && (pcSweepLevel[200] == 40) && (pcSweepLevel[201] == 90) && (pcSweepLevel[202] == 90) && (pcSweepLevel[203] == 40) && (pcSweepLevel[240] == 65) && (pcSweepLevel[320] == 40),
				"the readings are not the air's: %d %d %d %d %d %d %d", pcSweepLevel[0], pcSweepLevel[200], pcSweepLevel[201], pcSweepLevel[202], pcSweepLevel[203], pcSweepLevel[240], pcSweepLevel[320]);
		CHECK((pcSweepId == 7) && (pcSweepBad == 0) && (pcSweepBreaks == 0), "the frames: id %d, %d that cannot be, %d that did not follow on", pcSweepId, pcSweepBad, pcSweepBreaks);
		CHECK(simSweepLeastWait >= 4U, "a reading was taken %u ms after tuning; 4 were asked for", (unsigned) simSweepLeastWait);
		CHECK((pcSweepReadings >= 700) && (pcSweepReadings <= 760) && (pcSweepPasses >= 3), "3 s at 4 ms a step: %d readings, %d passes begun", pcSweepReadings, pcSweepPasses);
		CHECK((pcStats - stats) >= 3, "the lights and the meter stopped coming during the scan: %d STAT in 3 s", (pcStats - stats));
		CHECK((simChannelNumber == 2) && (simChannel.rxFreq == 14652000U), "the scan moved the radio: channel %d", simChannelNumber);

		// --- Stop: the receiver back, and nothing more
		ends = simSweepEnds;
		pcSay("SWEEP stop");
		txt = sweepRun(50, "SWEEP");
		CHECK((strcmp(txt, "SWEEP ok") == 0) && (bandScanIsRunning() == false) && (simSweepOwnAway == false) && (simSweepEnds == (ends + 1)), "SWEEP stop: '%s', receiver away %d", txt, simSweepOwnAway);
		frames = pcSweepFrames;
		tunes = simSweepTunes;
		txt = sweepRun(300, "SWEEP");
		CHECK((pcSweepFrames == frames) && (simSweepTunes == tunes) && (txt[0] == 0), "after the stop: %d frames, %d tunes, '%s'", (pcSweepFrames - frames), (simSweepTunes - tunes), txt);

		// --- A key at the radio: it is given back, and the PC is told
		pcSay(start);
		sweepRun(200, NULL);
		bandScanTouched();
		txt = sweepRun(50, "SWEEP end");
		CHECK((strcmp(txt, "SWEEP end key") == 0) && (bandScanIsRunning() == false) && (simSweepOwnAway == false), "a key during the scan: '%s', receiver away %d", txt, simSweepOwnAway);

		// --- The PC moves the radio itself
		pcSay(start);
		sweepRun(200, NULL);
		pcSay("SELECT zone=0 ch=3");
		n = pcCollect("SWEEP end", 300);
		CHECK(sweepLineSaid(n, "SELECT ok") && sweepLineSaid(n, "SWEEP end moved") && (simChannelNumber == 3) && (simSweepOwnAway == false), "SELECT during the scan: on %d, receiver away %d, %d lines", simChannelNumber, simSweepOwnAway, n);
		watchKnob(2);

		// --- The PTT: the transmitter has the radio, and the scan is over
		pcSay(start);
		sweepRun(200, NULL);
		trxTransmissionEnabled = true;
		txt = sweepRun(20, "SWEEP end");
		CHECK((strcmp(txt, "SWEEP end tx") == 0) && (simSweepEndsKeyed == 1) && (bandScanIsRunning() == false), "the PTT during the scan: '%s'", txt);
		trxTransmissionEnabled = false;

		// --- One of the radio's own scans starts
		pcSay(start);
		sweepRun(200, NULL);
		simScanIsVfo = true;
		simScanSet(KISS_SCAN_MOVING);
		txt = sweepRun(20, "SWEEP end");
		CHECK(strcmp(txt, "SWEEP end scanning") == 0, "a scan of the radio's own during the band scan: '%s'", txt);
		simScanSet(KISS_SCAN_OFF);
		simScanIsVfo = false;

		// --- A frame from the PC: the receiver back on the channel first, and
		// time for its squelch before the channel is taken to be clear
		watchKnob(1); // APRS
		pcSendKiss(0x02, &always, 1); // persistence 255: it transmits in the first slot it may
		pcSay(start);
		sweepRun(200, NULL);
		ends = simSweepEnds;
		keyUps = simKeyUps;
		audioLen = 0;
		pcSendFrame("KK7TST", "APOG77", NULL, ">while the waterfall runs");
		for (int i = 0; (i < 3000) && (simKeyUps == keyUps); i++) { simPass(false); }
		CHECK((simKeyUps == (keyUps + 1)) && (simSweepEnds == (ends + 1)) && (bandScanIsRunning() == false), "a frame from the PC during the scan: keyed %d, scan ended %d", (simKeyUps - keyUps), (simSweepEnds - ends));
		CHECK((simMillis - simSweepBackAt) >= 60U, "the frame went out %u ms after the receiver came back to the channel", (unsigned) (simMillis - simSweepBackAt));
		n = pcCollect("TX ", 6000);
		CHECK(sweepLineSaid(n, "SWEEP end packet") && sweepLineSaid(n, "TX ok"), "the PC was not told both: %d lines, last '%s'", n, ((n > 0) ? pcLines[((n < PC_LINES) ? n : PC_LINES) - 1] : ""));
		pcSendKiss(0x02, &usual, 1);

		// --- A packet of the radio's own (its beacon, a message): the same,
		// waited for on the spot, since that code waits for a clear channel itself
		simAprsConfigCount = 1;
		pcSay(start);
		sweepRun(200, NULL);
		n = simSweepSettles;
		CHECK(aprsSendInfoField(":W7ABC    :from the radio{1") && (simSweepSettles == (n + 1)) && (bandScanIsRunning() == false) && (simSweepOwnAway == false),
				"a packet of the radio's own during the scan: settles %d, running %d, refusal '%s'", (simSweepSettles - n), bandScanIsRunning(), ((aprsSendInfoFieldRefusal() != NULL) ? aprsSendInfoFieldRefusal() : ""));
		finishTransmission();
		txt = sweepRun(100, "SWEEP end");
		CHECK(strcmp(txt, "SWEEP end packet") == 0, "after the radio's own packet: '%s'", txt);
		simAprsConfigCount = 0;

		// --- The other band's receiver: the radio goes on listening, and its keys are its own
		watchKnob(4); // 70 cm
		pcSweepReset(looks);
		ends = simSweepEnds;
		pcSay("SWEEP start id=9 lo=144000000 hi=148000000 step=12500 wide=1 wait=4 listen=1");
		txt = sweepRun(50, "SWEEP");
		CHECK((strcmp(txt, "SWEEP ok") == 0) && bandScanIsRunning() && (bandScanHasReceiver() == false) && (simSweepOwnAway == false) && simSweepIdle, "listen=1 on the other band: '%s', own receiver away %d, idle %d", txt, simSweepOwnAway, simSweepIdle);
		sweepRun(1500, NULL);
		bandScanTouched();
		txt = sweepRun(300, "SWEEP end");
		CHECK((txt[0] == 0) && bandScanIsRunning() && (pcSweepLevel[202] == 90) && (pcSweepId == 9), "a key ended a scan that leaves the radio its receiver: '%s'", txt);
		watchKnob(2); // the radio comes to the band being scanned: one receiver for both
		txt = sweepRun(50, "SWEEP end");
		CHECK((strcmp(txt, "SWEEP end moved") == 0) && (bandScanIsRunning() == false), "the radio came to the scanned band: '%s'", txt);
		pcSay("SWEEP start id=9 lo=144000000 hi=148000000 step=12500 wide=1 wait=4 listen=1");
		txt = sweepRun(50, "SWEEP");
		CHECK((strcmp(txt, "SWEEP ok") == 0) && bandScanHasReceiver() && simSweepOwnAway && (simSweepIdle == false), "listen=1 on the radio's own band did not take its own receiver: '%s'", txt);

		// --- A PC that stops collecting: what waits is kept, the rest is lost, and it carries on after
		pcSweepReset(looks);
		simPcReading = false;
		for (int i = 0; i < 3000; i++) { simPass(false); }
		CHECK(bandScanIsRunning(), "the scan ended because the PC was not collecting");
		simPcReading = true;
		sweepRun(1500, NULL);
		CHECK((pcSweepBad == 0) && (pcSweepFrames > 10) && (pcSweepBreaks <= 2), "after the PC came back: %d frames, %d that cannot be, %d breaks", pcSweepFrames, pcSweepBad, pcSweepBreaks);

		// --- A new request replaces the scan that is running
		pcSweepReset(81);
		pcSay("SWEEP start id=10 lo=146000000 hi=147000000 step=12500 wide=0 wait=2");
		txt = sweepRun(50, "SWEEP");
		CHECK(strcmp(txt, "SWEEP ok") == 0, "a second SWEEP start: '%s'", txt);
		sweepRun(400, NULL);
		CHECK((pcSweepId == 10) && (pcSweepBad == 0) && (simSweepWide == false) && (pcSweepPasses >= 2), "the second scan: id %d, %d that cannot be, %d passes", pcSweepId, pcSweepBad, pcSweepPasses);

		// --- It ends with the session, and nobody is told
		pcSay("BYE");
		for (int i = 0; i < 100; i++) { simPass(false); }
		pcForget();
		for (int i = 0; i < 300; i++) { simPass(false); }
		CHECK((bandScanIsRunning() == false) && (simSweepOwnAway == false) && (simPcInLen == pcRead), "after BYE: running %d, receiver away %d, %d bytes sent", bandScanIsRunning(), simSweepOwnAway, (simPcInLen - pcRead));
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		pcSay(start);
		txt = sweepRun(50, "SWEEP");
		for (int i = 0; i < 36000; i++) { simPass(false); } // 35 s without another HELLO
		CHECK((strcmp(txt, "SWEEP ok") == 0) && (bandScanIsRunning() == false) && (simSweepOwnAway == false), "the scan outlived its session: '%s', running %d", txt, bandScanIsRunning());

		for (int i = 0; i < SIM_SWEEP_SIGNALS; i++) { simSweepAirFreq[i] = 0; }
		pcForget();
		watchKnob(1);
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("\n22. Who is talking on DMR: CALL, and the radio's own DMR ID in INFO\n");
	{
		int failuresBefore = failures;
		const char *txt;

		nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;
		simScanSet(KISS_SCAN_OFF);
		simTalkerUp = false;
		simTalkerSlot = 1;
		simTalkerPc = false;
		watchKnob(4); // BM Phoenix, DMR
		pcForget();
		pcSay("HELLO v=1");
		txt = pcAwaitInfo(200);
		CHECK((strstr(txt, " v=29 ") != NULL) && (strstr(txt, " mode=DMR ") != NULL) && (strstr(txt, " myid=3104555 ") != NULL),
				"INFO on DMR: '%s'", txt);

		// --- Nobody talking: nothing
		pcCallsFor(500);
		CHECK(pcCallsLike("CALL") == 0, "%d CALLs with nobody talking: '%s'", pcCallsLike("CALL"), pcCalls[0]);

		// --- A talker comes up: told at once, once
		simTalkerId = 3104123;
		simTalkerTo = 3104;
		snprintf(simTalkerName, sizeof(simTalkerName), "W7ABC Kevin");
		simTalkerUp = true;
		pcCallsFor(50);
		CHECK((strcmp(pcTheCall(), "CALL id=3104123 tg=3104 ts=1 name=W7ABC Kevin") == 0) && (pcCallFirstAt <= 30),
				"a talker: '%s' after %lu ms", pcTheCall(), (unsigned long) pcCallFirstAt);
		pcCallsFor(3000);
		CHECK(pcCallsLike("CALL") == 0, "%d CALLs more while the same talker talks: '%s'", pcCallsLike("CALL"), pcCalls[0]);

		// --- They stop: CALL end, once
		simTalkerUp = false;
		pcCallsFor(400);
		CHECK(strcmp(pcTheCall(), "CALL end") == 0, "the talker stopped: %d CALLs, '%s'", pcCallsLike("CALL"), pcCalls[0]);
		pcCallsFor(2000);
		CHECK(pcCallsLike("CALL") == 0, "CALL end sent again: %d", pcCallsLike("CALL"));

		// --- Nothing but the number; then the name their radio sends arrives
		simTalkerId = 3104124;
		simTalkerName[0] = 0;
		simTalkerUp = true;
		pcCallsFor(50);
		CHECK(strcmp(pcTheCall(), "CALL id=3104124 tg=3104 ts=1") == 0, "a talker with no name: '%s'", pcTheCall());
		snprintf(simTalkerName, sizeof(simTalkerName), "VA3BOC Hans");
		pcCallsFor(50);
		CHECK(strcmp(pcTheCall(), "CALL id=3104124 tg=3104 ts=1 name=VA3BOC Hans") == 0, "the name arriving late: '%s'", pcTheCall());

		// --- Another talker straight after: a new CALL, no CALL end between,
		// though for a moment the radio had nobody (the Last Heard list
		// catching up with the ID the DMR code has received)
		simTalkerUp = false;
		for (int i = 0; i < 60; i++) { simPass(false); }
		simTalkerId = 3104125;
		snprintf(simTalkerName, sizeof(simTalkerName), "N7XYZ Pat");
		simTalkerUp = true;
		pcCallsFor(100);
		CHECK((pcCallsLike("CALL end") == 0) && (strcmp(pcTheCall(), "CALL id=3104125 tg=3104 ts=1 name=N7XYZ Pat") == 0),
				"a change of talker: %d CALLs, the first '%s'", pcCallsLike("CALL"), pcCalls[0]);

		// --- The time slot, then a private call
		simTalkerSlot = 2;
		pcCallsFor(50);
		CHECK(strcmp(pcTheCall(), "CALL id=3104125 tg=3104 ts=2 name=N7XYZ Pat") == 0, "a change of slot: '%s'", pcTheCall());
		simTalkerPc = true;
		simTalkerTo = 3104555;
		pcCallsFor(50);
		CHECK(strcmp(pcTheCall(), "CALL id=3104125 pc=3104555 ts=2 name=N7XYZ Pat") == 0, "a private call: '%s'", pcTheCall());

		// --- A session begun in the middle of a call is told who is talking,
		// and so is every HELLO, as it is told INFO and STAT
		pcSay("BYE");
		for (int i = 0; i < 100; i++) { simPass(false); }
		pcForget();
		pcSay("HELLO v=1");
		pcCallsFor(100);
		CHECK((pcCallCount >= 2) && (strncmp(pcCalls[0], "INFO ", 5) == 0) && (strcmp(pcTheCall(), "CALL id=3104125 pc=3104555 ts=2 name=N7XYZ Pat") == 0),
				"a session begun in the middle of a call: %d messages, '%s', '%s'", pcCallCount, pcCalls[0], pcTheCall());
		pcSay("HELLO v=1");
		pcCallsFor(100);
		CHECK(strcmp(pcTheCall(), "CALL id=3104125 pc=3104555 ts=2 name=N7XYZ Pat") == 0, "the next HELLO: '%s'", pcTheCall());

		// --- Not while the radio transmits: the call ends with it
		trxTransmissionEnabled = true;
		pcCallsFor(1000);
		CHECK(strcmp(pcTheCall(), "CALL end") == 0, "transmitting: %d CALLs, '%s'", pcCallsLike("CALL"), pcCalls[0]);
		trxTransmissionEnabled = false;
		pcCallsFor(50);
		CHECK(strncmp(pcTheCall(), "CALL id=3104125 ", 16) == 0, "after transmitting: '%s'", pcTheCall());

		// --- Not on FM; and a channel reached in the middle of a call (a scan
		// stopping on it, Channel Watch) is told first, so that the call is
		// listed under it
		simTalkerPc = false;
		simTalkerTo = 3104;
		simTalkerSlot = 1;
		watchKnob(1); // APRS, FM
		pcCallsFor(1500);
		CHECK((pcCallsLike("CALL") == 1) && (pcCallsLike("CALL end") == 1) && (pcCallsLike("INFO ") >= 1) && (strstr(pcCalls[pcCallCount - 1], " myid=") == NULL),
				"on FM: %d CALLs, %d of them CALL end, %d INFOs, the last '%s'", pcCallsLike("CALL"), pcCallsLike("CALL end"), pcCallsLike("INFO "), pcCalls[pcCallCount - 1]);
		watchKnob(4);
		pcCallsFor(100);
		CHECK((pcCallCount == 2) && (strncmp(pcCalls[0], "INFO ", 5) == 0) && (strstr(pcCalls[0], " name=BM Phoenix") != NULL) &&
				(strcmp(pcCalls[1], "CALL id=3104125 tg=3104 ts=1 name=N7XYZ Pat") == 0),
				"a channel reached in a call: %d messages, '%s', '%s'", pcCallCount, pcCalls[0], pcCalls[1]);

		// --- The radio's own DMR ID changed: INFO again
		simOwnDmrId = 3104556;
		pcCallsFor(1100);
		CHECK((pcCallsLike("INFO ") == 1) && (strstr(pcCalls[0], " myid=3104556 ") != NULL), "a new DMR ID: %d INFOs, '%s'", pcCallsLike("INFO "), pcCalls[0]);
		simOwnDmrId = 3104555;

		// --- Without a HELLO, nothing: the USB KISS setting's link is for other programs
		pcSay("BYE");
		for (int i = 0; i < 100; i++) { simPass(false); }
		nonVolatileSettings.bitfieldOptions |= BIT_USB_KISS;
		simTalkerUp = false;
		pcCallsFor(500);
		simTalkerId = 3104126;
		simTalkerUp = true;
		pcCallsFor(1000);
		CHECK(pcCallsLike("CALL") == 0, "%d CALLs on the setting's link", pcCallsLike("CALL"));
		nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;

		simTalkerUp = false;
		pcForget();
		watchKnob(1);
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("\n23. DMR data bursts for text messages: heard (command 0A), sent (command 0B), DMRTX\n");
	{
		int failuresBefore = failures;
		const char *txt;
		static uint8_t job[2000];
		int n;
		const uint32_t me = 3104555;
		const uint32_t them = 3104123;

		nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;
		simScanSet(KISS_SCAN_OFF);
		simTalkerUp = false;
		simDdRepeater = false;
		simDdRepeaterAnswers = true;
		simDdFailWrites = 0;
		watchKnob(4); // BM Phoenix, DMR
		pcForget();
		pcSay("HELLO v=1");
		txt = pcAwaitInfo(200);
		CHECK(strstr(txt, " v=29 ") != NULL, "INFO does not say link version 29: '%s'", txt);

		// --- A text heard: three lead-in blocks, a header, four half-rate
		// blocks and a three-quarter-rate one, 60 ms apart on TS2. All of it
		// to the PC, in order, numbered, with its kind, slot and count.
		{
			uint8_t csbk[12] = { 0xBD, 0x00, 0x80, 0x07, 0x2F, 0x5F, 0x2B, 0x2F, 0x5F, 0x6B, 0xA5, 0xA5 };
			uint8_t head[12] = { 0x42, 0x40, 0x2F, 0x5F, 0x2B, 0x2F, 0x5F, 0x6B, 0x85, 0x00, 0x12, 0x34 };
			uint8_t blk[18];
			int kinds[9] = { 3, 3, 3, 6, 7, 7, 7, 7, 8 };
			uint32_t heardAt[9];
			bool inOrder = true;
			bool countsStep = true;
			bool bytesRight = true;
			bool soon = true;
			int firstNumber;

			pcDdClear();
			for (int k = 0; k < 9; k++)
			{
				const uint8_t *b = ((kinds[k] == 3) ? csbk : ((kinds[k] == 6) ? head : blk));

				for (int j = 0; j < 18; j++) { blk[j] = (uint8_t)((k << 4) + j); }
				heardAt[k] = simMillis;
				simDdHear(kinds[k], DMR_DATA_HEARD_TS2 | DMR_DATA_HEARD_REPEATER, b);
				pcDdFor(60);
			}
			pcDdFor(50);
			CHECK((pcDdCount == 9) && (pcDdBad == 0), "a text heard: %d bursts to the PC (%d unreadable), expected 9", pcDdCount, pcDdBad);
			firstNumber = pcDd[0].number;
			for (int k = 0; (k < 9) && (k < pcDdCount); k++)
			{
				inOrder = inOrder && (pcDd[k].kind == kinds[k]) && (pcDd[k].number == (uint8_t)(firstNumber + k)) &&
						(pcDd[k].flags == (DMR_DATA_HEARD_TS2 | DMR_DATA_HEARD_REPEATER)) && (pcDd[k].len == ((kinds[k] == 8) ? 18 : 12));
				countsStep = countsStep && ((k == 0) || (pcDd[k].count == (uint8_t)(pcDd[k - 1].count + 2)));
				soon = soon && ((pcDd[k].at - heardAt[k]) <= 50);
				for (int j = 0; (kinds[k] >= 7) && (j < pcDd[k].len); j++) { bytesRight = bytesRight && (pcDd[k].bytes[j] == (uint8_t)((k << 4) + j)); }
			}
			bytesRight = bytesRight && (pcDdCount >= 4) && (memcmp(pcDd[3].bytes, head, 12) == 0) && (memcmp(pcDd[0].bytes, csbk, 12) == 0);
			CHECK(inOrder, "the bursts heard: kinds, numbers, flags or lengths wrong");
			CHECK(countsStep, "the count of time slots does not step by two between bursts 60 ms apart");
			CHECK(bytesRight, "the bytes of the bursts heard are not the chip's");
			CHECK(soon, "a burst took more than 50 ms to reach the PC");
		}

		// --- A session that begins as a burst is heard: INFO first
		pcSay("BYE");
		for (int i = 0; i < 50; i++) { simPass(false); }
		pcForget();
		pcSay("HELLO v=1");
		pcDdClear();
		{
			uint8_t b[12] = { 0 };

			for (int i = 0; i < 2; i++) { simPass(false); }
			simDdHear(7, 0, b);
		}
		pcDdFor(100);
		CHECK((pcDdCount == 1) && (pcDdInfoAt == 0), "a burst at the start of a session: %d bursts, INFO before burst %d", pcDdCount, pcDdInfoAt);

		// --- The ring full: what finds no room is dropped, and the numbers say so
		{
			uint8_t b[12] = { 0 };
			int gap = -1;

			pcDdClear();
			for (int k = 0; k < 40; k++) { simDdHear(7, 0, b); } // faster than the main loop takes them
			pcDdFor(50);
			simDdHear(7, 0, b);
			pcDdFor(50);
			for (int k = 1; k < pcDdCount; k++)
			{
				if (pcDd[k].number != (uint8_t)(pcDd[k - 1].number + 1)) { gap = (uint8_t)(pcDd[k].number - pcDd[k - 1].number - 1); }
			}
			CHECK((pcDdCount == 32) && (gap == 9), "40 bursts at once, then one: %d reached the PC (expected 31 and 1), a gap of %d in the numbers (expected 9)", pcDdCount, gap);
		}

		// --- A header whose checksum is wrong is not handed over; a block's flag goes with it
		{
			uint8_t b[12] = { 0 };

			pcDdClear();
			simDdHear(6, DMR_DATA_HEARD_CRC_BAD, b);
			simDdHear(3, DMR_DATA_HEARD_CRC_BAD, b);
			simDdHear(7, DMR_DATA_HEARD_CRC_BAD, b);
			pcDdFor(50);
			CHECK((pcDdCount == 1) && (pcDd[0].kind == 7) && (pcDd[0].flags == DMR_DATA_HEARD_CRC_BAD),
					"a bad header, a bad control block, a bad block: %d to the PC, the first of kind %d flags %d", pcDdCount, pcDd[0].kind, pcDd[0].flags);
		}

		// --- A transmission of one part: burst for burst, 60 ms apart, then DMRTX ok
		pcDdClear();
		simDdSentCount = 0;
		simDdKeyUps = 0;
		n = pcDdText(job, them, me, 3, 4);
		pcDdSend(7, 0, job, n, 1);
		txt = pcDdAwait(2000);
		CHECK(strcmp(txt, "DMRTX ok id=7 n=8 spi=0") == 0, "a transmission of one part: '%s'", txt);
		{
			bool same = (simDdSentCount == 8);
			bool spaced = true;
			int pos = 0;

			for (int k = 0; same && (k < simDdSentCount); k++)
			{
				same = (simDdSent[k][0] == job[pos]) && (simDdSent[k][1] == job[pos + 1]) && (memcmp(&simDdSent[k][2], &job[pos + 2], job[pos + 1]) == 0);
				spaced = spaced && ((k == 0) || ((simDdSentAt[k] - simDdSentAt[k - 1]) == 60));
				pos += (2 + job[pos + 1]);
			}
			CHECK(same, "the bursts on the air are not the PC's, in its order (%d of 8)", simDdSentCount);
			CHECK(spaced, "the bursts did not go one every other slot");
			CHECK((simDdKeyUps == 1) && (simDdPcChecksums == false), "keyed %d times, the chip's checksums left to the PC: %d", simDdKeyUps, simDdPcChecksums);
		}
		CHECK((trxTransmissionEnabled == false) && (trxIsTransmitting == false) && (LedRead(LED_RED) == 0) && (dmrDataJobInHand() == false),
				"after the transmission the radio is still keyed (%d %d), the red light on (%d) or the job in hand (%d)", trxTransmissionEnabled, trxIsTransmitting, LedRead(LED_RED), dmrDataJobInHand());

		// --- Six parts, sixteen lead-in blocks and 27 blocks, the PC's own checksums
		pcDdClear();
		simDdSentCount = 0;
		n = pcDdText(job, them, me, 16, 27);
		pcDdSend(200, 0x01, job, n, 6);
		txt = pcDdAwait(6000);
		CHECK((strcmp(txt, "DMRTX ok id=200 n=44 spi=0") == 0) && (simDdSentCount == 44) && simDdPcChecksums,
				"a transmission of six parts: '%s', %d bursts on the air, the PC's checksums %d", txt, simDdSentCount, simDdPcChecksums);

		// --- A burst the chip's link did not take: counted, and sent in the slot after next
		pcDdClear();
		simDdSentCount = 0;
		simDdFailWrites = 1;
		n = pcDdText(job, them, me, 1, 2);
		pcDdSend(8, 0, job, n, 1);
		txt = pcDdAwait(2000);
		CHECK((strcmp(txt, "DMRTX ok id=8 n=4 spi=1") == 0) && (simDdSentCount == 4), "a write the chip did not take: '%s', %d bursts on the air", txt, simDdSentCount);
		simDdFailWrites = 0;

		// --- A repeater's channel: the wake-up first; and a repeater that does not answer
		simDdRepeater = true;
		pcDdClear();
		simDdSentCount = 0;
		simDdWakes = 0;
		n = pcDdText(job, them, me, 2, 2);
		pcDdSend(9, 0, job, n, 1);
		txt = pcDdAwait(4000);
		CHECK((strcmp(txt, "DMRTX ok id=9 n=5 spi=0") == 0) && (simDdWakes == 1) && (simDdSentCount == 5),
				"on a repeater: '%s', %d wake-ups, %d bursts", txt, simDdWakes, simDdSentCount);
		simDdRepeaterAnswers = false;
		pcDdClear();
		simDdSentCount = 0;
		pcDdSend(10, 0, job, n, 1);
		txt = pcDdAwait(4000);
		CHECK((strcmp(txt, "DMRTX no id=10 no repeater") == 0) && (simDdSentCount == 0), "a repeater that does not wake: '%s', %d bursts", txt, simDdSentCount);
		pcDdFor(200);
		CHECK((trxTransmissionEnabled == false) && (LedRead(LED_RED) == 0) && (dmrDataJobInHand() == false), "after no repeater the radio is still keyed or the job in hand");
		simDdRepeater = false;
		simDdRepeaterAnswers = true;

		// --- A station talking on the slot: the transmission waits, then goes;
		// SELECT and PTT are answered "sending" meanwhile, and nothing moves the radio
		simTalkerId = 3104999;
		simTalkerTo = 3104;
		simTalkerUp = true;
		pcDdClear();
		simDdSentCount = 0;
		simDdKeyUps = 0;
		n = pcDdText(job, them, me, 1, 1);
		pcDdSend(11, 0, job, n, 1);
		pcDdFor(3000);
		CHECK((pcDdAnswers == 0) && (simDdKeyUps == 0), "a station talking: answered '%s', keyed %d times", pcDdAnswer, simDdKeyUps);
		pcSay("SELECT zone=0 ch=1");
		pcDdFor(100);
		CHECK(strcmp(pcDdOther, "SELECT no sending") == 0, "SELECT while a transmission waits: '%s'", pcDdOther);
		pcSay("PTT on");
		pcDdFor(100);
		CHECK(strcmp(pcDdOther, "PTT no sending") == 0, "PTT while a transmission waits: '%s'", pcDdOther);
		simTalkerUp = false;
		txt = pcDdAwait(1000);
		CHECK((strcmp(txt, "DMRTX ok id=11 n=3 spi=0") == 0) && (simDdKeyUps == 1), "once the station stopped: '%s'", txt);

		// --- Somebody else's data heard a moment ago: it waits for 100 ms of quiet
		{
			uint8_t b[12] = { 0 };

			pcDdClear();
			simDdSentCount = 0;
			pcDdSend(12, 0, job, n, 1);
			for (int k = 0; k < 6; k++) { simDdHear(7, 0, b); pcDdFor(60); }
			CHECK(simDdSentCount == 0, "a transmission went out while data was being heard");
			txt = pcDdAwait(1000);
			CHECK(strcmp(txt, "DMRTX ok id=12 n=3 spi=0") == 0, "after the data heard: '%s'", txt);
		}

		// --- Busy for 30 seconds: chan. busy, nothing keyed. (A session lasts
		// 35 seconds from the last HELLO, which the companion says every 10.)
		pcSay("HELLO v=1");
		simTalkerUp = true;
		pcDdClear();
		simDdKeyUps = 0;
		pcDdSend(13, 0, job, n, 1);
		txt = pcDdAwait(31000);
		CHECK((strcmp(txt, "DMRTX no id=13 chan. busy") == 0) && (simDdKeyUps == 0),
				"busy for 30 seconds: '%s', keyed %d times", txt, simDdKeyUps);
		simTalkerUp = false;
		pcSay("HELLO v=1");
		pcDdFor(200);

		// --- Refusals, with nothing keyed for any of them
		simDdKeyUps = 0;
		{
			struct { const char *what; uint32_t from; int lenFix; uint8_t reg; const char *answer; } cases[] =
			{
				{ "another station's header",    3104123, 0, 0x60, "DMRTX no id=20 not my id" },
				{ "a voice header",              0,       0, 0x10, "DMRTX no id=21 bad frame" },
				{ "a burst of 25 bytes",         0,       25, 0x70, "DMRTX no id=22 bad frame" },
				{ "a burst of no bytes",         0,       -1, 0x70, "DMRTX no id=23 bad frame" },
			};

			for (int c = 0; c < (int)(sizeof(cases) / sizeof(cases[0])); c++)
			{
				uint8_t one[40];
				int m;

				pcDdClear();
				m = pcDdText(job, them, ((cases[c].from != 0) ? cases[c].from : me), 0, 1);
				if (cases[c].reg == 0x10) { job[0] = 0x10; }
				if (cases[c].lenFix != 0)
				{
					memset(one, 0, sizeof(one));
					m = pcDdPut(job, m, cases[c].reg, one, ((cases[c].lenFix > 0) ? cases[c].lenFix : 0));
				}
				pcDdSend((uint8_t)(20 + c), 0, job, m, 1);
				txt = pcDdAwait(300);
				CHECK(strcmp(txt, cases[c].answer) == 0, "%s: '%s', expected '%s'", cases[c].what, txt, cases[c].answer);
			}

			// Another station's ID in a lead-in block
			pcDdClear();
			n = pcDdText(job, them, me, 1, 1);
			pcDdId(&job[2 + 7], 3104123);
			pcDdSend(24, 0, job, n, 1);
			txt = pcDdAwait(300);
			CHECK(strcmp(txt, "DMRTX no id=24 not my id") == 0, "another station's control block: '%s'", txt);

			// Longer than 1,536 bytes
			pcDdClear();
			n = pcDdText(job, them, me, 16, 110);
			pcDdSend(25, 0, job, n, 6);
			txt = pcDdAwait(300);
			CHECK(strcmp(txt, "DMRTX no id=25 too long") == 0, "%d bytes of bursts: '%s'", n, txt);

			// A part missing
			pcDdClear();
			n = pcDdText(job, them, me, 4, 8);
			{
				static uint8_t frame[400];
				static uint8_t kiss[900];
				int m = 0;

				frame[m++] = 26; frame[m++] = 0; frame[m++] = 0;
				memcpy(&frame[m], job, 50); m += 50;
				usbFromPc(kiss, kissEncode(kiss, 0x0B, frame, m), 64, false);
				m = 0;
				frame[m++] = 26; frame[m++] = 0x82; // part 2 after part 0
				memcpy(&frame[m], &job[50], (size_t)(n - 50)); m += (n - 50);
				usbFromPc(kiss, kissEncode(kiss, 0x0B, frame, m), 64, false);
			}
			txt = pcDdAwait(300);
			CHECK(strcmp(txt, "DMRTX no id=26 bad frame") == 0, "a part missing: '%s'", txt);

			// On FM, scanning, RX only
			n = pcDdText(job, them, me, 1, 1);
			watchKnob(1); // APRS, FM
			pcDdClear();
			pcDdSend(27, 0, job, n, 1);
			txt = pcDdAwait(300);
			CHECK(strcmp(txt, "DMRTX no id=27 FM") == 0, "on FM: '%s'", txt);
			watchKnob(4);
			simScanSet(KISS_SCAN_MOVING);
			pcDdClear();
			pcDdSend(28, 0, job, n, 1);
			txt = pcDdAwait(300);
			CHECK(strcmp(txt, "DMRTX no id=28 scanning") == 0, "scanning: '%s'", txt);
			simScanSet(KISS_SCAN_OFF);
			watchKnob(4); // where the scan left it
			simChannelRxOnly = true;
			pcDdClear();
			pcDdSend(29, 0, job, n, 1);
			txt = pcDdAwait(300);
			CHECK(strcmp(txt, "DMRTX no id=29 RX only") == 0, "RX only: '%s'", txt);
			simChannelRxOnly = false;
			CHECK(simDdKeyUps == 0, "keyed %d times for transmissions refused", simDdKeyUps);
		}

		// --- One at a time: a second while the first waits is refused
		simTalkerUp = true;
		pcDdClear();
		n = pcDdText(job, them, me, 1, 1);
		pcDdSend(30, 0, job, n, 1);
		pcDdFor(100);
		pcDdSend(31, 0, job, n, 1);
		txt = pcDdAwait(300);
		CHECK(strcmp(txt, "DMRTX no id=31 sending") == 0, "a second transmission while one waits: '%s'", txt);
		simTalkerUp = false;
		txt = pcDdAwait(1500);
		CHECK(strcmp(txt, "DMRTX ok id=30 n=3 spi=0") == 0, "the first, after: '%s'", txt);

		// --- A session that ends while one waits: it is not sent
		simTalkerUp = true;
		simDdKeyUps = 0;
		pcDdSend(32, 0, job, n, 1);
		pcDdFor(100);
		pcSay("BYE");
		pcDdFor(100);
		simTalkerUp = false;
		pcDdFor(1000);
		CHECK((simDdKeyUps == 0) && (dmrDataJobInHand() == false), "a transmission went out after BYE (keyed %d times)", simDdKeyUps);

		// --- Without a HELLO, nothing either way: the USB KISS setting's link is for other programs
		{
			uint8_t b[12] = { 0 };

			nonVolatileSettings.bitfieldOptions |= BIT_USB_KISS;
			pcForget();
			pcDdClear();
			simDdHear(6, 0, b);
			pcDdSend(33, 0, job, n, 1);
			pcDdFor(1000);
			CHECK((pcDdCount == 0) && (pcDdAnswers == 0) && (simDdKeyUps == 0) && (dmrDataIsListening() == false),
					"on the setting's link: %d bursts to the PC, %d answers, keyed %d times", pcDdCount, pcDdAnswers, simDdKeyUps);
			nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;

			// Nor in hotspot mode
			pcSay("HELLO v=1");
			pcDdFor(100);
			settingsUsbMode = USB_MODE_HOTSPOT;
			pcDdFor(10);
			pcDdClear();
			simDdHear(6, 0, b);
			pcDdFor(100);
			CHECK((pcDdCount == 0) && (dmrDataIsListening() == false), "in hotspot mode: %d bursts to the PC", pcDdCount);
			settingsUsbMode = USB_MODE_CPS;
			pcSay("BYE");
			pcDdFor(100);
		}

		{
			uint32_t heard;
			uint32_t dropped;
			uint32_t bad;

			dmrDataGetCounts(&heard, &dropped, &bad);
			printf("  counts: %lu bursts to the PC, %lu dropped for want of room, %lu bad headers\n", (unsigned long) heard, (unsigned long) dropped, (unsigned long) bad);
		}
		CHECK(simRegE0 == 0x09, "codec register is %02X at the end of the DMR data tests", simRegE0);
		pcForget();
		watchKnob(1);
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("24. DTMF and Morse for the companion's logs: CODE\n");
	{
		int failuresBefore = failures;
		const char *txt;
		uint32_t firstFreq;
		int n = 0;

		simMode = RADIO_MODE_ANALOG;
		simInVfo = false;
		watchKnob(1);
		firstFreq = currentChannelData->rxFreq;
		simPass(false);
		pcForget();
		pcSay("HELLO v=1");
		pcCodesFor(100);
		CHECK(pcCodeCount == 0, "%d codes before anything was heard", pcCodeCount);

		// --- DTMF: once, after the two seconds that end it, with the strongest signal while it came in
		simRssiDbm = -60;
		pcCodesFor(300);
		simRssiDbm = -97;
		audioLen = 0;
		genDtmf("147*0#", 100, 100);
		playAll();
		simRssiDbm = -50;
		pcCodesFor(2500);
		txt = pcCodes[0];
		CHECK((pcCodeCount == 1) && (strncmp(txt, "CODE kind=dtmf age=", 19) == 0) && (strstr(txt, " s=-97 freq=144390000 zone=0 ch=1 text=147*0# name=APRS") != NULL), "%d codes, '%s'", pcCodeCount, txt);
		CHECK((codeAge(txt) >= 3000) && (codeAge(txt) <= 3400), "its age is %lu ms", codeAge(txt)); // a second of digits, the two seconds after
		printf("  %s\n", txt);

		// --- Morse, its spaces kept
		simRssiDbm = -108;
		audioLen = 0;
		genMorse("DE W7ABC", 80, 700.0);
		playAll();
		simRssiDbm = -50;
		pcCodesFor(400);
		txt = pcCodes[0];
		CHECK((pcCodeCount == 1) && (strncmp(txt, "CODE kind=morse age=", 20) == 0) && (strstr(txt, " s=-108 freq=144390000 zone=0 ch=1 text=DE_W7ABC name=APRS") != NULL), "%d codes, '%s'", pcCodeCount, txt);
		printf("  %s\n", txt);

		// --- One digit is no code, and noise is none
		audioLen = 0;
		genDtmf("5", 100, 100);
		playAll();
		simAdcFeed = FEED_NOISE;
		audioLen = 0;
		genSilence(3000);
		playAll();
		pcCodesFor(2500);
		simAdcFeed = FEED_AUDIO;
		CHECK(pcCodeCount == 0, "%d codes from one digit and noise: '%s'", pcCodeCount, pcCodes[0]);

		// --- The radio moved on before the two seconds were over: the channel it was heard on, in the radio's own Call Log too
		simRssiDbm = -88;
		audioLen = 0;
		genDtmf("4711", 100, 100);
		playAll();
		watchKnob(2);
		CHECK(currentChannelData->rxFreq != firstFreq, "set-up: channel 2 is on the same frequency");
		pcCodesFor(500);
		txt = pcCodes[0];
		CHECK((pcCodeCount == 1) && (strstr(txt, " s=-88 freq=144390000 zone=0 ch=1 text=4711 name=APRS") != NULL), "%d codes, '%s'", pcCodeCount, txt);
		{
			uint8_t slots[CALL_LOG_ENTRIES];
			callLogEntry_t e;

			CHECK((callLogSortedSlots(slots) > 0) && callLogReadSlot(slots[0], &e) && (strcmp(e.code, "4711") == 0) && (e.rxFreq == firstFreq), "the Call Log has it on %lu", (unsigned long) e.rxFreq);
		}
		watchKnob(1);

		// --- The PC stops collecting: it is not lost
		simPcReading = false;
		audioLen = 0;
		genDtmf("2580", 100, 100);
		playAll();
		for (int i = 0; i < 4000; i++) { simPass(false); }
		simPcReading = true;
		pcCodesFor(500);
		CHECK((pcCodeCount == 1) && (strstr(pcCodes[0], " text=2580 ") != NULL), "after the PC collects again: %d codes, '%s'", pcCodeCount, pcCodes[0]);

		// --- Nobody on the link: the newest 64 wait, and only a companion is told
		pcSay("BYE");
		pcCodesFor(100);
		for (int i = 0; i < 70; i++)
		{
			char code[8];

			snprintf(code, sizeof(code), "%d", (1000 + i));
			heardCodesHearing(HEARD_CODE_DTMF);
			heardCodesKeep(HEARD_CODE_DTMF, code);
		}
		nonVolatileSettings.bitfieldOptions |= BIT_USB_KISS;
		pcCodesFor(500);
		CHECK(pcCodeCount == 0, "%d codes went to the setting's link", pcCodeCount);
		nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;
		pcSay("HELLO v=1");
		pcCodesFor(1000);
		CHECK((pcCodeCount == HEARD_CODES_KEPT) && (strstr(pcCodes[0], " text=1006 ") != NULL) && (strstr(pcCodes[PC_CODES - 1], " text=1069 ") != NULL),
				"after HELLO: %d codes, '%s' to '%s'", pcCodeCount, pcCodes[0], pcCodes[PC_CODES - 1]);

		pcSay("BYE");
		for (n = 0; n < 100; n++) { simPass(false); }
		simRssiDbm = -121;
		pcForget();
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("\n25. The crossband: what is heard on one band goes out on the other\n");
	{
		int failuresBefore = failures;
		const char *start = "XBAND start rx=446000000 tx=146340000 rxtone=1000 txtone=D023 rxmode=FMN txmode=FM pw=25000 sq=10 level=50 hang=0";
		const char *both = "XBAND start rx=446000000 tx=146340000 rxtone=1000 txtone=1072 rxmode=FMN txmode=FM pw=25000 sq=10 level=50 hang=1000"
				" both=1 rx2=146940000 tx2=446000000 rxtone2=0 txtone2=1000 pw2=5000";
		const uint32_t uhf = 44600000U;
		const uint32_t vhfOut = 14694000U;
		const char *txt;
		int keyUps;
		int cycles;
		int peak; // where the PC's bytes began
		int hum = 0;
		int n;

		simMode = RADIO_MODE_ANALOG;
		simMenuOpen = simTyping = simChannelBusy = false;
		simScanSet(KISS_SCAN_OFF);
		simInVfo = false;
		simZone = 0;
		watchKnob(2);
		simWatchAir = 0;
		simWatchAirTone = true;
		simWatchOwnBusy = false;
		simInputAir = false;
		audioLen = playPos = 0;
		simPcInLen = pcRead = 0; // the last section: nothing before it is looked at again

		// --- Only for a companion that has said HELLO, and what is refused
		(void) pcAsk(start, "XBAND");
		CHECK(crossbandIsOn() == false, "without HELLO, XBAND was obeyed");
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		txt = pcAsk("XBAND go", "XBAND");
		CHECK(strcmp(txt, "XBAND no bad request") == 0, "XBAND go: '%s'", txt);
		txt = pcAsk("XBAND start rx=446000000 tx=146340000 rxmode=FM txmode=FM", "XBAND");
		CHECK(strcmp(txt, "XBAND no bad request") == 0, "without a squelch: '%s'", txt);
		txt = pcAsk("XBAND start rx=446000000 tx=446500000 rxmode=FM txmode=FM sq=10", "XBAND");
		CHECK(strcmp(txt, "XBAND no same band") == 0, "both on 70 cm: '%s'", txt);
		txt = pcAsk("XBAND start rx=446000000 tx=146340000 rxmode=FM txmode=FM sq=10 both=1 rx2=446500000 tx2=146940000", "XBAND");
		CHECK(strcmp(txt, "XBAND no same band") == 0, "the way back listening on the input's band: '%s'", txt);
		txt = pcAsk("XBAND start rx=446000000 tx=222000000 rxmode=FM txmode=FM sq=10", "XBAND");
		CHECK(strcmp(txt, "XBAND no TX out of band") == 0, "out on 222 MHz: '%s'", txt);
		simMenuOpen = true;
		txt = pcAsk(start, "XBAND");
		CHECK(strcmp(txt, "XBAND no menu open") == 0, "with Radio Setup open: '%s'", txt);
		simMenuOpen = false;
		CHECK((simXbGoes == 0) && (simChannelNumber == 2), "a refused crossband moved the radio");

		// --- Started: the VFO on the input, the output's tone and width set, STAT says it listens
		txt = pcAsk(start, "XBAND");
		CHECK((strcmp(txt, "XBAND ok") == 0) && crossbandIsOn() && simInVfo && (simChannel.rxFreq == uhf) && (simChannel.txFreq == 14634000U) &&
				(simChannel.rxTone == 1000) && (simWide == false) && (simXbPower == 8) && (simSquelch == 10),
				"XBAND start: '%s', on %u and %u, tone %u, wide %d, power %d", txt, (unsigned) simChannel.rxFreq, (unsigned) simChannel.txFreq, (unsigned) simChannel.rxTone, simWide, simXbPower);
		pcCollect("-", 1200); // STAT, passed over and kept
		txt = pcLastStat;
		CHECK(strstr(txt, " xb=1 ") != NULL, "listening: '%s'", txt);
		pcAsk("AUDIO on", "AUDIO");

		// --- What would move the radio, or go out among those on it, is refused
		txt = pcAsk("SWEEP start id=7 lo=144000000 hi=148000000 step=12500 wait=4", "SWEEP");
		CHECK(strcmp(txt, "SWEEP no crossband") == 0, "a waterfall during the crossband: '%s'", txt);
		pcSendFrame("KD7YCX-9", "APRS", NULL, ">not here");
		txt = pcAwaitTx(1000);
		CHECK(strcmp(txt, "TX no crossband") == 0, "a packet of the PC's during the crossband: '%s'", txt);
		txt = pcAsk(start, "XBAND");
		CHECK(strcmp(txt, "XBAND no crossband") == 0, "started twice: '%s'", txt);

		// --- A carrier without the tone does not key it
		keyUps = simKeyUps;
		simWatchAirTone = false;
		simWatchAir = uhf;
		for (n = 0; n < 1000; n++) { simPass(false); }
		CHECK(simKeyUps == keyUps, "a station without the input's tone keyed the radio");
		simWatchAir = 0;
		simWatchAirTone = true;
		for (n = 0; n < 500; n++) { simPass(false); }

		// --- With it: keyed on the output, the sound goes out, its tone does not, and the PC has the sound too
		audioLen = playPos = 0;
		for (n = 0; n < 24000; n++)
		{
			audio[audioLen++] = (int16_t) ((1500.0 * sin((2.0 * M_PI * 1000.0 * n) / 8000.0)) + (1500.0 * sin((2.0 * M_PI * 100.0 * n) / 8000.0)));
		}
		simPwmLogLen = 0;
		simWatchAir = uhf;
		for (n = 0; (n < 400) && (trxTransmissionEnabled == false); n++) { simPass(false); }
		CHECK(trxTransmissionEnabled && (n < 150) && (simKeyUps == (keyUps + 1)), "the input opened: keyed %d after %d ms", trxTransmissionEnabled, n);
		CHECK(crossbandKeepsReceiver(false) && (crossbandKeepsReceiver(true) == false), "the input's receiver is not the one kept on");
		CHECK(crossbandTxWide(false), "the output does not have its own width");
		peak = simPcInLen;
		for (n = 0; n < 2000; n++) { simPass(false); }
		CHECK(simRegE0 == 0x8B, "the codec register while the crossband transmits is %02X, not 8B", simRegE0);
		pcSound(peak, simPcInLen);
		pcCollect("-", 200);
		txt = pcLastStat;
		CHECK((strstr(txt, " tx=1 ") != NULL) && (strstr(txt, " xb=2 ") != NULL), "relaying: '%s'", txt);
		CHECK((soundFrames >= 98) && (soundFrames <= 120) && (soundGaps == 0), "two seconds of the input's sound for the PC: %d frames, %d missing", soundFrames, soundGaps);
		txt = pcAsk("PTT on", "PTT");
		CHECK(strcmp(txt, "PTT no crossband") == 0, "the PC's PTT while somebody goes through: '%s'", txt);

		// The tone of a second and a half in the middle of it: 1 kHz at half of
		// full scale, and what is left of the 100 Hz.
		{
			double re = 0.0, im = 0.0, hre = 0.0, him = 0.0;
			const int from = 6000, count = 8000;

			for (n = 0; n < count; n++)
			{
				double v = simPwmLog[from + n];

				re += (v * cos((2.0 * M_PI * 1000.0 * n) / 8000.0));
				im += (v * sin((2.0 * M_PI * 1000.0 * n) / 8000.0));
				hre += (v * cos((2.0 * M_PI * 100.0 * n) / 8000.0));
				him += (v * sin((2.0 * M_PI * 100.0 * n) / 8000.0));
			}
			cycles = (int) ((2.0 * sqrt((re * re) + (im * im))) / count);
			hum = (int) ((2.0 * sqrt((hre * hre) + (him * him))) / count);
			CHECK((cycles >= 230) && (cycles <= 285), "the input's 1 kHz swings the pin by %d, not about 270", cycles);
			// 38 dB down, less what the treble going down leaves the low end louder by: the transmitter takes that off again
			CHECK(hum <= 16, "the input's 100 Hz tone goes out too: %d beside %d", hum, cycles);
		}

		// --- A voice peak that pushes the noise up does not end it
		simXbLoud = true;
		for (n = 0; n < 1000; n++) { simPass(false); }
		simXbLoud = false;
		CHECK(trxTransmissionEnabled && (simKeyUps == (keyUps + 1)), "a loud voice ended the over");

		// --- The station stops: what it said has gone out, the radio unkeys and listens again
		simWatchAir = 0;
		for (n = 0; (n < 2000) && trxTransmissionEnabled; n++) { simPass(false); }
		CHECK((trxTransmissionEnabled == false) && (n >= 200) && (n < 800), "unkeyed %d ms after the station stopped", n);
		for (n = 0; n < 100; n++) { simPass(false); }
		CHECK((simPwmOn == false) && (simRegE0 == 0x09) && (crossbandState() == CROSSBAND_LISTENING), "after an over: pin %d, codec %02X, state %d", simPwmOn, simRegE0, crossbandState());
		CHECK((pcCollect("PTT end", 200) == 0) || (strncmp(pcLines[0], "PTT", 3) != 0), "the PC was told of a PTT it does not have: '%s'", pcLines[0]);

		// --- A dropout of a fifth of a second does not unkey it
		keyUps = simKeyUps;
		playPos = 0;
		simWatchAir = uhf;
		for (n = 0; n < 1000; n++) { simPass(false); }
		simWatchAir = 0;
		for (n = 0; n < 200; n++) { simPass(false); }
		simWatchAir = uhf;
		for (n = 0; n < 1000; n++) { simPass(false); }
		CHECK(trxTransmissionEnabled && (simKeyUps == (keyUps + 1)), "a short dropout: keyed %d times", (simKeyUps - keyUps));

		pcAsk("AUDIO off", "AUDIO");

		// --- The time-out timer: it waits for the station to stop, and works again afterwards
		(void) txLimitSetSeconds(60U);
		simWatchAir = 0;
		for (n = 0; n < 1500; n++) { simPass(false); }
		keyUps = simKeyUps;
		simWatchAir = uhf;
		for (int t = 0; t < 6; t++)
		{
			pcSay("HELLO");
			for (n = 0; n < 10500; n++) { simPass(false); }
			simPcInLen = pcRead = 0;
		}
		CHECK((trxTransmissionEnabled == false) && (simKeyUps == (keyUps + 1)) && (crossbandState() == CROSSBAND_TIMED_OUT), "after 63 s of one station: keyed %d, %d times, state %d", trxTransmissionEnabled, (simKeyUps - keyUps), crossbandState());
		simWatchAir = 0;
		for (n = 0; n < 1200; n++) { simPass(false); }
		CHECK(crossbandState() == CROSSBAND_LISTENING, "the station that timed out has stopped: state %d", crossbandState());
		(void) txLimitSetSeconds(300U);

		// --- Stop, in the middle of an over: unkeyed, and the radio back on its channel
		simWatchAir = uhf;
		for (n = 0; n < 1000; n++) { simPass(false); }
		CHECK(trxTransmissionEnabled, "set-up: not relaying");
		txt = pcAsk("XBAND stop", "XBAND");
		CHECK(strcmp(txt, "XBAND ok") == 0, "XBAND stop: '%s'", txt);
		for (n = 0; n < 300; n++) { simPass(false); }
		CHECK((trxTransmissionEnabled == false) && (crossbandIsOn() == false) && (simInVfo == false) && (simChannelNumber == 2) && (simChannel.rxFreq == 14652000U),
				"after XBAND stop: keyed %d, on %d, channel %d", trxTransmissionEnabled, crossbandIsOn(), simChannelNumber);
		CHECK((pcCollect("XBAND end", 200) == 0) || (strncmp(pcLines[0], "XBAND", 5) != 0), "the PC was told why its own stop ended it: '%s'", pcLines[0]);
		simWatchAir = 0;

		// --- A key at the radio ends it, does nothing else, and the PC is told
		pcAsk(start, "XBAND");
		CHECK(crossbandTouched(false, false) == false, "with nothing touched, the keys were taken");
		CHECK(crossbandTouched(true, true), "the key that ends the crossband reached the screen");
		n = pcCollect("XBAND end", 500);
		CHECK((n >= 1) && (strcmp(pcLines[n - 1], "XBAND end radio") == 0) && (crossbandIsOn() == false) && (simChannelNumber == 2), "a key at the radio: '%s'", ((n >= 1) ? pcLines[n - 1] : ""));
		CHECK(crossbandTouched(false, true) && crossbandTouched(false, false) && (crossbandTouched(true, true) == false), "the key was not held back until let go, or the next one was");

		// --- Both ways: a station on the repeater's output takes the VFO there and goes out on the input's frequency
		keyUps = simKeyUps;
		txt = pcAsk(both, "XBAND");
		CHECK((strcmp(txt, "XBAND ok") == 0) && (simChannel.rxFreq == uhf), "both ways: '%s'", txt);
		playPos = 0;
		simWatchAir = vhfOut;
		for (n = 0; (n < 1500) && (trxTransmissionEnabled == false); n++) { simPass(false); }
		CHECK(trxTransmissionEnabled && (simChannel.rxFreq == vhfOut) && (simChannel.txFreq == uhf) && (simChannel.txTone == 1000) && simWide && (simXbPower == 6) && (crossbandState() == CROSSBAND_BACK),
				"the way back: keyed %d after %d ms, on %u and %u, power %d, state %d", trxTransmissionEnabled, n, (unsigned) simChannel.rxFreq, (unsigned) simChannel.txFreq, simXbPower, crossbandState());
		CHECK((crossbandTxWide(true) == false) && crossbandKeepsReceiver(true), "the way back: the width or the receiver is not its own");
		for (n = 0; n < 1000; n++) { simPass(false); }
		simWatchAir = 0;
		for (n = 0; (n < 3000) && trxTransmissionEnabled; n++) { simPass(false); }
		CHECK((n >= 1000) && (n < 1600), "a hang of a second: unkeyed %d ms after the station stopped", n);

		// And the answer from the input's side
		simWatchAir = uhf;
		for (n = 0; (n < 1500) && (trxTransmissionEnabled == false); n++) { simPass(false); }
		CHECK(trxTransmissionEnabled && (simChannel.rxFreq == uhf) && (crossbandState() == CROSSBAND_OUT) && (simKeyUps == (keyUps + 2)), "the answer: keyed %d after %d ms, on %u", trxTransmissionEnabled, n, (unsigned) simChannel.rxFreq);
		simWatchAir = 0;
		for (n = 0; n < 2500; n++) { simPass(false); }

		// The idle receiver sees a signal that is not there: the VFO goes to look once, not to and fro
		simWatchIdleStuck = true;
		cycles = simXbGoes;
		for (n = 0; n < 5000; n++) { simPass(false); }
		CHECK((simXbGoes - cycles) <= 2, "a signal only the idle receiver sees: the VFO moved %d times in 5 s", (simXbGoes - cycles));
		simWatchIdleStuck = false;
		for (n = 0; n < 1000; n++) { simPass(false); }

		// A carrier on the input without its tone, there for good: the other direction goes on working, and the VFO does not go to and fro
		simWatchAirTone = false;
		simWatchAir = uhf;
		cycles = simXbGoes;
		for (n = 0; n < 5000; n++) { simPass(false); }
		CHECK((trxTransmissionEnabled == false) && ((simXbGoes - cycles) <= 1), "a carrier without the tone: keyed %d, the VFO moved %d times in 5 s", trxTransmissionEnabled, (simXbGoes - cycles));
		simWatchAirTone = true;
		simWatchAir = 0;
		for (n = 0; n < 300; n++) { simPass(false); }

		// --- The companion goes without a word: it ends with the session, transmitting or not
		simWatchAir = uhf;
		for (n = 0; n < 1000; n++) { simPass(false); }
		CHECK(trxTransmissionEnabled, "set-up: not relaying");
		pcSay("BYE");
		for (n = 0; n < 300; n++) { simPass(false); }
		CHECK((trxTransmissionEnabled == false) && (crossbandIsOn() == false) && (simChannelNumber == 2), "after BYE: keyed %d, on %d", trxTransmissionEnabled, crossbandIsOn());
		simWatchAir = 0;
		watchKnob(1);
		audioLen = playPos = 0;
		simPwmLogLen = 0;
		pcForget();
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("\n26. Decode Channel: the receiver between FM and DMR for the PC\n");
	{
		int failuresBefore = failures;
		const char *txt;
		int n;

		simMode = RADIO_MODE_ANALOG;
		simMenuOpen = simTyping = simChannelBusy = simDmrOnAir = false;
		simScanSet(KISS_SCAN_OFF);
		simWatchAir = 0;
		audioLen = playPos = 0;
		simPcInLen = pcRead = 0;

		(void) pcAsk("DECODE on", "DECODE");
		CHECK(decodeListenIsOn() == false, "without HELLO, DECODE was obeyed");
		pcSay("HELLO v=1");
		pcAwaitInfo(100);
		txt = pcAsk("DECODE dmr look=500", "DECODE");
		CHECK(strcmp(txt, "DECODE no not decoding") == 0, "a look before DECODE on: '%s'", txt);
		txt = pcAsk("DECODE", "DECODE");
		CHECK(strcmp(txt, "DECODE no bad request") == 0, "DECODE alone: '%s'", txt);
		simMenuOpen = true;
		txt = pcAsk("DECODE on", "DECODE");
		CHECK((strcmp(txt, "DECODE no menu open") == 0) && (decodeListenIsOn() == false), "with a menu open: '%s'", txt);
		simMenuOpen = false;

		// --- On, on FM: STAT says so, nothing is transmitted, Channel Watch's receivers are kept
		txt = pcAsk("DECODE on", "DECODE");
		CHECK((strcmp(txt, "DECODE ok") == 0) && (decodeListenState() == DECODE_LISTEN_FM) && (simMode == RADIO_MODE_ANALOG), "DECODE on: '%s', state %d", txt, decodeListenState());
		(void) pcCollect("nothing", 1200); // a second: STAT is kept in pcLastStat
		CHECK(strstr(pcLastStat, " dec=1 t=") != NULL, "STAT on FM: '%s'", pcLastStat);
		CHECK(strcmp(aprsSendCheckChannel(), "decoding") == 0, "a transmission was not refused");
		txt = pcAsk("PTT on", "PTT");
		CHECK((strcmp(txt, "PTT no decoding") == 0) && (trxTransmissionEnabled == false), "the PC's PTT: '%s'", txt);
		txt = pcAsk("DECODE dmr look=50", "DECODE");
		CHECK((strcmp(txt, "DECODE no bad request") == 0) && (simMode == RADIO_MODE_ANALOG), "a look of 50 ms: '%s'", txt);

		// --- A look with no DMR there: back on FM by itself, in the time given
		txt = pcAsk("DECODE dmr look=500", "DECODE");
		CHECK((strcmp(txt, "DECODE ok") == 0) && (simMode == RADIO_MODE_DIGITAL) && (decodeListenState() == DECODE_LISTEN_DMR), "a look: '%s', state %d", txt, decodeListenState());
		for (n = 0; (n < 2000) && (simMode == RADIO_MODE_DIGITAL); n++) { simPass(false); }
		CHECK((n > 300) && (n <= 500) && (decodeListenState() == DECODE_LISTEN_FM), "back on FM after %d ms more, state %d", n, decodeListenState());

		// --- One frame by chance is not DMR
		pcAsk("DECODE dmr look=500", "DECODE");
		simGoodFrames++;
		for (n = 0; n < 700; n++) { simPass(false); }
		CHECK(simMode == RADIO_MODE_ANALOG, "one good frame kept the radio on DMR");

		// --- DMR there: found, and it stays, also after it has stopped, until told
		simDmrOnAir = true;
		pcAsk("DECODE dmr look=500", "DECODE");
		for (n = 0; (n < 500) && (decodeListenState() != DECODE_LISTEN_HEARD); n++) { simPass(false); }
		CHECK(n < 200, "DMR found after %d ms", n);
		(void) pcCollect("nothing", 100); // at once, not with the next second's
		CHECK(strstr(pcLastStat, " dec=3 t=") != NULL, "STAT with DMR there: '%s'", pcLastStat);
		simDmrOnAir = false;
		for (n = 0; n < 5000; n++) { simPass(false); }
		CHECK((simMode == RADIO_MODE_DIGITAL) && (decodeListenState() == DECODE_LISTEN_DMR), "5 s after DMR stopped: mode %d, state %d", simMode, decodeListenState());
		txt = pcAsk("DECODE fm", "DECODE");
		CHECK((strcmp(txt, "DECODE ok") == 0) && (simMode == RADIO_MODE_ANALOG), "DECODE fm: '%s'", txt);

		// --- Off in the middle of a look: the channel's own mode, with its filters, and no end told
		pcAsk("DECODE dmr", "DECODE");
		txt = pcAsk("DECODE off", "DECODE");
		for (n = 0; n < 20; n++) { simPass(false); }
		CHECK((strcmp(txt, "DECODE ok") == 0) && (decodeListenIsOn() == false) && (simMode == RADIO_MODE_ANALOG), "DECODE off: '%s', mode %d", txt, simMode);
		CHECK(aprsSendCheckChannel() == NULL, "transmitting is still refused: '%s'", aprsSendCheckChannel());
		n = pcCollect("DECODE end", 200);
		CHECK((n == 0) || (strncmp(pcLines[0], "DECODE", 6) != 0), "the PC was told why its own DECODE off ended it: '%s'", pcLines[0]);

		// --- On a DMR channel it begins on DMR, and goes back there
		simMode = RADIO_MODE_DIGITAL;
		pcAsk("DECODE on", "DECODE");
		CHECK(decodeListenState() == DECODE_LISTEN_DMR, "on a DMR channel: state %d", decodeListenState());
		pcAsk("DECODE fm", "DECODE");
		CHECK(simMode == RADIO_MODE_ANALOG, "a DMR channel listened to on FM: mode %d", simMode);
		pcAsk("DECODE off", "DECODE");
		for (n = 0; n < 20; n++) { simPass(false); }
		CHECK(simMode == RADIO_MODE_DIGITAL, "the DMR channel put back: mode %d", simMode);
		simMode = RADIO_MODE_ANALOG;

		// --- The PTT at the radio during a look: the radio is put back first, and that press does nothing
		pcAsk("DECODE on", "DECODE");
		pcAsk("DECODE dmr", "DECODE");
		CHECK(decodeListenTouched(false, false) == false, "with nothing touched, the keys were taken");
		CHECK(decodeListenTouched(true, true), "the PTT pressed during a look reached the transmitter");
		n = pcCollect("DECODE end", 500);
		CHECK((n >= 1) && (strcmp(pcLines[n - 1], "DECODE end radio") == 0) && (decodeListenIsOn() == false) && (simMode == RADIO_MODE_ANALOG),
				"the PTT at the radio: '%s', mode %d", ((n >= 1) ? pcLines[n - 1] : ""), simMode);
		CHECK(decodeListenTouched(false, true) && decodeListenTouched(false, false) && (decodeListenTouched(true, true) == false), "the press was not held back until let go, or the next one was");

		// --- Another channel set meanwhile: it is over, and the radio is left there
		pcAsk("DECODE on", "DECODE");
		pcAsk("SELECT zone=0 ch=2", "SELECT");
		n = pcCollect("DECODE end", 500);
		CHECK((n >= 1) && (strcmp(pcLines[n - 1], "DECODE end moved") == 0) && (decodeListenIsOn() == false) && (simChannelNumber == 2), "another channel: '%s'", ((n >= 1) ? pcLines[n - 1] : ""));

		// --- The companion goes without a word
		simMode = RADIO_MODE_ANALOG;
		pcAsk("DECODE on", "DECODE");
		pcAsk("DECODE dmr", "DECODE");
		CHECK(simMode == RADIO_MODE_DIGITAL, "set-up: not on DMR");
		pcSay("BYE");
		for (n = 0; n < 50; n++) { simPass(false); }
		CHECK((decodeListenIsOn() == false) && (simMode == RADIO_MODE_ANALOG), "after BYE: on %d, mode %d", decodeListenIsOn(), simMode);
		pcForget();
		printf("  %s\n", ((failures > failuresBefore) ? "FAILED" : "ok"));
	}

	printf("\n%s (%d failure%s)\n", (failures ? "FAILED" : "ALL PASSED"), failures, ((failures == 1) ? "" : "s"));
	return (failures ? 1 : 0);
}
#endif // RADIOSIM
