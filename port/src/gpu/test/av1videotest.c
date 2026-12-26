/*
 * A movie video's frames (av1video.c) and what each costs the decoder: the
 * frames dav1d took and the times it was flushed, counted around its calls
 * (av1video.c is included below, whole).
 *
 * On test/movie/av1.webm (six solid colours, keyframes at 0 and 3): in order, a
 * frame sent for each; the last one again, the same bytes with nothing sent;
 * frame 0 after the end, again, and the one after it; over a keyframe, and back.
 *
 * On files written here, the same frames with a block of another kind after the
 * first one: a block without a picture, whose frame gives none, and the next
 * frame's picture, which the decoder has handed out by then, with nothing sent;
 * a damaged block, whose frame fails, and the next keyframe after it.
 *
 * A picture that is refused for its size is refused again with the same words.
 * Of the pictures dav1d hands out, one at most is held at a time, and none once
 * the video is closed.
 *
 * The colours, on pictures filled here without a decoder: the identity matrix's
 * planes are G, B and R; BT.601, BT.470BG, FCC, BT.709, BT.2020, SMPTE 240 and
 * unknown (taken for BT.601) give what ITU-T H.273 says, worked out here in
 * doubles, at 8, 10 and 12 bits, in limited and full range; 4:0:0 is grey whatever
 * its matrix says; and in 5 x 3 pictures of 4:2:0, 4:2:2 and 4:4:4 each pixel takes
 * its own chroma sample.
 *
 * A build without dav1d: no video opens, and the reason is given.
 *
 *   av1videotest   (its files go through av1videotest.webm in the current directory, removed again)
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/moviepack.h"
#include "gpu/webm.h"

#ifdef XG_HAVE_DAV1D
#include <dav1d/dav1d.h>

static int sent, flushed; /* the frames the decoder accepted, its flushes */
static int held;          /* the pictures it handed out that are not released */
static int tooWide;       /* they say they are wider than a movie pack's may be */
static int delayed;       /* exercise lookahead with the small fixture, too */

static int countedOpen(Dav1dContext** c, const Dav1dSettings* settings) {
    Dav1dSettings s = *settings;
    if (delayed) {
        s.max_frame_delay = 2;
    }
    return dav1d_open(c, &s);
}

static int countedSend(Dav1dContext* c, Dav1dData* in) {
    int r = dav1d_send_data(c, in);
    sent += r == 0;
    return r;
}

static void countedFlush(Dav1dContext* c) {
    flushed++;
    dav1d_flush(c);
}

static int countedGet(Dav1dContext* c, Dav1dPicture* out) {
    int r = dav1d_get_picture(c, out);
    if (r == 0) {
        held++;
        if (tooWide) {
            out->p.w = MOVIE_PACK_MAX_SIDE + 1;
        }
    }
    return r;
}

static void countedUnref(Dav1dPicture* p) {
    held -= p->data[0] != NULL;
    dav1d_picture_unref(p);
}

#define dav1d_open countedOpen
#define dav1d_send_data countedSend
#define dav1d_flush countedFlush
#define dav1d_get_picture countedGet
#define dav1d_picture_unref countedUnref
#endif

#include "../av1video.c"

static int checks, failures;
#include "test/check.h"

#define FIXTURE XG_ROOT "/port/src/gpu/test/movie/av1.webm"

#ifdef XG_HAVE_DAV1D

#define SCRATCH "av1videotest.webm"

enum { FRAMES = 6, WIDTH = 64, HEIGHT = 48 };

/* The fixture's colours, frame by frame (moviepacktest.c has the same) */
static const int colours[FRAMES][3] = {{200, 40, 10}, {10, 200, 40}, {40, 10, 200},
                                       {240, 240, 240}, {128, 64, 32}, {16, 128, 200}};

/* Frame i of v, asked for now: a picture of the fixture's size with the colour of
 * the fixture's frame `colour` in its middle, for `sends` frames sent and
 * `flushes` flushes. The picture (the caller frees it), NULL without a right one. */
