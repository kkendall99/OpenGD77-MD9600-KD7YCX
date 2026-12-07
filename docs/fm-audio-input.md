# FM transmit audio from the processor

The goal is to send audio from the PC over USB to the radio, and have the radio transmit it on FM. The audio would come from the OpenGD77 Companion: the PC's microphone, or a sound file. This document records what is known, what has been tried, and what is left. It is for working through the possibilities one at a time.

Started 6 December 2026. Nothing has been tried on a radio yet.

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
- The processor's own DACs are both taken (receiver tuning voltages and power control, HAL.md section 5), so the firmware cannot make an analogue signal of its own either.

## 2. What the datasheet offers

The datasheets are in the GD-77 mirror under `original/OpenGD77-main/docs/data_sheets/C6000/`. That folder is not in this repository; it comes from the OpenGD77 project's `docs/data_sheets/C6000`. The most useful are `HR_C6000_translated.pdf` (English translation of the manual) and `HR-C6000 Registers_G4EML.docx` (register list).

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

1. **The switch.** No translation names the register setting that makes the transmitter take the FM data area in place of the codec.
2. **The format.** 8 or 16 bits a sample, signed or not, byte order.
3. **The rate.** Probably 8,000 samples a second, like the codec. At 8 bits each half would last 64 ms; at 16 bits, 32 ms.
4. **The signalling.** How the chip says a half is empty and ready for refilling: an interrupt, a status register, or nothing (the processor keeps time itself).
5. **Where the samples enter.** Before the pre-emphasis and filters (as microphone audio does) or after them.

**Bandwidth is not a concern.** The control link already carries the beep samples at about 32 KB a second. PC audio needs 8 to 16 KB a second.

**No OpenGD77 firmware uses the FM data area**: not the MD-9600's, the handheld's, or the GD-77's (searched 6 December 2026).

## 4. How to test

One test image, so that a single flash covers many tries:

- A hidden test screen. Each candidate below is one entry. Choosing one keys the radio on FM, low power, with the microphone off, sets that candidate's registers, and feeds a **1 kHz test tone** the candidate's way for a few seconds. Then it unkeys and puts every register back.
- The user listens on the UV390 on the same frequency. Use the lowest power and a dummy load if there is one; otherwise a clear simplex frequency, and identify.
- For each try, write down: tone heard clearly, tone heard but distorted or broken, only a carrier, or no carrier at all.
- Unkey on any key press, and after 5 seconds in any case.

**Success** is a clean, steady 1 kHz tone. Once one candidate gives a tone, the format and rate questions are answered by changing the test signal (a sweep, or a tone at a known sample rate) and listening for the pitch.

## 5. Candidates

Ordered from most to least likely to work, then from easiest to hardest to test.

| ID | Candidate | What the test does |
|---|---|---|
| F1 | FM data area, no switch | Microphone off. Fill page 0x02, 0x030 to 0x42F, with the tone, and keep both halves topped up. Shows whether the chip takes the area without being told to |
| F2 | FM data area with 0x06 bit 2 (external codec) | As F1, with CodeCMode set |
| F3 | FM data area with 0x60 variants | As F1, trying the undocumented bits of 0x60 one at a time alongside 0x80 |
| F4 | FM data area with 0x36 bit 1 | As F1, with "Open FM Voice Channel" set |
| F5 | OpenMusic while transmitting | Microphone off. Set 0x06 bit 1 and feed the tone to page 0x03 exactly as the beep task does |
| F6 | I2S with the external codec | Set 0x06 bit 2 and send the tone over I2S (the DMR playback route, `i2s_Tx_Buffer`) |
| F7 | VocoderFrom loop-back | Set 0x06 bit 4 and feed the tone over I2S |

## 6. Log

Add a line for every try, including the ones that failed. Never delete a line.

| Date | ID | Build (commit, build date) | Result | Notes |
|---|---|---|---|---|
| | | | | Nothing tried yet |

## 7. If nothing works

The fallback needs no firmware change for the audio. Run a cable from a PC sound card's output into the radio's microphone socket (with the right level and isolation), and let the Companion key the radio over USB. The keying is easy, because the APRS sender already keys the radio from software. The essential part is the stuck-transmitter guard: unkey if the link drops, if the Companion closes or stops sending audio, and when the radio's own timeout runs out.

## 8. Clues from elsewhere

Anything learned while working on other parts of the firmware that bears on this goes here, with where it came from.

- The beep path (page 0x03 with OpenMusic) is proven to reach the speaker. Whether it reaches the transmitter is candidate F5.
