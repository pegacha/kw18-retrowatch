// The stopwatch: start, stop, and back to zero, one action at a time.
//
// No hardware here: the caller passes the time in milliseconds from any
// clock that only moves forward (the main loop's system timer, summed), so
// the host tests can drive it.
#pragma once

#include "tl_common.h"

#define STOPWATCH_MAX_MS (100u * 60 * 1000 - 100)  // 99:59.9, where it stops counting

enum stopwatch_state {
	STOPWATCH_ZERO,
	STOPWATCH_RUNNING,
	STOPWATCH_STOPPED,
};

// Zero, then running, then stopped, then zero again.
void stopwatch_next(u32 now_ms);

enum stopwatch_state stopwatch_state(void);

u32 stopwatch_elapsed_ms(u32 now_ms);
