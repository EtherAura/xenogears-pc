/* LIBETC battle pacing on a controlled vblank clock. The ordinary VSync
 * contract, authored waits, replay and netplay must remain available. */
#include <SDL3/SDL.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif
#include "system/settings.h"
#include "system/speedup.h"
#include "system/system.h"
#include "test/env.h"
#undef slowdownVSyncReturn
int VSync(int mode);
void ResetCallback(void);
void etcSoftReset(void);
void* VSyncCallbacks(int idx, void (*func)(void));
void pcBattleVSync(void);
int pcBattleExtraTicks(int measured);
void pcFieldVSync(void);
void pcVSyncBetween(void (*draw)(void));
void pcVSyncFlipMark(void);
static uint32_t count;
static double fraction;
static int waits, catchups, resumes, online, presents, checks, stepped;
static const void* lastSite;
#include "test/check.h"
static int observeGpuReset, gpuResetCalls, gpuResetSpeedup;
void gpuHostReset(void) {
    if (observeGpuReset) {
        gpuResetCalls++;
        gpuResetSpeedup = speedupEnabled();
    }
}
void hwSafePoint(void) { slowdownSafePoint(); }
uint32_t hwVSyncCount(void) { return count; }
int hwSteppedClock(void) { return stepped; }
double hwVBlankNow(void) { return count + fraction; }
double hwVSyncPeriod(void) { return 1.0 / 60.0; }
double hwVBlankToTime(double vblank) { return vblank / 60.0; }
double hwNow(void) { return hwVBlankToTime(hwVBlankNow()); }
void hwBusy(double seconds) {
    double at = hwVBlankNow() + seconds * 60.0;
    count = (uint32_t)at;
    fraction = at - count;
}
double hwHBlankRate(void) { return 60.0 * 263; }
uint32_t hwWaitVSync(void) { waits++; fraction = 0; return ++count; }
static uint32_t sinceArg; /* the base the last catch-up counted from */
uint32_t hwWaitVSyncSince(uint32_t previous) {
    catchups++;
    sinceArg = previous;
    return (int32_t)(count-previous)>0 ? count : hwWaitVSync();
}
void hwVSyncResume(void) { resumes++; }
/* Observe LIBETC's caller address and forward it to the production hook. */
void slowdownVSyncReturn(const void* site) {
    lastSite = site;
    observedSlowdownVSyncReturn(site);
}
void ps1timeVSync(int32_t arg) { (void)arg; }
void ps1timeVSyncDone(int32_t arg) { (void)arg; }
void ps1timeMode(int mode) { (void)mode; }
void hwPresentPoll(void) { presents++; }
int hwVBlankIdle(void) { return 0; }
int netplayActive(void) { return online; }
int photoPoll(void) { return 0; }
static int drawing;
int pcPhotoDrawing(void) { return drawing; }
/* Record each hold call: the current state, the count and the sequence
 * ('1'/'0', last eight calls) that pcVSyncBetween's draw sits inside. */
static int holdOn, holdCalls;
static char holdSeq[9];
void hwClockHold(int on) {
    holdOn = on;
    if (holdCalls < 8) holdSeq[holdCalls] = on ? '1' : '0';
    holdCalls++;
}
static void holdReset(void) { holdCalls = 0; for (int i = 0; i < 9; i++) holdSeq[i] = '\0'; }
/* pcVSyncBetween's probe draw: what it saw, and an optional nested VSync(2)
 * pair whose second call waits to its own target (the re-entry check). */
static int probeDraws, probeHold, probeWaits, probeReenter;
static uint32_t probeCount;
static void probeDraw(void) {
    probeDraws++;
    probeHold = holdOn;
    probeCount = count;
    probeWaits = waits;
    if (probeReenter) {
        probeReenter = 0;
        VSync(2); /* at its target already: no wait, then one */
        VSync(2); /* waits to lastVSync + 1: would draw if re-entered */
    }
}
const char* portOption(const char* name) { (void)name; return NULL; }
void ExitCriticalSection(void) {}
/* libetc.c's unused callees are defined here to avoid relying on --gc-sections,
 * because MinGW's ld resolves references from the sections it collects too. */
int hwInInterrupt(void) { abort(); }
void hwSetVideoStandard(int pal) { (void)pal; abort(); }
/* The replay keys its spreads on the game's call site: the main flips must
 * report their caller, as VSync does (the asm keeps the calls from being
 * tail calls). */
static __attribute__((noinline)) void battleSite(void) { pcBattleVSync(); __asm__ volatile("" ::: "memory"); }
static __attribute__((noinline)) void fieldSite(void) { pcFieldVSync(); __asm__ volatile("" ::: "memory"); }
static int nearSite(void (*fn)(void)) {
    uintptr_t at = (uintptr_t)lastSite, start = (uintptr_t)fn;
    return at > start && at - start < 128;
}

