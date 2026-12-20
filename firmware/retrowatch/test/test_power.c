// Host test of when RetroWatch lets the chip sleep (power.c): never on
// trial, never in the first two minutes after a start, never while an update
// is being prepared or taken, never while anything else is going on; and
// when it does sleep, the right pins and timer wake it.

#include <stdio.h>
#include <stdlib.h>

#include "power.h"

#include "activity.h"
#include "bluetooth.h"
#include "board.h"
#include "inputs.h"
#include "maintenance.h"
#include "motor.h"
#include "screens.h"
#include "stack/ble/ble.h"
#include "update_gate.h"

#define TICKS_PER_MS (1000u * sys_tick_per_us)

// ---------------------------------------------------------------------------
// Stand-ins for the SDK and the other modules.

u8 test_gpio_registers[24];
u8 reg_gpio_wakeup_and_irq_en;

static u32 now;
static enum update_gate_state gate;
static int maintenance, screen, motor, settling;
static int charger_pin_high = 1;
static u8 suspend_mask = 0xFF;
static u16 wakeup_source;
static u32 app_wakeup_tick;
static int app_wakeup_on;
static int touch_wake_pol = -1, charger_wake_pol = -1;

u32 clock_time(void) { return now; }
int clock_time_exceed(u32 ref, u32 us) { return (u32)(now - ref) > us * sys_tick_per_us; }
int gpio_read(int pin) { return pin == PIN_CHARGER ? charger_pin_high : 0; }

void gpio_set_wakeup(int pin, unsigned int pol, int en)
{
	if (pin == PIN_TOUCH) touch_wake_pol = en ? (int)pol : -1;
	if (pin == PIN_CHARGER) charger_wake_pol = en ? (int)pol : -1;
}

void bls_pm_setSuspendMask(u8 mask) { suspend_mask = mask; }
void bls_pm_setWakeupSource(u16 source) { wakeup_source = source; }

void bls_pm_setAppWakeupLowPower(u32 tick, u8 enable)
{
	app_wakeup_tick = tick;
	app_wakeup_on = enable;
}

enum update_gate_state update_gate_state(void) { return gate; }
int maintenance_busy(void) { return maintenance; }
int screens_awake(void) { return screen; }
int motor_running(void) { return motor; }
int inputs_settling(void) { return settling; }
int heart_running(void) { return 0; }
void heart_stop(void) {}

static int linked = 0, radio_on = 1;
static int slept_off;
static u32 off_wakeup_tick;
static int off_sources;
int bluetooth_connected(void) { return linked; }
void bluetooth_set_radio(int on) { radio_on = on; }

int cpu_sleep_wakeup(int mode, int sources, u32 wakeup_tick)
{
	++slept_off;
	off_sources = sources;
	off_wakeup_tick = wakeup_tick;
	return 0;
}
u32 activity_next_read(void) { return now + 400 * TICKS_PER_MS; }

// ---------------------------------------------------------------------------

static int failures;

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) {
		++failures;
	}
}

static int sleeps(void)
{
	power_poll();
	return suspend_mask == (SUSPEND_ADV | SUSPEND_CONN);
}

static void idle(void)
{
	gate = GATE_CLOSED;
	maintenance = screen = motor = settling = 0;
}

static void start(u8 state)
{
	restore_report_t report = {.state = state};
	idle();
	power_init(&report);
}

// Runs the main loop for `ms`, a pass every 10 ms. Returns 1 if any pass let
// the chip sleep.
static int any_sleep_for(u32 ms)
{
	int slept = 0;
	for (u32 t = 0; t < ms; t += 10) {
		slept |= sleeps();
		now += 10 * TICKS_PER_MS;
	}
	return slept;
}

