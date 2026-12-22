// Host test of what the app schedules (schedule.c): the stock packets as the
// app builds them (android/protocol WatchCommands), alarms on their days and
// once, labels, the move reminder over an hour, and the do-not-disturb and
// raise-to-wake windows, over midnight too.

#include <stdio.h>
#include <stdlib.h>

#include "flash_sim.h"
#include "schedule.h"
#include "settings.h"

static int failures;

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) {
		++failures;
	}
}

// A watch with no settings yet: the schedule reads them from a simulated flash.
static void fresh(void)
{
	flash_sim_erase_all();
	settings_init();
	schedule_init();
}

static wall_time_t at(int weekday, int hour, int minute)
{
	wall_time_t t = {2026, 12, 18, (u8)weekday, (u8)hour, (u8)minute, 0};
	return t;
}

// As WatchCommands.alarm() builds it: slot, type, hour, minute, Sunday to
// Saturday, once.
static void set_alarm(int slot, int type, int hour, int minute, const char *days, int once)
{
	u8 p[20] = {0x0D, (u8)slot, (u8)type, (u8)hour, (u8)minute};
	for (int d = 0; d < 7; ++d) {
		p[5 + d] = days[d] == 'x';
	}
	p[12] = (u8)once;
	settings_remember(p, sizeof p);
}

static void set_window(u8 opcode, int on, int sh, int sm, int eh, int em)
{
	u8 p[20] = {opcode, (u8)on, (u8)sh, (u8)sm, (u8)eh, (u8)em};
	settings_remember(p, sizeof p);
}

// As WatchCommands.sedentaryReminder() builds it.
static void set_move(int on, int sh, int sm, int eh, int em, int days)
{
	u8 p[20] = {0x08, 8, 7, 0, 0, (u8)sh, (u8)sm, (u8)eh, (u8)em, (u8)on, (u8)days};
	settings_remember(p, sizeof p);
}

static enum schedule_event minute(int weekday, int hour, int min, u32 steps, int *slot)
{
	wall_time_t t = at(weekday, hour, min);
	return schedule_minute(&t, steps, slot);
}

static void test_alarms(void)
{
	int slot = -1;
	fresh();
	set_alarm(2, 1, 7, 30, ".xxxxx.", 0);  // weekdays
	check(minute(5, 7, 29, 0, &slot) == SCHEDULE_NOTHING, "alarm: not a minute early");
	check(minute(5, 7, 30, 0, &slot) == SCHEDULE_ALARM && slot == 2, "alarm: rings on a weekday at its time");
	check(minute(6, 7, 30, 0, &slot) == SCHEDULE_NOTHING, "alarm: not on Saturday");
	check(minute(1, 7, 30, 0, &slot) == SCHEDULE_ALARM, "alarm: again the next Monday");

	set_alarm(2, 0, 7, 30, ".xxxxx.", 0);
	check(minute(1, 7, 30, 0, &slot) == SCHEDULE_NOTHING, "alarm: type 0 switches it off");

	set_alarm(0, 1, 6, 0, ".......", 1);
	check(minute(3, 6, 0, 0, &slot) == SCHEDULE_ALARM && slot == 0, "alarm once: rings");
	check(minute(4, 6, 0, 0, &slot) == SCHEDULE_NOTHING, "alarm once: then it's off");

	set_alarm(4, 1, 25, 0, "xxxxxxx", 0);
	check(minute(0, 1, 0, 0, &slot) == SCHEDULE_NOTHING, "alarm: an hour of 25 is ignored");
	set_alarm(5, 1, 8, 0, "xxxxxxx", 0);
	check(minute(0, 8, 0, 0, &slot) == SCHEDULE_NOTHING, "alarm: slot 5 is ignored");
}

static void test_labels(void)
{
	fresh();
	set_alarm(1, 2, 9, 0, "xxxxxxx", 0);
	// "Pills é", as Java's UTF-16 with a byte-order mark.
	u8 p[20] = {0x1C, 1, 0xFE, 0xFF, 0, 'P', 0, 'i', 0, 'l', 0, 'l', 0, 's', 0, ' ', 0, 0xE9};
	settings_remember(p, sizeof p);
	char label[SCHEDULE_LABEL_LENGTH + 1];
	schedule_alarm_label(1, label);
	check(strcmp(label, "Pills ?") == 0, "label: ASCII kept, the rest shown as '?'");
	set_alarm(1, 1, 9, 0, "xxxxxxx", 0);
	schedule_alarm_label(1, label);
	check(label[0] == 0, "label: a plain alarm drops it");
	set_alarm(1, 2, 9, 0, ".......", 1);
	settings_remember(p, sizeof p);
	int slot;
	check(minute(2, 9, 0, 0, &slot) == SCHEDULE_ALARM, "label: a once alarm with a label rings");
	schedule_alarm_label(1, label);
	check(strcmp(label, "Pills ?") == 0, "label: and its screen still has the label");
	set_alarm(1, 1, 9, 5, ".......", 1);
	check(minute(2, 9, 5, 0, &slot) == SCHEDULE_ALARM, "label: a once alarm without one rings");
	schedule_alarm_label(1, label);
	check(label[0] == 0, "label: and doesn't show the one the slot had before");
	schedule_alarm_label(7, label);
	check(label[0] == 0, "label: no such slot gives \"\"");
}

