// What the watch shows. See screens.h.

#include "screens.h"

#include "activity.h"
#include "battery.h"
#include "bluetooth.h"
#include "commands.h"
#include "drivers.h"
#include "face.h"
#include "face_builtin.h"
#include "face_store.h"
#include "heart.h"
#include "history.h"
#include "inputs.h"
#include "lcd.h"
#include "messages.h"
#include "motor.h"
#include "power.h"
#include "profile.h"
#include "schedule.h"
#include "stack/ble/ble.h"
#include "stopwatch.h"
#include "update_gate.h"
#include "update_progress.h"
#include "version.h"
#include "watchdog_ctl.h"
#include "wall_clock.h"
#include "weather.h"

#define LIT_DEFAULT_MS  10000   // until the app sets the screen-on time
#define LIT_MIN_S       5       // the stock firmware shows less as 5
#define LIT_MAX_S       30
#define CHARGING_SHOWN_US 3000000  // the bolt, after being put on the charger
#define REMINDER_SHOWN_US 6000000  // a reminder, or the phone lost
#define BATTERY_SHOWN_US  3000000  // battery low, or empty before switching off
#define LOW_BATTERY_PERCENT 10     // warned once on the way down, as the stock firmware's screen 38
#define LOW_BATTERY_OVER    15     // and again only after it was above this: the reading wavers
#define EMPTY_FOR_US      60000000 // at 0 % this long off the charger: switched off
#define DRAW_EVERY_US   100000

#define BACKGROUND      LCD_BLACK
#define TEXT            LCD_WHITE
#define ACCENT          LCD_YELLOW
#define DIM             LCD_GREY

// Message text: 13 characters a line at scale 2, 3 lines a page.
#define MESSAGE_COLUMNS 13
#define MESSAGE_ROWS    3
#define MESSAGE_TOP     26
#define MESSAGE_LINE    17
#define MESSAGE_ELLIPSIS "..."
#define SCROLL_START_US 3000000   // the first lines of a scrolling message
#define SCROLL_LINE_US  1500000   // each line after them

// The info screen: 8 lines in the small font.
#define INFO_LINES      8
#define INFO_TOP        3
#define INFO_LINE       9

// Each text on screen is a field: it's only redrawn when its text changes.
// The update screen: a title, what's happening, a bar, how to cancel.
#define UPDATE_STALLED_US      3000000   // no packet for this long: waiting for the phone
#define UPDATE_RESULT_SHOWN_US 10000000  // how long the result stays up, if the SDK doesn't restart
#define UPDATE_RESULT_HOLD_US  2000000   // how long the result shows before the SDK restarts
#define UPDATE_HOLD_STEP_US    500000    // well inside the 3 s watchdog
#define UPDATE_ABANDONED_US    120000000 // ready this long and no packet: the phone gave up
#define UPDATE_BAR_X           8
#define UPDATE_BAR_Y           46
#define UPDATE_BAR_WIDTH       (LCD_WIDTH - 2 * UPDATE_BAR_X)
#define UPDATE_BAR_HEIGHT      8

// The app's notification type for a phone call (NotificationType.CALL).
#define MESSAGE_TYPE_CALL 1
#define CALL_REJECT_S     60
#define MESSAGE_SHOWN_S   15  // after a message came, a press still lights it

#define MAX_FIELDS      8   // the info screen's lines, the most any screen uses
#define MAX_FIELD_TEXT  27

// What a field shows now: a fingerprint of its text and its length, enough
// to tell a change and to cover the old text, in much less RAM than a copy.
typedef struct {
	u32 hash;   // 0: nothing drawn yet
	u8 length;
} field_t;

enum screen {
	SCREEN_CLOCK = 0,
	SCREEN_ACTIVITY,
	SCREEN_SLEEP,
	SCREEN_HEART,
	SCREEN_MESSAGE,
	SCREEN_MUSIC,
	SCREEN_FIND_PHONE,
	SCREEN_STOPWATCH,
	SCREEN_POWER,
	SCREEN_INFO,
	SCREEN_COUNT,
};

#define SCREENS_ALL ((1u << SCREEN_COUNT) - 1)

// The menus of the power and music screens, once a hold has opened one: a
// press moves to the next choice, a hold does it.
#define MENU_CLOSED (-1)

enum power_choice {
	POWER_SWITCH_OFF,
	POWER_RESTART,
	POWER_CHOICES,
};

enum music_choice {
	MUSIC_PLAY_OR_PAUSE,
	MUSIC_SKIP,
	MUSIC_BACK,
	MUSIC_CHOICES,
};

static restore_report_t *restore_report;
static enum screen current;
static int lit;
static u32 lit_ms = LIT_DEFAULT_MS;
static u32 lit_since;
static u32 last_draw;
// Alerts stay until dismissed: "find my watch" until the app or an input
// stops it, an alarm until an input or the end of its buzzing.
static int finding;
static int ringing;
static int alarm_wanted = -1;  // the slot of an alarm due, from the main loop
static enum schedule_event reminder_wanted;
static int phone_lost_wanted;
static int phone_ringing;      // "find my phone" started from the watch
static enum music_key music_toggle = MUSIC_PAUSE;  // what play or pause sends next
static int wake_wanted;
// Overlays show for a set time, then what was showing comes back: the
// charging bolt, the reminders and "phone lost".
static int overlay_shown;
static const char *overlay_small;  // the two lines of a text overlay
static const char *overlay_large;
static u32 overlay_since;
static u32 overlay_us;
static int find_wanted;
static int find_changed;
static int twelve_hour;
static int message_page;
static u8 message_style = MESSAGE_APP_ONLY;
static int message_line;      // the first line shown of a scrolling message
static u32 message_line_since;
static int call_line;         // the last line says what a hold does to a call
static int reading;           // the message reader is open
static int reading_index;     // which message, back from the newest
static s8 menu_choice = MENU_CLOSED;
static int camera_open;       // the app's camera screen (opcode 0x07)
static int camera_wanted = -1;
static int photos_taken;
static int low_battery_warned;
static int empty_seen;
static u32 empty_since;
static int switch_off_after_overlay;
static u32 goal_day = 0xFFFFFFFF;
static int goal_done;
static int heart_tried;        // a measurement was started from the watch
static u16 screens_shown = SCREENS_ALL;  // one bit per screen; the face always
static int call_came;          // a call came in: a hold rejects it for a while
static u32 call_came_at;
static u32 message_came_at;
static int redraw_wanted;      // the face's colours or a message's style changed
static u8 new_face_wanted;     // the app sent a face: it's drawn as soon as it can be
static u8 screen_changes;      // counted, so a press meant for another screen can be told
static u8 changes_at_press;
static int display_setup_wanted;
static int updating;
static int update_result_shown;
static u32 update_result_since;
static u32 update_quiet_since;
static int update_bar_drawn;
static field_t shown[MAX_FIELDS];

static void update_find(void);
static int on_a_call(void);

// ---------------------------------------------------------------------------
// Small text helpers: no printf in this firmware.

