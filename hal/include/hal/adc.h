// adc.h
// HAL module for the MCP3208 analog-to-digital converter, accessed over SPI.
// Reads the raw 12-bit value (0 to ADC_MAX_RAW_VALUE) from any ADC channel.
#ifndef ADC_H
#define ADC_H

#define ADC_MAX_RAW_VALUE 4095
#define ADC_NUM_CHANNELS  8

void Adc_init(void);
int  Adc_readChannel(int channel);
void Adc_cleanup(void);

#endif