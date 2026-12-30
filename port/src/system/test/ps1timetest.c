/* ps1time.c's model tables as gpuCycles and init use them (xg-ezb88): the GPU
 * costs are PT_KINDS long and each kind's count and pixels reach its own entry,
 * and init copies the per-mode costs whole. Then (xg-wtheo) the PS1 frame rate's
 * workings on a stub clock: the cost lookup by name, a model file, a stretch's
 * charge, a clock that goes back, the counts an interrupt callback carries, and
 * DrawSync's wait for the GPU. A movie upload during a wait and a root counter
 * read check the work and GTE sites in the log. The test includes ps1time.c
 * whole, with stubs for the rest of the port and no device, disc or game data. */
#define _GNU_SOURCE 1
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static int checks;
#include "../ps1time.c"
#include "test/check.h"

/* What ps1time.c reads from the rest of the port. The clock, the waits, the
 * interrupt flag and the setting are the cases' to drive; at rest they are as the
 * table checks want them: the clock at 0, no wait asked for, no callback under
 * way, the setting at its default. */
uint32_t hwGameSafePoints;
int ps1timeSitesOn;
uint32_t pcPrimLinkCount;
int pcPrimLinkOn;
uint32_t gteCommandCount[64];
int gteCountOn;
Ps1timeGpu ps1timeGpu;
int ps1timeGpuOn;
static double testNow;            /* hwNow() */
static double testVBlank;         /* hwVBlankNow() */
static int testBusyCalls;         /* hwBusy(): how often */
static double testBusySeconds[8]; /* and each call's seconds (the first 8) */
static int testUploadAt;          /* which hwBusy call delivers a movie slice, 0 for none */
static int testInInterrupt;       /* hwInInterrupt() */
static int testLined;             /* slowdownLogVBlank() */
static int testFrameRate = -1;    /* settingsBool("ps1_frame_rate"); -1: its default */
static unsigned testRevision;     /* settingsRevision() */
double hwNow(void) { return testNow; }
void hwBusy(double seconds) {
    if (testBusyCalls < (int)(sizeof(testBusySeconds) / sizeof(testBusySeconds[0]))) {
        testBusySeconds[testBusyCalls] = seconds;
    }
    testBusyCalls++;
    testNow += seconds; /* as hw.c's: the clock is where the wait ends */
    if (testBusyCalls == testUploadAt) {
        testUploadAt = 0;
        testVBlank = 10.2510;
        testInInterrupt = 1;
        ps1timeGpu.count[PT_LOAD]++;
        ps1timeGpu.pixels[PT_LOAD] += 3584;
        ps1timeGpuQueued('L');
        testInInterrupt = 0;
    }
}
double hwVBlankNow(void) { return testVBlank; }
int hwInInterrupt(void) { return testInInterrupt; }
int hwGameSpeed(void) { return 1; }
int slowdownLogVBlank(int64_t* vblank) { *vblank = 0; return testLined; }
int slowdownMatched(void) { return 0; }
unsigned settingsRevision(void) { return testRevision; }
int settingsBool(const char* key, int def) {
    return testFrameRate >= 0 && strcmp(key, "ps1_frame_rate") == 0 ? testFrameRate : def;
}
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
void settingsSetInt(const char* key, int value) { (void)key; (void)value; }
int settingsSave(void) { return 1; }
static int testSpeedup, testEngine = ENGINE_ORIGINAL;
int speedupEnabled(void) { return testSpeedup; }
int netplayActive(void) { return 0; }
int engineThis(void) { return testEngine; }

#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))

/* Where a name is in the built-in table, by a walk of all of it (-1: not there),
 * and its cost so: what costByName's binary search must agree with. */
