// session_report.c  (Sadman)
// See session_report.h. Fed by main's loop at 20 Hz; written once at shutdown.
//
// Reps:     rep_count from the session thread. It goes back to 0 when a new set
//           starts, so every increase is added to a running total.
// Velocity: the peak upward velocity of each rep, from the motion module. A press
//           only "finishes" in motion.c once the bar has been held still at the top
//           (about 0.5 s), which is after the ToF counted the rep, so each counted
//           rep takes the next finished press within REP_VELOCITY_WAIT_MS. Reps done
//           without a pause at the top have no finished press and are left out.
// Tilt and arch: averaged while a set is running (bar off the rack). If no set
//           was ever detected (no ToF), they are averaged over the whole run instead.
#define _POSIX_C_SOURCE 200809L
#include "session_report.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define REP_VELOCITY_WAIT_MS  3000   // counted rep -> finished press must follow within this
#define CONSISTENT_CV_PCT     10.0   // rep-to-rep spread (coefficient of variation) allowed
#define FALLBACK_DIR          "/var/lib/bench_analyzer"

// Running sums for an average (no samples kept, so nothing to allocate).
typedef struct {
    double sum;
    double max;
    long   count;
} Average;

static void averageAdd(Average *a, double x)
{
    a->sum += x;
    if (a->count == 0 || x > a->max) {
        a->max = x;
    }
    a->count++;
}

static double averageOf(const Average *a)
{
    return (a->count > 0) ? a->sum / (double)a->count : 0.0;
}

static struct {
    bool    started;
    time_t  startWall;
    int64_t startMs;
    int64_t lastMs;

    // reps and sets
    int     totalReps;
    int     sets;
    int     lastRepCount;
    SessionMode lastMode;
    int64_t liftingMs;          // time with the bar off the rack

    // rep velocities (peak upward m/s)
    int     pendingReps;        // counted reps still waiting for their press to finish
    int64_t pendingSinceMs;
    int     usedMovement;       // motion movementCount already taken
    int     velCount;
    double  velSum;
    double  velSumSq;
    double  velBest;
    double  velSlowest;
    double  velFirst;
    double  velLast;

    // tilt (absolute degrees) and arch (degrees), while lifting and over the whole run
    Average tiltLifting, tiltAll;
    Average archLifting, archAll;
    long    liftingSamples;     // to say how often the back markers were seen
    bool    haveVision;
} s_r;

static bool isLifting(SessionMode m)
{
    return m == SESSION_ACTIVE || m == SESSION_PIN_ALARM;
}

void SessionReport_start(int64_t nowMs)
{
    memset(&s_r, 0, sizeof(s_r));
    s_r.started = true;
    s_r.startWall = time(NULL);
    s_r.startMs = nowMs;
    s_r.lastMs = nowMs;
    s_r.usedMovement = -1;      // set from the first motion sample
    s_r.lastMode = SESSION_IDLE;
}

static void addRepVelocity(double v)
{
    if (s_r.velCount == 0) {
        s_r.velBest = v;
        s_r.velSlowest = v;
        s_r.velFirst = v;
    }
    if (v > s_r.velBest) {
        s_r.velBest = v;
    }
    if (v < s_r.velSlowest) {
        s_r.velSlowest = v;
    }
    s_r.velLast = v;
    s_r.velSum += v;
    s_r.velSumSq += v * v;
    s_r.velCount++;
}

