#include "hal/tof.h"
#include "VL53L1X_api.h"
#include "hal/timing.h"
#include <assert.h>
#include <stdio.h>

#define TOF_I2C_ADDR 0x52           // ST's 8-bit address shifted to 0x29
#define TOF_TIMING_BUDGET_MS 50     // timing budget: 50 ms
#define TOF_INTER_MEAS_MS 50        // Inter-measurement period (will be >= timing budget)
#define TOF_BOOT_TIMEOUT_MS 1000     // Max wait time for a sensor to boot

static bool s_isInitialized = false;

bool Tof_init(void) {
    assert(!s_isInitialized);

    uint8_t bootState = 0;
    int elapsedMs = 0;
    const int pollIntervalMs = 5;

    while (bootState == 0) {
        if (VL53L1X_BootState(TOF_I2C_ADDR, &bootState) != 0 || bootState == 0) {
            Timing_sleepMs(pollIntervalMs);
            elapsedMs += pollIntervalMs;
            if (elapsedMs >= TOF_BOOT_TIMEOUT_MS) {
                fprintf(stderr, "Error: Boot timeout of VL53L1X has been reached.\n");
                return false;
            }
        }
    }

    int status = 0;
    // initializing sensor
    status = VL53L1X_SensorInit(TOF_I2C_ADDR);
    if (status != 0) {
        fprintf(stderr, "Error: VL53L1X_SensorInit failed with status %d\n", status);
        return false;
    }

    // setting distance mode (2: Long range, up to 4m)
    status = VL53L1X_SetDistanceMode(TOF_I2C_ADDR, 2);
    if (status != 0) {
        fprintf(stderr, "Error: VL53L1X_SetDistanceMode failed with status %d\n", status);
        return false;
    }  
    
    // set the timing budget
    status = VL53L1X_SetTimingBudgetInMs(TOF_I2C_ADDR, TOF_TIMING_BUDGET_MS);
    if (status != 0) {
        fprintf(stderr, "Error: VL53L1X_SetTimingBudgetInMs failed with status %d\n", status);
        return false;
    }

    // set the inter-measurement period
    status = VL53L1X_SetInterMeasurementInMs(TOF_I2C_ADDR, TOF_INTER_MEAS_MS);
    if (status != 0) {
        fprintf(stderr, "Error: VL53L1X_SetInterMeasurementInMs failed with status %d\n", status);
        return false;
    }

    // begin ranging
    status = VL53L1X_StartRanging(TOF_I2C_ADDR);
    if (status != 0) {
        fprintf(stderr, "Error: VL53L1X_StartRanging failed with status %d\n", status);
        return false;
    }
    
    s_isInitialized = true;
    return true;
}

bool Tof_readDistanceMm(uint16_t *mm) {
    assert(s_isInitialized);
    assert(mm != NULL);
    uint8_t dataReady = 0;
    int elapsedMs = 0;
    const int timeoutMs = TOF_TIMING_BUDGET_MS * 2;
    const int pollIntervals = 2;

    while (dataReady == 0) {
        if (VL53L1X_CheckForDataReady(TOF_I2C_ADDR, &dataReady) != 0 || dataReady != 1) {
            Timing_sleepMs(pollIntervals); 
            elapsedMs += pollIntervals;
            if (elapsedMs >= timeoutMs) {
                return false;
            }
        }
    }

    uint8_t rangeStatus = 255;
    uint16_t distance = 0;

    int statusRange = VL53L1X_GetRangeStatus(TOF_I2C_ADDR, &rangeStatus);
    int statusDist = VL53L1X_GetDistance(TOF_I2C_ADDR, &distance);

    VL53L1X_ClearInterrupt(TOF_I2C_ADDR);

    // 0 is a valid reading
    if (statusRange != 0 || statusDist != 0 || rangeStatus != 0) {
        return false;
    }

    *mm = distance;
    return true;
}

void Tof_cleanup(void) {
    assert(s_isInitialized);
    VL53L1X_StopRanging(TOF_I2C_ADDR);
    s_isInitialized = false; 
}
