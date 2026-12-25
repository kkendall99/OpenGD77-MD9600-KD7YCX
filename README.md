# OpenGD77 for the TYT MD-9600: KD7YCX Edition

Custom [OpenGD77](https://www.opengd77.com) firmware for the **TYT MD-9600** mobile radio that receives and decodes **APRS** on the radio itself, and shows the stations it hears, with distance and bearing, on the radio's own display. No TNC, no phone, no cable.

## How it compares

What an MD-9600 does with TYT's factory firmware, with OpenGD77, and with this build.

<table>
<tr>
<th width="30%" align="left">TYT factory firmware<br><sub>version 26.45</sub></th>
<th width="33%" align="left">OpenGD77<br><sub>release 20240908</sub></th>
<th width="37%" align="left">KD7YCX Edition<br><sub>v1.11: all of OpenGD77, and</sub></th>
</tr>
<tr><th colspan="3" align="left">APRS</th></tr>
<tr>
<td valign="top"><ul>
<li>None</li>
</ul></td>
<td valign="top"><ul>
<li>Sends your position as a beacon</li>
<li>Does not receive</li>
</ul></td>
<td valign="top"><ul>
<li>Receives and decodes APRS on the radio</li>
<li>Stations heard, with distance and direction</li>
<li>Messages read, acknowledged and sent</li>
<li>Messages to WhatsApp and e-mail</li>
<li>KISS modem over USB for APRS programs</li>
<li>Packet over USB, for Winlink</li>
</ul></td>
</tr>
<tr><th colspan="3" align="left">DMR</th></tr>
<tr>
<td valign="top"><ul>
<li>Group, private and all calls</li>
<li>Text messages</li>
<li>Encryption</li>
<li>10,000 contacts, 100,000 in the CSV build</li>
</ul></td>
<td valign="top"><ul>
<li>Group, private and all calls</li>
<li>Talk group typed in on the keypad</li>
<li>Every talk group heard, or only yours</li>
<li>Last heard list</li>
<li>Caller's callsign and name shown</li>
<li>Hotspot mode, for Pi-Star and the like</li>
<li>No text messages, no encryption</li>
</ul></td>
<td valign="top"><ul>
<li>A channel starts on its own talk group</li>
<li>Talk groups set from the computer</li>
<li>Back to where a station was heard, talk group included, at a click on the computer</li>
<li>Who is talking, with name and town, on the computer</li>
<li>Text messages, sent and received through the computer</li>
<li>A time slot picked by hand stays picked</li>
</ul></td>
</tr>
<tr><th colspan="3" align="left">FM</th></tr>
<tr>
<td valign="top"><ul>
<li>CTCSS and DCS tones</li>
<li>DTMF from the microphone</li>
</ul></td>
<td valign="top"><ul>
<li>CTCSS and DCS tones</li>
<li>Tone scan finds a repeater's tone</li>
<li>DTMF contacts</li>
</ul></td>
<td valign="top"><ul>
<li>Loud voices no longer cut out on the speaker</li>
<li>Tone scan waits for a signal, and takes a repeater's input and output apart</li>
<li>Talkaround sends the tone the repeater's listeners need</li>
<li>5-Tone and DTMF calls decoded and logged</li>
<li>Morse copied to text</li>
<li>A DTMF log and a Morse log for each channel, on the computer</li>
</ul></td>
</tr>
<tr><th colspan="3" align="left">Channels and scanning</th></tr>
<tr>
<td valign="top"><ul>
<li>Up to 3,000 channels, 250 zones</li>
<li>Channels made in TYT's software, or from the keypad</li>
<li>Scan and priority scan</li>
<li>Two channels on the display, A and B</li>
</ul></td>
<td valign="top"><ul>
<li>1,024 channels, 68 zones</li>
<li>VFO: any frequency typed in</li>
<li>Channels edited on the radio, or saved from the VFO</li>
<li>Scans a zone, all channels or the VFO</li>
<li>Dual Watch on two channels</li>
<li>Band sweep drawn on the display</li>
</ul></td>
<td valign="top"><ul>
<li>Channel Watch: goes to one channel whenever a signal comes up on it</li>
<li>Channel Watch finds a repeater's tones by itself</li>
<li>32 channels can be skipped in a scan, not 16</li>
<li>Zones made and edited on the radio</li>
<li>Channels made and deleted on the radio</li>
</ul></td>
</tr>
<tr><th colspan="3" align="left">On a computer</th></tr>
<tr>
<td valign="top"><ul>
<li>TYT's programming software</li>
</ul></td>
<td valign="top"><ul>
<li>OpenGD77 CPS, its programming software</li>
</ul></td>
<td valign="top"><ul>
<li>The <a href="#the-opengd77-companion">OpenGD77 Companion</a>, free, for Windows</li>
<li>Stations on a map</li>
<li>Messages as conversations</li>
<li>The radio's display, channels and scan</li>
<li>Zones, channels and talk groups added, edited and deleted</li>
<li>Callsign and DMR ID set</li>
<li>The radio heard and keyed from the computer</li>
<li>Crossband repeater, VHF to UHF or UHF to VHF, on FM</li>
<li>Decode Channel: finds out what is being sent, and decodes it</li>
<li>A waterfall of the band</li>
<li>Tone scan for PL tones and DCS codes</li>
<li>Satellites: passes, and the radio kept on the Doppler shift</li>
<li>A repeater's input heard, or talk around it, at a click</li>
<li>The radio's temperature</li>
</ul></td>
</tr>
<tr><th colspan="3" align="left">Also</th></tr>
<tr>
<td valign="top"><ul>
<li>GPS, in the GPS models</li>
<li>Voice recording, in the REC build</li>
<li>VOX</li>
<li>Emergency alarm and lone worker</li>
<li>Remote stun, kill and revive</li>
</ul></td>
<td valign="top"><ul>
<li>GPS, in the GPS models</li>
<li>Satellite passes predicted and followed</li>
<li>Voice prompts</li>
<li>VOX</li>
</ul></td>
<td valign="top"><ul>
<li>A user manual inside the radio</li>
<li>Callsign and APRS settings set on the radio</li>
<li>A time-out on every transmission, so a latched PTT always ends</li>
<li>PTT latch on every channel</li>
<li>Turns on by itself when its DC power comes back (set from the computer)</li>
</ul></td>
</tr>
</table>

The third column lists only what this build adds: everything in the OpenGD77 column is in it too. The OpenGD77 column is the release this build is made from. The TYT column comes from TYT's feature lists and owners' reviews, not from a test here; if a line is wrong, please [open an issue](https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/issues). Not everything in the third column is confirmed on the air yet: [What is proven](#what-is-proven-and-what-is-not) says which.

## About this build

Together with the position beacon that OpenGD77 already sends, that makes the MD-9600 a two-way APRS radio: it beacons out, and now it also listens.

**New in v1.11:** with the [OpenGD77 Companion](#the-opengd77-companion), the radio as a **[crossband repeater](#crossband-repeater)**: what it hears on one band goes out on the other, one way or both ways. **Decode Channel** listens to a channel and finds out what is being sent on it: packets, DTMF, Morse, SSTV pictures, weather alerts, DMR or FM voice. The **DTMF and Morse** the radio decodes go to the computer, into a log for each channel. On the radio itself: **32 channels** can be skipped in a scan, not 16.

v1.10, with the [OpenGD77 Companion](#the-opengd77-companion): **your callsign and DMR ID** set from the computer; **Talk around** for when a repeater is down; the radio put **where a DMR station was heard**, talk group included; **channels and zones deleted**, a zone renamed, and a channel put in more than one zone; a channel made **Receive only**; and the tone scan for a repeater's **input and output apart**. On the radio itself: talkaround sends the tone the repeater's listeners need, and a tone scan waits for a station even with the squelch wide open.

v1.9, with the [OpenGD77 Companion](#the-opengd77-companion): **who is talking on DMR** (the caller's ID, name and talk group) and **DMR text messages** sent and received; the radio **kept on a satellite** through the Doppler shift; an **INPUT** key for a repeater's input, the **scan's direction** and the **radio's temperature**. On the radio itself: a **PTT latch** with a **time-out timer that cannot be switched off** (1, 2, 3 or 5 minutes; 5 unless set), and the radio can **turn itself on when its DC power comes back**. A time slot picked by hand now stays picked with the TS filter off.

v1.8: **Channel Watch** watches a **repeater's input** as well as its output, and can be set from the [OpenGD77 Companion](#the-opengd77-companion), with **tone scans** that wait for a station on the watched channel and find the repeater's tones by themselves. The fix for FM stations with loud audio dropping out now covers **strong stations with very loud audio** too, and a zone scan that Channel Watch interrupted keeps the channels you had taken out of it.

v1.7 fixed FM stations with loud audio **dropping out for a moment on the speaker**, a fault in stock OpenGD77 for the MD-9600 as well, and added **Channel Watch**: the radio goes to one saved channel whenever a signal comes up on it, and comes back when it is quiet. With the Companion: a **band scan** for its Waterfall page, **DCS codes** in the tone scan, the tone scan on a **repeater's input**, and each channel's **transmit power**. v1.6 made the radio **acknowledge APRS messages** sent to it, so the sender sees them as delivered. With the [OpenGD77 Companion](#the-opengd77-companion): **talk groups for DMR channels** set from the computer, the **offset and PL tone** shown and typed in on the Companion's display, a **PL tone scan** that finds a repeater's tone and saves it into the channel, and the **signal strength of every packet**, so the Companion's map can tell stations heard direct from those heard through a digipeater. **Connected packet** over the USB cable, for programs such as Winlink Express. v1.5 added zones and channels made and edited from the computer, repeaters tuned from the map, the colour code and the SSID. v1.4 added talk on the radio from the computer (the Companion's PTT key, on FM or DMR), Scan-skip and the time slot. v1.3 fixed a freeze on DMR calls that is in every earlier version: if you use DMR, please update. See the [changelog](CHANGELOG.md).

v1.2 made the radio work with the [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion), a free Windows program, over the radio's USB cable: the stations it hears on the computer's screen, APRS messages as conversations, and the radio's channels and scan worked from the computer. See [The OpenGD77 Companion](#the-opengd77-companion). v1.1 added [sending messages](#sending-messages) typed on the microphone keypad.

The decoders and menus come from the [TA8BMO Special Edition](https://github.com/TA8BMO/OpenGD77-TA8BMO), which TA8BMO wrote for the MD-UV380 family of handhelds. This project ports them to the MD-9600, a different radio with a different display, front panel and audio hardware. To our knowledge it is the first time these features have run on an MD-9600.

> **Status: v1.11, early.** Flashed and used on one radio, hardware revision **V5**, where APRS reception is confirmed on the air, v1.1's message sending was tested before release, v1.2's USB link was used with the OpenGD77 Companion while it was being made, v1.3's fix for DMR calls was tested before release, v1.4's PTT from the Companion put the radio on the air on FM before release, v1.5, v1.6 and v1.7 were flashed and used with the Companion before release, v1.7's fix for FM dropouts was confirmed on the air, v1.8 was flashed and tested with the Companion before release, and so were v1.9, v1.10 and v1.11. Images for revisions V1, V2 and V4 are built from the same source and have not yet been flashed by anyone. See [What is proven](#what-is-proven-and-what-is-not). Reports from other radios are very welcome.

**Download:** the [latest release](https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/releases/latest) has a ready-built zip for each hardware revision. You do not need a compiler, and you do not unpack the zip: the firmware loader opens it as it is. [Installing](#installing) has the steps.

## What it adds

Three new rows at the end of the main menu, as on TA8BMO's handheld edition:

| Menu | What is in it |
|---|---|
| **Logs** | **APRS Log**: the last 16 stations heard, newest first, each with distance and direction from you, and a page per station with its position, path, comment or message. **Call Log**: 5-Tone and DTMF codes heard, with time and frequency. **Morse Log**: Morse sent as a tone on FM, copied to text |
| **User Manual** | A manual inside the radio, 24 topics, written for the MD-9600 |
| **Radio Setup** | Make channels and zones, edit zones, set the callsign, create and edit APRS settings, set a power-on password. All without a computer |

Also: **Contacts > 5T Contacts** (names for 5-Tone and DTMF codes), **Channel details > Delete Channel**, and **Options > General options > 5-Tone** (CCIR, CCIR-70, ZVEI-1, ZVEI-2, PZVEI or EIA).

**Channel Watch** (v1.7): one saved channel that the radio goes to whenever a signal comes up on it, from another channel, the VFO or a scan, and leaves again when it has been quiet for 10 seconds. On the channel to watch: Alarm, Up once, turn the knob to Watch:This ch, Ent. A W in the top line shows it is on. A channel on the other band (2 m watched from 70 cm, or the reverse) is watched all the time by the receiver not in use; on the same band, the radio looks while its own channel is quiet. Since v1.8 a repeater's input is watched as well as its output, so a station too far from the repeater to bring it up is noticed too, and a zone scan the watch interrupted starts again with the channels you had taken out still out. The User Manual has a topic on it.

The APRS list, as the radio draws it on its 128 × 64 display (this one is from the PC test, fed generated packets):

```
+---------------------+
|APRS 8 stations      |
|KK7XYZ-15    29km S  |
|KJ7MIC-8   1778km SE |
|KJ7MIC-7   8652km NE |
|W7MSG         Msg    |
|N7DEF-1        --    |
|W7ABC      3594km E  |
+---------------------+
```

Nothing has to be switched on. On any FM channel, whenever the squelch is open, the radio listens for APRS packets, 5-Tone calls, DTMF codes and Morse, and logs what it hears. Tune to your region's APRS frequency (144.390 MHz in North America, 144.800 MHz in Europe) and each decoded packet gives a short beep.

### What "two-way APRS" means here

| Direction | What the radio does | Where it comes from |
|---|---|---|
| Out | Sends your position as an APRS beacon | Stock OpenGD77, unchanged. This build adds a way to create and edit the APRS settings on the radio (Radio Setup > APRS Settings) |
| In | Decodes 1200 baud APRS packets and logs the stations, with distance and bearing when the radio knows its own position | New on the MD-9600 |
| Out | Sends an APRS message to a callsign, a WhatsApp number or an e-mail address | TA8BMO's handheld edition, adapted. New in v1.1 |
| Both, over USB | Passes what it decodes to a program on a computer, and transmits what the program sends | **New in v1.2** |

APRS **messages** addressed to you (your callsign with the SSID the radio sends with) are shown and marked in the APRS Log, and the radio acknowledges them, so the sender sees them as delivered (v1.6). While the OpenGD77 Companion is connected, the Companion acknowledges them instead. It is not a digipeater or an iGate.

### Sending messages

New in v1.1.

In Logs > APRS Log, press **P4** (or `*` on the microphone). The Send Message page opens; P4 again goes on to WhatsApp, then E-mail.

| Page | You type | Where it goes |
|---|---|---|
| Send Message | A callsign and up to 60 characters | To that station, over APRS |
| WhatsApp | A telephone number and up to 49 characters | To the [APRS-WTSAPP gateway](https://hamradio.my/?p=9394), which passes it to that WhatsApp number |
| E-mail | An address and a short text, 66 characters together | To the [APRS e-mail server](https://aprs-is.net/Email.aspx), which sends it as an e-mail |

- Typing is on the **keypad microphone**, as on a telephone: press 2 once for a, twice for b. Up and Down move between the two fields, Ent sends, Back deletes.
- To **answer** a message somebody sent you, highlight it in the APRS Log and press P4: the page opens with their callsign filled in.
- On the Send Message page, **P1** adds your GPS position to the text.
- WhatsApp and e-mail only arrive if an **iGate** hears your packet and passes it to the internet. Both services are run by volunteers and are not private: everything sent over APRS can be read by anyone.
- A WhatsApp number without a plus sign is taken as a United States number. For any other country, start with a plus sign (the 1 key, twice) and the country code.
- The radio sends the message once. It does not show whether it arrived; if nobody answers, Ent sends it again.
- It transmits on the channel you are on, so be on your region's APRS frequency, with your callsign set (Radio Setup > Callsign).

### The OpenGD77 Companion

New in v1.2.

The [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) is a free Windows program made for this firmware. Plug in the radio's USB cable, the one used to flash it, and start the program: it finds the radio by itself. Nothing has to be set on the radio or in the program.

- Every station the radio hears, with distance and direction, and every packet
- APRS messages as conversations, typed on the computer and sent by the radio; the program shows when each has arrived
- The radio's display drawn in the window: the channel and frequency, a green light while receiving, a red one while transmitting, and the signal meter
- The radio's zones and channels: a click puts the radio on one. The scan, the mode, the power, the squelch and a frequency can be set from the computer too
- What the radio hears, played on the computer (v1.3), and a PTT key to talk on FM or DMR with the computer's microphone or a sound file (v1.4)
- Scan-skip: leave channels out of the radio's scan, from the computer (v1.4). This writes the channel's skip setting in the radio's codeplug, as its channel details screen does
- New zones and channels, and changes to a channel, made on the computer and written to the radio's codeplug (v1.5). Keep a copy of your codeplug first
- A repeater a station names in its APRS packet, put in the radio's VFO with its shift and tone, or its colour code and time slot on DMR; the DMR colour code; this station's SSID (v1.5)
- **Talk groups for DMR channels**, set from the computer (v1.6). Pick the talk group a channel transmits on from its list, add talk groups with their names, rename or change them; the Companion looks after the radio's TG lists and contacts. A DMR channel now always starts on its own talk group when you come to it, on the radio too
- **The offset and PL tone** of the VFO or channel shown on the Companion's display, typed in there, and a **PL tone scan** started from the computer that finds a repeater's tone and saves it into the channel. The radio's own Tone scan now steps through the tones only while a signal breaks the squelch (v1.6)
- **The signal strength of every packet**, so the Companion's map can tell stations heard direct from those heard through a digipeater, and filter them (v1.6)
- **A band scan** for the Companion's Waterfall page: the radio reads a range of frequencies for signal strength as fast as its receiver allows, and the Companion draws them (v1.7)
- **DCS codes in the tone scan**, the tone scan on a **repeater's input** (finds the tone its users send it), and each channel's **transmit power**, shown and set from the computer (v1.7)
- **Channel Watch from the computer** (v1.8): choose the watched channel and turn the watch on and off. Two ticks ask the radio to **find the repeater's tones**: the tone it sends, and the tone its users send it. The radio tries tones only while a station is on the air there, carries on where it left off, and saves each tone into the channel when it is found
- **Who is talking on DMR** (v1.9): the caller's DMR ID, the talk group or private call and the time slot, as each station starts and stops talking, for the Companion's DMR page and display
- **DMR text messages** (v1.9): the radio passes the DMR data it hears to the Companion and sends the texts the Companion writes, so texts can be read and sent from the computer
- **Satellites** (v1.9): the Companion keeps the radio's VFO on a satellite through the pass, in 500 Hz steps for the Doppler shift; Channel Watch waits meanwhile
- **INPUT, the scan's direction and the temperature** (v1.9): the radio's reverse repeater worked from the computer, the scan sent up or down, and the radio's temperature on the Companion's display
- **The PTT latch, the time-out and DC power-on** set from the computer (v1.9): there are no rows for them in the radio's own menus
- **Your callsign and DMR ID** (v1.10), typed on the computer and saved in the radio
- **Talk around** (v1.10): when a repeater is down, the radio transmits on its output, where the others are listening, with the tone they need. On a channel or on the VFO
- **Where a DMR station was heard** (v1.10): the radio put on that channel, time slot, colour code and talk group in one step, to answer by voice or text
- **Channels and zones deleted**, a zone renamed, a channel put in more zones or taken out of one, and a channel made **Receive only** (v1.10). These write the radio's codeplug: save a copy of it first
- **A repeater's input and output scanned apart** (v1.10), each for its own tone
- **A crossband repeater** (v1.11), set up, started and stopped from the computer: see [below](#crossband-repeater)
- **Decode Channel** (v1.11): the radio opens its filters and looks for DMR when the Companion asks, so that the Companion can find out what is being sent on a channel and decode it. Afterwards the radio is back as it was
- **DTMF and Morse for the Companion** (v1.11): each code the radio decodes, with its time, signal and channel, for a log of each channel. The newest 64 wait in the radio until the Companion collects them, or the radio is switched off

The radio keeps doing everything it did: it decodes, logs and beacons as before, with or without the program. Close the OpenGD77 CPS before starting the program; only one program at a time can use the cable. The download and its instructions are on the [Companion's page](https://github.com/kkendall99/OpenGD77-Companion).

**Other APRS programs** can use the radio as a KISS modem over the same cable: set Options > APRS options > **USB KISS** to On. It is off unless you turn it on; the Companion does not need it. Since v1.6, connected packet too, so programs such as **Winlink Express** (Packet WL2K over a KISS TNC) can use the radio as a 1200 baud packet modem; set their packet length to 128 or less.

### Crossband repeater

New in v1.11.

What the radio hears on VHF goes out on UHF at the same moment, or the reverse, on FM. A small handheld can then work a distant repeater through the MD-9600 at home or in the car. It is set up on the Companion's **Crossband** page:

1. Choose **One way** or **Both ways**.
2. **Input** and **Output**: type a frequency for each, or pick a saved channel. One has to be on VHF, the other on UHF.
3. Set the tones, the width and the power for each side, if you need to.
4. Press **Start**. The radio shows `[XB]` in its top line while it runs.
5. Press **Stop**, or any key on the radio, to end it. The radio goes back to where it was.

The [Companion's page](https://github.com/kkendall99/OpenGD77-Companion#crossband) has a picture, an example and what each setting does. The radio does not send your callsign by itself: identify as your licence requires, and stay where you can stop it. The time-out timer counts here too.

### Not included

These parts of TA8BMO's handheld edition are **not** in this build: the RX recorder, answering a 5-Tone call, sending 5-Tone or Morse, the last-code and Morse markers on the channel screen, the tone finder, fox hunt, colour screens and the extra languages. The new screens are in English only.

## What is proven and what is not

| | |
|---|---|
| Runs on the radio, hardware revision V5 | **Confirmed** |
| APRS reception on the air, V5 | **Confirmed** |
| 5-Tone, DTMF and Morse decoding on real signals | Passes the PC test with generated audio. Not yet reported from a radio |
| Sending APRS messages, WhatsApp and e-mail, V5 | **Tested** on the radio before v1.1 was released. WhatsApp and e-mail also need an iGate to hear you, and services run by other people |
| Receiving DMR calls, V5 | **Tested** before v1.3 was released. Every earlier version froze on a DMR call |
| PTT from the Companion, V5 | **Tested** before v1.4 was released: a sound file went out on FM, clean, and the build this release is made from puts the radio on the air on FM from the Companion. PTT on DMR passes the PC test and is not yet reported from a radio |
| The USB link with the OpenGD77 Companion, V5 | **Used** with the program while v1.2 was made: it connects, and the stations, messages, channel and signal meter arrive |
| Changing channel, the scan, Scan-skip, the time slot, the colour code, the SSID, new and edited zones and channels, talk groups, the PL tone scan, and setting the mode, power, squelch, a frequency, a repeater, the offset or the tone from the Companion | Pass the PC test, which runs the radio's own code. Not yet reported from a radio |
| The signal strength of each packet, V5 | **Used** with the Companion before v1.6 was released: stations heard direct show their strength on its map |
| The FM squelch held open through loud voice peaks, V5 | **Confirmed** on the air before v1.7 was released: the dropouts are gone. Widened in v1.8 for strong stations with very loud audio, and **tested** before that release |
| Channel Watch, also on a repeater's input, set from the Companion, with its tone scans, V5 | **Tested** before v1.8 was released |
| Who is talking on DMR, DMR text messages, a satellite followed, INPUT and the scan's direction, the temperature, the PTT latch and time-out, DC power-on, V5 | **Tested** with the Companion before v1.9 was released |
| The callsign and DMR ID, Talk around, the radio put where a DMR station was heard, channels and zones deleted or changed, Receive only, the input and output scanned apart, V5 | **Tested** with the Companion before v1.10 was released |
| The crossband repeater and Decode Channel, V5 | **Tested** with the Companion before v1.11 was released |
| The band scan, DCS codes in the tone scan | Pass the PC test. Not yet reported from a radio |
| The radio acknowledging messages, without the Companion | Passes the PC test. Not yet reported from a radio |
| USB KISS with other APRS programs, connected packet (Winlink) | Passes the PC test. Not yet reported with a program |
| Radio Setup, 5T Contacts, Delete Channel | Compiled and reviewed. They write the codeplug with the same routines as OpenGD77's own channel editing. Not yet reported from a radio |
| Hardware revisions V1, V2, V4 | Built, never flashed. The receive audio route this build depends on has only been seen working on V5 |

If APRS does not decode on your radio, the build has a diagnostics page that shows where the audio is and is not arriving: Logs > APRS Log, then hold Ent. [docs/aprs_port.md](docs/aprs_port.md#the-diagnostics-page) explains how to read it. Please [open an issue](https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/issues) with what it shows.

## Which build do I have?

This build identifies itself in three places, so that a report or a forum post can say exactly what was running.

| Where | What it shows | Example |
|---|---|---|
| Menu > Firmware info | Build date and time, the source commit in brackets, the hardware revision | `20261205...`, `[ 1a2b3c4 D ]`, `HW v5 CPU:STM` |
| Firmware info, one page down (Credits) | Edition name and version | `KD7YCX Edition v1.11` |
| The file you flashed | Version and hardware revision | `OpenGD77-MD9600-KD7YCX-v1.11-HW_V5.zip` |

The seven characters in brackets are a commit in this repository: `https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/commit/1a2b3c4` shows the exact source. A `+` in the last place means the image was built from modified source. The letter after it is `D` when the DMR voice codec is present and `F` when the radio was flashed FM-only.

When you refer to it, please use the full name and version: **OpenGD77-MD9600-KD7YCX v1.11**. Each release states what it is built on. v1.11 is OpenGD77 release 20240908 with features from TA8BMO Special Edition v1.2.

How to tell it from its relatives:

- **Stock OpenGD77 for the MD-9600** has no Logs, User Manual or Radio Setup rows in the main menu.
- **TA8BMO Special Edition** is for the MD-UV380, MD-UV390 and RT-3S handhelds. Its files must never be flashed to an MD-9600, nor these to a handheld.

## Installing

You install it the way you install any OpenGD77 firmware on an MD-9600. If you have never done that, read the [OpenGD77 user guide](https://github.com/LibreDMR/OpenGD77_UserGuide) first.

1. **Find your hardware revision.** There are four: V1, V2, V4 and V5. A running OpenGD77 shows it under Menu > Firmware info. An image for the wrong revision will not tune correctly.
2. **Download** the zip for your revision from the [Releases page](https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/releases). For a V5 radio that is `OpenGD77-MD9600-KD7YCX-v1.11-HW_V5.zip`. **Leave it zipped**: the firmware loader opens the zip itself.
3. **Save your codeplug** with the OpenGD77 CPS. Radio Setup and Delete Channel change the codeplug in the radio, and only a saved copy brings a deleted channel back.
4. **Have the donor firmware ready.** As with every OpenGD77 build, the DMR voice codec is not in this firmware. The loader copies it from TYT's official firmware, `MD9600-CSV(2571V5)-V26.45.bin`, which you supply.
5. **Flash** with the radio in firmware update mode. In the OpenGD77 CPS, open Extras > Firmware loader, choose the MD-9600, and select the zip you downloaded. The loader lists zip files, which is why the firmware is published as one.

   The Python loader in this repository (needs `pyusb`) wants the `.bin` instead, so unpack the zip for it:

   ```
   python3 md9600/MD9600_firmware/tools/opengd77_stm32_firmware_loader.py \
       -m MD-9600 -s "MD9600-CSV(2571V5)-V26.45.bin" \
       -f OpenGD77-MD9600-KD7YCX-v1.11-HW_V5.bin
   ```

   This build has so far only been flashed with the Python loader.
6. **Check** Menu > Firmware info for the new build date, then look for Logs at the end of the main menu. From the first menu row, one step up reaches it.

**Going back.** The radio's bootloader is never touched. To return to stock, flash an official OpenGD77 MD-9600 image from [opengd77.com](https://www.opengd77.com) the same way.

**Typing needs the keypad microphone.** The front panel has no digits. Browsing the logs works from the front panel alone; entering names and frequencies in Radio Setup, and writing a message, do not.

This is a hobby build with no warranty. You are responsible for transmitting within your licence.

## Building from source

On 64-bit Linux, with `make`, `gcc` and `python3` installed:

```
git clone https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX.git
cd OpenGD77-MD9600-KD7YCX
scripts/fetch-toolchain.sh     # once: downloads Arm GNU Toolchain 14.3 into toolchain/ (150 MB)
cd md9600
make hosttest                  # the decoders and screens, run on the PC. Ends with: ALL PASSED (0 failures)
make HW=5                      # one hardware revision: 1, 2, 4 or 5
make all-hw                    # all four
```

The image is `md9600/build/HW_V5/MD9600_firmware_V5HW.bin`. STM32CubeIDE is not needed. To use a compiler you already have, pass `TOOLCHAIN=<folder holding arm-none-eabi-gcc>`; only version 14.3 has been tried.

The history starts with the unmodified OpenGD77 source, tagged `opengd77-20240908`, so everything this project changed is one command away:

```
git diff opengd77-20240908 -- md9600/MD9600_firmware
```

## Documentation

| Document | For |
|---|---|
| [docs/aprs_port.md](docs/aprs_port.md) | Users: every new screen and key, the diagnostics page, what was tested and how |
| [docs/HAL.md](docs/HAL.md) | Developers: the MD-9600's hardware as OpenGD77 drives it. Pins, clocks, memory, the HR-C6000, audio paths, and the traps found |
| [docs/dev-instructions.md](docs/dev-instructions.md) | Developers: the build, test and flash loop, memory budgets, recipes for adding screens and decoders, how to port more from the handheld edition |
| [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) | The Windows program for the USB link. Its docs/development.md describes the link itself |
| [CHANGELOG.md](CHANGELOG.md) | What each version contains |

## Credits

This build stands on two other projects. The full account is in [CREDITS.md](CREDITS.md).

- **OpenGD77**, conceived by Kai DG4KLU and developed by Roger VK3KYY with Daniel F1RMB, Alex DL4LEX, Colin G4EML and many others, is the firmware itself. [opengd77.com](https://www.opengd77.com)
- **TA8BMO** wrote the APRS, 5-Tone, DTMF and Morse decoders, APRS message sending, the call log and the Radio Setup menus, and found the way to get received FM audio into the processor that started all of it. This project ports his work and would not exist without it. His edition for the handhelds: [github.com/TA8BMO/OpenGD77-TA8BMO](https://github.com/TA8BMO/OpenGD77-TA8BMO)


Please bring problems with this build [here](https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/issues), not to the OpenGD77 developers or to TA8BMO. They did not make this port and cannot support it.

## License

The OpenGD77 licence applies to the whole tree, including the additions: see [LICENSE](LICENSE) and the header of every source file. **Commercial use is not permitted.** If you pass on a binary, pass on the licence text with it.

73 de KD7YCX
