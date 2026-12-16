/* The movies' video from another image (cd/movievideo.c, xg-jxba5), disc-free: the movie directory's
 * bounds and the source's last frame number, on synthetic file tables and sectors built in memory.
 *
 * Each image's file table holds ENTRIES entries and then the 0xFFFFFF terminator; the stub of
 * cdReadImageIndex counts info.entries up to the terminator as verify.c does. The directory table's
 * entry 0x19 names the table index after the movie directory's header, whose size is minus its clip
 * count. movievideo.c is included whole (its statics checked directly); settings.c runs with
 * XG_SETTINGS=none.
 *
 *   a  a directory whose header is the last entry before the terminator (its clips past it) is
 *      refused: readMovies fails, movieVideoBegin leaves the movie inactive, the sectors unchanged
 *   b  a well-formed directory, its last clip the last entry before the terminator, is accepted
 *   c  a source whose last whole frame is numbered 0x7FFFFFFF: no signed overflow looking for the
 *      running disc's next frame (built with -fsanitize=signed-integer-overflow where available);
 *      the fallback is the running movie's end */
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
    DISC_SECTORS = 128,
    RUN_BASE = 40,   /* the running movie's first sector */
    RUN_SECTORS = 16,
    ENTRIES = 40,    /* file-table entries before the terminator */
    CLIPS = 3,
    CLIP_SECTORS = 8,
    PAST_LBA = 90,   /* a clip past the terminator: its sectors */
    PER_FRAME = 4,
    TAG = 24 + 32,   /* past the 32-byte STR header: the image's letter */
};

struct CdDisc {
    uint8_t (*sector)[RAW];
    int count;
    uint8_t table[CD_FILE_TABLE_BYTES];
    uint8_t dirs[CD_DIRECTORY_BYTES];
};

static uint8_t runningSectors[DISC_SECTORS][RAW], termSectors[DISC_SECTORS][RAW], goodSectors[DISC_SECTORS][RAW],
    maxSectors[DISC_SECTORS][RAW];
static CdDisc termDisc = {termSectors, DISC_SECTORS}, goodDisc = {goodSectors, DISC_SECTORS},
              maxDisc = {maxSectors, DISC_SECTORS};

/* ---- the stubs (cd_internal.h, cd.h, verify.h, regional.h, savestate.h) ---- */

