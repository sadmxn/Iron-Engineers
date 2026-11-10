// gpio.h
// Thin wrapper over libgpiod 2.x. Lines are found by name (e.g. "GPIO5"),
// the same names `gpioinfo` prints, so no chip/offset numbers are hard-coded.
#ifndef HAL_GPIO_H
#define HAL_GPIO_H

#include <stdbool.h>

typedef struct GpioLine GpioLine;

// Returns NULL on failure (prints the reason).
GpioLine *Gpio_openOutput(const char *name, bool initialHigh);
GpioLine *Gpio_openInput(const char *name, bool pullUp);

// Returns 1 (high), 0 (low), or -1 on error.
int  Gpio_read(GpioLine *line);
void Gpio_write(GpioLine *line, bool high);
void Gpio_close(GpioLine *line);

#endif
