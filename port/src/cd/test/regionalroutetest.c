/* Japanese cutscene audio's XA routing (cd/regional.c, regionalMovieBegin and regionalMovieSector, xg-g8rm7),
 * disc-free: the running disc's movie directory, the Japanese source's and every sector are synthetic, built
 * by this test.
 *
 * The running disc's tables come from a stub of driveImageIndex; the Japanese sources are set directly in
 * regional.c's sources[] (attempted, a sentinel image per disc, their tables and directories). The source's
 * sectors come from a stub of discRead that builds each one from its image and lba (mode 2, an XA audio
 * submode, the coding byte `jpCoding`, a payload no other sector shares). regional.c is included whole (its
 * statics checked directly); settings.c runs with XG_SETTINGS=none.
 *
 *   a  the clip search: the clip whose sector range holds the lba, its first and last sector; an lba before,
 *      between or after the clips leaves no movie
 *   b  Disc 1: a video sector passes untouched; an audio sector takes the Japanese payload of sector 7 of its
 *      8-sector group in the source clip, the base's bytes 0-23 and 2328-2351 kept
 *   c  silence: a Japanese sector of another coding byte (19), a group past the source's sectors, a failed read
 *   d  Disc 2: clip 6 keeps its own audio; clip 7 reads Japanese clip 7; clips 8-11 read Japanese clip 6 at
 *      +3600/+2000/+2300/+2900 frames (10 sectors a frame)
 *   e  the feature off, or a Japanese running disc: sectors unchanged
 *   f  regionalMovieEnd clears the movie: sectors unchanged after it */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../../test/env.h"
#include "../regional.c"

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
    RUN_HEADER = 200,
    RUN_SECTORS = 400, /* every running clip's (no release clip has 400: clipOwnPictures reads no sector) */
    RUN_GAP = 100,
    JP_HEADER = 300,
    JP_CLIPS_DISC1 = 17,
    JP_CLIPS_DISC2 = 8, /* Disc 2's Japanese directory ends at clip 7: clips 8-11 read its clip 6 */
    JP_SHORT_CLIP = 1,  /* Disc 1's Japanese clip 1 is shorter than the running one */
    JP_SHORT_SECTORS = 196,
    JP_LONG_SECTORS = 40000, /* Disc 2's Japanese clip 6: room for +3600 frames and a running clip */
    CODING = 0x01,
    OTHER_CODING = 0x05,
};

struct CdDisc {
    int disc;
};
static CdDisc sentinel[2] = {{1}, {2}};
static uint8_t runTable[CD_FILE_TABLE_BYTES], runDirs[CD_DIRECTORY_BYTES];
static int japaneseDisc, jpCoding = CODING, failRead;
static const CdDisc* lastImage;
static int lastLba, reads;

/* ---- the synthetic sectors ---- */

static uint8_t pattern(int tag, int lba, int i) { return (uint8_t)(lba * 131 + (lba >> 8) * 17 + i * 7 + tag * 29); }
/* A Japanese source's sector: mode 2, XA audio (realtime, form 2, audio), the coding byte, its own payload. */
static void jpSector(const CdDisc* image, int lba, uint8_t out[2352]) {
    for (int i = 0; i < 2352; i++) out[i] = pattern(10 + image->disc, lba, i);
    out[15] = 2;
    out[16] = out[20] = 1;
    out[17] = out[21] = 1;
    out[18] = out[22] = 0x64;
    out[19] = out[23] = (uint8_t)jpCoding;
}
/* A running disc's sector: an audio sector (0x64) or a video one (0x48), the base's own bytes. */
static void runSector(int lba, int submode, uint8_t out[2352]) {
    for (int i = 0; i < 2352; i++) out[i] = pattern(1, lba, i);
    out[15] = 2;
    out[16] = out[20] = 1;
    out[17] = out[21] = 1;
    out[18] = out[22] = (uint8_t)submode;
    out[19] = out[23] = CODING;
}

