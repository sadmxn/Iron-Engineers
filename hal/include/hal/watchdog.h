// watchdog.h  (Aseem)
// Direct access to the hardware watchdog (/dev/watchdog). Used only by
// test/watchdog_test to prove the board really resets. bench_analyzer does
// NOT open it: systemd holds it (RuntimeWatchdogSec, deploy/README.md).
//
// BeagleY-AI: "K3 RTI Watchdog" (rti_wdt), 60 s timeout, nowayout = 1. Once
// opened it can never be stopped, so after the program closes it or exits
// the board resets within the timeout unless something opens and pets it
// again. Only one program can hold it at a time.
#ifndef HAL_WATCHDOG_H
#define HAL_WATCHDOG_H

#include <stdbool.h>

#define WATCHDOG_DEVICE "/dev/watchdog"

// Opens the watchdog (this starts it). wantTimeoutS > 0 asks the driver for
// that timeout; drivers that can't change it keep their own. Returns false
// (and prints why) if there is no watchdog or it is already in use.
bool Watchdog_init(const char *device, int wantTimeoutS);

void Watchdog_pet(void);              // "I'm alive": resets the countdown
int  Watchdog_getTimeoutS(void);      // seconds without a pet before reset (-1 if unknown)
bool Watchdog_isOpen(void);

// Closes it with the magic 'V'. Stops the watchdog only on drivers that allow
// it (not the K3 RTI: there the board still resets after the timeout).
void Watchdog_cleanup(void);

#endif