static char *add_text(char *out, const char *text)
{
	while (*text) {
		*out++ = *text++;
	}
	*out = 0;
	return out;
}

static char *add_two_digits(char *out, u32 value)
{
	*out++ = '0' + value / 10 % 10;
	*out++ = '0' + value % 10;
	*out = 0;
	return out;
}

static char *add_number(char *out, u32 value)
{
	char digits[10];
	int count = 0;
	do {
		digits[count++] = '0' + value % 10;
		value /= 10;
	} while (value);
	while (count) {
		*out++ = digits[--count];
	}
	*out = 0;
	return out;
}

// ---------------------------------------------------------------------------
// Drawing.

// FNV-1a: never 0 in practice, so a cleared field always redraws.
static u32 text_hash(const char *text, int length)
{
	u32 hash = 2166136261u;
	for (int i = 0; i < length; ++i) {
		hash = (hash ^ (u8)text[i]) * 16777619u;
	}
	return hash;
}

// Draws text in field `slot` if it differs from what's there. A shorter text
// is padded with spaces so the old one is fully covered.
static void draw_field(int slot, int x, int y, const char *text, u16 colour, int scale)
{
	int length = 0;
	while (text[length] && length < MAX_FIELD_TEXT) {
		++length;
	}
	u32 hash = text_hash(text, length);
	if (hash == shown[slot].hash && length == shown[slot].length) {
		return;
	}
	char padded[MAX_FIELD_TEXT + 1];
	memcpy(padded, text, length);
	int padded_length = length;
	while (padded_length < shown[slot].length) {
		padded[padded_length++] = ' ';
	}
	padded[padded_length] = 0;
	lcd_draw_text(x, y, padded, colour, BACKGROUND, scale);
	shown[slot].hash = hash;
	shown[slot].length = length;
}

static void clear_screen(void)
{
	lcd_clear(current == SCREEN_CLOCK ? face_background() : BACKGROUND);
	memset(shown, 0, sizeof shown);
}

static int centred(int characters, int scale)
{
	return (LCD_WIDTH - characters * LCD_CHAR_WIDTH * scale) / 2;
}

// The clock screen is the face: everything on it comes from here.
static void face_values(face_values_t *values)
{
	wall_time_t now;
	wall_clock_split(wall_clock_seconds(), &now);
	int hour = now.hour;
	if (twelve_hour) {
		hour = hour % 12 == 0 ? 12 : hour % 12;
	}
	values->hour = hour;
	values->hour24 = now.hour;
	values->minute = now.minute;
	values->second = now.second;
	values->month = now.month;
	values->day = now.day;
	values->weekday = now.weekday;
	values->year = now.year;
	u32 steps = history_steps_today();
	values->steps = steps;
	values->step_goal = profile_step_goal();
	values->distance_m = profile_distance_m(steps);
	values->kcal = profile_kcal(steps);
	sleep_summary_t night;
	history_last_night(&night);
	values->sleep_minutes = night.total;
	values->heart = heart_last_bpm();
	values->battery = battery_percent();
	values->bluetooth = bluetooth_connected();
	values->charging = inputs_charging();
	values->has_weather = weather_known();
	values->weather = weather_code();
	values->celsius = weather_celsius();
	values->fahrenheit = weather_fahrenheit();
}

static __attribute__((noinline)) void draw_clock(int everything)
{
	face_values_t values;
	face_values(&values);
	face_draw(&values, everything);
	face_store_drawn();
}

// Copies the next line of the message messages_get returned last, from
// character `start`, into `line` (up to `columns` characters, broken at a
// space where it can be), and returns where the line after it starts. The
// text is read from flash a character at a time (messages.h).
static int next_line(int start, char *line, int columns)
{
	while (messages_char(start) == ' ') {
		++start;
	}
	int length = 0;
	while (length < columns && messages_char(start + length)) {
		line[length] = messages_char(start + length);
		++length;
	}
	char after = messages_char(start + length);
	if (after && after != ' ') {
		int space = length;
		while (space > 0 && messages_char(start + space) != ' ') {
			--space;
		}
		if (space > 0) {
			length = space;
		}
	}
	line[length] = 0;
	return start + length;
}

static int count_lines(void)
{
	char line[MESSAGE_COLUMNS + 1];
	int lines = 0;
	int start = 0;
	for (;;) {
		start = next_line(start, line, MESSAGE_COLUMNS);
		if (!line[0]) {
			break;
		}
		++lines;
	}
	return lines;
}

static int count_pages(void)
{
	int lines = count_lines();
	return lines == 0 ? 1 : (lines + MESSAGE_ROWS - 1) / MESSAGE_ROWS;
}

// Ends `line` with "..." if more text follows it, from character `next`.
static void mark_cut(char *line, int next)
{
	while (messages_char(next) == ' ') {
		++next;
	}
	if (!messages_char(next)) {
		return;
	}
	int length = 0;
	while (line[length] && length < MESSAGE_COLUMNS - (int)sizeof MESSAGE_ELLIPSIS + 1) {
		++length;
	}
	add_text(line + length, MESSAGE_ELLIPSIS);
}

// `rows` lines of the message messages_get returned last, from line `first`,
// in fields 2 on.
static __attribute__((noinline)) void draw_message_text(int first, int rows, int cut)
{
	int next = 0;
	char line[MESSAGE_COLUMNS + 1];
	for (int i = 0; i < first; ++i) {
		next = next_line(next, line, MESSAGE_COLUMNS);
	}
	for (int row = 0; row < rows; ++row) {
		next = next_line(next, line, MESSAGE_COLUMNS);
		if (cut && row == rows - 1) {
			mark_cut(line, next);
		}
		draw_field(2 + row, 4, MESSAGE_TOP + row * MESSAGE_LINE, line, TEXT, 2);
	}
}

// "HH:MM", in the hour format the app set.
static char *add_clock_time(char *out, u32 local_seconds)
{
	wall_time_t time;
	wall_clock_split(local_seconds, &time);
	int hour = time.hour;
	if (twelve_hour) {
		hour = hour % 12 == 0 ? 12 : hour % 12;
	}
	out = add_two_digits(out, hour);
	out = add_text(out, ":");
	return add_two_digits(out, time.minute);
}

// The newest message with its text.
static __attribute__((noinline)) void draw_newest_message(const message_t *message)
{
	char time[MAX_FIELD_TEXT + 1] = "";
	if (message->time) {
		add_clock_time(time, message->time);
	}
	draw_field(0, 4, 4, messages_type_name(message->type), ACCENT, 2);
	draw_field(1, LCD_WIDTH - 5 * LCD_CHAR_WIDTH - 4, 8, time, DIM, 1);
	draw_message_text(message_line, MESSAGE_ROWS - call_line, message_style == MESSAGE_CUT);
	if (call_line) {
		draw_field(5, 4, 66, on_a_call() ? "HOLD: REJECT CALL" : "HOLD: READ", DIM, 1);
	}
}

