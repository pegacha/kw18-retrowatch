// Host test of face.c: draws the built-in face into a frame buffer and
// compares it with the frames firmware/faces/make_digital.py made from the
// stock firmware's own pictures; loads it from a simulated flash; then feeds
// face_load broken files, and faces changed at random, none of which may
// draw outside the screen.
//
// Run from firmware/retrowatch: make test

#include <stdio.h>
#include <stdlib.h>

#include "face.h"
#include "face_builtin.h"
#include "lcd.h"

#define WIDTH  160
#define HEIGHT 80
#define FRAMES "../faces/test/"

static u16 screen[HEIGHT][WIDTH];
static int failures;
static int off_screen_draws;

// ---------------------------------------------------------------------------
// The LCD, as a frame buffer, and the flash.

static int area_x, area_y, area_width, area_height, area_filled = -1;

void lcd_area_begin(int x, int y, int width, int height)
{
	if (area_filled >= 0 || x < 0 || y < 0 || width < 1 || height < 1 || x + width > WIDTH || y + height > HEIGHT) {
		++off_screen_draws;
	}
	area_x = x;
	area_y = y;
	area_width = width;
	area_height = height;
	area_filled = 0;
}

void lcd_area_pixels(const u16 *pixels, int count)
{
	for (int i = 0; i < count; ++i, ++area_filled) {
		int x = area_x + area_filled % area_width;
		int y = area_y + area_filled / area_width;
		if (area_filled >= area_width * area_height || x >= WIDTH || y >= HEIGHT) {
			++off_screen_draws;
			continue;
		}
		screen[y][x] = pixels[i];
	}
}

void lcd_area_end(void)
{
	if (area_filled != area_width * area_height) {
		++off_screen_draws;  // an area not filled exactly
	}
	area_filled = -1;
}

#define FLASH_FACE 0x3C000
static u8 flash[0x80000];

void records_flash_read(u32 address, u32 length, u8 *out)
{
	if (address + length > sizeof flash) {
		printf("FAIL: flash read past the end\n");
		exit(1);
	}
	memcpy(out, flash + address, length);
}

// ---------------------------------------------------------------------------

static void check(int ok, const char *what)
{
	if (!ok) {
		printf("FAIL: %s\n", what);
		++failures;
	}
}

static u8 *read_file(const char *path, long *size)
{
	FILE *file = fopen(path, "rb");
	if (!file) {
		printf("FAIL: can't open %s\n", path);
		exit(1);
	}
	fseek(file, 0, SEEK_END);
	*size = ftell(file);
	fseek(file, 0, SEEK_SET);
	u8 *data = malloc(*size + 1);
	if (fread(data, 1, *size, file) != (size_t)*size) {
		printf("FAIL: can't read %s\n", path);
		exit(1);
	}
	data[*size] = 0;
	fclose(file);
	return data;
}

static long number_after(const char *text, const char *key)
{
	char pattern[32];
	snprintf(pattern, sizeof pattern, "\n%s=", key);
	const char *at = strstr(text, pattern);
	if (!at) {
		printf("FAIL: no %s in the test case\n", key);
		exit(1);
	}
	return strtol(at + strlen(pattern), NULL, 10);
}

// Reads a test case written by make_digital.py into values and a colour.
static void read_case(const char *name, face_values_t *values, u32 *colour)
{
	char path[128];
	long size;
	snprintf(path, sizeof path, FRAMES "%s.txt", name);
	char *raw = (char *)read_file(path, &size);
	char text[1024] = "\n";
	strncat(text, raw, sizeof text - 2);
	free(raw);

	*colour = strtoul(strstr(text, "colour=") + 7, NULL, 16);
	memset(values, 0, sizeof *values);
	values->hour = number_after(text, "hour");
	values->minute = number_after(text, "minute");
	values->second = number_after(text, "second");
	values->month = number_after(text, "month");
	values->day = number_after(text, "day");
	values->steps = number_after(text, "steps");
	values->battery = number_after(text, "battery");
	values->bluetooth = number_after(text, "connected");
	values->charging = number_after(text, "charging");
	values->weather = number_after(text, "weather");
	values->celsius = number_after(text, "celsius");
	values->fahrenheit = number_after(text, "fahrenheit");
	values->has_weather = number_after(text, "has_weather");
}

