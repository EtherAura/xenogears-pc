/* The soft reset (system/reset.c) without a game. Check which reset main
 * gets, the order of the hooks and the events left open by the card menu.
 *
 * Offline, portSoftReset clears only main's BSS (its data keeps what the game
 * wrote, as on the PS1). Online (netplayActive() returns 1) it restores main's
 * data and BSS, so a previous fight cannot seed the next. The order is
 * regionalMovieEnd, main's reset, etcSoftReset, apiSoftReset,
 * pcWideSetMode(PC_WIDE_KERNEL), portStartPrepare, pcArenaSoftReset (which
 * may swap back to disc 1 after the start's swap), transitionSpeedReset.
 *
 * The other hooks record their calls. LIBAPI runs against stub hw calls
 * through eight boots and a reset with a pending interrupt. */
#include "../libapi.c"

#include <stdio.h>
#include <string.h>
#include "pc_wide.h"

static int checks;
static int failures;
#include "test/check.h"

/* hw.c stubs. Keep the last queued interrupt to run after a reset. */
static int masks, unmasks;
static HwEvent queued;
static void* queuedArg;

void hwSafePoint(void) {}
void hwYield(void) {}
double hwNow(void) { return 0.0; }
double hwDotClockRate(void) { return HW_CPU_HZ; }
double hwHBlankRate(void) { return 15734.0; }
double hwAudioTime(double t) { return t; }
double hwAudioToGame(double t) { return t; }
void hwMaskInterrupts(void) { masks++; }
void hwUnmaskInterrupts(void) { unmasks++; }
void hwEventHandler(HwEvent fn) { (void)fn; }
void hwScheduleAt(double at, HwEvent fn, void* arg) {
    (void)at;
    queued = fn;
    queuedArg = arg;
}

static char record[512]; /* "movie bss:main etc ..." in call order */
static int online;       /* what netplayActive returns */

static void note(const char* what) {
    if (record[0] != '\0') strncat(record, " ", sizeof record - strlen(record) - 1);
    strncat(record, what, sizeof record - strlen(record) - 1);
}

static void noteName(const char* prefix, const char* name) {
    char s[128];
    snprintf(s, sizeof s, "%s:%s", prefix, name);
    note(s);
}

/* What reset.c calls in the rest of the port */
void regionalMovieEnd(void) { note("movie"); }
void portClearModuleBss(const char* name) { noteName("bss", name); }
void portResetModule(const char* name) { noteName("reset", name); }
void memorySoftReset(void) { note("memory"); }
void etcSoftReset(void) { note("etc"); }
int pcWideSetMode(int kind) {
    note(kind == PC_WIDE_KERNEL ? "kernel" : "other");
    return PC_WIDE_FIELD;
}
void portStartPrepare(void) { note("start"); }

/* reset.c's weak hooks, made strong */
int netplayActive(void) { return online; }
void pcArenaSoftReset(void) { note("arena"); }
void transitionSpeedReset(void) { note("transition"); }
void retailMemForget(void) { note("retail"); }

static void runReset(int netplay) {
    record[0] = '\0';
    online = netplay;
    portSoftReset();
}

static u32 openSlot(u32 slot, u32 cls, s32 spec, s32 mode) {
    u32 ev = (u32)OpenEvent(cls, spec, mode, NULL);
    EXPECTF(ev == (EV_DESC | slot), "slot %u got %08X", slot, ev);
    EXPECT(EnableEvent(ev) == 1);
    return ev;
}

/* Reset during the card menu. Only the tick and SPU events get closed.
 * Seven sets of leaked card events would leave two slots for the eighth
 * boot's four card events. */
