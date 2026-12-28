/* The stepped clock in hwBusy, across a speed change or a soft reset, and
 * during the boot waits with an F1 reset pending. The sound tick's two counter
 * reads cost one safe point each, enough to carry it across the first NTSC
 * vblank. Also the real clock during a pause or a spin wait. */
#include <SDL3/SDL.h>

static Uint64 fakeNs, fakeStepNs;
static Uint64 testTicks(void) {
    if (!fakeNs) return SDL_GetTicksNS();
    fakeNs += fakeStepNs;
    return fakeNs;
}
#define SDL_GetTicksNS testTicks
#include "../hw.c"
#undef SDL_GetTicksNS
#include "../libapi.c"
static int checks, failures;
#include "test/check.h"
#include "test/env.h"

int cpuTimingOn; /* hw.c's weak data reference needs a definition on PE */
int16_t musicStatusFlag;
void padInit(void) {}
void padVBlank(void) {}
void quitInit(void) {}
void quitPoll(int pump) { (void)pump; }
void stallInit(void) {}
void invariantVBlank(void) {}
void slowdownSafePoint(void) {}
void spuSync(double now) { (void)now; }

static const double tickAt = 48e-6 + 4.0 / 240;
static int depth, order, tickOrder, vblankOrder;
static double tickStart, tickExit, vblankAt;

static int resetPending, resets, resetOutside;
static uint32_t resetAt;

int portTakeSoftReset(void) {
    int pending = resetPending;
    resetPending = 0;
    return pending;
}

void softReboot(void) {
    resets++;
    resetAt = hwVSyncCount();
    resetOutside = !delivering && depth == 0;
}

static void tick(void* arg) {
    (void)arg;
    depth++;
    EXPECT(depth == 1);
    tickStart = hwNow();
    hwSafePoint();
    hwSafePoint();
    tickExit = hwNow();
    tickOrder = ++order;
    depth--;
}
HW_EVENT_HANDLER(tick)

static int fired;
static void timer(void* arg) {
    int* timerOrder = arg;
    if (timerOrder) *timerOrder = ++order;
    fired++;
}
HW_EVENT_HANDLER(timer)

void etcVBlank(void) {
    depth++;
    EXPECT(depth == 1);
    vblankAt = hwNow();
    vblankOrder = ++order;
    depth--;
}

static void resetClock(void) {
    hwSetSteppedClock(1, 0);
    clockHold = 0;
    clockDefer = 0;
    clockDeferred = 0;
    queueCount = 0;
    queueSeq = 0;
}

static double startVBlanks(void) {
    resetClock();
    depth = order = tickOrder = vblankOrder = 0;
    tickStart = tickExit = vblankAt = 0;
    hwSetVideoStandard(0);
    hwSetDisplayTiming(0, 10);
    vblankCount = 0;
    nextVBlank = hwVSyncPeriod();
    hwScheduleAt(nextVBlank, vblankInterrupt, NULL);
    return nextVBlank;
}

static double freshClock(void) {
    double period = startVBlanks();
    hwScheduleAt(tickAt, tick, NULL);
    return period;
}

static void checkCrossing(double period, double expectedEnd) {
    double returned = hwNow();
    EXPECT(depth == 0);
    EXPECT(tickOrder == 1 && vblankOrder == 2);
    EXPECT(fabs(tickStart - tickAt) < 1e-12);
    EXPECT(fabs(tickExit - (tickAt + 2e-6)) < 1e-12);
    EXPECTF(hwVSyncCount() == 1, "%u vblanks before return at %.3f us", hwVSyncCount(), returned * 1e6);
    EXPECTF(fabs(vblankAt - tickExit) < 1e-12, "tick exited at %.3f us, vblank at %.3f us",
            tickExit * 1e6, vblankAt * 1e6);
    EXPECT(tickStart <= tickExit && tickExit <= vblankAt && vblankAt <= returned);
    EXPECT(fabs(returned - expectedEnd) < 1e-12);
    EXPECT(fabs(nextEventTime() - 2 * period) < 1e-12);
}

