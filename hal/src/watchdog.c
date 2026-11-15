// watchdog.c  (Aseem)
// Linux watchdog API: open() starts it, write() pets it, writing 'V' just
// before close() asks the driver to stop it (the "magic close").
#define _POSIX_C_SOURCE 200809L
#include "hal/watchdog.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/watchdog.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int s_fd = -1;
static int s_timeoutS = -1;

bool Watchdog_init(const char *device, int wantTimeoutS)
{
    if (s_fd >= 0) {
        return true;
    }
    if (device == NULL) {
        device = WATCHDOG_DEVICE;
    }

    s_fd = open(device, O_WRONLY | O_CLOEXEC);
    if (s_fd < 0) {
        int err = errno;
        if (err == ENOENT) {
            fprintf(stderr, "Watchdog: %s does not exist (no hardware watchdog)\n", device);
        } else if (err == EBUSY) {
            fprintf(stderr, "Watchdog: %s is already in use by another program "
                    "(check: sudo find /proc/[0-9]*/fd -lname '/dev/watchdog*')\n", device);
        } else if (err == EACCES || err == EPERM) {
            fprintf(stderr, "Watchdog: no permission for %s (run with sudo)\n", device);
        } else {
            fprintf(stderr, "Watchdog: can't open %s: %s\n", device, strerror(err));
        }
        return false;
    }

    if (wantTimeoutS > 0) {
        int t = wantTimeoutS;
        if (ioctl(s_fd, WDIOC_SETTIMEOUT, &t) != 0 && errno != EOPNOTSUPP && errno != EINVAL) {
            fprintf(stderr, "Watchdog: WDIOC_SETTIMEOUT: %s\n", strerror(errno));
        }
    }

    int t = -1;
    if (ioctl(s_fd, WDIOC_GETTIMEOUT, &t) == 0) {
        s_timeoutS = t;
    }

    struct watchdog_info info;
    memset(&info, 0, sizeof(info));
    const char *name = "unknown";
    if (ioctl(s_fd, WDIOC_GETSUPPORT, &info) == 0 && info.identity[0] != '\0') {
        name = (const char *)info.identity;
    }

    Watchdog_pet();
    if (s_timeoutS > 0) {
        printf("Watchdog: %s armed (%s), reboots after %d s without a pet\n",
               device, name, s_timeoutS);
    } else {
        printf("Watchdog: %s armed (%s), timeout unknown\n", device, name);
    }
    return true;
}

void Watchdog_pet(void)
{
    if (s_fd < 0) {
        return;
    }
    // The kernel delays pets that arrive too early for windowed watchdogs
    // (like the K3 RTI), so calling this often is safe.
    if (write(s_fd, "w", 1) != 1) {
        static bool warned = false;
        if (!warned) {
            fprintf(stderr, "Watchdog: pet failed: %s\n", strerror(errno));
            warned = true;
        }
    }
}

int Watchdog_getTimeoutS(void)
{
    return s_timeoutS;
}

bool Watchdog_isOpen(void)
{
    return s_fd >= 0;
}

void Watchdog_cleanup(void)
{
    if (s_fd < 0) {
        return;
    }
    if (write(s_fd, "V", 1) != 1) {
        fprintf(stderr, "Watchdog: magic close failed: %s\n", strerror(errno));
    }
    close(s_fd);
    s_fd = -1;
    printf("Watchdog: closed cleanly\n");
}
