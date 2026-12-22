// What the app schedules on the watch. See schedule.h.

#include "schedule.h"

#include "settings.h"

typedef struct {
	u8 on;
	u16 start;  // minutes since midnight
	u16 end;    // the first minute after the window; equal to start: all day
} window_t;

typedef struct {
	u8 on;
	u8 once;  // rings once, then switches off
	u8 days;  // bit 0 Sunday to bit 6 Saturday
	u8 hour;
	u8 minute;
} alarm_t;

// The move reminder's count: minutes in its window since the last check
// (-1 outside it), and today's steps at that check. All the rest is read
// from the settings in flash (settings.h) when it's needed.
static int move_minutes;
static u32 move_steps_then;

void schedule_init(void)
{
	move_minutes = -1;
	move_steps_then = 0;
}

static int valid_time(int hour, int minute)
{
	return hour <= 23 && minute <= 59;
}

static int minute_of_day(const wall_time_t *now)
{
	return now->hour * 60 + now->minute;
}

// A window as the app sends it: on/off, then start hour and minute, end hour
// and minute. Off if a time is out of range.
static void window_from(window_t *out, int on, const u8 *times)
{
	out->on = on != 0 && valid_time(times[0], times[1]) && valid_time(times[2], times[3]);
	out->start = times[0] * 60 + times[1];
	out->end = times[2] * 60 + times[3];
}

static int inside(const window_t *window, const wall_time_t *now)
{
	if (!window->on) {
		return 0;
	}
	int t = minute_of_day(now);
	if (window->start == window->end) {
		return 1;
	}
	if (window->start < window->end) {
		return t >= window->start && t < window->end;
	}
	return t >= window->start || t < window->end;  // over midnight
}

// ---------------------------------------------------------------------------
// The packets, as the settings keep them.

// 21 or 1B: on/off, then the window's times.
static int in_window_of(u8 opcode, const wall_time_t *now)
{
	u8 p[SETTINGS_MAX_PACKET];
	window_t window;
	if (settings_find(opcode, 0, p) < 6) {
		return 0;
	}
	window_from(&window, p[1], p + 2);
	return inside(&window, now);
}

// 0D slot type hour minute, then a flag per day (Sunday first), then "once".
// Type 0 is off, 1 a plain alarm, 2 one with a label (sent next, in 1C).
// One set to ring once is saved as off when it rings, its type moved to a
// byte the app leaves 0, so the label can still be told.
#define ALARM_TYPE     2
#define ALARM_WAS_TYPE 13
#define ALARM_LABELLED 2

static int read_alarm(int slot, alarm_t *out, u8 *packet)
{
	int length = settings_find(0x0D, slot, packet);
	if (length < 13 || !valid_time(packet[3], packet[4])) {
		return 0;
	}
	out->on = packet[2] != 0;
	out->hour = packet[3];
	out->minute = packet[4];
	out->days = 0;
	for (int day = 0; day < 7; ++day) {
		if (packet[5 + day]) {
			out->days |= 1 << day;
		}
	}
	out->once = packet[12] != 0 || out->days == 0;
	return 1;
}

// 27 00 or 31 01: on, then up to `max` times as (hour + 128, minute); the
// first pair without the 128 ends the list.
static int daily_due(u8 opcode, int max, const wall_time_t *now)
{
	u8 p[SETTINGS_MAX_PACKET];
	int length = settings_find(opcode, 0, p);
	if (length < 3 || !p[2]) {
		return 0;
	}
	int t = minute_of_day(now);
	for (int i = 3, count = 0; i + 1 < length && count < max; i += 2, ++count) {
		int hour = p[i] - 128;
		if (p[i] < 128 || !valid_time(hour, p[i + 1])) {
			break;
		}
		if (hour * 60 + p[i + 1] == t) {
			return 1;
		}
	}
	return 0;
}

// ---------------------------------------------------------------------------

