/* The safe start's marker and record (safestart.c, xg-m4i71), no device: a
 * marker or record written reads back; every shorter text, another format,
 * level or field that cannot be, or bytes after it, does not; another vendor,
 * device, driver, pipelineCacheUUID or app is another device. What a start
 * does: the normal path without either; one level lower than a marker of this
 * device (the same level at the lowest); a record's level for this device,
 * the normal path and the record forgotten for another; a marker that does
 * not read counts as this device's, at the record's level. Where the system
 * names the processes that crashed, a marker of another process was left by a
 * start that was ended, not by a crash: the record's level. A marker of a copy
 * of the game that runs now is that copy's: the record's level too. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/safestart.h"

static int failures;
static int checks;

#define PROCESS 4502L /* the process a text names */

#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            fprintf(stderr, "safestarttest: line %d: ", __LINE__);                                                    \
            fprintf(stderr, __VA_ARGS__);                                                                             \
            fprintf(stderr, "\n");                                                                                    \
            failures++;                                                                                               \
        }                                                                                                             \
    } while (0)

static SafeStartDevice device(void) {
    SafeStartDevice d;
    memset(&d, 0, sizeof d);
    d.vendorID = 0x13B5u; /* Arm */
    d.deviceID = 0xB8A3D000u;
    d.driverVersion = 0x0D8C0000u;
    for (int i = 0; i < 16; i++) d.uuid[i] = (uint8_t)(0xC3 + i * 11);
    snprintf(d.app, sizeof d.app, "2026.12.07.0");
    return d;
}

/* The text of `d` at `level` (a static buffer). */
static const char* text(const SafeStartDevice* d, int level, size_t* size) {
    static char buffer[2][SAFE_START_TEXT_MAX];
    static int which;
    char* out = buffer[which ^= 1];
    *size = safeStartFormat(d, level, PROCESS, out, SAFE_START_TEXT_MAX);
    return out;
}

