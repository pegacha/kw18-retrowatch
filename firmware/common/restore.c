// Puts the stock firmware back in charge of booting. See restore.h.
//
// The steps, each checked before the next one starts:
//   1. Find which bank this image runs from: its signature, read through the
//      SPI interface, where the boot register says the ROM started.
//   2. Find the stock image: the other bank's, whose boot flag the update
//      zeroed.
//   3. Copy the stock image's first 4 KB sector into a backup area inside
//      this dumper's own image, read it back, then save a header with its
//      CRC. Nothing of the stock image has been touched yet.
//   4. Erase the stock first sector and write the backup back, leaving the
//      boot flag byte blank. Read it all back.
//   5. Write the boot flag (one byte, the only write that makes the stock
//      image bootable again).
//   6. Zero this dumper's own boot flag, so the ROM never starts it again.
//
// Power can fail at any point. Until step 5 the dumper's own flag is still
// valid and the stock one isn't, so the ROM starts the dumper again, which
// finds the saved backup (step 3's header) and carries on from there.
// Flash bits only go from 1 to 0 without an erase, so a half-finished write
// never turns a blank flag byte into a valid one.
//
// The steps for keeping an image, going back and updates follow the same
// rule: before any write that could leave an image half-finished, another
// complete image is the one the ROM would start. They're at the end of this
// file, with their own reasoning.

#include "restore.h"

#include "drivers.h"
#include "image_signature.h"
#include "watchdog_ctl.h"

#define FLASH_SIZE        0x80000
#define SECTOR_SIZE       0x1000
#define CHUNK_SIZE        256      // one flash page
#define BANK_STEP         0x10000  // updates land on a 64 KB boundary
#define SECOND_BANK       0x20000  // where the ROM looks when bank 0 isn't valid
#define UPDATE_ROOM       0x1C000  // an image's bank, up to the stock graphics at 0x3C000
#define FLAG_OFFSET       8        // "KNLT" at +8; the 'K' (0x4B) is the boot flag
#define SIZE_OFFSET       0x18     // image size, written by the linker
#define VALID_FLAG        0x4B
#define BACKUP_MAGIC      0x4B42574B  // "KWBK"
#define KEPT_MAGIC        0x5045454B  // "KEEP"
#define KEPT_OFFSET       0x800    // in the header sector, away from the header
#define RELEASED_MAGIC    0x4E4F4E45  // "ENON"
#define RELEASED_OFFSET   0x900    // in the header sector too
#define WRITE_ATTEMPTS    3
#define STATUS_READ_CMD   0x05
#define STATUS_PROTECT    0x1C     // BP0..BP2 in the low status byte

// The CPU sees its own image at address 0, so the address of a constant is
// its offset inside the image. The host tests (test/) replace this.
#ifndef IMAGE_OFFSET
#define IMAGE_OFFSET(pointer) ((u32)(pointer))
#endif

// Rest of the "KNLT" marker after the flag byte. The update zeroes all four
// bytes, so they're put back from here.
static const u8 kMarkerTail[3] = {'N', 'L', 'T'};

// Found again through the SPI interface to learn which bank the ROM booted.
// Each image has its own (image_signature.h, next to its main.c): "KW18-",
// its name, then random bytes, so no other image contains it.
static const u8 kSignature[16] = IMAGE_SIGNATURE;

// Three sectors inside this image, left blank (0xFF) by the build: the first
// holds the copy of the previous image's first sector, the second its header
// (and the "kept" mark), the third a copy of this image's own first sector
// while restore_keep() rewrites it. They sit on sector boundaries, so erasing
// them can't touch this image's code.
#define BACKUP_AREA_SIZE  (3 * SECTOR_SIZE)
const u8 backup_area[BACKUP_AREA_SIZE]
	__attribute__((aligned(SECTOR_SIZE), used, section(".rodata.backup_area"))) = {
	[0 ... BACKUP_AREA_SIZE - 1] = 0xFF,
};

typedef struct {
	u32 magic;
	u32 stock_bank;
	u32 crc;          // CRC-32 of the 4 KB copy
	u32 next_crc;     // CRC-32 of the image's second sector, which the restore never writes:
	                  // a copy is only ever put back into the image it came from
	u32 magic_check;  // ~magic: a half-written header fails this
} backup_header_t;

