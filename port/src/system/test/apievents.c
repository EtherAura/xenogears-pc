/*
 * The BIOS events of port/src/system/libapi.c (OpenEvent, CloseEvent,
 * EnableEvent, DisableEvent, DeliverEvent, TestEvent, UnDeliverEvent), no
 * clock and no queue: the file is included here, its hw.c calls are stubs and
 * hwScheduleAt records what it was given so the test runs a queued
 * deliverPending itself. Checks descriptors and their bounds, an EvMdNOINTR
 * event's delivery and TestEvent, UnDeliverEvent's class and spec, an
 * EvMdINTR event's handler (at once while enabled, once after EnableEvent when
 * delivered while disabled, never once closed), deliverPending's argument
 * check, TestEvent's yield after 64 misses, and the game's two BIOS stubs.
 * Run:
 *
 *   cmake --build <build> --target system_apievents && <build>/system_apievents
 */

#include "../libapi.c"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int checks, failures;

#include "test/check.h"

/* ---- hw.c, stubbed ---- */

static int safePoints, yields;
static int scheduled;     /* hwScheduleAt calls */
static HwEvent schedFn;   /* the last one's handler and argument */
static void* schedArg;
static double schedAt;
static int handlers;      /* hwEventHandler registrations */

void hwSafePoint(void) {
    safePoints++;
}

double hwNow(void) {
    return 1.5;
}

void hwYield(void) {
    yields++;
}

void hwMaskInterrupts(void) {
}

void hwUnmaskInterrupts(void) {
}

void hwScheduleAt(double at, HwEvent fn, void* arg) {
    scheduled++;
    schedAt = at;
    schedFn = fn;
    schedArg = arg;
}

