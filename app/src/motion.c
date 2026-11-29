// motion.c
// Fixed-rate ADXL335 sampling thread: velocity by integration with zero-velocity
// resets, tilt from gravity, publishing to shared state, optional CSV logging.

#define _POSIX_C_SOURCE 200809L
#include "motion.h"
#include "shared_state.h"
#include "hal/accel.h"
#include "hal/timing.h"

#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

// ---- Tuning ---------------------------------------------------------------
#define SAMPLE_RATE_HZ         100
#define SAMPLE_PERIOD_NS       (1000000000L / SAMPLE_RATE_HZ)
#define GRAVITY_MPS2           9.80665

// Stillness: the magnitude of acceleration barely changes over a short window.
#define STILL_WINDOW           50       // samples (0.2 s at 100 Hz)
#define STILL_MAX_STDDEV_G     0.03    // noise at rest is about 0.005 g
#define STILL_MAX_DEVIATION_G  0.15     // mean |a| must be this close to 1 g

// Ignore tiny accelerations so noise doesn't integrate into drift.
#define ACCEL_DEADBAND_G       0.02

// While still, slowly re-learn the gravity vector (handles a tilted bar).
#define GRAVITY_LEARN_ALPHA    0.05

// If a still reading points more than ~25 degrees away from the learned gravity
// direction (cos 25 deg = 0.9), jump straight to it instead of blending. Blending a
// unit vector toward one pointing the opposite way never gets there.
#define GRAVITY_SNAP_COS       0.9

// Low-pass for tilt so it doesn't jump around with movement.
#define TILT_ALPHA             0.05

// If the bar never holds still for this long, velocity has drifted: force it to zero.
#define MAX_MOVING_TIME_MS     8000

// A movement only counts if its upward peak is at least this fast.
#define MIN_MOVEMENT_PEAK_MPS  0.25

// Which accelerometer axis runs along the bar (for tilt). 0 = X, 1 = Y, 2 = Z.
// Change this to match how the sensor is mounted on the bar.
#define MOTION_BAR_AXIS        0

#define RAD_TO_DEG             57.29577951308232
// ---------------------------------------------------------------------------

typedef struct {
    double x, y, z;
} Vec3;

static pthread_t thread;
static pthread_mutex_t statusLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t logLock = PTHREAD_MUTEX_INITIALIZER;
static volatile bool keepRunning = false;
static volatile bool resetRequested = false;
static bool isInitialized = false;

static MotionStatus status;
static FILE *logFile = NULL;
static int64_t logStartMs = 0;

// Thread-private state.
static double magWindow[STILL_WINDOW];
static int magIndex = 0;
static int magFilled = 0;
static Vec3 gravityDir = { 0.0, 0.0, 1.0 };   // unit vector, learned while still
static bool gravityLearned = false;          // no integration until the first still period
static double gravityMag = 1.0;               // |a| at rest, in g (absorbs calibration error)
static Vec3 tiltFiltered = { 0.0, 0.0, 1.0 };
static double velocity = 0.0;
static double peakUp = 0.0;
static double peakDown = 0.0;
static bool wasStill = true;
static int64_t lastStillMs = 0;

