# FM transmit audio from the processor

The goal is to send audio from the PC over USB to the radio, and have the radio transmit it on FM. The audio would come from the OpenGD77 Companion: the PC's microphone, or a sound file. This document records what is known, what has been tried, and what is left. It is for working through the possibilities one at a time.

Started 6 December 2026. Revisited the same day: the manuals already on disk, the HR-C7000 manual and OpenRTX's source turned up a second route (section 5, P1) and likely answers to most of section 3.

**Answered on the radio, 7 December 2026: it works.** A 1 kHz square wave as PWM on PC8 (`BEEP_PWM`), with the microphone input off and the C6000's second input on, went out as a very clear tone (P1a, P1b). The FM data area is only a recording buffer: the chip writes the audio it sends and receives there, but takes nothing from it in any setting tried. Section 10 is the way forward.

DMR is not covered here. On DMR the microphone's samples already pass through the processor (they go to the AMBE encoder), so swapping in the PC's samples is ordinary firmware work with no unknowns. Only FM has an open question.

---

## 1. How FM transmit audio travels today

On FM the processor is not on the audio path. The microphone goes into the HR-C6000, and everything after that happens inside the chip:

```
mic -> HR-C6000 codec ADC (8,000 samples a second) -> pre-emphasis -> 2.55 or 3 kHz low-pass filter with limiter
    -> digital FM modulator -> MOD1 / MOD2 DACs ("two-point modulation") -> VCO
```

