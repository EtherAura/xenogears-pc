/* The stepped clock in hwBusy and across a soft reset. The sound tick's
 * two counter reads cost one safe point each, enough to carry it across
 * the first NTSC vblank. */
#include "../hw.c"
static int checks, failures;
#include "test/check.h"

int cpuTimingOn; /* hw.c's weak data reference needs a definition on PE */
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
    (void)arg;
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
    clockDefer = 0;
    clockDeferred = 0;
    queueCount = 0;
    queueSeq = 0;
}

static double freshClock(void) {
    resetClock();
    depth = order = tickOrder = vblankOrder = 0;
    tickStart = tickExit = vblankAt = 0;
    hwSetVideoStandard(0);
    hwSetDisplayTiming(0, 10);
    vblankCount = 0;
    nextVBlank = hwVSyncPeriod();
    hwScheduleAt(nextVBlank, vblankInterrupt, NULL);
    hwScheduleAt(tickAt, tick, NULL);
    return nextVBlank;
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

int main(void) {
    CHECK(SDL_Init(0));
    hwEventHandler(vblankInterrupt);
    testBusyPastTick();
    testBusyEndsDuringTick();
    testResetDuringDefer();
    SDL_Quit();
    printf("hwclocktest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
