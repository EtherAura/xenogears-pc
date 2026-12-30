/* Japanese battle voices' bundle merge, cache and netplay fallback (cd/regional.c, bundleOffsets and
 * pcRegionalFile, xg-b3tnx), disc-free: the running disc's file table, the Japanese sources' and every sector are
 * synthetic, built by this test (the 'seds'/'wds ' payloads from literal tags and counters).
 *
 * The running disc's files come from a stub of cdReadRawSector, the Japanese sources' from a stub of discRead, each
 * serving Mode 2 Form 1 sectors from its own synthetic store. The Japanese sources are set directly in regional.c's
 * sources[] (attempted, a sentinel image per disc, their tables and directories); the battle-voice setting directly
 * in its statics (initialized, settled, battle), netplayActive (weak in regional.c) by a definition here returning
 * `netplay`. regional.c is included whole; settings.c runs with XG_SETTINGS=none.
 *
 * regional.c has no way to empty its cache (its files stay for the process). Every case starts from an empty one:
 * setup() frees the cached bytes and zeroes cache[] and cacheCount directly, as only a test including the file can.
 *
 *   a  a merged 0x2d bundle (files 0x12 and 0x1e): the running disc's sections 0-2, the Japanese 3-4, header
 *      offsets 4 and 5 rewritten, its size max(length, own) rounded to 4; Disc 2 reads Japanese Disc 2
 *   b  bundleOffsets' refusals (no merge, nothing cached): a count of 4 or 6, 27 bytes, an offset past the size,
 *      decreasing offsets, offsets[0] < 28, no 'seds', no 'wds ', sections 3 or 4 shorter than 4; the running
 *      disc's bundle refused as well; sections of exactly 4 merge
 *   c  the whole file: dir 0x2d files 0x1f and 0x5c, dir 0x2c file 7 (the Japanese bytes, max size rounded to 4);
 *      refused when the magics differ, neither is one, a file is under 4 bytes, or a bundle sits at 0x1f
 *   d  no file and no read: files 1 and 0x11, file 0x5d, dir 0x2c files 6 and 8, another directory, an index out
 *      of the table, no table or dirs, a disc number of 0 or 3, no dir 0x2d, a Japanese running disc, battle voices
 *      off (netplay off)
 *   e  the cache: a second call copies the same bytes and size without reading (the stores changed meanwhile), a
 *      NULL copy too; the same index on Disc 2 is its own entry; battle voices turned off refuse it before the cache
 *   f  netplay off: a failed, short or Form 2 Japanese read, a bad Japanese entry, a failed running read or no
 *      source returns 0 and caches nothing (the next good read merges); netplay on, a failed Japanese read
 *      returns the running disc's bytes (the code's fallback)
 *   g  netplay on and no source (or battle voices off): the running disc's bytes, rounded to 4, cached; a refused
 *      merge falls back the same; no file still returns 0
 *   h  all 76 eligible indices of both discs (152) merge and are cached under CACHE_FILES, served again without
 *      reading; a full cache refuses a new file without reading */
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
    STORE_SECTORS = 256,
    GOT = 8192,
};

/* ---- the synthetic discs ---- */

typedef struct {
    uint8_t bytes[STORE_SECTORS * 2048];
    int next, reads, failLba, form2Lba;
} Store;
static Store runStore, jpStore[2];
struct CdDisc {
    int disc;
};
static CdDisc sentinel[2] = {{1}, {2}};
static uint8_t runTable[CD_FILE_TABLE_BYTES];
static unsigned short runDirs[61];
static int japaneseDisc, netplay;

/* A Mode 2 Form 1 data sector of the store's (Form 2 at form2Lba), or a failed read. */
static int storeSector(Store* st, int lba, uint8_t out[2352]) {
    st->reads++;
    if (lba < 0 || lba >= STORE_SECTORS || lba == st->failLba) return 0;
    memset(out, 0, 2352);
    out[15] = 2;
    out[18] = out[22] = lba == st->form2Lba ? 0x28 : 0x08;
    memcpy(out + 24, st->bytes + (size_t)lba * 2048, 2048);
    return 1;
}
static void resetStore(Store* st) {
    memset(st->bytes, 0, sizeof(st->bytes));
    st->next = 1;
    st->reads = 0;
    st->failLba = st->form2Lba = -1;
}
static int reads(void) { return runStore.reads + jpStore[0].reads + jpStore[1].reads; }

/* ---- the stubs (cd_internal.h, cd.h, verify.h, setup.h, uihooks.h, savestate.h) ---- */