- The audio is digital from the codec ADC to the modulator. It is plain samples, not compressed the way AMBE is.
- The firmware only sets the chip up for this, in `HRC6000SetFMTx()` (`application/source/hardware/HR-C6000.c`): 0x10=0x80 (FM), 0xE0=0xC9 (codec under the processor's control, Line in 1 = microphone, Line out 2, I2S slave), 0xE4 = microphone gain, 0x45/0x46 = modulation levels from calibration, 0x35 = deviation, 0x34 = filters and pre-emphasis, 0x60=0x80 (start sending).
- Tones also reach the modulator from inside the chip: CTCSS, DCS, DTMF and the APRS AFSK (tone oscillators on page 1). None of them uses audio samples.
- The processor's own DACs are both taken (receiver tuning voltages and power control, HAL.md section 5). But the board has two PWM pins that this firmware leaves idle as plain outputs held low: **PC8 `BEEP_PWM`** and **PC7 `CTC_DCS_PWM`** (`Core/Inc/main.h`). On TYT's handhelds the beep pin is filtered into the C6000's second audio input, which is how OpenRTX sends processor audio to the transmitter (section 8). Where PC8 goes on the MD-9600 board is not known.

## 2. What the datasheet offers

The datasheets are on disk in the GD-77 mirror, `original/OpenGD77-main/docs/data_sheets/` (ignored by git; it comes from the OpenGD77 project's `docs/data_sheets`). The `C6000` folder has eight files. Besides `HR_C6000_translated.pdf` and `HR-C6000 Registers_G4EML.docx`, the most useful is **`HR_C6000_updated_chinese_translated_english.pdf`**: a newer edition of the manual with its own translation, a full register chapter and an appendix on the FM paths (Appendix A). The `C7000` folder has the manual for the **HR-C7000**, the same maker's (Zhejiang Hongrui) next chip, which keeps the C6000's transmit RAM layout. Its `Software Application Manual (Chip User Guide V2)` is in Chinese and documents the FM data area in full (section 3).

**The FM data area.** The manual's Table 5.2, "Space allocation definition of TX side 1.2K RAM", lists two areas of the chip's transmit memory:

| Area | Addresses | Description in the manual |
|---|---|---|
| FM data address 1 | 0x030 to 0x22F | "A total of 512 bytes of data information. You can send voice data for externally written FM or internally send voice data from Codec" |
| FM data address 2 | 0x230 to 0x42F | The same |

"Externally written FM voice data" means data the processor writes into the chip. Two 512-byte halves suggest a ping-pong buffer: the chip sends one half while the processor fills the other. This is the most promising way in, because the chip was designed for it.

**How the processor would write it.** Section 5.2 of the manual:

- The transmit RAM is operation mode 010 ("write the write-end RAM"), which is **page 0x02** in this firmware's `SPI0…` functions. DMR frames are already written there (`SPI0WritePageRegByteArray(0x02, 0x00, ...)` in `HR-C6000.c`).
- Addresses above 0xFF need the extended form: bit 6 of the command byte set, and a 16-bit address. `SPI0WritePageRegByteExtended()` does this for one byte, and the tone oscillators use it. Writing a block would need an array version of it.
- Page 0x03 (mode 011) is "tones or other prompts". That is where the beep task writes its samples (see the next table).

**Other routes the register list mentions:**

| Register (page 4) | Bit | Name in the register list | Why it might matter |
|---|---|---|---|
| 0x06 | 1 | OpenMusic: "play boot sound or call prompts" | This is how beeps are made: the beep task sets this bit and writes 32 bytes of sine samples to page 0x03 about once a millisecond (`sound.c`). Unknown whether the transmitter gets this audio as well as the speaker |
| 0x06 | 2 | CodeCMode: 0 = built-in codec, 1 = external | With an external codec, audio is exchanged over I2S. The processor is already on that I2S link (it is the "vocoder" side) and already sends it samples on DMR |
| 0x06 | 4 | VocoderFrom: 1 = "directly sent to the decoding buffer of the vocoder" (loop-back test) | A test route; possibly a way to bring outside samples in |
| 0x36 | 1 | "Open FM Voice Channel" | The handheld firmware uses this for receive ("FM audio feed-through"). Unknown for transmit |
| 0x60 | other than 7 | Not documented | 0x80 starts the analogue transmitter. The other bits may choose the source |
| 0xE0 | 6 | Line in 1 (microphone) on or off | Must be off for any test, so that the microphone does not mix in. `HRC6000SetMic(false)` does this already, as the APRS sender does |

## 3. What is not known

Answers marked "C7000" come from the HR-C7000 manual (sections 4.6.5.3, 7.2.2 and 11.4). **On 7 December 2026 the read tests R0a and R0b confirmed 2, 3 and 4 on the C6000** (section 6): 16-bit samples, high byte first; each half rewritten every 64 ms, so 32 ms of audio a half at 8,000 samples a second; 0x82 bit 7 for each transmit half, bit 1 for each receive half. Question 1 has no answer: no setting tried made the transmitter take from the RAM.

1. **The switch.** Still not named for the C6000. On the C7000 it is register AUDIO_CONTROL bit 0, `tx_voice_source`: 0 = audio from the codec or vocoder ("ordinary handheld"), 1 = audio the processor wrote into the RAM ("Layer 2 base-station transmit"). The manual says the RAM source is normally used by a repeater to pass on received audio. The C6000 register list has no AUDIO_CONTROL, but register 0x10 has LayerMode (bits 4–3) and ISRepeater (bit 2), and FM currently writes 0x10 = 0x80 (physical layer, not a repeater). Those bits are the first place to look.
2. **The format.** C7000: 16 bits a sample, the lower address holding the high byte. Each 512-byte half holds 256 samples. The C6000's prompt path also uses 16-bit samples (Appendix A1).
3. **The rate.** C7000: each half lasts 32 ms, so 8,000 samples a second.
4. **The signalling.** C6000: register 0x82 bit 7 is listed as "FM mode: sending data request interrupt", and bit 1 as "FM mode: receiving data interrupt". That is almost certainly "refill a half" and "a half is ready to read". It is cleared through 0x83 like the other interrupts.
5. **Where the samples enter.** Still unknown.

**A way to check 2 to 4 without guessing.** On the C7000, during an ordinary FM transmit from the microphone, the chip also copies the codec's samples into the transmit RAM area ("analogue transmit recording is on by default"). During receive it copies the demodulated audio into the matching area of the receive RAM. The C6000's receive RAM table lists the same "FM data address 1 / 2" at 0x030 to 0x42F. Reading those areas shows the format, the rate and the interrupt, with no switch needed. The receive side needs no transmission at all. The receive RAM is read with command 0x82 (page 0x02 read), the transmit RAM with 0x86 (page 0x06 read) (manual table 5.1).

**Bandwidth is not a concern.** The control link already carries the beep samples at about 32 KB a second. PC audio needs 8 to 16 KB a second.

**No OpenGD77 firmware uses the FM data area**: not the MD-9600's, the handheld's, or the GD-77's (searched 6 December 2026).

## 4. How to test

One test image, so that a single flash covers many tries:

- A hidden test screen. Each candidate below is one entry. Choosing one keys the radio on FM, low power, with the microphone off, sets that candidate's registers, and feeds a **1 kHz test tone** the candidate's way for a few seconds. Then it unkeys and puts every register back.
- The user listens on the UV390 on the same frequency. Use the lowest power and a dummy load if there is one; otherwise a clear simplex frequency, and identify.
- For each try, write down: tone heard clearly, tone heard but distorted or broken, only a carrier, or no carrier at all.
- Unkey on any key press, and after 5 seconds in any case.
- Option, if the fixed list runs dry: a few requests on the USB link (read and write a chip register, read and write a block of chip RAM, key for at most 5 seconds) let new tries be run from the PC without another flash. More work up front, so it is worth building only if R0, P1 and R1 leave the question open.

**Success** is a clean, steady 1 kHz tone. Once one candidate gives a tone, the format and rate questions are answered by changing the test signal (a sweep, or a tone at a known sample rate) and listening for the pitch.

## 5. Candidates

Ordered from most to least likely to work, then from easiest to hardest to test. Re-ordered on revisiting: P1, R0 and R1 are new.

| ID | Candidate | What the test does |
|---|---|---|
| R0 | Read-back (no switch, nothing changed) | Not a way in, an observation. (a) FM receive, UV390 transmitting a whistle: read receive RAM 0x030 to 0x42F repeatedly, and log 0x82. (b) Ordinary FM transmit from the microphone into a dummy load or at low power: read transmit RAM 0x030 to 0x42F the same way. If the bytes move with the audio, the format, rate and interrupt are answered (section 3). Best sent to the PC over USB so the samples can be looked at |
| P1 | PWM on the beep pin | Microphone off (0xE0 bit 6), second audio input on (0xE0 bit 1, Mic_p, as OpenRTX does on the MD-UV380). Drive PC8 with the 1 kHz test tone: first a plain 1 kHz square wave, then real PWM from TIM8 channel 3 (TIM3 is the backlight). Needs no undocumented chip setting. Fails if PC8 only reaches the speaker amplifier on this board |
| R1 | FM data area with 0x10 base-station bits | As F1, with 0x10 = 0x84 (repeater), 0x88 (Layer 2) and 0x8C (both), refilling a half on each 0x82 bit 7 interrupt. Data 16-bit, high byte first |
| F1 | FM data area, no switch | Microphone off. Fill page 0x02, 0x030 to 0x42F, with the tone, and keep both halves topped up. Shows whether the chip takes the area without being told to |
| F2 | FM data area with 0x06 bit 2 (external codec) | As F1, with CodeCMode set |
| F3 | FM data area with 0x60 variants | As F1, trying the undocumented bits of 0x60 one at a time alongside 0x80 |
| F4 | FM data area with 0x36 bit 1 | As F1, with "Open FM Voice Channel" set |
| F5 | OpenMusic while transmitting | Microphone off. Set 0x06 bit 1 and feed the tone to page 0x03 exactly as the beep task does. Less likely: Appendix A says the prompt path feeds the codec DAC and is to be closed when the FM path opens |
| F6 | I2S with the external codec | Set 0x06 bit 2 and send the tone over I2S (the DMR playback route, `i2s_Tx_Buffer`). Less likely: see section 8 on voice prompts in FM mode |
| F7 | VocoderFrom loop-back | Set 0x06 bit 4 and feed the tone over I2S. Less likely, as F6 |

## 6. Log

Add a line for every try, including the ones that failed. Never delete a line.

**The test image.** Built 6 December 2026, 23:50, from `4ceca17+` (uncommitted, on `aprs-companion`); V5 only, in `dist/fmtest-20261206-2350/` (zip, `.bin`, `.elf`). On the radio: **Menu > Logs > FM TX Test**, one row per candidate, IDs as in section 5 (F1 is "RAM plain"; R1a to R1c are 0x10 = 0x84, 0x88, 0x8C). Code: `application/source/user_interface/menuFmTxTest.c`; its tick in the main loop unkeys after the test's time, on PTT, and as soon as the Logs screen is left. Transmitting tests run at power level 0 (the lowest) for 5 s; R0a, R0b and P0 last 3 s. P0 (beep pin while receiving: does the MD-9600's own speaker beep?) is extra, not in section 5. P2 drives PC7 `CTC_DCS_PWM`. The PWM tests use TIM8 (channel 3 on PC8, channel 2 on PC7) and put the pins back as `main.c` left them.

What the read results mean: `RX`/`TX` lines are changes seen at the start of half 1 and half 2 of the FM data area, each followed by the average milliseconds between changes (32 would mean 16-bit samples at 8 kHz). `82` is every bit seen in register 0x82, with counts of bit 7 and bit 1. `B L s u` are the roughness of the copied half read as 16-bit high byte first, 16-bit low byte first, 8-bit signed and 8-bit offset (x100, lowest = right reading). `pk` and `~Hz` are the level and rough pitch under the first reading. Up/Down shows the copy in hex.

| Date | ID | Build (commit, build date) | Result | Notes |
|---|---|---|---|---|
| 2026-12-07 | R0a | 4ceca17+, 20261206 2350 | Receive RAM fills with received audio | UV390 transmitting a hum. RX half 1: 48 changes, 62 ms apart; half 2: 64, 46 ms. TX RAM: no change. 0x82 = 02, bit 1 seen 94 times in 3 s (once every 32 ms). Roughness B41 L134 s191 u119: 16-bit, high byte first. Peak 1692, about 562 Hz |
| 2026-12-07 | R0b | same | Transmit RAM fills with the microphone's audio | Hum into the microphone. TX halves: 46 and 47 changes, 64 ms apart. RX RAM: no change. 0x82 = 80, bit 7 seen 93 times in 3 s. B29 L132 s195 u113: 16-bit, high byte first. Peak 1008, about 687 Hz |
| 2026-12-07 | P0 | same | **The tone played from the MD-9600's own speaker** | Receiving, PC8 1 kHz square with the beep amplifier on, 0xE0 left at 0x89 (second input off). So PC8 is TYT's beep line: it reaches the speaker amplifier without passing through the C6000's codec, as well as reaching the transmitter (P1a). 0x82 bit 1 seen 93 times (receiving) |
| 2026-12-07 | P1a | same | **Very clear tone** | PC8 1 kHz square, 0xE0 = 0x8B (microphone off, second input on). 0x82 bit 7 seen 156 times in 5 s |
| 2026-12-07 | P1b | same | **Very clear tone** | As P1a with the microphone on as well (0xE0 = 0xCB) |
| 2026-12-07 | P1c | same | Clear tone, but broken | PC8 sine PWM, 64 kHz carrier, a new duty value every 125 µs from TIM8's update interrupt. The breaks are most likely the interrupt being held off (it is masked by every critical section, the C6000 link's included). DMA would not be |
| 2026-12-07 | P2 | same | Carrier, only a faint tone | PC7 `CTC_DCS_PWM` 1 kHz square, 0xE0 = 0x89. As expected of a sub-tone output with a low-pass filter |
| 2026-12-07 | F1 | same | Carrier, no sound | 157 fills of the FM data area (one per 0x82 bit 7 request), none failed |
| 2026-12-07 | R1a, R1b, R1c | same | Carrier, no sound | 0x10 = 0x84, 0x88, 0x8C. Otherwise as F1 |
| 2026-12-07 | F2 | same | Carrier, no sound | 0x06 bit 2 (external codec). Otherwise as F1 |
| 2026-12-07 | F3a, F3b | same | Carrier, no sound | 0x60 = 0xC0 and 0x40. **The chip turned to receiving**: 0x82 showed bit 1 (receive data) 156 times and bit 7 never, though the transmitter stayed keyed |
| 2026-12-07 | F4 | same | Carrier, no sound | 0x36 bit 1. Otherwise as F1 |
| 2026-12-07 | F5 | same | Carrier, no sound on air; **the tone played from the MD-9600's own speaker** | OpenMusic (0x06 bit 1, samples to page 3, as a beep) while transmitting. See section 8: kept for later use |
| 2026-12-07 | F6 | same | Carrier, no sound | 0x06 bit 2: **the I2S clock stopped** ("No I2S clock"), so nothing could be sent |
| 2026-12-07 | F7 | same | Carrier, no sound | 0x06 bit 4 (loop-back); I2S running and the tone sent |

