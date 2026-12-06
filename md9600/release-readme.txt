OpenGD77 for the TYT MD-9600: KD7YCX Edition v@VERSION@
Ready-built firmware images

Custom OpenGD77 firmware for the TYT MD-9600 mobile radio. It decodes APRS
on the radio itself and lists the stations it hears, with distance and
bearing. It also logs 5-Tone and DTMF codes and Morse, carries a manual
inside the radio, and has a Radio Setup menu for making channels and zones
without a computer.

What it does, how to use it, the source, and where to report a problem:

    https://github.com/kkendall99/OpenGD77-MD9600-KD7YCX

THESE FILES ARE FOR THE MD-9600 ONLY. Never flash them to a handheld.


In this folder
--------------

    OpenGD77-MD9600-KD7YCX-v@VERSION@-HW_V1.bin    hardware revision V1
    OpenGD77-MD9600-KD7YCX-v@VERSION@-HW_V2.bin    hardware revision V2
    OpenGD77-MD9600-KD7YCX-v@VERSION@-HW_V4.bin    hardware revision V4
    OpenGD77-MD9600-KD7YCX-v@VERSION@-HW_V5.bin    hardware revision V5
    SHA256SUMS     SHA-256 checksums of the four images
    license.txt    the OpenGD77 licence
    CREDITS.md     who wrote what

Flash one image: the one for your radio's hardware revision. A running
OpenGD77 shows the revision under Menu > Firmware info. An image for the
wrong revision will not tune correctly.

Not every revision's image has been tried on a real radio. Before you
flash, read "What is proven and what is not" on the page above.


Installing
----------

You install it the way you install any OpenGD77 firmware on an MD-9600.
If you have never done that, read the OpenGD77 user guide first:

    https://github.com/LibreDMR/OpenGD77_UserGuide

1. Save your codeplug with the OpenGD77 CPS. Radio Setup and Delete
   Channel change the codeplug in the radio, and only a saved copy brings
   a deleted channel back.

2. Have TYT's official firmware ready: MD9600-CSV(2571V5)-V26.45.bin
   As with every OpenGD77 build, the DMR voice codec is not in these
   images. The firmware loader copies it from that file.

3. Flash the image with the radio in firmware update mode, using the
   firmware loader in the OpenGD77 CPS or the Python loader from the
   repository. The page above gives the command under "Installing".
   This build has so far only been flashed with the Python loader.

4. Check Menu > Firmware info. It shows [ @COMMIT@ D ] and, one page
   down, KD7YCX Edition v@VERSION@. Logs, User Manual and Radio Setup are at
   the end of the main menu.

To go back, flash an official OpenGD77 MD-9600 image from
https://www.opengd77.com the same way. The radio's bootloader is never
touched.


Source
------

These images were built from commit @COMMIT@ of the repository above,
which is tagged v@VERSION@.


Credits and licence
-------------------

OpenGD77 is the work of Roger VK3KYY, Kai DG4KLU, Daniel F1RMB, Alex
DL4LEX, Colin G4EML and many others. The decoders and menus are TA8BMO's.
The MD-9600 port is by KD7YCX. CREDITS.md has the full account.

Free for non-commercial use under the OpenGD77 licence, license.txt, which
must accompany any copy of these files. No warranty. You are responsible
for transmitting within your licence.

Please bring problems with this build to the repository above, not to the
OpenGD77 developers or to TA8BMO.

73 de KD7YCX
