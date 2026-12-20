// The clock screen: a RetroWatch face file (.rwf, format version 2), checked
// once and then drawn from the values the watch has. The format is in
// firmware/faces/README.md.
//
// A face is read where it lies: the built-in one in the image, an uploaded
// one in flash (face_store.h). Drawing builds each changed area a row at a
// time, every element painting its part of the row over the ones before it,
// so elements may overlap and anything may sit on a picture.
#pragma once

#include "tl_common.h"

#define FACE_WIDTH        160
#define FACE_HEIGHT       80
#define FACE_MAX_ELEMENTS 32  // the format allows 64; the watch keeps room for 32
#define FACE_MAX_COLOURS  16
#define FACE_MAX_FILE     0x1BFF0  // a face slot less its header (face_store.h)

enum face_error {
	FACE_OK = 0,
	FACE_BAD_HEADER,    // magic, version, counts or size
	FACE_BAD_CRC,
	FACE_BAD_ASSET,     // an asset outside the file, or of an unknown kind or size
	FACE_BAD_ELEMENT,   // an unknown type or source, or a missing asset, colour or glyph
};

// What a face can show. `hour` is in the app's 12/24-hour format.
typedef struct {
	u8 hour;
	u8 hour24;
	u8 minute;
	u8 second;
	u8 month;
	u8 day;
	u8 weekday;      // 0 = Sunday
	u16 year;
	u32 steps;
	u32 step_goal;
	u32 distance_m;
	u32 kcal;
	u16 sleep_minutes;
	u8 heart;        // the last heart rate, 0 if none
	u8 battery;      // %
	u8 bluetooth;    // connected
	u8 charging;
	u8 has_weather;  // 0 until the phone has sent the weather
	u8 weather;      // the phone's weather code
	s8 celsius;
	u8 fahrenheit;   // show the temperature in °F
} face_values_t;

// Checks a face and, if it's good, makes it the one drawn. A face in the
// image is passed by `memory`; one in flash by its flash `address` (memory
// NULL). Returns a face_error; on an error the face drawn before stays.
int face_load(const u8 *memory, u32 address, u32 size);

// Only checks a face, as face_load does.
int face_check(const u8 *memory, u32 address, u32 size);

// Replaces palette colour `index` (0 = background, 1 = the main colour) with
// an RGB888 value, until the next face_load. Returns 0 if the face has no
// such colour.
int face_set_colour(int index, u32 rgb);

// Draws the face: everything if `everything`, else only what changed since
// the last call.
void face_draw(const face_values_t *values, int everything);

// How many colours the face has; 0 before a face is loaded.
int face_colour_count(void);

// The background colour, as RGB565.
u16 face_background(void);
