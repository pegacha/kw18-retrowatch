// The flash operations records.c uses, on the watch: the SDK's driver.

#include "records.h"

#include "drivers.h"
#include "watchdog_ctl.h"

void records_flash_read(u32 address, u32 length, u8 *out)
{
	flash_read_data(address, length, out);
}

void records_flash_program(u32 address, u32 length, u8 *data)
{
	flash_page_program(address, length, data);
}

// An erase holds the flash, and with it the code, for tens of milliseconds.
void records_flash_erase(u32 address)
{
	watchdog_feed();
	flash_erase_sector(address);
	watchdog_feed();
}
