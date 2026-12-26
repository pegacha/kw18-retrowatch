// Host test of the whole watch: the real main loop, screens, commands,
// schedule, history, faces and update gate, with only the hardware, the
// Bluetooth stack and restore.c simulated. Each test starts a watch of its
// own, presses its button, sends it packets and looks at its screen.
//
// The firmware's main() never returns, so it runs in a context of its own:
// every main-loop pass hands over here through blt_sdk_main_loop().

#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

#include "activity.h"
#include "battery.h"
#include "bluetooth.h"
#include "board.h"
#include "drivers.h"
#include "face_builtin.h"
#include "face_store.h"
#include "factory_data.h"
#include "flash_sim.h"
#include "heart.h"
#include "history.h"
#include "lcd.h"
#include "motor.h"
#include "restore.h"
#include "stack/ble/ble.h"
#include "stack_check.h"
#include "update_gate.h"
#include "wall_clock.h"

int firmware_main(void);

#define NOON      (1766361600u + 12 * 3600)  // Monday 2025-12-22, 12:00
#define PASS_US   5000                       // a main-loop pass
#define BANK      0x1C000

// ---------------------------------------------------------------------------
// The simulated hardware.

u8 test_gpio_registers[24];
u8 reg_gpio_wakeup_and_irq_en;
u32 ota_program_offset;

static u32 now;                // system ticks, 16 a microsecond
static unsigned long long elapsed_us;
static u32 pass_us = PASS_US;
static long passes, passes_asleep;
static int button, touch, charger;
static int battery_raw_mv = 2500;
static int backlight;
static int motor_pin, motor_starts;
static u8 suspend_mask;
static int linked;
static int restarted;
static u32 steps, movement;
static int raised;
static int measuring, heart_starts;
static u32 measuring_since;
static restore_report_t watch = {.state = RESTORE_KEPT, .banks_known = 1, .own_bank = 0x20000};
static int erase_fails;
static int erased_sectors;
static int update_packets;
static void (*update_result)(int result);

u32 clock_time(void) { return now; }
int clock_time_exceed(u32 ref, u32 us) { return (u32)(now - ref) > us * sys_tick_per_us; }

static void pass_time(u32 us)
{
	now += us * sys_tick_per_us;
	elapsed_us += us;
}

void sleep_us(u32 us) { pass_time(us); }
void start_reboot(void) { restarted = 1; }
void cpu_wakeup_init(void) {}
void clock_init(int clock) {}
void irq_enable(void) {}
void irq_blt_sdk_handler(void) {}
void blc_pm_select_internal_32k_crystal(void) {}
u8 blc_ll_getTxFifoNumber(void) { return 0; }

int gpio_read(int pin)
{
	return pin == PIN_BUTTON ? !button : pin == PIN_CHARGER ? charger : pin == PIN_TOUCH ? touch : 0;
}

void gpio_write(int pin, int level)
{
	if (pin == PIN_MOTOR) {
		motor_starts += level && !motor_pin;
		motor_pin = level;
	}
}

void gpio_set_wakeup(int pin, unsigned int pol, int en) {}
u8 host_register(u32 address) { return 0; }
int cpu_sleep_wakeup(int mode, int sources, u32 wakeup_tick) { return 0; }
void bls_pm_setSuspendMask(u8 mask) { suspend_mask = mask; }
void bls_pm_setWakeupSource(u16 source) {}
void bls_pm_setAppWakeupLowPower(u32 wakeup_tick, u8 enable) {}
void adc_init(void) {}
void adc_base_init(int pin) {}
int adc_set_sample_and_get_result(void) { return battery_raw_mv; }
u32 flash_read_mid(void) { return 0; }
void flash_read_uid(u8 command, u8 *out) { memset(out, 0, 16); }

void stack_check_init(void) {}
u32 stack_check_unused(void) { return 0; }

void activity_init(void) {}
void activity_poll(void) {}
u32 activity_next_read(void) { return now; }

int activity_take_raise(void)
{
	int was = raised;
	raised = 0;
	return was;
}

void activity_latest_sample(s16 out[3]) { memset(out, 0, 6); }
u32 activity_steps_total(void) { return steps; }
u32 activity_movement_total(void) { return movement; }
int activity_sensor_working(void) { return 1; }