void SessionReport_sample(const BenchState *s, const MotionStatus *m, bool haveVision, int64_t nowMs)
{
    if (!s_r.started || s == NULL || m == NULL) {
        return;
    }
    s_r.haveVision = haveVision;
    if (s_r.usedMovement < 0) {
        s_r.usedMovement = m->movementCount;   // presses before the program started don't count
    }

    bool lifting = isLifting(s->session_mode);
    if (lifting && isLifting(s_r.lastMode)) {
        s_r.liftingMs += nowMs - s_r.lastMs;
    }
    if (s->session_mode == SESSION_ACTIVE && !isLifting(s_r.lastMode)) {
        s_r.sets++;                             // bar just came off the rack
    }

    // Reps: rep_count restarts at 0 for every set.
    if (s->rep_count > s_r.lastRepCount) {
        int newReps = s->rep_count - s_r.lastRepCount;
        s_r.totalReps += newReps;
        s_r.pendingReps += newReps;
        s_r.pendingSinceMs = nowMs;
        s_r.usedMovement = m->movementCount;   // only a press finishing after the count
    }
    s_r.lastRepCount = s->rep_count;

    // Rep velocity: the next press motion finishes after the rep was counted.
    if (s_r.pendingReps > 0) {
        if (m->movementCount != s_r.usedMovement) {
            s_r.usedMovement = m->movementCount;
            if (m->lastPeakUp_mps > 0.0) {
                addRepVelocity(m->lastPeakUp_mps);
            }
            s_r.pendingReps--;
            s_r.pendingSinceMs = nowMs;
        } else if (nowMs - s_r.pendingSinceMs > REP_VELOCITY_WAIT_MS) {
            s_r.pendingReps = 0;                // no pause at the top: not measured
        }
    }

    // Tilt and arch
    double tilt = fabs(s->tilt_deg);
    averageAdd(&s_r.tiltAll, tilt);
    if (lifting) {
        averageAdd(&s_r.tiltLifting, tilt);
        s_r.liftingSamples++;
    }
    if (haveVision && s->markers_visible) {
        averageAdd(&s_r.archAll, s->arch_deg);
        if (lifting) {
            averageAdd(&s_r.archLifting, s->arch_deg);
        }
    }

    s_r.lastMode = s->session_mode;
    s_r.lastMs = nowMs;
}

// ---------------------------------------------------------------- output

static void formatDuration(char *buf, size_t n, int64_t ms)
{
    long sec = (long)(ms / 1000);
    if (sec >= 3600) {
        snprintf(buf, n, "%ld h %02ld min %02ld s", sec / 3600, (sec / 60) % 60, sec % 60);
    } else if (sec >= 60) {
        snprintf(buf, n, "%ld min %02ld s", sec / 60, sec % 60);
    } else {
        snprintf(buf, n, "%ld s", sec);
    }
}

static void printSummary(FILE *out, int64_t endMs, time_t endWall, int velocityLossPct)
{
    struct tm startTm;
    struct tm endTm;
    localtime_r(&s_r.startWall, &startTm);
    localtime_r(&endWall, &endTm);
    char date[32], startTime[16], endTime[16], zone[16];
    strftime(date, sizeof date, "%A %Y-%m-%d", &startTm);
    strftime(startTime, sizeof startTime, "%H:%M:%S", &startTm);
    strftime(endTime, sizeof endTime, "%H:%M:%S", &endTm);
    strftime(zone, sizeof zone, "%Z", &startTm);

    char total[48], lifting[48];
    formatDuration(total, sizeof total, endMs - s_r.startMs);
    formatDuration(lifting, sizeof lifting, s_r.liftingMs);

    bool setSeen = (s_r.sets > 0);
    const Average *tilt = setSeen ? &s_r.tiltLifting : &s_r.tiltAll;
    const Average *arch = setSeen ? &s_r.archLifting : &s_r.archAll;
    const char *when = setSeen ? "while lifting" : "whole session, no set detected";

    fprintf(out, "Smart Bench Press Analyzer - session summary\n");
    fprintf(out, "============================================\n");
    fprintf(out, "Date              : %s\n", date);
    fprintf(out, "Start / end time  : %s - %s %s\n", startTime, endTime, zone);
    fprintf(out, "Bench session time: %s (program running)\n", total);
    fprintf(out, "Time lifting      : %s (bar off the rack)\n", lifting);
    fprintf(out, "\n");
    fprintf(out, "Number of reps    : %d in %d set%s\n", s_r.totalReps, s_r.sets, s_r.sets == 1 ? "" : "s");

    if (tilt->count > 0) {
        fprintf(out, "Average tilt      : %.1f deg (max %.1f deg, %s)\n",
                averageOf(tilt), tilt->max, when);
    } else {
        fprintf(out, "Average tilt      : no data\n");
    }

    if (s_r.velCount > 0) {
        double mean = s_r.velSum / s_r.velCount;
        fprintf(out, "Average velocity  : %.2f m/s peak per rep (%d of %d reps measured)\n",
                mean, s_r.velCount, s_r.totalReps);
        if (s_r.velCount >= 2) {
            double var = (s_r.velSumSq - s_r.velCount * mean * mean) / (s_r.velCount - 1);
            double cv = (mean > 0.0 && var > 0.0) ? 100.0 * sqrt(var) / mean : 0.0;
            double drop = (s_r.velBest > 0.0) ? 100.0 * (s_r.velBest - s_r.velSlowest) / s_r.velBest : 0.0;
            fprintf(out, "  best / slowest  : %.2f / %.2f m/s (slowest %.0f %% below best)\n",
                    s_r.velBest, s_r.velSlowest, drop);
            fprintf(out, "  first / last    : %.2f / %.2f m/s\n", s_r.velFirst, s_r.velLast);
            fprintf(out, "  rep-to-rep CV   : %.1f %%\n", cv);
            bool steady = (cv <= CONSISTENT_CV_PCT);
            bool noBigDrop = (drop <= (double)velocityLossPct);
            if (steady && noBigDrop) {
                fprintf(out, "  Reps consistent : YES (CV <= %.0f %%, slowest within %d %% of best)\n",
                        CONSISTENT_CV_PCT, velocityLossPct);
            } else {
                fprintf(out, "  Reps consistent : NO (%s%s%s)\n",
                        steady ? "" : "speed varied a lot from rep to rep",
                        (!steady && !noBigDrop) ? "; " : "",
                        noBigDrop ? "" : "slowest rep lost too much speed");
            }
        } else {
            fprintf(out, "  Reps consistent : not enough reps measured to judge (need 2)\n");
        }
    } else {
        fprintf(out, "Average velocity  : no data (no rep with a pause at the top was measured)\n");
    }

    if (!s_r.haveVision) {
        fprintf(out, "Average arch angle: no data (camera off)\n");
    } else if (arch->count > 0) {
        long base = setSeen ? s_r.liftingSamples : s_r.tiltAll.count;
        double seenPct = (base > 0) ? 100.0 * (double)arch->count / (double)base : 0.0;
        fprintf(out, "Average arch angle: %.1f deg (max %.1f deg, back markers seen %.0f %% of the time, %s)\n",
                averageOf(arch), arch->max, seenPct, when);
    } else {
        fprintf(out, "Average arch angle: no data (back markers never seen)\n");
    }
}

