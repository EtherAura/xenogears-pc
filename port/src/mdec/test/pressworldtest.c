/*
 * LIBPRESS's world of its own (libpress.c mdecWorldCreate/Swap/Destroy,
 * mdec.h "a world of its own"): a fresh world is LIBPRESS at power-on,
 * DecDCTReset leaves LIBETC alone inside it, the callbacks and the staged
 * pixels of each side stay with that side, and a world left with a grown
 * staging buffer is destroyed cleanly. Saves made with DMA1 running, its
 * interrupt waiting or part of a macroblock left over replay in fresh worlds.
 *
 *   mdec_pressworldtest
 *
 * The platform layer is faked here: one virtual clock the test moves (hwNow),
 * and an event queue per world (hwScheduleAt, hwSafePoint, hwYield), as
 * system/world.h gives the extras' world its own queue. The bitstreams are
 * the test's own (psx-spx "MDEC Data Format"). The expected pixels come
 * from decoding the same input without interruption.
 */

#include "common.h"
#include "mdec/mdec.h"
#include "mdec/vlc.h"
#include "system/hw.h"
#include "system/savestate.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
static int failures;

#include "test/check.h"

/* LIBPRESS (libpress.c): the game's LIBPRESS header has these. */
typedef struct {
    u8 iq_y[64];
    u8 iq_c[64];
    s16 dct[64];
} DECDCTENV;
void DecDCTReset(s32 mode);
DECDCTENV* DecDCTGetEnv(DECDCTENV* env);
DECDCTENV* DecDCTPutEnv(DECDCTENV* env);
void DecDCTin(u32* buf, s32 mode);
void DecDCTout(void* buf, s32 size);
s32 DecDCTinSync(s32 mode);
s32 DecDCToutSync(s32 mode);
void* DecDCTinCallback(void (*func)(void));
void* DecDCToutCallback(void (*func)());

/* ---- the platform calls libpress.c makes, faked ---- */

/* LIBETC's ResetCallback: counted, nothing else. */
static int resetCalls;
void ResetCallback(void) {
    resetCalls++;
}

/* The virtual clock, in seconds; only the test and hwYield move it. */
static double now;
double hwNow(void) {
    return now;
}

/* Events queue per world: 0 the game's, 1 the extras' world (set by the test
 * when it swaps the world in, as world.h switches queues on entering). */
static int curWorld;
#define MAX_EVENTS 256
static struct {
    double at;
    HwEvent fn;
    void* arg;
    int world;
    unsigned seq;
    int live;
} events[MAX_EVENTS];
static unsigned nextSeq;
static int queueOverflow;

void hwScheduleAt(double at, HwEvent fn, void* arg) {
    for (int i = 0; i < MAX_EVENTS; i++) {
        if (!events[i].live) {
            events[i].at = at;
            events[i].fn = fn;
            events[i].arg = arg;
            events[i].world = curWorld;
            events[i].seq = nextSeq++;
            events[i].live = 1;
            return;
        }
    }
    queueOverflow = 1;
}

void hwEventHandler(HwEvent fn) {
    (void)fn;
}

/* The current world's earliest event (ties in queued order), or -1. */
static int earliest(void) {
    int best = -1;
    for (int i = 0; i < MAX_EVENTS; i++) {
        if (!events[i].live || events[i].world != curWorld) {
            continue;
        }
        if (best < 0 || events[i].at < events[best].at ||
            (events[i].at == events[best].at && events[i].seq < events[best].seq)) {
            best = i;
        }
    }
    return best;
}

static int delivering;
void hwSafePoint(void) {
    if (delivering) {
        return; /* re-entrant calls deliver nothing (hw.h) */
    }
    delivering = 1;
    for (;;) {
        int i = earliest();
        if (i < 0 || events[i].at > now) {
            break;
        }
        events[i].live = 0;
        events[i].fn(events[i].arg);
    }
    delivering = 0;
}

/* A busy wait: the clock runs to the current world's next event. */
void hwYield(void) {
    int i = earliest();
    if (i >= 0 && events[i].at > now) {
        now = events[i].at;
    } else if (i < 0) {
        now += 1e-3; /* nothing queued: the SDK's timeout comes */
    }
    hwSafePoint();
}

