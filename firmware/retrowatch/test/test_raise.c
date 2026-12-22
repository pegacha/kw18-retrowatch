// Host test of raise to wake (raise.c), on made-up movements at 50 samples a
// second with a hand's tremor: looking at the watch from an arm hanging,
// swinging or lying on a desk, however it's tilted and whichever way up the
// chip is; and what must not light the screen.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "raise.h"

#define DEGREES (3.14159265 / 180)

static int failures;
static int tremor = 40;  // mg, either way
static int upside_down;

static void check(int ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) {
		++failures;
	}
}

static int shake(void)
{
	return tremor ? rand() % (2 * tremor + 1) - tremor : 0;
}

// `ms` of the watch turning from one position to another. `arm` is how far
// the forearm points down (90: hanging), `tilt` how far the screen leans
// towards the wearer. Returns how many raises it saw.
static int move(int ms, double arm0, double tilt0, double arm1, double tilt1)
{
	int samples = ms / RAISE_SAMPLE_MS;
	int raises = 0;
	for (int i = 1; i <= samples; ++i) {
		double part = (double)i / samples;
		double arm = (arm0 + (arm1 - arm0) * part) * DEGREES;
		double tilt = (tilt0 + (tilt1 - tilt0) * part) * DEGREES;
		int z = (int)(1000 * cos(arm) * cos(tilt)) + shake();
		raises += raise_add((s16)(1000 * sin(arm) + shake()), (s16)(1000 * cos(arm) * sin(tilt) + shake()),
		                    (s16)(upside_down ? -z : z));
	}
	return raises;
}

static int hold(int ms, double arm, double tilt)
{
	return move(ms, arm, tilt, arm, tilt);
}

// Walking: the arm swings 30 degrees either way, once a second.
static int walk(int seconds)
{
	int raises = 0;
	for (int i = 0; i < seconds; ++i) {
		raises += move(500, 60, 80, 120, 80) + move(500, 120, 80, 60, 80);
	}
	return raises;
}

static void start(double arm, double tilt)
{
	raise_reset();
	hold(3000, arm, tilt);
}

static void check_looks(void)
{
	start(90, 0);
	check(move(400, 90, 0, 10, 30) + hold(500, 10, 30) == 1, "arm hanging, then a look: one raise");
	check(hold(10000, 10, 30) == 0, "held there: no second raise");
	move(500, 10, 30, 90, 0);
	hold(3000, 90, 0);
	check(move(800, 90, 0, 0, 45) + hold(500, 0, 45) == 1, "a slower one, tilted 45 degrees: again");

	start(0, -20);
	check(move(400, 0, -20, 0, 40) + hold(500, 0, 40) == 1, "hand on a keyboard, then turned to look");

	raise_reset();
	check(walk(10) == 0, "walking, the arm swinging: no");
	check(move(500, 60, 80, 5, 35) + hold(500, 5, 35) == 1, "and a look while walking: one raise");
}

int main(void)
{
	srand(1);
	check_looks();
	upside_down = 1;
	check_looks();
	upside_down = 0;

	raise_reset();
	check(hold(60000, 0, 0) == 0, "lying on a table: never");
	int knocks = 0;
	for (int i = 0; i < 20; ++i) {
		knocks += hold(980, 0, 0) + raise_add(1500, -1200, 2500);
	}
	check(knocks == 0, "knocks on the table: no");

	start(0, -20);
	int typing = 0;
	for (int i = 0; i < 60; ++i) {
		typing += move(300, 0, -20, 5, -8) + hold(200, 5, -8) + move(300, 5, -8, 0, -20) + hold(200, 0, -20);
	}
	check(typing == 0, "typing, the wrist moving a little: no");

	start(90, 0);
	check(move(300, 90, 0, 10, 30) + hold(60, 10, 30) + move(300, 10, 30, 90, 0) + hold(1000, 90, 0) == 0,
	      "a turn that isn't held: no");

	start(0, 30);
	check(move(400, 0, 30, 90, 0) + hold(3000, 90, 0) == 0, "the arm dropped: no");

	start(0, 0);
	check(move(20000, 0, 0, 50, 0) == 0, "leaning over slowly: no");

	raise_reset();
	int wild = 0;
	for (int i = 0; i < 5000; ++i) {
		wild += raise_add((s16)(rand() % 8000 - 4000), (s16)(rand() % 8000 - 4000), (s16)(rand() % 8000 - 4000));
	}
	check(wild == 0, "shaken hard: no, and nothing overflows");

	if (failures) {
		printf("test_raise: %d failed\n", failures);
		return 1;
	}
	printf("test_raise: all passed\n");
	return 0;
}
