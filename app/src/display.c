// display.c  (Aseem)
#include "display.h"
#include "hal/oled.h"
#include "hal/timing.h"
#include "shared_state.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define REFRESH_MS 200      // 5 Hz; also the flash rate of the pin alarm

static pthread_t s_thread;
static atomic_bool s_quit = false;
static bool s_started = false;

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

static void *displayThread(void *arg)
{
    (void)arg;
    unsigned frame = 0;
    bool lastFlushOk = true;
    while (!atomic_load(&s_quit)) {
        BenchState s;
        SharedState_get(&s);

        Oled_clear();
        switch (s.session_mode) {
        case SESSION_IDLE:      drawIdle(&s);                     break;
        case SESSION_ACTIVE:    drawActive(&s);                   break;
        case SESSION_PIN_ALARM: drawPinAlarm(&s, (frame & 1) != 0); break;
        case SESSION_DONE:      drawDone(&s);                     break;
        }

        bool ok = Oled_flush();
        if (!ok && lastFlushOk) {
            fprintf(stderr, "Display: OLED write failed (check SDA/SCL)\n");
        }
        lastFlushOk = ok;

        frame++;
        Timing_sleepMs(REFRESH_MS);
    }
    return NULL;
}

bool Display_init(void)
{
    if (s_started) {
        return true;
    }
    if (!Oled_init(OLED_ADDR_DEFAULT)) {
        return false;
    }
    atomic_store(&s_quit, false);
    if (pthread_create(&s_thread, NULL, displayThread, NULL) != 0) {
        perror("Display_init: pthread_create");
        Oled_cleanup();
        return false;
    }
    s_started = true;
    return true;
}

void Display_cleanup(void)
{
    if (!s_started) {
        return;
    }
    atomic_store(&s_quit, true);
    pthread_join(s_thread, NULL);
    Oled_cleanup();
    s_started = false;
}