/* ---- the stubs (cd_internal.h, cd.h, verify.h, setup.h, uihooks.h, savestate.h) ---- */

int driveImageIndex(uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_DIRECTORY_BYTES]) {
    memcpy(table, runTable, CD_FILE_TABLE_BYTES);
    memcpy(dirs, runDirs, CD_DIRECTORY_BYTES);
    return 1;
}
int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]) {
    (void)lba;
    (void)out;
    return 0;
}
int cdDiscIsJapanese(void) { return japaneseDisc; }
CdDisc* discOpen(const char* path) {
    (void)path;
    return NULL;
}
void discClose(CdDisc* disc) { (void)disc; }
void discWarm(const CdDisc* disc) { (void)disc; }
int discRead(CdDisc* disc, int lba, uint8_t* out) {
    reads++;
    lastImage = disc;
    lastLba = lba;
    if (failRead || !disc) return 0;
    jpSector(disc, lba, out);
    return 1;
}
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    (void)path;
    (void)info;
    snprintf(why, size, "not in this test");
    return 0;
}
int cdFindImageBeside(const char* image, const char* region, int disc, char* out, size_t size) {
    (void)image;
    (void)region;
    (void)disc;
    (void)out;
    (void)size;
    return 0;
}
const char* cdSwapPath(int which) {
    (void)which;
    return NULL;
}
int cdSetupPath(const char* path, char* out, size_t size) { return snprintf(out, size, "%s", path) > 0; }
int l10nLanguage(void) { return 0; }
const char* l10nLanguageCode(int i) {
    (void)i;
    return "en";
}
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    (void)tag;
    (void)p;
    (void)n;
}

/* ---- the tables ---- */

static void entry(uint8_t* t, int index, int lba, uint32_t size) {
    uint8_t* e = t + 7 * index;
    e[0] = (uint8_t)lba;
    e[1] = (uint8_t)(lba >> 8);
    e[2] = (uint8_t)(lba >> 16);
    for (int i = 0; i < 4; i++) e[3 + i] = (uint8_t)(size >> (8 * i));
}
static int runLba(int clip) { return 1000 + (RUN_SECTORS + RUN_GAP) * clip; }
static int jpLba(int clip) { return 100000 + 50000 * clip; }
static int jpSectors(int disc, int clip) {
    if (disc == 1 && clip == JP_SHORT_CLIP) return JP_SHORT_SECTORS;
    if (disc == 2 && clip == 6) return JP_LONG_SECTORS;
    return 1000;
}

/* The running disc `disc`: `clips` clips of RUN_SECTORS each, RUN_GAP sectors apart. */
static void running(int disc, int clips) {
    memset(runTable, 0, sizeof(runTable));
    memset(runDirs, 0xFF, sizeof(runDirs));
    entry(runTable, RUN_HEADER, 0, (uint32_t)-clips);
    for (int k = 0; k < clips; k++) entry(runTable, RUN_HEADER + 1 + k, runLba(k), RUN_SECTORS * 2336);
    runDirs[2 * 0x19] = (uint8_t)(RUN_HEADER + 1);
    runDirs[2 * 0x19 + 1] = (uint8_t)((RUN_HEADER + 1) >> 8);
    runDirs[2 * 60] = (uint8_t)disc;
    runDirs[2 * 60 + 1] = 0;
}
/* The Japanese Disc `disc`: its directory of `clips` clips. */
static void japanese(int disc, int clips) {
    Source* s = &sources[disc - 1];
    memset(s->table, 0, sizeof(s->table));
    memset(s->dirs, 0xFF, sizeof(s->dirs));
    s->dirs[0x19] = (uint16_t)(JP_HEADER + 1);
    s->dirs[60] = (uint16_t)disc;
    entry(s->table, JP_HEADER, 0, (uint32_t)-clips);
    for (int k = 0; k < clips; k++) entry(s->table, JP_HEADER + 1 + k, jpLba(k), (uint32_t)(jpSectors(disc, k) * 2336));
    s->image = &sentinel[disc - 1];
    s->attempted = 1;
    snprintf(s->path, sizeof(s->path), "jp%d.bin", disc);
}
static void setup(int disc) {
    running(disc, disc == 1 ? 3 : 12);
    japanese(1, JP_CLIPS_DISC1);
    japanese(2, JP_CLIPS_DISC2);
    japaneseDisc = 0;
    jpCoding = CODING;
    failRead = 0;
    settingsSet("japanese_cutscene_audio", "1");
}

