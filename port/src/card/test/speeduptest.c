/* Real BIOS card operations on private images and a synthetic event clock.
 * Speedup must preserve pending events, results and bytes, not just return
 * sooner. Original card timing remains the unset/default path. */
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "card/card.h"
#include "system/system.h"
#include "system/settings.h"
#include "system/speedup.h"
#include "test/env.h"

void InitCARD(s32 padEnable);
void StartCARD(void);
void cardVBlank(void);
s32 _card_info(s32 chan);
s32 func_80040534(char* path, s32 mode);
s32 func_80040544(s32 fd, void* buf, s32 n);
s32 func_80040554(s32 fd, void* buf, s32 n);
s32 func_80040564(s32 fd);

static struct { double at; HwEvent fn; void* arg; } queue[32];
static int queued, yields, events, lastSpec, checks;
static uint32_t vblank;
static double now, nextVblank = 1.0 / 60.0;

void hwSafePoint(void) {}
static int missNext = 0; /* missedVblank: the replay's BIOS skipped this vblank */
int slowdownBiosMissed(void) { return missNext; }
double hwNow(void) { return now; }
double hwVSyncPeriod(void) { return 1.0 / 60.0; }
uint32_t hwVSyncCount(void) { return vblank; }
void hwScheduleAt(double at, HwEvent fn, void* arg) {
    if (queued == 32) exit(3);
    queue[queued].at = at; queue[queued].fn = fn; queue[queued++].arg = arg;
}
void hwEventHandler(HwEvent fn) { (void)fn; } /* (bu.c's HW_EVENT_HANDLER) */
void DeliverEvent(uint32_t ev, int32_t spec) { events++; lastSpec = spec; }

/* sectorPhase's probe of one native sector write: armed only there, it
 * watches the vblank that schedules the access and the first event after. */
#define PROBE_SECTOR 64
static struct {
    int armed, scheduled, fired, failed;
    double served, at;  /* the serving vblank's time; the event's */
    uint32_t count;     /* the serving vblank's count */
    uint8_t original[CARD_FRAME], pattern[CARD_FRAME];
} probe;
static int probeScheduled(void);
static int probeBefore(void);
static int probeAfter(void);

void hwYield(void) {
    if (++yields > 10000) exit(3);
    double at = nextVblank;
    for (int i = 0; i < queued; i++) if (queue[i].at < at) at = queue[i].at;
    now = at;
    if (now >= nextVblank - 1e-12) {
        int before = queued;
        vblank++; nextVblank += hwVSyncPeriod(); cardVBlank();
        if (probe.armed && !probe.scheduled && queued > before && probeScheduled()) probe.failed = 1;
    }
    for (;;) {
        int first = -1;
        for (int i = 0; i < queued; i++)
            if (queue[i].at <= now + 1e-12 && (first < 0 || queue[i].at < queue[first].at)) first = i;
        if (first < 0) break;
        HwEvent fn = queue[first].fn; void* arg = queue[first].arg;
        memmove(queue + first, queue + first + 1, (size_t)(--queued - first) * sizeof(queue[0]));
        if (probe.armed && probe.scheduled && !probe.fired) {
            /* The checks fail through probe.failed; the event still runs, so
             * the write finishes and the step reports instead of hanging. */
            probe.fired = 1;
            if (probeBefore()) probe.failed = 1;
            fn(arg);
            if (probeAfter()) probe.failed = 1;
        } else fn(arg);
    }
}

#include "test/check.h"

static uint8_t* probeBytes(void) { return cards[0].data + PROBE_SECTOR * CARD_FRAME; }
/* At the vblank that served the write: one event, PHASE_SECTOR after it,
 * and nothing written yet. */
