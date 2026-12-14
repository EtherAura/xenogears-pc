/*
 * The XA decoder (port/src/cd/xa.c) on synthetic sectors, no disc: the fill of
 * the two sound groups a sector rebuilt from a cooked image lacks (disc.c marks
 * it with CD_XA_LOST_MARK), and a world's own decoder history (xaPartInit,
 * xaPartSwap). Run:
 *
 *   cmake --build <build> --target cd_xatest && <build>/cd_xatest
 *
 * The sectors follow psx-spx "CDROM XA Audio ADPCM Compression" and "CDROM XA
 * Subheader": a Form 2 sector's subheader at byte 16 (coding byte 19: bit 0
 * stereo, bit 2 18.9 kHz, bits 4-5 the sample size), then 18 sound groups of
 * 128 bytes, each 16 header bytes (the shift/filter byte of unit u at 4 + u)
 * and 28 data words (word j: sample j of every unit, unit u in the nibble
 * u & 1 of byte u >> 1). With filter 0 a sample is the nibble << 12 >> shift
 * exactly, so periodic nibbles give an exactly periodic signal; every sample
 * is a multiple of 256 (shift 4), so filters 1-3 are exact too (each product
 * a multiple of 64) for the first sample after it.
 */

#include "cd/cd_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#include "test/check.h"

/* ---- what xa.c calls ---- */

static int submitted, submittedFrames, submittedRate;

void spuCdSubmit(const int16_t* lr, int frames, int rate) {
    (void)lr;
    submitted++;
    submittedFrames = frames;
    submittedRate = rate;
}

void cdSwapBytes(void* a, void* b, size_t n) {
    unsigned char* x = a;
    unsigned char* y = b;
    for (size_t i = 0; i < n; i++) {
        unsigned char t = x[i];
        x[i] = y[i];
        y[i] = t;
    }
}

/* ---- synthetic sectors ---- */

enum {
    GROUPS = 18,
    LOST = 2,
    SHIFT = 4, /* a nibble n decodes to n * 256 under filter 0 */
    MONO_FRAMES = GROUPS * 8 * 28,
    STEREO_FRAMES = GROUPS * 4 * 28,
    MAX_PERIOD = 756,
};

/* One channel's nibbles: period entries of -8..7, repeated (NULL: silence). */
typedef struct {
    const int8_t* nibbles;
    int period;
} Wave;

static int8_t tables[3][MAX_PERIOD];

static void makeTables(void) {
    unsigned seed = 12345;
    for (int t = 0; t < 3; t++) {
        for (int i = 0; i < MAX_PERIOD; i++) {
            seed = seed * 1103515245u + 12345u;
            tables[t][i] = (int8_t)((int)((seed >> 16) & 15) - 8);
        }
    }
}

static int nibbleAt(const Wave* w, int frame) {
    return w->nibbles ? w->nibbles[frame % w->period] : 0;
}

/* The sample filter 0 makes of channel wave w at frame f. */
static int sampleAt(const Wave* w, int frame) {
    return nibbleAt(w, frame) * (1 << (12 - SHIFT));
}

/* A 4-bit sector: channel waves w[0] (and w[1] for stereo), every unit with
 * `filter`; groups 16 and 17 hold a constant nibble 7 instead when `junk`
 * (what the marked decode must not use), and the mark after the groups when
 * `mark`. */
static void buildSector(uint8_t* raw, int stereo, int rate18, const Wave* w, int filter, int junk, int mark) {
    memset(raw, 0, 2352);
    raw[0] = 0;
    memset(raw + 1, 0xFF, 10);
    raw[11] = 0;
    raw[15] = 2; /* mode 2 */
    uint8_t sub[4] = {1, 0, 0x64, (uint8_t)((stereo ? 1 : 0) | (rate18 ? 4 : 0))}; /* audio, Form 2, real time */
    memcpy(raw + 16, sub, 4);
    memcpy(raw + 20, sub, 4);
    for (int g = 0; g < GROUPS; g++) {
        uint8_t* group = raw + 24 + g * 128;
        uint8_t header = (uint8_t)((filter << 4) | SHIFT);
        memset(group, header, 16);
        for (int j = 0; j < 28; j++) {
            for (int u = 0; u < 8; u++) {
                int n;
                if (junk && g >= GROUPS - LOST) {
                    n = 7;
                } else if (stereo) {
                    n = nibbleAt(&w[u & 1], g * 112 + (u >> 1) * 28 + j);
                } else {
                    n = nibbleAt(&w[0], g * 224 + u * 28 + j);
                }
                group[16 + j * 4 + (u >> 1)] |= (uint8_t)((n & 15) << ((u & 1) * 4));
            }
        }
    }
    if (mark) {
        memcpy(raw + 24 + GROUPS * 128, CD_XA_LOST_MARK, sizeof CD_XA_LOST_MARK - 1);
    }
}

static uint8_t raw[2352];
static int16_t lr[MONO_FRAMES * 2], plain[MONO_FRAMES * 2];
static uint8_t* partBlob[2];

