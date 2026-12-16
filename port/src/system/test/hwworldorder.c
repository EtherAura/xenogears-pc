/*
 * The order and guards of a world for the interrupt side and the SPU
 * (port/src/system/world.c), no SPU, no clock: each file's part is a stub that
 * logs its calls in order, with the world current at the time. Checks that
 * creating powers the SPU on strictly between the swap in and the swap out,
 * with the new world current; that entering and leaving exchange the SPU's
 * state and register block (a pattern written in the world is the world's
 * again after leaving and entering, and the game's bytes are as they were);
 * that entering while inside, leaving without entering and leaving another
 * world do nothing; that destroying the entered world swaps back before the
 * hw part is freed; that the sink, the SPU switch and the time are forwarded
 * only inside; and that a world created inside another is returned without
 * the SPU's power-on, the outer world still current. Allocation failures and
 * the parts' blobs are system_hwworldparts'. Run:
 *
 *   cmake --build <build> --target system_hwworldorder && <build>/system_hwworldorder
 */

#include "spu/spu_internal.h"
#include "system/system.h"
#include "system/hw.h"
#include "system/world.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#include "test/check.h"

/* The SPU's state and register block world.c swaps (spu core, spu.c). */
SpuState spu;
SpuRegs portSpuRegisters;

enum { HW, API, LIBSPU, CDIN, PARTS };

/* ---- the call log ---- */

enum Kind { INIT, SWAP, POWER_ON, HW_FREE, SET_SINK, SET_RUN };

typedef struct {
    enum Kind kind;
    int part;         /* INIT, SWAP */
    void* blob;       /* INIT, SWAP, HW_FREE */
    HwWorld* current; /* hwWorldCurrent() at the call */
    int on;           /* SET_RUN */
    HwWorldSink sink; /* SET_SINK */
    void* user;       /* SET_SINK */
} Event;

#define LOG_MAX 64
static Event events[LOG_MAX];
static int nEvents;

static Event* logEvent(enum Kind kind, int part, void* blob) {
    static Event spill;
    Event* e = nEvents < LOG_MAX ? &events[nEvents] : &spill;
    nEvents++;
    memset(e, 0, sizeof *e);
    e->kind = kind;
    e->part = part;
    e->blob = blob;
    e->current = hwWorldCurrent();
    return e;
}

static void clearLog(void) {
    nEvents = 0;
}

static int countKind(enum Kind kind) {
    int n = 0;
    for (int i = 0; i < nEvents && i < LOG_MAX; i++) {
        n += events[i].kind == kind;
    }
    return n;
}

/* ---- the SPU's bytes ---- */

/* What spuWorldPowerOn writes into the world's SPU, to tell it from the game's. */
enum { GAME_SEED = 0x11, POWER_SEED = 0x5a, WORLD_SEED = 0xc3 };

static void fill(void* p, size_t n, unsigned seed) {
    unsigned char* b = p;
    for (size_t i = 0; i < n; i++) {
        b[i] = (unsigned char)(i * 31u + seed);
    }
}

static int holds(const void* p, size_t n, unsigned seed) {
    const unsigned char* b = p;
    for (size_t i = 0; i < n; i++) {
        if (b[i] != (unsigned char)(i * 31u + seed)) {
            return 0;
        }
    }
    return 1;
}

static void fillSpu(unsigned seed) {
    fill(&spu, sizeof spu, seed);
    fill(&portSpuRegisters, sizeof portSpuRegisters, seed + 1);
}

static int spuHolds(unsigned seed) {
    return holds(&spu, sizeof spu, seed) && holds(&portSpuRegisters, sizeof portSpuRegisters, seed + 1);
}

/* ---- the parts, logged ---- */

size_t hwWorldPartSize(void) {
    return 16;
}

void hwWorldPartInit(void* blob) {
    logEvent(INIT, HW, blob);
}

void hwWorldPartFree(void* blob) {
    logEvent(HW_FREE, HW, blob);
}