int heart_init(void) { return 1; }
int heart_present(void) { return 1; }
void heart_start(void) { measuring = 1; }
void heart_stop(void) { measuring = 0; }
int heart_running(void) { return measuring; }
int heart_read(u8 *out, int max) { return 0; }
int heart_measuring(void) { return measuring; }
int heart_measure_seconds_left(void) { return 30; }
int heart_last_bpm(void) { return 0; }
int heart_write_register(u8 reg, u8 value) { return 1; }
int heart_read_registers(u8 reg, u8 *out, int length) { return 1; }

void heart_measure_start(void)
{
	if (!measuring) {
		++heart_starts;
		measuring = 1;
		measuring_since = now;
	}
}

void heart_poll(void)
{
	if (measuring && clock_time_exceed(measuring_since, HEART_MEASURE_MS * 1000)) {
		measuring = 0;
	}
}

// The panel: the texts on it, by where they start.
#define MAX_TEXTS 40
static struct {
	int x, y;
	char text[40];
} texts[MAX_TEXTS];
static int text_count;
static int past_the_edge;
static int polygons;
static long area_pixels;

static void panel_cleared(void)
{
	text_count = 0;
	polygons = 0;
	area_pixels = 0;
}

void lcd_init(enum lcd_panel panel) { panel_cleared(); backlight = 0; }
void lcd_sleep(void) {}
void lcd_backlight(int on) { backlight = on; }
void lcd_read_report(u8 out[LCD_REPORT_SIZE]) { memset(out, 0, LCD_REPORT_SIZE); }
void lcd_clear(u16 colour) { panel_cleared(); }
void lcd_fill_rect(int x, int y, int width, int height, u16 colour)
{
	if (width == LCD_WIDTH && height == LCD_HEIGHT) {
		panel_cleared();
	}
}
void lcd_fill_polygon(const lcd_point_t *points, int count, u16 colour) { ++polygons; }
void lcd_area_begin(int x, int y, int width, int height) {}
void lcd_area_pixels(const u16 *pixels, int count) { area_pixels += count; }
void lcd_area_end(void) {}

void lcd_draw_text(int x, int y, const char *text, u16 colour, u16 background, int scale)
{
	int length = strlen(text);
	while (length > 0 && text[length - 1] == ' ') {
		--length;
	}
	past_the_edge |= x + length * LCD_CHAR_WIDTH * scale > LCD_WIDTH
		|| y + (LCD_CHAR_HEIGHT - 1) * scale > LCD_HEIGHT;
	int i = 0;
	while (i < text_count && (texts[i].x != x || texts[i].y != y)) {
		++i;
	}
	if (i == MAX_TEXTS || length >= (int)sizeof texts[0].text) {
		printf("too much text\n");
		exit(1);
	}
	text_count = i == text_count ? i + 1 : text_count;
	texts[i].x = x;
	texts[i].y = y;
	memcpy(texts[i].text, text, length);
	texts[i].text[length] = 0;
}

static int on_screen(const char *text)
{
	for (int i = 0; i < text_count; ++i) {
		if (strstr(texts[i].text, text)) {
			return 1;
		}
	}
	return 0;
}

// The link: what the watch sent, newest last.
#define MAX_SENT 200
static u8 sent[MAX_SENT][20];
static int sent_count;
static bluetooth_link_fn link_changed;
static bluetooth_command_fn on_command;

void bluetooth_init(const u8 mac[6], bluetooth_command_fn command, bluetooth_link_fn link)
{
	on_command = command;
	link_changed = link;
}

int bluetooth_send(const u8 *packet)
{
	if (!linked) {
		return 0;
	}
	if (sent_count == MAX_SENT) {
		memmove(sent, sent + 1, sizeof sent - sizeof sent[0]);
		--sent_count;
	}
	memcpy(sent[sent_count++], packet, 20);
	return 1;
}

int bluetooth_connected(void) { return linked; }
int bluetooth_replies_on(void) { return linked; }
void bluetooth_set_battery_level(int percent) {}
int bluetooth_set_name(const u8 *name, int length) { return 1; }
int bluetooth_name(u8 *out) { return 0; }

static void set_link(int on)
{
	if (linked != on) {
		linked = on;
		link_changed(on);
	}
}

void bluetooth_set_radio(int on)
{
	if (!on) {
		set_link(0);
	}
}

