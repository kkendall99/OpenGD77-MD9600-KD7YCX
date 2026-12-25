// radiosim: the MD-9600's USB link, run on this PC from the real firmware files,
// for the companion's tests (companion/test) to talk to.
//
// Copyright (C) 2026 KD7YCX. Part of OpenGD77-MD9600-KD7YCX and under the
// OpenGD77 licence: see license.txt. No commercial use.
//
// Not compiled on its own: test_aprs.c includes it in place of the PC test's
// main() when built with -DRADIOSIM (make radiosim), so that it has the same
// stand-in hardware - the USB stack under the real usbd_cdc_if.c, the
// transmitter, the audio - and drives the same firmware code: aprsKiss.c,
// aprs.c, aprsDecode.c.
//
// The driver talks to it over stdin and stdout in messages of one type byte,
// a length of two bytes (low first) and that many bytes. Each command is
// answered, when it has been carried out, with K and the simulation's clock.
//
//   To radiosim
//     W bytes      the PC writes these to the serial port: they reach the
//                  radio cut into USB packets of 64 bytes, as the host sends
//                  them. No time passes.
//     T ms         (4 bytes) the radio's main loop runs this many milliseconds
//     A text       another station transmits "FROM>TO,DIGI:info" (one
//                  digipeater at most) and the radio hears it: about a second
//                  and a half, during which the channel is busy
//     N hz,ms,amp  the radio hears a tone on its FM channel for that long, with
//                  its speaker on: the sound a companion that listens is sent
//     D hz,ms,amp  the same as the sound of a DMR call (set mode=DMR first)
//     C kind:text  the radio hears a code on its FM channel: dtmf:147*0# or
//                  morse:DE W7ABC, and then nothing for two and a half seconds,
//                  which ends it
//     S key=value  busy=0|1, mode=FM|DMR, call=..., reading=0|1 (the PC
//                  collects what the radio sends), kiss=0|1 (the USB KISS
//                  setting), freq=Hz, rxonly=0|1, menu=0|1 (a screen with
//                  unfinished work is open: SELECT is refused), vfo=0|1,
//                  knob=zone,channel (the radio's own knob or zone list moves
//                  it there), loc=lat,lon in degrees, or loc= for none,
//                  signal=channel (that channel has a signal on it and a scan
//                  stops there; 0 for none), scankey=0|1 (a scan ended or
//                  started with the radio's own keys), vfoscan=0|1|2 (one of
//                  the VFO's scans: none, moving, stopped on a signal),
//                  wide=0|1 (the width set on the radio: 12.5 or 25kHz),
//                  touch=1|0 (a key of the radio's own pressed, which ends a
//                  transmission of the PC's sound and a band scan that has
//                  the radio's receiver, or let go), air=n,hz,dBm (a carrier
//                  for the band scan to find, in place n of 0 to 5; hz 0
//                  takes it away; the noise floor reads -120), tot=n (the
//                  channel's time-out timer, in 15 seconds, 0 for none),
//                  talker=id,to,ts,name (a station talking on DMR, as the
//                  radio's screen names it: to is the talk group, or p and
//                  the ID called for a private call, ts 1 or 2, the name to
//                  the end and may be left out with its comma; talker= for
//                  nobody; heard on DMR only), myid=n (the radio's own DMR
//                  ID), dmrrpt=0|1 (the channel is a repeater's: a data
//                  transmission wakes it first), dmrwake=1|0 (the repeater
//                  answers the wake-up, or does not),
//                  station=hz,tone,ms (a station comes up on this frequency
//                  with the tone the radio waits for, for the crossband to
//                  hear; its sound is a tone of so many Hz for so long, and
//                  may be left out; station=0 when it has gone). The
//                  zones and channels are the stand-in codeplug at the top of
//                  test_aprs.c; its scan goes to the zone's next channel
//                  every 60ms
//     B bursts     DMR data bursts the radio hears on its channel, one every
//                  60ms, each: the kind as the chip names it (2 terminator,
//                  3 control block, 6 data header, 7 half-rate block, 8
//                  three-quarter-rate block, 10 full-rate block), the flags
//                  of the 0A frame's byte 1 (bit 0 TS2, bit 1 checksum wrong,
//                  bit 2 a repeater's), and the burst's bytes: 12, 18 or 24 as
//                  the kind has them. Heard on DMR only, by the firmware's
//                  own rules
//     Q            the end
//
//   From radiosim
//     R bytes      what the radio sent over USB, as the PC received it
//     O frame      a frame the radio transmitted, decoded from the tone of
//                  each bit the firmware set: addresses to information field,
//                  checksum checked and taken off
//     P text       the radio has unkeyed after a transmission of the PC's
//                  sound (PTT on): "samples=n cycles=c peak=p", what the beep
//                  pin was fed: n samples (six seconds are kept), c whole
//                  cycles of a tone in them, its largest swing p in timer
//                  counts (full scale is 560). On DMR (mode=DMR), what the
//                  AMBE encoder was fed in its place, on the same scale:
//                  halved on the way, so full scale there is 280. With
//                  menu=1 (Radio Setup open, which keeps the PTT for itself)
//                  the transmit screen does not come up for it on DMR
//     M bursts     the radio has finished a DMR data transmission: what
//                  it put on the air, burst by burst, as the 0B frame gives
//                  them (the value for register 0x50, a length, the bytes)
//     E text       something went wrong inside the simulated radio
//     K ms         (4 bytes) the command is done; the clock now
//
// Everything the PC test would print goes to stderr.

