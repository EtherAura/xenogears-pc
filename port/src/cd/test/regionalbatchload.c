/* Japanese battle voices in a batched load (cd/regional.c, pcRegionalBatch, called by batchStartLoadingFiles in
 * src/main/filesystem.c; xg-ewd7k), disc-free: the running disc's file table, the Japanese sources' and every sector
 * are synthetic, built by this test (the 'seds'/'wds ' payloads from literal tags and counters).
 *
 * As regionalbanktest.c: the running disc's files come from a stub of cdReadRawSector, the Japanese sources' from a
 * stub of discRead, each serving Mode 2 Form 1 sectors from its own store; the sources are set directly in
 * regional.c's sources[], battle voices on in its statics, netplay off. regional.c is included whole; settings.c
 * runs with XG_SETTINGS=none. pcRegionalFile caches merged banks for the process: setup() empties that cache.
 *
 * The batch's `first` is dir 0x2d's first index, so a command's m0_fileIndex is its file number there: 1-0x11 are
 * plain files, 0x12-0x5c battle-voice files. Every destination starts filled with its own sentinel pattern, so a
 * byte written (or not) is seen.
 *
 *   a  no regional file (plain files, an eligible file with no Japanese counterpart, an empty batch): 0, nothing
 *      written, nothing cached
 *   b  a mixed batch: 1; the merged banks as pcRegionalFile gives them, the plain files' disc bytes with zeros to a
 *      multiple of 4, the sentinel after each; a null m4_loadPtr is skipped (its file is unreadable)
 *   c  1024 commands and no terminator: 0, nothing written (a regional file among them); 1023 and a terminator: 1
 *   d  a running-disc read failure on a plain file in a changed batch (its only sector; the second of two; before
 *      or after the banks): -1, every destination untouched */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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
    RUN_2D = 1001, /* the running disc's directories (their first file's index plus 1) */
    RUN_2C = 901,
    JP_2D = 2101, /* the Japanese discs': elsewhere, so the file number is what maps them */
    JP_2C = 1951,
    FIRST = RUN_2D - 1, /* the batch's directory: dir 0x2d */
    STORE_SECTORS = 256,
    BUFS = 4,
    DST = 8192,
};

/* ---- the synthetic discs ---- */

typedef struct {
    uint8_t bytes[STORE_SECTORS * 2048];
    int next, reads, failLba;
} Store;
static Store runStore, jpStore[2];
struct CdDisc {
    int disc;
};
static CdDisc sentinel[2] = {{1}, {2}};
static uint8_t runTable[CD_FILE_TABLE_BYTES];
static unsigned short runDirs[61];

static int storeSector(Store* st, int lba, uint8_t out[2352]) {
    st->reads++;
    if (lba < 0 || lba >= STORE_SECTORS || lba == st->failLba) return 0;
    memset(out, 0, 2352);
    out[15] = 2;
    out[18] = out[22] = 0x08;
    memcpy(out + 24, st->bytes + (size_t)lba * 2048, 2048);
    return 1;
}
static void resetStore(Store* st) {
    memset(st->bytes, 0, sizeof(st->bytes));
    st->next = 1;
    st->reads = 0;
    st->failLba = -1;
}

/* ---- the stubs (cd_internal.h, cd.h, verify.h, setup.h, uihooks.h, savestate.h) ---- */

int netplayActive(void) { return 0; }
int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]) { return storeSector(&runStore, lba, out); }
int cdDiscIsJapanese(void) { return 0; }
CdDisc* discOpen(const char* path) {
    (void)path;
    return NULL;
}
void discClose(CdDisc* disc) { (void)disc; }
void discWarm(const CdDisc* disc) { (void)disc; }
int discRead(CdDisc* disc, int lba, uint8_t* out) { return disc && storeSector(&jpStore[disc->disc - 1], lba, out); }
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

/* ---- the tables and files ---- */

