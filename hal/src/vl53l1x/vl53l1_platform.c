/**
  *
  * Copyright (c) 2023 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

  // Linux implementation by Carter, Nov 15, 2026 with hal/i2c_bus and hal/timing

#include "vl53l1_platform.h"
#include <string.h>
#include <time.h>
#include <math.h>
#include "hal/i2c_bus.h"
#include "hal/timing.h"

static inline uint8_t toLinuxAddr(uint16_t dev) {
	return (uint8_t)(dev >> 1);
}

int8_t VL53L1_WriteMulti( uint16_t dev, uint16_t index, uint8_t *pdata, uint32_t count) {
	
	return (int8_t)I2cBus_write16(toLinuxAddr(dev), index, pdata, count);
}

int8_t VL53L1_ReadMulti(uint16_t dev, uint16_t index, uint8_t *pdata, uint32_t count){
	return (int8_t)I2cBus_read16(toLinuxAddr(dev), index, pdata, count);
}

int8_t VL53L1_WrByte(uint16_t dev, uint16_t index, uint8_t data) {

	uint8_t buf[1];
	buf[0] = data;

	return (int8_t)I2cBus_write16(toLinuxAddr(dev), index, buf, 1);
}

int8_t VL53L1_WrWord(uint16_t dev, uint16_t index, uint16_t data) {

	uint8_t buf[2];
	buf[0] = (uint8_t)(data >> 8);
	buf[1] = (uint8_t)(data & 0xFF);

	return (int8_t)I2cBus_write16(toLinuxAddr(dev), index, buf, 2);
}

int8_t VL53L1_WrDWord(uint16_t dev, uint16_t index, uint32_t data) {

	uint8_t buf[4];
	buf[0] = (uint8_t)((data >> 24) & 0xFF);
	buf[1] = (uint8_t)((data >> 16) & 0xFF);
	buf[2] = (uint8_t)((data >> 8) & 0xFF);
	buf[3] = (uint8_t)(data & 0xFF);
	
	return (int8_t)I2cBus_write16(toLinuxAddr(dev), index, buf, 4);
}

int8_t VL53L1_RdByte(uint16_t dev, uint16_t index, uint8_t *data) {

	uint8_t buf[1];
	if (I2cBus_read16(toLinuxAddr(dev), index, buf, 1) < 0) {
		return -1;
	}

	*data = buf[0];

	return 0;
}

int8_t VL53L1_RdWord(uint16_t dev, uint16_t index, uint16_t *data) {

	uint8_t buf[2];
	if (I2cBus_read16(toLinuxAddr(dev), index, buf, 2) < 0) {
		return -1;
	}
	
	*data = (uint16_t)(((uint16_t)buf[0] << 8) | buf[1]);
	return 0;
}

int8_t VL53L1_RdDWord(uint16_t dev, uint16_t index, uint32_t *data) {

	uint8_t buf[4];
	if (I2cBus_read16(toLinuxAddr(dev), index, buf, 4) < 0) {
		return -1;
	}
	
	*data = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) | ((uint32_t)buf[2] << 8) | (uint32_t)buf[3];

	return 0;
}

int8_t VL53L1_WaitMs(uint16_t dev, int32_t wait_ms){
	(void)dev;
	Timing_sleepMs(wait_ms);
	return 0;
}
