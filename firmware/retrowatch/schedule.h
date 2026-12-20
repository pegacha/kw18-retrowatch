// What the app schedules on the watch, as the stock commands set it: the
// five alarms (0D, labels in 1C), the move reminder (08), the drink-water
// (27) and breathing (31) reminders, do not disturb (21) and the
// raise-to-wake window (1B). Nothing of it is kept in RAM: each check reads
// the packet the settings keep in flash (settings.h), so it all survives a
// restart. An alarm set to ring once is saved switched off once it has rung.
//
// No hardware here: the main loop passes the time and today's steps in, so
// the host tests (test/test_schedule.c) can drive it.
#pragma once

#include "tl_common.h"
#include "wall_clock.h"

#define SCHEDULE_ALARMS       5
#define SCHEDULE_LABEL_LENGTH 12   // ASCII characters kept of an alarm's label

// Move reminder: within its window, on its days, a buzz when fewer than
// MOVE_MIN_STEPS were taken in the last MOVE_INTERVAL_MIN minutes.
#define MOVE_INTERVAL_MIN 60
#define MOVE_MIN_STEPS    50

#define SCHEDULE_WATER_TIMES  8
#define SCHEDULE_BREATH_TIMES 5

enum schedule_event {
	SCHEDULE_NOTHING = 0,
	SCHEDULE_ALARM,
	SCHEDULE_MOVE,
	SCHEDULE_WATER,
	SCHEDULE_BREATHE,
};

void schedule_init(void);

// Call once at the start of every minute. Returns what's due now, the
// first of: an alarm (*slot says which; one set to ring once is switched
// off), the move reminder, drinking water, breathing. Do not disturb holds
// back the reminders but not alarms.
enum schedule_event schedule_minute(const wall_time_t *now, u32 steps_today, int *slot);

// The alarm's label, "" if it has none.
void schedule_alarm_label(int slot, char out[SCHEDULE_LABEL_LENGTH + 1]);

// Inside the do-not-disturb window: notifications neither buzz nor light the screen.
int schedule_quiet(const wall_time_t *now);

// Raise to wake is on, and now is inside its window.
int schedule_raise_allowed(const wall_time_t *now);
