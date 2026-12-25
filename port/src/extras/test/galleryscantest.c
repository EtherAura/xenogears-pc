/* The gallery's movie list (gallery_scan.c scanStream, checkUse, xgScanSeek),
 * included here with the disc readers stubbed, on made-up movie streams: a
 * stretch of sound before, between, inside or after the movies hides none of
 * them and no frame (xg-4478j). And the whole scan of two made-up fields: a
 * debug room's movies and scenes are not listed. Every sector and script is
 * invented here. */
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

/* The disc's two fields: one whose script sets the story to a value too few for a debug room, and a debug room. */
#define FIELDS 730
#define ROOM 5
#define DEBUG_ROOM 728
#define SECTION_AT 0x180 /* the archive's section 5: the field's number, for its script */
#define SCRIPT_SIZE 0x100

static const Layout* layout;     /* the stream the disc holds */
static char testDisc, testImage; /* the handles: their addresses */

static int partSectors(const Part* p) {
    return p->first ? p->count * FRAME_SECTORS : p->count;
}

static void put16(uint8_t* p, int v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

/* A field's script, one actor's start: eight commands that set the story, to 10 and up (the last one of field ROOM to
 * 10 again), then the layout's two movies, each played by op FE 60. */
static void script(int field, uint8_t* s) {
    uint8_t* c = s + 0x84 + 64;
    put16(s + 0x80, 1);
    for (int i = 0; i < DEBUG_ROOM_SETS; i++) {
        *c++ = 0x87;
        put16(c, 0x8000 | (field == ROOM && i == DEBUG_ROOM_SETS - 1 ? 10 : 10 + i));
        c += 2;
    }
    for (int i = 0; i < 2; i++) {
        *c++ = 0xFE;
        *c++ = 0x60;
        put16(c, 0x8000 | STREAM);
        put16(c + 2, 0x8000 | layout->movies[i].offset);
        put16(c + 4, 0x8000 | layout->movies[i].frames);
        put16(c + 6, 0x8000);
        c += 8;
    }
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
    return dir == FIELD_DIR && (file == FIELD_FILE(ROOM) || file == FIELD_FILE(DEBUG_ROOM)) ? file : -1;
}
XgEntry xgDiscEntry(const XgDisc* d, int index) {
    (void)d;
    return (XgEntry){index, FIELD_MIN_SIZE};
}
uint8_t* xgDiscReadEntry(XgDisc* d, int index, int* size) {
    (void)d;
    (void)index;
    if (size) *size = 0;
    return NULL;
}
uint8_t* xgDiscReadSectors(XgDisc* d, int lba, int count) {
    (void)d;
    uint8_t* a = calloc((size_t)count, USER_SIZE);
    if (a == NULL) return NULL;
    put16(a + 0x10C + 4 * 5, SCRIPT_SIZE);
    put16(a + 0x130 + 4 * 5, SECTION_AT);
    put16(a + SECTION_AT, (lba - FIELD_FILE(0)) / 2);
    return a;
}
uint8_t* xgLzssDecompress(const uint8_t* data, int size, int* outSize) {
    uint8_t* s = size >= 2 ? calloc(1, SCRIPT_SIZE) : NULL;
    if (s != NULL) script(rd16(data), s);
    if (outSize) *outSize = s != NULL ? SCRIPT_SIZE : 0;
    return s;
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

/* The scan of one layout as disc k + 1's movie stream STREAM, that disc alone. */
static XgGalleryScan* scanOn(const Layout* l, int k) {
    XgGalleryScan* sc = calloc(1, sizeof *sc);
    if (sc == NULL) return NULL;
    layout = l;
    sc->discs[k].disc = (XgDisc*)&testDisc;
    sc->discs[k].image = (CdDisc*)&testImage;
    scanStream(sc, k, STREAM);
    return sc;
}
static XgGalleryScan* scan(const Layout* l) {
    return scanOn(l, 0);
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

/* Both fields play both movies: only ROOM's places are listed, and only its story values are scenes (from disc 1). */
static int checkDebugRoom(int k) {
    XgGalleryScan* sc = scanOn(&layouts[BETWEEN], k);
    CHECK(sc != NULL);
    sc->discs[k].fields = FIELDS;
    sc->discs[k].real = calloc(FIELDS + 1, 1);
    CHECK(sc->discs[k].real != NULL);
    sc->discs[k].real[ROOM] = sc->discs[k].real[DEBUG_ROOM] = 1;
    sc->phase = PHASE_FIELDS;
    while (!xgScanStep(sc, 1000)) {
    }
    int uses = xgScanUseCount(sc), scenes = xgScanSceneCount(sc);
    EXPECTF(uses == 2, "disc %d: %d places", k + 1, uses);
    for (int i = 0; i < uses && i < 2; i++) {
        const XgMovieUse* u = xgScanUse(sc, i);
        EXPECTF(u->field == ROOM && u->movie == i && u->disc == k + 1, "disc %d: place %d is field %d, movie %d, disc %d",
                k + 1, i, u->field, u->movie, u->disc);
    }
    EXPECTF(scenes == (k == 0 ? DEBUG_ROOM_SETS - 1 : 0), "disc %d: %d scenes", k + 1, scenes);
    for (int i = 0; i < scenes; i++) {
        const XgScene* o = xgScanScene(sc, i);
        EXPECTF(o->field == ROOM && o->setsTo == 10 + i && o->use == 0, "scene %d is field %d, story %d, place %d", i, o->field,
                o->setsTo, o->use);
    }
    xgScanFree(sc);
    return 0;
}

int main(void) {
    for (size_t i = 0; i < sizeof layouts / sizeof layouts[0]; i++) {
        if (checkLayout(&layouts[i])) return 1;
    }
    if (checkUses() || checkSeek() || checkDebugRoom(0) || checkDebugRoom(1) || failures) return 1;
    printf("galleryscantest: %d checks passed\n", checks);
    return 0;
}