static void entry(uint8_t* t, int index, int lba, uint32_t size) {
    uint8_t* e = t + 7 * index;
    e[0] = (uint8_t)lba;
    e[1] = (uint8_t)(lba >> 8);
    e[2] = (uint8_t)(lba >> 16);
    for (int i = 0; i < 4; i++) e[3 + i] = (uint8_t)(size >> (8 * i));
}
static int runIndex(int file) { return FIRST + file - 1; }
static int place(Store* st, uint8_t* table, int index, const uint8_t* data, int size) {
    int lba = st->next, sectors = size > 0 ? (size + 2047) / 2048 : 1;
    if (lba + sectors > STORE_SECTORS) {
        printf("FAIL: the synthetic store is full\n");
        exit(2);
    }
    memcpy(st->bytes + (size_t)lba * 2048, data, (size_t)size);
    entry(table, index, lba, (uint32_t)size);
    st->next += sectors;
    return lba;
}
static int putOwn(int file, const uint8_t* data, int size) { return place(&runStore, runTable, runIndex(file), data, size); }
static int putJp(int file, const uint8_t* data, int size) {
    return place(&jpStore[0], sources[0].table, JP_2D - 1 + file - 1, data, size);
}

static uint8_t filler(int tag, int i) { return (uint8_t)(tag * 37 + i * 11 + 1); }
/* A voice bundle: a count of 5, six offsets, sections of len[] bytes (3 starts "seds", 4 "wds "). Its size. */
static int bundle(uint8_t* out, int tag, const int len[5]) {
    unsigned off[6] = {28};
    for (int i = 0; i < 5; i++) off[i + 1] = off[i] + (unsigned)len[i];
    int size = (int)off[5];
    for (int i = 28; i < size; i++) out[i] = filler(tag, i);
    put32(out, 5);
    for (int i = 0; i < 6; i++) put32(out + 4 + 4 * i, off[i]);
    memcpy(out + off[3], "seds", 4);
    memcpy(out + off[4], "wds ", 4);
    return size;
}
/* A file of `size` bytes: `magic` (if any), then filler. Its size. */
static int whole(uint8_t* out, const char* magic, int tag, int size) {
    for (int i = 0; i < size; i++) out[i] = filler(tag, i);
    if (magic) memcpy(out, magic, 4);
    return size;
}

/* Running Disc 1 and Japanese Disc 1's source, empty; battle voices on; an empty cache. */
static void setup(void) {
    for (int i = 0; i < cacheCount; i++) free(cache[i].bytes);
    memset(cache, 0, sizeof(cache));
    cacheCount = 0;
    resetStore(&runStore);
    memset(runTable, 0, sizeof(runTable));
    memset(runDirs, 0xFF, sizeof(runDirs));
    runDirs[0x2d] = RUN_2D;
    runDirs[0x2c] = RUN_2C;
    runDirs[60] = 1;
    for (int d = 0; d < 2; d++) {
        Source* s = &sources[d];
        resetStore(&jpStore[d]);
        memset(s->table, 0, sizeof(s->table));
        memset(s->dirs, 0xFF, sizeof(s->dirs));
        s->dirs[0x2d] = JP_2D;
        s->dirs[0x2c] = JP_2C;
        s->dirs[60] = (uint16_t)(d + 1);
        s->image = &sentinel[d];
        s->attempted = 1;
        snprintf(s->path, sizeof(s->path), "jp%d.bin", d + 1);
    }
    initialized = 1;
    settled = 1;
    battle = 1;
}

