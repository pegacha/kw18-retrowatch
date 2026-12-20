// Host tests for stopwatch.c.

#include <stdio.h>

#include "stopwatch.h"

static int failures;

static void check(int ok, const char *what)
{
	if (!ok) {
		printf("FAIL: %s\n", what);
		++failures;
	}
}

int main(void)
{
	check(stopwatch_state() == STOPWATCH_ZERO && stopwatch_elapsed_ms(5000) == 0, "it starts at zero");
	stopwatch_next(1000);
	check(stopwatch_state() == STOPWATCH_RUNNING, "the first action starts it");
	check(stopwatch_elapsed_ms(3500) == 2500, "it counts while running");
	stopwatch_next(4000);
	check(stopwatch_state() == STOPWATCH_STOPPED && stopwatch_elapsed_ms(9000) == 3000, "stopped, it holds its time");
	stopwatch_next(9000);
	check(stopwatch_state() == STOPWATCH_ZERO && stopwatch_elapsed_ms(9500) == 0, "the third action zeroes it");
	stopwatch_next(0xFFFFF000u);
	check(stopwatch_elapsed_ms(0x00000800u) == 0x1800, "it counts across the clock wrapping");
	check(stopwatch_elapsed_ms(0xFFFFF000u + 200u * 60 * 1000) == STOPWATCH_MAX_MS, "it stops at 99:59.9");
	if (failures) {
		printf("test_stopwatch: %d failures\n", failures);
		return 1;
	}
	printf("test_stopwatch: all passed\n");
	return 0;
}
