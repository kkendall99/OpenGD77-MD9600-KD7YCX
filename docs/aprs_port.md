# TA8BMO Special Edition menus on the TYT MD-9600: what was done

Record of the port, last updated 5 December 2026. Published as **OpenGD77-MD9600-KD7YCX**, "KD7YCX Edition", at <https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX>.

For how to make the next change, read [dev-instructions.md](dev-instructions.md) first.

## Outcome

The three main-menu entries of the "OpenGD77 – TA8BMO Special Edition" handheld firmware are now in the MD-9600 firmware, with the decoders behind them:

| Main menu entry | What it holds |
|---|---|
| **Logs** | APRS Log, Call Log (5-Tone and DTMF codes), Morse Log. From the APRS Log: send an APRS message, a WhatsApp text or an e-mail (added in v1.1) |
| **User Manual** | On-radio manual, 23 topics, written for the MD-9600 |
| **Radio Setup** | New Channel, New Zone, Edit Zones, Callsign, APRS Settings, Power-on Passwd |

Also added, as on the handheld: **Contacts → 5T Contacts**, **Channel details → Delete Channel**, and **Options → General options → 5-Tone** (which standard to listen for).

**Status: running on the user's radio.** On 5 December 2026 the user flashed the second build to their MD-9600 (hardware revision V5) and reported APRS working. It builds for all four revisions without warnings and passes its PC test. What has still not been confirmed on a radio is listed under [Not proven on hardware](#not-proven-on-hardware).

**Version 1.1 adds sending APRS messages.** The user tested it on the V5 radio before it was published. It builds for all four revisions without warnings and passes the PC test, in which the radio's own transmit code is run and what it would put on the air is decoded again. See [Sending APRS messages](#sending-aprs-messages).