enum header_state { HEADER_BLANK, HEADER_VALID, HEADER_BROKEN };

static u8 chunk[CHUNK_SIZE];
static u8 readback[CHUNK_SIZE];

// What every write takes its data from. The SDK's flash driver reads the
// data while the flash is taking the write command, so the data must not
// be in flash itself (its flash.c says so): a constant there is read back
// as garbage in mid-command. Copying everything here first keeps every
// caller safe. RetroWatch 15 wrote constants straight from flash, and that
// zeroed its kept mark and its backup header on the KW18 (2026-12-17).
static u8 staging[CHUNK_SIZE];

// The only sectors erase_sector() will touch, filled in as the steps unlock
// them, and the bank restore_release_previous() gave up for an update.
static u32 erasable[5];
static int erasable_count;
static int bank_released;
static u32 released_bank;

// restore_keep() has a good copy of this image's own first sector, so a
// second try must not copy the sector again: a failed rewrite may have left
// it damaged.
static u8 own_sector_copied;

// ---------------------------------------------------------------------------
// Small helpers.

void restore_read_flash(u32 address, u32 length, u8 *buffer)
{
	flash_read_data(address, length, buffer);
}

static int bytes_equal(const u8 *a, const u8 *b, u32 length)
{
	for (u32 i = 0; i < length; ++i) {
		if (a[i] != b[i]) {
			return 0;
		}
	}
	return 1;
}

static u32 crc32_update(u32 crc, const u8 *data, u32 length)
{
	for (u32 i = 0; i < length; ++i) {
		crc ^= data[i];
		for (int bit = 0; bit < 8; ++bit) {
			crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1)));
		}
	}
	return crc;
}

u32 restore_flash_crc(u32 address, u32 length)
{
	u32 crc = 0xFFFFFFFF;
	for (u32 offset = 0; offset < length; offset += CHUNK_SIZE) {
		u32 part = length - offset < CHUNK_SIZE ? length - offset : CHUNK_SIZE;
		restore_read_flash(address + offset, part, chunk);
		crc = crc32_update(crc, chunk, part);
	}
	return ~crc;
}

static u32 sector_crc(u32 address)
{
	return restore_flash_crc(address, SECTOR_SIZE);
}

static int is_erased(u32 address, u32 length)
{
	for (u32 offset = 0; offset < length; offset += CHUNK_SIZE) {
		restore_read_flash(address + offset, CHUNK_SIZE, readback);
		for (u32 i = 0; i < CHUNK_SIZE; ++i) {
			if (readback[i] != 0xFF) {
				return 0;
			}
		}
	}
	return 1;
}

static u32 read_word(u32 address)
{
	u8 bytes[4];
	restore_read_flash(address, 4, bytes);
	return bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | ((u32)bytes[3] << 24);
}

// ---------------------------------------------------------------------------
// Checked writes. Programming the same data again only clears bits that are
// already clear, so retrying a program is harmless.

static int program_and_verify(u32 address, u32 length, const u8 *data)
{
	if (length > CHUNK_SIZE) {
		return 0;
	}
	for (u32 i = 0; i < length; ++i) {
		staging[i] = data[i];
	}
	for (int attempt = 0; attempt < WRITE_ATTEMPTS; ++attempt) {
		flash_page_program(address, length, staging);
		restore_read_flash(address, length, readback);
		if (bytes_equal(readback, staging, length)) {
			return 1;
		}
	}
	return 0;
}

static void allow_erase(u32 address)
{
	if (erasable_count < (int)(sizeof erasable / sizeof erasable[0])) {
		erasable[erasable_count++] = address;
	}
}

static int erase_sector(u32 address)
{
	int allowed = bank_released
		&& address >= released_bank && address < released_bank + UPDATE_ROOM;
	for (int i = 0; i < erasable_count; ++i) {
		if (erasable[i] == address) {
			allowed = 1;
		}
	}
	if (!allowed || address % SECTOR_SIZE != 0) {
		return 0;
	}
	for (int attempt = 0; attempt < WRITE_ATTEMPTS; ++attempt) {
		watchdog_feed();
		flash_erase_sector(address);
		if (is_erased(address, SECTOR_SIZE)) {
			return 1;
		}
	}
	return 0;
}

