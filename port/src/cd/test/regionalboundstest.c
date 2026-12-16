/* Japanese cutscene audio's movie directories (cd/regional.c, regionalMovieBegin, xg-1cj4g), disc-free: the
 * running disc's and the Japanese source's directory bounds in their file tables, on synthetic tables built in
 * memory.
 *
 * The running disc's tables come from a stub of driveImageIndex; the Japanese Disc 1 source is set directly in
 * regional.c's sources[0] (attempted, a sentinel image, its table and directories). The directory table's entry
 * 0x19 names the table index after the movie directory's header, whose size is minus its clip count; clip k
 * follows the header at index header + 1 + k. regional.c is included whole (its statics checked directly);
 * settings.c runs with XG_SETTINGS=none. Built with -fsanitize=signed-integer-overflow where available.
 *
 *   a  well-formed tables: the running clip is found and its Japanese clip plays (audio 1)
 *   b  a running directory whose last clip is the table's last entry is still found
 *   c  a running directory whose header is the table's last entry (its clip past the table): no movie
 *   d  a Japanese directory whose header is the table's last entry (its clip in the directories past the
 *      table): the movie plays with its own audio
 *   e  a Japanese directory entry of 0xFFFF (its header far past the table): its own audio
 *   f  a Japanese directory header of size INT32_MIN: its own audio, no signed overflow
 *   g  a running directory header of size INT32_MIN: no movie, no signed overflow
 *
 * An argument of case letters runs only those (all of them without one); e runs last, as reading that far past
 * the table may crash. */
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
    ENTRIES = 32768 / 7, /* the file table's entries */
    LAST = ENTRIES - 1,
    RUN_HEADER = 200,
    RUN_CLIPS = 3,
    RUN_SECTORS = 10,
    JP_HEADER = 300,
    JP_CLIPS = 17,
};

