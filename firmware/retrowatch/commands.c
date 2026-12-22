// The phone's commands. See commands.h.

#include "commands.h"

#include "activity.h"
#include "battery.h"
#include "bluetooth.h"
#include "board.h"
#include "drivers.h"
#include "face_store.h"
#include "heart.h"
#include "history.h"
#include "inputs.h"
#include "lcd.h"
#include "maintenance.h"
#include "messages.h"
#include "power.h"
#include "profile.h"
#include "schedule.h"
#include "screens.h"
#include "settings.h"
#include "stack_check.h"
#include "wall_clock.h"
#include "weather.h"

#define PACKET_SIZE BLUETOOTH_PACKET_SIZE

// The stock opcodes this firmware acts on, and our own. Every other stock
// command is accepted and ignored, as the dumper does.
enum opcode {
	OP_TIME_SYNC        = 0x01,
	OP_USER_INFO        = 0x02,
	OP_CURRENT_ACTIVITY = 0x03,
	OP_FIND_WATCH       = 0x04,
	OP_DISCONNECT_ALERT = 0x05,
	OP_BUTTON_EVENT     = 0x06,  // the watch to the phone: 06 01 on/off finds the phone
	OP_MOVE_REMINDER    = 0x08,
	OP_SLEEP_WINDOW     = 0x09,
	OP_BATTERY          = 0x0B,
	OP_CAMERA           = 0x07,  // 07 01 opens the camera screen, 07 00 closes it
	OP_DEVICE_INFO      = 0x0C,
	OP_RESTART          = 0x0E,  // 0E 01 restarts, 0E 02 clears the data
	OP_ALARM            = 0x0D,
	OP_DATA_DAYS        = 0x0F,
	OP_NOTIFICATION     = 0x12,
	OP_HOUR_FORMAT      = 0x15,
	OP_RAISE_TO_WAKE    = 0x1B,
	OP_ALARM_LABEL      = 0x1C,
	OP_WEATHER          = 0x1D,
	OP_REJECT_CALL      = 0x1F,  // the watch to the phone
	OP_DO_NOT_DISTURB   = 0x21,
	OP_DAY_HISTORY      = 0x24,
	OP_DEVICE_NAME      = 0x2C,  // 2C 1D 00 name sets it; anything else asks
	OP_WATER_REMINDERS  = 0x27,
	OP_SCREEN_ON_TIME   = 0x2A,  // 2A 01 seconds sets it; 2A 00 asks, unanswered here
	OP_BREATHING        = 0x31,
	OP_MUSIC_KEY        = 0x33,  // the watch to the phone
	OP_LIVE_READINGS    = 0x38,
	OP_FACE_COLOURS     = 0x70,  // ours: the face's colours
	OP_DISPLAY          = 0x71,  // ours: 00 report what the panel answers, 01 set it up again
	OP_MOTION_SAMPLE    = 0x72,  // ours: the accelerometer's latest sample, and the stack's margin
	OP_TEST_PIN         = 0x73,  // ours, a test: drive PB3 or PB5, or let it float
	OP_TEST_TOUCH_PULL  = 0x74,  // ours, a test: the touch pin's pull resistor
	OP_HEART_WRITE      = 0x75,  // ours, a test: write a heart-rate sensor register
	OP_HEART_READ       = 0x76,  // ours, a test: read heart-rate sensor registers
	OP_HEART_STREAM     = 0x77,  // ours, a test: raw heart-rate samples on (01) or off (00)
	OP_HEART_SAMPLES    = 0x78,  // ours: the samples, while 77 has them on
	OP_FACE_BEGIN       = 0x79,  // ours: 79 size(4) starts a face transfer; again, its progress
	OP_FACE_DATA        = 0x7A,  // ours: 7A offset(3) and up to 16 bytes of the face
	OP_FACE_END         = 0x7B,  // ours: check the face and draw it
	OP_FACE_INFO        = 0x7C,  // ours: which face is drawn
	OP_FACE_RESET       = 0x7D,  // ours: back to the built-in face
	OP_SCREENS          = 0x7E,  // ours: 7E 01 mask(2) sets the screens a press steps through, 7E 02 style
	                             // how a message shows (screens.h); 7E 00 asks for both
};