static int pending(int world) {
    int n = 0;
    for (int i = 0; i < MAX_EVENTS; i++) {
        n += events[i].live && events[i].world == world;
    }
    return n;
}

/* The save-state calls pressStateIo and mdecStateIo make. Keep the tag
 * (including its terminator), size and bytes of each chunk in order. */
struct XgState {
    int loading;
    size_t pos, used;
    u8 bytes[32 * 1024];
};

int xgStateLoading(const XgState* s) {
    return s->loading;
}

static u8* stateSpace(XgState* s, const char* tag, size_t n) {
    size_t limit = s->loading ? s->used : sizeof(s->bytes);
    if (s->pos > limit || n > limit - s->pos) {
        EXPECTF(0, "state overrun at %s (%zu bytes)", tag, n);
        exit(EXIT_FAILURE);
    }
    u8* p = s->bytes + s->pos;
    s->pos += n;
    return p;
}

void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    size_t len = strlen(tag) + 1;
    u8* name = stateSpace(s, tag, len);
    u8* size = stateSpace(s, tag, sizeof(n));
    u8* data = stateSpace(s, tag, n);
    if (s->loading) {
        if (memcmp(name, tag, len) || memcmp(size, &n, sizeof(n))) {
            EXPECTF(0, "expected state chunk %s (%zu bytes)", tag, n);
            exit(EXIT_FAILURE);
        }
        if (n) {
            memcpy(p, data, n);
        }
    } else {
        memcpy(name, tag, len);
        memcpy(size, &n, sizeof(n));
        if (n) {
            memcpy(data, p, n);
        }
        s->used = s->pos;
    }
}

size_t xgStateLen(XgState* s, const char* tag, size_t n) {
    xgStateIo(s, tag, &n, sizeof(n));
    return n;
}

/* ---- callbacks ---- */

static int gameInCalls, gameOutCalls, worldInCalls, worldOutCalls;
static void gameIn(void) {
    gameInCalls++;
}
static void gameOut(void) {
    gameOutCalls++;
}
static void worldIn(void) {
    worldInCalls++;
}
static void worldOut(void) {
    worldOutCalls++;
}

/* ---- input ---- */

/* A decode command (DecDCTvlc's header: 15bpp, which DecDCTin(.., 1) turns
 * into 24bpp) for `mbs` colour macroblocks of flat blocks (q_scale, DC, then
 * the FE00h end code), padded with FE00h to 32 words. */
static void makeInput(u32 in[1 + 32], int mbs, int dcBase) {
    u16 halves[64];
    int n = 0;
    for (int m = 0; m < mbs; m++) {
        for (int b = 0; b < 6; b++) {
            int dc = (dcBase + 37 * m + 11 * b) % 200 - 100;
            halves[n++] = (u16)(1 << 10 | (dc & 0x3FF));
            halves[n++] = 0xFE00;
        }
    }
    while (n < 64) {
        halves[n++] = 0xFE00;
    }
    in[0] = 0x38000000u | 32;
    memcpy(&in[1], halves, sizeof(halves));
}

#define GAME_BYTES 768   /* one 24bpp macroblock */
#define WORLD_BYTES 1536 /* two: the world's stage grows past the game's */

static u8 ref[GAME_BYTES];
static u8 worldRef[WORLD_BYTES];

/* What `mbs` macroblocks decode to on the current side, run to the end. */
static void decodeNow(int mbs, int dcBase, u8* out, int bytes) {
    u32 in[1 + 32];
    makeInput(in, mbs, dcBase);
    DecDCTin(in, 1);
    DecDCTout(out, bytes / 4);
    DecDCToutSync(0);
    DecDCTinSync(0);
}

/* Run the clock past every interrupt queued so far on the current side. */
static void flush(void) {
    now += 1.0;
    hwSafePoint();
}

/* ---- two movie slices chained by the OUT callback ---- */

#define SLICE_BYTES (14 * GAME_BYTES)

/* The first slice takes 169 halfwords. The high half of its last word
 * already holds the next slice's first DC. */
static void makeSliceInput(u32 in[1 + 192]) {
    u16 halves[2 * 192];
    int n = 0;
    for (int m = 1; m <= 28; m++) {
        for (int b = 0; b < 6; b++) {
            halves[n++] = 1 << 10; /* q_scale 1, DC 0 */
            if (m == 14 && b == 5) {
                halves[n++] = 1; /* run 0, level 1 */
            }
            halves[n++] = 0xFE00;
        }
    }
    while (n < 2 * 192) {
        halves[n++] = 0xFE00;
    }
    in[0] = 0x30000000u | 192; /* 24bpp */
    memcpy(in + 1, halves, sizeof(halves));
}

