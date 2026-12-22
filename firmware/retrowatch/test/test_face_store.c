// Host tests for face_store.c: a face sent into a simulated flash, taken
// over only once whole and checked; one cut short leaves the face before;
// the two slots take turns; nothing is written outside them.

#include <stdio.h>
#include <stdlib.h>

#include "face.h"
#include "face_builtin.h"
#include "face_store.h"
#include "flash_sim.h"

static int failures;
static u32 now;

static void check(int ok, const char *what)
{
	if (!ok) {
		printf("FAIL: %s\n", what);
		++failures;
	}
}

u32 clock_time(void)
{
	return now;
}

int clock_time_exceed(u32 ref, u32 us)
{
	return (u32)(now - ref) > us * 16;
}

void lcd_area_begin(int x, int y, int width, int height) {}
void lcd_area_pixels(const u16 *pixels, int count) {}
void lcd_area_end(void) {}

static int battery_ok = 1;

static int battery(void)
{
	return battery_ok;
}

// Lets the main loop erase every sector the transfer needs.
static void erase_all(void)
{
	u32 erased, needed;
	for (int pass = 0; pass < 100; ++pass) {
		now += 200000 * 16;
		face_store_poll();
		face_store_progress(&erased, &needed);
		if (erased == needed) {
			return;
		}
	}
}

static int draw_new_faces = 1;  // 0: the watch restarts before it has drawn one

// Sends `size` bytes of `face` as the app does: 16 at a time, the last
// packet padded. Stops after `packets` if that's not -1.
static int send(const u8 *face, u32 size, int packets)
{
	if (face_store_begin(size) != FACE_STORE_OK) {
		return -1;
	}
	erase_all();
	for (u32 offset = 0, sent = 0; offset < size; offset += 16, ++sent) {
		if (packets >= 0 && (int)sent == packets) {
			return -2;
		}
		u8 packet[16] = {0};
		memcpy(packet, face + offset, size - offset < 16 ? size - offset : 16);
		if (face_store_write(offset, packet, 16) != FACE_STORE_OK) {
			return -3;
		}
	}
	int result = face_store_finish();
	if (result == FACE_STORE_OK && draw_new_faces) {
		face_store_drawn();
	}
	return result;
}

// The built-in face with another background colour, so faces can be told apart.
static u8 variant[0x10000];

static const u8 *make_variant(u8 red)
{
	memcpy(variant, face_builtin, face_builtin_size);
	variant[16] = red;
	u32 crc = 0xFFFFFFFF;
	for (u32 i = 0; i < face_builtin_size; ++i) {
		crc ^= (i >= 12 && i < 16) ? 0 : variant[i];
		for (int bit = 0; bit < 8; ++bit) {
			crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
		}
	}
	crc = ~crc;
	memcpy(variant + 12, &crc, 4);
	return variant;
}

static u16 red_to_565(u8 red)
{
	return (red >> 3) << 11;
}

static void outside_untouched(const char *what)
{
	for (u32 i = 0; i < FLASH_SIM_SIZE; ++i) {
		int in_slots = i >= FACE_SLOT_A && i < FACE_SLOT_B + FACE_SLOT_SIZE;
		if (!in_slots && flash_sim[i] != 0xFF) {
			check(0, what);
			return;
		}
	}
}

static void start_watch(void)
{
	face_load(face_builtin, 0, face_builtin_size);
	face_store_load();
}

static void test_transfer(void)
{
	flash_sim_erase_all();
	face_store_set_write_check(battery);
	start_watch();
	check(!face_store_in_use(), "no stored face at first");
	check(send(make_variant(0x80), face_builtin_size, -1) == FACE_STORE_OK, "a face is sent");
	check(face_store_in_use() && face_background() == red_to_565(0x80), "it's drawn at once");
	start_watch();
	check(face_store_in_use() && face_background() == red_to_565(0x80), "it's drawn after a restart");
	outside_untouched("nothing is written outside the face slots");

	// Then another: into the other slot, and it wins.
	check(send(make_variant(0x40), face_builtin_size, -1) == FACE_STORE_OK, "a second face is sent");
	start_watch();
	check(face_background() == red_to_565(0x40), "the newer face wins after a restart");
	check(send(make_variant(0x20), face_builtin_size, -1) == FACE_STORE_OK, "a third face is sent");
	start_watch();
	check(face_background() == red_to_565(0x20), "the slots take turns");
	outside_untouched("still nothing outside the face slots");
}

