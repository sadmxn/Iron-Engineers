// watchdog_test.c  (Aseem)
// Proves the hardware watchdog really resets the board:
//
//   sudo ./watchdog_test
//
// pets /dev/watchdog for 5 s, then stops (a pretend hang) and counts the
// seconds until the board resets (about 30-60 s on the BeagleY-AI).
//
// Only works while nothing else holds the watchdog, i.e. BEFORE systemd's
// RuntimeWatchdogSec is turned on by deploy/install.sh. After that it prints
// "already in use", which is expected.
#define _POSIX_C_SOURCE 200809L
#include "hal/timing.h"
#include "hal/watchdog.h"

#include <stdio.h>

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);

    if (!Watchdog_init(WATCHDOG_DEVICE, 0)) {
        return 1;
    }

    for (int i = 1; i <= 5; i++) {
        Timing_sleepMs(1000);
        Watchdog_pet();
        printf("pet %d/5\n", i);
    }

    printf("Not petting any more: the board should reset within about %d s.\n",
           Watchdog_getTimeoutS());
    printf("(ssh will freeze when it does; reconnect after a minute.)\n");
    for (int s = 1; ; s++) {
        Timing_sleepMs(1000);
        printf("no pet for %d s\n", s);
    }
}
