# Developing custom firmware for the TYT MD-9600 in this workspace

Instructions for whoever makes the next change, written so that nothing below has to be worked out again. Last updated 11 December 2026.

**Read this file first, all of it.** Then open the other two only where a task needs them:

| Document | Use it for |
|---|---|
| This file | How to work here: the build-test-flash loop, the limits, step-by-step recipes, how to port from the handheld, mistakes already made |
| [HAL.md](HAL.md) | The radio itself: pins, clocks, memory map, the HR-C6000, display, keys, timers and DMA in use, storage. Section 18 lists every trap found |
| [aprs_port.md](aprs_port.md) | What has been built so far, how the user operates it, the diagnostics page, test results, image hashes |
| [The Companion's development.md](https://github.com/kkendall99/OpenGD77-Companion/blob/main/docs/development.md) (in this workspace `companion/docs/development.md`) | The OpenGD77 Companion, a repository of its own cloned into `companion/`: a Windows program that uses the radio as its APRS modem over USB. The agreement between radio and PC (section 4), what was built, the tests, progress |

---

## 1. Where things stand

- The firmware is **OpenGD77 release 20240908 for the MD-9600**, plus a port of the "TA8BMO Special Edition" menus from the handheld firmware: **Logs** (APRS Log, Call Log, Morse Log), **User Manual** and **Radio Setup**, with APRS, 5-Tone, DTMF and Morse decoders behind them.
- **It runs on the user's radio.** On 5 December 2026 the user flashed the second build to their MD-9600 (**hardware revision V5**) and reported APRS decoding. Custom firmware on this radio is therefore a solved problem end to end: source, compiler, build, image, flash.
- The user's goal from here is their own features on this platform. Expect requests of two kinds: more of the TA8BMO handheld edition (section 7 lists what is left), and things that exist nowhere yet.
- The project is a git repository, published as **OpenGD77-MD9600-KD7YCX** (on the radio: "KD7YCX Edition") at <https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX>. Its first commit is the untouched stock source, tagged `opengd77-20240908`; the port is everything after it. Section 3 has the working loop and 3.7 how a release is made.
- **Release v1.7 published 11 December 2026** (tag `v1.7` at `4388f86`), with Companion 1.15 (tag `v1.15` at `21afb36`): the six entries below, link version 12. On the user's word ("bump our version number, document this fix and push to github"), after they flashed the 22:12 build and confirmed the squelch fix. The release V5 image differs from that build only in the version, the commit id and the build time (`tick_com_request`, `updateScreen`); 718 bytes, checked. PC test passed; all seven assets downloaded again and their SHA-256 checked. Not reported from the radio: Channel Watch, the band scan, the DCS proof, the input scan, the power written by an edit.
- **The FM squelch held open through voice peaks, built 11 December 2026 22:12 (`e9df6d+`), in v1.7.** The user flashed that build and reported the dropouts gone ("that bug has been around for years"); it also holds the band scan, Channel Watch and the rest below. The user's report: stations with audio near clipping drop out for a fraction of a second on the speaker, on stock OpenGD77 as well, while the Companion's recording of the same station is whole. Cause, confirmed by the user on the radio (no dropouts with the squelch turned down to 40%): the stock noise squelch shuts the speaker on one 25 ms reading over the closing level, and over-deviated peaks raise the noise voltage. The recording hides it twice over: the sound for the PC is taken ahead of the speaker's switch, and the recorder joins across a pause shorter than 0.2 s. The fix is in `trx.c` (the rule is in the comment over `SQL_HOLD_SETTLED_LOOKS`): a reading over the closing level does not close the squelch while the signal strength is still within 20 counts (about 10 dB) of the station's, for a station 30 counts or more over the band's strength with the squelch closed, for at most 400 ms on end. A station that stops sending closes the squelch as fast as before; a weak one is treated as before. The tone squelch's 150 ms hold is untouched. **Confirmed on V5 that it works; how far the strength falls on a peak has not been read.** The diagnostics page shows it (5.10): for two seconds in eight the last line reads `Sq f58 s142 h3 d4`: floor, station, peaks held through since switch-on, and the fall at the last reading that would have closed the squelch. If dropouts stay: `h` not counting with `s` less than 30 over `f` means the station is too weak for the rule; `d` over 20 during a dropout means the margin is too tight; `h` counting means the peaks outlast 400 ms or the cause is another. Not covered by the PC test (`trx.c` is a stub there).
- **The band scan for the Companion's Waterfall page, built 10 December 2026 23:31 (`e9df6d+`), in v1.7, flashed with it on 11 December 2026** (link version 12; the build also holds Channel Watch, below). The user asked for "a very very fast band scanner" where all that matters for each frequency is whether there is a signal and how strong, drawn as a waterfall with a scale over it and spikes over that; then said it is for the Companion, not the radio's LCD, on a tab of its own; and that there is **no update rate to set: "as fast as physically possible without leaving gaps"**. `functions/bandScan.c` (its header comment is the design) is an engine apart from the stock VFO sweep, which is untouched: tune the synthesiser, wait, take the newest single conversion of that band's RSSI (`adcGetRSSINewest()`, not the 8 ms mean), next frequency, round and round, drawing nothing. It never changes what the firmware believes the radio is on; at the end it sets the receiver up again from what `trx.c` holds. **Two receivers:** its own (the speaker shut, the squelch check and DMR stood down, restored at the end) or, with `listen=1` and a range on the band the radio is not on, the idle one, while the radio goes on hearing its channel. **It ends** on any key, button, knob or PTT at the radio (before the screen acts on it), when the radio is retuned or any of its scans begins, and when it transmits; for a packet of its own (`bandScanGiveBack()` in the two places `aprs.c` waits for a clear channel) or of the PC's, the receiver goes back first and the squelch is given 60 to 75 ms to mean something. Channel Watch pauses while it runs. The link: `SWEEP start id= lo= hi= step= wide= wait= listen=`, `SWEEP stop`, `SWEEP end <why>` from the radio, and the readings in KISS command `09`, one byte each (the Companion's development.md, 4.9). **No gaps is a matter of step and filter, decided here:** the Companion always asks for 12.5 kHz steps through the 25 kHz filter, whose passband is wider than the step; 25 kHz steps would be twice as fast and leave strips unread. **How fast is not known:** the wait is in the request (2 to 50 ms), the Companion's Wait choice sets it, 5 ms to begin with; 2 m is 321 readings, 1.6 s a line at 5 ms, and 420 to 450 MHz is 2,401 readings, 12 s. The user finds the shortest wait at which a steady signal keeps its strength; that figure should then become the default. Cost: 2,560 bytes of code with the manual's sentence, 64 bytes of main RAM (the 240-byte frame is in CCM). **Unproven until flashed:** everything on the radio, above all the settle time, whether the newest-sample reading is steady, the idle receiver's readings (as unproven as Channel Watch's), and DMR after an own-receiver scan. Section 21 of the PC test and the Companion's `SweepTests.cs` cover the logic.
- **Transmit power of each channel for the Companion, built 11 December 2026 21:40 (`e9df6d+`), in v1.7, flashed with it on 11 December 2026** (rides on link version 12). The user found the Channel page's last column, "Transmit", blank: it only ever said "Receive only". The codeplug's `libreDMR_Power` (0 Master, 1 to 9 the levels, 10 +W-) now goes out as `pw=radio|<mW>|+W-` in each `CHANNEL` line, and `NEWCH`/`EDITCH` take the same (`kissPowerText()`, `kissPowerField()` in `aprsKiss.c`; `kissPowerLevels[]` is now shared through `aprsKissRadio.h`). Not said: Master for a new channel, kept by an edit. An edit of the channel the radio is on reloads it, so `trxSetFrequency()` applies the power at once. Companion: column "Transmit power" ("Master" soft, "40 W", "500 mW", "+W-", "Receive only" as before), and a Transmit power choice under the frequencies in the New/Edit window (`KnowsChannelPower`, or the edited channel's `pw=`). About 250 bytes of code (45,204 free on V5), no RAM. PC test section 16 checks the field (ALL PASSED); Companion test suite not run. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-ChannelPower-test-HW_V5.zip` (replaces DcsScan-test, which it contains), exe beside it. **Unproven on the radio:** the power written by an edit, and its taking effect on the channel the radio is on.
- **A DCS code in the tone scan has to prove itself, built 11 December 2026 01:52 (`e9df6d+`), in v1.7, flashed with it on 11 December 2026** (no link change). The user flashed a build with the DCS scan and reported "the digital tones have been nothing but false positives"; PL tones were found rightly. **Why:** the HR-C6000 puts every 23 received bits through its Golay decoder (datasheet 6.2.2, `original/OpenGD77-main/docs/data_sheets/C6000/`), and Golay (23,12) turns any 23 bits into the nearest code word, so noise, speech or a PL tone comes out as the code waited for about once in 4,096 tries, many tries a second; the scan (and stock OpenGD77's) took the first such reading of register 0x93 bit 0 as found. **Now** (`toneScanDcsStep()` in `uiVFOMode.c`, its comment is the design): a code is believed when it holds for 800 ms (never three 25 ms readings in a row without it), then the detector set to the next code of the list falls silent (six readings in a row; one that says yes to anything is not believed), then set back it holds for 400 ms more. A code that fails to hold gets its time once more; progress past the 800 ms survives a drop of the carrier, so 1.2 s transmissions get there. `trx.c` counts the detector's readings for the scan while one runs (`trxCssProbe_t`, `trxCssProbeClear/Get/Tone()`) and keeps the speaker shut until the scan has decided. **PL tones are found exactly as before**, on the first reading. Each DCS code gets 350 ms of signal (was 200 ticks). **Codes that only repeat a bit pattern are passed over in the scan of every tone** (`toneScanIsRepeat()`): an inverted code is another code upright (D023I = D047N; worked out from the code words, generator 0xC75, D023 = 0x763813), all of the list's but 172 and 612, so the DCS part is 84 codes, about 30 s of signal, not 166; a station set to "047 inverted" is found as D023N, and the Companion says both names (`VoiceChannel.DcsSameAs()`). **The PC's scan now begins with the first PL tone** whatever tone the channel has (it began after the channel's tone, and so went through the DCS codes before the lower PL tones); the quick menu's begins as stock. **Found on the way: the list's DCS 345 is not a code of the usual list (that has 346); 345 is the bit pattern of 532.** Stock OpenGD77's table, the Companion's copy of it and the CPS have it; not changed, the scan passes it over; the user has been told. 528 bytes of code, 8 of RAM (45,452 code and 4,996 RAM free on V5, 45,372 on V4). Checked on the PC with the engine's own text against a pretend detector (scratch, not kept): PL and DCS stations steady and in short overs found by the right name; no code found in 30 minutes of a carrier without a tone at chance rates up to 18 % per 100 ms; none with a detector that says yes to every code. hosttest passes (not covering it); the Companion's 1,481 checks pass (six new, for the other name). Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-DcsScan-test-HW_V5.zip` (replaces ToneInput-test, which it contains), Companion exe beside it. **Unproven on the radio:** that a code really sent holds steadily on this chip (if its flag flickers more than two readings in a row the code is never found: then `TONE_SCAN_DCS_GAP` is the number to raise); that 350 ms is long enough for it to show; whether a DCS signal trips one of the low PL tones before the scan reaches the codes (DCS has energy from 60 to 130 Hz; a steady false PL tone would not be caught, PL tones being taken on the first reading); and that the chip hears DCS the right way up on both bands. A decoder of our own on PA2 (`QT/DQT_IN`, HAL.md) would read the code off the air in half a second instead of trying 84; not begun, the pin has never been read.
- **The tone scan on a repeater's input, built 11 December 2026 00:23 (`e9df6d+`), in v1.7, flashed with it on 11 December 2026** (rides on link version 12). The user asked for an option in the Companion's Edit window so that the PL tone scan happens on the repeater's input frequency. `SCAN tone in=<Hz>` (`kissRadioToneScan()` in `aprsKissRadio.c`; refusal `input out of band`): `uiVFOModeToneScanStart(inputFreq)` retunes the receiver only (`trxSetFrequency(input, the transmit frequency it had)`), keeping what it had (`trxGetFrequencies()`, new in `trx.c`) to go back to when the scan is found or stopped (`toneScanBackFromInput()`, only when nothing has retuned the radio since). **Found on the input, the tone becomes the transmit tone only; the receive tone stays as it was** (my reading: what the repeater sends on its output is not heard on the input; not asked). The scan line on the radio reads `IN CTCSS 100.0Hz` / `IN DCS D023N`. Companion: a tick `Scan on the input, 467.725 MHz` under the receive tone in the Edit window, shown when the channel has an offset and the firmware is link 12 (`KnowsInputScan`); `Connection.ToneScan(inputHz)`; found when the send tone changed. 368 bytes of code, 16 of RAM (45,980 code and 5,004 RAM free on V5, 45,916 on V4). Test zip was ToneInput-test (replaced by DcsScan-test, above). hosttest passes (not covering it); Companion test suite not run. **Unproven on the radio:** all of it, above all the retune and the return.
- **The Companion's tone scan tries the DCS codes too, built 10 December 2026 23:50 (`e9df6d+`), in v1.7, flashed with it on 11 December 2026** (rides on link version 12, no new request). The user asked for "all of the digital tones" in the PL tone scan. `uiVFOModeToneScanStart()` now sets the quick menu's "All" (`toneScanCSS = CSS_TYPE_NONE`) instead of CTCSS: the stock engine then tries the 50 PL tones, the 83 DCS codes and the 83 inverted ones, and round again, each DCS code for the stock 200 ticks; still stepping only while a signal is above the squelch. The channel screen's scan line printed every tone as CTCSS; it now shows `DCS D023N` / `D023I` as the VFO does. The found code is saved into the channel as a PL tone was (TX and RX). Companion: `KnowsDcsScan` (link 12) words the start, the README says so. 32 bytes of code. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-ToneScanDCS-test-HW_V5.zip` (replaces Waterfall-test, which it contains), Companion exe beside it. **Unproven on the radio:** whether 200 ticks is long enough for this receiver to recognise a DCS code, and whether a DCS signal can open the squelch on one of the low PL tones before the scan gets to the codes (DCS has energy around 60 to 90 Hz).
- **Channel Watch, built 10 December 2026 19:52, in v1.7, flashed with it on 11 December 2026** (no link change). The user asked for one saved channel that the radio tunes to whenever a signal comes up on it, "no matter what the radio is doing", checked a few times a second. `functions/channelWatch.c` (its header comment is the design). **Two ways of seeing the signal:** when the watched channel is on the band the radio is not on, the idle receiver (this radio has two, both powered) is set to it and its noise voltage read every 25 ms, without touching the receiver in use (`radioIdleRxSet()` in `radioHardwareInterface.c`, which leaves `U_V_MOD_SW` alone; `trxWatchIdleReady()` in `trx.c`); on the same band the radio's own receiver takes a look (`trxWatchLook()`: there, 40 ms, back; 80 ms for a DMR channel; it holds the main loop up) every 300 ms, and only while the radio's own channel is quiet. Both see a carrier only, so the radio goes there and listens: speaker open within 0.7 s (1.6 s on DMR) or it goes back. **The user's three choices (10 December 2026):** on the same band it waits for the station being heard to stop, never ticks the audio; 10 s of quiet on the watched channel and it goes back to where it was (channel, VFO, or a zone scan started again); it never leaves a screen with unfinished work, digits half typed or a transmission (`kissRadioCanMove()`, the PC's rule), and jumps from everything else. Added while designing, not asked for: a carrier the speaker stays shut for (wrong tone) is left alone until the channel has been quiet 10 s; a channel the user turns away from while busy does not pull the radio back; a visit that finds no carrier at all may repeat after 2 s, and three such visits running from the idle receiver stop it being believed (looks take over); a key or the PTT on the watched channel starts the 10 s again. Set from the channel screen's quick menu (Alarm), last row: `Watch:Off`, `Watch:` and the kept channel's name, `Watch:This ch`; a `W` in the header at x=75 (on black while visiting). Kept in `nonVolatileSettings.UNUSED_2` (mark 0xA800, bit 10 on, the channel's number less one below). The diagnostics page's last line takes turns with `WI  n 98< 60 j0 f0` (method I idle receiver, L looks, V visiting, = on it, T keyed; noise reading against the squelch; visits; visits that found no carrier). PC test section 20 (ALL PASSED; proved to fail with the leave-alone rule taken out); `channelWatch.c` is in `HOSTTEST_SRC` with stand-ins for the receivers and screens. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-ChannelWatch-test-HW_V5.zip` (20261210 1952, `e9df6d+`, still says v1.6); 48,940 bytes of code (48,812 on V4, now the fullest) and 5,084 of main RAM free on V5; it cost 4.7 KB, about 1.2 KB of that the manual's topic. **Unproven on the radio: all of it**, and above all whether the idle receiver's noise voltage answers to a signal (nothing in OpenGD77 ever tuned it); on V1 to V4 its IF chip is set up again after every `radioSetIF()` (the reset pin is shared), untried; whether a look leaves a click or delays the start of a DMR call on the same band; the 24 ms before a look's first reading. No Companion support yet (the user: "The Companion could set it later"); a VFO scan is not started again after a visit; a visit to another zone clears a talk group set by hand, as any change of zone does.
- **APRS message sending is in v1.1** (5 December 2026): a message to a station, a WhatsApp text and an e-mail, composed on the radio and sent with the beacon's transmitter. The user tested it on V5 before it was published. [aprs_port.md](aprs_port.md) has the details.
- **The OpenGD77 Companion's first hand-over works on the user's V5 radio** (5 December 2026): a Windows program beside the radio, joined to it by a KISS link over USB that the firmware now has, with a **USB KISS** setting for other APRS programs. **Step 5 is built and tested on this PC, waiting for the second hand-over:** messages, readable positions, a station's history, every packet, CSV files, settings, and changing the radio's zone and channel from the PC (link version 2, `aprsKissRadio.c`). Committed and released in v1.2. Since then the program alone has moved on, with no new firmware: 1.2 gave it its own look, which the user has run on Windows, and **1.3 (6 December 2026) lets a message still going out be stopped and a conversation be deleted**, built and waiting for the user to try. **1.4 (6 December 2026) puts the radio's panel in the window's band**, at the user's request: a drawn LCD with the channel and frequency, a green light for receiving, a red one for transmitting, a signal meter, and the power the radio is set to while it transmits. It needs new firmware again (link version 3: `STAT` several times a second, and `BYE`); **the user flashed it and sent a picture of the panel working, 6 December 2026.** The radio does not measure its output power: what is shown is the setting. **1.5 (6 December 2026) adds three keys to that panel, Scan, Nuisance and Continue**, which work the radio's own scan of the zone it is on, with a SCAN flag on the glass while it scans, and shows FMN for a 12.5 kHz channel where 1.4 said FM. New firmware once more (link version 4: `SCAN`, `scan` in `STAT`, `bw` in `INFO` and `CHANNEL`; three small functions in `uiChannelMode.c` that the Right key's nuisance delete now shares), which the user flashed and sent a picture of, running (6 December 2026). **1.6 (6 December 2026) lets the radio be set by hand from the program**, at the user's request: a card on the Channel page with a frequency to tune the VFO to, the mode (FM, FMN, DMR) and the squelch; one click on a channel in place of a button; channel up and down keys on the panel; and the mode and power flags on the glass made clickable. New firmware once more (link version 5: `MODE`, `POWER`, `SQUELCH`, `TUNE`, `sq` in `INFO`; four functions in `aprsKissRadio.c`, no screen changed), built and waiting for the user to flash and try. Three things in it are readings of the request that the user has yet to confirm (README 7.3): the power goes round the radio's nine settings, not in 5 W steps; the narrow mode reads FMN; a typed frequency goes to the VFO without a shift. The user then sent pictures of 1.6 running on their PC, connected (6 December 2026). **1.7 (6 December 2026) renames the program OpenGD77 Companion** (it was APRS Companion; the user means it to serve more OpenGD77 radios than the MD-9600 and to publish it in a repository of its own), shows the radio's model over the callsign (from the radio-information read the program already makes, so no firmware change) and adds a search to the Messages page. No new firmware: only the radio's manual names the program, and was changed to the new name. [the Companion's development.md](https://github.com/kkendall99/OpenGD77-Companion/blob/main/docs/development.md) is its record; read it before touching `usb_com.c`, `usbd_cdc_if.c`, `aprsKiss.c` or `aprsKissRadio.c`.
- **PTT from the Companion, built 7 December 2026, not released or flashed** (link version 7): the Companion's PTT key keys the radio and its sound, a microphone or an MP3/WAV file, goes out on FM through PWM on PC8 (`functions/pcTx.c`, `pcTxPwm.c`; TIM8, DMA2 stream 1, a ring in CCM RAM). First test image `dist/ptt-20261207-0149`: **a WAV file went out perfectly, the microphone broken** (the Companion's leveller stepping its gain every 20 ms; fixed in the Companion). Second, `dist/ptt-20261207-0234` (V5), with the Companion 1.11 `.exe` beside it, adds the `PTT done` report; it still says v1.3. The FM TX Test page (Logs) is in it, with rows D1 and D2. **v1.4 is staged (7 December 2026)** in `dist/OpenGD77-MD9600-KD7YCX-v1.4/` with the FM TX Test page taken out (it is in commit `b554628` for reference): waiting for the user to flash the V5 zip and confirm (3.7), and to try the microphone with Companion 1.11. The research and the build are in [fm-audio-input.md](fm-audio-input.md), the agreement with the PC in the Companion's development.md 4.8. PC test section 18.
- **PTT from the Companion on DMR, built 7 December 2026 after v1.4 was staged, uncommitted, not flashed** (no change to the link: still version 7, same frames). On DMR, "PTT on" no longer answers "FM only". `pcTx.c` holds a virtual PTT (`pcTxDmrPttHeld()`), which `applicationMain.c` merges into the buttons after the PTT latch, as VOX does, so the radio's own transmit screen makes the call (contact, timeslot, time-out, the over's end). `soundReceiveRefillData()` in `sound.c` takes `pcTxDmrSample()` in place of the microphone's I2S samples while `pcTxDmrFeeding()`: the AMBE encoder gets the PC's sound, halved (the radio's mic meter then reads as for loud speech at the Companion's 50%), paced by the C6000's I2S clock. New end reasons: `not keyed` (the transmit screen did not take the PTT within a second: Radio Setup open and the like) and `no repeater` (the wake-up failed). The channel checks of `aprsTxChecks()` are shared as `aprsSendCheckChannel()`; APRS packets stay FM only. PC test section 18 has a DMR block (with a stand-in transmit screen in `simDmrTick()`, also in `radiosim`), and the Companion's talk test now expects DMR to go out. Test image `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-DMR-PTT-test-HW_V5.zip` (built 20261207 0409, `b2990d+`). Unproven on the radio: the level into the encoder, and whether DMR transmit with the radio's own microphone works on this port at all (the v1.3 codec fix covered encoding, never reported tried).
- **Scan-skip from the Companion, built 7 December 2026, uncommitted, not flashed** (link version 8, on top of the DMR PTT work above): `SKIP on|off ch=N` sets or clears a channel's Zone skip and All skip flags in the codeplug (`kissRadioSetSkip()` in `aprsKissRadio.c`, read-modify-write as `menuChannelDetails.c` does; also patches `channelScreenChannelData`, which the quick menu writes back), and `CHANNEL` lines carry `skip=`. `uiChannelModeScanSkipChanged()` recounts a running scan and stops it below two channels: with every channel skipped, `scanSearchForNextChannel()` would loop for ever. Companion: a Scan-skip tick column on the Channel page. Test image `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-ScanSkip-test-HW_V5.zip` (built 20261207 1317, `b2990d+`). The first codeplug write from the PC: unproven on the radio.
- **Time slot and channel number for the Companion, built 7 December 2026, uncommitted, not flashed** (still link version 8, on top of the Scan-skip build): `INFO` adds `ts=` on DMR and `num=` (the "Ch:" number of the radio's screen), and `SLOT ts=1|2` sets the time slot as star does (`kissRadioSlot()`, `kissRadioChannelShown()`, `kissRadioSetSlot()` in `aprsKissRadio.c`). Companion: CH and the number before the name on the glass, a clickable TS1/TS2 flag on DMR, a Time slot choice in the squelch's place on DMR, and 0.01 MHz arrows (Shift: 0.1) before the frequency box that tune at once. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-TimeSlot-test-HW_V5.zip` (built 20261207 1436, `b2990d+`). PC test passes; the Companion's own test suite was not run.
- **FM PTT from the Companion keyed through the transmit screen, built 7 December 2026 15:06, uncommitted, not flashed** (on top of the time-slot build, no link change). User's report on the time-slot build: the Companion's PTT on FM ran the fan but put out no power and started no talk timer, unless the radio's own PTT had keyed it first on that channel; after changing channel and back it failed again. `pcTxOn()` keyed FM directly (`trxSetTX()`, as an APRS packet does), skipping what `uiTxScreen.c` does on the radio's own PTT, notably `trxSetTxCSS()` (the C6000's tone registers 0xA1/0xA8/0xAB/0xAC, which nothing else writes for transmit). Now the PC's PTT is held for the transmit screen on FM as on DMR (`pcTxPttHeld()`, was `pcTxDmrPttHeld()`); once `pcTxTick()` sees the screen keyed it writes 0xE0=0x8B and starts the PWM; on let-go the pin falls, the PWM stops, the PTT is released and the screen unkeys. "not keyed" can now end an FM transmission too. Which register mattered was not proven on the radio. hosttest section 18 checks the keying goes through the screen (ALL PASSED). Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-PTT-fix-test-HW_V5.zip`; the Companion .exe beside it is unchanged. Companion test suite not run.
- **Tune radio from the Companion's map, built 8 December 2026, released in v1.5** (link version 9): `TUNE` also takes `tx=` (Hz) and `txtone=` / `rxtone=` (`0`, CTCSS in tenths of a hertz, `D023` or `D023I`), so a repeater a station names in its APRS comment ("145.310MHz C107 -060") is set up whole in the VFO (`kissToneField()` in `aprsKiss.c`, `kissRadioHasTone()` and `kissRadioTune()` in `aprsKissRadio.c`; tones checked against `TRX_CTCSSTones` / `TRX_DCSCodes`). `KISS_CTL_SIZE` went from 48 to 80 bytes: the longest request is now 73. Old requests do exactly what they did. PC test section 16 has the new checks. **DMR repeaters too (8 December 2026, still link version 9, never released without it):** on the user's picture of KM7KK ("DMR RPTR 447.500 -5 CC1 TS1&2") the Companion had set a DMR repeater up as FM. `TUNE` also takes `cc=` (0-15) and `ts=` (1, 2) on DMR (the VFO's `txColor` and TS flag, then the colour code set past a held one and the slot held as star holds it: `kissRadioHoldSlot()`, now shared with `kissRadioSetSlot()`); `CC cc=N` sets the colour code of the channel or VFO the radio is on, as the GD77S's CC key does (`kissRadioSetColourCode()`); `INFO` says `cc=` on DMR, after `num`. Companion: a CC flag on the glass between DMR and TS1 (click up, Shift+click down), the parser reads DMR before or after the frequency, CC/TS, -5 and -600 as people write shifts, PL103.5. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-DMR-Repeater-test-HW_V5.zip` (built 20261208 0046, `09368a+`, still says v1.4; replaces the Repeater-test zip), Companion exe beside it in `md9600/build/`; 59,900 bytes of code and 5,580 of main RAM free on V5.
- **This station's SSID from the Companion, built 8 December 2026 01:43, released in v1.5** (still link version 9, on top of the DMR-repeater work). The user wanted the -7 after the callsign settable from the Companion's Settings page. The SSID lives in the codeplug's APRS configuration (`senderSSID`), the one `aprsGetSender()` reads: the channel's, else the first. `SSID ssid=N` (0-15) writes it there (`kissRadioSetSsid()` in `aprsKissRadio.c`, refusals as SKIP's: transmitting, menu open; no write when it is already N; with no configuration in the codeplug a first one is made as the radio's menu makes one, WIDE1-1,WIDE2-1; `aprsBeaconingResetTimers()` after), and INFO follows with the new `ssid=`. So the radio's own messages and beacon use it too. PC test section 16 has the checks (stand-in in `test_aprs.c`). Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-SSID-test-HW_V5.zip` (20261208 0143; replaces the DMR-Repeater-test zip, which it contains), Companion exe beside it in `md9600/build/`. A radio whose SSID is changed in its own menu is not noticed by the Companion until INFO is next sent (channel change, reconnect).
- **The radio's location on the link fixed, built 8 December 2026 02:18, released in v1.5** (no link change, on top of the SSID build). The user's map put KD7YCX near Maricopa (33.0078, -112.0012) instead of north Phoenix (33.6522, -112.0982). `nonVolatileSettings.locationLat/Lon` hold whole degrees above bit 23 and the fraction **in hundred-thousandths** below (`LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32`, as `latLongFixed32ToDouble()` and the radio's entry screen use), not a binary fraction; `kissDegrees()` in `aprsKiss.c` had read it as /2^23 since v1.2, so INFO's `lat=`/`lon=` were wrong on every radio with a location set. The on-air beacon was never affected (it uses `latLongFixed32ToDouble()`). The PC test's `doubleToFixed32()` and its copy of `latLongFixed32ToDouble()` had the same mistake, which is why it passed; both fixed, and section 13 checks 33.6522, -112.0981. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-Location-test-HW_V5.zip` (replaces the SSID-test zip, which it contains). Companion test suite not run (format unchanged). Second part, in the Companion (exe in `md9600/build/`, 02:21): the user had also typed their place on Settings and it changed nothing, because `MyLocation()` put the radio's place first; now **a typed place wins** and the radio's is the fallback (Clear goes back to it), the Settings card says which is used ("Or type it" beside the box, was "Otherwise, use").
- **New zone and new channel from the Companion, built 8 December 2026 07:58, released in v1.5** (link version 10, on top of the location fix). The user asked for a New key on the Channel page, between the mode and the squelch: a window asks channel or zone; a zone is a name; a channel its mode, then name, zone, receive frequency and offset, then tones (FM, FMN) or colour code, time slot, talk group and TG list (DMR). `NEWZONE`, `NEWCH` and `TGLISTS` (the Companion's development.md 4.2), in `aprsKiss.c` and `kissRadioNewZone()`, `kissRadioNewChannel()`, `kissRadioTgListName()` in `aprsKissRadio.c`, on TA8BMO's codeplug functions (`codeplugZoneCreate()`, the order of `czSaveChannel()`). A talk group with no contact gets one made (`TG 3100`). `KISS_CTL_SIZE` 80 to 112 (the longest NEWCH is 101). SELECT's re-reading of the zone is now `kissRadioReadZoneOn()`, shared. PC test section 16 has the checks (stand-ins in `test_aprs.c`, ALL PASSED). Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-NewChannel-test-HW_V5.zip` (20261208 0758, `09368a+`; replaces the Location-test zip, which it contains), Companion exe beside it in `md9600/build/`; 57,940 bytes of code and 5,548 of main RAM free on V5. Unproven on the radio: every write; the channel screen and a scan after a channel is added to the zone the radio is on. Companion test suite not run.
- **Editing a channel from the Companion, built 8 December 2026 08:30, released in v1.5** (still link version 10, on top of the New channel build). A double click on a channel of the Companion's Channel page opens the New window filled in from it. `CHANNEL` lines now end, before `name=`, with `rxtone= txtone=` (FM) or `cc= ts= tg= list=` (DMR; `tg` is the contact's number), from new fields of `kissRadioChannel_t`; `EDITCH ch=N` takes NEWCH's fields less `zone` (`kissRadioEditChannel()` in `aprsKissRadio.c`: read, change, write back, so power, squelch, APRS and skip flags stay; NEWCH's checks are now `kissRadioChannelRefused()`, shared; the channel screen reads the channel again when the radio is on it and not scanning). `KISS_CTL_SIZE` stays 112 (longest EDITCH 102). PC test section 16 has EDITCH checks (ALL PASSED). Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-EditChannel-test-HW_V5.zip` (20261208 0826; replaces the NewChannel-test zip, which it contains), Companion exe beside it in `md9600/build/`. Unproven on the radio: the write, and the channel screen reading the edited channel again.
- **Connected packet over USB KISS, built 8 December 2026 13:36, uncommitted, not flashed** (no link change). `AX25_MIN_FRAME` in `aprsDecode.c` went from 18 to 17: SABM, UA, RR and DISC have no PID and were dropped, so Winlink Express and other packet programs could transmit through the radio but never connect. `aprsDecodeTick()` now gives frames that are not UI frames (`aprsIsUiFrame()`) to the PC only: no APRS log entry, no beep. Transmit was already any frame; the encoder's 256-byte buffer, preamble included, limits a frame to about 180 bytes, so the manual says packet length 128 or less (new manual topic text under USB to a PC). PC test section 16 has the checks (a SABM and a 128-byte I frame both ways; proved to fail with 18). Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-Packet-test-HW_V5.zip` (20261208 1336, `1720787+`, still says v1.5), with the Companion exe (SSTV pictures, its development.md) beside it in `md9600/build/`; 56,740 bytes of code and 5,548 of main RAM free on V5. Unproven: a real Winlink session (timing of acknowledgements, a frame to the PC lost when two arrive before the main loop sends the first).
- **Talk groups from the Companion, built 8 December 2026 16:54 (rebuilt 17:14, see the end of this entry), uncommitted, not flashed** (link version 11, on top of the packet fix). `TGLISTS` also sends `used=` and a `TGMEMBER` line per talk group (cursor in `kissListText()`: list << 6 | step); `TGLISTSET n= tgs= name=` writes a list (`kissRadioSetTgList()`, `kissRadioTgListMember()`, `kissRadioTgListUsers()` in `aprsKissRadio.c`; `codeplugRxGroupSaveDataForIndex()` in `codeplug.c`, the first TG list writer: record then length byte, members + 1 as the CPS writes it, from memory of the CPS/qdmr format, the CPS source could not be fetched). `KISS_CTL_SIZE` 112 to 336 (+224 bytes RAM), `kissCtlLen` 16 bits. A list the radio's channel screen holds (`lastLoadedRxGroup`) is read again. Companion: rows of talk groups in the New/Edit window (`app/TalkGroupRows.cs`, `core/TalkGroupNames.cs`), list then channel on Save. With a TG list the stock radio transmits to the list's entry at `currentIndexInTRxGroupList`, a place kept from channel to channel (reset only by a zone change), never the channel's contact. The first build's window therefore made the top row the contact and let rows be moved up; **the user rejected that (8 December 2026, "what's the point of having a list of talk groups that can be re-arranged??"): a channel has one talk group, picked from the list.** Rebuilt 17:14: rows are clicked to choose the channel's talk group (lamp, "Transmits on"), no arrows; and `uiChannelModeLoadChannelData()` now sets that index to the channel's contact's place in its list whenever the radio comes to a channel (another channel, or `rxFreq == 0` reloads: zone, Radio Setup, the PC's writes), so the chosen talk group is what it transmits on there; Left/Right still step from it. **Then (17:39) the user: "I can add a talk group but I can not assign it a name and I have zero ability to alter any of the saved talk groups".** A talk group's name is its contact, shared by every list: `TGNAME tg= name=` renames the group-call contact or makes it with that name (`kissRadioNameTalkGroup()`, `kissRadioContactNamed()`; the channel screen re-reads when it shows that talk group). The window's add row has a number box, a name box (filled from the radio's contact or the built-in table until typed) and Add; each row has a pencil (or double click) that opens it in place, number and name, Enter/tick keeps, Escape/cross leaves; rows show the radio's own names exactly. Save sends, one after another, `TGNAME` for each name typed or changed, then `TGLISTSET` if the list changed, then `NEWCH`/`EDITCH`. Changing a row's number swaps the talk group in this channel's list; renaming changes it everywhere. PC test section 16 and the Companion's tests pass; preview scene `talkgroups`. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-TalkGroups-test-HW_V5.zip` (20261208 1739, `1720787+`, still says v1.5; replaces the Packet-test zip, which it contains), Companion exe beside it in `md9600/build/`; 55,412 bytes of code and 5,324 of main RAM free on V5. Unproven on the radio: a contact renamed or made by TGNAME, the channel's talk group selected on arriving at it, every TG list write, the CPS reading a list written this way, the channel screen re-reading the list.
- **Offset and tones on the Companion's display, built 9 December 2026 08:48, uncommitted, not flashed** (still link version 11, which is unreleased: no version bump). The user asked for each channel's PL tone and offset to be shown. `INFO` now says ` tx=` (Hz) when the radio transmits on another frequency than it listens on, and on FM ` rxtone=` / ` txtone=` (as `CHANNEL` and `TUNE` write them) when a tone is set, after `au=` and before `lat=`; absent means simplex or no tone, so the VFO is covered too. A change of either sends a new `INFO` (`kissInfoSnapshot()`, the check in `aprsKissTick()`); `kissUsbOut()`'s text buffer 256 to 320 bytes (stack). PC test section 16 checks a repeater and a DMR repeater in `INFO` (ALL PASSED). Companion: `OFFSET -0.600` over `PL 100.0` on the glass between MHz and the reading (one line in the short band), a Tone column after Offset in the channel list (`PL 100.0`, `DCS 023`, `PL 100.0  RX 88.5`, `PL 100.0 both`), and the window opens 1,300 wide (was 1,180) so the extra column fits without a sideways bar. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-ToneOffset-test-HW_V5.zip` (20261209 0848, `b18b6a+`; replaces the TalkGroups-test zip, which it contains), Companion exe beside it. Companion test suite not run. **Then (09:24, Companion only, same firmware)** the user asked to set the offset and PL tone on the VFO: the two lines on the glass are clicked on the VFO (a menu of offsets, a grid of tones with tone squelch) and sent as `TUNE` with `tx=`/`txtone=`/`rxtone=` (link 9's fields); the Channel page's bar had no room for them (about 290 px over at the opening width). The glass had only redrawn on a change of channel, frequency or mode, so an offset or tone change on the VFO would not have shown: fixed in `HeaderBar.Described`. Details in the Companion's development.md 4.2, `INFO`.
- **Message acknowledgements and exact SSID, built 9 December 2026 15:05, uncommitted, not flashed** (no link change). The user was told to message a station's bare callsign; asked, they chose to keep the exact address and have the radio itself answer. `aprsExamineMessage()` now takes a message only for the radio's exact callsign-SSID (TA8BMO's took any SSID of the callsign), and the radio acks it when the Companion does not hold the link (`aprsAckTick()`, `aprsKissCompanionIsOn()`); details in [aprs_port.md](aprs_port.md), messages section. PC test section 19 (ALL PASSED), Companion 1,326 checks pass against radiosim. Zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-MessageAck-test-HW_V5.zip` (20261209 1505, `b18b6a+`; holds the tone-scan work too, replaces the ToneScan-test zip). Not tried on the air. The Companion's map card needed no change: objects and items are never markers of their own.
- **Tones kept when the PC tunes the VFO to a repeater, and New filled from the radio, built 9 December 2026 15:23, uncommitted, not flashed** (no link change). The user saw Tune radio on N6RDS-10 ("446.300MHz C123 -500") leave the VFO on -5.000 with NO TONE and took it for the Companion misreading the tone. The Companion had read it; the radio wiped it: `uiVFOModeLoadChannelData()` clears both tones on a VFO whose `aprsConfigIndex` is set (stock behaviour, as for an APRS channel). `kissRadioTune()` now sets the VFO's `aprsConfigIndex` to 0 when TUNE gives a tone or a transmit frequency of its own (a repeater; also stops APRS beacons going into it); simplex without a tone keeps it. Companion: tones read in more spellings, each snapped to the radio's nearest (`VoiceChannel.NearestTone()`: T104 103.5, T72 71.9, "Tone: 100", PL=100.0, 123.0Hz, a bare 162.2, "DCS 023"; "pl" is not narrow); and, asked mid-change, New opens with the radio's offset, tones, colour code and time slot as well as its frequency (`NewForm.FillFromRadio()`, preview scene `newvfo`). Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-RepeaterTone-test-HW_V5.zip` (20261209 1523, replaces MessageAck-test, which it contains), Companion exe beside it. hosttest and 1,339 Companion checks pass; one preview picture. Channels with APRS on still lose a tone typed or scanned into them (`uiChannelMode.c:616`): not changed.
- **Message acknowledgements read in more forms, built 9 December 2026 16:57, uncommitted, not flashed** (no link change). User's report: a message to KJ7JC-9 went 4 times with no answer while KJ7JC-9 replied "good"; the reply showed as "good{44" one line too tall: that radio ends its message with a line break, so the Companion found no identifier and never acknowledged it. Companion (`Aprs.ParseMessage()`, `Messenger.OnPacket()`): line ends, control characters and spaces at the end are dropped; the `{MM}AA` reply-ack now marks our AA delivered (only read before); a message or ack inside a third-party packet (`}`, from an igate) is the inner sender's; ids compared ignoring capitals. Firmware (`aprsExamineMessage()`): the id is letters and digits only, so the radio's own ack does not quote the line break. Why KJ7JC-9's ack of "Radio test" never arrived is **not proven**: no ack in any form reached the Companion (one would have shown as a message); asked the user for heard.log lines. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-AckFix-test-HW_V5.zip` (contains all the work above, replaces RepeaterTone-test), Companion exe beside it. hosttest and 1,356 Companion checks pass.
- **Signal strength with every packet, built 9 December 2026 17:55, uncommitted, not flashed** (no link version change: link 11 is unreleased). The user asked to keep each packet's strength, see it on the map card's header with direct or routed, and filter for weak signals, because a new antenna (Comet GP9 at 60 ft) fills the map. Firmware: `kissMeterNote()` keeps the meter's strongest reading of each 50 ms for 3.2 s (64 bytes, read every 25 ms with STAT's sampling, so only during a HELLO session); the decoder notes when a frame's closing flag came (`aprsPendingAt`); `aprsKissOfferDecoded(frame, len, endedAt)` takes the strongest reading over the frame's time on air ((len + 3) × 7 ms) and the packet goes as `SIG s=-104` then the data frame, in one USB write, to the Companion only. PC test: SIG with every packet, the strongest during the frame and not a stronger station just before or after, none on the USB KISS setting's link; also a HELLO added in the busy-channel check, whose 30 s spell left the session at its 35 s edge (it failed when the random slot time moved). Companion: `HeardOn.Dbm`, heard.log's 7th field, Packets page Signal column, map card header DIRECT (display green) / DIGI with the reading, bars on direct stations' callsigns, Signal filter, digi'd names hidden below zoom 10, dashed path line to the digi; `Ax25Frame.HeardVia` now gives the callsign before a used-up alias. hosttest ALL PASSED, Companion tests ALL PASSED, map preview looked at. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-Signal-test-HW_V5.zip` (20261209 1755, `b18b6a+`; replaces AckFix-test, which it contains), Companion exe beside it; 53,612 bytes of code and 5,204 of main RAM free on V5. Unproven on the radio: whether the meter's readings during a packet match what the radio's own S-meter shows, and the 1200-baud timing on real frames.
- **PL tone scan from the Companion, built 9 December 2026 09:53 (VFO only), then 10:46 (VFO and stored channels), uncommitted, not flashed** (still link version 11, unreleased). `SCAN tone` starts the VFO quick menu's own Tone scan, PL (CTCSS) only. Its engine is now shared, in `uiVFOMode.c`: `uiVFOModeToneScanStart()`, `uiVFOModeToneScanStep()` (`TONE_SCAN_WAITING` / `NEXT` / `FOUND`), `uiVFOModeToneScanStop()` (the old tone back, into the channel data the scan ran on). It works on `currentChannelData`, so the channel screen runs it too (`toneScan()` / `toneScanKeys()` in `uiChannelMode.c`). The user rejected the VFO-only build ("Pretty serious oversight"); asked, they chose **the found tone saved into the channel at once** (TX and RX, codeplug read-modify-write), and Scan in both the glass panel and the Edit window. On a channel, a key, the knob, PTT, `SCAN stop`, any reload of the channel and `EDITCH` end it. It is refused on an APRS channel, an empty zone, an out-of-band channel, and while figures are half typed. **The tones step only while a signal is above the squelch** (`trxAnalogSignalPresent()`, new in `trx.c`, the flag the main loop's `trxCheckAnalogSquelch()` keeps). With nothing there, it waits on its tone with the full dwell. This applies to the quick menu's Tone scan as well; the user asked "make sure that we are only trying to decode stations that break squelch". The stop was already gated: the speaker opens only for a signal above the squelch that sends the tone. INFO `tscan=1` while it runs. Test zip `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-ToneScan-test-HW_V5.zip` (20261209 1046, `b18b6a+`), Companion exe beside it. Not tried on a radio: all of it. The PC test does not cover it (the radio side is simulated).
- **Release v1.6 published 9 December 2026** (tag `v1.6` at `bc50b4e`), with Companion 1.14 (tag `v1.14` at `b762d36`): everything since v1.5, link version 11. On the user's "Yes please" to building and publishing both. Not flashed as the release zip: the user had the 17:55 Signal-test build on the radio (their Filters-window picture shows its signal readings) and runs the same Companion; the release V5 image differs from it only in the version, the commit id, the build time (`tick_com_request`, `updateScreen`) and one merged string pointer. PC test passed; all seven assets downloaded again and their SHA-256 checked. Release notes do not name KD7YCX as porter (the user's README edit).
- **Pushed to `main` 9 December 2026, evening, not released (no tag, no version change)**: everything above since v1.5 (talk groups, connected packet, offset and tones, the PL tone scan, message acknowledgements, signal strength), with the Companion's Filters window pushed to its own `main` the same evening. The user's Windows picture of the Filters window (Companion README `map-filters.png`) shows the Signal-test firmware's readings (DIRECT, signal bars) on the radio, so that image is flashed; no other report from the radio. Firmware unchanged since the 17:55 Signal-test build, whose PC test passed.
- **Release v1.5 published 8 December 2026** (tag `v1.5` at `8f82198`; `main` at `596c828` after merging a README edit the user made on GitHub, which removed the line "KD7YCX ported it to the MD-9600" from the credits: keep it out), with Companion 1.13 (tag `v1.13` at `fe410a9`): the five link-9/10 entries above. The user said they had flashed the EditChannel test build (20261208 0826) and run the 08:30 Companion, and to publish; the release source differs from that build only in `EDITION_VERSION`. PC test passed; V5 zip downloaded again and its SHA-256 checked. Note: `make release` cleans `md9600/build`, test zips included; copy a test zip aside first if it is to be compared with the release image.
- **Release v1.4 published 7 December 2026** (tag `v1.4` at `2abeb83`, main fast-forwarded), with Companion 1.11 (tag `v1.11` at `9efe7cd`): everything above since v1.3, link version 8. The user confirmed the FM PTT fix on the radio ("Looks like that did the trick"), chose one release over a v1.5, and ran both released binaries before publishing ("no issues"). The V5 image differs from the flashed 15:06 test image only in the commit id and build date and time. The v1.4 staged that morning (`b2990d3`, FM PTT without power on a fresh channel) was never published; it is kept in `dist/superseded-v1.4-staged-20261207-morning/`.
- **v1.3 is the current release**: tag `v1.3`, 6 December 2026, at <https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/releases/tag/v1.3>. It fixes the DMR freeze below and adds the radio's sound for the Companion (link version 6). Its source is exactly that of the second diagnostic build (20261206 2215), which the user flashed and reported fixed the freeze; only the version, the commit id and the build time differ in the image. Before it, v1.2: tag `v1.2`, released 6 December 2026 at <https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX/releases/tag/v1.2>, the first with the USB link, published together with the OpenGD77 Companion 1.7 (<https://github.com/kkendall99/OpenGD77-Companion/releases/tag/v1.7>). The user verified the Companion 1.7 `.exe` and gave the go-ahead for both; the v1.2 release image itself was not flashed before it went out, and link version 5's four requests have not been reported tried on a radio. Before it: v1.1, tag `v1.1`, 5 December 2026, and v1.0, tag `v1.0`, commit `3c55b8d`, each tested by the user on V5 before it went out. People without a compiler get the firmware from there: one zip for each hardware revision, which the firmware loader in the OpenGD77 CPS opens as it is.
- **6 December 2026, night: DMR voice crashed the radio, in every build of this port up to here, v1.0 to v1.2 included.** The user reported a hard freeze every time a scan of a DMR-only zone stopped on a DMR call. A first diagnostic build (bounded I2S waits plus the flight recorder, `functions/hangRecorder.c`) showed `FAULT x1 I2S 0`, PC `0808145C`: a HardFault inside TYT's AMBE codec. Two causes, both in the codec calls: (1) `codec_interface.c` passed r0 to r2 through local register variables that its asm statements did not name as operands, and GCC 14 dropped those assignments, so the codec got leftover register values as its output, input and work buffers (seen in the disassembly); (2) the codec's work buffers (`codec.c`) were byte arrays at odd addresses. Fixed: the arguments are asm operands with the call's clobbers declared, and the buffers are 8-byte aligned. This also affected DMR transmit and voice prompts (both go through the codec). The second diagnostic build (V5, built 20261206 2215, image, zip and `.elf` in `dist/diag-20261206-2215/`) has both fixes and keeps the flight recorder; **the user flashed it and reported the freeze fixed (6 December 2026), and it was released as v1.3** with the flight recorder kept: it shows nothing until something goes wrong, and turns a freeze into a restart. The idea of FM transmit audio from the PC is recorded separately in [fm-audio-input.md](fm-audio-input.md).
- **In v1.3: the radio's sound for the Companion** (6 December 2026, link version 6). The user asked whether the radio's audio could be pushed to the Companion and said to go ahead with FM and DMR receive audio and a Listen switch. The firmware now sends what the radio plays, FM or a DMR call, to a Companion that asks (`AUDIO on`): 160 samples every 20 ms as one byte each, from a small queue in the new `functions/usbAudio.c`, filled where the decoders get the receiver's audio (`fmAudioTap.c`) and where a DMR call goes to the C6000's converter (`sound.c`). Receive only. Passes the PC test (section 17, with fault injection) and the Companion's tests; **not flashed, and nobody has heard it**: how FM sounds through it is the open question, and the Companion's filters are to be tuned after the user's first listen. The Companion's `docs/development.md`, 4.7, has the agreement with the PC. Released in v1.3, which is the name the Companion (1.9 onward, not yet published) gives for it. The user ran the Listen build (20261206 1801) with the Companion's Listen on; what they make of the sound has not been recorded.

---

## 2. Workspace map

Paths in this document are relative to the repository root, and commands that begin `cd md9600` start from there.

| Path | What it is | Edit? |
|---|---|---|
| [md9600/MD9600_firmware/](../md9600/MD9600_firmware/) | **The firmware source you work on** | Yes |
| [md9600/Makefile](../md9600/Makefile) | The build. Replaces the STM32CubeIDE project | Yes |
| [md9600/hosttest/](../md9600/hosttest/) | PC-side test: real firmware files compiled for the PC against stand-in headers | Yes |
| [md9600/usermanual/](../md9600/usermanual/) | Text of the on-radio manual and its generator | Yes |
| `companion/` | **A git repository of its own**, <https://github.com/kkendall99/OpenGD77-Companion>, cloned here; this repository's `.gitignore` leaves it out. The OpenGD77 Companion for Windows, in C#: `core/` (no Windows types), `app/` (the window; builds the `.exe`), `test/` (runs the core against the firmware through `radiosim`), `preview/` (the window with a pretend radio, run here to save a picture of every page). [the Companion's development.md](https://github.com/kkendall99/OpenGD77-Companion/blob/main/docs/development.md) section 7 | Yes |
| `md9600/build/HW_V1`, `V2`, `V4`, `V5` | Build output. The `.bin` in each is what gets flashed | Generated |
| `md9600/hosttest/build/`, `companion/*/bin/`, `companion/*/obj/`, `companion/preview/fonts/`, `companion/preview/shots*/` | Build output of the PC test, `radiosim` and the companion; the preview's fetched fonts and its pictures | Generated |
| [docs/](.) | These documents | Keep current |
| [README.md](../README.md), [CREDITS.md](../CREDITS.md), [CHANGELOG.md](../CHANGELOG.md) | What the public reads first | Keep current |
| [scripts/fetch-toolchain.sh](../scripts/fetch-toolchain.sh) | Downloads the compiler into `toolchain/` | Rarely |

The folders below are **not in the repository** (`.gitignore` lists them). They sit beside the others in the maintainer's working copy. Only the compiler is needed to build; the rest is reference material for porting (section 7).

| Path | What it is | Where it comes from |
|---|---|---|
| `toolchain/` | Arm GNU Toolchain 14.3. Nothing else needs installing | `scripts/fetch-toolchain.sh` |
| `dist/` | Staged releases, and the images of builds already confirmed on a radio | `make release` (3.7) |
| `opengd77/MDUV380_firmware/` | TA8BMO's handheld source, v1.2. **Where ported features come from.** Never edit | The `opengd77/` folder of <https://github.com/TA8BMO/OpenGD77-TA8BMO>, tag `v1.2` |
| `upstream/MDUV380_20240908/` | Untouched stock handheld source, to diff TA8BMO's tree against. Never edit | `OpenGD77_MDUV380_DM1701_20240908.zip` from the downloads at <https://www.opengd77.com> |
| `upstream/MD9600_20240908/` | Untouched stock MD-9600 source | The same files as the tag `opengd77-20240908`: use the tag |
| `upstream/official_bin_20240908/` | Official OpenGD77 images, for recovery | <https://www.opengd77.com> |
| `docs/TA8BMO-README.md`, `docs/screenshots/` | TA8BMO's README and his screenshots of the handheld edition: what a ported feature should look like | The same repository of his |
| `original/` | A 2022 GD-77 mirror for a different processor. Irrelevant | Ignore |

Inside the firmware folder, application code is under `application/source/` and `application/include/`:

| Folder | Contents |
|---|---|
| `user_interface/` | One file per screen (`menu*.c`, `ui*.c`), the menu system, languages |
| `functions/` | Radio logic: `trx.c`, `codeplug.c`, `settings.c`, `sound.c`, the decoders, the audio hub |
| `interfaces/` | Processor peripherals: ADC, I2S, GPIO, the new `rxAudioAdc.c` |
| `hardware/` | Chips: display (`ST7567`), HR-C6000, SPI flash, EEPROM emulation |
| `io/` | Keys, buttons, rotary encoder |
| `Core/` (one level up) | CubeMX start-up code, `main.c`, pin definitions in `Core/Inc/main.h` |

---

## 3. The working loop

Every change goes through the same six steps. The expensive one is the last: only the user can flash and look at the radio, so **each image handed over must either work or show on screen why it does not.**

### 3.1 Before a change

Start from a clean tree (`git status`), and do anything large on a branch. A commit is the undo.

To see everything the project has changed in the stock firmware, or in one file of it:

```
git diff --stat opengd77-20240908 -- md9600/MD9600_firmware
git diff opengd77-20240908 -- md9600/MD9600_firmware/application/source/applicationMain.c
```

Commits in the maintainer's working copy are made as `KD7YCX` with a GitHub no-reply address, set in that repository's own git configuration. Committing and pushing are the user's decision: do them when asked.

### 3.2 Build and test

```
cd md9600
make hosttest      # PC test. Must end with: ALL PASSED (0 failures)
make HW=5          # one revision (1, 2, 4 or 5). The user's radio is 5
make all-hw        # all four, before handing over
make radiosim      # the firmware's USB link as a PC program, for the companion's tests
make clean
```

A change to the USB link (`aprsKiss.c`, `aprsKissRadio.c`, `usbAudio.c`, `usbd_cdc_if.c`, `usb_com.c`, the transmit path in `aprs.c`) is also tested from the PC's side: `cd companion/test && dotnet run -c Release` must end with `ALL PASSED (0 failures)`. It rebuilds `radiosim` itself.

- Any new `.c` file under `MD9600_firmware/application/source/` is compiled automatically. Headers go under `application/include/` in the matching folder.
- The build must stay at **zero warnings**. Check with `make all-hw 2>&1 | grep -i -E "warning|error"`.
- `make hosttest` prints every simulated screen, several hundred lines. For the verdict only: `make hosttest 2>&1 | tail -3`.
- In an agent's shell the working directory does not reliably persist between commands. Start each command there with a `cd` to the folder's absolute path.

### 3.3 Check the budget

Two limits decide whether a build is usable. Check both after any change that adds code or static data.

```
cd md9600
../toolchain/arm-gnu-toolchain-14.3.rel1-x86_64-arm-none-eabi/bin/arm-none-eabi-objdump -h build/HW_V5/MD9600_firmware.elf | grep codec_bin_section_1
../toolchain/arm-gnu-toolchain-14.3.rel1-x86_64-arm-none-eabi/bin/arm-none-eabi-nm build/HW_V5/MD9600_firmware.elf | grep -E " (end|_estack)$"
```

| Budget | How to read it | Now |
|---|---|---|
| Code space | `0x0807537C` minus the address of `.codec_bin_section_1` (fourth column). The linker fails the build at zero | **44,644 bytes free on V4, now the fullest (44,724 on V5), with the squelch's hold through voice peaks** (11 December 2026); 45,372 bytes free on V4 (45,452 on V5) with the DCS proof in the tone scan (11 December 2026); 46,316 bytes free on V4 (46,380 on V5) with the band scan (10 December 2026; 48,940 on V5 before it, with Channel Watch). Older figures: 55,916 bytes free on V5, the fullest, with PTT from the Companion (about 2.7 KB, its report and the test page's carriers included) and the FM TX Test page (about 5.2 KB, a test page to be taken out before a release) (65,084 with the codec fix and the freeze diagnostics, 65,988 with the radio's sound for the Companion, 67,180 before it, at v1.2, with the USB link, its zone and channel commands, its lights and meter, its scan requests and its requests that set the radio; 67,212 before the manual named the OpenGD77 Companion, 69,164 before those requests, 70,460 before the scan requests, 71,268 before the lights and meter, 73,636 with the link alone, 78,708 at v1.1, 87,932 at v1.0) |
| Main RAM | `_estack` minus `end`. This gap is the main stack, which interrupts also use. Real stack use has never been measured; treat 4 KB as the floor until it is | **4,980 bytes free with the squelch's hold through voice peaks** (11 December 2026); 5,020 bytes free with the band scan (10 December 2026; 5,084 before it). Older figures: 4,916 bytes free with PTT from the Companion (about 390 bytes, its 4 KB ring being in CCM RAM) and the FM TX Test page (about 1 KB) (6,028 with the codec fix and the freeze diagnostics, 6,052 with the radio's sound for the Companion: its queue of four frames is 648 bytes; 6,716 before it, at v1.2, with the USB link, its zone and channel commands, its lights and meter, its scan requests and its requests that set the radio; the same before those, 6,724 before the scan requests, 6,756 before the lights and meter, 6,804 with the link alone, 7,764 at v1.1, 8,004 at v1.0) |

The `.bin` is 769,804 bytes whatever the code size, because the codec sits at a fixed address and code grows into the gap below it. File size tells you nothing about the code.

**It does grow with initialised data.** Variables that start as anything but zero (`static int x = 1;`, `static const char *p = "";`) are stored in the image *after* the codec area, and every byte of them makes the `.bin` longer. Three such variables made it 769,812 during the message-sending work. Nothing is known to depend on the size, but every image flashed so far has been 769,804 bytes and there is no reason to find out: **start new variables at zero** and let the code give them their value (see `sendMsgCount` in `menuAPRSSend.c`). If the size printed by the build changes, that is why.

### 3.4 Check the image

```
cd md9600
python3 -c "b=open('build/HW_V5/MD9600_firmware_V5HW.bin','rb').read(); print(len(b), b[:4].hex(), all(x==0xFF for x in b[0x6937C:0xB1F2C]))"
```

Expected: `769804 fcff0120 True` (size, initial stack pointer, codec area empty for the loader to fill).

When a change adds something the user will look for by name (a menu entry, a label), **confirm it in the `.bin`, not only in the source.** Addresses in the image are file offset + `0x0800C000`. Example from the last round: the main-menu table was read back from the image (`nm` gives the address of `menuDataMainMenu`; it holds a count and a pointer to pairs of string number and screen number).

### 3.5 Make the build identifiable

Menu > Firmware info says which build is running, and **the user checks the build date there to confirm a flash took.**

| On the radio | Comes from |
|---|---|
| Build date and time | The moment `menuFirmwareInfoScreen.c` was compiled |
| `[ xxxxxxx D ]` | `GITVERSION` in the Makefile: the commit the image was built from. The last character is `+` when files under `md9600/` differ from that commit. `D` means the DMR codec is present, `F` that the radio was flashed FM-only |
| `KD7YCX Edition v1.1`, one page down, on the first credits page | `EDITION_VERSION` in the Makefile |

The Makefile recompiles that file whenever the commit or the version changes, so a build from a new commit always carries a new date. Two builds from the same state of the tree do not. While iterating on uncommitted changes, force it before the build that is handed over:

```
touch MD9600_firmware/application/source/user_interface/menuFirmwareInfoScreen.c && make all-hw
```

Then tell the user the date to expect (`YYYYMMDDHHMMSS`, local time of the build; quoting it to the minute is enough) and the seven characters.

### 3.6 Hand over

The user flashes from a different machine (this PC has no `pyusb`):

```
python3 md9600/MD9600_firmware/tools/opengd77_stm32_firmware_loader.py -m MD-9600 -s "MD9600-CSV(2571V5)-V26.45.bin" -f md9600/build/HW_V5/MD9600_firmware_V5HW.bin
```

The `-s` file is TYT's official firmware, which the user has; the loader takes the DMR voice codec from it. The bootloader is never overwritten, so a bad image is recovered by flashing a good one. Details in [HAL.md](HAL.md) section 17.

Tell the user, in this order: which file to flash and the build date to expect; what is new and where to find it on the radio; what is deliberately not included; what could not be verified without the radio. Then update the documents (section 11).

### 3.7 Publishing a release

A release is a version number, a tag, and four images that anyone can trace back to their source.

**Images are published zipped, one image to a zip, and in no other form.** The firmware loader in the OpenGD77 CPS lists zip files, not `.bin` files, and opens the zip itself; official OpenGD77 firmware comes the same way. Many of the people who will download this are not at ease with a computer and will not unpack, rename or choose between files inside an archive. Never attach a loose `.bin`, and never put more than one image in a zip.

1. Raise `EDITION_VERSION` in the Makefile, add the version to [CHANGELOG.md](../CHANGELOG.md), update the README where it names the version, and commit.
2. `cd md9600 && make release`. It refuses to run with uncommitted changes, runs the PC test, builds all four revisions from clean, and stages them in `dist/OpenGD77-MD9600-KD7YCX-v<version>/`: one zip for each revision holding that revision's `.bin`, with `SHA256SUMS` of the zips, the licence and the credits. It needs `zip`. It will not overwrite a release that is already staged.
3. **The user flashes the V5 zip from that folder and confirms it on the radio.** Nothing is published before that. The CPS loader takes the zip as it is; the Python loader of 3.6 needs the `.bin` unpacked from it.
4. Tag the commit the images were built from (`git tag -a v<version>`), push the branch and the tag, and attach everything in the staged folder to a GitHub release of that tag: the four zips, `SHA256SUMS`, `license.txt` and `CREDITS.md`. The licence requires its text to travel with a binary, which is why `license.txt` is among the files.

File names carry the version and the hardware revision: `OpenGD77-MD9600-KD7YCX-v1.1-HW_V5.zip`, holding `OpenGD77-MD9600-KD7YCX-v1.1-HW_V5.bin`. Version numbers are `major.minor`. Each changelog entry states the OpenGD77 release and the TA8BMO edition the version is built on, so the number alone identifies the lineage.

---

## 4. Limits that shape every design

The full list is [HAL.md](HAL.md) section 18. These are the ones that decided designs so far.

| Limit | Consequence |
|---|---|
| **About 8 KB of main RAM left** | No large static buffers. Each new entry in the menu tables costs RAM, which is why Logs and Radio Setup are each *one* screen with several pages inside. The 64 KB of CCM RAM is completely unused and is the place to get memory if a feature needs it; that means adding a linker section, see [HAL.md](HAL.md) section 3 |
| **79 KB of code space left** | Enough for several features. The on-radio manual is 19 KB of what is used; APRS message sending cost 9 KB, its three manual topics included |
| **`.ccmram` variables are not in CCM RAM and are not cleared** | On this radio they land in main RAM and hold noise at power-on. Code that uses them must initialise itself: see the marker scheme at the top of `menuChannelZone.c`. `.ccmnoload` (added to the linker script) is the same, for large decoder state |
| **Audio decoders run in interrupt context** | See recipe 5.5. No flash writes, no display, no HR-C6000 access from there |
| **Single-precision FPU only** | Use `float`, `sinf`, `1.0f`. A `double` anywhere in a hot path is done in software and pulls in library code |
| **`snprintf` has no `%f`** | The build uses newlib-nano without float formatting. Format with integers (`"%d.%d"`), as the APRS screen does |
| **No watchdog** | A loop that never ends hangs the radio until the supply is pulled. Everything called from the main loop must return quickly |
| **`SPI0…` calls to the HR-C6000 can fail silently** | Another task may hold the link. Check the return value and retry on a later pass |
| **`soundStartDMA()` hangs if the HR-C6000 is not clocking I2S** | Probe the clock first, as `tapI2SClockIsRunning()` in `fmAudioTap.c` does |
| **The codeplug is the user's data** | Anything that writes it must be deliberate, confirmed on screen, and block PTT while it works (see `UI_CHANNEL_ZONE` in `applicationMain.c`). Tell the user to save the codeplug with the CPS first |
| **The front panel has no digits** | Typing needs the keypad microphone. Design screens so that browsing works from the front panel alone |
| **The main loop acts on keys before and after a screen sees them** | Back held leaves every menu and never arrives (microphone A held does arrive, as Back). After the screen returns, the main loop plays the key beep, which replaces a beep the screen has just started. `keyboardReset()`, which also switches `keypadAlphaEnable` off, runs at every menu push and pop and on every pass while an APRS packet goes out on a channel that has an APRS configuration. Recipes 5.4 and 5.8 |
| **A beep is SPI traffic to the HR-C6000** | The beep task writes samples to the chip over the same link the APRS transmit interrupt sets each bit's tone through. No beep, of any kind, while `aprsTxProgress` is not `APRS_TX_IDLE` |
| **Radio font is ASCII** | Keep every on-screen string to characters 32 to 126. `english.h` must not be saved as UTF-8 |

### Workarounds already in the tree: do not undo them

| Where | What | Why |
|---|---|---|
| `dmr_codec/codec_interface.c`, `codec.h` | Calls into the codec blob load the address into R12 and use `BLX R12` | The stock `BL <address>` does not link with GCC 14 |
| `dmr_codec/codec_interface.c`, `codec.c` | The codec's arguments are asm operands with the call's clobbers declared; its work buffers are 8-byte aligned | The stock register variables were dropped by GCC 14 and the buffers fell on odd addresses: every DMR call crashed the radio (6 December 2026) |
| `Makefile` | Generates the 297,904-byte all-0xFF codec placeholder; adds `-I…/Core` for `codec_bin.S` | Replaces CubeIDE's post-build `codec_cleaner` step |
| `STM32F405VGTX_FLASH.ld` | `.ccmnoload` section in main RAM | Decoder state that must not cost flash |
| `uiLanguage.h`, `english.h`, `uiLocalisation.c` | Five strings appended at the very end, one of them (`games`) unused | Keeps the new labels at the same string numbers as on the handheld (275 to 278) and keeps existing `.gla` language files working |
| `menuSystem.c` | `_Static_assert`s on table length and string numbers | A mismatch is otherwise silent: the menu just shows the wrong label or opens the wrong screen |
| `fmAudioTap.c` | Two audio routes with automatic choice | The handheld's route alone decoded nothing on this radio |
| `fmAudioTap.c`, `tapAdcBlock()` | DC removal and ×16 scaling of ADC samples | The decoders were written for 16-bit codec audio |
| `fiveToneDecode.c`, `FT_ENERGY_SHARE` | A tone must hold 10% of the block's energy | Stops a strong Morse tone being taken for 5-Tone; makes detection independent of level |
| `morseDecode.c`, stand-down branch of `cwEndBlock()` | Filters cleared while standing down | Without it Morse goes deaf for seconds after any 5-Tone or DTMF tone. This bug is also in the handheld source |
| `applicationMain.c` | Force and codec-input settings reset when the Logs screen is not showing | They are diagnostics and must not outlive the page |
| `fmAudioTap.c`, `tapRestoreCodecReg()` | The codec register is not put back while the radio transmits or is in DMR | Going to transmit writes that register itself (`HRC6000SetFMTx()`: microphone on). Putting the receive value back on the next pass switched the microphone off for the whole over: a fault in v1.0, whenever PTT was pressed with the squelch open and the codec route capturing |
| `aprs.c`, `aprsSendInfoField()` | Calls `fmAudioTapRelease()` before keying | The capture must hand the codec back before the radio is keyed, not on its next pass: the settling delay blocks the main loop in between |
| `menuAPRSSend.c`, `aprsSendPageHandle()` | Sets `keypadAlphaEnable` on every pass; takes the key out of the event when it has beeped or keyed the radio | See the main-loop limit in section 4 |

---

## 5. Recipes

Each names a file to copy the pattern from. Copying a working pattern is much cheaper than reading the framework.

### 5.1 Add a screen and a main-menu entry

Files: `application/include/user_interface/menuSystem.h`, `application/source/user_interface/menuSystem.c`. Simplest model: `menuUserManual.c` (236 lines).

1. Add an identifier to `enum MENU_SCREENS` in `menuSystem.h`, **at the end, just before `NUM_MENU_ENTRIES`**. (Screens below the "quickkey" comment line cannot be quick-key targets; that is fine.)
2. Declare `menuStatus_t menuMyScreen(uiEvent_t *ev, bool isFirstRun);` in `menuSystem.h`.
3. In `menuSystem.c` add `NULL,` at the same position in the `.data = { … }` initialiser, and `{ menuMyScreen, NULL, NULL, 0 },` at the same position in `menuFunctions[]`. **Three lists, same order.** A `_Static_assert` catches a wrong count but not a wrong order.
4. For a main-menu row, add `{ stringNumber, UI_MY_SCREEN },` to `mainMenuItems[]`. The label is a string *number* in the language table (recipe 5.2).
5. Write the screen. The skeleton:

```c
menuStatus_t menuMyScreen(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		keypadAlphaEnable = false;            // true only where text is typed
		menuDataGlobal.numItems = MY_ROWS;    // for a list
		menuDataGlobal.currentItemIndex = 0;
		myDraw();
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}
	if (ev->hasEvent == false) { return MENU_STATUS_SUCCESS; }   // or do timed repaints here, using ev->time (ms)
	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW)) { myDraw(); return MENU_STATUS_SUCCESS; }
	// keys: recipe 5.4
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED)) { menuSystemPopPreviousMenu(); }
	return MENU_STATUS_SUCCESS;
}
```

**If the feature has several pages, keep them inside one screen function with a mode variable** (`menuLogs.c`: hub, APRS, call list, call detail, Morse, two confirm pages). Do not add a table entry per page.

### 5.2 Add a label to the language table

Only needed for text shown by the generic menu lists (main menu, Contacts, Options). Text drawn by your own screen can be a plain English literal, and so far always is.

1. Append the field **at the very end** of `stringsTable_t` in `application/include/user_interface/languages/uiLanguage.h`. Never insert in the middle. Do not change `LANGUAGE_TAG_VERSION`.
2. Give it a value at the end of `english.h` (16 characters at most).
3. Give it the same value in the `userLanguage` initialiser in `uiLocalisation.c`, so a language file merged at flash time leaves it in English.
4. Its string number is its position in the struct counting `LANGUAGE_NAME` as 0. The next free number is **279**. Add a `_Static_assert(MENU_STRING_INDEX(field) == 279, …)` beside the existing ones in `menuSystem.c`.

### 5.3 Draw on the display

128 × 64 pixels, one colour. Draw into the buffer, then `displayRender()`. Theme and colour calls compile to nothing here.

| Font | Cell | Fits | Used for |
|---|---|---|---|
| `FONT_SIZE_1` | 6 × 8 | 21 characters, 8 lines | Dense text, detail pages |
| `FONT_SIZE_2` | 8 × 8 | 16 characters | Titles |
| `FONT_SIZE_3` | 8 × 16 | 16 characters, 3 rows under a title | Menu rows |

Two layouts cover everything built so far:

- **List menu:** `menuDisplayTitle("TITLE")` (text at y=3, rule at y=13), then three rows at y = 16, 32, 48 with the selected row in the middle. Loop `i` from `MENU_START_ITERATION_VALUE` to `MENU_END_ITERATION_VALUE`, get the item with `menuGetMenuOffset(count, i)`, draw with `menuDisplayEntry(i, mNum, text, -1, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG)`. **Row text must be 16 characters or fewer**; it is copied into a 17-byte buffer. Copy `umDrawList()` from `menuUserManual.c`.
- **Text page:** small-font lines with `displayPrintAt(x, y, text, FONT_SIZE_1)`. Six lines at y = 16 + 8k under a normal title, or six at y = 11 + 9k under a one-line inverse header (the APRS pages). Truncate to 21 characters before printing; `aprsDrawLine()` in `menuAPRSLog.c` does.

Other calls: `displayClearBuf()`, `displayPrintCentered(y, text, font)`, `displayPrintCore(x, y, text, font, TEXT_ALIGN_LEFT, inverted)`, `displayFillRect`, `displayDrawRect`, `displayDrawFastHLine`, `displayDrawFastVLine`. `displayLightTrigger(false)` wakes the backlight.

### 5.4 Read keys

What a menu screen receives on this radio:

| Physical control | Arrives as | Test with |
|---|---|---|
| Front Up / Down | `KEY_FRONT_UP` / `KEY_FRONT_DOWN` | `KEYCHECK_PRESS` (repeats while held) |
| Microphone Up / Down | `KEY_UP` / `KEY_DOWN` | `KEYCHECK_PRESS` |
| Channel knob; microphone B / C | `KEY_ROTARY_INCREMENT` / `_DECREMENT`; `KEY_RIGHT` / `KEY_LEFT` | `KEYCHECK_PRESS` |
| Ent; microphone green | `KEY_GREEN` | `KEYCHECK_SHORTUP`; held: `KEYCHECK_LONGDOWN` |
| Back; microphone A | `KEY_RED` | `KEYCHECK_SHORTUP` |
| P4; microphone `*` | `KEY_STAR` | `KEYCHECK_SHORTUP` |
| Microphone `#`, digits | `KEY_HASH`, `'0'`–`'9'` | `KEYCHECK_SHORTUP`, `KEYCHECK_SHORTUP_NUMBER` |
| P1; microphone D | No key: the button `BUTTON_SK2_SHORT_UP` | `BUTTONCHECK_SHORTUP(ev, BUTTON_SK2)`, before the test for `KEY_EVENT` |

Always accept both variants of a direction. The four lines every screen here starts with:

```c
bool down  = (KEYCHECK_PRESS(ev->keys, KEY_DOWN)  || KEYCHECK_PRESS(ev->keys, KEY_FRONT_DOWN));
bool up    = (KEYCHECK_PRESS(ev->keys, KEY_UP)    || KEYCHECK_PRESS(ev->keys, KEY_FRONT_UP));
bool right = (KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_ROTARY_INCREMENT));
bool left  = (KEYCHECK_PRESS(ev->keys, KEY_LEFT)  || KEYCHECK_PRESS(ev->keys, KEY_ROTARY_DECREMENT));
```

- The release after a long press is not a short-up, so "Ent" and "Ent held" can mean different things on one page.
- To act once on a held key: `KEYCHECK_LONGDOWN(…) && (KEYCHECK_LONGDOWN_REPEAT(…) == false)`.
- Letters: set `keypadAlphaEnable = true` on the row that takes text and the microphone digits cycle through letters as on a phone. Model: the name fields in `menuChannelZone.c`, and for free text `menuAPRSSend.c`. With the letters on, a digit key arrives three ways: the character it has reached with `KEY_MOD_PREVIEW` on every press (show it, do not take it), the same character with `KEY_MOD_PRESS` alone when it is final (a second after the last press, or at once when another key goes down), and the key itself with `KEY_MOD_UP` on release (ignore it). `*` is one of the letter keys. `#` is not, so pressing it takes the waiting letter at once.
- `keypadAlphaEnable` does not stay on by itself (section 4). A screen that needs it sets it on every pass.
- **Back held never reaches a screen**: the main loop takes it, in every menu, to go straight to the channel screen. A on the microphone, held, does arrive, as a long Back. Do not put a function on "Back held" that the front panel is meant to reach.
- A function that only the microphone can reach (`#`, digits) needs a front-panel alternative. So far: "Ent held" for delete-all and for the APRS diagnostics. P4 is the same key as `*`: the message pages.

### 5.5 Use the receiver's audio (add a decoder)

All receive audio comes through the hub, `application/source/functions/fmAudioTap.c`. It runs the two capture routes, picks one, and hands **160 samples of signed 16-bit audio at 8,000 samples a second, every 20 ms**, to each decoder in `tapDeliver()`.

1. Write `void myDecodeAudioSamples(const int16_t *samples, int count)` and add the call at the end of `tapDeliver()`, beside the other four.
2. **That function runs inside a DMA interrupt.** It may do arithmetic and write to its own state. It may not write flash or EEPROM, draw, beep, touch the HR-C6000, or take long: four decoders already share the 20 ms.
3. Leave results in a "pending" variable and pick them up in `void myDecodeTick(bool hasSignal)`, called from the main loop beside the other tick functions in `applicationMain.c` (search for `fmAudioTapTick`). Logging, beeping and screen updates happen there. Model: `aprsPending` / `aprsDecodeTick()` in `aprsDecode.c`.
4. When the decoder is *certain* it decoded something (a checksum passed, a complete code), call `fmAudioTapNoteDecode()` from the tick. That is how the hub learns which audio route works.
5. Do not assume a signal level. Levels on this radio were never measured and differ between the two routes. Compare against the block's own energy, not against a constant; see `FT_ENERGY_SHARE` in `fiveToneDecode.c`.
6. Capture runs only on FM, with the squelch open, when not transmitting. Session start and end hooks are `tapSessionBegin()` and `tapSessionEnd()`.
7. Which of the two routes carries the audio on the user's radio has not been written down yet. The `Src` line of the diagnostics page shows it; record the answer in [HAL.md](HAL.md) section 14 when it is known.

**The PC's sound is taken at the same place** (since link version 6): the last call in `tapDeliver()` hands the block to `usbAudioPutSamples()` while the radio's speaker is on for the receiver, and `usbAudio.c` keeps it for the main loop to send to a Companion that asked. Its rules are the ones above: arithmetic and its own state only, in the interrupt.

To capture some *other* analogue signal, `application/source/interfaces/rxAudioAdc.c` (214 lines) is the model: a timer triggers the ADC, DMA collects blocks, an interrupt hands over each half buffer. Check [HAL.md](HAL.md) section 11 for which timers and DMA streams are still free.

### 5.6 Keep data across power-off

The radio's "EEPROM" is emulated in SPI flash: `EEPROM_Read(address, buf, size)` and `EEPROM_Write(address, buf, size)`, both returning `bool`.

| Address | Used by |
|---|---|
| `0x604B` | Settings (`nonVolatileSettings`) |
| `0x6400`–`0x651F` | Morse log (`morseDecode.c`) |
| `0x6600`–`0x69FF` | Call log, 32 records of 32 bytes (`callLog.c`) |
| `0x6A00` | Call log "cleared" marker |
| `0x7500` onward | Codeplug. Do not use |

- For new data: `0x6A10` up to `0x74FF`. No address in that range appears anywhere in the source, and the CPS's codeplug area starts at `0x7500`. Start each block with a magic number and a version, and treat a mismatch as "empty": the area is `0xFF` or stale on a radio that has never run the feature. Model: `cwStoreLoad()` in `morseDecode.c`.
- Everything from `0x6000` to `0x6FFF` shares one 4 KB flash sector with the settings, and a write rewrites the whole sector. Keep writes rare.
- Flash wears. Write when something changes, never on a timer.
- A single small value can go in a spare settings field. `nonVolatileSettings.UNUSED_1` holds the 5-Tone standard as `0xA500 + index` (the mark tells a real value from leftovers); `UNUSED_2` holds Channel Watch's channel and whether it is on (`channelWatch.c`: a mark in the top five bits). No spare field is left. Use `settingsSet()` so it is saved.
- Never write from interrupt context.

### 5.7 Add a row to an existing options screen

Model: the 5-Tone row in `menuGeneralOptions.c` (search for `GENERAL_OPTIONS_FIVE_TONE_STANDARD`). Add the enum value **last**, so no existing row or quick-key moves, then handle it in each `switch` that lists the rows: the draw, the left/right change, and the save.

### 5.8 Beep, and wake the display

`soundSetMelody(MELODY_ACK_BEEP)` from the main loop. Beeps are played by the HR-C6000 and do not interfere with audio capture. **Never print or grep `sound.c` without line limits: line 59 is a 12,900-character table.**

Two things about a beep started while a key is being handled:

- After the screen returns, the main loop plays the key beep for the same event (`keyBeepHandler()` in `applicationMain.c`, on a release and on a long press), and that replaces yours. The three "log cleared" beeps of v1.0 were never heard for this reason. Take the key out of the event when you beep (`ev->keys.key = 0; ev->keys.event = 0;`): the main loop beeps only for an event that still has its key. `logConfirmBeep()` in `menuLogs.c` and `sendBeep()` in `menuAPRSSend.c` are the models.
- The beep task sends samples to the HR-C6000 over SPI. **Never let anything beep while an APRS packet is going out** (section 4): take the key out of every event that arrives then, as `aprsSendPageHandle()` does.

### 5.9 Change the on-radio manual

Edit [md9600/usermanual/manual_en.txt](../md9600/usermanual/manual_en.txt), then:

```
cd md9600 && python3 usermanual/gen_user_manual.py && make HW=5
```

Format: `@@ Topic` starts a topic (16 characters at most), `[HEADING]` a sub-heading (20 at most), `- item` a list item. ASCII only; the script wraps to 20 characters and stops on anything it cannot show. **When a feature changes what the user sees, update the manual in the same change**, and check every claim in it against the code.

### 5.10 Find out something only the radio can tell you

No schematic exists and nobody here can probe the board. When a design depends on an unknown (is there a signal on this pin, at what level, does this chip clock in this mode):

1. **Build both alternatives** if that is affordable, and let the firmware choose at run time.
2. **Put the measurement on a screen.** The diagnostics page (`aprsDrawDiag()` in `menuAPRSLog.c`) already shows levels on both audio routes, the DC level of the ADC pin, the I2S clock state and decoder counters. Add a line there.
3. Give the user one thing to look at and say what each outcome means.

This is how the audio problem was solved in one flash instead of several.

### 5.11 Transmit an APRS frame

`bool aprsSendInfoField(const char *info)` in `functions/aprs.c` sends any APRS information field (everything after the header) on the channel the radio is on, with the beacon's encoder and transmitter. A message is `":ADDRESSEE:text{id"`, the addressee padded with spaces to exactly nine characters.

- It refuses rather than transmit when the radio must not: DMR channel, receive-only or out-of-band channel, scanning, already transmitting, no callsign, and "too long" when the packet would not fit the encoder (it is encoded before keying, and the encoder now says when it dropped a bit). `aprsSendInfoFieldRefusal()` gives a short reason for the screen. **Show it**: nobody can see into the radio.
- It waits up to two seconds for the channel to be clear, as the beacon does, and blocks the main loop while it waits. Draw "Sending..." before the call.
- It returns with the radio keyed and the packet going out under interrupt (TIM6, one bit per interrupt). The main loop's `aprsBeaconingTick()` unkeys when it has gone. Watch `aprsTxProgress` come back to `APRS_TX_IDLE`; do nothing to the radio yourself.
- Until then: no beeps (5.8) and no keys acted on.
- SSID and path come from the channel's APRS configuration, else the first configuration in the codeplug, else no SSID and WIDE1-1,WIDE2-1.

Model: `sendNow()` and `sendWatchTransmit()` in `menuAPRSSend.c`. The same interrupt-and-tone-generator method would carry any other tone signalling (5-Tone, Morse) onto the air.

**Without blocking**, as the USB link does: `aprsSendRawFrame(part1, len1, part2, len2)` sends a whole frame (addresses, control, protocol, information) and returns at once, keyed or refused; `aprsSendInfoFieldRefusal()` says why. Wait for a clear channel yourself first, from the main loop, with `aprsRadioIsBusy()` and `aprsChannelIsBusy()`; `aprsSendCheck()` gives the other refusals beforehand. `aprsGetSender()` gives the callsign, SSID and path a message from the radio would carry. Model: the transmit states in `aprsKissTick()`.

---

## 6. The PC test

`make hosttest` builds [md9600/hosttest/test_aprs.c](../md9600/hosttest/test_aprs.c) (about 4,900 lines) together with **the real firmware source files** named in `HOSTTEST_SRC` in the Makefile, for the PC. Those include the real USB receive path, `usbd_cdc_if.c` and `usb_com.c`, on a stand-in USB stack (`stubs/usbd_cdc.h`, `stubs/usb/usb_com.h`).

How it works:

- `hosttest/stubs/` comes first on the include path, so a header there replaces the firmware header of the same path. Headers not stubbed are the real ones. The stubs declare only what the files under test use.
- `test_aprs.c` implements the hardware behind those stubs: a display that records every call into a 21 × 8 character grid and fails on text past the edge of the glass; an EEPROM array (`simEeprom`); a millisecond clock; both audio routes.
- It generates its own audio: `modPacket()` (AFSK APRS), `genDtmf()`, `genFiveTone()`, `genMorse()`, into a 20-second buffer.
- It has a transmitter as well: while the firmware's bit timer "runs", `simTransmitTick()` calls the real `aprsBitStreamSender()` 1,200 times a second, reads the tone the firmware wrote to the HR-C6000 for each bit, and writes that tone into the audio buffer. Playing the buffer back into the decoder shows what another station would log.
- It imitates what the main loop does around a screen, because a screen cannot see it and two faults hid there: the key beep after every key (`key()` counts the ones that would replace a screen's own beep or sound during a packet), and the keyboard reset during a packet (`simPass()`).

The handles for a new test:

| Call | Does |
|---|---|
| `simPass(hasSignal)` | One millisecond of the main loop; delivers an audio block on each running route every 20 ms |
| `playAll()` | Plays the audio buffer as one squelch opening, with silence before and after |
| `simCodecFeed`, `simAdcFeed` = `FEED_AUDIO` / `FEED_SILENT` / `FEED_NOISE`; `simAdcBias` | What each route carries |
| `key(k, event)` | A key event into the screen under test. `event` is `SHORT_PRESS`, `ARROW` (a repeating press) or `HELD` |
| `press(k)`, `hold(k)`, `typeText("…")`, `typeDigits("…")` | Keys as the keyboard driver really delivers them, multi-tap letters included: a model of `io/keyboard.c`. `kbTimeout()` is the second's wait that takes a letter |
| `button(BUTTON_SK2_SHORT_UP)` | P1, or D on the microphone |
| `sendKey()`, `finishTransmission()`, `heard()`; `expectOnAir(":ADDRESSEE:text")` | Ent on a message page; the main loop until the radio is back on receive; what a receiver decodes from the recording. The last does all three and checks the text and the message number |
| `expectRefusal("reason")`, `expectNote("text")` | Ent when nothing may be sent: checks nothing was keyed and what the bottom line says |
| `simChannelBusy`, `simBusyChecks`, `simChannelRxOnly`, `simOwnCall`, `simAprsConfig` | The conditions the transmitter looks at |
| `idle(ms)` | Time passing with the screen open |
| `showScreen(title)`, `gridHas(text)` | Print the display; ask whether text is on it |
| `CHECK(condition, "message", …)` | Counts a failure and carries on |
| `usbFromPc(bytes, len, packetSize, …)` | Bytes from the PC, cut into USB packets as the host sends them, through the real `CDC_Receive_FS()` |
| `simPcReading`, `simPcIn`, `simPcInLen` | Whether the PC collects what the radio sends (false: `CDC_Transmit_FS()` answers busy for ever), and what it has collected |
| `pcSay("HELLO v=1")`, `pcAwaitText(ms)`, `pcSendFrame(…)`, `pcTransmit(…)`, `pcAwaitTx(ms)`, `pcAwaitPackets(…)`, `airPacket(…)` | The companion's side of the link, in C: a message, the radio's answer, a frame to send, its `TX` answer, packets reaching the PC, a packet on the air |
| `simTxLog`, `simTxLogLen` | The tone of every bit the radio sent, which `radiosim` decodes |
| `playHeard(speakerOn)`, `playDmrCall()`, `pcSound(from, to)`, `toneShare(…)` | The audio buffer heard on FM with the speaker on or off, or handed over as a DMR call's samples; then the frames of sound among what the PC collected: how many, how many missing by their numbers, of the wrong length or mixed, and the samples decoded (`soundPcm`), for `toneShare()` to say how much of them is a given tone and how strong |
| `settingsUsbMode`, `simMode`, `simChannel` | Hotspot mode, FM or DMR, the channel's frequencies |
| `simCodeplug`, `simZones`, `simZone`, `simChannelNumber`, `simInVfo`, `simMenuOpen`, `simSelects` | A stand-in for `aprsKissRadio.c` (which is not under test): three zones and All Channels, where the radio is, VFO mode, a screen with unfinished work open, and how many channel changes the PC made. Changing channel sets the frequencies the rest of the test uses |

To put another firmware file under test: add it to `HOSTTEST_SRC`, run, and add to the stubs whatever the compiler reports missing. Keep stub behaviour identical to the firmware's where the test depends on it; a stub of `menuGetMenuOffset()` that differed from the real one cost a debugging round.

What it is for: **logic.** It found four real faults before any flash, one of them a bug in the handheld source, and in the message-sending round showed three more, one of them in v1.0 (the microphone switched off by the capture, section 4). Extend it for every new decoder and every screen with state.

After adding a check for a fault, take the fix out once and see the check fail. Two of this round's checks were proved that way; a check that cannot fail is how the microphone fault got through v1.0 (section 10, mistake 11).

What it cannot show: real audio levels, interrupt timing and CPU load, the display's actual look, anything involving the HR-C6000 or the codeplug on a real radio. The Radio Setup screens (`menuChannelZone.c`) and the USB link's view of the codeplug and screens (`aprsKissRadio.c`) are not under test at all. Nor is `sound.c`: the test hands a DMR call's samples to `usbAudio.c` as `sound.c` would.

**`make radiosim`** builds the same files, with [hosttest/radiosim.c](../md9600/hosttest/radiosim.c) in place of the test's `main()`, into a program that the companion's tests drive over standard input and output: bytes from the PC, time passing, a packet on the air, a condition changed; back come the bytes the radio sent and the frames it transmitted. Its protocol is in [the Companion's development.md](https://github.com/kkendall99/OpenGD77-Companion/blob/main/docs/development.md) section 6.

---

## 7. Porting a feature from the TA8BMO handheld

The handheld tree is a modified copy of the stock handheld source, so TA8BMO's work on any feature is the difference between two trees. Both are reference folders that are not in the repository (section 2). From the repository root:

```
STOCK=upstream/MDUV380_20240908/OpenGD77_MDUV380_DM1701_20240908/MDUV380_firmware/application
diff -rq $STOCK opengd77/MDUV380_firmware/application | grep -v languages/         # which files
diff -u  $STOCK/source/user_interface/menuGeneralOptions.c opengd77/MDUV380_firmware/application/source/user_interface/menuGeneralOptions.c
```

Method:

1. Find the feature's files and hunks with the diff above. Files that exist only in the TA8BMO tree are whole new modules; files that differ carry the hooks.
2. For each changed stock file, apply the same hunks to the MD-9600 copy. The two stock trees are close relatives, so most hunks apply with small changes.
3. For each new module, copy it and adapt it using the table below.
4. Compare with the handheld's look: the README and screenshots in [TA8BMO's repository](https://github.com/TA8BMO/OpenGD77-TA8BMO) (local copies, where present, are `docs/TA8BMO-README.md` and `docs/screenshots/`). **The user judges the result against their handheld.**

What changes every time:

| On the handheld | On the MD-9600 |
|---|---|
| 160 × 128 colour display, seven menu rows, 25-character small-font lines | 128 × 64 one colour, three rows of 16, lines of 21. Screens are redrawn, not scaled. Logic is kept |
| Full keypad on the radio | No digits on the front panel; the knob arrives as Left / Right in menus (recipe 5.4) |
| Decoders pull audio from an I2S buffer number (`…AudioBlock(bufNum)`), capture code lives inside `fiveToneDecode.c` | Decoders take samples (`…AudioSamples(samples, count)`) from the hub (recipe 5.5). Drop the capture code |
| `.ccmram` is real CCM RAM | It is main RAM and uninitialised (section 4) |
| Main RAM "full to the byte" | 8 KB free, 64 KB of CCM unused |
| Hooks into the recorder (`voiceRecorderNoteCaller()` and the like) | The recorder is not ported. Replace with `fmAudioTapNoteDecode()` where the meaning is "a real signal was decoded", otherwise remove |
| `uiDataGlobal.displayQSOState = …` after a decode, to repaint channel-screen overlays | The overlays are not ported; those lines were removed from the Morse and DTMF decoders |
| Several built-in languages, Turkish first | English, plus one language merged at flash time. New screen text is English literals |
| Receiver audio is read from the HR-C6000 codec over I2S | That route decoded nothing here; the hub also samples an ADC pin ([HAL.md](HAL.md) section 14). The speaker path is analogue and does not pass through the processor, so **anything that must play audio back needs design work, not a port**: the only existing way out to the speaker is the one voice prompts use |
| String numbers 274 to 278 | Kept identical here on purpose |
| Each composer is a screen of its own in the menu tables | Pages inside the Logs screen (`menuAPRSSend.c`), to save the RAM a table entry costs |
| Defaults for Turkey (the WhatsApp page puts 90 in front of a number) | The rule of the service itself: here, the gateway's (a number without + is a United States number) |
| A transmit function trusts whatever the beacon last set up | Nothing may be assumed set up: `aprsSendInfoField()` loads its own configuration and says on screen why it will not send |

Not yet ported, with where it lives in `opengd77/MDUV380_firmware/application/source/`:

| Feature | Source | What makes it hard here |
|---|---|---|
| RX Recorder (fourth row of Logs) | `functions/voiceRecorder.c`, parts of `sound.c` | Recording can take samples from the hub. Playback has to go out the way voice prompts do ([HAL.md](HAL.md) section 18, trap 17). Storage space and RAM need working out |
| 5-Tone automatic reply, sending 5-Tone and Morse | Reply logic in `functions/fiveToneDecode.c` (search `FiveToneReply`), sending in `user_interface/uiTxScreen.c`, a per-channel flag in `codeplug.c` | The handheld makes the tones with its AT1846S. Here they would come from the HR-C6000's tone generator, set from a timer interrupt, as the APRS transmitter does it (recipe 5.11) |
| Last received code and Morse marker on the channel and VFO screens | `uiChannelMode.c`, `uiVFOMode.c`, `uiUtilities.c` | Screen space on 128 × 64. Otherwise straightforward |
| Acknowledging a received APRS message | Nowhere: the handheld does not do it either. `aprsDecodeGetMessageId()` is there for it, unused | `aprsSendInfoField(":SENDER   :ackNN")` would send one. It has to wait for a clear channel without blocking the main loop, and must not answer an acknowledgement |
| Tone finder | `functions/toneFinder.c` | Not examined |
| Fox hunt | `user_interface/menuRSSIScreen.c`, hooks in `uiChannelMode.c` and `uiVFOMode.c` | Not examined |
| Games, photo, colour themes, Cyrillic | `uiChannelMode.c`, `photoTA8BMO.h`, the display driver | Bound to the colour display. Low value on this screen |

The decoder files already ported were deliberately kept close to TA8BMO's, so his later fixes can be merged by diffing again.

---

## 8. Reading the source without drowning in it

Most of the cost of the first round was reading. What to avoid:

| File | Lines | Advice |
|---|---|---|
| `functions/sound.c` | 626 | **Line 59 is 12,900 characters.** Always `cut -c1-200` |
| `user_interface/uiUtilities.c` | 4,433 | Grep for the function, read 40 lines |
| `user_interface/uiVFOMode.c`, `uiChannelMode.c` | 3,700 each | The channel and VFO screens. Read by line range only |
| `user_interface/menuChannelZone.c` | 3,097 | Radio Setup. Its header comment and mode enum (lines 40 to 130) explain the structure |
| `functions/codeplug.c` | 2,608 | Grep the header `codeplug.h` for the function you need first |
| `functions/aprsDecode.c` | 1,954 | TA8BMO's decoder. Treat as a black box unless decoding itself is the task |
| `languages/uiLanguage.h`, `english.h` | 340 each | Never grep for `LANGUAGE_TEXTS_LENGTH`: it is on every line |

Habits that kept output small: `grep -n … | cut -c1-180 | head -40`; `sed -n 'A,Bp'` for a known range; `diff` against the stock tree to see only what the port changed in a file.

Where to look for something:

| Question | Start at |
|---|---|
| What happens every pass of the main loop | `applicationMain.c`, search for `fmAudioTapTick` |
| How a stock screen does X | The `menu*.c` file of that screen; all follow the skeleton in recipe 5.1 |
| Is the squelch open | `trxCheckAnalogSquelch()` in `trx.c`; its result is `fmHasSignal` in the main loop |
| Pin names and ports | `Core/Inc/main.h` |
| Peripheral set-up at start | `Core/Src/main.c` (`MX_…_Init`), `Core/Src/stm32f4xx_hal_msp.c` |
| Which interrupt handlers exist | `Core/Src/stm32f4xx_it.c`; `rxAudioAdc.c` defines `DMA2_Stream3_IRQHandler` itself |
| Codeplug layout and helpers | `application/include/functions/codeplug.h` |

---

## 9. Working with the user

- The user owns a UV390 handheld running the TA8BMO edition and this MD-9600. **What they see on the handheld is the specification** for anything ported. A narrower scope chosen by the developer and written in a document does not count as agreed.
- They test on the real radio and report what they see. They flash on another machine and confirm the flash by the build date.
- When they report something missing or not working, the next reply should contain the fix, not an explanation of what the build does contain and not a request to look again. Ask for a reading from the radio only when nothing else can answer the question, and make it one specific thing (recipe 5.10).
- Reports: results first and short. Say plainly what is not included and what could not be verified without the radio, in the first report, before they find it.
- Never say something works on the radio until they have said so.
- **The user pays for the time and tokens spent. Match the checking to the size of the change.** A small change (a control, a colour, a layout tweak, a label) gets the change, a build, and at most one preview picture at 100%. No full test runs, no other scales, no reviewer agents, no new tests, no long write-ups. Heavier checking is for firmware, the USB link and releases, and even then say what it will cost and ask first. On 6 December 2026 a volume knob took 55 minutes, nearly all of it checking: "draining my budget running all of the tests that you made up for every single little small request. This needs to stop right now."
- The people who download a release are radio amateurs, many of them elderly and not at ease with a computer. Anything that takes a step out of getting the firmware onto the radio is worth the work, and anything that adds a choice or a step is a cost.

---

## 10. Mistakes already made

So that they are made only once.

1. **Scoping the first build to "APRS only"** when the user expected the handheld's three menus. A whole flash cycle and the user's patience were spent on it.
2. **Answering "nothing changed" with "there is an entry, please look again."** See section 9.
3. **Trusting one unproven audio route.** The handheld's method was ported faithfully and delivered nothing. The fix was to build the alternative as well and show both on screen.
4. **Assuming the handheld's numbers.** Clock speed, RAM layout, ADC timing and signal levels all differ. Check [HAL.md](HAL.md); the first ADC sample-time choice was wrong for this radio's 72 MHz clock.
5. **Fixed thresholds in decoders.** They only held at the level the handheld's codec produces.
6. **A test stub that did not match the firmware function it replaced.**
7. **Unbounded output:** printing a file that holds a 12,900-character line; grepping for a token that is on every line of a header.
8. **Forgetting the build date.** An incremental build does not change it, and then the user cannot tell whether the flash took.
9. **Documents with links relative to the wrong folder.** These documents live in `docs/`; links to source need `../`.
10. **Publishing the images in a form the loader does not show.** v1.0 first went out as loose `.bin` files, which the CPS firmware loader does not list, and then, when the user asked for zips, as one zip of all four images with a README, which is no better. What was wanted was the form OpenGD77 itself uses: one zip per hardware revision with one `.bin` in it (3.7). When a request names a format, find out what consumes it before building.
11. **A test that agreed with a fault.** The capture test of v1.0 expected the codec register to read 09 after PTT, and it did, so the test passed. On the radio, going to transmit writes that register (C9, microphone on) and the capture then wrote 09 over it: microphone off. The simulation had no transmitter, so the test had written the fault down as the expected result. When code shares a register, a pin or a flag with something else, the test has to play the other party too.
12. **Testing a screen without the main loop around it.** The main loop beeps for a key after the screen has handled it, resets the keyboard while a packet goes out, and keeps a held Back for itself. None of that is in the screen's source, and all three would have shown on the radio as faults of the message pages. For a screen that types, beeps or transmits, read what `applicationMain.c` does with its keys, before and after the call into the menu system.
13. **Checking a small change as if it were a release.** The Companion's volume knob got five preview runs at three scales, the full test suite three times, a 15-minute reviewer and edits across four documents: 55 minutes for one control. See section 9.

---

## 11. Before you call a change done

**This list is for firmware, link and release work.** For a small change to the Companion's window, build it and look at one preview picture at 100%. That is all (section 9). For anything heavy on this list, say what it will cost and ask the user first.

- [ ] `make hosttest` ends with `ALL PASSED (0 failures)`, and covers the new logic
- [ ] If the USB link or the transmit path changed: `companion/test` ends with `ALL PASSED (0 failures)` (3.2)
- [ ] If the Companion's window changed a lot: `companion/preview/run.sh` once at 100%, and look at the pictures the change affects (other scales only when sizes or layout changed, and only after asking) ([the Companion's development.md](https://github.com/kkendall99/OpenGD77-Companion/blob/main/docs/development.md) 7.6)
- [ ] `make all-hw` builds all four revisions with zero warnings
- [ ] Code space and RAM checked (3.3); image checked (3.4)
- [ ] Anything the user will look for by name is confirmed present in the V5 `.bin`
- [ ] The final build is from a new commit, or `menuFirmwareInfoScreen.c` was touched first; build date and commit noted
- [ ] On-radio manual updated if behaviour or menus changed, and regenerated
- [ ] [aprs_port.md](aprs_port.md) updated: what was added, how to use it, what is unproven
- [ ] [CHANGELOG.md](../CHANGELOG.md) and the README updated if users will notice the change; [CREDITS.md](../CREDITS.md) if something new was ported
- [ ] [HAL.md](HAL.md) updated if a pin, timer, DMA stream, ADC, storage address or anything else about the hardware was used or learned. Mark what the user has confirmed on the radio and what is still inferred
- [ ] This file updated if a recipe changed, a limit moved (the two budgets in 3.3, the next free string number in 5.2, the free storage range in 5.6), or a new mistake is worth recording
- [ ] Report to the user as in 3.6

## Licence

OpenGD77 and everything derived from it may not be used commercially. Every source file carries the licence header; new files copy it (see the top of `menuLogs.c`). Files derived from TA8BMO's work keep his copyright line, with `Copyright (C) 2026 KD7YCX (MD-9600 port)` under it. Who did what in the project as a whole is in [CREDITS.md](../CREDITS.md).
