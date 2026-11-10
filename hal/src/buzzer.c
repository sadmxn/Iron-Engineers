// buzzer.c
#include "hal/buzzer.h"
#include "hal/gpio.h"
#include "hal/timing.h"

#include <assert.h>
#include <stddef.h>

#define BUZZER_GPIO_NAME "GPIO5"

static bool s_isInitialized = false;
static GpioLine *s_line = NULL;

bool Buzzer_init(void)
{
    assert(!s_isInitialized);
    s_line = Gpio_openOutput(BUZZER_GPIO_NAME, false);
    if (!s_line) {
        return false;
    }
    s_isInitialized = true;
    return true;
}

void Buzzer_on(void)
{
    assert(s_isInitialized);
    Gpio_write(s_line, true);
}

void Buzzer_off(void)
{
    assert(s_isInitialized);
    Gpio_write(s_line, false);
}

void Buzzer_beepMs(int ms)
{
    assert(s_isInitialized);
    Buzzer_on();
    Timing_sleepMs(ms);
    Buzzer_off();
}

void Buzzer_cleanup(void)
{
    assert(s_isInitialized);
    Gpio_write(s_line, false);
    Gpio_close(s_line);
    s_line = NULL;
    s_isInitialized = false;
}
