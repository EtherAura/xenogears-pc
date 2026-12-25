/*
 * The root counters of port/src/system/libapi.c (SetRCnt, GetRCnt, StartRCnt,
 * StopRCnt, ResetRCnt, apiAudioClockChanged), no clock and no queue: the file
 * is included here, hwNow is a value the test sets, the audio clock is the
 * game's, the dot clock and line rates are fixed and hwScheduleAt records what
 * it was given so the test runs a queued counterInterrupt itself. Checks the
 * mode register SetRCnt writes, each counter's rate as GetRCnt counts it,
 * GetRCnt's wrap at the target and at 0x10000, StartRCnt's one interrupt, the
 * generation guard after StopRCnt, SetRCnt and ResetRCnt, a live interrupt's
 * next one and its event (and a long stall's skipped backlog), an argument
 * naming no counter, the index bound of each call, and counter 2 queued again
 * when the audio clock changes. Run:
 *
 *   cmake --build <build> --target system_apircnt && <build>/system_apircnt
 */

#include "../libapi.c"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int checks, failures;

#include "test/check.h"

/* ---- hw.c, stubbed ---- */

#define DOT_HZ 1000.0   /* counter 0's dot clock: a tick a millisecond */
#define HBLANK_HZ 100.0 /* counter 1's lines */

static double now = 10.0;
static int scheduled;   /* hwScheduleAt calls */
static HwEvent schedFn; /* the last one's handler, time and argument */
static void* schedArg;
static double schedAt;

void hwSafePoint(void) {
}

double hwNow(void) {
    return now;
}

void hwYield(void) {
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
}

double hwDotClockRate(void) {
    return DOT_HZ;
}

double hwHBlankRate(void) {
    return HBLANK_HZ;
}

double hwAudioTime(double t) {
    return t;
}

double hwAudioToGame(double a) {
    return a;
}

/* ---- events ---- */

static int runs[3]; /* each counter's EvMdINTR handler */

static void onRcnt0(void) {
    runs[0]++;
}

static void onRcnt1(void) {
    runs[1]++;
}

static void onRcnt2(void) {
    runs[2]++;
}

static void reset(void) {
    memset(events, 0, sizeof events);
    memset(counters, 0, sizeof counters);
    counters[1].mode = 0x100;
    memset(runs, 0, sizeof runs);
    now = 10.0;
    scheduled = 0;
    schedFn = NULL;
    schedArg = NULL;
    schedAt = 0;
}

/* An enabled EvMdINTR event on each counter's interrupt. */
static void openEvents(void) {
    static void (*const fn[3])(void) = { onRcnt0, onRcnt1, onRcnt2 };
    for (int n = 0; n < 3; n++) {
        s32 ev = OpenEvent(EV_CLASS_RCNT(n), EV_SPEC_INT, EVMD_INTR, (void*)fn[n]);
        EnableEvent((u32)ev);
    }
}

static void* argOf(int n, uint32_t generation) {
    return (void*)(((uptr)generation << 2) | (uptr)n);
}

/* ---- cases ---- */

/* SetRCnt's mode register: reset at target and repeat always; counters 0-1
 * take 0x10 (bit 0, the gate) and count their own clock (0x100) unless mode
 * bit 0; counter 2 divides by 8 (0x200) unless mode bit 0; 0x1000 is the
 * interrupt at target (0x10). */
