// Host test for putting RetroWatch on the KW18 over SWS (tools/swsdump,
// swsflash.py): runs the real restore.c, built with RetroWatch's signature,
// against the very flash that script writes, made from the watch's own dump.
//
// The model of the flash, the boot ROM and the SDK's update is the one in
// test_update_path.c. The images are the real ones: the stock firmware from
// the dump, and the packed RetroWatch image with its real layout (backup
// area 0xF000-0x11FFF, so its backup header lands on a 64 KB boundary). The
// rest of the flash is the KW18's: the stock graphics and data that made
// RetroWatch 13's start-up search find three "previous images".
//
// From the written flash, every phase has to hold through every single and
// double power cut: RetroWatch on trial (a restart brings stock back), kept,
// taking an update into bank 0, that update kept (the search from bank 0
// over the KW18's data), going back, and the stock firmware sent back in.
//
// With --rescue it starts instead from a flash read off the watch with a
// RetroWatch stuck in rescue mode (its update gate open, its banks unknown),
// and checks that sending a fixed image puts the watch right: the SDK's
// rescue write into bank 0, the new image's first start, and its keep.
//
// With --update it starts from a flash read off the watch with a kept
// RetroWatch, and sends it the next image the normal way: the update gate's
// preparation, the SDK's update into the other bank, the new image's first
// start and its keep.
//
// Build and run: make test-kw18, test-kw18-next, test-kw18-rescue or
// test-kw18-update in firmware/common.

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tl_common.h"

static u32 host_image_offset(const void *pointer);
#define IMAGE_OFFSET(pointer) host_image_offset(pointer)
#include "../restore.c"

#define FLASH_BYTES     0x80000
#define BANK_A          0
#define BANK_B          0x20000
#define BANK_ROOM       0x1C000
#define MAX_BOOTS       8

enum image_id { STOCK, RW, RW_NEXT, IMAGE_COUNT, NO_IMAGE = -1 };
static const char *const kNames[IMAGE_COUNT] = {"stock", "RetroWatch", "the next RetroWatch"};

u32 reg_tmr_ctrl;
u8 reg_tmr_sta;

static u8 flash[FLASH_BYTES];
static u8 written[FLASH_BYTES];    // as swsflash.py leaves it
static u8 images[IMAGE_COUNT][BANK_ROOM];
static u32 image_size[IMAGE_COUNT];

static u32 booted_bank;
static long operations;
static long cut_at;
static jmp_buf power_lost;
static unsigned random_state = 2026;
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

// Where kSignature and backup_area sit in each of our images: found in
// them, since they move from version to version. `running` is the image
// restore.c runs as.
static u32 signature_at[IMAGE_COUNT];
static u32 backup_at[IMAGE_COUNT];
static enum image_id running;