static uint8_t* shows(MovieVideo* v, int i, int colour, int sends, int flushes, const char* what) {
    char err[256] = "";
    int w = 0, h = 0;
    sent = flushed = 0;
    uint8_t* px = movieVideoDecode(v, i, &w, &h, err, sizeof(err));
    int ok = px != NULL && w == WIDTH && h == HEIGHT;
    EXPECTF(ok, "%s: frame %d: %s, %d x %d, want a picture of %d x %d", what, i, px != NULL ? "a picture" : err, w, h,
            WIDTH, HEIGHT);
    if (ok) {
        const uint8_t* c = px + (HEIGHT / 2 * WIDTH + WIDTH / 2) * 4;
        const int* want = colours[colour];
        EXPECTF(abs(c[0] - want[0]) <= 12 && abs(c[1] - want[1]) <= 12 && abs(c[2] - want[2]) <= 12,
                "%s: frame %d: colour %d %d %d, want %d %d %d", what, i, c[0], c[1], c[2], want[0], want[1], want[2]);
    }
    EXPECTF(sent == sends && flushed == flushes, "%s: frame %d: %d sent and %d flushed, want %d and %d", what, i, sent,
            flushed, sends, flushes);
    EXPECTF(held <= 1, "%s: frame %d: %d pictures held, want 1 at most", what, i, held);
    if (!ok) {
        free(px);
        return NULL;
    }
    return px;
}

/* path opened, with `frames` frames; NULL (and a failure) when it is not. */
static MovieVideo* opened(const char* path, int frames, const char* what) {
    char err[256] = "";
    held = 0;
    MovieVideo* v = movieVideoOpen(path, err, sizeof(err));
    EXPECTF(v != NULL, "%s: %s", what, err);
    if (v != NULL && movieVideoFrames(v) != frames) {
        EXPECTF(movieVideoFrames(v) == frames, "%s: %d frames, want %d", what, movieVideoFrames(v), frames);
        movieVideoClose(v);
        v = NULL;
    }
    return v;
}

static void closed(MovieVideo* v, const char* what) {
    movieVideoClose(v);
    EXPECTF(held == 0, "%s: %d pictures held after the close, want 0", what, held);
}

/* The fixture in order, its last frame again, then out of order */
static void order(void) {
    int total = 0, before = failures;
    MovieVideo* v = opened(FIXTURE, FRAMES, "in order");
    if (v == NULL) {
        return;
    }
    uint8_t* last = NULL;
    for (int i = 0; i < FRAMES; i++) {
        free(last);
        last = shows(v, i, i, 1, 0, "in order");
        total += sent;
    }
    EXPECTF(total == FRAMES, "in order: %d frames sent, want %d", total, FRAMES);

    uint8_t* again = shows(v, 5, 5, 0, 0, "the last frame again");
    EXPECTF(last != NULL && again != NULL && memcmp(last, again, WIDTH * HEIGHT * 4) == 0,
            "the last frame again: frame 5: other bytes than the first time, or no picture");
    free(again);
    free(last);

    free(shows(v, 0, 0, 1, 1, "frame 0 after the end"));
    free(shows(v, 0, 0, 0, 0, "frame 0 again"));
    free(shows(v, 1, 1, 1, 0, "the next frame after a repeat"));
    free(shows(v, 5, 5, 3, 1, "over a keyframe"));
    free(shows(v, 4, 4, 2, 1, "back by one"));
    free(shows(v, 5, 5, 1, 0, "the next frame after going back"));
    closed(v, "the fixture");
    printf("av1videotest: the fixture: %d frames sent in order, %d checks failed\n", total, failures - before);
}

/* The decoder can take several frames before returning the first picture.
 * It must still take each packet just once during playback, drain the last
 * picture, and seek (including backwards within the queued pictures). */
