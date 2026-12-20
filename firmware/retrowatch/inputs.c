// The watch's inputs. See inputs.h.

#include "inputs.h"

#include "board.h"

#define SAMPLE_US        10000
#define STABLE_SAMPLES   3      // 30 ms without change counts as a change

typedef struct {
	u8 level;      // debounced: 1 = active
	u8 raw;
	u8 same_count;
} debounced_t;

static debounced_t button;
static debounced_t touch;
static debounced_t charger;

static u32 last_sample;
static u32 pressed_at;
static int hold_sent;
static int restart_sent;

// Returns 1 when the debounced level changed.
static int debounce(debounced_t *input, int active)
{
	if (active != input->raw) {
		input->raw = active;
		input->same_count = 0;
		return 0;
	}
	if (input->same_count < STABLE_SAMPLES) {
		++input->same_count;
		if (input->same_count == STABLE_SAMPLES && input->level != active) {
			input->level = active;
			return 1;
		}
	}
	return 0;
}

void inputs_init(void)
{
	// The button pin is also SWS: it's only read, so its function stays.
	gpio_set_func(PIN_TOUCH, AS_GPIO);
	gpio_set_output_en(PIN_TOUCH, 0);
	gpio_set_input_en(PIN_TOUCH, 1);
	gpio_set_func(PIN_CHARGER, AS_GPIO);
	gpio_set_output_en(PIN_CHARGER, 0);
	gpio_set_input_en(PIN_CHARGER, 1);

	button.level = button.raw = !gpio_read(PIN_BUTTON);
	touch.level = touch.raw = gpio_read(PIN_TOUCH) ? 1 : 0;
	charger.level = charger.raw = gpio_read(PIN_CHARGER) ? 1 : 0;
	last_sample = clock_time();
	pressed_at = last_sample;
}

enum input_event inputs_poll(void)
{
	if (!clock_time_exceed(last_sample, SAMPLE_US)) {
		return INPUT_NONE;
	}
	last_sample = clock_time();

	if (debounce(&button, !gpio_read(PIN_BUTTON))) {
		if (button.level) {
			pressed_at = clock_time();
			hold_sent = 0;
			restart_sent = 0;
		} else if (!hold_sent) {
			return INPUT_PRESS;
		}
	}
	// Holds act while the button is still down, as soon as they're reached.
	if (button.level && !hold_sent && clock_time_exceed(pressed_at, INPUT_HOLD_MS * 1000)) {
		hold_sent = 1;
		return INPUT_HOLD;
	}
	if (button.level && !restart_sent && clock_time_exceed(pressed_at, INPUT_RESTART_MS * 1000)) {
		restart_sent = 1;
		return INPUT_RESTART_HOLD;
	}
	if (debounce(&touch, gpio_read(PIN_TOUCH) ? 1 : 0) && touch.level) {
		return INPUT_TOUCH;
	}
	if (debounce(&charger, gpio_read(PIN_CHARGER) ? 1 : 0)) {
		return INPUT_CHARGER;
	}
	return INPUT_NONE;
}

static int unsettled(const debounced_t *input)
{
	return input->raw != input->level || input->same_count < STABLE_SAMPLES;
}

int inputs_settling(void)
{
	return button.level || unsettled(&button) || unsettled(&touch) || unsettled(&charger);
}

int inputs_button_down(void)
{
	return button.level;
}

int inputs_touched(void)
{
	return touch.level;
}

int inputs_charging(void)
{
	return charger.level;
}