static double dmaStart;
static struct {
    u8 dst[2][SLICE_BYTES];
    int inCalls, outCalls;
} slices;

static void expectCycles(const char* event, double expected) {
    double cycles = (hwNow() - dmaStart) * HW_CPU_HZ;
    EXPECTF(fabs(cycles - expected) < 0.01, "%s at %.3f cycles, expected %.3f", event, cycles, expected);
}

static void sliceIn(void) {
    EXPECT(slices.outCalls == 1);
    slices.inCalls++;
    expectCycles("IN", 95016 + 4.0 / 3);
}

static void sliceOut(void) {
    if (++slices.outCalls == 1) {
        EXPECT(slices.inCalls == 0);
        expectCycles("first OUT", 47508 + 4.0 / 3);
        DecDCTout(slices.dst[1], SLICE_BYTES / 4);
    } else {
        EXPECT(slices.inCalls == 1);
        expectCycles("second OUT", 95016 + 4.0 / 3);
    }
}

static void testSliceTiming(void) {
    u32 in[1 + 192];
    u8 expected[2 * SLICE_BYTES];
    u8 untouched[SLICE_BYTES];

    /* Keep the large staging buffer and callbacks out of the swap tests. */
    MdecWorld* w = mdecWorldCreate();
    EXPECT(w != NULL);
    if (w == NULL) {
        return;
    }
    mdecWorldSwap(w);
    curWorld = 1;
    DecDCTReset(0);
    while (pending(1)) {
        hwYield();
    }

    /* Decode directly with the uploaded tables before starting either DMA. */
    makeSliceInput(in);
    mdecCommand(in[0]);
    mdecFeed(in + 1, 192);
    for (int m = 0; m < 28; m++) {
        EXPECT(mdecDecode(expected + m * GAME_BYTES) == GAME_BYTES);
    }
    mdecSkipPadding();
    EXPECT(!mdecBusy());

    memset(untouched, 0x55, sizeof(untouched));
    memset(slices.dst, 0x55, sizeof(slices.dst));
    DecDCTinCallback(sliceIn);
    DecDCToutCallback(sliceOut);
    dmaStart = hwNow();
    DecDCTin(in, 1);
    DecDCTout(slices.dst[0], SLICE_BYTES / 4);

    for (int i = 0; i < 2; i++) {
        double end = (i == 0 ? 43008 : 90516) + 4.0 / 3;
        now = dmaStart + (end - 0.01) / HW_CPU_HZ;
        hwSafePoint();
        EXPECT(memcmp(slices.dst[i], untouched, SLICE_BYTES) == 0);
        hwYield(); /* DMA1 completion */
        expectCycles(i == 0 ? "first DMA1" : "second DMA1", end);
        EXPECT(memcmp(slices.dst[i], expected + i * SLICE_BYTES, SLICE_BYTES) == 0);
        EXPECT(slices.inCalls == 0 && slices.outCalls == i);
        hwYield(); /* callbacks */
        EXPECT(slices.outCalls == i + 1);
    }
    EXPECT(slices.inCalls == 1 && slices.outCalls == 2);
    EXPECT(pending(1) == 0);
    mdecWorldSwap(w);
    curWorld = 0;
    mdecWorldDestroy(w);
    EXPECT(pending(0) == 0);
}

/* ---- save and replay three DMA1 transfers chained by OUT ---- */

/* The first takes two macroblocks, leaving 640 bytes. The second takes
 * just 128 of those. The last needs the other 512 and one more macroblock. */
static const struct {
    int words, end, irq;
} transfers[] = {
    {224, 6144, 10644},
    {32, 10676, 15176},
    {320, 18248, 22748},
};

/* Caller memory stays in place across loads. Leave room past every DMA,
 * even if the displaced transfer's full length were used by mistake. */
typedef u8 ReplayBuffer[WORLD_BYTES + 16];
static ReplayBuffer replayRef[3];
static struct {
    u32 in[1 + 32];
    ReplayBuffer dst[3];
    int inCalls, outCalls;
} replay;

