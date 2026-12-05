# Changelog

Each version says what it is built on, so that a version number alone identifies the whole lineage.

## v1.0 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2. First public release.

Tested on one MD-9600, hardware revision V5: the radio runs and APRS reception is confirmed on the air. Images for V1, V2 and V4 are built and not yet flashed by anyone.

**Added to the MD-9600**

- Main menu > **Logs**
  - APRS Log: 1200 baud APRS decoded on any FM channel. The last 16 stations, with distance and bearing, a page per station, and a diagnostics page
  - Call Log: the last 32 5-Tone and DTMF codes, with time and frequency, kept through power-off
  - Morse Log: Morse sent as a tone on FM, about 6 to 37 WPM, kept through power-off
- Main menu > **User Manual**: 19 topics, written for the MD-9600
- Main menu > **Radio Setup**: New Channel, New Zone, Edit Zones, Callsign, APRS Settings, Power-on Passwd
- Contacts > 5T Contacts
- Channel details > Delete Channel
- Options > General options > 5-Tone: CCIR, CCIR-70, ZVEI-1, ZVEI-2, PZVEI, EIA
- Menu > Firmware info shows the source commit, and its first credits page shows the edition and version

**Not included from the handheld edition**

RX recorder; answering a 5-Tone call; sending 5-Tone or Morse; channel-screen markers; APRS message replies; tone finder; fox hunt; colour screens; the extra languages.

**Fixed along the way**

- The stock source now links with GCC 14.
- The Morse decoder no longer goes deaf for seconds after a 5-Tone or DTMF tone. The same fault is in the handheld source.
