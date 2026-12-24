/* The battle effects' bundles (tables_battle.c), included here with the disc
 * readers stubbed: an animation table, a member or a sample bank whose offset
 * wraps at 2^32 or ends past the file is refused (xg-y9myc). Each bundle is
 * parsed in a heap block of exactly its size. Every byte is made up. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../tables_battle.c"

static int checks, failures;
static const char* label = "";
#define CHECK_CONTEXT fprintf(stderr, "%s: ", label)
#include "test/check.h"

static void put16(uint8_t* p, int v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t* p, uint32_t v) {
    put16(p, (int)(v & 0xFFFF));
    put16(p + 2, (int)(v >> 16));
}

/* A copy of size bytes in a heap block of that size. */
static uint8_t* exact(const uint8_t* from, int size) {
    uint8_t* b = malloc((size_t)size);
    if (b == NULL) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    memcpy(b, from, (size_t)size);
    return b;
}

/* ---- the file's callees -------------------------------------------------------------------- */

#define FILES 0x28 /* the directory's files: effects 0 to 3 */

typedef struct {
    const uint8_t* data; /* NULL: no such file */
    int size;
} TestFile;

static TestFile files[FILES + 1]; /* by file number; a texture's has its size alone */
static char testDisc;             /* the disc's handle: its address */
static int reads;

