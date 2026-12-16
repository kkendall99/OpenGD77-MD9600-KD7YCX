# DMR: who is talking

A build plan, written 13 December 2026. **Built the same day and handed over for the radio, not flashed yet** (docs/dev-instructions.md, section 1; one deviation, in section 11). Expected to go out as firmware **v1.9** (link version 14) with **Companion 1.17**; the numbers are the user's to set.

The four decisions that were the user's were made on 13 December 2026 (section 9). The design is settled, so that it can be built once.

---

## 1. What it is

When the radio receives a DMR call, the Companion says who is talking: on the radio's display in the window, in a list of every call heard, and on each recording. Today a DMR call is a green light and a signal reading, and nothing about the person.

It has three parts:

| Part | What it does |
|---|---|
| Firmware | Tells the PC who the caller is. The radio already knows: it shows the caller on its own screen and keeps a Last Heard list. It only has to say so on the USB link |
| Companion | Shows the caller on the display, keeps the list of calls, labels the recordings, and offers all of it to the API |
| A list of names | The radio sends a number, the caller's DMR ID. The callsign, name and town for each number come from RadioID.net's public list, which the Companion keeps on the PC. The radio's own list is limited by its flash; the PC has room for everyone |

Nothing new is stored on the radio, and no screen of the radio changes.

---

## 2. What the user sees

### 2.1 On the radio's display, in the window

While a DMR station talks:

```
CH 12  W7ABC Kevin                          DMR  CC1  TS1  25W
442.800 00 MHz    TG Arizona                          -71 dBm
                  FROM Phoenix, Arizona
S ||||||||||||||                                        S9+20
```

- The caller's **callsign and first name** take the place of the channel's name on the top line, as on the radio's own screen. The channel's number stays in front.
- The two small lines, which on FM read OFFSET and PL, read the **talk group** (its name, or its number when it has none) and **where the caller is from**.
- When the talker stops, the channel's name and the usual small lines come back.
- A private call reads `PRIVATE CALL` on the talk group's line.
- A caller who is in no list shows as the name the radio gave for them, or `ID 3104123`.

### 2.2 The DMR page

A new tab, **DMR**, after Channel. One tool bar over a list, to the standard of the Audio and Channel pages (40 px bar, 28 px keys, 34 px rows, tick boxes, softly rounded corners).

```
[ Search            ]  [ Talk group: All ]                    [ Save List ]  [ Delete selected ]

[ ]  Time      Callsign  Name    From                Talk group      Channel        TS  Length  Signal
[ ]  TALKING   W7ABC     Kevin   Phoenix, Arizona    Arizona 3104    AZ Statewide   1   0:14    S9 -73 dBm
[ ]  14:02:11  VA3BOC    Hans    Cornwall, Ontario   North America   AZ Statewide   1   0:41    S7 -98 dBm   [Play] [QRZ]
[ ]  14:01:30  W7ABC     Kevin   Phoenix, Arizona    Arizona 3104    AZ Statewide   1   0:22    S9 -74 dBm   [Play] [QRZ]
```

- **One row for each time a station talks** (each press of their PTT), newest at the top. The station talking now is the top row, marked TALKING, its length counting.
- **Search**: each word typed is looked for in the callsign, name, place, talk group and channel.
- **Talk group**: show one talk group's calls only. All shows them all again.
- **Play**, on a row whose call was recorded, plays that recording. **QRZ** opens the caller's page on qrz.com.
- **Click a heading** to sort by it. **Save List** saves the list for Excel. Tick rows and **Delete selected** removes them (it asks first); the box in the heading ticks them all.
- **Double-click a row** for the caller's window: everything known of that ham, one fact to a line (callsign, name, town, state, country, DMR ID, times heard, time talked in all, first and last heard, the talk groups they were heard on), and under it their calls with Play.
- **From** is the town and the state for the United States and Canada, the town and the country elsewhere.
- The list is kept until rows are deleted, as recordings are.

### 2.3 The Audio page

- A **Caller** column after Channel: `W7ABC Kevin` on a DMR recording, empty on FM.
- **Each caller is a recording of their own.** Today a recording ends when the sound stops; two DMR stations who follow each other without a pause would land in one. A change of caller now ends one recording and starts the next.

### 2.4 Settings

A group **DMR**, like the API's:

- A tick, **Look up callers' names**, on to begin with.
- A line saying what the program has: `291,304 names, list of 13 December 2026`, or `No list yet`, or why the last fetch failed.
- A key, **Fetch now**.

### 2.5 When something is missing

