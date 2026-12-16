# TYT MD-9600 under OpenGD77: hardware and firmware notes

A working reference for writing custom firmware for the TYT MD-9600 on top of OpenGD77. It records what the radio's hardware is, how the firmware drives it, and the traps found so far.

For how to work in this workspace (build, test, flash, recipes), read [dev-instructions.md](dev-instructions.md) first.

**Where this comes from.** Everything here was read from the official OpenGD77 MD-9600 source, release 20240908, which lives in [md9600/MD9600_firmware/](../md9600/MD9600_firmware/). No schematic was available. Pin names such as `FM_SW` or `RX_2T/5T` are the labels the OpenGD77 developers gave the pins, which appear to follow TYT's schematic.

**How to read the confidence of a statement.**

- Unmarked statements are read directly from the source code.
- *(inferred)* marks a conclusion drawn from a name or a code comment, not from code that proves it.
- *(untested)* marks something that has never been tried on a radio.

Little in this document has been verified on hardware. Two builds of the port have run on one radio (hardware revision V5, 5 December 2026). With the first, the radio worked normally and the HR-C6000 route for receive audio delivered nothing the APRS decoder could use. With the second, which adds the ADC route, APRS decodes (section 14). Everything else has been compiled and exercised on a PC only (see [aprs_port.md](aprs_port.md)).

Paths below are relative to [md9600/MD9600_firmware/](../md9600/MD9600_firmware/) unless they start with `md9600/` or another top-level folder.

---

## 1. The radio in one page

| Part | What it is |
|---|---|
| Processor | STM32F405VGT6: Cortex-M4 with hardware floating point, 1 MB flash, 128 KB main RAM plus 64 KB of "CCM" RAM, 100-pin package |
| Baseband chip | HR-C6000. Does DMR framing, FM modulation, CTCSS/DCS/DTMF tones, and contains the audio codec (microphone input, line output) |
| Voice codec (AMBE) | Software, run on the STM32. It is a binary blob taken from TYT's firmware, never part of the source |
| Receiver | Two separate receivers (VHF and UHF), each with its own synthesiser, 49.95 MHz first IF, and IF chip |
| Display | ST7567, 128×64 pixels, one colour |
| Storage | 16 MB SPI flash (Winbond 25Q128) for codeplug, settings, calibration copy, voice prompts, DMR ID database |
| Controls | 10 front-panel keys, rotary encoder, microphone keypad (read as two analogue voltages), PTT |
| Other | GPS on a serial port, USB (appears as a serial port), detachable front panel ("remote head") option |

The processor is the same one used in the MD-UV380 / UV390 handhelds, and both builds use identical compiler flags. What differs is the board around it, which is why the two radios have separate source projects (`MDUV380_firmware` and `MD9600_firmware`) that share most application code but not the hardware layer.

Differences from the handheld that matter most when porting code:

| | MD-UV380 / UV390 | MD-9600 |
|---|---|---|
| RF chip | AT1846S does receive, transmit, squelch, tones | No AT1846S. Discrete synthesisers and IF chips; the HR-C6000 does FM modulation and tones |
| Display | 160×128 colour | 128×64 one colour |
| FM speaker audio | Through the AT1846S | Analogue path switched by GPIO, not through the HR-C6000 |
| CTCSS/DCS receive | AT1846S | HR-C6000 |
| CCM RAM | Used | Nearly unused: one 4 KB buffer (see section 3) |
| Power switch | Hardware | Software standby (see section 12) |

---

## 2. Hardware revisions

There are four board revisions: V1, V2, V4 and V5. There is no V3. The build selects one with `-DMD9600_VERSION_1`, `_2`, `_4` or `_5`. A build for the wrong revision will not tune correctly.

Every place the source treats revisions differently:

| What | V1 | V2 | V4 | V5 | Where |
|---|---|---|---|---|---|
| Synthesiser chip | "SKY" type, 16-bit words | same as V1 | AK1590, 24-bit words | "TI" type, 24-bit words with an address byte | `application/source/hardware/radioHardwareInterface.c` |
| IF chip | AK2365A, configured over a bit-banged serial link | same | same | Not configurable. Bandwidth and routing are set by GPIO instead | same file, `radioSetIF()` |
| Synthesiser needs early init | no | no | yes: set to 145 MHz as soon as power is applied, or it fails to lock | no | `radioPowerOn()` |
| Backlight PWM range | wider (`percent × 20`) | `480 + percent` | same as V2 | same as V2 | `application/source/interfaces/gpio.c` |
| RSSI to dBm conversion | −135 / −145 offsets, 2 counts per dB | same | same | −155 offset, 1.95 counts per dB | `application/source/functions/trx.c` |
| Signal meter scaling | 5 / 4 bars | same | same | 1.4 / 20 bars | `application/include/functions/trx.h` |
| Delay before a beep sounds, after switching the audio path | 75 ms | 75 ms | none | none | `application/source/functions/sound.c`, `DELAYED_BEEP_DURATION_MS` |

On V5 the four pins that V1–V4 use to talk to the IF chip are reused as plain switches (see the pin map).

The firmware info screen shows which revision a build is for.

---

## 3. Processor, clocks and memory

### Clocks

- 8 MHz external clock (bypass mode, so an oscillator, not a bare crystal), multiplied to **72 MHz** system clock. PLL: M=4, N=72, P=2, Q=3.
- APB1 = 18 MHz (timers on it run at 36 MHz). APB2 = 36 MHz (timers at 72 MHz).
- USB gets 48 MHz from the same PLL.
- 32.768 kHz crystal for the real-time clock.
- System tick: TIM14 at 1 kHz drives the HAL tick (`uwTick`). `ticksGetMillis()` returns it. FreeRTOS also ticks at 1 kHz.

### Flash layout (internal, 1 MB at 0x08000000)

| Address | Size | Contents |
|---|---|---|
| 0x08000000 – 0x0800BFFF | 48 KB | TYT's bootloader. Never written by the firmware loader |
| 0x0800C000 | — | Start of the firmware image. Vector table is here (`VECT_TAB_OFFSET 0xC000`) |
| 0x0800C000 – 0x0807537B | 430,972 bytes | Code and constants. **Everything the compiler produces must fit here** |
| 0x0807537C – 0x080BDF2B | 297,904 bytes | AMBE codec. Fixed address. All 0xFF in a built image; filled in at flash time |
| 0x080BDF2C onward | ~41 KB | Initial values of `.data`, copied to RAM at start-up |
| up to 0x080FFFFF | ~230 KB | Unused |

Use so far: the stock build needs about 289 KB below the codec; with the TA8BMO menus port it was about 343 KB at v1.0, leaving roughly 88 KB free below the codec; with APRS message sending it is about 352 KB, leaving **79 KB**. The linker fails the build if code would run into the codec.

The unused space above the image could hold code or tables if the linker script were given a section there *(untested)*.

The linker script is `STM32F405VGTX_FLASH.ld`.

### RAM

| Region | Size | State |
|---|---|---|
| Main RAM, 0x20000000 | 128 KB | Nearly full. In the port build about 8 KB separated the end of static data from the top of the stack at v1.0; 6,052 bytes with everything since (dev-instructions 3.3 has the count) |
| CCM RAM, 0x10000000 | 64 KB | **Nearly unused on the MD-9600.** Since 7 December 2026 the port's `.ccmbuffers` section (NOLOAD: neither loaded nor cleared) holds the 4 KB ring of the PC's sound (`pcTx.c`). TA8BMO's `.ccmram` section is still commented out |
| Backup RAM (`BKPSRAM_BASE`) | 4 KB | Survives a reset. Holds the "radio is in standby" flag |

Things to know about RAM:

- **Variables marked `__attribute__((section(".ccmram")))` do not go to CCM RAM on this radio.** With the section commented out, the linker places them in main RAM after `.data`. They are also *not* zeroed and *not* initialised at start-up, because the start-up code only handles `.data` and `.bss`. Code that uses such variables must not rely on their initial value.
- Variables marked `.data.$RAM2` (a leftover from the GD-77 build) land in ordinary `.data`. That includes a 4 KB flash sector buffer and the audio buffers, which is why `.data` is 37 KB and why those zero-filled buffers cost flash space.
- CCM RAM is the obvious place to find memory for a new feature. Two cautions: DMA cannot read or write CCM RAM, so no DMA buffers there; and you must add both the linker section and, if the data needs initial values, start-up code to copy them.
- FreeRTOS heap is 20,480 bytes, used for task stacks. No application code calls `malloc`.
- Interrupt handlers run on the main stack (top of RAM, minimum 1 KB reserved by the linker).

### Start-up order

