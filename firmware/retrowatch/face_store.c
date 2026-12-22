// The face the app sent, kept in flash. See face_store.h.

#include "face_store.h"

#include "drivers.h"
#include "face.h"

#define MAGIC          0x53465752  // "RWFS"
#define MAGIC_NEW      0xD3465752  // the same with one more bit set: not drawn yet
#define SECTOR         0x1000
#define PAGE           256
#define CHUNK          32
#define ERASE_EVERY_US 150000      // an erase holds the flash; spaced out, the link keeps going
#define WRITE_ATTEMPTS 3

static u32 active;            // the slot drawn, 0 for the built-in face
static u32 active_generation;
static u8 not_drawn_yet;      // the active slot still has MAGIC_NEW
static u32 target;            // the slot being written, 0 for none
static u32 target_size;
static u32 sectors_erased;
static u32 sectors_needed;
static u32 bytes_received;
static u32 last_erase;
static int (*write_allowed)(void);

static u32 get32(const u8 *in)
{
	return in[0] | (in[1] << 8) | ((u32)in[2] << 16) | ((u32)in[3] << 24);
}

static void put32(u8 *out, u32 value)
{
	out[0] = value;
	out[1] = value >> 8;
	out[2] = value >> 16;
	out[3] = value >> 24;
}

static int may_write(void)
{
	return !write_allowed || write_allowed();
}

static int in_slots(u32 address, u32 length)
{
	return address >= FACE_SLOT_A && address + length <= FACE_SLOT_B + FACE_SLOT_SIZE;
}

// A slot's header: 1 if it holds a face, with its generation and size.
static int read_header(u32 slot, u32 *generation, u32 *size)
{
	u8 header[FACE_SLOT_HEADER];
	records_flash_read(slot, sizeof header, header);
	*generation = get32(header + 4);
	*size = get32(header + 8);
	return get32(header) == MAGIC && get32(header + 12) == ~*generation
	       && *size > 0 && *size <= FACE_MAX_FILE;
}

static int is_erased(u32 address, u32 length)
{
	u8 chunk[CHUNK];
	for (u32 at = 0; at < length; at += CHUNK) {
		u32 count = length - at < CHUNK ? length - at : CHUNK;
		records_flash_read(address + at, count, chunk);
		for (u32 i = 0; i < count; ++i) {
			if (chunk[i] != 0xFF) {
				return 0;
			}
		}
	}
	return 1;
}

// Erases one sector of the slots, and nothing else.
static __attribute__((noinline, noclone)) int erase_face_sector(u32 sector)
{
	if (!may_write() || sector % SECTOR != 0 || !in_slots(sector, SECTOR)) {
		return 0;
	}
	for (int attempt = 0; attempt < WRITE_ATTEMPTS; ++attempt) {
		records_flash_erase(sector);
		if (is_erased(sector, SECTOR)) {
			return 1;
		}
	}
	return 0;
}

// Programs bytes inside the slots, copied through RAM (the SDK's driver
// can't take data from flash), never across a page, and checks them.
static __attribute__((noinline, noclone)) int program_face(u32 address, const u8 *data, u32 length)
{
	if (!may_write() || !in_slots(address, length)) {
		return 0;
	}
	u8 chunk[CHUNK];
	u8 readback[CHUNK];
	while (length > 0) {
		u32 part = length < CHUNK ? length : CHUNK;
		if (part > PAGE - address % PAGE) {
			part = PAGE - address % PAGE;
		}
		memcpy(chunk, data, part);
		int written = 0;
		for (int attempt = 0; attempt < WRITE_ATTEMPTS && !written; ++attempt) {
			records_flash_program(address, part, chunk);
			records_flash_read(address, part, readback);
			written = memcmp(chunk, readback, part) == 0;
		}
		if (!written) {
			return 0;
		}
		address += part;
		data += part;
		length -= part;
	}
	return 1;
}

void face_store_set_write_check(int (*allowed)(void))
{
	write_allowed = allowed;
}

int face_store_load(void)
{
	active = 0;
	active_generation = 0;
	not_drawn_yet = 0;
	u32 generation_a, size_a, generation_b, size_b;
	int good_a = read_header(FACE_SLOT_A, &generation_a, &size_a);
	int good_b = read_header(FACE_SLOT_B, &generation_b, &size_b);
	// The newer first; the older if the newer doesn't check out.
	for (int pass = 0; pass < 2; ++pass) {
		int b_first = good_b && (!good_a || generation_b > generation_a);
		int use_b = pass == 0 ? b_first : !b_first;
		u32 slot = use_b ? FACE_SLOT_B : FACE_SLOT_A;
		if (!(use_b ? good_b : good_a)) {
			continue;
		}
		if (face_load(NULL, slot + FACE_SLOT_HEADER, use_b ? size_b : size_a) == FACE_OK) {
			active = slot;
			active_generation = use_b ? generation_b : generation_a;
			return 1;
		}
	}
	return 0;
}