// The messages screen: how many, and the newest; a hold opens the reader.
static __attribute__((noinline)) void draw_message_list(void)
{
	if (message_style != MESSAGE_APP_ONLY && messages_get(0)) {
		draw_newest_message(messages_get(0));
		return;
	}
	char text[MAX_FIELD_TEXT + 1];
	draw_field(0, 4, 4, "MESSAGES", ACCENT, 2);
	const message_t *message = messages_get(0);
	if (!message) {
		draw_field(1, 4, MESSAGE_TOP, "NONE YET", TEXT, 2);
		return;
	}
	char *end = add_number(text, messages_count());
	add_text(end, " KEPT");
	draw_field(1, LCD_WIDTH - 8 * LCD_CHAR_WIDTH - 4, 8, text, DIM, 1);
	draw_field(2, 4, 24, messages_type_name(message->type), TEXT, 2);
	text[0] = 0;
	if (message->time) {
		add_clock_time(text, message->time);
	}
	draw_field(3, 4, 44, text, TEXT, 2);
	draw_field(4, 4, 66, on_a_call() ? "HOLD: REJECT CALL" : "HOLD: READ", DIM, 1);
}

// The reader: one message a page at a time, the newest first.
static __attribute__((noinline)) void draw_message(void)
{
	const message_t *message = messages_get(reading_index);
	if (!message) {
		reading = 0;
		draw_message_list();
		return;
	}

	int pages = count_pages();
	if (message_page >= pages) {
		message_page = 0;
	}
	char page_text[MAX_FIELD_TEXT + 1];
	char *end = add_number(page_text, message_page + 1);
	end = add_text(end, "/");
	add_number(end, pages);

	draw_field(0, 4, 4, messages_type_name(message->type), ACCENT, 2);
	draw_field(1, LCD_WIDTH - 5 * LCD_CHAR_WIDTH - 4, 8, page_text, DIM, 1);

	draw_message_text(message_page * MESSAGE_ROWS, MESSAGE_ROWS, 0);
}

static void draw_info_line(int row, const char *text)
{
	draw_field(row, 4, INFO_TOP + row * INFO_LINE, text, row == 0 ? ACCENT : TEXT, 1);
}

// Built and drawn a line at a time: one line's buffer on the stack, not all
// eight (the stack is short; see stack_check.h).
static __attribute__((noinline)) void draw_info(void)
{
	char line[MAX_FIELD_TEXT + 1];
	char *end;

	end = add_text(line, "RETROWATCH VERSION ");
	add_number(end, FIRMWARE_VERSION);
	draw_info_line(0, line);

	if (restore_report->state == RESTORE_DONE) {
		add_text(line, "ON TRIAL: RESTART ENDS");
	} else if (restore_report->state == RESTORE_KEPT) {
		add_text(line, "KEPT");
	} else {
		end = add_text(line, "RESTORE FAILED, ERROR ");
		add_number(end, restore_report->error);
	}
	draw_info_line(1, line);

	if (update_gate_state() == GATE_PREPARING) {
		end = add_text(line, "ERASING ");
		add_number(end, update_gate_sectors_done() * 100 / update_gate_sector_count());
	} else if (update_gate_allowed()) {
		add_text(line, "UPDATES ON");
	} else {
		add_text(line, power_sleeps_when_idle() ? "SLEEP ON" : "SLEEP OFF");
	}
	draw_info_line(2, line);

	end = add_text(line, bluetooth_connected() ? "LINK ON" : "LINK OFF");
	add_text(end, inputs_charging() ? "  CHARGER ON" : "  CHARGER OFF");
	draw_info_line(3, line);

	end = add_text(line, inputs_button_down() ? "BUTTON DOWN" : "BUTTON UP");
	add_text(end, inputs_touched() ? "  TOUCH YES" : "  TOUCH NO");
	draw_info_line(4, line);

	end = add_text(line, "BATTERY ");
	end = add_number(end, battery_percent());
	end = add_text(end, "% ");
	end = add_number(end, battery_millivolts());
	add_text(end, " MV");
	draw_info_line(5, line);

	end = add_text(line, "STEPS ");
	end = add_number(end, history_steps_today());
	add_text(end, activity_sensor_working() ? "  SENSOR OK" : "  NO SENSOR");
	draw_info_line(6, line);

	// At most 26 characters, a full line: "UP 999D 23:59 HOLD:GO BACK".
	u32 up = wall_clock_uptime() / 60;
	end = add_text(line, "UP ");
	end = add_number(end, up / 1440 % 1000);
	end = add_text(end, "D ");
	end = add_two_digits(end, up / 60 % 24);
	end = add_text(end, ":");
	end = add_two_digits(end, up % 60);
	add_text(end, restore_can_go_back(restore_report) ? " HOLD:GO BACK" : " HOLD:RESTART");
	draw_info_line(7, line);
}

static void draw_find(void)
{
	lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, LCD_RED);
	lcd_draw_text(centred(4, 4), (LCD_HEIGHT - 4 * LCD_CHAR_HEIGHT) / 2, "HERE", LCD_WHITE, LCD_RED, 4);
}

// Heart rate: the last reading; a 3 s hold measures (heart.h), lit until
// it's done.
static __attribute__((noinline)) void draw_heart(void)
{
	char text[MAX_FIELD_TEXT + 1];
	draw_field(0, 4, 4, "HEART RATE", ACCENT, 2);
	if (heart_measuring()) {
		char *end = add_text(text, "MEASURING ");
		add_number(end, heart_measure_seconds_left());
		draw_field(1, 4, 30, text, TEXT, 2);
		draw_field(2, 4, 54, "KEEP STILL", DIM, 2);
		return;
	}
	if (!heart_present()) {
		draw_field(1, 4, 30, "NO SENSOR", TEXT, 2);
		draw_field(2, 4, 54, "", DIM, 2);
		return;
	}
	int bpm = heart_last_bpm();
	if (bpm == 0) {
		draw_field(1, 4, 30, heart_tried ? "NO READING" : "HOLD 3 S", TEXT, 2);
		draw_field(2, 4, 54, heart_tried ? "HOLD: AGAIN" : "TO MEASURE", DIM, 2);
		return;
	}
	char *end = add_number(text, bpm);
	add_text(end, " BPM");
	draw_field(1, 4, 26, text, TEXT, 3);
	draw_field(2, 4, 62, "HOLD: MEASURE AGAIN", DIM, 1);
}

static void draw_choice(int choice, int y, const char *label)
{
	char text[MAX_FIELD_TEXT + 1];
	char *end = add_text(text, menu_choice == choice ? "> " : "  ");
	add_text(end, label);
	draw_field(1 + choice, 4, y, text, TEXT, 2);
}

