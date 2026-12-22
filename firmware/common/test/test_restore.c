// Host test for restore.c: runs the real code against simulated NOR flash
// (a write only clears bits, an erase sets a whole 4 KB sector to 0xFF) and
// a model of the boot ROM (bank 0 if its flag is 0x4B, else the second bank,
// else nothing boots).
//
// The power is cut at every flash operation, and again at every operation
// of the run that follows, and the watch is rebooted through the ROM model
// each time. After every single operation, the test checks:
//   - something always boots;
//   - whenever the ROM would pick the stock image, that image is complete;
// and at the end, that the stock image is back byte for byte and nothing
// outside the expected sectors changed.
//
// Build and run: make test in firmware/common (plain gcc, no SDK needed)

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

#include "tl_common.h"

static u32 host_image_offset(const void *pointer);
#define IMAGE_OFFSET(pointer) host_image_offset(pointer)
#include "../restore.c"

#define FLASH_BYTES     0x80000
#define SECOND_BANK     0x20000
#define STOCK_SIZE      0x1A000
#define DUMPER_SIZE     0xC910
#define SIGNATURE_AT    0xC000   // where the build put kSignature
#define BACKUP_AT       0x9000   // and backup_area
#define MAX_BOOTS       8

u32 reg_tmr_ctrl;
u8 reg_tmr_sta;

static u8 flash[FLASH_BYTES];
static u8 original[FLASH_BYTES];   // before the dumper ever ran
static u8 stock_image[STOCK_SIZE]; // the stock image as it was before the update

static u32 stock_bank;
static u32 dumper_bank;
static u8 status_register;      // flash status: protection bits
static long stuck_erase = -1;   // a sector whose erase silently does nothing
static long stuck_program = -1; // an address whose program silently does nothing
static int marker_tail_kept;    // the update zeroed only the flag byte
static int zeroed_data;         // other banks start with zeros and a size word of FFFFFF00

static long operations;
static long cut_at;             // operation number that loses power, 0 = never
static jmp_buf power_lost;
static unsigned random_state = 12345;
static const char *scenario;
static long runs;

static unsigned next_random(void)
{
	random_state = random_state * 1103515245 + 12345;
	return random_state >> 8;
}

static void fail(const char *why)
{
	printf("FAIL [%s, cut at %ld]: %s\n", scenario, cut_at, why);
	exit(1);
}

static u32 host_image_offset(const void *pointer)
{
	if (pointer == kSignature) {
		return SIGNATURE_AT;
	}
	if (pointer == backup_area) {
		return BACKUP_AT;
	}
	fail("restore.c asked for an unknown image offset");
	return 0;
}

u8 host_register(u32 address)
{
	return address == 0x63e && dumper_bank != 0 ? 0x20 : 0;
}

void flash_mspi_read_ram(unsigned char cmd, unsigned long addr, unsigned char addr_en,
                         unsigned char dummy_cnt, unsigned char *data, unsigned long data_len)
{
	*data = status_register;
}

void flash_read_data(unsigned long addr, unsigned long len, unsigned char *buf)
{
	if (addr + len > FLASH_BYTES) {
		fail("read past the end of flash");
	}
	memcpy(buf, flash + addr, len);
}

// ---------------------------------------------------------------------------
// The boot ROM and the checks.

enum boot { BOOT_STOCK, BOOT_DUMPER, BOOT_NOTHING };

static enum boot rom_choice(void)
{
	u32 banks[2] = {0, SECOND_BANK};
	for (int i = 0; i < 2; ++i) {
		if (flash[banks[i] + 8] == 0x4B) {
			return banks[i] == stock_bank ? BOOT_STOCK : BOOT_DUMPER;
		}
	}
	return BOOT_NOTHING;
}

static int stock_intact(void)
{
	return memcmp(flash + stock_bank, stock_image, STOCK_SIZE) == 0;
}

static void check_bootable(void)
{
	enum boot choice = rom_choice();
	if (choice == BOOT_NOTHING) {
		fail("nothing would boot");
	}
	if (choice == BOOT_STOCK && !stock_intact()) {
		fail("the ROM would start an incomplete stock image");
	}
}

static int in_backup_area(u32 address)
{
	return address >= dumper_bank + BACKUP_AT && address < dumper_bank + BACKUP_AT + 0x3000;
}

// Everything outside the stock image, the backup area and the dumper's flag
// must be exactly as before.
static void check_nothing_else_changed(int stock_may_differ)
{
	for (u32 address = 0; address < FLASH_BYTES; ++address) {
		int stock = address >= stock_bank && address < stock_bank + STOCK_SIZE;
		if (flash[address] == original[address] || in_backup_area(address)
		    || address == dumper_bank + 8 || (stock && stock_may_differ)) {
			continue;
		}
		printf("byte %#x: %02x, was %02x\n", address, flash[address], original[address]);
		fail("flash changed outside the expected sectors");
	}
}