int face_store_in_use(void)
{
	return active != 0;
}

int face_store_begin(u32 size)
{
	if (size == 0 || size > FACE_MAX_FILE) {
		return FACE_STORE_BAD_SIZE;
	}
	// The app asks again for the progress: the same transfer goes on.
	if (target && size == target_size && bytes_received == 0) {
		return FACE_STORE_OK;
	}
	if (!may_write()) {
		return FACE_STORE_BATTERY_LOW;
	}
	target = active == FACE_SLOT_A ? FACE_SLOT_B : FACE_SLOT_A;
	target_size = size;
	sectors_needed = (FACE_SLOT_HEADER + size + SECTOR - 1) / SECTOR;
	sectors_erased = 0;
	bytes_received = 0;
	last_erase = clock_time();
	return FACE_STORE_OK;
}

void face_store_poll(void)
{
	if (!target || sectors_erased >= sectors_needed || !clock_time_exceed(last_erase, ERASE_EVERY_US)) {
		return;
	}
	last_erase = clock_time();
	if (!erase_face_sector(target + sectors_erased * SECTOR)) {
		target = 0;  // the app sees no progress and gives up
		return;
	}
	++sectors_erased;
}

void face_store_progress(u32 *erased, u32 *needed)
{
	*erased = target ? sectors_erased : 0;
	*needed = target ? sectors_needed : 0;
}

int face_store_write(u32 offset, const u8 *data, u32 length)
{
	if (!target || sectors_erased < sectors_needed || offset != bytes_received) {
		return FACE_STORE_OUT_OF_ORDER;
	}
	if (!may_write()) {
		return FACE_STORE_BATTERY_LOW;
	}
	if (length > target_size - offset) {
		length = target_size - offset;  // the padding of the last packet
	}
	if (!program_face(target + FACE_SLOT_HEADER + offset, data, length)) {
		target = 0;
		return FACE_STORE_FLASH;
	}
	bytes_received += length;
	return FACE_STORE_OK;
}

u32 face_store_received(void)
{
	return bytes_received;
}

int face_store_finish(void)
{
	if (!target || sectors_erased < sectors_needed) {
		return FACE_STORE_OUT_OF_ORDER;
	}
	if (bytes_received != target_size) {
		return FACE_STORE_INCOMPLETE;
	}
	u32 slot = target;
	target = 0;
	int checked = face_check(NULL, slot + FACE_SLOT_HEADER, target_size);
	if (checked != FACE_OK) {
		return FACE_STORE_BAD_FACE + checked;
	}
	u32 generation = active_generation + 1;
	u8 header[FACE_SLOT_HEADER];
	put32(header, MAGIC_NEW);
	put32(header + 4, generation);
	put32(header + 8, target_size);
	put32(header + 12, ~generation);
	if (!program_face(slot, header, sizeof header)) {
		return FACE_STORE_FLASH;
	}
	face_load(NULL, slot + FACE_SLOT_HEADER, target_size);
	active = slot;
	active_generation = generation;
	not_drawn_yet = 1;
	return FACE_STORE_OK;
}

void face_store_drawn(void)
{
	if (!not_drawn_yet || !may_write()) {
		return;
	}
	not_drawn_yet = 0;
	u8 magic[4];  // in RAM, as the driver needs
	put32(magic, MAGIC);
	program_face(active, magic, sizeof magic);
}

int face_store_forget(void)
{
	if (!may_write()) {
		return FACE_STORE_BATTERY_LOW;
	}
	int ok = 1;
	u8 zeros[4] = {0, 0, 0, 0};  // in RAM, as the driver needs
	u32 generation, size;
	target = 0;
	// Zeros over a magic: programming only clears bits, so no erase is needed.
	if (read_header(FACE_SLOT_A, &generation, &size)) {
		ok = program_face(FACE_SLOT_A, zeros, sizeof zeros);
	}
	if (read_header(FACE_SLOT_B, &generation, &size)) {
		ok = program_face(FACE_SLOT_B, zeros, sizeof zeros) && ok;
	}
	active = 0;
	not_drawn_yet = 0;
	return ok ? FACE_STORE_OK : FACE_STORE_FLASH;
}