static int compare_with_frame_at(const char *base)
{
	char path[160];
	long size;
	snprintf(path, sizeof path, "%s.rgb565", base);
	u8 *frame = read_file(path, &size);
	if (size != WIDTH * HEIGHT * 2) {
		printf("FAIL: %s is %ld bytes\n", path, size);
		exit(1);
	}
	int wrong = 0;
	for (int y = 0; y < HEIGHT; ++y) {
		for (int x = 0; x < WIDTH; ++x) {
			u16 want = frame[(y * WIDTH + x) * 2] | frame[(y * WIDTH + x) * 2 + 1] << 8;
			if (screen[y][x] != want) {
				if (wrong < 5) {
					printf("  %s: (%d,%d) is %04X, should be %04X\n", base, x, y, screen[y][x], want);
				}
				++wrong;
			}
		}
	}
	free(frame);
	return wrong;
}

static int compare_with_frame(const char *name)
{
	char base[128];
	snprintf(base, sizeof base, FRAMES "%s", name);
	return compare_with_frame_at(base);
}

static void clear(u16 colour)
{
	for (int y = 0; y < HEIGHT; ++y) {
		for (int x = 0; x < WIDTH; ++x) {
			screen[y][x] = colour;
		}
	}
}

// Each test case, drawn whole on a clear screen.
static void test_frames(void)
{
	static const char *const kCases[] = {"default", "orange", "no-weather"};
	for (unsigned i = 0; i < sizeof kCases / sizeof kCases[0]; ++i) {
		face_values_t values;
		u32 colour;
		read_case(kCases[i], &values, &colour);
		check(face_load(face_builtin, 0, face_builtin_size) == FACE_OK, "the built-in face loads");
		check(face_set_colour(1, colour), "colour 1 can be set");
		clear(face_background());
		face_draw(&values, 1);
		char what[64];
		snprintf(what, sizeof what, "%s matches its frame", kCases[i]);
		check(compare_with_frame(kCases[i]) == 0, what);
	}
}

// Drawing only what changed, from another frame, ends up the same as
// drawing everything.
static void test_changes_only(void)
{
	static const char *const kCases[] = {"no-weather", "orange", "default", "no-weather"};
	face_values_t values;
	u32 colour;
	read_case(kCases[0], &values, &colour);
	face_load(face_builtin, 0, face_builtin_size);
	face_set_colour(1, colour);
	clear(face_background());
	face_draw(&values, 1);
	for (unsigned i = 1; i < sizeof kCases / sizeof kCases[0]; ++i) {
		read_case(kCases[i], &values, &colour);
		face_set_colour(1, colour);
		face_draw(&values, 0);
		char what[64];
		snprintf(what, sizeof what, "%s drawn over another frame", kCases[i]);
		check(compare_with_frame(kCases[i]) == 0, what);
	}

	// Same colour, one second later: only the seconds and the colon change.
	read_case("default", &values, &colour);
	face_set_colour(1, colour);
	face_draw(&values, 0);
	static u16 before[HEIGHT][WIDTH];
	memcpy(before, screen, sizeof screen);
	values.second += 1;
	face_draw(&values, 0);
	int changed_outside = 0;
	for (int y = 0; y < HEIGHT; ++y) {
		for (int x = 0; x < WIDTH; ++x) {
			int seconds = x >= 114 && x < 142 && y >= 50 && y < 72;
			int colon = x >= 54 && x < 65 && y >= 42 && y < 72;
			if (!seconds && !colon && screen[y][x] != before[y][x]) {
				++changed_outside;
			}
		}
	}
	check(changed_outside == 0, "a new second redraws only the seconds and the colon");
	check(memcmp(before, screen, sizeof screen) != 0, "a new second shows");
}