static int replayDuplicateSectors(void) {
    /* Enter the next logged mode eight vblanks late. */
    count = 117;
    fraction = 0;
    slowdownModeEntry(1);
    slowdownCdRead(6, 500);
    double first = (110.000 + 8) / 60.0;
    CHECK(fabs(slowdownCdFirst() - first) < 1e-9);
    double at = slowdownCdHold(hwNow(), 500);
    CHECK(fabs(at - first) < 1e-9);
    hwBusy(at - hwNow());
    slowdownCdDelivered();

    at = slowdownCdHold(hwNow(), 501);
    CHECK(fabs(at - (110.250 + 8) / 60.0) < 1e-9);
    hwBusy(at - hwNow());
    slowdownCdDelivered();

    hwBusy(0.250 / 60.0);
    CHECK(slowdownCdHold(hwNow(), 502) == hwNow());
    slowdownCdDelivered();
    at = slowdownCdHold(hwNow(), 503);
    CHECK(fabs(at - (110.750 + 8) / 60.0) < 1e-9);
    hwBusy(at - hwNow());
    slowdownCdDelivered();
    return 0;
}

static int replayShortRead(void) {
    count = 910;
    fraction = 0.750;
    slowdownModeEntry(1);
    /* The first row is beyond MAX_HOLD, so 600 delivers at native time.
     * By the next delivery the equal row would hold 601 if it had its own place. */
    slowdownCdRead(6, 600);
    CHECK(fabs(slowdownCdFirst() - (1431.000 + 80) / 60.0) < 1e-9);
    CHECK(slowdownCdHold(hwNow(), 600) == hwNow());
    slowdownCdDelivered();
    hwBusy(0.500 / 60.0);
    CHECK(slowdownCdHold(hwNow(), 601) == hwNow());
    slowdownCdDelivered();

    /* The next read's only row is the final line, without a newline. */
    count = 1512;
    fraction = 0;
    slowdownCdRead(6, 700);
    CHECK(fabs(slowdownCdHold(hwNow(), 700) - (1433.000 + 80) / 60.0) < 1e-9);
    return 0;
}