static void lookahead(void) {
    uint8_t* frames[FRAMES] = {0};
    char err[256] = "";
    int w, h;
    delayed = 1;
    MovieVideo* v = opened(FIXTURE, FRAMES, "lookahead");
    delayed = 0;
    if (v == NULL) {
        return;
    }
    sent = flushed = 0;
    for (int i = 0; i < FRAMES; i++) {
        frames[i] = movieVideoDecode(v, i, &w, &h, err, sizeof(err));
        EXPECTF(frames[i] && w == WIDTH && h == HEIGHT, "lookahead frame %d: %s", i, err);
    }
    EXPECT(sent == FRAMES && flushed == 0);
    const int seek[] = {0, 1, 1, 0, 4, 3, 5, 2};
    for (size_t j = 0; j < sizeof(seek) / sizeof(seek[0]); j++) {
        int i = seek[j];
        uint8_t* p = movieVideoDecode(v, i, &w, &h, err, sizeof(err));
        EXPECTF(p && frames[i] && w == WIDTH && h == HEIGHT && memcmp(p, frames[i], WIDTH * HEIGHT * 4) == 0,
                "lookahead seek to %d: %s", i, err);
        free(p);
    }
    for (int i = 0; i < FRAMES; i++) {
        free(frames[i]);
    }
    closed(v, "lookahead");
}

/* A picture refused for its size (the decoder's, called too wide): refused again
 * with the same size and the same words, and the next frame still decodes. */
static void refusedAgain(void) {
    char err[2][256] = {"", ""};
    int w[2] = {0, 0}, h[2] = {0, 0}, before = failures;
    MovieVideo* v = opened(FIXTURE, FRAMES, "a refused picture");
    if (v == NULL) {
        return;
    }
    tooWide = 1;
    for (int k = 0; k < 2; k++) {
        sent = flushed = 0;
        uint8_t* px = movieVideoDecode(v, 0, &w[k], &h[k], err[k], sizeof(err[k]));
        EXPECTF(px == NULL, "a refused picture: request %d gave one", k + 1);
        free(px);
    }
    tooWide = 0;
    EXPECTF(strncmp(err[0], "frame 0: a picture of ", 22) == 0 && w[0] == MOVIE_PACK_MAX_SIDE + 1 && h[0] == HEIGHT,
            "a refused picture: \"%s\", %d x %d, want \"frame 0: a picture of...\", %d x %d", err[0], w[0], h[0],
            MOVIE_PACK_MAX_SIDE + 1, HEIGHT);
    EXPECTF(strcmp(err[0], err[1]) == 0 && w[0] == w[1] && h[0] == h[1],
            "a refused picture again: \"%s\", %d x %d, want \"%s\", %d x %d", err[1], w[1], h[1], err[0], w[0], h[0]);
    EXPECTF(sent == 0 && flushed == 0, "a refused picture again: %d sent and %d flushed, want 0 and 0", sent, flushed);
    free(shows(v, 1, 1, 1, 0, "the next frame after a refused one"));
    closed(v, "a refused picture");
    printf("av1videotest: a refused picture: \"%s\", %d checks failed\n", err[0], failures - before);
}

/* ---- the files written here ---- */

typedef struct {
    uint8_t b[1 << 16];
    size_t n;
} Stream;

static void put(Stream* s, const uint8_t* p, size_t k) {
    if (k > sizeof(s->b) - s->n) {
        failures++;
        fprintf(stderr, "av1videotest: a test stream longer than its buffer\n");
        return;
    }
    memcpy(s->b + s->n, p, k);
    s->n += k;
}

/* An EBML element's ID (RFC 8794), whose value here keeps the length marker, and
 * the size of its data, always in eight bytes (0x01, then 56 bits) */
static void head(Stream* s, uint32_t id, size_t size) {
    uint8_t h[12];
    size_t n = 0;
    for (int shift = 24; shift >= 0; shift -= 8) {
        if (id >> shift != 0) {
            h[n++] = (uint8_t)(id >> shift);
        }
    }
    h[n++] = 0x01;
    for (int shift = 48; shift >= 0; shift -= 8) {
        h[n++] = (uint8_t)((uint64_t)size >> shift);
    }
    put(s, h, n);
}

static void element(Stream* s, uint32_t id, const uint8_t* data, size_t k) {
    head(s, id, k);
    put(s, data, k);
}

/* A SimpleBlock of track 1, the index-th of its cluster, 40 ms from one to the next */
static void block(Stream* s, int index, int key, const uint8_t* data, size_t k) {
    int ms = 40 * index;
    const uint8_t h[] = {0x81, (uint8_t)(ms >> 8), (uint8_t)ms, key ? 0x80 : 0x00};
    head(s, 0xA3, sizeof(h) + k);
    put(s, h, sizeof(h));
    put(s, data, k);
}