int netplayActive(void) { return netplay; }
int cdReadRawSector(int lba, uint8_t out[CD_RAW_SECTOR]) { return storeSector(&runStore, lba, out); }
int cdDiscIsJapanese(void) { return japaneseDisc; }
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
static int runIndex(int dir, int file) { return (dir == 0x2d ? RUN_2D : RUN_2C) - 1 + file - 1; }
static int jpIndex(int dir, int file) { return (dir == 0x2d ? JP_2D : JP_2C) - 1 + file - 1; }
/* Writes `data` to the store's next free sectors and its entry to `table`; its first lba. */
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
static int putOwn(int dir, int file, const uint8_t* data, int size) {
    return place(&runStore, runTable, runIndex(dir, file), data, size);
}
static int putJp(int disc, int dir, int file, const uint8_t* data, int size) {
    return place(&jpStore[disc - 1], sources[disc - 1].table, jpIndex(dir, file), data, size);
}
static const uint8_t* stored(const Store* st, const uint8_t* table, int index, int* size) {
    *size = entrySize(table, index);
    return st->bytes + (size_t)entryLba(table, index) * 2048;
}

static uint8_t filler(int tag, int i) { return (uint8_t)(tag * 37 + i * 11 + 1); }
/* A voice bundle: a count of 5, six offsets, sections of len[] bytes (section 3 starts "seds", 4 "wds " when
 * they have room), then `pad` bytes. Its size. */
static int bundle(uint8_t* out, int tag, const int len[5], int pad) {
    unsigned off[6] = {28};
    for (int i = 0; i < 5; i++) off[i + 1] = off[i] + (unsigned)len[i];
    int size = (int)off[5] + pad;
    for (int i = 28; i < size; i++) out[i] = filler(tag, i);
    put32(out, 5);
    for (int i = 0; i < 6; i++) put32(out + 4 + 4 * i, off[i]);
    memcpy(out + off[3], "seds", (size_t)(len[3] < 4 ? len[3] : 4));
    memcpy(out + off[4], "wds ", (size_t)(len[4] < 4 ? len[4] : 4));
    return size;
}
/* A whole sound file: `magic`, then filler. Its size. */
static int whole(uint8_t* out, const char* magic, int tag, int size) {
    for (int i = 0; i < size; i++) out[i] = filler(tag, i);
    memcpy(out, magic, (size_t)(size < 4 ? size : 4));
    return size;
}

/* The running disc `disc` (dirs[60]) and both Japanese sources, empty; battle voices on, netplay off, an empty
 * cache (see the top). */
static void setup(int disc) {
    for (int i = 0; i < cacheCount; i++) free(cache[i].bytes);
    memset(cache, 0, sizeof(cache));
    cacheCount = 0;
    resetStore(&runStore);
    memset(runTable, 0, sizeof(runTable));
    memset(runDirs, 0xFF, sizeof(runDirs));
    runDirs[0x2d] = RUN_2D;
    runDirs[0x2c] = RUN_2C;
    runDirs[60] = (unsigned short)disc;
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
    netplay = 0;
    japaneseDisc = 0;
}

/* What pcRegionalFile should give for (dir, file) from the stores: Japanese Disc `jpDisc`'s merge, or with
 * jpDisc 0 the running disc's own bytes. Its size. */
