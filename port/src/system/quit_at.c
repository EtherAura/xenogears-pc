/*
 * XG_QUIT_AT=<vblank>: quit cleanly (quit.c) right after that vblank, for
 * validation runs whose length is known in vblanks rather than in seconds
 * (content sweeps: the battle, movie and field sweeps against Redux and
 * Beetle).
 *
 * The end is an event on the virtual clock (hw.h), queued at each vblank's
 * time behind the vblank's own interrupt: it runs on the game thread just
 * after the requested vblank's handlers. So the picture shown at that vblank
 * is the last one dumped (XG_DUMP_FRAMES, XG_DUMP_PRESENT) and the sound
 * (XG_AUDIO_DUMP) ends at that vblank's time; with XG_CLOCK=step every run of
 * the same input stops at the same frame and sample, whatever the host's
 * speed. (A thread polling the vblank count every 5 ms, as this was, let a
 * busy host run on a vblank or two and a few thousand samples: xg-htn.34.9.1.)
 *
 * The thread stays as a fallback: should the vblank count pass the end
 * without the event having run, it asks for a quit the ordinary way, and
 * quit.c's watchdog ends a game that then reaches no safe point.
 */

#include <SDL3/SDL.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "savestate.h"
#include "system.h"
#include "cores.h"
#include "env.h"

#define FALLBACK_POLL_MS 50
#define FALLBACK_GRACE_POLLS 20 /* a second past the end before the fallback steps in */

static uint32_t quitAt;
static double queuedAt; /* the time the end event is queued at */

/* At a vblank's time, after that vblank's interrupt: the end, or again at the
 * next vblank. Events due at the same time run in the order they were queued
 * (hw.h), and the next vblank's interrupt is queued by this one's handler,
 * before this event runs: so the next one queued here runs right after it. */
static void endEvent(void* arg) {
    if (quitAt == 0) {
        return; /* restored by a save state from a run with XG_QUIT_AT: not this run's */
    }
    if (hwVSyncCount() >= quitAt) {
        /* Its own line: a run that must end here can tell this end from any other quit (the
         * Android start check, tools/android_start_check.py: SDL's quit when Android destroyed
         * the activity printed the same "xenogears: quit", xg-7xkb). */
        fprintf(stderr, "quit at: vblank %u (XG_QUIT_AT)\n", (unsigned)hwVSyncCount());
        quitNow();
    }
    double at = hwVBlankToTime((double)hwVSyncCount() + 1);
    if (at < queuedAt) {
        at = queuedAt + hwVSyncPeriod(); /* no vblank queued yet (before hwInit) */
    }
    queuedAt = at;
    hwScheduleAt(at, endEvent, arg);
}
HW_EVENT_HANDLER(endEvent)

static int fallback(void* arg) {
    int past = 0;

    (void)arg;
    for (;;) {
        SDL_Delay(FALLBACK_POLL_MS);
        if (quitRequested()) {
            return 0;
        }
        if (hwVSyncCount() > quitAt && ++past >= FALLBACK_GRACE_POLLS) {
            fprintf(stderr, "quit at: vblank %u passed, asked by the fallback (XG_QUIT_AT)\n",
                    (unsigned)hwVSyncCount());
            quitRequest();
            return 0;
        }
    }
}

/* XG_QUIT_AT's number (env.h: 0 when unset, empty or no number) as the vblank to end at; 0: no
 * end. A number above the 32-bit vblank count is refused: a cast would wrap it to an early vblank
 * (xg-zqj6i). */
static uint32_t quitAtParse(long at) {
    if (at <= 0) {
        return 0;
    }
#if LONG_MAX > UINT32_MAX /* a 32-bit long holds no such number */
    if (at > (long)UINT32_MAX) {
        fprintf(stderr, "quit at: XG_QUIT_AT is above %u (%ld): ignored\n", (unsigned)UINT32_MAX, at);
        return 0;
    }
#endif
    return (uint32_t)at;
}

__attribute__((constructor)) static void quitAtInit(void) {
    quitAt = quitAtParse(envInt("XG_QUIT_AT", 0));
    if (quitAt == 0) {
        return;
    }
    /* The first vblank's time as hwInit will queue it (the 240-line NTSC
     * period from 0). Queued before it, this runs first there and queues
     * itself again behind it; at any other time it finds its place the same
     * way. */
    queuedAt = hwVSyncPeriod();
    /* named here as well: this constructor may run before HW_EVENT_HANDLER's above */
    hwEventHandler(endEvent);
    hwScheduleAt(queuedAt, endEvent, NULL);
    SDL_Thread* t = hostThreadCreate(fallback, "quit at", NULL);
    if (t != NULL) {
        SDL_DetachThread(t);
    }
}

/* Save states (savestate.h): whether the saving run had its end event
 * queued. The restored queue then holds it, and it serves this run too (the
 * same time, the same place among the vblank's events); a state from a run
 * without one gets one now. */
void quitAtStateIo(XgState* s) {
    int queued = quitAt != 0;
    double at = queuedAt;
    XG_STATE_VAR(s, queued);
    XG_STATE_VAR(s, at);
    if (!xgStateLoading(s) || quitAt == 0) {
        return;
    }
    double next = hwVBlankToTime((double)hwVSyncCount() + 1);
    if (queued) {
        XG_STATE_REAL(s, at, 0, next + 60.0);
        queuedAt = at;
    } else {
        queuedAt = next;
        hwScheduleAt(queuedAt, endEvent, NULL);
    }
}