static int probeScheduled(void) {
    probe.scheduled = 1; probe.served = now; probe.count = vblank;
    CHECK(queued == 1);
    probe.at = queue[0].at;
    CHECK(fabs(probe.at - (probe.served + 0.415 * hwVSyncPeriod())) < 1e-9);
    CHECK(!memcmp(probeBytes(), probe.original, CARD_FRAME) && cards[0].dirty == 0);
    return 0;
}
/* At that event, before it runs: on time, in the same frame, still unwritten. */
static int probeBefore(void) {
    CHECK(now == probe.at);
    CHECK(fabs(now - (probe.served + 0.415 * hwVSyncPeriod())) < 1e-9);
    CHECK(vblank == probe.count);
    CHECK(!memcmp(probeBytes(), probe.original, CARD_FRAME) && cards[0].dirty == 0);
    return 0;
}
/* And after it: the sector holds the new bytes, not yet on disk. */
static int probeAfter(void) {
    CHECK(!memcmp(probeBytes(), probe.pattern, CARD_FRAME) && cards[0].dirty == 1);
    return 0;
}

static int finishInfo(int previous) {
    for (int i = 0; i < 20 && events == previous; i++) hwYield();
    CHECK(events == previous + 1 && lastSpec == EV_SPEC_IOE);
    CHECK(!cardBusy(0));
    return 0;
}
static int pending(void) {
    /* Enabling while queued must not strand an existing native request. */
    int previous = events; double began = now;
    CHECK(_card_info(0) == 1 && cardBusy(0) && events == previous);
    speedupSetEnabled(1); CHECK(speedupEnabled());
    CHECK(!finishInfo(previous) && now > began);
    began = now; previous = events;
    CHECK(_card_info(0) == 1 && events == previous + 1 && now == began && !cardBusy(0));

    /* Do the same after the slot has been served and its timed completion
     * event is in flight. A new request still waits behind that one. */
    speedupSetEnabled(0); previous = events;
    CHECK(_card_info(0) == 1);
    while (!queued) hwYield();
    CHECK(cardBusy(0) && events == previous);
    speedupSetEnabled(1); began = now;
    CHECK(!finishInfo(previous) && now > began);
    previous = events; began = now;
    CHECK(_card_info(0) == 1 && events == previous + 1 && now == began);

    /* Turning it off affects subsequent requests immediately. */
    speedupSetEnabled(0); previous = events; began = now;
    CHECK(_card_info(0) == 1 && events == previous);
    CHECK(!finishInfo(previous) && now > began);

    /* A missing card still reports TIMEOUT, without a fake successful read. */
    cards[0].present = 0; speedupSetEnabled(1); previous = events;
    CHECK(_card_info(0) == 1 && events == previous + 1 && lastSpec == EV_SPEC_TIMEOUT);
    CHECK(!cardBusy(0)); cards[0].present = 1;
    return 0;
}
static int io(const char* directory) {
    static uint8_t native[CARD_SIZE];
    uint8_t written[512], read[512];
    for (int i = 0; i < 512; i++) written[i] = (uint8_t)(i * 17 + i / 7);
    for (int fast = 0; fast < 2; fast++) {
        Card* c = &cards[0]; cardFormatImage(c->data); c->flagNew = c->dirty = 0;
        snprintf(c->path, sizeof(c->path), "%s/%s.mcd", directory, fast ? "fast" : "native");
        int changed[CARD_BLOCKS];
        CHECK(cardCreateFile(c->data, "TEST", 1, changed) == 1);
        CHECK(cardSaveImage(c->path, c->data));
        speedupSetEnabled(fast); double began = now;
        int fd = func_80040534("bu00:TEST", 0); CHECK(fd >= 2);
        CHECK(func_80040554(fd, written, sizeof(written)) == sizeof(written));
        CHECK(func_80040564(fd) == fd);
        fd = func_80040534("bu00:TEST", 0); CHECK(fd >= 2);
        CHECK(func_80040544(fd, read, sizeof(read)) == sizeof(read));
        CHECK(func_80040564(fd) == fd && !memcmp(read, written, sizeof(read)));
        CHECK(!cardBusy(0) && !c->dirty);
        static uint8_t disk[CARD_SIZE]; CHECK(cardLoadFile(c->path, disk, sizeof(disk)));
        CHECK(!memcmp(disk, c->data, CARD_SIZE));
        if (!fast) { CHECK(now - began > 8 * hwVSyncPeriod()); memcpy(native, c->data, CARD_SIZE); }
        else { CHECK(now == began); CHECK(!memcmp(native, c->data, CARD_SIZE)); }
    }
    return 0;
}
static double absDiff(double a, double b) { return a > b ? a - b : b - a; }
/* With Speedup off, pin the native driver's vblank boundaries: _card_info
 * completes PHASE_INFO after the vblank that serves slot 1 (StartCARD gives
 * slot 2 the first turn); a missing card's TIMEOUT is scheduled PHASE_TIMEOUT
 * after the vblank that follows the unanswered one, and that vblank keeps the
 * turn, so the next request again waits for slot 2's turn first. */