// The phone's music: a hold plays or pauses, and opens the menu for the rest.
static __attribute__((noinline)) void draw_music(void)
{
	const char *toggle = music_toggle == MUSIC_PAUSE ? "PAUSE" : "PLAY";
	draw_field(0, 4, 4, "MUSIC", ACCENT, 2);
	if (menu_choice != MENU_CLOSED) {
		draw_choice(MUSIC_PLAY_OR_PAUSE, 22, toggle);
		draw_choice(MUSIC_SKIP, 38, "NEXT");
		draw_choice(MUSIC_BACK, 54, "PREVIOUS");
		draw_field(4, 4, 71, "PRESS: NEXT  HOLD: DO IT", DIM, 1);
		return;
	}
	if (!bluetooth_connected()) {
		draw_field(1, 4, 30, "NOT CONNECTED", TEXT, 2);
		draw_field(2, 4, 54, "", DIM, 1);
		return;
	}
	draw_field(1, 4, 30, music_toggle == MUSIC_PAUSE ? "HOLD: PAUSE" : "HOLD: PLAY", TEXT, 2);
	draw_field(2, 4, 54, "THEN PRESS: NEXT TRACK", DIM, 1);
}

// Rings the phone until a second hold, or leaving the screen.
static __attribute__((noinline)) void draw_find_phone(void)
{
	draw_field(0, 4, 4, "FIND PHONE", ACCENT, 2);
	if (!bluetooth_connected()) {
		draw_field(1, 4, 30, "NOT CONNECTED", TEXT, 2);
		draw_field(2, 4, 54, "", TEXT, 2);
		return;
	}
	draw_field(1, 4, 30, phone_ringing ? "RINGING" : "HOLD: RING", TEXT, 2);
	draw_field(2, 4, 54, phone_ringing ? "HOLD: STOP" : "", DIM, 2);
}

// "4.2 KM" from metres, one decimal.
static char *add_distance(char *out, u32 metres)
{
	out = add_number(out, metres / 1000);
	out = add_text(out, ".");
	out = add_number(out, metres % 1000 / 100);
	return add_text(out, " KM");
}

// "7H 05M"
static char *add_duration(char *out, u32 minutes)
{
	out = add_number(out, minutes / 60);
	out = add_text(out, "H ");
	out = add_two_digits(out, minutes % 60);
	return add_text(out, "M");
}

// Today: steps, distance, energy and how far to the goal.
static __attribute__((noinline)) void draw_activity(void)
{
	char text[MAX_FIELD_TEXT + 1];
	u32 steps = history_steps_today();
	draw_field(0, 4, 4, "STEPS", ACCENT, 2);
	add_number(text, steps);
	draw_field(1, 4, 24, text, TEXT, 3);
	char *end = add_distance(text, profile_distance_m(steps));
	end = add_text(end, "  ");
	end = add_number(end, profile_kcal(steps));
	add_text(end, " KCAL");
	draw_field(2, 4, 54, text, TEXT, 1);
	u32 goal = profile_step_goal();
	end = add_text(text, "GOAL ");
	end = add_number(end, goal);
	end = add_text(end, "  ");
	end = add_number(end, steps >= goal ? 100 : steps * 100 / goal);
	add_text(end, "%");
	draw_field(3, 4, 66, text, steps >= goal ? ACCENT : DIM, 1);
}

// Last night, or the night going on: total, deep and light.
static __attribute__((noinline)) void draw_sleep(void)
{
	char text[MAX_FIELD_TEXT + 1];
	sleep_summary_t night;
	history_last_night(&night);
	draw_field(0, 4, 4, "SLEEP", ACCENT, 2);
	if (night.total == 0) {
		draw_field(1, 4, 30, "NONE YET", TEXT, 2);
		draw_field(2, 4, 54, "", DIM, 1);
		draw_field(3, 4, 66, "", DIM, 1);
		return;
	}
	add_duration(text, night.total);
	draw_field(1, 4, 24, text, TEXT, 3);
	char *end = add_text(text, "DEEP ");
	add_duration(end, night.deep);
	draw_field(2, 4, 54, text, TEXT, 1);
	end = add_text(text, "LIGHT ");
	add_duration(end, night.light);
	draw_field(3, 4, 66, text, DIM, 1);
}

// MM:SS.t, and what a hold does next.
static __attribute__((noinline)) void draw_stopwatch(void)
{
	char text[MAX_FIELD_TEXT + 1];
	u32 ms = stopwatch_elapsed_ms(wall_clock_uptime_ms());
	draw_field(0, 4, 4, "STOPWATCH", ACCENT, 2);
	char *end = add_two_digits(text, ms / 60000);
	end = add_text(end, ":");
	end = add_two_digits(end, ms / 1000 % 60);
	end = add_text(end, ".");
	add_number(end, ms / 100 % 10);
	draw_field(1, centred(7, 3), 28, text, TEXT, 3);
	const char *next = "HOLD: START";
	if (stopwatch_state() == STOPWATCH_RUNNING) {
		next = "HOLD: STOP";
	} else if (stopwatch_state() == STOPWATCH_STOPPED) {
		next = "HOLD: RESET";
	}
	draw_field(2, 4, 62, next, DIM, 1);
}

// A hold opens the menu: a press moves between its choices, a hold does it.
static __attribute__((noinline)) void draw_power(void)
{
	draw_field(0, 4, 4, "POWER", ACCENT, 2);
	if (menu_choice == MENU_CLOSED) {
		draw_field(1, 4, 30, "HOLD: OPTIONS", TEXT, 2);
		draw_field(2, 4, 50, "", TEXT, 2);
		draw_field(3, 4, 70, "", DIM, 1);
		return;
	}
	draw_choice(POWER_SWITCH_OFF, 28, "SWITCH OFF");
	draw_choice(POWER_RESTART, 46, "RESTART");
	draw_field(3, 4, 70, "PRESS: NEXT  HOLD: DO IT", DIM, 1);
}

// The app's camera: a press takes a photo, a hold closes it.
static __attribute__((noinline)) void draw_camera(void)
{
	char text[MAX_FIELD_TEXT + 1];
	draw_field(0, 4, 4, "CAMERA", ACCENT, 2);
	draw_field(1, 4, 30, "PRESS: PHOTO", TEXT, 2);
	char *end = add_text(text, "PHOTOS ");
	add_number(end, photos_taken);
	draw_field(2, 4, 54, photos_taken ? text : "", DIM, 1);
	draw_field(3, 4, 66, "HOLD: CLOSE", DIM, 1);
}

// Draws what changed on the current screen; everything after a clear.
static void draw_current(int everything)
{
	if (camera_open) {
		draw_camera();
		return;
	}
	switch (current) {
	case SCREEN_ACTIVITY:   draw_activity(); break;
	case SCREEN_SLEEP:      draw_sleep(); break;
	case SCREEN_HEART:      draw_heart(); break;
	case SCREEN_MESSAGE:    reading ? draw_message() : draw_message_list(); break;
	case SCREEN_MUSIC:      draw_music(); break;
	case SCREEN_FIND_PHONE: draw_find_phone(); break;
	case SCREEN_STOPWATCH:  draw_stopwatch(); break;
	case SCREEN_POWER:      draw_power(); break;
	case SCREEN_INFO:       draw_info(); break;
	default:                draw_clock(everything); break;
	}
}