/* SCRATCH: the fixture's frames with the k bytes of `extra`, no keyframe, between
 * the first and the second (the later frames keep all they refer to). */
static int written(const uint8_t* extra, size_t k, const char* what) {
    static const uint8_t zero[] = {0x00}, one[] = {0x01};
    static Stream header, entry, tracks, cluster, segment, file;
    char err[256] = "";
    Webm w;
    int ok = webmOpen(&w, FIXTURE, err, sizeof(err));
    EXPECTF(ok, "%s: the fixture: %s", what, err);
    if (!ok) {
        return 0;
    }
    header.n = entry.n = tracks.n = cluster.n = segment.n = file.n = 0;
    element(&header, 0x4282, (const uint8_t*)"webm", 4);
    element(&entry, 0xD7, one, 1); /* TrackNumber */
    element(&entry, 0x83, one, 1); /* TrackType: video */
    element(&entry, 0x86, (const uint8_t*)"V_AV1", 5);
    element(&tracks, 0xAE, entry.b, entry.n);
    element(&cluster, 0xE7, zero, 1);
    uint8_t* buf = NULL;
    size_t cap = 0;
    int blocks = 0;
    for (int i = 0; i < w.frames; i++) {
        size_t n = webmRead(&w, i, &buf, &cap);
        EXPECTF(n > 0 && n == w.frame[i].size, "%s: the fixture's frame %d: %zu bytes read", what, i, n);
        block(&cluster, blocks++, w.frame[i].key, buf, n);
        if (i == 0) {
            block(&cluster, blocks++, 0, extra, k);
        }
    }
    free(buf);
    webmClose(&w);
    element(&segment, 0x1654AE6B, tracks.b, tracks.n);
    element(&segment, 0x1F43B675, cluster.b, cluster.n);
    element(&file, 0x1A45DFA3, header.b, header.n);
    element(&file, 0x18538067, segment.b, segment.n);

    FILE* f = fopen(SCRATCH, "wb");
    size_t n = f != NULL ? fwrite(file.b, 1, file.n, f) : 0;
    ok = f != NULL && fclose(f) == 0 && n == file.n;
    EXPECTF(ok, "%s: cannot write %s", what, SCRATCH);
    return ok;
}

/* Frame i of v gives no picture, but a reason: `why`, or any (NULL). */
static void givesNone(MovieVideo* v, int i, const char* why, const char* what) {
    char err[256] = "";
    int w = 0, h = 0;
    uint8_t* px = movieVideoDecode(v, i, &w, &h, err, sizeof(err));
    EXPECTF(px == NULL && (why != NULL ? strcmp(err, why) == 0 : err[0] != '\0'), "%s: frame %d: %s \"%s\", want \"%s\"",
            what, i, px != NULL ? "a picture," : "no picture,", err, why != NULL ? why : "(a reason)");
    EXPECTF(held <= 1, "%s: frame %d: %d pictures held, want 1 at most", what, i, held);
    free(px);
}

/* A block of a temporal delimiter alone (12 00): the decoder takes it and gives no
 * picture, so asking for it goes on to the next frame's. That one is there then. */
static void withoutPicture(void) {
    static const uint8_t delimiter[] = {0x12, 0x00};
    int before = failures;
    if (written(delimiter, sizeof(delimiter), "no picture")) {
        MovieVideo* v = opened(SCRATCH, FRAMES + 1, "no picture");
        if (v != NULL) {
            free(shows(v, 0, 0, 1, 0, "before a frame without a picture"));
            givesNone(v, 1, "frame 1 gave no picture", "no picture");
            free(shows(v, 2, 1, 0, 0, "after a frame without a picture"));
            for (int i = 3; i <= FRAMES; i++) {
                free(shows(v, i, i - 1, 1, 0, "in order after a frame without a picture"));
            }
            closed(v, "no picture");
        }
    }
    EXPECTF(remove(SCRATCH) == 0, "no picture: cannot remove %s", SCRATCH);
    printf("av1videotest: a frame without a picture: %d checks failed\n", failures - before);
}