static int nativeTiming(void) {
    speedupSetEnabled(0); CHECK(!speedupEnabled());
    cards[0].present = 1; cards[0].flagNew = 0;
    CHECK(queued == 0 && !cardBusy(0));
    StartCARD();
    int e0 = events;
    CHECK(_card_info(0) == 1 && cardBusy(0) && events == e0 && queued == 0);
    hwYield();                                          /* slot 2: idle */
    CHECK(queued == 0 && events == e0);
    hwYield();                                          /* slot 1 at vblank time t2 */
    double t2 = now, at = t2 + 0.024 * hwVSyncPeriod();
    CHECK(queued == 1 && absDiff(queue[0].at, at) < 1e-9 && events == e0);
    hwYield();                                          /* its completion */
    CHECK(absDiff(now, at) < 1e-9);
    CHECK(events == e0 + 1 && lastSpec == EV_SPEC_IOE && !cardBusy(0) && queued == 0);
    hwYield(); hwYield();                               /* no duplicate event */
    CHECK(events == e0 + 1 && queued == 0);

    /* A missing card: slot 2, then slot 1 unanswered, then the TIMEOUT. */
    cards[0].present = 0;
    StartCARD();
    e0 = events;
    CHECK(_card_info(0) == 1);
    hwYield(); hwYield();
    CHECK(queued == 0 && events == e0 && cardBusy(0));
    hwYield();                                          /* the vblank after, t3 */
    double t3 = now;
    CHECK(queued == 1 && absDiff(queue[0].at, t3 + 0.007 * hwVSyncPeriod()) < 1e-9);
    CHECK(events == e0);
    hwYield();
    CHECK(events == e0 + 1 && lastSpec == EV_SPEC_TIMEOUT && !cardBusy(0));

    /* The timeout's vblank kept the turn: slot 2 is still served first. */
    cards[0].present = 1;
    e0 = events;
    CHECK(_card_info(0) == 1);
    hwYield();                                          /* slot 2 */
    CHECK(queued == 0 && events == e0);
    hwYield();                                          /* slot 1 */
    CHECK(queued == 1 && events == e0);
    hwYield();
    CHECK(events == e0 + 1 && lastSpec == EV_SPEC_IOE && !cardBusy(0) && queued == 0);
    return 0;
}
/* A slowdown replay's missed vblank (slowdown.c: the BIOS pad/card handler
 * skipped it) must neither serve a slot nor pass the turn on. StartCARD sets
 * the turn to slot 2, so a kept turn serves slot 2 (idle) and then slot 1;
 * a consumed turn would serve slot 1 one vblank early. */
static int missedVblank(void) {
    speedupSetEnabled(0); CHECK(!speedupEnabled());
    cards[0].present = 1; cards[0].flagNew = 0;
    StartCARD();
    CHECK(queued == 0 && !cardBusy(0));
    int e0 = events;
    CHECK(_card_info(0) == 1 && queued == 0 && events == e0);

    missNext = 1; hwYield(); missNext = 0;               /* missed: slot 2's turn kept */
    CHECK(queued == 0 && events == e0 && cardBusy(0));
    hwYield();                                          /* slot 2: nothing queued there */
    CHECK(queued == 0 && events == e0);
    hwYield();                                          /* slot 1 at vblank time t */
    double t = now;
    CHECK(queued == 1 && fabs(queue[0].at - (t + 0.024 * hwVSyncPeriod())) < 1e-9 && events == e0);
    hwYield();                                          /* its completion */
    CHECK(events == e0 + 1 && lastSpec == EV_SPEC_IOE && !cardBusy(0));
    return 0;
}
/* With Speedup off, one native sector write completes PHASE_SECTOR after the
 * vblank that serves it: not at once, not at that vblank, not at the info
 * phase, not a frame late; and the card image is untouched until then. */