static int tableIndex(const char* fn) {
    for (size_t i = 0; i < COUNT_OF(ps1timeModelFn); i++) {
        if (strcmp(ps1timeModelFn[i].fn, fn) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static double tableCost(const char* fn) {
    int i = tableIndex(fn);
    return i >= 0 ? ps1timeModelFn[i].cycles : modelOther;
}

/* The game's work since the last event: platform calls (safe points) and primitives. */
static void addWork(uint32_t safePoints, uint32_t prims) {
    hwGameSafePoints += safePoints;
    pcPrimLinkCount += prims;
}

/* A GTE command run by `site`: counted by command (the work counters) and by
 * function (its cost). */
static void gteRun(const char* site, int command) {
    gteCommandCount[command & 63]++;
    gteCountSite(site);
}

/* Every work counter taken by the last event. */
static int countersClear(void) {
    for (int i = 0; i < 64; i++) {
        if (gteCommandCount[i] != 0) {
            return 0;
        }
    }
    return pcPrimLinkCount == 0 && lastHeartbeat == hwGameSafePoints;
}

/* The PS1 frame rate on, and a stretch starting at `at` on the stub's clock with
 * nothing counted, carried or waited for yet, in game mode 0. */
static void startStretch(double at) {
    testFrameRate = 1;
    testRevision++;
    testNow = at;
    testVBlank = 0;
    testUploadAt = 0;
    testInInterrupt = 0;
    testBusyCalls = 0;
    memset(testBusySeconds, 0, sizeof(testBusySeconds));
    on = 0; /* so refresh starts the stretch afresh */
    carrySp = carryPrims = 0;
    lastHeartbeat = hwGameSafePoints;
    pcPrimLinkCount = 0;
    memset(gteCommandCount, 0, sizeof(gteCommandCount));
    gpuSeen = ps1timeGpu;
    gameMode = 0;
    refresh();
}

/* The exact comparisons below hold because the expected value is the same
 * operations in the same order on the same values as ps1time.c's (all port C has
 * -ffp-contract=off, and the counts are powers of two, so each product is exact
 * anyway), and the stretches start with the clock at 0, so start + cycles /
 * HW_CPU_HZ - now is the quotient itself. */

/* (a) The built-in table as costByName's binary search needs it: names strictly
 * ascending by strcmp (a misordered table gives listed functions the "other"
 * rate without a word), each found by name at its own cost, and a name not
 * listed, before, between or after them, at the "other" rate. */
static int caseLookup(void) {
    CHECK(fileFn == NULL);
    CHECK(modelOther == PS1TIME_MODEL_OTHER);
    CHECK(COUNT_OF(ps1timeModelFn) >= 2);
    for (size_t i = 1; i < COUNT_OF(ps1timeModelFn); i++) {
        CHECK(strcmp(ps1timeModelFn[i - 1].fn, ps1timeModelFn[i].fn) < 0);
    }
    char name[256];
    for (size_t i = 0; i < COUNT_OF(ps1timeModelFn); i++) {
        CHECK(strlen(ps1timeModelFn[i].fn) + 2 <= sizeof(name));
        snprintf(name, sizeof(name), "%s", ps1timeModelFn[i].fn); /* a copy: found by name, not pointer */
        CHECK(costByName(name) == ps1timeModelFn[i].cycles);
        snprintf(name, sizeof(name), "%s\x7f", ps1timeModelFn[i].fn); /* just after it */
        CHECK(tableIndex(name) < 0);
        CHECK(costByName(name) == modelOther);
    }
    CHECK(tableIndex("") < 0 && costByName("") == modelOther);         /* before every name */
    CHECK(tableIndex("\x7f") < 0 && costByName("\x7f") == modelOther); /* after every name */
    CHECK(tableIndex("ps1timetest_unlisted") < 0 && costByName("ps1timetest_unlisted") == modelOther);
    return 0;
}

/* (b) XG_PS1TIME_MODEL: a model file read at init sets each cost it names and only
 * those (loadModel starts from 0, not from the header's costs), an unknown key and
 * a mode outside 0 to 7 are read and skipped (the lines after them still count),
 * and a missing file leaves the header's costs. The file is made in the system's
 * temporary folder and removed once read. */
static int caseModelFile(void) {
    CHECK(fileFn == NULL);
    CHECK(strlen(ps1timeModelFn[1].fn) < sizeof(fileFn[0].name));
    const char* dir = getenv("TMPDIR");
    char path[1024];
    int len = snprintf(path, sizeof(path), "%s/ps1timetest-XXXXXX", dir != NULL && dir[0] == '/' ? dir : "/tmp");
    CHECK(len > 0 && len < (int)sizeof(path));
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    FILE* f = fdopen(fd, "w");
    if (f == NULL) {
        close(fd);
        remove(path);
    }
    CHECK(f != NULL);
    /* Costs unlike the header's, printed so they read back exactly (%.17g). */
    const double safePoint = PS1TIME_MODEL_SAFE_POINT * 2 + 1, prim = PS1TIME_MODEL_PRIM * 2 + 1;
    const double other = PS1TIME_MODEL_OTHER * 2 + 1;
    const double mode2 = ps1timeModelMode[2] + 100.5, mode5 = ps1timeModelMode[5] + 200.25;
    const double listedCost = ps1timeModelFn[1].cycles * 2 + 1, unlistedCost = other + 1;
    fprintf(f, "safe_point %.17g\nprim %.17g\nother %.17g\n", safePoint, prim, other);
    fprintf(f, "mode 2 %.17g\nmode 5 %.17g\n", mode2, mode5);
    /* Out of range, each after the mode an & 7 would put it in (13 and 5, 9 and 1,
     * -1 and 7, 8 and 0), at a cost unlike that mode's: no mode's cost changes. */
    fprintf(f, "mode 13 %.17g\nmode 9 %.17g\n", mode5 + 1, mode2 + 1);
    fprintf(f, "mode -1 %.17g\nmode 8 %.17g\n", mode2 + 2, mode2 + 3);
    fprintf(f, "no_such_key 1\n");
    fprintf(f, "fn %s %.17g\nfn ps1timetest_unlisted %.17g\n", ps1timeModelFn[1].fn, listedCost, unlistedCost);
    int closed = fclose(f);
    int set = setenv("XG_PS1TIME_MODEL", path, 1);
    ready = 0;
    init();
    int removed = remove(path);
    CHECK(closed == 0 && set == 0 && removed == 0);
    CHECK(ready);
    CHECK(modelSafePoint == safePoint && modelPrim == prim && modelOther == other);
    for (size_t i = 0; i < COUNT_OF(modelMode); i++) {
        CHECK(modelMode[i] == (i == 2 ? mode2 : i == 5 ? mode5 : 0.0)); /* a mode not named: 0 */
    }
    CHECK(fileFn != NULL && fileFnCount == 2);
    char name[64];
    snprintf(name, sizeof(name), "%s", ps1timeModelFn[1].fn);
    CHECK(costByName(name) == listedCost);
    CHECK(costByName("ps1timetest_unlisted") == unlistedCost);
    CHECK(costByName(ps1timeModelFn[0].fn) == other); /* in the header, not the file: the file's "other" */

    /* Back to the header's costs, then the file just removed, now missing. */
    free(fileFn);
    fileFn = NULL;
    fileFnCount = 0;
    modelSafePoint = PS1TIME_MODEL_SAFE_POINT;
    modelPrim = PS1TIME_MODEL_PRIM;
    modelOther = PS1TIME_MODEL_OTHER;
    for (size_t i = 0; i < COUNT_OF(modelMode); i++) {
        modelMode[i] = -1.0 - (double)i; /* no cost the model can have: init's copy replaces them */
    }
    ready = 0;
    init();
    CHECK(unsetenv("XG_PS1TIME_MODEL") == 0);
    CHECK(ready && fileFn == NULL && fileFnCount == 0);
    CHECK(modelSafePoint == PS1TIME_MODEL_SAFE_POINT && modelPrim == PS1TIME_MODEL_PRIM &&
          modelOther == PS1TIME_MODEL_OTHER);
    CHECK(memcmp(modelMode, ps1timeModelMode, sizeof(modelMode)) == 0);
    for (size_t i = 0; i < COUNT_OF(ps1timeModelFn); i++) {
        CHECK(costByName(ps1timeModelFn[i].fn) == ps1timeModelFn[i].cycles);
    }
    memset(costs, 0, sizeof(costs));
    return 0;
}

/* (b2) xg-8tzxs: tools/ps1time_fit.py writes modes 0 to 7 only, so a "mode" line
 * with any other index is malformed. loadModel skips it with one warning on
 * stderr naming the file and the index; it once masked the index with & 7, so
 * "mode 9" replaced mode 1's cost and "mode -1" mode 7's. stderr goes to a second
 * temporary file while init reads the model, and is back before any check. */
static int caseModeRange(void) {
    CHECK(fileFn == NULL);
    const char* dir = getenv("TMPDIR");
    const char* tmp = dir != NULL && dir[0] == '/' ? dir : "/tmp";
    char path[1024], errPath[1024];
    int len = snprintf(path, sizeof(path), "%s/ps1timetest-XXXXXX", tmp);
    int errLen = snprintf(errPath, sizeof(errPath), "%s/ps1timetest-err-XXXXXX", tmp);
    CHECK(len > 0 && len < (int)sizeof(path) && errLen > 0 && errLen < (int)sizeof(errPath));
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    FILE* f = fdopen(fd, "w");
    if (f == NULL) {
        close(fd);
        remove(path);
    }
    CHECK(f != NULL);
    fprintf(f, "mode 1 10\nmode 9 500\nmode -1 700\n");
    int closed = fclose(f);
    int errFd = mkstemp(errPath);
    if (errFd < 0) {
        remove(path);
    }
    CHECK(errFd >= 0);
    int set = setenv("XG_PS1TIME_MODEL", path, 1);
    fflush(stderr);
    int saved = dup(2);
    int caught = saved >= 0 && dup2(errFd, 2) == 2;
    ready = 0;
    init();
    fflush(stderr);
    int restored = saved < 0 || dup2(saved, 2) == 2;
    if (saved >= 0) {
        close(saved);
    }
    close(errFd);
    int removed = remove(path);
    int unset = unsetenv("XG_PS1TIME_MODEL");
    char err[2048];
    size_t got = 0;
    FILE* e = fopen(errPath, "r");
    if (e != NULL) {
        got = fread(err, 1, sizeof(err) - 1, e);
        fclose(e);
    }
    err[got] = '\0';
    int errRemoved = remove(errPath);
    CHECK(closed == 0 && set == 0 && removed == 0 && unset == 0 && errRemoved == 0);
    CHECK(caught && restored && e != NULL);
    CHECK(ready && fileFn == NULL && fileFnCount == 0);
    CHECK(modelMode[1] == 10 && modelMode[7] == 0);
    for (size_t i = 0; i < COUNT_OF(modelMode); i++) {
        CHECK(modelMode[i] == (i == 1 ? 10.0 : 0.0)); /* a mode not named: 0 */
    }

    /* A warning for 9 and for -1, each naming the file, and none for 1. */
    char nine[1100], minusOne[1100], any[1100];
    snprintf(nine, sizeof(nine), "ps1time: %s: mode 9 ", path);
    snprintf(minusOne, sizeof(minusOne), "ps1time: %s: mode -1 ", path);
    snprintf(any, sizeof(any), "ps1time: %s: mode ", path);
    CHECK(strstr(err, nine) != NULL && strstr(err, minusOne) != NULL);
    int warnings = 0;
    for (const char* p = strstr(err, any); p != NULL; p = strstr(p + 1, any)) {
        warnings++;
    }
    CHECK(warnings == 2);

    /* Back to the header's costs. */
    modelSafePoint = PS1TIME_MODEL_SAFE_POINT;
    modelPrim = PS1TIME_MODEL_PRIM;
    modelOther = PS1TIME_MODEL_OTHER;
    memcpy(modelMode, ps1timeModelMode, sizeof(modelMode));
    memset(costs, 0, sizeof(costs));
    return 0;
}

/* (c) A stretch that ends at VSync costs its GTE commands at their functions'
 * rates, its safe points and primitives at theirs, and its game mode's cost: the
 * clock waits (hwBusy) exactly that many CPU cycles from the stretch's start. */
static int caseCharge(void) {
    static const int modes[] = {0, 1, 2, 3, 4, 5, 6, 7, 13}; /* 13: mode 5, by charge's & 7 */
    for (size_t i = 0; i < COUNT_OF(modelMode); i++) {
        modelMode[i] = ps1timeModelMode[i] + 1024.0 * (double)(i + 1); /* told apart (all 0 as fitted) */
    }
    for (size_t m = 0; m < COUNT_OF(modes); m++) {
        startStretch(0.0);
        CHECK(on && segStart == 0 && gpuEnd == 0 && segCycles == 0);
        ps1timeMode(modes[m]);
        CHECK(gameMode == modes[m]);
        double fnCycles = 0;
        for (size_t i = 0; i < COUNT_OF(ps1timeModelFn); i++) {
            for (size_t r = 0; r <= i % 3; r++) {
                gteRun(ps1timeModelFn[i].fn, (int)i);
                fnCycles += tableCost(ps1timeModelFn[i].fn);
            }
        }
        gteRun("ps1timetest_unlisted", 0x30);
        fnCycles += tableCost("ps1timetest_unlisted"); /* the "other" rate */
        gteRun(NULL, 0x12);                            /* LIBGTE's own: "-" */
        fnCycles += tableCost("-");
        gteRun("", 0x12);
        fnCycles += tableCost("-");
        CHECK(segCycles == fnCycles);
        const uint32_t sp = 8, prims = 4;
        addWork(sp, prims);
        ps1timeVSync(0);
        double cycles = fnCycles + sp * modelSafePoint + prims * modelPrim + modelMode[modes[m] & 7];
        CHECK(testBusyCalls == 1);
        CHECK(testBusySeconds[0] == cycles / HW_CPU_HZ);
        CHECK(testNow == testBusySeconds[0]);
        CHECK(countersClear() && segCycles == 0 && carrySp == 0 && carryPrims == 0);
        CHECK(segStart == 0); /* VSync(0): the next stretch starts when it returns */
        ps1timeVSyncDone(0);
        CHECK(segStart == testNow);
    }
    memcpy(modelMode, ps1timeModelMode, sizeof(modelMode));

    /* VSync(1): a wait's own stretch starts right after the charge. */
    startStretch(0.0);
    addWork(8, 0);
    ps1timeVSync(1);
    CHECK(testBusyCalls == 1 && testNow > 0 && segStart == testNow);

    /* Work the clock has already passed: no wait, but the counts are taken. */
    startStretch(0.0);
    addWork(8, 4);
    testNow = 1.0; /* far more than 8 safe points and 4 primitives cost */
    ps1timeVSync(0);
    CHECK(testBusyCalls == 0 && countersClear());

    /* Two safe points and nothing else are "no work" (workSince): VSync charges
     * nothing for them and keeps nothing for later, so they are never charged.
     * Pinned as ps1time.c does it today, not a ruling that it should. */
    startStretch(0.0);
    addWork(2, 0);
    ps1timeVSync(0);
    CHECK(testBusyCalls == 0 && countersClear() && carrySp == 0 && segStart == testNow);
    const uint32_t four = 4, none = 0;
    addWork(four, none);
    ps1timeVSync(0);
    CHECK(testBusyCalls == 1);
    CHECK(testBusySeconds[0] == (0.0 + four * modelSafePoint + none * modelPrim + modelMode[0]) / HW_CPU_HZ);

    /* DrawSync charges the same two safe points (it asks for no work), and no mode cost. */
    startStretch(0.0);
    modelMode[0] = ps1timeModelMode[0] + 1024.0; /* a mode cost DrawSync must leave out */
    const uint32_t two = 2;
    addWork(two, none);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 1);
    CHECK(testBusySeconds[0] == (0.0 + two * modelSafePoint + none * modelPrim + 0.0) / HW_CPU_HZ);
    modelMode[0] = ps1timeModelMode[0];
    return 0;
}

/* The event that starts the model logs the work since the last event. Only
 * work after that boundary can cost time, even if it falls in a callback. */
static int caseActivation(int interrupt) {
    static const struct {
        char event;
        const char* line; /* NULL with logging off */
        int replay;
    } cases[] = {
        {'D', "D 8.2500 4 - 2\n", 0},
        {'D', NULL, 0},
        {'D', NULL, 1},
        {'V', "V 1 8.2500 4 - 0 2\n", 0},
        {'Q', "Q P 8.2500 4 - - 2\n", 0},
    };
    for (size_t i = 0; i < COUNT_OF(cases); i++) {
        startStretch(0.0);
        if (interrupt) {
            /* Leave a carry from the last time the model was on. */
            testInInterrupt = 1;
            addWork(3, 1);
            ps1timeDrawSync();
            testInInterrupt = 0;
            CHECK(carrySp == 3 && carryPrims == 1);
        }
        if (cases[i].line != NULL) {
            logFile = tmpfile();
            CHECK(logFile != NULL);
        }
        testFrameRate = cases[i].replay; /* already enabled during replay */
        testRevision++;
        replaying = testLined = cases[i].replay;
        replayLined = 0;
        ps1timeDrawSync();
        CHECK(!on && pcPrimLinkOn == (logFile != NULL));
        addWork(4, 2 * pcPrimLinkOn);
        if (cases[i].replay) {
            testLined = 0;
        } else {
            testFrameRate = 1;
            testRevision++;
        }
        testVBlank = 8.25;
        testInInterrupt = interrupt;
        if (cases[i].event == 'V') {
            ps1timeVSync(1);
        } else if (cases[i].event == 'Q') {
            ps1timeGpuQueued('P');
        } else {
            ps1timeDrawSync();
        }
        testInInterrupt = 0;
        if (logFile != NULL) {
            char line[64];
            rewind(logFile);
            CHECK(fgets(line, sizeof(line), logFile) != NULL); /* first draw */
            CHECK(fgets(line, sizeof(line), logFile) != NULL && strcmp(line, cases[i].line) == 0);
            CHECK(fclose(logFile) == 0);
            logFile = NULL;
        }
        CHECK(on && !replaying && countersClear());
        CHECK(testBusyCalls == 0);
        CHECK(carrySp == 0 && carryPrims == 0);
        addWork(1, 0);
        ps1timeDrawSync();
        CHECK(testBusyCalls == 1 && testBusySeconds[0] == modelSafePoint / HW_CPU_HZ);
    }
    return 0;
}

/* (d) The clock went back (a save state loaded): the stretch and the GPU's work
 * start again from the new time, so no wait is measured from a time to come. */
static int caseClockBack(void) {
    segStart = 5.0;
    gpuEnd = 10.0;
    clockCheck(3.0);
    CHECK(segStart == 3.0 && gpuEnd == 3.0);
    segStart = 2.0;
    gpuEnd = 3.5; /* the stretch behind the clock, the GPU less than a second ahead: both kept */
    clockCheck(3.0);
    CHECK(segStart == 2.0 && gpuEnd == 3.5);

    /* At a VSync: the stretch's own cost from the new time, not 100 seconds more. */
    const char* last = ps1timeModelFn[COUNT_OF(ps1timeModelFn) - 1].fn;
    startStretch(100.0);
    CHECK(on && segStart == 100.0 && gpuEnd == 100.0);
    const uint32_t sp = 8, prims = 4;
    addWork(sp, prims);
    gteRun(last, 1);
    double fnCycles = 0;
    fnCycles += tableCost(last);
    testNow = 0.0;
    ps1timeVSync(0);
    CHECK(segStart == 0.0 && gpuEnd == 0.0);
    CHECK(testBusyCalls == 1);
    CHECK(testBusySeconds[0] == (fnCycles + sp * modelSafePoint + prims * modelPrim + modelMode[0]) / HW_CPU_HZ);

    /* At a DrawSync with nothing to do: no wait (it would be the GPU's 100 seconds). */
    startStretch(100.0);
    testNow = 0.0;
    ps1timeDrawSync();
    CHECK(testBusyCalls == 0);
    CHECK(segStart == 0.0 && gpuEnd == 0.0);
    return 0;
}

/* A short rewind inside VSync leaves no GPU work from before the rewind. */
static int caseVSyncRewind(void) {
    const char* dir = getenv("TMPDIR");
    char path[1024];
    int len = snprintf(path, sizeof(path), "%s/ps1timetest-XXXXXX", dir != NULL && dir[0] == '/' ? dir : "/tmp");
    CHECK(len > 0 && len < (int)sizeof(path));
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    FILE* f = fdopen(fd, "w+");
    if (f == NULL) {
        close(fd);
        remove(path);
    }
    CHECK(f != NULL);
    FILE* saved = logFile;
    logFile = f;
    startStretch(0.5);
    testVBlank = 30.0;
    ps1timeGpuQueued('O');
    ps1timeVSync(2);
    testNow = 0.25;
    testVBlank = 15.0060;
    ps1timeVSyncDone(2);
    addWork(1, 0);
    ps1timeTimeRead();
    addWork(1, 0);
    ps1timeDrawSync();
    logFile = saved;
    char text[256];
    rewind(f);
    size_t got = fread(text, 1, sizeof(text) - 1, f);
    text[got] = '\0';
    int closed = fclose(f);
    int removed = remove(path);
    CHECK(closed == 0 && removed == 0);
    CHECK(on && !replaying);
    CHECK(strstr(text, "V 2 30.0000 0 - 0 0\nR 2 15.0060\n") != NULL);
    CHECK(testBusyCalls == 2);
    double error = testBusySeconds[0] + testBusySeconds[1] - 2 * modelSafePoint / HW_CPU_HZ;
    CHECK(error >= -1e-15 && error <= 1e-15);
    CHECK(gpuEnd == 0.25 && segStart == testNow && countersClear());

    /* The return is later than the stretch's start but earlier than the wait.
     * A callback's VSync must leave the outer wait alone. */
    startStretch(0.0);
    gpuEnd = 0.75;
    addWork(4, 0);
    testNow = 0.5;
    ps1timeVSync(0);
    CHECK(segStart == 0.0 && testBusyCalls == 0);
    testNow = 0.25;
    testInInterrupt = 1;
    ps1timeVSync(-1);
    ps1timeVSync(1);
    ps1timeVSync(2);
    ps1timeVSyncDone(2);
    testInInterrupt = 0;
    CHECK(segStart == 0.0 && gpuEnd == 0.75);
    ps1timeVSyncDone(0);
    CHECK(segStart == 0.25 && gpuEnd == 0.25);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 0 && testNow == 0.25);

    /* An ordinary wait leaves the rest of the GPU's time to DrawSync. */
    startStretch(0.5);
    gpuEnd = 0.75;
    ps1timeVSync(0);
    testNow = 0.625;
    ps1timeVSyncDone(0);
    CHECK(segStart == 0.625 && gpuEnd == 0.75);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == 0.125 && testNow == 0.75);

    /* The model starts afresh during the wait. Its new job survives the return. */
    startStretch(0.5);
    ps1timeVSync(2);
    testFrameRate = 0;
    testRevision++;
    ps1timeDrawSync();
    CHECK(!on);
    testNow = 0.125;
    testFrameRate = 1;
    testRevision++;
    ps1timeGpuQueued('O');
    CHECK(on && gpuEnd == 0.125);
    gpuEnd = 0.375;
    testNow = 0.25;
    ps1timeVSyncDone(2);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == 0.125 && testNow == 0.375);
    startStretch(0.0);
    return 0;
}

