// Host test for RetroWatch's own update path (restore.c's keep, go back and
// release, plus the SDK's update writes): runs the real code against
// simulated NOR flash and a model of the boot ROM, as test_restore.c does.
//
// Each phase starts from the flash the previous phase left, boots whatever
// the ROM picks and has it do one thing (keep, go back, take an update). The
// power is cut at every flash operation of the phase, then again at every
// operation of the first boot after it. After each cut the watch is
// restarted until it settles (the stock firmware, or a kept image of ours,
// starts and writes nothing). The test checks:
//   - after every single flash operation, the ROM would start a complete
//     image, never a half-written one;
//   - the watch settles on one of the images the phase allows;
//   - nothing outside the two banks ever changes (fonts, settings, the
//     stock firmware's data).
//
// All images of ours here share one layout and one signature: the worst
// case, two RetroWatch builds whose signatures sit at the same place.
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
#define BANK_A          0
#define BANK_B          0x20000
#define BANK_ROOM       0x1C000
#define STOCK_SIZE      0x1B9F4
// Our images' layout. The Makefile also runs this test with RetroWatch 16's,
// whose backup area sits on a 64 KB step of the bank (0x10000 into it).
#ifndef OUR_SIZE
#define OUR_SIZE        0xF014
#define SIGNATURE_AT    0xC000
#define BACKUP_AT       0x9000
#endif
#define MAX_BOOTS       8

enum image_id { STOCK, RW1, RW2, RW3, IMAGE_COUNT, NO_IMAGE = -1 };
static const char *const kNames[IMAGE_COUNT] = {"stock", "RetroWatch 1", "RetroWatch 2", "RetroWatch 3"};

u32 reg_tmr_ctrl;
u8 reg_tmr_sta;

static u8 flash[FLASH_BYTES];
static u8 original[FLASH_BYTES];   // at the start of the whole test
static u8 images[IMAGE_COUNT][BANK_ROOM];
static u32 image_size[IMAGE_COUNT];

static u32 booted_bank;
static long operations;
static long cut_at;
static long stuck_program = -1;  // an address whose program silently does nothing
static jmp_buf power_lost;
static unsigned random_state = 777;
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
	return address == 0x63e && booted_bank != 0 ? 0x20 : 0;
}