static int was_sent(u8 a, u8 b)
{
	for (int i = 0; i < sent_count; ++i) {
		if (sent[i][0] == a && sent[i][1] == b) {
			return 1;
		}
	}
	return 0;
}

static const u8 *last_sent(u8 opcode)
{
	static const u8 none[20];
	for (int i = sent_count - 1; i >= 0; --i) {
		if (sent[i][0] == opcode) {
			return sent[i];
		}
	}
	return none;
}

// restore.c has its own tests: here it only says what the watch is.
void restore_stock_firmware(restore_report_t *report) { *report = watch; }
int restore_can_go_back(const restore_report_t *report) { return report->state == RESTORE_KEPT; }
int restore_keep(restore_report_t *report) { return RESTORE_OK; }
int restore_go_back(restore_report_t *report) { return RESTORE_OK; }
u32 restore_flash_crc(u32 address, u32 length) { return 0; }
void restore_read_flash(u32 address, u32 length, u8 *buffer) { memset(buffer, 0xFF, length); }

int restore_release_previous(restore_report_t *report)
{
	report->stock_bank = 0;
	return RESTORE_OK;
}

int restore_erase_released(u32 address)
{
	++erased_sectors;
	return !erase_fails;
}

int otaWrite(void *packet) { ++update_packets; return 0; }
void bls_ota_setTimeout(u32 us) {}
void bls_ota_setFirmwareSizeAndOffset(int size_k, u32 offset) {}
void bls_ota_registerResultIndicateCb(void (*callback)(int result)) { update_result = callback; }

void factory_choose_identity(u8 mac[6], u8 device_info[DEVICE_INFO_SIZE])
{
	memset(mac, 0, 6);
	memset(device_info, 0, DEVICE_INFO_SIZE);
	device_info[0] = 0x0C;
}

// ---------------------------------------------------------------------------
// Running it.

static ucontext_t test_context, watch_context;
static char watch_stack[256 * 1024];

static void run_watch(void)
{
	firmware_main();
}

void blt_sdk_main_loop(void)
{
	pass_time(pass_us);
	++passes;
	passes_asleep += suspend_mask != SUSPEND_DISABLE;
	swapcontext(&watch_context, &test_context);
}

static void run(double seconds)
{
	unsigned long long end = elapsed_us + (unsigned long long)(seconds * 1e6);
	while (elapsed_us < end) {
		swapcontext(&test_context, &watch_context);
	}
}

static void press_for(double seconds)
{
	button = 1;
	run(seconds);
	button = 0;
	run(0.2);
}

static void press(void) { press_for(0.2); }
static void hold(void) { press_for(3.2); }

// Presses until a screen with this title shows.
static int go_to(const char *title)
{
	for (int i = 0; i < 12; ++i) {
		if (backlight && on_screen(title)) {
			return 1;
		}
		press();
	}
	return 0;
}

// A packet as the app sends it: 20 bytes, zeros at the end.
static void send(const char *hex)
{
	u8 packet[20] = {0};
	int length = 0;
	unsigned value;
	int used;
	while (sscanf(hex, "%x%n", &value, &used) == 1) {
		packet[length++] = value;
		hex += used;
	}
	on_command(packet, sizeof packet);
	run(0.1);
}

static void set_time(u32 seconds)
{
	u8 p[6] = {1, seconds, seconds >> 8, seconds >> 16, seconds >> 24};
	p[5] = p[1] + p[2] + p[3] + p[4];
	on_command(p, sizeof p);
	run(0.1);
}

static void notify(int type)
{
	char header[40];
	sprintf(header, "12 04 01 00 %x", type);
	send(header);
	send("12 04 04 48 49");
}

static int failures;
static const char *test_name;

static void check(int ok, const char *what)
{
	if (!ok) {
		printf("FAIL %s: %s\n", test_name, what);
		++failures;
	}
}

static double share_asleep(double seconds)
{
	long before = passes, asleep_before = passes_asleep;
	run(seconds);
	return (double)(passes_asleep - asleep_before) / (passes - before);
}

static void start(void)
{
	getcontext(&watch_context);
	watch_context.uc_stack.ss_sp = watch_stack;
	watch_context.uc_stack.ss_size = sizeof watch_stack;
	watch_context.uc_link = NULL;
	makecontext(&watch_context, run_watch, 0);
	run(0.1);
	set_link(1);
	run(125);  // past the two minutes it never sleeps in
	set_time(NOON);
}