// Folder of the running program, or "" if unknown.
static void programDir(char *buf, size_t n)
{
    buf[0] = '\0';
    char path[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", path, sizeof path - 1);
    if (len <= 0) {
        return;
    }
    path[len] = '\0';
    char *slash = strrchr(path, '/');
    if (slash == NULL) {
        return;
    }
    *slash = '\0';
    snprintf(buf, n, "%s", (slash == path) ? "/" : path);
}

static FILE *openInFolder(const char *dir, const char *name, char *pathOut, size_t n)
{
    if (dir == NULL || dir[0] == '\0') {
        return NULL;
    }
    int len = snprintf(pathOut, n, "%s/%s", dir, name);
    if (len < 0 || (size_t)len >= n) {
        return NULL;
    }
    return fopen(pathOut, "w");
}

bool SessionReport_write(int64_t nowMs)
{
    if (!s_r.started) {
        return false;
    }
    time_t endWall = time(NULL);
    BenchSettings cfg;
    SharedState_getSettings(&cfg);

    struct tm startTm;
    localtime_r(&s_r.startWall, &startTm);
    char name[64];
    strftime(name, sizeof name, "session_%Y-%m-%d_%H-%M-%S.txt", &startTm);

    char exeDir[PATH_MAX];
    programDir(exeDir, sizeof exeDir);
    mkdir(FALLBACK_DIR, 0755);          // fine if it already exists or can't be made

    const char *dirs[] = { getenv("BENCH_REPORT_DIR"), exeDir, FALLBACK_DIR, "/tmp" };
    char path[PATH_MAX + 64];
    FILE *f = NULL;
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0] && f == NULL; i++) {
        f = openInFolder(dirs[i], name, path, sizeof path);
    }

    printf("\n");
    printSummary(stdout, nowMs, endWall, cfg.velocity_loss_pct);

    if (f == NULL) {
        fprintf(stderr, "Session summary: could not write %s anywhere (%s)\n", name, strerror(errno));
        return false;
    }
    printSummary(f, nowMs, endWall, cfg.velocity_loss_pct);
    bool ok = (ferror(f) == 0);
    if (fclose(f) != 0) {
        ok = false;
    }
    if (ok) {
        printf("Session summary saved to %s\n", path);
    } else {
        fprintf(stderr, "Session summary: error writing %s\n", path);
    }
    return ok;
}
