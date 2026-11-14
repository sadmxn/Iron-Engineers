// main.c  (integration: Aseem)
// Smart Bench Press Analyzer. Starts every module, copies the newest vision
// result into shared state, prints one status line per second, and shuts
// everything down cleanly on Ctrl+C or `systemctl stop` (SIGTERM).
//
// Usage:  sudo ./bench_analyzer [camera] [rackLineY] [chestLineY]
//   defaults: /dev/video1 150 220
//   camera: lowest /dev/videoN whose name says UGREEN (see README, Vision test)
//   rack/chest line: image rows (pixels, y grows downward) for the bar zones
//
// Init order matters (each header says what it needs first); cleanup runs in
// reverse. A missing camera or display is reported and the rest keeps running.
//
// Carter: the session state machine, ToF and buzzer start at "SESSION" below.
#define _POSIX_C_SOURCE 200809L
#include "display.h"
#include "motion.h"
#include "shared_state.h"
#include "vision.h"
#include "hal/accel.h"
#include "hal/adc.h"
#include "hal/i2c_bus.h"
#include "hal/timing.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_CAMERA        "/dev/video1"
#define DEFAULT_RACK_LINE_Y   150
#define DEFAULT_CHEST_LINE_Y  220
#define LOOP_MS               50
#define STATUS_EVERY_MS       1000

static volatile sig_atomic_t s_stop = 0;

static void onStopSignal(int sig)
{
    (void)sig;
    s_stop = 1;
}

static const char *zoneName(BarZone z)
{
    switch (z) {
    case ZONE_ABOVE_RACK:  return "RACK";
    case ZONE_MID:         return "MID";
    case ZONE_BELOW_CHEST: return "CHEST";
    default:               return "?";
    }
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

static void printStatus(int64_t startMs, bool haveVision)
{
    BenchState s;
    SharedState_get(&s);
    printf("[%5lld s] %-9s | reps %2d | vel %+5.2f m/s | tilt %+5.1f deg | bar %-5s",
           (long long)((Timing_getTimeMs() - startMs) / 1000), modeName(s.session_mode),
           s.rep_count, s.velocity_mps, s.tilt_deg, zoneName(s.bar_zone));
    if (haveVision) {
        VisionState v;
        vision_getLatest(&v);
        printf(" | cam %s %4.1f fps %d markers", v.cameraOk ? "ok" : "LOST", v.fps, v.markerCount);
    } else {
        printf(" | cam off");
    }
    printf("\n");
}

int main(int argc, char *argv[])
{
    const char *camera = (argc > 1) ? argv[1] : DEFAULT_CAMERA;
    float rackLineY = (argc > 2) ? (float)atof(argv[2]) : DEFAULT_RACK_LINE_Y;
    float chestLineY = (argc > 3) ? (float)atof(argv[3]) : DEFAULT_CHEST_LINE_Y;

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = onStopSignal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    setvbuf(stdout, NULL, _IOLBF, 0);   // one line at a time (systemd journal)

    printf("Bench Press Analyzer starting (camera %s, rack line %.0f, chest line %.0f)\n",
           camera, rackLineY, chestLineY);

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

    // 4. Vision (Sadman): camera + marker tracking thread
    VisionConfig visionCfg = {
        .source = camera, .width = 640, .height = 480, .fps = 30,
        .exposure100us = 50, .threshold = 150, .minArea = 10, .maxArea = 5000,
    };
    bool haveVision = (vision_init(&visionCfg) == 0);
    if (haveVision) {
        vision_setZones(rackLineY, chestLineY);
    } else {
        fprintf(stderr, "Camera %s not available: running without vision\n", camera);
    }

    // 5. SESSION (Carter): ToF, buttons, buzzer and the session state machine
    //    start here once they are merged in.

    // 6. Display + joystick menu (Aseem) last, so it shows a fully started system
    bool haveDisplay = haveI2c && Display_init(true);

    printf("Running. Ctrl+C (or systemctl stop) to quit.\n");
    int64_t startMs = Timing_getTimeMs();
    int64_t nextStatusMs = startMs;
    while (!s_stop) {
        if (haveVision) {
            VisionState v;
            vision_getLatest(&v);
            BenchState now;
            SharedState_get(&now);
            BarZone zone = (v.cameraOk && v.barValid) ? v.barZone : ZONE_UNKNOWN;
            // Arch angle isn't computed by vision yet: keep arch_deg as it is and
            // tell the display not to trust it.
            SharedState_setVision(zone, now.arch_deg);
            SharedState_setMarkersVisible(false);   // Sadman: true once arch is real
        }

        int64_t nowMs = Timing_getTimeMs();
        if (nowMs >= nextStatusMs) {
            printStatus(startMs, haveVision);
            nextStatusMs += STATUS_EVERY_MS;
        }
        Timing_sleepMs(LOOP_MS);
    }

    // Shut down in reverse order
    printf("Shutting down...\n");
    SharedState_setRunning(false);
    if (haveDisplay) {
        Display_cleanup();
    }
    // SESSION (Carter) cleanup goes here
    if (haveVision) {
        vision_cleanup();
    }
    Motion_cleanup();
    Accel_cleanup();
    Adc_cleanup();
    if (haveI2c) {
        I2cBus_cleanup();
    }
    SharedState_cleanup();
    printf("Stopped cleanly.\n");
    return 0;
}
