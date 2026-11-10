// buttons.h
// Start / end / calibrate push buttons, wired GPIO -> button -> GND,
// using the internal pull-up (pressed = low).
#ifndef HAL_BUTTONS_H
#define HAL_BUTTONS_H

#include <stdbool.h>

typedef enum {
    BUTTON_START = 0,
    BUTTON_END,
    BUTTON_CALIBRATE,
    BUTTON_COUNT
} ButtonId;

bool Buttons_init(void);
bool Buttons_isPressed(ButtonId id);   // current (debounced) state
bool Buttons_wasPressed(ButtonId id);  // true once per press; call it in a loop
void Buttons_cleanup(void);

#endif
