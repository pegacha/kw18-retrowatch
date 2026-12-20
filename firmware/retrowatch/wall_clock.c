// The watch's clock. See wall_clock.h.

#include "wall_clock.h"

#include "drivers.h"

#define TICKS_PER_SECOND (CLOCK_SYS_CLOCK_1MS * 1000)
#define SECONDS_PER_DAY  86400

static u32 seconds;
static u32 uptime;
static u32 last_tick;
static u32 ticks_left_over;
static u32 millis;
static u32 ms_ticks_left_over;
static int is_set;

void wall_clock_init(void)
{
	last_tick = clock_time();
}

void wall_clock_poll(void)
{
	u32 now = clock_time();
	ticks_left_over += now - last_tick;
	ms_ticks_left_over += now - last_tick;
	last_tick = now;
	millis += ms_ticks_left_over / CLOCK_SYS_CLOCK_1MS;
	ms_ticks_left_over %= CLOCK_SYS_CLOCK_1MS;
	while (ticks_left_over >= TICKS_PER_SECOND) {
		ticks_left_over -= TICKS_PER_SECOND;
		++seconds;
		++uptime;
	}
}

void wall_clock_set(u32 local_seconds)
{
	seconds = local_seconds;
	ticks_left_over = 0;
	last_tick = clock_time();
	is_set = 1;
}

int wall_clock_is_set(void)
{
	return is_set;
}

u32 wall_clock_seconds(void)
{
	return seconds;
}

u32 wall_clock_uptime(void)
{
	return uptime;
}

u32 wall_clock_uptime_ms(void)
{
	return millis;
}

// Days since 1970-01-01 to a calendar date: Howard Hinnant's
// civil_from_days, for dates from 1970 on.
static void date_from_days(u32 days, wall_time_t *out)
{
	u32 z = days + 719468;
	u32 era = z / 146097;
	u32 day_of_era = z - era * 146097;
	u32 year_of_era = (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
	u32 day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
	u32 month_index = (5 * day_of_year + 2) / 153;  // March = 0
	u32 year = year_of_era + era * 400;

	out->day = day_of_year - (153 * month_index + 2) / 5 + 1;
	out->month = month_index < 10 ? month_index + 3 : month_index - 9;
	out->year = out->month <= 2 ? year + 1 : year;
}

void wall_clock_split(u32 local_seconds, wall_time_t *out)
{
	u32 days = local_seconds / SECONDS_PER_DAY;
	u32 in_day = local_seconds % SECONDS_PER_DAY;

	date_from_days(days, out);
	out->weekday = (days + 4) % 7;  // 1970-01-01 was a Thursday
	out->hour = in_day / 3600;
	out->minute = in_day / 60 % 60;
	out->second = in_day % 60;
}
