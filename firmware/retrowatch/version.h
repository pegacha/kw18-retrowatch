// RetroWatch's firmware version, reported in the device-info reply (opcode
// 0x0C). The app treats anything below 100 as one of our images, which
// answer its maintenance commands; the stock firmware is in the thousands.
#pragma once

#define FIRMWARE_VERSION 32