// OP_FACE_COLOURS: up to this many (index, r, g, b) after the count.
#define MAX_COLOURS_PER_PACKET 4
#define COLOUR_ERROR_BAD_PACKET 1
#define COLOUR_ERROR_NO_SUCH_COLOUR 2

static u8 device_info[PACKET_SIZE];
static int connected;
static int streaming_heart;    // 77 01: raw samples go to the phone
static int live_readings;      // 38 01: the heart rate goes to the phone every few seconds
static u8 live_interval_s;
static u32 live_sent_at;
static int disconnect_alert;   // on in the app: buzz when the phone is gone
static int lost_since_set;
static u32 lost_since;
static int face_data_refused;  // a refusal went back; quiet until bytes fit again
static int battery_sent = -1;  // the battery packet last sent: percent, plus 0x100 while charging
// A day's history goes out a packet at a time, as the send queue has room.
static int sending_history;
static history_cursor_t history_cursor;
static u8 history_packet[PACKET_SIZE];
static int history_packet_ready;

#define PHONE_LOST_AFTER_MS 10000
#define NAME_MARK           0x1D  // the second byte of a name packet, as the stock app sends it

static int send_packet(const u8 *packet)
{
	return bluetooth_send(packet);
}

static void put32(u8 *out, u32 value)
{
	out[0] = value;
	out[1] = value >> 8;
	out[2] = value >> 16;
	out[3] = value >> 24;
}

static u32 get32(const u8 *in)
{
	return in[0] | (in[1] << 8) | ((u32)in[2] << 16) | ((u32)in[3] << 24);
}

// `01 t0 t1 t2 t3 sum`: local seconds since 1970, little-endian, and the
// low byte of their sum. The watch echoes the packet, and the vendor app
// sends again until it sees the echo.
static void set_time(const u8 *data, int length)
{
	if (length < 6 || ((data[1] + data[2] + data[3] + data[4]) & 0xFF) != data[5]) {
		return;
	}
	wall_clock_set(get32(data + 1));
	u8 echo[PACKET_SIZE] = {0};
	memcpy(echo, data, length < PACKET_SIZE ? length : PACKET_SIZE);
	send_packet(echo);
}

static void put24(u8 *out, u32 value)
{
	out[0] = value;
	out[1] = value >> 8;
	out[2] = value >> 16;
}

static void put16(u8 *out, u32 value)
{
	out[0] = value;
	out[1] = value >> 8;
}

// Today's totals: the time, steps, distance (m) and kcal (3 bytes each),
// then last night's sleep in minutes: total, light, deep (2 bytes each).
static void reply_current_activity(void)
{
	u8 packet[PACKET_SIZE] = {OP_CURRENT_ACTIVITY};
	put32(packet + 1, wall_clock_seconds());
	u32 steps = history_steps_today();
	put24(packet + 5, steps);
	put24(packet + 8, profile_distance_m(steps));
	put24(packet + 11, profile_kcal(steps));
	sleep_summary_t night;
	history_last_night(&night);
	put16(packet + 14, night.total);
	put16(packet + 16, night.light);
	put16(packet + 18, night.deep);
	send_packet(packet);
}

// `70 n (index r g b) × n`: sets the face's palette colours (0 = background,
// 1 = the main colour). Replies `70 n`, or `F0 error` without changing any.
static void set_face_colours(const u8 *data, int length)
{
	int count = length > 1 ? data[1] : 0;
	if (count < 1 || count > MAX_COLOURS_PER_PACKET || length < 2 + 4 * count) {
		maintenance_send_failure(OP_FACE_COLOURS, COLOUR_ERROR_BAD_PACKET);
		return;
	}
	for (int i = 0; i < count; ++i) {
		if (!screens_face_has_colour(data[2 + 4 * i])) {
			maintenance_send_failure(OP_FACE_COLOURS, COLOUR_ERROR_NO_SUCH_COLOUR);
			return;
		}
	}
	for (int i = 0; i < count; ++i) {
		const u8 *entry = data + 2 + 4 * i;
		screens_set_face_colour(entry[0], (u32)entry[1] << 16 | entry[2] << 8 | entry[3]);
	}
	u8 packet[PACKET_SIZE] = {OP_FACE_COLOURS, count};
	send_packet(packet);
}

