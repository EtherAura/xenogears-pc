/*
 * The MDEC decoder (port/src/mdec/mdec.c) against measured outputs, and the
 * bitstream decoder (vlc.c) on BS frames the test writes from psx-spx.
 *
 *   mdectest                                   synthetic cases
 *   mdectest US1.cue US2.cue JP1.cue JP2.cue   and eight retail movie frames
 *
 * Unless a comment says psx-spx, the expected values were measured with the
 * Beetle PSX libretro core as a black box: a test program fed it these very
 * inputs (work/clean-room/measure/mdec, cases.py suites "explicit", "unit"
 * and "retail") and its DMA1 output was read back from RAM. The retail
 * frames come from the player's discs (bin/, never committed); without them
 * that part is skipped.
 */

#include "common.h"
#include "mdec/mdec.h"
#include "mdec/vlc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
static int failures;

#include "test/check.h"

/* psx-spx "MDEC Commands" set_scale_table: the standard matrix. */
static const uint16_t stdScale[64] = {
    0x5A82, 0x5A82, 0x5A82, 0x5A82, 0x5A82, 0x5A82, 0x5A82, 0x5A82,
    0x7D8A, 0x6A6D, 0x471C, 0x18F8, 0xE707, 0xB8E3, 0x9592, 0x8275,
    0x7641, 0x30FB, 0xCF04, 0x89BE, 0x89BE, 0xCF04, 0x30FB, 0x7641,
    0x6A6D, 0xE707, 0x8275, 0xB8E3, 0x471C, 0x7D8A, 0x18F8, 0x9592,
    0x5A82, 0xA57D, 0xA57D, 0x5A82, 0x5A82, 0xA57D, 0xA57D, 0x5A82,
    0x471C, 0x8275, 0x18F8, 0x6A6D, 0x9592, 0xE707, 0x7D8A, 0xB8E3,
    0x30FB, 0x89BE, 0x7641, 0xCF04, 0xCF04, 0x7641, 0x89BE, 0x30FB,
    0x18F8, 0xB8E3, 0x6A6D, 0x8275, 0x7D8A, 0x9592, 0x471C, 0xE707,
};

/* LIBPRESS's quant table (both halves of its MDEC(2) upload, libpress.c). */
static const uint8_t libpressIq[64] = {
    2,  16, 16, 19, 16, 19, 22, 22, 22, 22, 22, 22, 26, 24, 26, 27,
    27, 27, 26, 26, 26, 26, 27, 27, 27, 29, 29, 29, 34, 34, 34, 29,
    29, 29, 27, 27, 29, 29, 32, 32, 34, 34, 37, 38, 37, 35, 35, 34,
    35, 38, 38, 40, 40, 40, 48, 48, 46, 46, 56, 56, 58, 69, 69, 83,
};

/* psx-spx zigzag[]: run-length index of each position (row-major). */
static const uint8_t zigzag[64] = {
    0,  1,  5,  6,  14, 15, 27, 28, 2,  4,  7,  13, 16, 26, 29, 42,
    3,  8,  12, 17, 25, 30, 41, 43, 9,  11, 18, 24, 31, 40, 44, 53,
    10, 19, 23, 32, 39, 45, 52, 54, 20, 22, 33, 38, 46, 51, 55, 60,
    21, 34, 37, 47, 50, 56, 59, 61, 35, 36, 48, 49, 57, 58, 62, 63,
};

/* ---- building input ---- */

static uint16_t halves[1 << 18];
static int nHalves;

static void put(uint16_t h) {
    halves[nHalves++] = h;
}

/* A block: q_scale, DC and terms at run-length indices (ascending, k >= 1),
 * then the FE00h end code (psx-spx "MDEC Data Format"). */
static void block(int q, int dc, const int* terms, int n) {
    int k = 0;
    put((uint16_t)(q << 10 | (dc & 0x3FF)));
    for (int i = 0; i < n; i++) {
        put((uint16_t)((terms[2 * i] - k - 1) << 10 | (terms[2 * i + 1] & 0x3FF)));
        k = terms[2 * i];
    }
    put(0xFE00);
}

static void flatBlock(int q, int dc) {
    block(q, dc, NULL, 0);
}

/* One term at a natural position (row * 8 + column). */
static void natBlock(int q, int dc, int pos, int value, int pos2, int value2) {
    int t[4];
    int n = 0;
    int k1 = pos < 0 ? 99 : zigzag[pos];
    int k2 = pos2 < 0 ? 99 : zigzag[pos2];
    if (k2 < k1) {
        int s = k1;
        k1 = k2;
        k2 = s;
        s = value;
        value = value2;
        value2 = s;
    }
    if (k1 != 99) {
        t[n++] = k1;
        t[n++] = value;
    }
    if (k2 != 99) {
        t[n++] = k2;
        t[n++] = value2;
    }
    block(q, dc, t, n / 2);
}

static void colourFlat(int q, int cr, int cb, int y) {
    flatBlock(q, cr);
    flatBlock(q, cb);
    for (int i = 0; i < 4; i++) {
        flatBlock(q, y);
    }
}

/* ---- running the decoder ---- */

static uint32_t words[1 << 17];
static uint8_t out[1 << 20];

static void tables(const uint8_t* iqY, const uint8_t* iqC, const uint16_t* scale) {
    uint8_t iq[128];
    memcpy(iq, iqY, 64);
    memcpy(iq + 64, iqC, 64);
    memcpy(words, iq, 128);
    mdecCommand(0x40000001);
    mdecFeed(words, 32);
    memcpy(words, scale, 128);
    mdecCommand(0x60000000);
    mdecFeed(words, 32);
}

static void flatTables(int dcEntry, const uint16_t* scale) {
    uint8_t iq[64];
    memset(iq, 1, sizeof(iq));
    iq[0] = (uint8_t)dcEntry;
    tables(iq, iq, scale);
}

/* Pads the built halfwords with FE00h to whole 32-word DMA blocks, as LIBPRESS
 * sends them, and packs them into words[]. Returns the number of words. */
static uint32_t pack(void) {
    while (nHalves % 64) {
        put(0xFE00);
    }
    uint32_t n = (uint32_t)nHalves / 2;
    for (uint32_t i = 0; i < n; i++) {
        words[i] = halves[2 * i] | (uint32_t)halves[2 * i + 1] << 16;
    }
    return n;
}