void hwEventHandler(HwEvent fn) {
    (void)fn;
    handlers++;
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

/* ---- handlers ---- */

static int runsA, runsB;

static void handlerA(void) {
    runsA++;
}

static void handlerB(void) {
    runsB++;
}

#define CLS1 EV_CLASS_RCNT(2)
#define CLS2 EV_CLASS_SWCARD
#define NOINTR EVMD_NOINTR
#define INTR EVMD_INTR

/* Every event closed and the counters at zero (the file's statics are ours). */
static void reset(void) {
    memset(events, 0, sizeof events);
    testMisses = 0;
    safePoints = yields = scheduled = 0;
    schedFn = NULL;
    schedArg = NULL;
    schedAt = 0;
    runsA = runsB = 0;
}

/* ---- cases ---- */

/* Descriptors are 0xF1000000 | slot, in slot order; the 33rd open fails. */
static int testOpen(void) {
    reset();
    for (u32 i = 0; i < MAX_EVENTS; i++) {
        s32 ev = OpenEvent(CLS1, EV_SPEC_INT, NOINTR, NULL);
        EXPECTF((u32)ev == (0xF1000000u | i), "slot %u: %08X", i, (u32)ev);
    }
    EXPECT(OpenEvent(CLS1, EV_SPEC_INT, NOINTR, NULL) == -1);
    /* A closed slot is reused. */
    EXPECT(CloseEvent(0xF1000007u) == 1);
    EXPECT((u32)OpenEvent(CLS2, EV_SPEC_INT, NOINTR, NULL) == 0xF1000007u);
    EXPECT(OpenEvent(CLS1, EV_SPEC_INT, NOINTR, NULL) == -1);
    return 0;
}

/* A bad descriptor, a slot past the table and a closed slot: 0 from each. */
static int testBadDescriptors(void) {
    reset();
    u32 open = (u32)OpenEvent(CLS1, EV_SPEC_INT, NOINTR, NULL);
    CHECK(open == 0xF1000000u);
    /* No descriptor; other high halves (slot 0's, open, with them); slots 32
     * and 0xFFFF; slots 1 and 5, never opened. */
    static const u32 bad[] = { 0,           0xF2000000u, 0xF0000000u, 0x01000000u, 0xF1010000u,
                               0xF1000020u, 0xF100FFFFu, 0xF1000001u, 0xF1000005u };
    for (size_t k = 0; k < sizeof bad / sizeof bad[0]; k++) {
        u32 ev = bad[k];
        EXPECTF(CloseEvent(ev) == 0, "close %08X", ev);
        EXPECTF(EnableEvent(ev) == 0, "enable %08X", ev);
        EXPECTF(DisableEvent(ev) == 0, "disable %08X", ev);
        EXPECTF(TestEvent(ev) == 0, "test %08X", ev);
    }
    /* None touched the open one. */
    EXPECT(events[0].status == EVST_WAIT);
    /* A slot closed after being open. */
    EXPECT(CloseEvent(open) == 1);
    EXPECT(CloseEvent(open) == 0);
    EXPECT(EnableEvent(open) == 0);
    EXPECT(DisableEvent(open) == 0);
    EXPECT(TestEvent(open) == 0);
    return 0;
}

/* EvMdNOINTR: delivered while enabled, TestEvent says so once; delivered
 * while disabled (WAIT), nothing; another class or spec, nothing. */
static int testNoIntr(void) {
    reset();
    u32 ev = (u32)OpenEvent(CLS1, EV_SPEC_INT, NOINTR, (void*)handlerA);
    CHECK(ev == 0xF1000000u);

    DeliverEvent(CLS1, EV_SPEC_INT); /* WAIT: not delivered */
    EXPECT(TestEvent(ev) == 0);
    EXPECT(EnableEvent(ev) == 1);
    EXPECT(TestEvent(ev) == 0); /* nor later, once enabled */

    DeliverEvent(CLS2, EV_SPEC_INT);
    DeliverEvent(CLS1, EV_SPEC_IOE);
    EXPECT(TestEvent(ev) == 0);

    DeliverEvent(CLS1, EV_SPEC_INT);
    EXPECT(TestEvent(ev) == 1);
    EXPECT(TestEvent(ev) == 0);
    EXPECT(runsA == 0); /* no handler run for NOINTR */
    EXPECT(scheduled == 0);

    /* Delivered twice before a test: one TestEvent hit. */
    DeliverEvent(CLS1, EV_SPEC_INT);
    DeliverEvent(CLS1, EV_SPEC_INT);
    EXPECT(TestEvent(ev) == 1);
    EXPECT(TestEvent(ev) == 0);

    /* Disabled again: not delivered. */
    EXPECT(DisableEvent(ev) == 1);
    DeliverEvent(CLS1, EV_SPEC_INT);
    EXPECT(TestEvent(ev) == 0);
    return 0;
}

/* UnDeliverEvent undoes a delivery for its class and spec only. */
static int testUnDeliver(void) {
    reset();
    u32 a = (u32)OpenEvent(CLS1, EV_SPEC_INT, NOINTR, NULL);
    u32 b = (u32)OpenEvent(CLS1, EV_SPEC_IOE, NOINTR, NULL);
    u32 c = (u32)OpenEvent(CLS2, EV_SPEC_INT, NOINTR, NULL);
    CHECK(EnableEvent(a) == 1 && EnableEvent(b) == 1 && EnableEvent(c) == 1);
    DeliverEvent(CLS1, EV_SPEC_INT);
    DeliverEvent(CLS1, EV_SPEC_IOE);
    DeliverEvent(CLS2, EV_SPEC_INT);
    EXPECT(UnDeliverEvent(CLS1, EV_SPEC_INT) == 1);
    EXPECT(TestEvent(a) == 0);
    EXPECT(TestEvent(b) == 1);
    EXPECT(TestEvent(c) == 1);
    /* Undone, it is ACTIVE again: the next delivery counts. */
    DeliverEvent(CLS1, EV_SPEC_INT);
    EXPECT(TestEvent(a) == 1);
    return 0;
}

/* EvMdINTR: the handler runs on delivery while enabled; delivered while
 * disabled, once after EnableEvent through the queued deliverPending; not at
 * all when closed first. */
static int testIntr(void) {
    reset();
    u32 a = (u32)OpenEvent(CLS1, EV_SPEC_INT, INTR, (void*)handlerA);
    CHECK(a == 0xF1000000u);
    CHECK(EnableEvent(a) == 1);
    EXPECT(scheduled == 0); /* nothing pending */
    DeliverEvent(CLS1, EV_SPEC_INT);
    EXPECT(runsA == 1);
    DeliverEvent(CLS1, EV_SPEC_IOE);
    DeliverEvent(CLS2, EV_SPEC_INT);
    EXPECT(runsA == 1);
    EXPECT(TestEvent(a) == 0); /* an INTR delivery is not a TestEvent hit */
    DeliverEvent(CLS1, EV_SPEC_INT);
    EXPECT(runsA == 2);

    /* Delivered while disabled: kept, run once after EnableEvent's queue entry. */
    reset();
    a = (u32)OpenEvent(CLS1, EV_SPEC_INT, INTR, (void*)handlerA);
    DeliverEvent(CLS1, EV_SPEC_INT);
    DeliverEvent(CLS1, EV_SPEC_INT);
    EXPECT(runsA == 0);
    EXPECT(scheduled == 0);
    CHECK(EnableEvent(a) == 1);
    EXPECT(runsA == 0); /* not run inside EnableEvent */
    CHECK(scheduled == 1);
    EXPECT(schedFn == deliverPending);
    EXPECT(schedArg == &events[0]);
    EXPECT(schedAt == hwNow());
    schedFn(schedArg);
    EXPECT(runsA == 1);
    schedFn(schedArg); /* a second run of the same entry: nothing pending */
    EXPECT(runsA == 1);
    CHECK(DisableEvent(a) == 1 && EnableEvent(a) == 1);
    EXPECT(scheduled == 1); /* nothing pending, nothing queued */

    /* Enabled again before the queue ran, then disabled: the entry finds it
     * WAIT and leaves it pending; the next EnableEvent queues it again. */
    reset();
    a = (u32)OpenEvent(CLS1, EV_SPEC_INT, INTR, (void*)handlerA);
    DeliverEvent(CLS1, EV_SPEC_INT);
    CHECK(EnableEvent(a) == 1 && scheduled == 1);
    CHECK(DisableEvent(a) == 1);
    deliverPending(schedArg);
    EXPECT(runsA == 0);
    CHECK(EnableEvent(a) == 1);
    EXPECT(scheduled == 2);
    deliverPending(schedArg);
    EXPECT(runsA == 1);

    /* Delivered while disabled, then closed: never queued, never run. */
    reset();
    a = (u32)OpenEvent(CLS1, EV_SPEC_INT, INTR, (void*)handlerA);
    DeliverEvent(CLS1, EV_SPEC_INT);
    CHECK(CloseEvent(a) == 1);
    EXPECT(scheduled == 0);
    EXPECT(runsA == 0);
    /* The slot reopened: the old delivery is not carried over. */
    u32 b = (u32)OpenEvent(CLS1, EV_SPEC_INT, INTR, (void*)handlerB);
    CHECK(b == a);
    CHECK(EnableEvent(b) == 1);
    EXPECT(scheduled == 0);
    EXPECT(runsA == 0 && runsB == 0);

    /* Queued by EnableEvent, closed before the queue ran: not run. */
    reset();
    a = (u32)OpenEvent(CLS1, EV_SPEC_INT, INTR, (void*)handlerA);
    DeliverEvent(CLS1, EV_SPEC_INT);
    CHECK(EnableEvent(a) == 1 && scheduled == 1);
    CHECK(CloseEvent(a) == 1);
    deliverPending(schedArg);
    EXPECT(runsA == 0);

    /* No handler: a delivery runs nothing and does not crash. */
    reset();
    a = (u32)OpenEvent(CLS1, EV_SPEC_INT, INTR, NULL);
    CHECK(EnableEvent(a) == 1);
    DeliverEvent(CLS1, EV_SPEC_INT);
    EXPECT(runsA == 0);
    return 0;
}

/* deliverPending takes only a pointer to one of events[]: an argument
 * outside it or between two events runs nothing. */
static int testDeliverPendingArg(void) {
    reset();
    u32 a = (u32)OpenEvent(CLS1, EV_SPEC_INT, INTR, (void*)handlerA);
    u32 b = (u32)OpenEvent(CLS1, EV_SPEC_IOE, INTR, (void*)handlerB);
    DeliverEvent(CLS1, EV_SPEC_INT);
    DeliverEvent(CLS1, EV_SPEC_IOE);
    CHECK(EnableEvent(a) == 1 && EnableEvent(b) == 1);
    CHECK(events[0].pending && events[1].pending);

    uptr base = (uptr)events;
    const uptr bad[] = {
        0,
        base - sizeof events[0],
        base - 1,
        base + 1,
        base + sizeof events[0] + 4,
        base + sizeof events[0] - 1,
        base + sizeof events,
        base + sizeof events + sizeof events[0],
        (uptr)&testMisses,
    };
    for (size_t k = 0; k < sizeof bad / sizeof bad[0]; k++) {
        deliverPending((void*)bad[k]);
        EXPECTF(runsA == 0 && runsB == 0, "arg %zu ran a handler (%d, %d)", k, runsA, runsB);
    }
    EXPECT(events[0].pending && events[1].pending);

    /* The real ones still run. */
    deliverPending((void*)&events[1]);
    EXPECT(runsA == 0 && runsB == 1);
    deliverPending((void*)&events[0]);
    EXPECT(runsA == 1 && runsB == 1);
    return 0;
}

/* The 64th TestEvent miss in a row yields once; a hit starts the count over. */
static int testYield(void) {
    reset();
    u32 ev = (u32)OpenEvent(CLS1, EV_SPEC_INT, NOINTR, NULL);
    CHECK(EnableEvent(ev) == 1);
    for (int i = 1; i <= 63; i++) {
        TestEvent(ev);
    }
    EXPECT(yields == 0);
    TestEvent(ev);
    EXPECT(yields == 1);
    for (int i = 1; i <= 63; i++) {
        TestEvent(ev);
    }
    EXPECT(yields == 1);
    TestEvent(ev);
    EXPECT(yields == 2);

    /* Misses on a bad descriptor count too. */
    for (int i = 1; i <= 64; i++) {
        TestEvent(0);
    }
    EXPECT(yields == 3);

    /* 40 misses, a hit, then 63 misses: no yield. */
    for (int i = 0; i < 40; i++) {
        TestEvent(ev);
    }
    DeliverEvent(CLS1, EV_SPEC_INT);
    EXPECT(TestEvent(ev) == 1);
    for (int i = 0; i < 63; i++) {
        TestEvent(ev);
    }
    EXPECT(yields == 3);
    TestEvent(ev);
    EXPECT(yields == 4);
    return 0;
}

/* The game's BIOS stubs: B(0Bh) TestEvent and B(20h) UnDeliverEvent. */
static int testStubs(void) {
    reset();
    u32 ev = (u32)OpenEvent(CLS1, EV_SPEC_INT, NOINTR, NULL);
    CHECK(EnableEvent(ev) == 1);
    EXPECT(func_80040494(ev) == 0);
    DeliverEvent(CLS1, EV_SPEC_INT);
    EXPECT(func_80040494(ev) == 1);
    EXPECT(func_80040494(ev) == 0);
    EXPECT(func_80040494(0xF1000020u) == 0);

    DeliverEvent(CLS1, EV_SPEC_INT);
    func_800404C4(CLS2, EV_SPEC_INT); /* another class: kept */
    func_800404C4(CLS1, EV_SPEC_IOE); /* another spec: kept */
    func_800404C4(CLS1, EV_SPEC_INT);
    EXPECT(TestEvent(ev) == 0);
    DeliverEvent(CLS1, EV_SPEC_INT);
    func_800404C4(CLS2, EV_SPEC_INT);
    EXPECT(TestEvent(ev) == 1);
    return 0;
}

int main(void) {
    /* deliverPending and counterInterrupt registered by the file's constructors. */
    EXPECTF(handlers == 2, "%d handlers registered", handlers);
    int status = testOpen();
    status |= testBadDescriptors();
    status |= testNoIntr();
    status |= testUnDeliver();
    status |= testIntr();
    status |= testDeliverPendingArg();
    status |= testYield();
    status |= testStubs();
    printf("system_apievents: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