## 7. If nothing works

The fallback needs no firmware change for the audio. Run a cable from a PC sound card's output into the radio's microphone socket (with the right level and isolation), and let the Companion key the radio over USB. The keying is easy, because the APRS sender already keys the radio from software. The essential part is the stuck-transmitter guard: unkey if the link drops, if the Companion closes or stops sending audio, and when the radio's own timeout runs out.

## 8. Clues from elsewhere

Anything learned while working on other parts of the firmware that bears on this goes here, with where it came from.

- The beep path (page 0x03 with OpenMusic) reaches the speaker. **It does not reach the transmitter** (F5, 7 December 2026).
- **Kept for later, at the user's request (7 December 2026): the beep path plays from the MD-9600's own speaker while the radio transmits.** F5 played a 1 kHz tone through the speaker the whole time the carrier was up, and nothing of it went over the air. So the firmware can make local sounds during a transmission (a side tone, a warning, a countdown before the timeout) without them being heard on the channel. How: `soundSetMelody()` while keyed, as the test does (`menuFmTxTest.c`, `FT_MELODY`). The microphone was off during the test; whether the speaker sound could get into a live microphone was not tried.
- **The receive RAM is a digital tap on received FM audio** (R0a). During FM receive the C6000 writes the demodulated audio into receive RAM 0x030 to 0x42F: 16-bit samples, high byte first, 8,000 a second, in two halves of 256 that take turns, with 0x82 bit 1 each time a half is full. Read with command 0xC2 and a long address. This is a third way to get receive audio into the processor, besides the codec over I2S and the ADC pin (HAL.md section 14), and may suit the decoders, the Companion's sound or a recorder better than either. Not used yet.
- The transmit RAM does the same with the audio being sent (R0b): the microphone's samples, with 0x82 bit 7 each time a half is full.
- 0x60 = 0xC0 or 0x40 while keyed turns the chip's FM block to receiving (F3a, F3b). 0x06 bit 2 stops the I2S clock (F6).
- `HR-C6000.c` (MD-9600 source, about line 2931) switches the chip to DMR mode to play a voice prompt, "because the Voice prompts don't work in FM mode". Voice prompts reach the chip over I2S, so in FM mode the chip seems to ignore I2S input. That counts against F6 and F7.
- The newer C6000 manual, Appendix A1: the prompt path takes 16-bit samples. Its buffer holds 64 bytes, and the processor reads 0x88 bit 0 (buffer full) every millisecond and writes 32 samples when it reads 0. A2 opens the FM path by setting 0x06 bit 1 = 0 and 0x10 bit 7 = 1, so the two paths seem meant to be used one at a time.
- HR-C7000 manual, AUDIO_CONTROL (section 4.6.5.3): bit 0 `tx_voice_source` (see section 3), bit 3 `fm_sidetone_en`, bit 4 `ahb_wr_voice_en` ("write audio start flag"), bit 6 `fm_play_ctrl`, bit 7 `ring_play_ctrl`. If the C6000 has a hidden equivalent, `ahb_wr_voice_en` suggests a second "start" bit may be needed alongside the source bit.
- OpenRTX (github.com/OpenRTX/OpenRTX, read 6 December 2026 at commit bfefb07). In `HR_C6000_UV3x0.cpp`: "on MD-UV3x0 the incoming audio from the microphone is connected to Linein1 input, while signal coming from the tone generator is connected to Mic_p". Its transmit source `LINE_IN` sets 0xE0 bit 1 in place of bit 6. `audio_MDx.cpp` sends processor audio to the transmitter (M17 on the MD-380 and MD-UV380) as PWM on `BEEP_OUT`, PC8. OpenRTX's MD-9600 pin map has the same pins (BEEP_OUT PC8, CTCSS_OUT PC7), but that does not prove the route on this board: its MD-9600 support has no M17. This is candidate P1.
- PC7 `CTC_DCS_PWM` is presumably the sub-tone output and so passes only low frequencies (a few hundred Hz). No use for voice.