`Core/Src/main.c`: HAL init, clock setup, then `applicationStandbyPowerLoop()` (section 12), then peripheral init in this order: DMA, GPIO, ADC1, I2S3, SPI2, SPI1, ADC2, DAC, RTC, USART1, TIM3, TIM4, TIM6. Then FreeRTOS starts and the default task calls `applicationMainTask()` in `application/source/applicationMain.c`.

Inside `applicationMainTask()`: remote head detect, GPS/microphone power on, buttons and keyboard, load settings, `radioPowerOn()`, display, SPI flash check, `radioInit()`, `calibrationInit()`, `HRC6000Init()`, start ADC1, start the HR-C6000 task, start the beep task, codeplug caches, menu system, GPS, APRS beaconing, then the main loop.

Keys held at power-on:

- **P3** (with no microphone key held): reset settings to defaults.
- **P3 + front Down**: erase custom boot melody and image.
- **P3 + microphone 0**: "safe boot" mode.
- **Microphone #**: enable voice prompts if loaded.

---

## 4. Pin map

From `Core/Inc/main.h` and `MD9600_firmware.ioc`. "Out" and "In" are plain GPIO.

### Receiver, transmitter and synthesiser

| Pin | Name | Dir | Purpose |
|---|---|---|---|
| PD15 | Power_Control | Out | Main power control. Set high in `radioPowerOn()` |
| PA14 | R5_V_SW | Out | VHF receiver supply |
| PA13 | R5_U_SW | Out | UHF receiver supply |
| PC9 | C5_V_SW | Out | VHF "common" supply (on whenever the radio is on) |
| PA8 | C5_U_SW | Out | UHF "common" supply |
| PD5 | T5_V_SW | Out | VHF transmitter supply. High = transmit on VHF |
| PD6 | T5_U_SW | Out | UHF transmitter supply |
| PC4 | RF_APC_SW | Out | Enables the transmit power control circuit |
| PE9 | VCO_VCC_V_SW | Out | VHF: high selects the receive VCO, low the transmit VCO |
| PE8 | VCO_VCC_U_SW | Out | UHF: same |
| PB7 | U_V_MOD_SW | Out | Routes the HR-C6000 "MOD2" output to the VHF VCO (high) or UHF VCO (low) |
| PD8 | PLL_CS_V | Out | Synthesiser chip select, VHF |
| PD9 | PLL_CS_U | Out | Synthesiser chip select, UHF |
| PD10 | PLL_DATA | Out | Synthesiser serial data (bit-banged) |
| PD11 | PLL_CLK | Out | Synthesiser serial clock |
| PE11 | IF_CS_V | Out | V1–V4: IF chip select, VHF. **V5: VHF IF bandwidth, high = 25 kHz** |
| PE12 | IF_CS_U | Out | V1–V4: IF chip select, UHF. **V5: UHF IF bandwidth, high = 25 kHz** |
| PE13 | IF_DATA | Out | V1–V4: IF chip serial data. **V5: high connects the VHF IF to the HR-C6000** |
| PE14 | IF_CLK | Out | V1–V4: IF chip serial clock. **V5: high connects the UHF IF to the HR-C6000** |
| PE15 | IF_RST | Out | IF chip reset (V1–V4) |
| PA4 | TV_U | DAC 1 | UHF receiver front-end tuning voltage |
| PA5 | APC_TV_V | DAC 2 | **Shared:** VHF receiver front-end tuning voltage on receive, transmit power level on transmit (both bands) |
| PA0 | RSSI_VHF | ADC1 ch 0 | Signal strength, VHF |
| PB0 | RSSI_UHF | ADC1 ch 8 | Signal strength, UHF |
| PC5 | NOISE_VHF | ADC1 ch 15 | Noise level, VHF. This is what the FM squelch uses |
| PB1 | NOISE_UHF | ADC1 ch 9 | Noise level, UHF |

### Audio

| Pin | Name | Dir | Purpose |
|---|---|---|---|
| PB2 | FM_SW | Out | Powers the FM audio stages. High in FM mode, low in DMR |
| PE7 | FM_MUTE | Out | High = FM audio reaches the volume control. Low = muted |
| PC13 | U_V_AF_SW | Out | Selects whose audio is heard: high = VHF IF, low = UHF IF |
| PB6 | AF_SW | TIM4 ch 1 PWM | Speaker mute. Duty 0 = unmuted; 30 or 100 (of 100) = muted |
| PA3 | VOX | ADC1 ch 3 | Microphone level, used for VOX and the transmit level meter |
| PC3 | RX_2T/5T | ADC2 ch 13 | Not read by the stock firmware. **The port samples it as receive audio** (section 14). By its name, received audio for two-tone / five-tone decoding *(inferred, untested)* |
| PA2 | QT/DQT_IN | ADC2 ch 2 | **Never read by the firmware.** By its name, the sub-audible (CTCSS/DCS) part of received audio *(inferred)* |
| PC7 | CTC/DCS_PWM | Out | Unused. TYT's firmware generated CTCSS on it; OpenGD77 uses the HR-C6000 instead. A 1 kHz square wave on it (TIM8 channel 2, AF3) reached the air only faintly (user, 7 December 2026): a low-pass sub-tone path |
| PC8 | BEEP_PWM | Out | Unused by the firmware. Beeps come from the HR-C6000. **PWM on it reaches the FM transmitter cleanly** with 0xE0 bit 1 set and bit 6 (microphone) off: a 1 kHz square wave from TIM8 channel 3 (AF3) was heard as a very clear tone (user, 7 December 2026, [fm-audio-input.md](fm-audio-input.md)). That it enters through the C6000's second input is likely, not proven. It also plays from the speaker when the beep amplifier is on (`enableAudioAmp(AUDIO_AMP_MODE_BEEP)`), receiving, with 0xE0 bit 1 off (user, 7 December 2026): TYT's beep line |

### HR-C6000

| Pin | Name | Dir | Purpose |
|---|---|---|---|
| PE2 | DMR_SPI_CS | Out | Control link chip select (bit-banged, "SPI0" in the code) |
| PE3 | DMR_SPI_CLK | Out | Control link clock |
| PE4 | DMR_SPI_MISO | In | Control link data in |
| PE5 | DMR_SPI_MOSI | Out | Control link data out |
| PE6 | C6000_PWD | Out | Power-down. Low = chip awake |
| PD7 | V_SPI_CS | Out | Voice-data link chip select |
| PB3 / PB4 / PB5 | V_SPI_SCK / SDO / SDI | SPI1 | Voice-data link (hardware SPI1), carries AMBE frames |
| PC0 | TIME_SLOT_INTER | EXTI0 | DMR timeslot interrupt |
| PC1 | SYS_INTER | EXTI1 | DMR system interrupt |
| PC2 | RF_TX_INTER | EXTI2 | DMR transmit interrupt |
| PA15 | — | I2S3 WS | Audio word clock, driven by the HR-C6000 |
| PC10 | — | I2S3 CK | Audio bit clock, driven by the HR-C6000 |
| PC12 | — | I2S3 SD | Audio from the HR-C6000 to the processor |
| PC11 | — | I2S3 ext SD | Audio from the processor to the HR-C6000 |

### Display, storage, controls, everything else

| Pin | Name | Dir | Purpose |
|---|---|---|---|
| PB13 / PB14 / PB15 | SPI2 SCK / MISO / MOSI | SPI2 | Shared by the display and the SPI flash |
| PD14 | LCD_CS | Out | Display chip select |
| PD13 | LCD_RS | Out | Display: low = command, high = data |
| PD12 | LCD_Reset | Out | Display reset |
| PC6 | Display_Light | TIM3 ch 1 PWM | Backlight brightness |
| PB12 | SPI_Flash_CS | Out | SPI flash chip select |
| PE0, PE1, PD0, PD1 | KEYPAD_ROW0–3 | Out | Front-panel key matrix rows, driven low one at a time |
| PD4, PD3, PD2 | KEYPAD_COL0–2 | In | Front-panel key matrix columns |
| PB10 | ROTARY_SW_A | EXTI10 | Rotary encoder A. **Becomes USART3 TX when a remote head is fitted** |
| PB11 | ROTARY_SW_B | In | Rotary encoder B. **Becomes USART3 RX when a remote head is fitted** |
| PE10 | PTT | In | Low = pressed |
| PA6 | MIC_KEYPAD_P2 | ADC1 ch 6 | Microphone keypad, row voltage |
| PA7 | MIC_KEYPAD_P1 | ADC1 ch 7 | Microphone keypad, column voltage |
| PA1 | Battery_voltage | ADC1 ch 1 | Supply voltage |
| PA10 | GPS_Rx | USART1 RX | GPS data, 9600 baud |
| PA9 | GPS_Tx+Mic_Power | Out | Used as a plain output: **powers both the GPS and the microphone** |
| PA11 / PA12 | — | USB | USB D− / D+ |
| PB8 / PB9 | — | I2C1 | Configured, no use found in the application code |
| PC14 / PC15 | — | — | 32.768 kHz crystal |