/* (e) Inside an interrupt callback (battling's DrawSync callback calls VSync) an
 * event ends no stretch: its safe points and primitives are carried, and the next
 * event outside a callback that charges anything charges them with its own. */
static int caseInterrupt(void) {
    const char* first = ps1timeModelFn[0].fn;
    const char* last = ps1timeModelFn[COUNT_OF(ps1timeModelFn) - 1].fn;
    startStretch(0.0);
    ps1timeMode(3);
    modelMode[3] = ps1timeModelMode[3] + 1024.0; /* told apart (0 as fitted) */
    double fnCycles = 0;
    testInInterrupt = 1;
    addWork(4, 2);
    gteRun(last, 1);
    fnCycles += tableCost(last);
    ps1timeVSync(0);
    CHECK(carrySp == 4 && carryPrims == 2);
    CHECK(testBusyCalls == 0 && countersClear());
    CHECK(segCycles == fnCycles && segStart == 0.0); /* the stretch goes on, its GTE cost with it */
    addWork(8, 4);
    ps1timeDrawSync();
    CHECK(carrySp == 12 && carryPrims == 6 && testBusyCalls == 0 && countersClear());
    addWork(2, 0); /* two safe points: carried, where outside a callback VSync drops them (c) */
    ps1timeVSync(0);
    CHECK(carrySp == 14 && carryPrims == 6 && testBusyCalls == 0);
    testInInterrupt = 0;

    /* Outside again, a VSync with no work of its own charges nothing: the carried
     * counts (and the GTE cost so far) are left for a later event, timed from the
     * new start this VSync sets. Pinned as ps1time.c does it today, not a ruling. */
    ps1timeVSync(0);
    CHECK(testBusyCalls == 0 && carrySp == 14 && carryPrims == 6 && segCycles == fnCycles);
    CHECK(segStart == testNow);

    /* The next event with work, a DrawSync, charges them with its own (no mode cost). */
    const uint32_t allSp = 14 + 2, allPrims = 6 + 2;
    addWork(2, 2);
    gteRun(first, 2);
    fnCycles += tableCost(first);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 1);
    CHECK(testBusySeconds[0] == (fnCycles + allSp * modelSafePoint + allPrims * modelPrim + 0.0) / HW_CPU_HZ);
    CHECK(carrySp == 0 && carryPrims == 0 && segCycles == 0 && countersClear());

    /* A VSync after a callback's: the carried counts with its own and the mode's cost. */
    startStretch(0.0);
    ps1timeMode(3);
    testInInterrupt = 1;
    addWork(4, 2);
    ps1timeVSync(0);
    testInInterrupt = 0;
    CHECK(carrySp == 4 && carryPrims == 2 && testBusyCalls == 0);
    const uint32_t sp = 4 + 4, prims = 2 + 2;
    addWork(4, 2);
    ps1timeVSync(0);
    CHECK(testBusyCalls == 1);
    CHECK(testBusySeconds[0] == (0.0 + sp * modelSafePoint + prims * modelPrim + modelMode[3]) / HW_CPU_HZ);
    CHECK(carrySp == 0 && carryPrims == 0);
    modelMode[3] = ps1timeModelMode[3];
    return 0;
}

