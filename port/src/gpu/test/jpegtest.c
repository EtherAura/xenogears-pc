/*
 * The JPEG decoder (jpeg.c) on known pictures: test/jpeg holds our own 45x37
 * test picture encoded by libjpeg-turbo's cjpeg in each kind the decoder
 * takes (baseline 4:4:4, 4:2:2, 4:2:0, 4:1:1, grey, progressive 4:2:0 and
 * 4:4:4, restart markers sequential and progressive, one scan per
 * component), with djpeg's decodes beside them (-nosmooth -dct float: the
 * nearest chroma sample and a float inverse DCT, as ours); every pixel must
 * be within 3 of djpeg's. An arithmetic-coded file is refused. A DQT between
 * scans leaves the components already scanned as they were (T.81 B.2.2, Tqi;
 * a file of our own bytes), and a component scanned before its table is
 * installed, or with none at all, is refused. Three components are shown as
 * RGB or converted from YCbCr as an Adobe marker, or failing that their ids,
 * say (exact pixels, our own bytes). Tiny streams written by the
 * test, segment by segment, give each of the decoder's refusals with its
 * reason, and an 8x8 grey picture of 128s. Files cut short inside or after a
 * scan's coded data give the picture so far, whatever the zeros after the
 * data's end decode as (a progressive and a baseline stream of our own, and
 * base444.jpg without its EOI, exactly the whole file's pixels); prog420.jpg
 * cut inside a scan header is refused. An RST met early, after the zeros
 * given before it pass 64 bytes, ends its interval, not the scan (a 128x8
 * stream of our own: the second interval's blocks are exact). Then damaged
 * data: every fixture cut at every length, bytes changed at random, absurd
 * sizes: the decoder must return (a picture, or an error with its reason),
 * never crash (an address-sanitizer build makes this a memory check too).
 *
 *   jpegtest                          (JPEGTEST_ROUNDS: random changes a file, 3000)
 *   jpegtest <file.jpg> <file.ppm>... a JPEG against a reference decode, and its time
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/jpeg.h"

static int checks, failures;
#include "test/check.h"

static uint8_t* readFile(const char* name, size_t* n) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/port/src/gpu/test/jpeg/%s", XG_ROOT, name);
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* data = malloc(size > 0 ? (size_t)size : 1);
    *n = data != NULL ? fread(data, 1, (size_t)size, f) : 0;
    fclose(f);
    return data;
}

/* A binary PPM (P6) or PGM (P5) as RGB. */
static uint8_t* readPnm(const char* name, int* w, int* h) {
    size_t n = 0;
    uint8_t* f = readFile(name, &n);
    if (f == NULL) {
        return NULL;
    }
    int maxv = 0, used = 0;
    char kind = 0;
    if (sscanf((const char*)f, "P%c %d %d %d%n", &kind, w, h, &maxv, &used) != 4 || maxv != 255) {
        free(f);
        return NULL;
    }
    const uint8_t* px = f + used + 1;
    int ch = kind == '6' ? 3 : 1;
    if ((size_t)(used + 1) + (size_t)*w * *h * ch > n) {
        free(f);
        return NULL;
    }
    uint8_t* rgb = malloc((size_t)*w * *h * 3);
    for (int i = 0; i < *w * *h; i++) {
        for (int c = 0; c < 3; c++) {
            rgb[i * 3 + c] = px[i * ch + (ch == 3 ? c : 0)];
        }
    }
    free(f);
    return rgb;
}

static void known(const char* jpg, const char* ref) {
    size_t n = 0;
    uint8_t* data = readFile(jpg, &n);
    int rw = 0, rh = 0, w = 0, h = 0;
    uint8_t* want = readPnm(ref, &rw, &rh);
    char err[256];
    uint8_t* got = data != NULL ? jpegDecode(data, n, &w, &h, 8192, 1u << 26, err, sizeof(err)) : NULL;
    EXPECTF(got != NULL && want != NULL && w == rw && h == rh, "%s: %s", jpg, got ? "size" : err);
    if (got != NULL && want != NULL && w == rw && h == rh) {
        int worst = 0;
        long sum = 0;
        for (int i = 0; i < w * h; i++) {
            for (int c = 0; c < 3; c++) {
                int dd = abs(got[i * 4 + c] - want[i * 3 + c]);
                worst = dd > worst ? dd : worst;
                sum += dd;
            }
            EXPECT(got[i * 4 + 3] == 255);
        }
        EXPECTF(worst <= 3, "%s: off by up to %d from djpeg (mean %.2f)", jpg, worst, (double)sum / (w * h * 3));
        printf("jpegtest: %-14s %dx%d, within %d of djpeg (mean %.3f)\n", jpg, w, h, worst,
               (double)sum / (w * h * 3));
    }
    free(got);
    free(want);
    free(data);
}

static uint32_t rng = 12345;
static uint32_t next(void) {
    rng = rng * 1103515245u + 12345u;
    return rng >> 8;
}

/* Damaged data: decoded or refused with a reason, never a crash; any picture
 * has its size. */
