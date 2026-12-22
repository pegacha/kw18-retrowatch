// The day's activity in 15-minute slots. See history.h.
//
// A day's record: the day (days since 1970, local) in 4 bytes, then 96 slots
// of 8 bytes: steps (2), the sleep states (4, 2 bits a minute), the heart
// rate (1) and a mark (0) that says the slot was written. An erased slot
// reads 0xFF throughout.

#include "history.h"

#include "profile.h"
#include "records.h"

#define MAGIC            0x53485752  // "RWHS"
#define RECORD_SIZE      1024
#define SLOTS            96
#define SLOT_SIZE        8
#define SLOT_MINUTES     15
#define SLOTS_OFFSET     4
#define SLOT_WRITTEN     0x00
#define MINUTES_PER_DAY  1440
#define SECONDS_PER_SLOT 900
#define DAYS_KEPT        (HISTORY_SECTORS * 0x1000 / RECORD_SIZE)

// A minute's movement: samples (50 a second) that changed by more than
// activity.h's threshold. First guesses, to be tuned on a wrist.
#define AWAKE_MOVEMENT       500
#define RESTLESS_MOVEMENT    100
#define STILL_MOVEMENT       10
#define DEEP_AFTER_STILL_MIN 10

#define DEFAULT_SLEEP_START (21 * 60)
#define DEFAULT_SLEEP_END   (9 * 60)

enum phase {
	PHASE_SLOTS,
	PHASE_CURRENT,
	PHASE_LAST,
	PHASE_DONE,
};

typedef struct {
	u16 steps;
	u32 sleep;
	u8 heart;
} slot_t;

static record_ring_t ring = {MAGIC, HISTORY_FIRST_SECTOR, RECORD_SIZE, HISTORY_SECTORS, 0, 0};

static int started;            // the clock has been set since start-up
static u32 minute;             // the minute under way (local, since 1970)
static u32 steps_now;          // the step count since start-up, as last seen
static u32 slot_steps_from;    // that count when the current slot began
static u32 minute_steps_from;
static u32 minute_movement_from;
static u32 slot_sleep;         // this slot's states so far
static u8 slot_heart;
static u16 still_minutes;
static u32 today_closed;       // steps in today's slots already written

static u8 sleep_on = 1;
static u16 sleep_start = DEFAULT_SLEEP_START;
static u16 sleep_end = DEFAULT_SLEEP_END;

static void put16(u8 *out, u32 value)
{
	if (value > 0xFFFF) {
		value = 0xFFFF;
	}
	out[0] = value;
	out[1] = value >> 8;
}

static void put32(u8 *out, u32 value)
{
	out[0] = value;
	out[1] = value >> 8;
	out[2] = value >> 16;
	out[3] = value >> 24;
}

static u32 get32(const u8 *in)
{
	return in[0] | (in[1] << 8) | ((u32)in[2] << 16) | ((u32)in[3] << 24);
}

static u32 record_day(u32 record)
{
	u8 bytes[4];
	records_read(record, 0, bytes, sizeof bytes);
	return get32(bytes);
}

// The record of `day`, 0 if there is none. All are looked at: the days are
// out of order once the clock has been set to a wrong date and back.
static u32 find_day(u32 day)
{
	u32 record = ring.newest;
	for (int i = 0; record && i < DAYS_KEPT; ++i) {
		if (record_day(record) == day) {
			return record;
		}
		record = records_older(&ring, record);
	}
	return 0;
}

// Reads slot `index` of `record`; 0 if it wasn't written.
static int read_slot(u32 record, int index, slot_t *out)
{
	u8 bytes[SLOT_SIZE];
	records_read(record, SLOTS_OFFSET + index * SLOT_SIZE, bytes, sizeof bytes);
	if (bytes[7] != SLOT_WRITTEN) {
		return 0;
	}
	out->steps = bytes[0] | bytes[1] << 8;
	out->sleep = get32(bytes + 2);
	out->heart = bytes[6];
	return 1;
}

// Returns 0 if it couldn't be written, as when the clock went back and the
// slot was written before.
static __attribute__((noinline)) int write_slot(u32 day, int index, const slot_t *slot)
{
	u32 record = find_day(day);
	if (!record) {
		u8 day_bytes[4];
		put32(day_bytes, day);
		record = records_begin(&ring);
		if (!record || !records_write(record, 0, day_bytes, sizeof day_bytes)
		    || !records_commit(&ring, record)) {
			return 0;
		}
	}
	u8 bytes[SLOT_SIZE];
	put16(bytes, slot->steps);
	put32(bytes + 2, slot->sleep);
	bytes[6] = slot->heart;
	bytes[7] = SLOT_WRITTEN;
	return records_write(record, SLOTS_OFFSET + index * SLOT_SIZE, bytes, sizeof bytes);
}