static int testMode(void) {
    static const struct {
        int n;
        s32 mode;
        u16 want;
    } cases[] = {
        { 0, 0x0000, 0x148 }, { 0, 0x0010, 0x149 }, { 0, 0x0001, 0x048 }, { 0, 0x0011, 0x049 },
        { 1, 0x0000, 0x148 }, { 1, 0x0010, 0x149 }, { 1, 0x0001, 0x048 }, { 1, 0x0011, 0x049 },
        { 2, 0x0000, 0x248 }, { 2, 0x0001, 0x048 }, { 2, 0x0010, 0x248 },
        { 0, 0x1000, 0x158 }, { 0, 0x1011, 0x059 }, { 1, 0x1001, 0x058 },
        { 2, 0x1000, 0x258 }, { 2, 0x1001, 0x058 },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        reset();
        now = 12.5;
        int n = cases[i].n;
        EXPECTF(SetRCnt((u32)n, 0x1234, cases[i].mode) == 1, "counter %d mode %#x", n, cases[i].mode);
        EXPECTF(counters[n].mode == cases[i].want, "counter %d mode %#x: register %#x, want %#x", n,
                cases[i].mode, counters[n].mode, cases[i].want);
        EXPECTF(counters[n].target == 0x1234, "counter %d: target %#x", n, counters[n].target);
        EXPECTF(counters[n].base == 12.5, "counter %d: base %f", n, counters[n].base);
        EXPECTF(scheduled == 0, "counter %d mode %#x: queued before StartRCnt", n, cases[i].mode);
    }

    /* The BIOS descriptor's class bits are not the index. */
    reset();
    EXPECT(SetRCnt(0xF2000002u, 0x44E8, 0x1000) == 1);
    EXPECT(counters[2].mode == 0x258 && counters[2].target == 0x44E8);
    EXPECT(counters[0].mode == 0 && counters[0].target == 0);
    return 0;
}

/* counterRate: counter 0 the dot clock or the CPU, counter 1 the lines or the
 * CPU, counter 2 the CPU over 8 or the CPU, as GetRCnt counts. */
static int testRate(void) {
    static const struct {
        int n;
        s32 mode;
        double dt;
        s32 want;
    } cases[] = {
        { 0, 0, 0.5, 500 },      /* DOT_HZ */
        { 0, 1, 0.001, 33868 },  /* HW_CPU_HZ */
        { 1, 0, 0.5, 50 },       /* HBLANK_HZ */
        { 1, 1, 0.001, 33868 },  /* HW_CPU_HZ */
        { 2, 0, 0.008, 33868 },  /* HW_CPU_HZ / 8 */
        { 2, 1, 0.001, 33868 },  /* HW_CPU_HZ */
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        reset();
        int n = cases[i].n;
        SetRCnt((u32)n, 0, cases[i].mode);
        EXPECTF(GetRCnt((u32)n) == 0, "counter %d mode %d: count at the reset", n, cases[i].mode);
        now += cases[i].dt;
        s32 got = GetRCnt((u32)n);
        EXPECTF(got == cases[i].want, "counter %d mode %d: %d ticks, want %d", n, cases[i].mode, got,
                cases[i].want);
    }
    return 0;
}

/* GetRCnt wraps at the target, at 0x10000 when the target is 0 or when the
 * mode has no reset-at-target bit; ResetRCnt starts the count again. */
static int testWrap(void) {
    reset();
    SetRCnt(0, 300, 0);
    now += 0.5;
    EXPECTF(GetRCnt(0) == 200, "500 %% 300: %d", GetRCnt(0));
    now += 0.25;
    EXPECTF(GetRCnt(0) == 150, "750 %% 300: %d", GetRCnt(0));

    reset();
    SetRCnt(0, 0, 0);
    now += 70.0;
    EXPECTF(GetRCnt(0) == 70000 % 0x10000, "target 0: %d", GetRCnt(0));

    reset();
    SetRCnt(0, 300, 0);
    counters[0].mode &= (u16)~0x8;
    now += 70.0;
    EXPECTF(GetRCnt(0) == 70000 % 0x10000, "no reset at target: %d", GetRCnt(0));

    reset();
    SetRCnt(0, 0, 0);
    now += 0.25;
    EXPECT(ResetRCnt(0) == 1);
    EXPECT(GetRCnt(0) == 0);
    now += 0.125;
    EXPECTF(GetRCnt(0) == 125, "after ResetRCnt: %d", GetRCnt(0));
    return 0;
}

/* StartRCnt queues one interrupt a period after the count's base; a second
 * StartRCnt queues none. A counter with no interrupt at target queues none. */