/* A block that is no AV1 data: its frame fails, the picture held by then is
 * released with the video, and the next keyframe still decodes. */
static void damaged(void) {
    uint8_t bad[16];
    int before = failures;
    memset(bad, 0xFF, sizeof(bad));
    if (written(bad, sizeof(bad), "damaged")) {
        MovieVideo* v = opened(SCRATCH, FRAMES + 1, "damaged");
        if (v != NULL) {
            free(shows(v, 0, 0, 1, 0, "before a damaged frame"));
            givesNone(v, 1, NULL, "damaged");
            closed(v, "damaged");
        }
        v = opened(SCRATCH, FRAMES + 1, "damaged");
        if (v != NULL) {
            free(shows(v, 0, 0, 1, 0, "before a damaged frame"));
            free(shows(v, 0, 0, 0, 0, "before a damaged frame, again"));
            givesNone(v, 1, NULL, "damaged");
            free(shows(v, 4, 3, 1, 1, "the keyframe after a damaged frame"));
            closed(v, "damaged");
        }
    }
    EXPECTF(remove(SCRATCH) == 0, "damaged: cannot remove %s", SCRATCH);
    printf("av1videotest: a damaged frame: %d checks failed\n", failures - before);
}

/* ---- the colours of pictures filled here ---- */

/* A matrix of ITU-T H.273 (MatrixCoefficients) with its Kr and Kb; identity has none */
typedef struct {
    const char* name;
    int mtrx;
    double kr, kb;
} Matrix;

/* BT.601 is the first one (ownChroma takes it), identity the last (identity does). */
static const Matrix matrices[] = {
    {"BT.601", DAV1D_MC_BT601, 0.299, 0.114},
    {"BT.470BG", DAV1D_MC_BT470BG, 0.299, 0.114},
    {"unknown", DAV1D_MC_UNKNOWN, 0.299, 0.114}, /* taken for BT.601 */
    {"FCC", DAV1D_MC_FCC, 0.30, 0.11},
    {"BT.709", DAV1D_MC_BT709, 0.2126, 0.0722},
    {"BT.2020", DAV1D_MC_BT2020_NCL, 0.2627, 0.0593},
    {"SMPTE 240", DAV1D_MC_SMPTE240, 0.212, 0.087},
    {"identity", DAV1D_MC_IDENTITY, 0, 0},
};

enum { MATRICES = sizeof(matrices) / sizeof(matrices[0]) };

static const int depths[] = {8, 10, 12};

/* A picture whose planes are exactly its size, chroma rounded up; 4:0:0 has one, the others NULL */
typedef struct {
    Dav1dPicture p;
    Dav1dSequenceHeader seq;
    const Matrix* matrix;
    int ssx, ssy;
    char what[80];
} Made;

/* An empty one (the caller drops it); 0 (and a failure) without memory */
static int made(Made* m, enum Dav1dPixelLayout layout, int w, int h, int bpc, int full, const Matrix* matrix) {
    static const char* const names[] = {"4:0:0", "4:2:0", "4:2:2", "4:4:4"};
    int bytes = bpc > 8 ? 2 : 1, ok = 1;
    memset(m, 0, sizeof(*m));
    m->matrix = matrix;
    m->ssx = layout == DAV1D_PIXEL_LAYOUT_I420 || layout == DAV1D_PIXEL_LAYOUT_I422;
    m->ssy = layout == DAV1D_PIXEL_LAYOUT_I420;
    m->seq.mtrx = (enum Dav1dMatrixCoefficients)matrix->mtrx;
    m->seq.color_range = full;
    m->p.seq_hdr = &m->seq;
    m->p.p.w = w;
    m->p.p.h = h;
    m->p.p.layout = layout;
    m->p.p.bpc = bpc;
    const char* name = names[layout == DAV1D_PIXEL_LAYOUT_I400 ? 0 : m->ssy ? 1 : m->ssx ? 2 : 3];
    snprintf(m->what, sizeof(m->what), "%s, %s, %d bits, %s range", matrix->name, name, bpc, full ? "full" : "limited");
    for (int i = 0; i < (layout == DAV1D_PIXEL_LAYOUT_I400 ? 1 : 3); i++) {
        int pw = i > 0 ? (w + m->ssx) >> m->ssx : w, ph = i > 0 ? (h + m->ssy) >> m->ssy : h;
        m->p.stride[i > 0] = (ptrdiff_t)pw * bytes;
        m->p.data[i] = calloc((size_t)pw * ph, bytes);
        ok = ok && m->p.data[i] != NULL;
    }
    EXPECTF(ok, "%s: no memory", m->what);
    return ok;
}

