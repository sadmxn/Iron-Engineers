// main.c  (integration: Aseem)
// Smart Bench Press Analyzer. Starts every module, copies the newest vision
// result into shared state, prints one status line per second, and shuts
// everything down cleanly on Ctrl+C or `systemctl stop` (SIGTERM).
//
// Usage:  sudo ./bench_analyzer [camera]
//   default: /dev/video1
//   camera: lowest /dev/videoN whose name says UGREEN (see README, Vision test),
//           "none" to run without vision, or "sim" for vision's built-in test
//           picture (no camera needed)
//   Vision only measures the back arch; the bar zone and the reps come from
//   the ToF sensor. (Rack/chest line arguments from older versions are ignored.)
//
// On exit it writes a session summary (session_<date>_<time>.txt next to the
// program, see session_report.h) and prints it: reps, tilt, velocity, arch, time.
//
// Init order matters (each header says what it needs first); cleanup runs in
// reverse. A missing camera or display is reported and the rest keeps running.
//
// Runs on boot as the systemd service "bench_analyzer" (deploy/, README).
// Watchdog: under systemd, main sends "WATCHDOG=1" once a second, but only
// while the motion and display threads are still making progress. If the
// program hangs, the pings stop and systemd kills and restarts it after
// WatchdogSec. systemd in turn pets the hardware watchdog, which resets the
// board if systemd or the kernel hangs (see service.h). Run by hand, none of
// this is active.
//
// Only one copy can run at a time (lock file), so a manual run while the
// service is running stops with a message instead of fighting over the
// hardware.
//
// Carter: the session state machine, ToF and buzzer start at "SESSION" below.
#define _POSIX_C_SOURCE 200809L
#include "display.h"
#include "motion.h"
#include "service.h"
#include "session_report.h"
#include "shared_state.h"
#include "vision.h"
#include "hal/accel.h"
#include "hal/adc.h"
#include "hal/i2c_bus.h"
#include "hal/timing.h"
#include "session.h"
#include "hal/tof.h"
#include "hal/buzzer.h"
#include "hal/buttons.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

#define DEFAULT_CAMERA        "/dev/video1"
#define LOOP_MS               50
#define STATUS_TERMINAL_MS    1000    // status line period when run by hand
#define STATUS_SERVICE_MS     10000   // ... and under systemd (keeps the journal small)
#define LOCK_FILE             "/run/bench_analyzer.lock"
#define WATCHDOG_PING_MS      1000    // ping systemd once a second while healthy
#define STALL_MS              3000    // a thread with no progress this long is stuck

static volatile sig_atomic_t s_stop = 0;

static void onStopSignal(int sig)
{
    (void)sig;
    s_stop = 1;
}

// Progress check for one thread, fed with a counter that thread keeps raising.
typedef struct {
    const char *name;
    uint64_t lastCount;
    int64_t lastChangeMs;
    bool stuck;
} Heartbeat;

// True if the counter changed within the last STALL_MS. Prints once when a
// thread gets stuck and once if it recovers.
static bool heartbeatOk(Heartbeat *hb, uint64_t count, int64_t nowMs)
{
    if (count != hb->lastCount) {
        hb->lastCount = count;
        hb->lastChangeMs = nowMs;
        if (hb->stuck) {
            printf("Health check: %s thread is running again\n", hb->name);
            hb->stuck = false;
        }
        return true;
    }
    if (nowMs - hb->lastChangeMs < STALL_MS) {
        return true;
    }
    if (!hb->stuck) {
        if (Service_isWatched()) {
            fprintf(stderr, "Health check: %s thread stuck for %d s, no more watchdog pings: "
                    "systemd restarts bench_analyzer in about %d s unless it recovers\n",
                    hb->name, STALL_MS / 1000, Service_watchdogTimeoutMs() / 1000);
        } else {
            fprintf(stderr, "Health check: %s thread stuck for %d s\n", hb->name, STALL_MS / 1000);
        }
        hb->stuck = true;
    }
    return false;
}

// Returns false if another bench_analyzer already holds the lock. The file
// stays open (and locked) until this program exits, even if it crashes.
static bool takeSingleInstanceLock(void)
{
    int fd = open(LOCK_FILE, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) {
        fprintf(stderr, "Note: can't open %s (%s), skipping the already-running check\n",
                LOCK_FILE, strerror(errno));
        return true;
    }
    struct flock fl;
    memset(&fl, 0, sizeof(fl));
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    if (fcntl(fd, F_SETLK, &fl) != 0) {
        close(fd);
        return false;
    }
    return true;
}