// ---------------------------------------------------------------------------
// Step 1: which bank are we in?

// Two copies of the same image (two RetroWatch versions, one in each bank)
// can both carry the signature, so the boot register picks between them:
// bank 0 must match when the ROM started bank 0, otherwise exactly one other
// bank must.
static int find_own_bank(u32 *own_bank)
{
	u32 offset = IMAGE_OFFSET(kSignature);
	u8 found[sizeof kSignature];
	int booted_from_zero = (REG_ADDR8(0x63e) == 0);
	int matches = 0;

	for (u32 bank = 0; bank + offset + sizeof kSignature <= FLASH_SIZE; bank += BANK_STEP) {
		if ((bank == 0) != booted_from_zero) {
			continue;
		}
		restore_read_flash(bank + offset, sizeof found, found);
		if (bytes_equal(found, kSignature, sizeof kSignature)) {
			*own_bank = bank;
			++matches;
		}
	}
	return matches == 1;
}

// The boot register reads 0 when the ROM started bank 0 (the SDK's
// cpu_wakeup_init() relies on this to pick where updates go).
static int boot_register_agrees(u32 own_bank)
{
	int booted_from_zero = (REG_ADDR8(0x63e) == 0);
	return booted_from_zero == (own_bank == 0);
}

// The backup area must be whole sectors inside this image.
static int backup_area_in_place(u32 own_bank)
{
	u32 offset = IMAGE_OFFSET(backup_area);
	u32 image_size = read_word(own_bank + SIZE_OFFSET);
	return offset % SECTOR_SIZE == 0
		&& offset >= SECTOR_SIZE
		&& offset + BACKUP_AREA_SIZE <= image_size
		&& own_bank + image_size <= FLASH_SIZE;
}

// In the SDK's flash.c but not its header: sends a command and reads the answer.
void flash_mspi_read_ram(unsigned char cmd, unsigned long addr, unsigned char addr_en,
                         unsigned char dummy_cnt, unsigned char *data, unsigned long data_len);

static int flash_is_protected(void)
{
	u8 status = 0;
	flash_mspi_read_ram(STATUS_READ_CMD, 0, 0, 0, &status, 1);
	return (status & STATUS_PROTECT) != 0;
}

// ---------------------------------------------------------------------------
// Step 2: find the stock image.

// The size of the image in a bank that an update retired, or 0 if there's no
// such image. The update zeroes its "KNLT" marker, all of it (this SDK) or
// only the flag byte (clear_own_flag()), and a cut can leave anything in
// between, so every bit still set must be one of "KNLT"'s: an erased or
// unrelated marker isn't.
static u32 retired_image_size(u32 bank)
{
	static const u8 kMarker[4] = {VALID_FLAG, 'N', 'L', 'T'};
	u8 marker[4];
	restore_read_flash(bank + FLAG_OFFSET, sizeof marker, marker);
	for (int i = 0; i < 4; ++i) {
		if (marker[i] & ~kMarker[i]) {
			return 0;
		}
	}
	u32 size = read_word(bank + SIZE_OFFSET);
	return size >= 2 * SECTOR_SIZE && size <= UPDATE_ROOM ? size : 0;
}

// The ROM starts bank 0 or the second bank and nothing else, so the previous
// image can only be in the one this image isn't in. Nowhere else is looked
// at: the faces the app sends lie on other 64 KB steps, and one can look
// just like a retired image (up to RetroWatch 32 every step was searched).
//
// From bank 0, the second bank's flag may still be valid: an update into bank
// 0 that lost power before retiring the old image leaves that, and bank 0
// wins. From the second bank it can't be, or bank 0 would have started.
static int find_stock_bank(u32 own_bank, restore_report_t *report)
{
	if (own_bank != 0 && own_bank != SECOND_BANK) {
		return RESTORE_ERR_STOCK_NOT_FOUND;
	}
	u32 bank = own_bank == 0 ? SECOND_BANK : 0;
	u32 size = retired_image_size(bank);
	if (size == 0) {
		return RESTORE_ERR_STOCK_NOT_FOUND;
	}
	report->stock_bank = bank;
	report->stock_size = size;
	return RESTORE_OK;
}