static void test_temperatures(void)
{
	face_values_t values = {0};
	values.has_weather = 1;
	face_load(face_builtin, 0, face_builtin_size);
	clear(face_background());
	static const int kCelsius[] = {-128, -99, -40, -10, -1, 0, 9, 10, 37, 99, 127};
	for (unsigned i = 0; i < sizeof kCelsius / sizeof kCelsius[0]; ++i) {
		for (int unit = 0; unit < 2; ++unit) {
			values.celsius = kCelsius[i];
			values.fahrenheit = unit;
			face_draw(&values, 0);
		}
	}
	values.steps = 1234567;
	values.battery = 255;
	values.weather = 255;
	face_draw(&values, 0);
	check(off_screen_draws == 0, "extreme values stay on the screen");
}

// ---------------------------------------------------------------------------
// Broken files.

static u32 crc32(const u8 *data, u32 size)
{
	u32 crc = 0xFFFFFFFF;
	for (u32 i = 0; i < size; ++i) {
		crc ^= (i >= 12 && i < 16) ? 0 : data[i];
		for (int bit = 0; bit < 8; ++bit) {
			crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
		}
	}
	return ~crc;
}

static void seal(u8 *data, u32 size)
{
	u32 crc = crc32(data, size);
	data[12] = crc;
	data[13] = crc >> 8;
	data[14] = crc >> 16;
	data[15] = crc >> 24;
}

static u8 copy[0x1C000];

static int load_changed(int offset, u8 value, int reseal)
{
	memcpy(copy, face_builtin, face_builtin_size);
	copy[offset] = value;
	if (reseal) {
		seal(copy, face_builtin_size);
	}
	return face_load(copy, 0, face_builtin_size);
}

static void test_broken_files(void)
{
	u32 size = face_builtin_size;
	int colours = face_builtin[7];
	int assets = face_builtin[5];
	int first_asset = 16 + 3 * colours;
	int first_element = first_asset + 8 * assets;

	memcpy(copy, face_builtin, size);
	check(face_load(copy, 0, size) == FACE_OK, "an exact copy loads");
	check(face_load(copy, 0, size - 1) == FACE_BAD_HEADER, "a short file is refused");
	check(face_load(copy, 0, 10) == FACE_BAD_HEADER, "a file shorter than the header is refused");
	check(load_changed(0, 'X', 1) == FACE_BAD_HEADER, "a wrong magic is refused");
	check(load_changed(4, 1, 1) == FACE_BAD_HEADER, "another format version is refused");
	check(load_changed(7, 17, 1) == FACE_BAD_HEADER, "too many colours are refused");
	check(load_changed(6, 0, 1) == FACE_BAD_HEADER, "no elements are refused");
	check(load_changed(size - 1, face_builtin[size - 1] ^ 1, 0) == FACE_BAD_CRC, "a changed byte fails the CRC");
	check(load_changed(first_asset, 5, 1) == FACE_BAD_ASSET, "an unknown asset kind is refused");
	check(load_changed(first_asset + 1, 200, 1) == FACE_BAD_ASSET, "an asset past the end is refused");
	check(load_changed(first_asset + 7, 0x80, 1) == FACE_BAD_ASSET, "an asset offset far away is refused");
	check(load_changed(first_asset + 4, 0, 1) == FACE_BAD_ASSET, "an asset on top of the tables is refused");
	check(load_changed(first_element, 10, 1) == FACE_BAD_ELEMENT, "an unknown element type is refused");
	check(load_changed(first_element + 1, 26, 1) == FACE_BAD_ELEMENT, "an unknown source is refused");
	check(load_changed(first_element + 6, assets, 1) == FACE_BAD_ELEMENT, "a missing asset is refused");
	check(load_changed(first_element + 3, colours, 1) == FACE_BAD_ELEMENT, "a missing colour is refused");
	check(load_changed(first_element + 8, 1, 1) == FACE_BAD_ELEMENT, "a glyph the picture hasn't got is refused");

	// A broken file leaves the face that was there.
	face_load(face_builtin, 0, size);
	load_changed(0, 'X', 1);
	face_values_t values = {0};
	clear(face_background());
	face_draw(&values, 1);
	int lit = 0;
	for (int y = 0; y < HEIGHT; ++y) {
		for (int x = 0; x < WIDTH; ++x) {
			lit += screen[y][x] != 0;
		}
	}
	check(lit > 0, "the face before a broken file still draws");

	// Every single-byte change of the header and tables is refused, and
	// every change that's sealed again is either refused or stays on screen.
	int tables_end = first_element + 16 * face_builtin[6];
	for (int offset = 0; offset < tables_end; ++offset) {
		if (offset >= 12 && offset < 16) {
			continue;
		}
		for (int value = 0; value < 256; value += 7) {
			if (value == face_builtin[offset]) {
				continue;
			}
			if (load_changed(offset, value, 0) == FACE_OK) {
				printf("FAIL: change at %d to %d not refused\n", offset, value);
				++failures;
			}
			if (load_changed(offset, value, 1) == FACE_OK) {
				off_screen_draws = 0;
				face_values_t any = {0};
				any.has_weather = 1;
				any.celsius = -99;
				face_draw(&any, 1);
				if (off_screen_draws) {
					printf("FAIL: change at %d to %d draws off the screen\n", offset, value);
					++failures;
				}
			}
		}
	}
	face_load(face_builtin, 0, size);
}