static int expected(int dir, int file, int jpDisc, uint8_t* want) {
    int ownSize, jpSize, size;
    const uint8_t* own = stored(&runStore, runTable, runIndex(dir, file), &ownSize);
    if (!jpDisc) {
        size = (ownSize + 3) & ~3;
        memset(want, 0, (size_t)size);
        memcpy(want, own, (size_t)ownSize);
        return size;
    }
    const uint8_t* jp = stored(&jpStore[jpDisc - 1], sources[jpDisc - 1].table, jpIndex(dir, file), &jpSize);
    if (dir == 0x2d && file < 0x1f) {
        unsigned a3 = le32(own + 16), b3 = le32(jp + 16), b4 = le32(jp + 20), b5 = le32(jp + 24);
        int length = (int)(a3 + b5 - b3);
        size = ((length > ownSize ? length : ownSize) + 3) & ~3;
        memset(want, 0, (size_t)size);
        memcpy(want, own, a3);
        memcpy(want + a3, jp + b3, b5 - b3);
        put32(want + 20, a3 + b4 - b3);
        put32(want + 24, (unsigned)length);
        return size;
    }
    size = ((jpSize > ownSize ? jpSize : ownSize) + 3) & ~3;
    memset(want, 0, (size_t)size);
    memcpy(want, jp, (size_t)jpSize);
    return size;
}
/* Calls pcRegionalFile for (dir, file) and checks it against expected(); its result. */
static int fetch(char c, const char* what, int dir, int file, int jpDisc) {
    static uint8_t got[GOT], want[GOT];
    memset(got, 0xA5, sizeof(got));
    int n = pcRegionalFile(runIndex(dir, file), runTable, runDirs, got);
    int size = expected(dir, file, jpDisc, want);
    EXPECT(c, n == size && !memcmp(got, want, (size_t)size) && got[size] == 0xA5,
           "%s: %02X/%02X returned %d, expected %d bytes (%s)", what, dir, file, n, size,
           jpDisc ? "the Japanese merge" : "the running disc's own");
    return n;
}
/* Calls pcRegionalFile for an index, expecting 0, nothing cached and (unless `mayRead`) no read. */
static void refused(char c, const char* what, int index, const unsigned char* table, const unsigned short* dirs,
                    int mayRead) {
    static uint8_t got[GOT];
    int before = reads(), count = cacheCount;
    int n = pcRegionalFile(index, table, dirs, got);
    EXPECT(c, n == 0 && cacheCount == count && (mayRead || reads() == before), "%s: returned %d, %d cached, %d reads",
           what, n, cacheCount - count, reads() - before);
}

/* ---- the cases ---- */

static void caseA(void) {
    static const int ownLen[5] = {5, 6, 7, 9, 10}, jpLen[5] = {3, 4, 5, 21, 14};
    uint8_t own[512], jp[512], got[GOT];
    setup(1);
    /* The player can switch voices in setup after the disc paths were read.
     * The first actual file read takes that choice for the rest of the run. */
    settled = 0;
    battle = 0;
    regionalSetBattle(1);
    int ownSize = bundle(own, 1, ownLen, 0), jpSize = bundle(jp, 2, jpLen, 0);
    EXPECT('a', ownSize == 65 && jpSize == 75, "the bundles: %d and %d bytes", ownSize, jpSize);
    putOwn(0x2d, 0x12, own, ownSize);
    putJp(1, 0x2d, 0x12, jp, jpSize);
    memset(got, 0xA5, sizeof(got));
    int n = pcRegionalFile(runIndex(0x2d, 0x12), runTable, runDirs, got);
    regionalSetBattle(0);
    EXPECT('a', regionalBattleEnabled(), "the first read did not keep the setup choice");
    /* length 46 + (75 - 40) = 81, over the running 65: 84 rounded */
    EXPECT('a', n == 84, "file 0x12: %d bytes, not 84", n);
    EXPECT('a', le32(got) == 5 && le32(got + 4) == 28 && le32(got + 8) == 33 && le32(got + 12) == 39 &&
                    le32(got + 16) == 46,
           "file 0x12: count and offsets 0-3 not the running disc's");
    EXPECT('a', le32(got + 20) == 67 && le32(got + 24) == 81, "file 0x12: offsets 4 and 5 %u %u, not 67 81",
           le32(got + 20), le32(got + 24));
    EXPECT('a', !memcmp(got + 28, own + 28, 18), "file 0x12: sections 0-2 not the running disc's");
    EXPECT('a', !memcmp(got + 46, jp + 40, 35) && !memcmp(got + 46, "seds", 4) && !memcmp(got + 67, "wds ", 4),
           "file 0x12: sections 3-4 not the Japanese");
    EXPECT('a', !got[81] && !got[82] && !got[83] && got[84] == 0xA5, "file 0x12: the rounding not zero, or past it");
    EXPECT('a', runStore.reads == 1 && jpStore[0].reads == 1 && jpStore[1].reads == 0,
           "file 0x12: reads %d running, %d JP 1, %d JP 2", runStore.reads, jpStore[0].reads, jpStore[1].reads);
    EXPECT('a', cacheCount == 1 && cache[0].index == runIndex(0x2d, 0x12) && cache[0].disc == 1 && cache[0].size == 84,
           "file 0x12: cache %d entries", cacheCount);

    /* The running bundle longer than the merge: its size (219, 220 rounded), the merge's end on zeros. */
    static const int ownLong[5] = {100, 50, 20, 9, 9}, jpShort[5] = {1, 1, 1, 5, 6};
    ownSize = bundle(own, 3, ownLong, 3);
    jpSize = bundle(jp, 4, jpShort, 0);
    EXPECT('a', ownSize == 219 && jpSize == 42, "the bundles: %d and %d bytes", ownSize, jpSize);
    putOwn(0x2d, 0x1e, own, ownSize);
    putJp(1, 0x2d, 0x1e, jp, jpSize);
    memset(got, 0xA5, sizeof(got));
    n = pcRegionalFile(runIndex(0x2d, 0x1e), runTable, runDirs, got);
    EXPECT('a', n == 220, "file 0x1e: %d bytes, not 220", n);
    EXPECT('a', le32(got + 16) == 198 && le32(got + 20) == 203 && le32(got + 24) == 209,
           "file 0x1e: offsets 3-5 %u %u %u, not 198 203 209", le32(got + 16), le32(got + 20), le32(got + 24));
    EXPECT('a', !memcmp(got, own, 4) && !memcmp(got + 28, own + 28, 170) && !memcmp(got + 198, jp + 31, 11),
           "file 0x1e: not the running sections 0-2 and the Japanese 3-4");
    int zero = 1;
    for (int i = 209; i < 220; i++) zero &= got[i] == 0;
    EXPECT('a', zero && got[220] == 0xA5, "file 0x1e: bytes 209-219 not zero (the running tail is not kept)");
    fetch('a', "file 0x1e", 0x2d, 0x1e, 1);

    /* Disc 2 running: Japanese Disc 2's file. */
    setup(2);
    putOwn(0x2d, 0x15, own, bundle(own, 5, ownLen, 2));
    putJp(1, 0x2d, 0x15, jp, bundle(jp, 6, jpLen, 0));
    putJp(2, 0x2d, 0x15, jp, bundle(jp, 7, jpShort, 1));
    fetch('a', "Disc 2's file 0x15", 0x2d, 0x15, 2);
    EXPECT('a', jpStore[0].reads == 0 && jpStore[1].reads == 1 && cache[0].disc == 2, "Disc 2 read %d JP 1, %d JP 2",
           jpStore[0].reads, jpStore[1].reads);
}