/* Enter (or leave: the same swap) a world's part of xa.c. */
static void swapPart(int i) {
    xaPartSwap(partBlob[i]);
}

/* The first sample filter 2 makes from history (h0 the last, h1 the one before) and a zero nibble: psx-spx
 * 115/64 and -52/64, exact for multiples of 64 under either arithmetic (spu.h SPU_MEASURED_ARITHMETIC). */
static int filter2First(int h0, int h1) {
    return h0 / 64 * 115 + h1 / 64 * -52;
}

/* Decode a silent stereo filter-2 sector and return its first frame: what the current history predicts. */
static void probe(int* left, int* right) {
    static const Wave silent[2] = {{NULL, 1}, {NULL, 1}};
    int rate;
    buildSector(raw, 1, 0, silent, 2, 0, 0);
    xaDecodeSector(raw, lr, &rate);
    *left = lr[0];
    *right = lr[1];
}

/* ---- the lost-group fill ---- */

static void testMono(int period) {
    const Wave w = {tables[0], period};
    const int have = (GROUPS - LOST) * 224;
    int rate = 0;

    /* Unmarked first, the same nibbles in every group: what the first 16 groups decode to. */
    buildSector(raw, 0, 1, &w, 0, 1, 0);
    int frames = xaDecodeSector(raw, plain, &rate);
    EXPECTF(frames == MONO_FRAMES, "unmarked mono %d frames", frames);

    buildSector(raw, 0, 1, &w, 0, 1, 1);
    rate = 0;
    frames = xaDecodeSector(raw, lr, &rate);
    EXPECTF(frames == MONO_FRAMES, "marked mono %d frames, not 18 groups' %d", frames, MONO_FRAMES);
    EXPECTF(rate == 18900, "rate %d", rate);
    int bad = 0;
    for (int f = 0; f < have; f++) {
        bad += lr[2 * f] != plain[2 * f] || lr[2 * f] != sampleAt(&w, f);
    }
    EXPECTF(bad == 0, "period %d: %d of the first 16 groups' frames differ from the unmarked decode", period, bad);
    bad = 0;
    for (int f = have; f < MONO_FRAMES; f++) {
        bad += lr[2 * f] != lr[2 * (f - period)] || lr[2 * f] != sampleAt(&w, f);
    }
    EXPECTF(bad == 0, "period %d: %d filled frames are not those one period back", period, bad);
    bad = 0;
    for (int f = 0; f < MONO_FRAMES; f++) {
        bad += lr[2 * f + 1] != lr[2 * f];
    }
    EXPECTF(bad == 0, "period %d: %d mono frames with right != left", period, bad);

    /* The test's own signal: the fill leaves a history that group 15's or the junk groups' would not. */
    int h0 = sampleAt(&w, MONO_FRAMES - 1), h1 = sampleAt(&w, MONO_FRAMES - 2);
    EXPECT(h0 != sampleAt(&w, have - 1) || h1 != sampleAt(&w, have - 2));
    EXPECT(h0 != 7 * 256 || h1 != 7 * 256);

    /* The next sector decodes from the filled samples. */
    int left, right;
    probe(&left, &right);
    /* (A mono sector has only the left channel's history: the right's is an earlier stereo sector's.) */
    (void)right;
    EXPECTF(left == filter2First(h0, h1), "period %d: next sector starts %d, not %d", period, left,
            filter2First(h0, h1));
}

static void testStereo(int periodL, int periodR) {
    const Wave w[2] = {{tables[1], periodL}, {tables[2], periodR}};
    const int have = (GROUPS - LOST) * 112;
    int rate = 0;

    buildSector(raw, 1, 0, w, 0, 1, 1);
    int frames = xaDecodeSector(raw, lr, &rate);
    EXPECTF(frames == STEREO_FRAMES, "marked stereo %d frames, not 18 groups' %d", frames, STEREO_FRAMES);
    EXPECTF(rate == 37800, "stereo rate %d", rate);
    for (int c = 0; c < 2; c++) {
        int bad = 0;
        for (int f = 0; f < have; f++) {
            bad += lr[2 * f + c] != sampleAt(&w[c], f);
        }
        EXPECTF(bad == 0, "channel %d: %d of the first 16 groups' frames wrong", c, bad);
        bad = 0;
        for (int f = have; f < STEREO_FRAMES; f++) {
            bad += lr[2 * f + c] != lr[2 * (f - w[c].period) + c] || lr[2 * f + c] != sampleAt(&w[c], f);
        }
        EXPECTF(bad == 0, "channel %d period %d: %d filled frames are not those one period back", c, w[c].period,
                bad);
    }
    int left, right;
    probe(&left, &right);
    int l = filter2First(sampleAt(&w[0], STEREO_FRAMES - 1), sampleAt(&w[0], STEREO_FRAMES - 2));
    int r = filter2First(sampleAt(&w[1], STEREO_FRAMES - 1), sampleAt(&w[1], STEREO_FRAMES - 2));
    EXPECTF(left == l && right == r, "next stereo sector starts %d,%d, not %d,%d", left, right, l, r);
}