// ---------------------------------------------------------------------------
// Update mode: from the moment the app asks for an update (or, in a rescue,
// its first packet arrives) the update screen is all the watch shows.
// Presses, notifications and "find my watch" wait; only the 10 s hold acts,
// and during an update that is a plain restart: the half-written bank isn't
// valid, so the watch starts the image it was running.

// The SDK's update results (OTA_SUCCESS and on, in ble_ll_ota.h).
static const char *update_failure(int result)
{
	switch (result) {
	case 1:  return "FAILED: PACKET LOST";
	case 2:  return "FAILED: BAD DATA";
	case 3:  return "FAILED: FLASH WRITE";
	case 4:  return "FAILED: INCOMPLETE";
	case 5:  return "FAILED: TIMED OUT";
	case 6:  return "FAILED: IMAGE CHECK";
	default: return "FAILED";
	}
}

static int update_started(void)
{
	return update_gate_state() == GATE_PREPARING || update_progress_receiving();
}

// What's happening, and how far it got (-1 for no bar).
static const char *update_status(char *text, int *percent)
{
	*percent = -1;
	int result = update_progress_result_code();
	if (result != UPDATE_RESULT_NONE && !update_progress_receiving()) {
		*percent = result == 0 ? 100 : -1;
		return result == 0 ? "DONE, RESTARTING" : update_failure(result);
	}
	if (update_gate_state() == GATE_PREPARING) {
		*percent = update_gate_sectors_done() * 100 / update_gate_sector_count();
		char *end = add_text(text, "PREPARING ");
		end = add_number(end, *percent);
		add_text(end, "%");
		return text;
	}
	if (!update_progress_receiving() || clock_time_exceed(update_progress_last_change(), UPDATE_STALLED_US)) {
		*percent = update_progress_percent();
		return "WAITING FOR THE PHONE";
	}
	*percent = update_progress_percent();
	if (*percent < 0) {
		return "RECEIVING";
	}
	char *end = add_text(text, "RECEIVING ");
	end = add_number(end, *percent);
	add_text(end, "%");
	return text;
}

static void draw_update_bar(int percent)
{
	if (percent == update_bar_drawn) {
		return;
	}
	update_bar_drawn = percent;
	int done = percent < 0 ? 0 : UPDATE_BAR_WIDTH * percent / 100;
	lcd_fill_rect(UPDATE_BAR_X, UPDATE_BAR_Y, done, UPDATE_BAR_HEIGHT, ACCENT);
	lcd_fill_rect(UPDATE_BAR_X + done, UPDATE_BAR_Y, UPDATE_BAR_WIDTH - done, UPDATE_BAR_HEIGHT, DIM);
}

static void draw_update(void)
{
	char text[MAX_FIELD_TEXT + 1] = "";
	int percent;
	const char *status = update_status(text, &percent);
	int finished = update_progress_result_code() != UPDATE_RESULT_NONE && !update_progress_receiving();
	draw_field(0, centred(8, 2), 6, "UPDATING", ACCENT, 2);
	draw_field(1, UPDATE_BAR_X, 30, status, TEXT, 1);
	draw_update_bar(percent);
	draw_field(2, UPDATE_BAR_X, 66, finished ? "" : "HOLD 10 S TO CANCEL", DIM, 1);
}

static void enter_update_mode(void)
{
	updating = 1;
	update_result_shown = 0;
	update_bar_drawn = -2;
	finding = 0;
	ringing = 0;
	overlay_shown = 0;
	update_quiet_since = clock_time();
	motor_stop();
	lcd_clear(BACKGROUND);
	memset(shown, 0, sizeof shown);
	lit = 1;
	lcd_backlight(1);
	draw_update();
}

// The SDK's result callback, through update_progress: the SDK restarts the
// watch as soon as this returns, so the result is drawn now and held for a
// moment, as the SDK's own samples do.
static void show_update_result(int result)
{
	if (!updating) {
		enter_update_mode();
	} else {
		draw_update();
	}
	for (u32 held = 0; held < UPDATE_RESULT_HOLD_US; held += UPDATE_HOLD_STEP_US) {
		watchdog_feed();
		sleep_us(UPDATE_HOLD_STEP_US);
	}
	watchdog_feed();
}

static void show(enum screen screen);
static void show_text_overlay(const char *small, const char *large);

// The bank couldn't be erased, or it's ready and the phone sent nothing for
// a while (one that stops half-way is ended by the SDK's own time limit).
static int update_abandoned(void)
{
	if (update_gate_state() == GATE_FAILED) {
		return 1;
	}
	if (update_gate_state() != GATE_OPEN || update_progress_receiving() || update_result_shown) {
		update_quiet_since = clock_time();
	}
	return clock_time_exceed(update_quiet_since, UPDATE_ABANDONED_US);
}

// Called on every main-loop pass. Returns 1 while the update screen is up.
static int poll_update_mode(void)
{
	if (!updating) {
		if (!update_started()) {
			return 0;
		}
		enter_update_mode();
		return 1;
	}
	int finished = update_progress_result_code() != UPDATE_RESULT_NONE && !update_progress_receiving();
	if (finished && !update_result_shown) {
		update_result_shown = 1;
		update_result_since = clock_time();
	}
	if (update_result_shown && !finished) {
		update_result_shown = 0;  // the app started again
	}
	if (update_result_shown && clock_time_exceed(update_result_since, UPDATE_RESULT_SHOWN_US)) {
		updating = 0;
		show(SCREEN_CLOCK);
		return 0;
	}
	if (update_abandoned()) {
		updating = 0;
		update_gate_close();
		show(SCREEN_CLOCK);
		show_text_overlay("UPDATE", "FAILED");
		return 0;
	}
	if (clock_time_exceed(last_draw, DRAW_EVERY_US)) {
		last_draw = clock_time();
		draw_update();
	}
	return 1;
}

// ---------------------------------------------------------------------------
// Inputs.

static void light_up(void)
{
	if (!lit) {
		message_line = 0;  // a scrolling message starts over
		message_line_since = clock_time();
		draw_current(0);  // catch up before it shows
	}
	lit = 1;
	lit_since = clock_time();
	lcd_backlight(1);
}

static void show(enum screen screen)
{
	++screen_changes;
	overlay_shown = 0;
	current = screen;
	message_line = 0;
	message_line_since = clock_time();
	call_line = on_a_call();
	clear_screen();
	draw_current(1);
	light_up();
}

// The way out that needs no phone: back to the firmware that was there
// before (a restart does that on trial; a kept image puts it back first).
// Without a copy of it, a plain restart.
static __attribute__((noinline)) void go_back_or_restart(void)
{
	int going_back = restore_can_go_back(restore_report) && battery_allows_flash_writes();
	clear_screen();
	lcd_draw_text(centred(10, 2), (LCD_HEIGHT - 2 * LCD_CHAR_HEIGHT) / 2, going_back ? "GOING BACK" : "RESTARTING",
	              ACCENT, BACKGROUND, 2);
	lcd_backlight(1);
	if (going_back) {
		restore_go_back(restore_report);  // if it fails, this image starts again
	}
	start_reboot();
}