static void drop(Made* m) {
    for (int i = 0; i < 3; i++) {
        free(m->p.data[i]);
    }
}

/* Sample x, y of plane i, set and read */
static void set(Made* m, int i, int x, int y, int value) {
    uint8_t* row = (uint8_t*)m->p.data[i] + y * m->p.stride[i > 0];
    if (m->p.p.bpc > 8) {
        ((uint16_t*)row)[x] = (uint16_t)value;
    } else {
        row[x] = (uint8_t)value;
    }
}

static int get(const Made* m, int i, int x, int y) {
    const uint8_t* row = (const uint8_t*)m->p.data[i] + y * m->p.stride[i > 0];
    return m->p.p.bpc > 8 ? ((const uint16_t*)row)[x] : row[x];
}

/* H.273's R, G, B for the samples s (Y, Cb, Cr; identity: G, B, R), 0 to 255 and not rounded */
static void expected(const Made* m, const int s[3], double rgb[3]) {
    double unit = 1 << (m->p.p.bpc - 8), top = (1 << m->p.p.bpc) - 1, kr = m->matrix->kr, kb = m->matrix->kb;
    double l[3], c[3]; /* the samples as luma (0 to 1) and as chroma (-0.5 to 0.5) */
    for (int i = 0; i < 3; i++) {
        l[i] = m->seq.color_range ? s[i] / top : (s[i] / unit - 16) / 219;
        c[i] = m->seq.color_range ? (s[i] - 128 * unit) / top : (s[i] / unit - 128) / 224;
    }
    if (m->p.p.layout == DAV1D_PIXEL_LAYOUT_I400) {
        rgb[0] = rgb[1] = rgb[2] = l[0];
    } else if (m->matrix->mtrx == DAV1D_MC_IDENTITY) {
        rgb[0] = l[2], rgb[1] = l[0], rgb[2] = l[1];
    } else {
        /* Cb = (B - Y) / (2 (1 - Kb)), Cr = (R - Y) / (2 (1 - Kr)), Y = Kr R + (1 - Kr - Kb) G + Kb B */
        rgb[0] = l[0] + 2 * (1 - kr) * c[2];
        rgb[2] = l[0] + 2 * (1 - kb) * c[1];
        rgb[1] = (l[0] - kr * rgb[0] - kb * rgb[2]) / (1 - kr - kb);
    }
    for (int i = 0; i < 3; i++) {
        rgb[i] = rgb[i] < 0 ? 0 : rgb[i] > 1 ? 255 : rgb[i] * 255;
    }
}

/* The largest differences seen: [1] full range at 10 and 12 bits, [0] all the rest */
static double largest[2];

/* m through toRgba: each pixel within a level of expected() for its own samples, 4:0:0 grey. In full range at
 * 10 and 12 bits 1.5 levels: toRgba takes 1/4 and 1/16 there for 255/1023 and 255/4095. The closer bound for
 * the others tells FCC from BT.601, which are about 2 levels apart at most. */
