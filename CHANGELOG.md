# Changelog

Each version says what it is built on, so that a version number alone identifies the whole lineage.

## v1.1 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2.

Tested on one MD-9600, hardware revision V5, before release. Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone.

**Added**

- Logs > APRS Log, then **P4** (or `*` on the microphone): send an APRS message to a callsign, a text to a WhatsApp number through the APRS-WTSAPP gateway, or an e-mail through the APRS e-mail server. Three pages; P4 steps through them. Typed on the microphone keypad
- P4 on a message addressed to you opens the page with the sender's callsign filled in. The page of such a message says `P4:reply`
- On the Send Message page, P1 (or D on the microphone) adds the GPS position to the text
- User Manual: three new topics, Send Message, WhatsApp and E-mail. 22 topics in all

**Changed**

- **P4 in the APRS Log now opens the message pages.** In v1.0 it opened the diagnostics page. Diagnostics is on Ent held, as it also was in v1.0
- The position beacon, through TA8BMO's fixes to the transmitter it shares with messages: 40 flags before the packet where there were 16, so the packet starts about a third of a second after the radio keys; the end of the packet is sent whole; and a beacon whose settings give the position 0,0 goes out with the GPS position, or the last one stored

**Fixed**

- The microphone could be off for a whole transmission when PTT was pressed while a signal was being received, before the first packet or tone had been decoded since power-on. In v1.0. Found by reading the code and reproduced in the PC test; not reported from a radio
- The confirming beep after clearing the APRS Log, Call Log or Morse Log was replaced by the ordinary key beep. In v1.0

**Not included from the handheld edition**

RX recorder; answering a 5-Tone call; sending 5-Tone or Morse; channel-screen markers; tone finder; fox hunt; colour screens; the extra languages.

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