static int replayPacing(void) {
    count = 100;
    fraction = 0;
    ResetCallback();
    int64_t logged;
    int beforeWaits = waits;
    /* Replay can start only at the first mode marker, even with mode 0 later. */
    fraction = 0.5;
    slowdownModeEntry(0);
    CHECK(!slowdownLogVBlank(&logged));
    CHECK(count == 100 && fraction == 0.5 && waits == beforeWaits);

    fraction = 0;
    slowdownModeEntry(1);
    CHECK(slowdownLogVBlank(&logged) && logged == 100);

    /* Consecutive commands with the same opcode have different durations. */
    fraction = 0.125;
    CHECK(fabs(slowdownCdCommand(1) - 0.125 / 60.0) < 1e-9);
    fraction = 0.250;
    CHECK(slowdownCdCommand(2) == -1);
    fraction = 0.375;
    CHECK(fabs(slowdownCdCommand(1) - 0.250 / 60.0) < 1e-9);

    beforeWaits = waits;
    /* Three quarters of 263 lines have elapsed since ResetCallback. */
    CHECK(VSync(1) == 197);
    CHECK(slowdownMatched() && fabs(hwVBlankNow() - 100.75) < 1e-9);
    CHECK(waits - beforeWaits == 0);
    printf("Replay VSync(1): matched %.2f, wait delta %d\n", hwVBlankNow(), waits - beforeWaits);
    /* LIBETC reports vblanks relative to the callback baseline (100). */
    beforeWaits = waits;
    CHECK(VSync(-1) == 1);
    CHECK(slowdownMatched() && fabs(hwVBlankNow() - 101.0) < 1e-9);
    CHECK(waits - beforeWaits == 1);
    printf("Replay VSync(-1): matched %.2f, wait delta %d\n", hwVBlankNow(), waits - beforeWaits);

    speedupSetEnabled(1);
    CHECK(speedupEnabled());
    int beforeCatchups = catchups;
    beforeWaits = waits;
    count += 2;
    int beforeResumes = resumes;
    CHECK(pcBattleExtraTicks(2) == 2); /* slowdown replay waits for a fresh vblank */
    pcBattleVSync();
    CHECK(resumes - beforeResumes == 1);
    CHECK(slowdownMatched() && count == 104 && waits == beforeWaits + 1 && catchups == beforeCatchups);
    printf("Replay battle flip: matched %u, wait delta %d, catch-up delta %d, resume delta %d\n",
           (unsigned)count, waits - beforeWaits, catchups - beforeCatchups, resumes - beforeResumes);
    beforeWaits = waits;
    /* The mode-1 replay has no VSync(2) row before the next mode entry. It
     * waits to lastVSync + 1 (105) and once more, but while the replay logs
     * vblanks a registered picture between is not drawn. */
    CHECK(slowdownLogVBlank(&logged) && !online);
    int beforeDraws = probeDraws;
    holdReset();
    pcVSyncBetween(probeDraw);
    VSync(2);
    pcVSyncBetween(NULL);
    printf("Between under replay: draw delta %d, hold calls %d, wait delta %d\n",
           probeDraws - beforeDraws, holdCalls, waits - beforeWaits);
    CHECK(probeDraws == beforeDraws && holdCalls == 0);
    CHECK(!slowdownMatched());
    CHECK(slowdownLogVBlank(&logged) && logged == 106);
    CHECK(count == 106 && waits == beforeWaits + 2 && catchups == beforeCatchups);
    beforeWaits = waits;
    pcFieldVSync();
    CHECK(slowdownMatched() && count == 107 && waits == beforeWaits + 1 && catchups == beforeCatchups);
    CHECK(slowdownLogVBlank(&logged) && logged == 107);
    printf("Replay field flip: matched %u, wait delta %d, catch-up delta %d\n",
           (unsigned)count, waits - beforeWaits, catchups - beforeCatchups);
    if (replayDuplicateSectors() != 0) return 1;
    count = 200;
    beforeWaits = waits;
    slowdownModeEntry(0);
    CHECK(count == 200 && waits == beforeWaits);
    CHECK(slowdownLogVBlank(&logged) && logged == 120);
    /* The new mode's first command takes its own duration, not the unconsumed
     * mode-1 command's (0.5) or one measured from the wrong segment. */
    CHECK(fabs(slowdownCdCommand(1) - 0.375 / 60.0) < 1e-9);
    /* Repeat the last segment's VSync argument across the mode boundary. */
    VSync(0);
    CHECK(slowdownMatched() && count == 203 && waits - beforeWaits == 3);

    /* A matched in-mode VSync(2) row stalls the missing whole vblanks, then
     * moves to the row's fraction before LIBETC computes the return value.
     * The native path would return 0 at count 205; dropping only the fraction
     * would return 526. */
    beforeWaits = waits;
    beforeCatchups = catchups;
    beforeResumes = resumes;
    int r = VSync(2);
    CHECK(r == 591);
    CHECK(slowdownMatched());
    CHECK(count == 206 && fraction == 0);
    CHECK(waits == beforeWaits + 3);
    CHECK(catchups == beforeCatchups);
    CHECK(resumes == beforeResumes + 1);
    CHECK(slowdownLogVBlank(&logged) && logged == 126);
    printf("Replay VSync(2): matched %u, return %d, wait delta %d, resume delta %d\n",
           (unsigned)count, r, waits - beforeWaits, resumes - beforeResumes);
    /* The in-mode read from sector 500 holds its sector until the logged
     * vblank 820 mapped through offset -80 ((820 + 80) / 60 = 15 s), only when
     * that is later than the PC's time (by more than 1e-6) and less than
     * MAX_HOLD (10 s) after it; otherwise the PC's time is kept. */
    slowdownCdRead(6, 500);
    CHECK(fabs(slowdownCdHold(14.5, 500) - 15.0) < 1e-9);
    CHECK(fabs(slowdownCdHold(14.99, 500) - 15.0) < 1e-9);
    CHECK(fabs(slowdownCdHold(15.01, 500) - 15.01) < 1e-9);
    CHECK(fabs(slowdownCdHold(5.5, 500) - 15.0) < 1e-9);
    CHECK(fabs(slowdownCdHold(4.5, 500) - 4.5) < 1e-9);
    printf("Replay sector hold: 14.5 -> %.3f, 15.01 -> %.3f, 4.5 -> %.3f\n",
           slowdownCdHold(14.5, 500), slowdownCdHold(15.01, 500), slowdownCdHold(4.5, 500));

    /* Each unusable completion falls back and consumes its command row. */
    CHECK(slowdownCdCommand(9) == -1);
    CHECK(slowdownCdCommand(9) == -1);
    CHECK(slowdownCdCommand(9) == -1);
    /* No VSync span in the completion's frame, so use the logged duration. */
    CHECK(slowdownCdCommand(9) == 0.5 * hwVSyncPeriod());
    double boundaryDuration = slowdownCdCommand(9);
    CHECK(boundaryDuration == 60 * hwVSyncPeriod());
    printf("Replay CD command at 60 vblanks: %.3f s\n", boundaryDuration);

    if (replayShortRead() != 0) return 1;
    /* Restore the baseline the following checks expect. */
    count = 203;
    fraction = 0;
    etcSoftReset();
    ResetCallback();

    slowdownModeEntry(0);
    CHECK(!slowdownLogVBlank(&logged));
    CHECK(hwVBlankNow() == 203.0);
    beforeWaits = waits;
    beforeCatchups = catchups;
    beforeResumes = resumes;
    /* The first native VSync(2) waits to lastVSync + 1, then waits once more. */
    VSync(2);
    CHECK(hwVBlankNow() == 205.0);
    CHECK(waits == beforeWaits + 2);
    CHECK(catchups == beforeCatchups);
    CHECK(resumes == beforeResumes + 1);
    CHECK(!slowdownLogVBlank(&logged));
    CHECK(!slowdownMatched());
    return 0;
}

/* An F1 soft reset (softReboot from hwWaitVSync) can longjmp out of a
 * VSync(2) loop that registered a picture between; the loop never clears it.
 * After etcSoftReset and the next ResetCallback, the first waiting VSync(2)
 * must not call the dead loop's draw. */
