# TA8BMO Special Edition menus on the TYT MD-9600: what was done

Record of the port, last updated 5 December 2026. Published as **OpenGD77-MD9600-KD7YCX**, "KD7YCX Edition", at <https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX>.

For how to make the next change, read [dev-instructions.md](dev-instructions.md) first.

## Outcome

The three main-menu entries of the "OpenGD77 – TA8BMO Special Edition" handheld firmware are now in the MD-9600 firmware, with the decoders behind them:

| Main menu entry | What it holds |
|---|---|
| **Logs** | APRS Log, Call Log (5-Tone and DTMF codes), Morse Log. From the APRS Log: send an APRS message, a WhatsApp text or an e-mail (added after v1.0) |
| **User Manual** | On-radio manual, 22 topics, written for the MD-9600 |
| **Radio Setup** | New Channel, New Zone, Edit Zones, Callsign, APRS Settings, Power-on Passwd |

Also added, as on the handheld: **Contacts → 5T Contacts**, **Channel details → Delete Channel**, and **Options → General options → 5-Tone** (which standard to listen for).

**Status: running on the user's radio.** On 5 December 2026 the user flashed the second build to their MD-9600 (hardware revision V5) and reported APRS working. It builds for all four revisions without warnings and passes its PC test. What has still not been confirmed on a radio is listed under [Not proven on hardware](#not-proven-on-hardware).

**Sending APRS messages was added after v1.0 and has not been on a radio yet.** It builds for all four revisions without warnings and passes the PC test, in which the radio's own transmit code is run and what it would put on the air is decoded again. It is in no release. See [Sending APRS messages](#sending-aprs-messages).

Hardware background for everything below is in [HAL.md](HAL.md).

## History

**First build (early 5 December).** Ported APRS receive only, as a single main-menu entry labelled "APRS", taking audio from the HR-C6000 codec over I2S as the handheld does. Flashed to the user's radio (hardware revision V5):

- The radio worked normally and showed the new build date.
- None of the expected menus (Logs, User Manual, Radio Setup) were there, because they had not been ported.
- No APRS packet was ever decoded on valid traffic: no beep. The codec route delivered nothing usable.

**Second build (this one).** Ports the three menus and everything they need, and adds a second way of getting receive audio that does not depend on the codec. Flashed the same day: the user reported APRS working.