static void damaged(const char* jpg) {
    size_t n = 0;
    uint8_t* data = readFile(jpg, &n);
    EXPECT(data != NULL);
    if (data == NULL) {
        return;
    }
    char err[256];
    int w, h, pictures = 0, errors = 0;
    for (size_t cut = 0; cut <= n; cut++) {
        uint8_t* copy = malloc(cut ? cut : 1);
        memcpy(copy, data, cut);
        uint8_t* px = jpegDecode(copy, cut, &w, &h, 8192, 1u << 26, err, sizeof(err));
        EXPECTF(px != NULL || err[0] != '\0', "%s cut to %zu bytes: refused without a reason", jpg, cut);
        if (px != NULL) {
            EXPECT(w > 0 && h > 0 && w <= 8192 && h <= 8192);
        }
        pictures += px != NULL;
        errors += px == NULL && err[0] != '\0';
        free(px);
        free(copy);
    }
    uint8_t* copy = malloc(n);
    const char* r = getenv("JPEGTEST_ROUNDS"); /* more, by hand (an address-sanitizer build) */
    int rounds = r != NULL ? atoi(r) : 3000;
    for (int round = 0; round < rounds; round++) {
        memcpy(copy, data, n);
        int changes = 1 + (int)(next() % 8);
        for (int k = 0; k < changes; k++) {
            copy[next() % n] = (uint8_t)next();
        }
        uint8_t* px = jpegDecode(copy, n, &w, &h, 8192, 1u << 26, err, sizeof(err));
        EXPECTF(px != NULL || err[0] != '\0', "%s, round %d: refused without a reason", jpg, round);
        if (px != NULL) {
            EXPECT(w > 0 && h > 0 && w <= 8192 && h <= 8192);
            pictures++;
        } else {
            errors += err[0] != '\0';
        }
        free(px);
    }
    free(copy);
    free(data);
    EXPECT(errors > 0);
    printf("jpegtest: %-14s damaged: %d pictures, %d refused, no crash\n", jpg, pictures, errors);
}

/* T.81 B.2.2 (Tqi): a component's quantization table is installed by the time
 * its scans are decoded, and its destination may take a new table once they
 * are done. Our own bytes: 8x8, components 'R', 'G', 'B' (shown directly),
 * each 1x1 with table 0; DC table 0 has one code, '0', for category 4, and AC
 * table 0 one code, '0', for EOB, so a scan's byte 7B (0 1111 0 11) is a DC of
 * 15 and nothing else, every sample 15 * q / 8 + 128 (A.3.3: S00 / 8, then the
 * level shift). */
static size_t requantHead(uint8_t* o) {
    static const uint8_t head[] = {
        /* SOI */
        0xFF, 0xD8,
        /* DHT: DC 0, one code of length 1 for category 4; AC 0, one for EOB */
        0xFF, 0xC4, 0x00, 0x26, //
        0x00, 1, 0, 0, 0, 0, /* 5 */ 0, 0, 0, 0, 0, /* 10 */ 0, 0, 0, 0, 0, /* 15 */ 0, 0x04, //
        0x10, 1, 0, 0, 0, 0, /* 5 */ 0, 0, 0, 0, 0, /* 10 */ 0, 0, 0, 0, 0, /* 15 */ 0, 0x00, //
        /* SOF0: 8-bit samples, 8 lines of 8, three components 1x1 with table 0 */
        0xFF, 0xC0, 0x00, 0x11, 8, 0x00, 8, 0x00, 8, 3, //
        'R', 0x11, 0, 'G', 0x11, 0, 'B', 0x11, 0,
    };
    memcpy(o, head, sizeof(head));
    return sizeof(head);
}

static size_t requantDqt(uint8_t* o, size_t n, uint8_t q) {
    static const uint8_t seg[] = {0xFF, 0xDB, 0x00, 0x43, 0x00}; /* 8-bit, destination 0 */
    memcpy(o + n, seg, sizeof(seg));
    memset(o + n + sizeof(seg), q, 64);
    return n + sizeof(seg) + 64;
}

static size_t requantScan(uint8_t* o, size_t n, uint8_t id) {
    const uint8_t seg[] = {0xFF, 0xDA, 0x00, 0x08, 1, id, 0x00, 0, 63, 0x00, 0x7B}; /* one component, its data */
    memcpy(o + n, seg, sizeof(seg));
    return n + sizeof(seg);
}

static size_t requantEnd(uint8_t* o, size_t n) {
    o[n] = 0xFF;
    o[n + 1] = 0xD9;
    return n + 2;
}

static void requantized(void) {
    uint8_t f[512];
    char err[256];
    int w = 0, h = 0;
    /* q = 8 for R's scan, then q = 16 into the same destination for G's and
     * B's: R 15 * 8 / 8 + 128 = 143, G and B 15 * 16 / 8 + 128 = 158 */
    size_t n = requantHead(f);
    n = requantDqt(f, n, 8);
    n = requantScan(f, n, 'R');
    n = requantDqt(f, n, 16);
    n = requantScan(f, n, 'G');
    n = requantScan(f, n, 'B');
    n = requantEnd(f, n);
    uint8_t* px = jpegDecode(f, n, &w, &h, 8192, 1u << 26, err, sizeof(err));
    int same = px != NULL && w == 8 && h == 8;
    for (int i = 0; same && i < 64; i++) {
        same = px[i * 4] == 143 && px[i * 4 + 1] == 158 && px[i * 4 + 2] == 158 && px[i * 4 + 3] == 255;
    }
    EXPECTF(same, "a DQT between scans: %s (%d,%d,%d), want (143,158,158) everywhere", px != NULL ? "got" : err,
            px != NULL ? px[0] : -1, px != NULL ? px[1] : -1, px != NULL ? px[2] : -1);
    printf("jpegtest: a DQT between scans: %s (%d,%d,%d)\n", px != NULL ? "decoded" : err, px != NULL ? px[0] : -1,
           px != NULL ? px[1] : -1, px != NULL ? px[2] : -1);
    free(px);
    /* no table at all: refused, as before */
    n = requantHead(f);
    n = requantScan(f, n, 'R');
    n = requantScan(f, n, 'G');
    n = requantScan(f, n, 'B');
    n = requantEnd(f, n);
    px = jpegDecode(f, n, &w, &h, 8192, 1u << 26, err, sizeof(err));
    EXPECTF(px == NULL && strstr(err, "quantization table is not defined") != NULL, "no DQT: %s",
            px != NULL ? "decoded" : err);
    free(px);
    /* R scanned before its table is installed: refused, though a DQT follows */
    n = requantHead(f);
    n = requantScan(f, n, 'R');
    n = requantDqt(f, n, 16);
    n = requantScan(f, n, 'G');
    n = requantScan(f, n, 'B');
    n = requantEnd(f, n);
    px = jpegDecode(f, n, &w, &h, 8192, 1u << 26, err, sizeof(err));
    EXPECTF(px == NULL && strstr(err, "quantization table is not defined") != NULL, "a DQT after R's scan: %s",
            px != NULL ? "decoded" : err);
    free(px);
}

