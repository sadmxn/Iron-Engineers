// motion.h
// Motion module: a fixed-rate sampling thread that turns ADXL335 readings into
// vertical bar velocity and bar tilt, publishes them to shared state, and can log
// every sample to a CSV file.
//
// Velocity: vertical acceleration is integrated over time and reset to zero whenever
// the bar is held still (zero-velocity update). The "vertical" direction is learned
// from gravity during still periods, so the sensor can be mounted in any orientation.
//
// Requires Adc_init(), Accel_init() and SharedState_init() before Motion_init().
#ifndef MOTION_H
#define MOTION_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    double   velocity_mps;      // current vertical velocity, + is up
    double   accelUp_mps2;      // current vertical acceleration with gravity removed
    double   tilt_deg;          // bar tilt from horizontal (along MOTION_BAR_AXIS)
    bool     isStill;           // bar currently held still
    double   lastPeakUp_mps;    // peak upward velocity of the last completed movement
    double   lastPeakDown_mps;  // peak downward speed (positive number) of the last movement
    int      movementCount;     // completed up/down movements seen (diagnostic, not rep count)
    uint64_t sampleCount;       // samples taken since start
    int      overruns;          // samples that missed their deadline
} MotionStatus;

void Motion_init(void);                     // starts the sampling thread
void Motion_cleanup(void);                  // stops the thread, closes any log

bool Motion_startLog(const char *csvPath);  // starts writing every sample to a CSV
void Motion_stopLog(void);

void Motion_getStatus(MotionStatus *out);   // thread-safe copy of the latest values
void Motion_resetVelocity(void);            // force velocity to 0 (e.g. on calibrate button)

#endif