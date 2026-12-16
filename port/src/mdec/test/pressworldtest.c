/*
 * LIBPRESS's world of its own (libpress.c mdecWorldCreate/Swap/Destroy,
 * mdec.h "a world of its own"): a fresh world is LIBPRESS at power-on,
 * DecDCTReset leaves LIBETC alone inside it, the callbacks and the staged
 * pixels of each side stay with that side, and a world left with a grown
 * staging buffer is destroyed cleanly.
 *
 *   mdec_pressworldtest
 *
 * The platform layer is faked here: one virtual clock the test moves (hwNow),
 * and an event queue per world (hwScheduleAt, hwSafePoint, hwYield), as
 * system/world.h gives the extras' world its own queue. The bitstreams are
 * the test's own (flat blocks, psx-spx "MDEC Data Format"); the expected
 * pixels are what the same input decodes to without a world in between.
 */

#include "common.h"
#include "mdec/mdec.h"
#include "mdec/vlc.h"
#include "system/hw.h"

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

/* The save-state calls pressStateIo makes (never called here). */
typedef struct XgState XgState;
int xgStateLoading(const XgState* s) {
    (void)s;
    return 0;
}
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    (void)tag;
    (void)p;
    (void)n;
}
size_t xgStateLen(XgState* s, const char* tag, size_t n) {
    (void)s;
    (void)tag;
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

int main(void) {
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