// ---------------------------------------------------------------------------
// The tests.

static void test_steps_through_the_screens(void)
{
	start();
	static const char *const kTitles[] = {"STEPS", "SLEEP", "HEART RATE", "MESSAGES", "MUSIC", "FIND PHONE",
	                                      "STOPWATCH", "POWER", "RETROWATCH VERSION"};
	press();  // the first only lights it
	check(area_pixels > 0, "the face is drawn");
	for (unsigned i = 0; i < sizeof kTitles / sizeof kTitles[0]; ++i) {
		press();
		check(on_screen(kTitles[i]), kTitles[i]);
	}
	send("7E 01 01 02");  // the face and the info screen
	press();
	press();
	check(on_screen("RETROWATCH VERSION"), "switched-off screens are left out");
	run(3 * 86400.0 / 4);
	check(!backlight, "the screen goes dark by itself");
}

static void test_back_to_the_face(void)
{
	static const char *const kTitles[] = {"STEPS", "SLEEP", "HEART RATE", "MESSAGES", "MUSIC", "FIND PHONE",
	                                      "STOPWATCH", "POWER", "RETROWATCH VERSION"};
	start();
	for (unsigned i = 0; i < sizeof kTitles / sizeof kTitles[0]; ++i) {
		check(go_to(kTitles[i]), kTitles[i]);
		run(12);
		press();
		check(backlight && !on_screen(kTitles[i]), "gone dark, a press shows the face");
		press();
		check(on_screen("STEPS"), "and the next one the first screen");
	}
	check(go_to("STOPWATCH"), "the stopwatch");
	hold();
	run(12);
	press();
	check(backlight && on_screen("STOPWATCH"), "running, it stays");
	hold();
	run(12);
	press();
	check(!on_screen("STOPWATCH"), "stopped, it doesn't");
	check(go_to("FIND PHONE"), "the find screen");
	hold();
	run(12);
	press();
	check(on_screen("HOLD: STOP"), "a ringing phone can still be stopped");
}

static void test_switching_off(void)
{
	start();
	send("05 01");  // buzz when the phone goes
	check(go_to("POWER"), "the power screen");
	hold();
	check(on_screen("> SWITCH OFF"), "a hold opens the menu");
	hold();
	check(!backlight, "switched off, the screen is dark");
	run(60);
	check(!backlight && !linked, "and stays dark");
	hold();
	set_link(1);
	run(15);
	check(!on_screen("LOST"), "switched on, it doesn't say the phone was lost");
	set_link(0);
	run(12);
	check(on_screen("LOST"), "it does when the phone really goes");
}

static void test_find_the_watch(void)
{
	start();
	run(20);
	double before = share_asleep(60);
	send("04 01");
	run(2);
	check(on_screen("HERE") && motor_starts > 0, "it shows itself and buzzes");
	press();
	check(!on_screen("HERE"), "a press stops it");
	run(20);
	double after = share_asleep(60);
	check(before > 0.5 && after > 0.9 * before, "and it sleeps again, without the app's stop");
}

static void test_holds(void)
{
	start();
	check(go_to("HEART RATE"), "the heart screen");
	touch = 1;
	run(0.2);
	touch = 0;
	check(heart_starts == 0, "a touch doesn't measure");
	run(8);  // 10 s of light: the hold passes the end of it
	hold();
	check(heart_starts == 1, "a hold that outlasts the light still measures");

	run(45);
	check(go_to("MUSIC"), "the music screen");
	button = 1;
	run(1);
	notify(1);  // a call, while the button is down
	run(2.5);
	button = 0;
	run(0.2);
	check(!was_sent(0x1F, 0), "a hold begun before a call doesn't reject it");
	check(on_screen("HOLD: REJECT CALL"), "the call shows");
	press();
	int starts = motor_starts;
	run(5);
	check(motor_starts == starts && on_screen("HOLD: REJECT CALL"), "a press silences it");
	hold();
	check(was_sent(0x1F, 0), "a hold then rejects it");
}

