# Command-line build of the OpenGD77 MD-9600 firmware, without STM32CubeIDE.
#
#   make HW=5          build for one hardware revision (1, 2, 4 or 5)
#   make all-hw        build all four
#   make hosttest      run the decoders and the Logs screens on this PC against generated signals
#   make clean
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
DEFS    := -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MD9600 -DMD9600_VERSION_$(HW) -DNDEBUG -DDEBUG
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

.PHONY: all all-hw hosttest clean
all: $(OUTBIN)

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

# The decoders, the call log, the audio hub and the Logs screens, built for this
# PC with the hardware replaced by hosttest/stubs, and fed packet, five-tone,
# DTMF and Morse audio made by hosttest/test_aprs.c.
HOSTCC       ?= gcc
HOSTTEST_BIN := hosttest/build/test_aprs
HOSTTEST_SRC := hosttest/test_aprs.c \
	$(FW)/application/source/functions/aprsDecode.c \
	$(FW)/application/source/functions/fiveToneDecode.c \
	$(FW)/application/source/functions/dtmfDecode.c \
	$(FW)/application/source/functions/morseDecode.c \
	$(FW)/application/source/functions/callLog.c \
	$(FW)/application/source/functions/fmAudioTap.c \
	$(FW)/application/source/user_interface/menuAPRSLog.c \
	$(FW)/application/source/user_interface/menuLogs.c

hosttest: $(HOSTTEST_BIN)
	./$(HOSTTEST_BIN)

$(HOSTTEST_BIN): $(HOSTTEST_SRC) $(shell find hosttest/stubs -name '*.h')
	@mkdir -p $(dir $@)
	$(HOSTCC) -std=gnu11 -O1 -g -Wall -Wno-format -Wno-format-truncation -Wno-unused-function \
		-DPLATFORM_MD9600 -DMD9600_VERSION_5 -Ihosttest/stubs -I$(FW)/application/include \
		$(HOSTTEST_SRC) -lm -o $@

clean:
	rm -rf build hosttest/build

-include $(DEPS)
