// accel.c
// Reads the ADXL335 accelerometer through three MCP3208 channels and converts to g.

#include "hal/accel.h"
#include "hal/adc.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>

// MCP3208 channels the ADXL335 X, Y and Z outputs are wired to. Change to match your wiring.
#define ACCEL_CHANNEL_X 0
#define ACCEL_CHANNEL_Y 1
#define ACCEL_CHANNEL_Z 2

// Average a few conversions per reading to cut noise.
#define SAMPLES_PER_READ 4

// Calibrated Nov 9 with test/accel_calibrate (6-position, still-averaged).
// Rerun accel_calibrate if the sensor or wiring changes.
static const AccelCalibration DEFAULT_CALIBRATION = {
    .offset     = { 2029.3, 2016.8, 2069.9 },
    .countsPerG = { 415.1, 420.3, 410.2 },
};

#define RAD_TO_DEG 57.29577951308232

static bool isInitialized = false;
static AccelCalibration calibration;

static int readAveraged(int channel)
{
    int sum = 0;
    for (int i = 0; i < SAMPLES_PER_READ; i++) {
        sum += Adc_readChannel(channel);
    }
    return (sum + SAMPLES_PER_READ / 2) / SAMPLES_PER_READ;
}

void Accel_init(void)
{
    assert(!isInitialized);
    calibration = DEFAULT_CALIBRATION;
    isInitialized = true;
}

void Accel_readRaw(AccelRaw *out)
{
    assert(isInitialized);
    assert(out);
    out->x = readAveraged(ACCEL_CHANNEL_X);
    out->y = readAveraged(ACCEL_CHANNEL_Y);
    out->z = readAveraged(ACCEL_CHANNEL_Z);
}

void Accel_rawToG(const AccelRaw *raw, AccelG *out)
{
    assert(isInitialized);
    assert(raw && out);
    out->x = (raw->x - calibration.offset[0]) / calibration.countsPerG[0];
    out->y = (raw->y - calibration.offset[1]) / calibration.countsPerG[1];
    out->z = (raw->z - calibration.offset[2]) / calibration.countsPerG[2];
}

void Accel_readG(AccelG *out)
{
    AccelRaw raw;
    Accel_readRaw(&raw);
    Accel_rawToG(&raw, out);
}

void Accel_setCalibration(const AccelCalibration *cal)
{
    assert(isInitialized);
    assert(cal);
    for (int axis = 0; axis < 3; axis++) {
        assert(cal->countsPerG[axis] > 0.0);
    }
    calibration = *cal;
}

void Accel_getCalibration(AccelCalibration *out)
{
    assert(isInitialized);
    assert(out);
    *out = calibration;
}

double Accel_magnitude(const AccelG *g)
{
    assert(g);
    return sqrt(g->x * g->x + g->y * g->y + g->z * g->z);
}

// Tilt from gravity. Only valid when the sensor is roughly still.
void Accel_getTilt(const AccelG *g, double *pitchDeg, double *rollDeg)
{
    assert(g && pitchDeg && rollDeg);
    *pitchDeg = atan2(g->x, sqrt(g->y * g->y + g->z * g->z)) * RAD_TO_DEG;
    *rollDeg  = atan2(g->y, g->z) * RAD_TO_DEG;
}

void Accel_cleanup(void)
{
    assert(isInitialized);
    isInitialized = false;
}