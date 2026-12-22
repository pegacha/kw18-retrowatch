// What the watch shows, and what the button and touch key do.
//
// Screens, in the order a button press steps through them. A 3 s hold, or
// the touch key, is each screen's action:
//   clock     the face (face.h): time, date, steps, weather, link, battery;
//   activity  today's steps, distance, kcal and the step goal (profile.h);
//   sleep     last night: total, deep, light (history.h);
//   heart     the last heart rate; a hold measures it (heart.h);
//   message   how many messages are kept and which app the newest is from, or
//             its text (enum message_style); a hold opens the
//             reader (a press turns the page, then goes to the next older
//             message; a hold closes it). On a call, a hold rejects it.
//             It comes up by itself with each message, and stays on the
//             button for 15 s after it;
//   music     the phone's music: a hold plays or pauses, and opens a menu
//             for the next and previous track (a press moves, a hold does it);
//   find      find the phone: a hold rings it, a hold again stops it;
//   stopwatch a hold starts, stops, then resets it (stopwatch.h);
//   power     a hold opens a menu, switch off or restart: a press moves,
//             a hold does it. Switched off (power.h), a 3 s hold or the
//             charger switches it on again;
//   info      version, restore state, update gate, link, inputs, battery
//             and the step sensor.
//
// Once dark, every screen gives way to the face, so a press shows the time;
// only a message that has just come, a running stopwatch and a phone being
// rung stay.
//
// Any input lights the screen for 10 s, or as the app sets it; being put on the charger first shows
// a lightning bolt over the whole screen for 3 s. Battery low is said once
// at 10 %; a minute at 0 % switches the watch off. The day's step goal is
// celebrated once. The app's camera screen (opcode 0x07) takes over until
// closed: a press takes a photo. Holding the button 10 s goes back to the
// previous firmware, or restarts the watch.
#pragma once

#include "restore.h"
#include "schedule.h"
#include "tl_common.h"

void screens_init(restore_report_t *report);

// Call on every main-loop pass.
void screens_poll(void);

// 1 while the screen is lit or "find my watch" shows.
int screens_awake(void);

// An alarm rings: its screen and buzzing until an input stops it or the
// buzzing ends (schedule.h).
void screens_alarm(int slot);

// A reminder from the schedule (move, water, breathing): a buzz and its
// screen for 6 s. The move reminder only while the screen is off.
void screens_reminder(enum schedule_event what);

// The disconnect alert: a buzz and "PHONE LOST" for 6 s, outside do not
// disturb.
void screens_phone_lost(void);

// How long an input lights the screen: 5 to 30 s (10 until the app says).
void screens_set_lit_seconds(int seconds);

// Raise to wake: lights the screen, on the face unless a message has just
// come or the stopwatch is up.
void screens_wake(void);

// The app opens (1) or closes (0) its camera screen (opcode 0x07).
void screens_camera(int open);

// Which screens a press steps through (our opcode 0x7E): bit n for screen n
// in the order above, from the face (0) to info (9). The face is always on;
// a message still shows itself when it comes, whatever the bits say.
void screens_set_shown(u16 mask);
u16 screens_shown_mask(void);

// What the message screen shows of the newest message (our opcode 0x7E).
enum message_style {
	MESSAGE_APP_ONLY,  // which app sent it; the text only after a hold
	MESSAGE_CUT,       // as much text as fits, then "..."
	MESSAGE_SCROLL,    // the text a line at a time, lit until its end
	MESSAGE_STYLES,
};

void screens_set_message_style(int style);
int screens_message_style(void);

// Runs the display's whole set-up again, then redraws: a test for a blank
// screen (command 71 01).
void screens_set_up_display_again(void);

// The app's "find my watch" (opcode 0x04): a full-screen sign and the
// motor's "find" pattern, until any input.
void screens_find_watch(int on);

// The app's hour format (opcode 0x15).
void screens_set_twelve_hour(int on);

// The face's colours (our opcode 0x70): 1 if the face has colour `index`.
// Only the built-in face takes them; a face the app sent has its own.
int screens_face_has_colour(int index);
void screens_set_face_colour(int index, u32 rgb);

// A face the app sent is drawn now (face_store.h): the clock screen comes up
// to show it. Or the built-in one again.
void screens_show_new_face(void);
void screens_use_builtin_face(void);