/* The MDEC(1) command word for `n` words. */
static uint32_t decodeCommand(int depth, int sign, int bit15, uint32_t n) {
    return 0x20000000u | (uint32_t)depth << 27 | (uint32_t)sign << 26 | (uint32_t)bit15 << 25 | n;
}

/* Decodes the built halfwords with MDEC(1) as LIBPRESS sends them (padded with
 * FE00h to whole 32-word DMA blocks) and returns the bytes written. */
static uint32_t decode(int depth, int sign, int bit15, uint32_t bytes) {
    uint32_t n = pack();
    mdecCommand(decodeCommand(depth, sign, bit15, n));
    mdecFeed(words, n);
    uint32_t got = 0;
    while (got < bytes) {
        uint32_t m = mdecDecode(out + got);
        if (m == 0) {
            break;
        }
        got += m;
        mdecSkipPadding();
    }
    nHalves = 0;
    return got;
}

static int uniform(const uint8_t* p, int n, int stride) {
    for (int i = stride; i < n; i += stride) {
        if (memcmp(p, p + i, (size_t)stride) != 0) {
            return 0;
        }
    }
    return 1;
}

static uint32_t crc32(const uint8_t* p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int b = 0; b < 8; b++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
        }
    }
    return ~c;
}

/* ---- explicit cases ---- */

static void testConsoleFigures(void) {
    /* psx-spx/clean-room spec, published console figures: flat levels of
     * 153.00, 153.25, 153.75 and 165.50 come out as 153, 153, 154, 165; Cb
     * planes of +50, -50 and +63 add 89, -89 and 112 to blue. A level L is a
     * DC of 8*(L-128) with a table entry of 1. */
    static const int dc[4] = { 200, 202, 206, 300 };
    static const uint8_t level[4] = { 153, 153, 154, 165 };
    flatTables(1, stdScale);
    for (int i = 0; i < 4; i++) {
        colourFlat(1, 0, 0, dc[i]);
    }
    colourFlat(1, 0, 400, 0);
    colourFlat(1, 0, -400, 0);
    colourFlat(1, 0, 504, 0);
    EXPECT(decode(2, 0, 0, 7 * 768) == 7 * 768);
    for (int i = 0; i < 4; i++) {
        EXPECT(out[i * 768] == level[i] && out[i * 768 + 1] == level[i] && out[i * 768 + 2] == level[i]);
        EXPECT(uniform(out + i * 768, 768, 3));
    }
    /* Blue as published; green measured. */
    EXPECT(out[4 * 768] == 128 && out[4 * 768 + 1] == 111 && out[4 * 768 + 2] == 128 + 89);
    EXPECT(out[5 * 768] == 128 && out[5 * 768 + 1] == 145 && out[5 * 768 + 2] == 128 - 89);
    EXPECT(out[6 * 768] == 128 && out[6 * 768 + 1] == 106 && out[6 * 768 + 2] == 128 + 112);
    for (int i = 4; i < 7; i++) {
        EXPECT(uniform(out + i * 768, 768, 3));
    }
}

static void testTermValues(void) {
    /* A scale table of 4000h (1/4 a pass): every pixel is the sum of the
     * terms / 16. 63 terms of 1 at q_scale 1 are worth -1/2 each, at q_scale
     * 8 +1/2 each. A term of 24 alone at (1,1) gives 1.5 -> 2; 8 and 16 in
     * one column give 1 (the first pass keeps quarters), in one row 2; a DC
     * of -9 gives 0. */
    static uint16_t quarter[64];
    int t[126];
    for (int i = 0; i < 64; i++) {
        quarter[i] = 0x4000;
    }
    flatTables(1, quarter);
    for (int k = 1; k < 64; k++) {
        t[2 * (k - 1)] = k;
        t[2 * (k - 1) + 1] = 1;
    }
    block(1, 0, t, 63);
    block(8, 0, t, 63);
    natBlock(8, 0, 9, 24, -1, 0);
    natBlock(8, 0, 9, 8, 17, 16);
    natBlock(8, 0, 9, 8, 10, 16);
    flatBlock(8, -9);
    EXPECT(decode(1, 1, 0, 6 * 64) == 6 * 64);
    static const int8_t expect[6] = { -2, 2, 2, 1, 2, 0 };
    for (int i = 0; i < 6; i++) {
        EXPECT(uniform(out + i * 64, 64, 1) && (int8_t)out[i * 64] == expect[i]);
    }
}

static void testFormats(void) {
    flatTables(1, stdScale);
    /* 4bpp, unsigned: two pixels a byte, the first in the low nibble. */
    int t[2] = { 1, 100 };
    block(8, 0, t, 1);
    t[0] = 2;
    block(8, 0, t, 1);
    EXPECT(decode(0, 0, 0, 64) == 64);
    static const uint8_t ramp[4] = { 0x99, 0x89, 0x78, 0x77 };
    for (int r = 0; r < 8; r++) {
        EXPECT(memcmp(out + r * 4, ramp, 4) == 0);
    }
    static const uint8_t rows[8] = { 0x99, 0x99, 0x99, 0x88, 0x88, 0x77, 0x77, 0x77 };
    for (int r = 0; r < 8; r++) {
        EXPECT(out[32 + r * 4] == rows[r] && uniform(out + 32 + r * 4, 4, 1));
    }

    /* 15bpp with bit 15: (r, g, b) = (5, 22, 16) and (13, 11, 21). */
    colourFlat(1, -512, 0, 0);
    colourFlat(1, 0, 300, -200);
    EXPECT(decode(3, 0, 1, 1024) == 1024);
    EXPECT(out[0] == 0xC5 && out[1] == 0xC2 && uniform(out, 512, 2));
    EXPECT(out[512] == 0x6D && out[513] == 0xD5 && uniform(out + 512, 512, 2));

    /* A channel past the 9-bit range wraps (published console figure: a
     * channel past 255 reads black): Y and Cr of +126 give R 303 -> black,
     * -126 each give R -303 -> white. */
    flatTables(2, stdScale);
    colourFlat(1, 504, 0, 504);
    colourFlat(1, -504, 0, -504);
    EXPECT(decode(2, 0, 0, 1536) == 1536);
    EXPECT(out[0] == 0 && out[1] == 164 && out[2] == 254 && uniform(out, 768, 3));
    EXPECT(out[768] == 255 && out[769] == 92 && out[770] == 2 && uniform(out + 768, 768, 3));
}