// ---------------------------------------------------------------------------
// Step 3: save a copy of the stock first sector.

static enum header_state read_backup_header(u32 header_address, u32 backup_address,
                                            u32 own_bank, backup_header_t *header)
{
	if (is_erased(header_address, sizeof *header)) {
		return HEADER_BLANK;
	}
	restore_read_flash(header_address, sizeof *header, (u8 *)header);
	int sane = header->magic == BACKUP_MAGIC
		&& header->magic_check == ~(u32)BACKUP_MAGIC
		&& header->stock_bank % BANK_STEP == 0
		&& header->stock_bank < FLASH_SIZE
		&& header->stock_bank != own_bank
		&& sector_crc(backup_address) == header->crc
		&& sector_crc(header->stock_bank + SECTOR_SIZE) == header->next_crc;
	return sane ? HEADER_VALID : HEADER_BROKEN;
}

static __attribute__((noinline)) int save_backup(u32 stock_bank, u32 backup_address, u32 header_address, u32 *crc_out)
{
	if (!is_erased(backup_address, SECTOR_SIZE) || !is_erased(header_address, SECTOR_SIZE)) {
		// Left over from an attempt that never saved its header.
		if (!erase_sector(backup_address) || !erase_sector(header_address)) {
			return RESTORE_ERR_BACKUP_NOT_ERASED;
		}
	}

	for (u32 offset = 0; offset < SECTOR_SIZE; offset += CHUNK_SIZE) {
		watchdog_feed();
		restore_read_flash(stock_bank + offset, CHUNK_SIZE, chunk);
		if (!program_and_verify(backup_address + offset, CHUNK_SIZE, chunk)) {
			return RESTORE_ERR_BACKUP_COPY_MISMATCH;
		}
	}

	// Read both again: the copy must match the original byte for byte.
	u32 crc = sector_crc(stock_bank);
	if (sector_crc(backup_address) != crc) {
		return RESTORE_ERR_BACKUP_COPY_MISMATCH;
	}

	backup_header_t header = {BACKUP_MAGIC, stock_bank, crc, sector_crc(stock_bank + SECTOR_SIZE),
	                          ~(u32)BACKUP_MAGIC};
	if (!program_and_verify(header_address, sizeof header, (const u8 *)&header)) {
		return RESTORE_ERR_BACKUP_COPY_MISMATCH;
	}
	*crc_out = crc;
	return RESTORE_OK;
}

// ---------------------------------------------------------------------------
// Steps 4 and 5: write the stock first sector back. restore_keep() uses the
// same steps on this image's own first sector.

// One page of what an image's first sector should hold: the saved copy, with
// the "KNLT" marker put back and the flag byte set to flag_value.
static void build_target_chunk(u32 backup_address, u32 offset, u8 flag_value)
{
	restore_read_flash(backup_address + offset, CHUNK_SIZE, chunk);
	if (offset == 0) {
		chunk[FLAG_OFFSET] = flag_value;
		chunk[FLAG_OFFSET + 1] = kMarkerTail[0];
		chunk[FLAG_OFFSET + 2] = kMarkerTail[1];
		chunk[FLAG_OFFSET + 3] = kMarkerTail[2];
	}
}

static int first_sector_matches(u32 bank, u32 backup_address, u8 flag_value)
{
	for (u32 offset = 0; offset < SECTOR_SIZE; offset += CHUNK_SIZE) {
		build_target_chunk(backup_address, offset, flag_value);
		restore_read_flash(bank + offset, CHUNK_SIZE, readback);
		if (!bytes_equal(readback, chunk, CHUNK_SIZE)) {
			return 0;
		}
	}
	return 1;
}

