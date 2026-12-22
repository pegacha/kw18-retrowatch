// Host tests for messages.c: messages put together from the app's packets,
// kept in a simulated flash across a restart, newest first, and a message
// cut short never kept.

#include <stdio.h>

#include "flash_sim.h"
#include "messages.h"

static int failures;

static void check(int ok, const char *what)
{
	if (!ok) {
		printf("FAIL: %s\n", what);
		++failures;
	}
}

int wall_clock_is_set(void)
{
	return 1;
}

u32 wall_clock_seconds(void)
{
	return 1234567;
}

// As the app sends one: a header, then 17 bytes of text a packet, sequence
// numbers from 4; the last packet's sequence is the id. `stop_after` packets
// of text, or all of them if it's -1.
static void send_message(u8 type, const char *text, int stop_after)
{
	int length = strlen(text);
	int packets = (length + 16) / 17;
	if (packets == 0) {
		packets = 1;
	}
	u8 id = 3 + packets;
	u8 header[5] = {0x12, id, 1, 0, type};
	messages_receive(header, sizeof header);
	for (int i = 0; i < packets && (stop_after < 0 || i < stop_after); ++i) {
		u8 packet[20] = {0x12, id, 4 + i};
		int part = length - i * 17 < 17 ? length - i * 17 : 17;
		memcpy(packet + 3, text + i * 17, part);
		messages_receive(packet, 20);
	}
}

// The text of the message messages_get returned last, read back a character at a time.
static const char *text_of(const message_t *message)
{
	static char text[MESSAGE_MAX_TEXT + 1];
	int i = 0;
	while (message && i < MESSAGE_MAX_TEXT && messages_char(i)) {
		text[i] = messages_char(i);
		++i;
	}
	text[i] = 0;
	return text;
}

static void test_kept_across_restart(void)
{
	flash_sim_erase_all();
	messages_init();
	send_message(2, "Hello there, this is a longer message over three packets.", -1);
	check(messages_take_new(), "a complete message is new");
	check(!messages_take_new(), "only once");
	const message_t *message = messages_get(0);
	check(message && message->type == 2 && message->time == 1234567, "it has its type and time");
	check(message && strcmp(text_of(message), "Hello there, this is a longer message over three packets.") == 0,
	      "its text is whole");

	messages_init();  // a restart
	check(messages_count() == 1, "it's still there after a restart");
	message = messages_get(0);
	check(message && strcmp(text_of(message), "Hello there, this is a longer message over three packets.") == 0,
	      "with its text");
}

static void test_newest_first(void)
{
	flash_sim_erase_all();
	messages_init();
	char text[20];
	for (int i = 0; i < 40; ++i) {
		snprintf(text, sizeof text, "Message %d", i);
		send_message(2, text, -1);
	}
	check(messages_count() == MESSAGES_KEPT, "the newest 15 can be read");
	const message_t *message = messages_get(0);
	check(message && strcmp(text_of(message), "Message 39") == 0, "the newest comes first");
	message = messages_get(14);
	check(message && strcmp(text_of(message), "Message 25") == 0, "the 15th newest comes last");
	check(messages_get(15) == NULL, "no 16th");
	messages_init();
	check(messages_count() == MESSAGES_KEPT, "the 15 are still there after a restart");
}

static void test_cut_short(void)
{
	flash_sim_erase_all();
	messages_init();
	send_message(2, "Kept", -1);
	messages_take_new();
	send_message(2, "This one stops after its first packet of text", 1);
	check(!messages_take_new(), "a message cut short isn't new");
	send_message(8, "Next", -1);
	check(messages_take_new(), "the next message comes in after one cut short");
	messages_init();
	check(messages_count() == 2, "the one cut short isn't kept");
	const message_t *message = messages_get(0);
	check(message && message->type == 8 && strcmp(text_of(message), "Next") == 0, "the next one is");
}

// Showing a message while the next ones come in: their records take the
// sector of the oldest.
static void test_read_while_more_come(void)
{
	flash_sim_erase_all();
	messages_init();
	char text[20];
	for (int i = 0; i < 100; ++i) {
		snprintf(text, sizeof text, "Message %d", i);
		send_message(2, text, -1);
		int last = messages_count() - 1;
		const message_t *message = messages_get(last);
		snprintf(text, sizeof text, "Message %d", i - last);
		check(message && strcmp(text_of(message), text) == 0, "the oldest counted can be read");
		send_message(8, "Only the first packet of two", 1);
		message = messages_get(messages_count() - 1);
		check(message && strncmp(text_of(message), "Message ", 8) == 0, "also while another comes in");
	}
}

static void test_accents(void)
{
	flash_sim_erase_all();
	messages_init();
	send_message(2, "Caf\xC3\xA9 \xE2\x82\xAC", -1);
	const message_t *message = messages_get(0);
	check(message && strcmp(text_of(message), "Cafe ?") == 0, "accents dropped, other characters shown as ?");
}

static void test_clear(void)
{
	flash_sim_erase_all();
	messages_init();
	send_message(2, "Gone soon", -1);
	check(messages_clear(), "messages clear");
	messages_init();
	check(messages_count() == 0 && messages_get(0) == NULL, "none after clearing");
}

int main(void)
{
	test_kept_across_restart();
	test_newest_first();
	test_read_while_more_come();
	test_cut_short();
	test_accents();
	test_clear();
	if (failures) {
		printf("test_messages: %d failures\n", failures);
		return 1;
	}
	printf("test_messages: all passed\n");
	return 0;
}