static void test_music(void)
{
	start();
	check(go_to("MUSIC"), "the music screen");
	check(on_screen("HOLD: PAUSE"), "it says what a hold does");
	hold();
	check(was_sent(0x33, 1), "a hold pauses");
	check(on_screen("> PLAY"), "and opens the menu");
	press();
	check(on_screen("> NEXT"), "a press moves on");
	hold();
	check(was_sent(0x33, 3), "a hold there skips the track");
	press();
	hold();
	check(was_sent(0x33, 2), "or goes back one");
	run(15);
	check(go_to("MUSIC") && on_screen("HOLD: PLAY"), "the menu closes with the light");

	check(go_to("FIND PHONE"), "the find screen");
	check(on_screen("HOLD: RING"), "it says what a hold does");
	hold();
	check(was_sent(0x06, 1) && on_screen("HOLD: STOP"), "a hold rings the phone");
}

static void test_camera(void)
{
	start();
	run(20);
	set_link(0);
	run(1);
	check(!backlight, "the phone going doesn't light the screen");
	set_link(1);
	send("07 01");
	check(on_screen("CAMERA"), "the app opens the camera screen");
	notify(8);
	check(on_screen("CAMERA"), "a message leaves it open");
	notify(1);
	check(on_screen("REJECT CALL") && was_sent(0x06, 3), "a call closes it, and the app is told");
	send("07 01");
	set_link(0);
	run(1);
	check(!on_screen("CAMERA"), "the phone going closes it");
}

static void test_messages(void)
{
	start();
	notify(8);
	check(on_screen("WHATSAPP") && on_screen("12:00"), "a message shows its app and its time");
	notify(23);
	check(on_screen("KAKAOTALK") && on_screen("12:00"), "however long the name");
	hold();
	check(on_screen("HI"), "a hold opens it");
}

// A message of the app's, 17 characters a packet.
static void notify_text(int type, const char *text)
{
	int packets = (strlen(text) + 16) / 17;
	char hex[80];
	sprintf(hex, "12 %x 01 00 %x", 3 + packets, type);
	send(hex);
	for (int i = 0; i < packets; ++i) {
		int used = sprintf(hex, "12 %x %x", 3 + packets, 4 + i);
		for (int j = i * 17; j < (i + 1) * 17 && text[j]; ++j) {
			used += sprintf(hex + used, " %x", (u8)text[j]);
		}
		send(hex);
	}
}

static void test_message_styles(void)
{
	static const char kLong[] = "Anna: the train is late again so start dinner without me please";
	start();
	notify_text(8, kLong);
	check(on_screen("WHATSAPP") && on_screen("HOLD: READ") && !on_screen("Anna"), "at first only the app shows");
	send("7E 02 01");
	check(was_sent(0x7E, 0xFF) && on_screen("WHATSAPP") && on_screen("Anna: the") && on_screen("again so..."),
	      "cut short: the first lines, then dots");
	check(!on_screen("HOLD: READ"), "and nothing of the other look");
	run(12);
	check(!backlight, "it goes dark as always");
	notify_text(8, "Ben: ok");
	check(on_screen("Ben: ok") && !on_screen("..."), "a short one has no dots");
	hold();
	check(on_screen("1/1"), "a hold still opens the reader");
	hold();

	send("7E 02 02");
	send("2A 01 05");
	notify_text(8, kLong);
	check(on_screen("Anna: the") && !on_screen("please"), "scrolling: it starts at the beginning");
	run(9);
	check(!on_screen("Anna: the") && on_screen("please"), "and gets to the end");
	check(backlight, "the light waits for that");
	run(3);
	check(!backlight, "and goes out after it");
	press();
	check(on_screen("Anna: the"), "a press soon after starts it over");

	notify_text(1, "Mum, calling from her new number");
	check(on_screen("CALL") && on_screen("Mum, calling") && on_screen("HOLD: REJECT CALL"),
	      "a call shows who, and how to reject it");
	run(5);
	check(on_screen("HOLD: REJECT CALL") && on_screen("number"), "also while it scrolls");
	notify_text(8, "Ben: ok");
	check(on_screen("Ben: ok") && on_screen("HOLD: REJECT CALL"), "a message during it still says so");
	run(60);
	notify_text(8, "Ben: ok");
	check(on_screen("Ben: ok") && !on_screen("HOLD"), "and none after it");

	send("7E 02 00");
	notify_text(8, kLong);
	check(on_screen("HOLD: READ") && !on_screen("Anna"), "and back to only the app");
	send("7E 02 09");
	check(on_screen("HOLD: READ"), "a style it doesn't know changes nothing");
}