/* An MDEC callback queues a LoadImage while the game is waiting in hwBusy. */
static void startUpload(int wait) {
    startStretch(0.0);
    testVBlank = 10.2500;
    testUploadAt = wait;
    addWork(4, 2);
    gteRun("renderFieldCharacterSprites", 1);
}

static int logUploads(void) {
    double cycles = tableCost("renderFieldCharacterSprites") + 4 * modelSafePoint + 2 * modelPrim;
    double cpu = cycles / HW_CPU_HZ;
    startUpload(1);
    ps1timeVSync(1);
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == (cycles + modelMode[0]) / HW_CPU_HZ);
    CHECK(segStart == testNow && countersClear());

    /* Interrupt DrawSync first at the CPU charge, then in a separate run at
     * the wait for a job still drawing after that charge. */
    startUpload(1);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == cpu && segStart == testNow);
    startUpload(2);
    gpuEnd = 0.25;
    ps1timeDrawSync();
    CHECK(testBusyCalls == 2 && testBusySeconds[0] == cpu && testBusySeconds[1] == 0.25 - cpu);
    CHECK(segStart == testNow && gpuEnd == 0.25);

    /* The outer primitive and the upload must have separate GPU counts. */
    startUpload(1);
    ps1timeGpu.count[PT_POLY_FLAT]++;
    ps1timeGpu.pixels[PT_POLY_FLAT] += 64;
    ps1timeGpuQueued('P');
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == cpu && segStart == testNow);
    CHECK(gpuSeen.count[PT_LOAD] == ps1timeGpu.count[PT_LOAD]);
    CHECK(gpuSeen.pixels[PT_LOAD] == ps1timeGpu.pixels[PT_LOAD]);

    /* The upload closes the first poll run. Two idle polls start a new run
     * and each advances the stretch, even the one with no V line of its own. */
    startUpload(1);
    ps1timeVSync(-1);
    testVBlank = 10.5000;
    ps1timeVSync(-1);
    testNow += 0.001;
    testVBlank = 10.7500;
    ps1timeVSync(-1);
    CHECK(segStart == testNow);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 1 && !pollRun);
    return 0;
}