static double vecLength(Vec3 v)
{
    return sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

static double vecDot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static void timespecAddNs(struct timespec *t, long ns)
{
    t->tv_nsec += ns;
    while (t->tv_nsec >= 1000000000L) {
        t->tv_nsec -= 1000000000L;
        t->tv_sec++;
    }
}

static bool updateStillness(double magnitude)
{
    magWindow[magIndex] = magnitude;
    magIndex = (magIndex + 1) % STILL_WINDOW;
    if (magFilled < STILL_WINDOW) {
        magFilled++;
        return false;
    }

    double sum = 0.0;
    double sumSq = 0.0;
    for (int i = 0; i < STILL_WINDOW; i++) {
        sum += magWindow[i];
        sumSq += magWindow[i] * magWindow[i];
    }
    double mean = sum / STILL_WINDOW;
    double variance = sumSq / STILL_WINDOW - mean * mean;
    double stddev = variance > 0.0 ? sqrt(variance) : 0.0;

    return stddev < STILL_MAX_STDDEV_G && fabs(mean - 1.0) < STILL_MAX_DEVIATION_G;
}

static double computeTiltDeg(Vec3 g)
{
    double along = (MOTION_BAR_AXIS == 0) ? g.x : (MOTION_BAR_AXIS == 1) ? g.y : g.z;
    double len = vecLength(g);
    if (len < 1e-6) {
        return 0.0;
    }
    double ratio = along / len;
    if (ratio > 1.0) ratio = 1.0;
    if (ratio < -1.0) ratio = -1.0;
    return asin(ratio) * RAD_TO_DEG;
}

static void writeLogLine(int64_t nowMs, Vec3 a, double accelUp, double vel, bool still, double tilt)
{
    pthread_mutex_lock(&logLock);
    if (logFile) {
        fprintf(logFile, "%lld,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%.2f\n",
                (long long)(nowMs - logStartMs), a.x, a.y, a.z, accelUp, vel, still ? 1 : 0, tilt);
    }
    pthread_mutex_unlock(&logLock);
}

static void processSample(int64_t nowMs, double dt)
{
    AccelG g;
    Accel_readG(&g);
    Vec3 a = { g.x, g.y, g.z };
    double magnitude = vecLength(a);

    bool still = updateStillness(magnitude);

    if (resetRequested) {
        velocity = 0.0;
        resetRequested = false;
    }

    // Tilt: low-passed gravity direction.
    tiltFiltered.x += TILT_ALPHA * (a.x - tiltFiltered.x);
    tiltFiltered.y += TILT_ALPHA * (a.y - tiltFiltered.y);
    tiltFiltered.z += TILT_ALPHA * (a.z - tiltFiltered.z);
    double tilt = computeTiltDeg(tiltFiltered);

    double accelUpG = 0.0;

    if (still) {
        // Zero-velocity update, and re-learn which way is down.
        velocity = 0.0;
        lastStillMs = nowMs;
        if (magnitude > 1e-6) {
            Vec3 unit = { a.x / magnitude, a.y / magnitude, a.z / magnitude };
            if (!gravityLearned || vecDot(unit, gravityDir) < GRAVITY_SNAP_COS) {
                // First still period, or the sensor was re-mounted: take this reading as-is.
                gravityDir = unit;
                gravityMag = magnitude;
                gravityLearned = true;
            }
            gravityDir.x += GRAVITY_LEARN_ALPHA * (unit.x - gravityDir.x);
            gravityDir.y += GRAVITY_LEARN_ALPHA * (unit.y - gravityDir.y);
            gravityDir.z += GRAVITY_LEARN_ALPHA * (unit.z - gravityDir.z);
            double len = vecLength(gravityDir);
            gravityDir.x /= len;
            gravityDir.y /= len;
            gravityDir.z /= len;
            gravityMag += GRAVITY_LEARN_ALPHA * (magnitude - gravityMag);
        }
        } else if (gravityLearned) {
        // Vertical acceleration from the MAGNITUDE of the reading: |a| - 1 g.
        // At rest |a| = 1 g whatever way the sensor faces, so this ignores the sensor
        // rolling or tipping as it moves (projecting onto a fixed gravity direction
        // mistakes a 30 deg roll for real acceleration). Horizontal motion only adds a
        // small second-order error, and bench press acceleration never reaches -1 g.
        accelUpG = magnitude - gravityMag;
        if (fabs(accelUpG) < ACCEL_DEADBAND_G) {
            accelUpG = 0.0;
        }
        velocity += accelUpG * GRAVITY_MPS2 * dt;

        if (nowMs - lastStillMs > MAX_MOVING_TIME_MS) {
            velocity = 0.0;          // drifted too long without a reset
            lastStillMs = nowMs;
        }
    }

    // Track the peaks of the current movement; finish it when the bar goes still.
    if (!still) {
        if (velocity > peakUp) peakUp = velocity;
        if (-velocity > peakDown) peakDown = -velocity;
    }
    bool finishedMovement = still && !wasStill;
    wasStill = still;

    double accelUpMps2 = accelUpG * GRAVITY_MPS2;
    double finishedPeakUp = 0.0;    // > 0 when a press just ended (published below)

    pthread_mutex_lock(&statusLock);
    status.velocity_mps = velocity;
    status.accelUp_mps2 = accelUpMps2;
    status.tilt_deg = tilt;
    status.isStill = still;
    status.sampleCount++;
    if (finishedMovement && peakUp >= MIN_MOVEMENT_PEAK_MPS) {
        // An upward press just ended. The descent before it may have ended in its own
        // pause at the chest, so peakDown is carried over until a press completes.
        finishedPeakUp = peakUp;
        status.lastPeakUp_mps = peakUp;
        status.lastPeakDown_mps = peakDown;
        status.movementCount++;
        peakUp = 0.0;
        peakDown = 0.0;
    } else if (finishedMovement) {
        peakUp = 0.0;   // descent or a small bump: keep peakDown for the coming press
    }
    pthread_mutex_unlock(&statusLock);

    SharedState_setMotion(velocity, tilt);
    if (finishedPeakUp > 0.0) {
        // The session uses this for the velocity-loss warning and the "Last set"
        // summary; nothing published it before. (Outside statusLock, so the two
        // mutexes are never held together.)
        SharedState_setLastRepPeak(finishedPeakUp);
    }
    writeLogLine(nowMs, a, accelUpMps2, velocity, still, tilt);
}

static void *samplingThread(void *arg)
{
    (void)arg;
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    int64_t lastMs = Timing_getTimeMs();
    lastStillMs = lastMs;

    while (keepRunning) {
        timespecAddNs(&next, SAMPLE_PERIOD_NS);

        int64_t nowMs = Timing_getTimeMs();
        double dt = (nowMs - lastMs) / 1000.0;
        if (dt <= 0.0 || dt > 0.1) {
            dt = 1.0 / SAMPLE_RATE_HZ;
        }
        lastMs = nowMs;

        processSample(nowMs, dt);

        // Sleep until the next absolute deadline so the rate never drifts.
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec > next.tv_sec || (now.tv_sec == next.tv_sec && now.tv_nsec > next.tv_nsec)) {
            pthread_mutex_lock(&statusLock);
            status.overruns++;
            pthread_mutex_unlock(&statusLock);
            next = now;   // fell behind: resync instead of bursting to catch up
        } else {
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        }
    }
    return NULL;
}