// `0B percent charging`, sent on its own as the stock firmware does: on
// connecting and whenever either changes. "On connecting" waits until the
// phone listens; sooner, the packet would be lost.
static void handle_display(const u8 *data, int length)
{
	if (length > 1 && data[1] == 1) {
		screens_set_up_display_again();
	}
	u8 packet[PACKET_SIZE] = {OP_DISPLAY};
	lcd_read_report(packet + 1);
	send_packet(packet);
}

// 72 x y z, each signed 16-bit little-endian, in milli-g, then the bytes of
// stack never used since start-up (16-bit).
static void reply_motion_sample(void)
{
	s16 sample[3];
	activity_latest_sample(sample);
	u8 packet[PACKET_SIZE] = {OP_MOTION_SAMPLE};
	for (int i = 0; i < 3; ++i) {
		packet[1 + 2 * i] = (u16)sample[i] & 0xFF;
		packet[2 + 2 * i] = (u16)sample[i] >> 8;
	}
	u32 unused = stack_check_unused();
	packet[7] = unused & 0xFF;
	packet[8] = unused >> 8;
	send_packet(packet);
}

// 73 pin level, a test for the touch key: PB3 or PB5 (pin 3 or 5), the two
// lines the stock firmware drives high while awake and low for sleep, as an
// output low (0) or high (1), or floating again (2), as RetroWatch leaves
// them. Replies 73 pin level, or F3 1 for anything else.
static void set_test_pin(const u8 *data, int length)
{
	if (length < 3 || (data[1] != 3 && data[1] != 5) || data[2] > 2) {
		maintenance_send_failure(OP_TEST_PIN, 1);
		return;
	}
	GPIO_PinTypeDef pin = data[1] == 3 ? GPIO_PB3 : GPIO_PB5;
	gpio_set_func(pin, AS_GPIO);
	if (data[2] == 2) {
		gpio_set_output_en(pin, 0);
	} else {
		gpio_write(pin, data[2]);
		gpio_set_output_en(pin, 1);
	}
	u8 packet[PACKET_SIZE] = {OP_TEST_PIN, data[1], data[2]};
	send_packet(packet);
}

// 74 pull, a test for the touch key: sets PC2's pull resistor, 0 none (as
// RetroWatch leaves it), 1 up 1 MΩ, 2 up 10 kΩ, 3 down 100 kΩ (the stock
// firmware's, set before it sleeps). With a pull-up, a pin nothing drives
// reads high. Replies 74 pull, or F4 1 for anything else.
static void set_touch_pull(const u8 *data, int length)
{
	if (length < 2 || data[1] > GPIO_PULL_DOWN_100K) {
		maintenance_send_failure(OP_TEST_TOUCH_PULL, 1);
		return;
	}
	gpio_setup_up_down_resistor(PIN_TOUCH, (GPIO_PullTypeDef)data[1]);
	u8 packet[PACKET_SIZE] = {OP_TEST_TOUCH_PULL, data[1]};
	send_packet(packet);
}

// 75 reg value: replies 75 reg value, or F5 1 if the sensor didn't take it.
static void write_heart_register(const u8 *data, int length)
{
	if (length < 3 || !heart_write_register(data[1], data[2])) {
		maintenance_send_failure(OP_HEART_WRITE, 1);
		return;
	}
	u8 packet[PACKET_SIZE] = {OP_HEART_WRITE, data[1], data[2]};
	send_packet(packet);
}

// 76 reg count: replies 76 reg count, then that many registers from reg on
// (count 1 to 16), or F6 1.
static void read_heart_registers(const u8 *data, int length)
{
	u8 packet[PACKET_SIZE] = {OP_HEART_READ};
	int count = length > 2 ? data[2] : 0;
	if (count < 1 || count > PACKET_SIZE - 3 || !heart_read_registers(data[1], packet + 3, count)) {
		maintenance_send_failure(OP_HEART_READ, 1);
		return;
	}
	packet[1] = data[1];
	packet[2] = count;
	send_packet(packet);
}

// 77 01 starts the sensor and sends its raw samples (78); 77 00 stops it.
// Replies 77, then 1 if the sensor answered at start-up, 1 if it runs.
static void set_heart_stream(const u8 *data, int length)
{
	streaming_heart = length > 1 && data[1] == 1;
	if (streaming_heart) {
		heart_start();
	} else {
		heart_stop();
	}
	u8 packet[PACKET_SIZE] = {OP_HEART_STREAM, heart_present(), heart_running()};
	send_packet(packet);
}

