#include "session.h"
#include "shared_state.h"
#include "hal/tof.h"
#include "hal/buzzer.h"
#include "hal/buttons.h"
#include "hal/timing.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <math.h>

// Used in stage 1 and 2
#define LOOP_PERIOD_MS 50u
#define AUTO_STANDBY_MS 10000
#define DONE_DURATION_MS 5000
#define DEBOUNCE_COUNT 3

// ToF thresholds (mm)
// defining >= 300 mm as rack zone, <= 150 mm as chest zone
// depend on sensor mount geometry can be updated later

// Stage 2
#define RACK_THRESHOLD_MM 900 // Larsen's test 
#define CHEST_THRESHOLD_MM 800

// Stage 3 constants

#define PIN_STILL_MM 25
#define BEEP_REP_MS 80
#define BEEP_DONE_MS 300
#define ALARM_TOGGLE_MS 250

// stage 4 constants

#define BEEP_WARN_MS 60

// stage 3 statics

static int64_t s_chest_enter_ms = 0;
static int s_chest_height_mm = 0;
static bool s_alarm_buzz_on = false;
static int64_t s_alarm_toggle_ms = 0;

static SessionMode s_mode = SESSION_IDLE;
static BarZone s_stable_zone = ZONE_UNKNOWN;
static BarZone s_candidate_zone = ZONE_UNKNOWN;
static int s_candidate_count = 0;

static int s_reps = 0;
static bool s_went_down = false;

static int64_t s_set_start_ms = 0;
static int64_t s_rack_enter_ms = 0;
static int64_t s_done_start_ms = 0;

static pthread_t s_thread_id; 
static atomic_bool s_stop_flag = false;
static bool s_isRunning = false;

// stage 4 statics

static double s_best_mps = 0.0;
static double s_slowest_mps = 0.0;
static double s_sum_mps = 0.0;
static int s_peak_count = 0;
static bool s_vel_loss = false;
static bool s_prev_tilt = false;
static bool s_prev_posture = false;
static bool s_prev_vloss = false;

// Rep velocity: the ToF counts a rep partway up the press, but motion only
// publishes the press's peak velocity once the bar is held still at the top
// (about 0.5 s later). So a counted rep waits for the next published peak.
#define REP_PEAK_WAIT_MS 3000   // no peak by then (no pause at the top): rep not measured
static bool s_peak_pending = false;
static unsigned s_peak_seen = 0;      // rep_peak_count when the rep was counted
static int64_t s_peak_pending_ms = 0;


// hardware availability 
static bool s_have_tof = false;
static bool s_have_buzzer = false;
static bool s_have_buttons = false;


static atomic_uint s_loop_count = 0;

static void *session_thread_ftn(void *arg);

// Helper functions
static BarZone zoneFromTof(int mm);
static BarZone pickZone(const BenchState *s);
static void updateStableZone(BarZone raw);
static void stepStateMachine(int64_t nowMs, bool startPressed, const BenchState *s, const BenchSettings *cfg);
static void beep(int ms);
static void saveSetSummary(int64_t nowMs);
static void recordRepPeak(double peak, const BenchSettings *cfg);
static void collectPendingPeak(int64_t nowMs, const BenchState *s, const BenchSettings *cfg);

static void beep(int ms) {
    if (s_have_buzzer) {
        Buzzer_beepMs(ms);
    }
}

static void saveSetSummary(int64_t nowMs) {
    SetSummary sum = {0};
    sum.valid = true;
    sum.reps = s_reps;
    sum.best_mps = s_best_mps;
    sum.slowest_mps = s_slowest_mps;
    sum.avg_mps = (s_peak_count > 0) ? (s_sum_mps / (double)s_peak_count) : 0.0;
    sum.duration_s = (int)((nowMs - s_set_start_ms) / 1000);
    SharedState_setLastSet(&sum);
}

// Adds one rep's peak velocity to the set's stats and updates the velocity-loss flag.
static void recordRepPeak(double peak, const BenchSettings *cfg) {
    if (peak <= 0.0) {
        return;
    }
    s_peak_count++;
    s_sum_mps += peak;

    if (s_peak_count == 1) {
        s_best_mps = peak;
        s_slowest_mps = peak;
    }
    else {
        if (peak > s_best_mps) {
            s_best_mps = peak;
        }
        if (peak < s_slowest_mps) {
            s_slowest_mps = peak;
        }
    }
    double velLossPct = (cfg != NULL) ? cfg->velocity_loss_pct : 0.0;
    s_vel_loss = (peak < (s_best_mps * (1.0 - (velLossPct / 100.0))));
}

