// buzzer.h
// Active buzzer driven through a 2N2222 from GPIO5 (header pin 29).
#ifndef HAL_BUZZER_H
#define HAL_BUZZER_H

#include <stdbool.h>

bool Buzzer_init(void);          // false if the GPIO line can't be opened
void Buzzer_on(void);
void Buzzer_off(void);
void Buzzer_beepMs(int ms);      // blocking: on, wait, off
void Buzzer_cleanup(void);       // turns the buzzer off and releases the line

#endif
