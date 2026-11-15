// display.c  (Aseem)
#include "display.h"
#include "menu.h"
#include "hal/joystick.h"
#include "hal/oled.h"
#include "hal/timing.h"
#include "shared_state.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define REFRESH_MS      200     // live screen redraw; also the pin alarm flash rate
#define POLL_MS         30      // joystick polling
#define MENU_TIMEOUT_MS 30000   // menu closes after this long with no input

static pthread_t s_thread;
static atomic_bool s_quit = false;
static atomic_uint s_loopCount = 0;     // heartbeat for main.c's watchdog check
static bool s_started = false;
static bool s_useJoystick = false;

// Line 0-1 are the yellow band, 2-7 the blue area.
static void drawWarnings(int line, const BenchState *s)
{
    char text[32];
    if (!s->tilt_warning && !s->posture_warning && !s->velocity_loss_warning) {
        Oled_drawText(line, "Form OK");
        return;
    }
    snprintf(text, sizeof(text), "!%s%s%s",
             s->velocity_loss_warning ? " SLOW" : "",
             s->posture_warning ? " ARCH" : "",
             s->tilt_warning ? " TILT" : "");
    Oled_drawTextInverted(line, text);
}

static void drawIdle(const BenchState *s)
{
    char text[32];
    Oled_drawText(0, "BENCH READY");
    Oled_drawText(1, "Unrack bar to start");
    Oled_drawTextLarge(3, "  READY");
    if (s->rep_count > 0) {
        snprintf(text, sizeof(text), "Last set: %d reps", s->rep_count);
        Oled_drawText(6, text);
    }
}

static void drawActive(const BenchState *s)
{
    char text[32];
    Oled_drawText(0, "LIFTING");
    drawWarnings(1, s);

    snprintf(text, sizeof(text), "REPS %3d", s->rep_count);
    Oled_drawTextLarge(2, text);

    snprintf(text, sizeof(text), "Vel  %5.2f m/s", s->velocity_mps);
    Oled_drawText(4, text);
    snprintf(text, sizeof(text), "Last %5.2f m/s", s->last_rep_peak_mps);
    Oled_drawText(5, text);
    if (s->markers_visible) {
        snprintf(text, sizeof(text), "Arch %5.1f deg", s->arch_deg);
    } else {
        snprintf(text, sizeof(text), "Arch   -- no markers");
    }
    Oled_drawText(6, text);
    snprintf(text, sizeof(text), "Tilt %5.1f deg", s->tilt_deg);
    Oled_drawText(7, text);
}

static void drawPinAlarm(const BenchState *s, bool flashOn)
{
    char text[32];
    Oled_drawText(0, "!!! PIN ALARM !!!");
    Oled_drawText(1, "Bar stuck on chest");
    Oled_drawTextLarge(3, " PINNED!");
    Oled_drawText(6, "HELP: LIFT THE BAR");
    snprintf(text, sizeof(text), "Reps done: %d", s->rep_count);
    Oled_drawText(7, text);
    if (flashOn) {
        for (int line = 0; line < OLED_LINES; line++) {
            Oled_invertLine(line);
        }
    }
}

static void drawDone(const BenchState *s)
{
    char text[32];
    Oled_drawText(0, "SET DONE - SAVED");
    Oled_drawText(1, "Rest, then unrack");
    snprintf(text, sizeof(text), "REPS %3d", s->rep_count);
    Oled_drawTextLarge(3, text);
    snprintf(text, sizeof(text), "Last %5.2f m/s", s->last_rep_peak_mps);
    Oled_drawText(6, text);
}

static void drawLive(const BenchState *s, int64_t now)
{
    switch (s->session_mode) {
    case SESSION_IDLE:      drawIdle(s);                                   break;
    case SESSION_ACTIVE:    drawActive(s);                                 break;
    case SESSION_PIN_ALARM: drawPinAlarm(s, (now / REFRESH_MS) % 2 == 1); break;
    case SESSION_DONE:      drawDone(s);                                   break;
    }
}

// Every POLL_MS: read the joystick, update the menu, and redraw when
// something changed (menu input) or REFRESH_MS has passed (live values).
static void *displayThread(void *arg)
{
    (void)arg;
    bool lastFlushOk = true;
    bool menuWasOpen = false;
    int64_t lastDrawMs = 0;
    int64_t lastInputMs = 0;

    while (!atomic_load(&s_quit)) {
        int64_t now = Timing_getTimeMs();
        JoystickEvent ev = s_useJoystick ? Joystick_getEvent() : JOY_NONE;

        BenchState s;
        SharedState_get(&s);
        bool lifting = (s.session_mode == SESSION_ACTIVE || s.session_mode == SESSION_PIN_ALARM);

        if (Menu_isOpen()) {
            if (lifting || now - lastInputMs > MENU_TIMEOUT_MS) {
                Menu_close();
            } else if (ev != JOY_NONE) {
                Menu_handle(ev);
                lastInputMs = now;
            }
        } else if (ev == JOY_PRESS && !lifting) {
            Menu_open();
            lastInputMs = now;
        }

        bool menuOpen = Menu_isOpen();
        if (ev != JOY_NONE || menuOpen != menuWasOpen || now - lastDrawMs >= REFRESH_MS) {
            Oled_clear();
            if (menuOpen) {
                Menu_draw();
            } else {
                drawLive(&s, now);
            }
            bool ok = Oled_flush();
            if (!ok && lastFlushOk) {
                fprintf(stderr, "Display: OLED write failed (check SDA/SCL)\n");
            }
            lastFlushOk = ok;
            lastDrawMs = now;
        }
        menuWasOpen = menuOpen;
        atomic_fetch_add(&s_loopCount, 1);
        Timing_sleepMs(POLL_MS);
    }
    return NULL;
}

bool Display_init(bool useJoystick)
{
    if (s_started) {
        return true;
    }
    if (!Oled_init(OLED_ADDR_DEFAULT)) {
        return false;
    }
    s_useJoystick = useJoystick && Joystick_init();
    if (useJoystick && !s_useJoystick) {
        fprintf(stderr, "Display: no joystick, menu disabled\n");
    }
    atomic_store(&s_quit, false);
    if (pthread_create(&s_thread, NULL, displayThread, NULL) != 0) {
        perror("Display_init: pthread_create");
        if (s_useJoystick) {
            Joystick_cleanup();
        }
        Oled_cleanup();
        return false;
    }
    s_started = true;
    return true;
}

uint32_t Display_getLoopCount(void)
{
    return (uint32_t)atomic_load(&s_loopCount);
}

void Display_cleanup(void)
{
    if (!s_started) {
        return;
    }
    atomic_store(&s_quit, true);
    pthread_join(s_thread, NULL);
    Menu_close();
    if (s_useJoystick) {
        Joystick_cleanup();
    }
    Oled_cleanup();
    s_started = false;
}
