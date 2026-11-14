// i2c_bus.c
#include "hal/i2c_bus.h"

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static int s_fd = -1;

bool I2cBus_init(const char *busPath)
{
    pthread_mutex_lock(&s_lock);
    if (s_fd < 0) {
        s_fd = open(busPath ? busPath : I2C_BUS_DEFAULT_PATH, O_RDWR);
        if (s_fd < 0) {
            perror("I2cBus_init: open");
        }
    }
    bool ok = (s_fd >= 0);
    pthread_mutex_unlock(&s_lock);
    return ok;
}

void I2cBus_cleanup(void)
{
    pthread_mutex_lock(&s_lock);
    if (s_fd >= 0) {
        close(s_fd);
        s_fd = -1;
    }
    pthread_mutex_unlock(&s_lock);
}

bool I2cBus_write(uint8_t addr, const uint8_t *data, size_t len)
{
    pthread_mutex_lock(&s_lock);
    bool ok = (s_fd >= 0)
           && ioctl(s_fd, I2C_SLAVE, addr) >= 0
           && write(s_fd, data, len) == (ssize_t)len;
    pthread_mutex_unlock(&s_lock);
    return ok;
}

bool I2cBus_writeRead(uint8_t addr,
                      const uint8_t *tx, size_t txLen,
                      uint8_t *rx, size_t rxLen)
{
    struct i2c_msg msgs[2] = {
        { .addr = addr, .flags = 0,        .len = (uint16_t)txLen, .buf = (uint8_t *)tx },
        { .addr = addr, .flags = I2C_M_RD, .len = (uint16_t)rxLen, .buf = rx },
    };
    struct i2c_rdwr_ioctl_data xfer = { .msgs = msgs, .nmsgs = 2 };

    pthread_mutex_lock(&s_lock);
    bool ok = (s_fd >= 0) && ioctl(s_fd, I2C_RDWR, &xfer) >= 0;
    pthread_mutex_unlock(&s_lock);
    return ok;
}