#include <unistd.h>

static int rsOut = -1;
static int rsFailuresSeen = 0;

static void rsWrite(const void *data, size_t len)
{
	const uint8_t *p = (const uint8_t *) data;

	while (len > 0)
	{
		ssize_t n = write(rsOut, p, len);

		if (n <= 0)
		{
			exit(2);
		}
		p += n;
		len -= (size_t) n;
	}
}

static void rsSend(char type, const void *data, int len)
{
	uint8_t head[3] = { (uint8_t) type, (uint8_t)(len & 0xFF), (uint8_t)((len >> 8) & 0xFF) };

	rsWrite(head, 3);
	if (len > 0)
	{
		rsWrite(data, (size_t) len);
	}
}

static bool rsRead(uint8_t *buf, size_t len)
{
	while (len > 0)
	{
		ssize_t n = read(0, buf, len);

		if (n <= 0)
		{
			return false;
		}
		buf += n;
		len -= (size_t) n;
	}
	return true;
}

// What the PC has received goes to the driver, and the buffer starts again.
static void rsFlushUsb(void)
{
	int from = 0;

	while (from < simPcInLen)
	{
		int n = (((simPcInLen - from) > 60000) ? 60000 : (simPcInLen - from));

		rsSend('R', &simPcIn[from], n);
		from += n;
	}
	simPcInLen = 0;
}

// The frame in the tones of a transmission: NRZI (no change is a one), bit
// stuffing, flags, and the checksum, undone as a receiver would.
static void rsReportTransmission(void)
{
	uint8_t bits[8192];
	int nbits = 0;
	int ones = 0;
	bool level = false; // the encoder starts from this
	bool found = false;

	for (int i = 0; i < simTxLogLen; i++)
	{
		bool tone = (simTxLog[i] != 0);
		int b = ((tone == level) ? 1 : 0);

		level = tone;

		if (b)
		{
			ones++;
			if (ones == 6)
			{
				continue; // a flag or an abort: the next bit says which
			}
			if (ones > 6)
			{
				nbits = 0; // abort
				continue;
			}
			bits[nbits++] = 1;
		}
		else
		{
			if (ones == 5)
			{
				ones = 0; // stuffed
				continue;
			}
			if (ones == 6)
			{
				// A flag. Its 0 and first five 1s were taken as data.
				int frameBits = (nbits - 6);

				if ((frameBits >= (18 * 8)) && ((frameBits % 8) == 0))
				{
					uint8_t frame[1024];
					int len = (frameBits / 8);
					uint16_t crc = 0xFFFF;

					for (int j = 0; j < len; j++)
					{
						frame[j] = 0;
						for (int k = 0; k < 8; k++)
						{
							frame[j] |= (uint8_t)(bits[(j * 8) + k] << k);
						}
						crc ^= frame[j];
						for (int k = 0; k < 8; k++)
						{
							crc = ((crc & 1) ? ((crc >> 1) ^ 0x8408) : (crc >> 1));
						}
					}

					if (crc == 0xF0B8) // the residue of an intact frame and its checksum
					{
						rsSend('O', frame, (len - 2));
						found = true;
					}
				}
				nbits = 0;
				ones = 0;
				continue;
			}
			ones = 0;
			bits[nbits++] = 0;
		}

		if (nbits >= (int) sizeof(bits))
		{
			nbits = 0;
		}
	}

	if (found == false)
	{
		static const char why[] = "the radio transmitted something no receiver could decode";

		rsSend('E', why, (int) strlen(why));
	}
	simTxLogLen = 0;
}

