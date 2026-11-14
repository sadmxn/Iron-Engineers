// i2c_bus.h
// One shared /dev/i2c-N handle behind a mutex, so the OLED (0x3C) and the
// VL53L1X ToF sensor (0x29) can be used from different threads without
// their transactions interleaving. Raw i2c-dev ioctl(), no libraries.
// (Aseem owns this file. Carter: use these calls in your ToF driver.)
#ifndef HAL_I2C_BUS_H
#define HAL_I2C_BUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define I2C_BUS_DEFAULT_PATH "/dev/i2c-1"   // header pins 3 (SDA) and 5 (SCL)

bool I2cBus_init(const char *busPath);      // safe to call more than once
void I2cBus_cleanup(void);

// Plain write: [data0, data1, ...] to the device.
bool I2cBus_write(uint8_t addr, const uint8_t *data, size_t len);

// Write then read with a repeated start (one combined transaction).
// For an 8-bit register: tx = {reg}, txLen = 1.
// For the VL53L1X 16-bit register: tx = {reg >> 8, reg & 0xFF}, txLen = 2.
bool I2cBus_writeRead(uint8_t addr,
                      const uint8_t *tx, size_t txLen,
                      uint8_t *rx, size_t rxLen);

#endif
