// RetroWatch: our own firmware for the KW18. A new image first makes the
// firmware it replaced bootable again (common/restore.c), so it runs on
// trial: any restart goes back. Once the app has it kept, it boots for good
// and takes its own updates into the other bank (common/update_gate.c).
// Then it runs the watch: the display and its face, the clock, the button
// and touch key, the motor, the battery, the step counter, sleep between
// Bluetooth events, and the stock command channel the app talks to. README.md has the details.

#include "tl_common.h"

#include "activity.h"
#include "battery.h"
#include "bluetooth.h"
#include "commands.h"
#include "drivers.h"
#include "face_store.h"
#include "factory_data.h"
#include "heart.h"
#include "history.h"
#include "inputs.h"
#include "messages.h"
#include "motor.h"
#include "power.h"
#include "restore.h"
#include "records.h"
#include "schedule.h"
#include "screens.h"
#include "settings.h"
#include "stack_check.h"
#include "stack/ble/ble.h"
#include "update_gate.h"
#include "version.h"
#include "wall_clock.h"
#include "watchdog_ctl.h"

// A watchdog reset during the restore starts it over from its saved state;
// afterwards it hands the watch back to whichever image is valid.
#define WATCHDOG_TIMEOUT_MS 3000

MYFIFO_INIT(blt_rxfifo, 64, 8);
MYFIFO_INIT(blt_txfifo, 40, 16);

static restore_report_t restore_report;

_attribute_ram_code_ void irq_handler(void)
{
	irq_blt_sdk_handler();
}

// The app corrects the clock by a little now and then. Up to this much, no
// minute is checked twice or left out.
#define CLOCK_CORRECTION_MIN 5

// Once a minute, once the app has set the clock: alarms and the move
// reminder (schedule.h).
static void check_schedule(void)
{
	static u32 last_minute = 0xFFFFFFFF;
	if (!wall_clock_is_set()) {
		return;
	}
	u32 minute = wall_clock_seconds() / 60;
	if (last_minute == 0xFFFFFFFF) {
		last_minute = minute;  // not when the clock is first set, mid-minute
	}
	if (minute <= last_minute && last_minute - minute <= CLOCK_CORRECTION_MIN) {
		return;  // checked already
	}
	if (minute > last_minute && minute - last_minute <= CLOCK_CORRECTION_MIN) {
		minute = last_minute + 1;  // one a pass, so none is left out
	}
	last_minute = minute;
	wall_time_t now;
	wall_clock_split(minute * 60, &now);
	int slot = -1;
	enum schedule_event event = schedule_minute(&now, history_steps_today(), &slot);
	switch (event) {
	case SCHEDULE_ALARM:   screens_alarm(slot); break;
	case SCHEDULE_NOTHING: break;
	default:               screens_reminder(event); break;
	}
}

// The wrist raised to look: the screen lights if the app has raise to wake
// on and now is inside its window.
static void check_raise(void)
{
	if (!activity_take_raise() || !wall_clock_is_set()) {
		return;
	}
	wall_time_t now;
	wall_clock_split(wall_clock_seconds(), &now);
	if (schedule_raise_allowed(&now)) {
		screens_wake();
	}
}

int main(void)
{
	stack_check_init();
	blc_pm_select_internal_32k_crystal();
	cpu_wakeup_init();
	clock_init(SYS_CLK_16M_Crystal);

	// First, before any pin or radio set-up: unless this image was kept, put
	// the previous firmware back in charge of booting.
	watchdog_start(WATCHDOG_TIMEOUT_MS);
	restore_stock_firmware(&restore_report);
	watchdog_feed();

	u8 mac[6];
	u8 device_info[DEVICE_INFO_SIZE];
	factory_choose_identity(mac, device_info);
	device_info[1] = FIRMWARE_VERSION & 0xFF;
	device_info[2] = FIRMWARE_VERSION >> 8;

	update_gate_init(&restore_report);
	wall_clock_init();
	schedule_init();
	inputs_init();
	motor_init();
	screens_init(&restore_report);
	watchdog_feed();

	commands_init(&restore_report, device_info);
	bluetooth_init(mac, commands_handle, commands_link_changed);
	power_init(&restore_report);
	battery_init();
	records_set_write_check(battery_allows_saving);
	face_store_set_write_check(battery_allows_flash_writes);
	history_init();
	messages_init();
	// The settings the app last sent, as if it had just sent them again.
	settings_init();
	settings_replay(commands_handle);
	activity_init();
	heart_init();
	watchdog_feed();
	irq_enable();

	while (1) {
		watchdog_feed();
		blt_sdk_main_loop();
		wall_clock_poll();
		battery_poll();
		// Switched off, only the clock and the history's slots go on.
		if (!power_is_off()) {
			activity_poll();
			check_schedule();
			check_raise();
			heart_poll();
		}
		history_poll(wall_clock_is_set(), wall_clock_seconds(), activity_steps_total(), activity_movement_total(),
		             !inputs_charging() && !power_is_off());
		motor_poll();
		commands_poll();
		update_gate_poll();
		face_store_poll();
		screens_poll();
		power_poll();
	}
	return 0;
}