static void test_move(void)
{
	int slot;
	fresh();
	set_move(1, 9, 0, 17, 0, 0x3E);  // weekdays, 9 to 5
	enum schedule_event last = SCHEDULE_NOTHING;
	for (int m = 0; m <= 60; ++m) {
		last = minute(2, 9 + m / 60, m % 60, 1000 + m / 2, &slot);  // 30 steps in the hour
	}
	check(last == SCHEDULE_MOVE, "move: an hour with 30 steps buzzes, at its end");
	for (int m = 61; m <= 120; ++m) {
		last = minute(2, 9 + m / 60, m % 60, 1000 + m * 10, &slot);  // 600 steps
	}
	check(last == SCHEDULE_NOTHING, "move: an hour of walking doesn't");

	schedule_init();
	set_move(1, 9, 0, 17, 0, 0x3E);
	for (int m = 0; m <= 60; ++m) {
		last = minute(0, 9 + m / 60, m % 60, 0, &slot);
	}
	check(last == SCHEDULE_NOTHING, "move: not on Sunday");

	schedule_init();
	set_move(1, 9, 0, 17, 0, 0x7F);
	int buzzed = 0;
	for (int m = 0; m < 180; ++m) {
		buzzed += minute(3, 15 + m / 60, m % 60, 0, &slot) == SCHEDULE_MOVE;
	}
	check(buzzed == 1, "move: at 16:00, then nothing after the window ends at 17:00");

	schedule_init();
	set_move(1, 9, 0, 17, 0, 0x7F);
	set_window(0x21, 1, 9, 0, 12, 0);
	buzzed = 0;
	for (int m = 0; m <= 60; ++m) {
		buzzed += minute(3, 9 + m / 60, m % 60, 0, &slot) == SCHEDULE_MOVE;
	}
	check(buzzed == 0, "move: quiet during do not disturb");
}

static void test_windows(void)
{
	fresh();
	set_window(0x21, 1, 22, 0, 7, 0);
	wall_time_t late = at(1, 23, 15), early = at(1, 6, 59), day = at(1, 7, 0);
	check(schedule_quiet(&late) && schedule_quiet(&early), "quiet: over midnight, both sides");
	check(!schedule_quiet(&day), "quiet: ends at its end time");
	set_window(0x21, 0, 22, 0, 7, 0);
	check(!schedule_quiet(&late), "quiet: off");

	set_window(0x1B, 1, 8, 0, 8, 0);
	check(schedule_raise_allowed(&late) && schedule_raise_allowed(&day), "raise: equal times mean all day");
	set_window(0x1B, 1, 8, 0, 20, 0);
	check(schedule_raise_allowed(&day) == 0 && schedule_raise_allowed(&late) == 0, "raise: only inside 8 to 20");
	wall_time_t noon = at(1, 12, 0);
	check(schedule_raise_allowed(&noon), "raise: noon is inside");
	set_window(0x1B, 1, 8, 61, 20, 0);
	check(schedule_raise_allowed(&noon), "raise: a bad minute leaves the window as it was");
}

// As WatchCommands.waterReminders() and breathingReminders() build them.
static void set_daily(u8 opcode, u8 kind, int on, const int *hhmm, int count)
{
	u8 p[20] = {opcode, kind, (u8)on};
	for (int i = 0; i < count; ++i) {
		p[3 + 2 * i] = (u8)(hhmm[i] / 100 + 128);
		p[4 + 2 * i] = (u8)(hhmm[i] % 100);
	}
	settings_remember(p, sizeof p);
}

static void test_daily(void)
{
	int slot;
	fresh();
	const int water_times[] = {900, 1130, 1500};
	set_daily(0x27, 0, 1, water_times, 3);
	check(minute(2, 11, 30, 0, &slot) == SCHEDULE_WATER, "water: at one of its times");
	check(minute(2, 11, 31, 0, &slot) == SCHEDULE_NOTHING, "water: not the minute after");
	u8 ask[20] = {0x27, 1};
	settings_remember(ask, sizeof ask);
	check(minute(2, 15, 0, 0, &slot) == SCHEDULE_WATER, "water: a records request (27 01) changes nothing");

	const int breath_times[] = {1500};
	set_daily(0x31, 1, 1, breath_times, 1);
	check(minute(2, 15, 0, 0, &slot) == SCHEDULE_WATER, "water before breathing in the same minute");
	set_daily(0x27, 0, 0, water_times, 3);
	check(minute(2, 15, 0, 0, &slot) == SCHEDULE_BREATHE, "breathing: once water is off");

	set_window(0x21, 1, 14, 0, 16, 0);
	check(minute(2, 15, 0, 0, &slot) == SCHEDULE_NOTHING, "reminders: held back by do not disturb");
	set_alarm(0, 1, 15, 0, "xxxxxxx", 0);
	check(minute(2, 15, 0, 0, &slot) == SCHEDULE_ALARM, "alarms: ring through do not disturb");
}

// The schedule is read from flash: it's all still there after a restart.
static void test_after_restart(void)
{
	int slot = -1;
	fresh();
	set_alarm(3, 1, 6, 45, "xxxxxxx", 0);
	set_window(0x21, 1, 22, 0, 7, 0);
	settings_init();  // a restart: nothing in RAM
	schedule_init();
	check(minute(2, 6, 45, 0, &slot) == SCHEDULE_ALARM && slot == 3, "after a restart: the alarm still rings");
	wall_time_t late = at(2, 23, 0);
	check(schedule_quiet(&late), "after a restart: do not disturb still holds");
	set_alarm(4, 1, 7, 0, ".......", 1);
	minute(2, 7, 0, 0, &slot);
	settings_init();
	check(minute(3, 7, 0, 0, &slot) == SCHEDULE_NOTHING, "an alarm that rang once stays off after a restart");
}

int main(void)
{
	test_alarms();
	test_labels();
	test_after_restart();
	test_move();
	test_windows();
	test_daily();
	if (failures) {
		printf("test_schedule: %d failed\n", failures);
		return 1;
	}
	printf("test_schedule: all passed\n");
	return 0;
}
