# Changelog

Each version says what it is built on, so that a version number alone identifies the whole lineage.

## v1.11 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2.

Flashed on one MD-9600, hardware revision V5, and tested there with the OpenGD77 Companion before release (24 December 2026). Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone. The new requests need [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) 1.19 or later (USB link version 29); older versions of the Companion work as before.

**Added**

- **A crossband repeater**, set up and started from the Companion (link version 28): what the radio hears on VHF goes out on UHF, or the reverse, on FM, one way or both ways, with the tones, power and width of each side. A tone can be asked of a station before it gets through. The radio's top line shows `[XB]` while it runs. Any key on the radio ends it, and so does losing the Companion; the radio then goes back to where it was. The time-out timer counts. It does not send your callsign: identify as your licence requires.
- **Decode Channel for the Companion** (link version 29): the radio opens its tone squelch or its DMR filters, and looks for DMR on an FM channel when asked, so that the Companion can find out what is being sent. `[DC]` in the top line. Nothing is transmitted meanwhile; any key on the radio ends it, and the channel is back as it was.
- **DTMF and Morse for the Companion** (link version 27): each code the radio decodes, with its time, its strongest signal and the channel it was heard on. The newest 64 wait in the radio until the Companion collects them, or the radio is switched off.

**Changed**

- **32 channels can be skipped in a scan**, not 16.

**Fixed**

- The Call Log gave a DTMF code the frequency the radio was on two seconds after the code ended, which after a scan or a turn of the knob is another channel's. It now gives the frequency the code was heard on.
- Listening on one band and transmitting on the other, as for a satellite, the transmitter used the receive band's calibration. It now uses its own band's.

## v1.10 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2.

Flashed on one MD-9600, hardware revision V5, and tested there with the OpenGD77 Companion before release (20 December 2026). Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone. The new requests need [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) 1.18 or later (USB link version 26); older versions of the Companion work as before.

**Added**

- **Your callsign and DMR ID set from the Companion** (link version 26). Both are saved in the radio, as Radio Setup > Callsign and the CPS save them. A channel with a DMR ID of its own keeps it.
- **Talk around from the Companion** (link version 25), for when a repeater is down: the radio transmits on the repeater's output, where the other stations are listening. OpenGD77 has it in the channel screen's Quick Menu only; from the Companion it works on the VFO too.
- **The radio put where a DMR station was heard** (link version 24): channel, time slot, colour code and talk group in one step. The Companion is also told which talk group the radio is on.
- **Channels and zones tidied from the Companion** (link version 23): delete a channel, put a channel in more zones or take it out of one, rename a zone, delete a zone (its channels stay in the radio). Save a copy of your codeplug first: a deleted channel cannot be brought back.
- **Receive only** set for a channel from the Companion (link version 22).
- **The tone scan takes a repeater's input and output apart** (link version 21): each is scanned on its own, for its own tone, and the other tone is left alone.

**Changed**

- **Talkaround sends the tone the repeater sends**, when the channel has one, so that stations listening to the repeater with tone squelch hear you. OpenGD77 went on sending the repeater's input tone.
- **Talkaround ends whenever the radio goes to another channel**, also when a channel number is typed or the zone is changed. Before, those carried it to the next channel. After a visit by Channel Watch, the radio comes back with talkaround still on.
- While a tone scan runs, the squelch is never looser than 45%, for the scan started on the radio and Channel Watch's scans too. A station too weak to open a 45% squelch is not tried.

**Fixed**

- With the squelch wide open, a tone scan took the noise for a station and went on trying tones with nobody on the air. It now waits for a station.
- A tone scan started with the reverse repeater on saved the tone it found as both tones. It now sets only the tone the radio sends.

## v1.9 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2.

Flashed on one MD-9600, hardware revision V5, and tested there with the OpenGD77 Companion before release (16 December 2026). Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone. The new requests need [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) 1.17 or later (USB link version 20); older versions of the Companion work as before.

**Added**