/* A Japanese bundle made wrong by `how`; its size. */
static int badBundle(uint8_t* p, int how) {
    static const int len[5] = {6, 7, 8, 12, 12};
    int size = bundle(p, 9, len, 0);
    switch (how) {
    case 0: put32(p, 4); break;
    case 1: put32(p, 6); break;
    case 2: size = 27; break;
    case 3: put32(p + 24, (unsigned)size + 1); break;          /* offsets[5] past the size */
    case 4: put32(p + 12, le32(p + 8) - 1); break;             /* offsets[2] < offsets[1] */
    case 5: put32(p + 4, 24); break;                           /* offsets[0] < 28, still increasing */
    case 6: p[le32(p + 16)] = 'S'; break;                      /* no 'seds' */
    case 7: p[le32(p + 20) + 3] = '_'; break;                  /* no 'wds ' */
    case 8: {                                                  /* section 4 of 3 bytes, 'wds ' whole in the pad */
        static const int l[5] = {6, 7, 8, 12, 3};
        size = bundle(p, 9, l, 1);
        memcpy(p + le32(p + 20), "wds ", 4);
        break;
    }
    case 9: {                                                  /* section 3 of 3 bytes ("sed") */
        static const int l[5] = {6, 7, 8, 3, 12};
        size = bundle(p, 9, l, 0);
        break;
    }
    }
    return size;
}
static void caseB(void) {
    static const char* const what[] = {
        "a count of 4", "a count of 6", "27 bytes", "an offset past the size", "decreasing offsets",
        "offsets[0] 24", "no 'seds'", "no 'wds '", "section 4 of 3 bytes ('wds ' in the pad)",
        "section 3 of 3 bytes",
    };
    static const int ownLen[5] = {5, 6, 7, 9, 10};
    uint8_t own[512], jp[512];
    for (int how = 0; how < 10; how++) {
        setup(1);
        putOwn(0x2d, 0x13, own, bundle(own, 1, ownLen, 0));
        int size = badBundle(jp, how);
        putJp(1, 0x2d, 0x13, jp, size);
        unsigned off[6];
        EXPECT('b', !bundleOffsets(jp, size, off), "bundleOffsets took %s", what[how]);
        refused('b', what[how], runIndex(0x2d, 0x13), runTable, runDirs, 1);
        /* The running disc's bundle made wrong the same way, the Japanese right. */
        setup(1);
        putOwn(0x2d, 0x13, own, badBundle(own, how));
        putJp(1, 0x2d, 0x13, jp, bundle(jp, 2, ownLen, 0));
        refused('b', what[how], runIndex(0x2d, 0x13), runTable, runDirs, 1);
    }
    /* Sections 3 and 4 of exactly 4 bytes (the magics alone) merge. */
    static const int four[5] = {6, 7, 8, 4, 4};
    setup(1);
    putOwn(0x2d, 0x13, own, bundle(own, 1, ownLen, 0));
    int size = bundle(jp, 2, four, 0);
    putJp(1, 0x2d, 0x13, jp, size);
    unsigned off[6];
    EXPECT('b', bundleOffsets(jp, size, off) && off[3] == 49 && off[4] == 53 && off[5] == 57,
           "the 4-byte sections refused");
    EXPECT('b', fetch('b', "4-byte sections", 0x2d, 0x13, 1) > 0, "the 4-byte sections did not merge");
}

