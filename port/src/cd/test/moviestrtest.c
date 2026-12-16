/* The movies' video from another image (cd/movievideo.c, xg-skstn), disc-free: its STR frame search,
 * its fallback past the source's end, its seek and its resume, on sectors built in memory.
 *
 * A running movie (frames 1-20) and a source movie (the same frames, two XA sectors earlier at its
 * start, a sector less a frame so its frames drift earlier, frame 20 dropped but sectors 2-on of it
 * left behind, as a shorter patched movie leaves the original's) are mode-2 sectors with the STR
 * header movievideo.c reads (0x0160 at user data 0, sector in frame at 4, sectors per frame at 6,
 * frame at 8) and an XA audio sector (submode 0x64) every eighth sector. The stubs below serve
 * them: discOpen/discRead the source image (two paths: the same sectors, clip 1 one sector shorter
 * in the second's file table), cdReadRawSector the running disc. movievideo.c is included whole
 * (its statics checked directly); settings.c runs with XG_SETTINGS=none.
 *
 *   a  strSector: video sectors read; audio (submode 0x44 bits), data and mode-1 sectors refused
 *   b  frameStart: each frame's first sector, the next frame present for a missing one, -1 past the end
 *   c  lastFrame: a trailing partial frame (sectors 2-on, or 0-1 of 4) is not a whole frame
 *   d  a run from the movie's first sector: the source's sectors, then the running disc's from the
 *      frame after the source's last (mv.fallback); the sync and MSF stay the running disc's
 *   e  a seek from inside the movie: the source sector of the same frame, as far before it
 *   f  a resume within the run (Seek to lastLba + 1, or back into it) keeps the run's mapping
 *   g  the source's clip changed after Begin: Sector leaves the sector as it is and stops
 *   h  mode-1 sectors are never touched */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../../test/env.h"
#include "../movievideo.c"

static int failures, checks;
#define EXPECT(c, cond, ...)                                                                                          \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL (%c) %s:%d: %s: ", c, __FILE__, __LINE__, #cond);                                            \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

enum {
    DISC_SECTORS = 1024,
    RUN_BASE = 100, /* the running movie's first sector */
    SRC_BASE = 300, /* the source's, in its own image */
    FRAMES = 20,
    SRC_LEAD = 2,    /* XA sectors before the source's first frame */
    AUDIO_EVERY = 8, /* an XA sector at every eighth place of a movie */
    GAP_SECTORS = 64,
    TAG = 24 + 32, /* past the 32-byte STR header: the disc's letter and the sector's own LBA */
    FIRST_ENTRY = 10, /* the movie directory's header in the file table */
    CLIPS = 3,
};

struct CdDisc {
    uint8_t (*sector)[RAW];
    int count;
    uint8_t table[CD_FILE_TABLE_BYTES];
    uint8_t dirs[CD_DIRECTORY_BYTES];
};

static uint8_t runningSectors[DISC_SECTORS][RAW], sourceSectors[DISC_SECTORS][RAW], gapSectors[GAP_SECTORS][RAW];
static CdDisc srcDisc = {sourceSectors, DISC_SECTORS}, src2Disc = {sourceSectors, DISC_SECTORS};
static CdDisc gapDisc = {gapSectors, GAP_SECTORS};
static int runN, srcN, gapN;
static int runStart[FRAMES + 2], srcStart[FRAMES + 2], gapStart[8];

/* ---- the stubs (cd_internal.h, cd.h, verify.h, regional.h, savestate.h) ---- */