// 38 01 seconds starts a measurement and reports it every `seconds`, as the
// stock firmware does: 38 01 seconds, then the heart rate, blood pressure
// (2) and SpO2. Only the heart rate is measured here; the rest stays 0, and
// so does the heart rate until a measurement found one. 38 00 stops the
// reports and replies 38 00.
static void set_live_readings(const u8 *data, int length)
{
	live_readings = length > 1 && data[1] == 1;
	if (live_readings) {
		live_interval_s = length > 2 && data[2] > 0 ? data[2] : 1;
		live_sent_at = clock_time();
		heart_measure_start();
		return;
	}
	u8 packet[PACKET_SIZE] = {OP_LIVE_READINGS, 0};
	send_packet(packet);
}

static void send_live_reading(void)
{
	if (!clock_time_exceed(live_sent_at, live_interval_s * 1000000u)) {
		return;
	}
	live_sent_at = clock_time();
	u8 packet[PACKET_SIZE] = {OP_LIVE_READINGS, 1, live_interval_s, heart_last_bpm()};
	send_packet(packet);
}

// 78 n, then n samples of 3 bytes (high, low, the sensor's tag), n up to 6.
static void send_heart_samples(void)
{
	u8 packet[PACKET_SIZE] = {OP_HEART_SAMPLES};
	int count = heart_read(packet + 2, (PACKET_SIZE - 2) / HEART_SAMPLE_SIZE);
	if (count > 0) {
		packet[1] = count;
		send_packet(packet);
	}
}

static void send_battery_if_changed(void)
{
	bluetooth_set_battery_level(battery_percent());
	int now = battery_percent() | (inputs_charging() ? 0x100 : 0);
	if (now == battery_sent || !bluetooth_replies_on()) {
		return;
	}
	u8 packet[PACKET_SIZE] = {OP_BATTERY, now & 0xFF, now >> 8};
	if (send_packet(packet)) {
		battery_sent = now;
	}
}

// `79 size`: starts a face transfer, or reports one's progress:
// `79 error erased needed` (sectors; the transfer may start once equal).
static __attribute__((noinline)) void handle_face_begin(const u8 *data, int length)
{
	u8 packet[PACKET_SIZE] = {OP_FACE_BEGIN};
	face_data_refused = 0;
	packet[1] = length >= 5 ? face_store_begin(get32(data + 1)) : FACE_STORE_BAD_SIZE;
	u32 erased, needed;
	face_store_progress(&erased, &needed);
	packet[2] = erased;
	packet[3] = needed;
	send_packet(packet);
}

// `7A offset(3) bytes`: nothing back while they come in order. Otherwise
// `FA error next(3)`, once, so the app can go back to where the watch is.
static __attribute__((noinline)) void handle_face_data(const u8 *data, int length)
{
	if (length < 5) {
		return;
	}
	u32 offset = data[1] | data[2] << 8 | (u32)data[3] << 16;
	int result = face_store_write(offset, data + 4, length - 4);
	if (result == FACE_STORE_OK) {
		face_data_refused = 0;
		return;
	}
	if (!face_data_refused) {
		face_data_refused = 1;
		u32 next = face_store_received();
		u8 packet[PACKET_SIZE] = {OP_FACE_DATA | OP_FAILED_BIT, result, next, next >> 8, next >> 16};
		send_packet(packet);
	}
}

// `7B`: `7B 00` once the face is drawn, or why not (face_store.h).
static __attribute__((noinline)) void handle_face_end(void)
{
	u8 packet[PACKET_SIZE] = {OP_FACE_END, face_store_finish()};
	if (packet[1] == FACE_STORE_OK) {
		screens_show_new_face();
	}
	send_packet(packet);
}

// `7D`: `7D 00` once the built-in face is back, or why not.
static __attribute__((noinline)) void handle_face_reset(void)
{
	u8 packet[PACKET_SIZE] = {OP_FACE_RESET, face_store_forget()};
	if (packet[1] != FACE_STORE_BATTERY_LOW) {
		screens_use_builtin_face();
	}
	send_packet(packet);
}

