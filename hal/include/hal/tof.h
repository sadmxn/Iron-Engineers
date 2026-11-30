// Header file for the implementation of the barbell's time of flight sensors
// Purpose of this module is to track the distace of the barbell during its journey
// distance will be measured in mm and I2cBus_init(1) must be called first

#ifndef HAL_TOF_H
#define HAL_TOF_H

#include <stdbool.h>
#include <stdint.h>

//  initializes the sensor and will return false on a failure
bool Tof_init(void);

// will read the distance of a measurement and will return true or false
// distance goes into *mm
// will only return true for a valid distance reading
bool Tof_readDistanceMm(uint16_t *mm);

// ends the reading of the sensor
void Tof_cleanup(void);

#endif