static void testFraming(void) {
    /* psx-spx "MDEC Data Format": a block can end at index 63 without an end
     * code; a run past index 63 ends the block (its value unused); FE00h at a
     * block start is padding. */
    int t[126];
    flatTables(1, stdScale);
    for (int k = 1; k < 64; k++) {
        t[2 * (k - 1)] = k;
        t[2 * (k - 1) + 1] = 1;
    }
    block(8, 10, t, 63);
    nHalves--; /* no end code */
    flatBlock(8, 200);
    put(8 << 10 | 50);
    put(40 << 10 | 7);
    put(40 << 10 | 9);
    put(0xFE00);
    put(0xFE00);
    put(0xFE00);
    flatBlock(8, -100);
    t[0] = 5;
    t[1] = 60;
    block(8, 0, t, 1);
    t[0] = 2;
    t[1] = -20;
    block(8, 30, t, 1);
    EXPECT(decode(1, 1, 0, 384) == 384);
    static const int8_t row0[6][8] = {
        { 4, 0, 2, 1, 2, 1, 1, 1 },     { 25, 25, 25, 25, 25, 25, 25, 25 },
        { 7, 5, 8, 6, 6, 8, 5, 7 },     { -12, -12, -12, -12, -12, -12, -12, -12 },
        { 10, 4, -4, -10, -10, -4, 4, 10 }, { 0, 0, 0, 0, 0, 0, 0, 0 },
    };
    for (int b = 0; b < 6; b++) {
        EXPECT(memcmp(out + b * 64, row0[b], 8) == 0);
    }
    EXPECT((int8_t)out[5 * 64 + 63] == 7);
}

/* ---- random jobs, checked by CRC-32 ---- */

static uint32_t lcg;

static int next(void) {
    lcg = lcg * 1103515245u + 12345u;
    return (int)(lcg >> 16);
}

/* cases.py lcg_block. */
static void randomBlock(void) {
    static const int amps[4] = { 3, 15, 63, 511 };
    int q = 1 + next() % 63;
    int dc = next() % 1024;
    uint16_t first = (uint16_t)(q << 10 | dc);
    if (first == 0xFE00) {
        first = (uint16_t)(62 << 10 | dc);
    }
    int amp = amps[next() % 4];
    int count = next() % 64;
    int k = 0;
    put(first);
    for (int i = 0; i < count; i++) {
        int run = next() % 8;
        if (k + run + 1 > 63) {
            break;
        }
        k += run + 1;
        int v = next() % (2 * amp + 1) - amp;
        put((uint16_t)(run << 10 | (v & 0x3FF)));
    }
    put(0xFE00);
}

typedef struct {
    const char* name;
    uint32_t seed;
    int depth, sign, bit15, mbs, flat;
    uint32_t crc;
} RandomJob;

static const RandomJob randomJobs[] = {
    { "mono8s", 1, 1, 1, 0, 256, 0, 0x470B8479u }, { "mono8u", 2, 1, 0, 0, 256, 0, 0x17C689E6u },
    { "mono4s", 3, 0, 1, 0, 256, 0, 0xF78043CBu }, { "mono4u", 4, 0, 0, 0, 256, 0, 0x52AD2720u },
    { "rgb24u", 5, 2, 0, 0, 64, 0, 0x57CC1889u },  { "rgb24s", 6, 2, 1, 0, 64, 0, 0xEB64BBCAu },
    { "rgb15u", 7, 3, 0, 0, 64, 0, 0x4AF6761Cu },  { "rgb15s", 8, 3, 1, 1, 64, 0, 0xEDD761E5u },
    { "flat8s", 9, 1, 1, 0, 256, 1, 0x862A2692u }, { "flat24u", 10, 2, 0, 1, 64, 1, 0xF04DC21Au },
};

/* Uploads a job's tables and builds its blocks; returns its output bytes. */
static uint32_t randomBuild(const RandomJob* job) {
    if (job->flat) {
        flatTables(1, stdScale);
    } else {
        tables(libpressIq, libpressIq, stdScale);
    }
    lcg = job->seed;
    int blocks = job->mbs * (job->depth >= 2 ? 6 : 1);
    for (int b = 0; b < blocks; b++) {
        randomBlock();
    }
    static const uint32_t mbBytes[4] = { 32, 64, 768, 512 };
    return mbBytes[job->depth] * (uint32_t)job->mbs;
}

static void testRandom(void) {
    for (size_t j = 0; j < sizeof(randomJobs) / sizeof(randomJobs[0]); j++) {
        const RandomJob* job = &randomJobs[j];
        uint32_t bytes = randomBuild(job);
        uint32_t got = decode(job->depth, job->sign, job->bit15, bytes);
        uint32_t crc = crc32(out, bytes);
        if (got != bytes || crc != job->crc) {
            fprintf(stderr, "%s: %u bytes, CRC %08X, expected %08X\n", job->name, got, crc, job->crc);
        }
        EXPECT(got == bytes && crc == job->crc);
    }
}

/* ---- split feeds, status, reset, the luma-only upload (mdec.h, mdec.c) ---- */

/* Runs MDEC(1) `cmd` over words[0..n) fed `chunk` words at a time, decoding
 * after each feed until mdecDecode returns 0 (mdec.h: the fed input ended; a
 * partly read block, a pending high halfword included, waits for the next
 * mdecFeed). Each feed must be read to its end, and the command still busy
 * before the last. With `lazy`, a macroblock that ends with the feed read to
 * its end is followed by the next feed at once, not by an mdecDecode that
 * returns 0: a macroblock ending on a word's low halfword leaves the high one
 * pending across the feed. Returns the bytes written to out. */
