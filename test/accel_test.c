// accel_test.c
// Standalone test for the ADXL335: prints raw counts, g, magnitude and tilt 10 times a second.
// Tracks min/max raw per axis. Slowly point each axis straight up and straight down,
// then press Ctrl-C to print a calibration you can paste into code.

#define _POSIX_C_SOURCE 200809L
#include "hal/adc.h"
#include "hal/accel.h"
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>

#define PRINT_PERIOD_MS 100

static volatile sig_atomic_t keepRunning = 1;

static void onSigint(int sig)
{
    (void)sig;
    keepRunning = 0;
}

static void sleepMs(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static void printCalibration(const int min[3], const int max[3])
{
    double offset[3];
    double countsPerG[3];

    for (int axis = 0; axis < 3; axis++) {
        if (max[axis] <= min[axis]) {
            printf("\nNot enough movement to calibrate. Point each axis up and down.\n");
            return;
        }
        offset[axis] = (max[axis] + min[axis]) / 2.0;
        countsPerG[axis] = (max[axis] - min[axis]) / 2.0;
    }

    printf("\nRaw min: %4d %4d %4d\n", min[0], min[1], min[2]);
    printf("Raw max: %4d %4d %4d\n", max[0], max[1], max[2]);
    printf("\nPaste this calibration into your code:\n\n");
    printf("AccelCalibration cal = {\n");
    printf("    .offset     = { %.1f, %.1f, %.1f },\n", offset[0], offset[1], offset[2]);
    printf("    .countsPerG = { %.1f, %.1f, %.1f },\n", countsPerG[0], countsPerG[1], countsPerG[2]);
    printf("};\n");
    printf("\nCounts per g should be roughly 380-440 on every axis.\n");
    printf("If one axis is far off, you didn't get it fully vertical both ways.\n");
}

int main(void)
{
    signal(SIGINT, onSigint);

    Adc_init();
    Accel_init();

    int min[3] = { INT_MAX, INT_MAX, INT_MAX };
    int max[3] = { INT_MIN, INT_MIN, INT_MIN };

    printf("Reading ADXL335. Ctrl-C to stop and print calibration.\n");
    printf("Flat and still: X, Y near 2048, Z near 2450, |g| near 1.00\n\n");

    while (keepRunning) {
        AccelRaw raw;
        AccelG g;
        double pitch, roll;

        Accel_readRaw(&raw);
        Accel_rawToG(&raw, &g);
        Accel_getTilt(&g, &pitch, &roll);

        int values[3] = { raw.x, raw.y, raw.z };
        for (int axis = 0; axis < 3; axis++) {
            if (values[axis] < min[axis]) min[axis] = values[axis];
            if (values[axis] > max[axis]) max[axis] = values[axis];
        }

        printf("raw %4d %4d %4d | g %+5.2f %+5.2f %+5.2f | |g| %4.2f | pitch %+6.1f roll %+6.1f\n",
               raw.x, raw.y, raw.z, g.x, g.y, g.z, Accel_magnitude(&g), pitch, roll);
        fflush(stdout);

        sleepMs(PRINT_PERIOD_MS);
    }

    printCalibration(min, max);

    Accel_cleanup();
    Adc_cleanup();
    return 0;
}