static void caseC(void) {
    uint8_t own[1024], jp[1024];
    setup(1);
    putOwn(0x2d, 0x1f, own, whole(own, "seds", 1, 103));
    putJp(1, 0x2d, 0x1f, jp, whole(jp, "seds", 2, 250));
    EXPECT('c', fetch('c', "file 0x1f (Japanese longer)", 0x2d, 0x1f, 1) == 252, "file 0x1f not 252 bytes");
    putOwn(0x2d, 0x5c, own, whole(own, "wds ", 3, 401));
    putJp(1, 0x2d, 0x5c, jp, whole(jp, "wds ", 4, 30));
    EXPECT('c', fetch('c', "file 0x5c (running longer: zeros after the Japanese)", 0x2d, 0x5c, 1) == 404,
           "file 0x5c not 404 bytes");
    putOwn(0x2c, 7, own, whole(own, "wds ", 5, 64));
    putJp(1, 0x2c, 7, jp, whole(jp, "wds ", 6, 64));
    EXPECT('c', fetch('c', "dir 0x2c file 7", 0x2c, 7, 1) == 64, "dir 0x2c file 7 not 64 bytes");
    EXPECT('c', cacheCount == 3, "%d cached, not 3", cacheCount);

    static const struct { const char *own, *jp; int ownSize, jpSize; const char* what; } bad[] = {
        {"seds", "wds ", 100, 100, "running 'seds', Japanese 'wds '"},
        {"wds ", "seds", 100, 100, "running 'wds ', Japanese 'seds'"},
        {"abcd", "abcd", 100, 100, "neither a magic"},
        {"wds ", "wds ", 100, 3, "a Japanese file of 3 bytes"},
        {"wds ", "wds ", 3, 100, "a running file of 3 bytes"},
    };
    static const int place2[3][2] = {{0x2d, 0x1f}, {0x2d, 0x40}, {0x2c, 7}};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
        for (int k = 0; k < 3; k++) {
            setup(1);
            int dir = place2[k][0], file = place2[k][1];
            putOwn(dir, file, own, whole(own, bad[i].own, 1, bad[i].ownSize));
            putJp(1, dir, file, jp, whole(jp, bad[i].jp, 2, bad[i].jpSize));
            refused('c', bad[i].what, runIndex(dir, file), runTable, runDirs, 1);
        }
    /* Bundles at file 0x1f take the whole-file path: no magic at their start. */
    static const int len[5] = {5, 6, 7, 9, 10};
    setup(1);
    putOwn(0x2d, 0x1f, own, bundle(own, 1, len, 0));
    putJp(1, 0x2d, 0x1f, jp, bundle(jp, 2, len, 0));
    refused('c', "bundles at file 0x1f", runIndex(0x2d, 0x1f), runTable, runDirs, 1);
}

