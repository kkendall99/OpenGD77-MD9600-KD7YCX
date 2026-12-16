# Satellites

A build plan, written 15 December 2026. **Step 1 of section 10 is built (16 December 2026, uncommitted, the Companion only): section 15 says what was built and what the checks showed. The same day a click on a pass was made to put the radio on the satellite and follow its Doppler shift, with the firmware as it is: section 16.** **Steps 2 to 4 (`TRACK`, Arm, APRS through a satellite, being told, the API) were built the same afternoon, firmware and Companion, uncommitted and not flashed: section 17, which also says where the build differs from sections 6 to 11.** It puts OpenGD77's satellite feature (where each satellite is, when it passes, and the Doppler-corrected frequencies) on a new **Satellites** tab of the OpenGD77 Companion, for FM voice and for APRS through a satellite. The version numbers are the user's to set.

- Section 2 is what the firmware does today, read from its source.
- Section 6 is the one new thing the radio has to learn (link version 17).
- Section 11 lists what is the user's to decide, each choice with a recommendation.
- Section 13 lists what only the radio and a real pass can answer.

Three words mark how firm a statement is, as in the Companion's `development.md`: *read* (in the source or on the page named, 15 December 2026), *proposed* (the design to build unless something found on the way changes it), *unknown* (only the radio or a pass can answer).

---

## 1. What is asked, and the short answer

The user, 15 December 2026: "replicate the satellite location and doppler feature that's within the OpenGD77 firmware. This new feature will be a new tab in the companion program", and "make sure this feature not only works with audio but with APRS as well."

**It can be done, and most of it needs no new firmware.**

| Part | Where it is done | New firmware? |
|---|---|---|
| Orbit data, pass times, where the satellite is in the sky, the corrected frequencies | The Companion. A PC has the clock, the arithmetic and the screen for it | No |
| Putting the radio on the satellite at the start | The existing `TUNE` request (link 9, in every release since v1.5) | No |
| Following the Doppler shift through a pass | One new request, `TRACK` (section 6). `TUNE` is too heavy to repeat every few seconds | **Yes, link version 17** |
| Voice: hearing and talking through the satellite | The Companion's Listen and PTT keys, and the radio's own microphone, as on any frequency | No |
| APRS: packets heard, a beacon and messages through the satellite | The radio's decoder and transmitter as they are; the Companion gives its packets the satellite's path | No |

So the tab can be handed over in two steps: first the predictions and the sky view, which work with no radio connected at all; then tracking, with new firmware.

---

## 2. How the firmware does it

All *read* in the source. The MD-9600 build has this screen too (Menu, Satellite); it says the list is empty until the CPS has loaded orbit data.

### 2.1 Where it is

| File | What it holds |
|---|---|
| [satellite.c](../md9600/MD9600_firmware/application/source/functions/satellite.c), [satellite.h](../md9600/MD9600_firmware/application/include/functions/satellite.h) | The orbit arithmetic, the pass finder, the data structures |
| [menuSatelliteScreen.c](../md9600/MD9600_firmware/application/source/user_interface/menuSatelliteScreen.c) | The screen: four views, the keys, the once-a-second retune, the alarm |
| [uiTxScreen.c](../md9600/MD9600_firmware/application/source/user_interface/uiTxScreen.c) | Transmitting from the satellite screen: tone, arm tone, the APRS beacon |
| [aprs.c](../md9600/MD9600_firmware/application/source/functions/aprs.c), `aprsBeaconingPrepareSatelliteConfig()` | The path and SSID an APRS beacon through a satellite carries |
| [usb_com.c](../md9600/MD9600_firmware/application/source/usb/usb_com.c) | The CPS setting the clock, which clears the predictions and reads the orbit data again |

### 2.2 The data

- **Up to 25 satellites**, kept in the codeplug as one block of custom data (`CODEPLUG_CUSTOM_DATA_TYPE_SATELLITE_TLE`, 100 bytes a satellite). Only the CPS writes it.
- For each: a name of 8 characters; the two lines of its orbital elements (a "TLE", or "keps"), packed 4 bits to a character; **three pairs of frequencies** in Hz (voice, APRS, and a third the screen calls "CW Rx"); the voice pair's CTCSS tone and its **arm tone**; and 24 bytes of "additional data" that hold the APRS path.
- The CPS builds the block from a file of its own, `satellites.txt` (catalogue number, name, the three pairs, tone, arm tone, APRS path), and orbital elements it downloads. Uploading also sets the radio's clock. (OpenGD77 user guide.)
- The radio must have its location and the date set. The screen sends the user to those pages when they are missing.

### 2.3 The working out

- The method is AMSAT's **PLAN-13** (James Miller, G3RUH), in single-precision arithmetic: Kepler's equation solved by Newton's method, the slow turning of the orbit from the Earth's flattening (J2), drag as a straight-line term from the elements' decay rate. The drag figure most trackers use (B*) is not used.
- From the satellite's place and speed and the observer's place on a WGS-84 Earth (height taken as 0), it gets **elevation**, **azimuth**, and the **range rate**: how fast the satellite is coming or going.
- **Doppler:** shift = frequency × range rate / 299,792 km/s. The receive frequency is moved by minus the shift and the transmit frequency by plus the shift, so that the satellite hears the nominal frequency.
- The user guide gives the pass times as "usually accurate to around +/- 5 seconds" and asks for fresh elements daily if practical.

### 2.4 Finding passes

- For each satellite, from now to 24 hours ahead, at most 14 passes.
- It steps the clock 256 s at a time (1,024 s while the satellite is more than 30° under the horizon). Once it finds the satellite up, it halves the step back and forth down to 1 s to find the rise; then the same for the set. The next search starts 30 minutes after that set.
- Maximum elevation is worked out only when it is shown: the middle of the pass, then 2 s steps while the elevation still rises.
- When a pass is over, that satellite's passes are worked out again. A change of location or of the clock clears them all.
- It is done a few hundred steps at a time between passes of the main loop, with the processor's clock raised, behind a "Predicting" bar.

### 2.5 The four views

