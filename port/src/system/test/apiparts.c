/*
 * LIBAPI's world part (port/src/system/libapi.c apiWorldPartSize,
 * apiWorldPartInit, apiWorldPartSwap) and its one-flag critical section, no
 * clock and no queue: the file is included here and its hw.c calls are stubs
 * that count what they were asked (hwMaskInterrupts, hwUnmaskInterrupts,
 * hwScheduleAt). Checks the part's size, a fresh part against the file's
 * power-on statics, a swap into a fresh part (no event open, counter 2
 * stopped, no critical section, no mask or unmask), the world's own calls
 * kept in its part, the swap back restoring the game's state byte for byte,
 * and Enter/ExitCriticalSection and their Sw twins: two Enters mask once, one
 * Exit unmasks once, a second Exit does nothing. Run:
 *
 *   cmake --build <build> --target system_apiparts && <build>/system_apiparts
 */

#include "../libapi.c"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#include "test/check.h"

/* ---- hw.c, stubbed ---- */

static int masks, unmasks; /* hwMaskInterrupts, hwUnmaskInterrupts calls */
static int scheduled;      /* hwScheduleAt calls */

void hwSafePoint(void) {
}

double hwNow(void) {
    return 2.0;
}

void hwYield(void) {
}

void hwMaskInterrupts(void) {
    masks++;
}

void hwUnmaskInterrupts(void) {
    unmasks++;
}

void hwScheduleAt(double at, HwEvent fn, void* arg) {
    (void)at;
    (void)fn;
    (void)arg;
    scheduled++;
}

void hwEventHandler(HwEvent fn) {
    (void)fn;
}

double hwDotClockRate(void) {
    return HW_CPU_HZ;
}

double hwHBlankRate(void) {
    return 15734.0;
}

double hwAudioTime(double t) {
    return t;
}

double hwAudioToGame(double a) {
    return a;
}

/* ---- the file's state, by field (ApiPart's own padding is not state) ---- */

typedef struct {
    Event events[MAX_EVENTS];
    int testMisses;
    RootCounter counters[3];
    int critical;
} Statics;

static void snapshot(Statics* s) {
    memset(s, 0, sizeof *s);
    memcpy(s->events, events, sizeof events);
    s->testMisses = testMisses;
    memcpy(s->counters, counters, sizeof counters);
    s->critical = critical;
}

/* The file's statics as the program started, before any call. */
static Statics powerOn;

static void handler(void) {
}

/* ---- cases ---- */

static int testSize(void) {
    EXPECTF(apiWorldPartSize() == sizeof(ApiPart), "%zu, want %zu", apiWorldPartSize(), sizeof(ApiPart));
    return 0;
}

/* apiWorldPartInit gives the statics' power-on state: counter 1 in mode 0x100,
 * all else zero. The blob starts dirty so a byte left unset shows. */
static int testFresh(void) {
    EXPECT(powerOn.counters[1].mode == 0x100);
    EXPECT(powerOn.counters[0].mode == 0 && powerOn.counters[2].mode == 0);
    EXPECT(powerOn.testMisses == 0 && powerOn.critical == 0);

    ApiPart* a = malloc(apiWorldPartSize());
    CHECK(a != NULL);
    memset(a, 0xA5, apiWorldPartSize());
    apiWorldPartInit(a);
    EXPECT(memcmp(a->events, powerOn.events, sizeof a->events) == 0);
    EXPECT(a->testMisses == powerOn.testMisses);
    EXPECT(memcmp(a->counters, powerOn.counters, sizeof a->counters) == 0);
    EXPECT(a->critical == powerOn.critical);
    free(a);
    return 0;
}

/* The game's state (an enabled event, counter 2 set up and started, TestEvent
 * misses, a critical section) swapped out for a fresh part and back. */