| Case | What happens |
|---|---|
| Firmware older than v1.9 | The DMR page says that it needs KD7YCX Edition v1.9 or later. Everything else works as before |
| No internet, or the tick is off | Callers show as the name the radio gives (from its own contacts and its own ID list), or as `ID 3104123`. Calls are listed all the same. When a list arrives later, the calls already listed get their names: the list is looked up when a row is shown, not when it is written |
| A caller in no list | The same: the radio's name for them, or the ID |
| The radio's DMR filter leaves a call out | What the radio does not play, the Companion does not list |

---

## 3. Where the names come from

For each caller the Companion uses the first of these that it has:

1. **RadioID.net's list on the PC**: callsign, first name, town, state, country.
2. **The name the radio gives**: what its own screen would show, from its contacts and its own ID list, or the name the caller's radio sends along with the call (the talker alias).
3. **The number**: `ID 3104123`.

The list:

| | |
|---|---|
| Address | `https://radioid.net/static/user.csv` |
| Size | 17.2 MB on 13 December 2026, about 300,000 lines, renewed every day |
| Columns | `RADIO_ID,CALLSIGN,FIRST_NAME,LAST_NAME,CITY,STATE,COUNTRY` (checked 13 December 2026) |
| Kept | In the data folder, `DmrIds/user.csv`. In memory only an index: each ID and where its line is in the file, about 4 MB. A line is read from the file when it is needed |
| Fetched | By itself the first time the program runs with the tick on, then once a week, and when Fetch now is pressed. It asks only for a list newer than the one it has, so an unchanged list costs nothing |
| Safe | Downloaded beside the old one and checked (the heading line as above, 100,000 lines or more) before it replaces it. A broken download never costs the list already there |
| Private | The request is the same for everybody: it carries the program's name and version, as the map's requests do, and nothing of the user's. **No ID is ever sent anywhere to look somebody up**: the looking up is done on the PC |

Once a week is deliberate: the list is large, and the site is free to use.

Talk groups are named as they already are in the New window: the radio's own name for the talk group first, then the built-in table (`core/TalkGroupNames.cs`), then `TG 31337`.

---

## 4. The link, version 14

One new message from the radio, and one new field. Only during a Companion's session (after `HELLO`), never on the USB KISS setting's link for other programs.

| Message | Direction | Example | Meaning |
|---|---|---|---|
| `CALL` | Radio to PC | `CALL id=3104123 tg=3104 ts=1 name=W7ABC Kevin` | A station is talking: its DMR ID, the talk group, the time slot (1 or 2), and the name the radio's own screen gives it. `name=` is last and runs to the end of the line; it is left out when the radio has nothing but the number |
| `CALL` | Radio to PC | `CALL id=3104123 pc=3104999 ts=2` | The same for a private call: `pc=` is the ID called, in place of `tg=` |
| `CALL end` | Radio to PC | `CALL end` | The talker has stopped |
| `INFO` | Radio to PC | `... myid=3104555` | On DMR, the radio's own DMR ID, so that the program can say when a private call is for this station |

Rules:

- `CALL` is sent when a talker comes up; again when its ID, talk group, slot or name changes while it is up (the name the caller's radio sends arrives a second or so into the call); and once when a session begins in the middle of a call.
- It is the newest state, not a queue: if the port is busy, what goes when it is free is who is talking then.
- In `kissUsbOut()` it goes after `INFO` and before packets and sound. When a scan stops on a call, the `INFO` naming the channel therefore arrives first, and the call is listed under the right channel.
- Not while the radio transmits, and not in hotspot mode.
- **The Companion does not depend on `CALL end` arriving.** It ends the call itself when the channel changes, when the radio transmits, when the link is lost, and when the receive light has been off for two seconds.
- An older Companion passes over `CALL` and `myid`, as it does every message it does not know.

---

## 5. Firmware

### 5.1 What changes

| File | Change |
|---|---|
| `include/functions/aprsKiss.h` | `APRS_KISS_LINK_VERSION` 13 to 14 |
| `functions/aprsKissRadio.c`, `.h` | New `kissRadioDmrTalker()`: is a station talking, and who. It reads what the DMR code already keeps: the talker flags in `uiDataGlobal.rxBeepState` (`RX_BEEP_TALKER_HAS_STARTED` without `RX_BEEP_TALKER_HAS_ENDED`), and the head of the radio's Last Heard list, `LinkHead` (`id`, `talkGroupOrPcId`, `contact`, `talkerAlias`), which `lastHeardListUpdate()` fills on every call. The slot is `dmrMonitorCapturedTS` when it is set, else `trxGetDMRTimeSlot()`, as `lastHeardListUpdate()` takes it. False on FM, while transmitting and in hotspot mode. Also `kissRadioOwnDmrId()` |
| `functions/aprsKiss.c` | `kissCallSample()`, run with STAT's sampling (every 25 ms, in a session only): compares the talker with what was last told and sets `kissCallPending`. `OUT_CALL` in `kissUsbOut()`, after `OUT_INFO`; the text is written into the buffer already there. `myid` in `kissInfoSnapshot()` and `kissInfoText()`, so a change of ID sends a new `INFO` |
| `hosttest/test_aprs.c` | A stand-in for a received call, and a new section of checks (5.3) |
| `hosttest/radiosim.c` | A way to make a pretend call, so that the Companion's tests can hear one |

No change to `HR-C6000.c`, `uiUtilities.c` or any screen: the link reads what they already keep. The name is `LinkHead->contact`, or `LinkHead->talkerAlias` when the contact is only `ID:` and a number, which is the choice the radio's own screen makes.

### 5.2 Budget

| | Free now (V5, 12 December build) | Expected cost |
|---|---|---|
| Code | 41,580 bytes | 500 to 700 bytes, and about 200 more for the stack reading (5.4) |
| Main RAM | 4,868 bytes | 16 to 24 bytes: the pending flag and what was last told. No buffer: the text is built when it is sent. The stack reading costs none |

The on-radio manual is not changed: nothing on the radio looks different.

### 5.3 The PC test

A new section, the next free number, in `test_aprs.c`:

- a call told with its ID, talk group and slot within 50 ms of the talker coming up, after the `INFO` for its channel;
- `name=` when the radio has a name, absent when it has only the number, and a second `CALL` when the name arrives late;
- a private call told with `pc=`;
- a change of talker without a pause told as a new `CALL`, with no `CALL end` between;
- `CALL end` when the talker stops; none sent twice;
- a session begun in the middle of a call told who is talking;
- nothing without a `HELLO`, nothing on FM, nothing while transmitting;
- `myid` in `INFO` on DMR, and a new `INFO` when it changes;
- `v=14`.

`kissRadioDmrTalker()` itself reads the DMR code, which the PC test replaces with a stand-in. It is read against `HR-C6000.c` and `uiUtilities.c` and is unproven until flashed (section 11).

### 5.4 The stack reading, in the same build

Not part of this feature. It goes into the same firmware build because that is the cheapest place for it (decided, section 9).

**Why.** `docs/dev-instructions.md` (3.3) treats 4,000 bytes of free main RAM as a floor, and 4,868 are left. That floor was never measured. What the free RAM is, read from the source on 13 December 2026:

| Stack | Size | Who uses it |
|---|---|---|
| The gap between `end` and `_estack` | 4,868 bytes, the "main RAM free" figure | Every interrupt, and so the audio decoders, which run in interrupts. Also `main()` before the tasks start. The C library's own heap grows into it from the bottom (`_sbrk()` in `Core/Src/sysmem.c`) |
| The main loop's task, `defaultTask` | 8,192 bytes (`2048 * 4` in `Core/Src/main.c`) | The main loop: every screen, the link, `kissUsbOut()`'s 320-byte text |
| `hrc6000Task` | 5,000 bytes (`HR-C6000.c`) | The DMR chip's task |
| `beepTask` | 1,000 bytes (`sound.c`) | Beeps |

The three tasks' stacks come out of FreeRTOS's own 20,480 bytes (`configTOTAL_HEAP_SIZE`), not out of the gap. So the figure this project has been watching is the interrupts' stack only, and the main loop's stack, where most new code puts its variables, has never been looked at either.

**What is built.**

- At start-up, in `main()` before the tasks start, the gap is filled with a pattern from `end` up to just under the stack in use.
- One more turn of the last line of the diagnostics page (Logs > APRS Log, hold Ent), beside `ok`, `WI` and `Sq`:

  ```
  Stk i3120 m5210 c2100
  ```

  Bytes **never used** since switch-on: `i` of the interrupts' stack (pattern bytes still untouched, counted from `end`), `m` of the main loop's task, `c` of the DMR chip's task (`uxTaskGetStackHighWaterMark()`, which the build already includes). 21 characters at the most. The beep task is stock, small and left out.
- A new small file, `functions/stackGauge.c`: the fill, the count, the line. `menuAPRSLog.c` gives it its turn.

The figures only ever go down, so they are worth reading after the radio has done its hardest work: a DMR call, an APRS packet decoded with the Companion connected and Listen on, a transmission from the PC, a band scan.

**What it settles.** With the three figures from the radio, `dev-instructions.md` 3.3 gets a floor that is measured. If `i` shows thousands of bytes never used, there is room for features that need RAM. If it is small, the next step is moving buffers into the CCM RAM, before anything else is added.

---

## 6. Companion

| File | Change |
|---|---|
| `core/Radio.cs` | `KnowsCalls` (version 14); the parser for `CALL`; `myid` in `INFO` |
| `core/Connection.cs` | `FirmwareForCalls = "KD7YCX Edition v1.9 or later"`; an event, `CallChanged` |
| `core/DmrCalls.cs` (new) | A call (start, length, ID, talk group or private, slot, colour code, frequency, channel, strongest signal, the radio's name for the caller, its recording) and the list of them: begun on `CALL`, ended on `CALL end` or by the rules of section 4, the signal taken from `STAT` while it lasts, written to `dmr.log`, read back at the start, searched, filtered, deleted, saved as CSV |
| `core/DmrIds.cs` (new) | The names list: the index, the lookup, the fetch on a thread of its own, the check before a new list replaces the old |
| `core/Recordings.cs` | A recording remembers its caller's ID, talk group and the radio's name for them: three more fields at the end of its line in the index, which older versions of the program pass over. A change of caller splits the recording |
| `app/RadioDisplay.cs`, `HeaderBar.cs` | The caller on the display (2.1) |
| `app/MainForm.Dmr.cs` (new) | The DMR page (2.2) |
| `app/CallerForm.cs` (new) | The caller's window |
| `app/MainForm.Audio.cs` | The Caller column |
| `app/MainForm.Settings.cs`, `core/Settings.cs` | The DMR group (2.4) |
| `app/MainForm.Api.cs`, `docs/api.md` | The API (below) |
| `preview/PretendRadio.cs`, `PreviewProgram.cs` | Pretend calls; scenes `dmr` (the page with calls), `dmrtalking` (a station talking: the display and the top row), `dmrold` (older firmware) |
| `test/CompanionTests.cs` | Checks for the parser, the list of calls, the names list and the split of a recording; against `radiosim`, a call heard end to end |

**The API.** The API's promise is that a program can do whatever the window does:

| Request or event | What it gives |
|---|---|
| `GET /api/status` | A new `dmrCall`: the station talking now, or `null` |
| `GET /api/dmr/calls` | The list, newest first, with `limit`, `before` and `search` |
| `GET /api/dmr/callers/{id}` | What the names list says of an ID |
| `POST /api/dmr/calls/delete` | Delete calls, as `recordings/delete` does |
| `GET /api/export/dmr` | The list as CSV, as Save List writes it |
| `GET /api/recordings` | Each DMR recording gains its `caller` |
| Event `dmr` | A call began, changed (a name arrived) or ended: the call, with `happened` |

---

## 7. What is kept, and where

| What | Where | How long |
|---|---|---|
| The calls heard | `dmr.log` in the data folder: one line for each time a station talked, tab-separated, written when it ends | Until deleted. The oldest lines go when the file passes 50,000 |
| The names list | `DmrIds/user.csv` in the data folder | Replaced by each newer list |
| A recording's caller | Its line in the recordings' index | With the recording |
| On the radio | Nothing | |

Names are not written into `dmr.log` or the index, only the ID and the radio's own name for it. A row's callsign, name and place are looked up each time it is shown, so a list fetched later, or a ham who registers later, names the old rows too.

Only calls heard while the Companion is connected are listed. What the radio heard before is in its own Last Heard list and is not read back.

---

## 8. Order of work

| Step | What | Checked by |
|---|---|---|
| 1 | Firmware: `CALL`, `myid`, the PC test's new section, the pretend call in `radiosim`; the stack reading (5.4) | `make hosttest`, a V5 build without warnings, the budget read |
| 2 | Companion `core`: the parser, the calls, `dmr.log`, the names list, the recording's caller | The Companion's tests, against `radiosim` |
| 3 | The window: the display, the DMR page, the caller's window, the Audio column, the Settings group | The preview, one look at each new scene at 100% |
| 4 | The API and `docs/api.md` | `test/ApiTests.cs` |
| 5 | **Hand-over**: the V5 test zip in `md9600/build/HW_V5/`, the Companion `.exe` beside it | The user flashes, listens to DMR with the program open, and reports on section 11 |
| 6 | Repairs from the radio, then the release on the user's word | Section 12 |

Both halves are built before the one hand-over: the Companion's side runs against the simulated radio, so the radio need only be flashed once. The checking is as agreed for firmware and the link: the PC test, the Companion's tests and one preview look per scene. No reviewer agents and no other scales unless asked for.

---

## 9. Decided

The user, 13 December 2026, on the four questions put with a recommendation each: "Your recommendations sound good".

| | Question | Decided |
|---|---|---|
| 1 | The names list: fetched by itself, or only when a key is pressed | **By itself**: the first time the program runs, then once a week, without asking, as the map fetches its pictures. The tick in Settings turns it off |
| 2 | The caller on the display: in place of the channel's name, or on the two small lines | **In place of the channel's name** while they talk, as on the radio's own screen; the channel's number stays, and the small lines give the talk group and the town. A preview picture goes to the user before it is wired in |
| 3 | The list: a row for each time a station talks, or one row for each station | **A row each time.** Search finds one station's rows, and the caller's window adds them up |
| 4 | A stack reading on the radio's diagnostics page, in the same firmware build | **Yes** (5.4) |

Not chosen, and not to be built unless asked for: a key that must be pressed before any names are fetched; the caller on the small lines; one row per station.

---

## 10. Not in this build

- **This station's own transmissions** are not listed. The radio's Last Heard list does not have them either.
- **Calls the radio heard with the Companion closed.**
- **Calls on the other time slot, or left out by the radio's DMR filter.** The radio does not decode what it does not play.
- **Private calls made from the Companion**, DMR text messages, and anything that transmits. This feature only listens.
- **Adding a heard talk group to the channel** from its row. The Edit window already does it; a key on the row could come later.
- **A caller's position.** Some radios send one with the call and the firmware keeps it (`locationLat`, `locationLon` in `LinkItem_t`). It could put DMR callers on the map later.
- **Names typed by the user for a caller.** The radio's own contacts already do this, and their names reach the Companion as the radio's name for the caller.

---

## 11. Unproven until flashed

The hand-over is to answer these. None can be answered on the PC.

| Question | What to look at |
|---|---|
| Does the caller show within about a second of the voice starting | The display, on any busy talk group |
| Does the row end when the talker stops, and not stay through the repeater's hang time | The top row's TALKING, and the lengths |
| Is one over cut in two by a moment of bad signal | Two rows for one over, on a weak station |
| Two stations one straight after the other | Two rows, two recordings, the right name on each |
| A call joined part-way through | The caller appears a second or so late, the length counted from there |
| A private call to this radio | `PRIVATE CALL` on the display, and the row |
| A scan that stops on a DMR call | The row names the channel the scan stopped on |
| Channel Watch going to a DMR channel | The same |
| The name the radio gives, with the names list turned off | The radio's contact name or callsign in the row, not only the number |
| Does anything on DMR sound or behave differently with the program connected | The radio's own speaker, its beeps, its screen |
| Nine tabs at the window's opening width on Windows | The tab bar, at 100% and at the user's own scale |
| How much stack is truly spare (5.4) | The `Stk` line of the diagnostics page, read after a DMR call, a packet decoded with Listen on, a transmission from the PC and a band scan: the three figures |

**As built (13 December 2026):** not from the caller beep's flags. Reading the code showed they are not raised again for a talker whose radio sends no talker alias when they follow another without a pause, or key again within 2.4 s (the link control equals the one kept). "Up" is a voice frame in the last second, read by a new read-only accessor in the stock `HR-C6000.c` (`HRC6000VoiceIsRecent()`, from `hrc.qsoDataTimeout`), with the source ID the chip last decoded equal to the Last Heard list's head; nobody is told 200 ms after that stops (`KISS_CALL_HOLD_MS`). The paragraph below was the plan.

Known weak point: when a talker is "up" is taken from the flags the radio's own caller beeps use. If those turn out to rise late or fall early on the radio, the fallback is to take the start from `lastHeardListUpdate()` and the end from the DMR code's own end of call in `HR-C6000.c`, which costs two one-line hooks in stock files.

---

## 12. At the release

- `EDITION_VERSION` and the Companion's version raised; the tests' `v=14`.
- Firmware README: the version in **How it compares**; in its DMR row, third column, "Callers' names and towns on the computer, from the worldwide list"; in its On a computer row, "Every DMR call heard, with who it was"; a bullet under The OpenGD77 Companion; a line in What is proven.
- Companion README: a section **DMR** under What it does, a picture of the page, the Audio section's Caller column, What you need ("1.8 without the DMR page").
- Both changelogs.
- The Companion's `docs/development.md`: `CALL` and `myid` in the table of 4.2, the build in 7.3, the open questions of section 11 here in its own section 11.
- `docs/dev-instructions.md`, section 1: the entry for this build, with what was and was not reported from the radio. Section 3.3: the Main RAM row says which stack the gap is, with the three figures read from the radio and the floor they give.
- `docs/aprs_port.md`, the diagnostics page: the `Stk` line and how to read it.
- `docs/api.md`: the requests and the event.
