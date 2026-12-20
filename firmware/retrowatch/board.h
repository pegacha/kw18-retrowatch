// The KW18's pins, as the stock firmware 2806 drives them (display) and the
// dumper's pin probes found them (inputs). See the Hardware note.
#pragma once

#include "drivers.h"

// Display: a 128 x 160 TFT on the chip's SPI master.
#define PIN_LCD_RESET      GPIO_PA0   // held high: the stock firmware's display set-up (2806, 0x5BE8) drives it high first; most likely the panel's reset, active low
#define PIN_LCD_CS         GPIO_PA1   // low during a transfer
#define PIN_LCD_DC         GPIO_PC6   // low = command, high = data
#define PIN_LCD_BACKLIGHT  GPIO_PA2   // high = on
#define PIN_LCD_MOSI       GPIO_PC3
#define PIN_LCD_CLOCK      GPIO_PC5

// Inputs.
#define PIN_BUTTON         GPIO_PC7   // low while pressed. Also the SWS debug pin, so it's only read, never set up (sleep sets only its wake bits)
#define PIN_TOUCH          GPIO_PC2   // high while touched
#define PIN_CHARGER        GPIO_PB2   // high while on the charger (seen on RetroWatch 31, 2026-12-20)

// Sensors, as the stock firmware 2806 uses them (see the "Stock Watch Faces"
// and Hardware notes).
#define PIN_MOTOR          GPIO_PA5   // the vibration motor: high = on
#define PIN_BATTERY        GPIO_PB1   // battery voltage, read by the ADC against ground
#define PIN_ACCEL_SCL      GPIO_PB6   // the accelerometer's I2C bus (the SDK's pin group M_B6B7)
#define PIN_ACCEL_SDA      GPIO_PB7
