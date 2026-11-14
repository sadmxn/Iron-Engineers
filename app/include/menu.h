// menu.h  (Aseem)
// Joystick menu drawn on the OLED. Only the display thread calls these.
//
//   MENU
//   U/D select L/R change
//   Pin alarm     3.0 s      <- LEFT/RIGHT changes the value (saved live
//   Vel loss       20 %         to shared state settings)
//   Arch limit     30 deg
//   Tilt limit    5.0 deg
//   Last set  >              <- PRESS: reps, best/avg/slowest velocity, time
//   Exit                     <- PRESS: back to the live screen
#ifndef MENU_H
#define MENU_H

#include "hal/joystick.h"
#include <stdbool.h>

void Menu_open(void);
void Menu_close(void);
bool Menu_isOpen(void);
void Menu_handle(JoystickEvent ev);
void Menu_draw(void);     // draws into the OLED framebuffer; caller flushes

#endif
