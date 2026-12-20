// The wearer, as the app's profile packet (opcode 0x02) gives them: height,
// weight and step goal; and from those, how far and how much energy steps
// add up to.
//
// The stock firmware works distance out from a cadence table and the height,
// and calories from the distance and the weight (0xB190), but how often it
// runs that sum isn't traced, so the result can't be matched. These are the
// usual estimates instead: a walking step is 0.415 times the height, and
// walking uses about 0.75 kcal per kilogram per kilometre.
#pragma once

#include "tl_common.h"

#define PROFILE_DEFAULT_HEIGHT_CM 170
#define PROFILE_DEFAULT_WEIGHT_KG 65
#define PROFILE_DEFAULT_GOAL      8000

// `02 age height weight ... goal(13-15, big-endian) ...`
void profile_receive(const u8 *data, int length);

u32 profile_step_goal(void);

// Pure arithmetic, for any number of steps.
u32 profile_distance_m(u32 steps);
u32 profile_kcal(u32 steps);