static void test_old_messages(void)
{
	start();
	notify(8);
	run(12);
	check(!backlight, "a message goes dark");
	press();
	check(backlight && on_screen("WHATSAPP"), "a press soon after shows it again");
	run(20);
	press();
	check(backlight && !on_screen("WHATSAPP") && area_pixels > 0, "later, a press shows the face");
	run(20);

	notify(1);  // a call can be rejected for a minute
	run(30);
	press();
	hold();
	check(was_sent(0x06, 0x01) || on_screen("CALL"), "a call stays up while it can be rejected");
	run(80);
	press();
	check(!on_screen("CALL"), "and gives way after that");
}

static void test_raise(void)
{
	start();
	run(20);
	raised = 1;
	run(0.1);
	check(!backlight, "switched off, a raise does nothing");
	send("1B 01 08 00 16 00");
	raised = 1;
	run(0.1);
	check(backlight, "switched on, it lights the screen");

	check(go_to("STEPS"), "the activity screen");
	run(20);
	raised = 1;
	run(0.1);
	check(backlight && !on_screen("STEPS"), "it shows the time, whatever screen was left");
	run(20);
	notify(8);
	run(12);
	raised = 1;
	run(0.1);
	check(backlight && on_screen("WHATSAPP"), "or the message that has just come");
	run(20);
	raised = 1;
	run(0.1);
	check(backlight && !on_screen("WHATSAPP"), "but not an old one");
}

static void test_alarms(void)
{
	start();
	send("0D 00 02 0C 0A 01 01 01 01 01 01 01 00");
	send("1C 00 FE FF 00 47 00 59 00 4D");
	set_time(NOON + 9 * 60 + 58);
	run(4);
	check(on_screen("12:10") && on_screen("GYM"), "an alarm rings with its label");
	charger = 1;
	run(0.5);
	check(on_screen("GYM") && motor_pin + motor_starts > 0, "the charger doesn't stop it");
	press();
	check(!on_screen("GYM"), "a press does");
	charger = 0;
	run(5);
	set_time(NOON + 9 * 60 + 57);
	run(6);
	check(!on_screen("GYM"), "the clock put back a little, it doesn't ring again");

	send("0D 00 01 0C 14 00 00 00 00 00 00 00 01");  // once, no label, 12:20
	set_time(NOON + 19 * 60 + 58);
	run(4);
	check(on_screen("ALARM") && !on_screen("GYM"), "one without a label doesn't show the slot's old one");
	press();
	send("0D 01 02 0C 1E 00 00 00 00 00 00 00 01");  // once, labelled, 12:30
	send("1C 01 FE FF 00 54 00 45 00 41");
	set_time(NOON + 29 * 60 + 58);
	run(4);
	check(on_screen("TEA"), "one that rings once shows its own");
	press();
	send("0D 02 01 0C 28 01 01 01 01 01 01 01 00");
	set_time(NOON + 39 * 60 + 58);
	run(0.5);
	set_time(NOON + 41 * 60 + 1);
	run(1);
	check(on_screen("12:40") || on_screen("ALARM"), "the clock put on past an alarm, it still rings");
}

static void test_uptime_line(void)
{
	start();
	send("7E 01 01 02");
	run(1);
	pass_us = 100 * 1000 * 1000;
	run(150 * 86400.0);
	pass_us = PASS_US;
	check(go_to("RETROWATCH VERSION"), "the info screen");
	check(on_screen("UP 150D") && on_screen("HOLD:GO BACK"), "150 days on, the line is whole");
}

static void write_update_packet(u32 index, int l2cap_length)
{
	u8 raw[64] = {0};
	rf_packet_att_write_t *packet = (rf_packet_att_write_t *)raw;
	packet->l2capLen = l2cap_length;
	(&packet->value)[0] = index;
	(&packet->value)[1] = index >> 8;
	on_ota_write(raw);
}