struct CdDisc {
    int unused;
};
static CdDisc sentinel;
static uint8_t runTable[CD_FILE_TABLE_BYTES], runDirs[CD_DIRECTORY_BYTES];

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
int cdDiscIsJapanese(void) { return 0; }
CdDisc* discOpen(const char* path) {
    (void)path;
    return NULL;
}
void discClose(CdDisc* disc) { (void)disc; }
void discWarm(const CdDisc* disc) { (void)disc; }
int discRead(CdDisc* disc, int lba, uint8_t* out) {
    (void)disc;
    (void)lba;
    (void)out;
    return 0;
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
static int runLba(int clip) { return 1000 * (clip + 1); }
static int jpLba(int clip) { return 5000 + 100 * clip; }
static int jpSectors(int clip) { return 20 + clip; }

/* The running disc 1: its directory's header at `header`, its clips after it while they are in the table. */
static void running(int header, uint32_t size) {
    memset(runTable, 0, sizeof(runTable));
    memset(runDirs, 0xFF, sizeof(runDirs));
    entry(runTable, header, 0, size);
    for (int k = 0; k < RUN_CLIPS && header + 1 + k < ENTRIES; k++)
        entry(runTable, header + 1 + k, runLba(k), RUN_SECTORS * 2336);
    runDirs[2 * 0x19] = (uint8_t)(header + 1);
    runDirs[2 * 0x19 + 1] = (uint8_t)((header + 1) >> 8);
    runDirs[2 * 60] = 1;
    runDirs[2 * 60 + 1] = 0;
}
/* The Japanese Disc 1: its directory entry `dir` (the header at dir - 1) of size `size`. */
static void japanese(int dir, uint32_t size) {
    Source* s = &sources[0];
    memset(s->table, 0, sizeof(s->table));
    memset(s->dirs, 0xFF, sizeof(s->dirs));
    s->dirs[0x19] = (uint16_t)dir;
    s->dirs[60] = 1;
    if (dir >= 1 && dir - 1 < ENTRIES) entry(s->table, dir - 1, 0, size);
    for (int k = 0; k < JP_CLIPS && dir + k < ENTRIES; k++) entry(s->table, dir + k, jpLba(k), jpSectors(k) * 2336);
    s->image = &sentinel;
    s->attempted = 1;
    snprintf(s->path, sizeof(s->path), "jp1.bin");
}
static void begin(int clip) { regionalMovieBegin(runLba(clip) + 2); }

/* ---- the cases ---- */

static void caseA(void) {
    running(RUN_HEADER, (uint32_t)-RUN_CLIPS);
    japanese(JP_HEADER + 1, (uint32_t)-JP_CLIPS);
    for (int c = 0; c < RUN_CLIPS; c++) {
        begin(c);
        EXPECT('a', movie.active && movie.disc == 1 && movie.clip == c && movie.baseLba == runLba(c),
               "clip %d: active %d, disc %d clip %d from %d", c, movie.active, movie.disc, movie.clip, movie.baseLba);
        EXPECT('a', movie.audio == 1 && movie.sourceLba == jpLba(c) && movie.sourceSectors == jpSectors(c),
               "clip %d: audio %d from %d+%d", c, movie.audio, movie.sourceLba, movie.sourceSectors);
    }
    regionalMovieEnd();
}

static void caseB(void) {
    running(LAST - RUN_CLIPS, (uint32_t)-RUN_CLIPS);
    japanese(JP_HEADER + 1, (uint32_t)-JP_CLIPS);
    begin(RUN_CLIPS - 1);
    EXPECT('b', movie.active && movie.clip == RUN_CLIPS - 1 && movie.audio == 1,
           "the table's last entry as the last clip: active %d, clip %d, audio %d", movie.active, movie.clip,
           movie.audio);
    regionalMovieEnd();
}

static void caseC(void) {
    running(LAST, (uint32_t)-1);
    japanese(JP_HEADER + 1, (uint32_t)-JP_CLIPS);
    regionalMovieBegin(0);
    EXPECT('c', !movie.active, "a header at the last entry: active %d, clip %d", movie.active, movie.clip);
    begin(0);
    EXPECT('c', !movie.active, "a header at the last entry: active %d, clip %d", movie.active, movie.clip);
    regionalMovieEnd();
}

static void caseD(void) {
    running(RUN_HEADER, (uint32_t)-RUN_CLIPS);
    japanese(LAST + 1, (uint32_t)-1);
    begin(0);
    EXPECT('d', movie.active && movie.clip == 0 && movie.audio == 0,
           "a Japanese header at the last entry: active %d, audio %d from %d+%d", movie.active, movie.audio,
           movie.sourceLba, movie.sourceSectors);
    regionalMovieEnd();
}

static void caseE(void) {
    running(RUN_HEADER, (uint32_t)-RUN_CLIPS);
    japanese(0xFFFF, (uint32_t)-JP_CLIPS);
    begin(1);
    EXPECT('e', movie.active && movie.clip == 1 && movie.audio == 0,
           "a Japanese directory of 0xFFFF: active %d, audio %d from %d+%d", movie.active, movie.audio,
           movie.sourceLba, movie.sourceSectors);
    regionalMovieEnd();
}

static void caseF(void) {
    running(RUN_HEADER, (uint32_t)-RUN_CLIPS);
    japanese(JP_HEADER + 1, 0x80000000u);
    begin(1);
    EXPECT('f', movie.active && movie.clip == 1 && movie.audio == 0,
           "a Japanese header of size INT32_MIN: active %d, audio %d from %d+%d", movie.active, movie.audio,
           movie.sourceLba, movie.sourceSectors);
    regionalMovieEnd();
}

static void caseG(void) {
    running(RUN_HEADER, 0x80000000u);
    japanese(JP_HEADER + 1, (uint32_t)-JP_CLIPS);
    begin(0);
    EXPECT('g', !movie.active, "a running header of size INT32_MIN: active %d, clip %d", movie.active, movie.clip);
    regionalMovieEnd();
}

int main(int argc, char** argv) {
    const char* only = argc > 1 ? argv[1] : "abcdefg";
    setvbuf(stdout, NULL, _IONBF, 0); /* each failure kept if a later case traps */
    testSetEnv("XG_SETTINGS", "none");
    settingsSet("japanese_cutscene_audio", "1");
    static const struct { char letter; void (*run)(void); } cases[] = {
        {'a', caseA}, {'b', caseB}, {'c', caseC}, {'d', caseD}, {'f', caseF}, {'g', caseG}, {'e', caseE},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        if (strchr(only, cases[i].letter)) cases[i].run();
    printf("regionalboundstest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