// `2C 1D index name`: the name, up to 13 characters, in the first packet
// (index 0). Anything else asks for it: `2C 1D 00 name`.
static void handle_device_name(const u8 *data, int length)
{
	if (length > 3 && data[1] == NAME_MARK) {
		if (data[2] == 0) {
			int name_length = 0;
			while (3 + name_length < length && name_length < BLUETOOTH_NAME_MAX && data[3 + name_length]) {
				++name_length;
			}
			bluetooth_set_name(data + 3, name_length);
		}
		return;
	}
	u8 packet[PACKET_SIZE] = {OP_DEVICE_NAME, NAME_MARK, 0};
	bluetooth_name(packet + 3);
	send_packet(packet);
}

// `0E 01` restarts; `0E 02` forgets the settings, the messages and the
// history, then restarts, as the stock firmware's "clear data". `8E 1`, and
// no restart, if something couldn't be forgotten.
static __attribute__((noinline)) void handle_restart(const u8 *data, int length)
{
	if (length < 2 || (data[1] != 1 && data[1] != 2)) {
		return;
	}
	if (data[1] == 2) {
		int settings_gone = settings_clear();
		int messages_gone = messages_clear();
		if (!history_clear() || !settings_gone || !messages_gone) {
			maintenance_send_failure(OP_RESTART, 1);
			return;
		}
	}
	maintenance_request_reboot();
}

// A mask of the days that hold history. Like the stock firmware, no answer
// until the clock is set.
static void reply_data_days(void)
{
	if (!wall_clock_is_set()) {
		return;
	}
	u8 packet[PACKET_SIZE] = {OP_DATA_DAYS};
	put32(packet + 1, history_days_with_data());
	send_packet(packet);
}

// `24 days-ago`: that day's slots, sent from commands_poll(); `A4 FF` if it
// holds nothing, as the stock firmware says it.
static void start_day_history(const u8 *data, int length)
{
	int days_ago = length > 1 ? data[1] : 0;
	if (wall_clock_is_set() && history_day_begin(days_ago, &history_cursor)) {
		sending_history = 1;
		history_packet_ready = 0;
		return;
	}
	u8 packet[PACKET_SIZE] = {OP_DAY_HISTORY | OP_FAILED_BIT, 0xFF};
	send_packet(packet);
}

static void send_day_history(void)
{
	while (sending_history) {
		if (!history_packet_ready) {
			if (!history_day_next(&history_cursor, history_packet)) {
				sending_history = 0;
				return;
			}
			history_packet_ready = 1;
		}
		if (!send_packet(history_packet)) {
			return;  // the queue is full: the rest on a later pass
		}
		history_packet_ready = 0;
	}
}

void commands_init(restore_report_t *report, const u8 info[DEVICE_INFO_SIZE])
{
	memcpy(device_info, info, PACKET_SIZE);
	maintenance_init(report, send_packet, 1);
	maintenance_set_write_check(battery_allows_flash_writes);
}

