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

typedef enum {
    ZONE_UNKNOWN = 0,
    ZONE_RACK,
    ZONE_MIDDLE,
    ZONE_CHEST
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
    BarZone bar_zone;        // vision: rack / middle / chest
    double  arch_deg;        // vision: torso arch angle
    int     rep_count;       // session

    // --- added Nov 12 ---
    double      last_rep_peak_mps;   // motion: peak velocity of the last finished rep
    bool        markers_visible;     // vision: false -> don't trust arch_deg / bar_zone
    SessionMode session_mode;        // session
    bool        tilt_warning;        // session: uneven press
    bool        posture_warning;     // session: arch out of range
    bool        velocity_loss_warning; // session: rep much slower than the first
    bool        running;             // false once shutdown has been requested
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

#endif
