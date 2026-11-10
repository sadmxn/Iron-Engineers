// timing.h - shared time helpers
#ifndef HAL_TIMING_H
#define HAL_TIMING_H

#include <stdint.h>

int64_t Timing_getTimeMs(void);   // monotonic milliseconds
void    Timing_sleepMs(int64_t ms);

#endif