static int betweenDraws;
static void countBetween(void) { betweenDraws++; }
static int softResetDropsBetween(void) {
    pcVSyncBetween(countBetween);
    etcSoftReset();
    ResetCallback();
    int64_t logged;
    CHECK(!slowdownLogVBlank(&logged) && !online);
    uint32_t start = count;
    int beforeWaits = waits;
    VSync(2); /* waits to lastVSync + 1 (the between's vblank), then once more */
    printf("Soft reset between: draw count %d, wait delta %d\n", betweenDraws, waits - beforeWaits);
    CHECK(count == start + 2 && waits == beforeWaits + 2);
    CHECK(betweenDraws == 0);

    /* Loading a save state must also clear any live VSync(2) between-frame draw
     * registered by the interrupted run (xg-wj8l). */
    pcVSyncBetween(countBetween);
    etcStateLoaded();
    start = count;
    beforeWaits = waits;
    VSync(2);
    CHECK(count == start + 2 && waits == beforeWaits + 2);
    CHECK(betweenDraws == 0);
    return 0;
}

/* pcVSyncBetween's contract on the native clock (no replay, offline). Each
 * part starts from lastVSync == count (the previous VSync's return). */
static int betweenContract(void) {
    int64_t logged;
    CHECK(!slowdownLogVBlank(&logged) && !online);
    uint32_t start;
    int beforeWaits, beforeDraws;

    /* 1. Once, inside a VSync(2) that waited, at exactly lastVSync + 1, with
     * the clock held around the draw only. */
    pcVSyncBetween(probeDraw);
    drawing = 1;
    pcVSyncBetween(NULL); /* the picture leaves the game's draw in place */
    drawing = 0;
    holdReset();
    start = count;
    beforeWaits = waits;
    beforeDraws = probeDraws;
    probeHold = -1;
    VSync(2);
    printf("Between draw: draws %d at vblank +%d after %d wait(s), hold %d inside, "
           "hold calls \"%s\", then hold %d, vblank +%d\n",
           probeDraws - beforeDraws, (int)(probeCount - start), probeWaits - beforeWaits,
           probeHold, holdSeq, holdOn, (int)(count - start));
    CHECK(probeDraws == beforeDraws + 1);
    CHECK(probeCount == start + 1 && probeWaits == beforeWaits + 1);
    CHECK(probeHold == 1);
    CHECK(holdCalls == 2 && holdSeq[0] == '1' && holdSeq[1] == '0' && holdOn == 0);
    CHECK(count == start + 2 && waits == beforeWaits + 2);

    /* 2. No re-entry: the draw's own nested VSync(2) pair (the second waits
     * to its target) does not draw again; the registration comes back. */
    holdReset();
    start = count;
    beforeDraws = probeDraws;
    probeReenter = 1;
    VSync(2);
    int nestedDraws = probeDraws - beforeDraws;
    printf("Between re-entry: draws %d, hold calls \"%s\", vblank +%d\n",
           nestedDraws, holdSeq, (int)(count - start));
    CHECK(probeReenter == 0 && nestedDraws == 1);
    CHECK(holdCalls == 2 && holdSeq[0] == '1' && holdSeq[1] == '0' && holdOn == 0);
    /* Outer wait to +1, inner pair to +2 and +3/+4, outer's own wait to +5. */
    CHECK(count == start + 5);
    holdReset();
    start = count;
    beforeDraws = probeDraws;
    VSync(2);
    printf("Between after re-entry: draws %d at vblank +%d\n",
           probeDraws - beforeDraws, (int)(probeCount - start));
    CHECK(probeDraws == beforeDraws + 1 && probeCount == start + 1 && holdCalls == 2);

    /* 3. Not online. */
    holdReset();
    start = count;
    beforeWaits = waits;
    beforeDraws = probeDraws;
    online = 1;
    VSync(2);
    online = 0;
    printf("Between online: draws %d, hold calls %d, wait delta %d\n",
           probeDraws - beforeDraws, holdCalls, waits - beforeWaits);
    CHECK(probeDraws == beforeDraws && holdCalls == 0);
    CHECK(count == start + 2 && waits == beforeWaits + 2);

    /* 5. Not when the frame's work already passed the target (no wait). */
    holdReset();
    count += 2;
    start = count;
    beforeWaits = waits;
    beforeDraws = probeDraws;
    VSync(2);
    printf("Between without a wait: draws %d, hold calls %d, wait delta %d\n",
           probeDraws - beforeDraws, holdCalls, waits - beforeWaits);
    CHECK(probeDraws == beforeDraws && holdCalls == 0);
    CHECK(count == start + 1 && waits == beforeWaits + 1);

    /* 6. Not for VSync(3), which waits to lastVSync + 2. */
    holdReset();
    start = count;
    beforeWaits = waits;
    beforeDraws = probeDraws;
    VSync(3);
    printf("Between VSync(3): draws %d, hold calls %d, wait delta %d\n",
           probeDraws - beforeDraws, holdCalls, waits - beforeWaits);
    CHECK(probeDraws == beforeDraws && holdCalls == 0);
    CHECK(count == start + 3 && waits == beforeWaits + 3);

    /* 7. Not after pcVSyncBetween(NULL). */
    pcVSyncBetween(NULL);
    holdReset();
    start = count;
    beforeWaits = waits;
    beforeDraws = probeDraws;
    VSync(2);
    printf("Between cleared: draws %d, hold calls %d, wait delta %d\n",
           probeDraws - beforeDraws, holdCalls, waits - beforeWaits);
    CHECK(probeDraws == beforeDraws && holdCalls == 0);
    CHECK(count == start + 2 && waits == beforeWaits + 2);
    CHECK(!online && !slowdownLogVBlank(&logged));
    return 0;
}