**Version 1.2 adds an APRS link over USB.** A program on a PC can use the radio as its APRS modem, and the [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion) for Windows, published with it, is made to do it. The user used it with the V5 radio from 5 December 2026: the link connects, and the stations, messages, the channel, its width and the signal meter reach the program. Changing channel, the scan, and setting the mode, power, squelch and a frequency from the PC pass the PC test; using them on a radio has not been reported. See [The USB link](#the-usb-link) and [the Companion's development.md](https://github.com/kkendall99/OpenGD77-Companion/blob/main/docs/development.md).

Hardware background for everything below is in [HAL.md](HAL.md).

## History

**First build (early 5 December).** Ported APRS receive only, as a single main-menu entry labelled "APRS", taking audio from the HR-C6000 codec over I2S as the handheld does. Flashed to the user's radio (hardware revision V5):

- The radio worked normally and showed the new build date.
- None of the expected menus (Logs, User Manual, Radio Setup) were there, because they had not been ported.
- No APRS packet was ever decoded on valid traffic: no beep. The codec route delivered nothing usable.

**Second build (this one).** Ports the three menus and everything they need, and adds a second way of getting receive audio that does not depend on the codec. Flashed the same day: the user reported APRS working.

**Version 1.0.** The second build, given a name, a version and a source commit that the radio can show (see [Flashing](#flashing)), and nothing else: no change to the decoders, the screens or the audio. It is the first published release.

**Version 1.1: sending.** TA8BMO's APRS message sending, ported the same day: his fixes to the beacon's transmitter, his `aprsSendInfoField()`, and his three composer screens redone as pages of the APRS log. Along the way a fault was found in v1.0's receive capture that could switch the microphone off during transmit; it is fixed here. The user tested it on V5 before it was published.

**Version 1.2: the USB link.** KISS over the USB cable, for the OpenGD77 Companion and for other APRS programs, with a new **USB KISS** setting. Working on the user's V5 radio, 5 December 2026. Then zone and channel commands for the companion, and the radio's lights, meter and power setting sent to it, flashed and running on the user's radio (6 December 2026). Then the scan worked from the companion and the channel's width (flashed and running, 6 December 2026), and setting the mode, power, squelch and a frequency (link version 5). Released as v1.2, with the OpenGD77 Companion 1.7, on 6 December 2026.

**Version 1.3: DMR calls fixed, and the radio's sound for the Companion** (6 December 2026). Every DMR call crashed the radio inside the voice codec in v1.0 to v1.2 (HAL.md section 18, trap 24); fixed, tested by the user on V5, and released with a flight recorder that restarts the radio after a fault or a 10-second stall and shows where on Firmware info. Link version 6: the firmware sends what the radio plays, FM or a DMR call, to a companion that asks for it. Below, under the USB link.

**Version 1.4: talk from the Companion** (7 December 2026). Link versions 7 and 8: the Companion's PTT on FM and DMR through the radio's own transmit screen, with the PC's sound in place of the microphone's; Scan-skip (`SKIP`), the time slot (`SLOT`) and the channel's number. The user put the radio on the air on FM from the Companion before release.

**Version 1.5: channels from the Companion** (8 December 2026). Link versions 9 and 10: `TUNE` with a transmit frequency, tones, colour code and slot (a repeater named in an APRS packet); `CC`; `SSID`; `NEWZONE`, `NEWCH`, `TGLISTS` and `EDITCH`, which write the codeplug; fuller `CHANNEL` lines. Fixed: `INFO`'s `lat=`/`lon=` read the location's fraction as binary since v1.2 (it is in hundred-thousandths), so the Companion put the radio in the wrong place; the on-air beacon was never affected. The user flashed the test build of the same source and used it with Companion 1.13 before release. Details under the USB link below and in dev-instructions section 1.

Two assumptions from the start of the project that turned out wrong, kept here because they explain the shape of the work:

1. *"The only difference between radio builds is the compiler settings."* True within the handheld family (MD-UV380, UV390, RT-3S, DM-1701), which share one source project. The MD-9600 has the same processor but is a separate source project with a different display, receiver and audio hardware. TA8BMO's source contains only the handheld project.
2. The handheld's audio capture could be reused as it is. On the MD-9600 it produced nothing.

## What is in the build

### Menus and screens

| Where | Entry | Notes |
|---|---|---|
| Main menu, last three rows | Logs, User Manual, Radio Setup | Same order and labels as the handheld. From the first row of the menu, one step up reaches them |
| Logs | APRS Log | 16 stations, newest first; station page; diagnostics page |
| Logs → APRS Log, then P4 or `*` | Send Message, WhatsApp, E-mail | Three pages, each with who it goes to and a text. Added in v1.1 |
| Logs | Call Log | Last 32 5-Tone and DTMF codes with time and frequency; detail page; kept at power-off |
| Logs | Morse Log | Live copy plus stored messages with frequency; kept at power-off |
| Contacts | 5T Contacts | Names for codes; a logged code with a name is shown by name |
| Channel details | Delete Channel | Asks first, starts on No; asks for the power-on password if one is set |
| Options → General options | 5-Tone | CCIR, CCIR-70, ZVEI-1, ZVEI-2, PZVEI, EIA |

All screens were redrawn for the 128×64 one-colour display (three 16-character rows, or 21-character lines in the small font). Text on the new screens is English only.

### Decoders

All four run on every FM channel whenever the squelch is open. Nothing has to be switched on.

| Decoder | Source | Result goes to |
|---|---|---|
| APRS, 1200 baud | TA8BMO's `aprsDecode.c` | APRS Log, one beep per packet |
| 5-Tone | TA8BMO's detector and standards table | Call Log |
| DTMF, all 16 symbols | TA8BMO's `dtmfDecode.c` | Call Log |
| Morse (tone on FM), about 6 to 37 WPM | TA8BMO's `morseDecode.c` | Morse Log |

### Receive audio: two routes

The decoders need the receiver's audio as samples. The first build had one way of getting it and it did not work, so this build has two and chooses between them.

| Route | How | Shown on the diagnostics page as |
|---|---|---|
| **ADC** | Pin PC3 (`RX_2T/5T`) sampled by ADC2 at 8,000 samples a second, triggered by TIM2, collected by DMA2 stream 3 in 160-sample blocks. Does not touch the HR-C6000 | `ADC` |
| **Codec** | The handheld's method: HR-C6000 codec register 0xE0, audio over I2S | `Cdc` |

Automatic selection (`fmAudioTap.c`):

- The decoders listen to one route at a time. It starts with ADC.
- If the route being listened to is silent for 300 ms after the squelch opens while the other one has sound, the radio changes over mid-reception.
- If both have sound and nothing has decoded yet, the routes take turns, one squelch opening each.
- The first certain decode (an APRS packet with a good checksum, a logged code, a stored Morse message) fixes the route. Once ADC has decoded something the codec is left alone completely.
- The route can be forced to Auto, ADC or Codec on the diagnostics page. A forced choice lasts until power-off.

ADC samples are 12-bit, so they are stripped of their DC level and scaled by 16 before the decoders see them.

### Sending APRS messages

Added in v1.1. From the APRS list or a station's page, P4 (or `*` on the microphone) opens **Send Message**; P4 again goes on to **WhatsApp**, then **E-mail**, then round to the first. If the highlighted packet is a message to this radio, the page opens already addressed to its sender, and the page of such a message says `P4:reply`.

| Page | Fields | What goes on the air |
|---|---|---|
| Send Message | Callsign (9 characters), text (60) | `:CALLSIGN :text{id` |
| WhatsApp | Telephone number, text (49) | `:WTSAPP   :@+number text{id`, for the [APRS-WTSAPP gateway](https://hamradio.my/?p=9394) |
| E-mail | Address (40), text (up to 50; address and text together 66) | `:EMAIL-2  :address text{id`, for the [APRS e-mail server](https://aprs-is.net/Email.aspx) |

An APRS message holds 67 characters of text, and every limit above comes from that. The message number runs from 1 to 99 across all three pages. On the message page P1 (or D on the microphone) adds the radio's GPS position, in decimal degrees, to the end of the text.

**What is TA8BMO's and what is different here.**

- The transmitter is his: `aprsSendInfoField()` builds the frame with the beacon's encoder and sends it through the beacon's transmit path, and he fixed that path on the way. His three fixes are ported unchanged and now apply to **the position beacon as well**: 40 flags before the frame instead of 16 (the frame starts about 320 ms after keying, where a slow digipeater squelch has opened); every bit of the frame is sent (the stock code stopped a byte early and lost most of the closing flags); and a beacon whose configured position is 0,0 goes out with the GPS position or the stored one instead.
- On the handheld the sender's SSID and the path are whatever the beacon last loaded, which is nothing when beaconing is off. Here they are read for each message: the channel's APRS configuration, else the first one in the codeplug, else no SSID and WIDE1-1,WIDE2-1.
- Here it waits for the channel to be clear before keying, up to two seconds, as this radio's beacon does.
- Here it refuses to key when the radio must not transmit, and the bottom line of the page says why: `chan. busy`, `FM only`, `RX only`, `out of band`, `scanning`, `radio busy`, `no own call`. The handheld's version keys regardless.
- The handheld's three composers are three screens. Here they are pages inside the Logs screen, like every other page of it, because each screen in the menu tables costs main RAM. They are in the 6×8 font: a header, six lines of 21 characters.
- The handheld's WhatsApp page assumes a Turkish number and puts 90 in front. This one follows the gateway's own rule: a number without a plus sign is a United States number (ten digits, or eleven with the 1) and is sent as `+1…`; any other is typed with a plus, which is the 1 key pressed twice at the start.
- In the callsign field the 1 key gives 1 and then the dash, so an SSID takes two presses, not six.

**Typing** is multi-tap on the microphone keypad, done by the stock keyboard driver. The page shows the letter a key has reached before it is taken, which multi-tap cannot be used without.

**Acknowledgements (added 9 December 2026, not on the handheld):** a message to this radio's exact address (callsign and the SSID it sends with; `aprsOwnAddress()` in `aprsDecode.c`) that carries an identifier is answered with `ack` and the identifier, from the main loop (`aprsAckTick()`), once it has not been heard again for 1.5 s and the channel is clear, through `aprsSendInfoField()`. A copy heard within 10 s of the answer is not answered again; the answer is given up 15 s after the last copy, and dropped at once when the radio may not send (scanning, DMR, receive only). While the Companion holds the link (`aprsKissCompanionIsOn()`: a HELLO within 35 s) the radio leaves it to the Companion. A program on plain KISS gets the radio's answer as well as its own. Checked in PC test section 19; not yet tried on the air.

**Not there, as on the handheld:** the radio does not show whether a message it sent was acknowledged. "Sent" on the page means transmitted.

**The microphone fault this turned up in v1.0.** While the squelch is open, the receive capture may hold the HR-C6000's codec register (it does on every opening of the squelch until one of the two audio routes has decoded something). Going to transmit writes that register, with the microphone bit set; on its next pass the capture then put back the value it had saved during receive, with the bit clear. As the code reads, that leaves the microphone off for the whole over, whenever PTT was pressed with the squelch open before the first decode after power-on. It was found by reading and reproduced in the PC test; nobody has reported it from a radio. The capture now leaves the register alone once the radio transmits, and the message sender releases the capture before it keys.

### The USB link

*Built 5 December 2026; working on the user's V5 radio the same day.* The radio passes every APRS packet it decodes to the PC over its USB cable, and transmits packets the PC sends, in KISS, the format packet modems have always used. The agreement between radio and PC is section 4 of [the Companion's development.md](https://github.com/kkendall99/OpenGD77-Companion/blob/main/docs/development.md); the code is `functions/aprsKiss.c`.

- **The OpenGD77 Companion** (Windows, [a repository of its own](https://github.com/kkendall99/OpenGD77-Companion)) finds the radio by itself and needs nothing set on it: it says `HELLO`, and the link is on while it keeps saying so.
- **Other APRS programs** need **Options > APRS options > USB KISS: On**, the new last row. Off by default.
- A packet from the PC waits for a clear channel without holding up the radio, up to 30 seconds, and goes out with the radio's own transmitter, as sent. It is refused, never cut short, if it does not fit the encoder; so now are the radio's own beacon and messages.
- The link pauses while the CPS works and is off in hotspot mode. GPS lines are not sent to the PC while it is on.
- The diagnostics page's `Flg` count is replaced by the link's state (below).
- *Flashed, and the lists seen on the companion's Channel page (6 December 2026); changing channel was not reported:* the companion asks for the zones (`ZONES`) and a zone's channels (`CHANNELS`), and puts the radio on a channel (`SELECT`), which the main loop does as the zone list and the knob would. Refused with a reason while a screen holding unfinished work is open (Radio Setup, a details page, an options page, a message being typed), while transmitting, and while a packet from the PC waits. `INFO` (link version 2) adds the zone, the channel, its name and the radio's location. The code is `functions/aprsKissRadio.c`.
- *Flashed, and seen running with the companion 1.4 on 6 December 2026 (a picture of the panel; whether the lights follow the radio's own was not said):* link version 3, for the panel the companion draws since its version 1.4. During a companion session the radio sends `STAT` with its green light (squelch open), its red light (transmitting), the signal in dBm and the power it is set to in milliwatts: at once after every `HELLO` and when a light changes, up to ten times a second while the meter moves, once a second otherwise, and not for a second after a CPS request. The power is the setting (`trxGetPowerLevel()`); the radio has no measurement of its output. `BYE` from the companion ends its session at once, and is kept even when it arrives behind a message not yet read. Nothing changes on the radio's screen. Flashed by the user and running, 6 December 2026.
- *Flashed, and seen running with the companion 1.5 on 6 December 2026 (a picture of the Channel page; whether the scan was tried was not said):* link version 4, for the three keys the companion has since its version 1.5. `SCAN start`, `stop`, `nuisance` and `continue` work the radio's own channel scan, of the zone it is on: start as holding Up does, stop as any other key does, nuisance as Right does while the scan is held on a channel (the channel leaves the scan until it is started again), and continue, which the radio has no key for: the scan goes on and the channel stays in it. `uiChannelMode.c` has three small functions for this (`uiChannelModeScanStart()`, `uiChannelModeScanStop()`, `uiChannelModeScanMoveOn()`), and its Right key now calls the last, so key and PC share the lines. The radio refuses with a reason while it transmits or sends, with a menu open, in VFO mode and in a zone with fewer than two channels to scan. `STAT` gains `scan=0`, `1` (moving) or `2` (stopped on a channel), also for a scan started on the radio; while it scans the radio says where it is four times a second. `INFO` and `CHANNEL` gain `bw=25` or `bw=12.5` on FM, so that the companion shows FM or FMN as the radio's own screen does. Nothing changes on the radio's screen.
- *In v1.2; not reported flashed or tried before release:* link version 5, for the card on the Channel page and the two flags the companion has since its version 1.6. `MODE FM`, `FMN` or `DMR` sets the mode of what the radio is on; `POWER mw=` one of its nine power settings; `SQUELCH sq=` the squelch, 1 to 21, on FM; `TUNE freq= mode= sq=` puts the radio on its VFO at a frequency typed on the computer, receiving and transmitting on it. Each does what keys of the channel and VFO screens do, to the channel in memory or to a setting: **the codeplug is not written**, and a channel has its own mode and squelch again when the radio next comes to it. No screen was changed: the channel and VFO screens set the radio from the channel in memory when they start, so a change is made there and the screen started again. The radio refuses with a reason while it transmits, with a menu open, with digits half typed on it (a channel number, a frequency: `SELECT` is refused then too, from this version), with the monitor button held and, but for `TUNE`, while it scans; `MODE` and `TUNE` also while a packet from the computer waits, and DMR on a radio loaded for FM only. A change of channel or a frequency from the computer now ends one of the VFO's scans by the VFO screen's own stop, which is what takes the VFO out of dual watch or sweep; until this version `SELECT` used the channel screen's stop for both and left the VFO in that mode (the Companion's development.md, trap 60). `INFO` gains `sq=`, the squelch in force on FM. The functions are in `aprsKissRadio.c`, which the PC test does not run.
- *In v1.2:* the manual's topic USB to a PC names the program **OpenGD77 Companion**, its name from version 1.7 (it was APRS Companion). Nothing else changed in the firmware for 1.7; the program works without it.
- *In v1.3 (built 6 December 2026, flashed in the user's Listen build):* link version 6, for the Listen key the companion has since its version 1.9. `AUDIO on` and `AUDIO off` during a companion's session; `au` in `INFO`; and, while on, KISS frames of command `07`, fifty a second, each a number, where the sound came from (FM or a DMR call) and 160 samples of 8 kHz sound as one byte each (G.711 mu-law). FM is taken where the decoders get the receiver's audio (`tapDeliver()` in `fmAudioTap.c`) while the speaker is on for the receiver and the radio does not transmit; a DMR call where its samples go to the C6000's converter (`soundRefillData()` in `sound.c`), on a DMR channel and without the voice prompts. A queue of four frames in the new `usbAudio.c` joins the interrupts to the main loop; a frame with no room is dropped and its number goes with it. The sound ends with the session, is not sent within a second of a CPS request, and what waited while the main loop was away (the beacon's wait for a clear channel) is thrown away. Receive only. The manual's topic USB to a PC has two lines for it. **Nobody has listened to it**: what FM sounds like through the PC, which of the two audio routes it comes by, and whether making it disturbs the decoders are for the first flash to show. The agreement with the PC: the Companion's development.md, 4.7.
- *In v1.4:* link versions 7 (`PTT`, the PC's sound transmitted on FM and DMR) and 8 (`SKIP`, `SLOT`, `num=` and `ts=` in `INFO`, `skip=` in `CHANNEL`).
- *Built 9 December 2026, not flashed:* `SIG s=-104` before every packet to the Companion, the strongest meter reading while the packet was on the air (the Companion's development.md 4.2).
- *In v1.5:* link version 9 (`TUNE` takes `tx=`, `rxtone=`, `txtone=`, and on DMR `cc=` and `ts=`; `CC cc=N`; `SSID ssid=N`, written to the codeplug's APRS settings; `cc=` and `ssid=` in `INFO`) and 10 (`NEWZONE`, `NEWCH`, `TGLISTS`, `EDITCH`, which write the codeplug; `CHANNEL` lines end with `rxtone= txtone=` or `cc= ts= tg= list=`). `KISS_CTL_SIZE` 112 bytes. The full agreement is section 4 of the Companion's development.md.

### Channel Watch

One saved channel that the radio goes to when a signal comes up on it, and leaves again when it has been quiet for 10 seconds (built 10 December 2026, in v1.7; flashed, not yet reported from the radio). The design is the header comment of `functions/channelWatch.c`; the user's choices are in [dev-instructions.md](dev-instructions.md), section 1.

- **Turn it on:** on the channel to watch, Alarm opens the quick menu; Up once to its last row; the knob to `Watch:This ch`; Ent. `Watch:Off` stops it and keeps the channel; `Watch:` with a name watches the channel that is kept. A `W` in the header shows it is on, on black while the radio is on the watched channel because of a signal.
- **Other band** (a 2 m channel watched from 70 cm or the reverse): the idle receiver does it, all the time, also while the radio plays FM or a DMR call.
- **Same band:** the radio's own receiver looks every 300 ms, 40 ms at a time, only while its own channel is quiet.
- **Going back** to a zone scan starts it again with the channels taken out of it by Right still out (v1.8).
- **It waits** while the radio transmits, while a screen with unfinished work is open or digits are half typed, as a hotspot, and (built 16 December 2026, link version 17, not flashed) while the Companion keeps the radio on a satellite: until 15 seconds after its last `TRACK` ([satellites.md](satellites.md), section 17).
- **The tone scans** (two ticks in the Companion's Channel Watch window, `WATCH ... scan=`; v1.8): the output's tone (the receive tone) and the input's (the transmit tone, heard on the transmit frequency), each wanted until heard, then written to the channel and unticked; kept in the settings. Nothing happens until a station comes up on the watched channel; the radio goes there (or is there) and tries tones only while a station is on the frequency it listens on, carrying on from where it got to, never from the top. The output first, the input straight after. A key at the radio or STOP pauses it until the next time; nothing gives it up.
- **The diagnostics page** (Logs, APRS Log, Ent held) shows on its last line, every other two seconds while the watch is on, `WI  n 98< 60 j0 f0`: I for the idle receiver (L looks, V on the watched channel, = the radio is on it anyway, T keyed, S stood down while the Companion keeps the radio on a satellite), then `h` while a signal is being left alone or `!` when the idle receiver is no longer believed, the last noise reading and the squelch it must fall below, how often the radio went over, and how often it found no carrier there.

### The band scan

A range of frequencies read for signal strength as fast as the receiver allows, for the Waterfall page of the OpenGD77 Companion (built 10 December 2026, link version 12, in v1.7; flashed, not yet reported from the radio). Nothing on the radio starts it and nothing is drawn on its screen: the Companion asks (`SWEEP`), and the readings go to it over USB. The design is the header comment of `functions/bandScan.c`; the request and the frames are section 4.9 of the Companion's development.md.

- **What the radio does:** tunes to the first frequency, waits the time asked for (2 to 50 ms), reads the signal strength, and goes to the next, 12.5 kHz on, through its 25 kHz filter; at the end of the range it starts again.
- **On the band the radio is on,** it uses the radio's own receiver: the speaker is shut and nothing else is heard, APRS included, until it ends.
- **On the other band,** when the Companion's Keep listening is ticked, the idle receiver does it and the radio hears its channel as ever.
- **It ends** when the Companion says so or goes away, on any key, the knob or the PTT at the radio, when the radio is put on another channel or starts a scan of its own, and when it transmits. For a packet (a beacon, a message, an acknowledgement, a packet from the PC) the receiver goes back to its channel first and the channel is checked for traffic as always; the Companion then starts the scan again.
- **Channel Watch** does nothing while it runs.
- The stock sweep on the VFO screen is as it was.

### Not ported

Said plainly, so nobody goes looking:

- **RX Recorder** (the fourth row of Logs on the handheld).
- **Sending**: answering a 5-Tone call, sending 5-Tone, sending Morse.
- **Channel-screen extras**: the last received code and the Morse marker shown on the channel and VFO screens.
- **Everything else in the TA8BMO edition**: fox hunt, tone finder, colour themes, the other languages.

## Using it

### Flashing

Use the image for the radio's hardware revision. The user's radio is **V5**. Released images are on the [Releases page](https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/releases), one zip per hardware revision; a build of your own is `md9600/build/HW_V5/MD9600_firmware_V5HW.bin`.

The firmware loader in the OpenGD77 CPS (Extras > Firmware loader) takes the released zip as it is. The Python loader takes a `.bin`: your own build, or the one unpacked from the zip.

```
python3 md9600/MD9600_firmware/tools/opengd77_stm32_firmware_loader.py -m MD-9600 -s "MD9600-CSV(2571V5)-V26.45.bin" -f OpenGD77-MD9600-KD7YCX-v1.2-HW_V5.bin
```

- The `-s` file is TYT's official MD-9600 firmware, supplied by you. The loader takes the DMR voice codec from it. Expected SHA-256: `d8a653307222e576ee416ab6d4704d14758fa71c1b0e826ffd840f26266cf11f`.
- After flashing, Menu → Firmware info shows the build date and, in brackets, the source commit the image was built from. One page down, the first credits page reads `KD7YCX Edition v1.2` (`v1.0` and `v1.1` on the earlier releases). The two builds before version 1.0 showed `[ GITVERS D ]` in place of a commit; the second read `202612051544xx` as its date and the first `20261205014212`.
- **Read the codeplug with the CPS and save it before using Radio Setup or Delete Channel.** They write to the codeplug in the radio.
- The bootloader is not touched. To go back, flash an official OpenGD77 MD-9600 image from <https://www.opengd77.com>.

### Keys

| On the radio | In the firmware | Use in the new screens |
|---|---|---|
| Ent, microphone green key | Green | Open, save, yes |
| Back, microphone A | Red | Back, no, delete a character |
| Up / Down (front panel and microphone) | Up / Down | Move through a list |
| Channel knob, microphone B / C | Right / Left | Move through a list, change a value, scroll a page |
| P4, microphone `*` | `*` | The message pages, from the APRS Log |
| P1, microphone D | SK2 button | On the message page: add the GPS position |
| Microphone digits, `#` | | Typing; `#` clears a list |

Typing a name, frequency or code needs the keypad microphone. The front panel has no digits.

### Logs

| Screen | Key | Action |
|---|---|---|
| Logs | Ent | Open the row |
| APRS list | Ent | Open the station |
| | P4, or `*` | Send a message (also from a station's page) |
| | Ent held | Diagnostics. In v1.0 P4 opened them as well |
| | `#` | Clear the list |
| Message pages | Up / Down, knob | The other field |
| | Keypad | Type. `#` takes a letter at once |
| | Back, or A | Delete a character; with both fields empty, back to the APRS list |
| | A held | Wipe both fields. (Back held leaves all menus, as in every menu) |
| | Ent | Send |
| | P1, or D | Message page: add or remove the GPS position |
| | P4, or `*` | Next page: WhatsApp, E-mail, Message |
| Call Log | Ent | Details of the entry |
| | Ent held, or `#` held | Delete all, after a yes/no question |
| Morse Log | Up / Down | Older and newer messages |
| | Ent held, or `#` held | Delete all, after a yes/no question |

### The FM squelch through voice peaks

A fix to stock OpenGD77's FM squelch (11 December 2026, in v1.7). Stations whose audio was close to clipping dropped out on the speaker for a fraction of a second, mid-word, while a recording of the same station through the Companion was whole. The user had heard it for years, before this port.

- **Why:** the squelch is a noise squelch. Every 25 ms it reads the receiver's noise voltage, and one reading over the closing level shut the speaker. A voice peak that swings past the edges of the IF filter raises that voltage for a moment, so the squelch took a loud word for the end of the transmission and opened again a reading or two later. Turning the squelch down to 40% made it go away on the user's radio, which confirmed the cause.
- **Why the recording was whole:** the sound for the PC is taken from the receiver ahead of the speaker's switch, and the Companion's recorder joins across a pause shorter than 0.2 s.
- **The fix** (`trx.c`, the rule in the comment over `SQL_HOLD_SETTLED_LOOKS`): a reading over the closing level does not shut the speaker while the signal strength says the carrier is still there. That is, while the strength is within about 10 dB of the station's, for a station about 15 dB or more over what the band reads with nothing on it, and for at most 400 ms on end. A station that stops sending loses its strength at once, so the squelch closes on it as fast as before. A weak station is treated as before.
- **Not changed:** the squelch levels, and the PL and DCS squelch's own 150 ms allowance for a lost tone.
- **Confirmed** by the user on V5 before v1.7 was released: no dropouts with the squelch back at its usual setting.
- **Widened in v1.8**: the user found strong stations with very loud audio still dropping out. The hold now lasts up to 3 s on end while the strength is within about 10 dB of the station's (was 400 ms); a strength further down than that, but still about 10 dB over what the band reads with nothing on it, is held as well, for up to 400 ms on end; and the hold is ready 50 ms after the squelch opens (was 100 ms). At the end of a transmission the strength falls to the band's own and the squelch closes as before, now and then one reading (25 ms) later.
- **The diagnostics page** shows it: for two seconds in eight its last line reads `Sq58/142 h3 x1d44`: the band's strength with the squelch closed and the station's (`58/142`, about two counts a dB), the peaks held through since switch-on (`h`), and the dropouts counted since then (`x`: the squelch open again within half a second of closing, on the same frequency). After the count come the reason the squelch closed at the last dropout and how far under the station's the strength then was: `u` the hold was not ready yet, `w` the station is too weak for the rule (less than 30 over the first figure), `g` the strength was down at the band's own (the carrier really went, or one station followed another quickly), `d` well down for 400 ms on end, `l` held for 3 s on end. `x0-0` means no dropout has been counted.

### The diagnostics page

Logs → APRS Log, then hold Ent. (In v1.0 P4 opened it too. P4 now opens the message pages, as `*` does on the handheld.)

```
DIAG ^v=src OK=force
Src Auto>ADC* F:off
ADC lvl  6306 dc 2048
Cdc lvl     0 pk    0
I2S ok E0 09>89 RX
Tone 85% USB PC 12
ok 5 bad 0 sw 0
```

| Field | Meaning |
|---|---|
| `Src a>b` | The choice (Auto, ADC, Cdc) and the route being listened to. `*` means that route has decoded something |
| `F:` | Force: capture with the squelch closed |
| `ADC lvl` / `dc` | Audio level on the ADC route (0 to 32767 scale) and the raw DC level of the pin (0 to 4095). `ADC off` with a block count when it is not running |
| `Cdc lvl` / `pk` | Audio level and peak on the codec route |
| `I2S` | `ok` if the HR-C6000 was clocking audio at the last start, `NO` if not, `--` before the first attempt |
| `E0 a>b` | The codec register as found and as set, then the codec input selected |
| `Tone` | How strongly the APRS decoder sees its two tones |
| `USB` | The USB link: `off`, `on` (the USB KISS setting), `PC` (the OpenGD77 Companion has said HELLO), `CPS` (paused for the CPS), `HS` (hotspot mode). Then the packets sent to the PC, last three digits. Replaced the count of frame markers (`Flg`) in v1.2, with the USB link |
| `ok` / `bad` | Packets decoded, packets that failed their checksum |
| `sw` | How many times Auto has changed route |
| `Sq f s h d` | Two seconds in eight, in place of the line above (since v1.7): the FM squelch's hold through voice peaks. See [The FM squelch through voice peaks](#the-fm-squelch-through-voice-peaks) |

Keys: Up / Down choose Auto, ADC or Cdc. The knob changes the codec's input (RX, MIC, B5, B4). Ent toggles Force. Back leaves, which resets the codec input and Force but keeps the route choice.

### If APRS still does not register

Open the squelch on any FM signal with the diagnostics page showing.

| What you see | What it means |
|---|---|
| `ADC lvl` jumps with the sound, falls on a silent carrier | The ADC route works. If packets still fail, note `ADC lvl`, `dc` and `Tone` during a packet |
| `ADC lvl` stays under about 30 with `dc` near 0 or near 4095 | No audio on pin PC3 on this revision. The route is dead |
| `Cdc lvl` moves instead | The codec route carries the audio; Auto will already have gone to it |
| Both stay under about 30 | Neither route reaches the processor. Report the whole page |
| A level moves, `Tone` stays low on APRS traffic | Audio arrives but distorted, clipped or too quiet |
| `Tone` high, `bad` counting up | Packets are heard but damaged |

## Tested on the PC

`make hosttest` in [md9600/](../md9600/) compiles the real firmware files (all four decoders, the call log, the audio hub, the APRS transmitter, the Logs, APRS and message screens) for the PC with small stand-ins for the hardware, and feeds them synthetic audio through simulated copies of both routes. Result of the final run: **all passed, 0 failures.**

| Test | Result |
|---|---|
| Codec route: starts on open squelch; releases for transmit, voice prompt, DMR, closed squelch; restores the codec register; survives a chip that never clocks | Pass |
| ADC route level meter, 990 Hz at 625 counts on a 2048 bias | Level 6306, peak 9917, DC 2048 |
| 8 APRS packets on Auto, audio on the ADC pin only: plain, compressed, status, message to this radio, message to someone else, Mic-E with and without the +100° flag, 9-character callsign | 8 of 8, fields correct, 8 beeps, codec untouched once ADC had decoded |
| Added noise, flat audio | 20/20 at noise 0 to 0.4, 17/20 at 0.6 |
| Added noise, high tone 5 dB down (receiver de-emphasis) | 20/20 at noise 0 to 0.4, 15/20 at 0.6 |
| TA8BMO's built-in benchmark | 126 of 216, the handheld's figure |
| Auto finds the live route: ADC dead; ADC stuck at a steady level; codec never clocks; audio on both; noise on the dead route; after a bare carrier | Correct route in all 7 cases, 4/5 or 5/5 packets while it searched |
| 5-Tone CCIR and ZVEI-1 calls, DTMF codes including a fast one, into the Call Log | Correct codes |
| Morse "CQ CQ DE KK7TST" into the Morse Log | Copied |
| Every Logs page checked for text running off the display or overlapping; delete-all with its question | Pass |
| **Sending.** Messages typed on a simulated keypad (multi-tap as the keyboard driver delivers it), sent by the real transmit code, the tones it sets turned into audio and played back into the decoder: reply to a received message, typed callsign with SSID, longest message, GPS position, WhatsApp with United States and international numbers, e-mail with a short and a 40-character address, message number wrapping from 99 to 1, SSID and path from an APRS configuration | 100 packets sent. 19 are decoded and compared character for character; the other 81 are one message repeated to run the number up to 99 |
| Refusals: channel busy for two seconds, DMR, receive-only, out of band, scanning, already transmitting, no callsign; incomplete number, address, callsign or text | Nothing keyed; the reason on the bottom line |
| Channel becomes clear while waiting, with the codec capture running | Capture released and codec register handed back before keying; microphone off only during the packet |
| What the main loop does around the pages: its key beep, and its keyboard reset during a packet | No beep during a packet or over a page's own; letters still typed afterwards |

Faults the test found in this round, all fixed:

- A strong Morse tone leaked into the 5-Tone detector, which made the Morse decoder stand down. The 5-Tone detector now also requires the tone to hold a share of the total audio energy, so it does not depend on the absolute level.
- **A fault that is also in the handheld source:** after the Morse decoder stood down for a 5-Tone or DTMF tone, its filters kept integrating, and the first block afterwards set a peak so large that Morse went deaf for seconds. The filters are now cleared.

Faults the test showed in the message-sending round, all fixed:

- **In v1.0:** the capture wrote the codec register during transmit, which switches the microphone off (see [Sending APRS messages](#sending-aprs-messages)). The v1.0 test had expected exactly the value that is the fault, because its simulated radio had no transmitter.
- After a packet on a channel with an APRS configuration the keypad typed digits instead of letters: the main loop resets the keyboard while a packet goes out.
- The key beep that follows Ent would have sounded during the first bits of every packet, through the SPI link the packet's tones are set through.
- **In v1.0:** the three "log cleared" beeps were replaced by the ordinary key beep before they could be heard.

| **The USB link** (v1.2). The real USB receive code on a stand-in USB stack, with the PC's side written into the test: the link off; the CPS's radio-information read; HELLO and INFO; escapes; a frame from the PC on the air byte for byte, whole and one byte per USB packet; CPS requests around frames; a stale frame; every refusal; a busy channel for 30 seconds; a transmission waited out; INFO on a frequency change; a PC that does not read; the CPS pause; the HELLO timeout; the USB KISS setting; hotspot mode | Pass. Five of the checks were seen to fail with their fix taken out |
| **The lights and the meter over the USB link** (v1.2), section 14 of the test: STAT only in a companion's session; told at once when a light changes, ten times a second while the meter moves, once a second otherwise; a short burst kept at its strength and a signal that has gone not held; a chattering squelch held to 20 a second; every power setting; one STAT while a packet goes out; lists still whole with the squelch flapping; a PC that does not read; quiet after a CPS request; BYE | Pass. Each of fourteen rules taken out made a check fail |
| **The radio set by hand over the USB link** (v1.2), section 16 of the test: MODE, POWER, SQUELCH and TUNE only in a companion's session; each mode, every power setting, the squelch at both ends and on DMR, a frequency tuned in and out of band and during a scan; the squelch in INFO, and a change of it at the radio told; every refusal (a menu, digits half typed, the monitor button, a scan, a transmission, a packet waiting, DMR on a radio without it) | Pass. The functions that change the radio are not in the test: it has four variables in their place |
| **The scan and the channel's width over the USB link** (v1.2), section 15 of the test: SCAN only in a companion's session; start, stop, nuisance and continue against a stand-in scan; the channel told four times a second while the scan moves, and first when it stops; every refusal; a scan started on the radio; a channel change ending a scan; one of the VFO's scans shown and stopped only; the width in INFO and in the channel list | Pass. The radio's own scan functions are not in the test |
| **The radio's sound over the USB link** (after v1.2), section 17 of the test: the encoder against the standard's for every value; four frames waiting and the rest dropped with their numbers; AUDIO only in a companion's session; a tone heard reaching the PC whole, at its level; a tone squelch that stays shut; a packet and STAT beside the sound; the PC away, and the main loop away, with no old sound sent afterwards; a DMR call; the numbers going round; the CPS in the middle; nothing of the radio's own transmission, nor a block between the microphone's button and the next pass; the sound ending with BYE, the CPS, the HELLO timeout and hotspot mode | Pass. Twenty rules taken out one at a time: a check failed for nineteen, and the twentieth is doubled by another rule |
| **The OpenGD77 Companion's core** against the firmware: `make radiosim` builds the link as a PC program, and `companion/test` (1,123 checks at its version 1.9) connects to it among other ports, receives, sends, plays its sound, loses the cable and finds the radio again, lists zones and channels and changes channel, follows the lights, the meter and the power setting, starts, stops and moves on a scan, and exchanges messages and acknowledgements on the air | Pass |
| **Zones and channels** (v1.2), PC test section 13, on a stand-in codeplug: the lists, All Channels, an empty and a missing zone, a packet during a list, a list given up when the PC stops reading, `SELECT` and each refusal, the knob, VFO mode | Pass. Its checks were seen to fail with their fixes taken out |

What the PC test cannot show: anything about the real audio on either route, real levels, timing on the real processor, or the screens on the real display.

## Not proven on hardware

1. **Which audio route is carrying the audio.** APRS decodes on the V5 radio, so receiver audio reaches the decoders. Since the first build, which had only the codec route, decoded nothing, it is very probably the ADC route on pin PC3 *(inferred)*. The `Src` line of the diagnostics page settles it, and the `ADC lvl` and `dc` figures there are worth writing down. Nothing is known about revisions V1, V2 and V4.
2. **5-Tone, DTMF and Morse on real signals.** Only APRS has been reported working. The 5-Tone and Morse detectors were tuned on the handheld's codec audio. The energy-share test above removes most of the dependence on level, but not all.
3. **Radio Setup, 5T Contacts and Delete Channel** write the codeplug through the same routines as the stock firmware's own channel editing. Their logic is TA8BMO's, run on the handheld; the MD-9600 screens for them are new and have only been compiled and read, not exercised by the PC test.
4. **How the screens look** on the real display.
5. **Sending APRS messages** was tested on the V5 radio before v1.1 was published. WhatsApp and e-mail depend on more than the radio: an iGate must hear the packet, and the WTSAPP and EMAIL-2 services are run by other people.
6. **The position beacon after TA8BMO's transmit fixes.** It was confirmed working before them, in v1.0. The changes are to the preamble length and the end of the frame, and are covered by the PC test only through the message packets, which share the code.
7. **The microphone fault in v1.0** has only been seen in the code and the PC test.
8. **The USB link** (v1.2) works on the user's V5 radio with the OpenGD77 Companion (5 December 2026). Not tried: other APRS programs with the USB KISS setting, the CPS while the link is on. When the CPS sends its `C` 7 is not known, so the link's pause for the CPS also ends after 10 seconds of CPS quiet. With the zone and channel commands, the lights and meter and the scan requests, 6,716 bytes of RAM are free; stack use has never been measured. The lights and meter build runs on the user's radio (their picture of 6 December 2026 shows the panel with a channel, its frequency and the meter's figure); whether the lights follow the radio's own has not been reported. The scan worked from the PC has not been seen on a radio: its PC test runs against a stand-in scan.
9. **Changing channel from the PC** (v1.2) has run in the PC test only against a stand-in codeplug. It is in the firmware on the user's radio, but using it has not been reported; nor has the scan, the mode, the power, the squelch or a frequency set from the PC.
10. **The radio's sound for the Companion** (after v1.2) has run in the PC test and against the Companion's tests only. Not known until it is flashed: what FM sounds like, and which audio route it comes by (the port alternates between the two until a decode has proved one, so a listener may get a different route on alternate overs); whether the PC gets sound exactly when the speaker has it; whether 160 samples encoded in each audio interrupt, 664 bytes less main stack (6,052 free) and up to 8,100 bytes a second more over USB disturb decoding, the keys or DMR. Known: while the radio's own beacon waits for a clear channel, up to two seconds, no sound is sent.
11. **The band scan** (10 December 2026) has run in the PC test and against the Companion's tests only. Not known until it is flashed: how short the wait can be before readings fall (the synthesiser's lock and the RSSI voltage's settling; 3 to 5 ms is an estimate from the chips' data, 5 ms is what the Companion starts with); whether a single ADC conversion is steady enough to draw; whether the readings match the radio's own meter; what the idle receiver reads; whether DMR comes back cleanly after a scan with the radio's own receiver; and anything at all on V1, V2 and V4, which have other synthesisers.

## Files changed

Relative to the upstream MD-9600 source, under [md9600/MD9600_firmware/](../md9600/MD9600_firmware/):

| File | Change |
|---|---|
| `application/source/functions/aprsDecode.c`, `.h` | New. TA8BMO's decoder; takes blocks of samples instead of an I2S buffer number |
| `application/source/functions/fiveToneDecode.c`, `.h` | New. TA8BMO's standards, detector and burst logic, without the capture code and the automatic reply |
| `application/source/functions/dtmfDecode.c`, `.h` | New. From the handheld |
| `application/source/functions/morseDecode.c`, `.h` | New. From the handheld, with the stand-down fix and two functions for the log screen |
| `application/source/functions/callLog.c`, `.h` | New. From the handheld |
| `application/source/functions/fmAudioTap.c`, `.h` | New. The audio hub: both routes, level meters, automatic selection |
| `application/source/interfaces/rxAudioAdc.c`, `.h` | New. ADC2 + TIM2 + DMA2 stream 3 capture of pin PC3 |
| `application/source/user_interface/menuLogs.c` | New. Logs, Call Log, Morse Log |
| `application/source/user_interface/menuAPRSLog.c` | New. APRS list, station and diagnostics pages; opens the message pages. `aprsLogIsComposing()` for the USB link (v1.2) |
| `application/source/user_interface/menuAPRSSend.c` | New. The Send Message, WhatsApp and E-mail pages (TA8BMO's composers from the handheld's `uiTxScreen.c`, redrawn and rewritten for this radio's keys) |
| `application/source/functions/aprs.c`, `aprs.h` | TA8BMO's transmit fixes and `aprsSendInfoField()`, with the configuration loading, channel check and refusal reasons added here. For the USB link (v1.2): split into checks, encoding and keying; the encoder's overflow flag; `aprsSendRawFrame()`, `aprsGetSender()` |
| `application/source/functions/aprsKiss.c`, `.h` | New in v1.2. The USB link. After v1.2: `AUDIO`, `au`, the frames of sound |
| `application/source/functions/usbAudio.c`, `.h` | New after v1.2. The radio's sound for the PC: mu-law, and the queue between the audio interrupts and the main loop |
| `application/source/functions/fmAudioTap.c`, `application/source/functions/sound.c` | After v1.2: one call each, handing the receiver's samples and a DMR call's to `usbAudio.c` |
| `application/source/functions/aprsKissRadio.c`, `.h` | New in v1.2. The link's view of the zones, channels and location, and changing channel for the PC |
| `USB_DEVICE/App/usbd_cdc_if.c`, `application/source/usb/usb_com.c`, `application/source/interfaces/gps.c` | v1.2. USB packets routed to the link; the pause for the CPS; GPS lines held off while the link is on |
| `application/source/user_interface/menuAPRSOptions.c`, `application/include/functions/settings.h` | v1.2. The USB KISS row, stored in a spare option bit |
| `application/source/user_interface/menuUserManual.c`, `application/include/user_interface/userManualText.h` | New. The manual viewer and its generated text |
| `application/source/user_interface/menuChannelZone.c` | New. Radio Setup and 5T Contacts |
| `application/source/user_interface/menuChannelDetails.c` | Delete Channel row |
| `application/source/user_interface/menuGeneralOptions.c` | 5-Tone row |
| `application/source/user_interface/menuSystem.c`, `menuSystem.h` | Three new screens; main menu and Contacts menu entries |
| `application/include/user_interface/languages/uiLanguage.h`, `english.h`, `application/source/user_interface/uiLocalisation.c`, `uiLocalisation.h` | Four strings added at the end of the language table (275 to 278): Logs, User Manual, Radio Setup, 5T Contacts |
| `application/source/functions/codeplug.c`, `codeplug.h` | Zone create, channel delete, password, 5-Tone contact routines from the handheld |
| `application/source/interfaces/i2s.c`, `i2s.h` | Receive callback for the codec route |
| `application/source/applicationMain.c` | Runs the audio hub and the decoders once per main-loop pass, and the USB link after them; blocks PTT while Radio Setup is open |
| `STM32F405VGTX_FLASH.ld` | A memory section for the decoders' working state |
| `application/include/dmr_codec/codec.h`, `application/source/dmr_codec/codec_interface.c` | Fix so the stock source links with a current compiler |

Outside the firmware folder: [md9600/Makefile](../md9600/Makefile), [md9600/hosttest/](../md9600/hosttest/), and the manual text and its generator in [md9600/usermanual/](../md9600/usermanual/).

To change the on-radio manual: edit `md9600/usermanual/manual_en.txt`, run `python3 usermanual/gen_user_manual.py` in `md9600/`, rebuild.

## The images

Released images are on the [Releases page](https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/releases), one zip per hardware revision, named `OpenGD77-MD9600-KD7YCX-v<version>-HW_V<n>.zip`, with the zips' SHA-256 in `SHA256SUMS` beside them. Each zip holds one image, of the same name ending in `.bin`, and nothing else: the form the OpenGD77 CPS firmware loader opens. Each image is 769,804 bytes. A rebuild of the same source gives different hashes, because the build time is compiled in.

For the record, the second build, the one first confirmed on a radio (built 5 December 2026 at 15:44, before the project had version numbers):

| Revision | SHA-256 |
|---|---|
| V1 | `251ff083de86737bb50aced0502d93815f9f7d30424f61e62340ed3ec4fbf845` |
| V2 | `d2ead485fa583d8995d82893a79e6c17b5ff55da8d74a392c146fbaa72b73dea` |
| V4 | `45d76e1a13784cfc4a857bd44b0c084aa7f48c73e16a8bf52d661f2472b99098` |
| V5 | `dfdaa562dba4d63155a9c448a59019b5f5bad33d4e8a9064ae8bf628e7c74f19` |

Resources at version 1.0: 87,932 bytes of code space still free below the codec, and about 8,000 bytes of main RAM between static data and the top of the stack. At version 1.1, with message sending: 78,708 bytes of code space on V5, the fullest of the four, and 7,764 bytes of RAM. With the USB link and its manual topic (v1.2): 73,636 and 6,804; with everything since built on the link for the OpenGD77 Companion, up to its version 1.6: 67,212 and 6,716; at v1.2, with the manual naming the program OpenGD77 Companion: 67,180 and 6,716. With the radio's sound for the Companion, after v1.2: 65,988 and 6,052.

The main-menu table was read back out of the V5 image after the build: 13 entries, the last three pointing at strings 275, 276 and 277 ("Logs", "User Manual", "Radio Setup") and at the three new screens.

## Workspace layout

| Folder | Contents |
|---|---|
| [md9600/](../md9600/) | The port: upstream MD-9600 source plus the changes, Makefile, PC test, manual text |
| `companion/` | A clone of the [OpenGD77 Companion](https://github.com/kkendall99/OpenGD77-Companion), a repository of its own, left out of this one by `.gitignore` |
| [docs/](.) | This file, [HAL.md](HAL.md) and [dev-instructions.md](dev-instructions.md) |
| [scripts/](../scripts/) | The script that fetches the compiler |

The compiler, build output, staged releases and the reference copies of other people's source are kept out of the repository. [dev-instructions.md](dev-instructions.md) section 2 lists them and where each comes from.

Build with `make HW=5` or `make all-hw` in [md9600/](../md9600/); test with `make hosttest`.

## Credit and licence

The decoders, the call log, Radio Setup and the capture method over the codec are TA8BMO's work, from his [Special Edition](https://github.com/TA8BMO/OpenGD77-TA8BMO) for the MD-UV380 family; the files that come from it keep his copyright notice. The port to the MD-9600 is by KD7YCX. The firmware underneath is OpenGD77. [CREDITS.md](../CREDITS.md) has the full account. OpenGD77 and this derivative may not be used commercially.