static void testBusyPastTick(void) {
    double period = freshClock();
    hwBusy(period + 5e-6);
    checkCrossing(period, period + 5e-6);
}

static void testBusyEndsDuringTick(void) {
    double period = freshClock();
    hwBusy(period + 1e-9);
    checkCrossing(period, tickAt + 2e-6);
}

static int slowOnFirstVBlank, audioTicks;
static uint32_t tickVBlank;

void battleSpeedVBlank(void) {
    if (slowOnFirstVBlank && hwVSyncCount() == 1) hwSetGameSpeed(1);
}

static void audioTick(void) {
    audioTicks++;
    tickOrder = ++order;
    tickVBlank = hwVSyncCount();
    tickStart = hwNow();
}

/* Two vblanks are due at the same yield. The first ends 4x, with a sound
 * tick already due 1 ms before the second. */
static void testOverdueTick(void) {
    HwPart hw = {.stepClock = 1, .gameSpeed = 1};
    ApiPart api;
    uint32_t savedCount = vblankCount, savedBeat = hwHeartbeat(), savedPoints = hwGameSafePoints;
    double savedNext = nextVBlank;

    /* Borrow a clean queue, audio anchors, counters and events. */
    hwWorldPartSwap(&hw);
    apiWorldPartInit(&api);
    apiWorldPartSwap(&api);
    audioTicks = 0;
    double v = startVBlanks();
    double p = 1.0 / 240;
    double base = 2 * v - 0.001 - 4 * p;
    double late = 2 * v + 0.001;
    double next = 2 * v + 0.0005 + p;
    hwSetGameSpeed(4);
    s32 ev = OpenEvent(EV_CLASS_RCNT(2), EV_SPEC_INT, EVMD_INTR, (void*)audioTick);
    EXPECT(ev != -1);
    stepNow = base - STEP_SAFE_POINT_COST; /* SetRCnt takes one more safe point */
    EXPECT(SetRCnt(2, 0x44E8, 0x1000));
    EXPECT(StartRCnt(2));
    EXPECT(EnableEvent((u32)ev));
    EXPECT(fabs(counters[2].base - base / 4) < 1e-12);
    EXPECT(fabs(counters[2].nextIrq - (2 * v - 0.001) / 4) < 1e-12);
    EXPECT(order == 0 && hwGameSpeed() == 4);

    stepNow = late;
    slowOnFirstVBlank = 1;
    hwYield();
    slowOnFirstVBlank = 0;
    EXPECT(hwGameSpeed() == 1 && hwVSyncCount() == 2 && audioTicks == 1);
    EXPECTF(order == 3 && tickOrder == 2 && tickVBlank == 1 && vblankOrder == 3,
            "tick ran #%d with count %u, second vblank ran #%d", tickOrder, tickVBlank, vblankOrder);
    EXPECT(fabs(tickStart - late) < 1e-12);
    EXPECT(fabs(nextEventTime() - next) < 1e-12);

    hwBusy(next - hwNow() + STEP_SAFE_POINT_COST);
    EXPECT(hwVSyncCount() == 2 && audioTicks == 2);
    EXPECT(order == 4 && tickOrder == 4 && tickVBlank == 2);
    EXPECT(fabs(tickStart - next) < 1e-12);
    EXPECT(queueCount == 2 && fabs(nextEventTime() - (next + p)) < 1e-12);

    apiWorldPartSwap(&api);
    hwWorldPartSwap(&hw);
    hwWorldPartFree(&hw);
    vblankCount = savedCount;
    nextVBlank = savedNext;
    heartbeat = savedBeat;
    hwGameSafePoints = savedPoints;
}

