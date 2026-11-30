// shared_state.h
// Latest readings from every producer thread, behind one mutex.
// Producers call a setter; session/display/logger call SharedState_get().
// (Aseem owns this file; agree on changes as a group.)
//
// Nov 12 (Aseem): additions only. Every original field and setter is
// unchanged, so code already calling SharedState_setMotion() etc. still builds.
#ifndef SHARED_STATE_H
#define SHARED_STATE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {   // so C++ code (vision.cpp) can call these too
#endif

// Where the bar is. The session works it out from the ToF sensor. (This enum used
// to live in vision.h: the camera no longer tracks the bar, only the back arch.)
typedef enum {
    ZONE_UNKNOWN = 0,     // no reading yet
    ZONE_ABOVE_RACK,
    ZONE_MID,
    ZONE_BELOW_CHEST
} BarZone;

typedef enum {
    SESSION_IDLE = 0,    // racked, waiting for unrack
    SESSION_ACTIVE,      // unracked, counting reps
    SESSION_PIN_ALARM,   // stuck in chest zone past the threshold
    SESSION_DONE         // auto-standby: set finished and saved
} SessionMode;

typedef struct {
    // --- original fields ---
    double  velocity_mps;    // motion: current concentric velocity
    double  tilt_deg;        // motion: bar tilt from gravity
    int     bar_height_mm;   // tof: distance to bar
    BarZone bar_zone;        // unused: vision no longer reports a zone (always ZONE_UNKNOWN)
    double  arch_deg;        // vision: back arch angle, 0 = flat
    int     rep_count;       // session

    // --- added Nov 12 ---
    double      last_rep_peak_mps;   // motion: peak velocity of the last finished rep
    bool        markers_visible;     // vision: false -> don't trust arch_deg
    SessionMode session_mode;        // session
    bool        tilt_warning;        // session: uneven press
    bool        posture_warning;     // session: arch out of range
    bool        velocity_loss_warning; // session: rep much slower than the first
    bool        running;             // false once shutdown has been requested

    // --- added Nov 28 ---
    unsigned    rep_peak_count;      // +1 every time last_rep_peak_mps is set, so the
                                     // session can tell a new press from the old value
} BenchState;

void SharedState_init(void);
void SharedState_cleanup(void);
void SharedState_get(BenchState *out);   // copies the whole struct under the mutex

// --- original setters ---
void SharedState_setMotion(double velocity_mps, double tilt_deg);
void SharedState_setBarHeight(int mm);
void SharedState_setVision(BarZone zone, double arch_deg);
void SharedState_setRepCount(int reps);

// --- added Nov 12 ---
void SharedState_setLastRepPeak(double peak_mps);                    // Shawn
void SharedState_setMarkersVisible(bool visible);                    // Sadman
void SharedState_setSessionMode(SessionMode mode);                   // Carter
void SharedState_setWarnings(bool tilt, bool posture, bool velocityLoss); // Carter
void SharedState_setRunning(bool running);                           // main / signal handler
bool SharedState_isRunning(void);                                    // every thread loop

// --- added Nov 14: settings, changed from the joystick menu ---
// Carter/Sadman: read these with SharedState_getSettings() when deciding the
// pin alarm and the warnings, so the menu changes take effect live.
typedef struct {
    double pin_alarm_s;        // bar still in the chest zone this long -> pin alarm
    int    velocity_loss_pct;  // rep this % slower than the set's best rep -> warning
    double arch_limit_deg;     // arch above this -> posture warning
    double tilt_limit_deg;     // tilt above this -> tilt warning
} BenchSettings;

#define SETTINGS_DEFAULT_PIN_ALARM_S     3.0
#define SETTINGS_DEFAULT_VEL_LOSS_PCT    20
#define SETTINGS_DEFAULT_ARCH_LIMIT_DEG  30.0
#define SETTINGS_DEFAULT_TILT_LIMIT_DEG  5.0

void SharedState_getSettings(BenchSettings *out);
void SharedState_setSettings(const BenchSettings *in);                // menu

// --- added Nov 14: summary of the last finished set (menu "Last set") ---
// Carter: fill this in when a set ends (auto-standby) and call setLastSet().
typedef struct {
    bool   valid;          // false until the first set is finished
    int    reps;
    double best_mps;       // fastest rep peak velocity
    double avg_mps;        // average rep peak velocity
    double slowest_mps;    // slowest rep peak velocity
    int    duration_s;     // unrack to rack
} SetSummary;

void SharedState_setLastSet(const SetSummary *in);                    // Carter
void SharedState_getLastSet(SetSummary *out);                         // menu

#ifdef __cplusplus
}
#endif

#endif
