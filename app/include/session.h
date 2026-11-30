// Runs the set's state machine (unrack, rep count and pin alarm & auto-standby)
// in its own separate thread and main.c must initialize the shared state, the I2C bus
// the ToF, the buzzer and the buttons before Session_init 

#ifndef SESSION_H
#define SESSION_H

#include <stdbool.h>
#include <stdint.h>

// initializes the thread will return false if it can't flags will communicate
// whatever hardware is missing so the session will skip that component
bool Session_init(bool haveTof, bool haveBuzzer, bool haveButtons);

// will stop the thread and wait for it to end
void Session_cleanup(void);

// acts as the watchdog heartbeat and goes up one for every pass of the loop 
uint32_t Session_getLoopCount(void);


#endif