/* The Enhanced 60 Hz field's frame between marks the vblank it reached
 * (pcVSyncFlipMark); with Speedup the main flip's catch-up counts from that
 * mark when it lies after lastVSync and not after now, else from lastVSync.
 * sinceArg shows the base each catch-up used. Native clock, offline. */
static int flipMarkCatchUp(void) {
    int64_t logged;
    CHECK(!slowdownLogVBlank(&logged) && !online);
    int wasSpeedup = speedupEnabled();
    uint32_t entryCount = count;
    speedupSetEnabled(1);
    uint32_t last;
    int beforeWaits, beforeCatchups;

    /* 1. A mark after lastVSync, at now: the frame between took the vblank
     * after the last flip, so the flip waits for a new one. */
    VSync(0);
    last = count;
    count++;
    pcVSyncFlipMark();
    beforeWaits = waits;
    beforeCatchups = catchups;
    fieldSite();
    printf("Flip mark at now: base %+d, wait delta %d, vblank %+d\n",
           (int)(sinceArg - last), waits - beforeWaits, (int)(count - last));
    CHECK(nearSite(fieldSite) && catchups == beforeCatchups + 1);
    CHECK(sinceArg == last + 1);
    CHECK(waits == beforeWaits + 1 && count == last + 2);

    /* 2. A mark after lastVSync, before now: the rendering passed a vblank
     * after the frame between's, so the flip still returns at once. */
    last = count;
    count++;
    pcVSyncFlipMark();
    count++;
    drawing = 1;
    pcVSyncFlipMark(); /* the picture reached now, the game's mark is earlier */
    drawing = 0;
    beforeWaits = waits;
    beforeCatchups = catchups;
    pcFieldVSync();
    CHECK(catchups == beforeCatchups + 1 && sinceArg == last + 1);
    CHECK(waits == beforeWaits && count == last + 2);

    /* 3. That mark is now before lastVSync (the flip returned at its count):
     * ignored, the catch-up counts from lastVSync and returns at once. */
    last = count;
    count++;
    beforeWaits = waits;
    beforeCatchups = catchups;
    pcFieldVSync();
    printf("Flip mark before lastVSync: base %+d, wait delta %d\n",
           (int)(sinceArg - last), waits - beforeWaits);
    CHECK(catchups == beforeCatchups + 1 && sinceArg == last);
    CHECK(waits == beforeWaits && count == last + 1);

    /* 4. A mark equal to lastVSync is not later: ignored. */
    last = count;
    pcVSyncFlipMark();
    count++;
    beforeWaits = waits;
    pcFieldVSync();
    CHECK(sinceArg == last && waits == beforeWaits && count == last + 1);

    /* 5. A mark ahead of the current count (as after a state load that put
     * the count back): ignored, the flip returns at once as before. */
    last = count;
    count = last + 5;
    pcVSyncFlipMark();
    count = last + 1;
    beforeWaits = waits;
    beforeCatchups = catchups;
    pcFieldVSync();
    printf("Flip mark ahead of now: base %+d, wait delta %d, vblank %+d\n",
           (int)(sinceArg - last), waits - beforeWaits, (int)(count - last));
    CHECK(catchups == beforeCatchups + 1 && sinceArg == last);
    CHECK(waits == beforeWaits && count == last + 1);

    /* 6. Across the uint32 wrap: lastVSync near UINT32_MAX, the mark and now
     * past 0. The mark is later, so the flip waits for a new vblank. */
    count = UINT32_MAX - 2;
    VSync(0);
    last = count;
    CHECK(last == UINT32_MAX - 1);
    count = 1;
    pcVSyncFlipMark();
    beforeWaits = waits;
    beforeCatchups = catchups;
    pcFieldVSync();
    printf("Flip mark across the wrap: base %u, wait delta %d, vblank %u\n",
           (unsigned)sinceArg, waits - beforeWaits, (unsigned)count);
    CHECK(catchups == beforeCatchups + 1 && sinceArg == 1);
    CHECK(waits == beforeWaits + 1 && count == 2);

    /* 7. Across the wrap, a mark ahead of now: ignored. */
    count = UINT32_MAX - 2;
    VSync(0);
    last = count;
    count = 2;
    pcVSyncFlipMark();
    count = 0;
    beforeWaits = waits;
    pcFieldVSync();
    CHECK(sinceArg == last && waits == beforeWaits && count == 0);

    /* 8. Without Speedup the main flip waits natively: no catch-up. */
    last = count;
    count++;
    pcVSyncFlipMark();
    speedupSetEnabled(0);
    beforeWaits = waits;
    beforeCatchups = catchups;
    pcFieldVSync();
    CHECK(catchups == beforeCatchups && waits == beforeWaits + 1 && count == last + 2);

    /* 9. A late battle upload crosses a vblank before the ordering table.
     * Wait once after that draw, then let a vblank during the next game's
     * work pay for just one update. */
    speedupSetEnabled(1);
    last = ++count;
    pcVSyncFlipMark();
    beforeWaits = waits;
    pcBattleVSync();
    CHECK(sinceArg == last && waits == beforeWaits + 1 && count == last + 1);
    pcVSyncFlipMark();
    count++;
    CHECK(pcBattleExtraTicks(1) == 0);
    pcBattleVSync();
    CHECK(sinceArg == last + 1 && waits == beforeWaits + 1 && count == last + 2);
    count += 5;
    CHECK(pcBattleExtraTicks(4) == 4); /* retain the game's cap after a long stall */

    /* Restore: a fresh library start drops the mark (etcSoftReset). */
    count = entryCount;
    fraction = 0;
    etcSoftReset();
    ResetCallback();
    speedupSetEnabled(wasSpeedup);
    CHECK(speedupEnabled() == wasSpeedup);
    return 0;
}