/* Run with a temporary log and GTE sites, closing and removing the log even
 * when a check in the run fails. */
static int checkLog(int (*run)(void), const char* expected) {
    const char* dir = getenv("TMPDIR");
    char path[1024];
    int len = snprintf(path, sizeof(path), "%s/ps1timetest-XXXXXX", dir != NULL && dir[0] == '/' ? dir : "/tmp");
    CHECK(len > 0 && len < (int)sizeof(path));
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    int setLog = setenv("XG_PS1TIME_LOG", path, 1);
    int setSites = setenv("XG_PS1TIME_GTESITES", "1", 1);
    ready = 0;
    init();
    Ps1timeGpu before = ps1timeGpu;
    int result = logFile != NULL && siteLog ? run() : 1;
    int closed = logFile != NULL ? fclose(logFile) : -1;
    logFile = NULL;
    siteLog = 0;
    int unsetLog = unsetenv("XG_PS1TIME_LOG");
    int unsetSites = unsetenv("XG_PS1TIME_GTESITES");
    ps1timeGpu = before;
    startStretch(0.0);

    /* init opened its own stream, leaving the original descriptor at the start. */
    char text[1024];
    ssize_t got = read(fd, text, sizeof(text) - 1);
    int readClosed = close(fd);
    int removed = remove(path);
    CHECK(setLog == 0 && setSites == 0 && closed == 0 && unsetLog == 0 && unsetSites == 0);
    CHECK(readClosed == 0 && removed == 0 && got > 0 && result == 0);
    text[got] = '\0';
    const char* header = strchr(text, '\n');
    CHECK(text[0] == '#' && header != NULL);
    if (strcmp(header + 1, expected) != 0) {
        fprintf(stderr, "Unexpected PS1 time log\n%s", text);
    }
    CHECK(strcmp(header + 1, expected) == 0);
    return 0;
}

