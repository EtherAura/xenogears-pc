/* XG_QUIT_AT end-event schedule (system/quit_at.c, included whole) from a hostile state (system/test/statehostile.h):
 * a NaN, infinite, or far-future queued time must not stall the per-vblank end event. */
#include <math.h>
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../cores.h"
static SDL_Thread* testThread(SDL_ThreadFunction fn, const char* name, void* data) {
    (void)fn, (void)name, (void)data;
    return NULL;
}
#undef hostThreadCreate
#define hostThreadCreate testThread

#include "../quit_at.c"
#include "statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static const char* caseName = "fuzz";
#define CHECK_CONTEXT fprintf(stderr, "%s seed %llu, %s changed: ", caseName, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

static uint32_t vsync = 100;
static int quits, schedules;
static double lastAt;

uint32_t hwVSyncCount(void) { return vsync; }
double hwVBlankToTime(double vblank) { return vblank / 60.0; }
double hwVSyncPeriod(void) { return 1.0 / 60.0; }
void hwEventHandler(HwEvent fn) { (void)fn; }
void hwScheduleAt(double at, HwEvent fn, void* arg) {
    (void)fn, (void)arg;
    schedules++;
    lastAt = at;
}
void quitNow(void) { quits++; }
void quitRequest(void) { quits++; }
int quitRequested(void) { return quits != 0; }

static void exercise(void) {
    double next = hwVBlankToTime((double)vsync + 1);
    double bound = next + 60.0 + hwVSyncPeriod();

    schedules = 0;
    lastAt = -1.0;
    endEvent(NULL);
    EXPECT(schedules == 1);
    EXPECT(isfinite(lastAt) && lastAt >= 0.0 && lastAt <= bound);
    EXPECT(isfinite(queuedAt) && queuedAt >= 0.0 && queuedAt <= bound);
}

static void loadForged(const char* name, int q, double at) {
    int savedQ;
    double savedAt;
    caseName = name;
    seed = 0;
    memcpy(&savedQ, hostileSaved[0].data, sizeof savedQ);
    memcpy(&savedAt, hostileSaved[1].data, sizeof savedAt);
    memcpy(hostileSaved[0].data, &q, sizeof q);
    memcpy(hostileSaved[1].data, &at, sizeof at);
    EXPECT(hostileLoad(quitAtStateIo, 0));
    memcpy(hostileSaved[0].data, &savedQ, sizeof savedQ);
    memcpy(hostileSaved[1].data, &savedAt, sizeof savedAt);
    exercise();
}

int main(void) {
    quitAt = 1000;
    queuedAt = hwVBlankToTime((double)vsync + 1);
    EXPECT(stateSame(quitAtStateIo) && queuedAt == hwVBlankToTime(101.0));
    hostileTake(quitAtStateIo);

    loadForged("nan", 1, NAN);
    loadForged("inf", 1, INFINITY);
    loadForged("neginf", 1, -INFINITY);
    loadForged("far-future", 1, 1e300);
    loadForged("past-bound", 1, hwVBlankToTime(101.0) + 61.0);
    loadForged("negative", 1, -10.0);
    loadForged("unqueued", 0, 1e300);

    caseName = "fuzz";
    for (int i = 1; i <= 20000; i++) {
        seed = (uint64_t)i;
        EXPECT(hostileLoad(quitAtStateIo, seed));
        exercise();
    }

    /* Reaching the target vblank quits cleanly afterwards. */
    caseName = "recovery";
    seed = 0;
    quits = 0;
    vsync = 1000;
    endEvent(NULL);
    EXPECT(quits == 1);

    printf("quitathostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