static __attribute__((noinline)) int rewrite_first_sector(u32 bank, u32 backup_address)
{
	if (first_sector_matches(bank, backup_address, VALID_FLAG)) {
		return RESTORE_OK;  // finished on an earlier run
	}

	if (!first_sector_matches(bank, backup_address, 0xFF)) {
		// Even if it reads blank: an erase cut near its end leaves cells
		// that do, and drift back later. This sector has to boot.
		if (!erase_sector(bank)) {
			return RESTORE_ERR_STOCK_ERASE_FAILED;
		}
		for (u32 offset = 0; offset < SECTOR_SIZE; offset += CHUNK_SIZE) {
			watchdog_feed();
			build_target_chunk(backup_address, offset, 0xFF);
			if (!program_and_verify(bank + offset, CHUNK_SIZE, chunk)) {
				return RESTORE_ERR_STOCK_PROGRAM_FAILED;
			}
		}
		if (!first_sector_matches(bank, backup_address, 0xFF)) {
			return RESTORE_ERR_STOCK_PROGRAM_FAILED;
		}
	}

	// Everything but the flag is in place: this single byte makes it bootable.
	const u8 flag = VALID_FLAG;
	if (!program_and_verify(bank + FLAG_OFFSET, 1, &flag)
	    || !first_sector_matches(bank, backup_address, VALID_FLAG)) {
		return RESTORE_ERR_STOCK_FLAG_FAILED;
	}
	return RESTORE_OK;
}

// ---------------------------------------------------------------------------
// Step 6 and the whole sequence.

static __attribute__((noinline)) int clear_own_flag(u32 own_bank)
{
	const u8 cleared = 0x00;
	return program_and_verify(own_bank + FLAG_OFFSET, 1, &cleared)
		? RESTORE_OK : RESTORE_ERR_OWN_FLAG_FAILED;
}

static int image_kept(u32 header_address)
{
	return read_word(header_address + KEPT_OFFSET) == KEPT_MAGIC;
}

// An image whose restore failed gave the other bank up for a rescue. What is
// there may be half erased, so it's never to be made bootable, whatever its
// marker looks like by now.
static int other_bank_given_up(u32 header_address)
{
	return read_word(header_address + RELEASED_OFFSET) == RELEASED_MAGIC;
}

// A kept image changes nothing at start-up. It only reports what it finds,
// and whether a copy of the previous image is there to go back to.
static void describe_kept_image(restore_report_t *report, u32 header_address)
{
	backup_header_t header;
	if (read_backup_header(header_address, report->backup_addr, report->own_bank, &header)
	    == HEADER_VALID) {
		report->stock_bank = header.stock_bank;
		report->stock_size = read_word(header.stock_bank + SIZE_OFFSET);
		report->backup_crc = header.crc;
		report->banks_known = 1;
	}
	report->state = RESTORE_KEPT;
}

static int run_steps(restore_report_t *report)
{
	if (!find_own_bank(&report->own_bank)) {
		return RESTORE_ERR_OWN_BANK_NOT_FOUND;
	}
	if (!boot_register_agrees(report->own_bank)) {
		return RESTORE_ERR_BANK_REGISTER_MISMATCH;
	}
	if (!backup_area_in_place(report->own_bank)) {
		return RESTORE_ERR_BACKUP_AREA_MISPLACED;
	}
	if (flash_is_protected()) {
		return RESTORE_ERR_FLASH_PROTECTED;
	}

	u32 backup_address = report->own_bank + IMAGE_OFFSET(backup_area);
	u32 header_address = backup_address + SECTOR_SIZE;
	report->backup_addr = backup_address;
	if (image_kept(header_address)) {
		describe_kept_image(report, header_address);
		return RESTORE_OK;
	}
	if (other_bank_given_up(header_address)) {
		return RESTORE_ERR_STOCK_NOT_FOUND;
	}
	allow_erase(backup_address);
	allow_erase(header_address);

	backup_header_t header;
	enum header_state state = read_backup_header(header_address, backup_address,
	                                             report->own_bank, &header);
	if (state == HEADER_VALID) {
		report->resumed = 1;
		report->stock_bank = header.stock_bank;
		report->stock_size = read_word(header.stock_bank + SIZE_OFFSET);
		report->backup_crc = header.crc;
		report->banks_known = 1;
	} else {
		// No usable backup yet, so the stock image hasn't been touched:
		// it must still carry its zeroed flag.
		int error = find_stock_bank(report->own_bank, report);
		if (error != RESTORE_OK) {
			return state == HEADER_BROKEN ? RESTORE_ERR_BACKUP_HEADER_INVALID : error;
		}
		report->banks_known = 1;
		error = save_backup(report->stock_bank, backup_address, header_address,
		                    &report->backup_crc);
		if (error != RESTORE_OK) {
			return error;
		}
	}

	allow_erase(report->stock_bank);
	int error = rewrite_first_sector(report->stock_bank, backup_address);
	if (error != RESTORE_OK) {
		return error;
	}
	return clear_own_flag(report->own_bank);
}

