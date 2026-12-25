# Command-line build of the OpenGD77 MD-9600 firmware, without STM32CubeIDE.
#
# Copyright (C) 2026 KD7YCX. Part of OpenGD77-MD9600-KD7YCX and under the
# OpenGD77 licence: see license.txt. No commercial use.
#
#   make HW=5          build for one hardware revision (1, 2, 4 or 5)
#   make all-hw        build all four
#   make hosttest      run the decoders and the Logs screens on this PC against generated signals
#   make radiosim      build the simulated radio that the companion's tests talk to
#   make satcheck      the radio's satellite arithmetic on this PC, for the companion's Satellites tests
#   make release       test, build all four from a clean tree and stage them, zipped, for publishing
#   make clean
#
# The compiler is expected in ../toolchain (run ../scripts/fetch-toolchain.sh
# once), or anywhere else with TOOLCHAIN=<folder holding arm-none-eabi-gcc>.
#
# Settings are the ones in MD9600_firmware/.cproject (configurations
# MD9600_HW_V1/V2/V4/V5). Two ST-only compiler flags that CubeIDE adds
# (-fcyclomatic-complexity, -fstack-usage) are left out: they only produce
# reports, and the stock Arm GNU toolchain does not know the first one.

HW        ?= 5
TOOLCHAIN ?= $(abspath ../toolchain/arm-gnu-toolchain-14.3.rel1-x86_64-arm-none-eabi/bin)
CROSS     := $(TOOLCHAIN)/arm-none-eabi-
CC        := $(CROSS)gcc
OBJCOPY   := $(CROSS)objcopy
SIZE      := $(CROSS)size

ifeq ($(filter $(HW),1 2 4 5),)
$(error HW must be 1, 2, 4 or 5 (there is no MD-9600 hardware revision 3))
endif

ifeq ($(wildcard $(CC)),)
ifeq ($(filter clean hosttest radiosim satcheck,$(MAKECMDGOALS)),)
$(error No compiler at $(CC). Run ../scripts/fetch-toolchain.sh once, or pass TOOLCHAIN=<folder holding arm-none-eabi-gcc>)
endif
endif

# What the build calls itself.
#
#   EDITION_VERSION  The published version, shown on the radio's first credits
#                    page (Menu > Firmware info, then down) as "KD7YCX Edition
#                    v1.0". Raise it for each release.
#   GITVERSION       Seven characters shown on the Firmware info page as
#                    "[ xxxxxxx D ]" and reported to the CPS over USB: the git
#                    commit the image was built from, as in upstream OpenGD77.
#                    The last character is "+" when files under md9600/ differ
#                    from that commit. Outside a git checkout (a source zip) it
#                    is the edition version instead.
EDITION_VERSION := 1.11
GITVERSION      := $(shell h=$$(git rev-parse --short=7 HEAD 2>/dev/null) || { echo v$(EDITION_VERSION); exit 0; }; \
                     if git diff --quiet HEAD -- . 2>/dev/null; then echo $$h; else echo "$${h%?}+"; fi)

FW     := MD9600_firmware
BUILD  := build/HW_V$(HW)
TARGET := $(BUILD)/MD9600_firmware
OUTBIN := $(BUILD)/MD9600_firmware_V$(HW)HW.bin

# The AMBE codec is never part of the source. The linker needs a placeholder of
# the right size at the codec's fixed address; the firmware loader writes the
# real codec there, from the official TYT firmware, when the radio is flashed.
CODEC_PLACEHOLDER := $(FW)/application/source/linkerdata/codec_bin_section_1.bin
CODEC_SIZE        := 297904

SRC_DIRS := $(FW)/application/source $(FW)/Core/Src $(FW)/Drivers $(FW)/Middlewares $(FW)/SeggerRTT $(FW)/USB_DEVICE
C_SRCS   := $(shell find $(SRC_DIRS) -name '*.c' | sort)
S_SRCS   := $(FW)/Core/Startup/startup_stm32f405vgtx.s
SX_SRCS  := $(FW)/SeggerRTT/RTT/SEGGER_RTT_ASM_ARMv7M.S $(FW)/application/source/dmr_codec/codec_bin.S

OBJS := $(C_SRCS:%.c=$(BUILD)/%.o) $(S_SRCS:%.s=$(BUILD)/%.o) $(SX_SRCS:%.S=$(BUILD)/%.o)
DEPS := $(OBJS:.o=.d)

INCLUDES := \
	-I$(FW)/application/include \
	-I$(FW)/SeggerRTT/Config \
	-I$(FW)/SeggerRTT/RTT \
	-I$(FW)/Middlewares/Third_Party/FreeRTOS/Source/include \
	-I$(FW)/Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F \
	-I$(FW)/USB_DEVICE/Target \
	-I$(FW)/Drivers/CMSIS/Include \
	-I$(FW)/Core/Inc \
	-I$(FW)/Drivers/STM32F4xx_HAL_Driver/Inc \
	-I$(FW)/Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc \
	-I$(FW)/USB_DEVICE/App \
	-I$(FW)/Drivers/CMSIS/Device/ST/STM32F4xx/Include \
	-I$(FW)/Middlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2 \
	-I$(FW)/Middlewares/ST/STM32_USB_Device_Library/Core/Inc \
	-I$(FW)/Drivers/STM32F4xx_HAL_Driver/Inc/Legacy