static uint32_t decodeChunks(const char* name, uint32_t cmd, uint32_t n, uint32_t chunk, int lazy) {
    uint32_t got = 0;
    int bad = 0;
    mdecCommand(cmd);
    for (uint32_t i = 0; i < n; i += chunk) {
        uint32_t c = n - i < chunk ? n - i : chunk;
        mdecFeed(words + i, c);
        for (;;) {
            uint32_t m = mdecDecode(out + got);
            if (m == 0) {
                break;
            }
            got += m;
            mdecSkipPadding();
            if (lazy && mdecFedLeft() == 0 && i + c < n) {
                break;
            }
        }
        if (!bad && (mdecFedLeft() != 0 || (i + c < n && !mdecBusy()))) {
            EXPECTF(0, "%s, chunks of %u: after words %u-%u, %u left unread, busy %d", name, chunk, i,
                    i + c - 1, mdecFedLeft(), mdecBusy());
            bad = 1;
        }
    }
    EXPECTF(!mdecBusy(), "%s, chunks of %u: still busy after the last word", name, chunk);
    return got;
}

static void testSplitFeed(void) {
    /* (a) Random jobs fed in chunks of 1, 3 and 31 words: the same bytes as one
     * feed, and the CRCs of testRandom. */
    static const int pick[] = { 0, 2, 5, 7 }; /* mono8s, mono4s, rgb24s, rgb15s */
    static const uint32_t chunks[] = { 1, 3, 31 };
    static uint8_t ref[768 * 64];
    for (size_t p = 0; p < sizeof(pick) / sizeof(pick[0]); p++) {
        const RandomJob* job = &randomJobs[pick[p]];
        uint32_t bytes = randomBuild(job);
        EXPECT(bytes <= sizeof(ref));
        uint32_t n = pack();
        nHalves = 0;
        uint32_t cmd = decodeCommand(job->depth, job->sign, job->bit15, n);
        uint32_t got = decodeChunks(job->name, cmd, n, n, 0);
        uint32_t crc = crc32(out, bytes);
        EXPECTF(got == bytes && crc == job->crc, "%s, one feed: %u bytes, CRC %08X, expected %08X", job->name, got,
                crc, job->crc);
        memcpy(ref, out, bytes);
        for (int lazy = 0; lazy < 2; lazy++) {
            for (size_t c = 0; c < sizeof(chunks) / sizeof(chunks[0]); c++) {
                memset(out, 0x5A, bytes);
                got = decodeChunks(job->name, cmd, n, chunks[c], lazy);
                crc = crc32(out, bytes);
                EXPECTF(got == bytes && crc == job->crc && memcmp(out, ref, bytes) == 0,
                        "%s, chunks of %u%s: %u bytes, CRC %08X, expected %08X", job->name, chunks[c],
                        lazy ? " (lazy)" : "", got, crc, job->crc);
            }
        }
    }
}

static void testStatus(void) {
    /* (b) mdecStatus during a colour decode fed a word at a time: two
     * macroblocks of blocks of three halfwords (DC, one term, FE00h), so
     * every block is still being read after some word. */
    flatTables(1, stdScale);
    for (int mb = 0; mb < 2; mb++) {
        for (int b = 0; b < 6; b++) {
            int t[2] = { 1, 5 + b };
            block(1, 10 * b + mb, t, 1);
        }
    }
    uint32_t n = pack(); /* 36 halfwords padded to 64 */
    nHalves = 0;
    EXPECT(n == 32);
    mdecControl(MDEC_CTL_DMA0 | MDEC_CTL_DMA1);
    uint32_t cmd = decodeCommand(2, 1, 1, n); /* bits 28-25: 1011b */
    EXPECT(((cmd >> 25) & 0xF) == 0xB);
    mdecCommand(cmd);
    uint32_t got = 0;
    int bad = 0;
    for (uint32_t k = 0; k <= n; k++) {
        if (k > 0) {
            mdecFeed(words + k - 1, 1);
            for (;;) {
                uint32_t m = mdecDecode(out + got);
                if (m == 0) {
                    break;
                }
                got += m;
                mdecSkipPadding();
            }
        }
        /* After k words, 2k halfwords read: floor(2k/3) blocks done. The
         * field shows the block being read, Cr 4, Cb 5, Y1-Y4 0-3. Busy and
         * DREQ0 while words are expected; the counter is the words left
         * minus one, FFFFh after the last (mdec.c mdecCommand, nextWord). */
        uint32_t done = 2 * k / 3 > 12 ? 12 : 2 * k / 3;
        uint32_t field = (done % 6 + 4) % 6;
        uint32_t expect = MDEC_ST_OUT_EMPTY | (k < n ? MDEC_ST_BUSY | MDEC_ST_DREQ0 : 0) | 0xBu << 23 |
                          field << 16 | (uint16_t)(n - 1 - k);
        uint32_t st = mdecStatus();
        if (!bad && st != expect) {
            EXPECTF(0, "after %u words: status %08X, expected %08X", k, st, expect);
            bad = 1;
        }
    }
    EXPECTF(!bad, "status during the decode");
    EXPECT(got == 2 * 768);
    EXPECT(!mdecBusy());
}

static void testNoFunction(void) {
    /* (c) A command of no function (bits 31-29 0, or 4 to 7) shows its bits
     * 15-0 in the status, expects nothing and is not busy (mdec.c 370-375);
     * bits 26-23 still show its bits 28-25, the block field 4. */
    static const uint32_t cmds[] = { 0x00001234u, 0x9E00ABCDu, 0xE5F0FFFEu };
    static const uint32_t status[] = { 0x80041234u, 0x8784ABCDu, 0x8104FFFEu };
    mdecControl(MDEC_CTL_DMA0 | MDEC_CTL_DMA1);
    for (int i = 0; i < 3; i++) {
        mdecCommand(cmds[i]);
        uint32_t st = mdecStatus();
        EXPECTF(st == status[i], "command %08X: status %08X, expected %08X", cmds[i], st, status[i]);
        EXPECT(!mdecBusy() && !mdecDecoding());
        words[0] = 0xFE00FE00u;
        mdecFeed(words, 1);
        EXPECT(mdecFedLeft() == 0 && mdecStatus() == status[i]);
        EXPECT(mdecDecode(out) == 0);
    }
}

static uint8_t lumaA[64], chromaB[64], lumaC[64];