static void converts(const Made* m) {
    int w = m->p.p.w, h = m->p.p.h, mono = m->p.p.layout == DAV1D_PIXEL_LAYOUT_I400;
    int coarse = m->seq.color_range && m->p.p.bpc > 8, s[3] = {0, 0, 0}, got[3] = {0, 0, 0}, colour = 0, clear = 0;
    double worst = -1, most = coarse ? 1.5 : 0.75, want[3] = {0, 0, 0};
    uint8_t* px = toRgba(&m->p);
    EXPECTF(px != NULL, "%s: no picture", m->what);
    if (px == NULL) {
        return;
    }
    for (int i = 0; i < w * h; i++) {
        const uint8_t* o = px + (size_t)i * 4;
        int x = i % w, y = i / w, at[3] = {get(m, 0, x, y), 0, 0};
        double rgb[3], off = 0;
        for (int k = 1; k < 3 && !mono; k++) {
            at[k] = get(m, k, x >> m->ssx, y >> m->ssy);
        }
        expected(m, at, rgb);
        for (int k = 0; k < 3; k++) {
            off = fmax(off, fabs(o[k] - rgb[k]));
        }
        if (off > worst) {
            worst = off;
            for (int k = 0; k < 3; k++) {
                s[k] = at[k], got[k] = o[k], want[k] = rgb[k];
            }
        }
        colour += o[0] != o[1] || o[0] != o[2];
        clear += o[3] != 255;
    }
    free(px);
    largest[coarse] = fmax(largest[coarse], worst);
    EXPECTF(worst <= most, "%s: samples %d %d %d: colour %d %d %d, want %.2f %.2f %.2f, at most %.2f off", m->what,
            s[0], s[1], s[2], got[0], got[1], got[2], want[0], want[1], want[2], most);
    EXPECTF(clear == 0, "%s: %d pixels are not opaque", m->what, clear);
    if (mono) {
        EXPECTF(colour == 0, "%s: %d pixels are not grey", m->what, colour);
    }
}

/* One colour, R 200, G 40, B 10, as the planes G, B, R */
static void identity(void) {
    static const struct {
        int bpc, full, plane[3];
    } same[] = {
        {8, 1, {40, 10, 200}}, {10, 1, {160, 40, 800}}, {12, 1, {640, 160, 3200}},
        {8, 0, {50, 25, 188}}, {10, 0, {201, 98, 751}}, {12, 0, {806, 393, 3004}},
    };
    int before = failures;
    for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++) {
        Made m;
        if (made(&m, DAV1D_PIXEL_LAYOUT_I444, 2, 2, same[i].bpc, same[i].full, &matrices[MATRICES - 1])) {
            for (int k = 0; k < 12; k++) {
                set(&m, k / 4, k % 2, k / 2 % 2, same[i].plane[k / 4]);
            }
            uint8_t* px = toRgba(&m.p);
            for (int k = 0; k < 4; k++) {
                const uint8_t* o = px != NULL ? px + k * 4 : (const uint8_t*)"\0\0\0";
                EXPECTF(o[0] == 200 && o[1] == 40 && o[2] == 10, "%s: pixel %d: colour %d %d %d, want 200 40 10",
                        m.what, k, o[0], o[1], o[2]);
            }
            free(px);
        }
        drop(&m);
    }
    printf("av1videotest: identity: %d checks failed\n", failures - before);
}

/* What each plane goes through, in 8 bits: both ends, the limited range's and the samples beside them, grey */
static const int levels[] = {0, 1, 15, 16, 17, 40, 81, 128, 129, 180, 235, 240, 254, 255};

enum { LEVELS = sizeof(levels) / sizeof(levels[0]) };

/* levels[i] in bpc bits; the odd ones with all the lower bits set (255: the highest sample) */
static int level(int i, int bpc) {
    int more = bpc - 8;
    return (levels[i] << more) + (levels[i] % 2) * ((1 << more) - 1);
}

/* Every matrix on all the levels of the three planes, and on 4:0:0 */
static void colourMatrices(void) {
    int before = failures;
    for (int i = 0; i < MATRICES * 3 * 2; i++) {
        const Matrix* matrix = &matrices[i / 6];
        int bpc = depths[i / 2 % 3], full = i % 2;
        Made m;
        if (made(&m, DAV1D_PIXEL_LAYOUT_I444, LEVELS * LEVELS, LEVELS, bpc, full, matrix)) {
            for (int k = 0; k < LEVELS * LEVELS * LEVELS; k++) {
                int x = k % (LEVELS * LEVELS), y = k / (LEVELS * LEVELS);
                set(&m, 0, x, y, level(y, bpc));
                set(&m, 1, x, y, level(x / LEVELS, bpc));
                set(&m, 2, x, y, level(x % LEVELS, bpc));
            }
            converts(&m);
        }
        drop(&m);
        if (made(&m, DAV1D_PIXEL_LAYOUT_I400, LEVELS, 1, bpc, full, matrix)) {
            for (int k = 0; k < LEVELS; k++) {
                set(&m, 0, k, 0, level(k, bpc));
            }
            converts(&m);
        }
        drop(&m);
    }
    printf("av1videotest: the matrices: %d checks failed\n", failures - before);
}