XgDisc* tablesDisc(int number) {
    return number == 1 ? (XgDisc*)&testDisc : NULL;
}
uint8_t* tablesRead(XgDisc* d, int dir, int file, int* size) {
    reads++;
    if ((const char*)d != &testDisc || dir != 0x0E || file < 1 || file > FILES || files[file].data == NULL) return NULL;
    *size = files[file].size;
    return exact(files[file].data, files[file].size);
}
int xgDiscDirFiles(const XgDisc* d, int dir) {
    return (const char*)d == &testDisc && dir == 0x0E ? FILES : 0;
}
int xgDiscFileEntry(const XgDisc* d, int dir, int file) {
    return (const char*)d == &testDisc && dir == 0x0E && file >= 1 && file <= FILES ? file : -1;
}
XgEntry xgDiscEntry(const XgDisc* d, int index) {
    (void)d;
    XgEntry e = {0, files[index].size};
    return e;
}
uint32_t tablesRd32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
uint16_t tablesRd16(const uint8_t* p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

/* ---- the bundles --------------------------------------------------------------------------- */

#define BASE 0x78
#define SEDS 0x24
#define WDS 0x3C
#define LAST 0x60

static uint8_t bundle[0x200]; /* zeros past the base bundle */

static void member(int i, uint32_t at) {
    put32(bundle + 4 + 4 * i, at);
}

static void build(void) {
    static const uint32_t at[6] = {0x20, 0x20, 0x20, SEDS, WDS, LAST};
    memset(bundle, 0, sizeof bundle);
    put32(bundle, 6);
    for (int i = 0; i < 6; i++) member(i, at[i]);
    put16(bundle + 0x20, 0x2005);
    memcpy(bundle + SEDS, "seds", 4);
    put16(bundle + SEDS + 0x14, 0x123);
    memcpy(bundle + WDS, "wds ", 4);
    put32(bundle + WDS + 0x20, 0x45);
}

/* The bundle's first size bytes, parsed; fields left alone would stay 0xCD. */
static XgBattleEffect parse(const char* name, int size) {
    XgBattleEffect e;
    label = name;
    memset(&e, 0xCD, sizeof e);
    uint8_t* b = exact(bundle, size);
    parseEffect(b, size, &e);
    free(b);
    return e;
}

static void expectTable(const XgBattleEffect* e, int mode, int animations) {
    EXPECTF(e->mode == mode && e->animations == animations, "mode %d, %d animations", e->mode, e->animations);
}
static void expectSeds(const XgBattleEffect* e, int seds, int id) {
    EXPECTF(e->seds == seds && e->sedsId == id, "%d SEDS, id 0x%X", e->seds, (unsigned)e->sedsId);
}
static void expectWds(const XgBattleEffect* e, int wds, int bank) {
    EXPECTF(e->wds == wds && e->wdsBank == bank, "%d WDS, bank 0x%X", e->wds, (unsigned)e->wdsBank);
}
static void expectSprites(const XgBattleEffect* e, int size, int members, int sprites) {
    EXPECTF(e->size == size && e->members == members && e->sprites == sprites, "size 0x%X, %d members, %d sprites",
            (unsigned)e->size, e->members, e->sprites);
}
static void expectBase(const XgBattleEffect* e) {
    expectTable(e, 2, 5);
    expectSeds(e, 1, 0x123);
    expectWds(e, 1, 0x45);
    expectSprites(e, BASE, 6, 1);
}
static void expectPlaceholder(const XgBattleEffect* e) {
    expectTable(e, 0, 0);
    expectSeds(e, 0, -1);
    expectWds(e, 0, -1);
    expectSprites(e, 0, 0, 0);
}

/* ---- the cases ----------------------------------------------------------------------------- */

static void checkBase(void) {
    build();
    XgBattleEffect e = parse("the base bundle", BASE);
    expectBase(&e);
}

static void checkPlaceholders(void) {
    XgBattleEffect e;
    build();
    e = parse("size 15", 15);
    expectPlaceholder(&e);
    e = parse("6 members in 0x1B bytes", 0x1B);
    expectPlaceholder(&e);
    put32(bundle, 2);
    e = parse("count 2", BASE);
    expectPlaceholder(&e);
    put32(bundle, 65);
    e = parse("count 65", sizeof bundle);
    expectPlaceholder(&e);
    label = "no data";
    memset(&e, 0xCD, sizeof e);
    parseEffect(NULL, BASE, &e);
    expectPlaceholder(&e);
    /* the most and the fewest members, and the smallest file */
    memset(bundle, 0, sizeof bundle);
    put32(bundle, 64);
    e = parse("count 64", sizeof bundle);
    expectSprites(&e, sizeof bundle, 64, 61);
    put32(bundle, 3);
    e = parse("count 3, size 16", 16);
    expectSprites(&e, 16, 3, 0);
}

/* The first WDS member's bank, 0x24 bytes from its start. */
static void checkBank(void) {
    static const struct {
        const char* name;
        int size, wds, bank;
    } cases[] = {
        {"size 0x60", 0x60, 1, 0x45}, /* the bank ends the file */
        {"size 0x5F", 0x5F, 1, -1},
        {"size 0x54", 0x54, 1, -1}, /* the member's 0x18 bytes end it */
        {"size 0x53", 0x53, 0, -1},
    };
    build();
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        XgBattleEffect e = parse(cases[i].name, cases[i].size);
        expectTable(&e, 2, 5);
        expectSeds(&e, 1, 0x123);
        expectWds(&e, cases[i].wds, cases[i].bank);
        expectSprites(&e, cases[i].size, 6, 0);
    }
    /* a second bank does not stand in for the first one's */
    memcpy(bundle + LAST, "wds ", 4);
    member(4, LAST);
    member(5, WDS);
    XgBattleEffect e = parse("two WDS, the first cut", BASE);
    expectWds(&e, 2, -1);
    member(4, WDS);
    member(5, LAST);
    e = parse("two WDS, the second cut", BASE);
    expectWds(&e, 2, 0x45);
}

/* Files smaller than what is asked for: size - 0x18 and size - 0x24 below 0. */
static void checkSmall(void) {
    memset(bundle, 0, sizeof bundle);
    put32(bundle, 4);
    XgBattleEffect e = parse("a member in 0x14 bytes", 0x14);
    expectSprites(&e, 0x14, 4, 0);
    e = parse("a member in 0x17 bytes", 0x17);
    expectSprites(&e, 0x17, 4, 0);
    e = parse("a member in 0x18 bytes", 0x18);
    expectSprites(&e, 0x18, 4, 1);
    memcpy(bundle + 4, "wds ", 4); /* the table's offset, past the file, and member 3's tag */
    member(3, 4);
    e = parse("a WDS in 0x1C bytes", 0x1C);
    expectTable(&e, 0, 0);
    expectWds(&e, 1, -1);
}

