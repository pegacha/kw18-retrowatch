// Phone notifications. See messages.h.

#include "messages.h"

#include "records.h"
#include "wall_clock.h"

#define HEADER_SEQUENCE      1
#define FIRST_TEXT_SEQUENCE  4
#define TEXT_OFFSET          3
#define PACKET_TEXT_MAX      17

// A message's record: type, length, the time it came (4 bytes), the text.
#define MAGIC        0x534D5752  // "RWMS"
#define RECORD_SIZE  256
#define AT_TYPE      0
#define AT_LENGTH    1
#define AT_TIME      2
#define AT_TEXT      6

// Latin-1 letters U+00C0 to U+00FF without their accents.
static const char kLatin1Plain[] =
	"AAAAAAACEEEEIIII"
	"DNOOOOOxOUUUUYPs"
	"aaaaaaaceeeeiiii"
	"dnooooo/ouuuuypy";

static record_ring_t ring = {MAGIC, MESSAGES_FIRST_SECTOR, RECORD_SIZE, MESSAGES_SECTORS, 0, 0};

// The message coming in: its record, how much text it has, and its id.
static u32 incoming;
static u8 incoming_length;
static u8 incoming_id;
static int is_new;
static int count;

// The message last read back, where it is, and which it is (-1 for none).
static message_t shown;
static u32 shown_record;
static int shown_index = -1;

// UTF-8 decoding state, kept between packets: a character may be split.
static u32 code_point;
static int continuation_left;

// One packet's text, decoded, before it goes to flash.
static char decoded[PACKET_TEXT_MAX];
static int decoded_length;

static void append(char c)
{
	if (incoming_length + decoded_length < MESSAGE_MAX_TEXT && decoded_length < PACKET_TEXT_MAX) {
		decoded[decoded_length++] = c;
	}
}

static void append_code_point(u32 code)
{
	if (code >= 0x20 && code < 0x7F) {
		append((char)code);
	} else if (code == '\n' || code == '\t') {
		append(' ');
	} else if (code >= 0xC0 && code <= 0xFF) {
		append(kLatin1Plain[code - 0xC0]);
	} else if (code >= 0x80) {
		append('?');
	}
}

static void decode_byte(u8 byte)
{
	if (byte < 0x80) {
		continuation_left = 0;
		append_code_point(byte);
	} else if ((byte & 0xC0) == 0x80) {
		if (continuation_left > 0) {
			code_point = (code_point << 6) | (byte & 0x3F);
			if (--continuation_left == 0) {
				append_code_point(code_point);
			}
		}
	} else if ((byte & 0xE0) == 0xC0) {
		code_point = byte & 0x1F;
		continuation_left = 1;
	} else if ((byte & 0xF0) == 0xE0) {
		code_point = byte & 0x0F;
		continuation_left = 2;
	} else {
		code_point = byte & 0x07;
		continuation_left = 3;
	}
}

static int count_kept(void)
{
	int kept = 0;
	for (u32 record = ring.newest; record && kept < MESSAGES_KEPT; record = records_older(&ring, record)) {
		++kept;
	}
	return kept;
}

void messages_init(void)
{
	records_open(&ring);
	count = count_kept();
	shown_index = -1;
	incoming = 0;
}

static __attribute__((noinline)) void start_message(u8 id, u8 type)
{
	// The new record may take the sector of the oldest messages.
	shown_index = -1;
	incoming = records_begin(&ring);
	count = count_kept();
	incoming_id = id;
	incoming_length = 0;
	code_point = 0;
	continuation_left = 0;
	u8 head[AT_TEXT];
	head[AT_TYPE] = type;
	head[AT_LENGTH] = 0xFF;  // written at the end
	u32 time = wall_clock_is_set() ? wall_clock_seconds() : 0;
	head[AT_TIME] = time;
	head[AT_TIME + 1] = time >> 8;
	head[AT_TIME + 2] = time >> 16;
	head[AT_TIME + 3] = time >> 24;
	if (incoming && !records_write(incoming, AT_TYPE, head, AT_LENGTH)) {
		incoming = 0;
	}
	if (incoming && !records_write(incoming, AT_TIME, head + AT_TIME, 4)) {
		incoming = 0;
	}
}

static __attribute__((noinline)) void add_text(void)
{
	if (decoded_length > 0 && !records_write(incoming, AT_TEXT + incoming_length, decoded, decoded_length)) {
		incoming = 0;
		return;
	}
	incoming_length += decoded_length;
}

static __attribute__((noinline)) void finish_message(void)
{
	u32 record = incoming;
	incoming = 0;
	if (!records_write(record, AT_LENGTH, &incoming_length, 1) || !records_commit(&ring, record)) {
		return;
	}
	count = count_kept();
	shown_index = -1;
	is_new = 1;
}

void messages_receive(const u8 *packet, int length)
{
	if (length < TEXT_OFFSET) {
		return;
	}
	u8 id = packet[1];
	u8 sequence = packet[2];

	if (sequence == HEADER_SEQUENCE) {
		start_message(id, length > 4 ? packet[4] : 0);
		return;
	}
	if (!incoming || id != incoming_id || sequence < FIRST_TEXT_SEQUENCE) {
		return;
	}
	// The text ends at the packet's end or at the first zero byte.
	decoded_length = 0;
	for (int i = TEXT_OFFSET; i < length && packet[i] != 0; ++i) {
		decode_byte(packet[i]);
	}
	add_text();
	if (incoming && sequence == id) {
		finish_message();
	}
}

int messages_take_new(void)
{
	int was_new = is_new;
	is_new = 0;
	return was_new;
}

int messages_count(void)
{
	return count;
}

const message_t *messages_get(int index)
{
	if (index < 0 || index >= count) {
		return NULL;
	}
	if (index == shown_index) {
		return &shown;
	}
	u32 record = ring.newest;
	for (int i = 0; record && i < index; ++i) {
		record = records_older(&ring, record);
	}
	if (!record) {
		return NULL;
	}
	u8 head[AT_TEXT];
	records_read(record, 0, head, sizeof head);
	shown.type = head[AT_TYPE];
	shown.length = head[AT_LENGTH] <= MESSAGE_MAX_TEXT ? head[AT_LENGTH] : 0;
	shown.time = head[AT_TIME] | head[AT_TIME + 1] << 8 | (u32)head[AT_TIME + 2] << 16 | (u32)head[AT_TIME + 3] << 24;
	shown_record = record;
	shown_index = index;
	return &shown;
}

char messages_char(int at)
{
	if (shown_index < 0 || at < 0 || at >= shown.length) {
		return 0;
	}
	char c;
	records_read(shown_record, AT_TEXT + at, &c, 1);
	return c;
}

int messages_clear(void)
{
	incoming = 0;
	count = 0;
	shown_index = -1;
	return records_clear(&ring);
}

const char *messages_type_name(u8 type)
{
	switch (type) {
	case 1:  return "CALL";
	case 2:  return "SMS";
	case 3:  return "WECHAT";
	case 5:  return "MESSENGER";
	case 7:  return "TWITTER";
	case 8:  return "WHATSAPP";
	case 11: return "REMINDER";
	case 12: return "INSTAGRAM";
	case 14: return "SNAPCHAT";
	case 15: return "GMAIL";
	case 16: return "YOUTUBE";
	case 17: return "FACEBOOK";
	case 18: return "LINKEDIN";
	case 19: return "LINE";
	case 23: return "KAKAOTALK";
	case 25: return "TELEGRAM";
	default: return "MESSAGE";
	}
}