/* 5 x 3 pictures: every sample of a plane has a value of its own, and each pixel takes its own chroma's */
static void ownChroma(void) {
    static const enum Dav1dPixelLayout layouts[] = {DAV1D_PIXEL_LAYOUT_I420, DAV1D_PIXEL_LAYOUT_I422,
                                                    DAV1D_PIXEL_LAYOUT_I444};
    int before = failures;
    for (int i = 0; i < 3 * 3 * 2; i++) {
        int bpc = depths[i / 2 % 3], unit = 1 << (bpc - 8);
        Made m;
        if (made(&m, layouts[i / 6], 5, 3, bpc, i % 2, &matrices[0])) {
            for (int k = 0; k < 5 * 3; k++) {
                set(&m, 0, k % 5, k / 5, (156 - 4 * k) * unit);
            }
            int cw = (5 + m.ssx) >> m.ssx, ch = (3 + m.ssy) >> m.ssy;
            for (int k = 0; k < cw * ch; k++) {
                set(&m, 1, k % cw, k / cw, (72 + 8 * k) * unit);
                set(&m, 2, k % cw, k / cw, (184 - 8 * k) * unit);
            }
            converts(&m);
        }
        drop(&m);
    }
    printf("av1videotest: each pixel's own chroma: %d checks failed\n", failures - before);
}

/* Compare the 4:2:0 fast path, including saturation, with the general
 * conversion of the same samples in full-sized chroma planes. */
static void same420(void) {
    for (int i = 0; i < MATRICES * 2; i++) {
        Made sub, full;
        int ok = made(&sub, DAV1D_PIXEL_LAYOUT_I420, 48, 18, 8, i % 2, &matrices[i / 2]);
        ok &= made(&full, DAV1D_PIXEL_LAYOUT_I444, 48, 18, 8, i % 2, &matrices[i / 2]);
        if (ok) {
            for (int y = 0; y < 18; y++) {
                for (int x = 0; x < 48; x++) {
                    for (int c = 0; c < 3; c++) {
                        int u = c ? x / 2 : x, v = c ? y / 2 : y;
                        int sample = (u * (71 + 7 * c) + v * (131 + 13 * c) + c * 17) & 255;
                        set(&sub, c, u, v, sample);
                        set(&full, c, x, y, sample);
                    }
                }
            }
            uint8_t* a = toRgba(&sub.p);
            uint8_t* b = toRgba(&full.p);
            EXPECTF(a && b && memcmp(a, b, 48 * 18 * 4) == 0, "%s: different 4:2:0 bytes", sub.what);
            free(a);
            free(b);
        }
        drop(&sub);
        drop(&full);
    }
}

int main(void) {
    printf("av1videotest: dav1d %s\n", dav1d_version());
    EXPECTF(movieVideoAvailable() == 1, "movieVideoAvailable: %d, want 1", movieVideoAvailable());
    order();
    lookahead();
    refusedAgain();
    withoutPicture();
    damaged();
    identity();
    colourMatrices();
    ownChroma();
    same420();
    printf("av1videotest: at most %.3f levels off, %.3f in full range at 10 and 12 bits\n", largest[0], largest[1]);
    printf("av1videotest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}

#else /* no dav1d in this build */

int main(void) {
    char err[256] = "";
    EXPECTF(movieVideoAvailable() == 0, "no decoder: movieVideoAvailable: %d, want 0", movieVideoAvailable());
    MovieVideo* v = movieVideoOpen(FIXTURE, err, sizeof(err));
    EXPECTF(v == NULL && err[0] != '\0', "no decoder: movieVideoOpen: %s, want a refusal with a reason",
            v != NULL ? "opened" : "refused without a reason");
    movieVideoClose(v);
    printf("av1videotest: no dav1d in this build: %s\n", err);
    printf("av1videotest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}

#endif