## 9. Resources still worth finding

- **An MD-9600 schematic or service manual.** It would settle P1 before any flash: where PC8 `BEEP_PWM` goes (the C6000's MIC_P or LINEIN2 pins, or only the speaker amplifier), and what the C6000's second input is wired to. The MD-UV380's schematic is the next best thing, since it is the same TYT design family. Without either, a continuity test from PC8 (pin 65 of the STM32F405VGT6, 100-pin package) inside the radio answers the same question.
- **TYT's own MD-9600 firmware.** Taking it apart would show what the stock firmware does with PC8 (key beeps only, or tones sent on transmit). This is a lot of work and only worth doing if P1 fails and no schematic turns up.
- **The OpenRTX developers.** They wrote the beep-pin route for the MD-380 and MD-UV380, and would know whether anyone has tried it on an MD-9600.
- **Hongrui's own C6000 software manual**, if one exists like the C7000's. Probably not public.
- Not needed: the processor's instruction set (ARM Cortex-M4). The firmware is written in C, and the unknowns are in the C6000 and the board wiring, not the processor.

## 10. The way forward: the beep pin

P1a and P1b settle the route: **PWM on PC8 reaches the transmitter cleanly.** The test kept the microphone input off (0xE0 bit 6) and the C6000's second input on (bit 1). That the sound goes in through that input is likely but not proven: no test ran PC8 with bit 1 off. P0 showed that PC8 also reaches the speaker amplifier directly, with bit 1 off, so the line is wired to more than the C6000; a row with bit 1 off in the next test image settles which way it reaches the transmitter. While transmitting PC audio, the speaker amplifier decides whether it is also heard locally. If it does, the audio gets the chip's pre-emphasis, filter and limiter like microphone audio, and the gain registers may set its level.

What a real feature needs, and what is known about each part:

| Part | Plan | Known? |
|---|---|---|
| Making the sound | TIM8 channel 3 on PC8, PWM with a 64 kHz carrier (72 MHz / 1125), a new sample every 8 periods (8 kHz) | The square wave works (P1a). The sine through an interrupt came out broken (P1c) |
| Feeding the samples | DMA from a buffer in RAM to `TIM8->CCR3` on TIM8's update request (DMA2 stream 1, channel 7, free per HAL.md section 11), circular, two halves. No interrupt timing involved | Not tried |
| Audio from the PC | A new request on the USB link carrying 8 kHz samples, with a buffer of roughly 100 to 200 ms to ride out USB timing | Not built. Link 6 already carries 8 kHz sound the other way |
| Keying | As the APRS sender does, with the checks it makes, and the microphone input off and the second input on | The keying is proven (APRS, this test) |
| Stuck-transmitter guard | Unkey when the audio stops arriving, when the Companion says BYE or the USB link drops, and at the radio's timeout | Not built |
| Level | PWM swing in software, and possibly the C6000's gain registers. To be set by ear against the radio's own microphone on the UV390 | Not known |

## 11. Built: PTT from the Companion (7 December 2026)

On the user's go-ahead ("Audio should come from a setting ... a PTT with hold to talk"), the plan of section 10 is built: link version 7, `PTT on` / `PTT off` and KISS command `08` frames of 160 mu-law samples (the Companion's development.md, 4.8, is the agreement). Built into test image `ptt-20261207-0149` (V5), which also carries the FM TX Test page with two more rows.