static void testCardResets(void) {
    static const s32 specs[] = {EV_SPEC_IOE, EV_SPEC_ERROR, EV_SPEC_TIMEOUT, EV_SPEC_NEW};

    /* Give the other two counters nonzero generations too. */
    EXPECT(ResetRCnt(EV_CLASS_RCNT(0)) == 1);
    EXPECT(ResetRCnt(EV_CLASS_RCNT(1)) == 1);
    for (int boot = 1; boot <= 8; boot++) {
        u32 spu = openSlot(0, EV_CLASS_SPU, EV_SPEC_COMP, EVMD_NOINTR);
        u32 tick = openSlot(1, EV_CLASS_RCNT(2), EV_SPEC_INT, EVMD_INTR);
        EXPECT(SetRCnt(EV_CLASS_RCNT(2), 0x44E8, 0x1000) == 1);
        EXPECT(StartRCnt(EV_CLASS_RCNT(2)) == 1);
        u32 card[4];
        for (u32 i = 0; i < 4; i++) {
            card[i] = openSlot(i + 2, EV_CLASS_SWCARD, specs[i], EVMD_NOINTR);
        }
        DeliverEvent(EV_CLASS_SWCARD, EV_SPEC_TIMEOUT);
        EXPECTF(TestEvent(card[2]) == 1, "boot %d timeout", boot);
        EXPECT(TestEvent(card[2]) == 0);

        EXPECT(StopRCnt(EV_CLASS_RCNT(2)) == 1);
        EXPECT(CloseEvent(tick) == 1);
        EXPECT(CloseEvent(spu) == 1);
        SwEnterCriticalSection();
        uint32_t generation[3];
        for (int i = 0; i < 3; i++) generation[i] = counters[i].generation;
        runReset(0);
        for (int i = 0; i < 3; i++) {
            EXPECTF(counters[i].generation == generation[i], "boot %d counter %d", boot, i);
        }
        int occupied = 0;
        for (int i = 0; i < MAX_EVENTS; i++) {
            if (events[i].status != EVST_UNUSED) occupied++;
        }
        EXPECTF(occupied == 0, "boot %d left %d occupied slots", boot, occupied);
        EXPECT(masks == boot && unmasks == boot - 1);
        ExitCriticalSection(); /* ResetCallback on the next boot */
        EXPECT(masks == boot && unmasks == boot);
    }
}

static int runs;
static void handler(void) { runs++; }

/* EnableEvent queued a delivery while masked. Unmasking after the reset
 * must not run the old handler, even though the queue still has the slot. */
static void testPendingReset(void) {
    u32 ev = (u32)OpenEvent(EV_CLASS_RCNT(2), EV_SPEC_INT, EVMD_INTR, (void*)handler);
    DeliverEvent(EV_CLASS_RCNT(2), EV_SPEC_INT);
    SwEnterCriticalSection();
    EXPECT(EnableEvent(ev) == 1);
    EXPECT(queued == deliverPending && queuedArg == &events[0] && events[0].pending);
    runReset(1);
    EXPECT(events[0].status == EVST_UNUSED && !events[0].pending);
    ExitCriticalSection();
    if (queued != NULL) queued(queuedArg);
    EXPECT(runs == 0);
}

int main(void) {
    int orderFailures = 0;

    /* Offline: main's BSS cleared, its data left alone */
    runReset(0);
    EXPECTF(strstr(record, "bss:main") != NULL, "offline record \"%s\"", record);
    EXPECTF(strstr(record, "reset:") == NULL, "offline record \"%s\"", record);
    printf("resettest: offline reset: %s\n", record);

    /* Online: main's data and BSS restored, no separate BSS clear */
    runReset(1);
    EXPECTF(strstr(record, "reset:main") != NULL, "online record \"%s\"", record);
    EXPECTF(strstr(record, "bss:") == NULL, "online record \"%s\"", record);
    printf("resettest: online reset: %s\n", record);

    /* The hooks' order, both ways */
    runReset(0);
    if (strcmp(record, "movie bss:main memory etc kernel start arena transition retail") != 0) {
        fprintf(stderr, "resettest: offline order \"%s\"\n", record);
        orderFailures++;
    }
    runReset(1);
    if (strcmp(record, "movie reset:main memory etc kernel start arena transition retail") != 0) {
        fprintf(stderr, "resettest: online order \"%s\"\n", record);
        orderFailures++;
    }
    checks += 2;
    printf("resettest: order check: %s\n", orderFailures == 0 ? "ok" : "FAILED");

    testCardResets();
    testPendingReset();

    if (failures != 0 || orderFailures != 0) {
        fprintf(stderr, "resettest: %d of %d checks failed\n", failures + orderFailures, checks);
        return 1;
    }
    printf("resettest: %d checks passed\n", checks);
    return 0;
}