static void light_whole_screen(void)
{
	lit = 1;
	lit_since = clock_time();
	lcd_backlight(1);
}

static void show_overlay(void (*draw)(void), u32 duration_us)
{
	++screen_changes;
	overlay_shown = 1;
	overlay_since = clock_time();
	overlay_us = duration_us;
	lcd_clear(BACKGROUND);
	memset(shown, 0, sizeof shown);
	draw();
	light_whole_screen();
}

// Put on the charger: a lightning bolt over the whole screen.
static void draw_charging(void)
{
	static const lcd_point_t kBolt[] = {
		{88, 3}, {108, 3}, {90, 35}, {104, 35}, {62, 78}, {74, 44}, {58, 44},
	};
	lcd_fill_polygon(kBolt, sizeof kBolt / sizeof kBolt[0], ACCENT);
}

static void draw_text_overlay(void)
{
	lcd_draw_text(centred(strlen(overlay_small), 2), 8, overlay_small, TEXT, BACKGROUND, 2);
	lcd_draw_text(centred(strlen(overlay_large), 4), 34, overlay_large, ACCENT, BACKGROUND, 4);
}

// A small line over a large one, at most 13 and 6 characters.
static void show_text_overlay(const char *small, const char *large)
{
	overlay_small = small;
	overlay_large = large;
	show_overlay(draw_text_overlay, REMINDER_SHOWN_US);
}

// The time it rang, large, and its label (or ALARM) under it.
static void draw_alarm(int slot)
{
	wall_time_t now;
	wall_clock_split(wall_clock_seconds(), &now);
	char time[6];
	char *end = add_two_digits(time, now.hour);
	*end++ = ':';
	add_two_digits(end, now.minute);
	lcd_draw_text(centred(5, 4), 6, time, ACCENT, BACKGROUND, 4);
	char label[SCHEDULE_LABEL_LENGTH + 1];
	schedule_alarm_label(slot, label);
	if (!label[0]) {
		memcpy(label, "ALARM", 6);
	}
	int length = strlen(label);
	lcd_draw_text(centred(length, 2), 52, label, TEXT, BACKGROUND, 2);
}

static void start_alarm(int slot)
{
	++screen_changes;
	finding = 0;
	overlay_shown = 0;
	ringing = 1;
	motor_pattern(MOTOR_ALARM);
	lcd_clear(BACKGROUND);
	memset(shown, 0, sizeof shown);
	draw_alarm(slot);
	light_whole_screen();
}

static int quiet_now(void)
{
	if (!wall_clock_is_set()) {
		return 0;
	}
	wall_time_t now;
	wall_clock_split(wall_clock_seconds(), &now);
	return schedule_quiet(&now);
}

// The move reminder, as the stock firmware shows it, only while the screen
// is off; the others whenever nothing more important is showing.
static void show_reminder(enum schedule_event what)
{
	if (finding || ringing || (what == SCHEDULE_MOVE && lit)) {
		return;
	}
	motor_pattern(MOTOR_MOVE);
	switch (what) {
	case SCHEDULE_MOVE:  show_text_overlay("TIME TO", "MOVE!"); break;
	case SCHEDULE_WATER: show_text_overlay("TIME TO", "DRINK"); break;
	default:             show_text_overlay("TAKE A", "BREATH"); break;
	}
}

static void stop_phone_ringing(void)
{
	if (phone_ringing) {
		commands_find_phone(0);
		phone_ringing = 0;
	}
}

// A call rings for about 15 s; it can be rejected for a minute after it came.
static int on_a_call(void)
{
	return current == SCREEN_MESSAGE && !reading && call_came
	       && wall_clock_uptime() - call_came_at < CALL_REJECT_S;
}

// Whether the current screen is still wanted once dark: a message that has
// just come or a call, the stopwatch running, the phone being rung.
static int still_in_use(void)
{
	switch (current) {
	case SCREEN_MESSAGE:    return on_a_call() || wall_clock_uptime() - message_came_at < MESSAGE_SHOWN_S;
	case SCREEN_STOPWATCH:  return stopwatch_state() == STOPWATCH_RUNNING;
	case SCREEN_FIND_PHONE: return phone_ringing;
	default:                return 0;
	}
}

// Dark, any other screen gives way to the face: a press then shows the time.
static void go_back_to_the_face(void)
{
	if (current == SCREEN_CLOCK || lit || finding || ringing || overlay_shown || camera_open || still_in_use()) {
		return;
	}
	++screen_changes;
	current = SCREEN_CLOCK;
	clear_screen();
	draw_current(1);
}

// The wrist raised to see the time: the face, unless a message has just
// come or the stopwatch is up.
static void wake_by_raise(void)
{
	if (lit) {
		return;
	}
	if (current == SCREEN_CLOCK || current == SCREEN_MESSAGE || current == SCREEN_STOPWATCH || camera_open) {
		light_up();
	} else {
		show(SCREEN_CLOCK);
	}
}

// Moves a scrolling message on by a line when it's time, and keeps the
// screen lit until its end shows.
static void scroll_message(void)
{
	if (message_style != MESSAGE_SCROLL || current != SCREEN_MESSAGE || reading || camera_open) {
		return;
	}
	if (!messages_get(0) || message_line + MESSAGE_ROWS - call_line >= count_lines()) {
		return;
	}
	lit_since = clock_time();
	if (clock_time_exceed(message_line_since, message_line == 0 ? SCROLL_START_US : SCROLL_LINE_US)) {
		++message_line;
		message_line_since = clock_time();
	}
}

// The next screen a press goes to: the next one switched on.
static enum screen next_screen(enum screen from)
{
	for (int step = 1; step < SCREEN_COUNT; ++step) {
		enum screen screen = (from + step) % SCREEN_COUNT;
		if (screens_shown & (1u << screen)) {
			return screen;
		}
	}
	return SCREEN_CLOCK;
}

static void leave_modes(void)
{
	reading = 0;
	message_page = 0;
	menu_choice = MENU_CLOSED;
}

// Switched off: the motor and the screen off and the panel asleep; a 3 s
// hold or the charger switches it on again (power.h).
static void switch_off(void)
{
	finding = 0;
	ringing = 0;
	overlay_shown = 0;
	camera_open = 0;
	leave_modes();
	stop_phone_ringing();
	motor_stop();
	lit = 0;
	lcd_backlight(0);
	lcd_sleep();
	power_switch_off();
}

static void switch_on(void)
{
	power_switch_on();
	lcd_init(LCD_PANEL_TYPE9);
	empty_seen = 0;
	show(SCREEN_CLOCK);
}

static void next_message_page(void)
{
	const message_t *message = messages_get(reading_index);
	if (message && ++message_page < count_pages()) {
		return;
	}
	message_page = 0;
	if (++reading_index >= messages_count()) {
		reading = 0;  // past the oldest: back to the list
	}
}

