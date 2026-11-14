// ui_test.c  (Aseem)
// Hardware test for the display module (OLED). Plays a scripted ~40 s fake
// set through shared state, so every screen can be checked by eye. The
// terminal says what you should be seeing at each step.
// (Buzzer feedback is Carter's; this test does not use the buzzer.)
//
// Usage:  sudo ./ui_test          (Ctrl+C stops early)
#include "display.h"
#include "hal/i2c_bus.h"
#include "hal/timing.h"
#include "shared_state.h"

#include <signal.h>
#include <stdio.h>

static volatile sig_atomic_t s_stop = 0;
static void onSigint(int sig) { (void)sig; s_stop = 1; }

static int64_t s_t0;

// Wait until `sec` seconds after the start. False if Ctrl+C was pressed.
static bool at(double sec)
{
    int64_t target = s_t0 + (int64_t)(sec * 1000.0);
    while (!s_stop && Timing_getTimeMs() < target) {
        Timing_sleepMs(10);
    }
    if (!s_stop) {
        printf("[%4.1f s] ", sec);
    }
    return !s_stop;
}

static void expect(const char *whatYouSee)
{
    printf("   (screen: %s)\n", whatYouSee);
}

static void rep(int n, double peak)
{
    SharedState_setRepCount(n);
    SharedState_setLastRepPeak(peak);
    SharedState_setMotion(peak, 1.2);
    printf("Rep %d at %.2f m/s", n, peak);
}

static void runScript(void)
{
    s_t0 = Timing_getTimeMs();

    if (!at(0)) return;
    SharedState_setSessionMode(SESSION_IDLE);
    printf("Screen: BENCH READY / big READY\n");

    if (!at(3)) return;
    SharedState_setVision(ZONE_MIDDLE, 20.0);
    SharedState_setMarkersVisible(true);
    SharedState_setMotion(0.0, 1.2);
    SharedState_setSessionMode(SESSION_ACTIVE);
    printf("Unracked. Screen: LIFTING, Form OK, REPS 0\n");

    const double peaks[] = { 0.62, 0.60, 0.58, 0.55 };
    for (int i = 0; i < 4; i++) {
        if (!at(5 + 2 * i)) return;
        rep(i + 1, peaks[i]);
        expect("big REPS goes up, Vel/Last update");
    }

    if (!at(13)) return;
    rep(5, 0.41);
    SharedState_setWarnings(false, false, true);
    expect("line 2 shows ! SLOW (highlighted)");

    if (!at(16)) return;
    SharedState_setVision(ZONE_MIDDLE, 34.0);
    SharedState_setWarnings(false, true, false);
    printf("Arch 34 deg");
    expect("line 2 shows ! ARCH, Arch 34.0 deg");

    if (!at(19)) return;
    SharedState_setVision(ZONE_MIDDLE, 22.0);
    SharedState_setMotion(0.3, 6.5);
    SharedState_setWarnings(true, false, false);
    printf("Tilt 6.5 deg");
    expect("line 2 shows ! TILT, Tilt 6.5 deg");

    if (!at(22)) return;
    SharedState_setWarnings(false, false, false);
    SharedState_setMotion(0.0, 1.0);
    SharedState_setMarkersVisible(false);
    printf("Markers lost. Screen: Form OK, Arch -- no markers\n");

    if (!at(25)) return;
    SharedState_setMarkersVisible(true);
    SharedState_setVision(ZONE_CHEST, 21.0);
    printf("Bar resting on chest, not moving... (alarm in 3 s)\n");

    if (!at(28)) return;
    SharedState_setSessionMode(SESSION_PIN_ALARM);
    printf("PIN ALARM");
    expect("whole screen flashes, big PINNED!");

    if (!at(33)) return;
    SharedState_setVision(ZONE_MIDDLE, 21.0);
    SharedState_setSessionMode(SESSION_ACTIVE);
    printf("Bar lifted off chest: flashing stops, back to LIFTING\n");

    if (!at(35)) return;
    SharedState_setVision(ZONE_RACK, 21.0);
    SharedState_setSessionMode(SESSION_DONE);
    printf("Racked");
    expect("SET DONE - SAVED, big REPS 5");

    if (!at(39)) return;
    SharedState_setSessionMode(SESSION_IDLE);
    printf("Back to BENCH READY, Last set: 5 reps\n");

    if (!at(42)) return;
    printf("Test complete.\n");
}

int main(void)
{
    signal(SIGINT, onSigint);
    setvbuf(stdout, NULL, _IONBF, 0);   // print immediately

    SharedState_init();
    if (!I2cBus_init(I2C_BUS_DEFAULT_PATH)) {
        return 1;
    }
    if (!Display_init()) {
        I2cBus_cleanup();
        return 1;
    }
    printf("Display test: about 42 s. Watch the OLED. Ctrl+C to stop.\n\n");
    runScript();

    printf("\nShutting down...\n");
    Display_cleanup();
    I2cBus_cleanup();
    SharedState_cleanup();
    return 0;
}
