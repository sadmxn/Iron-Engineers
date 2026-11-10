// shared_state.c
#include "shared_state.h"

#include <pthread.h>
#include <string.h>

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static BenchState s_state;

void SharedState_init(void)
{
    pthread_mutex_lock(&s_lock);
    memset(&s_state, 0, sizeof(s_state));
    s_state.bar_height_mm = -1;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_cleanup(void) {}

void SharedState_get(BenchState *out)
{
    pthread_mutex_lock(&s_lock);
    *out = s_state;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_setMotion(double velocity_mps, double tilt_deg)
{
    pthread_mutex_lock(&s_lock);
    s_state.velocity_mps = velocity_mps;
    s_state.tilt_deg = tilt_deg;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_setBarHeight(int mm)
{
    pthread_mutex_lock(&s_lock);
    s_state.bar_height_mm = mm;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_setVision(BarZone zone, double arch_deg)
{
    pthread_mutex_lock(&s_lock);
    s_state.bar_zone = zone;
    s_state.arch_deg = arch_deg;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_setRepCount(int reps)
{
    pthread_mutex_lock(&s_lock);
    s_state.rep_count = reps;
    pthread_mutex_unlock(&s_lock);
}
