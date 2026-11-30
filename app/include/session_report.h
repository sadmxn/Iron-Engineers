// session_report.h
// Session summary written to a .txt file when the program stops (Ctrl+C or
// systemctl stop): date and time, reps, average tilt, average rep velocity and
// whether the reps were consistent, average back arch, and the session time.
//
// Everything is collected by main's loop (one thread), so there are no locks,
// and nothing is allocated, so there is nothing to free.
//
// Use:  SessionReport_start() once before the main loop,
//       SessionReport_sample() every pass of the loop,
//       SessionReport_write() once after the other modules are cleaned up.
//
// The file is session_YYYY-MM-DD_HH-MM-SS.txt in $BENCH_REPORT_DIR if set,
// otherwise next to the program, then /var/lib/bench_analyzer, then /tmp
// (the first folder it can write to). The same summary is printed to stdout.
#ifndef SESSION_REPORT_H
#define SESSION_REPORT_H

#include "motion.h"
#include "shared_state.h"

#include <stdbool.h>
#include <stdint.h>

void SessionReport_start(int64_t nowMs);
void SessionReport_sample(const BenchState *s, const MotionStatus *m, bool haveVision, int64_t nowMs);

// Writes the file and prints the summary. Returns false if no folder could be
// written to (the summary is still printed).
bool SessionReport_write(int64_t nowMs);

#endif