void hwWorldPartSwap(void* blob) {
    logEvent(SWAP, HW, blob);
}

size_t apiWorldPartSize(void) {
    return 24;
}

void apiWorldPartInit(void* blob) {
    logEvent(INIT, API, blob);
}

void apiWorldPartSwap(void* blob) {
    logEvent(SWAP, API, blob);
}

size_t spuWorldPartSize(void) {
    return 32;
}

void spuWorldPartInit(void* blob) {
    logEvent(INIT, LIBSPU, blob);
}

void spuWorldPartSwap(void* blob) {
    logEvent(SWAP, LIBSPU, blob);
}

size_t spuCdStateSize(void) {
    return 40;
}

void spuCdStateSwap(void* other) {
    logEvent(SWAP, CDIN, other);
}

/* Powers the SPU on: the world's SPU (the one in place) takes POWER_SEED. */
void spuWorldPowerOn(void) {
    logEvent(POWER_ON, -1, NULL);
    fillSpu(POWER_SEED);
}

void spuWorldSetSink(void (*fn)(void* user, const int16_t* frames, uint32_t count), void* user) {
    Event* e = logEvent(SET_SINK, -1, NULL);
    e->sink = fn;
    e->user = user;
}

void spuWorldSetRun(int on) {
    Event* e = logEvent(SET_RUN, -1, NULL);
    e->on = on;
}

#define WORLD_NOW 2.5

double hwNow(void) {
    return WORLD_NOW;
}

static void sink(void* user, const int16_t* frames, uint32_t count) {
    (void)user;
    (void)frames;
    (void)count;
}

/* The four parts' swaps from events[from], in world.c's order, each with the
 * blob the part was inited with (cdin: the blob `cdin`). */
static int swapsAre(int from, void* const blob[PARTS]) {
    for (int part = HW; part < PARTS; part++) {
        const Event* e = &events[from + part];
        if (from + part >= nEvents || e->kind != SWAP || e->part != part || e->blob != blob[part]) {
            return 0;
        }
    }
    return 1;
}

/* Creates a world from an empty log; its parts' blobs in blob[] (cdin's from
 * the first swap). */
static HwWorld* create(void* blob[PARTS]) {
    clearLog();
    HwWorld* w = hwWorldCreate();
    memset(blob, 0, sizeof(void*) * PARTS);
    for (int i = 0; i < nEvents && i < LOG_MAX; i++) {
        if (events[i].kind == INIT || (events[i].kind == SWAP && blob[events[i].part] == NULL)) {
            blob[events[i].part] = events[i].blob;
        }
    }
    return w;
}

/* ---- cases ---- */

/* Creating: the three inits, the four swaps in, the power-on with the world
 * current, the four swaps out, nothing else; outside after, the game's SPU
 * untouched. */
static int testCreateOrder(void) {
    void* blob[PARTS];
    fillSpu(GAME_SEED);
    HwWorld* w = create(blob);
    CHECK(w != NULL);
    EXPECT(hwWorldCurrent() == NULL);
    EXPECTF(nEvents == 3 + 4 + 1 + 4, "%d calls", nEvents);
    CHECK(nEvents == 12);
    for (int part = HW; part <= LIBSPU; part++) {
        EXPECTF(events[part].kind == INIT && events[part].part == part, "call %d", part);
        EXPECTF(events[part].current == NULL, "init %d inside a world", part);
    }
    EXPECT(blob[CDIN] != NULL);
    EXPECT(swapsAre(3, blob));
    EXPECT(events[7].kind == POWER_ON);
    EXPECT(events[7].current == w);
    EXPECT(swapsAre(8, blob));
    EXPECT(countKind(POWER_ON) == 1);
    EXPECT(spuHolds(GAME_SEED));

    clearLog();
    hwWorldDestroy(w);
    EXPECT(countKind(SWAP) == 0);
    return 0;
}