// Takes the peak motion published after the last counted rep, or gives up after
// REP_PEAK_WAIT_MS.
static void collectPendingPeak(int64_t nowMs, const BenchState *s, const BenchSettings *cfg) {
    if (!s_peak_pending || s == NULL) {
        return;
    }
    if (s->rep_peak_count != s_peak_seen) {
        recordRepPeak(s->last_rep_peak_mps, cfg);
        s_peak_pending = false;
    }
    else if ((nowMs - s_peak_pending_ms) >= REP_PEAK_WAIT_MS) {
        s_peak_pending = false;
    }
}

// STAGE 1

bool Session_init(bool haveTof, bool haveBuzzer, bool haveButtons) {
    s_have_tof = haveTof;
    s_have_buzzer = haveBuzzer;
    s_have_buttons = haveButtons;

    s_stop_flag = false;

    int a = pthread_create(&s_thread_id, NULL, session_thread_ftn, NULL);
    if (a != 0) {
        fprintf(stderr, "pthread_create failed \n");
        return false;
    }
    s_isRunning = true;
    return true; 
}

static void *session_thread_ftn(void *arg) {
    (void)arg;
    while (SharedState_isRunning() && !atomic_load(&s_stop_flag)) {
        uint64_t start_ms = Timing_getTimeMs();

        atomic_fetch_add(&s_loop_count, 1u);

        if (s_have_tof) {
            uint16_t dist_mm = 0;
            if (Tof_readDistanceMm(&dist_mm)) {
                SharedState_setBarHeight((int)dist_mm);
            }
        }

        BenchState s;
        SharedState_get(&s);

        BenchSettings cfg;
        SharedState_getSettings(&cfg);

        updateStableZone(pickZone(&s));

        bool startPressed = s_have_buttons && Buttons_wasPressed(BUTTON_START);
        stepStateMachine((int64_t)Timing_getTimeMs(), startPressed, &s, &cfg);

        bool tilt = false;
        bool posture = false;
        bool vloss = false;

        if (s_mode == SESSION_ACTIVE) {
            tilt = fabs(s.tilt_deg) > cfg.tilt_limit_deg;
            posture = s.markers_visible && (s.arch_deg > cfg.arch_limit_deg);
            vloss = s_vel_loss;
        }

        if ((tilt && !s_prev_tilt) || (posture && !s_prev_posture) || (vloss && !s_prev_vloss)) {
            beep(BEEP_WARN_MS);
            Timing_sleepMs(BEEP_WARN_MS);
            beep(BEEP_WARN_MS);
        }

        s_prev_tilt = tilt;
        s_prev_posture = posture;
        s_prev_vloss = vloss;

        SharedState_setWarnings(tilt, posture, vloss);

        SharedState_setSessionMode(s_mode);
        SharedState_setRepCount(s_reps);

        uint64_t elapsed_ms = Timing_getTimeMs() - start_ms;
        if (elapsed_ms < LOOP_PERIOD_MS) {
            Timing_sleepMs((uint32_t)(LOOP_PERIOD_MS - elapsed_ms));
        }
    }
    return NULL;
}

void Session_cleanup(void) {
    if (!s_isRunning) {
        return;
    }

    atomic_store(&s_stop_flag, true);
    pthread_join(s_thread_id, NULL);
    s_isRunning = false;

    if (s_have_buzzer) {
        Buzzer_off();
    }
}

uint32_t Session_getLoopCount(void) {
    return (uint32_t)atomic_load(&s_loop_count);
}

// Stage 2

static BarZone zoneFromTof(int mm) {
    if (mm < 0) {
        return ZONE_UNKNOWN;
    }
    else if (mm >= RACK_THRESHOLD_MM) {
        return ZONE_ABOVE_RACK;
    }
    else if (mm <= CHEST_THRESHOLD_MM) {
        return ZONE_BELOW_CHEST;
    }
    else {
        return ZONE_MID;
    }
}

// The bar zone comes from the ToF sensor only. The camera's zone used to be
// preferred here whenever it saw the bar marker; its pixel lines did not line
// up with the ToF thresholds, so the two sources took turns and reps were
// miscounted. Vision now measures the arch only.
static BarZone pickZone(const BenchState *s) {
    if (s_have_tof && s != NULL) {
        return zoneFromTof(s->bar_height_mm);
    }
    return ZONE_UNKNOWN;
}

