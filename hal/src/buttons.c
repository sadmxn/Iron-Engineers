// buttons.c
#include "hal/buttons.h"
#include "hal/gpio.h"
#include "hal/timing.h"

#include <assert.h>
#include <stddef.h>
#include <stdint.h>

#define DEBOUNCE_MS 30

// Only START is wired so far. Put the GPIO names for END and CALIBRATE
// here once they're on the breadboard (NULL = not wired, always "released").
static const char *BUTTON_GPIO_NAMES[BUTTON_COUNT] = {
    [BUTTON_START]     = "GPIO6",
    [BUTTON_END]       = NULL,
    [BUTTON_CALIBRATE] = NULL,
};

typedef struct {
    GpioLine *line;
    bool stablePressed;     // debounced state
    bool lastRawPressed;
    int64_t lastChangeMs;
    bool pressLatched;      // set on a new press, cleared by wasPressed()
} Button;

static bool s_isInitialized = false;
static Button s_buttons[BUTTON_COUNT];

static void update(Button *b)
{
    if (!b->line) {
        return;
    }
    int raw = Gpio_read(b->line);
    if (raw < 0) {
        return;
    }
    bool rawPressed = (raw == 0);   // active low
    int64_t now = Timing_getTimeMs();

    if (rawPressed != b->lastRawPressed) {
        b->lastRawPressed = rawPressed;
        b->lastChangeMs = now;
    } else if (rawPressed != b->stablePressed && now - b->lastChangeMs >= DEBOUNCE_MS) {
        b->stablePressed = rawPressed;
        if (rawPressed) {
            b->pressLatched = true;
        }
    }
}

bool Buttons_init(void)
{
    assert(!s_isInitialized);
    for (int i = 0; i < BUTTON_COUNT; i++) {
        s_buttons[i] = (Button){0};
        if (BUTTON_GPIO_NAMES[i]) {
            s_buttons[i].line = Gpio_openInput(BUTTON_GPIO_NAMES[i], true);
            if (!s_buttons[i].line) {
                for (int j = 0; j < i; j++) {
                    Gpio_close(s_buttons[j].line);
                }
                return false;
            }
        }
    }
    s_isInitialized = true;
    return true;
}

bool Buttons_isPressed(ButtonId id)
{
    assert(s_isInitialized && id < BUTTON_COUNT);
    update(&s_buttons[id]);
    return s_buttons[id].stablePressed;
}

bool Buttons_wasPressed(ButtonId id)
{
    assert(s_isInitialized && id < BUTTON_COUNT);
    update(&s_buttons[id]);
    bool pressed = s_buttons[id].pressLatched;
    s_buttons[id].pressLatched = false;
    return pressed;
}

void Buttons_cleanup(void)
{
    assert(s_isInitialized);
    for (int i = 0; i < BUTTON_COUNT; i++) {
        Gpio_close(s_buttons[i].line);
        s_buttons[i].line = NULL;
    }
    s_isInitialized = false;
}