/* The destinations, each filled with a pattern of its own. */
static uint8_t dst[BUFS][DST];
static uint8_t pattern(int b, int i) { return (uint8_t)(0xA5 ^ (b * 29 + i * 7)); }
static void fillDst(void) {
    for (int b = 0; b < BUFS; b++)
        for (int i = 0; i < DST; i++) dst[b][i] = pattern(b, i);
}
/* Whether destination `b` holds its pattern from byte `from` on. */
static int untouchedFrom(int b, int from) {
    for (int i = from; i < DST; i++)
        if (dst[b][i] != pattern(b, i)) return 0;
    return 1;
}
static void allUntouched(char c, const char* what) {
    for (int b = 0; b < BUFS; b++) EXPECT(c, untouchedFrom(b, 0), "%s: destination %d written", what, b);
}
/* Destination `b` holds the running disc's plain file `file` (its disc bytes, zeros to a multiple of 4), then its
 * pattern. */
static void holdsPlain(char c, int b, int file) {
    int size = entrySize(runTable, runIndex(file)), lba = entryLba(runTable, runIndex(file));
    int rounded = (size + 3) & ~3, zero = 1;
    for (int i = size; i < rounded; i++) zero &= dst[b][i] == 0;
    EXPECT(c, !memcmp(dst[b], runStore.bytes + (size_t)lba * 2048, (size_t)size) && zero && untouchedFrom(b, rounded),
           "plain file %02X (%d bytes) in destination %d not its disc bytes rounded to %d", file, size, b, rounded);
}
/* Destination `b` holds the merged bank of `file` as pcRegionalFile gives it (from its cache), then its pattern;
 * not the running disc's own bytes. */
static void holdsMerged(char c, int b, int file) {
    static uint8_t want[DST];
    int before = runStore.reads + jpStore[0].reads;
    int n = pcRegionalFile(runIndex(file), runTable, runDirs, want);
    int lba = entryLba(runTable, runIndex(file)), own = entrySize(runTable, runIndex(file));
    EXPECT(c, n > 0 && runStore.reads + jpStore[0].reads == before, "file %02X: not cached (%d bytes)", file, n);
    EXPECT(c, n > 0 && !memcmp(dst[b], want, (size_t)n) && untouchedFrom(b, n),
           "file %02X in destination %d not its %d merged bytes", file, b, n);
    EXPECT(c, memcmp(dst[b], runStore.bytes + (size_t)lba * 2048, (size_t)own) != 0,
           "file %02X in destination %d: the running disc's own bytes", file, b);
}

static LoadingBatchCommand cmds[1025];
static void command(int i, int file, void* to) {
    cmds[i].m0_fileIndex = (u16)file;
    cmds[i].m2 = 0;
    cmds[i].m4_loadPtr = to;
}
static int batch(void) { return pcRegionalBatch(cmds, FIRST, runTable, runDirs); }

static const int ownLen[5] = {5, 6, 7, 9, 10}, jpLen[5] = {3, 4, 5, 21, 14};
/* The files the cases use: plain 2 (101 bytes), 3 (2101, two sectors), 4 (64); banks 0x12 (merged bundle) and
 * 0x20 (merged whole file). Their first lbas in lba[]. */
static int lba[0x21];
static void files(void) {
    static uint8_t b[4096];
    lba[2] = putOwn(2, b, whole(b, NULL, 2, 101));
    lba[3] = putOwn(3, b, whole(b, NULL, 3, 2101));
    lba[4] = putOwn(4, b, whole(b, NULL, 4, 64));
    lba[0x12] = putOwn(0x12, b, bundle(b, 5, ownLen));
    putJp(0x12, b, bundle(b, 6, jpLen));
    lba[0x20] = putOwn(0x20, b, whole(b, "wds ", 7, 201));
    putJp(0x20, b, whole(b, "wds ", 8, 300));
}

/* ---- the cases ---- */