/* (e2) Each event keeps its own G line before a movie upload in its wait. */
static int caseInterruptLog(void) {
    const char* expected =
        "V 1 10.2500 4 1:1 0 2\n"
        "G renderFieldCharacterSprites:1\n"
        "Q L 10.2510 0 - 12:1:3584,s:0,m:0 0\n"
        "D 10.2500 4 1:1 2\n"
        "G renderFieldCharacterSprites:1\n"
        "Q L 10.2510 0 - 12:1:3584,s:0,m:0 0\n"
        "D 10.2500 4 1:1 2\n"
        "G renderFieldCharacterSprites:1\n"
        "Q L 10.2510 0 - 12:1:3584,s:0,m:0 0\n"
        "Q P 10.2500 4 1:1 0:1:64,s:0,m:0 2\n"
        "G renderFieldCharacterSprites:1\n"
        "Q L 10.2510 0 - 12:1:3584,s:0,m:0 0\n"
        "V -1 10.2500 4 1:1 0 2\n"
        "G renderFieldCharacterSprites:1\n"
        "W 10.2500 10.2500 1\n"
        "Q L 10.2510 0 - 12:1:3584,s:0,m:0 0\n"
        "V -1 10.5000 0 - 0 0\n"
        "W 10.5000 10.7500 2\n"
        "D 10.7500 0 - 0\n";
    return checkLog(logUploads, expected);
}

/* GetRCnt charges immediately. The next V, D or Q still logs that work once,
 * even when the event comes from an interrupt during the charge. */