static void updateStableZone(BarZone raw) {
    if (raw == ZONE_UNKNOWN) {
        return;
    }
    if (raw == s_candidate_zone) {
        s_candidate_count++;
    }
    else {
        s_candidate_zone = raw;
        s_candidate_count = 1;
    }
    if (s_candidate_count >= DEBOUNCE_COUNT) {
        s_stable_zone = s_candidate_zone;
    }
}

static void stepStateMachine(int64_t nowMs, bool startPressed, const BenchState *s, const BenchSettings *cfg) {
    switch (s_mode) {
        case SESSION_IDLE: {
            bool barOffRack = (s_stable_zone != ZONE_UNKNOWN && s_stable_zone != ZONE_ABOVE_RACK);
            if (startPressed || barOffRack) {
                s_mode = SESSION_ACTIVE;
                s_reps = 0;
                s_went_down = false;
                s_rack_enter_ms = 0;
                s_set_start_ms = nowMs;
                s_chest_enter_ms = 0;
                s_best_mps = 0.0;
                s_slowest_mps = 0.0;
                s_sum_mps = 0.0;
                s_peak_count = 0;
                s_vel_loss = false;
                s_peak_pending = false;
            }
            break;
        }
        case SESSION_ACTIVE: {
            collectPendingPeak(nowMs, s, cfg);
            if (s_stable_zone == ZONE_BELOW_CHEST) {
                s_went_down = true;
            }
            else if (s_stable_zone == ZONE_ABOVE_RACK && s_went_down) {
                s_reps++;
                // The press is still going: its peak arrives when the bar stops at the top.
                s_peak_pending = true;
                s_peak_seen = (s != NULL) ? s->rep_peak_count : 0;
                s_peak_pending_ms = nowMs;
                s_went_down = false;
                beep(BEEP_REP_MS);
            }

            if (s_stable_zone == ZONE_BELOW_CHEST) {
                int heightMm = (s != NULL) ? s->bar_height_mm : 0;
                int64_t pinTimeoutMs = (cfg != NULL) ? (int64_t)(cfg->pin_alarm_s * 1000) : (int64_t)(SETTINGS_DEFAULT_PIN_ALARM_S * 1000);

                if (s_chest_enter_ms == 0) {
                    s_chest_enter_ms = nowMs;
                    s_chest_height_mm = heightMm;
                }
                else if (s_have_tof && abs(heightMm - s_chest_height_mm) > PIN_STILL_MM) {
                    s_chest_enter_ms = nowMs;
                    s_chest_height_mm = heightMm;
                }
                else if ((nowMs - s_chest_enter_ms) >= pinTimeoutMs) {
                    s_mode = SESSION_PIN_ALARM;
                    if(s_have_buzzer) {
                        Buzzer_on();
                    }
                    s_alarm_buzz_on = true;
                    s_alarm_toggle_ms = nowMs;
                    s_chest_enter_ms = 0;
                    break;
                }
            }
                else {
                    s_chest_enter_ms = 0;
                }
                if (s_stable_zone == ZONE_ABOVE_RACK) {
                    if (s_rack_enter_ms == 0) {
                        s_rack_enter_ms = nowMs;
                    }
                    else if ((nowMs - s_rack_enter_ms) >= AUTO_STANDBY_MS) {
                        s_mode = SESSION_DONE;
                        saveSetSummary(nowMs - AUTO_STANDBY_MS);
                        s_done_start_ms = nowMs;
                        s_rack_enter_ms = 0;
                        beep(BEEP_DONE_MS);
                    }
                } else {
                    s_rack_enter_ms = 0;
                }
                break;
            }

            case SESSION_PIN_ALARM: {
                collectPendingPeak(nowMs, s, cfg);
                if ((nowMs - s_alarm_toggle_ms) >= ALARM_TOGGLE_MS) {
                    s_alarm_buzz_on = !s_alarm_buzz_on;
                    if (s_have_buzzer) {
                        if (s_alarm_buzz_on) {
                        Buzzer_on();
                    }
                    else {
                        Buzzer_off();
                    }
                }
                s_alarm_toggle_ms = nowMs;
            }

            if (s_stable_zone == ZONE_ABOVE_RACK) {
                if (s_have_buzzer) {
                    Buzzer_off();
                }
                    s_alarm_buzz_on = false;
                    s_mode = SESSION_DONE;
                    saveSetSummary(nowMs);
                    s_done_start_ms = nowMs;

            } 
            break;
        }
        case SESSION_DONE: {
            if ((nowMs - s_done_start_ms) >= DONE_DURATION_MS) {
                s_mode = SESSION_IDLE;
            }
            break;
        }
        default:
            s_mode = SESSION_IDLE;
            break;
    }
}