static void formatting(void) {
    SafeStartDevice d = device(), back;
    for (int level = 0; level <= SAFE_START_LOWEST; level++) {
        size_t n;
        const char* t = text(&d, level, &n);
        CHECK(n > 0 && n == strlen(t), "level %d: formatted (%zu)", level, n);
        int got = -1;
        long process = -1;
        memset(&back, 0x55, sizeof back);
        CHECK(safeStartParse(t, n, &back, &got, &process) == 1, "level %d: reads back", level);
        CHECK(got == level && safeStartSame(&back, &d), "level %d: the same device and level", level);
        CHECK(process == PROCESS, "level %d: the process back (%ld)", level, process);
        CHECK(strcmp(back.app, d.app) == 0, "the app's version back");
        for (size_t cut = 0; cut < n; cut++) {
            CHECK(safeStartParse(t, cut, &back, &got, &process) == 0, "level %d: %zu of %zu bytes refused", level, cut, n);
        }
        char longer[SAFE_START_TEXT_MAX + 2];
        memcpy(longer, t, n);
        longer[n] = 'x';
        CHECK(safeStartParse(longer, n + 1, &back, &got, &process) == 0, "a byte after it refused");
        longer[n] = '\n';
        CHECK(safeStartParse(longer, n + 1, &back, &got, &process) == 0, "a line after it refused");
    }
    size_t n;
    const char* first = text(&d, 1, &n);
    static const char head[] = "xenogears safe start 1\nlevel=1\nprocess=4502\nvendor=0x000013b5\ndevice=0xb8a3d000\n";
    CHECK(strncmp(first, head, sizeof head - 1) == 0, "the text: %s", first);

    /* Each line changed to something that cannot be. */
    static const struct { const char* from; const char* to; } bad[] = {
        {"xenogears safe start 1", "xenogears safe start 2"},
        {"level=1", "level=3"},
        {"level=1", "level=x"},
        {"level=1", "level=11"},
        {"process=4502", "process=0"},
        {"process=4502", "process=04502"},
        {"process=4502", "process=1234567890"},
        {"process=4502", "process=-4502"},
        {"process=4502", "process="},
        {"vendor=0x000013b5", "vendor=13b5"},
        {"vendor=0x000013b5", "vendor=0x0000013b5"},
        {"vendor=0x000013b5", "vendor=0x"},
        {"device=0xb8a3d000", "device=0xb8a3d00g"},
        {"driver=0x0d8c0000", "driver_=0x0d8c0000"},
        {"uuid=c3", "uuid=zz"},
        {"app=2026.12.07.0", "app=2026.12\x01.07.0"},
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        char changed[SAFE_START_TEXT_MAX + 8];
        const char* at = strstr(first, bad[i].from);
        CHECK(at != NULL, "%s in the text", bad[i].from);
        if (at == NULL) continue;
        size_t head = (size_t)(at - first);
        snprintf(changed, sizeof changed, "%.*s%s%s", (int)head, first, bad[i].to, at + strlen(bad[i].from));
        int got;
        long process;
        CHECK(safeStartParse(changed, strlen(changed), &d, &got, &process) == 0, "%s refused", bad[i].to);
    }
    /* A uuid one digit short or long. */
    char shortUuid[SAFE_START_TEXT_MAX];
    snprintf(shortUuid, sizeof shortUuid, "%s", first);
    char* u = strstr(shortUuid, "uuid=");
    memmove(u + 5, u + 6, strlen(u + 6) + 1);
    int got;
    long process;
    CHECK(safeStartParse(shortUuid, strlen(shortUuid), &d, &got, &process) == 0, "a uuid of 31 digits refused");

    /* What cannot be written. */
    SafeStartDevice odd = device();
    char out[SAFE_START_TEXT_MAX];
    snprintf(odd.app, sizeof odd.app, "1.0\nlevel=0");
    CHECK(safeStartFormat(&odd, 1, PROCESS, out, sizeof out) == 0, "an app with a line break not written");
    odd = device();
    CHECK(safeStartFormat(&odd, SAFE_START_LOWEST + 1, PROCESS, out, sizeof out) == 0, "a level past the lowest not written");
    CHECK(safeStartFormat(&odd, -1, PROCESS, out, sizeof out) == 0, "a level below 0 not written");
    CHECK(safeStartFormat(&odd, 1, 0, out, sizeof out) == 0, "process 0 not written");
    CHECK(safeStartFormat(&odd, 1, PROCESS, out, 40) == 0, "too short a buffer: nothing");
    memset(odd.app, 'v', sizeof odd.app - 1);
    odd.app[sizeof odd.app - 1] = '\0';
    size_t longest = safeStartFormat(&odd, SAFE_START_LOWEST, 999999999L, out, sizeof out);
    CHECK(longest > 0, "the longest app and process fit SAFE_START_TEXT_MAX");
    CHECK(safeStartParse(out, longest, &d, &got, &process) == 1 && safeStartSame(&d, &odd) && process == 999999999L,
          "the longest app and process read back");
}

static void sameness(void) {
    SafeStartDevice a = device(), b;
    b = a;
    CHECK(safeStartSame(&a, &b), "a copy is the same");
    b = a, b.vendorID ^= 1;
    CHECK(!safeStartSame(&a, &b), "another vendor");
    b = a, b.deviceID ^= 0x100;
    CHECK(!safeStartSame(&a, &b), "another device");
    b = a, b.driverVersion += 1;
    CHECK(!safeStartSame(&a, &b), "another driver");
    b = a, b.uuid[15] ^= 0x80;
    CHECK(!safeStartSame(&a, &b), "another pipelineCacheUUID");
    b = a, snprintf(b.app, sizeof b.app, "2026.12.08.0");
    CHECK(!safeStartSame(&a, &b), "another app version");
}

static SafeStartPlan decide(const char* marker, size_t markerSize, const char* record, size_t recordSize) {
    SafeStartDevice d = device();
    return safeStartDecide(&d, marker, markerSize, record, recordSize, NULL, NULL);
}

