// joystick.h  (Aseem)
// Analog thumb joystick for the menu:
//   X  -> MCP3208 CH3     Y -> MCP3208 CH4     (read with Shawn's Adc_readChannel)
//   SW -> GPIO26 (header pin 37), pressed = shorted to GND (internal pull-up)
// Module powered from 3.3 V so the ADC reads 0..4095 with ~2048 at rest.
//
// Call Adc_init() before Joystick_init(). Not thread safe: poll it from ONE
// thread (the display thread does this).
#ifndef HAL_JOYSTICK_H
#define HAL_JOYSTICK_H

#include <stdbool.h>

// If "up" on your joystick shows as DOWN (or left/right are swapped) in
// joystick_test, flip these and rebuild.
#define JOYSTICK_SWAP_XY  0
#define JOYSTICK_INVERT_X 0
#define JOYSTICK_INVERT_Y 0

typedef enum {
    JOY_NONE = 0,
    JOY_UP,
    JOY_DOWN,
    JOY_LEFT,
    JOY_RIGHT,
    JOY_PRESS
} JoystickEvent;

bool Joystick_init(void);       // false if the button GPIO can't be opened
void Joystick_cleanup(void);

// Call every ~20-50 ms. Returns one event per push; holding a direction
// repeats it (after 0.5 s, then every 0.15 s) so values can be scrolled.
JoystickEvent Joystick_getEvent(void);

// Raw readings (after swap/invert), for joystick_test.
void Joystick_readRaw(int *x, int *y, bool *pressed);

const char *Joystick_eventName(JoystickEvent e);

#endif
