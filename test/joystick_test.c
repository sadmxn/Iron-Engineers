// joystick_test.c  (Aseem)
// Checks the joystick wiring and which way is "up".
// Prints the raw X/Y readings (0..4095, ~2048 at rest) and button state 4 times
// a second, and every event (UP/DOWN/LEFT/RIGHT/PRESS) the moment it happens.
//
// Usage:  sudo ./joystick_test        (Ctrl+C to stop)
#include "hal/adc.h"
#include "hal/joystick.h"
#include "hal/timing.h"

#include <signal.h>
#include <stdio.h>

static volatile sig_atomic_t s_stop = 0;
static void onSigint(int sig) { (void)sig; s_stop = 1; }

int main(void)
{
    signal(SIGINT, onSigint);
    setvbuf(stdout, NULL, _IONBF, 0);

    Adc_init();                 // Shawn's driver: exits if /dev/spidev0.0 is missing
    if (!Joystick_init()) {
        Adc_cleanup();
        return 1;
    }
    printf("Joystick test. Push each way and press it. Ctrl+C to stop.\n");
    printf("At rest X and Y should both be roughly 1800-2300.\n\n");

    int64_t nextPrint = 0;
    while (!s_stop) {
        JoystickEvent ev = Joystick_getEvent();
        if (ev != JOY_NONE) {
            printf("   --> %s\n", Joystick_eventName(ev));
        }
        int64_t now = Timing_getTimeMs();
        if (now >= nextPrint) {
            int x, y;
            bool pressed;
            Joystick_readRaw(&x, &y, &pressed);
            printf("X=%4d  Y=%4d  button=%s\n", x, y, pressed ? "PRESSED" : "up");
            nextPrint = now + 250;
        }
        Timing_sleepMs(20);
    }

    printf("\nDone.\n");
    Joystick_cleanup();
    Adc_cleanup();
    return 0;
}