void restore_stock_firmware(restore_report_t *report)
{
	memset(report, 0, sizeof *report);
	report->state = RESTORE_RUNNING;
	report->error = run_steps(report);
	if (report->state == RESTORE_RUNNING) {
		report->state = report->error == RESTORE_OK ? RESTORE_DONE : RESTORE_FAILED;
	}
}

// ---------------------------------------------------------------------------
// Keeping this image, going back, and making room for an update.
//
// The ROM starts bank 0 when its flag is valid, else the second bank. After
// the restore, the previous image is valid and this one's flag is zeroed.
//
// Keep: (1) copy this image's first sector to the third sector of the backup
// area; (2) rewrite the first sector from it with the flag valid; (3) zero
// the previous image's marker; (4) write the "kept" mark. Through (1) and
// (2) the previous image stays valid: if this image is in bank 0, a cut
// leaves bank 0 invalid and the previous image starts; if it's in the second
// bank, bank 0 (the previous image) wins anyway. After (2), with (3) or (4)
// cut short, this image starts unkept, so the restore runs again: the keep is
// lost, nothing else.
//
// Go back: the restore's own steps 4 and 5 on the previous image, then, from
// bank 0, zero this image's flag. Until the previous image is complete, this
// one stays valid and starts.
//
// Release: forget the saved copy (it would describe an image about to be
// overwritten), zero the other bank's marker, then let its sectors be erased.
// This image stays valid throughout, so a cut always starts it again. The
// same goes for an image whose restore failed (the rescue): its own flag was
// never cleared, or it wouldn't have started.

int restore_can_go_back(const restore_report_t *report)
{
	if (report->state == RESTORE_DONE) {
		return 1;  // the previous image is valid already: a restart goes back
	}
	backup_header_t header;
	return report->state == RESTORE_KEPT
		&& read_backup_header(report->backup_addr + SECTOR_SIZE, report->backup_addr,
		                      report->own_bank, &header) == HEADER_VALID;
}

static __attribute__((noinline)) int copy_own_first_sector(u32 own_bank, u32 copy_address)
{
	if (!is_erased(copy_address, SECTOR_SIZE) && !erase_sector(copy_address)) {
		return RESTORE_ERR_OWN_SECTOR_FAILED;
	}
	for (u32 offset = 0; offset < SECTOR_SIZE; offset += CHUNK_SIZE) {
		watchdog_feed();
		restore_read_flash(own_bank + offset, CHUNK_SIZE, chunk);
		if (!program_and_verify(copy_address + offset, CHUNK_SIZE, chunk)) {
			return RESTORE_ERR_OWN_SECTOR_FAILED;
		}
	}
	return sector_crc(copy_address) == sector_crc(own_bank)
		? RESTORE_OK : RESTORE_ERR_OWN_SECTOR_FAILED;
}

static __attribute__((noinline)) int zero_marker(u32 bank)
{
	static const u8 zeros[4] = {0, 0, 0, 0};
	return program_and_verify(bank + FLAG_OFFSET, sizeof zeros, zeros);
}

