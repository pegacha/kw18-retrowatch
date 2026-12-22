// Host stand-in for the SDK's drivers.h: the pins, GPIO wake registers,
// system tick and the rest RetroWatch uses. The tests provide the functions.
#pragma once

#include "tl_common.h"

enum {
	GPIO_PA0 = 0x001, GPIO_PA1 = 0x002, GPIO_PA2 = 0x004, GPIO_PA5 = 0x020,
	GPIO_PB1 = 0x102, GPIO_PB2 = 0x104, GPIO_PB3 = 0x108, GPIO_PB5 = 0x120, GPIO_PB6 = 0x140, GPIO_PB7 = 0x180,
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

// For test_watch.c, which runs the whole firmware.
typedef int GPIO_PinTypeDef;
typedef int GPIO_PullTypeDef;
#define AS_GPIO              0
#define GPIO_PULL_DOWN_100K  3
#define CLOCK_SYS_CLOCK_1MS  16000
#define SYS_CLK_16M_Crystal  0
#define FLASH_READ_UID_CMD_GD_PUYA_ZB_TH 0
#define REG_ADDR8(address)   host_register(address)

#define gpio_set_func(pin, function)
#define gpio_set_output_en(pin, on)
#define gpio_set_input_en(pin, on)
#define gpio_setup_up_down_resistor(pin, pull)
void gpio_write(int pin, int level);
u8 host_register(u32 address);

void sleep_us(u32 us);
void start_reboot(void);
void cpu_wakeup_init(void);
void clock_init(int clock);
void irq_enable(void);
void adc_init(void);
void adc_base_init(int pin);
int adc_set_sample_and_get_result(void);
u32 flash_read_mid(void);
void flash_read_uid(u8 command, u8 *out);

// For common/watchdog_ctl.h, which the code in common finds before the
// stand-in here.
#define WATCHDOG_TIMEOUT_COEFF   18
#define FLD_TMR_WD_CAPT          0x7FFE00
#define FLD_TMR_WD_EN            0x800000
#define FLD_TMR_STA_WD           0x08
#define MASK_VAL(mask, value)    (((value) << 9) & (mask))
__attribute__((weak)) u32 reg_tmr_ctrl;
__attribute__((weak)) u8 reg_tmr_sta;