/* ---- the routing ---- */

/* The source sector an audio sector at `offset` in running disc `disc`'s clip `clip` reads: the frame shift
 * (10 sectors a frame), then sector 7 of that 8-sector group. */
static int expectedSourceOffset(int disc, int clip, int offset) {
    int shift = 0;
    if (disc == 2) shift = clip == 8 ? 3600 : clip == 9 ? 2000 : clip == 10 ? 2300 : clip == 11 ? 2900 : 0;
    return (offset + shift * 10) / 8 * 8 + 7;
}
/* Routes a running sector at `offset` in the current clip; 1 when it came back as `expect` says:
 *   0 unchanged, 1 the Japanese payload of `jpLbaWanted` (bytes 0-23 and 2328-2351 the base's), 2 silence. */
static int route(int offset, int submode, int expect, int jpLbaWanted, int disc, char c, const char* what) {
    uint8_t raw[2352], base[2352], jp[2352];
    int lba = movie.baseLba + offset;
    runSector(lba, submode, base);
    memcpy(raw, base, sizeof raw);
    regionalMovieSector(lba, raw);
    int ok;
    if (expect == 0) ok = !memcmp(raw, base, sizeof raw);
    else {
        int edges = !memcmp(raw, base, 24) && !memcmp(raw + 2328, base + 2328, 24);
        if (expect == 1) {
            jpSector(&sentinel[disc - 1], jpLbaWanted, jp);
            ok = edges && !memcmp(raw + 24, jp + 24, 2304);
        } else {
            static const uint8_t zero[2304];
            ok = edges && !memcmp(raw + 24, zero, 2304);
        }
    }
    EXPECT(c, ok, "%s: offset %d, expected %s (last read disc %d lba %d)", what, offset,
           expect == 0 ? "unchanged" : expect == 1 ? "the Japanese payload" : "silence",
           lastImage ? lastImage->disc : 0, lastLba);
    return ok;
}

/* ---- the cases ---- */

static void caseA(void) {
    setup(1);
    for (int clip = 0; clip < 3; clip++) {
        int first = runLba(clip), last = first + RUN_SECTORS - 1;
        regionalMovieBegin(first);
        EXPECT('a', movie.active && movie.disc == 1 && movie.clip == clip && movie.baseLba == first,
               "clip %d's first sector: active %d, disc %d clip %d from %d", clip, movie.active, movie.disc,
               movie.clip, movie.baseLba);
        EXPECT('a', movie.audio == 1 && movie.sourceClip == clip && movie.sourceLba == jpLba(clip) &&
                        movie.sourceSectors == jpSectors(1, clip),
               "clip %d: audio %d from clip %d at %d+%d", clip, movie.audio, movie.sourceClip, movie.sourceLba,
               movie.sourceSectors);
        regionalMovieBegin(last);
        EXPECT('a', movie.active && movie.clip == clip && movie.baseLba == first, "clip %d's last sector: active %d clip %d",
               clip, movie.active, movie.clip);
    }
    static const struct { int lba; const char* what; } outside[] = {
        {0, "lba 0"},
        {999, "before clip 0"},
        {1000 + RUN_SECTORS, "clip 0's end (exclusive)"},
        {1000 + RUN_SECTORS + RUN_GAP - 1, "between clips 0 and 1"},
        {1000 + (RUN_SECTORS + RUN_GAP) * 2 + RUN_SECTORS, "after the last clip"},
    };
    for (size_t i = 0; i < sizeof(outside) / sizeof(outside[0]); i++) {
        regionalMovieBegin(runLba(0)); /* a movie active before: Begin ends it */
        regionalMovieBegin(outside[i].lba);
        EXPECT('a', !movie.active && !movie.audio, "%s (%d): active %d, audio %d", outside[i].what, outside[i].lba,
               movie.active, movie.audio);
    }
    regionalMovieEnd();
}

