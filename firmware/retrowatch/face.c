// Checks and draws a RetroWatch face file. See face.h and
// firmware/faces/README.md.
//
// Drawing: an area that changed is sent to the panel a row at a time. Each
// row starts as the background colour, then every element that reaches into
// the area paints its part of the row, in the file's order. Nothing is kept
// of the screen but each element's key: a number that changes when what it
// shows changes.

#include "face.h"

#include "lcd.h"
#include "watchdog_ctl.h"
#include "records.h"

#define MAGIC_0 'R'
#define MAGIC_1 'W'
#define MAGIC_2 'F'
#define MAGIC_3 'C'
#define FORMAT_VERSION 2

#define HEADER_SIZE  16
#define ASSET_SIZE   8
#define ELEMENT_SIZE 16
#define MAX_ASSETS   64
#define MAX_ELEMENTS 64
#define CRC_OFFSET   12
#define CHUNK        32
#define STRIP        48   // pixels painted a row at a time

enum asset_kind {
	ASSET_MASK = 1,    // 1 bit a pixel, column by column, 8 rows a byte
	ASSET_RGB332 = 2,  // 1 byte a pixel, row by row; 0 is transparent
	ASSET_INDEX4 = 3,  // 4 bits a pixel (the palette), row by row; 0 is transparent
	ASSET_RGB565 = 4,  // 2 bytes a pixel, little-endian, row by row
};

enum element_type {
	TYPE_IMAGE = 1,
	TYPE_NUMBER,
	TYPE_GLYPH,
	TYPE_INDICATOR,
	TYPE_TEMPERATURE,
	TYPE_HAND,
	TYPE_ARC,
	TYPE_BAR,
	TYPE_RECT,
	TYPE_COUNT,
};

enum source {
	SOURCE_NONE = 0,
	SOURCE_HOUR,
	SOURCE_MINUTE,
	SOURCE_SECOND,
	SOURCE_MONTH,
	SOURCE_DAY,
	SOURCE_STEPS,
	SOURCE_BATTERY,
	SOURCE_BLUETOOTH,
	SOURCE_CHARGING,
	SOURCE_WEEKDAY,
	SOURCE_YEAR,
	SOURCE_HOUR24,
	SOURCE_HOUR12,
	SOURCE_PM,
	SOURCE_HALF_DAY_MINUTES,  // 0-719: an hour hand
	SOURCE_HOUR_SECONDS,      // 0-3599: a minute hand
	SOURCE_HEART,
	SOURCE_DISTANCE,
	SOURCE_KCAL,
	SOURCE_GOAL_PERCENT,
	SOURCE_STEP_GOAL,
	SOURCE_SLEEP_MINUTES,
	SOURCE_WEATHER_ICON,      // 0-5: sun, fog, rain, snow, cloud, partly cloudy
	SOURCE_HAS_WEATHER,
	SOURCE_DAY_MINUTES,       // 0-1439: a 24-hour hand
	SOURCE_COUNT,
};

#define FLAG_BLINK         0x01  // hidden on odd seconds
#define FLAG_LEADING_ZEROS 0x02  // numbers: 007 rather than 7
#define FLAG_HIDE_ZERO     0x04  // hidden while the value is 0
#define FLAG_INVERT        0x08  // indicators: shown while the value is 0
#define FLAG_VERTICAL      0x10  // bars: fill upwards
#define FLAG_REVERSE       0x20  // bars: fill from the right (or the top)
#define FLAG_TAPER         0x40  // hands: narrower at the tip

#define NO_COLOUR   0xFF
#define HIDDEN      0x80000000u
#define MAX_VALUE   999999
#define FULL_TURN   1440  // quarter degrees

typedef struct {
	u8 type;
	u8 source;
	u8 flags;
	u8 colour;
	u8 x;
	u8 y;
	u8 asset;
	u8 asset2;
	u8 p[8];
} element_t;

typedef struct {
	u8 kind;
	u8 glyphs;
	u8 width;
	u8 height;
	u32 offset;
} asset_t;

typedef struct {
	int x0, y0, x1, y1;  // x1 and y1 just past the edge
} area_t;

// sin(d) × 16384 for d = 0 to 90 degrees.
static const u16 kSine[91] = {
	0, 286, 572, 857, 1143, 1428, 1713, 1997, 2280, 2563,
	2845, 3126, 3406, 3686, 3964, 4240, 4516, 4790, 5063, 5334,
	5604, 5872, 6138, 6402, 6664, 6924, 7182, 7438, 7692, 7943,
	8192, 8438, 8682, 8923, 9162, 9397, 9630, 9860, 10087, 10311,
	10531, 10749, 10963, 11174, 11381, 11585, 11786, 11982, 12176, 12365,
	12551, 12733, 12911, 13085, 13255, 13421, 13583, 13741, 13894, 14044,
	14189, 14330, 14466, 14598, 14726, 14849, 14968, 15082, 15191, 15296,
	15396, 15491, 15582, 15668, 15749, 15826, 15897, 15964, 16026, 16083,
	16135, 16182, 16225, 16262, 16294, 16322, 16344, 16362, 16374, 16382,
	16384,
};