static void replayIn(void) {
    EXPECT(replay.inCalls == 0 && replay.outCalls == 2);
    expectCycles("IN", 22748);
    replay.inCalls++;
}

static void replayOut(void) {
    int i = replay.outCalls++;
    EXPECT(i < 3);
    if (i >= 3) {
        return;
    }
    EXPECT(replay.inCalls == (i == 2)); /* the last interrupt calls IN first */
    expectCycles("OUT", transfers[i].irq);
    if (i < 2) {
        DecDCTout(replay.dst[i + 1], transfers[i + 1].words);
    }
}

static void displacedCallback(void) {
    EXPECTF(0, "callback from the displaced decode");
}

static void replayIo(XgState* s) {
    /* Restore the caller (including the next OUT's place in the chain),
     * clock and sequenced interrupts before the parts that refer to them. */
    XG_STATE_VAR(s, replay);
    XG_STATE_VAR(s, now);
    XG_STATE_VAR(s, events);
    XG_STATE_VAR(s, nextSeq);
    pressStateIo(s);
    mdecStateIo(s);
}

static void saveAt(XgState* s, int cycle) {
    double at = dmaStart + cycle / HW_CPU_HZ;
    int i;
    /* OUT starts the next DMA at the interrupt, even between saves. */
    while ((i = earliest()) >= 0 && events[i].at <= at) {
        hwYield();
    }
    now = at;
    replayIo(s);
}

static MdecWorld* startReplayWorld(void) {
    MdecWorld* w = mdecWorldCreate();
    EXPECT(w != NULL);
    if (w != NULL) {
        mdecWorldSwap(w);
        curWorld = 1;
        DecDCTReset(0);
        while (pending(1)) {
            hwYield();
        }
    }
    return w;
}

static void endReplayWorld(MdecWorld* w) {
    EXPECT(pending(1) == 0);
    mdecWorldSwap(w);
    curWorld = 0;
    mdecWorldDestroy(w);
    EXPECT(pending(0) == 0);
}

static int filledWith(const u8* p, size_t n, u8 value) {
    for (size_t i = 0; i < n; i++) {
        if (p[i] != value) {
            return 0;
        }
    }
    return 1;
}

static void replayFrom(XgState* s, int cycle, int stageBytes) {
    MdecWorld* w = startReplayWorld();
    if (w == NULL) {
        return;
    }

    /* Change generation and both callbacks. The fresh world's first DMA1
     * sets its stage capacity and is still running when the load replaces it. */
    u32 other[1 + 32];
    ReplayBuffer displaced;
    memset(&replay, 0, sizeof(replay));
    memset(displaced, 0x33, sizeof(displaced));
    DecDCTReset(1);
    DecDCTinCallback(displacedCallback);
    DecDCToutCallback(displacedCallback);
    makeInput(other, 3, 91);
    DecDCTin(other, 1);
    DecDCTout(displaced, stageBytes / 4);
    EXPECT(pending(1) == 2);

    s->loading = 1;
    s->pos = 0;
    replayIo(s);
    EXPECT(s->pos == s->used);
    expectCycles("load", cycle);
    EXPECT(mdecFedLeft() == 20); /* two macroblocks of six words read */
    EXPECT(replay.inCalls == 0 && replay.outCalls == (cycle >= transfers[0].irq));
    EXPECT(filledWith(displaced, sizeof(displaced), 0x33));

    for (int i = 0; i < 3; i++) {
        if (cycle < transfers[i].end) {
            EXPECT(pending(1) == 2);
            now = dmaStart + (transfers[i].end - 0.01) / HW_CPU_HZ;
            hwSafePoint();
            EXPECT(filledWith(replay.dst[i], sizeof(replay.dst[i]), 0x55));
            hwYield();
            expectCycles("DMA1", transfers[i].end);
        }
        /* Include the guard bytes and transfers already landed at the save. */
        EXPECTF(memcmp(replay.dst[i], replayRef[i], sizeof(replay.dst[i])) == 0,
                "DMA1 %d after load at %d over %d bytes", i + 1, cycle, stageBytes);
        if (cycle < transfers[i].irq) {
            EXPECT(pending(1) == 1);
            EXPECT(replay.inCalls == 0 && replay.outCalls == i);
            hwYield();
            EXPECT(replay.inCalls == (i == 2) && replay.outCalls == i + 1);
        }
    }
    EXPECT(mdecFedLeft() == 0 && !mdecBusy());
    EXPECT(memcmp(replay.dst, replayRef, sizeof(replay.dst)) == 0);
    EXPECT(filledWith(displaced, sizeof(displaced), 0x33));
    endReplayWorld(w);
}