// On a coloured background the weather icon has no black square round it:
// its pixels of 0 take the background.
static void test_coloured_background(void)
{
	face_values_t values;
	u32 colour;
	read_case("default", &values, &colour);
	face_load(face_builtin, 0, face_builtin_size);
	face_set_colour(0, 0x203060);
	clear(face_background());
	face_draw(&values, 1);
	int black = 0;
	for (int y = 0; y < HEIGHT; ++y) {
		for (int x = 0; x < WIDTH; ++x) {
			black += screen[y][x] == 0;
		}
	}
	check(values.has_weather && black == 0, "a coloured background leaves no black pixels, weather icon included");
	face_load(face_builtin, 0, face_builtin_size);
}

// The same face from flash draws the same frames.
static void test_from_flash(void)
{
	memcpy(flash + FLASH_FACE, face_builtin, face_builtin_size);
	check(face_load(NULL, FLASH_FACE, face_builtin_size) == FACE_OK, "the face loads from flash");
	face_values_t values;
	u32 colour;
	read_case("orange", &values, &colour);
	face_set_colour(1, colour);
	clear(0x1234);
	face_draw(&values, 1);
	check(compare_with_frame("orange") == 0, "the face from flash draws its frame");
	flash[FLASH_FACE + 100] ^= 1;
	check(face_load(NULL, FLASH_FACE, face_builtin_size) == FACE_BAD_CRC, "a changed byte in flash fails the CRC");
	face_load(face_builtin, 0, face_builtin_size);
}

static u32 random_state = 12345;

static u32 random_next(void)
{
	random_state = random_state * 1103515245 + 12345;
	return random_state >> 8;
}

// Values anywhere in their range, and well past it.
static void random_values(face_values_t *v)
{
	v->hour = random_next() % 30;
	v->hour24 = random_next() % 30;
	v->minute = random_next() % 70;
	v->second = random_next() % 70;
	v->month = random_next() % 14;
	v->day = random_next() % 33;
	v->weekday = random_next() % 9;
	v->year = random_next() % 3000;
	v->steps = random_next() % 3 ? random_next() % 30000 : random_next();
	v->step_goal = random_next() % 20000;
	v->distance_m = random_next();
	v->kcal = random_next() % 5000;
	v->sleep_minutes = random_next() % 1500;
	v->heart = random_next();
	v->battery = random_next();
	v->bluetooth = random_next() % 2;
	v->charging = random_next() % 2;
	v->has_weather = random_next() % 2;
	v->weather = random_next();
	v->celsius = random_next();
	v->fahrenheit = random_next() % 2;
}

