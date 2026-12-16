# DMR text messages

A build plan, written 13 December 2026. **Built the same day, not flashed** (`dev-instructions.md`, section 1, has the build; the Companion's side is in its `development.md`, 4.10). It puts DMR text messages on the Companion's Messages page, beside APRS, and it needs new firmware (link version 15). The version numbers are the user's to set.

- Section 1 answers the question asked first: can DMR text messages be made to work on this radio at all.
- Section 10 lists what is the user's to decide or to tell, each choice with a recommendation.
- Section 12 lists what only the radio can answer.

**How the build differs from this plan:**

- `applicationMain.c` changed as well: the radio's own PTT is masked while a job has the radio keyed (`dmrDataIsKeyed()`), as for a packet. 6.1 did not list it.
- A DMR conversation's second line puts a middle dot between the ID and the town (`DMR ID 3104123  ·  Phoenix, Arizona`), as the DMR page does; 2.2 has a comma.
- The Companion names the firmware it needs "KD7YCX Edition v1.9 or later" (`Connection.FirmwareForDmrText`), a placeholder until the user sets the version.
- The setting for the first form is labelled Text form: the group's labels are narrow.
- Cost (6.2): 3,040 bytes of code, 80 bytes of main RAM, 2,432 bytes of CCM. More code than the 2 to 2.5 KB expected.
- **Texts between other stations can be shown** (15 December 2026, the user's request; the Companion only, no firmware change): 2.5.

---

## 1. Can it be done

**Yes.** Everything a text message needs is already in the firmware or written down in the chip's datasheet, and since this summer other people have made it work on this same chip. What is left open can only be answered on the air, and one hand-over answers it (section 12).

| What has to be true | Is it | How it is known |
|---|---|---|
| The radio's DMR chip (HR-C6000) can receive and send the bursts a text is made of | Yes | Its datasheet (`original/OpenGD77-main/docs/data_sheets/C6000/HR_C6000_updated_chinese_translated_english.pdf`) lists "data transmission" and "data reception" among the four ordinary services of its layer 2 mode, with the register steps for each (5.4.5). Tables 5.2 and 5.3 say where a data header and its blocks are written and read: the same bytes the voice header uses. Section 5.4.1 says the chip does the error correction for every block kind, and the header's checksum |
| This firmware runs the chip in that mode | Yes | `HR-C6000.c` sends and receives voice by the same datasheet's voice steps, register for register (`0x40`, `0x41`, `0x50`, `0x51`) |
| A burst that is not voice already reaches the firmware | Yes | `hrc6000SysReceivedDataInt()` runs for every burst the chip has decoded. It reads the burst's kind from register `0x51` and its 12 bytes (`hrc6000HandleLCData()`), acts on voice headers, voice and terminators, and drops everything else. A text's header (kind 6) and blocks (kinds 7 and 8) are in "everything else" today |
| The firmware already sends a burst that is not voice | Yes, one | The repeater wake-up (`DMR_STATE_REPEATER_WAKE_1`): kind 3, written to those same 12 bytes, the chip adding the checksum. A text's header is kind 6 and a block kind 7, written the same way |
| The radio's hardware can do it | Yes | TYT's own firmware sends and receives texts on this radio, with this chip |
| Somebody has done it on this chip with OpenGD77 | Yes, in 2026 | Four OpenGD77 forks for the MD-UV380 and DM-1701 handhelds, and one separate firmware, send and receive texts through exactly the registers above (section 3.4). Their receive code was read for this plan: it sits in the same function, reads the same bytes |

**What is still open:**

1. **Nobody has shown texts working on an MD-9600 of hardware revision V5.** One fork has an MD-9600 build that its author says has not been on a radio. The separate firmware reports texts working on revisions V1 to V3.
2. Which of the three text formats in use the other station's radio sends, and what the user's repeater and its network do with a text (section 3).
3. Whether a text this radio sends is taken by a factory radio at the other end, and whether its receipt comes back in time.
4. **Whether this radio has been heard transmitting voice on DMR at all since the codec repair of v1.3.** The documents do not record it. A text cannot go out if voice cannot (section 10, question 6).

The design below keeps the firmware's part small and fixed, and puts everything that might need changing on the PC. Whatever the answers to 2 and 3 turn out to be, they are repaired in the Companion, without another flash.

---

## 2. What the user sees

### 2.1 The Messages page

Two keys above **New message**: **APRS** and **DMR**. One is lit. The page shows that kind's conversations and sends that kind of message; everything else on the page works as it does today.

```
[   APRS  2   ][   DMR  1   ]        W7ABC Kevin                    [ Delete conversation ]
[ +  New message            ]        DMR ID 3104123, Phoenix, Arizona
[ Search the messages       ]
-----------------------------                 Are you on the repeater tonight?   14:02
 W7ABC Kevin          14:02           Yes, on Mingus now                         14:03
 Are you on the repeater...           Delivered
 TG 3104 Arizona      Dec 12
 N7XYZ: Net at 7 tonight
-----------------------------        TO                MESSAGE                  98 letters left
[ Save all as CSV...        ]        [ W7ABC        ]  [ Write a message, then press Enter ] [ Send ]
```

- Each key carries the number of unread messages of its kind. The Messages tab's own number is both together.
- The page opens on the kind used last. A message of the other kind arriving does not change the page: its key's number goes up.
- Search, Delete conversation and Save all as CSV work on the kind shown.
- To the standard of the other pages: 28 px keys, softly rounded, the lit key filled as New message is.

### 2.2 A DMR conversation

- **One conversation for each DMR ID.** A reply has to go to the radio that sent the text, and a ham with two radios has two IDs.
- **Named from the names list** the DMR page already keeps (RadioID.net's): `W7ABC Kevin` in the list, and under the title `DMR ID 3104123, Phoenix, Arizona`. An ID in no list shows as `ID 3104123`.
- **A talk group's texts** are one conversation, `TG 3104 Arizona`, each message with its sender's callsign in front.

### 2.3 Writing a DMR message

- **To** takes a callsign or a DMR ID.
- A callsign is looked up in the names list. When it has one ID, that is all. When it has several, a short list opens to pick from, one line each: the ID, the town, and when this radio last heard it (from the DMR page's calls). The one heard here most recently is first.
- `TG 3104` in To writes to a talk group.
- **From the DMR page**: a key on a call's row and in the caller's window, **Send text**, opens the Messages page on DMR with To filled in. This is the usual way in: "I hear W7ABC, I text W7ABC".
- **Letters left** counts down from 140 (section 3.6).
- The text goes out on the DMR channel the radio is on, on its time slot and colour code, as its voice would. The message says which channel it went out on.

### 2.4 What becomes of a message

Under each message sent, one of:

| It says | Meaning |
|---|---|
| Waiting | The radio cannot send now, and the line says why: on an FM channel, scanning, transmitting, a station talking on the slot. It goes by itself when the radio can. **Stop** takes it back |
| Sending | On the air |
| Delivered | The other radio answered that it has the text |
| Sent | It went out, and no answer was asked for (a text to a talk group, or receipts turned off) |
| Not delivered | Sent three times, no answer. **Send again** starts over |

### 2.5 A message arriving

- A text for this radio's own DMR ID, or for a talk group, heard while the radio is on that DMR channel: it joins its conversation, with the sound, the taskbar flash and the unread number that an APRS message gets.
- When the sender's radio asks for a receipt, the Companion sends it by itself, at once. Without it the sender's radio says the text failed.
- The same text sent again by the other radio (because it missed the receipt) is shown once.
- Texts between two other stations are not shown and not kept, unless **Show texts between other stations** is ticked in Settings (DMR; off unless ticked). They then go to one conversation, **Other stations**, each with who sent it and who to. No sound, no unread number, no taskbar flash, and nothing is ever sent in answer: a receipt is only for a text to this radio's own ID. A right-click on one starts a text to its sender. At most 500 are kept. What is heard is what the radio hears: its channel and its time slot (section 11).

### 2.6 When something is missing

| Case | What happens |
|---|---|
| Firmware older than the one with link version 15 | The DMR key works and shows a line: DMR text messages need KD7YCX Edition of that version or later. APRS is as before |
| The radio is on FM, or scanning | DMR texts are not heard: a radio on another channel hears nothing of this one. Messages written wait (2.4) |
| The Companion is closed | The radio takes no notice of texts, as today. Nothing is kept for later (section 4) |
| No names list | Conversations show as `ID 3104123`, and To takes IDs only. Everything else works |
| A text in a form the program does not know | The conversation shows `A text arrived that could not be read`, and the Details page keeps its bytes. Those bytes are what it takes to add the form |

---

## 3. How a DMR text travels

### 3.1 On the air

A text is a short transmission on one time slot, made of bursts 60 ms apart, as voice is:

| Part | Bursts | What it is |
|---|---|---|
| Lead-in | 1 to 16 | Control blocks that say "data is coming for this ID", counting down. They give the receiving radio time to find the signal. The standard sets no number. As the projects of 3.4 measured it: TYT's firmware sends 16, Anytone 10, Motorola 15 or 16, BrandMeister 1 |
| Header | 1 | Who to, who from, how many blocks follow, whether a receipt is wanted, what kind of data it is |
| Blocks | 3 or more | The message: 12 bytes a block ("half rate") or 18 ("three-quarter rate"). The last block ends in a checksum of the whole message |
| Terminator | 0 or 1 | After a text that asks for a receipt, in simplex: it marks where the answer may start |

The header's 12 bytes (ETSI TS 102 361-1, 9.2.1):

| Byte | Content |
|---|---|
| 0 | Bit 7: to a talk group. Bit 6: a receipt is wanted. Low four bits, the kind: 2 without receipt, 3 with receipt, 1 a receipt, 13 short data |
| 1 | High four bits: what is inside (4 an internet packet, 10 short data). Low four: how many padding bytes |
| 2 to 4 | To |
| 5 to 7 | From |
| 8 | Bit 7: this is the whole message. Low seven bits: blocks to follow |
| 9 | With receipt: the message's number, 0 to 7 |
| 10, 11 | Checksum. The chip makes it and checks it |

With a receipt wanted, each block gives up two of its bytes to a block number and a checksum of its own, and the receiving radio answers with a header of kind 1: "got number n", or which blocks to send again.

**Checked while this was written:** the header checksum rule (CRC-CCITT, inverted, then XOR `CCCC`; `A5A5` for a lead-in block) was recomputed on four published captures: a TYT text's header, a lead-in block, a receipt, and a BrandMeister short-data header. All four agree.

### 3.2 What is inside: three forms

The standard says how the bursts are made and leaves the text itself to the makers. Three forms are in use.

| Form | Who sends it | Inside the blocks |
|---|---|---|
| **Motorola's** (TMS) | Motorola; TYT's factory firmware; Anytone set to M-SMS; BrandMeister's own services | A whole internet packet: IPv4 and UDP, port 4007, from address 12.(ID) to 12.(ID), or 225.(ID) for a talk group. Then a few bytes of Motorola's header and the text, two bytes a letter, low byte first. It has a receipt of its own, a second small text packet sent back a few seconds later |
| **"DMR Standard"** | Anytone set to DMR Standard; other Chinese-made radios | IPv4 and UDP again, port 5016, the four bytes `00 0D 00 0A`, then the text, low byte first. No receipt of its own |
| **Short data** | Hytera; BrandMeister when the user's SelfCare says ETSI | No internet packet. A header of kind 13 that names the letters' encoding, then the text, high byte first |

The Companion reads all three and tells them apart by the header and the port. An MD-380 with TYT's firmware was captured sending Motorola's form without a receipt at half rate (published, checksums recomputed). For the MD-9600's own factory firmware no capture was found; it is taken to do as TYT's other radios do until a real one says otherwise.

### 3.3 Which form this build sends

- **To a station that has texted this one:** the form, the rate and the receipt it used itself. What a radio sends, it takes.
- **To a station that never has:** Motorola's form, with the choice in Settings (DMR: `Motorola and TYT`, `DMR Standard`, `Short data`).
- **The three tries are not the same.** The first is the plainest form a factory capture shows: no link receipt, half-rate blocks, Motorola's own receipt asked for. If no answer comes, the next asks for the link receipt, with three-quarter-rate blocks, which is what BrandMeister's services and Motorola radios use. What a station answers to is remembered with its conversation and used first from then on.
- **Sixteen lead-in blocks**, as TYT's firmware sends. A project that tested against BrandMeister found that it gave no answer at all to texts with one or two, and answered the same text with sixteen.

The order of the tries is a starting point. The first hand-over will say which form the stations around the user really take.

### 3.4 Why OpenGD77 never had it, and who has done it since

OpenGD77's authors left text messages out. Their stated reason, as it is reposted on the forum's volunteer mirror: possible in principle, but the formats were proprietary and undocumented. Section 3.2 is what was missing; it has since been worked out by others from captures.

In 2026 several people added text messages to their own versions:

| Project | Radios | What it shows for this plan |
|---|---|---|
| punk-kaos/opengd77-SMS | MD-UV380, DM-1701 | The most careful of the forks. Reads data bursts in `hrc6000SysReceivedDataInt()` from page 2 address 0, sends them from the time slot state machine. Its notes list the traps of section 6.4 |
| dvosnl/opengd77-sms-experiment (PD0FR), pyopower/opengd77-sms | MD-UV380, DM-1701; an MD-9600 build "not yet tested on real hardware" | Texts between radios, through hotspots and to BrandMeister reported by forum testers. Published captures of real texts, used here as test examples |
| DK1DA/OpenGD77_DK1DA-Mod, uw5elk/OpenTYT | MD-UV380 | Two more independent ones, both forms with port numbers |
| RadioFoundry | MD-9600 among others | A separate firmware, not a fork. Reports texts working on air on MD-9600 revisions V1 to V3, and has the best public write-up of the chip and of what BrandMeister accepts |

All of them put the whole feature in the radio: menus, an inbox of a few texts, typing on the keypad. This plan does not (section 4), so none of them is taken over as it stands. What is taken is their evidence: which registers, which order, which traps.

**Licence.** This firmware and the Companion carry OpenGD77's licence, which forbids commercial use. The forks carry the same licence and RadioFoundry is MIT, so their code may be borrowed with credit. The other good references (MMDVMHost, dmrshark, HBNet, ok-dmrlib) are GPL or AGPL and cannot be mixed in: they are read to check behaviour, and nothing is copied. The Companion's code for the formats is written new, from the ETSI standard. `CREDITS.md` names the projects whose notes saved the work.

### 3.5 Networks

| Network | What it does with a text |
|---|---|
| **BrandMeister** | Sends a text for an ID to the repeater or hotspot where that ID was last heard, once: a radio that misses it has lost it. A SelfCare switch, TextCapture (off unless turned on), keeps texts and tries again for up to seven days. SelfCare also has a setting for the kind of radio, which decides the form of the texts BrandMeister sends to this ID; the Companion reads all three, so any setting will do |
| **Hotspots** (MMDVM, Pi-Star, WPSD) | Pass texts both ways without looking inside. An openSPOT sends a text back when it is sent to its echo ID |
| **c-Bridge networks** (DMR-MARC and regional ones) | One repeater group states that a text does not leave the repeater it was sent on. No general rule found |
| **TGIF, FreeDMR, DMR+** | Nothing authoritative found |

**Numbers that answer a text by themselves**, on BrandMeister, sent as a private text. They make a test possible with no second radio:

| Number | Send | It answers |
|---|---|---|
| 262993 | `echo`, `help`, `rssi`, `wx Phoenix` | A text. Seen answering in 2026 by two of the projects above |
| 310999 | `KD7YCX-9 hello` (a callsign, a space, the text) | Passes the text on as an APRS message, and answers `ack` or `rej` |

Whether these answer today is not confirmed.

### 3.6 The longest text

**140 letters to begin with.** That is the limit usually given for Motorola radios (not verified against a primary source); the limits of TYT's and Anytone's own firmware are not confirmed. 140 letters in Motorola's form are 27 half-rate blocks or 21 three-quarter-rate ones: with the lead-in, 2.6 or 2.3 seconds on the air. The radio's buffer (5.2) has room for twice that, so the figure can be raised in the Companion alone.

---

## 4. Who does what

**The radio passes bursts. The PC does everything that makes them a text.**

| The radio | The Companion |
|---|---|
| Hands every data burst it hears to the PC: its kind, its time slot, its bytes | Puts bursts together into a message, checks it, reads the text in whichever form it came |
| Sends the bursts the PC gives it, in order, on its channel: waits for a quiet slot, wakes the repeater, keys, reports | Makes the bursts for a text, in the form the other radio understands |
| Knows nothing of texts, forms or receipts | Receipts, tries, conversations, names, the file |

Why this way:

1. **Only the user can flash.** The forms differ between makers, and the projects of section 3.4 each needed many rounds on the air to get them right. With the forms in the Companion, a repair is a new `.exe`.
2. **Room.** 40 KB of code and 4.8 KB of main RAM are free on the radio. This way costs about 2.5 KB of code and almost no main RAM. One fork's text code alone is 4,500 lines.
3. **It can be tested on this PC**, end to end, against the simulated radio.
4. **The unknowns of the chip can be tried from the PC.** The PC gives the radio each burst's register value and length (5.2), so the points on which the other projects disagree (section 6.4) are settled by trying, not by flashing.

**What it costs:** texts are received only while the Companion is connected. With it closed the radio ignores them, as it does today, and a sender who asked for a receipt is told the text failed, which is true.

Not chosen:

- **An inbox on the radio's own screen.** A second build, with typing on the keypad microphone and a place in the radio's flash for the texts. It can be added later on the same bursts, and by then the forks' menus are there to borrow from (section 10, decision 1).
- **The chip's layer 3 mode**, in which the chip puts a whole text together by itself (datasheet, register `0x90`). No OpenGD77 code has ever run the chip in that mode, voice included.

---

## 5. The link, version 15

Two new KISS frames and one new answer. Only during a Companion's session (after `HELLO`), never on the USB KISS setting's link for other programs, and never in hotspot mode.

### 5.1 Bursts heard: command `0A`, radio to PC

One frame holds one or more bursts, each:

| Byte | Content |
|---|---|
| 0 | A number, one more for each burst, 255 then 0. A step in the numbers is a burst the PC did not get |
| 1 | High half: the burst's kind as the chip names it: 2 a terminator, 3 a control block (the lead-in is one), 6 a data header, 7 a half-rate block, 8 a three-quarter-rate block, 10 a full-rate block. Bit 0: the time slot, 0 for TS1. Bit 1: the chip's checksum flag said wrong. Bit 2: the signal is a repeater's, not a radio's |
| 2 | The radio's count of time slots, low byte (30 ms each). Two bursts with the same count are one burst told twice; a gap in the counts is a burst not heard |
| 3 on | The burst's bytes as the chip decoded them, from page 2 address 0: 12 for kinds 2, 3, 6 and 7, 18 for kind 8, 24 for kind 10 |

- Sent after `INFO` and `CALL`, before packets and sound.
- Up to 32 bursts wait on the radio (CCM RAM). One that finds no room is dropped, and its number goes with it.
- Every data burst on the radio's colour code is handed over, whoever it is for. The Companion keeps what is for this radio's ID (`myid` in `INFO`) or a talk group, and drops the rest after putting it together, or keeps it under Other stations when the user has asked for that (2.5).
- A header or control block whose checksum flag says wrong is counted and not sent. A block is sent whatever its flag says: blocks have no checksum of their own without a receipt, and what the chip's flag means for them is one of the things to find out.

### 5.2 Bursts to send: command `0B`, PC to radio

| Byte | Content |
|---|---|
| 0 | The PC's number for this transmission, 1 to 255. It comes back in the answer |
| 1 | Which part this is, from 0. Bit 7 set on the last part. A transmission is one to six parts |
| 2 | In part 0 only, flags. Bit 0: the PC has made the checksums of headers and control blocks itself (register `0x40` bit 3 for the length of the job, put back after) |
| then | The bursts in the order they go out. For each: the value for register `0x50` (`30` control block, `60` data header, `70` half-rate block, `80` three-quarter-rate block, `20` terminator), a length (1 to 24), and that many bytes for page 2 address 0 |

- The radio keeps up to 1,536 bytes of bursts (CCM RAM): more than twice the longest text of 3.6.
- The last part starts the job. One job at a time; a second is answered `DMRTX no id=8 sending`.
- The radio checks the lengths and that a data header's sender is its own ID. Everything else in the bytes is the PC's business. Giving the register value and the length as they are lets the PC try what the other projects disagree on (6.4) without new firmware.

### 5.3 The answer: `DMRTX`

| Message | Meaning |
|---|---|
| `DMRTX ok id=7 n=38 spi=0` | The last burst has gone: how many went, and how many of them the chip did not take (6.4, the first trap). The Companion sends again when `spi` is not 0 |
| `DMRTX no id=7 FM` | The radio is not on DMR. Also `scanning`, `RX only`, `out of band`, `radio busy`, as for `TX` and `PTT` |
| `DMRTX no id=7 chan. busy` | No quiet slot in 30 seconds |
| `DMRTX no id=7 no repeater` | The repeater did not answer the wake-up |
| `DMRTX no id=7 not my id` | A data header whose sender is not the radio's own DMR ID. The radio will not send under another station's ID, whatever asks it to |
| `DMRTX no id=7 too long`, `bad frame`, `sending` | More than 1,536 bytes; a length that does not add up; a job already waiting |

While a job waits or goes out, the requests that move the radio (`SELECT`, `MODE`, `TUNE`, `SCAN start`, `SWEEP start`) are answered `sending`, as they are for a packet.

An older Companion passes over command `0A`, as it does every command it does not know.

---

## 6. Firmware

### 6.1 What changes

| File | Change |
|---|---|
| `include/functions/aprsKiss.h` | `APRS_KISS_LINK_VERSION` to 15 |
| `functions/dmrData.c`, `.h` (new) | The bursts heard, waiting for the PC (a ring in `.ccmbuffers`). The bursts to send and the job that sends them: the channel checks, the wait for a quiet slot, keying, the result. Its header comment is the design. It knows kinds and lengths and nothing else |
| `hardware/HR-C6000.c` | Three changes to the stock driver. **(1)** In `hrc6000SysReceivedDataInt()`, after register `0x51` is read: a burst of the data kinds has its bytes read from the chip (page 2, address 0) and handed to `dmrData`. **(2)** `hrc6000HandleLCData()` passes over those kinds, so that a block of text is never read as a voice header. **(3)** In the time slot state machine, two new states that send the job's bursts (`0x41` = `80`, then the bytes to page 2 address 0, then `0x50`, in that order: 6.4), entered from `DMR_STATE_TX_START_1` when a job is on, and leaving through `DMR_STATE_TX_END_2`, without the voice terminator. On a repeater the stock wake-up and slot lock run first, as for voice |
| `functions/aprsKiss.c` | Command `0A` out (`OUT_DMRDATA` in `kissUsbOut()`, after `OUT_CALL`). Command `0B` in, copied to the job's buffer as it arrives, as command `08` is. `DMRTX` through the answer slot that `TX` uses |
| `functions/aprsKissRadio.c` | The channel checks for a job, shared with PTT's (`aprsSendCheckChannel()`), the sender check against `kissRadioOwnDmrId()`, and `sending` for the requests of 5.3 |
| `hosttest/test_aprs.c` | Stand-ins for the chip's side and a new section of checks (6.3) |
| `hosttest/radiosim.c` | Pretend bursts in, and a pretend station that answers what the PC sends, so that the Companion's tests run a text end to end |

A job keys the radio as an APRS packet does, without the transmit screen. Channel Watch and the band scan stand down for it as they do for a packet.

Not changed: every screen, the on-radio manual, the codeplug, the settings. Nothing on the radio looks different.

### 6.2 Budget

| | Free now (13 December build) | Expected cost |
|---|---|---|
| Code | 40,260 bytes on V4, the fullest | 2 to 2.5 KB |
| Main RAM | 4,844 bytes | About 48 bytes: indexes and the job's state |
| CCM RAM | 61,200 bytes (4,336 of 65,536 in use) | About 2.4 KB: the ring of bursts heard and the bursts to send |

The hook in the chip's interrupt adds about 24 bytes to the interrupts' stack. The `Stk` line of the diagnostics page reads it after a text has come in.

### 6.3 The PC test

A new section, the next free number, in `test_aprs.c`:

- a header and its blocks handed to the PC in order, with kind, slot, count and numbers, within 50 ms, after the `INFO` for the channel;
- a full ring drops a burst and the numbers show it;
- a header with a wrong checksum flag is not sent, a block with one is;
- nothing without a `HELLO`, nothing on FM, nothing in hotspot mode;
- a job of one part and of six sent burst for burst in order, each with its register value and length, then `DMRTX ok` with the count;
- a burst the chip did not take is counted in `spi`;
- on a repeater channel the wake-up first, and `no repeater` when it fails;
- the job waits while a station talks on the slot, and `chan. busy` after 30 seconds;
- every refusal of 5.3, and nothing keyed for any of them; `SELECT` answered `sending` while a job waits;
- a block of text is never taken for a voice header (the Last Heard list unchanged);
- `v=15`.

The three changes in `HR-C6000.c` talk to the chip, which the PC test replaces with a stand-in. They are read against the datasheet and the forks and are unproven until flashed (section 12).

### 6.4 What others ran into

From the notes of the projects of section 3.4. Each is designed for here; none has been seen on this radio.

| Trap | What is done about it |
|---|---|
| A write to the chip from the time slot interrupt fails silently when the main program is using the chip's link at that moment. The chip then sends the burst before it again, and the text is spoilt | The write's result is checked and counted; `DMRTX ok` carries the count (`spi=`) and the Companion sends again |
| `trxSetModeAndBandwidth()` called while a text is going out resets the slot state and cuts the text off after about six blocks. In the fork a menu closing caused it | No screen changes for a job here. Requests from the PC that would retune are answered `sending` (5.3), and Channel Watch stands down |
| The order of the three writes for a burst matters: `0x41`, then the bytes, then `0x50`, which by one fork's reading is how TYT's own firmware does it | Built in that order |
| A header written with register value `60` and with `64` both reported working; nobody knows what bit 2 does | The PC gives the value (5.2) |
| For a text with receipt the projects disagree on who makes each block's number and checksum: the chip (the MCU then writes 10 bytes a block) or the MCU (12) | The PC gives the length and the bytes (5.2), so both can be tried. The first try of 3.3 needs neither |
| A radio that sets "receipt wanted" on a text of the kind without receipt made every text need a second try | The Companion's headers follow the standard: the bit only with kind 3 |
| The receipt can start as the sender's last burst ends. A firmware that restarted its receiver after transmitting missed it every time | Weak point: the stock code does restart the receiver after a simplex transmission (`DMR_STATE_TX_END_2`). Section 12 |
| A three-quarter-rate block's 18 bytes are all at page 2 address 0 onward; bytes past the 18th are stale | 18 are read |
| BrandMeister does not answer texts with a short lead-in | Sixteen (3.3) |

---

## 7. Companion

| File | Change |
|---|---|
| `core/Radio.cs` | `KnowsDmrText` (version 15) |
| `core/Connection.cs` | The firmware sentence for it; command `0A` in (event `DmrBurstReceived`); `DmrSend()` (command `0B`, in parts); the `DMRTX` answers. Receipts go ahead of anything else waiting |
| `core/DmrData.cs` (new) | The layer under the text: reading and making headers, blocks and lead-in blocks, the padding, the three checksums (the header's, the whole message's, each block's), block numbers, putting bursts together with a time limit, the receipt. Section 3.1 |
| `core/DmrText.cs` (new) | The three forms: telling which one a message is in, reading it, writing it, Motorola's own receipt. Section 3.2 |
| `core/DmrMessages.cs` (new) | The DMR messenger: conversations by ID, the queue, the three tries and what each tries (3.3), receipts, copies, what each station answers to, the file |
| `core/Messages.cs` | The two messengers offer the page the same few things (who with, the messages with one, send, stop, remove, changed, arrived), so that the toggle changes where the page looks and nothing else |
| `core/DmrIds.cs` | Looking up by callsign as well as by ID (a second index, built when the list is loaded) |
| `app/MainForm.Messages.cs` | The two keys, the To box's two ways, the pick list, the words of 2.4 and 2.6 |
| `app/MainForm.Dmr.cs`, `CallerForm.cs` | **Send text** |
| `app/MainForm.Settings.cs`, `core/Settings.cs` | In the DMR group: the form for a station that has never texted (3.3), and a tick, **Ask for a receipt** |
| `app/MainForm.Api.cs`, `docs/api.md` | The API (below) |
| `preview/PretendRadio.cs`, `PreviewProgram.cs` | Pretend texts; scenes `dmrmsg` (a conversation), `dmrmsgnew` (the pick list), `dmrmsgold` (older firmware) |
| `test/DmrTextTests.cs` (new) | Every form read from the published captures and written back the same; the checksums against the captures' own; a text put together from bursts with one lost, one told twice, one sent twice; against `radiosim`: a text sent and delivered, a text received and its receipt sent, a text sent three times in the three ways and given up |

**The receipt has to be quick.** The Companion makes it ready when the header arrives (it then knows who asked and which number) and hands it to the radio the moment the last block is in.

**The Details page** writes one line for each message put together (who from, who to, the form, with or without receipt, the rate, the lead-in's length), and the bytes of any it could not read. These lines are what the hand-over is for.

**The API.** Whatever the window does, a program can do:

| Request or event | What it gives |
|---|---|
| `GET /api/dmr/messages` | The DMR conversations: who with, how many messages, how many unread, the last one |
| `POST /api/dmr/messages` | Send: `{"to": "3104123", "text": "Hello"}`; `to` may be a callsign with one ID, or `TG 3104` |
| `GET /api/dmr/messages/{id}` | A conversation's messages, oldest first |
| `POST /api/dmr/messages/{id}/read`, `DELETE /api/dmr/messages/{id}`, `POST /api/dmr/messages/{id}/{n}/stop` | As the APRS ones |
| `GET /api/export/dmr-messages.csv` | As Save all as CSV writes it |
| `GET /api/status` | Unread DMR messages beside the APRS count |
| Event `dmrmessage` | A text arrived, or one sent changed its state |

---

## 8. What is kept, and where

| What | Where | How long |
|---|---|---|
| DMR conversations | `dmr-messages.txt` in the data folder, in the shape of `messages.txt` | Until deleted. The oldest go when there are more than 2,000, as for APRS |
| The form each station texted in, and what it answered to | With its conversation | With the conversation |
| The bytes of a text that could not be read | The Details page, and its file when Details is being saved | As Details |
| On the radio | Nothing | |

Names are not written into the file, only IDs. A conversation's callsign and name are looked up when it is shown, as the DMR page does.

---

## 9. Order of work

| Step | What | Checked by |
|---|---|---|
| 1 | Firmware: `dmrData.c`, the three changes in `HR-C6000.c`, the two frames, `DMRTX`, the PC test's new section, the pretend station in `radiosim` | `make hosttest`, a V5 build without warnings, the budget read |
| 2 | Companion `core`: `DmrData`, `DmrText` with the three forms, the messenger, the Details lines | The Companion's tests, with the published captures and against `radiosim` |
| 3 | The page: the two keys, To, the pick list, the states; Send text on the DMR page; the two settings | The preview, one look at each new scene at 100% |
| 4 | **Hand-over**: the V5 test zip in `md9600/build/HW_V5/`, the Companion `.exe` beside it | The user flashes, has a text sent to the radio and sends one back (section 10, question 5, says with what), and reports on section 12 with the Details page saved |
| 5 | Repairs. Expected in the Companion alone: a form's bytes, the receipt, the order of the tries. A new flash only if the chip does not do as its datasheet and the forks say | The user's next texts |
| 6 | The API and `docs/api.md`; then the release on the user's word | `test/ApiTests.cs`; section 13 |

Both halves are built before the one hand-over, and the page itself is the test tool. There is no smaller trial worth a flash of its own: the firmware for a trial is the whole of the firmware. The checking is as agreed: the PC test, the Companion's tests, one preview look per scene.

---

## 10. For the user

Choices, each with a recommendation:

| | Question | Recommended |
|---|---|---|
| 1 | Texts only while the Companion is connected, or an inbox on the radio's own screen as well | **Companion only, now.** The radio's inbox can follow as a build of its own once texts are proven; it uses the same bursts |
| 2 | Receipts: ask for one with each text to a station, and answer other radios' requests by themselves | **Both yes.** "Delivered" is the point of a text, and a radio that asks and gets no answer says the text failed. A tick in Settings turns asking off |
| 3 | Texts to talk groups | **Show those heard; send one only when To says `TG`.** A text to a talk group goes to every radio listening to it |
| 4 | A DMR text written while the radio is on FM | **It waits** and goes when the radio is next on a DMR channel. Going to a chosen DMR channel to send it and back, as Channel Watch does, could come later |
| 5 | The version numbers | Who is talking (link 14) is built and not released. Both can go out together as firmware v1.9 and Companion 1.17, or this after it as v1.10 and 1.18 |

Questions only the user can answer. They do not hold up the build; they decide how the hand-over is run:

| | Question | Why it matters |
|---|---|---|
| 6 | Has this radio been heard on DMR by another station, by voice, since v1.3? | A text goes out through the same transmitter path. If voice has never been tried, that comes first |
| 7 | Which network is the Mingus repeater on (BrandMeister, a c-Bridge network, another)? Is there a hotspot in the shack? | BrandMeister, by repeater or hotspot, gives a test with no second radio: the numbers of 3.5. A c-Bridge network probably keeps texts on the one repeater |
| 8 | What can send this radio a text? The UV390 cannot while it runs OpenGD77. A friend's DMR radio with its maker's firmware will do, over the repeater or direct | Without a sender nothing can be proved. One text from any factory radio tells the form (3.2) and tries the receipt |

---

## 11. Not in this build

- **An inbox on the radio** (decision 1).
- **Texts while the radio is on FM, scanning or on another DMR channel.** One receiver, one channel.
- **Texts on the other time slot.** Once the radio has locked to its channel's slot it hears that slot only, as with voice.
- **Positions and other data over DMR** (a radio's GPS reports, its registration with the network). The bursts reach the Companion; it recognises them and passes them over. Positions could put DMR stations on the map later.
- **Texts in hotspot mode.** The hotspot code is stock and passes voice only.
- **Call alert, radio check and the like.** They are single control blocks, kind 3, and the new frames carry them. Not designed here.
- **Texts longer than 140 letters** (3.6), until it is known what other radios take.
- **Encrypted texts.** Not allowed on amateur bands, and not read.

---

## 12. Unproven until flashed

The hand-over is to answer these. None can be answered on the PC.

| Question | What to look at |
|---|---|
| Does the chip hand over data headers and blocks on this radio | The Details page: a line for each message put together, when a text is sent to the radio |
| Are the bytes whole and in order: the header not lost, no block dropped | The same lines: `put together` against `blocks missing` |
| What the chip's checksum flag says for a block | Bit 1 of each burst's second byte, in the Details bytes |
| Is the header caught when the channel was silent before the text (the radio has to find the signal first) | A text sent to a quiet repeater, and one sent straight after a voice over |
| Which form the other radio's text is in, with or without receipt, at which rate | The Details line says |
| Does a text sent from here reach the other radio | The other radio shows the text |
| Which of the three tries of 3.3 a factory radio answers | The Details line of the try that was answered |
| Is the receipt right both ways, and in time | "Delivered" here; no "failed" on the other radio |
| On a repeater: the wake-up, then the text on the right slot | A text sent with the repeater asleep |
| Does the radio behave while it sends a text without its transmit screen: the red light, the screen, back to receive in time for the receipt | The radio, during a send |
| Does a text passing by disturb anything: the green light, the Last Heard list, the speaker, the caller shown on the DMR page | A text sent by somebody else on the channel while listening |
| What the repeater and its network do with a text | A text to a station on another repeater, and one from there |
| How much of the interrupts' stack the new reading takes | The `Stk` line of the diagnostics page after a text |

**The weak points, as seen from here:**

- **The receipt's timing.** The PC makes the receipt: the last block goes to the PC, the receipt comes back and the radio keys. That is some tens of milliseconds, and a slot or two more on the air. The standard recommends that a sender wait 180 ms; what others measured is much longer (BrandMeister's own receipt comes half a second after the last block and a Motorola radio accepts it; that radio tries again after about 6 seconds). If some radio turns out not to wait, the radio must make the receipt itself: about 600 bytes more firmware and a second flash.
- **The receipt for a text sent from here, in simplex.** The stock code restarts the receiver after a simplex transmission, and a receipt that starts as the last burst ends may be missed (6.4). The first try of 3.3 does not depend on it: its receipt is Motorola's own, which comes seconds later. If the link receipt is missed in simplex, the repair is in `DMR_STATE_TX_END_2`, and a second flash.
- **The lock on the signal.** OpenGD77's receive state machine was written for voice. If it is still settling on the signal when the header passes, the header is lost and the text with it. The lead-in is there for this, and factory radios send ten to sixteen blocks of it; BrandMeister was seen to send one ahead of a text it delivers.
- **Revision V5.** Nobody has shown texts on a V5 board (section 1). The chip and its registers are the same on every revision; what differs between revisions is the radio around it.

---

## 13. At the release

- `EDITION_VERSION` and the Companion's version raised; the tests' `v=15`.
- Firmware README: the version in **How it compares**; its text messages row, third column, "DMR text messages on the computer, with the Companion"; a bullet under The OpenGD77 Companion; a line in What is proven.
- Companion README: the Messages section says both kinds, with a picture of the page on DMR; What you need.
- `CREDITS.md` in both: the projects of section 3.4 whose notes were used, KY4YI's text message specification, md380tools' capture.
- Both changelogs.
- The Companion's `docs/development.md`: commands `0A` and `0B` in the table of 4.1, `DMRTX` in 4.2, a section 4.10 for the bursts, the build in 7.3, the open questions of section 12 here in its section 11.
- `docs/dev-instructions.md`, section 1: the entry for this build, with what was and was not reported from the radio; the three changes to `HR-C6000.c`.
- `docs/HAL.md`: the chip's data kinds and the registers, with what the radio showed.
- `docs/api.md`: the requests and the event.

---

## 14. Sources

Read for this plan on 13 December 2026. The forks' documents are their authors' own reports; where this plan leans on one, section 12 has the matching question.

| What | Where |
|---|---|
| The chip's datasheet, in this workspace | `original/OpenGD77-main/docs/data_sheets/C6000/HR_C6000_updated_chinese_translated_english.pdf`: 5.3 (tables 5.2, 5.3), 5.4.1, 5.4.3 (table 5.5), 5.4.5, registers `0x40`, `0x41`, `0x50`, `0x51`, `0x90` |
| The standard: bursts, headers, checksums | ETSI TS 102 361-1 V2.6.1, <https://www.etsi.org/deliver/etsi_ts/102300_102399/10236101/02.06.01_60/ts_10236101v020601p.pdf> (8.2.2, 9.2, annex B) |
| The standard: the lead-in block | ETSI TS 102 361-2 V2.5.1, <https://www.etsi.org/deliver/etsi_ts/102300_102399/10236102/02.05.01_60/ts_10236102v020501p.pdf> (7.1.2.5) |
| The standard: data, timers | ETSI TS 102 361-3 V1.3.1, <https://www.etsi.org/deliver/etsi_ts/102300_102399/10236103/01.03.01_60/ts_10236103v010301p.pdf> (5.7.1, 7.2.4, annex A) |
| The fork read most closely | <https://github.com/punk-kaos/opengd77-SMS> (`source/hardware/HR-C6000.c`, `include/functions/sms.h`) |
| Captures of real texts, the register table, KY4YI's specification | <https://github.com/pyopower/opengd77-sms> (`DOCUMENTATIE/`) |
| The first OpenGD77 text build, and its testers | <https://github.com/dvosnl/opengd77-sms-experiment>, <https://www.opengd77.org/viewtopic.php?t=45> |
| Two more forks | <https://github.com/DK1DA/OpenGD77_DK1DA-Mod>, <https://github.com/uw5elk/OpenTYT> |
| The chip written up, and what BrandMeister accepts | <https://github.com/RadioFoundry/RadioFoundry> (`docs/spec/modem-hrc6000.md`, `docs/spec/dmr-data.md`) |
| A TYT text captured on the air | <https://github.com/travisgoodspeed/md380tools> (`applet/src/dmr.c`) |
| OpenGD77's position on text messages, as reposted | <https://www.opengd77.org/viewtopic.php?t=27> |
| BrandMeister: TextCapture, its change log, the service numbers | <https://news.brandmeister.network/new-textcapture-feature-the-sms-store-and-forward-service-you-can-now-enable-in-your-self-care/>, <https://wiki.brandmeister.network/index.php/Changelog>, <http://wiki.bm262.de/doku.php?id=servicenummer>, <https://wiki.brandmeister.network/index.php/APRS> |
| A c-Bridge group on texts | <https://www.rats.net/systems/dmr-resources/ip-data-messaging> |
| Read to check behaviour only (GPL, nothing copied) | <https://github.com/nonoo/dmrshark>, <https://github.com/g4klx/MMDVMHost>, <https://github.com/kf7eel/hbnet>, <https://github.com/OK-DMR/ok-dmrlib> |

Not confirmed by anything read: the form the MD-9600's own factory firmware sends; whether TYT's firmware asks for a receipt on a text to one station (one capture says no, one fork's reading of the firmware says yes); the longest text each maker's radio takes; whether the BrandMeister numbers of 3.5 answer today; what TGIF, FreeDMR and DMR+ do with a text.
