# Credits

OpenGD77-MD9600-KD7YCX is a derivative of two other projects. Almost all of the code in it was written by other people, and this file says who.

## OpenGD77

The firmware itself: everything the radio does apart from what is listed below, including DMR, FM, the menu system, the codeplug and the APRS position beacon.

- Originally conceived by Kai Ludwig, DG4KLU.
- Developed by Roger Clark, VK3KYY / G4KYF, the lead developer, with Daniel Caujolle-Bert F1RMB, Alex DL4LEX, Colin G4EML, and many others. Jason VK7ZJA (SK) is remembered in the firmware's own credits.
- Website and official releases: <https://www.opengd77.com>
- User guide: <https://github.com/LibreDMR/OpenGD77_UserGuide>

This project is built on the OpenGD77 MD-9600 source, release 20240908. That source is the first commit of this repository, unmodified, under the tag `opengd77-20240908`.

## TA8BMO Special Edition

The features this project exists for. TA8BMO wrote them for the TYT MD-UV380 family of handhelds, in "OpenGD77 – TA8BMO Special Edition":

- the discovery that received FM audio can be brought into the processor through the HR-C6000's codec, with no extra hardware, which is what makes on-radio decoding possible at all;
- the APRS, 5-Tone, DTMF and Morse decoders;
- sending APRS messages, with the pages to write one for a callsign, a WhatsApp number or an e-mail address, and the fixes to OpenGD77's APRS transmitter that came with it;
- the call log;
- the Logs, User Manual and Radio Setup menus, and the codeplug routines behind Radio Setup (new channel, new zone, zone editing, channel delete, APRS settings, power-on password, 5-Tone contacts).

This port takes them from version 1.2 of his edition.

- Source and releases: <https://github.com/TA8BMO/OpenGD77-TA8BMO>
- If his work is useful to you, he accepts a cup of tea: <https://buymeacoffee.com/ta8bmo>

TA8BMO's own starting point was [jamarju's fork](https://github.com/jamarju/opengd77) of OpenGD77 20240908.

Every file that comes from his source keeps his copyright line.

## KD7YCX

The port to the TYT MD-9600:

- an audio hub with two ways of capturing receive audio and automatic choice between them. The handheld's method decoded nothing on the MD-9600, so a second route samples the receiver's audio with the processor's own converter;
- every screen redrawn for a 128 × 64 one-colour display and a front panel without digits;
- the message pages rewritten for the MD-9600's keys, with a check that the channel is clear before the radio keys, and the reason on the screen when a message cannot be sent;
- a diagnostics page that shows, on the radio, where audio is and is not arriving;
- the on-radio manual rewritten for the MD-9600;
- a command-line build that needs no IDE, for all four hardware revisions;
- a PC test that runs the real decoder and screen code against generated signals. It found a fault in the Morse decoder that is also in the handheld source, fixed here.

## Services the message pages use

The firmware only sends an APRS message addressed to these. They are run by other people, free of charge, and are not part of this project:

- the APRS-WTSAPP gateway, as described by 9M2PJU at <https://hamradio.my/?p=9394>
- the APRS e-mail server, EMAIL-2: <https://aprs-is.net/Email.aspx>

## Third-party components

The source tree contains, as OpenGD77 does, the STM32 HAL and CMSIS (STMicroelectronics and Arm), FreeRTOS (Amazon), the STM32 USB device library and SEGGER RTT. Each keeps its own licence in its own folder.

The DMR voice codec is not part of this source or of any image built from it. The firmware loader copies it from TYT's official firmware when a radio is flashed.

## Licence

The OpenGD77 licence covers all of the above: see [LICENSE](LICENSE). Commercial use is not permitted.