/* The CD boot waits for three vblanks before kernelMain starts the sound driver. */
static void testResetDuringBoot(void) {
    uint32_t savedBeat = hwHeartbeat(), savedPoints = hwGameSafePoints;

    for (int boot = 1; boot <= 2; boot++) {
        double period = startVBlanks();
        uint32_t points = hwGameSafePoints;
        musicStatusFlag = 0;
        resetPending = 1;
        resets = resetOutside = 0;
        resetAt = 0;
        for (uint32_t i = 1; i <= 3; i++) {
            EXPECT(hwWaitVSync() == i);
            EXPECTF(resets == 0 && resetPending, "boot %d, vblank %u: %d resets, pending %d",
                    boot, i, resets, resetPending);
        }
        musicStatusFlag = (s16)0xB801; /* initSoundSystem(0) */
        EXPECT(hwWaitVSync() == 4);
        EXPECTF(resets == 1 && !resetPending && resetAt == 4, "boot %d: %d resets at vblank %u",
                boot, resets, resetAt);
        EXPECT(resetOutside);
        EXPECT(hwWaitVSync() == 5);
        EXPECT(resets == 1 && !resetPending);
        EXPECT(hwGameSafePoints == points + 5);
        EXPECT(fabs(hwNow() - 5 * period) < 1e-12);
    }
    musicStatusFlag = resetPending = 0;
    heartbeat = savedBeat;
    hwGameSafePoints = savedPoints;
}

static void testResetDuringDefer(void) {
    resetClock();
    fired = 0;
    hwScheduleAt(1e-6, timer, NULL);
    hwClockDefer(1);
    hwSafePoint();
    EXPECT(fabs(hwNow()) < 1e-12);
    EXPECT(fired == 0);
    EXPECT(queueCount == 1);
    EXPECT(fabs(nextEventTime() - 1e-6) < 1e-12);

    hwGameStart(); /* soft reset abandoned the tick before hwClockDefer(0) */
    EXPECT(fabs(hwNow()) < 1e-12);
    EXPECT(fired == 0);
    EXPECT(queueCount == 1);
    EXPECT(fabs(nextEventTime() - 1e-6) < 1e-12);

    hwSafePoint();
    EXPECTF(fabs(hwNow() - 1e-6) < 1e-12, "first safe point at %.3f us", hwNow() * 1e6);
    EXPECTF(fired == 1, "%d timer calls", fired);
    hwClockSettle();
    EXPECTF(fabs(hwNow() - 1e-6) < 1e-12, "settled at %.3f us", hwNow() * 1e6);
    EXPECT(fired == 1);

    hwClockDefer(1);
    hwSafePoint();
    hwSafePoint();
    EXPECT(fabs(hwNow() - 1e-6) < 1e-12);
    EXPECT(fired == 1);
    hwClockDefer(0);
    hwClockSettle();
    EXPECT(fabs(hwNow() - 3e-6) < 1e-12);
    EXPECT(fired == 1);
}

/* The 60 Hz field holds the clock from a tick to its frame between, and a
 * soft reset can come before the release. A nested hold and one with a defer
 * end the same way. */