CdDisc* discOpen(const char* path) {
    if (!strcmp(path, "src.bin")) return &srcDisc;
    if (!strcmp(path, "src2.bin")) return &src2Disc;
    return NULL;
}
void discClose(CdDisc* disc) { (void)disc; }
int discRead(CdDisc* disc, int lba, uint8_t* out) {
    if (disc == NULL || lba < 0 || lba >= disc->count) return 0;
    memcpy(out, disc->sector[lba], RAW);
    return 1;
}
int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]) {
    if (lba < 0 || lba >= DISC_SECTORS) return 0;
    memcpy(out, runningSectors[lba], RAW);
    return 1;
}
int cdReadImageIndex(CdDisc* disc, int textSource, CdImageInfo* info, uint8_t table[CD_FILE_TABLE_BYTES],
                     uint8_t dirs[CD_DIRECTORY_BYTES], char* why, size_t size) {
    (void)textSource;
    if (disc == NULL) {
        snprintf(why, size, "no image");
        return 0;
    }
    memset(info, 0, sizeof(*info));
    info->disc = 1;
    info->entries = FIRST_ENTRY + 1 + CLIPS; /* the movie directory's clips the table's last entries */
    snprintf(info->region, sizeof(info->region), "US");
    memcpy(table, disc->table, CD_FILE_TABLE_BYTES);
    memcpy(dirs, disc->dirs, CD_DIRECTORY_BYTES);
    return 1;
}
int cdDiscIsJapanese(void) { return 0; }
int regionalSubtitlesEnabled(void) { return 0; }
int netplayActive(void) { return 0; }
int gameTextSource(int category) {
    (void)category;
    return 0;
}
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    (void)path;
    (void)info;
    snprintf(why, size, "not in this test");
    return 0;
}
const char* cdSwapPath(int which) {
    (void)which;
    return NULL;
}
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    (void)tag;
    (void)p;
    (void)n;
}

/* ---- the sectors ---- */

static uint8_t bcd(int v) { return (uint8_t)((v / 10) << 4 | v % 10); }
static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* Sync, MSF, mode, the subheader twice, and the tag. */
static void sector(uint8_t* raw, int lba, int mode, uint8_t submode, char tag) {
    memset(raw, 0, RAW);
    memset(raw + 1, 0xFF, 10);
    int a = lba + 150;
    raw[12] = bcd(a / 4500);
    raw[13] = bcd(a / 75 % 60);
    raw[14] = bcd(a % 75);
    raw[15] = (uint8_t)mode;
    raw[16] = raw[20] = 1;         /* file */
    raw[17] = raw[21] = 1;         /* channel */
    raw[18] = raw[22] = submode;
    raw[TAG] = (uint8_t)tag;
    put32(raw + TAG + 1, (uint32_t)lba);
}
static char tagOf(const uint8_t* raw) { return (char)raw[TAG]; }
static int tagLba(const uint8_t* raw) { return (int)le32(raw + TAG + 1); }

static void video(uint8_t* raw, int lba, char tag, int frame, int part, int perFrame) {
    sector(raw, lba, 2, 0x48, tag); /* data, real time */
    uint8_t* h = raw + 24;
    h[0] = 0x60;
    h[1] = 0x01;
    h[4] = (uint8_t)part;
    h[6] = (uint8_t)perFrame;
    put32(h + 8, (uint32_t)frame);
}

typedef struct {
    uint8_t (*s)[RAW];
    int pos, start;
    char tag;
} Writer;

static void audio(Writer* w) {
    sector(w->s[w->pos], w->pos, 2, 0x64, w->tag); /* audio, form 2, real time */
    w->pos++;
}
/* Sectors `from`.. of a frame, an XA sector at every eighth place: the frame's first one written. */
static int frame(Writer* w, int number, int perFrame, int from) {
    int first = -1;
    for (int k = from; k < perFrame; k++) {
        if ((w->pos - w->start) % AUDIO_EVERY == AUDIO_EVERY - 1) audio(w);
        if (first < 0) first = w->pos;
        video(w->s[w->pos], w->pos, w->tag, number, k, perFrame);
        w->pos++;
    }
    return first;
}

static int runPerFrame(int f) { return 4 + f % 3; }
static int srcPerFrame(int f) { return 3 + (f + 1) % 3; }

static void entry(uint8_t* e, int lba, int32_t size) {
    e[0] = (uint8_t)lba;
    e[1] = (uint8_t)(lba >> 8);
    e[2] = (uint8_t)(lba >> 16);
    put32(e + 3, (uint32_t)size);
}
/* The movie directory movievideo.c reads: the directory table's entry 0x19 names the table index
 * after the header; the header's size is minus the clip count; clip 1 is the movie. */
static void movieTable(CdDisc* d, int movieSectors) {
    memset(d->table, 0, sizeof(d->table));
    memset(d->dirs, 0, sizeof(d->dirs));
    d->dirs[2 * 0x19] = FIRST_ENTRY + 1;
    entry(d->table + 7 * FIRST_ENTRY, 0, -CLIPS);
    entry(d->table + 7 * (FIRST_ENTRY + 1), 200, 10 * XA_FORM2);
    entry(d->table + 7 * (FIRST_ENTRY + 2), SRC_BASE, movieSectors * XA_FORM2);
    entry(d->table + 7 * (FIRST_ENTRY + 3), 900, 10 * XA_FORM2);
}

