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

static int replayed_has(const u8 *packet, int length)
{
	for (int i = 0; i < replayed_count; ++i) {
		if (replayed_length[i] == length && memcmp(replayed[i], packet, length) == 0) {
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

	restart_and_replay();
	check(replayed_count == 4, "four settings are kept");
	check(replayed_has(screens_set, sizeof screens_set), "the screens chosen are kept");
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
	test_clear();
	if (failures) {
		printf("test_settings: %d failures\n", failures);
		return 1;
	}
	printf("test_settings: all passed\n");
	return 0;
}
