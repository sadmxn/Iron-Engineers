// joystick.c  (Aseem)
#include "hal/joystick.h"
#include "hal/adc.h"
#include "hal/gpio.h"
#include "hal/timing.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define JOY_CHANNEL_X    3
#define JOY_CHANNEL_Y    4
#define JOY_BUTTON_GPIO  "GPIO26"      // header pin 37

#define PUSH_HIGH        3200          // beyond these counts = pushed
#define PUSH_LOW         900
#define CENTER_HIGH      2700          // back inside these = released
#define CENTER_LOW       1400

#define REPEAT_DELAY_MS  500
#define REPEAT_EVERY_MS  150
#define DEBOUNCE_MS      30

static GpioLine *s_button = NULL;
static JoystickEvent s_heldDir = JOY_NONE;
static int64_t s_nextRepeatMs = 0;

static bool s_btnStable = false;       // debounced: true = pressed
static bool s_btnLastRaw = false;
static int64_t s_btnChangedMs = 0;

bool Joystick_init(void)
{
    s_button = Gpio_openInput(JOY_BUTTON_GPIO, true);
    if (!s_button) {
        fprintf(stderr, "Joystick: can't open %s (header pin 37)\n", JOY_BUTTON_GPIO);
        return false;
    }
    s_heldDir = JOY_NONE;
    s_btnStable = false;
    s_btnLastRaw = false;
    s_btnChangedMs = Timing_getTimeMs();
    return true;
}

void Joystick_cleanup(void)
{
    if (s_button) {
        Gpio_close(s_button);
        s_button = NULL;
    }
}

void Joystick_readRaw(int *x, int *y, bool *pressed)
{
    int rawX = Adc_readChannel(JOY_CHANNEL_X);
    int rawY = Adc_readChannel(JOY_CHANNEL_Y);
    if (JOYSTICK_SWAP_XY) {
        int tmp = rawX;
        rawX = rawY;
        rawY = tmp;
    }
    if (JOYSTICK_INVERT_X) {
        rawX = ADC_MAX_RAW_VALUE - rawX;
    }
    if (JOYSTICK_INVERT_Y) {
        rawY = ADC_MAX_RAW_VALUE - rawY;
    }
    *x = rawX;
    *y = rawY;
    *pressed = s_button && Gpio_read(s_button) == 0;   // pulled up: low = pressed
}

// Which way the stick is pushed. Hysteresis: once pushed, it only counts as
// released after coming back well inside the centre band.
static JoystickEvent direction(int x, int y)
{
    int dx = abs(x - 2048);
    int dy = abs(y - 2048);
    bool xPushed = x > PUSH_HIGH || x < PUSH_LOW;
    bool yPushed = y > PUSH_HIGH || y < PUSH_LOW;

    if (xPushed || yPushed) {
        if (yPushed && (!xPushed || dy >= dx)) {
            return (y > PUSH_HIGH) ? JOY_UP : JOY_DOWN;
        }
        return (x > PUSH_HIGH) ? JOY_RIGHT : JOY_LEFT;
    }
    bool centred = x > CENTER_LOW && x < CENTER_HIGH && y > CENTER_LOW && y < CENTER_HIGH;
    return centred ? JOY_NONE : s_heldDir;   // in between: keep what we had
}

JoystickEvent Joystick_getEvent(void)
{
    int x, y;
    bool rawPressed;
    Joystick_readRaw(&x, &y, &rawPressed);
    int64_t now = Timing_getTimeMs();

    // Button: report once per press, after it has been stable for DEBOUNCE_MS
    if (rawPressed != s_btnLastRaw) {
        s_btnLastRaw = rawPressed;
        s_btnChangedMs = now;
    }
    if (rawPressed != s_btnStable && now - s_btnChangedMs >= DEBOUNCE_MS) {
        s_btnStable = rawPressed;
        if (s_btnStable) {
            return JOY_PRESS;
        }
    }

    // Stick: report on first push, then auto-repeat while held
    JoystickEvent dir = direction(x, y);
    if (dir != s_heldDir) {
        s_heldDir = dir;
        s_nextRepeatMs = now + REPEAT_DELAY_MS;
        return dir;                       // JOY_NONE when released
    }
    if (dir != JOY_NONE && now >= s_nextRepeatMs) {
        s_nextRepeatMs = now + REPEAT_EVERY_MS;
        return dir;
    }
    return JOY_NONE;
}

const char *Joystick_eventName(JoystickEvent e)
{
    switch (e) {
    case JOY_UP:    return "UP";
    case JOY_DOWN:  return "DOWN";
    case JOY_LEFT:  return "LEFT";
    case JOY_RIGHT: return "RIGHT";
    case JOY_PRESS: return "PRESS";
    default:        return "NONE";
    }
}