static void build(void) {
    for (int i = 0; i < DISC_SECTORS; i++) {
        sector(runningSectors[i], i, 2, 0x08, 'R');
        sector(sourceSectors[i], i, 2, 0x08, 'S');
    }
    Writer r = {runningSectors, RUN_BASE, RUN_BASE, 'R'};
    for (int f = 1; f <= FRAMES; f++) runStart[f] = frame(&r, f, runPerFrame(f), 0);
    runN = r.pos - RUN_BASE;

    Writer s = {sourceSectors, SRC_BASE, SRC_BASE, 'S'};
    for (int i = 0; i < SRC_LEAD; i++) audio(&s);
    for (int f = 1; f < FRAMES; f++) srcStart[f] = frame(&s, f, srcPerFrame(f), 0);
    frame(&s, FRAMES, srcPerFrame(FRAMES), 2); /* the original's last sectors, left behind */
    srcN = s.pos - SRC_BASE;
    movieTable(&srcDisc, srcN);
    movieTable(&src2Disc, srcN - 1);

    for (int i = 0; i < GAP_SECTORS; i++) sector(gapSectors[i], i, 2, 0x08, 'G');
    Writer g = {gapSectors, 0, 0, 'G'};
    for (int f = 1; f <= 5; f++)
        if (f != 3) gapStart[f] = frame(&g, f, 4, 0);
    /* frame 6's sectors 0-1 of 4: the image ends inside it */
    if ((g.pos - g.start) % AUDIO_EVERY == AUDIO_EVERY - 1) audio(&g);
    video(gapSectors[g.pos], g.pos, 'G', 6, 0, 4), g.pos++;
    video(gapSectors[g.pos], g.pos, 'G', 6, 1, 4), g.pos++;
    gapN = g.pos;
}

/* ---- the cases ---- */

static void caseA(void) {
    int f = -1, s = -1;
    EXPECT('a', strSector(runningSectors[runStart[3]], &f, &s) && f == 3 && s == 0, "frame %d sector %d", f, s);
    f = s = -1;
    EXPECT('a', strSector(runningSectors[runStart[3] + 2], &f, &s) && f == 3 && s == 2, "frame %d sector %d", f,
           s);
    uint8_t raw[RAW];
    memcpy(raw, runningSectors[runStart[3]], RAW);
    raw[18] = 0x64;
    EXPECT('a', !strSector(raw, &f, &s), "a video header under audio submode 0x64 read");
    raw[18] = 0x44;
    EXPECT('a', !strSector(raw, &f, &s), "a video header under submode 0x44 read");
    memcpy(raw, runningSectors[runStart[3]], RAW);
    raw[15] = 1;
    EXPECT('a', !strSector(raw, &f, &s), "a mode-1 sector read as video");
    int audioAt = RUN_BASE + AUDIO_EVERY - 1;
    EXPECT('a', runningSectors[audioAt][18] == 0x64 && !strSector(runningSectors[audioAt], &f, &s),
           "the XA sector at %d (submode 0x%02x) read as video", audioAt, runningSectors[audioAt][18]);
    EXPECT('a', !strSector(runningSectors[RUN_BASE + runN], &f, &s), "a data sector read as video");
}

static void caseB(void) {
    for (int f = 1; f <= FRAMES; f++) {
        int at = frameStart(readRunning, NULL, RUN_BASE, RUN_BASE + runN, f);
        EXPECT('b', at == runStart[f], "running frame %d at %d, its first sector is %d", f, at, runStart[f]);
    }
    for (int f = 1; f < FRAMES; f++) {
        int at = frameStart(readSource, &srcDisc, SRC_BASE, SRC_BASE + srcN, f);
        EXPECT('b', at == srcStart[f], "source frame %d at %d, its first sector is %d", f, at, srcStart[f]);
    }
    int at = frameStart(readRunning, NULL, RUN_BASE, RUN_BASE + runN, 0);
    EXPECT('b', at == runStart[1], "frame 0 (none): %d, frame 1 starts at %d", at, runStart[1]);
    at = frameStart(readSource, &gapDisc, 0, gapN, 3);
    EXPECT('b', at == gapStart[4], "missing frame 3: %d, frame 4 starts at %d", at, gapStart[4]);
    at = frameStart(readRunning, NULL, RUN_BASE, RUN_BASE + runN, FRAMES + 1);
    EXPECT('b', at == -1, "frame %d past the end: %d", FRAMES + 1, at);
    /* the source has only sectors 2-on of frame 20: no first sector */
    at = frameStart(readSource, &srcDisc, SRC_BASE, SRC_BASE + srcN, FRAMES);
    EXPECT('b', at == -1, "source frame %d without its sector 0: %d", FRAMES, at);
    at = frameStart(readSource, &gapDisc, 0, gapN, 7);
    EXPECT('b', at == -1, "frame 7 past the gap image's end: %d", at);
}

