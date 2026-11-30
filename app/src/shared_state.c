// shared_state.c
#include "shared_state.h"

#include <pthread.h>
#include <string.h>

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static BenchState s_state;
static BenchSettings s_settings;
static SetSummary s_lastSet;

void SharedState_init(void)
{
    pthread_mutex_lock(&s_lock);
    memset(&s_state, 0, sizeof(s_state));
    s_state.bar_height_mm = -1;
    s_state.session_mode = SESSION_IDLE;
    s_state.running = true;
    s_settings.pin_alarm_s = SETTINGS_DEFAULT_PIN_ALARM_S;
    s_settings.velocity_loss_pct = SETTINGS_DEFAULT_VEL_LOSS_PCT;
    s_settings.arch_limit_deg = SETTINGS_DEFAULT_ARCH_LIMIT_DEG;
    s_settings.tilt_limit_deg = SETTINGS_DEFAULT_TILT_LIMIT_DEG;
    memset(&s_lastSet, 0, sizeof(s_lastSet));
    pthread_mutex_unlock(&s_lock);
}

void SharedState_cleanup(void) {}

void SharedState_get(BenchState *out)
{
    pthread_mutex_lock(&s_lock);
    *out = s_state;
    pthread_mutex_unlock(&s_lock);
}

// ---------- original setters ----------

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

// ---------- added Nov 12 ----------

void SharedState_setLastRepPeak(double peak_mps)
{
    pthread_mutex_lock(&s_lock);
    s_state.last_rep_peak_mps = peak_mps;
    s_state.rep_peak_count++;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_setMarkersVisible(bool visible)
{
    pthread_mutex_lock(&s_lock);
    s_state.markers_visible = visible;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_setSessionMode(SessionMode mode)
{
    pthread_mutex_lock(&s_lock);
    s_state.session_mode = mode;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_setWarnings(bool tilt, bool posture, bool velocityLoss)
{
    pthread_mutex_lock(&s_lock);
    s_state.tilt_warning = tilt;
    s_state.posture_warning = posture;
    s_state.velocity_loss_warning = velocityLoss;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_setRunning(bool running)
{
    pthread_mutex_lock(&s_lock);
    s_state.running = running;
    pthread_mutex_unlock(&s_lock);
}

bool SharedState_isRunning(void)
{
    pthread_mutex_lock(&s_lock);
    bool running = s_state.running;
    pthread_mutex_unlock(&s_lock);
    return running;
}

// ---------- added Nov 14 ----------

void SharedState_getSettings(BenchSettings *out)
{
    pthread_mutex_lock(&s_lock);
    *out = s_settings;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_setSettings(const BenchSettings *in)
{
    pthread_mutex_lock(&s_lock);
    s_settings = *in;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_setLastSet(const SetSummary *in)
{
    pthread_mutex_lock(&s_lock);
    s_lastSet = *in;
    pthread_mutex_unlock(&s_lock);
}

void SharedState_getLastSet(SetSummary *out)
{
    pthread_mutex_lock(&s_lock);
    *out = s_lastSet;
    pthread_mutex_unlock(&s_lock);
}
