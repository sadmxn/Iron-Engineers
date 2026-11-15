// General purpose I2C bus communication module for linux
// using /dev/i2c-* interfaces
// All functions are thread safe as each one holds
// an internal mutex
// I2cBus_init must be called before anything else and 
// I2cBus_cleanup should be called last

#ifndef HAL_I2C_BUS_H
#define HAL_I2C_BUS_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

// Initializes the I2C bus, busNum is the bus number 
// returns false on fail and true for success
bool I2cBus_init(int busNum);

// Safely cleans up and closes the I2C bus, destroying the inner mutex
void I2cBus_cleanup(void);

// Writes the bytes starting at a 16-bit register address
// devAddr: 7-bit address of a device, regist: 16-bit register address
// data: Pointer to the data bytes, len: Number of bytes to write
// Return -1 on a fail and 0 on success
// Register Address is MSB first
int I2cBus_write16(uint8_t devAddr, uint16_t regist, const uint8_t *data, size_t len);

// Reads the bytes beginning at a 16-bit register address 
// devAddr: 7-bit address of a device, regist: 16-bit register address
// data: buffer that recieves the bytes read, len: Number of bytes to read
// Return -1 on a fail and 0 on success
// Register Address is MSB first
int I2cBus_read16(uint8_t devAddr, uint16_t regist, uint8_t *data, size_t len);

// Write the raw bytes which have no register address (devices like OLEDs)
// devAddr: 7-bit address of a device
// data: Pointer to the data bytes, len: Number of bytes to write
// Return -1 on a fail and 0 on success
// Register Address is MSB first 
int I2cBus_writeRaw(uint8_t devAddr, const uint8_t *data, size_t len);

#endif