int main(void)
{
	now = 0xFFFFFFFFu - 30000u * TICKS_PER_MS;  // the tick wraps 30 s in

	start(RESTORE_DONE);
	check(!any_sleep_for(10 * 60 * 1000), "on trial: awake for 10 minutes, idle all along");

	start(RESTORE_KEPT);
	check(!any_sleep_for(119 * 1000), "kept: awake for the first two minutes after a start");
	now += 2000 * TICKS_PER_MS;
	check(sleeps(), "kept: sleeps once the two minutes are over and nothing is going on");
	now += 300000u * TICKS_PER_MS;
	check(sleeps(), "kept: still sleeps after the tick has wrapped again");

	gate = GATE_PREPARING;
	check(!any_sleep_for(60 * 1000), "update being prepared: awake");
	gate = GATE_OPEN;
	check(!any_sleep_for(30 * 60 * 1000), "update being taken: awake for 30 minutes");
	gate = GATE_FAILED;
	check(sleeps(), "update preparation failed: sleeps again");

	start(RESTORE_FAILED);
	gate = GATE_OPEN;  // a rescue opens the gate at start-up
	check(!any_sleep_for(10 * 60 * 1000), "rescue: awake");

	start(RESTORE_KEPT);
	any_sleep_for(121 * 1000);
	const struct { int *flag; const char *what; } reasons[] = {
		{&maintenance, "flash streaming or a restart pending: awake"},
		{&screen, "screen lit or finding the watch: awake"},
		{&motor, "motor running: awake"},
		{&settling, "an input changing or the button held: awake"},
	};
	for (unsigned i = 0; i < sizeof reasons / sizeof reasons[0]; ++i) {
		*reasons[i].flag = 1;
		check(!sleeps(), reasons[i].what);
		*reasons[i].flag = 0;
		check(sleeps(), "  and sleeps again after");
	}

	memset(test_gpio_registers, 0, sizeof test_gpio_registers);
	reg_gpio_wakeup_and_irq_en = 0;
	charger_pin_high = 1;
	sleeps();
	u8 button_bit = PIN_BUTTON & 0xFF;
	check((reg_gpio_irq_wakeup_en(PIN_BUTTON) & button_bit) && (reg_gpio_pol(PIN_BUTTON) & button_bit) &&
	      (reg_gpio_wakeup_and_irq_en & FLD_GPIO_CORE_WAKEUP_EN),
	      "sleeping: the button wakes it on low, through the GPIO wake bits only");
	check(touch_wake_pol == 1, "sleeping: the touch key wakes it on high");
	check(charger_wake_pol == 0, "sleeping: off the charger, being put on it (low) wakes it");
	charger_pin_high = 0;
	sleeps();
	check(charger_wake_pol == 1, "sleeping: on the charger, being taken off (high) wakes it");
	check(wakeup_source == PM_WAKEUP_CORE, "sleeping: GPIO wake-up chosen");
	check(app_wakeup_on && app_wakeup_tick == now + 400 * TICKS_PER_MS,
	      "sleeping: wakes for the next accelerometer read");

	// Switched off: Bluetooth off, then the chip sleeps 2 s at a time, once the
	// link has ended and while no input needs timing.
	start(RESTORE_KEPT);
	linked = 1;
	power_switch_off();
	check(power_is_off() && !radio_on, "switched off: the radio goes off");
	slept_off = 0;
	power_poll();
	check(slept_off == 0, "switched off: no sleep until the link has ended");
	linked = 0;
	settling = 1;
	power_poll();
	check(slept_off == 0, "switched off: awake while the button is held, to time the hold");
	settling = 0;
	power_poll();
	check(slept_off == 1 && off_wakeup_tick == now + 2000 * TICKS_PER_MS,
	      "switched off: sleeps for 2 s, inside the watchdog's 3 s");
	check(off_sources == (PM_WAKEUP_CORE | PM_WAKEUP_TIMER), "switched off: the pins or the timer wake it");
	check(suspend_mask == SUSPEND_DISABLE, "switched off: Bluetooth's own sleep stays out of it");
	power_switch_on();
	check(!power_is_off() && radio_on, "switched on: the radio comes back");

	if (failures) {
		printf("test_power: %d FAILED\n", failures);
		return 1;
	}
	printf("test_power: all passed\n");
	return 0;
}
