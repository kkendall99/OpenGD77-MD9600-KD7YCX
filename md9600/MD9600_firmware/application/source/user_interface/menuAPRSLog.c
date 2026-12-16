/*
 * Copyright (C) 2026 TA8BMO
 * Copyright (C) 2026 KD7YCX (MD-9600 port)
 *
 * MD-9600 port of the APRS log screen. The position parsing, the distance and
 * bearing arithmetic and the layout of what is shown are TA8BMO's (uiTxScreen.c
 * in the MD-UV380 firmware); the drawing is redone for a 128x64 mono display.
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
// APRS stations heard, on the MD-9600 (Menu > Logs > APRS Log).
//
// This is one of the logs behind the Logs screen (menuLogs.c), which opens it
// with aprsLogPageOpen() and passes it the keys with aprsLogPageHandle().
//
// Three pages, and the way into three more:
//
//   List         one row per station, newest first: callsign, distance, and the
//                compass point it lies in.
//   Station      one station in full: how it got here, how long ago, distance
//                and bearing, coordinates, and its comment.
//   Diagnostics  what the audio capture and the demodulator are doing: the
//                level on each of the two audio routes, which one the decoders
//                are listening to, and whether packets are getting through.
//                See fmAudioTap.c.
//   Send         the composers: an APRS message, a WhatsApp message, an e-mail.
//                They are in menuAPRSSend.c; this file opens them and hands
//                them the keys.
//
// Keys (the channel knob and the microphone's B/C work as Up/Down on the list
// and the station page):
//
//   List         Up/Down move, Green opens the station, Green held opens the
//                diagnostics, * (P4 on the front panel) the composer, # clears
//                the list, Red goes back to Logs.
//   Station      Up/Down step through the stations, * the composer, # clears,
//                Red back to the list.
//   Diagnostics  Up/Down choose the audio route (Auto, ADC, Codec), the knob
//                chooses what the codec digitises, Green switches "capture
//                with the squelch closed" on and off, Red back.
//
// The 6x8 font gives 21 characters a line and seven lines; everything is laid
// out on that grid.
// ---------------------------------------------------------------------------
#include <math.h>
#include "functions/aprsDecode.h"
#include "functions/aprsKiss.h"
#include "functions/channelWatch.h"
#include "functions/fmAudioTap.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "functions/stackGauge.h"
#include "functions/ticks.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "interfaces/gps.h" // after uiUtilities.h, which has the time type it uses

#define APRS_LINE_CHARS   21
#define APRS_LINE_BUF     (APRS_LINE_CHARS + 1)
#define APRS_LIST_ROWS    6
#define APRS_ROW_HEIGHT   9
#define APRS_BODY_Y       11  // first line under the header and its rule

typedef enum
{
	APRS_PAGE_LIST = 0,
	APRS_PAGE_STATION,
	APRS_PAGE_DIAG,
	APRS_PAGE_SEND // a composer is open: menuAPRSSend.c has the screen and the keys
} aprsPage_t;

static aprsPage_t aprsPage = APRS_PAGE_LIST;
static int        aprsLogIndex = 0;   // the highlighted station, 0 = newest
static int        aprsListTop = 0;    // the station on the first row
static uint32_t   aprsLastDraw = 0;
static int        aprsLastCount = -1;

// The station being looked at, by name: a new packet moves every row down one,
// and the highlight should stay on the station rather than on the row.
static char aprsSelCall[APRS_CALL_LEN + 1] = "";
static bool aprsSelForMe = false;

// ---------------------------------------------------------------------------
// Taking the information field apart. Unchanged from the MD-UV380 firmware,
// apart from the symbol names being English only.
// ---------------------------------------------------------------------------
#define APRS_SYMBOL_FLAG   '\x01'
#define APRS_SYMBOL_OTHER  '\x02'

static const char *aprsSymbolName(char code)
{
	switch (code)
	{
		case APRS_SYMBOL_FLAG: return "Flag";
		case '#': return "Digi";
		case '&': return "Gateway";
		case 'I': return "IGate";
		case '-': return "House";
		case '>': return "Car";
		case 'k': return "Truck";
		case 'u': return "Pickup";
		case 'v': return "Van";
		case '<': return "Motorbike";
		case 'j': return "Jeep";
		case 'b': return "Bicycle";
		case '[': return "Person";
		case '_': return "Weather";
		case 'r': return "Repeater";
		case 'Y': return "Boat";
		case 's': return "Ship";
		case '^': return "Aircraft";
		case 'O': return "Balloon";
		case 'a': return "Ambulance";
		case 'f': return "Fire";
		case 'P': return "Police";
		case '$': return "Phone";
		default:  return NULL;
	}
}

// Degrees and minutes to degrees with four decimals, in integers only: this
// build links newlib-nano, whose printf has no floating point at all.
static int aprsMinutesToFrac(int mm, int hundredths)
{
	return ((((mm * 100) + hundredths) * 10) + 3) / 6;
}

static int aprsDigits(const char *s, int n)
{
	int v = 0;

	for (int i = 0; i < n; i++)
	{
		if ((s[i] < '0') || (s[i] > '9'))
		{
			return -1;
		}
		v = ((v * 10) + (s[i] - '0'));
	}
	return v;
}

// The compressed form of a position report, which is what most trackers send.
//
// Layout after the data type character: symbol table, four characters of
// latitude, four of longitude, symbol code, two of course/speed, one of
// compression type.
static bool aprsFindCompressedPosition(const char *info, int *latDeg, int *latFrac, char *latHemi,
		int *lonDeg, int *lonFrac, char *lonHemi, char *symCode, int *commentAt)
{
	int len = (int) strlen(info);
	int p;
	char t = info[0];

	if ((t == '!') || (t == '='))
	{
		p = 1;
	}
	else if ((t == '/') || (t == '@'))
	{
		p = 8; // a timestamp comes first
	}
	else
	{
		return false;
	}

	if (len < (p + 13))
	{
		return false;
	}

	// The symbol table is '/', '\', or an overlay character. In the compressed
	// form an overlay digit 0-9 is sent as 'a'-'j', never as the digit itself:
	// a digit here is the first latitude digit of an uncompressed report
	// ("!3734.56N/..."), which digipeaters send, and decoding that as base-91
	// put the station thousands of kilometres away.
	{
		char tab = info[p];

		if ((tab != '/') && (tab != '\\') && (((tab < 'A') || (tab > 'Z')) && ((tab < 'a') || (tab > 'j'))))
		{
			return false;
		}
	}

	// Eight characters of base-91, which is printable 33 to 124.
	for (int i = 1; i <= 8; i++)
	{
		char c = info[p + i];

		if ((c < 33) || (c > 124))
		{
			return false;
		}
	}

	{
		int32_t y = 0;
		int32_t x = 0;
		double lat, lon;

		for (int i = 0; i < 4; i++)
		{
			y = ((y * 91) + (info[p + 1 + i] - 33));
			x = ((x * 91) + (info[p + 5 + i] - 33));
		}

		lat = (90.0 - ((double) y / 380926.0));
		lon = (-180.0 + ((double) x / 190463.0));

		if ((lat < -90.0) || (lat > 90.0) || (lon < -180.0) || (lon > 180.0))
		{
			return false;
		}

		*latHemi = ((lat < 0.0) ? 'S' : 'N');
		*lonHemi = ((lon < 0.0) ? 'W' : 'E');
		if (lat < 0.0)
		{
			lat = -lat;
		}
		if (lon < 0.0)
		{
			lon = -lon;
		}

		*latDeg = (int) lat;
		*latFrac = (int)((lat - (double) *latDeg) * 10000.0);
		*lonDeg = (int) lon;
		*lonFrac = (int)((lon - (double) *lonDeg) * 10000.0);
	}

	symCode[0] = info[p + 9];
	symCode[1] = info[p]; // its table
	*commentAt = (p + 13);
	return true;
}

// Finds a position anywhere in the payload rather than at a fixed offset: four
// digits, a point, two digits, N or S, then the same again nine characters
// later for longitude. symCode gets two characters: the symbol, then its table.
static bool aprsFindPosition(const char *info, int *latDeg, int *latFrac, char *latHemi,
		int *lonDeg, int *lonFrac, char *lonHemi, char *symCode, int *commentAt)
{
	int len = (int) strlen(info);

	if (aprsFindCompressedPosition(info, latDeg, latFrac, latHemi, lonDeg, lonFrac, lonHemi,
			symCode, commentAt))
	{
		return true;
	}

	for (int p = 0; p <= (len - 19); p++)
	{
		int dd, mm, hh, dd2, mm2, hh2;

		if ((info[p + 4] != '.') || ((info[p + 7] != 'N') && (info[p + 7] != 'S')))
		{
			continue;
		}
		if ((info[p + 14] != '.') || ((info[p + 17] != 'E') && (info[p + 17] != 'W')))
		{
			continue;
		}

		dd = aprsDigits(info + p, 2);
		mm = aprsDigits(info + p + 2, 2);
		hh = aprsDigits(info + p + 5, 2);
		dd2 = aprsDigits(info + p + 9, 3);
		mm2 = aprsDigits(info + p + 12, 2);
		hh2 = aprsDigits(info + p + 15, 2);

		if ((dd < 0) || (mm < 0) || (hh < 0) || (dd2 < 0) || (mm2 < 0) || (hh2 < 0))
		{
			continue;
		}
		if ((dd > 90) || (mm > 59) || (dd2 > 180) || (mm2 > 59))
		{
			continue;
		}

		*latDeg = dd;
		*latFrac = aprsMinutesToFrac(mm, hh);
		*latHemi = info[p + 7];
		*lonDeg = dd2;
		*lonFrac = aprsMinutesToFrac(mm2, hh2);
		*lonHemi = info[p + 17];
		symCode[0] = info[p + 18];
		symCode[1] = info[p + 8]; // its table, between latitude and longitude
		*commentAt = (p + 19);
		return true;
	}

	return false;
}

// Where the radio is: a live GPS fix, otherwise the last position it kept (the
// GPS updates it, and it can be set in the settings). Nothing is shown when the
// radio has never had one.
static bool aprsLogOwnPosition(double *lat, double *lon)
{
#if defined(HAS_GPS)
	if ((nonVolatileSettings.gps > GPS_MODE_OFF) && ((gpsData.Status & GPS_STATUS_HAS_FIX) == GPS_STATUS_HAS_FIX))
	{
		*lat = gpsData.LatitudeHiRes;
		*lon = gpsData.LongitudeHiRes;
		return true;
	}
#endif

	if (nonVolatileSettings.locationLat != SETTINGS_UNITIALISED_LOCATION_LAT)
	{
		*lat = latLongFixed32ToDouble(nonVolatileSettings.locationLat);
		*lon = latLongFixed32ToDouble(nonVolatileSettings.locationLon);
		return true;
	}

	return false;
}

// What can be said about where a station is.
typedef enum
{
	APRS_POS_NONE = 0, // the packet carries no position
	APRS_POS_ZERO,     // it does, but 0,0 - a beacon sent with no GPS fix
	APRS_POS_NO_OWN,   // it does, but this radio has never had a position to measure from
	APRS_POS_OK
} aprsPosState_t;

typedef struct
{
	aprsPosState_t state;
	char   symbol;     // APRS symbol code, 0 when there is no position
	int    commentAt;  // where the comment starts in the info field
	int    latDeg, latFrac, lonDeg, lonFrac; // fractions in 1/10000ths of a degree
	char   latHemi, lonHemi;
	double km;
	int    degrees;    // bearing from here to the station, 0 = north, clockwise
} aprsStation_t;

// Position, distance and bearing of one packet. Great-circle distance and the
// initial bearing, from this radio's own position.
static void aprsLogLocate(const char *info, aprsStation_t *s)
{
	const double toRad = 0.017453292519943295;
	double ownLat;
	double ownLon;
	char sym[2] = { 0, 0 };

	memset(s, 0, sizeof(*s));

	if (aprsFindPosition(info, &s->latDeg, &s->latFrac, &s->latHemi, &s->lonDeg, &s->lonFrac, &s->lonHemi,
			sym, &s->commentAt) == false)
	{
		s->state = APRS_POS_NONE;
		s->symbol = 0;
		s->commentAt = 0;
		return;
	}

	// The same character means something else in the alternate table ('\', or an
	// overlay letter or digit): "\<" is a red flag, not a motorcycle. Only the few
	// that keep their meaning there - digi, gateway, car, house, usually with an
	// overlay - stay as they are.
	s->symbol = sym[0];
	if ((sym[1] != '/') && (strchr("#&>-", sym[0]) == NULL))
	{
		s->symbol = ((sym[0] == '<') ? APRS_SYMBOL_FLAG : APRS_SYMBOL_OTHER);
	}

	if ((s->latDeg == 0) && (s->latFrac == 0) && (s->lonDeg == 0) && (s->lonFrac == 0))
	{
		s->state = APRS_POS_ZERO;
		return;
	}

	if (aprsLogOwnPosition(&ownLat, &ownLon) == false)
	{
		s->state = APRS_POS_NO_OWN;
		return;
	}

	double lat = ((double) s->latDeg + ((double) s->latFrac / 10000.0));
	double lon = ((double) s->lonDeg + ((double) s->lonFrac / 10000.0));
	double p1 = (ownLat * toRad);
	double p2 = (((s->latHemi == 'S') ? -lat : lat) * toRad);
	double dl = ((((s->lonHemi == 'W') ? -lon : lon) - ownLon) * toRad);
	double a = ((sin((p2 - p1) / 2.0) * sin((p2 - p1) / 2.0)) + (cos(p1) * cos(p2) * sin(dl / 2.0) * sin(dl / 2.0)));
	double bearing = (atan2((sin(dl) * cos(p2)), ((cos(p1) * sin(p2)) - (sin(p1) * cos(p2) * cos(dl)))) / toRad);

	if (bearing < 0.0)
	{
		bearing += 360.0;
	}

	s->km = (2.0 * 6371.0 * atan2(sqrt(a), sqrt(1.0 - a)));
	s->degrees = (((int) (bearing + 0.5)) % 360);
	s->state = APRS_POS_OK;
}

// "12.3 km" under ten kilometres, "123 km" above. Integer formatting only -
// newlib-nano's printf has no floating point. compact drops the space.
static void aprsLogDistanceText(char *out, size_t len, double km, bool compact)
{
	if (km < 10.0)
	{
		int tenths = (int) ((km * 10.0) + 0.5);

		snprintf(out, len, "%d.%d%skm", (tenths / 10), (tenths % 10), (compact ? "" : " "));
	}
	else
	{
		snprintf(out, len, "%d%skm", (int) (km + 0.5), (compact ? "" : " "));
	}
}

static const char *aprsLogCompassPoint(int degrees)
{
	static const char * const points[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };

	return points[((degrees + 22) / 45) % 8];
}

// How long ago a packet was heard.
static void aprsLogAgeText(char *out, size_t len, uint16_t minutes)
{
	if (minutes == 0)
	{
		snprintf(out, len, "now");
	}
	else if (minutes < 60)
	{
		snprintf(out, len, "%u min", (unsigned) minutes);
	}
	else if (minutes < 1440)
	{
		snprintf(out, len, "%u h", (unsigned) (minutes / 60));
	}
	else
	{
		snprintf(out, len, "%u d", (unsigned) (minutes / 1440));
	}
}

// ---------------------------------------------------------------------------
// Drawing, for 128x64 in one colour.
// ---------------------------------------------------------------------------

// The header: one line of the small font on a filled bar.
static void aprsDrawHeader(const char *text)
{
	displayFillRect(0, 0, DISPLAY_SIZE_X, 9, false);
	displayPrintCore(1, 1, text, FONT_SIZE_1, TEXT_ALIGN_LEFT, true);
}

static void aprsDrawLine(int line, const char *text)
{
	char cut[APRS_LINE_BUF];

	snprintf(cut, sizeof(cut), "%s", text); // never past the right-hand edge, whatever the numbers grow to
	displayPrintAt(1, (APRS_BODY_Y + (line * APRS_ROW_HEIGHT)), cut, FONT_SIZE_1);
}

// Text wrapped at the line length, from a given line down to the bottom. A line
// ends at a space where there is one in its second half; a longer word is cut.
static void aprsDrawWrapped(int firstLine, const char *text)
{
	char buf[APRS_LINE_BUF];
	int len = (int) strlen(text);
	int pos = 0;

	for (int line = firstLine; (line < APRS_LIST_ROWS) && (pos < len); line++)
	{
		int take = (len - pos);

		if (take > APRS_LINE_CHARS)
		{
			take = APRS_LINE_CHARS;

			for (int i = APRS_LINE_CHARS; i > (APRS_LINE_CHARS / 2); i--)
			{
				if (text[pos + i] == ' ')
				{
					take = i;
					break;
				}
			}
		}

		snprintf(buf, sizeof(buf), "%.*s", take, (text + pos));
		aprsDrawLine(line, buf);
		pos += take;

		while (text[pos] == ' ')
		{
			pos++; // the next line does not start with the space this one ended at
		}
	}
}

static void aprsDrawList(int count)
{
	char buf[APRS_LINE_BUF];
	char dist[12];
	aprsStation_t st;

	snprintf(buf, sizeof(buf), "APRS %d station%s", count, ((count == 1) ? "" : "s"));
	aprsDrawHeader(buf);

	if (aprsLogIndex < aprsListTop)
	{
		aprsListTop = aprsLogIndex;
	}
	else if (aprsLogIndex >= (aprsListTop + APRS_LIST_ROWS))
	{
		aprsListTop = ((aprsLogIndex - APRS_LIST_ROWS) + 1);
	}

	for (int row = 0; row < APRS_LIST_ROWS; row++)
	{
		int entry = (aprsListTop + row); // aprsDecodeGet*() count from the newest already
		int16_t y = (APRS_BODY_Y + (row * APRS_ROW_HEIGHT));
		bool focused = (entry == aprsLogIndex);

		if (entry >= count)
		{
			break;
		}

		aprsLogLocate(aprsDecodeGetInfo(entry), &st);

		if (st.state == APRS_POS_OK)
		{
			aprsLogDistanceText(dist, sizeof(dist), st.km, true);
			snprintf(buf, sizeof(buf), "%-9.9s %7.7s %-2.2s", aprsDecodeGetFrom(entry), dist, aprsLogCompassPoint(st.degrees));
		}
		else
		{
			snprintf(buf, sizeof(buf), "%-9.9s %7.7s", aprsDecodeGetFrom(entry), (aprsDecodeIsMessageForMe(entry) ? "Msg" : "--"));
		}

		if (focused)
		{
			displayFillRect(0, (y - 1), DISPLAY_SIZE_X, APRS_ROW_HEIGHT, false);
		}
		displayPrintCore(1, y, buf, FONT_SIZE_1, TEXT_ALIGN_LEFT, focused);
	}
}

static void aprsDrawStation(int count)
{
	char buf[APRS_LINE_BUF];
	char part[16];
	aprsStation_t st;
	int entry = aprsLogIndex;
	const char *info = aprsDecodeGetInfo(entry);
	const char *via = aprsDecodeGetVia(entry);
	const char *text;
	int line;

	// The header says how it got here: through which digipeater, or direct.
	if (via[0] != 0)
	{
		snprintf(buf, sizeof(buf), "%d/%d via %s", (aprsLogIndex + 1), count, via);
	}
	else
	{
		snprintf(buf, sizeof(buf), "%d/%d direct", (aprsLogIndex + 1), count);
	}
	aprsDrawHeader(buf);

	aprsLogLocate(info, &st);

	// Callsign in the large font, with how long ago and what it is beside it.
	displayPrintAt(0, APRS_BODY_Y, aprsDecodeGetFrom(entry), FONT_SIZE_3);
	aprsLogAgeText(part, sizeof(part), aprsDecodeGetAgeMinutes(entry));
	displayPrintAt(76, APRS_BODY_Y, part, FONT_SIZE_1);
	{
		const char *name = ((st.symbol != 0) ? aprsSymbolName(st.symbol) : NULL);

		if (name != NULL)
		{
			snprintf(part, sizeof(part), "%.8s", name);
			displayPrintAt(76, (APRS_BODY_Y + 8), part, FONT_SIZE_1);
		}
		else if (aprsDecodeIsMessageForMe(entry))
		{
			// A message has no symbol to name, and the place is free: it says
			// how to answer.
			displayPrintAt(76, (APRS_BODY_Y + 8), "P4:reply", FONT_SIZE_1);
		}
	}

	text = (info + st.commentAt);
	line = 2; // the callsign took the first two

	if (aprsDecodeIsMessageForMe(entry))
	{
		aprsDrawLine(line++, ">> MESSAGE FOR YOU");
		text = aprsDecodeGetMessageText(entry);
	}
	else if (st.state == APRS_POS_OK)
	{
		aprsLogDistanceText(part, sizeof(part), st.km, false);
		snprintf(buf, sizeof(buf), "%s %s %03d", part, aprsLogCompassPoint(st.degrees), st.degrees);
		aprsDrawLine(line++, buf);
	}
	else if (st.state == APRS_POS_ZERO)
	{
		aprsDrawLine(line++, "Sender had no GPS fix");
	}
	else if (st.state == APRS_POS_NO_OWN)
	{
		aprsDrawLine(line++, "Own position unknown");
	}
	else
	{
		if (info[0] == ':')
		{
			char to[10];

			snprintf(to, sizeof(to), "%.9s", (info + 1));
			snprintf(buf, sizeof(buf), "Message -> %s", to);
			aprsDrawLine(line++, buf);
			text = (info + (((int) strlen(info) > 11) ? 11 : (int) strlen(info)));
		}
		else if (info[0] == '>')
		{
			aprsDrawLine(line++, "Status");
			text = (info + 1);
		}
		// anything else is shown whole below
	}

	// Coordinates, wherever there is a real position to give.
	if (((st.state == APRS_POS_OK) || (st.state == APRS_POS_NO_OWN)) && (aprsDecodeIsMessageForMe(entry) == false))
	{
		snprintf(buf, sizeof(buf), "%d.%04d%c %d.%04d%c", st.latDeg, st.latFrac, st.latHemi, st.lonDeg, st.lonFrac, st.lonHemi);
		aprsDrawLine(line++, buf);
	}

	// The comment or message text, wrapped, in what room is left.
	aprsDrawWrapped(line, text);
}

static const char *aprsInputName(fmAudioTapInput_t input)
{
	switch (input)
	{
		case FM_TAP_INPUT_MIC:  return "MIC";
		case FM_TAP_INPUT_BIT5: return "B5";
		case FM_TAP_INPUT_BIT4: return "B4";
		default:                return "RX";
	}
}

static const char *aprsSourceName(fmAudioTapSource_t source)
{
	switch (source)
	{
		case FM_TAP_SOURCE_ADC:   return "ADC";
		case FM_TAP_SOURCE_CODEC: return "Cdc";
		default:                  return "Auto";
	}
}

// What the capture and the demodulator are doing. Read it like this:
//
//   Src Auto>ADC*      the route chosen, and the one the decoders are listening
//                      to right now; the star means something has been decoded
//                      from it. F is "capture with the squelch closed".
//   ADC lvl / dc       how loud the receiver's audio is on the processor's own
//                      input, and the DC level of that pin (0..4095). The level
//                      should jump on open-squelch noise and on a signal with
//                      modulation, and drop on a clean carrier.
//   Cdc lvl / pk       the same for the C6000 codec route.
//   I2S / E0 / input   whether the codec is clocking, its control register as
//                      found and as set, and what it was asked to digitise.
//   Tone               the demodulator's confidence: near 96% on clean 1200
//                      baud packet, 20-40% on noise.
//   USB on 12          the APRS link over USB (aprsKiss.c): off; on (the USB
//                      KISS setting); PC (the companion said HELLO); CPS
//                      (paused for the CPS); HS (hotspot mode). Then how many
//                      decoded packets went to the PC. (This line used to end
//                      with the count of HDLC flags seen.)
//   ok / bad / sw      frames that passed their checksum, frames that did not,
//                      and how often Auto changed route.
//   Sq f / s / h / d   (two seconds in ten, in place of the line above) the
//                      FM squelch's hold through voice peaks: the band's signal
//                      strength with the squelch closed, the station's while it
//                      is open, the peaks held through since switch-on, and how
//                      far the strength had fallen at the last reading that
//                      would have closed the squelch. About two counts a dB.
//                      A hold needs s 30 or more over f, and d 20 or less.
//   Stk i / m / c      (two seconds in ten, in its place too) bytes of each
//                      stack never used since switch-on: the interrupts', the
//                      main loop's, the DMR chip's task's (stackGauge.c).
static void aprsDrawDiag(void)
{
	char buf[APRS_LINE_BUF + 16];
	fmAudioTapStatus_t s;
	uint32_t flags, good, bad, plausible, preamble;

	fmAudioTapGetStatus(&s);
	aprsDecodeGetStats(&flags, &good, &bad, &plausible, &preamble);

	aprsDrawHeader("DIAG ^v=src OK=force");

	snprintf(buf, sizeof(buf), "Src %s>%s%s F:%s", aprsSourceName(s.source),
			((s.primary == FM_TAP_ROUTE_ADC) ? "ADC" : "Cdc"), (s.proven ? "*" : " "), (fmAudioTapGetForce() ? "on" : "off"));
	aprsDrawLine(0, buf);

	if (s.adcRunning)
	{
		snprintf(buf, sizeof(buf), "ADC lvl%6u dc%5u", (unsigned) s.adcLevel, (unsigned) s.adcDc);
	}
	else
	{
		snprintf(buf, sizeof(buf), "ADC off  blk %lu", (unsigned long) s.adcBlocks);
	}
	aprsDrawLine(1, buf);

	if (s.running)
	{
		snprintf(buf, sizeof(buf), "Cdc lvl%6u pk%5u", (unsigned) s.levelL, (unsigned) s.peakL);
	}
	else
	{
		snprintf(buf, sizeof(buf), "Cdc off  blk %lu", (unsigned long) s.blocks);
	}
	aprsDrawLine(2, buf);

	if (s.haveCodecReg)
	{
		snprintf(buf, sizeof(buf), "I2S %s E0 %02X>%02X %s", (s.clockSeen ? "ok" : "NO"), s.codecRegFound, s.codecRegSet, aprsInputName(fmAudioTapGetInput()));
	}
	else
	{
		snprintf(buf, sizeof(buf), "I2S -- E0 --    %s", aprsInputName(fmAudioTapGetInput()));
	}
	aprsDrawLine(3, buf);

	{
		uint32_t toPc, fromPc, lost;

		aprsKissGetCounts(&toPc, &fromPc, &lost);
		snprintf(buf, sizeof(buf), "Tone %d%% USB %s %lu", aprsDecodeGetTonePeakPct(), aprsKissStateName(), (unsigned long) (toPc % 1000UL));
	}
	aprsDrawLine(4, buf);

	// (KD7YCX) The last line takes turns, two seconds each, five in all: the
	// decoder's counts, Channel Watch's line while the watch is on, the
	// squelch's hold, the decoder or the watch again, and the stacks.
	uint32_t turn = ((ticksGetMillis() / 2000U) % 5U);

	if ((channelWatchChannel() != 0) && channelWatchIsOn() && ((turn == 1U) || (turn == 3U)))
	{
		channelWatchDiagLine(buf);
	}
	else if (turn == 4U)
	{
		// (KD7YCX) Bytes of each stack never used since switch-on (stackGauge.c).
		stackGaugeLine(buf, (int) sizeof(buf));
	}
	else if (turn == 2U)
	{
		// (KD7YCX) And two seconds in eight, the FM squelch's hold through voice peaks (trx.c).
		// Floor/station, peaks held through, dropouts, and of the last dropout why
		// the squelch closed and how far the strength had fallen: 21 characters
		// at the most.
		uint8_t floor, station;
		uint16_t holds, dropouts;
		char why;
		int16_t drop;

		trxSquelchHoldGetDiag(&floor, &station, &holds, &dropouts, &why, &drop);
		snprintf(buf, sizeof(buf), "Sq%u/%u h%u x%u%c%d", (unsigned) floor, (unsigned) station, (unsigned) (holds % 100U), (unsigned) (dropouts % 100U),
				why, (int) ((drop > 199) ? 199 : ((drop < 0) ? 0 : drop)));
	}
	else
	{
		snprintf(buf, sizeof(buf), "ok %lu bad %lu sw %lu", (unsigned long) (good % 10000UL), (unsigned long) (bad % 10000UL), (unsigned long) (s.switches % 1000UL));
	}
	aprsDrawLine(5, buf);
}

static void aprsShowScreen(void)
{
	int count = aprsDecodeGetCount();

	displayClearBuf();

	if (aprsPage == APRS_PAGE_DIAG)
	{
		aprsDrawDiag();
		displayRender();
		return;
	}

	if (count == 0)
	{
		char buf[APRS_LINE_BUF];

		aprsPage = APRS_PAGE_LIST;
		aprsLogIndex = 0;
		aprsListTop = 0;
		aprsSelCall[0] = 0;

		aprsDrawHeader("APRS");
		displayPrintCentered(20, "No packets", FONT_SIZE_3);
		snprintf(buf, sizeof(buf), "Signal %d%%", aprsDecodeGetTonePeakPct());
		displayPrintCentered(38, buf, FONT_SIZE_1);
		displayPrintCentered(47, "P4: send a message", FONT_SIZE_1);
		displayPrintCentered(56, "Hold Ent: diagnostics", FONT_SIZE_1);
		displayRender();
		return;
	}

	// Follow the station being looked at to wherever it now is in the list.
	if (aprsSelCall[0] != 0)
	{
		for (int r = 0; r < count; r++)
		{
			if ((strcmp(aprsDecodeGetFrom(r), aprsSelCall) == 0) && (aprsDecodeIsMessageForMe(r) == aprsSelForMe))
			{
				aprsLogIndex = r;
				break;
			}
		}
	}

	if (aprsLogIndex >= count)
	{
		aprsLogIndex = (count - 1);
	}
	if (aprsLogIndex < 0)
	{
		aprsLogIndex = 0;
	}

	snprintf(aprsSelCall, sizeof(aprsSelCall), "%s", aprsDecodeGetFrom(aprsLogIndex));
	aprsSelForMe = aprsDecodeIsMessageForMe(aprsLogIndex);

	if (aprsPage == APRS_PAGE_STATION)
	{
		aprsDrawStation(count);
	}
	else
	{
		aprsDrawList(count);
	}

	displayRender();
}

// Leaving the diagnostics always puts the capture back to normal: the receiver
// as the codec's input, and only while the squelch is open. The choice of
// route is kept until the radio is switched off.
static void aprsLeaveDiag(void)
{
	fmAudioTapSetInput(FM_TAP_INPUT_RX);
	fmAudioTapSetForce(false);
	aprsPage = APRS_PAGE_LIST;
}

// The Logs screen opens the APRS log: the list, newest station first.
void aprsLogPageOpen(uiEvent_t *ev)
{
	aprsPage = APRS_PAGE_LIST;
	aprsLogIndex = 0;
	aprsListTop = 0;
	aprsSelCall[0] = 0;
	aprsLastDraw = ev->time;
	aprsLastCount = aprsDecodeGetCount();
	aprsShowScreen();
}

bool aprsLogIsComposing(void)
{
	return (aprsPage == APRS_PAGE_SEND);
}

// One pass with the APRS log open. Returns false when Red was pressed on the
// list: back to the Logs screen.
bool aprsLogPageHandle(uiEvent_t *ev)
{
	// A composer looks after itself, as this log does within the Logs screen.
	if (aprsPage == APRS_PAGE_SEND)
	{
		if (aprsSendPageHandle(ev) == false)
		{
			keypadAlphaEnable = false; // plain keys again: nothing in the log types text
			aprsPage = APRS_PAGE_LIST;
			aprsLastDraw = ev->time;
			aprsLastCount = aprsDecodeGetCount();
			aprsShowScreen();
		}
		return true;
	}

	if (ev->hasEvent)
	{
		bool down = (KEYCHECK_PRESS(ev->keys, KEY_DOWN) || KEYCHECK_PRESS(ev->keys, KEY_FRONT_DOWN));
		bool up = (KEYCHECK_PRESS(ev->keys, KEY_UP) || KEYCHECK_PRESS(ev->keys, KEY_FRONT_UP));
		bool right = (KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_ROTARY_INCREMENT));
		bool left = (KEYCHECK_PRESS(ev->keys, KEY_LEFT) || KEYCHECK_PRESS(ev->keys, KEY_ROTARY_DECREMENT));
		bool next = (down || right);
		bool prev = (up || left);

		if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
		{
			aprsShowScreen();
			return true;
		}

		if (aprsPage == APRS_PAGE_DIAG)
		{
			if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
			{
				aprsLeaveDiag();
				aprsShowScreen();
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
			{
				fmAudioTapSetForce(!fmAudioTapGetForce());
				aprsShowScreen();
			}
			else if (down || up)
			{
				int source = (int) fmAudioTapGetSource();

				source = ((source + (down ? 1 : (FM_TAP_SOURCE_COUNT - 1))) % FM_TAP_SOURCE_COUNT);
				fmAudioTapSetSource((fmAudioTapSource_t) source);
				aprsShowScreen();
			}
			else if (right || left)
			{
				int input = (int) fmAudioTapGetInput();

				input = ((input + (right ? 1 : (FM_TAP_INPUT_COUNT - 1))) % FM_TAP_INPUT_COUNT);
				fmAudioTapSetInput((fmAudioTapInput_t) input);
				aprsShowScreen();
			}
			return true;
		}

		// Red: from a station back to the list, from the list out of the menu.
		if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			if (aprsPage == APRS_PAGE_STATION)
			{
				aprsPage = APRS_PAGE_LIST;
				aprsShowScreen();
			}
			else
			{
				return false; // back to the Logs screen
			}
			return true;
		}

		// Green opens the highlighted station; held, the diagnostics.
		if (KEYCHECK_LONGDOWN(ev->keys, KEY_GREEN))
		{
			aprsPage = APRS_PAGE_DIAG;
			aprsShowScreen();
			return true;
		}

		// STAR (P4 on the front panel) opens the composer, as on the MD-UV380. If
		// the highlighted packet was a message to us, its sender goes in as the
		// addressee, so replying is one key.
		if (KEYCHECK_SHORTUP(ev->keys, KEY_STAR))
		{
			if ((aprsDecodeGetCount() > 0) && aprsDecodeIsMessageForMe(aprsLogIndex))
			{
				uiAPRSMessagePresetTo(aprsDecodeGetFrom(aprsLogIndex));
			}
			aprsPage = APRS_PAGE_SEND;
			aprsSendPageOpen(ev);
			return true;
		}

		if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{
			if ((aprsPage == APRS_PAGE_LIST) && (aprsDecodeGetCount() > 0))
			{
				aprsPage = APRS_PAGE_STATION;
				aprsShowScreen();
			}
			return true;
		}

		if (KEYCHECK_SHORTUP(ev->keys, KEY_HASH))
		{
			aprsDecodeClear();
			aprsLogIndex = 0;
			aprsListTop = 0;
			aprsSelCall[0] = 0;
			aprsPage = APRS_PAGE_LIST;
			soundSetMelody(MELODY_ACK_BEEP);
			aprsShowScreen();
			// The main loop beeps for a key after the screen has seen it, and
			// that beep would replace this one. It does not for an event with
			// the key taken out.
			ev->keys.key = 0;
			ev->keys.event = 0;
			return true;
		}

		// Through the list, or from one station to the next when one is open.
		if (next)
		{
			if (aprsLogIndex < (aprsDecodeGetCount() - 1))
			{
				aprsLogIndex++;
			}
			aprsSelCall[0] = 0; // the row just chosen, not the station that was there
			aprsShowScreen();
			return true;
		}

		if (prev)
		{
			if (aprsLogIndex > 0)
			{
				aprsLogIndex--;
			}
			aprsSelCall[0] = 0;
			aprsShowScreen();
			return true;
		}
	}

	// Repaint on a timer, so the ages and the counters move, and at once when a
	// new station arrives.
	{
		int count = aprsDecodeGetCount();
		uint32_t interval = ((aprsPage == APRS_PAGE_DIAG) ? 250U : 1000U);

		if (count != aprsLastCount)
		{
			aprsLastCount = count;
			displayLightTrigger(false);
			aprsLastDraw = ev->time;
			aprsShowScreen();
		}
		else if ((uint32_t)(ev->time - aprsLastDraw) >= interval)
		{
			aprsLastDraw = ev->time;
			aprsShowScreen();
		}
	}

	return true;
}
