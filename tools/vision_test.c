// vision_test.c - runs the vision module on its own. Written in C on purpose, to prove the
// extern "C" interface works the way the rest of the app will use it.
//
// Usage: vision_test [source] [threshold] [exposure_100us] [seconds] [rackY chestY] [redRatio]
//   source          /dev/video0 (default) or a recorded video file
//   threshold       0-255 brightness cutoff for markers (default 200)
//   exposure_100us  manual exposure in 100 us units (default 20 = 2 ms)
//   seconds         how long to run; 0 = until Ctrl+C (default 0)
//   rackY chestY    optional zone lines in pixels (can also be set from the live feed page)
//   redRatio        how many times redder than green/blue red tape must be (default 1.5)
//
// While it runs, the live feed is at http://<board-ip>:8080 (open it in the VM's browser);
// every setting can be tuned there and saved to vision.conf, which is then used on the next
// start instead of the command-line values. Prints the bar (red tape) and its zone,
// rack and back marker counts and the arch once a second, and saves overlay.png 3 s in.
#define _POSIX_C_SOURCE 200809L
#include "vision.h"

#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t s_stop = 0;

static void onSignal(int sig)
{
    (void)sig;
    s_stop = 1;
}

static void sleepForMs(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

int main(int argc, char** argv)
{
    VisionConfig config = {
        .source = argc > 1 ? argv[1] : "/dev/video0",
        .width = 640,
        .height = 480,
        .fps = 30,
        .exposure100us = argc > 3 ? atoi(argv[3]) : 20,
        .threshold = argc > 2 ? atoi(argv[2]) : 200,
        .minArea = 2,               // one dot: at least 2 px...
        .maxArea = 150,             // ...and at most 150 px (bigger = glare, ignored)
        .groupPx = 15,              // dots closer than 15 px are one piece of tape
        .minDots = 1,
        .redRatio = argc > 7 ? (float)atof(argv[7]) : 1.5f,
        .dotSizePx = 25,            // white markers up to 25 px wide are back dots
        .streamPort = 8080,         // live feed for the browser
    };
    int seconds = argc > 4 ? atoi(argv[4]) : 0;

    struct sigaction sa = { 0 };
    sa.sa_handler = onSignal;
    sigaction(SIGINT, &sa, NULL);   // Ctrl+C stops cleanly (camera released, feed closed)
    sigaction(SIGTERM, &sa, NULL);

    // Settings saved from the live feed page (vision.conf) win over the command line.
    bool haveSaved = access("vision.conf", R_OK) == 0;
    if (haveSaved)
        printf("Using saved settings in vision.conf (delete it to use the command-line values)\n");

    if (vision_init(&config) != 0) {
        fprintf(stderr, "vision_init failed\n");
        return EXIT_FAILURE;
    }
    if (argc > 6 && !haveSaved)
        vision_setZones((float)atof(argv[5]), (float)atof(argv[6]));
    printf("Running%s. Live feed: http://192.168.7.2:%d\n",
           seconds > 0 ? "" : " until Ctrl+C", config.streamPort);

    static const char* zoneNames[] = { "unknown", "above rack", "mid", "below chest" };
    for (int s = 1; !s_stop && (seconds <= 0 || s <= seconds); s++) {
        sleepForMs(1000);
        if (s == 3)
            vision_requestOverlay("overlay.png");

        VisionState st;
        vision_getLatest(&st);
        if (!st.cameraOk) {
            printf("waiting for frames...\n");
            continue;
        }
        printf("fps=%5.1f  proc=%4.1f ms  bar=", st.fps, st.procMs);
        if (st.barValid)
            printf("(%5.1f, %5.1f) %-11s", st.barX, st.barY, zoneNames[st.barZone]);
        else
            printf("%-26s", "NOT FOUND");
        printf("  rack=%d  back=%d", st.rackCount, st.backCount);
        if (st.archValid)
            printf("  arch=%.0f deg / %.0f px\n", st.archDeg, st.archDepthPx);
        else
            printf("  arch=n/a\n");
        fflush(stdout);
    }

    vision_cleanup();
    printf("Stopped.\n");
    return EXIT_SUCCESS;
}
