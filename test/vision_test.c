// vision_test.c - runs the vision module on its own. Written in C on purpose, to prove the
// extern "C" interface works the way the rest of the app uses it.
//
// Usage: vision_test [source] [threshold] [exposure_100us] [seconds]
//   source          /dev/video0 (default), or "sim" for the built-in test picture (no camera)
//   threshold       0-255 brightness cutoff for the dots (default 205)
//   exposure_100us  manual exposure in 100 us units (default 21 = 2.1 ms)
//   seconds         how long to run; 0 = until Ctrl+C (default 0)
//
// Once a second it prints the frame rate, the processing time per frame, how much CPU the
// vision thread and the whole program use, the number of back dots and the arch. It saves
// overlay.png about 3 s in.
//
// While it runs, the live feed is at http://<board-ip>:8080 (open it in the VM's browser);
// every setting can be tuned there and saved to vision.conf next to the program, which is then
// used on the next start (by bench_analyzer too, if it sits in the same folder) instead of the
// command-line values.
#define _POSIX_C_SOURCE 200809L
#include "vision.h"

#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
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

static double nowSec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

// CPU time used so far by every thread of this program, in seconds.
static double processCpuSec(void)
{
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    return (double)(ru.ru_utime.tv_sec + ru.ru_stime.tv_sec)
         + (double)(ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1e6;
}

int main(int argc, char** argv)
{
    VisionConfig config = {
        .source = argc > 1 ? argv[1] : "/dev/video0",
        .width = 640,
        .height = 480,
        .fps = 30,
        .exposure100us = argc > 3 ? atoi(argv[3]) : 21,
        .threshold = argc > 2 ? atoi(argv[2]) : 205,
        .minArea = 2,               // one dot: at least 2 px...
        .maxArea = 150,             // ...and at most 150 px (bigger = glare, ignored)
        .groupPx = 15,              // dots closer than 15 px are one piece of tape
        .minDots = 1,
        .dotSizePx = 25,            // markers up to 25 px wide are back dots
        .streamPort = 8080,         // live feed for the browser
    };
    int seconds = argc > 4 ? atoi(argv[4]) : 0;
    if (argc > 5)
        printf("Note: rack line, chest line and red ratio are no longer used (arch only)\n");

    struct sigaction sa = { 0 };
    sa.sa_handler = onSignal;
    sigaction(SIGINT, &sa, NULL);   // Ctrl+C stops cleanly (camera released, feed closed)
    sigaction(SIGTERM, &sa, NULL);
    setvbuf(stdout, NULL, _IOLBF, 0);

    if (vision_init(&config) != 0) {
        fprintf(stderr, "vision_init failed\n");
        return EXIT_FAILURE;
    }
    printf("Running%s. Live feed: http://192.168.7.2:%d\n",
           seconds > 0 ? "" : " until Ctrl+C", config.streamPort);

    double lastSec = nowSec(), lastCpu = processCpuSec();
    for (int s = 1; !s_stop && (seconds <= 0 || s <= seconds); s++) {
        sleepForMs(1000);
        if (s == 3)
            vision_requestOverlay("overlay.png");

        double sec = nowSec(), cpu = processCpuSec();
        double programCpu = 100.0 * (cpu - lastCpu) / (sec - lastSec);
        lastSec = sec;
        lastCpu = cpu;

        VisionState st;
        vision_getLatest(&st);
        if (!st.cameraOk) {
            printf("waiting for frames...\n");
            continue;
        }
        printf("fps=%5.1f  proc=%5.2f ms  cpu: vision %4.1f%%, program %4.1f%%  back=%d", st.fps,
               st.procMs, st.cpuPercent, programCpu, st.backCount);
        if (st.tooBright)
            printf("  TOO BRIGHT (lower the exposure or raise the threshold)\n");
        else if (st.archValid)
            printf("  arch=%.1f deg / %.0f px\n", st.archDeg, st.archDepthPx);
        else
            printf("  arch=n/a\n");
    }

    vision_cleanup();
    printf("Stopped.\n");
    return EXIT_SUCCESS;
}