static void caseC(void) {
    int last = lastFrame(readRunning, NULL, RUN_BASE, RUN_BASE + runN);
    EXPECT('c', last == FRAMES, "running: last whole frame %d", last);
    last = lastFrame(readSource, &srcDisc, SRC_BASE, SRC_BASE + srcN);
    EXPECT('c', last == FRAMES - 1, "source ending in frame %d's sectors 2-on: last whole frame %d", FRAMES, last);
    last = lastFrame(readSource, &gapDisc, 0, gapN);
    EXPECT('c', last == 5, "image ending in frame 6's sectors 0-1 of 4: last whole frame %d", last);
}

static void begin(void) { movieVideoBegin(1, 1, RUN_BASE, runN, CLIPS); }

/* A running sector through movieVideoSector. */
static void through(int lba, uint8_t raw[RAW]) {
    memcpy(raw, runningSectors[lba], RAW);
    movieVideoSector(lba, raw);
}

static void caseD(void) {
    begin();
    EXPECT('d', mv.active && mv.srcBegin == SRC_BASE && mv.srcSectors == srcN, "active %d, source %d+%d", mv.active,
           mv.srcBegin, mv.srcSectors);
    EXPECT('d', mv.fallback == runStart[FRAMES], "fallback %d, running frame %d starts at %d", mv.fallback, FRAMES,
           runStart[FRAMES]);
    /* the run reaches the whole of the running disc's frame 20 after the source's end */
    int need = srcN + (RUN_BASE + runN - runStart[FRAMES]);
    EXPECT('d', runN >= need, "running movie %d sectors, the run needs %d", runN, need);
    movieVideoSeek(RUN_BASE);
    EXPECT('d', mv.runLba == RUN_BASE && mv.runSrc == SRC_BASE, "run %d from source %d", mv.runLba, mv.runSrc);

    int wholeFrames[FRAMES + 8], wholeTags[FRAMES + 8], whole = 0, expect = 0, current = 0;
    uint8_t raw[RAW];
    for (int i = 0; i < runN; i++) {
        int lba = RUN_BASE + i;
        through(lba, raw);
        EXPECT('d', !memcmp(raw, runningSectors[lba], 16), "sector %d: sync or MSF not the running disc's", lba);
        int want = i < srcN ? SRC_BASE + i : runStart[FRAMES] + (i - srcN);
        char wantTag = i < srcN ? 'S' : 'R';
        EXPECT('d', tagOf(raw) == wantTag && tagLba(raw) == want, "sector %d: %c%d, expected %c%d", lba, tagOf(raw),
               tagLba(raw), wantTag, want);
        int f, s;
        if (!strSector(raw, &f, &s)) continue;
        if (s != expect || (expect && f != current)) {
            expect = 0;
            if (s != 0) continue;
        }
        current = f;
        if (++expect == (raw[30] | raw[31] << 8)) {
            if (whole < FRAMES + 8) wholeFrames[whole] = f, wholeTags[whole] = tagOf(raw);
            whole++;
            expect = 0;
        }
    }
    EXPECT('d', whole >= FRAMES, "%d whole frames in the run", whole);
    for (int k = 0; k < FRAMES && k < whole; k++) {
        char tag = k < FRAMES - 1 ? 'S' : 'R';
        EXPECT('d', wholeFrames[k] == k + 1 && wholeTags[k] == tag, "whole frame %d of the run: %c frame %d, expected %c %d",
               k, wholeTags[k], wholeFrames[k], tag, k + 1);
    }
}

