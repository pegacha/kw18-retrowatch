// Records kept in flash. See records.h.

#include "records.h"

#define PAGE_SIZE      256   // the most one program command writes
#define CHUNK          32    // bytes copied through RAM at a time
#define WRITE_ATTEMPTS 3

static int (*write_allowed)(void);

typedef struct {
	u32 magic;
	u32 sequence;
	u32 check;  // ~sequence
} header_t;

void records_set_write_check(int (*allowed)(void))
{
	write_allowed = allowed;
}

static int may_write(void)
{
	return !write_allowed || write_allowed();
}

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

static u32 ring_end(const record_ring_t *ring)
{
	return ring->first + ring->sectors * RECORDS_SECTOR_SIZE;
}

static u32 slot_count(const record_ring_t *ring)
{
	return ring->sectors * (RECORDS_SECTOR_SIZE / ring->record_size);
}

static u32 next_slot(const record_ring_t *ring, u32 slot)
{
	slot += ring->record_size;
	return slot >= ring_end(ring) ? ring->first : slot;
}

static u32 previous_slot(const record_ring_t *ring, u32 slot)
{
	return slot == ring->first ? ring_end(ring) - ring->record_size : slot - ring->record_size;
}

// The sequence number of a valid record at `slot`; 0 if there is none (no
// record is ever numbered 0).
static u32 sequence_at(const record_ring_t *ring, u32 slot)
{
	u8 bytes[RECORDS_HEADER_SIZE];
	records_flash_read(slot, sizeof bytes, bytes);
	header_t header = {get32(bytes), get32(bytes + 4), get32(bytes + 8)};
	if (header.magic != ring->magic || header.check != ~header.sequence || header.sequence == 0) {
		return 0;
	}
	return header.sequence;
}

static int is_erased(u32 address, u32 length)
{
	u8 chunk[CHUNK];
	for (u32 offset = 0; offset < length; offset += CHUNK) {
		u32 part = length - offset < CHUNK ? length - offset : CHUNK;
		records_flash_read(address + offset, part, chunk);
		for (u32 i = 0; i < part; ++i) {
			if (chunk[i] != 0xFF) {
				return 0;
			}
		}
	}
	return 1;
}

// Erases one sector of `ring`, and only that: nothing outside the data area.
static __attribute__((noinline, noclone)) int erase_ring_sector(const record_ring_t *ring, u32 sector)
{
	if (!may_write() || sector % RECORDS_SECTOR_SIZE != 0 || sector < ring->first || sector >= ring_end(ring)
	    || sector < RECORDS_AREA_START || sector >= RECORDS_AREA_END) {
		return 0;
	}
	for (int attempt = 0; attempt < WRITE_ATTEMPTS; ++attempt) {
		records_flash_erase(sector);
		if (is_erased(sector, RECORDS_SECTOR_SIZE)) {
			return 1;
		}
	}
	return 0;
}

// Programs `length` bytes, never across a page, copied through RAM, and
// checks them.
static __attribute__((noinline, noclone)) int program_checked(u32 address, const u8 *data, u32 length)
{
	if (!may_write() || address < RECORDS_AREA_START || address + length > RECORDS_AREA_END) {
		return 0;
	}
	u8 chunk[CHUNK];
	u8 readback[CHUNK];
	while (length > 0) {
		u32 part = length < CHUNK ? length : CHUNK;
		u32 to_page_end = PAGE_SIZE - address % PAGE_SIZE;
		if (part > to_page_end) {
			part = to_page_end;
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

void records_open(record_ring_t *ring)
{
	ring->newest = 0;
	ring->newest_sequence = 0;
	u32 count = slot_count(ring);
	u32 slot = ring->first;
	for (u32 i = 0; i < count; ++i) {
		u32 sequence = sequence_at(ring, slot);
		if (sequence > ring->newest_sequence) {
			ring->newest_sequence = sequence;
			ring->newest = slot;
		}
		slot = next_slot(ring, slot);
	}
}

u32 records_begin(record_ring_t *ring)
{
	u32 slot = ring->newest ? next_slot(ring, ring->newest) : ring->first;
	u32 count = slot_count(ring);
	// Past any record cut short, to an erased slot or the start of the
	// next sector.
	for (u32 i = 0; i < count; ++i) {
		if (slot % RECORDS_SECTOR_SIZE == 0) {
			return erase_ring_sector(ring, slot) ? slot : 0;
		}
		if (is_erased(slot, ring->record_size)) {
			return slot;
		}
		slot = next_slot(ring, slot);
	}
	return 0;
}

int records_write(u32 record, u32 offset, const void *data, u32 length)
{
	u32 address = record + RECORDS_HEADER_SIZE + offset;
	// Programming over written bytes would mix the two.
	if (!is_erased(address, length)) {
		return 0;
	}
	return program_checked(address, data, length);
}

int records_commit(record_ring_t *ring, u32 record)
{
	u32 sequence = ring->newest_sequence + 1;
	u8 bytes[RECORDS_HEADER_SIZE];
	put32(bytes, ring->magic);
	put32(bytes + 4, sequence);
	put32(bytes + 8, ~sequence);
	if (!program_checked(record, bytes, sizeof bytes)) {
		return 0;
	}
	ring->newest = record;
	ring->newest_sequence = sequence;
	return 1;
}

void records_read(u32 record, u32 offset, void *out, u32 length)
{
	records_flash_read(record + RECORDS_HEADER_SIZE + offset, length, out);
}

u32 records_older(const record_ring_t *ring, u32 record)
{
	u32 wanted = sequence_at(ring, record) - 1;
	if (wanted == 0 || wanted == 0xFFFFFFFF) {
		return 0;
	}
	u32 count = slot_count(ring);
	u32 slot = record;
	for (u32 i = 1; i < count; ++i) {
		slot = previous_slot(ring, slot);
		u32 sequence = sequence_at(ring, slot);
		if (sequence == wanted) {
			return slot;
		}
		if (sequence != 0) {
			return 0;  // an older record is missing: its sector was reused
		}
	}
	return 0;
}

int records_clear(record_ring_t *ring)
{
	int ok = 1;
	for (u32 sector = ring->first; sector < ring_end(ring); sector += RECORDS_SECTOR_SIZE) {
		if (!is_erased(sector, RECORDS_SECTOR_SIZE)) {
			ok = erase_ring_sector(ring, sector) && ok;
		}
	}
	ring->newest = 0;
	ring->newest_sequence = 0;
	return ok;
}
