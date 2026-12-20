// The wearer. See profile.h.

#include "profile.h"

#define STRIDE_PER_1000_HEIGHT 415   // stride = 0.415 × height
#define KCAL_PER_KG_KM_X100    75    // 0.75 kcal per kg per km
#define MIN_HEIGHT_CM 60
#define MIN_WEIGHT_KG 20

static u8 height_cm = PROFILE_DEFAULT_HEIGHT_CM;
static u8 weight_kg = PROFILE_DEFAULT_WEIGHT_KG;
static u32 goal = PROFILE_DEFAULT_GOAL;

void profile_receive(const u8 *data, int length)
{
	if (length < 16) {
		return;
	}
	// The stock firmware keeps a height of at least 60 and a weight of at least 20.
	if (data[2] >= MIN_HEIGHT_CM) {
		height_cm = data[2];
	}
	if (data[3] >= MIN_WEIGHT_KG) {
		weight_kg = data[3];
	}
	u32 new_goal = (u32)data[13] << 16 | data[14] << 8 | data[15];
	if (new_goal > 0) {
		goal = new_goal;
	}
}

u32 profile_step_goal(void)
{
	return goal;
}

// The stride first, in millimetres (at most about 1 m), so a big day's sum
// stays well inside 32 bits.
u32 profile_distance_m(u32 steps)
{
	u32 stride_mm = height_cm * 10 * STRIDE_PER_1000_HEIGHT / 1000;
	return steps * stride_mm / 1000;
}

u32 profile_kcal(u32 steps)
{
	return profile_distance_m(steps) * weight_kg * KCAL_PER_KG_KM_X100 / 100000;
}