// Returns 1 if the phone got it.
static int do_music_choice(int choice)
{
	if (choice != MUSIC_PLAY_OR_PAUSE) {
		return commands_music_key(choice == MUSIC_SKIP ? MUSIC_NEXT : MUSIC_PREVIOUS);
	}
	if (!commands_music_key(music_toggle)) {
		return 0;
	}
	music_toggle = music_toggle == MUSIC_PAUSE ? MUSIC_PLAY : MUSIC_PAUSE;
	return 1;
}

// What a hold or a touch does on each screen, and a press inside the reader
// or a menu. Returns 1 if it did something.
static int handle_screen_action(enum input_event event)
{
	int act = event == INPUT_HOLD || event == INPUT_TOUCH;
	if (event == INPUT_PRESS && on_a_call() && motor_running()) {
		motor_stop();  // silences the call; it can still be rejected
		return 1;
	}
	if (reading) {
		if (event == INPUT_HOLD) {
			leave_modes();
		} else {
			next_message_page();
		}
		show(current);
		return 1;
	}
	if (menu_choice != MENU_CLOSED) {
		if (event != INPUT_HOLD) {
			menu_choice = (menu_choice + 1) % (current == SCREEN_MUSIC ? MUSIC_CHOICES : POWER_CHOICES);
		} else if (current == SCREEN_MUSIC) {
			do_music_choice(menu_choice);
		} else if (menu_choice == POWER_SWITCH_OFF) {
			switch_off();
		} else {
			lcd_draw_text(centred(10, 2), 32, "RESTARTING", ACCENT, BACKGROUND, 2);
			start_reboot();
		}
		return 1;
	}
	if (!act) {
		return 0;
	}
	switch (current) {
	case SCREEN_MESSAGE:
		if (on_a_call() && event == INPUT_HOLD) {
			commands_reject_call();
			motor_stop();
			call_came = 0;
		} else if (messages_count() > 0) {
			reading = 1;
			reading_index = 0;
			message_page = 0;
		}
		show(current);
		return 1;
	case SCREEN_MUSIC:
		if (do_music_choice(MUSIC_PLAY_OR_PAUSE)) {
			menu_choice = MUSIC_PLAY_OR_PAUSE;
			show(current);
		}
		return 1;
	case SCREEN_FIND_PHONE:
		if (phone_ringing) {
			stop_phone_ringing();
		} else {
			phone_ringing = commands_find_phone(1);
		}
		return 1;
	case SCREEN_STOPWATCH:
		stopwatch_next(wall_clock_uptime_ms());
		return 1;
	case SCREEN_POWER:
		menu_choice = POWER_SWITCH_OFF;
		show(current);
		return 1;
	case SCREEN_HEART:
		if (event != INPUT_HOLD) {
			return 0;
		}
		heart_measure_start();
		heart_tried = 1;
		return 1;
	default:
		return 0;
	}
}

// The app's camera screen: a press takes a photo, a hold closes it.
static void handle_camera(enum input_event event)
{
	if (event == INPUT_HOLD) {
		camera_open = 0;
		commands_camera_closed();
		show(current);
	} else if (event == INPUT_PRESS || event == INPUT_TOUCH) {
		if (commands_camera_shutter()) {
			++photos_taken;
		}
		light_up();
		draw_camera();
	}
}

// On the charger: the bolt, unless something is ringing. Off it: only light.
static void handle_charger(void)
{
	if (finding || ringing) {
		return;
	}
	if (inputs_charging()) {
		switch_off_after_overlay = 0;
		show_overlay(draw_charging, CHARGING_SHOWN_US);
	} else if (!overlay_shown) {
		light_up();
	}
}

static void handle_input(enum input_event event)
{
	if (event == INPUT_RESTART_HOLD) {
		go_back_or_restart();
		return;
	}
	if (power_is_off()) {
		if (event == INPUT_HOLD || (event == INPUT_CHARGER && inputs_charging())) {
			switch_on();
		}
		return;
	}
	if (event == INPUT_CHARGER) {
		handle_charger();
		return;
	}
	// Something else came up after the button went down: the press or hold
	// was meant for what showed before.
	if ((event == INPUT_PRESS || event == INPUT_HOLD) && changes_at_press != screen_changes) {
		light_up();
		return;
	}
	if (finding || ringing) {
		finding = 0;
		ringing = 0;
		motor_stop();
		show(current);
		return;
	}
	if (overlay_shown) {
		if (!switch_off_after_overlay) {
			show(current);
		}
		return;
	}
	if (!lit) {
		light_up();
		return;
	}
	if (camera_open) {
		handle_camera(event);
		return;
	}
	if (handle_screen_action(event)) {
		if (power_is_off()) {
			return;
		}
		light_up();
		draw_current(0);
	} else if (event == INPUT_PRESS) {
		leave_modes();
		stop_phone_ringing();
		show(next_screen(current));
	} else {
		light_up();
	}
}

// ---------------------------------------------------------------------------

void screens_init(restore_report_t *report)
{
	restore_report = report;
	update_progress_on_result(show_update_result);
	// The face the app sent, if one checks out; the built-in one otherwise.
	face_load(face_builtin, 0, face_builtin_size);
	face_store_load();
	lcd_init(LCD_PANEL_TYPE9);  // the KW18's panel; see lcd.h
	show(SCREEN_CLOCK);
}

// Battery low: said once on the way down, as the stock firmware's screen
// 38. Empty: after a minute at 0 % off the charger, switched off.
static void check_battery(void)
{
	int charging = inputs_charging();
	int percent = battery_percent();
	if (charging || percent > LOW_BATTERY_OVER) {
		low_battery_warned = 0;
	} else if (!low_battery_warned && percent > 0 && percent <= LOW_BATTERY_PERCENT
	           && !finding && !ringing && !quiet_now()) {
		low_battery_warned = 1;
		motor_pattern(MOTOR_TAP);
		show_text_overlay("BATTERY", "LOW");
	}
	if (charging || percent > 0) {
		empty_seen = 0;
		return;
	}
	if (!empty_seen) {
		empty_seen = 1;
		empty_since = clock_time();
	} else if (clock_time_exceed(empty_since, EMPTY_FOR_US) && !switch_off_after_overlay) {
		finding = 0;
		ringing = 0;
		motor_stop();
		show_text_overlay("BATTERY", "EMPTY");
		overlay_us = BATTERY_SHOWN_US;
		switch_off_after_overlay = 1;
	}
}

// The day's step goal reached: said once, as the stock firmware's screen 37.
// Not when the count was already past it when the clock was set.
static void check_goal(void)
{
	if (!wall_clock_is_set()) {
		return;
	}
	u32 day = wall_clock_seconds() / 86400;
	int reached = history_steps_today() >= profile_step_goal();
	if (day != goal_day) {
		goal_day = day;
		goal_done = reached;
		return;
	}
	if (reached && !goal_done) {
		goal_done = 1;
		if (!finding && !ringing && !quiet_now()) {
			motor_pattern(MOTOR_MOVE);
			show_text_overlay("STEP GOAL", "DONE!");
		}
	}
}