static void test_update(void)
{
	start();
	write_update_packet(0, 23);
	check(update_packets == 0, "no update packet before the watch is ready");
	send("6D");
	check(on_screen("UPDATING"), "the update screen comes up");
	run(10);
	send("6D");
	check(last_sent(0x6D)[2] == GATE_OPEN && erased_sectors == 28, "the bank is erased, then it's ready");
	write_update_packet(0xFF01, 5);
	write_update_packet(0, 23);
	write_update_packet(BANK / 16 - 1, 23);
	check(update_packets == 3, "packets inside the bank go in");
	write_update_packet(BANK / 16, 23);
	write_update_packet(0xFEFF, 23);
	write_update_packet(3, 4);
	check(update_packets == 3, "one past its end, or too short, doesn't");
	run(300);
	check(on_screen("UPDATING"), "a transfer that stops is left to the SDK's time limit");
}

static void test_update_abandoned(void)
{
	start();
	send("6D");
	run(10);
	set_link(0);
	run(150);
	check(!on_screen("UPDATING"), "ready and nothing came: the watch goes on");
	send("0D 00 01 0C 0A 01 01 01 01 01 01 01 00");
	set_time(NOON + 9 * 60 + 58);
	run(4);
	check(on_screen("ALARM"), "and its alarms ring");
	press();
	run(20);
	check(share_asleep(60) > 0.5, "and it sleeps");
	set_link(1);
	send("6D");
	run(10);
	send("6D");
	check(last_sent(0x6D)[2] == GATE_OPEN && erased_sectors == 56, "another can be prepared");

	run(150);
	erase_fails = 1;
	send("6D");
	run(1);
	check(on_screen("FAILED"), "a sector that won't erase ends it, and says so");
	run(20);
	check(!on_screen("UPDATING"), "and the watch goes on");
}

static void test_rescue(void)
{
	watch.state = RESTORE_FAILED;
	watch.error = RESTORE_ERR_STOCK_NOT_FOUND;
	watch.banks_known = 0;
	start();
	check(update_gate_allowed() && erased_sectors == 0, "a stuck watch takes an update");
	send("6D");
	run(10);
	send("6D");
	check(last_sent(0x6D)[2] == GATE_OPEN && erased_sectors == 28, "and erases its bank first when asked");
	send("6D");
	run(1);
	check(erased_sectors == 28, "once");
	run(150);
	check(update_gate_allowed(), "and never stops taking one");
}

// The level once the ADC has read `raw` for ten minutes.
static int level_at(int raw)
{
	battery_raw_mv = raw * 295 / 256;
	run(600);
	return battery_percent();
}

static void test_battery_level(void)
{
	battery_raw_mv = 2100 * 295 / 256;
	start();

	charger = 1;
	check(level_at(2250) == 100, "100 % while the charger pushes");
	check(level_at(2205) == 100, "and once it has stopped and the voltage has settled");
	charger = 0;
	int unplugged = level_at(2178);
	check(unplugged >= 90 && unplugged < 100, "a little less off the charger");
	check(level_at(2184) == unplugged, "a load that stops isn't a charge");
	check(level_at(2050) == 51, "half way");
	check(level_at(2100) > 70, "a real rise counts");

	check(level_at(2010) == 20 && battery_allows_flash_writes(), "20 % is where it was, and still takes an update");
	check(level_at(2008) < 20 && !battery_allows_flash_writes(), "below it, no update");
	check(level_at(1950) == 0 && battery_allows_saving(), "0 % is where it was");
	check(level_at(1948) == 0 && !battery_allows_saving(), "below it, nothing is saved");

	int last = 0;
	for (int mv = 2200; mv <= 2700; ++mv) {
		int percent = battery_percent_from_mv(mv);
		check(percent >= last && percent - last <= 2 && percent <= 100, "the table rises evenly");
		last = percent;
	}
}

static void test_low_battery(void)
{
	start();
	send("21 01 0F 00 10 00");  // quiet from 15:00 to 16:00
	battery_raw_mv = 1980 * 295 / 256;  // 10 %
	int warnings = 0;
	int showing = 0;
	for (int i = 0; i < 2400; ++i) {
		battery_raw_mv = (1980 + (i / 60 % 2 ? 8 : -4)) * 295 / 256;
		run(0.5);
		int shows = on_screen("BATTERY") && on_screen("LOW");
		warnings += shows && !showing;
		showing = shows;
	}
	check(warnings == 1, "a reading that wavers around 10 % warns once");
	battery_raw_mv = 2500;
	run(600);
	battery_raw_mv = 1970 * 295 / 256;
	set_time(NOON + 3 * 3600 + 60);
	run(900);
	check(!on_screen("LOW"), "not in the quiet hours");
	set_time(NOON + 4 * 3600 + 60);
	run(2);
	check(on_screen("LOW"), "but after them");
}