**Version 1.0.** The second build, given a name, a version and a source commit that the radio can show (see [Flashing](#flashing)), and nothing else: no change to the decoders, the screens or the audio. It is the first published release.

**After v1.0: sending.** TA8BMO's APRS message sending, ported the same day: his fixes to the beacon's transmitter, his `aprsSendInfoField()`, and his three composer screens redone as pages of the APRS log. Along the way a fault was found in v1.0's receive capture that could switch the microphone off during transmit; it is fixed here. Not yet flashed.

Two assumptions from the start of the project that turned out wrong, kept here because they explain the shape of the work:

1. *"The only difference between radio builds is the compiler settings."* True within the handheld family (MD-UV380, UV390, RT-3S, DM-1701), which share one source project. The MD-9600 has the same processor but is a separate source project with a different display, receiver and audio hardware. TA8BMO's source contains only the handheld project.
2. The handheld's audio capture could be reused as it is. On the MD-9600 it produced nothing.

## What is in the build

### Menus and screens

| Where | Entry | Notes |
|---|---|---|
| Main menu, last three rows | Logs, User Manual, Radio Setup | Same order and labels as the handheld. From the first row of the menu, one step up reaches them |
| Logs | APRS Log | 16 stations, newest first; station page; diagnostics page |
| Logs → APRS Log, then P4 or `*` | Send Message, WhatsApp, E-mail | Three pages, each with who it goes to and a text. Added after v1.0 |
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

Added after v1.0. From the APRS list or a station's page, P4 (or `*` on the microphone) opens **Send Message**; P4 again goes on to **WhatsApp**, then **E-mail**, then round to the first. If the highlighted packet is a message to this radio, the page opens already addressed to its sender, and the page of such a message says `P4:reply`.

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

**Not there, as on the handheld:** the radio does not acknowledge a message it receives, and does not show whether one it sent was acknowledged. "Sent" on the page means transmitted.

**The microphone fault this turned up in v1.0.** While the squelch is open, the receive capture may hold the HR-C6000's codec register (it does on every opening of the squelch until one of the two audio routes has decoded something). Going to transmit writes that register, with the microphone bit set; on its next pass the capture then put back the value it had saved during receive, with the bit clear. As the code reads, that leaves the microphone off for the whole over, whenever PTT was pressed with the squelch open before the first decode after power-on. It was found by reading and reproduced in the PC test; nobody has reported it from a radio. The capture now leaves the register alone once the radio transmits, and the message sender releases the capture before it keys.

### Not ported

Said plainly, so nobody goes looking:

- **RX Recorder** (the fourth row of Logs on the handheld).
- **Sending**: answering a 5-Tone call, sending 5-Tone, sending Morse.
- **Channel-screen extras**: the last received code and the Morse marker shown on the channel and VFO screens.
- **Acknowledging APRS messages**: a message addressed to the radio is shown and marked, and can be answered, but is not acknowledged. The handheld does not acknowledge either.
- **Everything else in the TA8BMO edition**: fox hunt, tone finder, colour themes, the other languages.

## Using it

### Flashing

Use the image for the radio's hardware revision. The user's radio is **V5**. Released images are on the [Releases page](https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/releases), one zip per hardware revision; a build of your own is `md9600/build/HW_V5/MD9600_firmware_V5HW.bin`.

The firmware loader in the OpenGD77 CPS (Extras > Firmware loader) takes the released zip as it is. The Python loader takes a `.bin`: your own build, or the one unpacked from the zip.

```
python3 md9600/MD9600_firmware/tools/opengd77_stm32_firmware_loader.py -m MD-9600 -s "MD9600-CSV(2571V5)-V26.45.bin" -f OpenGD77-MD9600-KD7YCX-v1.0-HW_V5.bin
```

- The `-s` file is TYT's official MD-9600 firmware, supplied by you. The loader takes the DMR voice codec from it. Expected SHA-256: `d8a653307222e576ee416ab6d4704d14758fa71c1b0e826ffd840f26266cf11f`.
- After flashing, Menu → Firmware info shows the build date and, in brackets, the source commit the image was built from. One page down, the first credits page reads `KD7YCX Edition v1.0`. The two builds before version 1.0 showed `[ GITVERS D ]` in place of a commit; the second read `202612051544xx` as its date and the first `20261205014212`.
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

### The diagnostics page

Logs → APRS Log, then hold Ent. (In v1.0 P4 opened it too. P4 now opens the message pages, as `*` does on the handheld.)

```
DIAG ^v=src OK=force
Src Auto>ADC* F:off
ADC lvl  6306 dc 2048
Cdc lvl     0 pk    0
I2S ok E0 09>89 RX
Tone 85% Flg 7587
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
| `Flg` / `ok` / `bad` | Frame markers seen, packets decoded, packets that failed their checksum |
| `sw` | How many times Auto has changed route |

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

What the PC test cannot show: anything about the real audio on either route, real levels, timing on the real processor, or the screens on the real display.

## Not proven on hardware

1. **Which audio route is carrying the audio.** APRS decodes on the V5 radio, so receiver audio reaches the decoders. Since the first build, which had only the codec route, decoded nothing, it is very probably the ADC route on pin PC3 *(inferred)*. The `Src` line of the diagnostics page settles it, and the `ADC lvl` and `dc` figures there are worth writing down. Nothing is known about revisions V1, V2 and V4.
2. **5-Tone, DTMF and Morse on real signals.** Only APRS has been reported working. The 5-Tone and Morse detectors were tuned on the handheld's codec audio. The energy-share test above removes most of the dependence on level, but not all.
3. **Radio Setup, 5T Contacts and Delete Channel** write the codeplug through the same routines as the stock firmware's own channel editing. Their logic is TA8BMO's, run on the handheld; the MD-9600 screens for them are new and have only been compiled and read, not exercised by the PC test.
4. **How the screens look** on the real display.
5. **Sending APRS messages: everything.** No message has been sent from a radio. In particular: whether the packets decode on another station and are digipeated (the transmit path is the stock beacon's, with TA8BMO's longer preamble; deviation and tone levels are whatever the beacon's are); whether typing feels right on the real keypad; whether the WTSAPP and EMAIL-2 services accept what is sent. The quickest check is a message to the callsign in the user's handheld, which should show it as a message for it.
6. **The position beacon after TA8BMO's transmit fixes.** It was confirmed working before them, in v1.0. The changes are to the preamble length and the end of the frame, and are covered by the PC test only through the message packets, which share the code.
7. **The microphone fault in v1.0** has only been seen in the code and the PC test.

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
| `application/source/user_interface/menuAPRSLog.c` | New. APRS list, station and diagnostics pages; opens the message pages |
| `application/source/user_interface/menuAPRSSend.c` | New. The Send Message, WhatsApp and E-mail pages (TA8BMO's composers from the handheld's `uiTxScreen.c`, redrawn and rewritten for this radio's keys) |
| `application/source/functions/aprs.c`, `aprs.h` | TA8BMO's transmit fixes and `aprsSendInfoField()`, with the configuration loading, channel check and refusal reasons added here |
| `application/source/user_interface/menuUserManual.c`, `application/include/user_interface/userManualText.h` | New. The manual viewer and its generated text |
| `application/source/user_interface/menuChannelZone.c` | New. Radio Setup and 5T Contacts |
| `application/source/user_interface/menuChannelDetails.c` | Delete Channel row |
| `application/source/user_interface/menuGeneralOptions.c` | 5-Tone row |
| `application/source/user_interface/menuSystem.c`, `menuSystem.h` | Three new screens; main menu and Contacts menu entries |
| `application/include/user_interface/languages/uiLanguage.h`, `english.h`, `application/source/user_interface/uiLocalisation.c`, `uiLocalisation.h` | Four strings added at the end of the language table (275 to 278): Logs, User Manual, Radio Setup, 5T Contacts |
| `application/source/functions/codeplug.c`, `codeplug.h` | Zone create, channel delete, password, 5-Tone contact routines from the handheld |
| `application/source/interfaces/i2s.c`, `i2s.h` | Receive callback for the codec route |
| `application/source/applicationMain.c` | Runs the audio hub and the decoders once per main-loop pass; blocks PTT while Radio Setup is open |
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

Resources at version 1.0: 87,932 bytes of code space still free below the codec, and about 8,000 bytes of main RAM between static data and the top of the stack. With message sending: 78,708 bytes of code space on V5, the fullest of the four, and 7,764 bytes of RAM.

The main-menu table was read back out of the V5 image after the build: 13 entries, the last three pointing at strings 275, 276 and 277 ("Logs", "User Manual", "Radio Setup") and at the three new screens.

## Workspace layout

| Folder | Contents |
|---|---|
| [md9600/](../md9600/) | The port: upstream MD-9600 source plus the changes, Makefile, PC test, manual text |
| [docs/](.) | This file, [HAL.md](HAL.md) and [dev-instructions.md](dev-instructions.md) |
| [scripts/](../scripts/) | The script that fetches the compiler |

The compiler, build output, staged releases and the reference copies of other people's source are kept out of the repository. [dev-instructions.md](dev-instructions.md) section 2 lists them and where each comes from.

Build with `make HW=5` or `make all-hw` in [md9600/](../md9600/); test with `make hosttest`.

## Credit and licence

The decoders, the call log, Radio Setup and the capture method over the codec are TA8BMO's work, from his [Special Edition](https://github.com/TA8BMO/OpenGD77-TA8BMO) for the MD-UV380 family; the files that come from it keep his copyright notice. The port to the MD-9600 is by KD7YCX. The firmware underneath is OpenGD77. [CREDITS.md](../CREDITS.md) has the full account. OpenGD77 and this derivative may not be used commercially.
