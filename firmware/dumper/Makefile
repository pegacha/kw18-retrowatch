# Builds the KW18 dumper with Telink's TC32 toolchain and the TLSR8232 BLE SDK
# (telink_hawk_ble_sdk_v1.3.1). Neither is in this repo: point at them with
#
#   make TC32_HOME=/path/to/tc32 SDK=/path/to/sdk/tlsr8232
#
# The FitPro LT715 project (github.com/e-labInnovations/FitPro-LT715-TLSR8232)
# carries a copy of the SDK under sdk/tlsr8232. The toolchain only runs on
# x86-64 Linux, so on Windows run this inside WSL.
#
# Output: _build/dumper.elf and _build/dumper.bin (still needs
# ../common/pack.py before it can be sent to a watch).

TC32_HOME ?= /opt/tc32
SDK       ?= ../../../FitPro-LT715-TLSR8232/sdk/tlsr8232
BUILD_DIR  = _build
COMMON     = ../common
TARGET     = dumper

CC   = $(TC32_HOME)/bin/tc32-elf-gcc
LD   = $(TC32_HOME)/bin/tc32-elf-ld
CP   = $(TC32_HOME)/bin/tc32-elf-objcopy
SIZE = $(TC32_HOME)/bin/tc32-elf-size

SRC = main.c dump_service.c probe.c
COMMON_SRC = restore.c update_gate.c update_progress.c maintenance.c factory_data.c
SDK_SRC = \
	drivers/5316/gpio.c drivers/5316/analog.c drivers/5316/clock.c \
	drivers/5316/bsp.c drivers/5316/adc.c drivers/5316/flash.c \
	drivers/5316/timer.c common/string.c common/utility.c
SDK_ASM = boot/5316/cstartup_5316.S div_mod.S

# The SDK's sample configuration (16 MHz clock, 512 KB flash layout), as the
# LT715 project's working BLE example uses it.
DEFINES = -DMCU_STARTUP_5316 -D__TL_LIB_5316__ -D__PROJECT_5316_BLE_SAMPLE__

CCFLAGS = -Wall -O2 -std=gnu99 $(DEFINES) -I . -I $(COMMON) -I $(SDK) \
	-ffunction-sections -fdata-sections -MMD -MP
# --emit-relocs keeps the relocations, so check_image.py can list every
# place that calls a flash write.
LDFLAGS = --gc-sections --emit-relocs -T $(SDK)/boot.link -Map $(BUILD_DIR)/$(TARGET).map
LIBS = $(SDK)/proj_lib/liblt_5316.a \
	$(TC32_HOME)/lib/gcc/tc32-elf/4.5.1.tc32-elf-1.5/libgcc.a

OBJS = $(addprefix $(BUILD_DIR)/app/, $(SRC:.c=.o)) \
	$(addprefix $(BUILD_DIR)/common/, $(COMMON_SRC:.c=.o)) \
	$(addprefix $(BUILD_DIR)/sdk/, $(SDK_SRC:.c=.o) $(SDK_ASM:.S=.o))

all: $(BUILD_DIR)/$(TARGET).bin
	@$(SIZE) $(BUILD_DIR)/$(TARGET).elf

# Static safety checks: who can write flash, and the image layout.
check: $(BUILD_DIR)/$(TARGET).bin
	$(TC32_HOME)/bin/tc32-elf-objdump -dr $(BUILD_DIR)/$(TARGET).elf > $(BUILD_DIR)/$(TARGET).dis
	$(TC32_HOME)/bin/tc32-elf-objdump -r $(BUILD_DIR)/$(TARGET).elf | \
		awk '/^RELOCATION RECORDS/ { data = !/\.(text|ram_code|vectors)\]/ } data' >> $(BUILD_DIR)/$(TARGET).dis
	$(TC32_HOME)/bin/tc32-elf-nm -S -n $(BUILD_DIR)/$(TARGET).elf > $(BUILD_DIR)/$(TARGET).sym
	python3 $(COMMON)/check_image.py $(BUILD_DIR)/$(TARGET).dis $(BUILD_DIR)/$(TARGET).sym $<

# Host test of restore.c with simulated flash and power cuts (plain gcc).
test:
	$(MAKE) -C $(COMMON) test

$(BUILD_DIR)/$(TARGET).bin: $(BUILD_DIR)/$(TARGET).elf
	$(CP) -O binary $< $@

$(BUILD_DIR)/$(TARGET).elf: $(OBJS)
	$(LD) $(LDFLAGS) -o $@ $(OBJS) $(LIBS)

$(BUILD_DIR)/app/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) -c $(CCFLAGS) -o $@ $<

$(BUILD_DIR)/common/%.o: $(COMMON)/%.c
	@mkdir -p $(dir $@)
	$(CC) -c $(CCFLAGS) -o $@ $<

$(BUILD_DIR)/sdk/%.o: $(SDK)/%.c
	@mkdir -p $(dir $@)
	$(CC) -c $(CCFLAGS) -o $@ $<

$(BUILD_DIR)/sdk/%.o: $(SDK)/%.S
	@mkdir -p $(dir $@)
	$(CC) -c $(CCFLAGS) -o $@ $<

clean:
	rm -rf $(BUILD_DIR)

-include $(OBJS:.o=.d)

.PHONY: all check test clean