static void testReset(void) {
    /* (d) MDEC_CTL_RESET aborts a decode with a partly read block but keeps
     * the tables (mdec.c mdecControl: "the tables stay"). */
    uint8_t gotIq[2][64], keptIq[2][64];
    int16_t gotScale[64], keptScale[64];
    for (int i = 0; i < 64; i++) {
        lumaA[i] = (uint8_t)(i + 1);
        chromaB[i] = (uint8_t)(200 - i);
        lumaC[i] = (uint8_t)(3 * i + 7);
    }
    tables(lumaA, chromaB, stdScale);
    mdecGetTables(keptIq, keptScale);
    EXPECT(memcmp(keptIq[0], lumaA, 64) == 0 && memcmp(keptIq[1], chromaB, 64) == 0);
    EXPECT(memcmp(keptScale, stdScale, sizeof(keptScale)) == 0);

    mdecControl(MDEC_CTL_DMA0 | MDEC_CTL_DMA1);
    int t[2] = { 1, 9 };
    for (int b = 0; b < 6; b++) {
        block(1, 20, t, 1);
    }
    uint32_t n = pack();
    nHalves = 0;
    mdecCommand(decodeCommand(2, 0, 0, n));
    mdecFeed(words, 1); /* DC and the term of the Cr block */
    EXPECT(mdecDecode(out) == 0);
    EXPECT(mdecBusy() && mdecDecoding());

    mdecControl(MDEC_CTL_RESET);
    EXPECT(!mdecBusy() && !mdecDecoding());
    EXPECT(mdecControlBits() == 0);
    EXPECT(mdecStatus() == (MDEC_ST_OUT_EMPTY | 4u << 16));
    EXPECT(mdecDecode(out) == 0);
    mdecGetTables(gotIq, gotScale);
    EXPECT(memcmp(gotIq, keptIq, sizeof(gotIq)) == 0);
    EXPECT(memcmp(gotScale, keptScale, sizeof(gotScale)) == 0);
    mdecControl(MDEC_CTL_DMA0 | MDEC_CTL_DMA1);
    EXPECT(mdecControlBits() == (MDEC_CTL_DMA0 | MDEC_CTL_DMA1));
}

static void testLumaQuant(void) {
    /* (e) MDEC(2) with bit 0 clear (40000000h) takes 16 words, the luma table
     * only (mdec.c 360-364): fed 10 words and then 8, it reads 6 of the 8;
     * the chroma and scale tables stay. */
    uint8_t gotIq[2][64];
    int16_t gotScale[64];
    tables(lumaA, chromaB, stdScale);
    mdecControl(MDEC_CTL_DMA0 | MDEC_CTL_DMA1);
    memcpy(words, lumaC, 64);
    words[16] = 0x11111111u;
    words[17] = 0x22222222u;
    mdecCommand(0x40000000u);
    EXPECT(mdecStatus() == 0xB004000Fu); /* busy, DREQ0, block 4, 15 */
    mdecFeed(words, 10);
    EXPECT(mdecStatus() == 0xB0040005u);
    EXPECT(mdecBusy());
    mdecFeed(words + 10, 8);
    EXPECT(mdecStatus() == 0x8004FFFFu);
    EXPECT(!mdecBusy());
    mdecGetTables(gotIq, gotScale);
    EXPECT(memcmp(gotIq[0], lumaC, 64) == 0);
    EXPECT(memcmp(gotIq[1], chromaB, 64) == 0);
    EXPECT(memcmp(gotScale, stdScale, sizeof(gotScale)) == 0);
}

/* ---- the bitstream decoder (vlc.c) on frames written here ---- */

/* A BS frame (psx-spx "CDROM File Video Streaming Frame (Sony)" and "BS
 * Compression"): four header halfwords (the MDEC(1) command's two halves,
 * q_scale, version), then the bits, first bit in bit 15 of each halfword. The
 * codes below are written from psx-spx's code lists, one at a time; the
 * expected run-length halfwords are worked out by hand from the same pages. */
static uint32_t bsWords[256];
static uint16_t* const bs = (uint16_t*)bsWords;
static int bsBits; /* bits written after the header */

static void bsStart(uint16_t cmd0, uint16_t cmd1, uint16_t q, uint16_t version) {
    memset(bsWords, 0, sizeof(bsWords)); /* zeros pad the end: the decoder reads ahead */
    bs[0] = cmd0;
    bs[1] = cmd1;
    bs[2] = q;
    bs[3] = version;
    bsBits = 0;
}

/* `n` bits of `v`, most significant first. */
static void bsPut(int n, uint32_t v) {
    for (int i = n - 1; i >= 0; i--) {
        if ((v >> i) & 1) {
            bs[4 + bsBits / 16] |= (uint16_t)(0x8000 >> (bsBits % 16));
        }
        bsBits++;
    }
}

/* A code given as a string of 0s and 1s (spaces ignored), as psx-spx lists it. */
static void bsCode(const char* s) {
    for (; *s; s++) {
        if (*s != ' ') {
            bsPut(1, *s == '1');
        }
    }
}

static uint32_t rlWords[512];

/* Decodes the frame written and compares every halfword up to the frame's
 * end with `expect` (the 65 FE00h end halfwords not included: checked here). */
static void bsCheck(const char* name, const uint16_t* expect, int n) {
    VlcState vs;
    const uint16_t* rl = (const uint16_t*)rlWords;
    memset(rlWords, 0x55, sizeof(rlWords));
    EXPECT(vlcDecode(&vs, 0xFFFFFF, bsWords, rlWords, vlcBuiltinTable()) == 0);
    int got = (int)(vs.dst - (u16*)rlWords);
    EXPECTF(got == n + 65, "%s: %d halfwords, expected %d", name, got, n + 65);
    EXPECTF(rl[0] == expect[0] && rl[1] == expect[1], "%s: command %04X %04X", name, rl[0], rl[1]);
    int bad = -1;
    for (int i = 2; i < n && bad < 0; i++) {
        if (rl[i] != expect[i]) {
            bad = i;
        }
    }
    EXPECTF(bad < 0, "%s: halfword %d is %04X, expected %04X", name, bad, bad < 0 ? 0 : rl[bad],
            bad < 0 ? 0 : expect[bad]);
    int tail = 1;
    for (int i = n; i < n + 65; i++) {
        tail &= rl[i] == 0xFE00;
    }
    EXPECTF(tail, "%s: not 65 FE00h at the end", name);
}

/* Every DC halfword (the first of the frame's blocks, each after an FE00h)
 * carries q_scale in its top six bits. */