// ---------------------------------------------------------------------------
// Simulated flash writes, with power cuts.

static void lose_power(void)
{
	check_bootable();
	longjmp(power_lost, 1);
}

// The flash itself: a page program, cut short at cut_at.
static void program_page(unsigned long addr, unsigned long len, unsigned char *buf)
{
	if ((addr & 0xFF) + len > 0x100) {
		fail("a program crossed a page boundary");
	}
	++operations;
	unsigned long done = len;
	if (operations == cut_at) {
		done = next_random() % (len + 1);
	}
	for (unsigned long i = 0; i < done; ++i) {
		if ((long)(addr + i) != stuck_program) {
			flash[addr + i] &= buf[i];
		}
	}
	if (operations == cut_at) {
		if (done < len) {
			flash[addr + done] &= buf[done] | (u8)next_random();  // half-written byte
		}
		lose_power();
	}
	check_bootable();
}

void flash_page_program(unsigned long addr, unsigned long len, unsigned char *buf)
{
	if (buf != staging) {
		fail("restore.c wrote from somewhere other than its RAM staging buffer");
	}
	program_page(addr, len, buf);
}

void flash_erase_sector(unsigned long addr)
{
	u32 sector = addr & ~0xFFFul;
	++operations;
	if (operations == cut_at) {
		// An interrupted erase leaves some cells erased and some not.
		for (u32 i = 0; i < 0x1000; ++i) {
			if (next_random() & 1) {
				flash[sector + i] = 0xFF;
			}
		}
		lose_power();
	}
	if ((long)sector != stuck_erase) {
		memset(flash + sector, 0xFF, 0x1000);
	}
	check_bootable();
}

// ---------------------------------------------------------------------------
// Scenarios.

static void fill_random(u8 *target, u32 length)
{
	for (u32 i = 0; i < length; ++i) {
		target[i] = next_random();
	}
}

// The flash as the stock update leaves it: the dumper in its bank, valid,
// and the stock image's "KNLT" marker zeroed.
static void set_up(u32 stock_at, u32 dumper_at)
{
	stock_bank = stock_at;
	dumper_bank = dumper_at;
	status_register = 0;
	stuck_erase = stuck_program = -1;
	random_state = 12345;

	fill_random(flash, FLASH_BYTES);  // fonts, settings: must never change
	if (zeroed_data) {
		// As on the KW18 at 0x30000 and 0x50000: zeros pass for a zeroed
		// marker, and the size word wraps a 32-bit end address around.
		for (u32 bank = 0x50000; bank <= 0x60000; bank += 0x10000) {
			memset(flash + bank, 0, 0x19);
			memset(flash + bank + 0x19, 0xFF, 7);
		}
	}

	// And as a stored face can look: a retired image, to the byte.
	memset(flash + 0x40000, 0, 0x1C);
	flash[0x40000 + 0x19] = 0x40;

	fill_random(stock_image, STOCK_SIZE);
	memcpy(stock_image + 8, "KNLT", 4);
	stock_image[0x18] = STOCK_SIZE & 0xFF;
	stock_image[0x19] = (STOCK_SIZE >> 8) & 0xFF;
	stock_image[0x1A] = (STOCK_SIZE >> 16) & 0xFF;
	stock_image[0x1B] = 0;
	memcpy(flash + stock_bank, stock_image, STOCK_SIZE);
	if (marker_tail_kept) {
		flash[stock_bank + 8] = 0;
	} else {
		memset(flash + stock_bank + 8, 0, 4);
	}

	u8 *dumper = flash + dumper_bank;
	memset(dumper, 0xFF, 0x20000);
	fill_random(dumper, DUMPER_SIZE);
	memcpy(dumper + 8, "KNLT", 4);
	dumper[0x18] = DUMPER_SIZE & 0xFF;
	dumper[0x19] = (DUMPER_SIZE >> 8) & 0xFF;
	dumper[0x1A] = 0;
	dumper[0x1B] = 0;
	memset(dumper + BACKUP_AT, 0xFF, 0x3000);
	memcpy(dumper + SIGNATURE_AT, kSignature, sizeof kSignature);

	memcpy(original, flash, FLASH_BYTES);
	operations = 0;
	cut_at = 0;
}

static restore_report_t boot_dumper(void)
{
	restore_report_t report;
	memset(&report, 0, sizeof report);
	erasable_count = 0;  // a fresh boot: the statics start over
	own_sector_copied = 0;
	if (setjmp(power_lost) == 0) {
		restore_stock_firmware(&report);
	} else {
		report.state = 0;  // power lost mid-run
	}
	++runs;
	return report;
}

