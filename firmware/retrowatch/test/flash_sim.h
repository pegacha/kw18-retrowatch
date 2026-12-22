// A simulated flash for the host tests of what keeps records (records.h):
// erased to 0xFF, and programming only clears bits, as on the real chip. A
// program across a page or an erase off a sector's start stops the test: the
// chip would write somewhere else.
#pragma once

#include "tl_common.h"

#define FLASH_SIM_SIZE 0x80000

extern u8 flash_sim[FLASH_SIM_SIZE];
extern int flash_sim_writes;  // programs and erases so far

void flash_sim_erase_all(void);

// Cuts the power at the n-th program or erase from now: it's left half done
// and nothing after it is written, until flash_sim_power_on().
void flash_sim_cut_at(int n);
void flash_sim_power_on(void);

// Programs that touch this address do nothing (-1 for none): a worn cell.
extern long flash_sim_stuck_at;
