/* Analytical projections and metadata lifetime; no game data or GPU.
 * Then the address table beside a plain copy of its algorithm over a long
 * random sequence of calls, and the time a game-like load of it takes. */
#include "gte_pc.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void precisionStateLoaded(void);

static int checks;
static unsigned step; /* of the random sequence, 0 outside it */
#define CHECK_CONTEXT (step ? (void)fprintf(stderr, "step %u: ", step) : (void)0)
#include "../../test/check.h" /* no port/src on this test's include path */
static void setup(void) {
    GteState s = {0};
    gteLoad(&s);
    gteCtc2(0, 4096); gteCtc2(2, 4096); gteCtc2(4, 4096);
    gteCtc2(24, (160 << 16) + 32768); gteCtc2(25, (100 << 16) + 32768); gteCtc2(26, 256);
}
static void vertex(int reg, int x, int y, int z) {
    gteMtc2(reg, ((u32)y << 16) | ((u32)x & 0xffff));
    gteMtc2(reg + 1, z);
}

/* The reference: precision.c's table with its rules written out one by one,
 * and counts of what the sequence met. */
#define REF_SLOTS 65536u
#define REF_PROBES 32u
#define REF_MAX_AGE 2u
#define REF_STEP 0x2f51u
#define LONG_CHAIN 16u /* probes before the one that finds the address */
typedef struct {
    const void* addr;
    unsigned epoch;
    GtePrecise vertex;
} RefEntry;
static RefEntry ref[REF_SLOTS];
static unsigned refEpoch, refPending;
static int refOn;
static struct {
    unsigned hits, invalid, old, otherWord, fullLookups;           /* lookups */
    unsigned longChains, wraps, staleReused, stalePassed, dropped; /* records (wraps: all) */
    unsigned forgets, lateForgets, absentForgets, fullForgets;
    unsigned copies, selfCopies, lostCopies;
    unsigned heldFrames, offCalls, loads;
} met;

static unsigned refSlot(const void* addr, unsigned probe) {
    uintptr_t word = (uintptr_t)addr >> 2;
    unsigned at = ((unsigned)(word ^ (word >> 16)) & (REF_SLOTS - 1)) + probe * REF_STEP;
    met.wraps += at >= REF_SLOTS;
    return at % REF_SLOTS;
}

static void refRecord(const void* addr, const GtePrecise* vertex) {
    if (!refOn) { met.offCalls++; return; }
    int use = -1;
    for (unsigned i = 0; i < REF_PROBES; i++) {
        unsigned slot = refSlot(addr, i);
        if (ref[slot].addr == addr) { /* its own slot, even past a stale one */
            met.stalePassed += use >= 0;
            met.longChains += i >= LONG_CHAIN;
            use = (int)slot;
            break;
        }
        if (!ref[slot].addr) { /* the end of the chain: the first stale slot passed, else this one */
            if (use < 0) use = (int)slot;
            break;
        }
        if (use < 0 && refEpoch - ref[slot].epoch > REF_MAX_AGE) use = (int)slot;
    }
    if (use < 0) { met.dropped++; return; }
    met.staleReused += ref[use].addr && ref[use].addr != addr;
    ref[use] = (RefEntry){addr, refEpoch, *vertex};
}

static int refLookup(const void* addr, u32 word, GtePrecise* out) {
    if (!refOn) { met.offCalls++; return 0; }
    for (unsigned i = 0; i < REF_PROBES; i++) {
        const RefEntry* e = &ref[refSlot(addr, i)];
        if (!e->addr) return 0;
        if (e->addr != addr) continue;
        if (refEpoch - e->epoch > REF_MAX_AGE) { met.old++; return 0; }
        if (!e->vertex.valid) { met.invalid++; return 0; }
        if (e->vertex.word != word) { met.otherWord++; return 0; }
        met.hits++;
        *out = e->vertex;
        return 1;
    }
    met.fullLookups++;
    return 0;
}