MCU     := -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb
DEFS    := -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MD9600 -DMD9600_VERSION_$(HW) -DNDEBUG -DDEBUG \
           -DGITVERSION=$(GITVERSION) -DEDITION_VERSION='"$(EDITION_VERSION)"'
CFLAGS  := $(MCU) -std=gnu11 -g3 $(DEFS) -Os -ffunction-sections -fdata-sections \
           -Wall -Wno-format -Wno-format-truncation -Wno-stringop-overflow \
           --specs=nano.specs $(INCLUDES) $(EXTRA_CFLAGS)
# codec_bin.S pulls the placeholder in with a path relative to a CubeIDE build
# folder ("../application/..."); -I$(FW)/Core makes that path resolve from here.
ASFLAGS := $(MCU) -g3 -DPLATFORM_MD9600 -DMD9600_VERSION_$(HW) -DDEBUG -x assembler-with-cpp \
           --specs=nano.specs -I$(FW)/Core
LDFLAGS := $(MCU) -T$(FW)/STM32F405VGTX_FLASH.ld --specs=nosys.specs --specs=nano.specs \
           -Wl,-Map=$(TARGET).map -Wl,--gc-sections -static \
           -Wl,--start-group -lc -lm -Wl,--end-group

.PHONY: all all-hw hosttest radiosim satcheck release clean
all: $(OUTBIN)

# The files that show the version are recompiled whenever it changes, which
# also brings the build date on the Firmware info page up to date.
VERSION_STAMP := $(BUILD)/version.stamp
VERSION_NOW   := $(GITVERSION) $(EDITION_VERSION)
ifeq ($(filter clean,$(MAKECMDGOALS)),)
$(shell mkdir -p $(BUILD); [ "$$(cat $(VERSION_STAMP) 2>/dev/null)" = "$(VERSION_NOW)" ] || echo "$(VERSION_NOW)" > $(VERSION_STAMP))
endif
VERSION_USERS := user_interface/menuFirmwareInfoScreen functions/hotspot usb/usb_com
$(VERSION_USERS:%=$(BUILD)/$(FW)/application/source/%.o): $(VERSION_STAMP)

all-hw:
	$(MAKE) HW=1
	$(MAKE) HW=2
	$(MAKE) HW=4
	$(MAKE) HW=5