// Rings if it's set for now; one set to ring once is then kept switched off.
static __attribute__((noinline)) int alarm_due(int slot, const wall_time_t *now)
{
	u8 packet[SETTINGS_MAX_PACKET];
	alarm_t alarm;
	if (!read_alarm(slot, &alarm, packet) || !alarm.on || alarm.hour != now->hour || alarm.minute != now->minute) {
		return 0;
	}
	if (alarm.once) {
		packet[ALARM_WAS_TYPE] = packet[ALARM_TYPE];
		packet[ALARM_TYPE] = 0;
		settings_remember(packet, ALARM_WAS_TYPE + 1);
		return 1;
	}
	return (alarm.days >> now->weekday) & 1;
}

// 08, four bytes the vendor app always sends (8 7 0 0), the window's times,
// on/off, then the days as bits, Sunday in bit 0.
static int move_due(const wall_time_t *now, u32 steps_today)
{
	u8 p[SETTINGS_MAX_PACKET];
	window_t window;
	int counting = 0;
	if (settings_find(0x08, 0, p) >= 11) {
		window_from(&window, p[9], p + 5);
		counting = inside(&window, now) && ((p[10] >> now->weekday) & 1);
	}
	if (!counting) {
		move_minutes = -1;
		return 0;
	}
	if (move_minutes < 0) {
		move_minutes = 0;
		move_steps_then = steps_today;
		return 0;
	}
	if (++move_minutes < MOVE_INTERVAL_MIN) {
		return 0;
	}
	// Today's count starts again at midnight.
	u32 taken = steps_today >= move_steps_then ? steps_today - move_steps_then : steps_today;
	move_minutes = 0;
	move_steps_then = steps_today;
	return taken < MOVE_MIN_STEPS;
}

enum schedule_event schedule_minute(const wall_time_t *now, u32 steps_today, int *slot)
{
	int ringing = -1;
	for (int i = 0; i < SCHEDULE_ALARMS; ++i) {
		if (alarm_due(i, now) && ringing < 0) {
			ringing = i;
		}
	}
	// Counted every minute, so an alarm in the same minute doesn't upset it.
	int move = move_due(now, steps_today);
	if (ringing >= 0) {
		*slot = ringing;
		return SCHEDULE_ALARM;
	}
	if (schedule_quiet(now)) {
		return SCHEDULE_NOTHING;
	}
	if (move) {
		return SCHEDULE_MOVE;
	}
	if (daily_due(0x27, SCHEDULE_WATER_TIMES, now)) {
		return SCHEDULE_WATER;
	}
	if (daily_due(0x31, SCHEDULE_BREATH_TIMES, now)) {
		return SCHEDULE_BREATHE;
	}
	return SCHEDULE_NOTHING;
}

// 1C slot, then the label in UTF-16 big-endian after a byte-order mark. Only
// ASCII is kept (the watch's font has nothing else); other characters show
// as '?'. A plain alarm or one with none sent has "": a label left from an
// earlier alarm in the slot isn't its own.
void schedule_alarm_label(int slot, char out[SCHEDULE_LABEL_LENGTH + 1])
{
	u8 p[SETTINGS_MAX_PACKET];
	alarm_t alarm;
	out[0] = 0;
	if (slot < 0 || slot >= SCHEDULE_ALARMS || !read_alarm(slot, &alarm, p)
	    || (p[ALARM_TYPE] ? p[ALARM_TYPE] : p[ALARM_WAS_TYPE]) != ALARM_LABELLED) {
		return;
	}
	int length = settings_find(0x1C, slot, p);
	int i = length >= 4 && p[2] == 0xFE && p[3] == 0xFF ? 4 : 2;
	int kept = 0;
	for (; i + 1 < length && kept < SCHEDULE_LABEL_LENGTH; i += 2) {
		u16 c = (p[i] << 8) | p[i + 1];
		if (c == 0) {
			break;
		}
		out[kept++] = c >= 0x20 && c <= 0x7E ? (char)c : '?';
	}
	out[kept] = 0;
}

int schedule_quiet(const wall_time_t *now)
{
	return in_window_of(0x21, now);
}

int schedule_raise_allowed(const wall_time_t *now)
{
	return in_window_of(0x1B, now);
}