static void test_cut_short(void)
{
	flash_sim_erase_all();
	start_watch();
	send(make_variant(0x80), face_builtin_size, -1);
	int packets = (face_builtin_size + 15) / 16;
	for (int stop = 0; stop <= packets; stop += 7) {
		send(make_variant(0x40), face_builtin_size, stop);
		start_watch();
		check(face_store_in_use() && face_background() == red_to_565(0x80),
		      "a transfer cut short leaves the face before it");
	}
	check(face_store_finish() != FACE_STORE_OK, "finishing an unfinished transfer is refused");
}

static void test_refusals(void)
{
	flash_sim_erase_all();
	start_watch();
	check(face_store_begin(0) == FACE_STORE_BAD_SIZE, "an empty face is refused");
	check(face_store_begin(FACE_SLOT_SIZE) == FACE_STORE_BAD_SIZE, "a face bigger than a slot is refused");
	battery_ok = 0;
	check(face_store_begin(face_builtin_size) == FACE_STORE_BATTERY_LOW, "no transfer on a low battery");
	battery_ok = 1;
	check(face_store_write(0, face_builtin, 16) == FACE_STORE_OUT_OF_ORDER, "no bytes before a transfer starts");

	face_store_begin(face_builtin_size);
	check(face_store_write(0, face_builtin, 16) == FACE_STORE_OUT_OF_ORDER, "no bytes before the slot is erased");
	erase_all();
	check(face_store_write(16, face_builtin + 16, 16) == FACE_STORE_OUT_OF_ORDER, "bytes out of order are refused");
	check(face_store_received() == 0, "and the watch says where it is");
	check(face_store_write(0, face_builtin, 16) == FACE_STORE_OK, "the right bytes go in");
	check(face_store_finish() == FACE_STORE_INCOMPLETE, "finishing early is refused");

	u8 broken[0x10000];
	memcpy(broken, face_builtin, face_builtin_size);
	broken[face_builtin_size - 1] ^= 1;
	check(send(broken, face_builtin_size, -1) == FACE_STORE_BAD_FACE + FACE_BAD_CRC, "a broken face is refused");
	start_watch();
	check(!face_store_in_use(), "and never used");
}

static void test_restart_while_drawing(void)
{
	flash_sim_erase_all();
	start_watch();
	send(make_variant(0x80), face_builtin_size, -1);
	draw_new_faces = 0;
	check(send(make_variant(0x40), face_builtin_size, -1) == FACE_STORE_OK, "a second face is taken");
	draw_new_faces = 1;
	check(face_background() == red_to_565(0x40), "and drawn");
	start_watch();
	check(face_background() == red_to_565(0x80), "if that restarted the watch, the one before is back");
	check(send(make_variant(0x20), face_builtin_size, -1) == FACE_STORE_OK, "and another can be sent");
	start_watch();
	check(face_background() == red_to_565(0x20), "and stays");
}

static void test_low_battery(void)
{
	flash_sim_erase_all();
	start_watch();
	face_store_begin(face_builtin_size);
	battery_ok = 0;
	for (int pass = 0; pass < 5; ++pass) {
		now += 200000 * 16;
		face_store_poll();
	}
	check(flash_sim_writes == 0, "nothing is erased once the battery is low");
	battery_ok = 1;
	check(send(make_variant(0x80), face_builtin_size, -1) == FACE_STORE_OK, "it goes in after charging");
	battery_ok = 0;
	int writes = flash_sim_writes;
	check(face_store_forget() == FACE_STORE_BATTERY_LOW && flash_sim_writes == writes && face_store_in_use(),
	      "nor is a face forgotten");
	battery_ok = 1;
	check(face_store_forget() == FACE_STORE_OK && !face_store_in_use(), "that waits for the battery too");
}

static void test_forget(void)
{
	flash_sim_erase_all();
	start_watch();
	send(make_variant(0x80), face_builtin_size, -1);
	send(make_variant(0x40), face_builtin_size, -1);
	face_store_forget();
	check(!face_store_in_use(), "forgotten: the built-in face");
	start_watch();
	check(!face_store_in_use(), "and still after a restart");
	check(send(make_variant(0x20), face_builtin_size, -1) == FACE_STORE_OK, "a face can be sent after");
	start_watch();
	check(face_background() == red_to_565(0x20), "and it's drawn");
}

int main(void)
{
	test_transfer();
	test_cut_short();
	test_refusals();
	test_restart_while_drawing();
	test_low_battery();
	test_forget();
	if (failures) {
		printf("test_face_store: %d failures\n", failures);
		return 1;
	}
	printf("test_face_store: all passed\n");
	return 0;
}
