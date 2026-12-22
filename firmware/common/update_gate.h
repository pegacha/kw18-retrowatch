// Whether this image may take a firmware update, and where it goes.
//
// Two ways in:
//   - Rescue: an image of ours starts by making the previous firmware
//     bootable again (restore.h). Only when that failed and the previous
//     image can't boot does the gate open by itself, aimed at that image's
//     bank, so the watch can be given a working firmware again. That bank
//     must be blank: from RetroWatch 33 update_gate_prepare() erases it. See
//     firmware/dumper/README.md, "Updates while stuck".
//   - RetroWatch's own update path: once RetroWatch is kept, the app asks for
//     an update (update_gate_prepare()). The other bank is released and
//     erased a sector at a time between Bluetooth events, then the gate opens
//     for the Telink update, aimed at that bank. See
//     firmware/retrowatch/README.md, "Updates".
#pragma once

#include "restore.h"

enum update_gate_state {
	GATE_CLOSED = 0,
	GATE_OPEN = 1,       // the Telink update characteristic takes writes
	GATE_PREPARING = 2,  // erasing the other bank
	GATE_FAILED = 3,     // the erase didn't take; the watch carries on as it was
};

// Decides once, at start-up, after restore_stock_firmware().
void update_gate_init(restore_report_t *report);

int update_gate_allowed(void);

// RetroWatch's own update path, and the rescue's. Starts preparing the other bank (once) and
// returns RESTORE_OK, or why it can't (an enum restore_error).
int update_gate_prepare(void);

enum update_gate_state update_gate_state(void);

// Sectors of the other bank erased so far, and how many there are.
int update_gate_sectors_done(void);
int update_gate_sector_count(void);

// Gives up a prepared update no packet came for; another can be prepared. A
// rescue's gate stays open.
void update_gate_close(void);

// Call on every main-loop pass: erases the next sector when it's time.
void update_gate_poll(void);

// The write callback of the Telink update characteristic.
int on_ota_write(void *p);
