// The battery level, measured as the stock firmware 2806 measures it: the
// voltage on PB1 through the ADC, smoothed, then the stock table to percent.
#pragma once

#include "tl_common.h"

// Takes the first reading. Call after the Bluetooth stack is set up: its
// start-up uses the ADC for a random seed.
void battery_init(void);

// Call often: reads again every BATTERY_EVERY_MS.
void battery_poll(void);

int battery_percent(void);

// Whether flash may be written for a keep, a go back or an update: not
// below 20%. The SDK's flash.c warns that writes at a low supply voltage can
// corrupt the flash; 20% is the owner's floor for updates.
int battery_allows_flash_writes(void);

// Whether settings, messages and history may be written to flash: above the
// lowest level of the stock table (0 %). Below it the watch switches off.
int battery_allows_saving(void);

// The smoothed voltage at the pin, in mV.
int battery_millivolts(void);

// Pure arithmetic, for tests: the stock table from mV at the pin to percent.
int battery_percent_from_mv(int millivolts);