static void caseB(void) {
    setup(1);
    regionalMovieBegin(runLba(2) + 5);
    EXPECT('b', movie.active && movie.clip == 2 && movie.audio == 1, "clip 2: active %d audio %d", movie.active,
           movie.audio);
    int before = reads;
    route(0, 0x48, 0, 0, 1, 'b', "a video sector");
    route(123, 0x08, 0, 0, 1, 'b', "a data sector");
    EXPECT('b', reads == before, "video sectors read the source: %d reads", reads - before);
    for (int offset = 0; offset < RUN_SECTORS; offset += 37) {
        int want = jpLba(2) + expectedSourceOffset(1, 2, offset);
        route(offset, 0x64, 1, want, 1, 'b', "an audio sector");
        EXPECT('b', lastImage == &sentinel[0] && lastLba == want, "offset %d read disc %d lba %d, not %d", offset,
               lastImage ? lastImage->disc : 0, lastLba, want);
    }
    /* Every sector of one group reads the same: its sector 7. */
    for (int offset = 16; offset < 24; offset++) route(offset, 0x64, 1, jpLba(2) + 23, 1, 'b', "group 2");
    /* An audio sector before the clip's start is left alone. */
    {
        uint8_t raw[2352], base[2352];
        runSector(movie.baseLba - 1, 0x64, base);
        memcpy(raw, base, sizeof raw);
        regionalMovieSector(movie.baseLba - 1, raw);
        EXPECT('b', !memcmp(raw, base, sizeof raw), "a sector before the clip changed");
    }
    regionalMovieEnd();
}

static void caseC(void) {
    setup(1);
    regionalMovieBegin(runLba(0));
    jpCoding = OTHER_CODING;
    route(40, 0x64, 2, 0, 1, 'c', "a Japanese sector of another coding");
    jpCoding = CODING;
    failRead = 1;
    route(40, 0x64, 2, 0, 1, 'c', "a failed read");
    failRead = 0;
    route(40, 0x64, 1, jpLba(0) + 47, 1, 'c', "the same sector, readable");
    /* Japanese clip 1 has 196 sectors: offset 191's group ends at 191 (inside), offset 192's at 199 (past). */
    regionalMovieBegin(runLba(JP_SHORT_CLIP));
    EXPECT('c', movie.audio && movie.sourceSectors == JP_SHORT_SECTORS, "clip 1: audio %d, %d sectors", movie.audio,
           movie.sourceSectors);
    route(191, 0x64, 1, jpLba(JP_SHORT_CLIP) + 191, 1, 'c', "the last whole group");
    route(192, 0x64, 2, 0, 1, 'c', "a group past the source's sectors");
    route(RUN_SECTORS - 1, 0x64, 2, 0, 1, 'c', "the running clip's last sector");
    regionalMovieEnd();
}