static int testSwap(void) {
    s32 ev = OpenEvent(EV_CLASS_RCNT(2), EV_SPEC_INT, EVMD_INTR, (void*)handler);
    CHECK(ev == (s32)(EV_DESC | 0));
    EXPECT(EnableEvent((u32)ev) == 1);
    EXPECT(SetRCnt(2, 0x44E8, 0x1000) == 1);
    EXPECT(StartRCnt(2) == 1);
    testMisses = 17;
    EnterCriticalSection();
    EXPECT(critical == 1 && masks == 1);

    Statics game;
    snapshot(&game);
    EXPECT(game.events[0].status == EVST_ACTIVE);
    EXPECT(game.counters[2].irqEnabled == 1 && game.counters[2].mode == 0x258);

    ApiPart* a = malloc(apiWorldPartSize());
    CHECK(a != NULL);
    apiWorldPartInit(a);
    int m = masks, u = unmasks, q = scheduled;
    apiWorldPartSwap(a);
    EXPECTF(masks == m && unmasks == u, "the swap masked %d, unmasked %d", masks - m, unmasks - u);
    EXPECTF(scheduled == q, "the swap queued %d", scheduled - q);

    /* The world's: nothing open, counter 2 stopped, no critical section. */
    for (int i = 0; i < MAX_EVENTS; i++) {
        EXPECTF(events[i].status == EVST_UNUSED, "event %d open in the fresh world", i);
    }
    EXPECT(counters[2].irqEnabled == 0 && counters[2].mode == 0);
    EXPECT(counters[1].mode == 0x100);
    EXPECT(testMisses == 0 && critical == 0);
    EXPECT(eventOf((u32)ev) == NULL);

    /* The game's, held in the blob. */
    EXPECT(memcmp(a->events, game.events, sizeof game.events) == 0);
    EXPECT(memcmp(a->counters, game.counters, sizeof game.counters) == 0);
    EXPECT(a->testMisses == 17 && a->critical == 1);

    /* The world's own calls set up its own: its first event is slot 0 again,
     * its critical section masks of its own. */
    s32 wev = OpenEvent(EV_CLASS_RCNT(2), EV_SPEC_INT, EVMD_NOINTR, NULL);
    EXPECT(wev == (s32)(EV_DESC | 0));
    EXPECT(SetRCnt(2, 0x1000, 0) == 1);
    EnterCriticalSection();
    EXPECT(masks == m + 1);
    ExitCriticalSection();
    EXPECT(unmasks == u + 1);

    /* Back: the game's state byte for byte, and the swap still masks nothing. */
    m = masks;
    u = unmasks;
    apiWorldPartSwap(a);
    EXPECT(masks == m && unmasks == u);
    Statics back;
    snapshot(&back);
    EXPECT(memcmp(back.events, game.events, sizeof game.events) == 0);
    EXPECT(back.testMisses == game.testMisses);
    EXPECT(memcmp(back.counters, game.counters, sizeof game.counters) == 0);
    EXPECT(back.critical == game.critical);

    /* The world's state is the blob's now. */
    EXPECT(a->events[0].status == EVST_WAIT && a->events[0].mode == EVMD_NOINTR);
    EXPECT(a->counters[2].target == 0x1000 && a->counters[2].irqEnabled == 0);
    EXPECT(a->critical == 0);
    free(a);

    /* Leave the game's critical section and close its event. */
    ExitCriticalSection();
    EXPECT(critical == 0);
    StopRCnt(2);
    CloseEvent((u32)ev);
    return 0;
}

/* One flag, not a count: Enter twice masks once, one Exit unmasks once, a
 * second Exit does nothing; enter and leave again work as before. */
static int testCritical(void (*enter)(void), void (*leave)(void), const char* name) {
    critical = 0;
    masks = unmasks = 0;
    enter();
    EXPECTF(critical == 1 && masks == 1 && unmasks == 0, "%s: first Enter", name);
    enter();
    EXPECTF(critical == 1 && masks == 1 && unmasks == 0, "%s: second Enter masked %d", name, masks);
    leave();
    EXPECTF(critical == 0 && masks == 1 && unmasks == 1, "%s: first Exit", name);
    leave();
    EXPECTF(critical == 0 && masks == 1 && unmasks == 1, "%s: second Exit unmasked %d", name, unmasks);
    enter();
    EXPECTF(critical == 1 && masks == 2 && unmasks == 1, "%s: Enter again", name);
    leave();
    EXPECTF(critical == 0 && masks == 2 && unmasks == 2, "%s: Exit again", name);
    return 0;
}

static void enterCs(void) {
    EnterCriticalSection();
}

static void exitCs(void) {
    ExitCriticalSection();
}

int main(void) {
    snapshot(&powerOn);
    int status = testSize();
    status |= testFresh();
    status |= testSwap();
    status |= testCritical(enterCs, exitCs, "EnterCriticalSection");
    status |= testCritical(SwEnterCriticalSection, SwExitCriticalSection, "SwEnterCriticalSection");
    /* Mixed: a Sw Enter is the same flag as a plain Exit. */
    status |= testCritical(SwEnterCriticalSection, exitCs, "SwEnter/Exit");
    printf("system_apiparts: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