static void testStateReplay(void) {
    XgState running = {0}, delayed = {0}, spill = {0};
    MdecWorld* w = startReplayWorld();
    if (w == NULL) {
        return;
    }

    /* Take all three saves on one uninterrupted run. */
    makeInput(replay.in, 3, 5);
    memset(replay.dst, 0x55, sizeof(replay.dst));
    DecDCTinCallback(replayIn);
    DecDCToutCallback(replayOut);
    dmaStart = hwNow();
    DecDCTin(replay.in, 1);
    DecDCTout(replay.dst[0], transfers[0].words);
    saveAt(&running, 3000);
    saveAt(&delayed, 7000);
    saveAt(&spill, 11000);
    while (pending(1)) {
        hwYield();
    }
    EXPECT(replay.inCalls == 1 && replay.outCalls == 3);
    for (int i = 0; i < 3; i++) {
        int bytes = 4 * transfers[i].words;
        EXPECT(!filledWith(replay.dst[i], bytes, 0x55));
        EXPECT(filledWith(replay.dst[i] + bytes, sizeof(replay.dst[i]) - bytes, 0x55));
    }
    memcpy(replayRef, replay.dst, sizeof(replayRef));
    endReplayWorld(w);

    /* The saved 896 bytes must fit after growing a one-macroblock stage
     * and when reusing a two-macroblock one. */
    replayFrom(&running, 3000, GAME_BYTES);
    replayFrom(&running, 3000, WORLD_BYTES);
    replayFrom(&delayed, 7000, GAME_BYTES);
    replayFrom(&spill, 11000, GAME_BYTES);
}