static void caseEF(void) {
    uint8_t raw[RAW];
    int f, s;
    /* (e) from just before frame 10: the source's frame 10 as far behind */
    begin();
    int from = runStart[10] - 1;
    movieVideoSeek(from);
    EXPECT('e', mv.runLba == from && mv.runSrc == srcStart[10] - 1, "run %d from source %d, expected %d from %d",
           mv.runLba, mv.runSrc, from, srcStart[10] - 1);
    for (int lba = from; lba <= from + 5; lba++) through(lba, raw);
    through(runStart[10], raw);
    EXPECT('e', tagOf(raw) == 'S' && tagLba(raw) == srcStart[10] && strSector(raw, &f, &s) && f == 10 && s == 0,
           "running frame 10's first sector gave %c%d", tagOf(raw), tagLba(raw));

    /* (f) a resume at lastLba + 1, and back into the run, keep the mapping */
    int last = mv.lastLba;
    EXPECT('f', last == from + 5, "last read %d, expected %d", last, from + 5);
    movieVideoSeek(last + 1);
    EXPECT('f', mv.runLba == from && mv.runSrc == srcStart[10] - 1, "resume at %d: run %d from source %d", last + 1,
           mv.runLba, mv.runSrc);
    through(last + 1, raw);
    EXPECT('f', tagOf(raw) == 'S' && tagLba(raw) == srcStart[10] - 1 + (last + 1 - from),
           "resumed sector %d gave %c%d, expected S%d", last + 1, tagOf(raw), tagLba(raw),
           srcStart[10] - 1 + (last + 1 - from));
    movieVideoSeek(from + 2);
    EXPECT('f', mv.runLba == from && mv.runSrc == srcStart[10] - 1, "seek back to %d: run %d from source %d", from + 2,
           mv.runLba, mv.runSrc);
    /* past lastLba + 1: a new run */
    int far = mv.lastLba + 3;
    movieVideoSeek(far);
    EXPECT('f', mv.runLba == far, "seek to %d past the run: run %d", far, mv.runLba);

    /* (e) exactly at a frame's first sector */
    begin();
    movieVideoSeek(runStart[12]);
    EXPECT('e', mv.runLba == runStart[12] && mv.runSrc == srcStart[12], "run %d from source %d, expected %d from %d",
           mv.runLba, mv.runSrc, runStart[12], srcStart[12]);
    /* outside the movie: no run */
    begin();
    movieVideoSeek(RUN_BASE + runN);
    EXPECT('e', mv.runLba == -1, "seek past the movie gave a run at %d", mv.runLba);
}

static void caseG(void) {
    uint8_t raw[RAW];
    begin();
    movieVideoSeek(RUN_BASE);
    through(RUN_BASE, raw);
    EXPECT('g', tagOf(raw) == 'S', "before the change: sector %d gave %c%d", RUN_BASE, tagOf(raw), tagLba(raw));
    settingsSet("movie_image1", "src2.bin"); /* clip 1 a sector shorter */
    through(RUN_BASE + 1, raw);
    EXPECT('g', !memcmp(raw, runningSectors[RUN_BASE + 1], RAW), "sector %d changed after the source's clip did: %c%d",
           RUN_BASE + 1, tagOf(raw), tagLba(raw));
    EXPECT('g', !mv.active, "the movie stays active after the source's clip changed");
    through(RUN_BASE + 2, raw);
    EXPECT('g', !memcmp(raw, runningSectors[RUN_BASE + 2], RAW), "sector %d changed after the stop", RUN_BASE + 2);
    settingsSet("movie_image1", "src.bin");
}

static void caseH(void) {
    uint8_t raw[RAW], copy[RAW];
    begin();
    movieVideoSeek(RUN_BASE);
    for (int lba = RUN_BASE; lba < RUN_BASE + 8; lba++) {
        memcpy(raw, runningSectors[lba], RAW);
        raw[15] = 1;
        memcpy(copy, raw, RAW);
        movieVideoSector(lba, raw);
        EXPECT('h', !memcmp(raw, copy, RAW), "mode-1 sector %d changed", lba);
    }
    /* the run itself is still served */
    through(RUN_BASE + 8, raw);
    EXPECT('h', tagOf(raw) == 'S' && tagLba(raw) == SRC_BASE + 8, "sector %d after the mode-1 ones gave %c%d",
           RUN_BASE + 8, tagOf(raw), tagLba(raw));
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    testSetEnv("XG_SETTINGS", "none");
    build();
    settingsSet("movie_video", "image");
    settingsSet("movie_image1", "src.bin");
    caseA();
    caseB();
    caseC();
    caseD();
    caseEF();
    caseG();
    caseH();
    movieVideoEnd();
    printf("moviestrtest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
