// accel.h
// HAL module for the ADXL335 3-axis analog accelerometer, read through the MCP3208 ADC.
// Returns raw ADC counts or acceleration in g. Knows nothing about bench press.
// Requires Adc_init() to be called before Accel_init().
#ifndef ACCEL_H
#define ACCEL_H

typedef struct {
    int x;
    int y;
    int z;
} AccelRaw;

typedef struct {
    double x;
    double y;
    double z;
} AccelG;

// Per-axis calibration, index 0 = X, 1 = Y, 2 = Z.
// g = (raw - offset) / countsPerG
typedef struct {
    double offset[3];
    double countsPerG[3];
} AccelCalibration;

void   Accel_init(void);
void   Accel_readRaw(AccelRaw *out);
void   Accel_rawToG(const AccelRaw *raw, AccelG *out);
void   Accel_readG(AccelG *out);
void   Accel_setCalibration(const AccelCalibration *cal);
void   Accel_getCalibration(AccelCalibration *out);
double Accel_magnitude(const AccelG *g);
void   Accel_getTilt(const AccelG *g, double *pitchDeg, double *rollDeg);
void   Accel_cleanup(void);

#endif