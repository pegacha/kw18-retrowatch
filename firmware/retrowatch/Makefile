# Builds RetroWatch, our KW18 firmware, with Telink's TC32 toolchain and the
# TLSR8232 BLE SDK
# (telink_hawk_ble_sdk_v1.3.1). Neither is in this repo: point at them with
#
#   make TC32_HOME=/path/to/tc32 SDK=/path/to/sdk/tlsr8232
#
# The FitPro LT715 project (github.com/e-labInnovations/FitPro-LT715-TLSR8232)
# carries a copy of the SDK under sdk/tlsr8232. The toolchain only runs on
# x86-64 Linux, so on Windows run this inside WSL.
#
# Output: _build/retrowatch.elf and _build/retrowatch.bin (still needs
# ../common/pack.py before it can be sent to a watch).

TC32_HOME ?= /opt/tc32
SDK       ?= ../../../FitPro-LT715-TLSR8232/sdk/tlsr8232
BUILD_DIR  = _build
COMMON     = ../common
TARGET     = retrowatch

CC   = $(TC32_HOME)/bin/tc32-elf-gcc
LD   = $(TC32_HOME)/bin/tc32-elf-ld
CP   = $(TC32_HOME)/bin/tc32-elf-objcopy
SIZE = $(TC32_HOME)/bin/tc32-elf-size

SRC = main.c accel.c activity.c battery.c bluetooth.c commands.c face.c face_builtin.c font.c \
	heart.c heart_rate.c i2c_bus.c inputs.c lcd.c messages.c motor.c pedometer.c power.c raise.c records.c \
	records_flash.c schedule.c screens.c settings.c history.c profile.c stopwatch.c face_store.c stack_check.c wall_clock.c weather.c
COMMON_SRC = restore.c update_gate.c update_progress.c maintenance.c factory_data.c
SDK_SRC = \
	drivers/5316/gpio.c drivers/5316/analog.c drivers/5316/clock.c \
	drivers/5316/bsp.c drivers/5316/adc.c drivers/5316/flash.c \
	drivers/5316/timer.c drivers/5316/spi.c drivers/5316/i2c.c \
	common/string.c common/utility.c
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

# Host tests (plain gcc): restore.c with simulated flash and power cuts, the
# face drawn against frames of the stock face, the step counter, and when
# the chip may sleep.
HOST_CC = gcc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-parameter -I test/shim -I .
# Faces come from outside: their checker and renderer run under the sanitizers.
SANITIZE = -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all
# No address sanitizer there: it doesn't follow the test's own stacks.
SANITIZE_WATCH = -O1 -g -fsanitize=undefined -fno-sanitize-recover=all

# Each is a target of its own, so `make -j6 test` runs them side by side.
TESTS = test-face test-face-store test-pedometer test-power test-schedule test-raise test-heart-rate \
	test-records test-settings test-history test-messages test-stopwatch test-watch

test: $(TESTS)
	$(MAKE) -C $(COMMON) test

$(TESTS): | $(BUILD_DIR)

$(BUILD_DIR):
	@mkdir -p $@

test-face:
	$(HOST_CC) $(SANITIZE) -o $(BUILD_DIR)/test_face test/test_face.c face.c face_builtin.c
	$(BUILD_DIR)/test_face

test-face-store:
	$(HOST_CC) $(SANITIZE) -o $(BUILD_DIR)/test_face_store test/test_face_store.c test/flash_sim.c face_store.c face.c face_builtin.c
	$(BUILD_DIR)/test_face_store

test-pedometer:
	$(HOST_CC) -o $(BUILD_DIR)/test_pedometer test/test_pedometer.c pedometer.c -lm
	$(BUILD_DIR)/test_pedometer

test-power:
	$(HOST_CC) -I $(COMMON) -o $(BUILD_DIR)/test_power test/test_power.c power.c
	$(BUILD_DIR)/test_power

test-schedule:
	$(HOST_CC) -o $(BUILD_DIR)/test_schedule test/test_schedule.c schedule.c settings.c records.c test/flash_sim.c
	$(BUILD_DIR)/test_schedule

test-raise:
	$(HOST_CC) -o $(BUILD_DIR)/test_raise test/test_raise.c raise.c -lm
	$(BUILD_DIR)/test_raise

test-heart-rate:
	$(HOST_CC) -o $(BUILD_DIR)/test_heart_rate test/test_heart_rate.c heart_rate.c -lm
	$(BUILD_DIR)/test_heart_rate

test-records:
	$(HOST_CC) -o $(BUILD_DIR)/test_records test/test_records.c records.c
	$(BUILD_DIR)/test_records

test-settings:
	$(HOST_CC) -o $(BUILD_DIR)/test_settings test/test_settings.c test/flash_sim.c settings.c records.c
	$(BUILD_DIR)/test_settings

test-history:
	$(HOST_CC) -o $(BUILD_DIR)/test_history test/test_history.c test/flash_sim.c history.c profile.c records.c
	$(BUILD_DIR)/test_history

test-messages:
	$(HOST_CC) -o $(BUILD_DIR)/test_messages test/test_messages.c test/flash_sim.c messages.c records.c
	$(BUILD_DIR)/test_messages

test-stopwatch:
	$(HOST_CC) -o $(BUILD_DIR)/test_stopwatch test/test_stopwatch.c stopwatch.c
	$(BUILD_DIR)/test_stopwatch

# The whole firmware, with the hardware, the Bluetooth stack and restore.c
# simulated: every module but those.
WATCH_SRC = battery.c commands.c face.c face_builtin.c face_store.c font.c history.c inputs.c messages.c \
	motor.c power.c profile.c records.c schedule.c screens.c settings.c stopwatch.c wall_clock.c weather.c \
	$(COMMON)/maintenance.c $(COMMON)/update_gate.c $(COMMON)/update_progress.c

test-watch:
	$(HOST_CC) $(SANITIZE_WATCH) -I $(COMMON) -Dmain=firmware_main -c -o $(BUILD_DIR)/test_watch_main.o main.c
	$(HOST_CC) $(SANITIZE_WATCH) -I $(COMMON) -o $(BUILD_DIR)/test_watch test/test_watch.c \
		$(BUILD_DIR)/test_watch_main.o test/flash_sim.c $(WATCH_SRC)
	$(BUILD_DIR)/test_watch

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

.PHONY: all check test $(TESTS) clean