void screens_poll(void)
{
	if (!inputs_button_down()) {
		changes_at_press = screen_changes;
	}
	enum input_event event = inputs_poll();
	if (poll_update_mode()) {
		if (event == INPUT_RESTART_HOLD) {
			go_back_or_restart();
		}
		return;
	}
	if (event != INPUT_NONE) {
		handle_input(event);
	}
	if (power_is_off()) {
		return;
	}
	check_battery();
	check_goal();
	if (camera_wanted >= 0) {
		int changed = camera_wanted || camera_open;
		camera_open = camera_wanted;
		camera_wanted = -1;
		photos_taken = 0;
		if (changed) {
			show(current);
		}
	}

	if (display_setup_wanted) {
		display_setup_wanted = 0;
		lcd_init(LCD_PANEL_TYPE9);
		show(current);
	}
	if (find_changed) {
		update_find();
	}
	if (redraw_wanted) {
		redraw_wanted = 0;
		int shows_it = current == SCREEN_CLOCK || (current == SCREEN_MESSAGE && !reading);
		if (shows_it && !finding && !ringing && !overlay_shown && !camera_open) {
			clear_screen();
			draw_current(1);
		}
	}
	if (new_face_wanted && !finding && !ringing && !overlay_shown && !camera_open) {
		new_face_wanted = 0;
		leave_modes();
		show(SCREEN_CLOCK);
	}
	if (wake_wanted) {
		wake_wanted = 0;
		wake_by_raise();
	}
	if (alarm_wanted >= 0) {
		start_alarm(alarm_wanted);
		alarm_wanted = -1;
	}
	if (reminder_wanted != SCHEDULE_NOTHING) {
		show_reminder(reminder_wanted);
		reminder_wanted = SCHEDULE_NOTHING;
	}
	if (phone_lost_wanted) {
		phone_lost_wanted = 0;
		if (!finding && !ringing && !quiet_now()) {
			motor_pattern(MOTOR_MOVE);
			show_text_overlay("PHONE", "LOST");
		}
	}
	// A message while an alarm rings, or inside the do-not-disturb window,
	// waits on the message screen without a buzz or a light.
	// The camera screen stays for a message, but a call closes it.
	if (messages_take_new() && !ringing && !quiet_now()) {
		const message_t *message = messages_get(0);
		if (message && message->type == MESSAGE_TYPE_CALL) {
			motor_pattern(MOTOR_CALL);
			call_came = 1;
			call_came_at = wall_clock_uptime();
			if (camera_open) {
				camera_open = 0;
				commands_camera_closed();
			}
		} else {
			motor_pattern(MOTOR_TAP);
		}
		if (!camera_open) {
			finding = 0;
			leave_modes();
			message_came_at = wall_clock_uptime();
			show(SCREEN_MESSAGE);
		}
	}

	if (overlay_shown && clock_time_exceed(overlay_since, overlay_us)) {
		overlay_shown = 0;
		if (switch_off_after_overlay) {
			switch_off_after_overlay = 0;
			switch_off();
			return;
		}
		clear_screen();
		draw_current(1);
	}
	// An alarm nobody stopped: dark once its buzzing ends, with what was
	// showing drawn behind it again.
	if (ringing && !motor_running()) {
		ringing = 0;
		lit = 0;
		lcd_backlight(0);
		clear_screen();
		draw_current(1);
	}
	// The heart rate screen stays lit while it measures.
	if (current == SCREEN_HEART && heart_measuring()) {
		lit_since = clock_time();
	}
	// Not while the button is down: a hold belongs to what it began on.
	if (lit && !finding && !ringing && !inputs_button_down() && clock_time_exceed(lit_since, lit_ms * 1000)) {
		lit = 0;
		lcd_backlight(0);
		if (reading || menu_choice != MENU_CLOSED) {
			leave_modes();
			clear_screen();
			draw_current(1);
		}
	}
	go_back_to_the_face();
	if (lit && !finding && !ringing && !overlay_shown && clock_time_exceed(last_draw, DRAW_EVERY_US)) {
		last_draw = clock_time();
		scroll_message();
		draw_current(0);
	}
}

// Called from the command handler: drawing waits for the main loop.
void screens_find_watch(int on)
{
	find_wanted = on;
	find_changed = 1;
}

static void update_find(void)
{
	find_changed = 0;
	if (find_wanted) {
		++screen_changes;
		overlay_shown = 0;
		ringing = 0;
		finding = 1;
		motor_pattern(MOTOR_FIND);
		clear_screen();
		draw_find();
		lit = 1;
		lit_since = clock_time();
		lcd_backlight(1);
	} else if (finding) {
		finding = 0;
		motor_stop();
		show(current);
	}
}

void screens_set_twelve_hour(int on)
{
	twelve_hour = on;
}

// Called from the command handler: the set-up takes about 300 ms, so it
// waits for the main loop.
void screens_set_up_display_again(void)
{
	display_setup_wanted = 1;
}

// Called from the main loop's minute check: shown on the main loop's next
// pass, unless an update is under way.
void screens_alarm(int slot)
{
	alarm_wanted = slot;
}

void screens_reminder(enum schedule_event what)
{
	reminder_wanted = what;
}

void screens_phone_lost(void)
{
	phone_lost_wanted = 1;
}

void screens_set_lit_seconds(int seconds)
{
	if (seconds < LIT_MIN_S) {
		seconds = LIT_MIN_S;
	}
	if (seconds > LIT_MAX_S) {
		seconds = LIT_MAX_S;
	}
	lit_ms = seconds * 1000;
}

void screens_wake(void)
{
	wake_wanted = 1;
}

void screens_set_shown(u16 mask)
{
	screens_shown = (mask & SCREENS_ALL) | 1u << SCREEN_CLOCK;
}

u16 screens_shown_mask(void)
{
	return screens_shown;
}

// Called from the command handler: a message on screen is drawn afresh by
// the main loop.
void screens_set_message_style(int style)
{
	if (style >= MESSAGE_STYLES || style == message_style) {
		return;
	}
	message_style = style;
	message_line = 0;
	redraw_wanted = 1;
}

int screens_message_style(void)
{
	return message_style;
}

void screens_camera(int open)
{
	camera_wanted = open;
}

int screens_awake(void)
{
	return lit || finding || ringing || find_changed || alarm_wanted >= 0 || wake_wanted
	       || reminder_wanted != SCHEDULE_NOTHING || phone_lost_wanted || updating;
}

int screens_face_has_colour(int index)
{
	return index >= 0 && index < face_colour_count();
}

// Called from the command handler: drawing waits for the main loop.
void screens_show_new_face(void)
{
	new_face_wanted = 1;
}

void screens_use_builtin_face(void)
{
	face_load(face_builtin, 0, face_builtin_size);
	redraw_wanted = 1;
}

// The app's colours are for the built-in face: a face it sent has its own.
void screens_set_face_colour(int index, u32 rgb)
{
	if (face_store_in_use()) {
		return;
	}
	face_set_colour(index, rgb);
	if (index == 0) {
		redraw_wanted = 1;
	}
}