**Debugger warning.** PA13 and PA14 are the processor's SWD debug pins, and this board uses them as the receiver supply switches. A debugger and a working receiver cannot coexist without a hardware change. The upstream project has a separate `V5_Ext_Debug` build configuration and `USING_EXTERNAL_DEBUGGER` define for this.

---

## 5. Receive and transmit chain

All of this is in `application/source/hardware/radioHardwareInterface.c`, called from `application/source/functions/trx.c`.

**Frequencies are held in units of 10 Hz.** 145.000 MHz is `14500000`. Anything below `30000000` (300 MHz) is treated as VHF.

Tuning limits in the firmware: 127–178 MHz and 380–564 MHz. Calibration tables start at 136 MHz and 400 MHz. There is no 220 MHz band on this radio.

### Tuning

- Reference oscillator 16.8 MHz. First IF **49.95 MHz**.
- VHF receive: local oscillator is *above* the signal (frequency + 49.95 MHz). UHF receive: *below* (frequency − 49.95 MHz). On transmit the synthesiser runs at the transmit frequency.
- There are separate VHF and UHF synthesisers and, per band, separate receive and transmit VCOs. `radioSetFrequency(freq, isTx)` programs the right synthesiser, selects the VCO with `VCO_VCC_x_SW`, and points the HR-C6000 modulation output at that band with `U_V_MOD_SW`.
- The synthesiser is fractional-N. The serial protocol and register set differ per hardware revision (section 2); `SynthTransfer()` has three implementations.
- After tuning, a DAC sets the receiver front-end tuning voltage from the calibration table: DAC 1 for UHF, DAC 2 for VHF.

### IF, squelch and signal strength

