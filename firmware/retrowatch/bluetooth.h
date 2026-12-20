// The Bluetooth side: the watch's command channel (service 0x56FF: commands
// on 0x33F3, replies as notifications on 0x33F4), as the stock firmware has
// it, plus the Telink update service behind common/update_gate.h.
#pragma once

#include "tl_common.h"

#define BLUETOOTH_PACKET_SIZE 20

// Called with each command the phone writes.
typedef void (*bluetooth_command_fn)(const u8 *data, int length);

// Called when the phone connects (1) or goes (0).
typedef void (*bluetooth_link_fn)(int connected);

// mac as the SDK wants it: mac[0] is the address's last byte.
void bluetooth_init(const u8 mac[6], bluetooth_command_fn on_command, bluetooth_link_fn on_link);

// Sends a 20-byte packet on the reply channel; returns 1 if it was queued.
int bluetooth_send(const u8 *packet);

int bluetooth_connected(void);

// 1 once the phone has switched on the reply channel's notifications:
// packets sent before that are lost.
int bluetooth_replies_on(void);

// The value of the standard battery level characteristic (0x2A19).
void bluetooth_set_battery_level(int percent);

// The name it advertises: printable ASCII, up to 13 characters as the
// stock firmware (opcode 0x2C). KW18 until set. Returns 0 and keeps the old
// one for anything else.
#define BLUETOOTH_NAME_MAX 13
int bluetooth_set_name(const u8 *name, int length);
int bluetooth_name(u8 *out);

// Off: no advertising, and the link, if any, ended; for the watch switched
// off. On: advertising again.
void bluetooth_set_radio(int on);
