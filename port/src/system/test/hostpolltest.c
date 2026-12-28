/* The host's presentation budget (hw.c hostPoll) on the real clock: a
 * presentation may only run until the wait gives control back to the game.
 * A plain yield returns after any event (the next queued one bounds it); a
 * wait for the vblank (hwWaitVSync, a VSync(-1) busy wait) returns only at
 * the vblank, with an earlier timer still delivered at its deadline. Also
 * the park of Speedup's catch-up (hwWaitVSyncSince) once per vblank. */
#include "../hw.c"
#include "../displaylock.h"
#include "../settings.h"
static int checks;
#include "test/check.h"
#include "test/env.h"

/* The display lock sees a menu session and notifies the renderer. */
static int online, modeChanges;
int netplayActive(void) { return online; }
void gvkPresentModeChanged(void) { modeChanges++; }

/* hw.c's other callees outside the clock. */
int cpuTimingOn; /* (hw.c's weak data reference: PE links need a definition) */
int16_t musicStatusFlag;
void etcVBlank(void) {}
void padInit(void) {}
void padVBlank(void) {}
void quitInit(void) {}
void quitPoll(int pump) { (void)pump; }
void stallInit(void) {}
void invariantVBlank(void) {}
void slowdownSafePoint(void) {}
void spuSync(double now) { (void)now; }

/* The GPU's host presentation: one slot due when armed. The poll records
 * the budget it was given and, at the same moment, how far the next vblank
 * and the next queued event are. */
static int armed, polls, parks, fired;
static int audioGaps;
static int stallPresent;
void gpuVBlank(void) {
    if (!stallPresent) return;
    stallPresent = 0;
    SDL_Delay((Uint32)(MAX_BACKLOG * 1000) + 10);
}
static double given, toVBlank, toEvent;
uint64_t gpuHostDeadline(void) { return armed ? 0 : UINT64_MAX; }
void gpuHostPoll(uint64_t now, double vblank, uint64_t available) {
    (void)now; (void)vblank;
    double t = hwNow();
    polls++;
    armed = 0;
    given = (double)available * 1e-9;
    toVBlank = nextVBlank - t;
    toEvent = nextEventTime() - t;
}
void stateVBlankPoint(void) { parks++; }
void spuOutputClockGap(void) { audioGaps++; }
static void timer(void* arg) { (void)arg; fired++; }

/* A timer callback that asks for a presentation from inside the interrupt's
 * delivery: it records what it saw for the main body to check. */
static int inFired, inPolls = -1, inPollsAfter = -1, inInterrupt = -1;
static void presentingTimer(void* arg) {
    (void)arg;
    inFired++;
    inPolls = polls;
    inInterrupt = hwInInterrupt();
    armed = 1;
    hwPresentPoll();
    armed = 0;
    inPollsAfter = polls;
    fired++;
}

/* Right after a vblank: a timer 4 ms ahead, the next vblank ~16 ms. */
static void freshFrame(void) {
    hwWaitVSync();
    hwScheduleAt(hwNow() + 0.004, timer, NULL);
}

/* The poll ran with the timer still ahead (an overloaded host can deliver
 * it first: try again then). */
static int sampled(int before) {
    return polls == before + 1 && toEvent > 0.001 && toVBlank - toEvent > 0.005;
}

