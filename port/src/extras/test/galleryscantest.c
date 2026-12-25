/* The gallery's movie list (gallery_scan.c scanStream, checkUse, xgScanSeek),
 * included here with the disc readers stubbed, on made-up movie streams: a
 * stretch of sound before, between, inside or after the movies hides none of
 * them and no frame (xg-4478j). Every sector is invented here. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../gallery_scan.c"

static int checks, failures;
#include "test/check.h"

#define STREAM 3
#define STREAM_LBA 1000
#define FRAME_SECTORS 10 /* nine of video, one of sound */
#define WIDTH 64
#define HEIGHT 48

/* A stretch of a stream: count frames numbered from first on, or (first 0)
 * count sectors of sound. */
typedef struct {
    int first, count;
} Part;

typedef struct {
    int offset, sectors, frames;
} Movie;

typedef struct {
    const char* label;
    Part parts[3];
    Movie movies[2];
    int count;
} Layout;

static const Layout layouts[] = {
    {"two movies", {{1, 30}, {1, 20}}, {{0, 300, 30}, {300, 200, 20}}, 2},
    {"20 sectors of sound between", {{1, 30}, {0, 20}, {1, 20}}, {{0, 320, 30}, {320, 200, 20}}, 2},
    {"100 sectors of sound between", {{1, 30}, {0, 100}, {1, 20}}, {{0, 400, 30}, {400, 200, 20}}, 2},
    {"400 sectors of sound after", {{1, 30}, {0, 400}}, {{0, 700, 30}}, 1},
    {"40 sectors of sound before", {{0, 40}, {1, 30}}, {{40, 300, 30}}, 1},
    {"sound alone", {{0, 100}}, {{0, 0, 0}}, 0},
    {"100 sectors of sound inside", {{1, 30}, {0, 100}, {31, 20}}, {{0, 600, 50}}, 1},
};
enum { BETWEEN = 2, INSIDE = 6 }; /* the layouts the checks below take */

static const Layout* layout;     /* the stream the disc holds */
static char testDisc, testImage; /* the handles: their addresses */

static int partSectors(const Part* p) {
    return p->first ? p->count * FRAME_SECTORS : p->count;
}

