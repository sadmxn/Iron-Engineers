// timing.c
#define _POSIX_C_SOURCE 200809L
#include "hal/timing.h"

#include <time.h>

int64_t Timing_getTimeMs(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

void Timing_sleepMs(int64_t ms)
{
    if (ms <= 0) {
        return;
    }
    struct timespec delay = { .tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000L };
    nanosleep(&delay, NULL);
}