static int sectorPhase(const char* directory) {
    Card* c = &cards[0];
    c->present = 1; c->flagNew = 0; cardFormatImage(c->data);
    snprintf(c->path, sizeof(c->path), "%s/phase.mcd", directory);
    int changed[CARD_BLOCKS];
    CHECK(cardCreateFile(c->data, "TEST", 1, changed) == 1);
    CHECK(cardSaveImage(c->path, c->data));
    c->dirty = 0;
    speedupSetEnabled(0); CHECK(!speedupEnabled());
    int fd = func_80040534("bu00:TEST", 0); CHECK(fd >= 2);
    CHECK(queued == 0); /* (cardBusy holds while the file is open) */

    memset(&probe, 0, sizeof(probe));
    memcpy(probe.original, probeBytes(), CARD_FRAME);
    for (int i = 0; i < CARD_FRAME; i++) probe.pattern[i] = (uint8_t)(0xA5 ^ (i * 29 + 3));
    CHECK(memcmp(probe.pattern, probe.original, CARD_FRAME) != 0);
    uint8_t buf[CARD_FRAME]; memcpy(buf, probe.pattern, sizeof(buf));
    probe.armed = 1;
    s32 wrote = func_80040554(fd, buf, sizeof(buf));
    probe.armed = 0;
    CHECK(wrote == (s32)sizeof(buf));
    CHECK(probe.scheduled && probe.fired && !probe.failed);
    memset(&probe, 0, sizeof(probe));

    CHECK(func_80040564(fd) == fd && !cardBusy(0));
    static uint8_t disk[CARD_SIZE]; CHECK(cardLoadFile(c->path, disk, sizeof(disk)));
    CHECK(!memcmp(disk, c->data, CARD_SIZE));
    return 0;
}

static int savedSpeedupComment(const char* path) {
    static const char expected[] =
        "# 1 enables instant card access, 8x ordinary disc loads, battle/field pacing "
        "catch-up, and Smooth motion in fields and on the world map (+1 frame of latency). "
        "Gameplay and streaming clocks never change. "
        "0 (default) keeps original waits, frame cadence and latency.\n";
    FILE* file = fopen(path, "rb");
    CHECK(file != NULL);
    char line[512];
    int previousMatches = 0;
    int found = 0;
    while (fgets(line, sizeof(line), file)) {
        if (!strcmp(line, "speedup=1\n")) {
            found = 1;
            break;
        }
        previousMatches = !strcmp(line, expected);
    }
    fclose(file);
    CHECK(found);
    CHECK(previousMatches);
    return 0;
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    char path[1200]; snprintf(path, sizeof(path), "%s/settings.ini", argv[1]);
    testSetEnv("XG_SETTINGS", path); testSetEnv("XG_CARD_FAST", "0");
    testSetEnv("XG_CARD1", "none"); testSetEnv("XG_CARD2", "none");
    if (!strcmp(argv[2], "write")) {
        CHECK(!speedupEnabled());
        InitCARD(0); StartCARD();
        for (int i = 0; i < 2; i++) {
            cards[i].present = 1; cards[i].flagNew = 0; cardFormatImage(cards[i].data);
        }
        CHECK(!pending()); CHECK(!io(argv[1])); CHECK(!nativeTiming()); CHECK(!missedVblank());
        CHECK(!sectorPhase(argv[1]));
        speedupSetEnabled(1); CHECK(speedupEnabled());
        CHECK(!savedSpeedupComment(path));
    } else if (!strcmp(argv[2], "read")) {
        CHECK(speedupEnabled()); speedupSetEnabled(0); CHECK(!speedupEnabled());
    } else if (!strcmp(argv[2], "off")) CHECK(!speedupEnabled());
    else return 2;
    CHECK(settingsOverride("speedup") == NULL);
    CHECK(settingsSave());
    printf("Speedup card %s: %d checks passed\n", argv[2], checks);
    return 0;
}