static void caseD(void) {
    static const int len[5] = {5, 6, 7, 9, 10};
    uint8_t b[1024];
    setup(1);
    /* Good files everywhere the code might look: the refusals are by position and state alone. */
    static const int files[] = {1, 0x11, 0x12, 0x5d};
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        putOwn(0x2d, files[i], b, bundle(b, 1, len, 0));
        putJp(1, 0x2d, files[i], b, bundle(b, 2, len, 0));
    }
    for (int file = 6; file <= 8; file++) {
        putOwn(0x2c, file, b, whole(b, "wds ", 3, 80));
        putJp(1, 0x2c, file, b, whole(b, "wds ", 4, 80));
    }
    int good = runIndex(0x2d, 0x12);
    refused('d', "file 1", runIndex(0x2d, 1), runTable, runDirs, 0);
    refused('d', "file 0x11", runIndex(0x2d, 0x11), runTable, runDirs, 0);
    refused('d', "file 0x5d (past dir 0x2d)", runIndex(0x2d, 0x5d), runTable, runDirs, 0);
    refused('d', "dir 0x2c file 6", runIndex(0x2c, 6), runTable, runDirs, 0);
    refused('d', "dir 0x2c file 8", runIndex(0x2c, 8), runTable, runDirs, 0);
    refused('d', "another directory's file", 5, runTable, runDirs, 0);
    refused('d', "index -1", -1, runTable, runDirs, 0);
    refused('d', "index 4681", 32768 / 7, runTable, runDirs, 0);
    refused('d', "no table", good, NULL, runDirs, 0);
    refused('d', "no dirs", good, runTable, NULL, 0);
    runDirs[60] = 0;
    refused('d', "disc 0", good, runTable, runDirs, 0);
    runDirs[60] = 3;
    refused('d', "disc 3", good, runTable, runDirs, 0);
    runDirs[60] = 1;
    runDirs[0x2d] = 0xFFFF;
    refused('d', "no dir 0x2d", good, runTable, runDirs, 0);
    runDirs[0x2d] = RUN_2D;
    japaneseDisc = 1;
    refused('d', "a Japanese running disc", good, runTable, runDirs, 0);
    japaneseDisc = 0;
    battle = 0;
    refused('d', "battle voices off", good, runTable, runDirs, 0);
    battle = 1;
    /* The same file, everything back: it merges. */
    EXPECT('d', fetch('d', "file 0x12", 0x2d, 0x12, 1) > 0, "file 0x12 did not merge");
}

static void caseE(void) {
    static const int ownLen[5] = {5, 6, 7, 9, 11}, jpLen[5] = {3, 4, 5, 21, 14};
    uint8_t own[512], jp[512], first[GOT], again[GOT];
    setup(1);
    int ownLba = putOwn(0x2d, 0x14, own, bundle(own, 1, ownLen, 0));
    int jpLba = putJp(1, 0x2d, 0x14, jp, bundle(jp, 2, jpLen, 0));
    putJp(2, 0x2d, 0x14, jp, bundle(jp, 3, jpLen, 1));
    int index = runIndex(0x2d, 0x14);
    int n = fetch('e', "the first call", 0x2d, 0x14, 1);
    memset(first, 0xA5, sizeof(first));
    memcpy(first, cache[0].bytes, (size_t)n);
    /* The stores changed: a cache hit still gives the first bytes. */
    memset(runStore.bytes + (size_t)ownLba * 2048, 0x11, 2048);
    memset(jpStore[0].bytes + (size_t)jpLba * 2048, 0x22, 2048);
    int before = reads();
    memset(again, 0xA5, sizeof(again));
    int m = pcRegionalFile(index, runTable, runDirs, again);
    EXPECT('e', m == n && !memcmp(again, first, sizeof(again)) && reads() == before && cacheCount == 1,
           "the second call: %d bytes (first %d), %d reads, %d cached", m, n, reads() - before, cacheCount);
    m = pcRegionalFile(index, runTable, runDirs, NULL);
    EXPECT('e', m == n && reads() == before, "a NULL copy: %d bytes, %d reads", m, reads() - before);
    /* The same index on Disc 2: its own entry, from Japanese Disc 2 (the running store's changed bytes). */
    runDirs[60] = 2;
    memset(runStore.bytes + (size_t)ownLba * 2048, 0, 2048);
    bundle(runStore.bytes + (size_t)ownLba * 2048, 1, ownLen, 0);
    m = fetch('e', "Disc 2's call", 0x2d, 0x14, 2);
    EXPECT('e', m > 0 && cacheCount == 2 && cache[1].disc == 2 && jpStore[1].reads == 1,
           "Disc 2: %d bytes, %d cached, %d JP 2 reads", m, cacheCount, jpStore[1].reads);
    before = reads();
    m = pcRegionalFile(index, runTable, runDirs, again);
    EXPECT('e', m == cache[1].size && !memcmp(again, cache[1].bytes, (size_t)m) && reads() == before,
           "Disc 2 again: %d bytes, %d reads", m, reads() - before);
    /* Battle voices turned off: refused before the cache is looked at (netplay off). */
    runDirs[60] = 1;
    battle = 0;
    refused('e', "a cached file with battle voices off", index, runTable, runDirs, 0);
    battle = 1;
    EXPECT('e', pcRegionalFile(index, runTable, runDirs, NULL) == n, "battle voices on again: not the cached size");
}