/* Takes no slot for an address without one, and keeps the age of one that has. */
static void refForget(const void* addr) {
    if (!refOn) { met.offCalls++; return; }
    for (unsigned i = 0; i < REF_PROBES; i++) {
        RefEntry* e = &ref[refSlot(addr, i)];
        if (!e->addr) { met.absentForgets++; return; }
        if (e->addr != addr) continue;
        met.forgets++;
        met.lateForgets += e->epoch != refEpoch;
        e->vertex.valid = 0;
        return;
    }
    met.fullForgets++;
}

static void refCopy(const void* dst, const void* src, u32 word, int sameWord) {
    GtePrecise p;
    if (sameWord && refLookup(src, word, &p)) {
        met.copies++;
        met.selfCopies += dst == src;
        refRecord(dst, &p);
    } else {
        met.lostCopies++;
        refForget(dst);
    }
}

static void refClear(void) {
    memset(ref, 0, sizeof(ref));
    refEpoch = 1;
}

static void refNewFrame(void) {
    if (refPending) { met.heldFrames++; return; }
    if (++refEpoch == 0) refClear();
}

static unsigned randomWord(void) {
    static uint32_t x = 20011;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

/* Real memory in blocks of one word for each logical index, so that an address
 * can be picked by the index its probes start at, wherever the host loads us. */
#define BLOCKS 64u
#define BLOCK_BYTES (REF_SLOTS * 4u)
static u32 memory[(BLOCKS + 1) * REF_SLOTS];
static u32* wordAt(unsigned block, unsigned first) {
    uintptr_t start = ((uintptr_t)memory + BLOCK_BYTES - 1) / BLOCK_BYTES;
    unsigned skip = (unsigned)(start * BLOCK_BYTES - (uintptr_t)memory) / 4;
    unsigned high = (unsigned)(start + block);
    return &memory[skip + block * REF_SLOTS + ((first ^ high) & (REF_SLOTS - 1))];
}

static u32* recent[256];
static u32* randomAddress(void) {
    unsigned r = randomWord(), kind = r & 15, block = (r >> 4) % BLOCKS, n = r >> 16;
    if (kind < 6) /* more addresses than their windows hold: 2 runs of 40 starts, 64 at each */
        return wordAt(block, 1000 + 17 * (n & 1) + (n >> 1) % 40 * REF_STEP);
    if (kind < 10) /* long chains that fit: 8 starts, 24 at each */
        return wordAt(block % 24, 20000 + n % 8);
    return wordAt(block % 2, 30000 + n % 2048 * 7); /* mostly alone */
}
static u32* usedAddress(void) {
    unsigned r = randomWord();
    u32* a = r & 1 ? recent[(r >> 8) % 256] : NULL;
    return a ? a : randomAddress();
}

static int compareLookup(const void* addr, u32 word) {
    GtePrecise real, want;
    memset(&real, 0xa5, sizeof(real));
    memset(&want, 0xa5, sizeof(want));
    int found = gtePrecisionLookup(addr, word, &real);
    CHECK(found == refLookup(addr, word, &want));
    CHECK(memcmp(&real, &want, sizeof(real)) == 0); /* a failed one leaves it alone */
    return 0;
}

#define STEPS 3000000u
static int compareWithReference(void) {
    static const unsigned frameEvery[] = {60, 500, 4000, 30000}; /* steps, by the part of the sequence */
    gtePrecisionEnable(0);
    precisionStateLoaded();
    refClear();
    for (step = 1; step <= STEPS; step++) {
        if (randomWord() % frameEvery[(step >> 15) & 3] == 0) {
            gtePrecisionNewFrame(); refNewFrame();
            continue;
        }
        unsigned rare = randomWord() % 100000;
        if (rare < 40) {
            gtePrecisionBeginDraw();
            if (!refPending) refNewFrame();
            refPending++;
            continue;
        }
        if (rare < 130) {
            gtePrecisionEndDraw();
            if (refPending) refPending--;
            continue;
        }
        if (rare < 132) {
            precisionStateLoaded();
            refClear(); refPending = 0;
            met.loads++;
            continue;
        }
        if (rare < 150 || (!refOn && rare < 1000)) { /* off for a short while, now and then; else as it is */
            int on = rare < 134 ? 0 : rare >= 150 ? 1 : refOn;
            gtePrecisionEnable(on ? (int)(rare | 1) : 0);
            if (on != refOn) refClear();
            refOn = on;
            CHECK(gtePrecisionEnabled() == refOn);
            continue;
        }
        unsigned op = randomWord() % 100, r = randomWord();
        if (op < 35) {
            u32* a = randomAddress();
            if (r % 4 == 0) *a = r >> 8 & 3;
            GtePrecise v = {step, step * .5, step * .25, *a ^ (r % 32 == 1), r % 16 != 2,
                            {(s16)step, (s16)(step >> 3), (s16)r}, (u16)(r >> 16), {(s32)step, (s32)r}};
            const void* at = r % 256 == 3 ? NULL : a; /* no address: never found */
            gtePrecisionRecord((void*)at, &v); refRecord(at, &v);
            recent[step % 256] = a;
        } else if (op < 47) {
            const void* a = r % 256 == 3 ? NULL : usedAddress();
            gtePrecisionForget(a); refForget(a);
        } else if (op < 63) {
            u32 *src = usedAddress(), *dst = r % 16 == 0 ? src : usedAddress();
            if (op < 55) {
                refCopy(dst, src, *src, 1);
                gteCopySxy(dst, src);
            } else {
                if (r & 16) *dst = *src;
                refCopy(dst, src, *src, *dst == *src);
                gteCopyPrecision(dst, src);
            }
            if (compareLookup(dst, *dst)) return 1;
        } else {
            const u32* a = r % 256 == 3 ? NULL : usedAddress();
            if (compareLookup(a, (a ? *a : 0) ^ (r % 16 == 4))) return 1;
        }
    }
    step = 0;
    printf("lookups: %u hits, %u invalid, %u old, %u of another word, %u through a full window\n",
           met.hits, met.invalid, met.old, met.otherWord, met.fullLookups);
    printf("records: %u at the end of a long chain, %u in a stale slot, %u past one, %u dropped; %u probes wrapped\n",
           met.longChains, met.staleReused, met.stalePassed, met.dropped, met.wraps);
    printf("forgets: %u, %u of them in a later frame, %u without a slot, %u through a full window\n",
           met.forgets, met.lateForgets, met.absentForgets, met.fullForgets);
    printf("copies: %u, %u of them onto themselves, %u of nothing; %u frames held by a draw, %u calls while off, "
           "%u loads\n", met.copies, met.selfCopies, met.lostCopies, met.heldFrames, met.offCalls, met.loads);
    CHECK(met.hits && met.invalid && met.old && met.otherWord && met.fullLookups);
    CHECK(met.longChains && met.wraps && met.staleReused && met.stalePassed && met.dropped);
    CHECK(met.forgets && met.lateForgets && met.absentForgets && met.fullForgets);
    CHECK(met.copies && met.selfCopies && met.lostCopies);
    CHECK(met.heldFrames && met.offCalls && met.loads);
    return 0;
}

static int byTime(const void* a, const void* b) {
    double x = *(const double*)a, y = *(const double*)b;
    return (x > y) - (x < y);
}

/* What a frame asks of the table: 1500 shaded, textured quads stored (each
 * corner's position, its colour and every other time a local word), looked up
 * as they are drawn, and copied to other packets. Printed, never judged: the
 * host may be busy. */
static int timeTable(void) {
    enum { QUADS = 1500, WORDS = 13, CORNERS = 4, FRAMES = 40, PASSES = 25, STORES = 0, LOOKUPS, COPIES, TOTAL, PARTS };
    static u32 packets[2][QUADS][WORDS], copied[2][QUADS][WORDS];
    static double us[PARTS][PASSES];
    unsigned found = 0;
    u32 local[2];
    gtePrecisionEnable(0); gtePrecisionEnable(1);
    for (int pass = 0; pass < PASSES; pass++) {
        clock_t spent[TOTAL] = {0};
        for (int frame = 0; frame < FRAMES; frame++) {
            u32 (*packet)[WORDS] = packets[frame & 1], (*copy)[WORDS] = copied[frame & 1];
            GtePrecise v = {frame, pass, 1000, 0, 1, {1, 2, 3}, 4, {5, 6}};
            gtePrecisionNewFrame();
            clock_t start = clock();
            for (int q = 0; q < QUADS; q++) {
                for (int k = 0; k < CORNERS; k++) {
                    u32* xy = &packet[q][2 + 3 * k];
                    *xy = v.word = (u32)(q * CORNERS + k);
                    gtePrecisionRecord(xy, &v);
                    gtePrecisionForget(xy - 1);
                    if (k & 1) gtePrecisionForget(&local[k >> 1]);
                }
            }
            clock_t stored = clock();
            for (int i = 0; i < QUADS; i++) {
                int q = i * 611 % QUADS; /* drawn by depth, not as stored */
                for (int k = 0; k < CORNERS; k++) {
                    GtePrecise p;
                    const u32* xy = &packet[q][2 + 3 * k];
                    found += gtePrecisionLookup(xy, *xy, &p) && p.word == *xy;
                }
            }
            clock_t looked = clock();
            for (int q = 0; q < QUADS; q++)
                for (int k = 0; k < CORNERS; k++) gteCopySxy(&copy[q][2 + 3 * k], &packet[q][2 + 3 * k]);
            spent[COPIES] += clock() - looked;
            spent[LOOKUPS] += looked - stored;
            spent[STORES] += stored - start;
            GtePrecise p;
            CHECK(gtePrecisionLookup(&copy[QUADS - 1][2], packet[QUADS - 1][2], &p));
        }
        us[TOTAL][pass] = 0;
        for (int part = 0; part < TOTAL; part++) {
            us[part][pass] = (double)spent[part] * 1e6 / CLOCKS_PER_SEC / FRAMES;
            us[TOTAL][pass] += us[part][pass];
        }
    }
    CHECK(found == (unsigned)PASSES * FRAMES * QUADS * CORNERS);
    for (int part = 0; part < PARTS; part++) qsort(us[part], PASSES, sizeof(double), byTime);
    printf("precision table, us a frame: median %.1f (stores %.1f, lookups %.1f, copies %.1f), least %.1f "
           "(stores %.1f, lookups %.1f, copies %.1f)\n",
           us[TOTAL][PASSES / 2], us[STORES][PASSES / 2], us[LOOKUPS][PASSES / 2], us[COPIES][PASSES / 2],
           us[TOTAL][0], us[STORES][0], us[LOOKUPS][0], us[COPIES][0]);
    gtePrecisionEnable(0);
    return 0;
}

/* A local rotation and translation residual belongs to one mesh. The
 * GTE's integer screen words do not see it, nor do subsequent draws. */
static int objectProjection(void) {
    const double delta[3][4] = {{0, 0, .0005, .25}, {-.001, 0, 0, -.5}, {0, .0005, 0, .25}};
    const double base[3] = {.5, 0, 0};
    u32 before, word;
    GtePrecise p;
    vertex(0, -40, 20, 1000);
    gte_rtps(); gte_stsxy(&before);
    gtePrecisionObjectOffset(delta);
    gte_rtps(); gte_stsxy(&word);
    CHECK(word == before && gtePrecisionLookup(&word, word, &p));
    CHECK(fabs(p.z - 1000.26) < 1e-10);
    CHECK(fabs(p.x - (160.5 - 39.25 * 256 / p.z)) < 1e-10);
    CHECK(fabs(p.y - (100.5 + 19.54 * 256 / p.z)) < 1e-10);
    gtePrecisionViewOffset(base);
    gte_rtps(); gte_stsxy(&word);
    CHECK(word == before && gtePrecisionLookup(&word, word, &p));
    CHECK(fabs(p.x - (160.5 - 39.5 * .256)) < 1e-10 && p.z == 1000);
    gtePrecisionObjectOffset(delta);
    precisionStateLoaded();
    gte_rtps(); gte_stsxy(&word);
    CHECK(word == before && gtePrecisionLookup(&word, word, &p));
    CHECK(fabs(p.x - (160.5 - 40 * .256)) < 1e-10 && p.z == 1000);
    return 0;
}

int main(void) {
    setup(); gtePrecisionEnable(1);
    if (objectProjection()) return 1;
    u32 xy[4], copied, fake;
    GtePrecise p;
    vertex(0, 1, 2, 1000); gte_rtps(); gte_stsxy(&xy[0]);
    CHECK(gtePrecisionLookup(&xy[0], xy[0], &p));
    CHECK(fabs(p.x - 160.756) < 1e-10 && fabs(p.y - 101.012) < 1e-10 && p.z == 1000);
    CHECK((s16)xy[0] == 160 && (s16)(xy[0] >> 16) == 101);
    fake = xy[0]; CHECK(!gtePrecisionLookup(&fake, fake, &p)); /* no value-only fallback */
    gteCopySxy(&copied, &xy[0]); CHECK(gtePrecisionLookup(&copied, copied, &p));
    copied ^= 1; CHECK(!gtePrecisionLookup(&copied, copied, &p));
    gteCopyPrecision(&copied, &xy[0]); copied = xy[0];
    CHECK(!gtePrecisionLookup(&copied, copied, &p)); /* failed copy invalidates prior metadata */
    vertex(0, 2, 4, 1000); vertex(2, 4, 8, 1000); vertex(4, 8, 16, 1000);
    gte_rtpt(); gte_stsxy3(&xy[0], &xy[1], &xy[2]);
    for (int i = 0; i < 3; i++) {
        CHECK(gtePrecisionLookup(&xy[i], xy[i], &p));
        CHECK(fabs(p.x - (160.5 + (2 << i) * .256)) < 1e-10);
    }
    GteState saved; gteSave(&saved);
    vertex(0, 16, 32, 1000); gte_rtps(); gte_stsxy(&xy[3]);
    gteLoad(&saved); gte_stsxy(&xy[2]);
    CHECK(gtePrecisionLookup(&xy[2], xy[2], &p) && fabs(p.x - 162.548) < 1e-10);
    gteMtc2(15, xy[2]); gte_stsxy(&xy[2]);
    CHECK(!gtePrecisionLookup(&xy[2], xy[2], &p));
    gteSwc2(13, &xy[1]); CHECK(gtePrecisionLookup(&xy[1], xy[1], &p)); /* FIFO pushed */
    gteMtc2(13, xy[1]); gteSwc2(13, &xy[1]); CHECK(!gtePrecisionLookup(&xy[1], xy[1], &p));
    setup(); vertex(0, 1, 2, 100); gte_rtps(); gte_stsxy(&xy[0]);
    CHECK(!gtePrecisionLookup(&xy[0], xy[0], &p)); /* divide overflow */
    vertex(0, 30000, 0, 2000); gte_rtps(); gte_stsxy(&xy[0]);
    CHECK(!gtePrecisionLookup(&xy[0], xy[0], &p)); /* screen saturation */
    vertex(0, 1, 2, 1000); gte_rtps(); gte_stsxy(&xy[0]);
    gtePrecisionNewFrame(); gtePrecisionNewFrame(); CHECK(gtePrecisionLookup(&xy[0], xy[0], &p));
    gtePrecisionNewFrame(); CHECK(!gtePrecisionLookup(&xy[0], xy[0], &p));
    /* A pending field draw owns its packet across any number of refreshes.
     * Nested callers must not release the outer draw's ownership. */
    gtePrecisionBeginDraw();
    vertex(0, 1, 2, 1000); gte_rtps(); gte_stsxy(&xy[0]);
    gtePrecisionBeginDraw();
    for (int i = 0; i < 60; ++i) gtePrecisionNewFrame();
    CHECK(gtePrecisionLookup(&xy[0], xy[0], &p));
    gtePrecisionEndDraw();
    for (int i = 0; i < 60; ++i) gtePrecisionNewFrame();
    CHECK(gtePrecisionLookup(&xy[0], xy[0], &p));
    copied = xy[0] ^ 1;
    CHECK(!gtePrecisionLookup(&xy[0], copied, &p));
    fake = xy[0]; CHECK(!gtePrecisionLookup(&fake, fake, &p));
    gtePrecisionEndDraw();
    gtePrecisionNewFrame(); gtePrecisionNewFrame();
    CHECK(gtePrecisionLookup(&xy[0], xy[0], &p));
    gtePrecisionNewFrame(); CHECK(!gtePrecisionLookup(&xy[0], xy[0], &p));
    gte_stsxy(&xy[0]); gtePrecisionEnable(0); CHECK(!gtePrecisionLookup(&xy[0], xy[0], &p));
    /* Narrow well/fence faces: rounded NCLIP can collapse or reverse the
     * actual winding. Querying the fractional area leaves all registers exact. */
    setup(); gtePrecisionEnable(1);
    GteState narrow, integer, queried;
    gteSave(&narrow);
    const double faces[2][3][2] = {
        {{207.523,164.766}, {207.384,166.153}, {207.777,160.360}},
        {{224.745,193.671}, {215.278,172.711}, {224.234,192.775}}
    };
    double area;
    for (int f = 0; f < 2; f++) {
        for (int i = 0; i < 3; i++) {
            u32 word = (u32)(int)faces[f][i][0] | (u32)(int)faces[f][i][1] << 16;
            narrow.data[12+i] = word;
            narrow.precise[i] = (GtePrecise){faces[f][i][0], faces[f][i][1], 1000, word, 1};
        }
        gteLoad(&narrow); gte_nclip(); gteSave(&integer);
        CHECK((s32)gteMfc2(24) == (f == 0 ? 0 : 9));
        CHECK(gtePrecisionNclip(&area) && (f == 0 ? area > .25 : area < -2));
        gteSave(&queried);
        CHECK(memcmp(integer.data, queried.data, sizeof(integer.data)) == 0 &&
              memcmp(integer.ctrl, queried.ctrl, sizeof(integer.ctrl)) == 0);
    }
    gteMtc2(12, narrow.data[12]); CHECK(!gtePrecisionNclip(&area));
    gteLoad(&narrow); gtePrecisionEnable(0); CHECK(!gtePrecisionNclip(&area));
    /* Turning tracking on cannot change any integer register or flags. */
    for (int x = -200; x <= 200; x += 7) {
        GteState before, off, on;
        setup(); vertex(0, x, x / 2, 600 + x); gteSave(&before);
        gte_rtps(); gteSave(&off);
        gteLoad(&before); gtePrecisionEnable(1); gte_rtps(); gteSave(&on);
        CHECK(memcmp(off.data, on.data, sizeof(on.data)) == 0 && memcmp(off.ctrl, on.ctrl, sizeof(on.ctrl)) == 0);
        gtePrecisionEnable(0);
    }
    u32 colour = 0;
    gteLitRecord(&colour);
    CHECK(gteLitLookup(&colour) == 1);
    gteLitNewScene();
    CHECK(gteLitLookup(&colour) == 1);
    gteLitRecord(&colour);
    precisionStateLoaded();
    CHECK(gteLitLookup(&colour) == 1);
    gteLitNewScene();
    CHECK(gteLitLookup(&colour) == 1);
    gteLitNewScene();
    CHECK(gteLitLookup(&colour) == 0);
    gteLitRecord(&colour);
    CHECK(gteLitLookup(&colour) == 1);
    if (compareWithReference() || timeTable()) return 1;
    printf("GTE precision: %d checks passed\n", checks);
    return 0;
}
