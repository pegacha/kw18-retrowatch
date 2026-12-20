// The watch's clock: local time, kept as seconds since 1970 the way the app
// sends it (opcode 0x01), counted on from the chip's system timer.
#pragma once

#include "tl_common.h"

typedef struct {
	u16 year;
	u8 month;    // 1-12
	u8 day;      // 1-31
	u8 weekday;  // 0 = Sunday
	u8 hour;
	u8 minute;
	u8 second;
} wall_time_t;

void wall_clock_init(void);

// Call often: the system timer wraps every 268 s.
void wall_clock_poll(void);

void wall_clock_set(u32 local_seconds);

// 0 until the app has set the clock.
int wall_clock_is_set(void);

u32 wall_clock_seconds(void);

// Seconds since start-up, whether the clock is set or not.
u32 wall_clock_uptime(void);

// Milliseconds since start-up; wraps after 49 days. Setting the clock
// doesn't move it.
u32 wall_clock_uptime_ms(void);

void wall_clock_split(u32 local_seconds, wall_time_t *out);