static void testSilence(void) {
    static const Wave silent = {NULL, 1};
    int rate = 0;
    buildSector(raw, 0, 1, &silent, 0, 0, 1);
    int frames = xaDecodeSector(raw, lr, &rate);
    EXPECTF(frames == MONO_FRAMES, "silent marked %d frames", frames);
    int bad = 0;
    for (int i = 0; i < 2 * MONO_FRAMES; i++) {
        bad += lr[i] != 0;
    }
    EXPECTF(bad == 0, "%d nonzero samples in a silent filled sector", bad);
    int left, right;
    probe(&left, &right);
    (void)right; /* mono: the left channel's history alone */
    EXPECTF(left == 0, "after silence the history predicts %d", left);
}

/* xaSubmitSector hands the filled frames and the 18.9 kHz rate on to the SPU. */
static void testSubmit(void) {
    const Wave w = {tables[0], 100};
    buildSector(raw, 0, 1, &w, 0, 1, 1);
    submitted = 0;
    xaSubmitSector(raw);
    EXPECTF(submitted == 1 && submittedFrames == MONO_FRAMES && submittedRate == 18900,
            "submitted %d: %d frames at %d Hz", submitted, submittedFrames, submittedRate);
}

/* ---- a world's part: its own history ---- */

static void testParts(void) {
    const Wave a[2] = {{tables[0], 90}, {tables[1], 61}};
    const Wave b[2] = {{tables[2], 211}, {tables[0], 47}};
    int rate, left, right;

    size_t size = xaPartSize();
    for (int i = 0; i < 2; i++) {
        partBlob[i] = malloc(size);
        memset(partBlob[i], 0x5A, size);
        xaPartInit(partBlob[i]);
    }

    /* A fresh part starts with no history, whatever the controller's was. */
    const Wave c[2] = {{tables[1], 300}, {tables[2], 99}};
    buildSector(raw, 1, 0, c, 0, 0, 0);
    xaDecodeSector(raw, lr, &rate); /* the controller's own history: nonzero */
    swapPart(0);
    probe(&left, &right);
    EXPECTF(left == 0 && right == 0, "a new part predicts %d,%d", left, right);

    /* Each part ends on its own sector. */
    buildSector(raw, 1, 0, a, 0, 0, 0);
    xaDecodeSector(raw, lr, &rate);
    swapPart(0);
    swapPart(1);
    buildSector(raw, 1, 0, b, 0, 0, 0);
    xaDecodeSector(raw, lr, &rate);
    swapPart(1);

    int cl = filter2First(sampleAt(&c[0], STEREO_FRAMES - 1), sampleAt(&c[0], STEREO_FRAMES - 2));
    int cr = filter2First(sampleAt(&c[1], STEREO_FRAMES - 1), sampleAt(&c[1], STEREO_FRAMES - 2));
    int bl = filter2First(sampleAt(&b[0], STEREO_FRAMES - 1), sampleAt(&b[0], STEREO_FRAMES - 2));
    int br = filter2First(sampleAt(&b[1], STEREO_FRAMES - 1), sampleAt(&b[1], STEREO_FRAMES - 2));
    int al = filter2First(sampleAt(&a[0], STEREO_FRAMES - 1), sampleAt(&a[0], STEREO_FRAMES - 2));
    int ar = filter2First(sampleAt(&a[1], STEREO_FRAMES - 1), sampleAt(&a[1], STEREO_FRAMES - 2));
    EXPECT(al != bl && ar != br && al != cl && bl != cl); /* the test's own signals tell them apart */

    /* Leaving both parts gave the controller its own history back: c's, from before part 0 was entered. */
    probe(&left, &right);
    EXPECTF(left == cl && right == cr, "the controller predicts %d,%d, not %d,%d", left, right, cl, cr);
    buildSector(raw, 1, 0, c, 0, 0, 0);
    xaDecodeSector(raw, lr, &rate); /* and keeps c's for what follows */

    swapPart(0);
    probe(&left, &right);
    swapPart(0);
    EXPECTF(left == al && right == ar, "part 0 predicts %d,%d, not %d,%d", left, right, al, ar);

    /* Part 1 kept b's, untouched by part 0's probe. */
    swapPart(1);
    probe(&left, &right);
    swapPart(1);
    EXPECTF(left == bl && right == br, "part 1 predicts %d,%d, not %d,%d", left, right, bl, br);

    /* xaPartInit clears a used part's history. */
    xaPartInit(partBlob[1]);
    swapPart(1);
    probe(&left, &right);
    swapPart(1);
    EXPECTF(left == 0 && right == 0, "a reset part predicts %d,%d", left, right);

    for (int i = 0; i < 2; i++) {
        free(partBlob[i]);
    }
}

int main(void) {
    makeTables();
    static const int periods[] = {38, 100, 255, 500, 756};
    for (size_t i = 0; i < sizeof periods / sizeof periods[0]; i++) {
        testMono(periods[i]);
    }
    testStereo(77, 131);
    testStereo(756, 38);
    testSilence();
    testSubmit();
    testParts();
    printf("cd_xatest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
