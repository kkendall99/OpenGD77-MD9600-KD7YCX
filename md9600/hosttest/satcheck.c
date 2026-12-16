// satcheck: the firmware's satellite arithmetic (functions/satellite.c, the
// stock OpenGD77 file, untouched) run on this PC, so that the OpenGD77
// Companion's Satellites tab can be compared with what the radio's own
// Satellite screen says (companion/test/SatTests.cs, docs/satellites.md 5.2).
//
// Copyright (C) 2026 KD7YCX. Part of OpenGD77-MD9600-KD7YCX and under the
// OpenGD77 licence: see license.txt. No commercial use.
//
// Built by `make satcheck`. Reads commands on stdin, one to a line, and
// answers on stdout:
//
//   obs <lat> <lon>             the observer, degrees (height 0, as the radio)
//   tle                         the next two lines are a two-line element set
//   freq <rx> <tx>              the voice pair, in the firmware's 10 Hz units
//   at <unix>                   -> at <unix> <elevation> <azimuth> <rx> <tx>
//   passes <unix>               -> pass <aos> <los> <maxel>, for each pass
//                                  the radio would list from that moment
//                                  (24 hours, 14 at most), then "end"
//
// The elements are packed into the 4-bit form the CPS writes to the codeplug
// and handed to satelliteTLE2Native(), as the radio does with what it reads.

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "functions/satellite.h"

satelliteFreq_t currentSatelliteFreqIndex;

struct tm *gmtime_r_Custom(const time_t_custom *tim_p, struct tm *res)
{
	time_t t = (time_t)*tim_p;
	return gmtime_r(&t, res);
}

// The CPS's packing: each character one of "0123456789. +-", four bits.
static void pack(const char *text, int chars, uint8_t *out)
{
	static const char table[] = "0123456789. +-*";
	for (int i = 0; i < chars; i += 2)
	{
		const char *a = strchr(table, text[i]);
		const char *b = strchr(table, text[i + 1]);
		int hi = a ? (int)(a - table) : 11;
		int lo = b ? (int)(b - table) : 11;
		out[i / 2] = (uint8_t)((hi << 4) | lo);
	}
}

// From the two lines, the fields the CPS keeps: line 1 the epoch and the
// decay rate (24 characters), line 2 inclination to revolution number with
// the spaces between them left out (56).
static void loadTle(const char *l1, const char *l2, satelliteData_t *sat)
{
	char a[25], b[57];
	memcpy(a, l1 + 18, 14);         // YYDDD.DDDDDDDD
	memcpy(a + 14, l1 + 33, 10);    // first derivative of the mean motion
	a[24] = 0;
	memcpy(b, l2 + 8, 8);           // inclination
	memcpy(b + 8, l2 + 17, 8);      // RAAN
	memcpy(b + 16, l2 + 26, 7);     // eccentricity
	memcpy(b + 23, l2 + 34, 8);     // argument of perigee
	memcpy(b + 31, l2 + 43, 8);     // mean anomaly
	memcpy(b + 39, l2 + 52, 11);    // mean motion
	memcpy(b + 50, l2 + 63, 5);     // revolution number
	b[55] = ' ';
	b[56] = 0;
	for (int i = 0; i < 56; i++)
	{
		if (b[i] == 0 || b[i] == '\n' || b[i] == '\r')
		{
			b[i] = ' ';
		}
	}
	uint8_t k1[12], k2[28];
	pack(a, 24, k1);
	pack(b, 56, k2);
	satelliteTLE2Native("SAT", k1, k2, sat);
}

int main(void)
{
	static satelliteData_t sat;
	char line[256], l1[256], l2[256];
	satelliteResults_t r;

	while (fgets(line, sizeof(line), stdin))
	{
		if (strncmp(line, "obs ", 4) == 0)
		{
			float lat, lon;
			sscanf(line + 4, "%f %f", &lat, &lon);
			satelliteSetObserverLocation(lat, lon, 0);
		}
		else if (strncmp(line, "tle", 3) == 0)
		{
			if (!fgets(l1, sizeof(l1), stdin) || !fgets(l2, sizeof(l2), stdin))
			{
				return 1;
			}
			loadTle(l1, l2, &sat);
		}
		else if (strncmp(line, "freq ", 5) == 0)
		{
			unsigned rx, tx;
			sscanf(line + 5, "%u %u", &rx, &tx);
			sat.freqs[SATELLITE_VOICE_FREQ].rxFreq = rx;
			sat.freqs[SATELLITE_VOICE_FREQ].txFreq = tx;
		}
		else if (strncmp(line, "at ", 3) == 0)
		{
			time_t_custom t = (time_t_custom)strtoul(line + 3, NULL, 10);
			satelliteCalculateForDateTimeSecs(&sat, t, &r, SATELLITE_PREDICTION_LEVEL_FULL);
			printf("at %u %.4f %.4f %u %u\n", (unsigned)t, r.elevation, r.azimuth,
				   (unsigned)r.freqs[SATELLITE_VOICE_FREQ].rxFreq, (unsigned)r.freqs[SATELLITE_VOICE_FREQ].txFreq);
		}
		else if (strncmp(line, "passes ", 7) == 0)
		{
			// As menuSatelliteScreen.c's predictions: from now, or from half an
			// hour back when the satellite is up; each next search half an hour
			// after the set before; 24 hours; at most 14.
			time_t_custom now = (time_t_custom)strtoul(line + 7, NULL, 10);
			time_t_custom start;
			predictionStateMachineData_t state;
			memset(&sat.predictions, 0, sizeof(sat.predictions));
			satelliteCalculateForDateTimeSecs(&sat, now, &r, SATELLITE_PREDICTION_LEVEL_TIME_AND_ELEVATION_ONLY);
			start = (r.elevation < 0) ? now : now - 30 * 60;
			for (int n = 0; n < NUM_SATELLITE_PREDICTIONS - 1; n++)
			{
				satellitePass_t *p = &sat.predictions.passes[n];
				memset(&state, 0, sizeof(state));
				state.state = PREDICTION_STATE_INIT_AOS;
				while (satellitePredictNextPassFromDateTimeSecs(&state, &sat, start, now + 24 * 60 * 60, 500, p) &&
					   state.state != PREDICTION_STATE_COMPLETE)
				{
				}
				if (state.state != PREDICTION_STATE_COMPLETE)
				{
					break;
				}
				printf("pass %u %u %d\n", (unsigned)p->satelliteAOS, (unsigned)p->satelliteLOS, (int)satelliteGetMaximumElevation(&sat, n));
				start = p->satelliteAOS + p->satellitePassDuration + 30 * 60;
			}
			printf("end\n");
		}
		fflush(stdout);
	}
	return 0;
}