static const char *modeName(SessionMode m)
{
    switch (m) {
    case SESSION_IDLE:      return "RACKED";
    case SESSION_ACTIVE:    return "LIFTING";
    case SESSION_PIN_ALARM: return "PIN ALARM";
    case SESSION_DONE:      return "DONE";
    }
    return "?";
}

// CPU time the whole program (every thread) used since the previous call, as a
// percentage of one core. The board has four, so 400 would be all of them.
static double processCpuPercent(int64_t nowMs)
{
    static int64_t lastMs = 0;
    static double lastCpuSec = 0.0;

    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    double cpuSec = (double)(ru.ru_utime.tv_sec + ru.ru_stime.tv_sec)
                  + (double)(ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1e6;
    double percent = 0.0;
    if (lastMs > 0 && nowMs > lastMs) {
        percent = 100.0 * (cpuSec - lastCpuSec) / ((double)(nowMs - lastMs) / 1000.0);
    }
    lastMs = nowMs;
    lastCpuSec = cpuSec;
    return percent;
}

static void printStatus(int64_t startMs, bool haveVision)
{
    BenchState s;
    SharedState_get(&s);
    int64_t nowMs = Timing_getTimeMs();
    printf("[%5lld s] %-9s | reps %2d | vel %+5.2f m/s | tilt %+5.1f deg | bar %4d mm",
           (long long)((nowMs - startMs) / 1000), modeName(s.session_mode),
           s.rep_count, s.velocity_mps, s.tilt_deg, s.bar_height_mm);
    if (haveVision) {
        VisionState v;
        vision_getLatest(&v);
        if (s.markers_visible) {
            printf(" | arch %4.1f deg", s.arch_deg);
        } else {
            printf(" | arch  --     ");
        }
        printf(" | cam %s %4.1f fps %d dots%s", v.cameraOk ? "ok" : "LOST", v.fps, v.backCount,
               v.tooBright ? " TOO BRIGHT" : "");
    } else {
        printf(" | cam off");
    }
    printf(" | cpu %3.0f%%\n", processCpuPercent(nowMs));
}

int main(int argc, char *argv[])
{
    const char *camera = (argc > 1) ? argv[1] : DEFAULT_CAMERA;

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = onStopSignal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    setvbuf(stdout, NULL, _IOLBF, 0);   // one line at a time (systemd journal)

    if (!takeSingleInstanceLock()) {
        fprintf(stderr, "bench_analyzer is already running (probably the service).\n"
                "Stop it first:  sudo systemctl stop bench_analyzer\n");
        return 1;
    }
    bool underService = !isatty(STDOUT_FILENO);
    int statusEveryMs = underService ? STATUS_SERVICE_MS : STATUS_TERMINAL_MS;

    printf("Bench Press Analyzer starting (camera %s)\n", camera);
    if (argc > 2) {
        // An older service file still passes the rack and chest lines.
        printf("Note: extra arguments ignored (vision no longer uses rack/chest lines)\n");
    }

    // 1. Shared state first: every other module writes to it
    SharedState_init();

    // 2. Buses: I2C (OLED, ToF) and SPI ADC (accelerometer, joystick)
    bool haveI2c = I2cBus_init(1);
    if (!haveI2c) {
        fprintf(stderr, "I2C bus 1 unavailable: running without the display\n");
    }
    Adc_init();                         // Shawn's driver: exits if SPI is missing

    // 3. Motion (Shawn): accelerometer + 100 Hz velocity/tilt thread
    Accel_init();
    Motion_init();

    // 4. Vision (Sadman): camera + back arch thread. Same starting values as
    //    vision_test; settings saved from the live feed page (vision.conf next
    //    to the program) override them. Everything else uses vision's defaults.
    VisionConfig visionCfg = {
        .source = camera, .width = 640, .height = 480, .fps = 30,
        .exposure100us = 21, .threshold = 205,
    };
    bool wantVision = (strcmp(camera, "none") != 0);
    bool haveVision = wantVision && (vision_init(&visionCfg) == 0);
    if (!wantVision) {
        printf("Camera: none, running without vision\n");
    } else if (!haveVision) {
        fprintf(stderr, "Camera %s not available: running without vision\n", camera);
    }

    // 5. SESSION (Carter): ToF, buttons, buzzer and the session state machine
    //    start here once they are merged in.

    // added nov 21st, 8:40 pm
    bool haveTof = haveI2c && Tof_init();
    if (!haveTof) {
        fprintf(stderr, "ToF sensor unavailable: running without...\n");
    }
    bool haveBuzzer = Buzzer_init();
    if (!haveBuzzer) {
        fprintf(stderr, "Buzzer unavailable: running without...\n");
    }
    bool haveButtons = Buttons_init();
    if (!haveButtons) {
        fprintf(stderr, "Buttons unavailable: running without...\n");
    }
    bool haveSession = Session_init(haveTof, haveBuzzer, haveButtons);
    if (!haveSession) {
        fprintf(stderr, "Session thread failed to start...\n");
    }

    // 6. Display + joystick menu (Aseem) last, so it shows a fully started system
    bool haveDisplay = haveI2c && Display_init(true);

    // 7. Tell systemd start-up is done (Type=notify) and report the watchdog
    Service_ready();
    bool watched = Service_isWatched();
    if (watched) {
        printf("Watchdog: on, systemd restarts bench_analyzer after %d s without a ping\n",
               Service_watchdogTimeoutMs() / 1000);
    } else {
        printf("Watchdog: off (not started by the systemd service)\n");
    }

    printf("Running. Ctrl+C (or systemctl stop) to quit. Status every %d s.\n",
           statusEveryMs / 1000);
    int64_t startMs = Timing_getTimeMs();
    int64_t nextStatusMs = startMs;
    int64_t nextPingMs = startMs;
    Heartbeat motionHb = { .name = "motion", .lastChangeMs = startMs };
    Heartbeat displayHb = { .name = "display", .lastChangeMs = startMs };
    Heartbeat sessionHb = { .name = "session", .lastChangeMs = startMs };
    SessionReport_start(startMs);
    while (!s_stop) {
        BenchState now;
        SharedState_get(&now);
        if (haveVision) {
            VisionState v;
            vision_getLatest(&v);
            // Arch from the back markers; keep the old value when they're not seen,
            // and tell the display whether to trust it. Vision never sets a bar
            // zone: the session takes that from the ToF sensor.
            bool archOk = v.cameraOk && v.archValid;
            if (archOk) {
                now.arch_deg = (double)v.archDeg;
            }
            now.markers_visible = archOk;
            SharedState_setVision(ZONE_UNKNOWN, now.arch_deg);
            SharedState_setMarkersVisible(archOk);
        }

        int64_t nowMs = Timing_getTimeMs();

        // Ping systemd only while every thread is still making progress.
        // (This loop running at all shows main itself isn't stuck.)
        MotionStatus motion;
        Motion_getStatus(&motion);

        // Session summary (.txt at shutdown): reps, tilt, velocity, arch, time
        SessionReport_sample(&now, &motion, haveVision, nowMs);

        bool healthy = heartbeatOk(&motionHb, motion.sampleCount, nowMs);
        if (haveDisplay) {
            healthy = heartbeatOk(&displayHb, Display_getLoopCount(), nowMs) && healthy;
        }
        if (haveSession) {
            healthy = heartbeatOk(&sessionHb, Session_getLoopCount(), nowMs) && healthy;
        }
        if (watched && healthy && nowMs >= nextPingMs) {
            Service_ping();
            nextPingMs = nowMs + WATCHDOG_PING_MS;
        }

        if (nowMs >= nextStatusMs) {
            printStatus(startMs, haveVision);
            nextStatusMs += statusEveryMs;
        }
        Timing_sleepMs(LOOP_MS);
    }

    // Shut down in reverse order
    printf("Shutting down...\n");
    Service_stopping();
    SharedState_setRunning(false);
    if (haveDisplay) {
        Display_cleanup();
    }
    // SESSION (Carter) cleanup goes here
    if (haveSession){
        Session_cleanup();
    }

    if (haveButtons){
        Buttons_cleanup();
    }

    if (haveBuzzer){
        Buzzer_cleanup();
    }

    if (haveTof){
        Tof_cleanup();
    }

    if (haveVision) {
        vision_cleanup();
    }
    Motion_cleanup();
    Accel_cleanup();
    Adc_cleanup();
    if (haveI2c) {
        I2cBus_cleanup();
    }
    // Every thread has stopped and the buzzer is off: write the session summary
    SessionReport_write(Timing_getTimeMs());
    SharedState_cleanup();
    printf("Stopped cleanly.\n");
    return 0;
}