static int logTimeReads(void) {
    double point = modelSafePoint / HW_CPU_HZ;
    startStretch(0.0);
    testVBlank = 12.5;
    addWork(1, 0);
    ps1timeTimeRead();
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == point);
    addWork(1, 0);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 2 && testBusySeconds[1] == point && countersClear());

    startStretch(0.0);
    testVBlank = 12.5;
    addWork(3, 2);
    gteRun("f", 0x30);
    ps1timeTimeRead();
    double readTime = (tableCost("f") + 3 * modelSafePoint + 2 * modelPrim) / HW_CPU_HZ;
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == readTime && segCycles == 0);
    addWork(1, 0);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 2 && testNow == readTime + point);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 2 && countersClear());

    /* Two reads and the draw all contribute to the same command and site. */
    startStretch(0.0);
    testVBlank = 12.5;
    for (int i = 0; i < 3; i++) {
        addWork(3, 2);
        gteRun("f", 0x30);
        if (i < 2) {
            ps1timeTimeRead();
        }
    }
    ps1timeDrawSync();
    CHECK(testBusyCalls == 3 && testNow == readTime + readTime + readTime);

    /* Even a single charged point must break an open run of idle polls. */
    startStretch(0.0);
    testVBlank = 12.5;
    ps1timeVSync(-1);
    addWork(1, 0);
    ps1timeTimeRead();
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == point);
    testVBlank = 12.75;
    ps1timeVSync(-1);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 1 && !pollRun && countersClear());

    startUpload(1);
    ps1timeTimeRead();
    double cpu = (tableCost("renderFieldCharacterSprites") + 4 * modelSafePoint + 2 * modelPrim) / HW_CPU_HZ;
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == cpu && testUploadAt == 0);
    CHECK(carrySp == 0 && carryPrims == 0);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 1 && countersClear() && gsitesUsed == 0);
    return 0;
}

static int caseTimeReadLog(void) {
    /* Work charged with no log open must stay out of a later log. */
    startStretch(0.0);
    CHECK(logFile == NULL && !siteLog);
    addWork(3, 2);
    gteRun("f", 0x30);
    ps1timeTimeRead();
    CHECK(testBusyCalls == 1 && countersClear() && segCycles == 0);

    const char* expected =
        "D 12.5000 2 - 0\n"
        "D 12.5000 4 30:1 2\n"
        "G f:1\n"
        "D 12.5000 0 - 0\n"
        "D 12.5000 9 30:3 6\n"
        "G f:3\n"
        "V -1 12.5000 0 - 0 0\n"
        "W 12.5000 12.5000 1\n"
        "V -1 12.7500 1 - 0 0\n"
        "W 12.7500 12.7500 1\n"
        "D 12.7500 0 - 0\n"
        "Q L 10.2510 4 1:1 12:1:3584,s:0,m:0 2\n"
        "G renderFieldCharacterSprites:1\n"
        "D 10.2510 0 - 0\n";
    return checkLog(logTimeReads, expected);
}

/* (f) The GPU draws each job from when it is queued, or from when it has drawn the
 * jobs before if that is later, for gpuCycles' time, and DrawSync(0) waits for it
 * after the CPU's own work is charged. The GPU's costs are 0 as fitted, so the
 * drawing still to do is set here (gpuEnd) as earlier jobs would leave it. */
static int caseGpuWait(void) {
    /* A job queued with the GPU idle: from now. */
    startStretch(0.0);
    Ps1timeGpu before = ps1timeGpu, job;
    for (int k = 0; k < PT_KINDS; k++) {
        ps1timeGpu.count[k] += (double)(k + 1);
        ps1timeGpu.pixels[k] += (double)(16 << k);
    }
    ps1timeGpu.semiPixels += 32;
    ps1timeGpu.shadedTexPixels += 64;
    for (int k = 0; k < PT_KINDS; k++) {
        job.count[k] = ps1timeGpu.count[k] - before.count[k];
        job.pixels[k] = ps1timeGpu.pixels[k] - before.pixels[k];
    }
    job.semiPixels = ps1timeGpu.semiPixels - before.semiPixels;
    job.shadedTexPixels = ps1timeGpu.shadedTexPixels - before.shadedTexPixels;
    testNow = 0.5;
    ps1timeGpuQueued('P');
    CHECK(testBusyCalls == 0 && segStart == 0.5);
    CHECK(gpuEnd == 0.5 + gpuCycles(&job) / HW_CPU_HZ);
    for (int k = 0; k < PT_KINDS; k++) {
        CHECK(gpuSeen.count[k] == ps1timeGpu.count[k] && gpuSeen.pixels[k] == ps1timeGpu.pixels[k]);
    }

    /* A job queued while the GPU still draws earlier ones: after them. */
    gpuEnd = testNow + 0.25;
    double pending = gpuEnd;
    before = ps1timeGpu;
    for (int k = 0; k < PT_KINDS; k++) {
        ps1timeGpu.count[k] += 2;
        ps1timeGpu.pixels[k] += 64;
        job.count[k] = ps1timeGpu.count[k] - before.count[k];
        job.pixels[k] = ps1timeGpu.pixels[k] - before.pixels[k];
    }
    job.semiPixels = job.shadedTexPixels = 0;
    ps1timeGpuQueued('P');
    CHECK(testBusyCalls == 0);
    CHECK(gpuEnd == pending + gpuCycles(&job) / HW_CPU_HZ);

    /* DrawSync(0) with no CPU work of its own waits for the GPU to be done. Within
     * [0.5, 1] the wait done - 0.5 and the clock 0.5 + wait are exact (Sterbenz). */
    double done = gpuEnd;
    CHECK(done > testNow && done <= 1.0);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == done - 0.5);
    CHECK(testNow == done && segStart == done);

    /* CPU work that ends before the GPU does: the CPU's charge, then the GPU's rest. */
    startStretch(0.0);
    gpuEnd = 0.25;
    const uint32_t sp = 8, prims = 4;
    addWork(sp, prims);
    ps1timeDrawSync();
    double cpu = (0.0 + sp * modelSafePoint + prims * modelPrim + 0.0) / HW_CPU_HZ;
    CHECK(cpu < 0.25);
    CHECK(testBusyCalls == 2 && testBusySeconds[0] == cpu && testBusySeconds[1] == 0.25 - cpu);
    /* cpu + (0.25 - cpu) is 0.25 but for the subtraction's rounding (half a unit in
     * the last place of 0.25, about 3e-17): a far looser 1e-15 still proves the wait. */
    double off = testNow > 0.25 ? testNow - 0.25 : 0.25 - testNow;
    CHECK(off <= 1e-15);
    CHECK(segStart == testNow);

    /* CPU work that ends after the GPU does: no wait beyond the CPU's charge. */
    startStretch(0.0);
    gpuEnd = cpu / 2;
    addWork(sp, prims);
    ps1timeDrawSync();
    CHECK(testBusyCalls == 1 && testBusySeconds[0] == cpu);
    return 0;
}

