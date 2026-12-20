// Draws a face file the way the watch draws it (face.c), into an RGB565
// frame: for the sample faces' frames and previews (firmware/faces).
//
//   face_render FACE.rwf OUT.rgb565 [name=value ...]
//
// Values: hour, hour24, minute, second, month, day, weekday, year, steps,
// step_goal, distance, kcal, sleep, heart, battery, bluetooth, charging,
// has_weather, weather, celsius, fahrenheit. The frame is 160 × 80
// little-endian RGB565, rows top to bottom.

#include <stdio.h>
#include <stdlib.h>

#include "face.h"

static u16 screen[FACE_HEIGHT][FACE_WIDTH];
static int area_x, area_y, area_width, area_filled;

void lcd_area_begin(int x, int y, int width, int height)
{
	area_x = x;
	area_y = y;
	area_width = width;
	area_filled = 0;
}

void lcd_area_pixels(const u16 *pixels, int count)
{
	for (int i = 0; i < count; ++i, ++area_filled) {
		screen[area_y + area_filled / area_width][area_x + area_filled % area_width] = pixels[i];
	}
}

void lcd_area_end(void)
{
}

void records_flash_read(u32 address, u32 length, u8 *out)
{
	fprintf(stderr, "face_render reads faces from memory only\n");
	exit(1);
}

static long value_of(int argc, char **argv, const char *name, long otherwise)
{
	size_t length = strlen(name);
	for (int i = 3; i < argc; ++i) {
		if (strncmp(argv[i], name, length) == 0 && argv[i][length] == '=') {
			return strtol(argv[i] + length + 1, NULL, 10);
		}
	}
	return otherwise;
}

int main(int argc, char **argv)
{
	if (argc < 3) {
		fprintf(stderr, "usage: face_render FACE.rwf OUT.rgb565 [name=value ...]\n");
		return 2;
	}
	FILE *in = fopen(argv[1], "rb");
	if (!in) {
		perror(argv[1]);
		return 1;
	}
	static u8 data[0x20000];
	size_t size = fread(data, 1, sizeof data, in);
	fclose(in);
	int result = face_load(data, 0, size);
	if (result != FACE_OK) {
		fprintf(stderr, "%s: refused, error %d\n", argv[1], result);
		return 1;
	}

	face_values_t v = {0};
	v.hour24 = value_of(argc, argv, "hour24", 10);
	v.hour = value_of(argc, argv, "hour", v.hour24);
	v.minute = value_of(argc, argv, "minute", 9);
	v.second = value_of(argc, argv, "second", 36);
	v.month = value_of(argc, argv, "month", 12);
	v.day = value_of(argc, argv, "day", 20);
	v.weekday = value_of(argc, argv, "weekday", 0);
	v.year = value_of(argc, argv, "year", 2026);
	v.steps = value_of(argc, argv, "steps", 6420);
	v.step_goal = value_of(argc, argv, "step_goal", 8000);
	v.distance_m = value_of(argc, argv, "distance", 4710);
	v.kcal = value_of(argc, argv, "kcal", 231);
	v.sleep_minutes = value_of(argc, argv, "sleep", 452);
	v.heart = value_of(argc, argv, "heart", 72);
	v.battery = value_of(argc, argv, "battery", 64);
	v.bluetooth = value_of(argc, argv, "bluetooth", 1);
	v.charging = value_of(argc, argv, "charging", 0);
	v.has_weather = value_of(argc, argv, "has_weather", 1);
	v.weather = value_of(argc, argv, "weather", 2);
	v.celsius = value_of(argc, argv, "celsius", 11);
	v.fahrenheit = value_of(argc, argv, "fahrenheit", 0);
	face_draw(&v, 1);

	FILE *out = fopen(argv[2], "wb");
	if (!out) {
		perror(argv[2]);
		return 1;
	}
	for (int y = 0; y < FACE_HEIGHT; ++y) {
		for (int x = 0; x < FACE_WIDTH; ++x) {
			fputc(screen[y][x] & 0xFF, out);
			fputc(screen[y][x] >> 8, out);
		}
	}
	fclose(out);
	return 0;
}
