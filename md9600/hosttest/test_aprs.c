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
#include <math.h>
#include "main.h"
#include "functions/aprs.h"
#include "functions/aprsDecode.h"
#include "functions/callLog.h"
#include "functions/dtmfDecode.h"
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
	return inPart + (decimalPart / 8388608.0);
}

static uint32_t doubleToFixed32(double v)
{
	uint32_t sign = ((v < 0) ? 0x80000000U : 0U);
	double a = fabs(v);
	uint32_t ip = (uint32_t) a;

	return (sign | (ip << 23) | (uint32_t)((a - ip) * 8388608.0));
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

int  menuSystemGetCurrentMenuNumber(void) { return UI_APRS_LOG; }
void uiNotificationShow(int type, int id, uint32_t durationInMs, const char *message, bool immediateRender) { (void) type; (void) id; (void) durationInMs; (void) message; (void) immediateRender; }
void displayThemeApply(themeItem_t fgItem, themeItem_t bgItem) { (void) fgItem; (void) bgItem; }
void displayThemeResetToDefault(void) { }
uint32_t buttonsRead(uint16_t *frontPanelButtons, bool sk2IsLatched) { (void) frontPanelButtons; (void) sk2IsLatched; return 0; }
void rxPowerSavingSetState(ecoPhase_t newState) { (void) newState; }
void HRC6000ClearIsWakingState(void) { }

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
int codeplugAPRSGetIndexOfName(char *configName) { (void) configName; return 0; }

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
bool trxCheckAnalogSquelch(void)
{
	if ((simBusyChecks > 0) && (--simBusyChecks == 0)) { simChannelBusy = false; }
	return simChannelBusy;
}
void vTaskDelay(uint32_t ticks) { simMillis += ticks; }

// Keying up, as trxSetTX() and HRC6000SetFMTx() do it: the codec register is
// written with the microphone on. The receive capture has to have let go, and
// handed the register back, before this - not on its next pass of the loop.
static int  simKeyUps = 0;
static bool simToneOn = false; // the C6000's tone generator is feeding the modulator
void trxSetTX(void)
{
	CHECK((i2sRxTapCallback == NULL) && !simAdcRunning, "the radio was keyed with the receive capture still running");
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

// Appends one transmission to the audio buffer.
static void modPacket(const char *from, const char *to, const char *digi, const char *info)
{
	uint8_t f[300];
	int n = 0;
	uint16_t crc = 0xFFFF;
	int ones = 0;

	n += putCall(f + n, to, false);
	n += putCall(f + n, from, (digi == NULL));
	if (digi != NULL) { n += putCall(f + n, digi, true); }
	f[n++] = 0x03;
	f[n++] = 0xF0;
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
		simTxSampleAcc += (8000.0 / 1200.0);
		while (simTxSampleAcc >= 1.0)
		{
			simTxPhase += ((2.0 * M_PI * f) / 8000.0);
			if (audioLen < MAX_AUDIO) { audio[audioLen++] = (int16_t)(8000.0 * sin(simTxPhase)); }
			simTxSampleAcc -= 1.0;
		}
	}
}

static int kbPending; // the simulated keypad, further down

static void simPass(bool hasSignal)
{
	uiEvent_t loopEv;

	simMillis++;
	simPolls = 0;
	uiDataGlobal.dateTimeSecs = (1796480000U + (simMillis / 1000U)); // 5 December 2026, and counting

	if ((simMillis % 20U) == 0)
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

	fmAudioTapTick(hasSignal);
	fiveToneDecodeTick(hasSignal);
	morseDecodeTick(hasSignal);
	aprsDecodeTick(hasSignal);

	simTransmitTick();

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
	audioLen = 0;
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
		// used. Sent to this radio's own callsign, so that what comes back is
		// what a station being written to would see.
		memset(&simAprsConfig, 0, sizeof(simAprsConfig));
		memcpy(simAprsConfig.name, "Mobile", 6);
		simAprsConfig.senderSSID = 9;
		memcpy(simAprsConfig.paths[0].name, "WIDE2", 5);
		simAprsConfig.paths[0].SSID = 2;
		simAprsConfigCount = 1;
		hold(KEY_RED);
		typeText("kk7tst");
		press(KEY_DOWN);
		typeText("test");
		expectOnAir(":KK7TST   :test");
		CHECK(strcmp(heardFrom(), "KK7TST-9") == 0, "sent as '%s', expected the configuration's SSID: KK7TST-9", heardFrom());
		CHECK((aprsDecodeGetCount() == 1) && aprsDecodeIsMessageForMe(0) && (strcmp(aprsDecodeGetMessageText(0), "test") == 0), "the station written to would not see it as a message for it");

		// The same with the configuration chosen by the channel. On such a
		// channel the main loop resets the keyboard while the packet goes out;
		// the keypad must still give letters afterwards.
		simChannel.aprsConfigIndex = 1;
		expectOnAir(":KK7TST   :test");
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

	printf("\n%s (%d failure%s)\n", (failures ? "FAILED" : "ALL PASSED"), failures, ((failures == 1) ? "" : "s"));
	return (failures ? 1 : 0);
}
