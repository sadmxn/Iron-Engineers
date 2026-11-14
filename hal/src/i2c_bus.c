// Implementation for the I2C bus communication module for linux

#include "hal/i2c_bus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <pthread.h>
#include <errno.h>

static int s_fd = -1;
static pthread_mutex_t s_mutex = PTHREAD_MUTEX_INITIALIZER;

#define MAX_LENGTH_WRITE 256

bool I2cBus_init(int busNum)
{
    pthread_mutex_lock(&s_mutex);

    if (s_fd >= 0)
    {
        pthread_mutex_unlock(&s_mutex);
        return false;
    }

    char path[64];
    snprintf(path, sizeof(path), "/dev/i2c-%d", busNum);

    s_fd = open(path, O_RDWR);
    if (s_fd < 0)
    {
        perror("I2cBus_init: Failed to open I2C bus");
        pthread_mutex_unlock(&s_mutex);
        return false;
    }

    pthread_mutex_unlock(&s_mutex);
    return true;
}

void I2cBus_cleanup(void)
{
    pthread_mutex_lock(&s_mutex);

    if (s_fd >= 0)
    {
        close(s_fd);
        s_fd = -1;
    }
    pthread_mutex_unlock(&s_mutex);
}

// ---------------------------------------------------------------------------
// Added by Aseem (Nov 14): bodies for the three functions declared in
// i2c_bus.h. Every transfer goes through I2C_RDWR with the device address in
// the message itself, so no I2C_SLAVE setting is shared between devices and
// the OLED (0x3C) and the ToF sensor (0x29) can't interfere with each other.
// ---------------------------------------------------------------------------

static int transfer(struct i2c_msg *msgs, unsigned int count)
{
    struct i2c_rdwr_ioctl_data xfer = { .msgs = msgs, .nmsgs = count };

    pthread_mutex_lock(&s_mutex);
    int result = -1;
    if (s_fd >= 0)
    {
        if (ioctl(s_fd, I2C_RDWR, &xfer) >= 0) {
            result = 0;
        }
        else {
            perror("I2cBus transfer: the ioctl I2C_RDWR failed");
        }
    }
    pthread_mutex_unlock(&s_mutex);
    return result;
}

int I2cBus_write16(uint8_t devAddr, uint16_t regist, const uint8_t *data, size_t len)
{
    if (len + 2 > MAX_LENGTH_WRITE || (len > 0 && data == NULL))
    {
        return -1;
    }
    uint8_t buf[MAX_LENGTH_WRITE];
    buf[0] = (uint8_t)(regist >> 8);      // register address, MSB first
    buf[1] = (uint8_t)(regist & 0xFF);
    if (len > 0)
    {
        memcpy(&buf[2], data, len);
    }
    struct i2c_msg msg = { .addr = devAddr, .flags = 0, .len = (uint16_t)(len + 2), .buf = buf };
    return transfer(&msg, 1);
}

int I2cBus_read16(uint8_t devAddr, uint16_t regist, uint8_t *data, size_t len)
{
    if (data == NULL || len == 0 || len > UINT16_MAX)
    {
        return -1;
    }
    uint8_t reg[2] = { (uint8_t)(regist >> 8), (uint8_t)(regist & 0xFF) };
    // Write the register address, then read with a repeated start (one transaction)
    struct i2c_msg msgs[2] = {
        { .addr = devAddr, .flags = 0,        .len = 2,             .buf = reg },
        { .addr = devAddr, .flags = I2C_M_RD, .len = (uint16_t)len, .buf = data },
    };
    return transfer(msgs, 2);
}

int I2cBus_writeRaw(uint8_t devAddr, const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0 || len > MAX_LENGTH_WRITE)
    {
        return -1;
    }
    uint8_t buf[MAX_LENGTH_WRITE];
    memcpy(buf, data, len);               // i2c_msg.buf is not const
    struct i2c_msg msg = { .addr = devAddr, .flags = 0, .len = (uint16_t)len, .buf = buf };
    return transfer(&msg, 1);
}
