/* LIBETC battle pacing on a controlled vblank clock. The ordinary VSync
 * contract, authored waits, replay and netplay must remain available. */
#include <SDL3/SDL.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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
void pcBattleVSync(void);
void pcFieldVSync(void);
static uint32_t count;
static double fraction;
static int waits, catchups, resumes, online, presents, checks;
static const void* lastSite;
#include "test/check.h"
void hwSafePoint(void) { slowdownSafePoint(); }
uint32_t hwVSyncCount(void) { return count; }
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
uint32_t hwWaitVSyncSince(uint32_t previous) {
    catchups++;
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
void hwClockHold(int on) { (void)on; }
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
    slowdownModeEntry(1);
    int64_t logged;
    CHECK(slowdownLogVBlank(&logged) && logged == 100);

    /* Consecutive commands with the same opcode have different durations. */
    fraction = 0.125;
    CHECK(fabs(slowdownCdCommand(1) - 0.125 / 60.0) < 1e-9);
    fraction = 0.250;
    CHECK(slowdownCdCommand(2) == -1);
    fraction = 0.375;
    CHECK(fabs(slowdownCdCommand(1) - 0.250 / 60.0) < 1e-9);

    int beforeWaits = waits;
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
    pcBattleVSync();
    CHECK(resumes - beforeResumes == 1);
    CHECK(slowdownMatched() && count == 104 && waits == beforeWaits + 1 && catchups == beforeCatchups);
    printf("Replay battle flip: matched %u, wait delta %d, catch-up delta %d, resume delta %d\n",
           (unsigned)count, waits - beforeWaits, catchups - beforeCatchups, resumes - beforeResumes);
    beforeWaits = waits;
    /* The mode-1 replay has no VSync(2) row before the next mode entry. */
    VSync(2);
    CHECK(!slowdownMatched());
    CHECK(slowdownLogVBlank(&logged) && logged == 106);
    CHECK(count == 106 && waits == beforeWaits + 2 && catchups == beforeCatchups);
    beforeWaits = waits;
    pcFieldVSync();
    CHECK(slowdownMatched() && count == 107 && waits == beforeWaits + 1 && catchups == beforeCatchups);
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
                               "v 1 100.75\nv -1 101.0\nv 0 103.0\nv 0 106.0\n"
                               "k 1 106.250\ns 3 106.750\n"
                               "m 1 109\nc 6 500 109.5\n"
                               "r 1 110.000\nr 1 110.000\nr 1 110.000\nr 1 110.000\nr 1 110.000\n"
                               "r 1 110.250\nr 1 110.750\nr 1 111.000\n"
                               "m 0 120\nk 1 120.125\ns 3 120.500\nv 0 122.0\n"
                               "v 2 125.25\n"
                               /* A read from sector 500 with one data sector at 820.0; its
                                * opcode differs from the last k, so it adds no record or command. */
                               "c 6 500 125.5\n"
                               /* Missing completion, backwards, 61 vblanks (> MAX_COMMAND), valid. */
                               "k 9 127.0\nk 9 128.0\ns 3 127.75\n"
                               "k 9 129.0\ns 3 190.0\nk 9 190.25\ns 3 190.75\n"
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

int main(void) {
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
    speedupSetEnabled(1); count+=2; pcBattleVSync();
    CHECK(count==16 && waits==2 && catchups==1);
    pcBattleVSync(); CHECK(count==17 && waits==3 && catchups==2); /* cap at one/frame */
    count+=2; VSync(0); CHECK(count==20 && waits==4); /* other modes unchanged */
    VSync(2); CHECK(count==22 && waits==6); /* authored two-vblank wait */
    online=1; count+=2; pcBattleVSync(); CHECK(count==25 && waits==7 && catchups==2);
    online=0; speedupSetEnabled(0); count+=2; pcBattleVSync();
    CHECK(count==28 && waits==8 && catchups==2);
    CHECK(resumes==8);
    /* Establish the last native wait across the uint32 vblank wrap. */
    count=UINT32_MAX-2; VSync(0); speedupSetEnabled(1); count+=3;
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
