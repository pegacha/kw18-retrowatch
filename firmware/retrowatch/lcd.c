// The KW18's screen. See lcd.h.

#include "lcd.h"

#include "board.h"
#include "font.h"

// The panel's memory is 132 x 162 on these controllers; the visible 128 x 160
// sits somewhere inside it, depending on the make.
#define RAM_LONG_SIDE  162
#define RAM_SHORT_SIDE 132

#define SLEEP_OUT_WAIT_MS 120
#define RESET_LOW_MS 10
#define RESET_WAIT_MS 150   // after either reset

// Where the visible 160 x 80 starts in the panel's memory, per make. From the
// stock firmware's tables at 0x19574 (columns) and 0x19404 (rows), set in
// lcd_init().
static int column_offset;
static int row_offset;

// The panel's ID as read at the start of lcd_init(), before anything was sent.
static u8 id_at_start[4];

// Init tables from the stock firmware, as (kind, byte) pairs: kind 0 is a
// command, 1 a data byte for the command before it.
#define C(v) 0, (v)
#define D(v) 1, (v)

// Stock firmware 2806, flash 0x19308: used for most panel IDs.
static const u8 kPanelDefault[] = {
	C(0xFF), D(0xA5),
	C(0x3A), D(0x65),
	C(0x51), D(0x14),
	C(0x53), D(0x11),
	C(0x62), D(0x20),
	C(0x86), D(0x00),
	C(0x87), D(0x1A),
	C(0x88), D(0x11),
	C(0x89), D(0x1C),
	C(0x61), D(0x16),
	C(0x93), D(0x12),
	C(0x95), D(0x10),
	C(0x96), D(0x0E),
	C(0xB5), D(0x20),
	C(0xC3), D(0x11),
	C(0x83), D(0x10),
	C(0x2A), D(0x00), D(0x84), D(0x00), D(0x84),
	C(0x2B), D(0x00), D(0x00), D(0x00), D(0x1F),
	C(0x2C), D(0x00), D(0x00), D(0x00), D(0x00), D(0x00), D(0x00), D(0x00), D(0x00), D(0x00),
	D(0x00), D(0x00), D(0x13), D(0x00), D(0x11), D(0x00), D(0x16), D(0x00), D(0x05), D(0x00),
	D(0x0D), D(0x00), D(0x0C), D(0x00), D(0x0D), D(0x00), D(0x1E), D(0x00), D(0x1B), D(0x00),
	D(0x1B), D(0x00), D(0x1F), D(0x00), D(0x00), D(0x00), D(0x00), D(0x00), D(0x00), D(0x00),
	D(0x00), D(0x00), D(0x00), D(0x00), D(0x0C), D(0x00), D(0x09), D(0x00), D(0x0E), D(0x00),
	D(0x00), D(0x00), D(0x04), D(0x00), D(0x04), D(0x00), D(0x01), D(0x00), D(0x12), D(0x00),
	D(0x13), D(0x00), D(0x0C), D(0x00), D(0x1A),
	C(0x2A), D(0x00), D(0x00), D(0x00), D(0x7F),
	C(0x2B), D(0x00), D(0x00), D(0x00), D(0x9F),
	C(0x83), D(0x00),
	C(0xFF), D(0x00),
	C(0x11),
	C(0x21),
	C(0x36), D(0x60),
	C(0x29),
};

// Stock firmware 2806, flash 0x19418: the panel type it calls 9.
static const u8 kPanelType9[] = {
	C(0xFF), D(0xA5),
	C(0x3E), D(0x09),
	C(0x3A), D(0x65),
	C(0x82), D(0x00),
	C(0x98), D(0x00),
	C(0x63), D(0x0F),
	C(0x64), D(0x0F),
	C(0xB4), D(0x34),
	C(0xB5), D(0x30),
	C(0x83), D(0x03),
	C(0x86), D(0x04),
	C(0x87), D(0x16),
	C(0x88), D(0x2F),
	C(0x89), D(0x29),
	C(0x93), D(0x63),
	C(0x96), D(0x81),
	C(0xC3), D(0x11),
	C(0xE6), D(0x00),
	C(0x99), D(0x01),
	C(0x70), D(0x07),
	C(0x71), D(0x21),
	C(0x72), D(0x15),
	C(0x73), D(0x0F),
	C(0x74), D(0x16),
	C(0x75), D(0x18),
	C(0x76), D(0x2E),
	C(0x77), D(0x0A),
	C(0x78), D(0x07),
	C(0x79), D(0x3A),
	C(0x7A), D(0x04),
	C(0x7B), D(0x09),
	C(0x7C), D(0x0E),
	C(0x7D), D(0x1B),
	C(0x7E), D(0x20),
	C(0x7F), D(0x08),
	C(0xA0), D(0x30),
	C(0xA1), D(0x2F),
	C(0xA2), D(0x0D),
	C(0xA3), D(0x13),
	C(0xA4), D(0x0D),
	C(0xA5), D(0x23),
	C(0xA6), D(0x42),
	C(0xA7), D(0x07),
	C(0xA8), D(0x09),
	C(0xA9), D(0x3D),
	C(0xAA), D(0x09),
	C(0xAB), D(0x12),
	C(0xAC), D(0x09),
	C(0xAD), D(0x04),
	C(0xAE), D(0x29),
	C(0xAF), D(0x07),
	C(0xFF), D(0x00),
	C(0x11),
	C(0x36), D(0xA8),
	C(0x29),
};

