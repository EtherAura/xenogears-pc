/*
 * The vblank locked to the display (xg-htn.41.3; a setting, off by default).
 *
 * The game's vblank comes from the PS1's video clock (hw.c: 59.826 Hz in the
 * 240-line NTSC modes, 59.940 interlaced, 49.76/50 PAL) and the pictures are
 * presented MAILBOX, so on a display that refreshes at another rate a picture
 * is now and then shown twice or not at all (at 59.826 Hz on a 60 Hz display,
 * one repeat every 5.7 s). With display_lock=1, when the window's display
 * refreshes within display_lock_tolerance Hz of the game's vblank rate, the
 * real-time clock runs at the display's rate instead (hwSetClockRate: the
 * whole virtual PS1, CD and SPU included, that much faster or slower, at most
 * 0.4%), one vblank per refresh, and pictures are presented FIFO (vk.c), so
 * each is shown once. The sound follows: the SPU output's stream plays at the
 * clock's rate (hwClockRate), its drift correction on top (port/src/spu/output.c).
 *
 * It changes the game's speed by the difference and adds the FIFO queue's
 * latency, so it is a setting. The stepped clock releases any lock on entry
 * and skips displayLockVBlank until real time resumes.
 *
 * Settings (settings.ini; XG_<KEY> in the environment overrides):
 *   display_lock=0|1             off (default) or on
 *   display_lock_tolerance=0.05  the largest difference, in Hz, that locks
 *                                (at most 0.24: 0.4% of 60 Hz)
 * Environment:
 *   XG_DISPLAY_HZ=<hz>           the display's refresh, instead of asking SDL
 *                                (headless runs, tests)
 */

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "displaylock.h"
#include "system.h"
#include "settings.h"
#include "env.h"

/* port/src/gpu (weak: the GPU layer may not be in the build). */
extern SDL_Window* presentWindow(void) __attribute__((weak));
extern void gvkPresentModeChanged(void) __attribute__((weak));
/* system/netplay.c (weak: displaylocktest builds without it). */
int netplayActive(void) __attribute__((weak));

#define CHECK_VBLANKS 30   /* the display and the settings looked at again this often */
#define MAX_RATE_OFFSET 0.004
#define MAX_TOLERANCE 0.24

static struct {
    int described;
    int countdown;
    double period;  /* the game's vblank period when last looked at */
    int locked;
    double rate;
} lk;

/* The window's display's refresh in Hz, 0 when not known. */
static double displayHz(void) {
    double hz = envNumber("XG_DISPLAY_HZ", -1.0);
    if (hz != -1.0) {
        return hz;
    }
    if (presentWindow == NULL || presentWindow() == NULL) {
        return 0;
    }
    SDL_DisplayID id = SDL_GetDisplayForWindow(presentWindow());
    const SDL_DisplayMode* m = id != 0 ? SDL_GetCurrentDisplayMode(id) : NULL;
    if (m == NULL) {
        return 0;
    }
    if (m->refresh_rate_numerator > 0 && m->refresh_rate_denominator > 0) {
        return (double)m->refresh_rate_numerator / m->refresh_rate_denominator;
    }
    return m->refresh_rate;
}

/* Whether pictures are presented FIFO for the lock (vk.c). */
int displayLockFifo(void) {
    return lk.locked;
}

static void evaluateLock(double period, DisplayLockStatus* out) {
    memset(out, 0, sizeof *out);
    out->rate = 1.0;
    if (!settingsInt("display_lock", 0)) {
        out->state = DISPLAY_LOCK_OFF;
        return;
    }
    const char* t = settingsGet("display_lock_tolerance");
    double tolerance = t != NULL && t[0] != '\0' ? atof(t) : 0.05;
    tolerance = tolerance < 0 ? 0 : tolerance > MAX_TOLERANCE ? MAX_TOLERANCE : tolerance;
    out->tolerance = tolerance;

    if (netplayActive != NULL && netplayActive()) {
        out->state = DISPLAY_LOCK_ONLINE;
        return;
    }
    if (hwSteppedClock()) {
        out->state = DISPLAY_LOCK_STEPPED;
        return;
    }
    if (period <= 0) {
        out->state = DISPLAY_LOCK_UNKNOWN;
        return;
    }
    double hz = displayHz(), vblankHz = 1.0 / period;
#ifdef __ANDROID__
    /* SDL can report the panel's 120 Hz while the Android game surface
     * requests 60 Hz. A vblank can line up with every second refresh. The
     * same tolerance below applies to this cadence, and online keeps its
     * own clock. */
    if (hz > 1.5 * vblankHz) {
        hz /= round(hz / vblankHz);
    }
#endif
    out->displayHz = hz;
    out->vblankHz = vblankHz;
    if (hz <= 0) {
        out->state = DISPLAY_LOCK_UNKNOWN;
        return;
    }
    double diff = fabs(hz - vblankHz);
    double rate = hz * period;
    out->diffHz = diff;
    if (diff <= tolerance && fabs(rate - 1.0) <= MAX_RATE_OFFSET) {
        out->state = DISPLAY_LOCK_LOCKED;
        out->rate = rate;
        return;
    }
    out->state = DISPLAY_LOCK_TOO_FAR;
    if (fabs(rate - 1.0) <= MAX_RATE_OFFSET) {
        static const double choices[] = {0.01, 0.02, 0.05, 0.10, 0.15, 0.20, 0.24};
        for (size_t i = 0; i < sizeof(choices) / sizeof(choices[0]); i++) {
            if (diff <= choices[i]) {
                out->neededTolerance = choices[i];
                break;
            }
        }
    }
}

void displayLockStatus(DisplayLockStatus* out) {
    if (out == NULL) {
        return;
    }
    evaluateLock(hwVSyncPeriod(), out);
}

static void setLocked(int on, double rate, double hz, double vblankHz) {
    if (on != lk.locked) {
        if (on) {
            fprintf(stderr, "display lock: on, the display's %.4f Hz for the game's %.4f Hz (clock x%.5f)\n", hz,
                    vblankHz, rate);
        } else {
            fprintf(stderr, "display lock: off\n");
        }
        lk.locked = on;
        if (gvkPresentModeChanged != NULL) {
            gvkPresentModeChanged();
        }
    }
    if (rate != lk.rate) {
        lk.rate = rate;
        hwSetClockRate(rate);
    }
}

void displayLockRelease(void) {
    lk.countdown = 0; /* Recheck on the first real vblank even if the period is unchanged. */
    setLocked(0, 1, 0, 0);
}

/* At each vblank (real time; hw.c). */
void displayLockVBlank(void) {
    if (!lk.described) {
        lk.described = 1;
        lk.rate = 1;
        settingsDescribe("display_lock", "display_lock: 1 ties the game's vblank to the display's refresh when they "
                                         "are within display_lock_tolerance Hz (FIFO; the game that much faster or "
                                         "slower), 0 off (default)");
        settingsDescribe("display_lock_tolerance",
                         "display_lock_tolerance: the largest difference in Hz that display_lock locks (default 0.05)");
    }
    double period = hwVSyncPeriod();
    if (--lk.countdown > 0 && period == lk.period) {
        return;
    }
    lk.countdown = CHECK_VBLANKS;
    lk.period = period;
    DisplayLockStatus st;
    evaluateLock(period, &st);
    if (st.state == DISPLAY_LOCK_LOCKED) {
        setLocked(1, st.rate, st.displayHz, st.vblankHz);
    } else {
        setLocked(0, 1, st.displayHz, st.vblankHz);
    }
}