static void caseD(void) {
    setup(2);
    regionalMovieBegin(runLba(6) + 1);
    EXPECT('d', movie.active && movie.disc == 2 && movie.clip == 6 && movie.audio == 0,
           "Disc 2 clip 6: active %d disc %d clip %d audio %d", movie.active, movie.disc, movie.clip, movie.audio);
    int before = reads;
    route(10, 0x64, 0, 0, 2, 'd', "Disc 2 clip 6 (its own audio)");
    EXPECT('d', reads == before, "Disc 2 clip 6 read the source: %d reads", reads - before);
    regionalMovieBegin(runLba(7));
    EXPECT('d', movie.clip == 7 && movie.audio == 1 && movie.sourceClip == 7 && movie.sourceLba == jpLba(7),
           "Disc 2 clip 7: clip %d audio %d from clip %d at %d", movie.clip, movie.audio, movie.sourceClip,
           movie.sourceLba);
    route(55, 0x64, 1, jpLba(7) + expectedSourceOffset(2, 7, 55), 2, 'd', "Disc 2 clip 7");
    static const int shift[] = {3600, 2000, 2300, 2900};
    for (int clip = 8; clip <= 11; clip++) {
        regionalMovieBegin(runLba(clip) + 3);
        EXPECT('d', movie.active && movie.clip == clip && movie.audio == 1 && movie.sourceClip == 6 &&
                        movie.sourceLba == jpLba(6) && movie.sourceSectors == JP_LONG_SECTORS,
               "Disc 2 clip %d: active %d audio %d from clip %d at %d+%d", clip, movie.active, movie.audio,
               movie.sourceClip, movie.sourceLba, movie.sourceSectors);
        static const int offsets[] = {0, 9, 10, 77, RUN_SECTORS - 1};
        for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
            int offset = offsets[i];
            int want = jpLba(6) + (offset + shift[clip - 8] * 10) / 8 * 8 + 7;
            EXPECT('d', want == jpLba(6) + expectedSourceOffset(2, clip, offset), "the shift table");
            route(offset, 0x64, 1, want, 2, 'd', "Disc 2 clips 8-11");
            EXPECT('d', lastImage == &sentinel[1] && lastLba == want, "clip %d offset %d read disc %d lba %d, not %d",
                   clip, offset, lastImage ? lastImage->disc : 0, lastLba, want);
        }
    }
    regionalMovieEnd();
}

static void caseE(void) {
    setup(1);
    settingsSet("japanese_cutscene_audio", "0");
    regionalMovieBegin(runLba(0) + 8);
    EXPECT('e', movie.active && movie.clip == 0 && movie.audio == 0 && !movie.japanese,
           "the feature off: active %d clip %d audio %d", movie.active, movie.clip, movie.audio);
    int before = reads;
    route(8, 0x64, 0, 0, 1, 'e', "the feature off");
    settingsSet("japanese_cutscene_audio", "1");
    japaneseDisc = 1;
    regionalMovieBegin(runLba(1) + 8);
    EXPECT('e', movie.active && movie.clip == 1 && movie.audio == 0 && movie.japanese,
           "a Japanese running disc: active %d clip %d audio %d japanese %d", movie.active, movie.clip, movie.audio,
           movie.japanese);
    route(8, 0x64, 0, 0, 1, 'e', "a Japanese running disc");
    EXPECT('e', reads == before, "the source read: %d reads", reads - before);
    japaneseDisc = 0;
    regionalMovieEnd();
}

static void caseF(void) {
    setup(1);
    regionalMovieBegin(runLba(0));
    route(30, 0x64, 1, jpLba(0) + 31, 1, 'f', "before the end");
    int baseLba = movie.baseLba;
    regionalMovieEnd();
    EXPECT('f', !movie.active && !movie.audio && !movie.baseLba && !movie.sourceLba && !movie.sourceSectors,
           "after the end: active %d audio %d", movie.active, movie.audio);
    uint8_t raw[2352], base[2352];
    runSector(baseLba + 30, 0x64, base);
    memcpy(raw, base, sizeof raw);
    int before = reads;
    regionalMovieSector(baseLba + 30, raw);
    EXPECT('f', !memcmp(raw, base, sizeof raw) && reads == before, "a sector after the end changed or read");
}

int main(int argc, char** argv) {
    const char* only = argc > 1 ? argv[1] : "abcdef";
    setvbuf(stdout, NULL, _IONBF, 0);
    testSetEnv("XG_SETTINGS", "none");
    static const struct { char letter; void (*run)(void); } cases[] = {
        {'a', caseA}, {'b', caseB}, {'c', caseC}, {'d', caseD}, {'e', caseE}, {'f', caseF},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        if (strchr(only, cases[i].letter)) cases[i].run();
    printf("regionalroutetest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