// Stock firmware 2806, flash 0x194F0: the panel type it calls 4 (starts
// with FE EF, like GalaxyCore controllers).
static const u8 kPanelType4[] = {
	C(0xFE),
	C(0xEF),
	C(0xB0), D(0xC0),
	C(0xB2), D(0x25),
	C(0xB3), D(0x03),
	C(0xB7), D(0x01),
	C(0xB6), D(0x19),
	C(0xAC), D(0xCB),
	C(0xAB), D(0x0F),
	C(0x3A), D(0x05),
	C(0xB4), D(0x04),
	C(0xA8), D(0x0C),
	C(0xB8), D(0x08),
	C(0xEA), D(0x4F),
	C(0xE8), D(0x2C),
	C(0xC6), D(0x2A),
	C(0xC7), D(0x1F),
	C(0xF0), D(0x09), D(0x29), D(0x08), D(0x39), D(0xA4), D(0x1F), D(0x13), D(0x60), D(0x00),
	D(0x08), D(0x08), D(0x16), D(0x10), D(0x1F),
	C(0xF1), D(0x17), D(0x2A), D(0x58), D(0x3E), D(0xD6), D(0x16), D(0x3F), D(0x60), D(0x04),
	D(0x06), D(0x0D), D(0x1F), D(0x1C), D(0x10),
	C(0x36), D(0xA0),
	C(0x29),
};

#undef C
#undef D

// ---------------------------------------------------------------------------
// SPI.

static void spi_send(u8 byte)
{
	reg_spi_data = byte;
	while (reg_spi_ctrl & FLD_SPI_BUSY) {
	}
}

static void begin(void)
{
	gpio_write(PIN_LCD_CS, 0);
}

static void end(void)
{
	gpio_write(PIN_LCD_CS, 1);
}

static void command(u8 cmd)
{
	gpio_write(PIN_LCD_DC, 0);
	spi_send(cmd);
	gpio_write(PIN_LCD_DC, 1);
}

// A window in the panel's memory, without the visible area's offset.
static void set_ram_window(int x, int y, int width, int height)
{
	int x_end = x + width - 1;
	int y_end = y + height - 1;
	command(0x2A);  // column range
	spi_send(x >> 8);
	spi_send(x);
	spi_send(x_end >> 8);
	spi_send(x_end);
	command(0x2B);  // row range
	spi_send(y >> 8);
	spi_send(y);
	spi_send(y_end >> 8);
	spi_send(y_end);
	command(0x2C);  // pixels follow
}

// A window on the visible screen.
static void set_window(int x, int y, int width, int height)
{
	set_ram_window(x + column_offset, y + row_offset, width, height);
}

static void send_table(const u8 *table, int length)
{
	begin();
	for (int i = 0; i < length; i += 2) {
		if (table[i] == 0) {
			gpio_write(PIN_LCD_DC, 0);
			spi_send(table[i + 1]);
			gpio_write(PIN_LCD_DC, 1);
		} else {
			spi_send(table[i + 1]);
		}
	}
	end();
}

// ---------------------------------------------------------------------------
// Reading from the panel, as the stock firmware 2806 reads its ID (0xD788,
// 0xD9F8, 0x11724): the SPI pins become plain GPIO, the command is clocked
// out, then the reply is clocked in on the same data line, which the panel
// drives once the command is in.

static void clock_pulse(void)
{
	gpio_write(PIN_LCD_CLOCK, 1);
	gpio_write(PIN_LCD_CLOCK, 0);
}

