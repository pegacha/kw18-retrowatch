// The battery level. See battery.h.

#include "battery.h"

#include "board.h"
#include "drivers.h"

#define BATTERY_EVERY_MS 10000

// The stock table (2806, flash 0x1917C), in the ADC's raw counts: 100 % at
// or above the first, 0 % below the last, 10 % per step in between. The
// SDK gives millivolts, raw * 295 / 256, so the table is turned into those.
#define RAW_TO_MV(raw) ((raw) * 295 / 256)
static const u16 kLevels[] = {
	RAW_TO_MV(2250), RAW_TO_MV(2220), RAW_TO_MV(2190), RAW_TO_MV(2160), RAW_TO_MV(2130), RAW_TO_MV(2100),
	RAW_TO_MV(2070), RAW_TO_MV(2040), RAW_TO_MV(2010), RAW_TO_MV(1980), RAW_TO_MV(1950),
};
#define LEVEL_COUNT (sizeof kLevels / sizeof kLevels[0])

#define MIN_PERCENT_FOR_WRITES 20

static int millivolts;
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
	millivolts = read_pin();
	percent = battery_percent_from_mv(millivolts);
	last_reading = clock_time();
}

void battery_poll(void)
{
	if (!clock_time_exceed(last_reading, BATTERY_EVERY_MS * 1000)) {
		return;
	}
	last_reading = clock_time();
	// The stock filter: nine parts old, one part new.
	millivolts = (millivolts * 9 + read_pin()) / 10;
	percent = battery_percent_from_mv(millivolts);
}

int battery_percent(void)
{
	return percent;
}

int battery_millivolts(void)
{
	return millivolts;
}

int battery_allows_flash_writes(void)
{
	return percent >= MIN_PERCENT_FOR_WRITES;
}

int battery_allows_saving(void)
{
	return percent > 0;
}
