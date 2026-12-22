// Raise to wake. See raise.h.

#include "raise.h"

#define HOLD_SAMPLES (RAISE_HOLD_MS / RAISE_SAMPLE_MS)

// The averages are kept in 1/16 mg, so 16 bits hold samples up to 2 g.
#define SCALE_SHIFT  4
#define LARGEST_MG   2000
#define QUICK_SHIFT  2     // follows within about 80 ms
#define SLOW_SHIFT   6     // within about 1.3 s

// The angle is worked out in steps of 8 mg, to stay within 32 bits.
#define ANGLE_SHIFT  (SCALE_SHIFT + 3)
#define LEAST_SQUARED (100 * 100)  // 0.8 g and 1.2 g: only gravity
#define MOST_SQUARED  (150 * 150)

static s16 quick[3];
static s16 slow[3];
static u8 started;
static u8 still_run;  // samples in a row near the quick average

void raise_reset(void)
{
	started = 0;
	still_run = 0;
}

static int magnitude(int value)
{
	return value < 0 ? -value : value;
}

static int clamp(int value)
{
	return value > LARGEST_MG ? LARGEST_MG : value < -LARGEST_MG ? -LARGEST_MG : value;
}

static int dot(const s16 *a, const s16 *b)
{
	int sum = 0;
	for (int i = 0; i < 3; ++i) {
		sum += (a[i] >> ANGLE_SHIFT) * (b[i] >> ANGLE_SHIFT);
	}
	return sum;
}

// The quick average points more than about 25 degrees away from the slow
// one: cos^2 of the angle between them under 13/16.
static int turned(void)
{
	int along = dot(quick, slow);
	if (along <= 0) {
		return 1;
	}
	u32 most = (u32)dot(quick, quick) * (u32)dot(slow, slow);
	return (u32)along * (u32)along < most / 16 * 13;
}

int raise_add(s16 x, s16 y, s16 z)
{
	int sample[3] = {clamp(x), clamp(y), clamp(z)};
	int off = 0;
	for (int i = 0; i < 3; ++i) {
		int value = sample[i] * (1 << SCALE_SHIFT);
		if (!started) {
			quick[i] = slow[i] = value;
		}
		off += magnitude(value - quick[i]) >> SCALE_SHIFT;
		quick[i] += (value - quick[i]) >> QUICK_SHIFT;
		slow[i] += (value - slow[i]) >> SLOW_SHIFT;
	}
	started = 1;

	if (off > RAISE_STILL_MG) {
		still_run = 0;
		return 0;
	}
	if (still_run < HOLD_SAMPLES) {
		++still_run;
	}
	int size = dot(quick, quick);
	if (still_run < HOLD_SAMPLES || size < LEAST_SQUARED || size > MOST_SQUARED
	    || magnitude(quick[2]) < RAISE_FACING_MG * (1 << SCALE_SHIFT) || !turned()) {
		return 0;
	}
	// Where it points now is where the next one starts from.
	for (int i = 0; i < 3; ++i) {
		slow[i] = quick[i];
	}
	return 1;
}