static void testResetDuringHold(void) {
    static const struct { int holds, defers; } abandoned[] = {{1, 0}, {2, 0}, {1, 1}};

    for (size_t i = 0; i < sizeof abandoned / sizeof *abandoned; i++) {
        int holds = abandoned[i].holds, defers = abandoned[i].defers;

        resetClock();
        fired = 0;
        hwScheduleAt(1e-6, timer, NULL);
        for (int n = 0; n < holds; n++) hwClockHold(1);
        for (int n = 0; n < defers; n++) hwClockDefer(1);
        hwSafePoint();
        EXPECT(fabs(hwNow()) < 1e-12);
        EXPECT(fired == 0);
        EXPECT(queueCount == 1);
        EXPECT(fabs(nextEventTime() - 1e-6) < 1e-12);

        hwGameStart(); /* soft reset abandoned the frame before its releases */
        EXPECT(fabs(hwNow()) < 1e-12);
        EXPECT(fired == 0);
        EXPECT(queueCount == 1);
        EXPECT(fabs(nextEventTime() - 1e-6) < 1e-12);

        hwSafePoint();
        EXPECTF(fabs(hwNow() - 1e-6) < 1e-12, "%d holds, %d defers: first safe point at %.3f us",
                holds, defers, hwNow() * 1e6);
        EXPECTF(fired == 1, "%d holds, %d defers: %d timer calls", holds, defers, fired);
        EXPECT(queueCount == 0);
        hwClockSettle();
        EXPECTF(fabs(hwNow() - 1e-6) < 1e-12, "%d holds, %d defers: settled at %.3f us",
                holds, defers, hwNow() * 1e6);

        /* The next game's own holds work as before. */
        hwScheduleAt(2e-6, timer, NULL);
        hwClockHold(1);
        hwSafePoint();
        hwSafePoint();
        EXPECTF(fabs(hwNow() - 1e-6) < 1e-12, "%d holds, %d defers: held at %.3f us",
                holds, defers, hwNow() * 1e6);
        EXPECT(fired == 1);
        hwClockHold(0);
        hwSafePoint();
        EXPECTF(fabs(hwNow() - 2e-6) < 1e-12, "%d holds, %d defers: released at %.3f us",
                holds, defers, hwNow() * 1e6);
        EXPECTF(fired == 2, "%d holds, %d defers: %d timer calls after a release", holds, defers, fired);

        /* A release left over from before the reset takes nothing from the next hold. */
        hwClockHold(0);
        hwClockHold(1);
        hwSafePoint();
        EXPECTF(fabs(hwNow() - 2e-6) < 1e-12, "%d holds, %d defers: held at %.3f us after an extra release",
                holds, defers, hwNow() * 1e6);
        hwClockHold(0);
        hwSafePoint();
        EXPECTF(fabs(hwNow() - 3e-6) < 1e-12, "%d holds, %d defers: released at %.3f us after an extra release",
                holds, defers, hwNow() * 1e6);
        EXPECT(fired == 2);
    }
}

/* The same on the real clock: the timer comes due during the hold, and the
 * restart's own 3 ms leave the clock. */
static void testResetDuringHoldRealClock(void) {
    resetClock();
    fired = 0;
    fakeNs = SDL_MS_TO_NS(10000);
    EXPECT(testSetEnv("XG_CLOCK", "") == 0);
    EXPECT(hwInit() && !hwSteppedClock());
    hwSetClockRate(1);
    hwSetGameSpeed(1);
    hwScheduleAt(0.001, timer, NULL);
    hwClockHold(1);
    fakeNs = SDL_MS_TO_NS(10002);
    hwSafePoint();
    EXPECT(fabs(hwNow() - 0.002) < 1e-12);
    EXPECT(fired == 0);

    fakeNs = SDL_MS_TO_NS(10005);
    hwGameStart();
    EXPECTF(fabs(hwNow() - 0.002) < 1e-12, "restarted at %.3f ms", hwNow() * 1e3);
    EXPECT(fired == 0);
    EXPECT(queueCount == 2); /* the timer and hwInit's first vblank */
    hwSafePoint();
    EXPECTF(fired == 1, "real clock: %d timer calls at the first safe point", fired);
    EXPECT(queueCount == 1);
    hwSafePoint();
    EXPECTF(fired == 1, "real clock: %d timer calls at the second safe point", fired);

    resetClock(); /* discard hwInit's first vblank */
    noteEarliest();
    startAt = 0;
    startNs = lastBeatNs = fakeNs = 0;
    fired = 0;
}

