// Host tests for history.c: slots written as quarters end, today's steps
// back after a restart, the stock day packets, sleep states and the summary.

#include <stdio.h>

#include "flash_sim.h"
#include "history.h"
#include "profile.h"

#define DAY    86400u
#define MINUTE 60u
#define START  (20000u * DAY)  // a day, at midnight

static int failures;

static void check(int ok, const char *what)
{
	if (!ok) {
		printf("FAIL: %s\n", what);
		++failures;
	}
}

// The watch as the main loop drives it: a clock, a step count and a
// movement count, polled once a minute.
static u32 now;
static u32 steps;
static u32 movement;
static int worn = 1;

static void restart(void)
{
	history_init();
	steps = 0;
	movement = 0;
}

static void run_minutes(int minutes, u32 steps_each, u32 movement_each)
{
	for (int i = 0; i < minutes; ++i) {
		steps += steps_each;
		movement += movement_each;
		now += MINUTE;
		history_poll(1, now, steps, movement, worn);
	}
}

static u32 get32(const u8 *in)
{
	return in[0] | (in[1] << 8) | ((u32)in[2] << 16) | ((u32)in[3] << 24);
}

static int day_packets(int days_ago, u8 packets[100][HISTORY_PACKET_SIZE])
{
	history_cursor_t cursor;
	if (!history_day_begin(days_ago, &cursor)) {
		return 0;
	}
	int count = 0;
	while (count < 100 && history_day_next(&cursor, packets[count])) {
		++count;
	}
	return count;
}

static void test_before_the_clock(void)
{
	flash_sim_erase_all();
	restart();
	steps = 42;
	history_poll(0, 0, steps, 0, 1);
	check(history_steps_today() == 42, "before the clock is set, today's steps are the count");
	check(history_days_with_data() == 0, "no history before the clock is set");
}

static void test_slots_and_restart(void)
{
	flash_sim_erase_all();
	restart();
	now = START + 10 * 3600;         // 10:00, outside the sleep window
	history_poll(1, now, 0, 0, 1);
	run_minutes(15, 10, 1000);       // 10:00-10:15: 150 steps
	run_minutes(15, 0, 0);           // 10:15-10:30: none
	run_minutes(15, 20, 1000);       // 10:30-10:45: 300 steps
	run_minutes(5, 2, 1000);         // into 10:45: 10 steps, not yet written
	check(history_steps_today() == 460, "today's steps add up across slots");

	u8 packets[100][HISTORY_PACKET_SIZE];
	int count = day_packets(0, packets);
	check(count == 4, "today: two slots with data, the current one and 23:45");
	check(packets[0][0] == 0x24 && get32(packets[0] + 1) == START + 10 * 3600, "the first slot is 10:00");
	check((packets[0][5] | packets[0][6] << 8) == 150, "the first slot has its steps");
	check((u32)(packets[0][7] | packets[0][8] << 8) == profile_distance_m(150), "the slot has its distance");
	check(get32(packets[1] + 1) == START + 10 * 3600 + 30 * 60, "the empty slot is left out");
	check(get32(packets[2] + 1) == START + 10 * 3600 + 45 * 60, "then the current slot");
	check((packets[2][5] | packets[2][6] << 8) == 10, "the current slot has its steps so far");
	check(get32(packets[3] + 1) == START + 23 * 3600 + 45 * 60, "and always 23:45 last");

	// A restart: the slot under way is lost, the written ones come back.
	restart();
	history_poll(1, now, 0, 0, 1);
	check(history_steps_today() == 450, "after a restart, today's written slots come back");
	run_minutes(10, 3, 1000);
	check(history_steps_today() == 480, "and counting goes on from there");
}

static void test_days(void)
{
	flash_sim_erase_all();
	restart();
	now = START + 12 * 3600;
	history_poll(1, now, 0, 0, 1);
	for (int day = 0; day < 20; ++day) {
		run_minutes(20, 5, 1000);          // some steps at noon
		run_minutes(24 * 60 - 20, 0, 1000); // to the same time the next day
		if (day == 0) {
			check(history_steps_today() == 0, "a new day starts at 0");
		}
	}
	u32 mask = history_days_with_data();
	check(mask & 1, "today has data");
	check(mask & (1 << 1), "yesterday has data");
	int kept = 0;
	for (int i = 0; i < 32; ++i) {
		kept += (mask >> i) & 1;
	}
	check(kept >= 12 && kept <= 17, "about two weeks of days are kept");

	u8 packets[100][HISTORY_PACKET_SIZE];
	int count = day_packets(3, packets);
	check(count == 3, "a past day: its two slots, then 23:45");
	check(get32(packets[count - 1] + 1) % DAY == 23 * 3600 + 45 * 60, "a past day ends with 23:45");
	check(day_packets(25, packets) == 0, "a day not kept has nothing");
	for (u32 i = 0; i < 0x7C000; ++i) {
		if (flash_sim[i] != 0xFF) {
			check(0, "nothing is written below the history");
			break;
		}
	}
}