static void caseF(void) {
    static const int len[5] = {5, 6, 7, 9, 10}, longLen[5] = {5, 6, 7, 2100, 1000};
    uint8_t own[4096], jp[4096];
    int index = runIndex(0x2d, 0x16);
    static const char* const what[] = {
        "a failed Japanese read", "a short Japanese read (its second sector fails)", "a Form 2 Japanese sector",
        "a Japanese entry of size 0", "a Japanese entry at lba 0xffffff", "a Japanese entry over 8 MiB",
        "a failed running read", "no Japanese source",
    };
    for (int how = 0; how < 8; how++) {
        setup(1);
        putOwn(0x2d, 0x16, own, bundle(own, 1, len, 0));
        int size = bundle(jp, 2, how == 1 ? longLen : len, 0);
        int lba = putJp(1, 0x2d, 0x16, jp, size);
        int jpEntry = jpIndex(0x2d, 0x16);
        switch (how) {
        case 0: jpStore[0].failLba = lba; break;
        case 1: jpStore[0].failLba = lba + 1; break;
        case 2: jpStore[0].form2Lba = lba; break;
        case 3: entry(sources[0].table, jpEntry, lba, 0); break;
        case 4: entry(sources[0].table, jpEntry, 0xffffff, (uint32_t)size); break;
        case 5: entry(sources[0].table, jpEntry, lba, 8 * 1024 * 1024 + 1); break;
        case 6: runStore.failLba = entryLba(runTable, index); break;
        case 7: sources[0].image = NULL; break;
        }
        EXPECT('f', how != 1 || size > 2048, "the short read's file fits one sector");
        refused('f', what[how], index, runTable, runDirs, 1);
        /* Nothing was cached: the same file, readable again, merges. */
        jpStore[0].failLba = jpStore[0].form2Lba = runStore.failLba = -1;
        entry(sources[0].table, jpEntry, lba, (uint32_t)size);
        sources[0].image = &sentinel[0];
        EXPECT('f', fetch('f', what[how], 0x2d, 0x16, 1) > 0 && cacheCount == 1, "%s: no merge after it", what[how]);
    }
    /* Netplay on: a failed Japanese read gives the running disc's bytes, cached (the issue's point 6 says 0; this is
     * the code's synchronous fallback). */
    setup(1);
    netplay = 1;
    putOwn(0x2d, 0x16, own, bundle(own, 1, len, 1));
    jpStore[0].failLba = putJp(1, 0x2d, 0x16, jp, bundle(jp, 2, len, 0));
    EXPECT('f', fetch('f', "netplay on, a failed Japanese read", 0x2d, 0x16, 0) == 68 && cacheCount == 1,
           "netplay: not the running 66 bytes rounded to 68, cached");
}

static void caseG(void) {
    static const int len[5] = {5, 6, 7, 9, 10};
    uint8_t own[512], jp[512];
    setup(1);
    netplay = 1;
    sources[0].image = NULL; /* attempted, no image: source(1) is NULL */
    putOwn(0x2d, 0x12, own, bundle(own, 1, len, 0));
    putOwn(0x2d, 0x1f, own, whole(own, "seds", 2, 103));
    putOwn(0x2c, 7, own, whole(own, "wds ", 3, 64));
    EXPECT('g', fetch('g', "a bundle, no source", 0x2d, 0x12, 0) == 68, "file 0x12 not 68 bytes");
    EXPECT('g', fetch('g', "a whole file, no source", 0x2d, 0x1f, 0) == 104, "file 0x1f not 104 bytes");
    EXPECT('g', fetch('g', "dir 0x2c file 7, no source", 0x2c, 7, 0) == 64, "dir 0x2c file 7 not 64 bytes");
    EXPECT('g', cacheCount == 3 && jpStore[0].reads == 0 && jpStore[1].reads == 0, "%d cached, %d+%d JP reads",
           cacheCount, jpStore[0].reads, jpStore[1].reads);
    int before = reads();
    EXPECT('g', fetch('g', "cached", 0x2d, 0x12, 0) == 68 && reads() == before, "the cached file read again");
    refused('g', "netplay, file 0x11", runIndex(0x2d, 0x11), runTable, runDirs, 0);
    japaneseDisc = 1;
    refused('g', "netplay, a Japanese running disc", runIndex(0x2d, 0x13), runTable, runDirs, 0);
    japaneseDisc = 0;
    refused('g', "netplay, no running file", runIndex(0x2d, 0x13), runTable, runDirs, 1);

    /* Battle voices off, a source there: not consulted, the running disc's bytes. */
    setup(1);
    netplay = 1;
    battle = 0;
    putOwn(0x2d, 0x20, own, whole(own, "wds ", 4, 201));
    putJp(1, 0x2d, 0x20, jp, whole(jp, "wds ", 5, 300));
    EXPECT('g', fetch('g', "battle voices off", 0x2d, 0x20, 0) == 204 && jpStore[0].reads == 0,
           "battle voices off: not the running 204 bytes, or the source read");

    /* A refused merge (the magics differ) with netplay on: the running disc's bytes. */
    setup(1);
    netplay = 1;
    putOwn(0x2d, 0x21, own, whole(own, "seds", 6, 99));
    putJp(1, 0x2d, 0x21, jp, whole(jp, "wds ", 7, 99));
    EXPECT('g', fetch('g', "a refused merge", 0x2d, 0x21, 0) == 100 && jpStore[0].reads == 1 && cacheCount == 1,
           "a refused merge: not the running 100 bytes");
}