// atan(t / 64) in quarter degrees, t = 0 to 64.
static const u8 kArcTangent[65] = {
	0, 4, 7, 11, 14, 18, 21, 25, 29, 32, 36, 39, 42,
	46, 49, 53, 56, 60, 63, 66, 69, 73, 76, 79, 82, 85,
	88, 91, 95, 98, 100, 103, 106, 109, 112, 115, 117, 120, 123,
	125, 128, 131, 133, 136, 138, 140, 143, 145, 147, 150, 152, 154,
	156, 159, 161, 163, 165, 167, 169, 171, 173, 175, 176, 178, 180,
};

// The face drawn: where it lies, and what its tables hold.
static const u8 *face_memory;
static u32 face_address;
static int loaded;
static int asset_count;
static int element_count;
static int colour_count;
static u32 assets_at;
static u32 elements_at;
static u16 colours[FACE_MAX_COLOURS];
static u16 drawn[FACE_MAX_ELEMENTS];  // each element's key as drawn (short_key)

// While checking, the face being checked is read instead.
static const u8 *read_memory;
static u32 read_address;

// ---------------------------------------------------------------------------
// Reading.

static void face_read(u32 offset, void *out, u32 length)
{
	if (read_memory) {
		memcpy(out, read_memory + offset, length);
	} else {
		records_flash_read(read_address + offset, length, out);
	}
}

static u32 get16(const u8 *in)
{
	return in[0] | (in[1] << 8);
}

static u32 get32(const u8 *in)
{
	return in[0] | (in[1] << 8) | ((u32)in[2] << 16) | ((u32)in[3] << 24);
}

static int get_signed16(const u8 *in)
{
	return (s16)get16(in);
}