int restore_keep(restore_report_t *report)
{
	if (report->state != RESTORE_DONE) {
		return RESTORE_ERR_NOT_ON_TRIAL;
	}
	u32 own_bank = report->own_bank;
	u32 header_address = report->backup_addr + SECTOR_SIZE;
	u32 copy_address = report->backup_addr + 2 * SECTOR_SIZE;

	int error;
	if (!own_sector_copied) {
		allow_erase(copy_address);
		error = copy_own_first_sector(own_bank, copy_address);
		if (error != RESTORE_OK) {
			return error;
		}
		own_sector_copied = 1;
	}

	// The CPU runs nothing from its first sector (vectors and RAM code are
	// copied to RAM at start-up; check_image.py makes sure), but an interrupt
	// must not arrive while the sector is blank.
	allow_erase(own_bank);
	u8 interrupts = irq_disable();
	error = rewrite_first_sector(own_bank, copy_address);
	irq_restore(interrupts);
	if (error != RESTORE_OK) {
		return RESTORE_ERR_OWN_SECTOR_FAILED;
	}

	static const u32 kept = KEPT_MAGIC;
	if (!zero_marker(report->stock_bank)
	    || !program_and_verify(header_address + KEPT_OFFSET, sizeof kept, (const u8 *)&kept)) {
		return RESTORE_ERR_OWN_SECTOR_FAILED;
	}
	report->state = RESTORE_KEPT;
	return RESTORE_OK;
}

int restore_go_back(restore_report_t *report)
{
	if (report->state == RESTORE_DONE) {
		return RESTORE_OK;
	}
	if (!restore_can_go_back(report)) {
		return RESTORE_ERR_NO_PREVIOUS_COPY;
	}
	allow_erase(report->stock_bank);
	int error = rewrite_first_sector(report->stock_bank, report->backup_addr);
	if (error != RESTORE_OK) {
		return error;
	}
	// From the second bank, bank 0 (now valid) wins without help.
	return report->own_bank == 0 ? clear_own_flag(report->own_bank) : RESTORE_OK;
}

// Whether this image's restore failed in a way that still says for certain
// which bank it runs from, with its own flag still valid.
static int stuck_but_bootable(const restore_report_t *report)
{
	u8 flag;
	if (report->state != RESTORE_FAILED || report->error == RESTORE_ERR_OWN_BANK_NOT_FOUND
	    || report->error == RESTORE_ERR_BANK_REGISTER_MISMATCH
	    || report->error == RESTORE_ERR_FLASH_PROTECTED) {
		return 0;
	}
	restore_read_flash(report->own_bank + FLAG_OFFSET, 1, &flag);
	return flag == VALID_FLAG;
}

int restore_release_previous(restore_report_t *report)
{
	if (report->state != RESTORE_KEPT && !stuck_but_bootable(report)) {
		return RESTORE_ERR_NOT_KEPT;
	}
	if (report->own_bank != 0 && report->own_bank != SECOND_BANK) {
		return RESTORE_ERR_OWN_BANK_NOT_FOUND;
	}
	u32 other_bank = report->own_bank == 0 ? SECOND_BANK : 0;

	// A failed restore may have stopped before it knew where its copy goes.
	u32 header_address = report->backup_addr + SECTOR_SIZE;
	static const u32 given_up = RELEASED_MAGIC;
	if (report->state != RESTORE_KEPT && report->backup_addr != 0
	    && !program_and_verify(header_address + RELEASED_OFFSET, sizeof given_up,
	                           (const u8 *)&given_up)) {
		return RESTORE_ERR_RELEASE_FAILED;
	}
	static const u32 forgotten = 0;
	if (report->backup_addr != 0 && !is_erased(header_address, sizeof(u32))
	    && !program_and_verify(header_address, sizeof forgotten, (const u8 *)&forgotten)) {
		return RESTORE_ERR_RELEASE_FAILED;
	}
	report->banks_known = 0;

	if (!zero_marker(other_bank)) {
		return RESTORE_ERR_RELEASE_FAILED;
	}
	report->stock_bank = other_bank;
	released_bank = other_bank;
	bank_released = 1;
	return RESTORE_OK;
}

int restore_erase_released(u32 address)
{
	if (!bank_released || address % SECTOR_SIZE != 0 || address < released_bank
	    || address >= released_bank + UPDATE_ROOM) {
		return 0;
	}
	return erase_sector(address);
}