/* Streams written here, segment by segment (T.81 B.1.1: FF and a marker code,
 * then, for all but SOI, EOI and RSTn, a two-byte length that counts itself
 * and the body). */
typedef struct {
    uint8_t b[256];
    size_t n;
} Stream;

static void put(Stream* s, const uint8_t* p, size_t k) {
    if (s->n + k > sizeof(s->b)) {
        failures++;
        fprintf(stderr, "jpegtest: a test stream longer than its buffer\n");
        return;
    }
    if (k > 0) {
        memcpy(s->b + s->n, p, k);
        s->n += k;
    }
}

/* raw bytes; a segment with its length */
#define RAW(s, ...) put((s), (const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))
#define SEG(s, marker, ...)                                                                                            \
    segment((s), (marker), (const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))

static void segment(Stream* s, uint8_t marker, const uint8_t* body, size_t k) {
    RAW(s, 0xFF, marker, (uint8_t)((k + 2) >> 8), (uint8_t)(k + 2));
    put(s, body, k);
}

/* SOI, starting the stream over */
static void soi(Stream* s) {
    s->n = 0;
    RAW(s, 0xFF, 0xD8);
}

static void eoi(Stream* s) {
    RAW(s, 0xFF, 0xD9);
}

/* DQT: Pq << 4 | Tq, then 64 entries of 1 */
static void dqt(Stream* s, uint8_t pqtq) {
    uint8_t body[65];
    body[0] = pqtq;
    memset(body + 1, 1, 64);
    segment(s, 0xDB, body, sizeof(body));
}

/* DHT: one table, Tc << 4 | Th, of `codes` (at most 4) codes of length 1, for
 * the symbols first, first + 1, ... */
static void dht(Stream* s, uint8_t tcth, int codes, uint8_t first) {
    uint8_t body[17 + 4] = {tcth, (uint8_t)codes};
    for (int i = 0; i < codes; i++) {
        body[17 + i] = (uint8_t)(first + i);
    }
    segment(s, 0xC4, body, 17 + (size_t)codes);
}

/* SOFn: 8-bit samples, `lines` lines of 8, nf (at most 4) components, each
 * id, H << 4 | V, Tq */
static void sof(Stream* s, uint8_t marker, uint16_t lines, uint8_t nf, const uint8_t* comps) {
    uint8_t body[6 + 3 * 4] = {8, (uint8_t)(lines >> 8), (uint8_t)lines, 0, 8, nf};
    memcpy(body + 6, comps, 3u * nf);
    segment(s, marker, body, 6 + 3u * nf);
}

/* SOS: ns (1 to 4) components, each id, Td << 4 | Ta; then Ss, Se, Ah << 4 | Al */
static void sos(Stream* s, uint8_t ns, const uint8_t* comps, uint8_t ss, uint8_t se, uint8_t ahal) {
    uint8_t body[1 + 2 * 4 + 3] = {ns};
    memcpy(body + 1, comps, 2u * ns);
    body[1 + 2 * ns] = ss;
    body[2 + 2 * ns] = se;
    body[3 + 2 * ns] = ahal;
    segment(s, 0xDA, body, 4 + 2u * ns);
}

/* component 1: 1x1, table 0; scanned with DC and AC table 0 */
static const uint8_t grey[] = {1, 0x11, 0};
static const uint8_t greyScan[] = {1, 0x00};

/* SOI, table 0 of 1s, DC table 0 of one code ('0': category 0, a difference of
 * 0), AC table 0 of one ('0': EOB), then an 8x8 frame of nf components */
static void head(Stream* s, uint8_t marker, uint8_t nf, const uint8_t* comps) {
    soi(s);
    dqt(s, 0x00);
    dht(s, 0x00, 1, 0x00);
    dht(s, 0x10, 1, 0x00);
    sof(s, marker, 8, nf, comps);
}

static void refused(const Stream* s, const char* what, const char* reason) {
    char err[256];
    int w = 0, h = 0;
    uint8_t* px = jpegDecode(s->b, s->n, &w, &h, 8192, 1u << 26, err, sizeof(err));
    EXPECTF(px == NULL && strstr(err, reason) != NULL, "%s: %s, want \"%s\"", what, px != NULL ? "decoded" : err,
            reason);
    free(px);
}

