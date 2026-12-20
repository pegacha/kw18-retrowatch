// The accelerometer (accel.h), read a few times a second into the step
// counter (pedometer.h), raise to wake (raise.h) and a movement count for
// sleep. Both counts run from start-up; history.h sorts them into days.
#pragma once

#include "tl_common.h"

void activity_init(void);

// Call on every main-loop pass.
void activity_poll(void);

// Steps since start-up.
u32 activity_steps_total(void);

// Samples since start-up whose size (|x| + |y| + |z|) changed by more than
// ACTIVITY_MOVEMENT_MG from the one before: 50 a second at most.
#define ACTIVITY_MOVEMENT_MG 60
u32 activity_movement_total(void);

// 1 once after the wrist was raised to look (raise.h), whatever the settings.
int activity_take_raise(void);

// The latest accelerometer sample, x, y and z in milli-g.
void activity_latest_sample(s16 out[3]);

// The system tick at which the next accelerometer read is due.
u32 activity_next_read(void);

// 1 if the accelerometer answered and is counting.
int activity_sensor_working(void);
