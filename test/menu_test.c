// menu_test.c  (Aseem)
// Hardware test for the joystick menu on the OLED.
// Starts with the bar "racked" (BENCH READY) and a fake finished set, so the
// Last set screen has numbers in it. Use the joystick:
//   PRESS        open the menu
//   UP / DOWN    move the highlight
//   LEFT / RIGHT change a setting (hold to scroll)
//   PRESS on "Last set >" to see the set summary, PRESS again to go back
//   PRESS on "Exit" to close the menu
// Every settings change is printed here, to show it reached shared state.
// After 60 s a fake lift starts: an open menu must close by itself.
//
// Usage:  sudo ./menu_test        (Ctrl+C to stop)
#include "display.h"
#include "hal/adc.h"
#include "hal/i2c_bus.h"
#include "hal/timing.h"
#include "shared_state.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>

#define LIFT_STARTS_AT_MS 60000

static volatile sig_atomic_t s_stop = 0;
static void onSigint(int sig) { (void)sig; s_stop = 1; }

static void printSettings(const BenchSettings *st)
{
    printf("Settings: pin alarm %.1f s | vel loss %d %% | arch limit %.0f deg | tilt limit %.1f deg\n",
           st->pin_alarm_s, st->velocity_loss_pct, st->arch_limit_deg, st->tilt_limit_deg);
}

int main(void)
{
    signal(SIGINT, onSigint);
    setvbuf(stdout, NULL, _IONBF, 0);

    SharedState_init();
    if (!I2cBus_init(1)) {
        return 1;
    }
    Adc_init();
    if (!Display_init(true)) {
        Adc_cleanup();
        I2cBus_cleanup();
        return 1;
    }

    // Fake finished set so "Last set" has something to show
    SetSummary set = { .valid = true, .reps = 5, .best_mps = 0.62, .avg_mps = 0.55,
                       .slowest_mps = 0.41, .duration_s = 38 };
    SharedState_setLastSet(&set);
    SharedState_setRepCount(5);
    SharedState_setLastRepPeak(0.41);
    SharedState_setSessionMode(SESSION_IDLE);

    printf("Menu test. Press the joystick to open the menu. Ctrl+C to stop.\n");
    printf("A fake lift starts at 60 s (an open menu should close by itself).\n\n");

    BenchSettings last;
    SharedState_getSettings(&last);
    printSettings(&last);

    int64_t start = Timing_getTimeMs();
    bool liftStarted = false;
    while (!s_stop) {
        BenchSettings now;
        SharedState_getSettings(&now);
        if (memcmp(&now, &last, sizeof(now)) != 0) {
            printSettings(&now);
            last = now;
        }
        if (!liftStarted && Timing_getTimeMs() - start >= LIFT_STARTS_AT_MS) {
            liftStarted = true;
            SharedState_setRepCount(0);
            SharedState_setSessionMode(SESSION_ACTIVE);
            printf("\n[60 s] Fake lift started: screen should show LIFTING, menu closed.\n");
            printf("       Pressing the joystick now should do nothing. Ctrl+C to finish.\n");
        }
        Timing_sleepMs(50);
    }

    printf("\nShutting down...\n");
    Display_cleanup();
    Adc_cleanup();
    I2cBus_cleanup();
    SharedState_cleanup();
    return 0;
}
