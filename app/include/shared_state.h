// shared_state.h
// Latest readings from every producer thread, behind one mutex.
// Producers call a setter; session/display/logger call SharedState_get().
// (Aseem owns this file; agree on changes as a group.)
#ifndef SHARED_STATE_H
#define SHARED_STATE_H

typedef enum {
    ZONE_UNKNOWN = 0,
    ZONE_RACK,
    ZONE_MIDDLE,
    ZONE_CHEST
} BarZone;

typedef struct {
    double  velocity_mps;    // motion: current concentric velocity
    double  tilt_deg;        // motion: bar tilt from gravity
    int     bar_height_mm;   // tof: distance to bar
    BarZone bar_zone;        // vision: rack / middle / chest
    double  arch_deg;        // vision: torso arch angle
    int     rep_count;       // session
} BenchState;

void SharedState_init(void);
void SharedState_cleanup(void);
void SharedState_get(BenchState *out);   // copies the whole struct under the mutex

void SharedState_setMotion(double velocity_mps, double tilt_deg);
void SharedState_setBarHeight(int mm);
void SharedState_setVision(BarZone zone, double arch_deg);
void SharedState_setRepCount(int reps);

#endif