/* Android's word on which processes crashed. */
static void processes(void) {
    SafeStartDevice d = device();
    size_t m, r;
    const char* t = text(&d, 0, &m);
    CHECK(safeStartListed("4502", PROCESS) && safeStartListed("17,4502,9", PROCESS), "listed");
    CHECK(!safeStartListed("none", PROCESS) && !safeStartListed("", PROCESS) && !safeStartListed(NULL, PROCESS) &&
          !safeStartListed("45020,450", PROCESS) && !safeStartListed("x4502", PROCESS), "not listed");
    SafeStartPlan p = safeStartDecide(&d, t, m, NULL, 0, "17,4502", NULL);
    CHECK(p.level == 1 && p.why == SAFE_START_CRASHED && p.lastProcess == PROCESS && p.keep,
          "the marker's process crashed: a safe start");
    p = safeStartDecide(&d, t, m, NULL, 0, "none", NULL);
    CHECK(p.level == 0 && p.why == SAFE_START_STOPPED && p.lastLevel == 0 && p.lastProcess == PROCESS && !p.keep,
          "the marker's process ended without a crash: the normal path");
    p = safeStartDecide(&d, t, m, NULL, 0, "17", NULL);
    CHECK(p.level == 0 && p.why == SAFE_START_STOPPED, "another process crashed: the normal path");
    const char* rt = text(&d, 1, &r);
    t = text(&d, 1, &m);
    p = safeStartDecide(&d, t, m, rt, r, "none", NULL);
    CHECK(p.level == 1 && p.why == SAFE_START_STOPPED && p.keep && !p.forget, "stopped at the record's level: kept");
    p = safeStartDecide(&d, "x", 1, NULL, 0, "none", NULL);
    CHECK(p.level == 1 && p.why == SAFE_START_CRASHED, "a marker that does not read: a crash all the same");
}

static int runs(long process) {
    return process == PROCESS;
}

static int ended(long process) {
    (void)process;
    return 0;
}

/* Two copies of the game started one after the other, the first still in its setup. */
static void copies(void) {
    SafeStartDevice d = device(), other = device();
    other.deviceID += 1;
    size_t m, r;
    const char* t = text(&d, 0, &m);
    SafeStartPlan p = safeStartDecide(&d, t, m, NULL, 0, NULL, runs);
    CHECK(p.level == 0 && p.why == SAFE_START_BESIDE && p.lastProcess == PROCESS && !p.keep && !p.forget,
          "the marker's copy runs: the normal path, nothing kept");
    p = safeStartDecide(&d, t, m, NULL, 0, NULL, ended);
    CHECK(p.level == 1 && p.why == SAFE_START_CRASHED && p.keep, "the marker's process is gone: a safe start");
    const char* rt = text(&d, 1, &r);
    t = text(&d, 1, &m);
    p = safeStartDecide(&d, t, m, rt, r, NULL, runs);
    CHECK(p.level == 1 && p.why == SAFE_START_BESIDE && p.keep && !p.forget, "beside a copy at the record's level: kept");
    rt = text(&other, 2, &r);
    t = text(&d, 0, &m);
    p = safeStartDecide(&d, t, m, rt, r, NULL, runs);
    CHECK(p.level == 0 && p.why == SAFE_START_BESIDE && p.forget, "another device's record beside a copy: forgotten");
    t = text(&other, 0, &m);
    p = safeStartDecide(&d, t, m, NULL, 0, NULL, runs);
    CHECK(p.level == 0 && p.why == SAFE_START_OTHER, "a copy on another device: that device's marker");
    p = safeStartDecide(&d, "x", 1, NULL, 0, NULL, runs);
    CHECK(p.level == 1 && p.why == SAFE_START_CRASHED, "a marker that does not read names no process: a crash");
}