static void dcQuant(const uint16_t* expect, int n, int q) {
    int ok = 1, blocks = 0;
    for (int i = 2; i < n; i++) {
        if (i == 2 || expect[i - 1] == 0xFE00) {
            ok &= expect[i] >> 10 == q && ((const uint16_t*)rlWords)[i] >> 10 == q;
            blocks++;
        }
    }
    EXPECT(ok && blocks > 0);
}

static void testVlcV2(void) {
    /* Version 2, q_scale 5: raw 10-bit DCs, then the AC codes (psx-spx "BS
     * Compression AC Values", as run/level; s is the sign, 1 negative). */
    bsStart(0x0123, 0x3800, 5, 2);
    /* Three short codes in one 13-bit lookup (3 + 4 + 5 bits): 11s 0/1,
     * 011s 1/1 negative, 0100s 0/2; then 10, the end of block. */
    bsPut(10, 0x055);
    bsCode("11 0");
    bsCode("011 1");
    bsCode("0100 0");
    bsCode("10");
    /* Two codes and the end of block in one lookup. */
    bsPut(10, 0x100);
    bsCode("11 0");
    bsCode("011 0");
    bsCode("10");
    /* One code, then the end of block as the second of the lookup. */
    bsPut(10, 0x2AA);
    bsCode("11 1");
    bsCode("10");
    /* Codes after eight zeros (the second lookup): 0000 0000 1011 1s 0/15,
     * 0000 0000 0111 11s 0/16 negative, 0000 0000 0001 0000s 1/18; and
     * 0000 0001 0000s 0/11, seven zeros, still one lookup. */
    bsPut(10, 0x3FE);
    bsCode("0000 0000 1011 1 0");
    bsCode("0000 0000 0111 11 1");
    bsCode("0000 0000 0001 0000 0");
    bsCode("0000 0001 0000 0");
    bsCode("10");
    /* Escapes, 000001 and 16 raw bits (run << 10 | level): the second code of
     * a lookup, then the first; then 0101s 2/1. */
    bsPut(10, 0x000);
    bsCode("11 0");
    bsCode("000001");
    bsPut(16, 0x0EA5);
    bsCode("000001");
    bsPut(16, 0x2C07);
    bsCode("0101 0");
    bsCode("10");
    /* A DC of 1FFh ends the frame. */
    bsPut(10, 0x1FF);
    static const uint16_t expect[] = {
        0x0123, 0x3800,
        0x1455, 0x0001, 0x07FF, 0x0002, 0xFE00,
        0x1500, 0x0001, 0x0401, 0xFE00,
        0x16AA, 0x03FF, 0xFE00,
        0x17FE, 0x000F, 0x03F0, 0x0412, 0x000B, 0xFE00,
        0x1400, 0x0001, 0x0EA5, 0x2C07, 0x0801, 0xFE00,
    };
    int n = (int)(sizeof(expect) / sizeof(expect[0]));
    bsCheck("v2", expect, n);
    dcQuant(expect, n, 5);
}

static void testVlcV3(void) {
    /* Version 3, q_scale 3: Huffman DCs (psx-spx "BS Compression DC Values"),
     * a size code and that many bits of a difference to the previous DC of
     * the same kind (Cr, Cb, or any Y); a leading 0 bit means negative, the
     * bits minus 2^size - 1. The run-length DC is the sum times 4, 10 bits.
     *   luma:   100 0, 00 1, 01 2, 101 3, 110 4, 1110 5, 11110 6, 111110 7,
     *           1111110 8
     *   chroma: 00 0, 01 1, 10 2, 110 3, 1110 4, 11110 5, 111110 6,
     *           1111110 7, 11111110 8 */
    bsStart(0x0456, 0x3800, 3, 3);
    /* Macroblock 1: Cr +5, Cb -3, Y +100 (with 11s 0/1), +0, -1, +2. */
    bsCode("110 101");
    bsCode("10");
    bsCode("10 00");
    bsCode("10");
    bsCode("111110 1100100");
    bsCode("11 0");
    bsCode("10");
    bsCode("100");
    bsCode("10");
    bsCode("00 0");
    bsCode("10");
    bsCode("01 10");
    bsCode("10");
    /* Macroblock 2, the predictors carried over: Cr -6, Cb +1, Y -100,
     * +200, -255, +17. */
    bsCode("110 001");
    bsCode("10");
    bsCode("01 1");
    bsCode("10");
    bsCode("111110 0011011");
    bsCode("10");
    bsCode("1111110 11001000");
    bsCode("10");
    bsCode("1111110 00000000");
    bsCode("10");
    bsCode("1110 10001");
    bsCode("10");
    /* Ten ones end the frame. */
    bsCode("1111111111");
    static const uint16_t expect[] = {
        0x0456, 0x3800,
        /* Cr 5, Cb -3, Y 100, 100, 99, 101 (times 4) */
        0x0C14, 0xFE00, 0x0FF4, 0xFE00, 0x0D90, 0x0001, 0xFE00, 0x0D90, 0xFE00, 0x0D8C, 0xFE00, 0x0D94, 0xFE00,
        /* Cr -1, Cb -2, Y 1, 201, -54, -37 */
        0x0FFC, 0xFE00, 0x0FF8, 0xFE00, 0x0C04, 0xFE00, 0x0F24, 0xFE00, 0x0F28, 0xFE00, 0x0F6C, 0xFE00,
    };
    int n = (int)(sizeof(expect) / sizeof(expect[0]));
    bsCheck("v3", expect, n);
    dcQuant(expect, n, 3);
}

/* ---- size limit: stop after a DC, resume with bs NULL ---- */

/* video_player.h declares it for the game; vlc.c defines it. */
s32 DecDCTvlcSize(s32 size);

#define LIM_BLOCKS 48
static int limDc[LIM_BLOCKS]; /* each block's DC halfword, from the frame's start */
static int limN;              /* halfwords up to the frame's end (65 FE00h not included) */
static uint32_t limWords[512];

/* A frame of LIM_BLOCKS blocks, each a DC and 0 to 10 AC codes (11s 0/1,
 * 011s 1/1, an escape now and then), the halfword positions noted as built.
 * Version 2: raw DCs; version 3: Huffman DCs of size 1 (chroma 01, luma 00
 * then one bit, +1 or -1), the predictors and the Cr/Cb/Y order carried
 * across every stop. */
