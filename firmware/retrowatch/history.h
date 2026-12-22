// The day's activity in 15-minute slots, as the stock firmware keeps it:
// steps, a sleep state for each minute, and any heart rate measured. Each
// day is one record in flash (records.h); a slot is written there when its
// quarter of an hour ends, so a restart loses at most the one under way.
// Today's steps come back once the app has set the clock again.
//
// Sleep: inside the app's sleep window (opcode 0x09; 21:00 to 09:00 until it
// says), each minute is awake (steps, or a lot of movement), restless (some
// movement), deep (still for 10 minutes or more) or light (still, but not
// that long). A watch left lying still in the window counts as asleep, but
// not one on the charger or switched off.
//
// No hardware here: the main loop passes the clock and the counters in, so
// the host tests (test/test_history.c) can drive it.
#pragma once

#include "tl_common.h"

#define HISTORY_FIRST_SECTOR 0x7C000
#define HISTORY_SECTORS      4
#define HISTORY_PACKET_SIZE  20

// The sleep states, as the stock history packs them, 2 bits a minute.
enum sleep_state {
	SLEEP_AWAKE = 0,
	SLEEP_LIGHT = 1,
	SLEEP_RESTLESS = 2,
	SLEEP_DEEP = 3,
};

typedef struct {
	u16 total;  // minutes
	u16 light;  // light and restless
	u16 deep;
} sleep_summary_t;

// Where a day's packets are up to; see history_day_begin().
typedef struct {
	u32 record;
	u32 day;
	u8 slot;
	u8 phase;
	u8 last_sent;  // the 23:45 slot went out with the data
} history_cursor_t;

void history_init(void);

// Call on every main-loop pass: whether the clock is set and its local
// seconds, the step and movement counts since start-up (activity.h), and
// whether the watch may be on a wrist.
void history_poll(int clock_set, u32 now, u32 steps_total, u32 movement_total, int worn);

u32 history_steps_today(void);

// A heart rate measured now goes into the current slot.
void history_note_heart_rate(int bpm);

// `09 0 0 0 0 start-hour start-minute end-hour end-minute on`
void history_set_sleep_window(const u8 *data, int length);

// The night that ended this morning, or is still going on.
void history_last_night(sleep_summary_t *out);

// Bit n set: n days ago holds history (the stock opcode 0x0F).
u32 history_days_with_data(void);

// A day's history as the stock firmware sends it (opcode 0x24): every slot
// with data, then the current one (today only), and always the 23:45 slot
// last. history_day_begin() returns 0 if the day holds nothing; then
// history_day_next() fills one packet at a time and returns 0 when done.
int history_day_begin(int days_ago, history_cursor_t *cursor);
int history_day_next(history_cursor_t *cursor, u8 packet[HISTORY_PACKET_SIZE]);

// Forgets all of it (the app's "clear data").
int history_clear(void);

// Pure arithmetic, for tests: one minute's state from its steps, its
// movement and how many minutes in a row, this one included, were still.
enum sleep_state history_sleep_state(u32 steps, u32 movement, int still_minutes);