/* Three components shown as they are (RGB) or converted from YCbCr: an Adobe
 * APP14 marker decides (Adobe Technical Note 5116: "Adobe", a 2-byte version,
 * 2-byte flags0 and flags1, then the transform, 0 for none, 1 for YCbCr), and
 * without one, ids 'R', 'G', 'B' are RGB (a common convention) and any others
 * YCbCr (JFIF). Our own bytes: 8x8, three 1x1 components with table 0, all 8s;
 * DC table 0 has one code, '0', for category 4, and AC table 0 one, '0', for
 * EOB. One interleaved scan, its one MCU's data 79 03 BF:
 *   0 1111 0   the first component: category 4, bits 1111, a DC of 15; EOB
 *   0 1000 0   the second: bits 1000, 8; EOB
 *   0 0111 0   the third: bits 0111, a leading 0, so 7 - 15 = -8 (F.2.2.1); EOB
 *   11111      fill
 * so the planes are 15 * 8 / 8 + 128 = 143, 136 and 120 (A.3.3: S00 / 8, then
 * the level shift). As Y, Cb, Cr (JFIF): R = 143 + 1.402 * -8 = 131.8, G =
 * 143 - 0.344136 * 8 - 0.714136 * -8 = 146.0, B = 143 + 1.772 * 8 = 157.2. */
static void colourSpace(void) {
    static const struct {
        const char* what;
        uint8_t id[3];
        int adobe; /* the APP14 transform, or -1 for no marker */
        uint8_t want[3];
    } cases[] = {
        {"ids R, G, B, no Adobe marker", {'R', 'G', 'B'}, -1, {143, 136, 120}},
        {"ids 1, 2, 3, Adobe transform 0", {1, 2, 3}, 0, {143, 136, 120}},
        {"ids 1, 2, 3, no Adobe marker", {1, 2, 3}, -1, {132, 146, 157}},
        {"ids R, G, B, Adobe transform 1", {'R', 'G', 'B'}, 1, {132, 146, 157}},
    };
    for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        const uint8_t* id = cases[k].id;
        const uint8_t* want = cases[k].want;
        Stream s = {{0}, 0};
        soi(&s);
        if (cases[k].adobe >= 0) {
            /* version 100, no flags, the transform */
            SEG(&s, 0xEE, 'A', 'd', 'o', 'b', 'e', 0x00, 0x64, 0x00, 0x00, 0x00, 0x00, (uint8_t)cases[k].adobe);
        }
        uint8_t q[65] = {0x00}; /* 8-bit, destination 0 */
        memset(q + 1, 8, 64);
        segment(&s, 0xDB, q, sizeof(q));
        dht(&s, 0x00, 1, 0x04);
        dht(&s, 0x10, 1, 0x00);
        sof(&s, 0xC0, 8, 3, (const uint8_t[]){id[0], 0x11, 0, id[1], 0x11, 0, id[2], 0x11, 0});
        sos(&s, 3, (const uint8_t[]){id[0], 0x00, id[1], 0x00, id[2], 0x00}, 0, 63, 0x00);
        RAW(&s, 0x79, 0x03, 0xBF);
        eoi(&s);
        char err[256];
        int w = 0, h = 0;
        uint8_t* px = jpegDecode(s.b, s.n, &w, &h, 8192, 1u << 26, err, sizeof(err));
        int same = px != NULL && w == 8 && h == 8;
        for (int i = 0; same && i < 64; i++) {
            same = px[i * 4] == want[0] && px[i * 4 + 1] == want[1] && px[i * 4 + 2] == want[2] && px[i * 4 + 3] == 255;
        }
        EXPECTF(same, "%s: %s (%d,%d,%d,%d), want (%d,%d,%d,255) everywhere", cases[k].what, px != NULL ? "got" : err,
                px != NULL ? px[0] : -1, px != NULL ? px[1] : -1, px != NULL ? px[2] : -1, px != NULL ? px[3] : -1,
                want[0], want[1], want[2]);
        printf("jpegtest: %s: %s (%d,%d,%d)\n", cases[k].what, px != NULL ? "decoded" : err, px != NULL ? px[0] : -1,
               px != NULL ? px[1] : -1, px != NULL ? px[2] : -1);
        free(px);
    }
}

/* Every refusal the segments and the coded data can give (not out of memory,
 * nor "too large", checked in main), each on its own stream; and the same
 * builder's valid 8x8 grey picture. */