int main(void) {
    testSliceTiming();
    testStateReplay();

    /* Outside a world DecDCTReset(0) resets LIBETC (libpress.c:390-391), and
     * mode 1 does not (it only stops the MDEC). */
    DecDCTReset(0);
    EXPECT(resetCalls == 1);
    DecDCTReset(1);
    EXPECT(resetCalls == 1);
    DecDCTReset(0);
    EXPECT(resetCalls == 2);
    DecDCTinSync(0);

    /* The expected pixels, decoded with no world in between. */
    memset(ref, 0xAA, sizeof(ref));
    decodeNow(1, 5, ref, GAME_BYTES);
    {
        int nonzero = 0;
        for (int i = 0; i < GAME_BYTES; i++) {
            nonzero |= ref[i] != 0xAA;
        }
        EXPECT(nonzero); /* the decode delivered */
    }
    flush();
    EXPECT(pending(0) == 0);

    EXPECT(DecDCTinCallback(gameIn) == NULL);
    EXPECT(DecDCToutCallback(gameOut) == NULL);

    MdecWorld* w = mdecWorldCreate();
    EXPECT(w != NULL);
    if (w == NULL) {
        printf("mdec_pressworldtest: %d checks, %d failures\n", checks, failures);
        return 1;
    }

    /* Fresh: no callbacks (libpress.c:561-563 leave them zero), nothing
     * running, and DecDCTReset(0) leaves LIBETC alone (libpress.c:390). */
    mdecWorldSwap(w);
    curWorld = 1;
    EXPECT(DecDCTinSync(1) == 0);
    EXPECT(DecDCTinCallback(worldIn) == NULL);
    EXPECT(DecDCToutCallback(worldOut) == NULL);
    DecDCTReset(0);
    EXPECT(resetCalls == 2);
    EXPECT(DecDCTinSync(0) == 0);
    mdecWorldSwap(w);
    curWorld = 0;

    /* Back: the game's own callbacks are the ones set, not the world's. */
    EXPECT(DecDCTinCallback(gameIn) == gameIn);
    EXPECT(DecDCToutCallback(gameOut) == gameOut);
    /* And a second swap gives the world's back. */
    mdecWorldSwap(w);
    curWorld = 1;
    EXPECT(DecDCTinCallback(worldIn) == worldIn);
    EXPECT(DecDCToutCallback(worldOut) == worldOut);
    mdecWorldSwap(w);
    curWorld = 0;

    /* The world's own pixels for two macroblocks, the first the game's. */
    mdecWorldSwap(w);
    curWorld = 1;
    memset(worldRef, 0xAA, sizeof(worldRef));
    decodeNow(2, 5, worldRef, WORLD_BYTES);
    EXPECT(memcmp(worldRef, ref, GAME_BYTES) == 0);
    EXPECT(gameInCalls == 0 && gameOutCalls == 0);
    flush();
    EXPECT(pending(1) == 0);
    EXPECT(worldOutCalls == 1);
    EXPECT(gameInCalls == 0 && gameOutCalls == 0);
    mdecWorldSwap(w);
    curWorld = 0;
    worldInCalls = worldOutCalls = 0;

    /* The game's staging buffer across a swap pair: the game starts a decode
     * whose pixels wait in its stage (their DMA1 ends later), the world
     * decodes its own (growing its stage, libpress.c:213-219), and back on
     * the game's side the game's DMA1 delivers its own pixels. */
    u8 gameBuf[GAME_BYTES];
    u32 gameInput[1 + 32];
    memset(gameBuf, 0x55, sizeof(gameBuf));
    makeInput(gameInput, 1, 5);
    DecDCTin(gameInput, 1);
    DecDCTout(gameBuf, GAME_BYTES / 4);
    EXPECT(DecDCTinSync(1) == 1); /* still running: its DMA ends later */
    EXPECT(pending(0) > 0);

    mdecWorldSwap(w);
    curWorld = 1;
    EXPECT(DecDCTinSync(1) == 0); /* the world's MDEC is idle */
    u8 worldBuf[WORLD_BYTES];
    memset(worldBuf, 0x33, sizeof(worldBuf));
    decodeNow(2, 91, worldBuf, WORLD_BYTES);
    EXPECT(memcmp(worldBuf, worldRef, GAME_BYTES) != 0); /* other pixels */
    /* The world's interrupts called the world's callbacks only. */
    flush();
    EXPECT(worldOutCalls == 1);
    EXPECT(worldInCalls == 1);
    EXPECT(gameOutCalls == 0 && gameInCalls == 0);
    {
        int untouched = 1;
        for (int i = 0; i < GAME_BYTES; i++) {
            untouched &= gameBuf[i] == 0x55;
        }
        EXPECT(untouched); /* the game's DMA1 did not land inside the world */
    }
    /* Leave the world with a decode staged but not delivered. */
    u32 leftInput[1 + 32];
    static u8 leftBuf[WORLD_BYTES];
    makeInput(leftInput, 2, 17);
    DecDCTin(leftInput, 1);
    DecDCTout(leftBuf, WORLD_BYTES / 4);
    mdecWorldSwap(w);
    curWorld = 0;

    /* The game's DMA1 lands with the game's own pixels, and its callbacks. */
    EXPECT(DecDCToutSync(0) == 0);
    EXPECT(memcmp(gameBuf, ref, GAME_BYTES) == 0);
    EXPECT(DecDCTinSync(0) == 0);
    flush();
    EXPECT(gameOutCalls == 1);
    EXPECT(gameInCalls == 1);
    EXPECT(worldOutCalls == 1 && worldInCalls == 1);

    /* The game's decoder tables are its own: a quant table put on the game's
     * side is not the world's, and is there again after the swap pair. */
    DECDCTENV env, got;
    DecDCTGetEnv(&env);
    u8 fresh1 = env.iq_y[1];
    env.iq_y[1] = (u8)(fresh1 ^ 0x5A);
    DecDCTPutEnv(&env);
    DecDCTinSync(0);
    mdecWorldSwap(w);
    curWorld = 1;
    DecDCTGetEnv(&got);
    EXPECT(got.iq_y[1] == fresh1);
    mdecWorldSwap(w);
    curWorld = 0;
    DecDCTGetEnv(&got);
    EXPECT(got.iq_y[1] == (u8)(fresh1 ^ 0x5A));

    /* A world left with a grown stage and a transfer in flight is freed
     * (libpress.c:571): run under the build's checks, nothing is reported. */
    mdecWorldDestroy(w);
    mdecWorldDestroy(NULL);
    EXPECT(!queueOverflow);

    printf("mdec_pressworldtest: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
