// Phone notifications (opcode 0x12), put back together from their packets
// and kept in flash (records.h), so they survive a restart. As the stock
// firmware, the newest 15 can be read again.
//
// The app sends a header, `12 id 01 00 type`, then the UTF-8 text in
// packets `12 id seq text...`, seq counting from 4; the last one has
// seq == id. See WatchCommands.notification() in the app. The text goes
// into its record as it comes; a message cut short is never committed.
#pragma once

#include "tl_common.h"

#define MESSAGE_MAX_TEXT      147  // as the stock firmware: longer ones are cut
#define MESSAGES_KEPT         15
#define MESSAGES_FIRST_SECTOR 0x7A000
#define MESSAGES_SECTORS      2

typedef struct {
	u8 type;                          // the app's NotificationType code
	u8 length;
	u32 time;                         // when it came, local seconds; 0 if the clock wasn't set
	char text[MESSAGE_MAX_TEXT + 1];  // printable ASCII, accents dropped
} message_t;

void messages_init(void);

void messages_receive(const u8 *packet, int length);

// Returns 1 once for each message that has come in complete.
int messages_take_new(void);

// How many can be read again, up to MESSAGES_KEPT.
int messages_count(void);

// Message `index` counted back from the newest (0), read into a buffer that
// the next call reuses; NULL if there is none.
const message_t *messages_get(int index);

// Forgets them all (the app's "clear data").
int messages_clear(void);

// A short name for a message type, e.g. "SMS".
const char *messages_type_name(u8 type);