| View | What it shows | Keys |
|---|---|---|
| All passes | The soonest passes of all satellites, three to a screen: name, rise time, maximum elevation. A bar marks one that is up now | Up, Down; Green picks the satellite; SK2 with Green sets the alarm |
| Live | Name, which frequency pair, azimuth, elevation, `R:` and `T:` with the corrected frequencies, the header's signal meter | 1 voice, 2 APRS, 3 the third pair; Left, Right squelch; SK2 with Left, Right power |
| Sky (polar) | North up, rings for the horizon, 30° and 60°, the pass drawn as a path, a dot for the satellite. Before the pass: the countdown and the maximum elevation. During it: azimuth and elevation. A signal bar down the right edge | Up, Down change view; SK2 with Up, Down change satellite; `#` goes to the next satellite that is up |
| One satellite's passes | Pass n of N: time, maximum elevation, how long | Left, Right |

Also: an **alarm** that beeps for the minute before a chosen pass; a spoken notice when the satellite rises and sets; and an option (Options, Sat: Auto or Manual) that picks the satellite with the soonest pass by itself once the predictions are done.

### 2.6 Following the Doppler shift

- Once a second the satellite's place and the two corrected frequencies are worked out again, **whether the satellite is up or not**.
- The transmit frequency is noted every second and applied when the radio is keyed.
- **The receiver is retuned only when it is more than 500 Hz off**, because each retune disturbs the receiver for a moment. The signal reading is then held off for 100 ms.
- The channel is FM, 25 kHz wide, with no receive tone.
- Nothing is corrected while transmitting: the frequency a transmission starts on is the one it ends on.

### 2.7 Transmitting

- FM only. The voice pair's tone is sent. DTMF and the 1750 Hz tone are switched off on this screen.
- **Arm tone:** with SK2 held while transmitting, the radio drops the carrier, changes the tone to the satellite's arm tone and keys again; letting go puts the access tone back. SO-50 needs this: two seconds of 74.4 Hz starts its ten-minute timer. (The guide's text names SK1; the code reads SK2.)
- **APRS:** with the APRS pair chosen, PTT keys the radio, waits the usual transmit delay and sends one position beacon at once, without listening first. Its settings come from an APRS configuration in the codeplug with the satellite's name, or else from the additional data: SSID 7 and a path of up to two entries. The radio's own timed beacon is stopped while this screen is open.

---

## 3. What carries over, and what changes

| In the firmware | On the Satellites tab | Why |
|---|---|---|
| 25 satellites, chosen in the CPS | Every satellite in the orbit file can be added; a built-in list comes ready | No 100-byte limit on a PC |
| PLAN-13, single precision | SGP4, the model the elements are published for, in double precision (5.1) | Asked of the user, section 11 |
| Passes for 24 hours, 14 a satellite | 48 hours, all of them, worked out in a moment | The arithmetic costs nothing on a PC |
| Three passes to a screen | One list of every pass, soonest first, with rise, maximum elevation, length and direction | The screen has room |
| The radio's clock, set by the CPS | The PC's clock, which Windows keeps right from the internet | One thing fewer to set |
| The radio's location | The Companion's: the place typed on Settings, else the radio's (`MyLocation()`) | Already there |
| Elements uploaded by hand through the CPS | Fetched by the Companion itself once a day, or read from a file | No step for the user |
| Retune over 500 Hz, once a second | The same rule, sent to the radio as `TRACK` | Kept: it is what OpenGD77 found to work |
| SK2 for the arm tone | An **Arm** key | No SK2 on a PC |
| PTT sends one APRS beacon | A **Send beacon** key, and every packet the Companion sends (messages, acknowledgements) takes the satellite's path | The Companion does more with APRS than the radio's beacon |
| Nothing received is shown | Stations heard through the satellite are listed, and "your beacon came back" is said | The Companion already reads every packet |
| No map | Not in this build; proposed for later (section 12) | Asked of the user |
| Alarm beeps a minute before | A sound, a line under the band and the taskbar's flash a minute before | The same idea |

---

## 4. What the user sees

*Proposed.* A tab **Satellites**, after Waterfall and before Settings, built to the standard of the Audio and Channel pages: one 40 px bar over a list, 28 px keys, 34 px rows, tick boxes, softly rounded corners, facts one to a line with a short legend.

```
 [TRACK] [Voice|APRS|Other] [ARM] [SEND BEACON] [BACK]       ORBIT DATA  today 09:14  [My satellites]
 ---------------------------------------------------------------+------------------------------
  SATELLITE   RISES              MAX    LASTS   PATH     USE    |             N
  ISS         18:42  in 12 min   67°    10:40   SW - NE  FM APRS|          .  |  .
  SO-50       19:05  in 35 min   23°     8:10   N - SE   FM     |      W ----(+)---- E
  AO-123      19:31  in 1 h 01   41°    11:02   S - NE   FM     |          '  |  '
  ISS         20:19  in 1 h 49   12°     6:30   W - N    FM APRS|             S
  ...                                                           |  AZIMUTH      214°
                                                                |  ELEVATION     34°
                                                                |  RECEIVE     437.80520 MHz
                                                                |  TRANSMIT    145.98730 MHz
                                                                |  TONE          PL 67.0
                                                                |  SETS IN        04:12
                                                                |  ORBIT DATA    1 day old
```

### 4.1 The pass list

- Every pass of every ticked satellite for the next 48 hours, soonest first. Times are the PC's local time, with "in 12 min" beside them.
- **Max** is the highest the satellite gets. **Path** is where it rises and where it sets, in compass words. **Use** says what the satellite has: FM, APRS, or both.
- A satellite that is **up now** is lit in the display's light and stays at the top until it sets.
- A choice in the bar's menu hides passes that never get above 5°, 10° or 20°.
- A click picks the pass: the panel on the right then shows that pass.

### 4.2 The panel: the sky and the facts

- **The sky view**, as the radio draws it: north up, rings at the horizon, 30° and 60°, the pass as a path with its rise and set marked, a dot for the satellite, moving once a second.
- **The facts**, one to a line. Before the pass: rises in, maximum elevation and when, the frequencies it will start on. During it: azimuth, elevation, the corrected receive and transmit frequencies with how far each is from nominal, the tone, sets in.
- **Orbit data** and its age are always the last line, because every other figure rests on it (4.7).

### 4.3 Track

The one key the page is for. Pressed, with a pass picked:

1. The Companion remembers where the radio is (zone and channel, or the VFO's frequency), as the map's Tune radio does.
2. It stops a band scan of its own, and puts the radio on its VFO with `TUNE`: the corrected receive and transmit frequencies, FM 25 kHz, the satellite's tone, no receive tone.
3. From then on it works the frequencies out once a second and sends `TRACK` whenever the radio is 500 Hz or more off (section 6). It does this whether the satellite is up yet or not, as the radio's own screen does, so Track can be pressed early and left.
4. The key shows its lamp. The radio's display in the band shows the satellite's name where the channel's name stands, and the corrected frequency as the radio reports it.
5. Thirty seconds after the satellite sets, tracking ends by itself and the radio goes back to where it was. **Back** does the same at any time.

Tracking also ends, with a line saying why, when the radio leaves its VFO (somebody turned to a channel at the radio), when it is put on DMR, or when the link is lost.

**Voice, APRS, Other** choose which of the satellite's frequency pairs is followed, as keys 1, 2 and 3 do on the radio. Only the pairs a satellite has are shown.

### 4.4 Voice

Nothing new is needed. While the radio is tracked:

- **Listen** plays the satellite on the PC, and the Audio page records it. A recording made during a pass is named for the satellite, not "VFO A".
- **PTT** in the band talks through it, from the microphone or a sound file. So does the radio's own microphone. Both go out on the corrected transmit frequency with the satellite's tone.
- **Arm** (shown only for a satellite with an arm tone): changes the tone to the arm tone, keys the radio for two seconds without sound, and puts the access tone back.
- This radio does not receive while it transmits, so the user does not hear their own voice come back. That is the same on the radio's own satellite screen.

### 4.5 APRS

With the **APRS** pair followed (the ISS: 145.825 MHz both ways):

- **Receiving is as ever.** The radio decodes every packet it hears and the Companion shows it on the APRS, Maps and Packets pages, with its signal strength. A packet that came through the satellite has the satellite's callsign in its path, and those stations are counted on this tab: "Heard through the ISS this pass: 14".
- **Everything the Companion sends takes the satellite's path** while it tracks the APRS pair: `ARISS` in place of `WIDE1-1,WIDE2-1`. That covers a beacon, a message, and the acknowledgement of a message that arrives. When tracking ends the ordinary path is back.
- **Send beacon** sends this station's position once, with the picture and comment of the APRS page's beacon.
- **"Came back"**: when the Companion hears its own packet repeated by the satellite it says so: "Beacon repeated by RS0ISS, 18:47:12". That is the proof of having got through, and the Companion already does it for ordinary digipeaters.
- **A packet waits for a quiet moment**, as every packet from the PC does: up to 30 seconds. On a satellite this is right, not just polite: the digipeater cannot hear while it is itself sending.
- **The squelch matters.** The radio decodes only while its squelch is open, and counts the channel as busy while it is. So the squelch must be set where the satellite opens it and the noise does not. With the squelch turned fully open the radio never sees a quiet moment and nothing is sent; the tab says so when it sees that (section 11, decision 6).

### 4.6 Pictures

With the **Other** pair followed, the SSTV page's Receive works as on any frequency, because it listens to the radio's sound. For the ISS's picture events that gives Doppler-corrected SSTV with no more work.

### 4.7 Orbit data

- **Fetched by itself**: when the Companion starts and the data kept is more than a day old, and once a day while it runs. From CelesTrak (5.3). The request carries the program's name and version and nothing of the person's.
- **Or from a file**: a key in the My satellites window reads elements from a file on the PC (CelesTrak's CSV, or the classic two- and three-line text that AMSAT and others publish), for a PC with no internet.
- **Its age is shown beside every prediction**, and decides how far the predictions are trusted:

| Age of the elements | What the tab does |
|---|---|
| Up to 7 days | Shows the passes |
| 7 to 30 days | Shows them, with a note in the bar: "Orbit data is 12 days old: times may be off. Update." |
| Over 30 days, or none | Shows no passes and says why. Track is greyed |

  The 7 and 30 are my reading of "fresh daily if practical"; nobody asked for these figures.

### 4.8 My satellites

A window from the bar's key. It is where satellites are added, named, changed and removed.

- A list of the satellites the Companion knows, each with a tick (**Show passes**), a tick (**Tell me a minute before**), and a pencil.
- **Add** opens a search of everything in the orbit file, by name or catalogue number.
- **The pencil** opens one satellite: its name; the voice pair's receive and transmit frequencies, tone and arm tone; the APRS pair's frequencies, its path and the callsigns it repeats under; the third frequency and what it is for; a note.
- **Remove** takes one out. **Put back the built-in list** restores what the program came with, keeping satellites the user added.
- The built-in list is in 5.4. It comes with the working FM and APRS satellites ticked and the doubtful ones unticked.

### 4.9 Being told

For a satellite with **Tell me a minute before** ticked: a minute before it rises, a short sound, a line under the band ("ISS rises in 1 minute, maximum 67°") and the taskbar's flash. The line has a **Track** key.

### 4.10 When something is missing

| What is missing | What the tab says |
|---|---|
| No location, typed or from the radio | "Passes need to know where you are: type your location on Settings." A key goes there |
| No orbit data yet, and no internet | "No orbit data yet. It is fetched by itself when the internet is there, or read it from a file." |
| The radio is not connected | Passes and the sky view work. Track is greyed: "Not connected" |
| Firmware before link 17 | Passes and the sky view work. Track is greyed: "Needs newer firmware" |
| The radio has a menu open, or is transmitting | Track says what the radio answered, as the Channel page's Tune does |
| A satellite never rises here (IO-86 from Phoenix) | It is in My satellites, and has no passes. Its row there says "Does not pass over you" |

---

## 5. The working out, and the data

### 5.1 The orbit model

*Proposed:* **SGP4**, in `companion/core/`, in double precision, with no library added (the Companion is one `.exe`).

- SGP4 is the model the published elements are made for. PLAN-13 was chosen for the radio because it is small and needs little arithmetic; on a PC that reason is gone.
- Source: the reference code of "Revisiting Spacetrack Report #3" (Vallado and others), which CelesTrak offers in C# among other languages. **Its terms of use were not found on the page read**; its FAQ page has to be read before any of it is copied. If the terms do not suit, the equations of Spacetrack Report #3 itself are public and the model is written from them.
- The amateur FM and APRS satellites are all in low orbits. The deep-space half of SGP4 (orbits over 225 minutes) is needed for none of the built-in list; it is left out unless copying the whole is simpler than cutting.

### 5.2 Two checks, so that the figures can be believed

1. **Against the model's own published test cases**: the positions the reference code gives for its test elements, to the metre.
2. **Against the firmware.** [satellite.c](../md9600/MD9600_firmware/application/source/functions/satellite.c) is compiled for the PC, as the PC test compiles other firmware files, into a small program that prints rise, set, maximum elevation, azimuth, elevation and the Doppler shift for given elements, place and time. The Companion's tests compare. This answers the question the user will ask: does the tab say what my handheld says. Expected to agree within seconds and a degree. **Run 16 December 2026: within 8 s and 1.1°, and 113 Hz** (section 15).

### 5.3 Where the orbital elements come from

*Read* on CelesTrak's pages (updated 23 June and 16 November 2026):

- `https://celestrak.org/NORAD/elements/gp.php?GROUP=amateur&FORMAT=csv`. The pattern is from the page; that the group is named `amateur` is from other programs' use of it and has to be seen to work on the first fetch.
- **The classic two-line format can no longer carry every satellite.** Catalogue numbers passed 99,999 on 11 July 2026 and CelesTrak gives no two-line elements for those. So the Companion fetches the CSV form, which has the same elements under named columns (the OMM standard's names). It still reads two-line text from a file.
- **Not more than once every two hours.** The data changes only that often; a second fetch inside it is answered 403, and a program that goes on asking is blocked. On any answer but 200 the program must stop asking. The Companion fetches once a day, greys **Update** for two hours after a fetch, and on a refusal waits a day.
- *Seen on the first fetch (15 December 2026):* the group `amateur` works and holds the ISS, as `ISS (ZARYA)`. What else it holds is in section 15.

### 5.4 The built-in list

From AMSAT's FM and digipeater pages (updated 15 and 19 November 2026) and ARISS's page, for an FM radio on 2 m and 70 cm with a 1200-baud packet modem. **Satellites come and go; this list is checked against those pages again on the day it is built, and at each release.** Catalogue numbers are the ones in OpenGD77's own `satellites.txt`; the others are looked up in the orbit file by name at build.

| Satellite | Voice: up, tone, down | APRS (1200 baud) | Ticked | AMSAT's note |
|---|---|---|---|---|
| ISS (25544) | 145.990, PL 67.0, 437.800 | 145.825, via `ARISS` (also `RS0ISS`, `NA1SS`) | Yes | |
| SO-50 (27607) | 145.850, PL 67.0, 436.795. Arm: 74.4 Hz for 2 s | | Yes | Must be armed before use |
| AO-123 | 145.850, PL 67.0, 435.400 | | Yes | |
| AO-91 (43017) | 435.250, 145.960 | | Yes | Not while the satellite is in the Earth's shadow. OpenGD77's list has PL 67.0; AMSAT's page lists no tone: to be checked |
| CAS-3H (40908) | 144.350, no tone, 437.200 | | No | No set schedule |
| RS95S | 145.920, PL 67.0, 436.950 | | No | On during testing |
| SO-131 | 145.925, no tone, 436.888 | The same pair, Wednesdays only | No | Telemetry interrupts contacts |
| PO-101 (43678) | 437.500, PL 141.3, 145.900 | | No | "Seems to be dying"; by schedule |
| IO-86 (40931) | 145.880, PL 88.5, 435.880 | 145.825, via `YB0X` or `ARISS` | No | Stays within 30° of the equator: does not rise over Arizona |
| NO-44 | | 145.825, via `W3ADO-1` or `PCSAT-1` | No | |
| SONATE-2 | | 145.825, via `DP0SNX` | No | |
| TEVEL2-1 to 2-9 | 145.970, no tone, 436.400 | | Not in the list | The owner says the repeaters are not reliable |

The ISS's third frequency, for pictures: ARISS's page gives 437.550 MHz in Robot 36; earlier events were on 145.800 MHz in PD 120. Whichever is current at build goes in, and it can be changed in My satellites.

Left out because this radio cannot use them: linear (SSB and CW) satellites, the 9,600-baud digipeaters, and SO-132, whose uplink is on 29 MHz.

### 5.5 How big the Doppler shift is

Worked out here for a pass of the ISS straight overhead, not measured:

| Band | Largest shift | Fastest change, at the top of the pass | A 500 Hz retune comes every |
|---|---|---|---|
| 70 cm (437.8 MHz) | about 10.5 kHz either way | about 200 Hz a second | 2.5 s at the fastest |
| 2 m (145.8 MHz) | about 3.5 kHz either way | about 70 Hz a second | 7 s at the fastest |

Low passes and the ends of every pass change far more slowly. The radio's synthesiser can follow this: it is a fractional one with steps of a few hertz (`radioSetFrequency()` in `radioHardwareInterface.c`), and the firmware counts frequencies in tens of hertz.

---

## 6. The link, version 17: `TRACK`

### 6.1 Why `TUNE` will not do

*Read* in `kissRadioTune()`, [aprsKissRadio.c](../md9600/MD9600_firmware/application/source/functions/aprsKissRadio.c):

| What `TUNE` does | Why that is wrong every few seconds |
|---|---|
| Starts the VFO screen again each time (`menuSystemPopAllAndDisplaySpecificRootMenu`) | It reloads the mode, the tones and the whole screen for a change of a few hundred hertz, and closes whatever the person at the radio has open |
| Refuses with `sending` while a packet from the PC waits for a quiet moment or goes out | That is exactly when a beacon through a satellite is waiting, for up to 30 seconds, while the frequency goes on moving |
| Refuses with `menu open`, `typing`, `monitoring` | A pass does not wait |

`TUNE` stays the way a pass begins: it is right for putting the radio on a new frequency once.

### 6.2 The request

*Proposed.* In command `06` frames, as the other requests.

| Message | Direction | Example | Meaning |
|---|---|---|---|
| `TRACK` | PC to radio | `TRACK rx=437805200 tx=145987300`, `TRACK rx=437805200 tx=145987300 txtone=744` | The VFO the radio is on is moved to these two frequencies, in Hz, and nothing else about the radio changes: no screen is left, no scan or mode touched. `txtone=` (as `TUNE` writes tones) changes the tone sent, for the arm tone. Answered `TRACK ok`, or `TRACK no` and a reason |

What the radio does, modelled on `calculateActiveSatelliteData()` in the firmware's own screen:

- Sets the VFO's two frequencies, calls `trxSetFrequency(rx, tx, DMR_MODE_AUTO)`, holds the signal reading off for 100 ms (`trxPostponeReadRSSIAndNoise(100)`), and redraws the frequency when the VFO screen is the one showing.
- **Works with a menu open at the radio**, since it leaves no screen, and **while a packet from the PC waits for a quiet moment**, since that packet is for the satellite and must go out on the frequency of the moment it leaves.
- Writes nothing to flash.
- An `INFO` follows within a second, as after any change of frequency. That is how the Companion sees the radio is where it was told.

Reasons after `TRACK no`: `not VFO` (the radio is on a stored channel), `not FM`, `transmitting` (keyed, or a packet is going out: the Companion sends the newest figures the moment the red light goes out), `scanning` (one of the VFO's own scans or a tone scan runs), `out of band`, `bad request`.

### 6.3 While the radio is tracked

- **The radio counts itself as tracked for 15 seconds after each `TRACK`.** The Companion sends one at least every 5 seconds through a pass, with the same figures when nothing has moved enough.
- **Channel Watch stands down while the radio is tracked**, as it does for a band scan. Without this, a signal on the watched channel would pull the radio off the satellite in the middle of a pass.
- **The Companion holds `TRACK` back while the radio transmits** (`tx=1` in `STAT`) and sends at once when it stops. As on the radio's own screen, a transmission ends on the frequency it started on.
- **Persistence.** For the pass the Companion sets the KISS persistence to 255 (command `02`, which the firmware already keeps), so a packet goes in the first quiet slot and not after the usual game of chance; other stations on the ground cannot be heard anyway. It is put back afterwards.

### 6.4 What is not on the link

No orbital elements, no satellite names, no times go to the radio. The radio follows two numbers.

---

## 7. Firmware

| File | Change |
|---|---|
| `aprsKiss.h` | `APRS_KISS_LINK_VERSION` 17 |
| `aprsKiss.c` | `TRACK` read and answered, beside `TUNE` |
| `aprsKissRadio.c`, `aprsKissRadio.h` | `kissRadioTrack(rxHz, txHz, txTone)`, and `kissRadioIsTracked()` for the 15 seconds |
| `channelWatch.c` | Stands down while `kissRadioIsTracked()`, where it stands down for the band scan |
| `md9600/usermanual/manual_en.txt` | A sentence under the Companion's topic |
| `hosttest/test_aprs.c`, `hosttest/radiosim.c` | The PC test's stand-in for `aprsKissRadio.c` learns `TRACK`; checks in section 16 |

The stock satellite screen, `satellite.c` and `uiTxScreen.c` are not touched.

**Budget, estimated, to be measured:** about 600 bytes of code of the 37,220 free on V4, and under 20 bytes of main RAM of the 4,764 free.

**PC test** (section 16 of `test_aprs.c`): `TRACK` moves both frequencies and `INFO` says so; it is refused on a stored channel, on DMR and while keyed; it is obeyed with a menu open and with a packet waiting; a packet that was waiting goes out on the frequency of the last `TRACK`; Channel Watch makes no visit within 15 seconds of a `TRACK` and makes one after; `v=17`.

---

## 8. Companion

| File | What |
|---|---|
| `core/Orbit.cs` | Orbital elements read from CelesTrak's CSV and from two- and three-line text; SGP4 |
| `core/SatPasses.cs` | The observer; azimuth, elevation, range and range rate for a time; the pass finder (rise, set, maximum, direction); the Doppler-corrected pair |
| `core/Satellites.cs` | The list: the built-in table, `satellites.txt`, add, change, remove, put back |
| `core/SatTrack.cs` | Tracking as decisions with no window in it: when to send `TUNE` and `TRACK`, the 500 Hz rule, holding back while transmitting, the 5-second repeat, when it ends, the path for packets |
| `core/Connection.cs`, `core/Radio.cs` | `Track(rx, tx, tone)` through the one-at-a-time queue, `TrackFinished`; `RadioStatus.KnowsTrack` (link 17); the persistence byte |
| `core/Messages.cs` | `Messenger.Path` takes the satellite's path while the APRS pair is tracked |
| `core/Settings.cs` | Section 9's settings |
| `app/MainForm.Satellites.cs` | The page: the bar, the pass list, the panel, the notes |
| `app/SkyView.cs` | The sky view, drawn by itself |
| `app/SatelliteForm.cs` | My satellites, and one satellite's fields |
| `app/OrbitFetcher.cs` | The daily fetch on a thread of its own, on the pattern of `DmrIdFetcher.cs` |
| `app/LinkWorker.cs`, `MainForm.cs`, `Icons.cs` | The worker's `Track`; the tab (`AddPage`); a drawn satellite for it |
| `app/MainForm.Beacon.cs` | Its beacon builder and its "repeated by" check shared with the tab |
| `app/RadioDisplay.cs`, `core/Recordings.cs` | The satellite's name on the glass, and on a recording made during a pass |
| `app/MainForm.Api.cs`, `docs/api.md` | `/api/satellites` (the list), `/api/satellites/passes`, `/api/satellites/now` (where each is), `/api/satellites/track` (start, stop), `/api/satellites/orbits` (age, fetch), event `satellite` |
| `test/SatTests.cs` | Section 5.2's two checks; the pass finder against known passes; the Doppler pair; tracking's decisions against a clock the test moves; a pass tracked end to end through `radiosim` |
| `preview/PretendRadio.cs`, `PreviewProgram.cs` | The pretend radio answers `TRACK`; `PREVIEW_ONLY=sat` with elements and a clock fixed in the preview, so the pictures are the same every run |

The arithmetic takes the time as an argument, so the tests and the preview can give it any moment; only the page asks the PC what time it is.

---

## 9. What is kept, and where

Under `%APPDATA%\OpenGD77-Companion\Satellites\`:

| File | What |
|---|---|
| `orbits.csv` | The elements as fetched or read, whole. Replaced only by a fetch that was checked to hold elements |
| `satellites.txt` | The user's list, one satellite to a line, tab-separated: catalogue number, name, the ticks, the three frequency pairs, tone, arm tone, path, callsigns, note |

In `settings.ini`: when the elements were fetched and when last asked for, whether to fetch by itself, the lowest pass shown, the squelch last used on a satellite.

Nothing is kept on the radio. Predictions are never kept: they are worked out again from the elements, the place and the clock.

---

## 10. Order of work

Each step ends with something the user can try.

| Step | What | Needs | The user tries |
|---|---|---|---|
| 1 | The arithmetic and its two checks, the orbit data, the list, the tab with passes and the sky view | No radio, no firmware | Tonight's passes against the handheld's satellite screen, or against AMSAT's pass predictions |
| 2 | `TRACK` in the firmware; Track, Back, the three pairs and Arm on the tab | Flashing link 17 | An ISS or SO-50 pass: is it heard all the way through, and does talking get in |
| 3 | APRS: the path, Send beacon, "came back", heard this pass | The same firmware | An ISS pass on 145.825: stations on the map, the beacon repeated |
| 4 | Being told, the names on the glass and on recordings, the API, the manual, the README's comparison table, `aprs_port.md`, the Companion's `development.md` | | |

Checking, by the rule of dev-instructions section 9: the arithmetic and the link get tests, because a wrong figure or a radio pulled off frequency cannot be seen in a picture. The window gets one preview walk at 100%.

---

## 11. For the user

Each with what is recommended and why. The build goes by the recommendation unless told otherwise.

1. **The orbit model.** *Recommended: SGP4*, checked against the firmware's own figures (5.2). The other choice is the firmware's PLAN-13 moved to the PC as it is: the tab would then say exactly what the handheld says, and both would be a little further from where the satellite is.
2. **Where the elements come from.** *Recommended: fetched from CelesTrak by itself once a day, and from a file when wanted.* The other choice is by hand only, as the CPS does it.
3. **After a pass.** *Recommended: the radio goes back to where it was*, as after the map's Tune radio. The other choice is to stay on the satellite's frequency until Back.
4. **Tracking by itself.** *Recommended: not in this build.* The radio's own Auto only picks a satellite; a PC that takes the radio off a conversation because a satellite rose is a different thing, and is better asked for once Track has been used.
5. **Beacons during a pass.** *Recommended: by the key only.* The other choice is a tick that sends one again every two minutes while the satellite is up. The ISS is a shared channel that hears a whole continent.
6. **Sending with the squelch fully open.** *Recommended: keep the wait for a quiet moment, and say so on the tab when the squelch is open.* The other choice is a mark on the link that sends without listening, as the radio's own satellite screen does; it costs a little firmware and sends over the digipeater's own transmissions.
7. **The ISS's path.** *Recommended: `ARISS`*, which AMSAT lists and other 145.825 satellites answer to as well. OpenGD77's own list adds `WIDE2-1` after it; that is not copied, since nothing on the ground should repeat it.
8. **A map.** *Recommended: later.* The satellite's track over the ground and the circle it can see, drawn on the Maps page with the stations heard through it. The firmware has none; it is the natural next thing.
9. **The radio's own Satellite screen.** *Recommended: leave it to the CPS.* The Companion could load the radio's 25 satellites and set its clock, so the screen works away from the PC, but that writes the codeplug's custom data from a new program.

**To tell, after step 1:** whether the pass times agree with the handheld or with a tracker already trusted.

---

## 12. Not in this build

- The map (decision 8), and the satellite's place shown as a station.
- Tracking by itself (decision 4).
- Loading the radio's own Satellite screen (decision 9).
- AMSAT's live status (which satellites were heard working today). Its API was *read*: `https://status.amsat.org/api/v1`, not oftener than every five minutes, credit required. A good later addition to the pass list.
- Linear satellites, 9,600-baud packet, DMR or other digital voice through a satellite.
- Hearing the downlink while transmitting. The radio has a second receiver on the other band; whether it could listen on 70 cm while 2 m transmits has never been tried.
- Turning an antenna rotator.

---

## 13. Unproven until tried on a pass

| Question | Why it matters | If the answer is bad |
|---|---|---|
| What a retune does to the sound on this radio: a click, a gap, nothing | On 70 cm it happens every few seconds at the top of a pass. The 500 Hz rule is OpenGD77's, made for another receiver chip | Raise the step to 1 kHz or more; FM does not need better |
| Whether a retune in the middle of a packet loses the packet | On 2 m one comes every 7 s at the fastest, and a packet lasts up to a second | Hold a retune back while the green light is on, up to 1 kHz of error |
| Whether a satellite opens the squelch at all on the user's antenna | Packets decode, and the PC's sound plays, only with it open | A lower squelch for satellites, kept by the tab; then decision 6 |
| How the pass times compare with the firmware's | Section 5.2's second check | The difference is written here; over a few seconds it is looked into before step 2 |
| Whether `TRACK`'s redraw of the VFO screen is seen or heard | It runs in the main loop | Redraw less often than the retune |
| Whether the PC's sound at its present level suits a satellite's receiver | The level's deviation has never been measured (`fm-audio-input.md`) | The level in Settings |
| The terms of the SGP4 reference code | 5.1 | Written from the report's equations |
| Whether CelesTrak's amateur group holds the ISS, and its exact name | 5.3 | One request by catalogue number |

Expected, and not a fault of the tracking: a tall vertical antenna hears best toward the horizon and worst straight up, so the middle of a high pass may be the weakest part of it.

---

## 14. Sources

Firmware, read 15 December 2026: `satellite.c`, `satellite.h`, `menuSatelliteScreen.c`, the satellite parts of `uiTxScreen.c`, `aprs.c`, `usb_com.c`, `applicationMain.c`; `kissRadioTune()` and `kissRadioCanMove()` in `aprsKissRadio.c`; `trxSetFrequency()` in `trx.c`; the synthesiser in `radioHardwareInterface.c`; `aprsChannelIsBusy()` in `aprs.c`.

Companion: `docs/development.md` sections 4 and 7; `Connection.cs`, `Messages.cs`, `Beacon.cs`, `MainForm.Beacon.cs`, `MainForm.Waterfall.cs`, `DmrIdFetcher.cs`.

On the web, 15 December 2026:

- OpenGD77 user guide, Satellite section and `satellites.txt`: <https://github.com/LibreDMR/OpenGD77_UserGuide>. The CPS's own source could not be fetched, so the address it downloads elements from was not read.
- CelesTrak, the element formats and the two-hour rule: <https://celestrak.org/NORAD/documentation/gp-data-formats.php>, <https://celestrak.org/usage-policy.php>
- The SGP4 reference code: <https://celestrak.org/publications/AIAA/2006-6753/>
- AMSAT's FM satellites (15 November 2026) and digipeater satellites (19 November 2026): <https://www.amsat.org/live-fm-satellites/>, <https://www.amsat.org/live-digipeater-satellites/>
- ARISS, the ISS's frequencies: <https://www.ariss.org/contact-the-iss.html>
- AMSAT's status page and its API: <https://status.amsat.org/>

---

## 15. Step 1, as built (16 December 2026)

Built on section 11's recommendations, none of them answered yet: SGP4 (1), and orbit data fetched from CelesTrak by itself once a day and read from a file when wanted (2). The other choices belong to later steps. Uncommitted; the Companion still says 1.16; no firmware change.

**What is there.** A **Satellites** tab between Waterfall and Settings: the passes of the ticked satellites for the next 48 hours, the one up now first and lit; a **Show** choice (every pass, or from 5°, 10° or 20° up); the age of the orbit data and **Update**; **My satellites**. Beside the list, the picked pass in a sky view drawn as the radio's display (its track, where it rises, where it sets, the satellite while it is up), and its facts one to a line: rises or azimuth and elevation, highest, lasts or sets in, path, receive and transmit with the Doppler shift, tone, arm tone. **My satellites** is a window: the list with a tick each, its number, its use and how old its orbit data is; **Add a satellite** (a search of the orbit data by name or number), **Read orbit data from a file** (CelesTrak's CSV, or two- and three-line text), **Put back the built-in list**, and each satellite's frequencies, tones, path and note to change.

**Files.** `companion/core/Orbit.cs` (the elements, the file formats, SGP4), `core/SatPasses.cs` (the observer, the sky, passes, Doppler), `core/Satellites.cs` (the list, its file, the orbit store), `app/OrbitFetcher.cs`, `app/SkyView.cs`, `app/MainForm.Satellites.cs`, `app/SatelliteForm.cs`, `Glyph.Satellite`; settings `SatOrbitsFetchedUtc`, `SatOrbitsAskedUtc`, `SatOrbitsRefusedUtc`, `SatFetchByItself`, `SatLowest`. Tests: `companion/test/SatTests.cs`, section 13 (`dotnet run -c Release -- sat` alone). The firmware's arithmetic on the PC: `md9600/hosttest/satcheck.c`, `make satcheck`. Preview walk: `PREVIEW_ONLY=sat`.

**SGP4** is written from the equations of Spacetrack Report #3 with the 2006 corrections, not copied from the reference code, so its terms of use did not arise. Near-Earth only; a satellite with a period over 225 minutes is kept but not worked out.

**The checks** (43, all passing; the whole suite 1,885):

| Against | What | Largest difference |
|---|---|---|
| The reference code's published results | Nine near-Earth test satellites, three times each | 0.000007 m, 0.0006 mm/s |
| Skyfield (Python), north Phoenix, 48 hours from 16 December 00:00 UTC | 15 ISS, 13 SO-50 and 9 AO-123 passes | Rise and set 0.13 s, top 0.2 s, highest 0.005° |
| The same | The ISS's place every minute through two passes | 0.005°, 34 m in range, 0.43 m/s in range rate |
| The firmware's `satellite.c`, unchanged, built for the PC | 7 ISS, 6 SO-50 and 4 AO-123 passes | Rise 7 s, set 8 s, highest 1.1° |
| The same | The ISS's place and both frequencies through a pass | 1.05°, 113 Hz |

The firmware looks for passes in steps of 256 s, so it can miss a short, low one: on the day tested it missed an AO-123 pass of 129 s that rose 0.4°, which the tab lists. The test allows the tab such extra passes only when they are shorter than 256 s and under 1°; it fails above 15 s, 2° or 200 Hz.

**The orbit data, as fetched once on 15 December 2026** (200, 97 satellites): the built-in satellites in the `amateur` group are `ISS (ZARYA)`, `SAUDISAT 1C (SO-50)`, `ASRTU-1 (AO-123)` (61781), `RADFXSAT (FOX-1B)` (AO-91), `LILACSAT-2` (CAS-3H), `DIWATA-2B` (PO-101), `PCSAT (NO-44)` and `SONATE-2` (59112). **Not in it:** IO-86 (40931), RS95S and SO-131. A ticked satellite with a number that the group lacks is asked for by its number in the same fetch (`CATNR`, up to five); RS95S and SO-131 have no number yet and say "Not in the orbit data" until a file with them is read. Numbers above 99,999 are in the group already (100465 and others) and are read. Two high-orbit satellites are in it (AO-10, Es'hail 2): kept, not worked out.

**Where it differs from the plan.**

- `orbits.csv` is the merged store, written by the Companion in CelesTrak's columns, not the fetch as it came: a fetch and a file are merged, newer elements replacing older, so that a satellite asked for by number or read from a file is kept beside the group.
- The squelch last used on a satellite is not kept yet: nothing is sent to the radio before step 2.
- AO-91 is built in with PL 67.0 as in OpenGD77's list; AMSAT's page lists no tone. Still to be checked.

**Not in step 1:** Track, Back and Arm (link version 17, step 2), APRS through a satellite (step 3), being told before a pass, the API and the manual (step 4), the map (decision 8).

**Seen:** one preview walk at 100% (five pictures: before and during the ISS's 88° pass of 16 December, My satellites, adding, changing). **Not seen:** the window on Windows; a fetch from CelesTrak by the program itself (the one fetch was made by hand, so as not to ask twice in two hours); a real pass.

---

## 16. The radio on a satellite, with the firmware as it is (16 December 2026)

The user, on step 1: "when I click on a satellite the radio should change to its frequency. Did you build this entire thing with zero ability to set any channels???", and "Make sure you include the doppler offset frequency shift function". Splitting the predictions from the radio was this plan's idea, not the user's; a tab that could not set the radio was not what was asked for.

**Built, the Companion only, uncommitted** (12:45; no firmware or link change; any firmware from link version 9, v1.5):

- **One click on a pass puts the radio on that satellite**: its VFO, FM, the Doppler-corrected receive and transmit frequencies, the satellite's tone, no receive tone. Before the pass it waits on the frequencies the pass rises on.
- **The shift is followed** once a second by the arithmetic and in steps on the radio: it is set again when the shift has moved 2.5 kHz on the higher of the two frequencies, half a step ahead of the satellite, so it is never more than 1.25 kHz off. The ISS's 88° pass takes six to ten settings on 70 cm (the check's bounds; the count itself was not printed). Not while the radio transmits.
- **Why steps and not the firmware's 500 Hz:** section 6.1. `TUNE` starts the VFO screen again each time, and is refused with a menu open or a packet waiting (it is then asked again after 3 seconds). `TRACK` is still what makes the following fine.
- **Back**: 30 seconds after the satellite has set, by itself (decision 3's recommendation), or the Back key at any time: the channel and its scan, or the VFO as it was.
- **Radio on** Voice, APRS or Other, in the bar.
- A radio moved some other way, or whose link is lost, is no longer followed.

Files: `companion/core/SatRadio.cs` (the pair, the frequencies, when to set again), `app/MainForm.Satellites.cs` (`SatPutRadioOn()`, `SatFollow()`, `SatBack()`), setting `SatPair`. Checks: 47 in section 13, all pass.

**Unproven, and only a pass can say:** what a setting does to the sound (section 13's first question, now with `TUNE`), and whether 1.25 kHz off is heard on this receiver.

---

## 17. Steps 2 to 4, as built (16 December 2026)

The user: "We need to continue this project", with the list of what was left after section 16. **Built 13:25, firmware (link version 17) and Companion, uncommitted, not flashed, not tried on a radio or a pass.** Test build: `md9600/build/HW_V5/OpenGD77-MD9600-KD7YCX-Satellites-test-HW_V5.zip` and the Companion's `.exe` beside it.

### 17.1 Firmware

- **`TRACK rx= tx= [txtone=]`** as section 6.2 proposed: `kissRadioTrack()` in `aprsKissRadio.c`, the handler in `aprsKiss.c`. It moves the VFO the radio is on and nothing else; obeyed with a menu open and with a frame of the PC's waiting; refused `bad request`, `not VFO`, `not FM`, `transmitting`, `scanning`, `out of band`.
- **Differs from 6.2:** `INFO` follows only when a frequency or the tone changed, so the repeats every 5 seconds cost one short answer each and no `INFO`.
- **Tracked for 15 seconds** after each obeyed `TRACK` (`aprsKissIsTracked()`). **Added to 6.3:** while the red light is on the 15 seconds do not run down, because the Companion sends nothing then; without this a long over would end with Channel Watch free to take the radio.
- **Channel Watch stands down while tracked**: no visit and no look; the diagnostics line shows `WS`. This holds from the click on a pass, the wait for the rise included.
- The on-radio manual: one sentence under OpenGD77 Companion, one under Channel Watch.
- Space: 35,988 bytes of code free on V4, 4,756 bytes of main RAM (8 bytes for this).

### 17.2 Companion

| What | As built |
|---|---|
| Following | With link 17: steps of 500 Hz, set half a step ahead, so never more than about 250 Hz off; the ISS's 88° pass takes 37 steps on 70 cm (8 with `TUNE`). The same `TRACK` again every 5 seconds. Held back while the radio transmits and sent the moment the red light goes out. Older firmware: 2.5 kHz with `TUNE`, as section 16 |
| Arm | A key in the bar, shown for a satellite with an arm tone on its voice pair. Tone changed to the arm tone, the radio keyed 2.5 seconds with silence, the access tone put back and asked again until the radio has it |
| APRS | On the APRS pair everything the program sends carries the satellite's path (My satellites, else `ARISS`); KISS persistence 255, 63 after. **Send beacon** key: once, 30 seconds between two. The panel: Packets go via, Heard through it (a count), Its own packet, Beacon (Sent, Came back). A line on the tab when a packet of ours comes back, and when the squelch is fully open |
| Being told | **Tell me** and **Go to it** ticks in My satellites. A minute before a listed pass of a ticked satellite: a sound, the taskbar's flash, a line under the band on any page with a **Radio on it** key |
| The name | The satellite's name in place of "VFO A" on the display and in recordings' names |
| Other programs | `GET /api/satellites`, `/passes`, `/now`, `/orbits`; `GET`, `POST`, `DELETE /api/satellites/track`; `POST /api/satellites/arm`, `/beacon`, `/orbits/fetch`; the `satellite` event |

**Differs from section 8:** there is no `core/SatTrack.cs`; the rules are in `core/SatRadio.cs` and the state in `app/MainForm.Satellites.cs`. The API's routes are under `/api/satellites/track`, not `/api/track`.

### 17.3 The decisions of section 11, as the build has them

The user was not asked; each can be changed.

| Decision | Built |
|---|---|
| 4. Tracking by itself | **Only where ticked**: the **Go to it** tick of My satellites, off for every satellite. Not while the radio transmits or is on another satellite. The plan recommended leaving it out; a tick that is off does no harm and saves a second build |
| 5. Beacons during a pass | By the key only |
| 6. The squelch fully open | The wait for a quiet moment is kept, and the tab says so |
| 7. The path | `ARISS`, changed per satellite in My satellites |
| 8. A map of the track | **Not built: to ask** |
| 9. Loading the radio's own Satellite screen | **Not built: to ask** |

### 17.4 Checks

- Firmware: `make hosttest` passes with new blocks in sections 16 and 20; the stand-down and the transmission rule were each removed once and the tests failed (2 failures each). `make all-hw`: no warnings.
- Companion: 52 checks in section 13, a satellite conversation with the firmware's own code in section 11, 1,915 checks in all, all pass.
- Preview: ten pictures of the `sat` walk at 100%, looked at; four are new (APRS pair, SO-50, armed, told).

### 17.5 Unproven

Section 13's table stands, now with 500 Hz steps: the sound at a step, a packet across a step, the redraw. New: whether 2.5 seconds of silence with 74.4 Hz arms SO-50 from this radio (the radio makes the tone; the PC supplies only the silence); whether a beacon sent with persistence 255 gets through the ISS's busy channel; how the alert's sound is on the user's Windows.

### 17.6 Loose ends

- AO-91 is built in with a 67.0 Hz tone; AMSAT's page lists none. Not checked.
- RS95S and SO-131 have no catalogue number, so no passes, until orbit data for them is read from a file.
- Paperwork not done: the README and its comparison table, the changelog, a version number. The program still says 1.16.