void Motion_init(void)
{
    assert(!isInitialized);
    memset(&status, 0, sizeof(status));
    magIndex = 0;
    magFilled = 0;
    gravityDir = (Vec3){ 0.0, 0.0, 1.0 };
    gravityMag = 1.0;
    gravityLearned = false;
    velocity = 0.0;
    peakUp = 0.0;
    peakDown = 0.0;
    wasStill = true;

    keepRunning = true;
    if (pthread_create(&thread, NULL, samplingThread, NULL) != 0) {
        perror("Motion: pthread_create failed");
        keepRunning = false;
        return;
    }
    isInitialized = true;
}

void Motion_cleanup(void)
{
    if (!isInitialized) {
        return;
    }
    keepRunning = false;
    pthread_join(thread, NULL);
    Motion_stopLog();
    isInitialized = false;
}

bool Motion_startLog(const char *csvPath)
{
    assert(csvPath);
    pthread_mutex_lock(&logLock);
    if (logFile) {
        fclose(logFile);
    }
    logFile = fopen(csvPath, "w");
    bool ok = logFile != NULL;
    if (ok) {
        fprintf(logFile, "t_ms,ax_g,ay_g,az_g,accel_up_mps2,velocity_mps,still,tilt_deg\n");
        logStartMs = Timing_getTimeMs();
    } else {
        perror("Motion: cannot open log file");
    }
    pthread_mutex_unlock(&logLock);
    return ok;
}

void Motion_stopLog(void)
{
    pthread_mutex_lock(&logLock);
    if (logFile) {
        fclose(logFile);
        logFile = NULL;
    }
    pthread_mutex_unlock(&logLock);
}

void Motion_getStatus(MotionStatus *out)
{
    assert(out);
    pthread_mutex_lock(&statusLock);
    *out = status;
    pthread_mutex_unlock(&statusLock);
}

void Motion_resetVelocity(void)
{
    resetRequested = true;
}