static void plans(void) {
    SafeStartDevice d = device(), other = device();
    other.driverVersion += 1;
    SafeStartDevice newer = device();
    snprintf(newer.app, sizeof newer.app, "2026.12.08.0");
    size_t m, r;
    const char* t;

    SafeStartPlan p = decide(NULL, 0, NULL, 0);
    CHECK(p.level == 0 && p.why == SAFE_START_NORMAL && !p.keep && !p.forget && p.lastLevel == -1, "nothing: normal");

    for (int level = 0; level <= SAFE_START_LOWEST; level++) {
        t = text(&d, level, &m);
        p = decide(t, m, NULL, 0);
        int want = level < SAFE_START_LOWEST ? level + 1 : SAFE_START_LOWEST;
        CHECK(p.level == want && p.lastLevel == level && p.keep && !p.forget, "a marker at %d: level %d (%d)", level,
              want, p.level);
        CHECK(p.why == (level < SAFE_START_LOWEST ? SAFE_START_CRASHED : SAFE_START_BOTTOM), "marker at %d: why %d",
              level, (int)p.why);
    }

    t = text(&d, 1, &r);
    p = decide(NULL, 0, t, r);
    CHECK(p.level == 1 && p.why == SAFE_START_KEPT && p.keep && !p.forget, "a record: kept at 1");
    t = text(&d, 0, &r);
    p = decide(NULL, 0, t, r);
    CHECK(p.level == 0 && p.why == SAFE_START_NORMAL && !p.keep && p.forget, "a record at 0: forgotten");

    t = text(&other, 2, &r);
    p = decide(NULL, 0, t, r);
    CHECK(p.level == 0 && p.why == SAFE_START_NORMAL && p.forget, "another driver's record: normal, forgotten");
    t = text(&newer, 2, &r);
    p = decide(NULL, 0, t, r);
    CHECK(p.level == 0 && p.why == SAFE_START_NORMAL && p.forget, "another app's record: normal, forgotten");
    p = decide(NULL, 0, "garbage", 7);
    CHECK(p.level == 0 && p.forget, "a record that does not read: forgotten");

    t = text(&other, 0, &m);
    p = decide(t, m, NULL, 0);
    CHECK(p.level == 0 && p.why == SAFE_START_OTHER && !p.keep && p.lastLevel == -1, "another driver's marker: normal");
    const char* rt = text(&d, 1, &r);
    t = text(&other, 0, &m);
    p = decide(t, m, rt, r);
    CHECK(p.level == 1 && p.why == SAFE_START_KEPT && p.keep, "another driver's marker, this one's record: kept");

    p = decide("", 0, NULL, 0);
    CHECK(p.level == 1 && p.why == SAFE_START_CRASHED && p.lastLevel == 0 && p.keep, "an empty marker: crashed at 0");
    t = text(&d, 0, &m);
    p = decide(t, m / 2, NULL, 0);
    CHECK(p.level == 1 && p.why == SAFE_START_CRASHED, "half a marker: crashed at 0");
    rt = text(&d, 1, &r);
    p = decide("x", 1, rt, r);
    CHECK(p.level == 2 && p.why == SAFE_START_CRASHED && p.lastLevel == 1, "a damaged marker, a record at 1: 2");
    rt = text(&d, 2, &r);
    p = decide("x", 1, rt, r);
    CHECK(p.level == 2 && p.why == SAFE_START_BOTTOM && p.lastLevel == 2, "a damaged marker, a record at 2: 2 again");

    /* A start made at 0 (XG_VK_SAFE_START=0) that ended in setup, over a record at 2: 2. */
    t = text(&d, 0, &m);
    rt = text(&d, 2, &r);
    p = decide(t, m, rt, r);
    CHECK(p.level == 2 && p.why == SAFE_START_CRASHED && p.lastLevel == 0 && p.keep, "a marker at 0, a record at 2");
}

int main(void) {
    formatting();
    sameness();
    plans();
    processes();
    copies();
    if (failures) {
        fprintf(stderr, "safestarttest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("safestarttest: %d checks passed\n", checks);
    return 0;
}