static void limFrame(int version) {
    bsStart(0x0321, 0x3800, 7, (uint16_t)version);
    int pos = 2;
    for (int i = 0; i < LIM_BLOCKS; i++) {
        limDc[i] = pos++;
        if (version == 2) {
            bsPut(10, (uint32_t)(i * 37 + 3) & 0x3FF); /* never 1FFh */
        } else {
            bsCode(i % 6 < 2 ? "01" : "00");
            bsPut(1, (uint32_t)(i / 3) & 1);
        }
        int codes = (i * 5) % 11;
        for (int k = 0; k < codes; k++) {
            bsCode(k & 1 ? "011 1" : "11 0");
            pos++;
        }
        if (i % 4 == 3) {
            bsCode("000001");
            bsPut(16, 0x0C00 | (uint32_t)i);
            pos++;
        }
        bsCode("10");
        pos++;
    }
    if (version == 2) {
        bsPut(10, 0x1FF);
    } else {
        bsCode("1111111111");
    }
    limN = pos;
}

/* The first DC at or past `at`, or -1 if there is none. */
static int limNextDc(int at) {
    for (int i = 0; i < LIM_BLOCKS; i++) {
        if (limDc[i] >= at) {
            return limDc[i];
        }
    }
    return -1;
}

/* Decodes limFrame's frame in one call into rlWords, then with `limit`
 * from the start and after each stop into limWords: the same halfwords, and
 * each stop one past the first DC at least `limit` past where the call
 * started. Returns the number of stops. */
static int limDecode(const char* name, u32 limit) {
    VlcState one, part;
    const uint16_t* a = (const uint16_t*)rlWords;
    const uint16_t* b = (const uint16_t*)limWords;
    memset(rlWords, 0x55, sizeof(rlWords));
    memset(limWords, 0xAA, sizeof(limWords));
    EXPECT(vlcDecode(&one, 0xFFFFFF, bsWords, rlWords, vlcBuiltinTable()) == 0);
    int total = (int)(one.dst - (u16*)rlWords);
    EXPECTF(total == limN + 65, "%s: one call wrote %d halfwords, expected %d", name, total, limN + 65);
    /* The DCs land where the frame was built to put them. */
    int dcOk = 1;
    for (int i = 0; i < LIM_BLOCKS; i++) {
        dcOk &= a[limDc[i]] >> 10 == 7 && (i == 0 || a[limDc[i] - 1] == 0xFE00);
    }
    EXPECTF(dcOk, "%s: DCs not where built", name);

    int stops = 0, start = 0, wrong = 0, calls = 0;
    s32 r = vlcDecode(&part, limit, bsWords, limWords, vlcBuiltinTable());
    for (;;) {
        int end = (int)(part.dst - (u16*)limWords);
        if (r == 0) {
            break;
        }
        int dc = limNextDc(start + (int)limit);
        if (dc < 0 || end != dc + 1) {
            if (!wrong) {
                EXPECTF(0, "%s: call from %d stopped at %d, expected %d", name, start, end, dc + 1);
            }
            wrong = 1;
        }
        stops++;
        start = end;
        if (++calls > 4 * LIM_BLOCKS) {
            EXPECTF(0, "%s: no end after %d calls", name, calls);
            return stops;
        }
        r = vlcDecode(&part, limit, NULL, NULL, vlcBuiltinTable());
    }
    /* The last call ran to the end: no DC left at or past its limit. */
    int last = limNextDc(start + (int)limit);
    EXPECTF(last < 0, "%s: last call from %d passed the DC at %d", name, start, last);
    int end = (int)(part.dst - (u16*)limWords);
    EXPECTF(end == limN + 65, "%s: pieces wrote %d halfwords, expected %d", name, end, limN + 65);
    int bad = -1;
    for (int i = 0; i < limN + 65 && bad < 0; i++) {
        if (a[i] != b[i]) {
            bad = i;
        }
    }
    EXPECTF(bad < 0, "%s: halfword %d is %04X in pieces, %04X in one call", name, bad, bad < 0 ? 0 : b[bad],
            bad < 0 ? 0 : a[bad]);
    EXPECTF(b[limN + 65] == 0xAAAA, "%s: wrote past the end", name);
    return stops;
}

static void testVlcLimit(void) {
    static const u32 limits[] = {1, 2, 7, 64};
    char name[32];
    for (int v = 2; v <= 3; v++) {
        limFrame(v);
        EXPECT(limN + 65 <= (int)(sizeof(limWords) / 2) - 1);
        for (int i = 0; i < 4; i++) {
            snprintf(name, sizeof(name), "v%d limit %u", v, (unsigned)limits[i]);
            int stops = limDecode(name, limits[i]);
            EXPECTF(stops >= 2, "%s: %d stops", name, stops);
        }
        /* Limit 1 stops after every DC, the last block's included. */
        EXPECTF(limDecode("every DC", 1) == LIM_BLOCKS, "v%d: limit 1 did not stop at every DC", v);
    }

    /* DecDCTvlcSize: words in, halfwords stored (0 and 1 mean no limit,
     * 0xFFFFFF), the previous stored value returned. */
    EXPECT(DecDCTvlcSize(0) == 0xFFFFFF); /* the start-up value */
    EXPECT(DecDCTvlcSize(5) == 0xFFFFFF);
    EXPECT(DecDCTvlcSize(0) == 10);
    EXPECT(DecDCTvlcSize(1) == 0xFFFFFF);
    EXPECT(DecDCTvlcSize(2) == 0xFFFFFF);
    EXPECT(DecDCTvlcSize(1) == 4);
    EXPECT(DecDCTvlcSize(32) == 0xFFFFFF);
    EXPECT(DecDCTvlcSize(-3) == 64);
    EXPECT(DecDCTvlcSize(0) == 0xFFFFFF);
    EXPECT(DecDCTvlcSize2(5) == 0xFFFFFF);
    EXPECT(DecDCTvlcSize2(1) == 10);
    EXPECT(DecDCTvlcSize2(0) == 0xFFFFFF);
}

/* ---- retail frames ---- */