void commands_handle(const u8 *data, int length)
{
	switch (data[0]) {
	case OP_TIME_SYNC:        set_time(data, length); break;
	case OP_USER_INFO:
		weather_receive_user_info(data, length);
		profile_receive(data, length);
		break;
	case OP_CURRENT_ACTIVITY: reply_current_activity(); break;
	case OP_FIND_WATCH:       screens_find_watch(length > 1 && data[1] == 1); break;
	case OP_SLEEP_WINDOW:     history_set_sleep_window(data, length); break;
	case OP_MOVE_REMINDER:
	case OP_ALARM:
	case OP_ALARM_LABEL:
	case OP_RAISE_TO_WAKE:
	case OP_DO_NOT_DISTURB:
	case OP_WATER_REMINDERS:
	case OP_BREATHING:
		break;  // kept by settings_remember below; schedule.c reads them from there
	case OP_DISCONNECT_ALERT: disconnect_alert = length > 1 && data[1] == 1; break;
	case OP_SCREEN_ON_TIME:
		if (length > 2 && data[1] == 1) {
			screens_set_lit_seconds(data[2]);
		}
		break;
	case OP_DEVICE_INFO:      send_packet(device_info); break;
	case OP_CAMERA:           screens_camera(length > 1 && data[1] == 1); break;
	case OP_RESTART:          handle_restart(data, length); break;
	case OP_DEVICE_NAME:      handle_device_name(data, length); break;
	case OP_FACE_BEGIN:       handle_face_begin(data, length); break;
	case OP_FACE_DATA:        handle_face_data(data, length); break;
	case OP_FACE_END:         handle_face_end(); break;
	case OP_FACE_RESET:       handle_face_reset(); break;
	case OP_SCREENS: {
		if (length >= 4 && data[1] == 1) {
			screens_set_shown(data[2] | data[3] << 8);
		} else if (length >= 3 && data[1] == 2) {
			screens_set_message_style(data[2]);
		}
		u16 shown = screens_shown_mask();
		u8 packet[PACKET_SIZE] = {OP_SCREENS, shown & 0xFF, shown >> 8, screens_message_style()};
		send_packet(packet);
		break;
	}
	case OP_FACE_INFO: {
		u8 packet[PACKET_SIZE] = {OP_FACE_INFO, face_store_in_use()};
		send_packet(packet);
		break;
	}
	case OP_DATA_DAYS:        reply_data_days(); break;
	case OP_NOTIFICATION:     messages_receive(data, length); break;
	case OP_HOUR_FORMAT:      screens_set_twelve_hour(length > 1 && data[1] == 1); break;
	case OP_WEATHER:          weather_receive(data, length); break;
	case OP_DAY_HISTORY:      start_day_history(data, length); break;
	case OP_FACE_COLOURS:     set_face_colours(data, length); break;
	case OP_DISPLAY:          handle_display(data, length); break;
	case OP_MOTION_SAMPLE:    reply_motion_sample(); break;
	case OP_TEST_PIN:         set_test_pin(data, length); break;
	case OP_TEST_TOUCH_PULL:  set_touch_pull(data, length); break;
	case OP_HEART_WRITE:      write_heart_register(data, length); break;
	case OP_HEART_READ:       read_heart_registers(data, length); break;
	case OP_HEART_STREAM:     set_heart_stream(data, length); break;
	case OP_LIVE_READINGS:    set_live_readings(data, length); break;
	default:
		if (maintenance_handle(data, length)) {
			break;
		}
		if (data[0] >= OUR_OPCODES_FIRST && data[0] < OP_FAILED_BIT) {
			maintenance_send_failure(data[0], 0);
		}
		break;  // other stock commands: quietly ignored
	}
	settings_remember(data, length);
}

void commands_link_changed(int now_connected)
{
	if (connected && !now_connected && !power_is_off()) {
		lost_since = clock_time();
		lost_since_set = 1;
	}
	if (now_connected) {
		lost_since_set = 0;
	}
	connected = now_connected;
	battery_sent = -1;
	if (!connected) {
		maintenance_stop();
		screens_camera(0);
		live_readings = 0;
		sending_history = 0;
		if (streaming_heart) {
			streaming_heart = 0;
			heart_stop();
		}
	}
}

// The disconnect alert waits a while: the app reconnects by itself, and a
// short drop shouldn't buzz.
static void check_phone_lost(void)
{
	if (lost_since_set && clock_time_exceed(lost_since, PHONE_LOST_AFTER_MS * 1000)) {
		lost_since_set = 0;
		if (disconnect_alert) {
			screens_phone_lost();
		}
	}
}

int commands_find_phone(int on)
{
	u8 packet[PACKET_SIZE] = {OP_BUTTON_EVENT, 1, on ? 1 : 0};
	return connected && send_packet(packet);
}

int commands_music_key(enum music_key key)
{
	u8 packet[PACKET_SIZE] = {OP_MUSIC_KEY, key};
	return connected && send_packet(packet);
}

int commands_camera_shutter(void)
{
	u8 packet[PACKET_SIZE] = {OP_BUTTON_EVENT, 2};
	return connected && send_packet(packet);
}

int commands_camera_closed(void)
{
	u8 packet[PACKET_SIZE] = {OP_BUTTON_EVENT, 3};
	return connected && send_packet(packet);
}

int commands_reject_call(void)
{
	u8 packet[PACKET_SIZE] = {OP_REJECT_CALL};
	return connected && send_packet(packet);
}

void commands_poll(void)
{
	if (connected) {
		maintenance_poll();
		send_battery_if_changed();
		if (streaming_heart) {
			send_heart_samples();
		}
		if (live_readings) {
			send_live_reading();
		}
		send_day_history();
	}
	maintenance_poll_reboot();
	check_phone_lost();
}