- **A time-out timer of the radio's own**, set from the Companion to 1, 2, 3 or 5 minutes (5 unless set). It cannot be switched off. A channel's own time-out is used when it is the shorter.
- **The PTT latch on every channel**: with PTT latch on (Options > Radio options, or the Companion), press PTT once to talk and once more to stop. OpenGD77 latched only on a channel with a time-out; now every transmission has one.
- **Turn on with DC power**: with this set from the Companion, a radio switched off with its power key turns on by itself when its DC supply is cut and comes back (a car's ignition, a timer). With the supply left on, the power key works as before.
- **Who is talking on DMR, for the Companion** (link version 14): the caller's DMR ID, the talk group or private call and the time slot, as each station starts and stops talking, and the talker's name when it sends one. The radio's own DMR ID is told too.
- **DMR text messages, for the Companion** (link version 15): the radio passes every DMR data burst it hears to the Companion and sends the bursts the Companion gives it, waking a repeater first, so the Companion can read and send texts. The radio's PTT waits while a text goes out.
- **A satellite followed from the Companion** (link version 17): the Companion moves the VFO's receive and transmit frequencies with the Doppler shift, in 500 Hz steps, without starting the VFO again. While the radio is kept on a satellite, Channel Watch waits.
- **INPUT and the scan's direction from the Companion** (link version 18): the radio's own reverse repeater (# held on a channel) switched on and off from the computer, also on the VFO; and a running scan sent upwards or downwards, or on from a channel it stopped on.
- **The radio's temperature, for the Companion** (link version 20): the figure of Radio info's Temperature page, once a second.
- On the diagnostics page (Logs > APRS Log, hold Ent), a stack line `Stk i m c` in the turn of the pages: how much of each of the radio's three stacks has never been used.

**Changed**

- **Every transmission made with the PTT now ends at the time-out**: the microphone's PTT, held or latched, VOX, and the Companion's PTT. On a channel without a time-out, OpenGD77 counted up for ever. APRS packets and the hotspot are not affected.

**Fixed**

- A DMR time slot picked by hand (star, or the Companion's TS flag) is kept with the TS filter off. Before, the radio swapped to the other slot, and after 10 seconds of silence there swapped back to the busy one while still showing the one picked.

## v1.8 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2.

Flashed on one MD-9600, hardware revision V5, and tested there with the OpenGD77 Companion before release (13 December 2026). Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone. The Companion's Channel Watch window needs [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) 1.16 or later (USB link version 13).

**Fixed**

- Strong FM stations with very loud audio could still drop out for a moment on the speaker after v1.7's fix. The squelch now holds through such a peak for up to 3 seconds on end while the signal strength is within about 10 dB of the station's (it was 400 ms), holds for up to 400 ms when the strength reads further down than that but still well over the band's own, and is ready to hold 50 ms after the squelch opens (it was 100 ms). A station that stops transmitting closes the squelch as before, now and then one reading (25 ms) later.
- A zone scan that Channel Watch took the radio out of starts again with the channels you had taken out of it with Right still out. Before, they were back in the scan after every visit to the watched channel.

**Added**

- Channel Watch watches a repeater's input as well as its output. A station heard on either sends the radio to the watched channel, and the radio stays while either is busy and 10 seconds more. On the channel the radio listens to the output, as always. A simplex channel is watched as before.
- Channel Watch for the OpenGD77 Companion (link version 13): the Companion can choose the watched channel and turn the watch on and off, and the radio tells it which channel is kept and whether the watch is on, also after a change made in the radio's quick menu.
- Tone scans for the watched channel, set with two ticks in the Companion's Channel Watch window: one finds the tone the repeater sends (the channel's receive tone), the other the tone its users send it, heard on the input (the channel's transmit tone). A tick stays wanted until its tone is heard; then the tone is written to the channel and the tick is dropped. The radio tries tones only while a station is on the frequency it is listening on, and carries on from the tone it had reached, never from the top. With nothing to hear it waits. A key at the radio, or STOP in the Companion, puts the scan aside until the next station. FM channels only; the input's scan needs a channel with an offset.

**Changed**

- The squelch line of the diagnostics page (Logs > APRS Log, hold Ent; two seconds in eight) now reads `Sq58/142 h3 x1d44`: the band's strength with the squelch closed and the station's, the peaks held through since switch-on, and the dropouts counted since then, with the reason for the last one and how far under the station's the strength then was. [docs/aprs_port.md](docs/aprs_port.md) has the letters.

## v1.7 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2.

Flashed on one MD-9600, hardware revision V5 (11 December 2026), and used with the OpenGD77 Companion before release: the FM squelch fix below is confirmed on the air. Channel Watch and the band scan pass the PC test and are not yet reported from a radio. Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone. The Companion's new features (the Waterfall page, DCS codes in the tone scan, the scan on a repeater's input, each channel's transmit power) need [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) 1.15 or later (USB link version 12).

**Fixed**

- FM stations whose audio is close to clipping no longer drop out for a fraction of a second on the speaker. The squelch is a noise squelch, and a loud voice peak raises the noise reading for a moment; one such reading shut the speaker in the middle of a word, and it opened again a moment later. Now a reading like that is ignored while the signal strength shows the station is still there. A station that stops transmitting closes the squelch as fast as before, and a weak station is treated as before. This fault is in stock OpenGD77 for the MD-9600 too. Turning the squelch down made it rarer, which is how it was found. For anyone who wants to look, the diagnostics page (Logs > APRS Log, hold Ent) shows the hold on its last line, two seconds in eight: `Sq f s h d`.

**Added**

- **Channel Watch**: one saved channel that the radio goes to whenever a signal comes up on it, from another channel, the VFO or a scan, and leaves again once it has been quiet for 10 seconds. A 2 m channel watched from 70 cm, or the other way round, is watched all the time by the receiver that is not in use, also while you listen to somebody; on the same band the radio looks while its own channel is quiet. Turn it on from the channel's quick menu (Alarm, Up once, Watch, This ch). A `W` in the top line shows it is on. New topic in the on-radio User Manual.
- A band scan for the OpenGD77 Companion's Waterfall page (link version 12): the radio reads a range of frequencies for signal strength, one after another, as fast as its receiver allows, and sends the readings to the Companion. Nothing is drawn on the radio's screen. On the band the radio is on, the speaker is quiet while it runs; on the other band, the radio can go on hearing its channel. Any key, the knob or the PTT at the radio ends it, and a packet the radio has to send goes out on its own channel first.
- Each channel's transmit power for the Companion, which can now show it and set it in its New and Edit window.
- The tone scan started from the Companion can run on a repeater's input frequency: the tone the stations send the repeater is found and becomes the channel's transmit tone. The receive tone stays as it was, and the radio goes back to the repeater's output when the scan ends. The scan line on the radio's screen starts with `IN`.

**Changed**

- The tone scan started from the Companion tries the DCS codes too, after the PL tones. The channel screen's scan line shows a DCS code as `DCS D023N` (it showed every tone as a PL tone).
- A DCS code in the tone scan has to prove itself before the scan stops on it. The chip that detects DCS turns any 23 bits it hears into the nearest code, so noise or speech matches the code being tried now and then for a moment, and the scan stopped on codes that were not there. A code is now taken only when it holds for about a second, is gone when the detector is set to another code, and holds again when it is set back. PL tones are found as before.
- A DCS code sent inverted is the same on the air as another code sent the usual way (023 inverted is 047). The tone scan tries each of these once and names the usual one, which takes about half as long.
- The tone scan started from the Companion begins with the first PL tone, whatever tone the channel had.

## v1.6 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2.

Flashed on one MD-9600, hardware revision V5 (9 December 2026), and used with the OpenGD77 Companion 1.14 before release: the signal strength of each packet is seen on its map. Every new request from the Companion passes the PC test, which runs the radio's own code. Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone. The Companion's new features (talk groups, the offset and tone, the tone scan, the signal strength) need [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) 1.14 or later (USB link version 11).

**Added**

- Each packet passed to the OpenGD77 Companion now comes with the strength it was heard at: the strongest reading of the radio's signal meter while that packet was on the air. Other APRS programs on the USB KISS setting get the packets as before.

- Talk groups for the OpenGD77 Companion (link version 11): the Companion now sees the talk groups in each of the radio's TG lists, and how many channels use each list, can write a TG list, making a contact for any talk group the radio has none for, and can name a talk group (its contact). That is how its New and Edit window sets a DMR channel's talk groups.
- A DMR channel with a TG list now starts on its own talk group (its contact) whenever the radio comes to it, instead of the place in the list the last channel was left at. Left and Right still switch talk groups as before. Channels whose contact is not in their TG list behave as before.

- The offset and the tones for the OpenGD77 Companion: the radio tells the Companion the frequency it transmits on and the tones it sends and waits for, on the VFO and on a channel, so the Companion's display shows them.
- A PL tone scan started from the Companion, on the VFO or on a stored channel: the radio's own Tone scan (the VFO's quick menu), for PL tones. The tone it finds is the one the radio sends and waits for from then on; on a stored channel it is saved into the channel at once.

- The radio acknowledges APRS messages addressed to it, so the station that sent one sees it as delivered and stops sending it again. It answers once the message has not been heard again for a moment and the channel is clear, and answers a digipeater's copy only once. While the OpenGD77 Companion is connected, the Companion answers instead, as before.

**Changed**

- The Tone scan moves on to the next tone only while a signal is above the squelch; with nothing on the channel it waits on the tone it is trying. Before, it went on stepping through the tones while there was nothing to hear.
- A message counts as addressed to the radio only when it carries the radio's callsign with the SSID the radio sends with (the channel's APRS configuration, else the first one). Before, any SSID of the callsign was taken, so a message meant for another of your stations (your handheld, your home station) showed up on this radio too.
- A message identifier in the newer `{MM}AA` form is read up to the second brace, and only its letters and digits are taken: some radios end a message with a carriage return, which the acknowledgement would have quoted.
- A repeater tuned from the Companion (a tone, or an offset) keeps its tones: the VFO's APRS setting is turned off, as the radio wipes the tones of a VFO that has one. Before, Tune radio on a repeater with a tone left the VFO with no tone when APRS was on for it, and its beacons would have gone into the repeater.

- Connected packet over the USB KISS link: the radio now passes every AX.25 frame it hears to the computer, the short frames that open, acknowledge and close a connection included (they have no protocol byte and were dropped as too short). Packet programs such as Winlink Express (Packet WL2K over a KISS TNC) can use the radio as a 1200 baud packet modem; their packet length must be 128 or less. Frames that are not APRS go to the computer only: not into the APRS log, and no beep.

## v1.5 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2.

Flashed on one MD-9600, hardware revision V5 (8 December 2026), and used with the OpenGD77 Companion 1.13 before release. Every new request from the Companion passes the PC test, which runs the radio's own code. Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone.

**Fixed**

- **The radio's own location was sent to the Companion wrongly** since v1.2: anyone with a location set in the radio saw themselves in the wrong place on the Companion's map and got wrong distances (a station in north Phoenix showed near Maricopa, about 70 km away). The fraction of a degree was read in the wrong units. The beacon the radio sends on the air was never affected

**Added**, all for the [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) 1.13 or later (USB link version 10):

- **New zones and new channels from the computer.** The Companion's New key adds a zone, or a channel (FM, FM narrow or DMR, with its frequency, offset and tones, or its colour code, time slot, talk group and TG list) to the radio's codeplug, as Radio Setup's New zone and New channel do on the radio. A talk group that has no contact yet gets one made
- **Edit a channel from the computer.** A double click on a channel in the Companion changes its name, mode, frequencies, offset, tones, colour code, time slot, talk group and TG list. Power, squelch, APRS and the skip settings stay as they were. The radio, if it is on that channel, picks up the change at once
- **Tune to a repeater in one go.** A frequency set from the Companion can now carry the transmit frequency (the shift) and the CTCSS or DCS tones, or on DMR the colour code and time slot. The Companion uses it for the repeaters stations name in their APRS packets
- **The DMR colour code** can be set from the Companion, on the channel or VFO the radio is on, and the radio tells the program which one is in use
- **This station's SSID** (the -7 after the callsign) can be set from the Companion. It is written to the radio's APRS settings, so the radio's own beacon and messages use it too

These all write to the radio's codeplug, the same memory the CPS writes. Before changing channels, keep a copy of your codeplug: read it from the radio with the CPS and save it.

## v1.4 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2.

Tested on one MD-9600, hardware revision V5 (7 December 2026): a sound file sent from the OpenGD77 Companion went out on FM, clean, and the build this release is made from puts the radio on the air on FM from the Companion's PTT. PTT on DMR, Scan-skip and the time slot pass the PC test and are not yet reported from a radio. Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone.

**Added**

- **Talk on the radio from the computer.** Hold the PTT key in the OpenGD77 Companion (version 1.11 or later) and the radio transmits what the computer sends: its microphone, or a sound file. On FM and on DMR. The radio keys as if its own PTT were held: on FM with the channel's CTCSS or DCS tone, on DMR with its contact, time slot and colour code, and with its talk timer and time-out. On DMR the computer's sound goes to the voice encoder in place of the microphone's
- It stops when the key is let go, when the sound stops coming, at the channel's time-out timer (5 minutes on a channel that has none), when the program closes or the cable comes out, and as soon as any key, button or the knob on the radio itself is touched: the radio's own controls always win
- **Scan-skip from the Companion** (its Channel page): leaves a channel out of the radio's scan, or puts it back. This writes the channel's Zone skip and All skip settings in the codeplug, as the channel's details screen on the radio does. A scan under way takes it into account at once
- **For the Companion:** the DMR time slot can be set from the program, as the star key sets it, and the radio tells the program the channel's number as its screen shows it (USB link version 8)

## v1.3 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2.

**Fixes a freeze on DMR calls that is in every earlier version. Anyone using v1.0, v1.1 or v1.2 with DMR should update.** Tested on one MD-9600, hardware revision V5 (6 December 2026): the build this release is made from receives DMR calls without freezing. Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone.

**Fixed**

- **A DMR call froze the radio** in v1.0, v1.1 and v1.2: receiving a DMR voice call, for example when a scan stopped on one, locked the radio until its power was cut. The calls into the DMR voice codec were built wrongly by the newer compiler this project uses, so the codec was handed the wrong memory and crashed. Transmitting on DMR and the voice prompts go through the same calls and have the same fix; only receiving has been tried on a radio
- If the radio ever crashes or stops responding for 10 seconds, it now restarts by itself instead of freezing until the power is cut, and Menu > Firmware info shows a short code in place of the radio's name saying where it stopped. Green on that page clears it. Please include the code when you report a problem

**Added**

- **The radio's sound for the OpenGD77 Companion.** When the program asks (its Listen key), the radio sends it what the radio hears, FM or a DMR call, and the program plays it on the PC. The radio's own speaker plays as before, and the volume knob does not change what the PC gets. On a channel with a tone squelch the PC gets sound when the speaker does. Beeps and voice prompts are not sent. Receive only: nothing from the PC is transmitted. Nothing is sent unless the program asks, and it stops when the program closes or the CPS is used. For OpenGD77 Companion 1.9 or later, not yet published; earlier versions of the program work as before
- User Manual: a line for it under USB to a PC

## v1.2 (December 2026)

Built on OpenGD77 release 20240908, with features from TA8BMO Special Edition v1.2. Made for the [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion), a Windows program published the same day.

Used during development on one MD-9600, hardware revision V5, with the OpenGD77 Companion (5 and 6 December 2026): the program finds the radio and connects, and the stations and messages heard, the channel, its width and the signal meter reach it. What the program asks of the radio, changing channel, the scan, and setting the mode, the power, the squelch and a frequency, passes the PC test, which runs the radio's own code; using it on a radio has not been reported yet. Nor has USB KISS with another APRS program. Images for V1, V2 and V4 are built from the same source and not yet flashed by anyone.

**Added**

- **APRS over the USB cable.** The radio passes every APRS packet it decodes to a program on the computer and transmits the packets the program sends, as a KISS modem. For the new [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) for Windows, which finds the radio by itself and needs nothing set on it, and for other APRS programs
- **The OpenGD77 Companion can change the radio's channel.** It lists the radio's zones and channels and puts the radio on the one picked, as the zone list and the knob would. The radio says no while a menu is open on it, while a number is being typed on it, while it transmits and while it sends a packet from the computer; nothing half done on the radio is thrown away
- The radio tells the OpenGD77 Companion which zone and channel it is on, the channel's name and its own location, so that the program can show distances
- **The radio tells the OpenGD77 Companion what its two lights show, how strong the signal is and what power it is set to**, several times a second. The program (version 1.4) draws the radio's display from it: a green light while the radio receives, a red one while it transmits, a signal meter, and the power while transmitting. The power shown is the radio's setting; the radio cannot measure what it puts out. Nothing changes on the radio's own screen
- **The OpenGD77 Companion can work the radio's scan.** Its Scan key starts and stops the scan of the zone the radio is on. When the scan has stopped on a channel, Nuisance leaves that channel out until the scan is started again, and Continue goes on with the channel kept in. The radio tells the program whether it is scanning, also when the scan was started on the radio, and where the scan is four times a second. The radio's own keys work the scan as before
- The radio tells the OpenGD77 Companion whether an FM channel is 25 or 12.5 kHz wide, so that the program (version 1.5) shows FM or FMN as the radio's own screen does. Version 1.4 said FM for both
- **The OpenGD77 Companion can set the radio by hand.** From the program (version 1.6): the mode of the channel the radio is on (FM, FMN or DMR), its power, its squelch, and a frequency typed on the computer, which the radio tunes its VFO to. Each is what the radio's own keys do. The channels stored in the radio are not changed. The radio says no while a menu is open or a number is being typed on it, while it transmits, while it scans (a frequency typed on the computer ends the scan instead) and while the monitor button is held
- The radio tells the OpenGD77 Companion the squelch in force on an FM channel
- Options > APRS options, last row, **USB KISS**: On lets other APRS programs use the radio. Off by default; the OpenGD77 Companion does not need it
- User Manual: a new topic, USB to a PC. 23 topics in all

**Changed**

- The APRS diagnostics page shows the USB link (`USB` and its state, then the packets sent to the computer) where it showed the count of frame markers
- A beacon or message too long for the transmitter is refused with "too long" instead of going out cut short. None of the radio's own packets are that long; the check is for packets from a computer
- GPS lines (GPS set to NMEA) are not sent over USB while the APRS link is on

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