/* LIBETC's callback table: etcVBlank runs the eight slots in index order only
 * while the library is started (ResetCallback until etcSoftReset), the first
 * ResetCallback clears them, VSyncCallbacks returns the previous function and
 * masks the index with 7. VSyncCallbacks(4, ...) stands in for VSyncCallback,
 * whose slowdownBoot would disturb the replay. No clock or counter moves. */
static char cbLog[16];
static int cbLen;
static void cbLogReset(void) { cbLen = 0; for (int i = 0; i < 16; i++) cbLog[i] = '\0'; }
static void cbPut(char c) { if (cbLen < 15) cbLog[cbLen++] = c; }
static void cbA(void) { cbPut('A'); }
static void cbB(void) { cbPut('B'); }
static void cbC(void) { cbPut('C'); }
static void cbD(void) { cbPut('D'); }
static int vsyncCallbackTable(void) {
    uint32_t entryCount = count;
    int beforeWaits = waits, beforeCatchups = catchups;
    int beforePresents = presents, beforeResumes = resumes;

    /* 1. Not started: etcVBlank runs nothing, even with a slot set. */
    etcSoftReset();
    VSyncCallbacks(4, cbA);
    cbLogReset();
    etcVBlank();
    printf("Callbacks before ResetCallback: \"%s\"\n", cbLog);
    CHECK(cbLen == 0);

    /* 2. The first ResetCallback clears every slot (cbA included). */
    ResetCallback();
    for (int i = 0; i < 8; i++) {
        CHECK(VSyncCallbacks(i, cbB) == NULL);
        CHECK(VSyncCallbacks(i, NULL) == (void*)cbB);
    }
    /* A second ResetCallback keeps a registered callback. */
    VSyncCallbacks(4, cbA);
    ResetCallback();
    cbLogReset();
    etcVBlank();
    CHECK(cbLen == 1 && cbLog[0] == 'A');

    /* 3. The previous function comes back; index 12 is slot 4. */
    CHECK(VSyncCallbacks(12, cbB) == (void*)cbA);
    CHECK(VSyncCallbacks(4, cbC) == (void*)cbB);
    CHECK(VSyncCallbacks(4, NULL) == (void*)cbC);
    CHECK(VSyncCallbacks(4, NULL) == NULL);

    /* 4. Several slots, registered out of order: one etcVBlank runs each
     * once, in index order. */
    VSyncCallbacks(7, cbD);
    VSyncCallbacks(0, cbA);
    VSyncCallbacks(4, cbC);
    VSyncCallbacks(2, cbB);
    cbLogReset();
    etcVBlank();
    printf("Callbacks in slots 7, 0, 4, 2: \"%s\"\n", cbLog);
    CHECK(cbLen == 4 && cbLog[0] == 'A' && cbLog[1] == 'B' && cbLog[2] == 'C' && cbLog[3] == 'D');

    /* 5. After etcSoftReset, etcVBlank runs nothing. */
    etcSoftReset();
    cbLogReset();
    etcVBlank();
    printf("Callbacks after etcSoftReset: \"%s\"\n", cbLog);
    CHECK(cbLen == 0);

    /* Restore: clear the slots set here, then the baseline library start. */
    VSyncCallbacks(0, NULL);
    VSyncCallbacks(2, NULL);
    VSyncCallbacks(4, NULL);
    VSyncCallbacks(7, NULL);
    etcSoftReset();
    ResetCallback();
    CHECK(count == entryCount && waits == beforeWaits && catchups == beforeCatchups);
    CHECK(presents == beforePresents && resumes == beforeResumes);
    return 0;
}

