// The heart-rate sensor. See heart.h.

#include "heart.h"

#include "drivers.h"
#include "heart_rate.h"
#include "history.h"
#include "i2c_bus.h"

#define CHIP_ID       0x73
#define REG_START     0x00   // 13 measures, 00 stops
#define REG_ID        0x0F
#define REG_SAMPLE    0x20
#define REG_STATUS    0x30   // bit 0: a sample is ready
#define REG_COUNT     0x3D   // samples waiting, at most 100
#define REG_POWER     0x7F   // 01 after stopping

#define START_MEASURING 0x13
#define MAX_COUNT       100

#define READ_AT_ONCE 15   // samples a pass, as the stock firmware reads them

static int present;
static int running;
static int measuring;
static u32 measure_started;
static int last_bpm;

// The stock probe (0x17E18), in order; registers 00-03 must read back.
static const u8 kProbe[][2] = {
	{0x00, 0x00}, {0x01, 0xF0}, {0x02, 0x00}, {0x03, 0x03}, {0x15, 0xF0},
	{0x16, 0x1F}, {0x31, 0x03}, {0x07, 0x42}, {0x08, 0x02}, {0x09, 0x02},
	{0x1A, 0x02}, {0x3A, 0x00}, {0x00, START_MEASURING},
};
static const u8 kProbeReadBack[] = {START_MEASURING, 0xF0, 0x00, 0x03};

// The stock measuring set-up (0x17BC6), in order. Where it uses values its
// calibration found, these are the values it starts from: 01 as the probe
// sets it; 08-0A the low 6 bits of its LED drive 0x46; 0B-0E the
// start-up's -800 and -400 (0x1766C). Three differ, as tried on the wrist
// (2026-12-18): the LED (07) at full drive, the sample period (05 06) its
// calibration's 01D8, and the FIFO (3A) on, so no sample is lost.
static const u8 kStart[][2] = {
	{0x00, 0x00}, {0x01, 0xF0}, {0x03, 0x03}, {0x07, 0x7F}, {0x08, 0x06},
	{0x09, 0x06}, {0x0A, 0x06}, {0x05, 0x01}, {0x06, 0xD8}, {0x16, 0x0F},
	{0x0B, 0xFC}, {0x0C, 0xE0}, {0x0D, 0xFE}, {0x0E, 0x70}, {0x1A, 0x02},
	{0x32, 0x00}, {0x3A, 0x01}, {0x00, START_MEASURING},
};

// The stock stop (0x17CD4).
static const u8 kStop[][2] = {
	{0x00, 0x00}, {0x01, 0x00}, {0x3A, 0x00}, {REG_POWER, 0x01},
};

static int write_all(const u8 (*table)[2], int count)
{
	for (int i = 0; i < count; ++i) {
		if (!i2c_write(I2C_HEART, table[i][0], table[i][1])) {
			return 0;
		}
	}
	return 1;
}

int heart_init(void)
{
	u8 back[sizeof kProbeReadBack];
	u8 id = 0;
	present = write_all(kProbe, sizeof kProbe / sizeof kProbe[0])
		&& i2c_read(I2C_HEART, 0x00, back, sizeof back)
		&& memcmp(back, kProbeReadBack, sizeof back) == 0
		&& i2c_read(I2C_HEART, REG_ID, &id, 1)
		&& id == CHIP_ID;
	heart_stop();
	return present;
}

int heart_present(void)
{
	return present;
}

void heart_start(void)
{
	if (present) {
		running = write_all(kStart, sizeof kStart / sizeof kStart[0]);
	}
}

void heart_stop(void)
{
	running = 0;
	measuring = 0;
	write_all(kStop, sizeof kStop / sizeof kStop[0]);
}

int heart_running(void)
{
	return running;
}

// From the FIFO when it holds samples; else one sample if the status says
// one is ready (the measuring set-up leaves the FIFO off, 3A = 00).
int heart_read(u8 *out, int max)
{
	if (!running || max <= 0) {
		return 0;
	}
	u8 count = 0;
	if (!i2c_read(I2C_HEART, REG_COUNT, &count, 1)) {
		return 0;
	}
	if (count > MAX_COUNT) {
		count = MAX_COUNT;
	}
	if (count == 0) {
		u8 status = 0;
		if (!i2c_read(I2C_HEART, REG_STATUS, &status, 1) || !(status & 1)) {
			return 0;
		}
		count = 1;
	}
	int taken = 0;
	while (taken < count && taken < max) {
		if (!i2c_read(I2C_HEART, REG_SAMPLE, out + taken * HEART_SAMPLE_SIZE, HEART_SAMPLE_SIZE)) {
			break;
		}
		++taken;
	}
	return taken;
}

void heart_measure_start(void)
{
	if (!present || measuring) {
		return;
	}
	heart_rate_start();
	last_bpm = 0;
	heart_start();
	measuring = running;
	measure_started = clock_time();
}

int heart_measuring(void)
{
	return measuring;
}

int heart_measure_seconds_left(void)
{
	if (!measuring) {
		return 0;
	}
	u32 elapsed_ms = (clock_time() - measure_started) / (1000 * sys_tick_per_us);
	return elapsed_ms >= HEART_MEASURE_MS ? 0 : (HEART_MEASURE_MS - elapsed_ms + 999) / 1000;
}

int heart_last_bpm(void)
{
	return last_bpm;
}

void heart_poll(void)
{
	if (!measuring) {
		return;
	}
	u8 samples[READ_AT_ONCE * HEART_SAMPLE_SIZE];
	int count = heart_read(samples, READ_AT_ONCE);
	for (int i = 0; i < count; ++i) {
		const u8 *s = samples + i * HEART_SAMPLE_SIZE;
		heart_rate_add((s16)(s[0] << 8 | s[1]));
	}
	if (clock_time_exceed(measure_started, HEART_MEASURE_MS * 1000)) {
		u32 elapsed_ms = (clock_time() - measure_started) / (1000 * sys_tick_per_us);
		last_bpm = heart_rate_bpm(elapsed_ms);
		history_note_heart_rate(last_bpm);
		measuring = 0;
		heart_stop();
	}
}

int heart_write_register(u8 reg, u8 value)
{
	return present && i2c_write(I2C_HEART, reg, value);
}

int heart_read_registers(u8 reg, u8 *out, int length)
{
	return present && i2c_read(I2C_HEART, reg, out, length);
}