static void caseA(void) {
    static uint8_t b[512];
    setup();
    files();
    /* An eligible file with no Japanese counterpart (its entry empty): no merge. */
    putOwn(0x13, b, bundle(b, 9, ownLen));
    fillDst();
    command(0, 2, dst[0]);
    command(1, 3, dst[1]);
    command(2, 0x13, dst[2]);
    command(3, 4, dst[3]);
    command(4, 0, NULL);
    int r = batch();
    EXPECT('a', r == 0, "plain files and an unmerged bank: %d, not 0", r);
    allUntouched('a', "no regional file");
    EXPECT('a', cacheCount == 0, "%d cached", cacheCount);
    command(0, 0, NULL);
    r = batch();
    EXPECT('a', r == 0, "an empty batch: %d, not 0", r);
    allUntouched('a', "an empty batch");
}

static void caseB(void) {
    setup();
    files();
    /* The skipped command's file is unreadable: reading it would fail the batch. */
    runStore.failLba = lba[3];
    fillDst();
    command(0, 0x12, dst[0]);
    command(1, 2, dst[1]);
    command(2, 3, NULL);
    command(3, 0x20, dst[2]);
    command(4, 4, dst[3]);
    command(5, 0, NULL);
    int r = batch();
    EXPECT('b', r == 1, "a mixed batch: %d, not 1", r);
    EXPECT('b', cacheCount == 2, "%d cached, not the 2 banks", cacheCount);
    holdsMerged('b', 0, 0x12);
    holdsPlain('b', 1, 2);
    holdsMerged('b', 2, 0x20);
    holdsPlain('b', 3, 4);
}

static void caseC(void) {
    setup();
    files();
    fillDst();
    for (int i = 0; i < 1024; i++) command(i, i & 1 ? 2 : 0x12, NULL);
    cmds[0].m4_loadPtr = dst[0];
    cmds[1].m4_loadPtr = dst[1];
    command(1024, 0, NULL);
    cmds[1024].m0_fileIndex = 2; /* never read: the cap stops before it */
    int r = batch();
    EXPECT('c', r == 0, "1024 commands, no terminator: %d, not 0", r);
    EXPECT('c', cacheCount == 1, "the bank among them not merged (%d cached)", cacheCount);
    allUntouched('c', "1024 commands");
    /* 1023 and a terminator: loaded. */
    command(1023, 0, NULL);
    r = batch();
    EXPECT('c', r == 1, "1023 commands and a terminator: %d, not 1", r);
    holdsMerged('c', 0, 0x12);
    holdsPlain('c', 1, 2);
    EXPECT('c', untouchedFrom(2, 0) && untouchedFrom(3, 0), "destinations 2-3 written");
}

static void caseD(void) {
    static const char* const what[] = {
        "plain file 2's sector, before the banks", "plain file 2's sector, after the banks",
        "plain file 3's second sector",
    };
    for (int how = 0; how < 3; how++) {
        setup();
        files();
        fillDst();
        int bad = how == 2 ? 3 : 2;
        runStore.failLba = lba[bad] + (how == 2);
        if (how == 0) {
            command(0, bad, dst[0]);
            command(1, 0x12, dst[1]);
            command(2, 0x20, dst[2]);
            command(3, 4, dst[3]);
        } else {
            command(0, 0x12, dst[0]);
            command(1, 4, dst[1]);
            command(2, 0x20, dst[2]);
            command(3, bad, dst[3]);
        }
        command(4, 0, NULL);
        int r = batch();
        EXPECT('d', r == -1, "%s fails: %d, not -1", what[how], r);
        EXPECT('d', cacheCount == 2, "%s: %d cached, not the 2 banks", what[how], cacheCount);
        allUntouched('d', what[how]);
    }
}

int main(int argc, char** argv) {
    const char* only = argc > 1 ? argv[1] : "abcd";
    setvbuf(stdout, NULL, _IONBF, 0);
    testSetEnv("XG_SETTINGS", "none");
    static const struct { char letter; void (*run)(void); } cases[] = {
        {'a', caseA}, {'b', caseB}, {'c', caseC}, {'d', caseD},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        if (strchr(only, cases[i].letter)) cases[i].run();
    setup(); /* frees the cache */
    printf("regionalbatchload: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