/* Enter and leave exchange the SPU's bytes: the world's are the power-on's
 * when first entered, a pattern written inside is there again after leaving
 * and entering, and the game's are back after each leave. Each enter and
 * leave swaps every part once with its own blob. */
static int testExchange(void) {
    void* blob[PARTS];
    fillSpu(GAME_SEED);
    HwWorld* w = create(blob);
    CHECK(w != NULL);
    EXPECT(spuHolds(GAME_SEED));

    clearLog();
    hwWorldEnter(w);
    EXPECT(hwWorldCurrent() == w);
    EXPECT(nEvents == 4 && swapsAre(0, blob));
    EXPECT(spuHolds(POWER_SEED));
    fillSpu(WORLD_SEED);

    clearLog();
    hwWorldLeave(w);
    EXPECT(hwWorldCurrent() == NULL);
    EXPECT(nEvents == 4 && swapsAre(0, blob));
    EXPECT(spuHolds(GAME_SEED));

    clearLog();
    hwWorldEnter(w);
    EXPECT(nEvents == 4 && swapsAre(0, blob));
    EXPECT(spuHolds(WORLD_SEED));
    hwWorldLeave(w);
    EXPECT(spuHolds(GAME_SEED));

    hwWorldDestroy(w);
    EXPECT(spuHolds(GAME_SEED));
    return 0;
}

/* Entering while inside (another world or the same), leaving a world that is
 * not the current one, and leaving with none entered: no calls, the current
 * world and the SPU's bytes as they were. */
static int testGuards(void) {
    void* blob1[PARTS];
    void* blob2[PARTS];
    fillSpu(GAME_SEED);
    HwWorld* w1 = create(blob1);
    HwWorld* w2 = create(blob2);
    CHECK(w1 != NULL && w2 != NULL);

    /* Outside: leaving either does nothing. */
    clearLog();
    hwWorldLeave(w1);
    hwWorldLeave(w2);
    EXPECTF(nEvents == 0, "leave without enter: %d calls", nEvents);
    EXPECT(hwWorldCurrent() == NULL);
    EXPECT(spuHolds(GAME_SEED));

    hwWorldEnter(w1);
    CHECK(hwWorldCurrent() == w1);
    EXPECT(spuHolds(POWER_SEED));
    fillSpu(WORLD_SEED);

    clearLog();
    hwWorldEnter(w2);
    EXPECTF(nEvents == 0, "enter another while inside: %d calls", nEvents);
    EXPECT(hwWorldCurrent() == w1);
    hwWorldEnter(w1);
    EXPECTF(nEvents == 0, "enter the same while inside: %d calls", nEvents);
    EXPECT(hwWorldCurrent() == w1);
    hwWorldLeave(w2);
    EXPECTF(nEvents == 0, "leave another: %d calls", nEvents);
    EXPECT(hwWorldCurrent() == w1);
    EXPECT(spuHolds(WORLD_SEED));

    clearLog();
    hwWorldLeave(w1);
    EXPECT(nEvents == 4 && swapsAre(0, blob1));
    EXPECT(hwWorldCurrent() == NULL);
    EXPECT(spuHolds(GAME_SEED));

    /* Left once: a second leave does nothing. */
    clearLog();
    hwWorldLeave(w1);
    EXPECTF(nEvents == 0, "second leave: %d calls", nEvents);
    EXPECT(hwWorldCurrent() == NULL);

    hwWorldDestroy(w2);
    hwWorldDestroy(w1);
    return 0;
}

/* Destroying the entered world: its four parts swapped back first, then the
 * hw part freed (outside by then); the game's SPU back, no world current. */
