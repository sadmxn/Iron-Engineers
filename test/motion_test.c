// motion_test.c
// Runs the motion thread on its own and prints live velocity, tilt and movement peaks
// 5 times a second. Optionally logs every sample to a CSV.
//
//   sudo ./motion_test                 live readout only
//   sudo ./motion_test still.csv       also log to still.csv
//
// Ctrl-C to stop.

#define _POSIX_C_SOURCE 200809L
#include "hal/adc.h"
#include "hal/accel.h"
#include "hal/timing.h"
#include "motion.h"
#include "shared_state.h"

#include <signal.h>
#include <stdio.h>

static volatile sig_atomic_t keepRunning = 1;

static void onSigint(int sig)
{
    (void)sig;
    keepRunning = 0;
}

int main(int argc, char *argv[])
{
    signal(SIGINT, onSigint);

    Adc_init();
    Accel_init();
    SharedState_init();
    Motion_init();

    if (argc > 1) {
        if (!Motion_startLog(argv[1])) {
            return 1;
        }
        printf("Logging every sample to %s\n", argv[1]);
    }
    printf("Hold the sensor still for a second so it learns which way is down.\n");
    printf("Ctrl-C to stop.\n\n");

    int lastMovementCount = 0;
    while (keepRunning) {
        MotionStatus s;
        BenchState shared;
        Motion_getStatus(&s);
        SharedState_get(&shared);

        printf("%s  vel %+5.2f m/s  acc %+6.2f m/s2  tilt %+5.1f deg  | shared vel %+5.2f  | samples %llu  overruns %d\n",
               s.isStill ? "STILL " : "MOVING", s.velocity_mps, s.accelUp_mps2, s.tilt_deg,
               shared.velocity_mps, (unsigned long long)s.sampleCount, s.overruns);

        if (s.movementCount != lastMovementCount) {
            lastMovementCount = s.movementCount;
            printf("  >> movement %d: peak up %.2f m/s, peak down %.2f m/s\n",
                   s.movementCount, s.lastPeakUp_mps, s.lastPeakDown_mps);
        }
        fflush(stdout);
        Timing_sleepMs(200);
    }

    printf("\nStopping.\n");
    Motion_cleanup();
    SharedState_cleanup();
    Accel_cleanup();
    Adc_cleanup();
    return 0;
}