static void put16(uint8_t* p, int v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

/* ---- the file's callees -------------------------------------------------------------------- */

int xgDiscGameLookup(XgDisc* d, int dir, int file, int* lba, int* size, int* groupCount) {
    (void)d;
    if (dir != MOVIE_DIR || file != STREAM + 2) return 0;
    int sectors = 0;
    for (int i = 0; i < 3; i++) sectors += partSectors(&layout->parts[i]);
    *lba = STREAM_LBA;
    *size = sectors * FORM2_SIZE;
    *groupCount = 0;
    return 1;
}
int discRead(CdDisc* image, int lba, uint8_t* out) {
    (void)image;
    int at = lba - STREAM_LBA, i = 0;
    if (at < 0) return 0;
    while (i < 3 && at >= partSectors(&layout->parts[i])) at -= partSectors(&layout->parts[i++]);
    if (i == 3) return 0;
    const Part* p = &layout->parts[i];
    int sector = at % FRAME_SECTORS;
    memset(out, 0, CD_RAW_SECTOR);
    out[15] = 2;
    if (p->first == 0 || sector == FRAME_SECTORS - 1) {
        out[16 + 2] = 0x04;
        return 1;
    }
    uint8_t* u = out + 24;
    put16(u, 0x0160);
    put16(u + 2, 0x8001);
    put16(u + 4, sector);
    put16(u + 6, FRAME_SECTORS - 1);
    put16(u + 8, p->first + at / FRAME_SECTORS);
    put16(u + 16, WIDTH);
    put16(u + 18, HEIGHT);
    return 1;
}
CdDisc* discOpen(const char* path) {
    (void)path;
    return NULL;
}
void discClose(CdDisc* image) {
    (void)image;
}
const char* xgDiscPath(const XgDisc* d) {
    (void)d;
    return "";
}
int xgDiscNumber(const XgDisc* d) {
    (void)d;
    return 1;
}
int xgDiscFileEntry(const XgDisc* d, int dir, int file) {
    (void)d;
    (void)dir;
    (void)file;
    return -1;
}
XgEntry xgDiscEntry(const XgDisc* d, int index) {
    (void)d;
    (void)index;
    return (XgEntry){0, 0};
}
uint8_t* xgDiscReadEntry(XgDisc* d, int index, int* size) {
    (void)d;
    (void)index;
    if (size) *size = 0;
    return NULL;
}
uint8_t* xgDiscReadSectors(XgDisc* d, int lba, int count) {
    (void)d;
    (void)lba;
    (void)count;
    return NULL;
}
uint8_t* xgLzssDecompress(const uint8_t* data, int size, int* outSize) {
    (void)data;
    (void)size;
    if (outSize) *outSize = 0;
    return NULL;
}
int xgBundleParse(const uint8_t* data, int size, XgBundle* out) {
    (void)data;
    (void)size;
    (void)out;
    return 0;
}
int xgBundleMember(const uint8_t* data, int size, const XgBundle* b, int i, int* memberSize) {
    (void)data;
    (void)size;
    (void)b;
    (void)i;
    (void)memberSize;
    return -1;
}

/* ---- the checks ---------------------------------------------------------------------------- */

/* The scan of one layout as disc 1's movie stream STREAM. */
static XgGalleryScan* scan(const Layout* l) {
    XgGalleryScan* sc = calloc(1, sizeof *sc);
    if (sc == NULL) return NULL;
    layout = l;
    sc->discs[0].disc = (XgDisc*)&testDisc;
    sc->discs[0].image = (CdDisc*)&testImage;
    scanStream(sc, 0, STREAM);
    return sc;
}

static int checkLayout(const Layout* l) {
    XgGalleryScan* sc = scan(l);
    CHECK(sc != NULL);
    int n = xgScanMovieCount(sc);
    EXPECTF(n == l->count, "%s: %d movies, not %d", l->label, n, l->count);
    for (int i = 0; i < n && i < l->count; i++) {
        const XgMovieEntry* m = xgScanMovie(sc, i);
        const Movie* want = &l->movies[i];
        EXPECTF(m->offset == want->offset && m->sectors == want->sectors && m->frames == want->frames,
                "%s: movie %d is (%d,%d,%d), not (%d,%d,%d)", l->label, i, m->offset, m->sectors, m->frames,
                want->offset, want->sectors, want->frames);
        EXPECTF(m->disc == 1 && m->stream == STREAM && m->lba == STREAM_LBA && m->width == WIDTH && m->height == HEIGHT,
                "%s: movie %d is disc %d stream %d at %d, %dx%d", l->label, i, m->disc, m->stream, m->lba, m->width,
                m->height);
    }
    xgScanFree(sc);
    return 0;
}

/* Ops that play each of two movies to its last frame, sound between them. */
static int checkUses(void) {
    XgGalleryScan* sc = scan(&layouts[BETWEEN]);
    CHECK(sc != NULL);
    XgMovieUse first = {.stream = STREAM, .offset = 0, .first = 1, .last = 30};
    XgMovieUse second = {.stream = STREAM, .offset = 400, .first = 1, .last = 20};
    EXPECT(checkUse(sc, 1, &first) == 0);
    EXPECT(checkUse(sc, 1, &second) == 1);
    xgScanFree(sc);
    return 0;
}

/* Frames on both sides of the sound inside a movie. */
static int checkSeek(void) {
    static const int seeks[][2] = {{1, 0}, {30, 290}, {31, 400}, {40, 490}, {50, 590}}; /* frame, sector */
    XgGalleryScan* sc = scan(&layouts[INSIDE]);
    CHECK(sc != NULL);
    for (size_t i = 0; i < sizeof seeks / sizeof seeks[0]; i++) {
        int at = xgScanSeek(sc, 0, seeks[i][0]);
        EXPECTF(at == seeks[i][1], "frame %d at %d, not %d", seeks[i][0], at, seeks[i][1]);
    }
    xgScanFree(sc);
    return 0;
}

int main(void) {
    for (size_t i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        if (checkLayout(&layouts[i])) return 1;
    }
    if (checkUses() || checkSeek() || failures) return 1;
    printf("galleryscantest: %d checks passed\n", checks);
    return 0;
}
