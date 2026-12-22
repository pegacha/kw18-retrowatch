// The button, the touch key and the charger contact (pins in board.h),
// sampled and debounced every 10 ms.
#pragma once

#include "tl_common.h"

enum input_event {
	INPUT_NONE = 0,
	INPUT_PRESS,         // button released within INPUT_HOLD_MS
	INPUT_HOLD,          // button still down after INPUT_HOLD_MS; its release isn't a press
	INPUT_RESTART_HOLD,  // button still down after INPUT_RESTART_MS
	INPUT_TOUCH,         // the touch key was touched
	INPUT_CHARGER,       // put on or taken off the charger
};

#define INPUT_HOLD_MS     3000
#define INPUT_RESTART_MS  10000

void inputs_init(void);

// Returns at most one event per call.
enum input_event inputs_poll(void);

int inputs_button_down(void);
int inputs_touched(void);
int inputs_charging(void);

// 1 while an input is changing (debouncing needs samples 10 ms apart) or the
// button is held (its holds are timed).
int inputs_settling(void);
