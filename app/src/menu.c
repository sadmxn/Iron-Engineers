// menu.c  (Aseem)
#include "menu.h"
#include "hal/oled.h"
#include "shared_state.h"

#include <stdio.h>

enum {
    ITEM_PIN_ALARM = 0,
    ITEM_VEL_LOSS,
    ITEM_ARCH_LIMIT,
    ITEM_TILT_LIMIT,
    ITEM_LAST_SET,
    ITEM_EXIT,
    ITEM_COUNT
};

typedef enum { VIEW_LIST, VIEW_LAST_SET } MenuView;

static bool s_open = false;
static int s_cursor = 0;
static MenuView s_view = VIEW_LIST;

static double clampD(double v, double lo, double hi)
{
    return (v < lo) ? lo : (v > hi) ? hi : v;
}

static int clampI(int v, int lo, int hi)
{
    return (v < lo) ? lo : (v > hi) ? hi : v;
}

// step = +1 (RIGHT) or -1 (LEFT)
static void adjust(int item, int step)
{
    BenchSettings st;
    SharedState_getSettings(&st);
    switch (item) {
    case ITEM_PIN_ALARM:
        st.pin_alarm_s = clampD(st.pin_alarm_s + 0.5 * step, 1.0, 10.0);
        break;
    case ITEM_VEL_LOSS:
        st.velocity_loss_pct = clampI(st.velocity_loss_pct + 5 * step, 5, 50);
        break;
    case ITEM_ARCH_LIMIT:
        st.arch_limit_deg = clampD(st.arch_limit_deg + 1.0 * step, 10.0, 60.0);
        break;
    case ITEM_TILT_LIMIT:
        st.tilt_limit_deg = clampD(st.tilt_limit_deg + 0.5 * step, 1.0, 15.0);
        break;
    default:
        return;
    }
    SharedState_setSettings(&st);
}

void Menu_open(void)
{
    s_open = true;
    s_cursor = 0;
    s_view = VIEW_LIST;
}

void Menu_close(void)
{
    s_open = false;
}

bool Menu_isOpen(void)
{
    return s_open;
}

void Menu_handle(JoystickEvent ev)
{
    if (!s_open || ev == JOY_NONE) {
        return;
    }
    if (s_view == VIEW_LAST_SET) {
        if (ev == JOY_PRESS || ev == JOY_LEFT) {
            s_view = VIEW_LIST;
        }
        return;
    }
    switch (ev) {
    case JOY_UP:
        s_cursor = (s_cursor + ITEM_COUNT - 1) % ITEM_COUNT;
        break;
    case JOY_DOWN:
        s_cursor = (s_cursor + 1) % ITEM_COUNT;
        break;
    case JOY_LEFT:
        adjust(s_cursor, -1);
        break;
    case JOY_RIGHT:
        if (s_cursor == ITEM_LAST_SET) {
            s_view = VIEW_LAST_SET;
        } else {
            adjust(s_cursor, +1);
        }
        break;
    case JOY_PRESS:
        if (s_cursor == ITEM_LAST_SET) {
            s_view = VIEW_LAST_SET;
        } else if (s_cursor == ITEM_EXIT) {
            Menu_close();
        }
        break;
    default:
        break;
    }
}

static void drawList(void)
{
    BenchSettings st;
    SharedState_getSettings(&st);

    char items[ITEM_COUNT][32];
    snprintf(items[ITEM_PIN_ALARM], 32, "Pin alarm    %4.1f s", st.pin_alarm_s);
    snprintf(items[ITEM_VEL_LOSS], 32, "Vel loss      %3d %%", st.velocity_loss_pct);
    snprintf(items[ITEM_ARCH_LIMIT], 32, "Arch limit   %4.0f deg", st.arch_limit_deg);
    snprintf(items[ITEM_TILT_LIMIT], 32, "Tilt limit   %4.1f deg", st.tilt_limit_deg);
    snprintf(items[ITEM_LAST_SET], 32, "Last set  >");
    snprintf(items[ITEM_EXIT], 32, "Exit");

    Oled_drawText(0, "MENU");
    Oled_drawText(1, "U/D select L/R change");
    for (int i = 0; i < ITEM_COUNT; i++) {
        if (i == s_cursor) {
            Oled_drawTextInverted(2 + i, items[i]);
        } else {
            Oled_drawText(2 + i, items[i]);
        }
    }
}

static void drawLastSet(void)
{
    SetSummary set;
    SharedState_getLastSet(&set);
    char text[32];

    Oled_drawText(0, "LAST SET");
    Oled_drawText(1, "Press to go back");
    if (!set.valid) {
        Oled_drawText(4, "No set finished yet");
        return;
    }
    snprintf(text, sizeof(text), "REPS %3d", set.reps);
    Oled_drawTextLarge(2, text);
    snprintf(text, sizeof(text), "Best %5.2f m/s", set.best_mps);
    Oled_drawText(4, text);
    snprintf(text, sizeof(text), "Avg  %5.2f m/s", set.avg_mps);
    Oled_drawText(5, text);
    snprintf(text, sizeof(text), "Slow %5.2f m/s", set.slowest_mps);
    Oled_drawText(6, text);
    snprintf(text, sizeof(text), "Time %4d s", set.duration_s);
    Oled_drawText(7, text);
}

void Menu_draw(void)
{
    if (s_view == VIEW_LAST_SET) {
        drawLastSet();
    } else {
        drawList();
    }
}