static int eligible(int k, int* dir) {
    *dir = k < 75 ? 0x2d : 0x2c;
    return k < 75 ? 0x12 + k : 7;
}
static void caseH(void) {
    uint8_t b[1024];
    setup(1);
    /* Every eligible file: dir 0x2d's 0x12-0x5c (75: bundles to 0x1e, whole files after) and dir 0x2c's 7. */
    for (int k = 0; k < 76; k++) {
        int dir, file = eligible(k, &dir);
        if (dir == 0x2d && file < 0x1f) {
            const int ownLen[5] = {5 + file % 3, 6, 7, 9 + file % 5, 10};
            const int jpLen[5] = {3, 4, 5, 21 + file % 7, 13 + file % 4};
            putOwn(dir, file, b, bundle(b, 1 + file, ownLen, file % 3));
            for (int d = 1; d <= 2; d++) putJp(d, dir, file, b, bundle(b, 2 * d + file, jpLen, 0));
        } else {
            const char* magic = file & 1 ? "seds" : "wds ";
            putOwn(dir, file, b, whole(b, magic, 1 + file, 40 + file));
            for (int d = 1; d <= 2; d++) putJp(d, dir, file, b, whole(b, magic, 2 * d + file, 60 + (file * 3 + d) % 50));
        }
    }
    for (int disc = 1; disc <= 2; disc++) {
        runDirs[60] = (unsigned short)disc;
        for (int k = 0; k < 76; k++) {
            int dir, file = eligible(k, &dir);
            fetch('h', "an eligible file", dir, file, disc);
        }
    }
    EXPECT('h', cacheCount == 152 && cacheCount <= CACHE_FILES, "%d cached of %d", cacheCount, CACHE_FILES);
    int before = reads();
    for (int disc = 1; disc <= 2; disc++) {
        runDirs[60] = (unsigned short)disc;
        for (int k = 0; k < 76; k++) {
            int dir, file = eligible(k, &dir);
            fetch('h', "an eligible file again", dir, file, disc);
        }
    }
    EXPECT('h', reads() == before && cacheCount == 152, "served again: %d reads, %d cached", reads() - before,
           cacheCount);
    /* A full cache (CACHE_FILES entries no call matches): a new file is refused, unread. */
    for (int i = 0; i < cacheCount; i++) free(cache[i].bytes);
    memset(cache, 0, sizeof(cache));
    for (int i = 0; i < CACHE_FILES; i++) cache[i].index = -1;
    cacheCount = CACHE_FILES;
    runDirs[60] = 1;
    refused('h', "a full cache", runIndex(0x2d, 0x12), runTable, runDirs, 0);
    cacheCount = 0;
}

int main(int argc, char** argv) {
    const char* only = argc > 1 ? argv[1] : "abcdefgh";
    setvbuf(stdout, NULL, _IONBF, 0);
    testSetEnv("XG_SETTINGS", "none");
    static const struct { char letter; void (*run)(void); } cases[] = {
        {'a', caseA}, {'b', caseB}, {'c', caseC}, {'d', caseD},
        {'e', caseE}, {'f', caseF}, {'g', caseG}, {'h', caseH},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        if (strchr(only, cases[i].letter)) cases[i].run();
    setup(1); /* frees the cache */
    printf("regionalbanktest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