- `radioSetIF(band, wide)` sets the IF filter bandwidth (12.5 or 25 kHz) and selects which band's audio is heard. On V1–V4 it resets and reprograms the AK2365A each time. On V5 it only sets four GPIOs.
- Both receivers are powered together, as in TYT's firmware.
- **FM squelch is a noise squelch.** `trxCheckAnalogSquelch()` reads the noise voltage for the current band every 25 ms. Signal present means noise *below* the threshold; the squelch closes when noise rises 12 counts above it. Threshold = `110 − 5 × squelch setting`. **One reading closes it in the stock code, and a station with audio near clipping raises the noise voltage on its peaks**: the speaker dropped out mid-word (confirmed by the user on V5, 11 December 2026: gone with the squelch at 40%). Since 11 December 2026 a reading over the closing level is ignored while the signal strength says the carrier is still there (`trxSquelchHoldThroughPeak()` in `trx.c`; in v1.7, and the user confirmed on V5 that the dropouts are gone with the squelch at its usual setting; how far the strength falls on a peak has not been read off the diagnostics page).
- RSSI is a separate analogue voltage per band, averaged over 8 samples.
- All four voltages (RSSI and noise, both bands) are converted all the time, about 1 ms a round, so a reading is a mean over the last 8 ms. **The band the radio is not on can be used as a second receiver for carrier detection** (Channel Watch, 10 December 2026): `radioIdleRxSet()` programs that band's synthesiser without moving `U_V_MOD_SW`, and its noise voltage is read as the squelch reads its own. It has to be set again after the radio tunes to that band (the synthesiser is taken) and after any transmission (DAC 2 tunes the VHF front end and is also the transmit power control). On V1 to V4 `radioSetIF()` pulses one reset pin for both IF chips, so the idle band's chip is set up again after it. Inferred from the source; whether the idle receiver's noise voltage answers to a signal has not been seen on a radio.
- **A reading faster than the 8 ms mean** (the band scan, 10 December 2026, not yet tried on a radio): `adcGetRSSINewest(vhf)` in `adc.c` returns the newest single conversion of a band's RSSI, at most about 1 ms old, scaled as `adcGetVHFRSSI()` scales its sum so that `trxGetRSSIdBm()`'s constants apply. The band scan tunes with `radioSetFrequency()` (its own receiver) or `radioIdleRxTune()` (the other band's: the synthesiser alone once the IF is set for that band and width), waits, and reads this. How long the wait must be is not measured: the synthesiser's lock and the RSSI voltage's settling together.
- CTCSS and DCS on receive are detected by the HR-C6000 (`HRC6000CheckCSS()` reads register 0x93 bit 0), so the chip has the received signal in some form even though speaker audio does not pass through it.

### Transmit

`trxActivateTx()` → `radioSetFrequency(txFreq, true)` → `radioSetTx(band)`:

1. Receiver supplies off.
2. HR-C6000 set for FM transmit or DMR.
3. Transmit supply for the band on (`T5_V_SW` or `T5_U_SW`).
4. Power control on (`RF_APC_SW`).

Output power is the voltage on DAC 2 (`txDACDrivePower`, 0–4095). The calibration table has four points per frequency: low (5 W), mid-low (10 W), mid (25 W), high (40 W). The five levels below 5 W are fixed fractions of the 5 W value. Level 9 is a user-set raw DAC value.

For DMR, `radioFastTx()` switches only the transmit supply and power control on and off for each timeslot.

**Because DAC 2 is shared** between VHF receive tuning and transmit power, any code that writes the DAC must know whether the radio is transmitting.

---

## 6. The HR-C6000

Driver: `application/source/hardware/HR-C6000.c` (3,000 lines, mostly DMR protocol). Link layer: `application/source/interfaces/spi.c`.

### Control link ("SPI0")

Bit-banged on four GPIOs, three bytes per transfer: page, register, value.

- Page 0x04: main registers. Page 0x01: auxiliary registers. Page 0x03: voice data buffer.
- Read: set bit 7 of the page byte.
- "Extended" write (`SPI0WritePageRegByteExtended`): bit 6 of the page byte set, 11-bit register number sent low byte first. Used for the tone oscillators at 0x11A–0x129 on page 1.
- **Every `SPI0…` function returns −1 without doing anything if another transfer is in progress** (`SPI0inUse`). The HR-C6000 has its own task, so this can happen to any caller. Check the return value, or retry as the beep task does. Ignoring it means a register write can be silently lost.

### Modes

| Function | When | Key register writes (page 0x04) |
|---|---|---|
| `HRC6000SetFMRx()` | FM receive | 0x60=0x00 (transmit off), **0xE0=0x89**, 0x10=0x80 (FM mode), 0xE2=0x06, 0x34=0x3C (de-emphasis, 3 kHz filter), 0x26=0xFD ("turns on FM receive", undocumented) |
| `HRC6000SetFMTx()` | FM transmit | 0x10=0x80, **0xE0=0xC9** (microphone on), 0xE4 = microphone gain, 0x45/0x46 = modulation levels from calibration, 0x35 = deviation, 0x34=0x3C (pre-emphasis), 0x60=0x80 (start sending) |
| `HRC6000SetDMR()` | DMR | 0x01 = 0xB0 (UHF) or 0xF0 (VHF, inverted), 0x10=0x6E, 0xE0=0xC9, 0x26=0xFD |

FM deviation values written to register 0x35: VHF 0x68 (25 kHz) / 0x40 (12.5 kHz); UHF 0x34 / 0x1A.

### Codec register 0xE0 (page 0x04)

| Bit | Meaning, per the source comments |
|---|---|
| 7 (0x80) | "CPU controls codec". The codec and the I2S clocks run when set |
| 6 (0x40) | "Mic input to Line in 1". Set = microphone is digitised |
| 5, 4 | Undocumented |
| 3, 0 (0x09) | Set in every mode. Comments mention "LineOut2" and "I2S slave mode" |
| 1 (0x02) | The C6000's second analogue input (Mic_p, after OpenRTX). Not set by the firmware. With it set and bit 6 off, PWM on PC8 is transmitted (7 December 2026) |

Related: register 0xE2 bit 1 enables the DAC to line out (`HRC6000SetLineOut()`); 0xE4 is microphone gain (`0xE0 + gain`); 0x37 is codec DAC gain.

**Who writes it.** `HRC6000SetFMRx()` (0x89), `HRC6000SetFMTx()` (0xC9) and `HRC6000SetDMR()` write the whole register on every change of mode or direction. `HRC6000SetMic()` changes bit 6 alone; the APRS transmitter uses it to switch the microphone off for the length of a packet. The port's receive capture (`fmAudioTap.c`) saves the register, changes it while the squelch is open, and puts the saved value back afterwards. The port's PTT from the PC (`pcTx.c`) writes 0x8B after keying (microphone off, second input on, for PC8's PWM) and lets `HRC6000SetFMRx()` put 0x89 back when it unkeys. **Code that saves and restores this register must not restore it once the radio has gone to transmit or to DMR:** the value it saved belongs to receive, and written back during transmit it switches the microphone off. That was a fault in v1.0, found by reading the code and reproduced in the PC test; it was never reported from a radio.

### FM data area (RAM 0x030 to 0x42F)

Found 7 December 2026 ([fm-audio-input.md](fm-audio-input.md), tests R0a and R0b). In FM mode the C6000 records audio into two 256-sample halves of its RAM, 16-bit, high byte first, 8,000 samples a second, the halves taking turns every 32 ms:

- **Receiving:** the demodulated audio, into the receive RAM. Read with command 0xC2 and a long address (bit 6, then the address low byte first). Register 0x82 bit 1 is set each time a half is full.
- **Transmitting:** the audio being sent (the microphone's), into the transmit RAM. Read with command 0xC6. 0x82 bit 7 each half.

Writing the transmit RAM changes nothing on air, in every setting tried. Nothing in the firmware reads 0x82 in FM mode (the interrupt handlers act only in DMR), so a reader can clear it through 0x83 freely.

### Audio link (I2S3)

- The HR-C6000 generates the clocks; the processor is the slave. 8,000 samples per second, 16-bit samples in 32-bit frames, full duplex.
- DMA: receive on DMA1 stream 0, transmit on DMA1 stream 5, both circular over `i2s_Rx_Buffer` / `i2s_Tx_Buffer`, each `[2][2][160]` 16-bit words.
- **Only the left channel is used.** Left samples are at even indices. Each `[160]` half therefore holds 80 samples (10 ms); each buffer of two halves is 20 ms. The DMA half-complete and complete interrupts fire every 20 ms, for buffer 0 and buffer 1 alternately.
- `soundStartDMA()` → `I2SStartDMA()` waits for the word clock (PA15) before starting. In the stock code the three waits had no way out, and the C6000 task calls it with FreeRTOS's interrupts held off (`soundTickRXBuffer()` inside a critical section, `HR-C6000.c`) when a DMR call starts to play: with no word clock that froze the whole radio. **Since 6 December 2026 each wait gives up after 2 to 3 ms** (`HAL_GetTick()`, which TIM14 keeps counting inside a critical section, plus a count of passes). `I2SStartDMA()` then returns false and adds one to `i2sStartFailures`; `soundSendData()` tries again 100 ms later. It was first suspected of the user's freeze on a DMR call, but the radio's record showed no missed starts and a fault inside the codec instead (section 6, DMR); the bounded waits stay, as a freeze they could cause is still possible.
- `I2STerminateTransfers()` only sets a flag; the DMA actually stops at the next 20 ms interrupt. Calling `soundStartDMA()` before then simply cancels the stop.
- The flags `isSending` and `isReceiving` decide what the interrupt does with the data. With both false, the sound system leaves the buffers alone.
- `i2sRxTapCallback` (added by the port, `application/source/interfaces/i2s.c`) is a function pointer called from the DMA interrupt with the buffer number. It is the hook for anything that wants received samples.

### Tones

- **CTCSS**: register 0xA1=0x08, tone chosen by index (1–51) from the table `HRC_CTCSSTones` in `radioHardwareInterface.c`. Transmit index in 0xA8, receive index in 0xD4.
- **DCS**: 0xA1=0x04, code in 0xAB/0xAC (transmit) or 0xD4/0xD3 (receive), polarity in 0xA2.
  - **The receive flag (0x93 bit 0) lies now and then on DCS** (worked out 11 December 2026 from the datasheet, section 6.2.2 and A2.2.2, after the user's tone scan stopped on wrong codes; the datasheets are in `original/OpenGD77-main/docs/data_sheets/C6000/`). The chip demodulates, slices and Golay-decodes the bits and sets the flag when the result is the code in 0xD4/0xD3. Golay (23,12) is a perfect code: any 23 bits decode to some code word, so on a signal with no DCS the flag comes up by chance, for one detection cycle at a time. One reading of it means nothing; a code really sent holds. The tone scan waits for that (`toneScanDcsStep()` in `uiVFOMode.c`). **The DCS squelch itself still opens the speaker on the first reading** (stock, `trxCheckAnalogSquelch()`), so a channel with a DCS receive code may let through short bursts of other stations; not changed, not reported by the user.
  - A code word: bits 0 to 8 the code, 9 to 11 `100`, 12 to 22 the check bits, generator 0xC75 (D023 = 0x763813). Inverted, a code is the bits of another code upright (D023I = D047N) for every code of `TRX_DCSCodes` but 172 and 612. **`TRX_DCSCodes` has 345 where the usual list of 83 has 346**: 345 is the bit pattern of 532. Stock OpenGD77, all radios; not changed.
- **DTMF and single tones**: 0xA1=0x02. Eight tone oscillators on page 1 at 0x11A–0x129; value = `frequency × 65536 / 32000`. `HRC6000SendTone()` sets oscillators 1 and 5 to the same frequency and sends "DTMF 1".
- **Beeps and melodies** do not come from the tone oscillators. The beep task in `application/source/functions/sound.c` sets bit 1 of register 0x06 (page 4, "OpenMusic") and then feeds the chip sine samples, 32 bytes at a time, into page 3 over the control link, about once a millisecond for as long as the beep lasts.
- **APRS transmit** (`application/source/functions/aprs.c`), the stock beacon and the port's messages alike, makes its 1200/2200 Hz AFSK with the tone oscillators: `trxSetTone1()` switches the tone path on, timer TIM6 fires once per bit, and the handler `aprsBitStreamSender()` rewrites oscillators 1 and 5 (0x11A/0x11B and 0x122/0x123) when the tone changes. No audio samples are involved. The microphone is off meanwhile (`HRC6000SetMic(false)`).
- **The two collide.** The interrupt's writes go through the same `SPI0…` functions as everything else and are not retried: one that finds the link busy is lost, and the bit goes out on the wrong tone. A beep is a millisecond-by-millisecond stream of transfers on that link. Nothing may beep while a packet is going out. The key beep that the main loop plays after a key is the one to watch: section 15, Main loop.

### DMR

- Three interrupt lines (timeslot, system, transmit), handled only while in DMR mode. `interruptsDisableC6000Interrupts()` / `Enable` bracket code that must not be interrupted by them.
- `hrc6000Task` runs every 1 ms at normal priority and calls `hrc6000Tick()` in DMR mode.
- AMBE voice frames travel over the second link (hardware SPI1, page 0x03). The processor runs the codec: 27 bytes per 60 ms in, PCM out through I2S to the HR-C6000's DAC, and the reverse on transmit.
- The codec blob is called at fixed addresses (`application/include/dmr_codec/codec.h`): decode 0x08075955, encode 0x080754AD, encode-with-ECC 0x08075865. `codecIsAvailable()` checks the first word of the codec region; if the codec is missing the radio runs FM-only. **Its arguments must be asm operands** (r0 to r3, then the stack) and its work buffers 8-byte aligned: until 6 December 2026 neither was so in this port, and every DMR call crashed the radio inside the codec (section 18, trap 24).

---

## 7. Speaker and microphone audio

The audio amplifier has two possible sources, and the firmware keeps a flag (`audioPathFromFM`) for which is in use. `radioAudioAmp()` and `radioSetAudioPath()` in `radioHardwareInterface.c` apply it.

| Source | Used for | How it is switched on |
|---|---|---|
| FM receiver, analogue | FM reception | `FM_SW` high (stage power), `FM_MUTE` high, HR-C6000 line out off |
| HR-C6000 line out | DMR audio, beeps, voice prompts | `FM_MUTE` low, line out on (0xE2 bit 1) |

- The speaker mute is a PWM on `AF_SW`, not a simple on/off, to suppress clicks.
- Volume is an analogue control after these switches; the firmware cannot read or set it.
- A beep during FM reception switches the path to the HR-C6000 for the beep and back afterwards.
- Voice prompts do not play in FM mode, so `HRC6000SetLineOut()` temporarily puts the chip in DMR mode (0x10=0x6E) while a prompt plays.
- The microphone has no separate level signal; `VOX` (ADC) serves both VOX and the level meter.
- **Microphone power and GPS power are the same pin.** Turning the GPS "off" in the menu must not cut PA9 while the radio is in use.

---

## 8. Display

Driver: `application/source/hardware/ST7567_display.c` (drawing) and `ST7567_transfer.c` (hardware). API in `application/include/hardware/ST7567.h`.

- 128×64, one bit per pixel. The frame buffer is 1,024 bytes: 8 rows of 128 bytes, each byte a vertical strip of 8 pixels.
- Drawing calls change the buffer only. `displayRender()` sends it. `displayRenderRows(start, end)` sends some of the 8 rows.
- Shares SPI2 with the SPI flash; transfers run with interrupts masked.
- With a remote head fitted, the same drawing calls are sent to the head over a serial link instead.

Fonts:

| Name | Cell | Characters per line |
|---|---|---|
| `FONT_SIZE_1` | 6×8 | 21 |
| `FONT_SIZE_1_BOLD` | 6×8 | 21 |
| `FONT_SIZE_2` | 8×8 | 16 |
| `FONT_SIZE_3` | 8×16 | 16 |
| `FONT_SIZE_4` | 16×32 | 8 |

Useful calls: `displayClearBuf()`, `displayPrintAt(x, y, text, font)`, `displayPrintCentered(y, text, font)`, `displayPrintCore(x, y, text, font, align, inverted)`, `displayFillRect(x, y, w, h, inverted)`, `displayDrawRect`, `displayDrawFastHLine`, `displayDrawFastVLine`, `displaySetPixel`.

For an inverted (highlighted) line: `displayFillRect(…, false)` to paint the bar, then `displayPrintCore(…, true)` for the text.

The stock fonts cover Latin characters only (there is a separate Japanese character set build). Text with other characters will not render.

Backlight: `gpioSetDisplayBacklightIntensityPercentage()`. `displayLightTrigger(false)` wakes the backlight without a key press.

---

## 9. Controls

Code: `application/source/io/keyboard.c`, `buttons.c`.

### Front panel

A 4×3 matrix: rows are driven low one at a time, columns read.

| | Column 0 | Column 1 | Column 2 |
|---|---|---|---|
| Row 0 | Power | Alarm | P1 |
| Row 1 | P2 | P3 | P4 |
| Row 2 | Back | Down | Ent |
| Row 3 | Up | — | — |

How they reach the application:

| Front key | Becomes |
|---|---|
| Ent | `KEY_GREEN` |
| Back | `KEY_RED` |
| Up / Down | `KEY_FRONT_UP` / `KEY_FRONT_DOWN` |
| P4 | `KEY_STAR` |
| Power | `KEY_POWER` |
| Alarm | `BUTTON_ORANGE` |
| P1 | `BUTTON_SK2` (the "function" modifier) |
| P2 | `BUTTON_SK1` |

### Microphone keypad

Two analogue voltages, one for the row and one for the column: `row = 4 − (adcRow / 800)`, `col = adcCol / 1000`. Layout:

```
 1    2    3    A
 4    5    6    B
 7    8    9    C
 *    0    #    D
 X  Green  Up  Down
```

Holding **D** latches the SK2 modifier. Number keys also enter letters by repeated presses, as on a phone.

### Rotary encoder

Interrupt on pin A; direction from pin B. Each step produces `KEY_ROTARY_INCREMENT` or `KEY_ROTARY_DECREMENT` with both "up" and "press" event bits set.

### What a menu screen actually receives

`menuSystem.c` translates keys before a screen sees them. In menu screens (anything except the channel and VFO screens):

| Physical | Screen sees |
|---|---|
| Rotary | `KEY_RIGHT` / `KEY_LEFT` |
| Front Up / Down | `KEY_UP` / `KEY_DOWN` |
| Microphone B / C | `KEY_RIGHT` / `KEY_LEFT` |
| Microphone A | `KEY_RED` |

On the channel and VFO screens the rotary becomes `KEY_UP` / `KEY_DOWN` instead.

Event tests: arrows repeat and are tested with `KEYCHECK_PRESS`; Green and Red are tested with `KEYCHECK_SHORTUP` (fires on release of a short press); a held key is `KEYCHECK_LONGDOWN`. The release after a long press does *not* count as a short-up.

Keys a menu screen does not get, or does not get as keys:

| Physical | What happens |
|---|---|
| Back, held | Taken by the main loop in every menu: all menus are closed and the channel screen shown. The screen is not told |
| Microphone A, held | Arrives as `KEY_RED` held. It is not the same as Back held |
| P1, short | The button `BUTTON_SK2_SHORT_UP`, with no key in the event |
| Microphone D, short | The same: the main loop turns it into `BUTTON_SK2_SHORT_UP`. Held, it latches SK2 |
| P4 | Read as the `*` key by the keyboard driver, so it goes through multi-tap like `*` on the microphone |

**Letters (multi-tap).** With `keypadAlphaEnable` set, the driver (`io/keyboard.c`) turns the digit keys and `*` into characters from `keypadAlphaMap`: key 2 is `abc2ABC`, key 0 is `0` and a space, key 1 is `1.!,@-:?()~/[]#<>=*+$%'` and more. Each press gives the character reached, with the event `KEY_MOD_PREVIEW`. The final character comes with `KEY_MOD_PRESS` alone, one second after the last press, or at once when a different key goes down (before that key's own event). The release of the key arrives as the key itself with `KEY_MOD_UP`. `keyboardReset()` clears `keypadAlphaEnable` and any waiting letter.

### Remote head

If column 2 of the key matrix reads low at start-up, a detached front panel is assumed. The rotary pins become USART3 and the head sends keys, microphone keypad position, rotary steps and GPS characters as three-byte messages (`'K'`, `'M'`, `'G'`). The display is sent to it. Code: `application/source/interfaces/remoteHead.c`. Anything that reads keys or draws goes through this automatically, provided it uses the normal keyboard and display calls.

### LEDs

There is no LED GPIO on this radio. `LedWrite()` only records the state.

---

## 10. Analogue inputs

ADC1 converts nine channels one after another, one conversion per interrupt, about 1 ms for the whole set. Results go to `adcVal[channel][sample]` with 8 samples kept per channel (`application/source/interfaces/adc.c`).

| Index | Input | Read with |
|---|---|---|
| 0 | Microphone keypad row | `adcGetMicRow()` |
| 1 | Microphone keypad column | `adcGetMicCol()` |
| 2 | Supply voltage | `adcGetBatteryVoltage()`: counts / 21.3, in tenths of a volt |
| 3 | Microphone level | `adcGetVOX()`: converted to 0.2 dB steps |
| 4 | RSSI VHF | `adcGetVHFRSSI()` |
| 5 | RSSI UHF | `adcGetUHFRSSI()` |
| 6 | Noise VHF | `adcGetVHFNoise()` |
| 7 | Noise UHF | `adcGetUHFNoise()` |
| 8 | Processor temperature | `getTemperature()` |

Each input is sampled about 1,000 times a second, which is far too slow for audio.

**No forward or reflected power reaches the processor, so firmware cannot measure SWR** (checked 9 December 2026). All 16 external ADC pins of the STM32F405 are already used: the 8 in this table, the 2 in the ADC2 note below, PA4/PA5 as DAC outputs, PC0–PC2 as HR-C6000 interrupts and PC4 as `RF_APC_SW`. None of them carries a power detector. Whatever detector the transmit power loop has stays in the analogue circuit after DAC 2. Reading it would take a hardware change and a free ADC pin, and there is no free ADC pin.

**ADC2 is initialised by the stock firmware and never used by it.** Its pins are PC3 (`RX_2T/5T`) and PA2 (`QT/DQT_IN`). `MX_ADC2_Init()` in `Core/Src/main.c` sets it up for one software-started conversion and selects **channel 2 (PA2)**, not channel 13.

**The port uses ADC2 for receive audio** (`application/source/interfaces/rxAudioAdc.c`). It programs the registers directly and leaves the HAL handle `hadc2` alone:

- channel 13 (PC3), 12-bit, sample time 144 cycles;
- started by TIM2's update event (TRGO), 8,000 times a second;
- results moved by DMA2 stream 3 into a circular buffer of two 160-sample halves, with an interrupt at each half.

The ADC clock is PCLK2 / 8 = 4.5 MHz, so one conversion takes (144 + 12) / 4.5 MHz = 35 µs, well inside the 125 µs between samples. The longest sample time (480 cycles, 109 µs) would be too close. PA2 is still unread.

---

## 11. Timers, interrupts and DMA in use

| Resource | Used for |
|---|---|
| TIM3 ch 1 | Backlight PWM (period 3000) |
| TIM4 ch 1 | Speaker mute PWM (period 100) |
| TIM2 | **Port:** 8 kHz trigger for ADC2 (update event as TRGO, no interrupt) |
| TIM6 | APRS transmit bit clock, 1200 Hz while a packet goes out: the position beacon and, in the port, messages. Its interrupt writes the HR-C6000 tone registers over SPI |
| TIM14 | 1 ms HAL tick (`uwTick`, `ticksGetMillis()`), priority 3, above FreeRTOS's mask (5), so it runs inside critical sections. Also decrements the keypad and button timers. **Port:** its handler is a naked wrapper in `Core/Src/stm32f4xx_it.c` that hands the interrupted stack frame to `hangRecorderTick()` (section 18, trap 10) |
| DMA1 stream 0 | I2S receive |
| DMA1 stream 5 | I2S transmit |
| DMA2 stream 2 | USART1 receive (GPS) |
| DMA2 stream 3 | **Port:** ADC2 samples (channel 1), circular, half and full interrupts |
| TIM8 ch 3 | **Port:** PWM on PC8 (AF3) while the PC's sound is transmitted (`pcTxPwm.c`): 64 kHz carrier, an update every 8 periods (8 kHz). Off, its clock stopped, at all other times. Also the FM TX Test page |
| DMA2 stream 1, channel 7 | **Port:** TIM8_UP to `TIM8->CCR3`, circular over 128 half-words, half and full interrupts at priority 5 (`DMA2_Stream1_IRQHandler`) |
| DMA1 streams 1, 3 | USART3 (remote head) |
| EXTI 0, 1, 2 | HR-C6000 interrupts |
| EXTI 10 | Rotary encoder |

All application interrupts are at priority 5, the highest level from which FreeRTOS calls are allowed. TIM14 is at 3.

Free, as far as the source shows: I2C1 (configured, unused), TIM1, TIM5, TIM7, TIM9–TIM13, and the DMA2 streams other than 1, 2 and 3.

**There is no watchdog.** The hardware watchdog modules are not compiled in, and `watchdogRun()` is an empty function on this radio. A loop that never returns hangs the radio until power is removed; a loop that runs for seconds only freezes the display and keys for that long.

---

## 12. Power

- Supply is the vehicle 13.8 V; "battery voltage" in the code is that supply.
- **The power button does not cut power.** `powerDown()` saves settings, writes the pattern 0x00FF to backup RAM and resets the processor. After reset, `applicationStandbyPowerLoop()` sees the flag, drops the clock to a crawl, turns off GPS/microphone power and waits for the power key. Pressing it clears the flag and resets again into normal operation.
- Consequence: the radio is only truly off when the supply is disconnected, and a "power cycle" from the button is a processor reset, not a cold start of the whole board.
- **Turned on by the supply** (15 December 2026, unproven on the radio): with `BIT_POWER_ON_WITH_DC` set the pattern written is 0xDCFF, and the standby loop starts the radio when it finds it after a power-on or brown-out restart (`RCC->CSR`, `PORRSTF` or `BORRSTF`). The loop reads and clears the restart flags on every start.
- Settings are saved on power-down and periodically by `settingsSaveIfNeeded()`. Pulling the supply can lose recent changes.

---

## 13. Storage

### SPI flash (16 MB)

Accessed through `SPI_Flash_read()` / `SPI_Flash_write()` (`application/source/hardware/SPI_Flash.c`). The firmware refuses to start normally unless the chip identifies as a 25Q128.

The layout is the GD-77's two memories laid end to end. The GD-77 had a separate EEPROM and flash chip; here both are regions of the one flash chip:

- **"EEPROM" region:** `EEPROM_Read/Write` call the flash functions with no offset, so GD-77 EEPROM addresses are used as they are.
- **"Flash" region:** GD-77 flash addresses have `FLASH_ADDRESS_OFFSET` (128 KB, 0x20000) added. The constants in `codeplug.c` are the GD-77 values; the code adds the offset at each call.

| Actual address | Constant in the source | Contents |
|---|---|---|
| 0x000E0 | 0x00E0 | General settings, callsign, DMR ID |
| 0x01400 | 0x1400 | DTMF signalling |
| 0x01588 | 0x1588 | APRS configurations (stock beaconing) |
| 0x02F88 | 0x2F88 | DTMF contacts |
| 0x03780 | 0x3780 | First bank of channels |
| 0x0604B | 0x6000 + 0x4B | **Firmware settings block** (`nonVolatileSettings`), magic number 0x477A |
| 0x07500 | 0x7500 | Boot screen text, password, VFO channels |
| 0x08000 | 0x8000 | Zones |
| 0x10000 | 0x10000 | Working copy of the calibration table (512 bytes) |
| 0x50000 | 0x30000 + offset | DMR ID database |
| 0x9B1B0 | 0x7B1B0 + offset | Remaining channel banks |
| 0xA7620 | 0x87620 + offset | Contacts |
| 0xAD620 | 0x8D620 + offset | Receive group lists |
| 0xAF400 | 0x8F400 + offset | Voice prompts |

The upper part of the chip was not mapped. The DMR ID database has a second location at 0xD8000 (0xB8000 + offset) and can be large, and GPS logging also writes to flash. Before storing new data anywhere, check the DMR ID code in `application/source/user_interface/uiUtilities.c` and the logging code in `application/source/interfaces/gps.c` for the ranges they use.

### Calibration

- The factory calibration is in the flash chip's **security registers**, a separate area that normal flash writes cannot touch. `SPI_Flash_readSecurityRegisters()` reads it.
- At start-up `calibrationInit()` reads the working copy at 0x10000. If the marker bytes are missing it copies the factory table there.
- The calibration menu edits the working copy only. The factory data stays intact, so calibration can always be restored.
- The 512-byte layout (`CalibrationData_t` in `application/source/functions/calibration.c`) has 9 UHF and 5 VHF frequency points for: transmit power at four levels, receiver tuning voltage, squelch open/close thresholds, CTCSS and DCS deviation, and modulation gains for FM and DMR. Many bytes are still marked unknown.
- Calibration tables are indexed in 10 MHz steps from 400 MHz (UHF) and 9.5 MHz steps from 136 MHz (VHF), with linear interpolation between points.

### Settings

`nonVolatileSettings` (`application/include/functions/settings.h`) is one struct saved as a block. Change a field with the `settingsSet(field, value)` macro, which also marks the block dirty. Option flags are bits tested with `settingsIsOptionBitSet()`. Adding a field changes the struct size; the magic number guards against loading an old layout.

---

## 14. Getting received FM audio into the processor

The decoders of the port (APRS, 5-Tone, DTMF, Morse) need the receiver's audio as samples. The speaker audio on this radio is analogue and never passes through the processor, so it has to be fetched. There are two candidate routes; the port implements both and chooses between them at run time (`application/source/functions/fmAudioTap.c`).

### Route 1: the HR-C6000 codec over I2S

**What the handheld does.** On the MD-UV380, setting bit 7 and clearing bit 6 of codec register 0xE0 makes the HR-C6000 deliver received FM audio over I2S. TA8BMO's decoders rely on that.

**On the MD-9600.**

- `HRC6000SetFMRx()` already writes 0xE0=0x89, which *is* "bit 7 set, bit 6 clear".
- The chip is in FM mode with "FM receive" turned on, and it detects CTCSS/DCS, so it does have the received signal internally.
- **On the radio (V5), a build that used only this route never decoded an APRS packet on valid traffic.** Which part failed (no I2S clock, silence on the selected input, or a level problem) was not measured. The diagnostics page shows all three for the next attempt.

### Route 2: pin PC3 through ADC2

Pin PC3 is labelled `RX_2T/5T` and wired to ADC2 channel 13. Two-tone and five-tone are in-band signalling in the same audio range as APRS, so if the name is accurate this pin carries received audio straight to the processor *(inferred, untested)*.

The port samples it at 8,000 samples a second (section 10) in 160-sample blocks. Each block is stripped of its DC level (a one-pole high-pass at about 20 Hz, primed with the first block's mean) and multiplied by 16 to bring 12-bit samples to the 16-bit range the decoders were written for.

This route does not touch the HR-C6000, so it cannot disturb DMR, beeps or voice prompts.

**On the radio (V5), the build with both routes decodes APRS.** The user reported it working on 5 December 2026. Which route Auto settled on was not reported; because the codec-only build decoded nothing, it is very probably this one *(inferred)*.

Still unknown, and readable from the diagnostics page: the level and DC bias on the pin, whether the signal is there on revisions V1, V2 and V4, whether it is before or after de-emphasis, and whether it is gated by the squelch or mute lines.

### How the port chooses

- The decoders listen to one route at a time, ADC first.
- A route that stays silent (level under 32) for 300 ms after the squelch opens, while the other has sound (level 96 or more), is abandoned mid-reception.
- If both had sound in the previous squelch opening and nothing has decoded yet, the routes alternate, one opening each.
- A certain decode (`fmAudioTapNoteDecode()`: an APRS packet with a good checksum, a call-log entry, a stored Morse message) marks the route as proven and fixes it. Once ADC is proven the codec register is never touched again.
- Auto / ADC / Codec can be forced on the diagnostics page until power-off.

Capture runs only in FM receive with the squelch open (or with Force on, from the diagnostics page). The codec route also stands aside for voice prompts.

### A third listener: the PC

Since link version 6 the block that the decoders are handed is also handed to `usbAudio.c`, for the OpenGD77 Companion to play, while the speaker is on for the receiver and the radio is not transmitting. It is whatever route the decoders are on at that moment. **Nobody has listened to either route**: the decoders need tones to be there, a listener needs a voice to sound like one. Whether PC3 is before or after de-emphasis, how much hum and hiss it carries, and what the codec route carries at all on V5 decide how it sounds, and the Companion has a de-emphasis it can switch off for that reason. Until one route has been proved by a decode, Auto goes from one to the other at each squelch opening when both showed a level; with the sound on, that would be heard. If it is, the fix belongs here (hold the route the PC is listening to), not in the Companion.

A DMR call's sound for the PC does not come this way: it is taken in `soundRefillData()` (`sound.c`), where the decoded samples go to the C6000's converter.

### Reading the result on the radio

Menu → Logs → APRS Log, then hold Ent. The page shows the level on both routes, the raw DC level of PC3, whether the HR-C6000 was clocking I2S, and which route is in use. The meaning of each line is in [aprs_port.md](aprs_port.md).

---


## 15. Firmware architecture

### Tasks

| Task | Stack | Priority | Does |
|---|---|---|---|
| Default task → `applicationMainTask()` | 8,192 bytes | normal | Everything not listed below: keys, UI, squelch, GPS, settings |
| `hrc6000Task` | 5,000 bytes | normal | DMR protocol tick every 1 ms |
| `beepTask` | 1,000 bytes | high | Beeps and melodies |

### Main loop

One pass per millisecond, paced at the end of the loop by waiting for the tick to advance. A pass that takes longer simply delays the next. Each pass: USB commands, timer callbacks, supply check, read keys/buttons/rotary into a `uiEvent_t`, call the current screen, squelch check, voice prompts, melody, VOX, GPS, APRS beaconing, save settings if due.

Anything called from the loop must return quickly. For periodic work, compare `ticksGetMillis()` against a saved time, or use `ticksTimerStart()` / `ticksTimerHasExpired()`, or `addTimerCallback()` (at most 8 pending).

**How long a pass can take**, read from the code by a reviewer on 6 December 2026, not measured. It matters to anything that must be served many times a second, as the sound for the PC must (its queue holds 80 ms):

| What | About | Where |
|---|---|---|
| An idle pass | 1 ms, paced | `applicationMain.c`, the end of the loop |
| A full redraw of the display | 2 ms on the wire, in a critical section | `ST7567_transfer.c` |
| The same with a remote head on the serial port | 42 ms | `remoteHead.c` |
| The delay before an APRS packet | 50 ms | `aprs.c` |
| A settings save, each flash sector | 80 to 560 ms: on leaving an options menu, at power-off, from the CPS. Not from the loop itself on this radio | `SPI_Flash.c`, `settings.c` |
| A scan resuming on a DMR channel | up to 1.2 s | `uiChannelMode.c` |
| The beacon's, or a message's, wait for a clear channel | up to 2 s | `aprs.c`, `aprsBeaconingSendBeacon()` and `aprsSendInfoField()` |

The processor runs at 72 MHz.

What the loop does around the call to the current screen, which the screen's own source does not show:

- **Before:** Back held, in any menu, closes all menus (above). SK2 with a digit held clears a quick-key.
- **After:** `keyBeepHandler()` plays the key beep for the event, on a key's release and on a long press, if the event still has a key in it. That replaces any beep the screen started for the same key. A screen that beeps for itself, or that has just keyed the radio, sets `ev->keys.key` and `ev->keys.event` to zero.
- **While an APRS packet goes out** (`aprsTxProgress` not `APRS_TX_IDLE`) on a channel that has an APRS configuration, keys are not read at all and `keyboardReset()` is called on every pass. On a channel without one, keys are read as usual. Either way the packet ends in `aprsBeaconingTick()`, at the end of the loop, which unkeys the radio.
- `keyboardReset()` also runs whenever a screen is pushed or popped.

### Screens and the menu system

Every screen is one function: `menuStatus_t name(uiEvent_t *ev, bool isFirstRun)`. It is called once with `isFirstRun = true` when shown, then on every pass of the main loop. `ev->hasEvent` says whether anything happened; `ev->events & KEY_EVENT` and `ev->keys` carry the key.

Screens are held on a stack: `menuSystemPushNewMenu(id)` to open one, `menuSystemPopPreviousMenu()` to go back, `menuSystemGetCurrentMenuNumber()` to ask which is showing.

To add a screen (all in `application/source/user_interface/menuSystem.c` and `application/include/user_interface/menuSystem.h`):

1. Add an identifier to `enum MENU_SCREENS`, before `NUM_MENU_ENTRIES`. Screens reachable by quick-key must go above the marked line and have an ID below 32.
2. Declare the function in `menuSystem.h`.
3. Add `{ function, NULL, NULL, 0 }` to `menuFunctions[]` **at the same position** as in the enum, and a `NULL` at the same position in the `menuDataGlobal.data` initialiser. The three lists must stay in step; the port added a compile-time check that `menuFunctions` has `NUM_MENU_ENTRIES` entries.
4. To list it in the main menu, add `{ stringIndex, SCREEN_ID }` to `mainMenuItems[]`. `stringIndex` is the position of the label in the language string table.

Worked examples: `application/source/user_interface/menuUserManual.c` is the simplest (a list and a scrolling page); `menuLogs.c` is one screen with several pages behind it, which avoids adding an entry to the three tables for each page.

### Text and languages

Screen text comes from `currentLanguage->…`, a struct of fixed-length strings (`stringsTable_t` in `application/include/user_interface/languages/uiLanguage.h`, 17 bytes each). English is built in; one more language can be merged in at flash time from a `.gla` file. **Inserting a string in the middle changes the table layout and breaks every existing `.gla` file.** The port adds its four menu labels at the very end instead (strings 275 to 278: Logs, User Manual, Radio Setup, 5T Contacts) and gives the second-language slot English defaults for them, so an existing `.gla` file, being shorter, leaves them as they are. Everything else on the new screens is plain English literals.

### Sound

`soundSetMelody(MELODY_…)` queues a beep or melody. Melodies are arrays of frequency/duration pairs ending in −1, −1. The beep task plays them through the HR-C6000 (section 6, Tones).

### What else is already in the stock firmware

- **APRS beaconing (transmit only)**: `application/source/functions/aprs.c`, options screen `menuAPRSOptions.c`, under Options. Position from GPS or fixed, smart beaconing, 1200 and 300 baud.
- **Hotspot mode** (MMDVM over USB): `hotspot.c`.
- **Satellite tracking**: `satellite.c`, `menuSatelliteScreen.c`.
- **GPS**: NMEA parser in `application/source/interfaces/gps.c`; position in `gpsData`, fix flag `GPS_STATUS_HAS_FIX`. Own position when there is no GPS is `nonVolatileSettings.locationLat/Lon` in a fixed-point format decoded by `latLongFixed32ToDouble()`; `SETTINGS_UNITIALISED_LOCATION_LAT` means not set.

---

## 16. USB

- Runs as a USB serial (CDC) device: vendor 0x1FC9, product 0x0094, "OpenMD9600 Transceiver".
- `tick_com_request()` in `application/source/usb/usb_com.c` handles the CPS protocol. Commands are single letters: `R` read, `W`/`X` write, `C` command, `D` debug.
- Read areas: 1 = SPI flash, 2 = "EEPROM", 5 = processor flash, 6 = **display buffer** (a screenshot), 7 = audio buffer, 9 = radio info, 10 = flash security registers (factory calibration).
- `USB_DEBUG_printf()` exists for debug text over the same port.
- `CDC_Receive_FS()` (`USB_DEVICE/App/usbd_cdc_if.c`) runs in interrupt context, one USB packet of up to 64 bytes at a time. It routes each packet: hotspot mode first, then a CPS request part-way in, then the APRS link (`aprsKissUsbReceive()`, a packet starting with `C0` or continuing a KISS frame), then the CPS. *Checked in the PC test only.*
- `CDC_Transmit_FS()` copies the bytes and returns at once, or `USBD_BUSY` while the PC has not collected the previous transfer, for ever if no program has the port open. Never wait on it. It now returns `USBD_FAIL` when the class data is not there yet, where it would have dereferenced a null pointer.
- During a session with the OpenGD77 Companion (it has said `HELLO`) the radio sends without being asked: a `STAT` line with its two lights (`LedRead()`), its signal in dBm (`trxGetRSSIdBm()`) and its power setting, up to ten times a second. Never otherwise, and not for a second after a CPS request. *Checked in the PC test only.*
- Since link version 6 (after v1.2) the radio also sends, to a Companion that has asked with `AUDIO on`, what it is playing: 50 KISS frames a second of 163 bytes before escaping (`usbAudio.c`, filled in the two audio interrupts, emptied one frame a pass by `aprsKissTick()`). About 8,100 bytes a second, where everything else on the link together is a few hundred. Never without that request, not within a second of a CPS request, and off when the session ends. *Checked in the PC test only.*
- The driver-dependent device name: the OpenGD77 driver installed by the CPS makes Windows show the port as "OpenGD77 (COMn)", the same for every OpenGD77 radio. The radio's own USB product name is "OpenMD9600 Transceiver". The baud rate, parity and DTR the PC sets are ignored (`CDC_Control_FS()` does nothing with them).

Reading the display buffer and writing the audio buffer over USB are useful hooks for testing without a debugger.

---

## 17. Building and flashing

### Build

The upstream project is an STM32CubeIDE project. A plain Makefile was written for it in this workspace: [md9600/Makefile](../md9600/Makefile).

```
cd md9600
make HW=5        # one revision: 1, 2, 4 or 5
make all-hw      # all four
make hosttest    # run the decoders, the audio hub and the Logs screens on the PC
make clean
```

Output: `md9600/build/HW_V5/MD9600_firmware_V5HW.bin` (and likewise for the others). The compiler is Arm GNU Toolchain 14.3 in `toolchain/`, put there by [scripts/fetch-toolchain.sh](../scripts/fetch-toolchain.sh); no system install is needed.

Compiler flags (from the CubeIDE configuration): `-mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -std=gnu11 -Os -ffunction-sections -fdata-sections --specs=nano.specs`, defines `USE_HAL_DRIVER STM32F405xx PLATFORM_MD9600 MD9600_VERSION_n`.

Two things the Makefile does that the IDE did differently:

- It generates the 297,904-byte all-0xFF codec placeholder itself. Upstream uses a prebuilt `codec_cleaner` tool as a post-build step for the same result.
- The source needed one fix for GCC 14: calls into the codec used `BL <address>`, which the newer linker rejects. They are now `LDR R12, =address|1` / `BLX R12` in `application/source/dmr_codec/codec_interface.c`.

### How an image gets onto the radio

Tool: `tools/opengd77_stm32_firmware_loader.py` (needs the Python `pyusb` package).

```
python3 opengd77_stm32_firmware_loader.py -m MD-9600 -s <donor> -f <firmware.bin> [-L <language.gla>]
```

What it does, in order:

1. Optionally merges a `.gla` language file into the image's second-language slot (found by the tag `GD77LANG`).
2. Reads the AMBE codec from the **donor**, TYT's official firmware `MD9600-CSV(2571V5)-V26.45.bin`: 0x48BB0 bytes at file offset 0xC2C7C, decrypted with a 1,024-byte XOR table, and written into the image at offset 0x6937C. Without a donor the radio is flashed FM-only.
3. XORs the whole image with the same table, because TYT's bootloader decrypts what it receives.
4. Talks to TYT's bootloader over USB DFU (vendor 0x0483, product 0xDF11), erases from 0x0800C000 upward and writes 1,024-byte blocks.

The donor's path is remembered in `~/.gd77firmwareloader.ini`, so `-s` is only needed once.

The bootloader region is never erased, so a bad build is recovered by putting the radio back in firmware update mode and flashing a known-good image. Official OpenGD77 images are at <https://www.opengd77.com>.

### Checking an image before flashing

- Size around 770 KB.
- First four bytes (initial stack pointer) = `FC FF 01 20` (0x2001FFFC).
- Bytes 0x6937C to 0xB1F2B all 0xFF.
- The build's `size` output and the `.map` file show how close code is to the codec and how much RAM is left.

### Testing without the radio

[md9600/hosttest/](../md9600/hosttest/) compiles chosen firmware source files for the PC against small stand-in headers for the hardware. It is worth extending for any new feature whose logic can be separated from the hardware: it found real bugs in the port before anything was flashed, among them one that is also in the handheld source (the Morse decoder going deaf after a 5-Tone or DTMF tone). It now covers the four decoders, the call log, the audio hub with both routes simulated, and the Logs screens.

---

## 18. Traps, collected

1. **Wrong hardware revision build** will not tune. Check the firmware info screen.
2. **`SPI0…` calls can fail silently** when the HR-C6000 task holds the link. Check return values.
3. **`soundStartDMA()` hung the radio** if the HR-C6000 was not clocking I2S. Its waits are bounded since 6 December 2026, and a start with no clock returns false (section 6, Audio link).
4. **`.ccmram` variables are uninitialised** and live in main RAM on this radio.
5. **Main RAM is nearly full** (about 8 KB left in the port build). New static data of more than a few KB needs CCM RAM enabled, or something else trimmed. Each entry in the three menu tables also costs main RAM, which is why Logs and Radio Setup are single screens with several pages.
6. **Code must fit below 0x0807537C.**
7. **DAC 2 is shared** between VHF receive tuning and transmit power.
8. **PA9 powers the microphone as well as the GPS.**
9. **PA13/PA14 are both SWD and receiver power.** No debugger without consequences.
10. **No watchdog.** Since 6 December 2026 the port has a flight recorder in its place (`functions/hangRecorder.c`): if the main loop does not come round for 10 seconds, the TIM14 interrupt records the address the processor was at and restarts the radio; the fault handlers, which looped for ever, record the faulting instruction and the fault registers and restart. The record is kept in the last 32 bytes of the battery-backed RAM and shown at the top of Menu > Firmware info (kind, count, `I2S` misses; then PC and LR in hex), Green there clears it. Decode an address with `arm-none-eabi-addr2line -f -e <the build's .elf> <address>`, using the `.elf` of the very build that was on the radio. A stuck interrupt of priority 3 or higher, or code with every interrupt off, still needs the supply pulled.
11. **The power button is a reset into a sleep loop**, not a power cut.
12. **Language table changes break `.gla` files**, unless the new strings go at the very end.
13. **The three menu tables must stay in the same order.**
14. **Remote head changes the pin use of the rotary encoder** to a serial port; do not read those pins directly.
15. **Frequencies are in 10 Hz units.**
16. **Only the left I2S channel carries audio**, at even buffer indices.
17. **Voice prompts force the HR-C6000 into DMR mode briefly**, even in FM. Anything using the codec during FM must stand aside while a prompt plays (`voicePromptsIsPlaying()`).
18. **OpenGD77's licence forbids commercial use** of source or binaries.
19. **Codec register 0xE0 is rewritten on every change between receive and transmit.** Code that saves and restores it must not restore during transmit: that switches the microphone off (section 6).
20. **A beep is SPI traffic to the HR-C6000**, and the APRS transmit interrupt uses the same link without retrying. No beeps while a packet goes out (section 6, Tones).
21. **The main loop beeps for a key after the screen has handled it**, replacing the screen's own beep, and **keeps Back held for itself** (section 15, Main loop).
22. **`keypadAlphaEnable` is cleared by `keyboardReset()`**, which runs at every screen change and throughout an APRS packet. A screen that types sets it on every pass.
23. **Variables with a non-zero initial value make the `.bin` longer**: `.data` is stored after the codec area. Start them at zero.
24. **GCC 14 drops local register variables that an asm statement does not name as operands**, and does not know what a call made from inside an asm clobbers unless told. The stock codec calls relied on both and handed TYT's codec garbage pointers; the codec's byte-array work buffers also fell on odd addresses. Any inline asm that calls code must take its arguments as operands and declare r0 to r3, r12, lr, the flags, memory and the FPU registers clobbered (`codec_interface.c`). Disassemble to check: `arm-none-eabi-objdump -d` on the `.elf`.

---

## 19. Open questions

- The receiver's audio played on a PC (link version 6, not yet flashed): what do the two routes sound like, is PC3 before or after de-emphasis, and does Auto change route between overs while someone listens? (Section 14.)
- APRS decodes on the V5 radio with the two-route build. Which route is in use (`Src` line of the diagnostics page), and what are `ADC lvl` and `dc` there? Does PC3 (`RX_2T/5T`) carry audio on V1, V2 and V4? (Section 14.)
- Why did the I2S route deliver nothing usable on the V5 radio: no clock, a silent codec input, or level?
- What do bits 5 and 4 of codec register 0xE0 do?
- APRS message sending was tested on V5 before v1.1 was published. Not reported separately: whether the key beep stays off during a packet, and whether, on v1.0, keying with the squelch open really left the microphone off, as the code says.
- Which synthesiser parts exactly are the "SKY" and "TI" chips? The source names only the families.
- A newer OpenGD77 release (20260131) exists. This work is on 20240908 because the TA8BMO code is written against it. What changed for the MD-9600 in between has not been looked at.
