// test for the time of flight sensor

#include <stdio.h>
#include "hal/i2c_bus.h"
#include "hal/tof.h"
#include "hal/timing.h"

int main(void) {
    printf("Initializing I2C bus 1...\n");
    if (!I2cBus_init(1)) {
        fprintf(stderr, "Failed to initialize I2C bus 1\n");
        return 1;
    }

    printf("Initializing Time of Flight Sensor...\n");
    if (!Tof_init()) {
        fprintf(stderr, "Failed to initialize ToF sensor\n");
        I2cBus_cleanup();
        return 1;
    }

    printf("Beginning measurements of 250 samples\n");
    for (int i = 0; i < 250; i++) {
        uint16_t mm = 0;
        if (Tof_readDistanceMm(&mm)) {
            printf("Sample %2d: %u mm\n", i, mm);
        } else {
            printf("Sample %2d: [Read failed or out of range (255)]\n", i);
        }
        Timing_sleepMs(100);
    }

    printf("Cleaning up the Time of Flight Sensor and I2C bus...\n");
    Tof_cleanup();
    I2cBus_cleanup();
    printf("Test completed successfully\n");
    return 0;
}