static void checkTableOffset(void) {
    static const struct {
        const char* name;
        uint32_t at;
        int mode, animations;
    } cases[] = {
        {"table at 0x76", 0x76, 1, 3}, /* it ends the file */
        {"table at 0x77", 0x77, 0, 0},
        {"table at 0xFFFFFFFE", 0xFFFFFFFEu, 0, 0},
        {"table at 0xFFFFFFFF", 0xFFFFFFFFu, 0, 0},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        build();
        put16(bundle + 0x76, 0x1003);
        member(0, cases[i].at);
        XgBattleEffect e = parse(cases[i].name, BASE);
        expectTable(&e, cases[i].mode, cases[i].animations);
        expectSprites(&e, BASE, 6, 1);
    }
}

static void checkMemberOffset(void) {
    static const struct {
        const char* name;
        uint32_t at;
    } cases[] = {
        {"member at 0x61", 0x61}, /* a byte too far */
        {"member at 0xFFFFFFE8", 0xFFFFFFE8u},
        {"member at 0xFFFFFFFF", 0xFFFFFFFFu},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        build();
        member(5, cases[i].at);
        XgBattleEffect e = parse(cases[i].name, BASE);
        expectSeds(&e, 1, 0x123);
        expectWds(&e, 1, 0x45);
        expectSprites(&e, BASE, 6, 0);
    }
}

static XgBattleEffect get(const char* name, int n) {
    XgBattleEffect e;
    label = name;
    memset(&e, 0xCD, sizeof e);
    EXPECT(xgBattleEffectGet(n, &e) == 1);
    EXPECTF(e.id == n && e.file == 0x22 + 2 * n, "id %d, file 0x%X", e.id, (unsigned)e.file);
    return e;
}
static void expectTexture(const XgBattleEffect* e, int file, int size) {
    EXPECTF(e->textureFile == file && e->textureSize == size, "texture file 0x%X, 0x%X bytes", (unsigned)e->textureFile,
            (unsigned)e->textureSize);
}

/* The same through the public functions: a whole bundle, a cut one, no file
 * and offsets that wrap. */
static void checkDisc(void) {
    static uint8_t wrapped[BASE];
    build();
    member(0, 0xFFFFFFFEu);
    member(5, 0xFFFFFFE8u);
    memcpy(wrapped, bundle, sizeof wrapped);
    build();
    files[0x22] = (TestFile){bundle, BASE};
    files[0x23].size = 0x11;
    files[0x24] = (TestFile){bundle, 0x5F};
    files[0x25].size = 0x10; /* not loaded */
    files[0x27].size = 0x800;
    files[0x28] = (TestFile){wrapped, sizeof wrapped};
    label = "the directory";
    EXPECT(xgBattleEffectCount() == 4);
    EXPECT(reads == 4);
    XgBattleEffect e = get("effect 0", 0);
    expectBase(&e);
    expectTexture(&e, 0x23, 0x11);
    e = get("effect 1", 1);
    expectWds(&e, 1, -1);
    expectSprites(&e, 0x5F, 6, 0);
    expectTexture(&e, 0, 0);
    e = get("effect 2", 2);
    expectPlaceholder(&e);
    expectTexture(&e, 0x27, 0x800);
    e = get("effect 3", 3);
    expectTable(&e, 0, 0);
    expectSeds(&e, 1, 0x123);
    expectWds(&e, 1, 0x45);
    expectSprites(&e, BASE, 6, 0);
    label = "outside the directory";
    EXPECT(xgBattleEffectGet(-1, &e) == 0 && xgBattleEffectGet(4, &e) == 0);
    EXPECT(reads == 4); /* read once */
    tablesBattleReset();
}

int main(void) {
    checkBase();
    checkPlaceholders();
    checkBank();
    checkSmall();
    /* last: unchecked, a wrapped offset is read 4 GB past the block */
    checkTableOffset();
    checkMemberOffset();
    checkDisc();
    if (failures) return 1;
    printf("battleeffecttest: %d checks passed\n", checks);
    return 0;
}