int main(void) {
    SDL_unsetenv_unsafe("XG_CLOCK");
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_DISPLAY_HZ", "60") == 0);
    CHECK(SDL_Init(0));
    settingsPin("display_lock", "0");
    CHECK(hwInit() && !stepClock);

    int ok = 0;
    for (int attempt = 0; attempt < 20 && !ok; attempt++) {
        freshFrame();
        int before = polls;
        armed = 1;
        hwYield();
        armed = 0;
        ok = sampled(before);
        if (ok) CHECK(fabs(given - toEvent) < 0.0005); /* the next event, not the vblank */
    }
    CHECK(ok);

    ok = 0;
    for (int attempt = 0; attempt < 20 && !ok; attempt++) {
        freshFrame();
        int before = polls, park = parks;
        uint32_t count = hwVSyncCount();
        armed = 1;
        CHECK(hwWaitVSync() == count + 1 && parks == park + 1);
        armed = 0;
        ok = sampled(before);
        if (ok) CHECK(fabs(given - toVBlank) < 0.0005); /* the vblank ends this wait */
    }
    CHECK(ok);

    ok = 0;
    for (int attempt = 0; attempt < 20 && !ok; attempt++) {
        freshFrame();
        int before = polls;
        armed = 1;
        hwPresentPoll();
        armed = 0;
        ok = sampled(before);
        if (ok) CHECK(fabs(given - toVBlank) < 0.0005);
    }
    CHECK(ok);

    /* No presentation while the clock is paused or interrupts are masked. */
    int before = polls;
    hwPause(1);
    armed = 1; hwPresentPoll(); CHECK(polls == before);
    hwPause(0);
    hwMaskInterrupts();
    hwPresentPoll(); CHECK(polls == before);
    armed = 0;
    hwUnmaskInterrupts();

    /* Nor from inside an interrupt's delivery (a timer callback). (fired
     * also counts the plain timers above, one of which may still be queued:
     * the callback has its own count.) */
    hwScheduleAt(hwNow() + 0.004, presentingTimer, NULL);
    for (int vblanks = 0; vblanks < 20 && inFired == 0; vblanks++) {
        hwWaitVSync();
    }
    CHECK(inFired == 1);
    CHECK(inInterrupt == 1);
    CHECK(inPolls >= 0 && inPollsAfter == inPolls);
    CHECK(hwInInterrupt() == 0);

    /* Catch-up: a vblank that passed while the game drew ends the wait at
     * once with one park; the next call waits for a new vblank. */
    uint32_t previous = hwWaitVSync();
    hwBusy(hwVSyncPeriod() * 1.25);
    CHECK((int32_t)(hwVSyncCount() - previous) > 0);
    int park = parks;
    uint32_t now = hwVSyncCount();
    CHECK(hwWaitVSyncSince(previous) == now && parks == park + 1);
    CHECK(hwWaitVSyncSince(now) == now + 1 && parks == park + 2);

    /* A slow present must leave the clock before VSync reads it and
     * schedules its short resume delay. Otherwise that delay waits the
     * entire stall again, delivering a burst of empty vblanks. */
    int beforeStall = audioGaps;
    stallPresent = 1;
    uint32_t returned = hwWaitVSync();
    hwVSyncResume();
    CHECK(!stallPresent && audioGaps == beforeStall + 1);
    CHECK(hwVSyncCount() - returned < 3);

    /* Host preparation at a restart leaves the real clock like a stall.
     * Audio must forget device requests made during that time. */
    int gaps = audioGaps;
    hwGameStart();
    CHECK(audioGaps == gaps + 1);

    /* Display Lock can rebase the clock immediately before the first
     * present stalls. A gap starting before the new anchor must not wrap
     * the virtual clock or expire every event in the queue. */
    SDL_Delay(16);
    hwSetClockRate(1.002);
    SDL_Delay((Uint32)(MAX_BACKLOG * 1000) + 10);
    gapCheck();
    CHECK(audioGaps == gaps + 2);
    CHECK(fabs(hwNow() - startAt) < 0.1);

    hwSetSteppedClock(1, hwNow());
    hwGameStart();
    CHECK(audioGaps == gaps + 2);

    /* On the stepped clock (replays, XG_CLOCK) the host never presents, and
     * the vblank idle declines (returns 0). */
    before = polls;
    armed = 1;
    hwPresentPoll();
    CHECK(polls == before);
    CHECK(hwVBlankIdle() == 0);
    CHECK(polls == before);
    armed = 0;

    /* Catch the first lock at 59.826 Hz, with a full recheck interval left. */
    settingsPin("display_lock", "1");
    settingsPin("display_lock_tolerance", "0.20");
    hwSetSteppedClock(0, hwNow());
    for (int i = 0; i < 30 && !displayLockFifo(); i++) hwWaitVSync();
    CHECK(fabs(1.0 / hwVSyncPeriod() - 59.826) < 0.001);
    double lockedRate = 60.0 * hwVSyncPeriod();
    CHECK(displayLockFifo() && modeChanges == 1);
    CHECK(fabs(hwClockRate() - lockedRate) < 1e-12);

    /* beginMenuBattle switches clocks before enterSession marks it online. */
    CHECK(hwSetSteppedClock(1, 0) == 0);
    CHECK(!displayLockFifo() && modeChanges == 2);
    CHECK(hwClockRate() == 1);
    online = 1;
    uint32_t start = hwVSyncCount();
    for (int i = 1; i <= 61; i++) {
        CHECK(hwWaitVSync() == start + i);
        CHECK(!displayLockFifo() && modeChanges == 2);
        CHECK(hwClockRate() == 1);
    }

    /* Same video mode on return. The first real vblank must look again. */
    online = 0;
    CHECK(hwSetSteppedClock(0, hwNow()) == 1);
    CHECK(!displayLockFifo() && modeChanges == 2 && hwClockRate() == 1);
    CHECK(hwWaitVSync() == start + 62);
    CHECK(displayLockFifo() && modeChanges == 3);
    CHECK(fabs(hwClockRate() - lockedRate) < 1e-12);

    SDL_Quit();
    printf("Host presentation budget: %d checks passed (%d timers)\n", checks, fired);
    return 0;
}
