// Raise to wake: spots the wrist being turned to look at the watch, from
// the accelerometer samples the step counter already reads (50 a second).
//
// Two averages of the samples are compared: a quick one, where the watch
// points now, and a slow one, where it pointed over the last second or so.
// It's a raise when the watch has turned well away from where it was and is
// held still there with its screen facing up, tilted as much as people hold
// a watch. It doesn't matter where the wrist came from: an arm hanging or
// swinging, or a hand on a desk. Lying on a table never counts: nothing
// turns. Down counts as up while it isn't known which way up the chip is
// mounted (reply 72 shows the latest sample).
//
// No hardware here: test/test_raise.c drives it.
#pragma once

#include "tl_common.h"

#define RAISE_SAMPLE_MS  20    // 50 samples a second
#define RAISE_FACING_MG  550   // |z| over this: the screen faces up, tilted up to 56 degrees
#define RAISE_STILL_MG   250   // a sample this near the quick average is still
#define RAISE_HOLD_MS    160   // held still for this

void raise_reset(void);

// Feeds one sample, in milli-g. Returns 1 when it completes a raise.
int raise_add(s16 x, s16 y, s16 z);
