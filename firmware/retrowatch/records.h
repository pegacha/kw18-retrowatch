// Records kept in flash: settings, messages and history (settings.h,
// messages.h, history.h), each in its own ring of 4 KB sectors inside the
// data area, 0x78000 to 0x7FFFF. The stock firmware kept its own settings and
// logs there; RetroWatch has replaced it for good, so the area is ours.
//
// A ring holds fixed-size records, oldest to newest. Each starts with a
// header: the ring's magic, a sequence number and its complement. A new
// record is written body first and header last, so one cut short by a power
// loss has no valid header and is skipped. When the next record would start
// a sector, that sector is erased first: it holds the oldest records, and
// the other sectors keep the newer ones.
//
// The SDK's flash driver reads write data while the flash takes the
// command, so data written from flash comes back as garbage; records_write()
// copies everything through a buffer in RAM first.
#pragma once

#include "tl_common.h"

#define RECORDS_AREA_START  0x78000
#define RECORDS_AREA_END    0x80000
#define RECORDS_SECTOR_SIZE 0x1000
#define RECORDS_HEADER_SIZE 12

typedef struct {
	u32 magic;        // tells this ring's records from anything else
	u32 first;        // the first sector's address
	u16 record_size;  // a power of two from 256 to 4096
	u8 sectors;       // at least 2
	// Found by records_open() and kept up to date:
	u32 newest;       // address of the newest record, 0 if there is none
	u32 newest_sequence;
} record_ring_t;

// Asked before anything is written or erased; nothing is if it says 0 (the
// battery is too low: the SDK's flash.c warns that writes at a low supply
// voltage can corrupt the flash). Everything may be written until it's set.
void records_set_write_check(int (*allowed)(void));

// Finds the newest record.
void records_open(record_ring_t *ring);

// Picks the place for a new record and erases its sector if it starts one.
// Returns its address, 0 if the flash couldn't be erased.
u32 records_begin(record_ring_t *ring);

// Writes `length` bytes at `offset` into the body of the record at
// `record` (after the header). The bytes there must still be erased, or
// nothing is written; a committed record may be added to this way. Returns 1
// if they read back.
int records_write(u32 record, u32 offset, const void *data, u32 length);

// Writes the header of a record begun with records_begin(): it becomes the
// newest. Returns 1 if it read back.
int records_commit(record_ring_t *ring, u32 record);

// Reads `length` bytes of a record's body from `offset`.
void records_read(u32 record, u32 offset, void *out, u32 length);

// The record before `record`, 0 if there is none.
u32 records_older(const record_ring_t *ring, u32 record);

// Erases the whole ring.
int records_clear(record_ring_t *ring);

// The flash operations records.c uses: the SDK's on the watch, a simulated
// flash in the host tests.
void records_flash_read(u32 address, u32 length, u8 *out);
void records_flash_program(u32 address, u32 length, u8 *data);
void records_flash_erase(u32 address);