static int loadReplayFixture(int bootAlignment) {
#ifdef _WIN32
    char path[MAX_PATH];
    CHECK(GetTempFileNameA(".", "xgr", 0, path) != 0);
    FILE* log = fopen(path, "r+");
#else
    char path[] = "battlepacingtest-replay-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    FILE* log = fdopen(fd, "w");
    if (!log) close(fd);
#endif
    if (!log) {
        CHECK(remove(path) == 0);
        CHECK(log != NULL);
    }
    /* The comment fills the first 255-byte fragment before the fake mode. */
    int written = bootAlignment ? fputs("b 5.250\nm 1 11\np 14\np 12\np 12\n", log)
                               : fprintf(log, "#%254sm 0 90\nm 0 inf\n"
                               "m 1 100\nk 1 100.125\ns 3 100.250\nk 1 100.375\ns 3 100.625\n"
                               "v 1 100.75\nv -1 101.0\nv 0 103.0\nv 0 103.75\nv 0 106.0\n"
                               "k 1 106.250\ns 3 106.750\n"
                               "m 1 109\nc 6 500 109.5\n"
                               "r 1 110.000\nr 1 110.000\nr 1 110.000\nr 1 110.000\nr 1 110.000\n"
                               "r 1 110.250\nr 1 110.750\nr 1 111.000\n"
                               "m 0 120\nk 1 120.125\ns 3 120.500\nv 0 122.0\n"
                               "v 2 123 124\n"
                               "v 2 125.25\n"
                               /* A read from sector 500 with one data sector at 820.0; its
                                * opcode differs from the last k, so it adds no record or command. */
                               "c 6 500 125.5\n"
                               /* Missing completion, backwards, 61 (> MAX_COMMAND), 0.5, and 60 vblanks. */
                               "k 9 127.0\nk 9 128.0\ns 3 127.75\n"
                               "k 9 129.0\ns 3 190.0\nk 9 190.25\ns 3 190.75\n"
                               "k 9 191.0\ns 3 251.0\n"
                               "r 1 820.0\n"
                               /* The final ready row has no terminating newline. */
                               "m 1 830\nc 6 600 830.5\nr 1 1431.000\nr 1 1431.000\n"
                               "c 6 700 1432.0\nr 1 1433.000", "");
    int closed = fclose(log);
    int replayEnv = -1, logEnv = -1;
    /* Load the fixture before removing its file. Replay stays inactive until
     * the synthetic field starts. */
    if (written >= 0 && closed == 0) {
        replayEnv = testSetEnv("XG_SLOWDOWN", path);
        logEnv = testSetEnv("XG_SLOWDOWN_LOG", "");
        if (replayEnv == 0 && logEnv == 0) {
            if (bootAlignment) {
                count = 100;
                slowdownBoot();
            } else {
                count = 10;
                VSync(0);
            }
        }
    }
    CHECK(remove(path) == 0);
    CHECK(written >= 0);
    CHECK(closed == 0);
    CHECK(replayEnv == 0);
    CHECK(logEnv == 0);
    if (!bootAlignment) CHECK(count==11 && waits==1);
    return 0;
}

static int speedupResetOrder(void) {
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_SPEEDUP", "") == 0);
    CHECK(speedupEnabled() == 0);

    observeGpuReset = 1;
    speedupSetEnabled(1);
    CHECK(gpuResetCalls == 1);
    CHECK(gpuResetSpeedup == 1);

    speedupSetEnabled(0);
    CHECK(gpuResetCalls == 2);
    CHECK(gpuResetSpeedup == 0);
    printf("Speedup reset order: %d checks passed\n", checks);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && strcmp(argv[1], "speedup-reset-order") == 0) return speedupResetOrder();
    testSetEnv("XG_SETTINGS","none"); testSetEnv("XG_SPEEDUP","0");
#ifdef XG_TEST_BOOT_ALIGNMENT
    const int bootAlignment = 1;
#else
    const int bootAlignment = 0;