// Faces changed at random and sealed again: each is refused or draws, a
// whole frame and then changes, only inside the screen. The elements get
// every type, with any parameters.
static void test_random_faces(void)
{
	u32 size = face_builtin_size;
	int colours = face_builtin[7];
	int first_element = 16 + 3 * colours + 8 * face_builtin[5];
	int elements = face_builtin[6];
	int accepted = 0;
	for (int round = 0; round < 20000; ++round) {
		memcpy(copy, face_builtin, size);
		int changes = 1 + random_next() % 8;
		for (int i = 0; i < changes; ++i) {
			int offset;
			if (random_next() % 4) {
				offset = first_element + random_next() % (16 * elements);  // the elements
			} else {
				offset = 16 + random_next() % (size - 16);                 // anything
			}
			copy[offset] = random_next();
		}
		// Now and then a valid type, for the new kinds to be reached.
		int e = first_element + 16 * (random_next() % elements);
		copy[e] = 1 + random_next() % 9;
		seal(copy, size);
		if (face_load(copy, 0, size) != FACE_OK) {
			continue;
		}
		++accepted;
		off_screen_draws = 0;
		face_values_t values;
		random_values(&values);
		face_draw(&values, 1);
		for (int step = 0; step < 3; ++step) {
			random_values(&values);
			face_draw(&values, 0);
		}
		if (off_screen_draws) {
			printf("FAIL: random face %d draws outside the screen\n", round);
			++failures;
			break;
		}
	}
	check(accepted > 1000, "many random faces are accepted, so drawing them is tested");
	face_load(face_builtin, 0, size);
}

// The sample faces (firmware/faces/make_samples.py) draw the frames made
// when they were built: a change to the renderer shows here.
static void test_samples(void)
{
	static const char *const kSamples[] = {"analog", "polar", "bars", "bold"};
	static const char *const kNames[] = {
		"hour24", "hour", "minute", "second", "month", "day", "weekday", "year", "steps", "step_goal",
		"distance", "kcal", "sleep", "heart", "battery", "bluetooth", "charging", "has_weather",
		"weather", "celsius", "fahrenheit",
	};
	for (unsigned i = 0; i < sizeof kSamples / sizeof kSamples[0]; ++i) {
		char path[128];
		long size;
		snprintf(path, sizeof path, "../faces/samples/%s.rwf", kSamples[i]);
		u8 *face = read_file(path, &size);
		snprintf(path, sizeof path, "../faces/samples/%s.txt", kSamples[i]);
		char *raw = (char *)read_file(path, &size);
		char text[2048] = "\n";
		strncat(text, raw, sizeof text - 2);
		free(raw);
		long numbers[sizeof kNames / sizeof kNames[0]];
		for (unsigned n = 0; n < sizeof kNames / sizeof kNames[0]; ++n) {
			numbers[n] = number_after(text, kNames[n]);
		}
		face_values_t v = {0};
		v.hour24 = numbers[0];
		v.hour = numbers[1];
		v.minute = numbers[2];
		v.second = numbers[3];
		v.month = numbers[4];
		v.day = numbers[5];
		v.weekday = numbers[6];
		v.year = numbers[7];
		v.steps = numbers[8];
		v.step_goal = numbers[9];
		v.distance_m = numbers[10];
		v.kcal = numbers[11];
		v.sleep_minutes = numbers[12];
		v.heart = numbers[13];
		v.battery = numbers[14];
		v.bluetooth = numbers[15];
		v.charging = numbers[16];
		v.has_weather = numbers[17];
		v.weather = numbers[18];
		v.celsius = numbers[19];
		v.fahrenheit = numbers[20];
		char what[64];
		snprintf(what, sizeof what, "sample %s loads", kSamples[i]);
		long face_size;
		free(face);
		snprintf(path, sizeof path, "../faces/samples/%s.rwf", kSamples[i]);
		face = read_file(path, &face_size);
		check(face_load(face, 0, face_size) == FACE_OK, what);
		clear(0);
		off_screen_draws = 0;
		face_draw(&v, 1);
		snprintf(path, sizeof path, "../faces/samples/%s", kSamples[i]);
		snprintf(what, sizeof what, "sample %s draws its frame", kSamples[i]);
		check(compare_with_frame_at(path) == 0 && off_screen_draws == 0, what);
		free(face);
	}
	face_load(face_builtin, 0, face_builtin_size);
}

int main(void)
{
	test_frames();
	test_changes_only();
	test_coloured_background();
	test_temperatures();
	test_broken_files();
	test_from_flash();
	test_random_faces();
	test_samples();
	if (failures) {
		printf("test_face: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_face: all passed\n");
	return 0;
}