/* The .bin a .cue names (a Redump single-track image). */
static FILE* openImage(const char* cue) {
    char line[1024], path[4096];
    FILE* f = fopen(cue, "r");
    if (f == NULL) {
        return NULL;
    }
    path[0] = 0;
    while (fgets(line, sizeof(line), f)) {
        char* a = strchr(line, '"');
        char* b = a ? strchr(a + 1, '"') : NULL;
        if (strncmp(line, "FILE", 4) == 0 && b != NULL) {
            const char* slash = strrchr(cue, '/');
            int dir = slash ? (int)(slash - cue + 1) : 0;
            snprintf(path, sizeof(path), "%.*s%.*s", dir, cue, (int)(b - a - 1), a + 1);
            break;
        }
    }
    fclose(f);
    return path[0] ? fopen(path, "rb") : NULL;
}

/* A frame of an STR stream from its first sector (psx-spx "CDROM File Video
 * Streaming STR (Sony)": mode 2 form 1 sectors whose data starts 0160h 8001h,
 * a 20h-byte header, then 7E0h bytes of the frame; XA sectors in between). */
static int readFrame(FILE* f, long lba, uint8_t* frame, size_t cap) {
    uint8_t sec[2352];
    int want = -1, got = 0;
    uint32_t number = 0;
    size_t size = 0;
    for (int tries = 0; tries < 400 && got != want; tries++, lba++) {
        if (fseek(f, lba * 2352L, SEEK_SET) != 0 || fread(sec, 1, sizeof(sec), f) != sizeof(sec)) {
            return 0;
        }
        const uint8_t* u = sec + 24;
        if (u[0] != 0x60 || u[1] != 0x01 || u[2] != 0x01 || u[3] != 0x80) {
            continue;
        }
        uint32_t fr = u[8] | u[9] << 8 | u[10] << 16 | (uint32_t)u[11] << 24;
        if (want < 0) {
            want = u[6] | u[7] << 8;
            number = fr;
            size = u[12] | u[13] << 8 | u[14] << 16 | (size_t)u[15] << 24;
        } else if (fr != number) {
            continue;
        }
        if ((size_t)(got + 1) * 0x7E0 > cap) {
            return 0;
        }
        memcpy(frame + got * 0x7E0, u + 0x20, 0x7E0);
        got++;
    }
    return got == want && size > 0;
}

static int testRetail(char** cues) {
    static const struct {
        int disc;
        long lba;
        uint32_t crc24, crc15; /* LIBPRESS mode 3 (24bpp, bit 15) and mode 0 (15bpp) */
        const char* name;
    } frames[] = {
        { 0, 41, 0x0804A96Au, 0xEE11BFEEu, "US disc 1, movie 0, frame 1" },
        { 0, 31241, 0xB80C7557u, 0xD9270B6Eu, "US disc 1, movie 7, frame 531" },
        { 0, 76453, 0x2B5F9F47u, 0x1C22211Du, "US disc 1, movie 13, frame 2233" },
        { 1, 98559, 0x0933E708u, 0x6F7B99CDu, "US disc 2, movie 4, frame 1900" },
        { 1, 160647, 0x3B2703FDu, 0x81A20678u, "US disc 2, movie 9, frame 228" },
        { 2, 19775, 0xC438B39Eu, 0x04F4B839u, "JP disc 1, movie 5, frame 305" },
        { 3, 33651, 0x290349B5u, 0x43C8E6E1u, "JP disc 2, movie 0, frame 3362" },
        { 3, 154195, 0x7C7A5EE7u, 0x7F78131Cu, "JP disc 2, movie 6, frame 3362" },
    };
    static uint8_t frame[0x7E0 * 64];
    static uint32_t rl[0x20000];
    FILE* img[4];
    for (int d = 0; d < 4; d++) {
        img[d] = openImage(cues[d]);
        /* Cues given but an image missing: a failure, not a synthetic-only pass. */
        EXPECTF(img[d] != NULL, "cannot open the image of %s", cues[d]);
        if (img[d] == NULL) {
            while (d-- > 0) {
                fclose(img[d]);
            }
            return 0;
        }
    }
    for (size_t i = 0; i < sizeof(frames) / sizeof(frames[0]); i++) {
        VlcState vs;
        memset(frame, 0, sizeof(frame));
        EXPECT(readFrame(img[frames[i].disc], frames[i].lba, frame, sizeof(frame)));
        vlcDecode(&vs, 0xFFFFFF, (u32*)frame, rl, vlcBuiltinTable());
        for (int mode = 0; mode < 2; mode++) {
            /* DecDCTin: mode bit 0 clears bit 27 (24bpp), bit 1 sets bit 25. */
            uint32_t cmd = mode == 0 ? (rl[0] & ~0x08000000u) | 0x02000000u : rl[0];
            uint32_t bytes = 280u * (mode == 0 ? 768 : 512);
            uint32_t got = 0;
            tables(libpressIq, libpressIq, stdScale);
            mdecCommand(cmd);
            mdecFeed(rl + 1, cmd & 0xFFFF);
            while (got < bytes) {
                uint32_t m = mdecDecode(out + got);
                if (m == 0) {
                    break;
                }
                got += m;
                mdecSkipPadding();
            }
            uint32_t crc = crc32(out, bytes);
            uint32_t expect = mode == 0 ? frames[i].crc24 : frames[i].crc15;
            if (got != bytes || crc != expect) {
                fprintf(stderr, "%s, %s: %u bytes, CRC %08X, expected %08X\n", frames[i].name,
                        mode == 0 ? "24bpp" : "15bpp", got, crc, expect);
            }
            EXPECT(got == bytes && crc == expect);
        }
    }
    for (int d = 0; d < 4; d++) {
        fclose(img[d]);
    }
    return 1;
}

int main(int argc, char** argv) {
    if (argc != 1 && argc != 5) {
        fprintf(stderr, "usage: %s [us-disc1.cue us-disc2.cue jp-disc1.cue jp-disc2.cue]\n", argv[0]);
        return 2;
    }
    mdecControl(MDEC_CTL_RESET);
    mdecControl(MDEC_CTL_DMA0 | MDEC_CTL_DMA1);
    testConsoleFigures();
    testTermValues();
    testFormats();
    testFraming();
    testRandom();
    testSplitFeed();
    testStatus();
    testNoFunction();
    testReset();
    testLumaQuant();
    testVlcV2();
    testVlcV3();
    testVlcLimit();
    int retail = argc == 5 && testRetail(argv + 1);
    printf("mdectest: %d checks, %d failed%s\n", checks, failures, retail ? " (with retail frames)" : "");
    return failures != 0;
}