| Part | As built |
|---|---|
| Making the sound | `pcTxPwm.c`: TIM8 channel 3 on PC8 (AF3), 72 MHz / 1125 = 64 kHz carrier, repetition counter 7 so that an update comes 8,000 times a second. Stopping puts PC8 back to a plain output, low, and stops TIM8's clock |
| Feeding the samples | DMA2 stream 1, channel 7 (TIM8_UP), circular over 2 x 64 half-words; its interrupt (priority 5) fills the half just played from the ring. No sample timing in software |
| Audio from the PC | `pcTx.c`: a ring of 4,096 mu-law bytes (512 ms) in CCM RAM (`.ccmbuffers`, the first use of CCM on this radio; the processor copies it into the DMA buffer, which is in main RAM). Plays after 150 ms has come; skips back to 150 ms when more than 400 ms waits |
| Keying | As APRS keys, after `aprsSendCheck()`, then 0xE0 = `0x8B` (microphone off, second input on). Unkeys as APRS does |
| Stuck-transmitter guard | 1.5 s with no sound; the channel's time-out timer (5 minutes when it has none); the session ending (BYE, 35 s without HELLO, CPS, hotspot); any key, button or knob of the radio's own; a stop that has not finished in a second unkeys anyway |
| Level | Full scale is the pin's full swing about its middle; the Companion's Level (50% to begin with) scales it. **Not yet measured on the air** |

