// vision_test.c - bring-up tool for the vision module. Written in C on purpose,
// to prove the extern "C" interface works the way the rest of the app will use it.
//
// Usage: vision_test [source] [threshold] [exposure_100us] [seconds] [rackY chestY]
//   source          /dev/video0 (default) or a recorded video file
//   threshold       0-255 brightness cutoff for markers (default 200)
//   exposure_100us  manual exposure in 100 us units (default 20 = 2 ms)
//   seconds         how long to run (default 10)
//   rackY chestY    optional zone lines in pixels, to test zone reporting
//
// Prints FPS, processing time, marker count, bar position and zone once a
// second, and saves overlay.png about 3 s in.
#define _POSIX_C_SOURCE 200809L
#include "vision.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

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
        .minArea = 10,
        .maxArea = 5000,
    };
    int seconds = argc > 4 ? atoi(argv[4]) : 10;

    if (vision_init(&config) != 0) {
        fprintf(stderr, "vision_init failed\n");
        return EXIT_FAILURE;
    }
    if (argc > 6)
        vision_setZones((float)atof(argv[5]), (float)atof(argv[6]));

    static const char* zoneNames[] = { "unknown", "above rack", "mid", "below chest" };
    for (int s = 1; s <= seconds; s++) {
        sleepForMs(1000);
        if (s == 3)
            vision_requestOverlay("overlay.png");

        VisionState st;
        vision_getLatest(&st);
        if (!st.cameraOk) {
            printf("waiting for frames...\n");
            continue;
        }
        printf("fps=%5.1f  proc=%4.1f ms  markers=%2d  bar=", st.fps, st.procMs, st.markerCount);
        if (st.barValid)
            printf("(%.1f, %.1f)  zone=%s\n", st.barX, st.barY, zoneNames[st.barZone]);
        else
            printf("none\n");
    }

    vision_cleanup();
    return EXIT_SUCCESS;
}