static void test_new_face(void)
{
	start();
	send("7E 01 FF 03");
	check(go_to("MUSIC"), "another screen");
	char hex[80];
	sprintf(hex, "79 %x %x", face_builtin_size & 0xFF, face_builtin_size >> 8);
	send(hex);
	run(20);
	send(hex);
	check(last_sent(0x79)[1] == 0 && last_sent(0x79)[2] == last_sent(0x79)[3], "the slot is erased");
	for (u32 at = 0; at < face_builtin_size; at += 16) {
		u8 packet[20] = {0x7A, at, at >> 8, at >> 16};
		memcpy(packet + 4, face_builtin + at, face_builtin_size - at < 16 ? face_builtin_size - at : 16);
		on_command(packet, sizeof packet);
	}
	check(flash_sim[FACE_SLOT_A] == 0xFF, "no header before the end");
	send("7B");
	check(last_sent(0x7B)[1] == 0 && area_pixels > 0 && backlight, "the new face comes up");
	check(flash_sim[FACE_SLOT_A + 3] == 0x53, "drawn once, it's marked as good");
	send("7C");
	check(last_sent(0x7C)[1] == 1, "and the watch says it's drawn");
	battery_raw_mv = 1980 * 295 / 256;
	run(1200);
	send("7D");
	check(last_sent(0x7D)[1] == FACE_STORE_BATTERY_LOW, "no change of face on a low battery, and it says why");
	battery_raw_mv = 2500;
	run(1200);
	send("7D");
	send("7C");
	check(last_sent(0x7D)[1] == 0 && last_sent(0x7C)[1] == 0, "the built-in face comes back");
}

static void test_night_on_the_charger(void)
{
	start();
	set_time(NOON + 10 * 3600);
	charger = 1;
	pass_us = 1000 * 1000;
	run(8 * 3600);
	sleep_summary_t night;
	history_last_night(&night);
	check(night.total == 0, "a night on the charger isn't sleep");
	charger = 0;
	run(3600);
	history_last_night(&night);
	check(night.total > 50, "an hour lying still off it is");
	steps += 700;
	run(20 * 60);
	send("0E 02");
	check(history_steps_today() == 0, "clearing the data clears today");
	run(2);
	check(restarted, "and restarts");
}

int main(void)
{
	static const struct {
		const char *name;
		void (*run)(void);
	} kTests[] = {
		{"the screens", test_steps_through_the_screens},
		{"back to the face", test_back_to_the_face},
		{"switching off", test_switching_off},
		{"find the watch", test_find_the_watch},
		{"holds", test_holds},
		{"music and find phone", test_music},
		{"camera", test_camera},
		{"messages", test_messages},
		{"message styles", test_message_styles},
		{"old messages", test_old_messages},
		{"raise to wake", test_raise},
		{"alarms", test_alarms},
		{"the uptime line", test_uptime_line},
		{"an update", test_update},
		{"an update abandoned", test_update_abandoned},
		{"the rescue", test_rescue},
		{"the battery level", test_battery_level},
		{"low battery", test_low_battery},
		{"a new face", test_new_face},
		{"a night on the charger", test_night_on_the_charger},
	};
	const int count = sizeof kTests / sizeof kTests[0];
	int failed = 0;
	// Each in a process of its own: a watch that has just been switched on.
	for (int i = 0; i < count; ++i) {
		fflush(stdout);
		if (fork() == 0) {
			test_name = kTests[i].name;
			flash_sim_erase_all();
			kTests[i].run();
			check(!past_the_edge, "no text runs off the screen");
			if (!failures) {
				printf("ok   %s\n", test_name);
			}
			fflush(stdout);
			_exit(failures != 0);
		}
	}
	for (int i = 0; i < count; ++i) {
		int status;
		wait(&status);
		failed += status != 0;
	}
	printf("test_watch: %s\n", failed ? "FAILED" : "all passed");
	return failed != 0;
}