// Boots through the ROM until the stock firmware runs. cut_offsets[n] cuts
// the power at that operation of the n-th dumper run (0 = no cut).
static void run_until_stock(const long *cut_offsets, int cut_count)
{
	for (int boot = 0; boot < MAX_BOOTS; ++boot) {
		enum boot choice = rom_choice();
		if (choice == BOOT_NOTHING) {
			fail("nothing boots");
		}
		if (choice == BOOT_STOCK) {
			if (!stock_intact()) {
				fail("the stock image came back different");
			}
			check_nothing_else_changed(1);  // the stock image was compared above
			return;
		}
		cut_at = boot < cut_count && cut_offsets[boot] ? operations + cut_offsets[boot] : 0;
		restore_report_t report = boot_dumper();
		if (report.state == RESTORE_FAILED) {
			printf("error %d\n", report.error);
			fail("the restore gave up on healthy flash");
		}
	}
	fail("still in the dumper after many reboots");
}

static long count_operations(u32 stock_at, u32 dumper_at)
{
	set_up(stock_at, dumper_at);
	run_until_stock(NULL, 0);
	return operations;
}

static void every_power_cut(const char *name, u32 stock_at, u32 dumper_at)
{
	scenario = name;
	long total = count_operations(stock_at, dumper_at);
	for (long first = 1; first <= total; ++first) {
		long cuts[1] = {first};
		set_up(stock_at, dumper_at);
		run_until_stock(cuts, 1);
		for (long second = 1; second <= total + 2; ++second) {
			long both[2] = {first, second};
			set_up(stock_at, dumper_at);
			run_until_stock(both, 2);
		}
	}
	printf("ok   %-46s %ld flash operations, every single and double power cut\n",
	       name, total);
}

// A fault the restore can't get past: it must stop with the stock image
// untouched (or complete) and the dumper still bootable.
static void expect_stuck(const char *name, int expected_error)
{
	scenario = name;
	restore_report_t report = boot_dumper();
	if (report.state != RESTORE_FAILED || report.error != expected_error) {
		printf("state %d, error %d\n", report.state, report.error);
		fail("expected the restore to stop with a specific error");
	}
	if (rom_choice() != BOOT_DUMPER) {
		fail("after giving up, the dumper must still boot");
	}
	check_nothing_else_changed(0);
	printf("ok   %-46s stops with error %d, nothing touched\n", name, expected_error);
}

int main(void)
{
	every_power_cut("stock in bank 0, dumper in the second bank", 0, SECOND_BANK);
	every_power_cut("dumper in bank 0, stock in the second bank", SECOND_BANK, 0);

	marker_tail_kept = 1;
	every_power_cut("update zeroed only the flag byte", 0, SECOND_BANK);
	marker_tail_kept = 0;

	zeroed_data = 1;
	every_power_cut("zero-filled data in other banks", SECOND_BANK, 0);
	zeroed_data = 0;

	set_up(0, SECOND_BANK);
	status_register = 0x04;
	expect_stuck("flash write-protected", RESTORE_ERR_FLASH_PROTECTED);

	set_up(0, SECOND_BANK);
	stuck_erase = 0;
	scenario = "stock sector won't erase";
	restore_report_t report = boot_dumper();
	if (report.state != RESTORE_FAILED || report.error != RESTORE_ERR_STOCK_ERASE_FAILED
	    || rom_choice() != BOOT_DUMPER) {
		fail("expected a clean stop with the dumper still bootable");
	}
	check_nothing_else_changed(0);
	printf("ok   %-46s stops with error %d, stock untouched\n", scenario, report.error);

	set_up(0, SECOND_BANK);
	stuck_program = SECOND_BANK + BACKUP_AT + 0x123;
	flash[stuck_program] = 0xFF;
	expect_stuck("backup area won't take a write", RESTORE_ERR_BACKUP_COPY_MISMATCH);

	set_up(0, SECOND_BANK);
	memcpy(flash + 8, "\x12\x34\x56\x78", 4);
	memcpy(original + 8, flash + 8, 4);
	expect_stuck("stock header not as the update leaves it", RESTORE_ERR_STOCK_NOT_FOUND);

	set_up(0, SECOND_BANK);
	memcpy(flash + 0x40000 + SIGNATURE_AT, kSignature, sizeof kSignature);
	memcpy(original + 0x40000 + SIGNATURE_AT, kSignature, sizeof kSignature);
	expect_stuck("dumper signature found twice", RESTORE_ERR_OWN_BANK_NOT_FOUND);

	printf("all passed: %ld dumper runs simulated\n", runs);
	return 0;
}
