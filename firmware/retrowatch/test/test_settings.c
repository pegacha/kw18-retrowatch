// Host tests for settings.c: settings kept in a simulated flash survive a
// restart, the newest of each kind wins, and unchanged ones write nothing.

#include <stdio.h>

#include "flash_sim.h"
#include "settings.h"

static int failures;

static void check(int ok, const char *what)
{
	if (!ok) {
		printf("FAIL: %s\n", what);
		++failures;
	}
}

// What a replay hands over, in order.
static u8 replayed[32][20];
static int replayed_length[32];
static int replayed_count;

static void collect(const u8 *packet, int length)
{
	if (replayed_count < 32) {
		memcpy(replayed[replayed_count], packet, length);
		replayed_length[replayed_count++] = length;
	}
}

static void restart_and_replay(void)
{
	replayed_count = 0;
	settings_init();
	settings_replay(collect);
}

// Handed over with zeros after it, as the app sends it.
static int replayed_has(const u8 *packet, int length)
{
	u8 padded[20] = {0};
	memcpy(padded, packet, length);
	for (int i = 0; i < replayed_count; ++i) {
		if (replayed_length[i] == 20 && memcmp(replayed[i], padded, 20) == 0) {
			return 1;
		}
	}
	return 0;
}

static void test_kept_and_replaced(void)
{
	flash_sim_erase_all();
	settings_init();
	const u8 alarm0[13] = {0x0D, 0, 1, 7, 30, 1, 1, 1, 1, 1, 0, 0, 0};
	const u8 alarm1[13] = {0x0D, 1, 1, 8, 0, 0, 0, 0, 0, 0, 1, 1, 0};
	const u8 screen10[3] = {0x2A, 1, 10};
	const u8 screen20[3] = {0x2A, 1, 20};
	const u8 query[2] = {0x2A, 0};
	const u8 time_sync[6] = {0x01, 1, 2, 3, 4, 10};
	settings_remember(alarm0, sizeof alarm0);
	settings_remember(alarm1, sizeof alarm1);
	settings_remember(screen10, sizeof screen10);
	settings_remember(query, sizeof query);
	settings_remember(time_sync, sizeof time_sync);
	settings_remember(screen20, sizeof screen20);

	const u8 screens_set[4] = {0x7E, 1, 0x19, 0x00};
	const u8 screens_ask[4] = {0x7E, 0, 0, 0};
	settings_remember(screens_set, sizeof screens_set);
	settings_remember(screens_ask, sizeof screens_ask);
	const u8 message_style[3] = {0x7E, 2, 1};
	settings_remember(message_style, sizeof message_style);

	restart_and_replay();
	check(replayed_count == 5, "five settings are kept");
	check(replayed_has(screens_set, sizeof screens_set), "the screens chosen are kept");
	check(replayed_has(message_style, sizeof message_style), "and beside them how a message shows");
	check(!replayed_has(screens_ask, sizeof screens_ask), "asking for the screens isn't a setting");
	check(replayed_has(alarm0, sizeof alarm0) && replayed_has(alarm1, sizeof alarm1), "each alarm slot is kept");
	check(replayed_has(screen20, sizeof screen20) && !replayed_has(screen10, sizeof screen10),
	      "the newer screen-on time replaces the older");
	check(!replayed_has(query, sizeof query) && !replayed_has(time_sync, sizeof time_sync),
	      "a question or the time isn't a setting");
}

static void test_unchanged_writes_nothing(void)
{
	flash_sim_erase_all();
	settings_init();
	const u8 colours[10] = {0x70, 2, 0, 0, 0, 0, 1, 0x40, 0xFF, 0x60};
	settings_remember(colours, sizeof colours);
	int writes = flash_sim_writes;
	for (int i = 0; i < 50; ++i) {
		settings_remember(colours, sizeof colours);
	}
	check(flash_sim_writes == writes, "the same setting again writes nothing");
	restart_and_replay();
	for (int i = 0; i < replayed_count; ++i) {
		settings_remember(replayed[i], replayed_length[i]);
	}
	check(flash_sim_writes == writes, "a replay writes nothing");
}

static void test_many_changes(void)
{
	flash_sim_erase_all();
	settings_init();
	const u8 hour_format[2] = {0x15, 1};
	settings_remember(hour_format, sizeof hour_format);
	u8 screen[3] = {0x2A, 1, 5};
	for (int i = 0; i < 500; ++i) {
		screen[2] = 5 + i % 26;
		settings_remember(screen, sizeof screen);
	}
	restart_and_replay();
	check(replayed_count == 2, "after many changes, still one of each");
	check(replayed_has(hour_format, sizeof hour_format), "a setting set once survives many records");
	check(replayed_has(screen, sizeof screen), "the last change survives many records");
	for (u32 i = 0; i < 0x78000; ++i) {
		if (flash_sim[i] != 0xFF) {
			check(0, "nothing is written below the settings");
			break;
		}
	}
	for (u32 i = 0x7A000; i < FLASH_SIM_SIZE; ++i) {
		if (flash_sim[i] != 0xFF) {
			check(0, "nothing is written above the settings");
			break;
		}
	}
}