static u32 steps_in_day(u32 day)
{
	u32 record = find_day(day);
	u32 sum = 0;
	slot_t slot;
	for (int i = 0; record && i < SLOTS; ++i) {
		if (read_slot(record, i, &slot)) {
			sum += slot.steps;
		}
	}
	return sum;
}

static int in_sleep_window(u32 minute_of_day)
{
	if (!sleep_on) {
		return 0;
	}
	if (sleep_start <= sleep_end) {
		return minute_of_day >= sleep_start && minute_of_day < sleep_end;
	}
	return minute_of_day >= sleep_start || minute_of_day < sleep_end;
}

enum sleep_state history_sleep_state(u32 steps, u32 movement, int still)
{
	if (steps > 0 || movement > AWAKE_MOVEMENT) {
		return SLEEP_AWAKE;
	}
	if (movement > RESTLESS_MOVEMENT) {
		return SLEEP_RESTLESS;
	}
	return still >= DEEP_AFTER_STILL_MIN ? SLEEP_DEEP : SLEEP_LIGHT;
}

static void end_minute(u32 steps_total, u32 movement_total, int worn)
{
	u32 steps = steps_total - minute_steps_from;
	u32 movement = movement_total - minute_movement_from;
	if (!worn) {
		still_minutes = 0;
		return;  // on the charger or switched off, still isn't asleep
	}
	if (steps == 0 && movement <= STILL_MOVEMENT) {
		if (still_minutes < 0xFFFF) {
			++still_minutes;
		}
	} else {
		still_minutes = 0;
	}
	if (in_sleep_window(minute % MINUTES_PER_DAY)) {
		u32 state = history_sleep_state(steps, movement, still_minutes);
		slot_sleep |= state << (2 * (minute % SLOT_MINUTES));
	}
}

static void end_slot(u32 steps_total)
{
	slot_t slot = {steps_total - slot_steps_from, slot_sleep, slot_heart};
	slot_sleep = 0;
	slot_heart = 0;
	if (slot.steps || slot.sleep || slot.heart) {
		u32 quarter = minute / SLOT_MINUTES;
		if (!write_slot(quarter / SLOTS, quarter % SLOTS, &slot)) {
			return;  // its steps go into the next slot
		}
	}
	slot_steps_from = steps_total;
	today_closed += slot.steps;
}

// Starts from nothing in RAM, as after a restart: what was saved comes back
// once the clock is set.
void history_init(void)
{
	records_open(&ring);
	started = 0;
	minute = 0;
	steps_now = 0;
	slot_steps_from = 0;
	minute_steps_from = 0;
	minute_movement_from = 0;
	slot_sleep = 0;
	slot_heart = 0;
	still_minutes = 0;
	today_closed = 0;
	sleep_on = 1;
	sleep_start = DEFAULT_SLEEP_START;
	sleep_end = DEFAULT_SLEEP_END;
}

void history_poll(int clock_set, u32 now, u32 steps_total, u32 movement_total, int worn)
{
	steps_now = steps_total;
	if (!clock_set) {
		return;
	}
	u32 now_minute = now / 60;
	if (!started) {
		// Steps counted before the clock was set go into the first slot.
		started = 1;
		minute = now_minute;
		minute_steps_from = steps_total;
		minute_movement_from = movement_total;
		today_closed = steps_in_day(minute / MINUTES_PER_DAY);
		return;
	}
	if (now_minute == minute) {
		return;
	}
	end_minute(steps_total, movement_total, worn);
	int same_day = now_minute / MINUTES_PER_DAY == minute / MINUTES_PER_DAY;
	if (same_day && now_minute < minute) {
		// The clock went back. This slot comes round again and can only be
		// written once, so its steps wait until then.
		slot_sleep = 0;
	} else if (now_minute / SLOT_MINUTES != minute / SLOT_MINUTES) {
		end_slot(steps_total);
	}
	if (!same_day) {
		// 0 for a new day, but not if the clock went back to an old one.
		today_closed = steps_in_day(now_minute / MINUTES_PER_DAY);
		slot_steps_from = steps_total;
	}
	minute = now_minute;
	minute_steps_from = steps_total;
	minute_movement_from = movement_total;
}

u32 history_steps_today(void)
{
	return today_closed + (steps_now - slot_steps_from);
}

void history_note_heart_rate(int bpm)
{
	if (bpm > 0 && bpm < 256) {
		slot_heart = bpm;
	}
}