static void rsReportDmrData(void);

static bool rsWasSending = false;
static bool rsWasPlaying = false;

static void rsPass(void)
{
	simPass(false);

	if (simPwmOn || simTxOn) // the beep pin on FM, the transmit screen up (simTxScreenTick())
	{
		rsWasPlaying = true;
	}
	else if (rsWasPlaying)
	{
		char text[80];
		int cycles;
		int peak;

		rsWasPlaying = false;
		pwmTone(&cycles, &peak);
		snprintf(text, sizeof(text), "samples=%d cycles=%d peak=%d", simPwmLogLen, cycles, peak);
		rsSend('P', text, (int) strlen(text));
		simPwmLogLen = 0;
	}

	if (simTim6Running)
	{
		rsWasSending = true;
	}
	else if (rsWasSending)
	{
		rsWasSending = false;
		rsReportTransmission();
		audioLen = 0; // the transmitter records into the same buffer
	}

	rsReportDmrData();
}

// A DMR data transmission over: what went on the air, for the driver.
static void rsReportDmrData(void)
{
	static uint8_t out[SIM_DD_SENT_MAX * (2 + DMR_DATA_BURST_MAX)];
	int len = 0;

	if ((simDdSlot != SIM_DD_IDLE) || (simDdSentCount == 0))
	{
		return;
	}
	for (int i = 0; i < simDdSentCount; i++)
	{
		int n = (2 + simDdSent[i][1]);

		memcpy(&out[len], simDdSent[i], (size_t) n);
		len += n;
	}
	simDdSentCount = 0;
	rsSend('M', out, len);
}

// "B": bursts heard, one every 60ms (every other slot, as a station sends them).
static void rsBursts(const uint8_t *data, int len)
{
	int at = 0;

	while (at < len)
	{
		int kind = data[at];
		int n = dmrDataBurstLength((uint8_t) kind);

		if ((n == 0) || ((at + 2 + n) > len))
		{
			static const char why[] = "B: expected kind, flags and the kind's 12, 18 or 24 bytes, for each burst";

			rsSend('E', why, (int) strlen(why));
			return;
		}
		simDdHear(kind, data[at + 1], &data[at + 2]);
		at += (2 + n);
		for (int i = 0; i < 60; i++)
		{
			rsPass();
		}
	}
}

