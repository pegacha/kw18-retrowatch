// The app's settings, kept across restarts. See settings.h.
//
// The record's body is a list of entries, a length byte then the packet;
// an erased length (0xFF) ends it. The app pads its packets with zeros: those
// at the end aren't kept, so every kind fits in one record, and they're put
// back when a packet is read.

#include "settings.h"

#include "records.h"

#define MAGIC        0x53455752  // "RWES"
#define RECORD_SIZE  512
#define BODY_SIZE    (RECORD_SIZE - RECORDS_HEADER_SIZE)
#define MAX_PACKET   SETTINGS_MAX_PACKET
#define END          0xFF
#define ALARM_SLOTS  5

static record_ring_t ring = {MAGIC, SETTINGS_FIRST_SECTOR, RECORD_SIZE, SETTINGS_SECTORS, 0, 0};
static int replaying;

// `pairs` times as hour and minute from `at`, all in range.
static int times_ok(const u8 *packet, int length, int at, int pairs)
{
	if (length < at + 2 * pairs) {
		return 0;
	}
	for (int i = 0; i < pairs; ++i) {
		if (packet[at + 2 * i] > 23 || packet[at + 2 * i + 1] > 59) {
			return 0;
		}
	}
	return 1;
}

// Which setting a packet sets, so a newer one replaces it; -1 for a packet
// that sets nothing, or one with a time out of range (the setting stays as
// it was, as the stock firmware leaves it).
static int setting_key(const u8 *packet, int length)
{
	if (length < 1 || length > MAX_PACKET) {
		return -1;
	}
	switch (packet[0]) {
	case 0x08:  // the move reminder: its window from byte 5
		return times_ok(packet, length, 5, 2) ? 0x0800 : -1;
	case 0x1B:  // raise to wake, and do not disturb: their windows from byte 2
	case 0x21:
		return times_ok(packet, length, 2, 2) ? packet[0] << 8 : -1;
	case 0x02:  // the profile: height, weight, step goal, units
	case 0x05:  // the disconnect alert
	case 0x09:  // the sleep window
	case 0x15:  // the hour format
	case 0x70:  // the face's colours (ours)
		return packet[0] << 8;
	case 0x7E:  // the screens a press steps through (ours): 7E 01 mask sets, 7E 00 asks
		if (length >= 3 && packet[1] == 2) {  // 7E 02 style: how a message shows
			return 0x7E02;
		}
		return length >= 4 && packet[1] == 1 ? 0x7E00 : -1;
	case 0x27:  // drink-water reminders: 27 00; 27 01 asks for records instead
		return length > 2 && packet[1] == 0 ? 0x2700 : -1;
	case 0x31:  // breathing reminders: 31 01; 31 00 asks for records instead
		return length > 2 && packet[1] == 1 ? 0x3100 : -1;
	case 0x0D:  // an alarm: one per slot, its time at bytes 3 and 4
		return length > 1 && packet[1] < ALARM_SLOTS && times_ok(packet, length, 3, 1) ? 0x0D00 | packet[1] : -1;
	case 0x1C:  // an alarm's label: one per slot
		return length > 1 && packet[1] < ALARM_SLOTS ? 0x1C00 | packet[1] : -1;
	case 0x1D:  // the weather now; the forecast parts aren't kept
		return length > 2 && packet[1] == 0 && packet[2] == 1 ? 0x1D00 : -1;
	case 0x2A:  // 2A 01 seconds sets the screen-on time; 2A 00 only asks
		return length > 2 && packet[1] == 1 ? 0x2A00 : -1;
	case 0x2C:  // 2C 1D 00 name: the watch's name; anything else asks
		return length > 3 && packet[1] == 0x1D && packet[2] == 0 ? 0x2C00 : -1;
	default:
		return -1;
	}
}

// A packet's length without the zeros at its end.
static int length_kept(const u8 *packet, int length)
{
	while (length > 1 && packet[length - 1] == 0) {
		--length;
	}
	return length;
}

// Reads the entry at `offset` of the newest record into `packet`, with zeros
// up to MAX_PACKET. Returns the length kept, 0 at the end.
static int read_entry(u32 offset, u8 *packet)
{
	if (!ring.newest || offset >= BODY_SIZE) {
		return 0;
	}
	u8 length;
	records_read(ring.newest, offset, &length, 1);
	if (length == END || length == 0 || length > MAX_PACKET || offset + 1 + length > BODY_SIZE) {
		return 0;
	}
	memset(packet, 0, MAX_PACKET);
	records_read(ring.newest, offset + 1, packet, length);
	return length;
}

static int write_entry(u32 record, u32 offset, const u8 *packet, int length)
{
	u8 entry[1 + MAX_PACKET];
	entry[0] = length;
	memcpy(entry + 1, packet, length);
	return records_write(record, offset, entry, 1 + length);
}

void settings_init(void)
{
	records_open(&ring);
}

void settings_replay(void (*apply)(const u8 *packet, int length))
{
	u8 packet[MAX_PACKET];
	replaying = 1;
	u32 offset = 0;
	int length;
	while ((length = read_entry(offset, packet)) > 0) {
		apply(packet, MAX_PACKET);
		offset += 1 + length;
	}
	replaying = 0;
}

void settings_remember(const u8 *packet, int length)
{
	int key = setting_key(packet, length);
	if (key < 0 || replaying) {
		return;
	}
	length = length_kept(packet, length);
	u8 kept[MAX_PACKET];
	u32 offset = 0;
	int kept_length;
	while ((kept_length = read_entry(offset, kept)) > 0) {
		if (setting_key(kept, MAX_PACKET) == key) {
			if (length_kept(kept, kept_length) == length && memcmp(kept, packet, length) == 0) {
				return;  // unchanged
			}
			break;
		}
		offset += 1 + kept_length;
	}

	// A new record: every other kept packet, then this one.
	u32 record = records_begin(&ring);
	if (!record) {
		return;
	}
	u32 written = 0;
	offset = 0;
	while ((kept_length = read_entry(offset, kept)) > 0) {
		offset += 1 + kept_length;
		kept_length = length_kept(kept, kept_length);  // an older version kept the zeros
		if (setting_key(kept, MAX_PACKET) == key) {
			continue;
		}
		if (!write_entry(record, written, kept, kept_length)) {
			return;
		}
		written += 1 + kept_length;
	}
	if (written + 1 + length > BODY_SIZE || !write_entry(record, written, packet, length)) {
		return;
	}
	records_commit(&ring, record);
}

int settings_find(u8 opcode, int slot, u8 packet[SETTINGS_MAX_PACKET])
{
	int key = opcode << 8 | ((opcode == 0x0D || opcode == 0x1C) ? slot : 0);
	u32 offset = 0;
	int length;
	while ((length = read_entry(offset, packet)) > 0) {
		if (setting_key(packet, MAX_PACKET) == key) {
			return MAX_PACKET;
		}
		offset += 1 + length;
	}
	return 0;
}

int settings_clear(void)
{
	return records_clear(&ring);
}