static u16 rgb565(u32 rgb)
{
	return ((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F);
}

static u16 rgb332_to_565(u8 p)
{
	return (p & 0xE0) << 8 | (p & 0x1C) << 6 | (p & 0x03) << 3 | 0x18E7;
}

static void read_asset(u32 table, int index, asset_t *out)
{
	u8 in[ASSET_SIZE];
	face_read(table + index * ASSET_SIZE, in, sizeof in);
	out->kind = in[0];
	out->glyphs = in[1];
	out->width = in[2];
	out->height = in[3];
	out->offset = get32(in + 4);
}

static void read_element(u32 table, int index, element_t *out)
{
	face_read(table + index * ELEMENT_SIZE, out, ELEMENT_SIZE);
}

static u32 row_bytes(const asset_t *asset)
{
	switch (asset->kind) {
	case ASSET_INDEX4: return (asset->width + 1) / 2;
	case ASSET_RGB565: return asset->width * 2;
	default:           return asset->width;
	}
}

static u32 glyph_size(const asset_t *asset)
{
	if (asset->kind == ASSET_MASK) {
		return asset->width * ((asset->height + 7) / 8);
	}
	return row_bytes(asset) * asset->height;
}

// ---------------------------------------------------------------------------
// Values.

static u32 source_value(int source, const face_values_t *v)
{
	u32 value;
	switch (source) {
	case SOURCE_HOUR:             value = v->hour; break;
	case SOURCE_MINUTE:           value = v->minute; break;
	case SOURCE_SECOND:           value = v->second; break;
	case SOURCE_MONTH:            value = v->month; break;
	case SOURCE_DAY:              value = v->day; break;
	case SOURCE_STEPS:            value = v->steps; break;
	case SOURCE_BATTERY:          value = v->battery > 100 ? 100 : v->battery; break;
	case SOURCE_BLUETOOTH:        value = v->bluetooth != 0; break;
	case SOURCE_CHARGING:         value = v->charging != 0; break;
	case SOURCE_WEEKDAY:          value = v->weekday % 7; break;
	case SOURCE_YEAR:             value = v->year; break;
	case SOURCE_HOUR24:           value = v->hour24 % 24; break;
	case SOURCE_HOUR12:           value = v->hour24 % 12 == 0 ? 12 : v->hour24 % 12; break;
	case SOURCE_PM:               value = v->hour24 >= 12; break;
	case SOURCE_HALF_DAY_MINUTES: value = v->hour24 % 12 * 60 + v->minute; break;
	case SOURCE_HOUR_SECONDS:     value = v->minute * 60 + v->second; break;
	case SOURCE_HEART:            value = v->heart; break;
	case SOURCE_DISTANCE:         value = v->distance_m; break;
	case SOURCE_KCAL:             value = v->kcal; break;
	case SOURCE_GOAL_PERCENT:     value = v->step_goal ? v->steps * 100 / v->step_goal : 0; break;
	case SOURCE_STEP_GOAL:        value = v->step_goal; break;
	case SOURCE_SLEEP_MINUTES:    value = v->sleep_minutes; break;
	case SOURCE_HAS_WEATHER:      value = v->has_weather != 0; break;
	case SOURCE_DAY_MINUTES:      value = v->hour24 % 24 * 60 + v->minute; break;
	case SOURCE_WEATHER_ICON:
		// As the stock firmware maps the phone's codes to its six icons.
		if (v->weather == 1) value = 0;
		else if (v->weather == 12) value = 1;
		else if (v->weather >= 3 && v->weather <= 6) value = 2;
		else if (v->weather >= 7 && v->weather <= 9) value = 3;
		else if (v->weather == 2) value = 4;
		else value = 5;
		break;
	default:                      value = 0; break;
	}
	return value > MAX_VALUE ? MAX_VALUE : value;
}

// The temperature in the unit shown, rounded to the nearest degree.
static int shown_temperature(const face_values_t *v)
{
	if (!v->fahrenheit) {
		return v->celsius;
	}
	int fifths = v->celsius * 9 + 160;  // degrees F times 5
	return fifths >= 0 ? (fifths + 2) / 5 : -((-fifths + 2) / 5);
}

static int clamp(int value, int low, int high)
{
	return value < low ? low : value > high ? high : value;
}

static int glyph_index(const element_t *e, const asset_t *asset, u32 value)
{
	int low = get_signed16(e->p);
	int high = get_signed16(e->p + 2);
	int span = high - low + 1;
	if (span < 1) {
		span = 1;
	}
	return clamp(((int)value - low) * asset->glyphs / span, 0, asset->glyphs - 1);
}

// How much of a bar or arc is filled: `length` × value / max.
static int filled(const element_t *e, u32 value, int length, const u8 *max_bytes)
{
	u32 max = get16(max_bytes);
	if (value > max) {
		value = max;
	}
	return (int)((u32)length * value / max);
}

static int arc_sweep(const element_t *e)
{
	return get_signed16(e->p + 4) * 4;  // quarter degrees
}

// A key for what the element shows: it's redrawn only when the key changes.
static u32 element_key(const element_t *e, const face_values_t *v)
{
	if ((e->flags & FLAG_BLINK) && v->second % 2) {
		return HIDDEN;
	}
	u32 value = source_value(e->source, v);
	if ((e->flags & FLAG_HIDE_ZERO) && value == 0) {
		return HIDDEN;
	}
	switch (e->type) {
	case TYPE_INDICATOR:
		return ((value != 0) != ((e->flags & FLAG_INVERT) != 0)) ? 1 : HIDDEN;
	case TYPE_GLYPH: {
		asset_t asset;
		read_asset(assets_at, e->asset, &asset);
		return glyph_index(e, &asset, value);
	}
	case TYPE_TEMPERATURE:
		if (!v->has_weather) {
			return 0x200 | v->fahrenheit;
		}
		return (u32)(shown_temperature(v) & 0xFF) << 1 | v->fahrenheit;
	case TYPE_HAND:
		return value * 360 / get16(e->p + 3) % 360;  // value is at most 999999: no wrap
	case TYPE_ARC: {
		int sweep = arc_sweep(e);
		return filled(e, value, sweep < 0 ? -sweep : sweep, e->p + 6);
	}
	case TYPE_BAR:
		return filled(e, value, (e->flags & FLAG_VERTICAL) ? e->p[1] : e->p[0], e->p + 2);
	case TYPE_NUMBER:
		return value;
	default:
		return 0;
	}
}

// ---------------------------------------------------------------------------
// Geometry.

// sin and cos of a whole number of degrees, clockwise from 12 o'clock, × 16384.
static void direction(int degrees, int *sine, int *cosine)
{
	degrees = (degrees % 360 + 360) % 360;
	int quadrant = degrees / 90;
	int within = degrees % 90;
	int s = kSine[within];
	int c = kSine[90 - within];
	switch (quadrant) {
	case 0:  *sine = s;  *cosine = c;  break;
	case 1:  *sine = c;  *cosine = -s; break;
	case 2:  *sine = -s; *cosine = -c; break;
	default: *sine = -c; *cosine = s;  break;
	}
}

// A hand's four corners, in sixteenths of a pixel.
static void hand_corners(const element_t *e, int degrees, int xs[4], int ys[4])
{
	int sine, cosine;
	direction(degrees, &sine, &cosine);
	int cx = e->x * 16 + 8;
	int cy = e->y * 16 + 8;
	int length = e->p[0], tail = e->p[1];
	int half = e->p[2] * 8;
	int tip_half = (e->flags & FLAG_TAPER) ? half / 4 : half;
	// Along the hand: (sin, -cos); across it: (cos, sin).
	int tip_x = cx + sine * length * 16 / 16384, tip_y = cy - cosine * length * 16 / 16384;
	int end_x = cx - sine * tail * 16 / 16384, end_y = cy + cosine * tail * 16 / 16384;
	xs[0] = end_x + cosine * half / 16384;      ys[0] = end_y + sine * half / 16384;
	xs[1] = tip_x + cosine * tip_half / 16384;  ys[1] = tip_y + sine * tip_half / 16384;
	xs[2] = tip_x - cosine * tip_half / 16384;  ys[2] = tip_y - sine * tip_half / 16384;
	xs[3] = end_x - cosine * half / 16384;      ys[3] = end_y - sine * half / 16384;
}

static int floor16(int value)
{
	return value >= 0 ? value / 16 : -((-value + 15) / 16);
}

static void grow(area_t *area, int x0, int y0, int x1, int y1)
{
	if (x0 < area->x0) area->x0 = x0;
	if (y0 < area->y0) area->y0 = y0;
	if (x1 > area->x1) area->x1 = x1;
	if (y1 > area->y1) area->y1 = y1;
}

static void glyph_area(int x, int y, const asset_t *asset, area_t *out)
{
	out->x0 = x;
	out->y0 = y;
	out->x1 = x + asset->width;
	out->y1 = y + asset->height;
}

// The widest a temperature gets: a minus sign and two digits, or the two
// minus signs shown without weather data; then the unit. Kept apart, as
// are the painters below, so that the stack of the row painter stays small.
static __attribute__((noinline)) void temperature_area(const element_t *e, area_t *out)
{
	asset_t digits, minus, unit;
	read_asset(assets_at, e->asset, &digits);
	read_asset(assets_at, e->asset2, &minus);
	read_asset(assets_at, e->p[0], &unit);
	int widest = minus.width + 2 * digits.width;
	if (2 * minus.width > widest) {
		widest = 2 * minus.width;
	}
	int height = digits.height;
	if (minus.height > height) height = minus.height;
	if (unit.height > height) height = unit.height;
	out->x0 = e->x;
	out->y0 = e->y;
	out->x1 = e->x + widest + unit.width;
	out->y1 = e->y + height;
}

static __attribute__((noinline)) void hand_area(const element_t *e, int degrees, area_t *out)
{
	int xs[4], ys[4];
	hand_corners(e, degrees, xs, ys);
	for (int i = 0; i < 4; ++i) {
		grow(out, floor16(xs[i]), floor16(ys[i]), floor16(xs[i]) + 2, floor16(ys[i]) + 2);
	}
}

// Where the element can draw when it shows `key`.
static __attribute__((noinline)) void element_area(const element_t *e, u32 key, area_t *out)
{
	asset_t asset;
	out->x0 = out->y0 = 0x7FFF;
	out->x1 = out->y1 = -0x7FFF;
	switch (e->type) {
	case TYPE_IMAGE:
	case TYPE_GLYPH:
	case TYPE_INDICATOR:
		read_asset(assets_at, e->asset, &asset);
		glyph_area(e->x, e->y, &asset, out);
		break;
	case TYPE_NUMBER: {
		read_asset(assets_at, e->asset, &asset);
		int advance = e->p[1] ? e->p[1] : asset.width;
		glyph_area(e->x, e->y, &asset, out);
		out->x1 = e->x + (e->p[0] - 1) * advance + asset.width;
		break;
	}
	case TYPE_TEMPERATURE:
		temperature_area(e, out);
		break;
	case TYPE_HAND:
		hand_area(e, key < 360 ? (int)key : 0, out);  // hidden or not drawn: anything past a turn
		break;
	case TYPE_ARC:
		out->x0 = e->x - e->p[0];
		out->y0 = e->y - e->p[0];
		out->x1 = e->x + e->p[0] + 1;
		out->y1 = e->y + e->p[0] + 1;
		break;
	case TYPE_BAR:
	case TYPE_RECT:
		out->x0 = e->x;
		out->y0 = e->y;
		out->x1 = e->x + e->p[0];
		out->y1 = e->y + e->p[1];
		break;
	}
}

static int overlaps(const area_t *a, const area_t *b)
{
	return a->x0 < b->x1 && b->x0 < a->x1 && a->y0 < b->y1 && b->y0 < a->y1;
}

// The compass angle of (dx, dy), in quarter degrees, 0 at 12 o'clock and
// clockwise (y grows downwards).
static int compass_angle(int dx, int dy)
{
	int ax = dx < 0 ? -dx : dx;
	int ay = dy < 0 ? -dy : dy;
	if (ax == 0 && ay == 0) {
		return 0;
	}
	// Angle from the vertical in the first quadrant.
	int angle = ay >= ax ? kArcTangent[ax * 64 / ay] : FULL_TURN / 4 - kArcTangent[ay * 64 / ax];
	if (dx >= 0 && dy < 0) return angle;                    // top right
	if (dx >= 0) return FULL_TURN / 2 - angle;              // bottom right
	if (dy >= 0) return FULL_TURN / 2 + angle;              // bottom left
	return (FULL_TURN - angle) % FULL_TURN;                 // top left
}

// ---------------------------------------------------------------------------
// Painting one row.

static void paint_span(u16 *row, int from, int to, int x0, int x1, u16 colour)
{
	if (from < x0) from = x0;
	if (to > x1) to = x1;
	for (int x = from; x < to; ++x) {
		row[x] = colour;
	}
}

// Paints row `y` of glyph `glyph` placed at (gx, gy), between x0 and x1.
static __attribute__((noinline)) void paint_glyph(const asset_t *asset, int glyph, int gx, int gy, u16 colour,
                        int y, int x0, int x1, u16 *row)
{
	if (y < gy || y >= gy + asset->height || glyph < 0 || glyph >= asset->glyphs) {
		return;
	}
	int from = gx > x0 ? gx : x0;
	int to = gx + asset->width < x1 ? gx + asset->width : x1;
	if (from >= to) {
		return;
	}
	int ry = y - gy;
	u32 base = asset->offset + glyph * glyph_size(asset);
	u8 chunk[CHUNK];
	int x = from;
	while (x < to) {
		int col = x - gx;
		int count;
		switch (asset->kind) {
		case ASSET_MASK: {
			count = to - x < CHUNK ? to - x : CHUNK;
			face_read(base + (ry >> 3) * asset->width + col, chunk, count);
			int bit = ry & 7;
			for (int i = 0; i < count; ++i) {
				if ((chunk[i] >> bit) & 1) {
					row[x + i] = colour;
				}
			}
			break;
		}
		case ASSET_RGB332:
			count = to - x < CHUNK ? to - x : CHUNK;
			face_read(base + ry * asset->width + col, chunk, count);
			for (int i = 0; i < count; ++i) {
				if (chunk[i]) {
					row[x + i] = rgb332_to_565(chunk[i]);
				}
			}
			break;
		case ASSET_INDEX4: {
			// Two pixels a byte, the left one in the high half.
			count = to - x;
			if (count > 2 * CHUNK - (col & 1)) {
				count = 2 * CHUNK - (col & 1);
			}
			int first = col / 2;
			face_read(base + ry * row_bytes(asset) + first, chunk, (col + count - 1) / 2 - first + 1);
			for (int i = 0; i < count; ++i) {
				u8 byte = chunk[(col + i) / 2 - first];
				int index = ((col + i) & 1) ? byte & 0x0F : byte >> 4;
				if (index) {
					row[x + i] = colours[index < colour_count ? index : 0];
				}
			}
			break;
		}
		default: {  // ASSET_RGB565
			count = to - x < CHUNK / 2 ? to - x : CHUNK / 2;
			face_read(base + (ry * asset->width + col) * 2, chunk, count * 2);
			for (int i = 0; i < count; ++i) {
				row[x + i] = chunk[2 * i] | chunk[2 * i + 1] << 8;
			}
			break;
		}
		}
		x += count;
	}
}

static __attribute__((noinline)) void paint_number(const element_t *e, u32 value, u16 colour, int y, int x0, int x1, u16 *row)
{
	asset_t digits;
	read_asset(assets_at, e->asset, &digits);
	int places = e->p[0];
	int advance = e->p[1] ? e->p[1] : digits.width;
	u32 power = 1;
	for (int i = 1; i < places; ++i) {
		power *= 10;
	}
	value %= power * 10;
	for (int place = 0; place < places; ++place, power /= 10) {
		int digit = value / power % 10;
		// Leading zeros are left out, but never the last digit.
		if (!(e->flags & FLAG_LEADING_ZEROS) && value < power && place < places - 1) {
			continue;
		}
		paint_glyph(&digits, digit, e->x + place * advance, e->y, colour, y, x0, x1, row);
	}
}

// A minus sign if below zero, one or two digits, then the unit; two minus
// signs without weather data.
static __attribute__((noinline)) void paint_temperature(const element_t *e, const face_values_t *v, u16 colour,
                              int y, int x0, int x1, u16 *row)
{
	asset_t digits, minus, unit;
	read_asset(assets_at, e->asset, &digits);
	read_asset(assets_at, e->asset2, &minus);
	read_asset(assets_at, e->p[0], &unit);
	int x = e->x;
	if (!v->has_weather) {
		paint_glyph(&minus, 0, x, e->y, colour, y, x0, x1, row);
		x += minus.width;
		paint_glyph(&minus, 0, x, e->y, colour, y, x0, x1, row);
		x += minus.width;
	} else {
		int value = shown_temperature(v);
		if (value < 0) {
			paint_glyph(&minus, 0, x, e->y, colour, y, x0, x1, row);
			x += minus.width;
			value = -value;
		}
		value %= 100;
		if (value >= 10) {
			paint_glyph(&digits, value / 10, x, e->y, colour, y, x0, x1, row);
			x += digits.width;
		}
		paint_glyph(&digits, value % 10, x, e->y, colour, y, x0, x1, row);
		x += digits.width;
	}
	paint_glyph(&unit, v->fahrenheit ? 1 : 0, x, e->y, colour, y, x0, x1, row);
}

// The hand's quadrilateral where it crosses the middle of row y: pixels
// whose middle lies between two crossings.
static __attribute__((noinline)) void paint_hand(const element_t *e, int degrees, u16 colour, int y, int x0, int x1, u16 *row)
{
	int xs[4], ys[4];
	hand_corners(e, degrees, xs, ys);
	int middle = y * 16 + 8;
	int crossings[4];
	int found = 0;
	for (int i = 0; i < 4; ++i) {
		int j = (i + 1) % 4;
		if ((ys[i] <= middle) != (ys[j] <= middle)) {
			crossings[found++] = xs[i] + (middle - ys[i]) * (xs[j] - xs[i]) / (ys[j] - ys[i]);
		}
	}
	if (found < 2) {
		return;
	}
	int low = crossings[0], high = crossings[0];
	for (int i = 1; i < found; ++i) {
		if (crossings[i] < low) low = crossings[i];
		if (crossings[i] > high) high = crossings[i];
	}
	// Pixel x's middle is x * 16 + 8: inside if low <= it < high.
	paint_span(row, floor16(low + 7), floor16(high + 7), x0, x1, colour);
}

static __attribute__((noinline)) void paint_arc(const element_t *e, u32 key, u16 colour, int y, int x0, int x1, u16 *row)
{
	int outer = e->p[0];
	int inner = outer - e->p[1];
	int dy = y - e->y;
	if (dy < -outer || dy > outer) {
		return;
	}
	int start = (get_signed16(e->p + 2) % 360 + 360) % 360 * 4;
	int sweep = arc_sweep(e);
	int whole = sweep < 0 ? -sweep : sweep;
	u16 track = e->asset2 == NO_COLOUR ? 0 : colours[e->asset2];
	int from = e->x - outer > x0 ? e->x - outer : x0;
	int to = e->x + outer + 1 < x1 ? e->x + outer + 1 : x1;
	for (int x = from; x < to; ++x) {
		int dx = x - e->x;
		int distance = dx * dx + dy * dy;
		if (distance > outer * outer + outer || (inner > 0 && distance <= inner * inner + inner)) {
			continue;
		}
		int angle = compass_angle(dx, dy);
		int along = sweep >= 0 ? angle - start : start - angle;
		along = (along % FULL_TURN + FULL_TURN) % FULL_TURN;
		if (whole >= FULL_TURN) {
			along = along % FULL_TURN;
		} else if (along >= whole) {
			continue;
		}
		if (along < (int)key) {
			row[x] = colour;
		} else if (e->asset2 != NO_COLOUR) {
			row[x] = track;
		}
	}
}

static __attribute__((noinline)) void paint_bar(const element_t *e, u32 key, u16 colour, int y, int x0, int x1, u16 *row)
{
	if (y < e->y || y >= e->y + e->p[1]) {
		return;
	}
	int left = e->x, right = e->x + e->p[0];
	if (e->asset2 != NO_COLOUR) {
		paint_span(row, left, right, x0, x1, colours[e->asset2]);
	}
	if (e->flags & FLAG_VERTICAL) {
		int top = (e->flags & FLAG_REVERSE) ? e->y : e->y + e->p[1] - (int)key;
		if (y >= top && y < top + (int)key) {
			paint_span(row, left, right, x0, x1, colour);
		}
	} else if (e->flags & FLAG_REVERSE) {
		paint_span(row, right - (int)key, right, x0, x1, colour);
	} else {
		paint_span(row, left, left + (int)key, x0, x1, colour);
	}
}

static __attribute__((noinline)) void paint_element(const element_t *e, u32 key, const face_values_t *v, int y, int x0, int x1, u16 *row)
{
	if (key == HIDDEN) {
		return;
	}
	u16 colour = colours[e->colour];
	asset_t asset;
	switch (e->type) {
	case TYPE_IMAGE:
		read_asset(assets_at, e->asset, &asset);
		paint_glyph(&asset, e->p[0], e->x, e->y, colour, y, x0, x1, row);
		break;
	case TYPE_GLYPH:
		read_asset(assets_at, e->asset, &asset);
		paint_glyph(&asset, key, e->x, e->y, colour, y, x0, x1, row);
		break;
	case TYPE_INDICATOR:
		read_asset(assets_at, e->asset, &asset);
		paint_glyph(&asset, 0, e->x, e->y, colour, y, x0, x1, row);
		break;
	case TYPE_NUMBER:
		paint_number(e, key, colour, y, x0, x1, row);
		break;
	case TYPE_TEMPERATURE:
		paint_temperature(e, v, colour, y, x0, x1, row);
		break;
	case TYPE_HAND:
		paint_hand(e, key, colour, y, x0, x1, row);
		break;
	case TYPE_ARC:
		paint_arc(e, key, colour, y, x0, x1, row);
		break;
	case TYPE_BAR:
		paint_bar(e, key, colour, y, x0, x1, row);
		break;
	case TYPE_RECT:
		if (y >= e->y && y < e->y + e->p[1]) {
			paint_span(row, e->x, e->x + e->p[0], x0, x1, colour);
		}
		break;
	}
}

// Which elements reach into the strip, one bit each.
static __attribute__((noinline)) u32 strip_elements(const area_t *strip, const face_values_t *v)
{
	u32 inside = 0;
	for (int i = 0; i < element_count; ++i) {
		element_t e;
		read_element(elements_at, i, &e);
		u32 key = element_key(&e, v);
		area_t reach;
		element_area(&e, key, &reach);
		if (key != HIDDEN && overlaps(&reach, strip)) {
			inside |= 1u << i;
		}
	}
	return inside;
}

// Sends a strip at most STRIP pixels wide to the panel, a row at a time,
// every element that reaches into it painted over the background in the
// file's order. The row is placed so that row[x - strip.x0] is pixel x.
static void paint_strip(const area_t *strip, const face_values_t *v)
{
	u32 inside = strip_elements(strip, v);
	u16 pixels[STRIP];
	u16 *row = pixels - strip->x0;
	lcd_area_begin(strip->x0, strip->y0, strip->x1 - strip->x0, strip->y1 - strip->y0);
	for (int y = strip->y0; y < strip->y1; ++y) {
		watchdog_feed();  // a face from the app can be slow to paint
		for (int x = strip->x0; x < strip->x1; ++x) {
			row[x] = colours[0];
		}
		for (int i = 0; i < element_count; ++i) {
			if (inside & (1u << i)) {
				element_t e;
				read_element(elements_at, i, &e);
				paint_element(&e, element_key(&e, v), v, y, strip->x0, strip->x1, row);
			}
		}
		lcd_area_pixels(pixels, strip->x1 - strip->x0);
	}
	lcd_area_end();
}

// Paints `area`, in strips: a row of the whole screen would take more stack
// than the watch can spare.
static void paint_area(area_t area, const face_values_t *v)
{
	area.x0 = clamp(area.x0, 0, FACE_WIDTH);
	area.x1 = clamp(area.x1, 0, FACE_WIDTH);
	area.y0 = clamp(area.y0, 0, FACE_HEIGHT);
	area.y1 = clamp(area.y1, 0, FACE_HEIGHT);
	for (int x = area.x0; x < area.x1; x += STRIP) {
		area_t strip = {x, area.y0, x + STRIP < area.x1 ? x + STRIP : area.x1, area.y1};
		if (strip.y0 < strip.y1) {
			paint_strip(&strip, v);
		}
	}
}

// ---------------------------------------------------------------------------
// Checking a file.

static u32 crc32_update(u32 crc, u8 byte)
{
	crc ^= byte;
	for (int bit = 0; bit < 8; ++bit) {
		crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
	}
	return crc;
}

// The CRC-32 of the file with its own CRC field read as zero.
static u32 file_crc(u32 size)
{
	u32 crc = 0xFFFFFFFF;
	u8 chunk[CHUNK];
	for (u32 at = 0; at < size; at += CHUNK) {
		watchdog_feed();  // a full slot takes about a second
		u32 count = size - at < CHUNK ? size - at : CHUNK;
		face_read(at, chunk, count);
		for (u32 i = 0; i < count; ++i) {
			int in_field = at + i >= CRC_OFFSET && at + i < CRC_OFFSET + 4;
			crc = crc32_update(crc, in_field ? 0 : chunk[i]);
		}
	}
	return ~crc;
}

static int check_assets(u32 size, u32 tables_end, u32 table, int assets)
{
	for (int i = 0; i < assets; ++i) {
		asset_t asset;
		read_asset(table, i, &asset);
		if (asset.kind < ASSET_MASK || asset.kind > ASSET_RGB565
		    || asset.glyphs == 0 || asset.width == 0 || asset.height == 0) {
			return FACE_BAD_ASSET;
		}
		// glyph_size × glyphs is at most 2 × 255 × 255 × 255: no wrap.
		if (asset.offset < tables_end || asset.offset > size
		    || glyph_size(&asset) * asset.glyphs > size - asset.offset) {
			return FACE_BAD_ASSET;
		}
	}
	return FACE_OK;
}

static int asset_ok(u32 table, int assets, int index, int at_least_glyphs, int mask_only)
{
	if (index >= assets) {
		return 0;
	}
	asset_t asset;
	read_asset(table, index, &asset);
	return asset.glyphs >= at_least_glyphs && (!mask_only || asset.kind == ASSET_MASK);
}

static int colour_ok(int index, int colours_in_file, int may_be_none)
{
	return index < colours_in_file || (may_be_none && index == NO_COLOUR);
}

static int check_element(const element_t *e, u32 table, int assets, int colours_in_file)
{
	if (e->type == 0 || e->type >= TYPE_COUNT || e->source >= SOURCE_COUNT || e->colour >= colours_in_file) {
		return FACE_BAD_ELEMENT;
	}
	int ok;
	switch (e->type) {
	case TYPE_IMAGE:
		ok = asset_ok(table, assets, e->asset, e->p[0] + 1, 0);
		break;
	case TYPE_GLYPH:
	case TYPE_INDICATOR:
		ok = asset_ok(table, assets, e->asset, 1, 0);
		break;
	case TYPE_NUMBER:
		ok = asset_ok(table, assets, e->asset, 10, 0) && e->p[0] >= 1 && e->p[0] <= 6;
		break;
	case TYPE_TEMPERATURE:
		ok = asset_ok(table, assets, e->asset, 10, 0) && asset_ok(table, assets, e->asset2, 1, 0)
		     && asset_ok(table, assets, e->p[0], 2, 0);
		break;
	case TYPE_HAND:
		ok = e->p[2] >= 1 && get16(e->p + 3) > 0;
		break;
	case TYPE_ARC: {
		int sweep = get_signed16(e->p + 4);
		ok = e->p[0] >= 1 && e->p[1] >= 1 && e->p[1] <= e->p[0] && sweep != 0 && sweep >= -360
		     && sweep <= 360 && get16(e->p + 6) > 0 && colour_ok(e->asset2, colours_in_file, 1);
		break;
	}
	case TYPE_BAR:
		ok = e->p[0] >= 1 && e->p[1] >= 1 && get16(e->p + 2) > 0 && colour_ok(e->asset2, colours_in_file, 1);
		break;
	default:  // TYPE_RECT
		ok = e->p[0] >= 1 && e->p[1] >= 1;
		break;
	}
	return ok ? FACE_OK : FACE_BAD_ELEMENT;
}

static int check_file(u32 size)
{
	u8 header[HEADER_SIZE];
	if (size < HEADER_SIZE || size > FACE_MAX_FILE) {
		return FACE_BAD_HEADER;
	}
	face_read(0, header, sizeof header);
	int assets = header[5];
	int elements = header[6];
	int colours_in_file = header[7];
	if (header[0] != MAGIC_0 || header[1] != MAGIC_1 || header[2] != MAGIC_2 || header[3] != MAGIC_3
	    || header[4] != FORMAT_VERSION || assets < 1 || assets > MAX_ASSETS
	    || elements < 1 || elements > FACE_MAX_ELEMENTS
	    || colours_in_file < 2 || colours_in_file > FACE_MAX_COLOURS || get32(header + 8) != size) {
		return FACE_BAD_HEADER;
	}
	u32 asset_table = HEADER_SIZE + 3 * colours_in_file;
	u32 element_table = asset_table + ASSET_SIZE * assets;
	u32 tables_end = element_table + ELEMENT_SIZE * elements;
	if (tables_end > size) {
		return FACE_BAD_HEADER;
	}
	if (file_crc(size) != get32(header + CRC_OFFSET)) {
		return FACE_BAD_CRC;
	}
	int result = check_assets(size, tables_end, asset_table, assets);
	for (int i = 0; result == FACE_OK && i < elements; ++i) {
		element_t e;
		read_element(element_table, i, &e);
		result = check_element(&e, asset_table, assets, colours_in_file);
	}
	return result;
}

int face_check(const u8 *memory, u32 address, u32 size)
{
	const u8 *memory_before = read_memory;
	u32 address_before = read_address;
	read_memory = memory;
	read_address = address;
	int result = check_file(size);
	read_memory = memory_before;
	read_address = address_before;
	return result;
}

int face_load(const u8 *memory, u32 address, u32 size)
{
	int result = face_check(memory, address, size);
	if (result != FACE_OK) {
		return result;
	}
	face_memory = memory;
	face_address = address;
	read_memory = memory;
	read_address = address;
	u8 header[HEADER_SIZE];
	face_read(0, header, sizeof header);
	asset_count = header[5];
	element_count = header[6];
	colour_count = header[7];
	assets_at = HEADER_SIZE + 3 * colour_count;
	elements_at = assets_at + ASSET_SIZE * asset_count;
	for (int i = 0; i < colour_count; ++i) {
		u8 rgb[3];
		face_read(HEADER_SIZE + 3 * i, rgb, sizeof rgb);
		colours[i] = rgb565(rgb[0] << 16 | rgb[1] << 8 | rgb[2]);
	}
	memset(drawn, 0xFF, sizeof drawn);
	loaded = 1;
	return FACE_OK;
}

int face_set_colour(int index, u32 rgb)
{
	if (!loaded || index < 0 || index >= colour_count) {
		return 0;
	}
	colours[index] = rgb565(rgb);
	memset(drawn, 0xFF, sizeof drawn);
	return 1;
}

int face_colour_count(void)
{
	return loaded ? colour_count : 0;
}

u16 face_background(void)
{
	return loaded ? colours[0] : LCD_BLACK;
}

// An element's key in 16 bits, kept for each one drawn. A hand's angle and
// the other small keys stay as they are; a large number is folded, which can
// only miss a redraw if it lands on the same 16 bits between two of them.
// The top two are kept for hidden and for not drawn at all.
#define SHORT_HIDDEN     0xFFFE
#define SHORT_NOT_DRAWN  0xFFFF

static u16 short_key(u32 key)
{
	if (key == HIDDEN) {
		return SHORT_HIDDEN;
	}
	u16 folded = (u16)(key ^ key >> 16);
	return folded >= SHORT_HIDDEN ? folded - 2 : folded;
}

// If element i shows something else now: where it was and where it is, and
// it's marked as drawn.
static __attribute__((noinline)) int changed_area(int i, const face_values_t *values, area_t *area)
{
	element_t e;
	read_element(elements_at, i, &e);
	u32 key = element_key(&e, values);
	if (short_key(key) == drawn[i]) {
		return 0;
	}
	element_area(&e, key, area);
	if (drawn[i] != SHORT_NOT_DRAWN) {
		area_t before;
		element_area(&e, drawn[i], &before);
		grow(area, before.x0, before.y0, before.x1, before.y1);
	}
	drawn[i] = short_key(key);
	return 1;
}

void face_draw(const face_values_t *values, int everything)
{
	if (!loaded) {
		return;
	}
	read_memory = face_memory;
	read_address = face_address;
	if (everything) {
		area_t screen = {0, 0, FACE_WIDTH, FACE_HEIGHT};
		paint_area(screen, values);
		for (int i = 0; i < element_count; ++i) {
			element_t e;
			read_element(elements_at, i, &e);
			drawn[i] = short_key(element_key(&e, values));
		}
		return;
	}
	area_t area;
	for (int i = 0; i < element_count; ++i) {
		if (changed_area(i, values, &area)) {
			paint_area(area, values);
		}
	}
}
