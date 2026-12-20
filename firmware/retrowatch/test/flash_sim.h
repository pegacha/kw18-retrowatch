// A simulated flash for the host tests of what keeps records (records.h):
// erased to 0xFF, and programming only clears bits, as on the real chip.
#pragma once

#include "tl_common.h"

#define FLASH_SIM_SIZE 0x80000

extern u8 flash_sim[FLASH_SIM_SIZE];
extern int flash_sim_writes;  // programs and erases so far

void flash_sim_erase_all(void);
