// A simulated flash for the host tests. See flash_sim.h.

#include "flash_sim.h"

#include <stdio.h>
#include <stdlib.h>

#include "records.h"

#define PAGE 256

u8 flash_sim[FLASH_SIM_SIZE];
int flash_sim_writes;
long flash_sim_stuck_at = -1;

static int until_cut;  // operations left before the power goes, 0 for no cut
static int power_off;
static unsigned random_state = 2025;

static unsigned next_random(void)
{
	random_state = random_state * 1103515245 + 12345;
	return random_state >> 8;
}

void flash_sim_erase_all(void)
{
	memset(flash_sim, 0xFF, sizeof flash_sim);
	flash_sim_writes = 0;
	flash_sim_stuck_at = -1;
	flash_sim_power_on();
}

void flash_sim_cut_at(int n)
{
	until_cut = n;
}

void flash_sim_power_on(void)
{
	until_cut = 0;
	power_off = 0;
}

// Counts an operation; 1 if it's the one the power goes in.
static int cut_now(void)
{
	++flash_sim_writes;
	if (until_cut > 0 && --until_cut == 0) {
		power_off = 1;
		return 1;
	}
	return 0;
}

static void check_range(u32 address, u32 length, const char *what)
{
	if (address >= FLASH_SIM_SIZE || length > FLASH_SIM_SIZE - address) {
		printf("FAIL: a %s past the end of flash, at %X\n", what, (unsigned)address);
		exit(1);
	}
}

void records_flash_read(u32 address, u32 length, u8 *out)
{
	check_range(address, length, "read");
	memcpy(out, flash_sim + address, length);
}

void records_flash_program(u32 address, u32 length, u8 *data)
{
	check_range(address, length, "program");
	if (address % PAGE + length > PAGE) {
		printf("FAIL: a program across a page, at %X\n", (unsigned)address);
		exit(1);
	}
	if (power_off) {
		return;
	}
	int cut = cut_now();
	for (u32 i = 0; i < length; ++i) {
		u8 undone = cut ? next_random() : 0;
		if ((long)(address + i) != flash_sim_stuck_at) {
			flash_sim[address + i] &= data[i] | undone;
		}
	}
}

void records_flash_erase(u32 address)
{
	check_range(address, RECORDS_SECTOR_SIZE, "erase");
	if (address % RECORDS_SECTOR_SIZE != 0) {
		printf("FAIL: an erase off a sector's start, at %X\n", (unsigned)address);
		exit(1);
	}
	if (power_off) {
		return;
	}
	int cut = cut_now();
	for (u32 i = 0; i < RECORDS_SECTOR_SIZE; ++i) {
		if (!cut || (next_random() & 1)) {
			flash_sim[address + i] = 0xFF;
		}
	}
}
