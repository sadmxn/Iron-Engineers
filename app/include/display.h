// display.h  (Aseem)
// Live OLED screen. A background thread reads SharedState 5 times a second
// and redraws, so other modules never touch the OLED; they just update
// shared state and the screen follows.
//
// Screens (chosen from BenchState.session_mode):
//   IDLE      : "BENCH READY", unrack hint, last set's rep count
//   ACTIVE    : big rep count, live + last-rep velocity, arch, tilt, warnings
//   PIN_ALARM : flashing "PINNED!" screen
//   DONE      : "SET DONE - SAVED" with the set's reps and last velocity
//
// Joystick menu (useJoystick = true): pressing the joystick while the bar is
// racked (IDLE or DONE) opens the menu. It closes on "Exit", after 30 s with
// no input, or by itself the moment a lift starts, so the live screen and the
// pin alarm are never hidden during a set.
//
// Call SharedState_init() and I2cBus_init(1) first; also Adc_init() if
// useJoystick is true.
#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

bool Display_init(bool useJoystick);  // starts the OLED and the display thread
void Display_cleanup(void);   // stops the thread, blanks the OLED

// Goes up by one every pass of the display thread (about 30 times a second).
// main.c watches it: if it stops changing, the thread is stuck.
uint32_t Display_getLoopCount(void);

#endif