static void rsSet(const char *kv)
{
	const char *v = strchr(kv, '=');

	if (v == NULL)
	{
		return;
	}
	v++;

	if (strncmp(kv, "busy=", 5) == 0)
	{
		simChannelBusy = (*v == '1');
	}
	else if (strncmp(kv, "touch=", 6) == 0)
	{
		(void) pcTxRadioTouched((*v == '1'), (*v == '1')); // a key of the radio's own pressed, or let go
		if (*v == '1')
		{
			bandScanTouched(); // as the main loop does, before the screen gets the key
		}
		(void) crossbandTouched((*v == '1'), (*v == '1'));
		(void) decodeListenTouched((*v == '1'), (*v == '1'));
	}
	else if (strncmp(kv, "dmr=", 4) == 0)
	{
		simDmrOnAir = (*v == '1'); // a DMR station on the radio's frequency, for Decode Channel to find
	}
	else if (strncmp(kv, "air=", 4) == 0)
	{
		// A carrier for the band scan to find: air=n,hz,dBm puts one in place
		// n (0 to 5); hz 0 takes it away.
		int n = 0;
		unsigned long hz = 0;
		int dBm = SIM_SWEEP_FLOOR;

		sscanf(v, "%d,%lu,%d", &n, &hz, &dBm);
		if ((n >= 0) && (n < SIM_SWEEP_SIGNALS))
		{
			simSweepAir(n, (uint32_t) hz, dBm);
		}
	}
	else if (strncmp(kv, "station=", 8) == 0)
	{
		unsigned long hz = 0;
		int tone = 0;
		int ms = 0;

		sscanf(v, "%lu,%d,%d", &hz, &tone, &ms);
		simWatchAir = (uint32_t) (hz / 10U);
		simWatchAirTone = true;
		audioLen = 0;
		playPos = 0;
		if ((tone > 0) && (ms > 0) && (ms <= 15000))
		{
			genTone((double) tone, 0.0, ms, 6000.0);
		}
	}
	else if (strncmp(kv, "tot=", 4) == 0)
	{
		simChannel.tot = (uint8_t) atoi(v);
	}
	else if (strncmp(kv, "talker=", 7) == 0)
	{
		// id,to,ts,name: a station talking on DMR; to is p and an ID for a private call.
		unsigned long id = 0;
		unsigned long to = 0;
		int slot = 1;
		int used = 0;
		bool pc = (strchr(v, ',') != NULL) && (strchr(v, ',')[1] == 'p');
		int got = (pc ? sscanf(v, "%lu,p%lu,%d%n", &id, &to, &slot, &used) : sscanf(v, "%lu,%lu,%d%n", &id, &to, &slot, &used));

		simTalkerUp = ((got == 3) && (id != 0));
		if (simTalkerUp)
		{
			simTalkerId = (uint32_t) id;
			simTalkerTo = (uint32_t) to;
			simTalkerPc = pc;
			simTalkerSlot = slot;
			snprintf(simTalkerName, sizeof(simTalkerName), "%s", ((v[used] == ',') ? &v[used + 1] : ""));
		}
	}
	else if (strncmp(kv, "myid=", 5) == 0)
	{
		simOwnDmrId = (uint32_t) strtoul(v, NULL, 10);
	}
	else if (strncmp(kv, "dmrrpt=", 7) == 0)
	{
		simDdRepeater = (*v == '1');
	}
	else if (strncmp(kv, "dmrwake=", 8) == 0)
	{
		simDdRepeaterAnswers = (*v == '1');
	}
	else if (strncmp(kv, "mode=", 5) == 0)
	{
		simMode = ((strcmp(v, "DMR") == 0) ? RADIO_MODE_DIGITAL : RADIO_MODE_ANALOG);
	}
	else if (strncmp(kv, "call=", 5) == 0)
	{
		static char call[16];

		snprintf(call, sizeof(call), "%s", v);
		simOwnCall = call;
	}
	else if (strncmp(kv, "reading=", 8) == 0)
	{
		simPcReading = (*v == '1');
	}
	else if (strncmp(kv, "kiss=", 5) == 0)
	{
		if (*v == '1')
		{
			nonVolatileSettings.bitfieldOptions |= BIT_USB_KISS;
		}
		else
		{
			nonVolatileSettings.bitfieldOptions &= ~BIT_USB_KISS;
		}
	}
	else if (strncmp(kv, "freq=", 5) == 0)
	{
		simChannel.rxFreq = (uint32_t)(strtoul(v, NULL, 10) / 10U);
		simChannel.txFreq = simChannel.rxFreq;
	}
	else if (strncmp(kv, "rxonly=", 7) == 0)
	{
		simChannelRxOnly = (*v == '1');
	}
	else if (strncmp(kv, "menu=", 5) == 0)
	{
		simMenuOpen = (*v == '1');
	}
	else if (strncmp(kv, "vfo=", 4) == 0)
	{
		simInVfo = (*v == '1');
	}
	else if (strncmp(kv, "knob=", 5) == 0)
	{
		// Where the radio's own controls put it: as SELECT would, without the PC.
		int zone = 0;
		int channel = 0;
		bool menu = simMenuOpen;

		sscanf(v, "%d,%d", &zone, &channel);
		simMenuOpen = false;
		if (kissRadioSelect(zone, channel) == NULL)
		{
			simSelects--;
		}
		simMenuOpen = menu;
	}
	else if (strncmp(kv, "signal=", 7) == 0)
	{
		// The channel that has a signal on it, 0 for none: a scan stops there.
		simScanSignalOn = atoi(v);
	}
	else if (strncmp(kv, "scankey=", 8) == 0)
	{
		// The person at the radio starts a scan (1) or ends it (0) with its keys.
		bool menu = simMenuOpen;

		simMenuOpen = false;
		kissRadioScan((*v == '1') ? KISS_SCAN_ASK_START : KISS_SCAN_ASK_STOP);
		simMenuOpen = menu;
	}
	else if (strncmp(kv, "vfoscan=", 8) == 0)
	{
		// One of the VFO's scans: 0 none, 1 moving, 2 stopped on a signal.
		simScanIsVfo = (*v != '0');
		simInVfo = (simInVfo || simScanIsVfo);
		simScanSet(atoi(v));
	}
	else if (strncmp(kv, "wide=", 5) == 0)
	{
		// The width set on the radio, on the channel it is on: 1 for 25kHz.
		simWide = (*v == '1');
	}
	else if (strncmp(kv, "squelch=", 8) == 0)
	{
		// The squelch set with the radio's keys, on the channel it is on: 1 to 21.
		simSquelch = atoi(v);
	}
	else if (strncmp(kv, "monitor=", 8) == 0)
	{
		// The radio's monitor button is held (1) or let go (0).
		simMonitoring = (*v == '1');
	}
	else if (strncmp(kv, "typing=", 7) == 0)
	{
		// Digits are half typed on the radio (1), or not (0).
		simTyping = (*v == '1');
	}
	else if (strncmp(kv, "nodmr=", 6) == 0)
	{
		// The radio was flashed for FM only (1).
		simNoDmr = (*v == '1');
	}
	else if (strncmp(kv, "rssi=", 5) == 0)
	{
		simRssiDbm = atoi(v);
	}
	else if (strncmp(kv, "power=", 6) == 0)
	{
		simPowerMw = atoi(v);
	}
	else if (strncmp(kv, "ptt=", 4) == 0)
	{
		// The person at the radio presses or lets go of the microphone's button.
		LedWrite(LED_RED, ((*v == '1') ? 1 : 0));
		trxTransmissionEnabled = (*v == '1');
		trxIsTransmitting = (*v == '1');
	}
	else if (strncmp(kv, "loc=", 4) == 0)
	{
		double lat;
		double lon;

		if (sscanf(v, "%lf,%lf", &lat, &lon) == 2)
		{
			nonVolatileSettings.locationLat = doubleToFixed32(lat);
			nonVolatileSettings.locationLon = doubleToFixed32(lon);
		}
		else
		{
			nonVolatileSettings.locationLat = SETTINGS_UNITIALISED_LOCATION_LAT;
		}
	}
}

