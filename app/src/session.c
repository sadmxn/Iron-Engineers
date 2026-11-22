#include "session.h"
#include "shared_state.h"
#include "hal/tof.h"
#include "hal/buzzer.h"
#include "hal/buttons.h"
#include "hal/timing.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>

static pthread_t s_thread_id; 
static atomic_bool s_stop_flag = false;
static bool s_isRunning = false;


// hardware availability 
static bool s_have_tof = false;
static bool s_have_buzzer = false;
static bool s_have_buttons = false;


static atomic_uint s_loop_count = 0;

static void *session_thread_ftn(void *arg);

// STAGE 1

bool Session_init(bool haveTof, bool haveBuzzer, bool haveButtons) {
    s_have_tof = haveTof;
    s_have_buzzer = haveBuzzer;
    s_have_buttons = haveButtons;

    s_stop_flag = false;

    int a = pthread_create(&s_thread_id, NULL, session_thread_ftn, NULL);
    if (a != 0) {
        fprintf(stderr, "pthread_create failed \n");
        return false;
    }
    s_isRunning = true;
    return true; 
}

static void *session_thread_ftn(void *arg) {
    (void)arg;
    while (SharedState_isRunning() && !atomic_load(&s_stop_flag)) {
        uint64_t start_ms = Timing_getTimeMs();

        atomic_fetch_add(&s_loop_count, 1u);

        if (s_have_tof) {
            uint16_t dist_mm = 0;
            if (Tof_readDistanceMm(&dist_mm)) {
                SharedState_setBarHeight((int)dist_mm);
            }
        }

        uint64_t elapsed_ms = Timing_getTimeMs() - start_ms;
        if (elapsed_ms < 50u) {
            Timing_sleepMs((uint32_t)(50u - elapsed_ms));
        }
    }
    return NULL;
}

void Session_cleanup(void) {
    if (!s_isRunning) {
        return;
    }

    atomic_store(&s_stop_flag, true);
    pthread_join(s_thread_id, NULL);
    s_isRunning = false;

    if (s_have_buzzer) {
        Buzzer_off();
    }
}

uint32_t Session_getLoopCount(void) {
    return (uint32_t)atomic_load(&s_loop_count);
}

