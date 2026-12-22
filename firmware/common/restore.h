// Decides which firmware image the boot ROM starts.
//
// An update marks the new image valid and zeroes the boot flag of the image
// that took it (the "previous" image: the stock firmware, or an earlier image
// of ours). Run once at start-up, before Bluetooth, restore_stock_firmware()
// makes the previous image valid again and then marks this image invalid, so
// a new image runs on trial: any restart goes back to the previous one. See
// firmware/dumper/README.md for the full reasoning.
//
// RetroWatch can then be kept (restore_keep()): it becomes the image that
// boots, and the previous one is only set aside, so restore_go_back() can
// bring it back. To take an update itself, a kept image gives up the previous
// image's bank (restore_release_previous()); see firmware/retrowatch/README.md.
#pragma once

#include "tl_common.h"

enum restore_state {
	RESTORE_RUNNING = 1,
	RESTORE_DONE = 2,     // stock image valid, dumper marked invalid
	RESTORE_FAILED = 3,   // see restore_report_t.error; the dumper keeps running
	RESTORE_KEPT = 4,     // this image was kept: it boots, nothing was restored
};

enum restore_error {
	RESTORE_OK = 0,
	RESTORE_ERR_OWN_BANK_NOT_FOUND,     // can't tell which bank this dumper runs from
	RESTORE_ERR_BANK_REGISTER_MISMATCH, // the boot register disagrees with the search
	RESTORE_ERR_BACKUP_AREA_MISPLACED,  // the backup area isn't where the build put it
	RESTORE_ERR_FLASH_PROTECTED,        // the flash status register blocks writes
	RESTORE_ERR_STOCK_NOT_FOUND,        // no image with a zeroed boot flag in the other bank
	RESTORE_ERR_STOCK_AMBIGUOUS,        // more than one candidate image (up to RetroWatch 32)
	RESTORE_ERR_STOCK_HEADER_UNEXPECTED, // the stock image's header looks wrong
	RESTORE_ERR_BACKUP_NOT_ERASED,      // the backup area couldn't be cleared
	RESTORE_ERR_BACKUP_COPY_MISMATCH,   // the backup copy didn't read back the same
	RESTORE_ERR_BACKUP_HEADER_INVALID,  // a saved backup points somewhere impossible
	RESTORE_ERR_STOCK_ERASE_FAILED,     // the stock sector didn't erase
	RESTORE_ERR_STOCK_PROGRAM_FAILED,   // the stock sector didn't read back right
	RESTORE_ERR_STOCK_FLAG_FAILED,      // the stock boot flag didn't stick
	RESTORE_ERR_OWN_FLAG_FAILED,        // the dumper's own boot flag didn't clear
	RESTORE_ERR_NOT_ON_TRIAL,           // keep: only after a finished restore
	RESTORE_ERR_NO_PREVIOUS_COPY,       // go back: no saved copy of the previous image
	RESTORE_ERR_OWN_SECTOR_FAILED,      // keep: this image's first sector didn't rewrite
	RESTORE_ERR_NOT_KEPT,               // release: only a kept or a stuck image gives up the other bank
	RESTORE_ERR_RELEASE_FAILED,         // release: a write didn't stick
	RESTORE_ERR_BATTERY_LOW,            // keep, go back, update: the battery is too low to write flash
};

// What happened, for the status command. Sent as-is over Bluetooth, so the
// layout is fixed: little-endian, 24 bytes.
typedef struct {
	u8  state;       // enum restore_state
	u8  error;       // enum restore_error
	u8  resumed;     // 1 if an earlier, interrupted run's backup was reused
	u8  banks_known; // 1 once own_bank and stock_bank are both certain
	u32 own_bank;    // flash address this dumper was booted from
	u32 stock_bank;  // flash address of the stock image
	u32 stock_size;  // the stock image's size field, from its header
	u32 backup_crc;  // CRC-32 of the saved copy of the stock first sector
	u32 backup_addr; // flash address of that copy
} restore_report_t;

void restore_stock_firmware(restore_report_t *report);

// Whether a saved copy of the previous image's first sector exists, so
// restore_go_back() can work.
int restore_can_go_back(const restore_report_t *report);

// Makes this image the one that boots from now on, after a finished restore
// (RESTORE_DONE): its own boot flag is made valid again and the previous
// image's is zeroed. The saved copy stays, for restore_go_back().
// Returns RESTORE_OK or an enum restore_error.
int restore_keep(restore_report_t *report);

// Makes the previous image boot again; the caller then restarts the watch.
int restore_go_back(restore_report_t *report);

// For an update into the previous image's bank: forgets the saved copy and
// makes sure the previous image can't boot. Only for a kept image, or one
// whose restore failed and that still boots by itself (the rescue).
int restore_release_previous(restore_report_t *report);

// Erases one sector of a released bank, checked. Returns 1 on success.
int restore_erase_released(u32 address);

// CRC-32 as zlib computes it, over flash read through the SPI interface.
u32 restore_flash_crc(u32 address, u32 length);

// Reads flash through the SPI interface (physical addresses, not the remapped
// view the CPU runs from). Used by the dump service too.
void restore_read_flash(u32 address, u32 length, u8 *buffer);