// "FROM>TO,DIGI:info", heard by the radio.
static void rsAir(char *text)
{
	char *gt = strchr(text, '>');
	char *colon = strchr(text, ':');
	char *comma;

	if ((gt == NULL) || (colon == NULL) || (colon < gt))
	{
		static const char why[] = "A: expected FROM>TO,DIGI:info";

		rsSend('E', why, (int) strlen(why));
		return;
	}
	*gt = 0;
	*colon = 0;
	comma = strchr(gt + 1, ',');
	if (comma != NULL)
	{
		*comma = 0;
	}

	// A radio that is transmitting hears nothing: let its packet finish first.
	for (int i = 0; (i < 10000) && (simTim6Running || (aprsTxProgress != APRS_TX_IDLE)); i++)
	{
		rsPass();
	}

	audioLen = 0;
	modPacket(text, (gt + 1), ((comma != NULL) ? (comma + 1) : NULL), (colon + 1));
	simChannelBusy = true; // the squelch is open while it is on the air
	playAll();
	simChannelBusy = false;
	audioLen = 0;
}

// "hz,ms,amp": a tone the radio hears, on FM with its speaker on, or as the
// sound of a DMR call.
static void rsTone(const char *text, bool dmr)
{
	double hz = 0.0;
	double amp = 0.0;
	int ms = 0;

	if ((sscanf(text, "%lf,%d,%lf", &hz, &ms, &amp) != 3) || (ms <= 0) || (ms > 15000))
	{
		static const char why[] = "N and D: expected hz,ms,amp, with ms up to 15000";

		rsSend('E', why, (int) strlen(why));
		return;
	}

	// A radio that is transmitting hears nothing: let its packet finish first.
	for (int i = 0; (i < 10000) && (simTim6Running || (aprsTxProgress != APRS_TX_IDLE)); i++)
	{
		rsPass();
	}

	audioLen = 0;
	genTone(hz, 0.0, ms, amp);
	if (dmr)
	{
		playDmrCall();
	}
	else
	{
		playHeard(true);
	}
	audioLen = 0;
}