CdDisc* discOpen(const char* path) {
    if (!strcmp(path, "term.bin")) return &termDisc;
    if (!strcmp(path, "good.bin")) return &goodDisc;
    if (!strcmp(path, "max.bin")) return &maxDisc;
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
    info->sectors = disc->count;
    snprintf(info->region, sizeof(info->region), "US");
    memcpy(table, disc->table, CD_FILE_TABLE_BYTES);
    memcpy(dirs, disc->dirs, CD_DIRECTORY_BYTES);
    int count = 0;
    while (count < CD_FILE_TABLE_BYTES / 7 && (table[7 * count] | table[7 * count + 1] << 8 |
                                               table[7 * count + 2] << 16) != 0xFFFFFF)
        count++;
    info->entries = count;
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

/* ---- the tables and sectors ---- */

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static void entry(CdDisc* d, int index, int lba, int32_t size) {
    uint8_t* e = d->table + 7 * index;
    e[0] = (uint8_t)lba;
    e[1] = (uint8_t)(lba >> 8);
    e[2] = (uint8_t)(lba >> 16);
    put32(e + 3, (uint32_t)size);
}

/* ENTRIES small files, the terminator, the movie directory's header at `header`, and its clips (clip k
 * at 10 * (k + 1)) from header + 1 on, wherever they fall. */
static void table(CdDisc* d, int header) {
    memset(d->table, 0, sizeof(d->table));
    memset(d->dirs, 0xFF, sizeof(d->dirs));
    for (int i = 0; i < ENTRIES; i++) entry(d, i, 1, 2048);
    entry(d, ENTRIES, 0xFFFFFF, 0);
    entry(d, header, 0, -CLIPS);
    for (int k = 0; k < CLIPS; k++)
        if (header + 1 + k != ENTRIES) entry(d, header + 1 + k, 10 * (k + 1), CLIP_SECTORS * XA_FORM2);
    d->dirs[2 * 0x19] = (uint8_t)(header + 1);
    d->dirs[2 * 0x19 + 1] = (uint8_t)((header + 1) >> 8);
}

static void sector(uint8_t* raw, int lba, char tag) {
    memset(raw, 0, RAW);
    memset(raw + 1, 0xFF, 10);
    raw[12] = (uint8_t)(lba >> 8); /* (an MSF of its own: only told apart) */
    raw[14] = (uint8_t)lba;
    raw[15] = 2;
    raw[16] = raw[20] = 1;
    raw[17] = raw[21] = 1;
    raw[18] = raw[22] = 0x08; /* data */
    raw[TAG] = (uint8_t)tag;
}
static void video(uint8_t* raw, int lba, char tag, uint32_t frame, int part) {
    sector(raw, lba, tag);
    raw[18] = raw[22] = 0x48; /* data, real time */
    uint8_t* h = raw + 24;
    h[0] = 0x60;
    h[1] = 0x01;
    h[4] = (uint8_t)part;
    h[6] = PER_FRAME;
    put32(h + 8, frame);
}

static void build(void) {
    for (int i = 0; i < DISC_SECTORS; i++) {
        sector(runningSectors[i], i, 'R');
        sector(termSectors[i], i, 'T');
        sector(goodSectors[i], i, 'G');
        sector(maxSectors[i], i, 'M');
    }
    /* (a) the header the last entry before the terminator: clip 0 the terminator, clips 1-2 past it */
    table(&termDisc, ENTRIES - 1);
    entry(&termDisc, ENTRIES + 2, PAST_LBA, CLIP_SECTORS * XA_FORM2);
    /* (b), (c) the last clip the last entry before the terminator */
    table(&goodDisc, ENTRIES - 1 - CLIPS);
    table(&maxDisc, ENTRIES - 1 - CLIPS);
    /* (c) clip 1 (at 20): two whole frames, the last numbered 0x7FFFFFFF */
    for (int p = 0; p < PER_FRAME; p++) video(maxSectors[20 + p], 20 + p, 'M', 0x7FFFFFFE, p);
    for (int p = 0; p < PER_FRAME; p++) video(maxSectors[24 + p], 24 + p, 'M', 0x7FFFFFFF, p);
    /* the running movie: frames 1-4 */
    for (int f = 0; f < RUN_SECTORS / PER_FRAME; f++)
        for (int p = 0; p < PER_FRAME; p++)
            video(runningSectors[RUN_BASE + f * PER_FRAME + p], RUN_BASE + f * PER_FRAME + p, 'R', (uint32_t)f + 1, p);
}

static void use(const char* path) { settingsSet("movie_image1", path); }
static void begin(int clip) { movieVideoBegin(1, clip, RUN_BASE, RUN_SECTORS, CLIPS); }

/* ---- the cases ---- */

static void caseA(void) {
    Movies m = {0};
    char why[256] = "";
    m.image = &termDisc;
    int ok = readMovies(&m, why, sizeof(why));
    int lba = -1, sectors = -1;
    int clip = ok && clipOf(&m, 2, &lba, &sectors);
    EXPECT('a', !ok, "a directory at entry %d of %d accepted (%d clips; clip 2 %s at %d)", m.first, m.info.entries,
           m.count, clip ? "read" : "unread", lba);

    use("term.bin");
    for (int c = 0; c < CLIPS; c++) {
        begin(c);
        EXPECT('a', !mv.active, "clip %d past the terminator active from %d+%d", c, mv.srcBegin, mv.srcSectors);
        movieVideoSeek(RUN_BASE);
        uint8_t raw[RAW];
        for (int lba2 = RUN_BASE; lba2 < RUN_BASE + RUN_SECTORS; lba2++) {
            memcpy(raw, runningSectors[lba2], RAW);
            movieVideoSector(lba2, raw);
            EXPECT('a', !memcmp(raw, runningSectors[lba2], RAW), "clip %d: sector %d changed (to %c)", c, lba2,
                   raw[TAG]);
        }
    }
    movieVideoEnd();
}

static void caseB(void) {
    Movies m = {0};
    char why[256] = "";
    m.image = &goodDisc;
    int ok = readMovies(&m, why, sizeof(why));
    EXPECT('b', ok && m.count == CLIPS && m.first + 1 + m.count == m.info.entries,
           "a well-formed directory: ok %d, %d clips from entry %d of %d", ok, m.count, m.first, m.info.entries);
    use("good.bin");
    for (int c = 0; c < CLIPS; c++) {
        begin(c);
        EXPECT('b', mv.active && mv.srcBegin == 10 * (c + 1) && mv.srcSectors == CLIP_SECTORS,
               "clip %d: active %d from %d+%d", c, mv.active, mv.srcBegin, mv.srcSectors);
    }
    movieVideoSeek(RUN_BASE);
    uint8_t raw[RAW];
    memcpy(raw, runningSectors[RUN_BASE], RAW);
    movieVideoSector(RUN_BASE, raw);
    EXPECT('b', raw[TAG] == 'G', "the source's sector not served: %c", raw[TAG]);
    movieVideoEnd();
}

static void caseC(void) {
    int last = lastFrame(readSource, &maxDisc, 20, 20 + CLIP_SECTORS);
    EXPECT('c', last == 0x7FFFFFFF, "the source's last whole frame %d", last);
    use("max.bin");
    begin(1);
    EXPECT('c', mv.active && mv.srcBegin == 20, "clip 1: active %d from %d", mv.active, mv.srcBegin);
    EXPECT('c', mv.fallback == RUN_BASE + RUN_SECTORS, "fallback %d, the running movie ends at %d", mv.fallback,
           RUN_BASE + RUN_SECTORS);
    movieVideoEnd();
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    testSetEnv("XG_SETTINGS", "none");
    build();
    settingsSet("movie_video", "image");
    caseA();
    caseB();
    caseC();
    printf("moviedirtest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