$(CODEC_PLACEHOLDER):
	@mkdir -p $(dir $@)
	head -c $(CODEC_SIZE) /dev/zero | tr '\000' '\377' > $@

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	@echo "CC  $<"
	@$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/%.o: %.s
	@mkdir -p $(dir $@)
	@echo "AS  $<"
	@$(CC) $(ASFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	@echo "AS  $<"
	@$(CC) $(ASFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/$(FW)/application/source/dmr_codec/codec_bin.o: $(CODEC_PLACEHOLDER)

$(TARGET).elf: $(OBJS) $(FW)/STM32F405VGTX_FLASH.ld
	@echo "LD  $@"
	@$(CC) -o $@ $(OBJS) $(LDFLAGS)
	@$(SIZE) $@

# The placeholder is already all 0xFF, so the image needs no further cleaning
# (that is all the upstream codec_cleaner post-build step does).
$(OUTBIN): $(TARGET).elf
	@$(OBJCOPY) -O binary $< $@
	@echo "OUT $@ ($$(stat -c %s $@) bytes)"

# The decoders, the call log, the audio hub, the APRS transmitter and the Logs
# and message screens, built for this PC with the hardware replaced by
# hosttest/stubs, and fed packet, five-tone, DTMF and Morse audio made by
# hosttest/test_aprs.c. What the transmitter sends is played back into the
# decoder.
HOSTCC       ?= gcc
HOSTTEST_BIN := hosttest/build/test_aprs
HOSTTEST_SRC := hosttest/test_aprs.c \
	$(FW)/application/source/functions/aprsDecode.c \
	$(FW)/application/source/functions/fiveToneDecode.c \
	$(FW)/application/source/functions/dtmfDecode.c \
	$(FW)/application/source/functions/morseDecode.c \
	$(FW)/application/source/functions/callLog.c \
	$(FW)/application/source/functions/fmAudioTap.c \
	$(FW)/application/source/functions/aprs.c \
	$(FW)/application/source/user_interface/menuAPRSLog.c \
	$(FW)/application/source/user_interface/menuAPRSSend.c \
	$(FW)/application/source/user_interface/menuLogs.c \
	$(FW)/application/source/functions/aprsKiss.c \
	$(FW)/application/source/functions/usbAudio.c \
	$(FW)/application/source/functions/pcTx.c \
	$(FW)/application/source/functions/channelWatch.c \
	$(FW)/application/source/functions/heardCodes.c \
	$(FW)/application/source/functions/bandScan.c \
	$(FW)/application/source/functions/crossband.c \
	$(FW)/application/source/functions/decodeListen.c \
	$(FW)/application/source/functions/dmrData.c \
	$(FW)/USB_DEVICE/App/usbd_cdc_if.c

hosttest: $(HOSTTEST_BIN)
	./$(HOSTTEST_BIN)

# The same firmware files and stand-in hardware, driven over stdin and stdout
# instead of by the tests: the radio for the companion's tests to talk to
# (companion/test). The protocol is described at the top of hosttest/radiosim.c.
RADIOSIM_BIN := hosttest/build/radiosim

radiosim: $(RADIOSIM_BIN)

$(RADIOSIM_BIN): $(HOSTTEST_SRC) hosttest/radiosim.c $(shell find hosttest/stubs -name '*.h')
	@mkdir -p $(dir $@)
	$(HOSTCC) -std=gnu11 -O1 -g -Wall -Wno-format -Wno-format-truncation -Wno-unused-function \
		-DPLATFORM_MD9600 -DMD9600_VERSION_5 -DEDITION_VERSION='"$(EDITION_VERSION)"' -DRADIOSIM -Ihosttest/stubs -I$(FW)/application/include \
		$(HOSTTEST_SRC) -lm -o $@

# The stock satellite arithmetic (functions/satellite.c) on this PC, driven over
# stdin and stdout, so that the companion's Satellites tab can be compared with
# the radio's own Satellite screen. The protocol is at the top of the file.
SATCHECK_BIN := hosttest/build/satcheck

satcheck: $(SATCHECK_BIN)

$(SATCHECK_BIN): hosttest/satcheck.c $(FW)/application/source/functions/satellite.c $(FW)/application/include/functions/satellite.h
	@mkdir -p $(dir $@)
	$(HOSTCC) -std=gnu11 -O1 -g -Wall -Wno-unused-function -Wno-unused-variable \
		-DPLATFORM_MD9600 -DMD9600_VERSION_5 -D_OPENGD77_PIT_H_ -Ihosttest/stubs -I$(FW)/application/include \
		hosttest/satcheck.c $(FW)/application/source/functions/satellite.c -lm -o $@

$(HOSTTEST_BIN): $(HOSTTEST_SRC) $(shell find hosttest/stubs -name '*.h')
	@mkdir -p $(dir $@)
	$(HOSTCC) -std=gnu11 -O1 -g -Wall -Wno-format -Wno-format-truncation -Wno-unused-function \
		-DPLATFORM_MD9600 -DMD9600_VERSION_5 -DEDITION_VERSION='"$(EDITION_VERSION)"' -Ihosttest/stubs -I$(FW)/application/include \
		$(HOSTTEST_SRC) -lm -o $@

# Stage a release in ../dist/: one zip for each hardware revision, holding
# that revision's image under its published name and nothing else, with the
# zips' checksums and the licence and credits that must travel with a binary.
# The images are published zipped and only zipped, as official OpenGD77
# firmware is: the firmware loader in the OpenGD77 CPS lists zip files, not
# .bin files, and opens the zip itself. Nobody should have to unpack anything.
# It refuses to run on uncommitted changes, so that the commit shown on the
# radio's Firmware info page names exactly the source the images came from,
# and it never overwrites a release that is already staged.
RELEASE_NAME := OpenGD77-MD9600-KD7YCX-v$(EDITION_VERSION)
RELEASE_DIR  := ../dist/$(RELEASE_NAME)

release:
	@git rev-parse --git-dir > /dev/null 2>&1 || { echo "release: this is not a git checkout"; exit 1; }
	@[ -z "$$(git status --porcelain --untracked-files=no)" ] || { echo "release: commit your changes first"; git status --short --untracked-files=no; exit 1; }
	@[ ! -e $(RELEASE_DIR) ] || { echo "release: $(RELEASE_DIR) is already there. Move it away, or raise EDITION_VERSION"; exit 1; }
	@command -v zip > /dev/null || { echo "release: zip is not installed"; exit 1; }
	$(MAKE) clean
	@mkdir -p build
	@$(MAKE) --no-print-directory hosttest > build/hosttest.log 2>&1 || { tail -n 20 build/hosttest.log; echo "release: the PC test failed"; exit 1; }
	@echo "PC test: $$(tail -n 1 build/hosttest.log)"
	$(MAKE) all-hw
	mkdir -p $(RELEASE_DIR)
	for v in 1 2 4 5; do cp build/HW_V$$v/MD9600_firmware_V$${v}HW.bin $(RELEASE_DIR)/$(RELEASE_NAME)-HW_V$$v.bin; done
	cd $(RELEASE_DIR) && for v in 1 2 4 5; do zip -q -X -9 -m $(RELEASE_NAME)-HW_V$$v.zip $(RELEASE_NAME)-HW_V$$v.bin || exit 1; done
	cp license.txt ../CREDITS.md $(RELEASE_DIR)/
	cd $(RELEASE_DIR) && sha256sum *.zip > SHA256SUMS
	@echo "$(RELEASE_NAME), built from commit $(GITVERSION), is staged in $(RELEASE_DIR)"

clean:
	rm -rf build hosttest/build

-include $(DEPS)
