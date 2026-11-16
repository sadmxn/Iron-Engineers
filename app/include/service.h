// service.h  (Aseem)
// Talks to systemd when bench_analyzer runs as the bench_analyzer service
// (Type=notify, WatchdogSec=10 in deploy/bench_analyzer.service). Every
// function does nothing when the program is run by hand.
//
// The watchdog chain on the BeagleY-AI:
//   bench_analyzer --"WATCHDOG=1"--> systemd --pets--> hardware watchdog
// If bench_analyzer stops sending WATCHDOG=1 for WatchdogSec, systemd kills
// and restarts it. If systemd or the kernel hangs, the hardware watchdog
// (K3 RTI, 60 s) resets the board. systemd holds /dev/watchdog because the
// K3 RTI can't be stopped once opened (nowayout), so no other program may.
#ifndef SERVICE_H
#define SERVICE_H

#include <stdbool.h>

bool Service_isWatched(void);          // true if systemd expects WATCHDOG=1 pings
int  Service_watchdogTimeoutMs(void);  // WatchdogSec in ms (0 if not watched)

void Service_ready(void);              // "READY=1": start-up finished
void Service_ping(void);               // "WATCHDOG=1": still healthy
void Service_stopping(void);           // "STOPPING=1": shutting down

#endif