static int testStart(void) {
    reset();
    SetRCnt(0, 250, 0x1000); /* 250 dot ticks: 0.25 s */
    now += 0.125;            /* the base stays at SetRCnt's time */
    EXPECT(StartRCnt(0) == 1);
    EXPECTF(scheduled == 1, "%d queued", scheduled);
    EXPECT(schedFn == counterInterrupt);
    EXPECTF(schedAt == 10.25, "at %f", schedAt);
    EXPECT(schedArg == argOf(0, counters[0].generation));
    EXPECT(counters[0].irqEnabled == 1);

    EXPECT(StartRCnt(0) == 1);
    EXPECTF(scheduled == 1, "second StartRCnt: %d queued", scheduled);

    /* Counter 2 at the sound driver's 240 Hz, on the audio clock. */
    reset();
    SetRCnt(2, 0x44E8, 0x1000);
    StartRCnt(2);
    EXPECT(scheduled == 1);
    double want = 10.0 + 0x44E8 / (HW_CPU_HZ / 8);
    EXPECTF(schedAt == want, "counter 2 at %.9f, want %.9f", schedAt, want);
    EXPECT(schedArg == argOf(2, counters[2].generation));

    reset();
    SetRCnt(1, 100, 0);
    EXPECT(StartRCnt(1) == 1);
    EXPECTF(scheduled == 0, "no interrupt at target: %d queued", scheduled);
    EXPECT(counters[1].irqEnabled == 1);
    return 0;
}

/* A queued interrupt after StopRCnt, SetRCnt or ResetRCnt finds its generation
 * stale: no event, nothing queued. */
static int testStale(void) {
    for (int how = 0; how < 3; how++) {
        static const char* const name[3] = { "StopRCnt", "SetRCnt", "ResetRCnt" };
        reset();
        openEvents();
        SetRCnt(0, 250, 0x1000);
        StartRCnt(0);
        void* old = schedArg;
        switch (how) {
        case 0:
            EXPECT(StopRCnt(0) == 1);
            break;
        case 1:
            SetRCnt(0, 250, 0x1000);
            break;
        default:
            ResetRCnt(0);
            break;
        }
        EXPECTF(schedArg != old || how == 0, "%s: queued the same generation", name[how]);
        int before = scheduled;
        now = 10.25;
        counterInterrupt(old);
        EXPECTF(runs[0] == 0, "%s: %d events", name[how], runs[0]);
        EXPECTF(scheduled == before, "%s: queued again", name[how]);
    }
    return 0;
}

/* A live interrupt queues the next a period on and delivers the counter's
 * event (to that counter's only); after a stall of more than 0.25 s the next
 * is a period after now. */
static int testLive(void) {
    reset();
    openEvents();
    SetRCnt(0, 250, 0x1000);
    StartRCnt(0);
    void* arg = schedArg;

    now = 10.25;
    counterInterrupt(arg);
    EXPECTF(runs[0] == 1, "%d events", runs[0]);
    EXPECT(runs[1] == 0 && runs[2] == 0);
    EXPECTF(scheduled == 2, "%d queued", scheduled);
    EXPECT(schedFn == counterInterrupt && schedArg == arg);
    EXPECTF(schedAt == 10.5, "next at %f", schedAt);

    /* Late, but not by more than 0.25 s: no skip. 10.75 is now - 0.25. */
    now = 11.0;
    counterInterrupt(arg);
    EXPECT(runs[0] == 2);
    EXPECTF(schedAt == 10.75, "at the stall's edge: next at %f", schedAt);

    /* A stall: the backlog skipped. */
    now = 20.0;
    counterInterrupt(arg);
    EXPECT(runs[0] == 3);
    EXPECTF(schedAt == 20.25, "after a stall: next at %f", schedAt);
    EXPECT(counters[0].nextIrq == 20.25);

    /* Counter 2's event class is its own. */
    reset();
    openEvents();
    SetRCnt(2, 0x44E8, 0x1000);
    StartRCnt(2);
    now = schedAt;
    counterInterrupt(schedArg);
    EXPECT(runs[2] == 1 && runs[0] == 0 && runs[1] == 0);
    return 0;
}