static u32 host_image_offset(const void *pointer)
{
	if (pointer == kSignature) {
		return signature_at[running];
	}
	if (pointer == backup_area) {
		return backup_at[running];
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

static void load(const char *path, u8 *buffer, u32 size, u32 *actual)
{
	FILE *file = fopen(path, "rb");
	if (file == NULL) {
		printf("can't open %s\n", path);
		exit(1);
	}
	*actual = fread(buffer, 1, size, file);
	fclose(file);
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
			if (id != STOCK && i >= backup_at[id] && i < backup_at[id] + 0x3000) {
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

static void forget_images(void)
{
	image_known[0] = image_known[1] = 0;
}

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
	forget_images();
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
		if (!in_a_bank(address) && flash[address] != written[address]) {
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
		flash[addr + i] &= buf[i];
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

enum action { NOTHING, KEEP, GO_BACK, UPDATE, RESCUE };

static restore_report_t report;

// The SDK's update, as otaWrite() and ota_set_flag() do it: every page, the
// first page's flag byte left blank, then the new image's flag, then the old
// bank's marker zeroed (bank 0, or the boot address when the update went to
// bank 0).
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

static int rescuing;  // RetroWatch (the stuck image) may start in rescue mode

// The update gate's steps: release the other bank, erase it, then the SDK.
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

// From 33 on, a stuck image prepares its other bank the same way, so its
// rescue is an update. Before that the SDK wrote with no erase first, so a
// rescue only ever went into a bank that happened to be blank.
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
	running = id;
	erasable_count = 0;  // a fresh boot: the statics start over
	bank_released = 0;
	own_sector_copied = 0;
	restore_stock_firmware(&report);
	++runs;
	if (report.state == RESTORE_FAILED && !(rescuing && id == RW)) {
		printf("error %d\n", report.error);
		fail("the restore gave up on the KW18's flash");
	}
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
	case RESCUE:
		if (report.state != RESTORE_FAILED || report.banks_known) {
			fail("not in rescue mode with its banks unknown");
		}
		update(update_with);
		break;
	case NOTHING:
		break;
	}
	return id;
}

// Restarts until the stock firmware or a kept image of ours starts without
// writing anything. cut is an operation count into the first restart.
static int settle(long cut)
{
	for (int attempt = 0; attempt < MAX_BOOTS; ++attempt) {
		cut_at = attempt == 0 && cut ? operations + cut : 0;
		if (setjmp(power_lost) != 0) {
			continue;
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

typedef struct {
	const char *name;
	enum action action;
	enum image_id update_with;
	int expected;
	int allowed[2];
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

	long recovery = 0;
	for (long cut = 1; cut <= total; ++cut) {
		for (long second = 0; second <= recovery + 1; ++second) {
			set_flash(start);
			cut_at = operations + cut;
			if (setjmp(power_lost) == 0) {
				boot(phase->action, phase->update_with);
				fail("the cut never came");
			}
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
	printf("ok   %-48s %4ld flash operations, every single and double power cut\n",
	       phase->name, total);
}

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

// Finds an image's signature and backup area (its first three blank,
// sector-aligned sectors).
static void find_layout(enum image_id id)
{
	signature_at[id] = backup_at[id] = 0;
	for (u32 at = 0; at + sizeof kSignature <= image_size[id]; ++at) {
		if (memcmp(images[id] + at, kSignature, sizeof kSignature) == 0) {
			signature_at[id] = at;
			break;
		}
	}
	for (u32 at = SECTOR_SIZE; at + 3 * SECTOR_SIZE <= image_size[id] && !backup_at[id]; at += SECTOR_SIZE) {
		u32 blank = 0;
		while (blank < 3 * SECTOR_SIZE && images[id][at + blank] == 0xFF) {
			++blank;
		}
		if (blank == 3 * SECTOR_SIZE) {
			backup_at[id] = at;
		}
	}
	if (signature_at[id] == 0 || backup_at[id] == 0) {
		fail("an image has no RetroWatch signature or backup area");
	}
	printf("%s: signature at %05X, backup area at %05X\n", kNames[id], signature_at[id], backup_at[id]);
}

// ---------------------------------------------------------------------------
// The rescue.

// Restarts as the owner would: whenever the stuck image comes back, the app
// sends the rescue image again. Done when the rescue image runs, on trial
// (when that's enough) or kept with nothing left to write.
static int settle_rescue(long cut, int want_kept)
{
	for (int attempt = 0; attempt < MAX_BOOTS; ++attempt) {
		cut_at = attempt == 0 && cut ? operations + cut : 0;
		if (setjmp(power_lost) != 0) {
			continue;
		}
		long before = operations;
		int id = boot(NOTHING, NO_IMAGE);
		if (id == RW && report.state == RESTORE_FAILED) {
			if (report.banks_known) {
				fail("stuck, and the update gate stays shut");
			}
			update(RW_NEXT);
			continue;
		}
		if (id == RW_NEXT && report.state == RESTORE_KEPT && operations == before) {
			cut_at = 0;
			return id;
		}
		if (id == RW_NEXT && report.state == RESTORE_DONE && !want_kept) {
			cut_at = 0;
			return id;
		}
		if (id != RW && id != RW_NEXT) {
			fail("an image other than RetroWatch started");
		}
	}
	fail("the rescue image never ran");
	return NO_IMAGE;
}

// One step from `start`, then with a power cut at every flash operation of
// it, and with double_cuts, again at every operation of the restart after.
// Each way the rescue image has to end up running.
static void run_rescue_phase(const char *name, const u8 *start, enum action action,
                             int want_kept, int double_cuts)
{
	scenario = name;
	set_flash(start);
	long first = operations;
	cut_at = 0;
	if (setjmp(power_lost) != 0) {
		fail("power lost without a cut");
	}
	boot(action, RW_NEXT);
	long total = operations - first;
	if (settle_rescue(0, want_kept) != RW_NEXT) {
		fail("the rescue image didn't run");
	}
	check_outside_banks();

	long recovery = 0;
	for (long cut = 1; cut <= total; ++cut) {
		long seconds = double_cuts ? recovery + 1 : 0;
		for (long second = 0; second <= seconds; ++second) {
			set_flash(start);
			cut_at = operations + cut;
			if (setjmp(power_lost) == 0) {
				boot(action, RW_NEXT);
				fail("the cut never came");
			}
			long before = operations;
			settle_rescue(second, 0);
			if (second == 0 && operations - before > recovery) {
				recovery = operations - before;
			}
			check_outside_banks();
		}
	}
	printf("ok   %-48s %5ld flash operations, every %s power cut\n",
	       name, total, double_cuts ? "single and double" : "single");
}

static int rescue(char **paths)
{
	u32 size;
	load(paths[0], written, FLASH_BYTES, &size);
	if (size != FLASH_BYTES) {
		fail("the watch's flash isn't 512 KB");
	}
	load(paths[1], images[RW], BANK_ROOM, &image_size[RW]);
	find_layout(RW);
	load(paths[3], images[RW_NEXT], BANK_ROOM, &image_size[RW_NEXT]);
	find_layout(RW_NEXT);
	static u8 original[FLASH_BYTES];
	load(paths[2], original, FLASH_BYTES, &size);
	image_size[STOCK] = original[0x18] | original[0x19] << 8 | original[0x1A] << 16;
	memcpy(images[STOCK], original, image_size[STOCK]);
	memcpy(images[STOCK] + 8, "KNLT", 4);
	rescuing = 1;

	// The model must see what the watch reports: stuck, error 10, no banks.
	scenario = "the watch as read";
	set_flash(written);
	cut_at = 0;
	if (setjmp(power_lost) != 0) {
		fail("power lost without a cut");
	}
	long before = operations;
	if (boot(NOTHING, NO_IMAGE) != RW || booted_bank != BANK_B) {
		fail("the read flash doesn't start the stuck RetroWatch from the second bank");
	}
	if (report.state != RESTORE_FAILED || report.error != RESTORE_ERR_BACKUP_HEADER_INVALID
	    || report.banks_known || operations != before) {
		printf("state %d error %d banks known %d\n", report.state, report.error, report.banks_known);
		fail("the model doesn't see what the watch reports");
	}
	printf("ok   %-48s stuck, error 10, banks unknown, nothing written\n", scenario);

	static u8 rescued[FLASH_BYTES], kept[FLASH_BYTES];
	run_rescue_phase("the rescue into bank 0", written, RESCUE, 0, 0);

	const phase_t send = {"the rescue into bank 0", RESCUE, RW_NEXT, RW_NEXT, {RW_NEXT, RW_NEXT}};
	memcpy(rescued, written, FLASH_BYTES);
	advance(&send, rescued);
	run_rescue_phase("the rescue image's first start", rescued, NOTHING, 0, 1);

	// Kept while it runs on trial, in that first start: a restart would hand
	// the watch back to the stuck image, which is never to be kept.
	run_rescue_phase("keep the rescue image in its first start", rescued, KEEP, 1, 1);

	const phase_t keep = {"keep the rescue image in its first start", KEEP, NO_IMAGE, RW_NEXT, {RW_NEXT, RW_NEXT}};
	memcpy(kept, rescued, FLASH_BYTES);
	advance(&keep, kept);
	if (running != RW_NEXT || report.state != RESTORE_KEPT) {
		fail("the rescue image wasn't the one kept");
	}
	set_flash(kept);
	scenario = "the kept rescue image restarts";
	if (settle(0) != RW_NEXT || report.state != RESTORE_KEPT) {
		fail("the kept rescue image didn't start kept");
	}
	printf("ok   %-48s kept, from bank 0, nothing written\n", scenario);

	printf("all passed: %ld image start-ups from the watch's own flash\n", runs);
	return 0;
}

// ---------------------------------------------------------------------------
// The normal update, from the watch as read.

static int update_from_watch(char **paths)
{
	u32 size;
	load(paths[0], written, FLASH_BYTES, &size);
	if (size != FLASH_BYTES) {
		fail("the watch's flash isn't 512 KB");
	}
	plant_lookalikes(written);
	// The packed image gives the layout; the watch's copy carries the identity
	// the app wrote in, so the bytes come from the flash. The next image is
	// the one given; when it's the same file sent again, one code byte
	// differs here only so that the model can tell the two copies apart (the
	// restore never reads code).
	load(paths[1], images[RW], BANK_ROOM, &image_size[RW]);
	find_layout(RW);
	u32 bank;
	set_flash(written);
	if (!rom_bank(&bank)) {
		fail("nothing on the read flash would boot");
	}
	for (u32 i = 0; i < image_size[RW]; ++i) {
		int ours = (i >= 8 && i < 12) || (i >= backup_at[RW] && i < backup_at[RW] + 0x3000);
		if (!ours) {
			images[RW][i] = written[bank + i];
		}
	}
	load(paths[3], images[RW_NEXT], BANK_ROOM, &image_size[RW_NEXT]);
	find_layout(RW_NEXT);
	if (image_size[RW_NEXT] == image_size[RW] && memcmp(images[RW_NEXT] + 0x100, images[RW] + 0x100, 0x100) == 0) {
		images[RW_NEXT][0x100] ^= 0x01;
	}
	static u8 original[FLASH_BYTES];
	load(paths[2], original, FLASH_BYTES, &size);
	image_size[STOCK] = original[0x18] | original[0x19] << 8 | original[0x1A] << 16;
	memcpy(images[STOCK], original, image_size[STOCK]);
	memcpy(images[STOCK] + 8, "KNLT", 4);

	scenario = "the watch as read";
	cut_at = 0;
	if (setjmp(power_lost) != 0) {
		fail("power lost without a cut");
	}
	long before = operations;
	if (boot(NOTHING, NO_IMAGE) != RW || report.state != RESTORE_KEPT || operations != before) {
		fail("the read flash doesn't start a kept RetroWatch without writing");
	}
	printf("ok   %-48s kept, from %05X, nothing written\n", scenario, booted_bank);

	static u8 sent[FLASH_BYTES], kept[FLASH_BYTES];
	const phase_t send = {"the update into the other bank", UPDATE, RW_NEXT, RW, {RW, RW}};
	const phase_t keep = {"keep the update", KEEP, NO_IMAGE, RW_NEXT, {RW, RW_NEXT}};
	run_phase(&send, written);
	memcpy(sent, written, FLASH_BYTES);
	advance(&send, sent);
	run_phase(&keep, sent);
	memcpy(kept, sent, FLASH_BYTES);
	advance(&keep, kept);

	set_flash(kept);
	scenario = "the kept update restarts";
	if (settle(0) != RW_NEXT || report.state != RESTORE_KEPT) {
		fail("the kept update didn't start kept");
	}
	printf("ok   %-48s kept, from %05X, nothing written\n", scenario, booted_bank);
	printf("all passed: %ld image start-ups from the watch's own flash\n", runs);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 6 && strcmp(argv[1], "--rescue") == 0) {
		return rescue(argv + 2);
	}
	if (argc == 6 && strcmp(argv[1], "--update") == 0) {
		return update_from_watch(argv + 2);
	}
	if (argc != 4 && argc != 5) {
		printf("usage: %s TARGET_FLASH RETROWATCH_IMAGE ORIGINAL_DUMP [NEXT_IMAGE]\n"
		       "       %s --rescue WATCH_FLASH STUCK_IMAGE ORIGINAL_DUMP RESCUE_IMAGE\n"
		       "       %s --update WATCH_FLASH RUNNING_IMAGE ORIGINAL_DUMP NEXT_IMAGE\n", argv[0], argv[0], argv[0]);
		return 1;
	}
	u32 size;
	load(argv[1], written, FLASH_BYTES, &size);
	if (size != FLASH_BYTES) {
		fail("the target flash isn't 512 KB");
	}
	plant_lookalikes(written);
	load(argv[2], images[RW], BANK_ROOM, &image_size[RW]);
	find_layout(RW);
	static u8 original[FLASH_BYTES];
	load(argv[3], original, FLASH_BYTES, &size);
	image_size[STOCK] = original[0x18] | original[0x19] << 8 | original[0x1A] << 16;
	memcpy(images[STOCK], original, image_size[STOCK]);
	memcpy(images[STOCK] + 8, "KNLT", 4);

	// The next RetroWatch: the image given, or this one's layout with
	// different code.
	if (argc == 5) {
		load(argv[4], images[RW_NEXT], BANK_ROOM, &image_size[RW_NEXT]);
		find_layout(RW_NEXT);
	} else {
		image_size[RW_NEXT] = image_size[RW];
		memcpy(images[RW_NEXT], images[RW], image_size[RW]);
		for (u32 i = 0x100; i < backup_at[RW]; ++i) {
			images[RW_NEXT][i] ^= 0x5A;
		}
		signature_at[RW_NEXT] = signature_at[RW];
		backup_at[RW_NEXT] = backup_at[RW];
	}

	scenario = "the written flash";
	set_flash(written);
	check_bootable();
	u32 bank;
	if (!rom_bank(&bank) || bank != BANK_B || complete_image(BANK_B) != RW) {
		fail("the written flash doesn't start RetroWatch from the second bank");
	}

	static u8 kept[FLASH_BYTES], sent[FLASH_BYTES], kept_next[FLASH_BYTES];
	const phase_t trial = {"RetroWatch on trial: a restart goes back to stock",
		NOTHING, NO_IMAGE, STOCK, {STOCK, STOCK}};
	const phase_t keep = {"keep RetroWatch (second bank)", KEEP, NO_IMAGE, RW, {STOCK, RW}};
	const phase_t send = {"RetroWatch takes the next one into bank 0", UPDATE, RW_NEXT,
		RW, {RW, RW}};
	const phase_t keep_next = {"keep the next one (bank 0, searches the flash)", KEEP, NO_IMAGE,
		RW_NEXT, {RW, RW_NEXT}};
	const phase_t back = {"the next one goes back", GO_BACK, NO_IMAGE, RW, {RW, RW_NEXT}};
	const phase_t stock_back = {"the next one takes stock into the second bank", UPDATE, STOCK,
		STOCK, {RW_NEXT, STOCK}};

	run_phase(&trial, written);
	run_phase(&keep, written);

	memcpy(kept, written, FLASH_BYTES);
	advance(&keep, kept);
	run_phase(&send, kept);

	memcpy(sent, kept, FLASH_BYTES);
	advance(&send, sent);
	run_phase(&keep_next, sent);

	memcpy(kept_next, sent, FLASH_BYTES);
	advance(&keep_next, kept_next);
	run_phase(&back, kept_next);
	run_phase(&stock_back, kept_next);

	printf("all passed: %ld image start-ups on the KW18's flash\n", runs);
	return 0;
}