static void refusals(void) {
    static const uint8_t three[] = {1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0};
    Stream s = {{0}, 0};

    /* a valid picture: one block, the data byte 00 a DC of 0 and EOB, so every
     * sample is the level shift, 128 */
    head(&s, 0xC0, 1, grey);
    sos(&s, 1, greyScan, 0, 63, 0x00);
    RAW(&s, 0x00);
    eoi(&s);
    char err[256];
    int w = 0, h = 0;
    uint8_t* px = jpegDecode(s.b, s.n, &w, &h, 8192, 1u << 26, err, sizeof(err));
    int flat = px != NULL && w == 8 && h == 8;
    for (int i = 0; flat && i < 64; i++) {
        flat = px[i * 4] == 128 && px[i * 4 + 1] == 128 && px[i * 4 + 2] == 128 && px[i * 4 + 3] == 255;
    }
    EXPECTF(flat, "an 8x8 grey stream: %s %dx%d (%d), want 8x8 of 128", px != NULL ? "got" : err, w, h,
            px != NULL ? px[0] : -1);
    free(px);

    /* the file */
    s.n = 0;
    RAW(&s, 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A);
    refused(&s, "PNG bytes", "not a JPEG file");
    soi(&s);
    RAW(&s, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F');
    refused(&s, "a segment longer than the data", "a marker segment runs past the end");
    soi(&s);
    RAW(&s, 0xFF, 0xFE, 0x00, 0x01, 0x00);
    refused(&s, "a segment length of 1", "a marker segment runs past the end");
    soi(&s);
    eoi(&s);
    refused(&s, "SOI, EOI", "no frame");
    head(&s, 0xC0, 1, grey);
    eoi(&s);
    refused(&s, "a frame and no scan", "no scan");

    /* frame headers */
    head(&s, 0xC0, 1, grey);
    sof(&s, 0xC0, 8, 1, grey);
    refused(&s, "two SOFs", "more than one frame");
    soi(&s);
    SEG(&s, 0xC0, 8, 0, 8, 0, 8);
    refused(&s, "a SOF of 5 bytes", "a frame header cut short");
    soi(&s);
    SEG(&s, 0xC0, 8, 0, 8, 0, 8, 3, 1, 0x11, 0);
    refused(&s, "a SOF of 3 components with 1 given", "a frame header cut short");
    soi(&s);
    SEG(&s, 0xC0, 12, 0, 8, 0, 8, 1, 1, 0x11, 0);
    refused(&s, "12-bit samples", "12-bit samples are not supported");
    soi(&s);
    sof(&s, 0xC0, 8, 4, (const uint8_t[]){1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0, 4, 0x11, 0});
    refused(&s, "4 components", "four components (CMYK) are not supported");
    soi(&s);
    sof(&s, 0xC0, 8, 2, three);
    refused(&s, "2 components", "2 components");
    soi(&s);
    sof(&s, 0xC0, 0, 1, grey);
    refused(&s, "height 0", "no size");
    soi(&s);
    sof(&s, 0xC0, 8, 1, (const uint8_t[]){1, 0x51, 0});
    refused(&s, "sampling 5x1", "a component with sampling 5x1 or table 0");
    soi(&s);
    sof(&s, 0xC0, 8, 1, (const uint8_t[]){1, 0x11, 4});
    refused(&s, "Tq 4", "a component with sampling 1x1 or table 4");
    soi(&s);
    sof(&s, 0xC0, 8, 3, (const uint8_t[]){1, 0x11, 0, 2, 0x11, 0, 1, 0x11, 0});
    refused(&s, "component id 1 twice", "two components with id 1");
    soi(&s);
    sof(&s, 0xC3, 8, 1, grey);
    refused(&s, "SOF3", "lossless or hierarchical JPEG (SOF3) is not supported");
    soi(&s);
    sof(&s, 0xC9, 8, 1, grey);
    refused(&s, "SOF9", "arithmetic-coded JPEG is not supported");

    /* tables, restart interval, DNL */
    soi(&s);
    dht(&s, 0x00, 3, 0);
    refused(&s, "3 codes of length 1", "a Huffman table with more codes than its lengths allow");
    soi(&s);
    SEG(&s, 0xC4, 0x00, 1, 0, 0);
    refused(&s, "a DHT of 4 bytes", "a Huffman table cut short");
    soi(&s);
    dht(&s, 0x20, 1, 0);
    refused(&s, "DHT class 2", "a bad Huffman table");
    soi(&s);
    dqt(&s, 0x20);
    refused(&s, "DQT precision 2", "a bad quantization table");
    soi(&s);
    SEG(&s, 0xDB, 0x00, 1, 1, 1);
    refused(&s, "a DQT of 3 entries", "a bad quantization table");
    head(&s, 0xC0, 1, grey);
    segment(&s, 0xDD, NULL, 0);
    refused(&s, "DRI with no body", "a restart interval cut short");
    head(&s, 0xC0, 1, grey);
    SEG(&s, 0xDC, 0x00, 0x08);
    refused(&s, "DNL", "a height given later (DNL) is not supported");

    /* scan headers */
    soi(&s);
    dqt(&s, 0x00);
    dht(&s, 0x00, 1, 0x00);
    dht(&s, 0x10, 1, 0x00);
    sos(&s, 1, greyScan, 0, 63, 0x00);
    refused(&s, "SOS before SOF", "a scan before the frame header");
    head(&s, 0xC0, 1, grey);
    segment(&s, 0xDA, NULL, 0);
    refused(&s, "SOS with no body", "a scan header cut short");
    head(&s, 0xC0, 1, grey);
    SEG(&s, 0xDA, 0, 0, 63, 0x00);
    refused(&s, "SOS Ns 0", "a bad scan header");
    head(&s, 0xC0, 1, grey);
    sos(&s, 1, (const uint8_t[]){9, 0x00}, 0, 63, 0x00);
    refused(&s, "SOS of component 9", "a scan of an unknown or repeated component 9");
    head(&s, 0xC0, 3, three);
    sos(&s, 2, (const uint8_t[]){1, 0x00, 1, 0x00}, 0, 63, 0x00);
    refused(&s, "SOS of component 1 twice", "a scan of an unknown or repeated component 1");
    head(&s, 0xC0, 1, grey);
    sos(&s, 1, (const uint8_t[]){1, 0x40}, 0, 63, 0x00);
    refused(&s, "SOS table selector 4", "a scan with Huffman table 4/0");
    head(&s, 0xC2, 1, grey);
    sos(&s, 1, greyScan, 0, 5, 0x00);
    refused(&s, "progressive Ss 0, Se 5", "a bad progressive scan (0-5, 0/0)");
    head(&s, 0xC0, 3, (const uint8_t[]){1, 0x22, 0, 2, 0x22, 0, 3, 0x22, 0});
    sos(&s, 3, (const uint8_t[]){1, 0x00, 2, 0x00, 3, 0x00}, 0, 63, 0x00);
    refused(&s, "three 2x2 components in one scan", "an MCU of 12 blocks (at most 10)");
    soi(&s);
    dqt(&s, 0x00);
    dht(&s, 0x00, 1, 0x00);
    sof(&s, 0xC0, 8, 1, grey);
    sos(&s, 1, greyScan, 0, 63, 0x00);
    refused(&s, "no AC table 0", "a scan with a Huffman table not defined");
    soi(&s);
    dht(&s, 0x00, 1, 0x00);
    dht(&s, 0x10, 1, 0x00);
    sof(&s, 0xC0, 8, 1, grey);
    sos(&s, 1, greyScan, 0, 63, 0x00);
    RAW(&s, 0x00);
    eoi(&s);
    refused(&s, "no DQT, at the scan", "a component's quantization table is not defined");
    /* components 2 and 3 take table 1, never defined, and are never scanned:
     * refused when the picture is built */
    head(&s, 0xC0, 3, (const uint8_t[]){1, 0x11, 0, 2, 0x11, 1, 3, 0x11, 1});
    sos(&s, 1, greyScan, 0, 63, 0x00);
    RAW(&s, 0x00);
    eoi(&s);
    refused(&s, "no DQT, at the picture", "a component's quantization table is not defined");

    /* coded data */
    head(&s, 0xC0, 1, grey);
    sos(&s, 1, greyScan, 0, 63, 0x00);
    RAW(&s, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00); /* all ones, stuffed */
    eoi(&s);
    refused(&s, "all-ones data", "damaged coded data (a code no table has)");
    /* AC table 0's one code is for 0xF1 (15 zeros, then a 1-bit value): from
     * all-zero data, the fourth lands at 64 */
    soi(&s);
    dqt(&s, 0x00);
    dht(&s, 0x00, 1, 0x00);
    dht(&s, 0x10, 1, 0xF1);
    sof(&s, 0xC0, 8, 1, grey);
    sos(&s, 1, greyScan, 0, 63, 0x00);
    RAW(&s, 0x00, 0x00, 0x00, 0x00);
    eoi(&s);
    refused(&s, "a run past the block", "damaged coded data (past the block's end)");
    /* the same code in a progressive band 1-5: the first lands at 16 */
    soi(&s);
    dqt(&s, 0x00);
    dht(&s, 0x10, 1, 0xF1);
    sof(&s, 0xC2, 8, 1, grey);
    sos(&s, 1, greyScan, 1, 5, 0x00);
    RAW(&s, 0x00, 0x00, 0x00, 0x00);
    eoi(&s);
    refused(&s, "a run past the band", "damaged coded data (past the band's end)");
}

/* Files cut short. Inside or after a scan's coded data, sequential or
 * progressive: the picture so far, whichever symbol the zeros given after the
 * data's end decode as (a run past the block's or band's end too, not only a
 * code no table has). Inside a marker segment's body: refused.
 *
 * Our own bytes, a progressive 8x8 grey picture: table 0 of 1s; DC table 0
 * has one code, '0', for category 4; AC table 0 two of length 1, '0' for 0x11
 * (a run of 1, then a 1-bit value) and '1' for EOB. A DC-first scan, its byte
 * 7B (0 1111 011) a DC of 15; an AC-first scan of 1-63, its byte 7F (0 1 1
 * 1111) 0x11, a value of 1 at k = 2, then EOB. Cut with none of the AC data,
 * the zeros decode as 0x11 again and again, each a run of 1 with a value of
 * -1, until the run from 63 lands at 64. Its baseline twin: AC table 0's one
 * code, '0', for 0xF1 (15 zeros, then a 1-bit value), cut right after the scan
 * header: the fourth run lands at 64. */
static void truncated(void) {
    Stream s = {{0}, 0};
    char err[256];
    int w = 0, h = 0;
    soi(&s);
    dqt(&s, 0x00);
    dht(&s, 0x00, 1, 0x04);
    SEG(&s, 0xC4, 0x10, 2, 0, 0, 0, 0, /* 5 */ 0, 0, 0, 0, 0, /* 10 */ 0, 0, 0, 0, 0, /* 15 */ 0, 0x11, 0x00);
    sof(&s, 0xC2, 8, 1, grey);
    sos(&s, 1, greyScan, 0, 0, 0x00);
    RAW(&s, 0x7B);
    sos(&s, 1, greyScan, 1, 63, 0x00);
    size_t acData = s.n; /* the AC scan's header ends here */
    RAW(&s, 0x7F);
    eoi(&s);
    uint8_t* full = jpegDecode(s.b, s.n, &w, &h, 8192, 1u << 26, err, sizeof(err));
    EXPECTF(full != NULL && w == 8 && h == 8, "a progressive 8x8 stream: %s %dx%d", full != NULL ? "got" : err, w, h);
    int pictures = 0;
    for (size_t cut = acData; cut <= s.n; cut++) {
        w = h = 0;
        uint8_t* px = jpegDecode(s.b, cut, &w, &h, 8192, 1u << 26, err, sizeof(err));
        EXPECTF(px != NULL && w == 8 && h == 8, "a progressive 8x8 stream cut to %zu of %zu bytes: %s %dx%d", cut, s.n,
                px != NULL ? "got" : err, w, h);
        /* with all of its AC data, without the EOI: all of the picture */
        if (cut > acData && px != NULL && full != NULL && w == 8 && h == 8) {
            EXPECTF(memcmp(px, full, 8 * 8 * 4) == 0, "a progressive 8x8 stream cut to %zu of %zu bytes: other pixels",
                    cut, s.n);
        }
        pictures += px != NULL && w == 8 && h == 8;
        free(px);
    }
    printf("jpegtest: a progressive 8x8 cut at %zu to %zu bytes: %d of %zu pictures\n", acData, s.n, pictures,
           s.n - acData + 1);
    free(full);

    soi(&s);
    dqt(&s, 0x00);
    dht(&s, 0x00, 1, 0x00);
    dht(&s, 0x10, 1, 0xF1);
    sof(&s, 0xC0, 8, 1, grey);
    sos(&s, 1, greyScan, 0, 63, 0x00);
    w = h = 0;
    uint8_t* px = jpegDecode(s.b, s.n, &w, &h, 8192, 1u << 26, err, sizeof(err));
    EXPECTF(px != NULL && w == 8 && h == 8, "a baseline 8x8 stream cut after its scan header: %s %dx%d",
            px != NULL ? "got" : err, w, h);
    printf("jpegtest: a baseline 8x8 cut after its scan header: %s\n", px != NULL ? "decoded" : err);
    free(px);

    /* base444.jpg without its EOI: exactly the whole file's pixels */
    size_t n = 0;
    uint8_t* data = readFile("base444.jpg", &n);
    int ends = data != NULL && n >= 2 && data[n - 2] == 0xFF && data[n - 1] == 0xD9;
    EXPECTF(ends, "base444.jpg: not there, or no EOI at its end");
    int fw = 0, fh = 0;
    uint8_t* whole = ends ? jpegDecode(data, n, &fw, &fh, 8192, 1u << 26, err, sizeof(err)) : NULL;
    EXPECTF(whole != NULL, "base444.jpg: %s", err);
    err[0] = '\0';
    w = h = 0;
    px = ends ? jpegDecode(data, n - 2, &w, &h, 8192, 1u << 26, err, sizeof(err)) : NULL;
    EXPECTF(px != NULL && whole != NULL && w == fw && h == fh && memcmp(px, whole, (size_t)w * h * 4) == 0,
            "base444.jpg without its EOI: %s", px == NULL ? err : "other pixels than the whole file's");
    printf("jpegtest: base444.jpg without its EOI: %s\n",
           px == NULL ? err : whole != NULL && w == fw && h == fh && memcmp(px, whole, (size_t)w * h * 4) == 0
                                  ? "the whole file's pixels"
                                  : "other pixels");
    free(px);
    free(whole);
    free(data);

    /* prog420.jpg cut at byte 330: after one complete scan (its first SOS at
     * 232, a DHT at 293), inside the second SOS header (at 326, its length
     * read, none of its body) */
    data = readFile("prog420.jpg", &n);
    int sos2 = data != NULL && n > 330 && data[326] == 0xFF && data[327] == 0xDA;
    EXPECTF(sos2, "prog420.jpg: not there, or no SOS at 326");
    err[0] = '\0';
    px = sos2 ? jpegDecode(data, 330, &w, &h, 8192, 1u << 26, err, sizeof(err)) : NULL;
    EXPECTF(sos2 && px == NULL && strstr(err, "runs past the end") != NULL,
            "prog420.jpg cut at 330, inside a scan header: %s, want \"runs past the end\"",
            px != NULL ? "decoded" : err);
    printf("jpegtest: prog420.jpg cut at 330, inside a scan header: %s\n", px != NULL ? "decoded" : err);
    free(px);
    free(data);
}

/* An RST met early in a short interval: the zeros given before it end that
 * interval, not the scan. Our own bytes, a 128x8 grey picture (16 blocks),
 * table 0 with 8 for the DC and 1s for the rest, a restart interval of 8
 * blocks (DRI). DC table 0 has two codes of length 1, '0' for category 0 and
 * '1' for category 4; AC table 0 two, '0' for 0x01 (no run, a 1-bit value)
 * and '1' for EOB. The first interval has no data, RST0 right after the scan
 * header: the zeros given decode as category 0, then 63 values of -1, 127
 * bits a block, past 64 bytes by its fifth block. The second interval's data
 * FD 55 5F:
 *   1 1111 1   category 4, bits 1111, a DC of 15; EOB
 *   01 x 7     a difference of 0, EOB: seven more blocks of 15
 *   1111       fill
 * so blocks 8-15 (x >= 64) are 15 * 8 / 8 + 128 = 143. */
static void restartPadding(void) {
    Stream s = {{0}, 0};
    char err[256];
    int w = 0, h = 0;
    uint8_t q[65];
    soi(&s);
    q[0] = 0x00;
    memset(q + 1, 1, 64);
    q[1] = 8;
    segment(&s, 0xDB, q, sizeof(q));
    SEG(&s, 0xC4, 0x00, 2, 0, 0, 0, 0, /* 5 */ 0, 0, 0, 0, 0, /* 10 */ 0, 0, 0, 0, 0, /* 15 */ 0, 0x00, 0x04);
    SEG(&s, 0xC4, 0x10, 2, 0, 0, 0, 0, /* 5 */ 0, 0, 0, 0, 0, /* 10 */ 0, 0, 0, 0, 0, /* 15 */ 0, 0x01, 0x00);
    SEG(&s, 0xC0, 8, 0, 8, 0, 128, 1, 1, 0x11, 0);
    SEG(&s, 0xDD, 0, 8);
    sos(&s, 1, greyScan, 0, 63, 0x00);
    RAW(&s, 0xFF, 0xD0, 0xFD, 0x55, 0x5F);
    eoi(&s);
    uint8_t* px = jpegDecode(s.b, s.n, &w, &h, 8192, 1u << 26, err, sizeof(err));
    EXPECTF(px != NULL && w == 128 && h == 8, "a 128x8 stream, RST0 right after its scan header: %s %dx%d",
            px != NULL ? "got" : err, w, h);
    int wrong = 0, first = -1, at = -1;
    if (px != NULL && w == 128 && h == 8) {
        for (int k = 0; k < 128 * 8; k++) {
            if (k % 128 < 64) {
                continue;
            }
            for (int c = 0; c < 3; c++) {
                if (px[k * 4 + c] != 143) {
                    if (wrong++ == 0) {
                        first = px[k * 4 + c];
                        at = k % 128;
                    }
                }
            }
        }
        EXPECTF(wrong == 0, "a 128x8 stream, RST0 first: %d samples at x >= 64 not 143 (%d at x %d)", wrong, first,
                at);
    }
    printf("jpegtest: a 128x8 stream, RST0 right after its scan header: %d samples at x >= 64 not 143\n", wrong);
    free(px);
}

#include <time.h>

int main(int argc, char** argv) {
    if (argc > 2) {
        /* pairs given by hand: decode time, worst difference */
        for (int i = 1; i + 1 < argc; i += 2) {
            FILE* f = fopen(argv[i], "rb");
            if (f == NULL) continue;
            fseek(f, 0, SEEK_END);
            long size = ftell(f);
            fseek(f, 0, SEEK_SET);
            uint8_t* data = malloc((size_t)size);
            size_t n = fread(data, 1, (size_t)size, f);
            fclose(f);
            char err[256];
            int w = 0, h = 0;
            struct timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            uint8_t* px = jpegDecode(data, n, &w, &h, 16384, 1u << 28, err, sizeof(err));
            clock_gettime(CLOCK_MONOTONIC, &t1);
            double ms = (double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;
            int worst = -1;
            double mean = 0;
            FILE* r = fopen(argv[i + 1], "rb");
            int rw = 0, rh = 0, maxv = 0;
            if (px != NULL && r != NULL && fscanf(r, "P6 %d %d %d", &rw, &rh, &maxv) == 3 && rw == w && rh == h) {
                fgetc(r);
                uint8_t* ref = malloc((size_t)w * h * 3);
                if (fread(ref, 1, (size_t)w * h * 3, r) == (size_t)w * h * 3) {
                    worst = 0;
                    for (long k = 0; k < (long)w * h; k++) {
                        for (int c = 0; c < 3; c++) {
                            int dd = abs(px[k * 4 + c] - ref[k * 3 + c]);
                            worst = dd > worst ? dd : worst;
                            mean += dd;
                        }
                    }
                    mean /= (double)w * h * 3;
                }
                free(ref);
            }
            if (r != NULL) fclose(r);
            printf("%s: %s %dx%d %.1f ms, worst %d mean %.4f\n", argv[i], px ? "ok" : err, w, h, ms, worst, mean);
            free(px);
            free(data);
        }
        return 0;
    }
    static const char* const kinds[][2] = {
        {"base444.jpg", "base444.ppm"}, {"base422.jpg", "base422.ppm"},   {"base420.jpg", "base420.ppm"},
        {"base411.jpg", "base411.ppm"}, {"gray.jpg", "gray.pgm"},         {"prog420.jpg", "prog420.ppm"},
        {"prog444.jpg", "prog444.ppm"}, {"rst420.jpg", "rst420.ppm"},     {"progrst.jpg", "progrst.ppm"},
        {"seqscans.jpg", "seqscans.ppm"},
    };
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        known(kinds[i][0], kinds[i][1]);
    }
    /* refused, with a reason */
    char err[256];
    int w, h;
    size_t n = 0;
    uint8_t* arith = readFile("arith.jpg", &n);
    EXPECT(arith != NULL && jpegDecode(arith, n, &w, &h, 8192, 1u << 26, err, sizeof(err)) == NULL &&
           strstr(err, "arithmetic") != NULL);
    free(arith);
    EXPECT(jpegDecode((const uint8_t*)"", 0, &w, &h, 8192, 1u << 26, err, sizeof(err)) == NULL && err[0] != '\0');
    EXPECT(jpegDecode((const uint8_t*)"\x89PNG", 4, &w, &h, 8192, 1u << 26, err, sizeof(err)) == NULL);
    /* a frame header claiming 65535 x 65535: refused before anything large is made */
    static const uint8_t huge[] = {0xFF, 0xD8, 0xFF, 0xC0, 0x00, 0x11, 8,    0xFF, 0xFF, 0xFF, 0xFF, 3, 1,
                                   0x11, 0,    2,    0x11, 0,    3,    0x11, 0,    0xFF, 0xD9};
    EXPECT(jpegDecode(huge, sizeof(huge), &w, &h, 8192, 1u << 26, err, sizeof(err)) == NULL &&
           strstr(err, "too large") != NULL);
    requantized();
    colourSpace();
    refusals();
    truncated();
    restartPadding();
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        damaged(kinds[i][0]);
    }
    printf("jpegtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
