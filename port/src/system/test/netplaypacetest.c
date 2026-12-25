/* How an online session is held to real time (system/netplay.c paceToRealTime): at each vblank the emulated time since
 * the base is compared with the real time since it.
 *
 *   a  the first vblank    sets the base and does nothing else
 *   b  a little ahead      0.4 ms: let through; 0.6 ms: held back by that
 *   c  further ahead       held back by the difference, always from the same base
 *   d  99 ms behind        let through, and the base stays: the lost time is caught up
 *   e  101 ms behind       a stall: let through, the sound output told once, and the base moved, so that the lost time
 *                          is not caught up: the next vblank that comes early is held back by its own lead
 *
 * After every vblank the sleeps and the calls of spuOutputClockGap are counted, and a sleep's length is checked.
 *
 * netplay.c is included whole, so that each case starts from a cleared session (N is static). Both clocks are the
 * test's own: real time moves only where a case or the sleep's stand-in moves it, so nothing waits. The link drops what
 * paceToRealTime does not reach (GC). */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Where a case's clocks start: apart, neither at 0, and the real one far enough on for a base moved back from it by
 * all the emulated time of a case. */
#define WALL_START_NS 1000000000000ull
#define EMU_START 40.25 /* seconds */
#define ROUNDING_NS 1000

static uint64_t wallNs; /* real time */
static int64_t emuUs;   /* emulated time since the case's start */

/* What the vblank did. */
static int sleeps, gaps;
static uint64_t sleptNs; /* the last sleep's length */

static uint64_t testTicks(void) { return wallNs; }
static void testDelay(uint64_t ns) {
    sleeps++;
    sleptNs = ns;
    wallNs += ns;
}

#define SDL_GetTicksNS() testTicks()
#define SDL_DelayPrecise(ns) testDelay(ns)
#include "../netplay.c"
#undef SDL_GetTicksNS
#undef SDL_DelayPrecise

static int checks, failures;
static const char* caseName = "";
static int vblanks; /* the case's, the one that sets the base included */
#define CHECK_CONTEXT fprintf(stderr, "%s, vblank %d: ", caseName, vblanks)
#include "test/check.h"

double hwNow(void) { return EMU_START + (double)emuUs * 1e-6; }
void spuOutputClockGap(void) { gaps++; }

/* The next vblank, `emu` us of emulated time and `wall` us of real time after the last one was let through: held back
 * by `held` us (0: no sleep at all), the sound output told of a stall `told` times. */
static void vblank(int emu, int wall, int held, int told) {
    vblanks++;
    emuUs += emu;
    wallNs += (uint64_t)wall * 1000;
    sleeps = gaps = 0;
    sleptNs = 0;
    paceToRealTime();
    EXPECTF(sleeps == (held > 0), "%d", sleeps);
    int64_t off = (int64_t)sleptNs - (int64_t)held * 1000;
    EXPECTF(off >= -ROUNDING_NS && off <= ROUNDING_NS, "a sleep of %llu ns, not %d us", (unsigned long long)sleptNs,
            held);
    EXPECTF(gaps == told, "%d, not %d", gaps, told);
}

/* A cleared session and its first vblank, which does nothing that shows. */
static void begin(const char* name) {
    caseName = name;
    vblanks = 0;
    memset(&N, 0, sizeof N);
    wallNs = WALL_START_NS;
    emuUs = 0;
    vblank(0, 0, 0, 0);
}

static void first(void) {
    begin("a: the base");
    vblank(16000, 16000, 0, 0); /* on time by both clocks since then */
    vblank(16000, 14000, 2000, 0);
}

static void littleAhead(void) {
    begin("b: 0.4 ms ahead");
    vblank(16000, 15600, 0, 0);
    vblank(16000, 15600, 800, 0); /* the lead let through before counts */
    begin("b: 0.6 ms ahead");
    vblank(16000, 15400, 600, 0);
}

static void furtherAhead(void) {
    begin("c: 12 ms ahead");
    vblank(16000, 4000, 12000, 0);
    vblank(16000, 16000, 0, 0); /* the sleep has used the lead up */
    vblank(16000, 10000, 6000, 0);
    begin("c: 250 ms ahead");
    vblank(300000, 50000, 250000, 0);
}

static void behind(void) {
    begin("d: 99 ms behind");
    vblank(16000, 115000, 0, 0);
    vblank(16000, 16000, 0, 0); /* still as far behind */
    vblank(200000, 60000, 41000, 0); /* 140 ms ahead of the last, less the 99 */
}

static void stalled(void) {
    begin("e: 101 ms behind");
    vblank(10000000, 10000000, 0, 0); /* 10 s of play in one step: the moved base must allow for it */
    vblank(16000, 117000, 0, 1);
    vblank(16000, 11000, 5000, 0);
    vblank(16000, 16000, 0, 0);
    vblank(16000, 115000, 0, 0); /* 99 ms behind the moved base */
    vblank(16000, 18000, 0, 1);  /* 101 ms: another stall */
    vblank(16000, 13000, 3000, 0);
    begin("e: 5 s behind");
    vblank(16000, 5016000, 0, 1);
    vblank(16000, 16000, 0, 0);
    vblank(16000, 9000, 7000, 0);
}

int main(void) {
    first();
    littleAhead();
    furtherAhead();
    behind();
    stalled();
    printf("netplaypacetest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
