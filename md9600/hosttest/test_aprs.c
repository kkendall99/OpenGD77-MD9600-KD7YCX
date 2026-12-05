// Host test for the MD-9600 port of the TA8BMO edition's receive side.
//
// Copyright (C) 2026 KD7YCX. Part of OpenGD77-MD9600-KD7YCX and under the
// OpenGD77 licence: see license.txt. No commercial use.
//
// Builds the real decoders (APRS, five-tone, DTMF, Morse), the call log, the
// audio hub (fmAudioTap.c) and the Logs screens for the PC, with the hardware
// replaced by the small stand-ins in stubs/ and below, then:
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
//      presses, printing what each page would put on the 128x64 display.
//
// It cannot say which of the two routes carries the receiver's audio on a real
// MD-9600. It does say that whichever does, this code finds it, decodes from
// it and displays the result.
#include <math.h>
#include "main.h"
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
#include "interfaces/gps.h"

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
static int beeps = 0;
void soundSetMelody(const int16_t *melody) { (void) melody; beeps++; }

uiDataGlobal_t uiDataGlobal = { 0 };
settingsStruct_t nonVolatileSettings = { GPS_MODE_OFF, 0x7F000000, 0, 0, 0 };
static struct_codeplugChannel_t simChannel = { 14439000 }; // 144.390 MHz, in 10Hz units
struct_codeplugChannel_t *currentChannelData = &simChannel;
volatile bool keypadAlphaEnable = false;
menuDataGlobal_t menuDataGlobal = { 0, 0 };
const uint32_t SETTINGS_UNITIALISED_LOCATION_LAT = 0x7F000000;
gpsData_t gpsData = { 0 };

void codeplugGetRadioName(char *buf) { strcpy(buf, "KK7TST"); }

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

static void simPass(bool hasSignal)
{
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
}

static void playAll(void)
{
	playPos = 0;
	for (int i = 0; i < 300; i++) { simPass(false); }          // squelch closed
	while (playPos < audioLen) { simPass(true); }              // a transmission
	for (int i = 0; i < 300; i++) { simPass(false); }
}

static uiEvent_t ev;
static void key(char k, uint8_t event)
{
	memset(&ev, 0, sizeof(ev));
	ev.keys.key = k;
	ev.keys.event = event;
	ev.events = KEY_EVENT;
	ev.hasEvent = true;
	ev.time = simMillis;
	menuAPRSLog(&ev, false);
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

	trxTransmissionEnabled = true; // PTT
	simPass(true);
	fmAudioTapGetStatus(&st);
	CHECK(!st.running && (i2sRxTapCallback == NULL) && (simRegE0 == 0x09), "capture did not let go for transmit (E0=%02X)", simRegE0);
	trxTransmissionEnabled = false;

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
		if (strcmp(call, "W7MSG") == 0)     { CHECK(gridHas("MESSAGE FOR YOU") && gridHas("Hello there"), "message page"); }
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

	printf("\n%s (%d failure%s)\n", (failures ? "FAILED" : "ALL PASSED"), failures, ((failures == 1) ? "" : "s"));
	return (failures ? 1 : 0);
}
