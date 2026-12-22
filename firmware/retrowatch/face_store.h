// The face the app sent (face.h), kept in flash. There are two slots, in
// what were the stock firmware's pictures (0x3C000-0x73FFF; nothing else
// reads them now). A new face goes into the slot not in use and takes over
// only once all of it has arrived and checked out, so a transfer cut short
// leaves the face before it. Each slot starts with a header, written last:
// a magic, a generation number (the higher wins), the face's size and the
// generation's complement. Without a good slot the built-in face is drawn.
//
// A new face's magic is marked as not drawn yet until the watch has drawn it
// once: if that restarts the watch, the face is left out from then on.
//
// The transfer, from the app's commands (commands.c):
//   face_store_begin   the face's size; the slot is then erased a sector at a
//                      time by face_store_poll, so the link keeps going
//   face_store_write   the face's bytes, in order
//   face_store_finish  checks the face, writes the slot's header, shows it
#pragma once

#include "tl_common.h"

#define FACE_SLOT_A        0x3C000
#define FACE_SLOT_B        0x58000
#define FACE_SLOT_SIZE     0x1C000
#define FACE_SLOT_HEADER   16

enum face_store_error {
	FACE_STORE_OK = 0,
	FACE_STORE_BAD_SIZE,      // 0 or more than a slot holds
	FACE_STORE_BATTERY_LOW,   // below 20 %, as for updates
	FACE_STORE_FLASH,         // a sector didn't erase, or bytes didn't read back
	FACE_STORE_OUT_OF_ORDER,  // not the next bytes, or no transfer under way
	FACE_STORE_INCOMPLETE,    // finished before every byte came
	FACE_STORE_BAD_FACE,      // the face didn't check out (face.h); add its face_error
};

// Asked before a transfer starts: none below 20 % battery, as for updates.
void face_store_set_write_check(int (*allowed)(void));

// Loads the newest stored face that checks out. Returns 1 if there was one;
// otherwise the face drawn before stays.
int face_store_load(void);

// 1 while a stored face is drawn.
int face_store_in_use(void);

int face_store_begin(u32 size);

// Call on every main-loop pass: erases the next sector of a transfer.
void face_store_poll(void);

// Sectors erased so far and needed, for the app's progress; erasing is done
// when they're equal.
void face_store_progress(u32 *erased, u32 *needed);

// Writes the bytes from `offset`, which must be where the last write ended;
// anything past the face's size is left out. Returns a face_store_error.
int face_store_write(u32 offset, const u8 *data, u32 length);

// The next offset expected.
u32 face_store_received(void);

// Returns FACE_STORE_OK once the face is in use, or why not.
int face_store_finish(void);

// Call after the face was drawn: a new one is then kept across restarts.
void face_store_drawn(void);

// Back to the built-in face: the stored ones are marked unusable. Returns a
// face_store_error; with FACE_STORE_BATTERY_LOW nothing changed.
int face_store_forget(void);

// The flash operations, as records.h has them.
void records_flash_read(u32 address, u32 length, u8 *out);
void records_flash_program(u32 address, u32 length, u8 *data);
void records_flash_erase(u32 address);