Tested on this PC: the PC test's section 18 (a second of 1 kHz is 1,000 cycles on the pin, the guards, the refusals), and the Companion's tests against radiosim. Not tried on the radio.

**The FM TX Test page is taken out of v1.4** (its code is in commit `b554628`); PTT does not need it. **Two more rows on Logs > FM TX Test**, first in the list, to settle what P1 left open: **D1 DMA sine in2** plays a 1 kHz sine through the DMA path above with 0xE0 = `0x8B`, as PTT does; **D2 DMA sine no2** the same with 0xE0 = `0x89`, bit 1 off. If D1 is heard and D2 is not, PC8 goes in through the C6000's second input.

**First try on the radio (user, 7 December 2026), image `ptt-20261207-0149`:** a **WAV file from the Companion went out perfectly**; the microphone went out "broken", like P1c. So the 64 kHz carrier, the DMA, the USB link and the ring are sound with real audio, and P1c's breaks were its interrupt after all. The microphone's fault was in the Companion: its leveller set a new gain for every 20 ms frame and applied it as a step, fifty steps a second, which the transmitter's pre-emphasis sharpens; a file goes at one fixed gain. Companion 1.11 now glides the gain (down within 2 ms, up across the frame, never past the level), takes the microphone's DC out, and raises a quiet microphone 8 times at most where it was 12, and nothing quieter than -40 dB. Image `ptt-20261207-0234` keeps 64 kHz for PTT (the test page can try 32, 144 and 288 kHz, but PTT never takes them) and sends `PTT done frames= lost= missed= gaps= skips= khz=` after each transmission, which the Companion writes to Details: a break in the stream shows there as `missed` (frames that never arrived) or `gaps` (the ring ran dry).