#endif
    if (loadReplayFixture(bootAlignment) != 0) return 1;
    if (bootAlignment) {
        count = 102;
        slowdownBoot();
        count = 103;
        CHECK(slowdownBiosMissed() == 0);
        int beforeWaits = waits;
        slowdownModeEntry(1);
        int64_t logged;
        CHECK(waits - beforeWaits == 3);
        CHECK(count == 106);
        /* PC vblank 106 is log vblank 11. Advance only the test clock. */
        CHECK(slowdownLogVBlank(&logged) && logged == 11);
        CHECK(slowdownBiosMissed() == 0);
        ++count; /* log 12: both consumers see the same miss */
        CHECK(slowdownBiosMissed() == 1);
        CHECK(slowdownBiosMissed() == 1);
        ++count; /* log 13: both rows for 12 are now stale */
        CHECK(slowdownBiosMissed() == 0);
        ++count; /* log 14 */
        CHECK(slowdownBiosMissed() == 1);
        ++count; /* log 15 */
        CHECK(slowdownBiosMissed() == 0);
        return 0;
    }
    count+=2; pcBattleVSync(); CHECK(count==14 && waits==2 && !catchups);
    /* speedupEnabled keeps its value: XG_SPEEDUP is read at the first use
     * and again after speedupRefresh (a test changing it while running). */
    testSetEnv("XG_SPEEDUP","1"); CHECK(!speedupEnabled());
    speedupRefresh(); CHECK(speedupEnabled());
    testSetEnv("XG_SPEEDUP","0"); speedupRefresh(); CHECK(!speedupEnabled());
    /* An unrelated settings write invalidates the warm cache. */
    testSetEnv("XG_SPEEDUP","1");
    CHECK(!speedupEnabled());
    settingsSet("battlepacingtest_revision", "1");
    CHECK(speedupEnabled());
    /* Writing the default drops the conflicting environment override. */
    speedupSetEnabled(0);
    CHECK(!speedupEnabled());
    CHECK(settingsOverride("speedup") == NULL);
    testSetEnv("XG_SPEEDUP","0");
    speedupSetEnabled(1);
    CHECK(pcBattleExtraTicks(0)==0);
    count++;
    CHECK(pcBattleExtraTicks(1)==0); /* this tick already pays for the flip */
    stepped=1; CHECK(pcBattleExtraTicks(1)==1); stepped=0;
    drawing=1; CHECK(pcBattleExtraTicks(1)==1); drawing=0;
    count++;
    CHECK(pcBattleExtraTicks(2)==1);
    CHECK(pcBattleExtraTicks(1)==1); /* one tick before the game started timing */
    CHECK(pcBattleExtraTicks(0)==0);
    pcBattleVSync();
    CHECK(count==16 && waits==2 && catchups==1);
    pcBattleVSync(); CHECK(count==17 && waits==3 && catchups==2); /* cap at one/frame */
    count+=2; VSync(0); CHECK(count==20 && waits==4); /* other modes unchanged */
    VSync(2); CHECK(count==22 && waits==6); /* authored two-vblank wait */
    online=1; count+=2; CHECK(pcBattleExtraTicks(2)==2);
    pcBattleVSync(); CHECK(count==25 && waits==7 && catchups==2);
    online=0; speedupSetEnabled(0); count+=2; CHECK(pcBattleExtraTicks(2)==2); pcBattleVSync();
    CHECK(count==28 && waits==8 && catchups==2);
    CHECK(resumes==8);
    /* Establish the last native wait across the uint32 vblank wrap. */
    count=UINT32_MAX-2; VSync(0); speedupSetEnabled(1); count+=3;
    CHECK(pcBattleExtraTicks(3)==2);
    pcBattleVSync(); CHECK(count==1 && waits==9 && catchups==3);
    count+=2; pcFieldVSync(); CHECK(count==3 && waits==9 && catchups==4);
    pcFieldVSync(); CHECK(count==4 && waits==10 && catchups==5);
    VSync(2); CHECK(count==6 && waits==12 && catchups==5); /* authored field waits */
    speedupSetEnabled(0); count+=2; pcFieldVSync(); CHECK(count==9 && waits==13 && catchups==5);
    speedupSetEnabled(1); online=1; count+=2; pcFieldVSync(); CHECK(count==12 && waits==14 && catchups==5);
    online=0; count+=2; battleSite(); CHECK(nearSite(battleSite) && count==14 && catchups==6);
    fieldSite(); CHECK(nearSite(fieldSite) && count==15 && catchups==7);
    /* The host may present only in a busy wait for the vblank (the field's
     * frame cap): VSync(-1) again with the count unchanged. Not in VSync(1)
     * or a single VSync(-1) (a frame's timing), nor in the call that saw
     * the awaited vblank (it returns to the game at once). */
    CHECK(presents==0);
    VSync(1); VSync(-1); CHECK(presents==0);
    VSync(-1); VSync(-1); CHECK(presents==2);
    count++; CHECK(VSync(-1)==(int)count && presents==2);
    VSync(-1); CHECK(presents==3);
    VSync(1); VSync(-1); CHECK(presents==3);
    VSync(0); VSync(-1); CHECK(presents==3);
    pcFieldVSync(); VSync(-1); VSync(-1); CHECK(presents==4);
    VSync(1); VSync(1); CHECK(presents==4);
    if (replayPacing() != 0) return 1;
    if (softResetDropsBetween() != 0) return 1;
    if (betweenContract() != 0) return 1;
    if (flipMarkCatchUp() != 0) return 1;
    if (vsyncCallbackTable() != 0) return 1;
    /* Every settings change reaches the kept value: a netplay pin too. */
    speedupSetEnabled(0); CHECK(!speedupEnabled());
    settingsPin("speedup","1"); CHECK(speedupEnabled());
    speedupSetEnabled(0); CHECK(speedupEnabled()); /* held for the session */

    settingsUnpinAll();
    CHECK(speedupEnabled() == 0);

    unsigned revision = settingsRevision();
    speedupSetEnabled(0);
    CHECK(settingsRevision() != revision); /* equal-value write */

    speedupSetEnabled(2);
    CHECK(speedupEnabled() == 1);
    CHECK(settingsInt("speedup", -1) == 1);

    speedupSetEnabled(0);
    CHECK(speedupEnabled() == 0);
    speedupSetEnabled(-3);
    CHECK(speedupEnabled() == 1);
    CHECK(settingsInt("speedup", -1) == 1);

    speedupSetEnabled(0);
    printf("Battle/field pacing: %d checks passed\n",checks);
    return 0;
}