static int testDestroyEntered(void) {
    void* blob[PARTS];
    fillSpu(GAME_SEED);
    HwWorld* w = create(blob);
    CHECK(w != NULL);
    hwWorldEnter(w);
    CHECK(hwWorldCurrent() == w);

    clearLog();
    hwWorldDestroy(w);
    EXPECTF(nEvents == 5, "%d calls", nEvents);
    EXPECT(swapsAre(0, blob));
    EXPECT(events[4].kind == HW_FREE && events[4].blob == blob[HW]);
    EXPECT(events[4].current == NULL);
    EXPECT(hwWorldCurrent() == NULL);
    EXPECT(spuHolds(GAME_SEED));

    /* Destroying a world not entered: the hw part freed, no swaps. */
    w = create(blob);
    CHECK(w != NULL);
    clearLog();
    hwWorldDestroy(w);
    EXPECT(nEvents == 1 && events[0].kind == HW_FREE && events[0].blob == blob[HW]);
    return 0;
}

/* The sink, the SPU switch and the time: nothing forwarded and time 0
 * outside; forwarded with their arguments, and the world's time, inside. */
static int testForwarding(void) {
    void* blob[PARTS];
    int user;
    HwWorld* w = create(blob);
    CHECK(w != NULL);

    clearLog();
    hwWorldSetSink(sink, &user);
    hwWorldSetSpu(1);
    EXPECTF(nEvents == 0, "outside: %d calls", nEvents);
    EXPECT(hwWorldTime() == 0);

    hwWorldEnter(w);
    clearLog();
    hwWorldSetSink(sink, &user);
    hwWorldSetSpu(0);
    hwWorldSetSpu(1);
    hwWorldSetSink(NULL, NULL);
    EXPECTF(nEvents == 4, "inside: %d calls", nEvents);
    CHECK(nEvents == 4);
    EXPECT(events[0].kind == SET_SINK && events[0].sink == sink && events[0].user == &user);
    EXPECT(events[1].kind == SET_RUN && events[1].on == 0);
    EXPECT(events[2].kind == SET_RUN && events[2].on == 1);
    EXPECT(events[3].kind == SET_SINK && events[3].sink == NULL && events[3].user == NULL);
    EXPECT(hwWorldTime() == WORLD_NOW);
    hwWorldLeave(w);

    /* Outside again: nothing forwarded. */
    clearLog();
    hwWorldSetSink(sink, &user);
    hwWorldSetSpu(1);
    EXPECTF(nEvents == 0, "after leave: %d calls", nEvents);
    EXPECT(hwWorldTime() == 0);

    hwWorldDestroy(w);
    return 0;
}

/* A world created while another is entered: returned, its parts inited, but
 * no power-on and no swaps; the outer world still current, its SPU bytes
 * untouched. Destroying it there frees its hw part, swaps nothing. */
static int testCreateInside(void) {
    void* outerBlob[PARTS];
    void* innerBlob[PARTS];
    fillSpu(GAME_SEED);
    HwWorld* outer = create(outerBlob);
    CHECK(outer != NULL);
    hwWorldEnter(outer);
    CHECK(hwWorldCurrent() == outer);
    fillSpu(WORLD_SEED);

    HwWorld* inner = create(innerBlob);
    CHECK(inner != NULL);
    EXPECT(inner != outer);
    EXPECTF(nEvents == 3, "%d calls", nEvents);
    EXPECT(countKind(INIT) == 3);
    EXPECT(countKind(POWER_ON) == 0);
    EXPECT(countKind(SWAP) == 0);
    EXPECT(hwWorldCurrent() == outer);
    EXPECT(spuHolds(WORLD_SEED));

    clearLog();
    hwWorldDestroy(inner);
    EXPECT(nEvents == 1 && events[0].kind == HW_FREE && events[0].blob == innerBlob[HW]);
    EXPECT(hwWorldCurrent() == outer);
    EXPECT(spuHolds(WORLD_SEED));

    hwWorldLeave(outer);
    EXPECT(spuHolds(GAME_SEED));
    hwWorldDestroy(outer);
    return 0;
}

int main(void) {
    int status = testCreateOrder();
    status |= testExchange();
    status |= testGuards();
    status |= testDestroyEntered();
    status |= testForwarding();
    status |= testCreateInside();
    printf("system_hwworldorder: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