void history_set_sleep_window(const u8 *data, int length)
{
	if (length < 10 || data[5] > 23 || data[6] > 59 || data[7] > 23 || data[8] > 59) {
		return;
	}
	sleep_start = data[5] * 60 + data[6];
	sleep_end = data[7] * 60 + data[8];
	sleep_on = data[9] != 0;
}

static void count_states(u32 states, int minutes, sleep_summary_t *out)
{
	for (int i = 0; i < minutes; ++i) {
		switch ((states >> (2 * i)) & 3) {
		case SLEEP_LIGHT:
		case SLEEP_RESTLESS:
			++out->light;
			++out->total;
			break;
		case SLEEP_DEEP:
			++out->deep;
			++out->total;
			break;
		}
	}
}

void history_last_night(sleep_summary_t *out)
{
	memset(out, 0, sizeof *out);
	if (!started || !sleep_on) {
		return;
	}
	// The latest window that has begun: today's, or yesterday's if today's
	// hasn't yet.
	u32 today = minute / MINUTES_PER_DAY;
	u32 start_day = minute % MINUTES_PER_DAY >= sleep_start ? today : today - 1;
	u32 first = (start_day * MINUTES_PER_DAY + sleep_start) / SLOT_MINUTES;
	u32 current = minute / SLOT_MINUTES;
	u32 cached_day = 0xFFFFFFFF;
	u32 record = 0;
	slot_t slot;
	for (u32 quarter = first; quarter < current; ++quarter) {
		u32 day = quarter / SLOTS;
		if (day != cached_day) {
			cached_day = day;
			record = find_day(day);
		}
		if (record && read_slot(record, quarter % SLOTS, &slot)) {
			count_states(slot.sleep, SLOT_MINUTES, out);
		}
	}
	count_states(slot_sleep, minute % SLOT_MINUTES, out);
}

u32 history_days_with_data(void)
{
	if (!started) {
		return 0;
	}
	u32 today = minute / MINUTES_PER_DAY;
	u32 mask = 1;  // today: at least its current slot
	u32 record = ring.newest;
	for (int i = 0; record && i < DAYS_KEPT; ++i) {
		u32 day = record_day(record);
		if (day <= today && today - day < 32) {
			mask |= 1u << (today - day);
		}
		record = records_older(&ring, record);
	}
	return mask;
}

int history_day_begin(int days_ago, history_cursor_t *cursor)
{
	if (!started || days_ago < 0) {
		return 0;
	}
	memset(cursor, 0, sizeof *cursor);
	cursor->day = minute / MINUTES_PER_DAY - days_ago;
	cursor->record = find_day(cursor->day);
	cursor->phase = PHASE_SLOTS;
	return cursor->record || days_ago == 0;
}

static void fill_packet(u8 *packet, u32 day, int index, const slot_t *slot)
{
	memset(packet, 0, HISTORY_PACKET_SIZE);
	packet[0] = 0x24;
	put32(packet + 1, day * 86400 + index * SECONDS_PER_SLOT);
	put16(packet + 5, slot->steps);
	put16(packet + 7, profile_distance_m(slot->steps));
	put16(packet + 9, profile_kcal(slot->steps));
	put32(packet + 11, slot->sleep);
	packet[16] = slot->heart;
}

int history_day_next(history_cursor_t *cursor, u8 packet[HISTORY_PACKET_SIZE])
{
	slot_t slot;
	int today = cursor->day == minute / MINUTES_PER_DAY;
	int current_index = minute / SLOT_MINUTES % SLOTS;
	while (cursor->phase == PHASE_SLOTS) {
		if (!cursor->record || cursor->slot >= SLOTS) {
			cursor->phase = today ? PHASE_CURRENT : PHASE_LAST;
			break;
		}
		int index = cursor->slot++;
		if (read_slot(cursor->record, index, &slot)) {
			cursor->last_sent |= index == SLOTS - 1;
			fill_packet(packet, cursor->day, index, &slot);
			return 1;
		}
	}
	if (cursor->phase == PHASE_CURRENT) {
		cursor->phase = PHASE_LAST;
		slot.steps = steps_now - slot_steps_from;
		slot.sleep = slot_sleep;
		slot.heart = slot_heart;
		cursor->last_sent |= current_index == SLOTS - 1;
		fill_packet(packet, cursor->day, current_index, &slot);
		return 1;
	}
	if (cursor->phase == PHASE_LAST) {
		cursor->phase = PHASE_DONE;
		if (!cursor->last_sent) {
			memset(&slot, 0, sizeof slot);
			fill_packet(packet, cursor->day, SLOTS - 1, &slot);
			return 1;
		}
	}
	return 0;
}

int history_clear(void)
{
	today_closed = 0;
	slot_steps_from = steps_now;
	slot_sleep = 0;
	slot_heart = 0;
	return records_clear(&ring);
}
