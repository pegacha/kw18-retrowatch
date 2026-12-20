// A simulated flash for the host tests. See flash_sim.h.

#include "flash_sim.h"

#include "records.h"

u8 flash_sim[FLASH_SIM_SIZE];
int flash_sim_writes;

void flash_sim_erase_all(void)
{
	memset(flash_sim, 0xFF, sizeof flash_sim);
	flash_sim_writes = 0;
}

void records_flash_read(u32 address, u32 length, u8 *out)
{
	memcpy(out, flash_sim + address, length);
}

void records_flash_program(u32 address, u32 length, u8 *data)
{
	for (u32 i = 0; i < length; ++i) {
		flash_sim[address + i] &= data[i];
	}
	++flash_sim_writes;
}

void records_flash_erase(u32 address)
{
	memset(flash_sim + address, 0xFF, RECORDS_SECTOR_SIZE);
	++flash_sim_writes;
}
