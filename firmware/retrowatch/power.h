// Sleep between Bluetooth events, as the stock firmware does: when nothing
// is going on, the SDK suspends the chip between connection (or advertising)
// events. The button, the touch key and the charger wake it, and so does
// the next accelerometer read.
//
// It never sleeps:
//   - for the first two minutes after it starts: a restart (the 10 s hold)
//     always gives a window that behaves as RetroWatch 15 did, to connect
//     and start an update in, whatever sleep does to the link;
//   - unless this image was already kept when it started: an image on trial
//     runs awake, as RetroWatch 15 did, until the app has kept it and the
//     watch has restarted;
//   - while an update is being prepared or taken (the update gate is open or
//     preparing, which lasts until the restart), or the gate opened by
//     itself for a rescue;
//   - while the maintenance channel streams flash or a restart is pending;
//   - while the screen is lit, the motor runs, or an input is still settling
//     (the button held down included, so holds are timed).
#pragma once

#include "restore.h"
#include "tl_common.h"

void power_init(const restore_report_t *report);

// Call on every main-loop pass, after everything else.
void power_poll(void);

// 1 if this image sleeps when nothing is going on (it was kept when it
// started). For the info screen.
int power_sleeps_when_idle(void);

// Switched off, from the power screen or a flat battery: Bluetooth off, so
// the phone sees it gone, and the chip asleep, waking every 2 s (inside the
// watchdog's 3 s) and for the button or the charger, until
// power_switch_on(). Nothing restarts, so the clock keeps going. The
// screens switch the display and the motor off (screens.h).
void power_switch_off(void);
void power_switch_on(void);
int power_is_off(void);
