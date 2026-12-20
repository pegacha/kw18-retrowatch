// The stopwatch. See stopwatch.h.

#include "stopwatch.h"

static enum stopwatch_state state;
static u32 started_ms;
static u32 stopped_at_ms;

void stopwatch_next(u32 now_ms)
{
	switch (state) {
	case STOPWATCH_ZERO:
		started_ms = now_ms;
		state = STOPWATCH_RUNNING;
		break;
	case STOPWATCH_RUNNING:
		stopped_at_ms = stopwatch_elapsed_ms(now_ms);
		state = STOPWATCH_STOPPED;
		break;
	default:
		state = STOPWATCH_ZERO;
		break;
	}
}

enum stopwatch_state stopwatch_state(void)
{
	return state;
}

u32 stopwatch_elapsed_ms(u32 now_ms)
{
	u32 elapsed;
	switch (state) {
	case STOPWATCH_RUNNING: elapsed = now_ms - started_ms; break;
	case STOPWATCH_STOPPED: elapsed = stopped_at_ms; break;
	default:                elapsed = 0; break;
	}
	return elapsed > STOPWATCH_MAX_MS ? STOPWATCH_MAX_MS : elapsed;
}
