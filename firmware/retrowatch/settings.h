// The app's settings, kept across restarts. Every setting arrives as a
// stock command packet (alarms, reminders, the screen-on time, the face's
// colours, the profile, the watch's name...). The newest packet of each kind
// is kept in flash (records.h), all of them in one record, and replayed
// through the command handler at start-up, as if the app had just sent
// them. A packet the same as the one kept writes nothing, so the app sending
// everything again on each connection doesn't wear the flash.
#pragma once

#include "tl_common.h"

#define SETTINGS_FIRST_SECTOR 0x78000
#define SETTINGS_SECTORS      2

void settings_init(void);

// Hands each kept packet to `apply`, oldest kind first.
void settings_replay(void (*apply)(const u8 *packet, int length));

// Call with every command packet after it was handled: keeps it if it's a
// setting that changed. Nothing is written while `settings_replay` runs.
void settings_remember(const u8 *packet, int length);

#define SETTINGS_MAX_PACKET 20

// The kept packet that sets `opcode` (and, for alarms and their labels,
// `slot`), copied into `packet` with zeros after it. Returns its length with
// those, 0 if there is none.
int settings_find(u8 opcode, int slot, u8 packet[SETTINGS_MAX_PACKET]);

// Forgets every setting (the app's "clear data").
int settings_clear(void);