/* An argument whose index is 3 names no counter. */
static int testBadIndex(void) {
    reset();
    openEvents();
    SetRCnt(0, 250, 0x1000);
    StartRCnt(0);
    int before = scheduled;
    for (uint32_t g = 0; g < 4; g++) {
        counterInterrupt(argOf(3, g));
    }
    counterInterrupt(argOf(3, counters[0].generation));
    EXPECT(scheduled == before);
    EXPECT(runs[0] == 0 && runs[1] == 0 && runs[2] == 0);

    /* Each call's index bound. */
    reset();
    EXPECT(SetRCnt(3, 100, 0x1000) == 0);
    EXPECT(SetRCnt(0xF2000003u, 100, 0x1000) == 0);
    EXPECT(GetRCnt(3) == 0);
    EXPECT(StartRCnt(3) == 0);
    EXPECT(ResetRCnt(3) == 0);
    EXPECT(SetRCnt(0xFFFF, 100, 0) == 0);
    EXPECT(scheduled == 0);
    for (int n = 0; n < 3; n++) {
        EXPECTF(counters[n].generation == 0 && counters[n].irqEnabled == 0, "counter %d touched", n);
    }
    return 0;
}

/* A rate change requeues counter 2 with a new generation only while it
 * interrupts and the target is still ahead of the change. */
static int testAudioClock(void) {
    reset();
    openEvents();
    SetRCnt(2, 0x44E8, 0x1000);
    StartRCnt(2);
    void* old = schedArg;
    double next = counters[2].nextIrq;
    uint32_t gen = counters[2].generation;
    apiAudioClockChanged(now);
    EXPECTF(scheduled == 2, "%d queued", scheduled);
    EXPECT(counters[2].generation == gen + 1);
    EXPECT(schedFn == counterInterrupt && schedArg == argOf(2, gen + 1));
    EXPECTF(schedAt == next, "at %f, want %f", schedAt, next);
    EXPECT(counters[2].nextIrq == next);

    /* The old entry is stale, the new one live. */
    void* fresh = schedArg;
    now = next;
    counterInterrupt(old);
    EXPECT(runs[2] == 0 && scheduled == 2);
    counterInterrupt(fresh);
    EXPECT(runs[2] == 1 && scheduled == 3);

    /* A change exactly at the next target, then another before delivery.
     * Both leave the one queued interrupt live. */
    now = counters[2].nextIrq;
    apiAudioClockChanged(now);
    EXPECT(scheduled == 3 && counters[2].generation == gen + 1);
    now += 0.001;
    apiAudioClockChanged(now);
    EXPECT(scheduled == 3 && counters[2].generation == gen + 1);
    counterInterrupt(schedArg);
    EXPECT(runs[2] == 2 && scheduled == 4);

    /* A delay between the change and this call takes the clock to the
     * target. It was still ahead at the anchor, so it must move. */
    double anchor = now;
    now = counters[2].nextIrq;
    apiAudioClockChanged(anchor);
    EXPECT(scheduled == 5 && counters[2].generation == gen + 2);

    /* Not started: nothing. */
    reset();
    SetRCnt(2, 0x44E8, 0x1000);
    gen = counters[2].generation;
    apiAudioClockChanged(now);
    EXPECT(scheduled == 0 && counters[2].generation == gen);

    /* Started but no interrupt at target: nothing. */
    reset();
    SetRCnt(2, 0x44E8, 0);
    StartRCnt(2);
    gen = counters[2].generation;
    apiAudioClockChanged(now);
    EXPECT(scheduled == 0 && counters[2].generation == gen);

    /* Stopped: nothing. */
    reset();
    SetRCnt(2, 0x44E8, 0x1000);
    StartRCnt(2);
    StopRCnt(2);
    gen = counters[2].generation;
    int before = scheduled;
    apiAudioClockChanged(now);
    EXPECT(scheduled == before && counters[2].generation == gen);

    /* Counter 0 interrupting is not counter 2. */
    reset();
    SetRCnt(0, 250, 0x1000);
    StartRCnt(0);
    apiAudioClockChanged(now);
    EXPECT(scheduled == 1);
    return 0;
}

int main(void) {
    int status = testMode();
    status |= testRate();
    status |= testWrap();
    status |= testStart();
    status |= testStale();
    status |= testLive();
    status |= testBadIndex();
    status |= testAudioClock();
    printf("system_apircnt: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
