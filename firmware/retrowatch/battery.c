// The battery level. See battery.h.

#include "battery.h"

#include "board.h"
#include "drivers.h"
#include "inputs.h"

#define BATTERY_EVERY_MS 10000

// 100 % at or above the first, 0 % below the last, 10 % per step in between,
// in the ADC's raw counts. The SDK gives millivolts, raw * 295 / 256, so the
// table is turned into those.
//
// The stock table (2806, flash 0x1917C) is a straight line from 2250 to 1950.
// This one keeps its last three steps and differs above them:
// - 2250 is only reached while the charger is still pushing. Once it stops,
//   a full battery settles at 2200 to 2215, which the stock table calls 85 %.
// - a Li-Po's voltage hardly moves in the middle of its charge, so the steps
//   there are closer together.
#define RAW_TO_MV(raw) ((raw) * 295 / 256)
static const u16 kLevels[] = {
	RAW_TO_MV(2200), RAW_TO_MV(2165), RAW_TO_MV(2126), RAW_TO_MV(2092), RAW_TO_MV(2066), RAW_TO_MV(2048),
	RAW_TO_MV(2034), RAW_TO_MV(2022), RAW_TO_MV(2010), RAW_TO_MV(1980), RAW_TO_MV(1950),
};
#define LEVEL_COUNT (sizeof kLevels / sizeof kLevels[0])

#define MIN_MV_FOR_WRITES RAW_TO_MV(2010)  // 20 %
#define MIN_MV_FOR_SAVING RAW_TO_MV(1950)  // 0 %

// A move against the way the battery is going, up off the charger or down
// on it, is the load changing unless it is at least this much.
#define WRONG_WAY_PERCENT 5

static int smoothed_x10;  // ten times the voltage, so the division below loses nothing
static int percent;
static u32 last_reading;

int battery_percent_from_mv(int mv)
{
	if (mv >= kLevels[0]) {
		return 100;
	}
	if (mv < kLevels[LEVEL_COUNT - 1]) {
		return 0;
	}
	unsigned i = 1;
	while (mv < kLevels[i]) {
		++i;
	}
	// Between kLevels[i] (100 - 10 i %) and the one above it.
	return 100 - 10 * i + 10 * (mv - kLevels[i]) / (kLevels[i - 1] - kLevels[i]);
}

static int read_pin(void)
{
	adc_init();
	adc_base_init(PIN_BATTERY);
	return adc_set_sample_and_get_result();
}

void battery_init(void)
{
	smoothed_x10 = read_pin() * 10;
	percent = battery_percent_from_mv(battery_millivolts());
	last_reading = clock_time();
}

void battery_poll(void)
{
	if (!clock_time_exceed(last_reading, BATTERY_EVERY_MS * 1000)) {
		return;
	}
	last_reading = clock_time();
	// The stock filter: nine parts old, one part new.
	smoothed_x10 += read_pin() - smoothed_x10 / 10;

	int measured = battery_percent_from_mv(battery_millivolts());
	int wrong_way = inputs_charging() ? percent - measured : measured - percent;
	if (wrong_way <= 0 || wrong_way >= WRONG_WAY_PERCENT) {
		percent = measured;
	}
}

int battery_percent(void)
{
	return percent;
}

int battery_millivolts(void)
{
	return smoothed_x10 / 10;
}

int battery_allows_flash_writes(void)
{
	return battery_millivolts() >= MIN_MV_FOR_WRITES;
}

int battery_allows_saving(void)
{
	return battery_millivolts() >= MIN_MV_FOR_SAVING;
}