/* A menu session ends halfway through a pause, with a timer 1 ms away. */
static void testRealClockDuringPause(void) {
    resetClock();
    fired = 0;
    fakeNs = SDL_MS_TO_NS(10000);
    EXPECT(testSetEnv("XG_CLOCK", "") == 0);
    EXPECT(hwInit() && !hwSteppedClock());
    hwSetClockRate(1);
    hwSetGameSpeed(1);
    hwSetSteppedClock(1, 0.008);
    hwScheduleAt(0.009, timer, NULL);
    hwPause(1);

    fakeNs = SDL_MS_TO_NS(10020);
    hwSetSteppedClock(0, hwNow());
    EXPECTF(fabs(hwNow() - 0.008) < 1e-12, "paused at %.3f ms", hwNow() * 1e3);

    fakeNs = SDL_MS_TO_NS(10040);
    hwPause(0);
    EXPECTF(fabs(hwNow() - 0.008) < 1e-12, "resumed at %.3f ms", hwNow() * 1e3);
    hwSafePoint();
    EXPECTF(fired == 0, "%d timer calls at resume", fired);
    fakeNs = SDL_MS_TO_NS(10041);
    hwSafePoint();
    EXPECTF(fired == 1, "%d timer calls 1 ms after resume", fired);

    resetClock(); /* discard hwInit's first vblank */
    noteEarliest();
    startAt = 0;
    startNs = lastBeatNs = fakeNs = 0;
    fired = 0;
}

/* A masked VSync waits for the vblank's time with both interrupts pending. */
static void testMaskedSpinWait(void) {
    int savedSpin = spinWait, savedOrder = order, savedVblankOrder = vblankOrder;
    uint32_t savedCount = vblankCount, savedBeat = hwHeartbeat(), savedPoints = hwGameSafePoints;
    double savedNext = nextVBlank, savedAt = vblankAt;
    char* savedFrame = deliveringFrame;

    resetClock();
    fired = order = vblankOrder = 0;
    vblankCount = 0;
    fakeNs = SDL_MS_TO_NS(10000);
    fakeStepNs = 1000; /* 1 us per read, including in spinUntil */
    EXPECT(testSetEnv("XG_CLOCK", "") == 0);
    EXPECT(hwInit() && !hwSteppedClock());
    hwSetClockRate(1);
    hwSetGameSpeed(1);
    spinWait = 1;

    double period = hwVSyncPeriod();
    int timerOrder = 0;
    hwScheduleAt(0.004, timer, &timerOrder);
    hwMaskInterrupts();
    uint32_t count = hwWaitVSync();
    double returned = hwNow();
    EXPECT(count == 0);
    EXPECT(fired == 0 && vblankOrder == 0);
    EXPECTF(returned >= period && returned <= period + 10e-6, "returned at %.3f us, vblank at %.3f us",
            returned * 1e6, period * 1e6);
    hwUnmaskInterrupts();
    EXPECT(fired == 1 && hwVSyncCount() == 1);
    EXPECT(timerOrder == 1 && vblankOrder == 2);

    /* A timer beyond this spin's end but before the vblank still cuts the spin short. */
    double start = hwNow();
    hwScheduleAt(start + MAX_SLEEP + 0.001, timer, NULL);
    waitRealFor(nextVBlank, 0);
    EXPECT(hwNow() - start < 10e-6);

    /* A masked yield waits its full millisecond with the same timer queued. */
    hwMaskInterrupts();
    start = hwNow();
    hwYield();
    double elapsed = hwNow() - start;
    EXPECTF(elapsed >= 0.001 && elapsed <= 0.001 + 10e-6, "yield took %.3f us", elapsed * 1e6);
    hwUnmaskInterrupts();

    resetClock();
    noteEarliest();
    spinWait = savedSpin;
    startAt = 0;
    startNs = lastBeatNs = fakeNs = fakeStepNs = 0;
    vblankCount = savedCount;
    nextVBlank = savedNext;
    maskDepth = fired = 0;
    order = savedOrder;
    vblankOrder = savedVblankOrder;
    vblankAt = savedAt;
    deliveringFrame = savedFrame;
    heartbeat = savedBeat;
    hwGameSafePoints = savedPoints;
}

int main(void) {
    CHECK(SDL_Init(0));
    hwEventHandler(vblankInterrupt);
    testOverdueTick();
    testResetDuringBoot();
    testBusyPastTick();
    testBusyEndsDuringTick();
    testResetDuringDefer();
    testResetDuringHold();
    testResetDuringHoldRealClock();
    testRealClockDuringPause();
    testMaskedSpinWait();
    SDL_Quit();
    printf("hwclocktest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