static void read_from_panel(u8 cmd, u8 *out, int length)
{
	gpio_set_func(PIN_LCD_MOSI, AS_GPIO);
	gpio_set_func(PIN_LCD_CLOCK, AS_GPIO);
	gpio_write(PIN_LCD_CLOCK, 0);
	gpio_set_output_en(PIN_LCD_CLOCK, 1);
	gpio_set_output_en(PIN_LCD_MOSI, 1);

	begin();
	gpio_write(PIN_LCD_DC, 0);
	for (int bit = 7; bit >= 0; --bit) {
		gpio_write(PIN_LCD_MOSI, (cmd >> bit) & 1);
		clock_pulse();
	}
	gpio_write(PIN_LCD_DC, 1);

	gpio_set_output_en(PIN_LCD_MOSI, 0);
	gpio_setup_up_down_resistor(PIN_LCD_MOSI, GPIO_PULL_UP_10K);
	for (int i = 0; i < length; ++i) {
		u8 value = 0;
		for (int bit = 0; bit < 8; ++bit) {
			clock_pulse();
			value = (value << 1) | (gpio_read(PIN_LCD_MOSI) ? 1 : 0);
		}
		out[i] = value;
	}
	end();

	gpio_setup_up_down_resistor(PIN_LCD_MOSI, GPIO_PULL_UP_DOWN_FLOAT);
	gpio_set_func(PIN_LCD_MOSI, AS_SPI_MDO);
	gpio_set_func(PIN_LCD_CLOCK, AS_SPI_MCK);
}

void lcd_read_report(u8 out[LCD_REPORT_SIZE])
{
	memcpy(out, id_at_start, sizeof id_at_start);
	read_from_panel(0x04, out + 4, 4);   // the ID again, now
	read_from_panel(0x09, out + 8, 5);   // the display status
	read_from_panel(0x0A, out + 13, 2);  // the power mode
}

// ---------------------------------------------------------------------------

void lcd_init(enum lcd_panel panel)
{
	// A pulse on the reset line first. The stock firmware only drives it
	// high, but on 2026-12-18 the panel got stuck: it answered and took its
	// set-up, display on, yet showed nothing, through restarts and the
	// software reset below. Only a reset pulse (or cutting its power by
	// reseating the cable) brought the picture back.
	gpio_set_func(PIN_LCD_RESET, AS_GPIO);
	gpio_set_input_en(PIN_LCD_RESET, 0);
	gpio_write(PIN_LCD_RESET, 0);
	gpio_set_output_en(PIN_LCD_RESET, 1);
	sleep_ms(RESET_LOW_MS);
	gpio_write(PIN_LCD_RESET, 1);
	sleep_ms(RESET_WAIT_MS);
	gpio_set_func(PIN_LCD_CS, AS_GPIO);
	gpio_set_output_en(PIN_LCD_CS, 1);
	gpio_write(PIN_LCD_CS, 1);
	gpio_set_func(PIN_LCD_DC, AS_GPIO);
	gpio_set_output_en(PIN_LCD_DC, 1);
	gpio_write(PIN_LCD_DC, 1);
	gpio_set_func(PIN_LCD_BACKLIGHT, AS_GPIO);
	gpio_set_output_en(PIN_LCD_BACKLIGHT, 1);
	gpio_write(PIN_LCD_BACKLIGHT, 0);  // dark until something is drawn

	// 8 MHz, mode 0, set up as the stock firmware does it. Only the data-out
	// and clock pins: the screen is never read here. The SDK's
	// spi_master_set_pin() isn't used because it would also make PC2, the
	// touch input, the SPI chip select.
	spi_master_init(0, SPI_MODE0);
	gpio_set_func(PIN_LCD_MOSI, AS_SPI_MDO);
	gpio_set_func(PIN_LCD_CLOCK, AS_SPI_MCK);
	gpio_set_input_en(PIN_LCD_MOSI, 1);
	gpio_set_input_en(PIN_LCD_CLOCK, 1);
	gpio_set_data_strength(PIN_LCD_MOSI, 0);
	gpio_set_data_strength(PIN_LCD_CLOCK, 0);
	reg_spi_ctrl &= ~(FLD_SPI_DATA_OUT_DIS | FLD_SPI_RD);

	// The stock firmware reads the ID first, to pick its table.
	read_from_panel(0x04, id_at_start, sizeof id_at_start);

	// Start from the panel's defaults. Restarting the chip doesn't reset the
	// panel, so whatever an earlier firmware or table set would stay: colour
	// inversion did, after RetroWatch 11 (2026-12-17). The stock tables
	// expect the state after power-on, which a software reset gives.
	begin();
	command(0x01);
	end();
	sleep_ms(RESET_WAIT_MS);

	// Wake the panel first: not every table does.
	begin();
	command(0x11);
	end();
	sleep_ms(SLEEP_OUT_WAIT_MS);

	switch (panel) {
	case LCD_PANEL_TYPE9:
		send_table(kPanelType9, sizeof kPanelType9);
		column_offset = 0;
		row_offset = 24;
		break;
	case LCD_PANEL_TYPE4:
		send_table(kPanelType4, sizeof kPanelType4);
		column_offset = 0;
		row_offset = 24;
		break;
	default:
		// The stock firmware uses this table for seven panel types; all but
		// one of them have these offsets.
		send_table(kPanelDefault, sizeof kPanelDefault);
		column_offset = 1;
		row_offset = 26;
		break;
	}
}

