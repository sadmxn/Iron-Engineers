// main.c
// For now: a hardware test for the buzzer and START button.
// Init everything, run, then clean up in reverse order.
#include "hal/buttons.h"
#include "hal/buzzer.h"
#include "hal/timing.h"
#include "shared_state.h"

#include <stdio.h>

#define TEST_LENGTH_MS 20000

int main(void)
{
    printf("Bench Press Analyzer: buzzer and button test\n");

    SharedState_init();
    if (!Buzzer_init()) {
        fprintf(stderr, "Buzzer init failed\n");
        return 1;
    }
    if (!Buttons_init()) {
        fprintf(stderr, "Buttons init failed\n");
        Buzzer_cleanup();
        return 1;
    }

    // Startup chirp: three short beeps
    for (int i = 0; i < 3; i++) {
        Buzzer_beepMs(80);
        Timing_sleepMs(120);
    }

    printf("Press the START button (test ends in %d s)...\n", TEST_LENGTH_MS / 1000);
    int presses = 0;
    int64_t end = Timing_getTimeMs() + TEST_LENGTH_MS;
    while (Timing_getTimeMs() < end) {
        if (Buttons_wasPressed(BUTTON_START)) {
            presses++;
            printf("START pressed (%d)\n", presses);
            Buzzer_beepMs(100);
        }
        Timing_sleepMs(5);
    }

    printf("Done: %d presses\n", presses);
    Buttons_cleanup();
    Buzzer_cleanup();
    SharedState_cleanup();
    return 0;
}
