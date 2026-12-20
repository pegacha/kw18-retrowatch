// Host stand-in for the SDK's drivers.h: the pins, GPIO wake registers and
// system tick that power.c uses. test_power.c provides the functions.
#pragma once

#include "tl_common.h"

enum {
	GPIO_PA0 = 0x001, GPIO_PA1 = 0x002, GPIO_PA2 = 0x004, GPIO_PA5 = 0x020,
	GPIO_PB1 = 0x102, GPIO_PB2 = 0x104, GPIO_PB6 = 0x140, GPIO_PB7 = 0x180,
	GPIO_PC2 = 0x204, GPIO_PC3 = 0x208, GPIO_PC5 = 0x220, GPIO_PC6 = 0x240, GPIO_PC7 = 0x280,
};

#define sys_tick_per_us 16

// The GPIO registers from 0x580, one block of 8 per port.
extern u8 test_gpio_registers[24];
#define reg_gpio_pol(i)            test_gpio_registers[4 + ((i) >> 8) * 8]
#define reg_gpio_irq_wakeup_en(i)  test_gpio_registers[7 + ((i) >> 8) * 8]
extern u8 reg_gpio_wakeup_and_irq_en;
#define FLD_GPIO_CORE_WAKEUP_EN 0x04

u32 clock_time(void);
int clock_time_exceed(u32 ref, u32 us);
int gpio_read(int pin);
void gpio_set_wakeup(int pin, unsigned int pol, int en);
int cpu_sleep_wakeup(int mode, int sources, u32 wakeup_tick);