// Display off (28), then sleep in (10): the panel's own low-power state.
// lcd_init() wakes it with its reset.
void lcd_sleep(void)
{
	begin();
	command(0x28);
	command(0x10);
	end();
}

void lcd_backlight(int on)
{
	gpio_write(PIN_LCD_BACKLIGHT, on ? 1 : 0);
}

void lcd_clear(u16 colour)
{
	begin();
	set_ram_window(0, 0, RAM_LONG_SIDE, RAM_SHORT_SIDE);
	for (int i = 0; i < RAM_LONG_SIDE * RAM_SHORT_SIDE; ++i) {
		spi_send(colour >> 8);
		spi_send(colour);
	}
	end();
}

void lcd_fill_rect(int x, int y, int width, int height, u16 colour)
{
	if (width <= 0 || height <= 0) {
		return;
	}
	begin();
	set_window(x, y, width, height);
	for (int i = 0; i < width * height; ++i) {
		spi_send(colour >> 8);
		spi_send(colour);
	}
	end();
}

void lcd_fill_polygon(const lcd_point_t *points, int count, u16 colour)
{
	if (count < 3 || count > LCD_POLYGON_MAX_POINTS) {
		return;
	}
	int top = points[0].y;
	int bottom = points[0].y;
	for (int i = 1; i < count; ++i) {
		if (points[i].y < top) {
			top = points[i].y;
		}
		if (points[i].y > bottom) {
			bottom = points[i].y;
		}
	}
	for (int y = top; y <= bottom; ++y) {
		// Where the outline crosses this row's centre, in doubled units to
		// keep the half pixel.
		int centre = 2 * y + 1;
		int crossings[LCD_POLYGON_MAX_POINTS];
		int found = 0;
		for (int i = 0; i < count; ++i) {
			const lcd_point_t *a = &points[i];
			const lcd_point_t *b = &points[(i + 1) % count];
			if ((2 * a->y <= centre) != (2 * b->y <= centre)) {
				crossings[found++] = a->x + (centre - 2 * a->y) * (b->x - a->x) / (2 * (b->y - a->y));
			}
		}
		for (int i = 1; i < found; ++i) {
			for (int j = i; j > 0 && crossings[j - 1] > crossings[j]; --j) {
				int swap = crossings[j];
				crossings[j] = crossings[j - 1];
				crossings[j - 1] = swap;
			}
		}
		for (int i = 0; i + 1 < found; i += 2) {
			lcd_fill_rect(crossings[i], y, crossings[i + 1] - crossings[i], 1, colour);
		}
	}
}

static void send_pixel(u16 pixel)
{
	spi_send(pixel >> 8);
	spi_send(pixel);
}

void lcd_draw_mask(int x, int y, int width, int height, const u8 *bits, u16 colour, u16 background)
{
	begin();
	set_window(x, y, width, height);
	for (int row = 0; row < height; ++row) {
		const u8 *band = bits + (row >> 3) * width;
		int bit = row & 7;
		for (int col = 0; col < width; ++col) {
			send_pixel((band[col] >> bit) & 1 ? colour : background);
		}
	}
	end();
}

void lcd_draw_rgb332(int x, int y, int width, int height, const u8 *pixels, u16 background)
{
	begin();
	set_window(x, y, width, height);
	for (int i = 0; i < width * height; ++i) {
		u8 p = pixels[i];
		send_pixel(p ? (p & 0xE0) << 8 | (p & 0x1C) << 6 | (p & 0x03) << 3 | 0x18E7 : background);
	}
	end();
}

void lcd_draw_text(int x, int y, const char *text, u16 colour, u16 background, int scale)
{
	// Each cell is the glyph plus a blank column and row.
	for (; *text; ++text, x += LCD_CHAR_WIDTH * scale) {
		const u8 *columns = font_glyph(*text);
		begin();
		set_window(x, y, LCD_CHAR_WIDTH * scale, LCD_CHAR_HEIGHT * scale);
		for (int row = 0; row < LCD_CHAR_HEIGHT * scale; ++row) {
			int dot_row = row / scale;
			for (int col = 0; col < LCD_CHAR_WIDTH * scale; ++col) {
				int dot_col = col / scale;
				int lit = dot_col < FONT_WIDTH && dot_row < FONT_HEIGHT && (columns[dot_col] >> dot_row) & 1;
				u16 pixel = lit ? colour : background;
				spi_send(pixel >> 8);
				spi_send(pixel);
			}
		}
		end();
	}
}
