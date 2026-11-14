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
// Call I2cBus_init() and SharedState_init() first.
// (The joystick menu will be added here next.)
#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>

bool Display_init(void);      // starts the OLED and the redraw thread
void Display_cleanup(void);   // stops the thread, blanks the OLED

#endif