int main(void) {
    /* The tables the static asserts guard. */
    CHECK(COUNT_OF(ps1timeModelGpuCount) == PT_KINDS);
    CHECK(COUNT_OF(ps1timeModelGpuPixel) == PT_KINDS);
    CHECK(COUNT_OF(ps1timeModelMode) == COUNT_OF(modelMode));
    CHECK(COUNT_OF(modelMode) == 8); /* charge's & 7 mask (loadModel skips a mode outside 0 to 7) */

    /* init copies ps1timeModelMode into modelMode whole, with no file or log named. */
    unsetenv("XG_PS1TIME_LOG");
    unsetenv("XG_PS1TIME_SITES");
    unsetenv("XG_PS1TIME_MODEL");
    unsetenv("XG_SLOWDOWN");
    for (size_t i = 0; i < COUNT_OF(modelMode); i++) {
        modelMode[i] = -1.0 - (double)i; /* no cost the model can have */
    }
    CHECK(!ready);
    init();
    CHECK(ready && logFile == NULL && sitesFile == NULL && !replaying && fileFn == NULL);
    CHECK(memcmp(modelMode, ps1timeModelMode, sizeof(modelMode)) == 0);
    for (size_t i = 0; i < COUNT_OF(modelMode); i++) {
        CHECK(modelMode[i] == ps1timeModelMode[i]);
    }

    /* Nothing queued: the per-job cost alone (it is 0 in the model as fitted). */
    Ps1timeGpu d;
    memset(&d, 0, sizeof(d));
    CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB);
    CHECK(gpuCycles(&d) == 0);

    /* Each kind alone reaches its own entries: one primitive, one pixel, then both
     * at powers of two (the products are exact, so the sum rounds once however the
     * compiler contracts it). */
    for (int k = 0; k < PT_KINDS; k++) {
        memset(&d, 0, sizeof(d));
        d.count[k] = 1;
        CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB + ps1timeModelGpuCount[k]);
        memset(&d, 0, sizeof(d));
        d.pixels[k] = 1;
        CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB + ps1timeModelGpuPixel[k]);
        memset(&d, 0, sizeof(d));
        double count = (double)(1 << (k % 4)), pixels = (double)(1 << (k + 4));
        d.count[k] = count;
        d.pixels[k] = pixels;
        double kind = count * ps1timeModelGpuCount[k] + pixels * ps1timeModelGpuPixel[k];
        CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB + kind);
    }

    /* The semi-transparent and shaded textured pixels' own costs. */
    memset(&d, 0, sizeof(d));
    d.semiPixels = 64;
    CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB + 64 * PS1TIME_MODEL_GPU_SEMI);
    memset(&d, 0, sizeof(d));
    d.shadedTexPixels = 128;
    CHECK(gpuCycles(&d) == PS1TIME_MODEL_GPU_JOB + 128 * PS1TIME_MODEL_GPU_SHADED);

    /* Every kind at once: the tables' dot product, summed in kind order as gpuCycles does. */
    memset(&d, 0, sizeof(d));
    double expect = PS1TIME_MODEL_GPU_JOB;
    for (int k = 0; k < PT_KINDS; k++) {
        d.count[k] = (double)(k + 1);
        d.pixels[k] = (double)(1 << k);
        expect += d.count[k] * ps1timeModelGpuCount[k] + d.pixels[k] * ps1timeModelGpuPixel[k];
    }
    double got = gpuCycles(&d);
    double diff = got > expect ? got - expect : expect - got;
    CHECK(diff <= 1e-9 * (expect > 1 ? expect : 1)); /* products not exact here: one rounding's leeway */

    /* A full cost cache (xg-khlqg): a listed function still costs its own entry,
     * looked up by name uncached, not the "other" rate. Every slot holds a distinct
     * dummy pointer, and the name is a fresh copy, so it misses the cache. */
    CHECK(fileFn == NULL); /* the built-in table, not a model file */
    size_t listed = 0;
    while (listed < COUNT_OF(ps1timeModelFn) && ps1timeModelFn[listed].cycles == modelOther) {
        listed++;
    }
    CHECK(listed < COUNT_OF(ps1timeModelFn)); /* an entry the fallback can tell from modelOther */
    static char dummies[COST_SLOTS];
    char name[256];
    CHECK(strlen(ps1timeModelFn[listed].fn) < sizeof(name));
    snprintf(name, sizeof(name), "%s", ps1timeModelFn[listed].fn);
    CHECK(name != ps1timeModelFn[listed].fn);
    memset(costs, 0, sizeof(costs));
    for (int i = 0; i < COST_SLOTS; i++) {
        costs[i].fn = &dummies[i];
        costs[i].cycles = modelOther;
    }
    CHECK(fnCost(name) == ps1timeModelFn[listed].cycles);
    CHECK(fnCost(name) == ps1timeModelFn[listed].cycles); /* still so: nothing was cached over */
    for (int i = 0; i < COST_SLOTS; i++) {
        CHECK(costs[i].fn == &dummies[i]);
    }
    memset(costs, 0, sizeof(costs)); /* the cache empty again for any later case */

    startStretch(0.0);
    CHECK(ps1timeFrameRateOn() && ps1timeFrameRateActive());
    testSpeedup = 1;
    refresh();
    CHECK(ps1timeFrameRateOn() && !ps1timeFrameRateActive());
    testSpeedup = 0;
    testEngine = ENGINE_ENHANCED;
    refresh();
    CHECK(ps1timeFrameRateOn() && !ps1timeFrameRateActive());
    testEngine = ENGINE_ORIGINAL;
    refresh();
    CHECK(ps1timeFrameRateOn() && ps1timeFrameRateActive());

    if (caseLookup() || caseModelFile() || caseModeRange() || caseCharge() || caseClockBack() || caseVSyncRewind() ||
        caseInterrupt() || caseInterruptLog() || caseTimeReadLog() || caseGpuWait() || caseActivation(0) ||
        caseActivation(1)) {
        return 1;
    }
    printf("PS1 time model tables: %d checks passed\n", checks);
    return 0;
}