static void test_sleep(void)
{
	check(history_sleep_state(5, 0, 30) == SLEEP_AWAKE, "steps mean awake");
	check(history_sleep_state(0, 1000, 0) == SLEEP_AWAKE, "a lot of movement means awake");
	check(history_sleep_state(0, 200, 0) == SLEEP_RESTLESS, "some movement is restless");
	check(history_sleep_state(0, 0, 3) == SLEEP_LIGHT, "briefly still is light sleep");
	check(history_sleep_state(0, 0, 30) == SLEEP_DEEP, "long still is deep sleep");

	flash_sim_erase_all();
	restart();
	now = START + 20 * 3600;                 // 20:00
	history_poll(1, now, 0, 0, 1);
	run_minutes(60, 0, 0);                   // 20:00-21:00, outside the window
	sleep_summary_t night;
	history_last_night(&night);
	check(night.total == 0, "nothing counts as sleep outside the window");
	run_minutes(120, 0, 0);                  // 21:00-23:00 still
	run_minutes(30, 0, 200);                 // restless
	run_minutes(8 * 60 + 30, 0, 0);          // to 08:00 still
	run_minutes(60, 30, 2000);               // 08:00-09:00 up and walking
	history_last_night(&night);
	check(night.total == 120 + 30 + 510, "the night's sleep adds up");
	check(night.deep > 500 && night.light >= 30, "mostly deep, the restless half hour light");

	u8 packets[100][HISTORY_PACKET_SIZE];
	int count = day_packets(1, packets);
	int sleeping = 0;
	for (int i = 0; i < count; ++i) {
		if (get32(packets[i] + 11) != 0) {
			++sleeping;
		}
	}
	check(sleeping == 12, "yesterday's slots from 21:00 carry sleep");

	u8 off[10] = {0x09, 0, 0, 0, 0, 21, 0, 9, 0, 0};
	history_set_sleep_window(off, sizeof off);
	history_last_night(&night);
	check(night.total == 0, "sleep tracking off counts nothing");
}

static void test_heart_rate(void)
{
	flash_sim_erase_all();
	restart();
	now = START + 14 * 3600;
	history_poll(1, now, 0, 0, 1);
	run_minutes(3, 0, 1000);
	history_note_heart_rate(72);
	run_minutes(13, 0, 1000);
	u8 packets[100][HISTORY_PACKET_SIZE];
	day_packets(0, packets);
	check(packets[0][16] == 72, "a measured heart rate goes into its slot");
}

static void test_not_worn(void)
{
	flash_sim_erase_all();
	restart();
	now = START + 22 * 3600;
	history_poll(1, now, 0, 0, 1);
	worn = 0;
	run_minutes(240, 0, 0);
	worn = 1;
	sleep_summary_t night;
	history_last_night(&night);
	check(night.total == 0, "lying on the charger isn't sleep");
	run_minutes(5, 0, 0);
	history_last_night(&night);
	check(night.total == 5 && night.deep == 0, "sleep starts light once it's worn again");
}

static void test_wrong_dates(void)
{
	flash_sim_erase_all();
	restart();
	now = START + 10 * 3600;
	history_poll(1, now, 0, 0, 1);
	run_minutes(30, 10, 1000);                 // 300 steps
	u32 right = now;
	now = START + 900 * DAY + 10 * 3600;       // a date far off, for an hour
	run_minutes(60, 1, 1000);
	now = right;
	run_minutes(30, 10, 1000);                 // the right one again
	// 300, one in the minute of the first change, then 29 minutes: the minute
	// of the second went to the wrong date.
	check(history_steps_today() == 591, "back from a wrong date, today's steps are back");
	restart();
	history_poll(1, now, 0, 0, 1);
	check(history_steps_today() == 591, "and what came after it was saved");
	now += DAY;
	history_poll(1, now, 0, 0, 1);
	run_minutes(30, 10, 1000);
	restart();
	history_poll(1, now, 0, 0, 1);
	check(history_steps_today() == 300, "as are the days after");
	check((history_days_with_data() & 3) == 3, "both days are listed");
}

static void test_clock_put_back(void)
{
	flash_sim_erase_all();
	restart();
	now = START + 12 * 3600;
	history_poll(1, now, 0, 0, 1);
	run_minutes(60, 10, 1000);
	now -= 3600;                               // an hour back: those slots are written
	run_minutes(75, 10, 1000);
	check(history_steps_today() == 1350, "an hour lived twice counts twice");
	restart();
	history_poll(1, now, 0, 0, 1);
	check(history_steps_today() == 1350, "and none of it is lost at a restart");
}

static void test_clear(void)
{
	flash_sim_erase_all();
	restart();
	now = START;
	history_poll(1, now, 0, 0, 1);
	run_minutes(40, 10, 1000);
	check(history_clear(), "history clears");
	check(history_steps_today() == 0, "nothing today after clearing");
	u8 packets[100][HISTORY_PACKET_SIZE];
	check(day_packets(0, packets) == 2, "after clearing, today has only its current slot and 23:45");
}

int main(void)
{
	test_before_the_clock();
	test_slots_and_restart();
	test_days();
	test_sleep();
	test_heart_rate();
	test_not_worn();
	test_wrong_dates();
	test_clock_put_back();
	test_clear();
	if (failures) {
		printf("test_history: %d failures\n", failures);
		return 1;
	}
	printf("test_history: all passed\n");
	return 0;
}
