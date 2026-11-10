// accel_calibrate.c
// Guided 6-position calibration for the ADXL335.
// For each position, hold the sensor still and press Enter. It averages 2 s of readings
// and rejects the position if the sensor moved. Prints a calibration block at the end.

#define _POSIX_C_SOURCE 200809L
#include "hal/adc.h"
#include "hal/accel.h"
#include <math.h>
#include <stdio.h>
#include <time.h>

#define SAMPLES          200
#define SAMPLE_PERIOD_MS 10
#define MAX_STDDEV       8.0   // counts; above this the sensor was moving

typedef struct {
    const char *instruction;
    int axis;      // 0 = X, 1 = Y, 2 = Z
    int sign;      // +1 = axis pointing up, -1 = pointing down
} Position;

static const Position POSITIONS[] = {
    { "Lay it FLAT, chip facing UP (Z up)",                     2, +1 },
    { "Flip it UPSIDE DOWN, chip facing the table (Z down)",    2, -1 },
    { "Stand it on edge with the X arrow pointing UP",          0, +1 },
    { "Stand it on edge with the X arrow pointing DOWN",        0, -1 },
    { "Stand it on edge with the Y arrow pointing UP",          1, +1 },
    { "Stand it on edge with the Y arrow pointing DOWN",        1, -1 },
};
#define NUM_POSITIONS (sizeof(POSITIONS) / sizeof(POSITIONS[0]))

static void sleepMs(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static void waitForEnter(void)
{
    int c;
    while ((c = getchar()) != '\n' && c != EOF) {
    }
}

// Averages one axis while held still. Returns 0 on success, -1 if the sensor moved.
static int measureStill(int axis, double *meanOut)
{
    double sum = 0.0;
    double sumSq = 0.0;

    for (int i = 0; i < SAMPLES; i++) {
        AccelRaw raw;
        Accel_readRaw(&raw);
        int values[3] = { raw.x, raw.y, raw.z };
        sum += values[axis];
        sumSq += (double)values[axis] * values[axis];
        sleepMs(SAMPLE_PERIOD_MS);
    }

    double mean = sum / SAMPLES;
    double variance = sumSq / SAMPLES - mean * mean;
    double stddev = variance > 0.0 ? sqrt(variance) : 0.0;

    printf("   average %.1f counts (noise %.1f)\n", mean, stddev);
    if (stddev > MAX_STDDEV) {
        return -1;
    }
    *meanOut = mean;
    return 0;
}

int main(void)
{
    Adc_init();
    Accel_init();

    const char *axisNames = "XYZ";
    double up[3] = { 0 };
    double down[3] = { 0 };

    printf("ADXL335 calibration: 6 positions, about 2 seconds each.\n");
    printf("Brace the sensor against something square (a book or box edge) so it's truly vertical.\n\n");

    for (size_t p = 0; p < NUM_POSITIONS; p++) {
        const Position *pos = &POSITIONS[p];
        double mean;

        for (;;) {
            printf("[%zu/%zu] %s, hold still, then press Enter...", p + 1, NUM_POSITIONS, pos->instruction);
            fflush(stdout);
            waitForEnter();
            if (measureStill(pos->axis, &mean) == 0) {
                break;
            }
            printf("   Sensor moved. Try this position again.\n");
        }

        if (pos->sign > 0) {
            up[pos->axis] = mean;
        } else {
            down[pos->axis] = mean;
        }
    }

    double offset[3];
    double countsPerG[3];
    int ok = 1;

    printf("\nResults:\n");
    for (int axis = 0; axis < 3; axis++) {
        offset[axis] = (up[axis] + down[axis]) / 2.0;
        countsPerG[axis] = (up[axis] - down[axis]) / 2.0;
        printf("  %c: up %.1f  down %.1f  ->  offset %.1f, counts/g %.1f\n",
               axisNames[axis], up[axis], down[axis], offset[axis], countsPerG[axis]);
        if (countsPerG[axis] < 350.0 || countsPerG[axis] > 480.0) {
            printf("     ^ counts/g looks wrong for %c. Check that axis was fully vertical both ways.\n",
                   axisNames[axis]);
            ok = 0;
        }
    }

    printf("\nPaste this calibration into your code:\n\n");
    printf("static const AccelCalibration ACCEL_CALIBRATION = {\n");
    printf("    .offset     = { %.1f, %.1f, %.1f },\n", offset[0], offset[1], offset[2]);
    printf("    .countsPerG = { %.1f, %.1f, %.1f },\n", countsPerG[0], countsPerG[1], countsPerG[2]);
    printf("};\n");
    printf(ok ? "\nAll axes look reasonable.\n" : "\nAt least one axis looks off. Rerun that position.\n");

    Accel_cleanup();
    Adc_cleanup();
    return 0;
}