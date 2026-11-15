// i2c_test.c
// reads the VL53L1X model ID register (0x010F) at address 0x29 on I2C bus 1
// throught the shared i2c_bus  module. 
// Expecting the output: 0xea 0xcc

#include <stdio.h>
#include <stdint.h>
#include "hal/i2c_bus.h"

int main(void) {

if (!I2cBus_init(1)) {
    fprintf(stderr, "Error: Failed to initialize the I2C bus 1\n");
    return 1;
}

uint8_t data[2] = {0};
int result = I2cBus_read16(0x29, 0x010F, data, 2);

printf("Return: %d | Data: 0x%02x 0x%02x\n", result, data[0], data[1]);

I2cBus_cleanup();

return 0;
}