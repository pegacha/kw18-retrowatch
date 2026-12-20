// Today's steps. See activity.h.

#include "activity.h"

#include "accel.h"
#include "drivers.h"
#include "pedometer.h"
#include "raise.h"

// The FIFO holds 32 samples, 0.64 s at 50 a second: read well before it's full.
#define READ_EVERY_MS 400  // the FIFO holds 640 ms; the sleeping chip wakes for each read
#define READ_CHUNK 8

static u32 steps;
static u32 movement;
static int last_size = -1;
static u32 last_read;
static int raised;
static accel_sample_t latest;

void activity_init(void)
{
	pedometer_reset();
	raise_reset();
	accel_init();
	last_read = clock_time();
}

static int magnitude(int value)
{
	return value < 0 ? -value : value;
}

static void count_movement(const accel_sample_t *sample)
{
	int size = magnitude(sample->x) + magnitude(sample->y) + magnitude(sample->z);
	if (last_size >= 0 && magnitude(size - last_size) > ACTIVITY_MOVEMENT_MG) {
		++movement;
	}
	last_size = size;
}

void activity_poll(void)
{
	if (!clock_time_exceed(last_read, READ_EVERY_MS * 1000)) {
		return;
	}
	last_read = clock_time();

	// A few samples at a time, as the stack is small; at most a full FIFO,
	// so a chip that always says it has more can't keep the loop going.
	accel_sample_t samples[READ_CHUNK];
	for (int read = 0; read < ACCEL_FIFO; read += READ_CHUNK) {
		int count = accel_read(samples, READ_CHUNK);
		for (int i = 0; i < count; ++i) {
			steps += pedometer_add(samples[i].x, samples[i].y, samples[i].z);
			raised |= raise_add(samples[i].x, samples[i].y, samples[i].z);
			count_movement(&samples[i]);
		}
		if (count > 0) {
			latest = samples[count - 1];
		}
		if (count < READ_CHUNK) {
			break;
		}
	}
}

u32 activity_next_read(void)
{
	return last_read + READ_EVERY_MS * 1000 * sys_tick_per_us;
}

int activity_take_raise(void)
{
	int was = raised;
	raised = 0;
	return was;
}

void activity_latest_sample(s16 out[3])
{
	out[0] = latest.x;
	out[1] = latest.y;
	out[2] = latest.z;
}

u32 activity_steps_total(void)
{
	return steps;
}

u32 activity_movement_total(void)
{
	return movement;
}

int activity_sensor_working(void)
{
	return accel_working();
}