// Every kind of setting at once, each as long as the app sends it.
static int every_setting(u8 packets[32][20])
{
	int count = 0;
	memset(packets, 0, 32 * 20);
	for (int slot = 0; slot < 5; ++slot) {
		u8 *alarm = packets[count++];
		memcpy(alarm, (const u8[]){0x0D, slot, 2, 23, 59, 1, 1, 1, 1, 1, 1, 1, 1}, 13);
		u8 *label = packets[count++];
		memset(label, 'A', 20);
		label[0] = 0x1C;
		label[1] = slot;
	}
	static const u8 kOthers[][20] = {
		{0x02, 180, 0, 80, 0, 0x10, 0x27, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1},
		{0x05, 1},
		{0x08, 8, 7, 0, 0, 9, 1, 18, 1, 1, 0x7F},
		{0x09, 0, 0, 0, 0, 21, 1, 9, 1, 1},
		{0x15, 1},
		{0x1B, 1, 7, 1, 22, 1},
		{0x1D, 0, 1, 5, 21, 25, 12, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1},
		{0x21, 1, 22, 1, 7, 1},
		{0x27, 0, 1, 137, 1, 138, 1, 139, 1, 140, 1, 141, 1, 142, 1, 143, 1, 144, 1},
		{0x2A, 1, 10},
		{0x2C, 0x1D, 0, 'R', 'E', 'T', 'R', 'O', 'W', 'A', 'T', 'C', 'H', '1', '2', '3'},
		{0x31, 1, 1, 137, 1, 138, 1, 139, 1, 140, 1, 141, 1},
		{0x70, 4, 0, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 3, 1, 1, 1},
		{0x7E, 1, 0xFF, 3},
		{0x7E, 2, 2},
	};
	for (unsigned i = 0; i < sizeof kOthers / sizeof kOthers[0]; ++i) {
		memcpy(packets[count++], kOthers[i], 20);
	}
	return count;
}

static void test_every_kind_fits(void)
{
	flash_sim_erase_all();
	settings_init();
	u8 packets[32][20];
	int count = every_setting(packets);
	for (int i = 0; i < count; ++i) {
		settings_remember(packets[i], 20);
	}
	const u8 second_name[20] = {0x2C, 0x1D, 1, 'X'};
	settings_remember(second_name, 20);
	restart_and_replay();
	check(replayed_count == 25 && count == 25, "all 25 kinds are kept at once");
	for (int i = 0; i < count; ++i) {
		check(replayed_has(packets[i], 20), "each as it was sent");
	}
	u8 found[SETTINGS_MAX_PACKET];
	check(settings_find(0x1C, 4, found) && memcmp(found, packets[9], 20) == 0, "the last label is there");
}

// The power goes at every write of a change: the setting is the old one or
// the new one, and all the others are as they were.
static void test_power_cuts(void)
{
	static u8 before[FLASH_SIM_SIZE];
	u8 packets[32][20];
	int count = every_setting(packets);
	const u8 old_time[20] = {0x2A, 1, 10};
	const u8 new_time[20] = {0x2A, 1, 25};
	flash_sim_erase_all();
	settings_init();
	for (int i = 0; i < count; ++i) {
		settings_remember(packets[i], 20);
	}
	int settled = 0;
	for (int start = 0; start < 20; ++start) {  // so some change starts a sector
		memcpy(before, flash_sim, sizeof before);
		for (int cut = 1; cut < 60; ++cut) {
			memcpy(flash_sim, before, sizeof before);
			settings_init();
			flash_sim_cut_at(cut);
			settings_remember(new_time, 20);
			flash_sim_power_on();
			restart_and_replay();
			int ok = replayed_count == 25 && (replayed_has(old_time, 20) || replayed_has(new_time, 20));
			for (int i = 0; i < count; ++i) {
				ok = ok && (packets[i][0] == 0x2A || replayed_has(packets[i], 20));
			}
			check(ok, "a power cut while saving loses nothing");
			settings_remember(new_time, 20);
			restart_and_replay();
			settled += replayed_has(new_time, 20);
		}
		settings_remember(start % 2 ? old_time : new_time, 20);
		settings_remember(old_time, 20);
	}
	check(settled == 20 * 59, "and the change can be made again");
}

static void test_clear(void)
{
	flash_sim_erase_all();
	settings_init();
	const u8 hour_format[2] = {0x15, 1};
	settings_remember(hour_format, sizeof hour_format);
	check(settings_clear(), "the settings clear");
	restart_and_replay();
	check(replayed_count == 0, "nothing is kept after clearing");
}

int main(void)
{
	test_kept_and_replaced();
	test_unchanged_writes_nothing();
	test_many_changes();
	test_every_kind_fits();
	test_power_cuts();
	test_clear();
	if (failures) {
		printf("test_settings: %d failures\n", failures);
		return 1;
	}
	printf("test_settings: all passed\n");
	return 0;
}
