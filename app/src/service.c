// service.c  (Aseem)
// Minimal sd_notify(): systemd puts a Unix socket path in $NOTIFY_SOCKET and
// the watchdog period in $WATCHDOG_USEC; we send it short text datagrams.
// Written by hand so the build doesn't need libsystemd for the board.
#define _GNU_SOURCE
#include "service.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static bool sendToSystemd(const char *msg)
{
    const char *path = getenv("NOTIFY_SOCKET");
    if (path == NULL || path[0] == '\0') {
        return false;                       // not started by systemd
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    size_t len = strlen(path);
    if (len >= sizeof(addr.sun_path) || (path[0] != '/' && path[0] != '@')) {
        return false;
    }
    memcpy(addr.sun_path, path, len);
    if (addr.sun_path[0] == '@') {
        addr.sun_path[0] = '\0';            // abstract socket
    }

    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return false;
    }
    socklen_t addrLen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len);
    ssize_t n = sendto(fd, msg, strlen(msg), MSG_NOSIGNAL,
                       (const struct sockaddr *)&addr, addrLen);
    close(fd);

    if (n != (ssize_t)strlen(msg)) {
        static bool warned = false;
        if (!warned) {
            perror("Service: sending to systemd failed");
            warned = true;
        }
        return false;
    }
    return true;
}

int Service_watchdogTimeoutMs(void)
{
    const char *usec = getenv("WATCHDOG_USEC");
    if (usec == NULL || getenv("NOTIFY_SOCKET") == NULL) {
        return 0;
    }
    // systemd also sets WATCHDOG_PID; the pings must come from that process.
    const char *pid = getenv("WATCHDOG_PID");
    if (pid != NULL && atol(pid) != (long)getpid()) {
        return 0;
    }
    long long us = atoll(usec);
    return (us > 0) ? (int)(us / 1000) : 0;
}

bool Service_isWatched(void)
{
    return Service_watchdogTimeoutMs() > 0;
}

void Service_ready(void)
{
    sendToSystemd("READY=1");
}

void Service_ping(void)
{
    sendToSystemd("WATCHDOG=1");
}

void Service_stopping(void)
{
    sendToSystemd("STOPPING=1");
}