// "dtmf:147*0#" or "morse:DE W7ABC", heard by the radio, and the pause that ends it.
static void rsCode(const char *text)
{
	bool morse = (strncmp(text, "morse:", 6) == 0);

	if ((morse == false) && (strncmp(text, "dtmf:", 5) != 0))
	{
		static const char why[] = "C: expected dtmf:digits or morse:text";

		rsSend('E', why, (int) strlen(why));
		return;
	}

	audioLen = 0;
	if (morse)
	{
		genMorse(&text[6], 80, 700.0);
	}
	else
	{
		genDtmf(&text[5], 100, 100);
	}
	simChannelBusy = true;
	playAll();
	simChannelBusy = false;
	audioLen = 0;
	for (int i = 0; i < 2500; i++)
	{
		rsPass();
	}
}

int main(void)
{
	// The protocol keeps the real stdout; anything printed goes to stderr.
	rsOut = dup(1);
	dup2(2, 1);

	memset(simEeprom, 0xFF, sizeof(simEeprom));

	// Receive as section 11 of the PC test does: the audio on the ADC pin.
	resetRouteChoice();
	simAdcFeed = FEED_AUDIO;
	simCodecFeed = FEED_SILENT;
	simRegE0 = 0x09;

	// The PC has opened the port.
	hUsbDeviceFS.ep_out[0].maxpacket = 64;
	hUsbDeviceFS.pClassData = &simCdc;
	USBD_Interface_fops_FS.Init();
	for (int i = 0; i < 100; i++) { simPass(false); }
	simPcInLen = 0;

	for (;;)
	{
		uint8_t head[3];
		static uint8_t data[65536];
		int len;

		if (rsRead(head, 3) == false)
		{
			return 0;
		}
		len = (head[1] | (head[2] << 8));
		if ((len > 0) && (rsRead(data, (size_t) len) == false))
		{
			return 0;
		}
		data[len] = 0;

		switch (head[0])
		{
			case 'W':
				usbFromPc(data, len, 64, false);
				break;

			case 'T':
				{
					uint32_t ms = (uint32_t) data[0] | ((uint32_t) data[1] << 8) | ((uint32_t) data[2] << 16) | ((uint32_t) data[3] << 24);

					for (uint32_t i = 0; i < ms; i++)
					{
						rsPass();
					}
				}
				break;

			case 'A':
				rsAir((char *) data);
				break;

			case 'N':
				rsTone((const char *) data, false);
				break;

			case 'D':
				rsTone((const char *) data, true);
				break;

			case 'C':
				rsCode((const char *) data);
				break;

			case 'S':
				rsSet((const char *) data);
				break;

			case 'B':
				rsBursts(data, len);
				break;

			case 'Q':
				{
					uint8_t now[4] = { (uint8_t) simMillis, (uint8_t)(simMillis >> 8), (uint8_t)(simMillis >> 16), (uint8_t)(simMillis >> 24) };

					rsSend('K', now, 4);
				}
				return 0;

			default:
				{
					static const char why[] = "unknown command";

					rsSend('E', why, (int) strlen(why));
				}
				break;
		}

		rsFlushUsb();

		if (failures != rsFailuresSeen)
		{
			char why[80];

			snprintf(why, sizeof(why), "%d check(s) failed inside the simulated radio: see stderr", (failures - rsFailuresSeen));
			rsFailuresSeen = failures;
			rsSend('E', why, (int) strlen(why));
		}

		{
			uint8_t now[4] = { (uint8_t) simMillis, (uint8_t)(simMillis >> 8), (uint8_t)(simMillis >> 16), (uint8_t)(simMillis >> 24) };

			rsSend('K', now, 4);
		}
	}
}
