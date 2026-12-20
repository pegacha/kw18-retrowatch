// The KW18's colour screen, a TFT on the chip's SPI master, used in
// landscape. 160 x 80 pixels show: the stock firmware 2806 never draws
// outside that. Pins and init tables come from the stock firmware (see the
// Hardware note, "Display").

#ifndef LCD_H
#define LCD_H

#include "tl_common.h"

#define LCD_WIDTH  160
#define LCD_HEIGHT 80

// One character cell, in dots (scale 1 = pixels).
#define LCD_CHAR_WIDTH  6
#define LCD_CHAR_HEIGHT 8

// The stock firmware knows three panel makes and picks one by the panel's ID.
// This firmware reads the ID but only reports it (lcd_read_report): it
// always uses type 9, the one our KW18 has (seen on the watch, 2026-12-17).
enum lcd_panel {
	LCD_PANEL_DEFAULT = 0,  // the stock firmware's usual table
	LCD_PANEL_TYPE9,
	LCD_PANEL_TYPE4,
	LCD_PANEL_COUNT,
};

// 16-bit colours, RGB565.
#define LCD_BLACK   0x0000
#define LCD_WHITE   0xFFFF
#define LCD_RED     0xF800
#define LCD_GREEN   0x07E0
#define LCD_BLUE    0x001F
#define LCD_YELLOW  0xFFE0
#define LCD_CYAN    0x07FF
#define LCD_MAGENTA 0xF81F
#define LCD_GREY    0x7BEF

// Resets the panel (a 10 ms pulse on its reset line, then a software
// reset), sets up the SPI pins and sends the init table. Blocks for about
// 450 ms.
void lcd_init(enum lcd_panel panel);

void lcd_backlight(int on);

// Puts the panel to sleep, for the watch switched off; lcd_init() wakes it.
void lcd_sleep(void);

// What the panel answers, read the way the stock firmware reads its ID:
// the 4 bytes of ID (command 04) read at the start of lcd_init(), the ID
// again now, 5 bytes of display status (09) and 2 of power mode (0A). All FF
// or all 00 means nothing answered. Needs lcd_init() first.
#define LCD_REPORT_SIZE 15
void lcd_read_report(u8 out[LCD_REPORT_SIZE]);

// Fills the panel's whole memory, beyond the visible area, so that
// differences between panel makes in where the image starts don't leave
// stale pixels.
void lcd_clear(u16 colour);

void lcd_fill_rect(int x, int y, int width, int height, u16 colour);

typedef struct {
	s16 x;
	s16 y;
} lcd_point_t;

// Fills a polygon of up to LCD_POLYGON_MAX_POINTS corners, convex or not:
// each row is filled where its centre is inside the outline.
#define LCD_POLYGON_MAX_POINTS 8
void lcd_fill_polygon(const lcd_point_t *points, int count, u16 colour);

// Draws a 1-bit picture: `colour` where a bit is set, `background` where
// not. The bytes go column by column, each holding 8 rows with the top one
// in bit 0, so a row of 8 takes `width` bytes (the stock firmware's fonts).
void lcd_draw_mask(int x, int y, int width, int height, const u8 *bits, u16 colour, u16 background);

// Draws a picture of RGB332 bytes, rows top to bottom. 0 is transparent:
// it's drawn in `background`. Other values get their low bits set, as the
// stock firmware sends them.
void lcd_draw_rgb332(int x, int y, int width, int height, const u8 *pixels, u16 background);

// Draws ASCII text in the 5 x 7 font (font.h), each dot `scale` pixels wide,
// in cells of 6 x 8 dots.
void lcd_draw_text(int x, int y, const char *text, u16 colour, u16 background, int scale);

#endif