void flash_mspi_read_ram(unsigned char cmd, unsigned long addr, unsigned char addr_en,
                         unsigned char dummy_cnt, unsigned char *data, unsigned long data_len)
{
	*data = 0;  // no write protection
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

static int in_a_bank(u32 address)
{
	return (address >= BANK_A && address < BANK_A + BANK_ROOM)
		|| (address >= BANK_B && address < BANK_B + BANK_ROOM);
}

static int rom_bank(u32 *bank)
{
	if (flash[BANK_A + 8] == 0x4B) {
		*bank = BANK_A;
		return 1;
	}
	if (flash[BANK_B + 8] == 0x4B) {
		*bank = BANK_B;
		return 1;
	}
	return 0;
}

// Which image a bank holds, complete; the marker and (for ours) the backup
// area don't count, the restore writes those.
static int complete_image(u32 bank)
{
	for (int id = 0; id < IMAGE_COUNT; ++id) {
		const u8 *want = images[id];
		const u8 *have = flash + bank;
		int same = 1;
		for (u32 i = 0; i < image_size[id] && same; ++i) {
			if (i >= 8 && i < 12) {
				continue;
			}
			if (id != STOCK && i >= BACKUP_AT && i < BACKUP_AT + 0x3000) {
				continue;
			}
			same = want[i] == have[i];
		}
		if (same) {
			return id;
		}
	}
	return NO_IMAGE;
}

// What complete_image() found in each bank, kept until something writes
// there: checking after every write is otherwise most of the test's time.
static int known_image[2];
static int image_known[2];

static void touched(u32 address)
{
	if (address >= BANK_A && address < BANK_A + BANK_ROOM) {
		image_known[0] = 0;
	} else if (address >= BANK_B && address < BANK_B + BANK_ROOM) {
		image_known[1] = 0;
	}
}

static int bank_image(u32 bank)
{
	int i = bank == BANK_A ? 0 : 1;
	if (!image_known[i]) {
		known_image[i] = complete_image(bank);
		image_known[i] = 1;
	}
	return known_image[i];
}

// The flash as `state`, all of it.
static void set_flash(const u8 *state)
{
	memcpy(flash, state, FLASH_BYTES);
	image_known[0] = image_known[1] = 0;
}

static void check_bootable(void)
{
	u32 bank;
	if (!rom_bank(&bank)) {
		fail("nothing would boot");
	}
	// Zeroing the marker can be cut with the flag byte still whole and the
	// rest partly gone; the ROM goes by the flag.
	for (int i = 1; i < 4; ++i) {
		if (flash[bank + 8 + i] & ~"KNLT"[i]) {
			fail("the ROM would start an image with a foreign marker");
		}
	}
	if (bank_image(bank) == NO_IMAGE) {
		fail("the ROM would start an incomplete image");
	}
}

static void check_outside_banks(void)
{
	for (u32 address = 0; address < FLASH_BYTES; ++address) {
		if (!in_a_bank(address) && flash[address] != original[address]) {
			printf("byte %#x changed\n", address);
			fail("flash changed outside the two banks");
		}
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
	touched(addr);
	++operations;
	if (operations == cut_at) {
		// In no particular order: each byte done, half done or untouched.
		for (unsigned long i = 0; i < len; ++i) {
			unsigned kind = next_random() % 3;
			u8 undone = kind == 0 ? 0x00 : kind == 1 ? 0xFF : (u8)next_random();
			flash[addr + i] &= buf[i] | undone;
		}
		lose_power();
	}
	for (unsigned long i = 0; i < len; ++i) {
		if ((long)(addr + i) != stuck_program) {
			flash[addr + i] &= buf[i];
		}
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
	touched(sector);
	++operations;
	if (operations == cut_at) {
		for (u32 i = 0; i < 0x1000; ++i) {
			if (next_random() & 1) {
				flash[sector + i] = 0xFF;
			}
		}
		lose_power();
	}
	memset(flash + sector, 0xFF, 0x1000);
	check_bootable();
}

// ---------------------------------------------------------------------------
// What a booted image of ours does.

enum action { NOTHING, KEEP, GO_BACK, UPDATE };

static restore_report_t report;

// The SDK's update code, as otaWrite() and ota_set_flag() do it: every
// page, with the first page's flag byte left blank, then the new image's
// flag, then the old bank's marker zeroed (bank 0, or the boot address
// when the update went to bank 0).
static void sdk_update(u32 target, enum image_id id)
{
	for (u32 offset = 0; offset < image_size[id]; offset += 0x100) {
		u8 page[0x100];
		u32 length = image_size[id] - offset < 0x100 ? image_size[id] - offset : 0x100;
		memcpy(page, images[id] + offset, length);
		if (offset == 0) {
			page[8] = 0xFF;
		}
		program_page(target + offset, length, page);
	}
	u8 flag = 0x4B;
	program_page(target + 8, 1, &flag);
	u8 zeros[4] = {0, 0, 0, 0};
	program_page((target != 0 ? 0 : booted_bank) + 8, 4, zeros);
}

// The update gate's steps: release the other bank, erase it sector by
// sector, then let the SDK write the new image.
static void update(enum image_id id)
{
	if (restore_release_previous(&report) != RESTORE_OK) {
		fail("release refused");
	}
	u32 target = report.stock_bank;
	for (u32 address = target; address < target + BANK_ROOM; address += 0x1000) {
		if (!restore_erase_released(address)) {
			fail("erase refused");
		}
	}
	sdk_update(target, id);
}

// Boots through the ROM and runs the image's start-up. Returns the image the
// ROM started; stock runs nothing of ours.
static int boot(enum action action, enum image_id update_with)
{
	u32 bank;
	if (!rom_bank(&bank)) {
		fail("nothing boots");
	}
	int id = bank_image(bank);
	if (id == STOCK) {
		return STOCK;
	}
	booted_bank = bank;
	erasable_count = 0;  // a fresh boot: the statics start over
	own_sector_copied = 0;
	bank_released = 0;
	restore_stock_firmware(&report);
	++runs;
	if (report.state == RESTORE_FAILED) {
		printf("error %d\n", report.error);
		fail("the restore gave up on healthy flash");
	}
	long before = operations;
	switch (action) {
	case KEEP:
		if (restore_keep(&report) != RESTORE_OK) {
			fail("keep refused");
		}
		break;
	case GO_BACK:
		if (restore_go_back(&report) != RESTORE_OK) {
			fail("go back refused");
		}
		break;
	case UPDATE:
		update(update_with);
		break;
	case NOTHING:
		break;
	}
	(void)before;
	return id;
}

// Restarts until the stock firmware or a kept image of ours starts without
// writing anything. cut is an operation count into the first restart (0:
// none). Returns the image the watch settles on.
static int settle(long cut)
{
	for (int attempt = 0; attempt < MAX_BOOTS; ++attempt) {
		cut_at = attempt == 0 && cut ? operations + cut : 0;
		if (setjmp(power_lost) != 0) {
			continue;  // lost power: start over
		}
		long before = operations;
		int id = boot(NOTHING, NO_IMAGE);
		if (id == STOCK || (report.state == RESTORE_KEPT && operations == before)) {
			cut_at = 0;
			return id;
		}
		if (report.state == RESTORE_KEPT) {
			fail("a kept image wrote to flash at start-up");
		}
	}
	fail("the watch never settled");
	return NO_IMAGE;
}

// ---------------------------------------------------------------------------
// Phases.

static void make_image(enum image_id id, u32 size)
{
	image_size[id] = size;
	for (u32 i = 0; i < size; ++i) {
		images[id][i] = next_random();
	}
	memcpy(images[id] + 8, "KNLT", 4);
	images[id][0x18] = size;
	images[id][0x19] = size >> 8;
	images[id][0x1A] = size >> 16;
	images[id][0x1B] = 0;
	if (id != STOCK) {
		memset(images[id] + BACKUP_AT, 0xFF, 0x3000);
		memcpy(images[id] + SIGNATURE_AT, kSignature, sizeof kSignature);
	}
}

// What a stored face can look like: a retired image at every 64 KB step past
// the banks, which the search up to RetroWatch 32 took for one.
static void plant_lookalikes(u8 *state)
{
	for (u32 step = 0x40000; step < FLASH_BYTES; step += 0x10000) {
		memset(state + step, 0, 0x1C);
		state[step + 0x19] = 0x40;
	}
}

// The watch as the stock firmware leaves it after sending RetroWatch 1: the
// stock image in bank 0 with its marker zeroed, RetroWatch 1 in bank B.
static void set_up(void)
{
	for (u32 i = 0; i < FLASH_BYTES; ++i) {
		flash[i] = next_random();  // fonts, settings: must never change
	}
	plant_lookalikes(flash);
	memset(flash + BANK_B, 0xFF, BANK_ROOM);
	memcpy(flash + BANK_A, images[STOCK], STOCK_SIZE);
	memset(flash + BANK_A + 8, 0, 4);
	memcpy(flash + BANK_B, images[RW1], OUR_SIZE);
	memcpy(original, flash, FLASH_BYTES);
	operations = 0;
	cut_at = 0;
}

typedef struct {
	const char *name;
	enum action action;
	enum image_id update_with;
	int expected;        // what the watch settles on without a cut
	int allowed[2];      // what it may settle on after one
} phase_t;

static void run_phase(const phase_t *phase, const u8 *start)
{
	scenario = phase->name;

	set_flash(start);
	long first = operations;
	cut_at = 0;
	if (setjmp(power_lost) != 0) {
		fail("power lost without a cut");
	}
	boot(phase->action, phase->update_with);
	long total = operations - first;
	if (settle(0) != phase->expected) {
		fail("didn't settle where expected");
	}
	check_outside_banks();

	static u8 after_phase[FLASH_BYTES];
	long recovery = 0;
	for (long cut = 1; cut <= total; ++cut) {
		for (long second = 0; second <= recovery + 1; ++second) {
			set_flash(start);
			cut_at = operations + cut;
			if (setjmp(power_lost) == 0) {
				boot(phase->action, phase->update_with);
				fail("the cut never came");
			}
			memcpy(after_phase, flash, FLASH_BYTES);
			long before = operations;
			int settled = settle(second);
			if (second == 0 && operations - before > recovery) {
				recovery = operations - before;
			}
			if (settled != phase->allowed[0] && settled != phase->allowed[1]) {
				printf("settled on %s\n", settled >= 0 ? kNames[settled] : "nothing");
				fail("settled on an image this phase doesn't allow");
			}
			check_outside_banks();
		}
	}
	printf("ok   %-52s %3ld flash operations, every single and double power cut\n",
	       phase->name, total);
}

// Runs a phase without cuts and keeps the flash it leaves.
static void advance(const phase_t *phase, u8 *state)
{
	set_flash(state);
	cut_at = 0;
	scenario = phase->name;
	if (setjmp(power_lost) != 0) {
		fail("power lost without a cut");
	}
	boot(phase->action, phase->update_with);
	memcpy(state, flash, FLASH_BYTES);
}

// A Keep that fails on a write that won't take, then tried again: the first
// try has already erased this image's own first sector, so the second must
// work from the copy, not copy the damaged sector over it.
static void test_keep_again(const u8 *on_trial, enum image_id id, enum image_id previous)
{
	scenario = "a keep that failed, tried again";
	set_flash(on_trial);
	cut_at = 0;
	if (setjmp(power_lost) != 0) {
		fail("power lost without a cut");
	}
	if (boot(NOTHING, NO_IMAGE) != (int)id) {
		fail("the image on trial didn't start");
	}
	stuck_program = booted_bank + 0x345;
	if (restore_keep(&report) != RESTORE_ERR_OWN_SECTOR_FAILED
	    || restore_keep(&report) != RESTORE_ERR_OWN_SECTOR_FAILED) {
		fail("a keep that couldn't write said it worked");
	}
	u32 bank;
	if (!rom_bank(&bank) || bank_image(bank) != (int)previous) {
		fail("after a failed keep, a restart must go back");
	}
	stuck_program = -1;
	if (restore_keep(&report) != RESTORE_OK || settle(0) != (int)id) {
		fail("the keep didn't work once the flash did");
	}
	check_outside_banks();
	printf("ok   %-52s from bank %05X\n", scenario, booted_bank);
}

// The rescue: an image whose restore failed with an old image still in the
// other bank. The gate erases that bank, then the update goes in as usual.
// This image has to start again after any cut.
static void run_rescue(const u8 *on_trial, enum image_id stuck, enum image_id sent)
{
	static u8 start[FLASH_BYTES];
	scenario = "the rescue, over an old image";
	memcpy(start, on_trial, FLASH_BYTES);
	u32 bank;
	set_flash(start);
	if (!rom_bank(&bank) || bank_image(bank) != (int)stuck) {
		fail("the wrong image would start");
	}
	u32 other = bank == 0 ? BANK_B : BANK_A;
	memset(start + other + 8, 0x12, 4);  // a marker nothing explains
	start[other + 0x2345] ^= 0xFF;       // and an image that must never start

	long total = 0;
	for (long cut = 0; cut <= total; ++cut) {
		set_flash(start);
		long first = operations;
		for (int attempt = 0;; ++attempt) {
			if (attempt == MAX_BOOTS) {
				fail("the rescue never got through");
			}
			cut_at = attempt == 0 && cut ? operations + cut : 0;
			if (setjmp(power_lost) != 0) {
				continue;
			}
			if (!rom_bank(&bank)) {
				fail("nothing boots");
			}
			int id = bank_image(bank);
			booted_bank = bank;
			erasable_count = bank_released = own_sector_copied = 0;
			restore_stock_firmware(&report);
			++runs;
			if (id == (int)sent) {
				break;  // on trial, or its restore resumed: it runs
			}
			if (id != (int)stuck || report.state != RESTORE_FAILED) {
				fail("neither the stuck image nor the rescue runs");
			}
			update(sent);
			if (cut == 0) {
				total = operations - first;
			}
		}
		check_outside_banks();
	}
	printf("ok   %-52s %3ld flash operations, every single power cut\n", scenario, total);
}

int main(void)
{
	make_image(STOCK, STOCK_SIZE);
	make_image(RW1, OUR_SIZE);
	make_image(RW2, OUR_SIZE);
	make_image(RW3, OUR_SIZE);
	set_up();

	static u8 installed[FLASH_BYTES], kept1[FLASH_BYTES], sent2[FLASH_BYTES],
		kept2[FLASH_BYTES], sent3[FLASH_BYTES], kept3[FLASH_BYTES];
	memcpy(installed, flash, FLASH_BYTES);

	const phase_t trial = {"RetroWatch 1 on trial: a restart goes back to stock",
		NOTHING, NO_IMAGE, STOCK, {STOCK, STOCK}};
	const phase_t keep1 = {"keep RetroWatch 1 (second bank)", KEEP, NO_IMAGE, RW1, {STOCK, RW1}};
	const phase_t stock_again = {"RetroWatch 1 goes back to stock", GO_BACK, NO_IMAGE,
		STOCK, {STOCK, RW1}};
	const phase_t send2 = {"RetroWatch 1 takes RetroWatch 2 into bank 0", UPDATE, RW2,
		RW1, {RW1, RW1}};
	const phase_t keep2 = {"keep RetroWatch 2 (bank 0)", KEEP, NO_IMAGE, RW2, {RW1, RW2}};
	const phase_t back2 = {"RetroWatch 2 goes back to RetroWatch 1", GO_BACK, NO_IMAGE,
		RW1, {RW1, RW2}};
	const phase_t send3 = {"RetroWatch 2 takes RetroWatch 3 into the second bank", UPDATE, RW3,
		RW2, {RW2, RW2}};
	const phase_t keep3 = {"keep RetroWatch 3 (second bank)", KEEP, NO_IMAGE, RW3, {RW2, RW3}};
	const phase_t send_stock = {"RetroWatch 3 takes the stock firmware into bank 0", UPDATE,
		STOCK, STOCK, {RW3, STOCK}};

	run_phase(&trial, installed);
	run_phase(&keep1, installed);

	memcpy(kept1, installed, FLASH_BYTES);
	advance(&keep1, kept1);
	run_phase(&stock_again, kept1);
	run_phase(&send2, kept1);

	// An update leaves the new image waiting: its first boot is the next phase.
	memcpy(sent2, kept1, FLASH_BYTES);
	advance(&send2, sent2);
	run_phase(&keep2, sent2);
	test_keep_again(sent2, RW2, RW1);
	run_rescue(sent2, RW2, RW3);

	memcpy(kept2, sent2, FLASH_BYTES);
	advance(&keep2, kept2);
	run_phase(&back2, kept2);
	run_phase(&send3, kept2);

	memcpy(sent3, kept2, FLASH_BYTES);
	advance(&send3, sent3);
	run_phase(&keep3, sent3);
	test_keep_again(sent3, RW3, RW2);
	run_rescue(sent3, RW3, RW1);

	memcpy(kept3, sent3, FLASH_BYTES);
	advance(&keep3, kept3);
	run_phase(&send_stock, kept3);

	printf("all passed: %ld image start-ups simulated\n", runs);
	return 0;
}
