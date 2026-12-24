/* The world map's random battle places (bestiary_data.c xgBeastWorldPlaces),
 * included here with the disc readers stubbed: xgDiscReadFile hands out a
 * made-up world archive and xgLzssDecompress copies it. A zone offset past
 * the archive, near INT32_MAX or negative gives no places and reads nothing
 * outside it (xg-p2zyg). Every byte of the archive is invented here.
 *
 * Then the item-name and attack caches (xg-fnukp): a disc closed and another
 * opened can come back at the same address, so the caches key on the disc's
 * fingerprint as well (stubbed here). The text bundle, set file and attack
 * archive are made up too: invented names, powers and offsets.
 *
 * Then a string table's last entry, whose index is the table's header word,
 * and bank offsets near 2^31, which give no name (xg-l87zq).
 *
 * Then the enemy sets xgBeastsRead finds for a directory's file count (stubbed
 * here), the last one included when its visuals end the directory (xg-9s8xp). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../bestiary_data.c"

static int checks, failures;
static uint32_t badOffset; /* the zone or bank offset under test, 0 none */
#define CHECK_CONTEXT (badOffset ? fprintf(stderr, "offset 0x%08X: ", (unsigned)badOffset) : 0)
#include "test/check.h"

#define ARCHIVE 0x2C0 /* the zone table at 0x80 ends exactly at the end */
#define TABLE 0x80
#define WORLD 2

static uint8_t archive[ARCHIVE];
static int archiveSize = ARCHIVE, archiveMissing;
static int readDir = -1, readFile = -1, reads;
static char testDisc; /* the disc's handle: its address */
/* The cache cases: a second file, handed out for reads of otherDir (-1 none),
 * and the fingerprint xgDiscFingerprint returns. */
static uint8_t other[0x200];
static int otherSize, otherDir = -1, otherReads;
static uint64_t fingerprint;
static int dirFiles; /* the file count xgDiscDirFiles returns */

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* ---- the file's callees -------------------------------------------------------------------- */

uint8_t* xgDiscReadFile(XgDisc* d, int dir, int file, int cap, int* size) {
    (void)d;
    (void)cap;
    reads++;
    readDir = dir;
    readFile = file;
    if (size) *size = 0;
    if (dir == otherDir) {
        otherReads++;
        uint8_t* o = malloc((size_t)otherSize);
        if (o == NULL) return NULL;
        memcpy(o, other, (size_t)otherSize);
        if (size) *size = otherSize;
        return o;
    }
    if (archiveMissing) return NULL;
    uint8_t* b = malloc((size_t)archiveSize);
    if (b == NULL) return NULL;
    memcpy(b, archive, (size_t)archiveSize);
    if (size) *size = archiveSize;
    return b;
}
uint8_t* xgLzssDecompress(const uint8_t* data, int size, int* outSize) {
    if (outSize) *outSize = 0;
    if (data == NULL || size <= 0) return NULL;
    uint8_t* b = malloc((size_t)size);
    if (b == NULL) return NULL;
    memcpy(b, data, (size_t)size);
    if (outSize) *outSize = size;
    return b;
}
uint64_t xgDiscFingerprint(const XgDisc* d) {
    (void)d;
    return fingerprint;
}
int xgDiscNumber(const XgDisc* d) {
    return (const char*)d == &testDisc ? 2 : 0;
}
int xgDiscDirFiles(const XgDisc* d, int dir) {
    (void)d;
    (void)dir;
    return dirFiles;
}
int tablesRegionOf(XgDisc* d) {
    (void)d;
    return 0;
}
/* The made-up bundles' strings are plain ASCII, NUL-ended. */
int tablesGameText(const uint8_t* text, int max, int region, char* out, int outSize) {
    (void)region;
    if (out == NULL || outSize <= 0) return 0;
    int n = 0;
    while (text && n < max && n + 1 < outSize && text[n] != 0) {
        out[n] = (char)text[n];
        n++;
    }
    out[n] = 0;
    return n > 0;
}
int xgEnemySpriteCount(const uint8_t* data, int size) {
    (void)data;
    (void)size;
    return 0;
}
int xgEnemySpriteGet(const uint8_t* data, int size, int slot, XgEnemySprite* out) {
    (void)data;
    (void)size;
    (void)slot;
    (void)out;
    return 0;
}
int xgFieldScriptRead(XgDisc* disc, int field, XgFieldScript* out) {
    (void)disc;
    (void)field;
    (void)out;
    return 0;
}
void xgFieldScriptFree(XgFieldScript* s) {
    (void)s;
}
uint8_t* xgFieldScriptWalk(const XgFieldScript* s) {
    (void)s;
    return NULL;
}
void pcGameplayEnemyStatsForType(void* entity, int set, int type) {
    (void)entity;
    (void)set;
    (void)type;
}
unsigned int pcGameplayExperience(unsigned int amount) {
    return amount;
}
unsigned int pcGameplayGold(unsigned int amount) {
    return amount;
}

/* ---- the archive --------------------------------------------------------------------------- */

/* Zone offsets all 0 (no table) and one zone table at TABLE: 16 configs of
 * 0x20 bytes (every enemy slot empty but those set below), then weights[4][16]. */
static void build(void) {
    memset(archive, 0, sizeof archive);
    archiveSize = ARCHIVE;
    archiveMissing = 0;
    uint8_t* t = archive + TABLE;
    for (int k = 0; k < 16; k++) memset(t + 0x20 * k + 8, 0x7F, 8);
    /* config 0: set 5, its battle event, arena 2, event 7, types 1 and 2 */
    t[0x00] = 5;
    t[0x01] = 0x20;
    t[0x02] = 2;
    t[0x03] = 7;
    t[0x08] = 1;
    t[0x09] = 2;
    /* config 1: set 6, no Gears, arena 3, a Gear of type 3 */
    t[0x20] = 6;
    t[0x21] = 0x40;
    t[0x22] = 3;
    t[0x28] = 0x83;
    /* config 2: no enemies (weighted, but never listed) */
    t[0x40] = 9;
    uint8_t* w = t + 0x200;
    w[16 * 0 + 0] = 10; /* range 0: total 35 */
    w[16 * 0 + 1] = 20;
    w[16 * 0 + 2] = 5;
    /* range 1: nothing */
    w[16 * 2 + 1] = 7; /* range 2: total 7 */
    w[16 * 3 + 0] = 1; /* range 3: total 4 */
    w[16 * 3 + 2] = 3;
}

static void zone(int z, uint32_t at) {
    put32(archive + 0x2C + 4 * z, at);
}

static int places(XgBeastPlace* out, int max) {
    memset(out, 0xCD, sizeof(XgBeastPlace) * (size_t)max);
    return xgBeastWorldPlaces((XgDisc*)&testDisc, WORLD, out, max);
}

static int checkPlace(const XgBeastPlace* p, int z, int range, int config, int weight, int total) {
    CHECK(p->disc == 2 && p->kind == XG_PLACE_WORLD && p->world == WORLD && p->field == 0);
    CHECK(p->zone == z && p->range == range && p->config == config);
    CHECK(p->weight == weight && p->total == total && p->randomMaybe == 0);
    if (config == 0) {
        CHECK(p->set == 5 && p->flags == 0x20 && p->arena == 2 && p->event == 7);
        CHECK(p->types[0] == 1 && p->types[1] == 2);
        for (int i = 2; i < 8; i++) CHECK(p->types[i] == 0x7F);
    } else {
        CHECK(p->set == 6 && p->flags == 0x40 && p->arena == 3 && p->event == 0);
        CHECK(p->types[0] == 0x83);
        for (int i = 1; i < 8; i++) CHECK(p->types[i] == 0x7F);
    }
    return 0;
}

/* The valid zone's four places, in order. */
static int checkValidZone(const XgBeastPlace* p, int z) {
    CHECK(checkPlace(&p[0], z, 0, 0, 10, 35) == 0);
    CHECK(checkPlace(&p[1], z, 0, 1, 20, 35) == 0);
    CHECK(checkPlace(&p[2], z, 2, 1, 7, 7) == 0);
    CHECK(checkPlace(&p[3], z, 3, 0, 1, 4) == 0);
    return 0;
}

static int checkValid(void) {
    XgBeastPlace p[16];
    build();
    zone(3, TABLE); /* its table ends exactly at the archive's end: accepted */
    reads = 0;
    CHECK(places(p, 16) == 4);
    CHECK(reads == 1 && readDir == 0x24 && readFile == 0x2B + 0x0B * WORLD + 1);
    CHECK(checkValidZone(p, 3) == 0);
    /* at most max */
    CHECK(places(p, 2) == 2);
    CHECK(checkPlace(&p[0], 3, 0, 0, 10, 35) == 0);
    CHECK(checkPlace(&p[1], 3, 0, 1, 20, 35) == 0);
    CHECK(places(p, 0) == 0);
    return 0;
}

static const uint32_t badOffsets[] = {
    0x7FFFFFF0u,             /* at + 0x240 overflows int */
    0x7FFFFFFFu,             /* INT32_MAX */
    0x7FFFFDC0u,             /* INT32_MAX - 0x23F: at + 0x240 is exactly 2^31 */
    TABLE + 1,               /* one byte too far: the table ends past the archive */
    ARCHIVE - 0x240 + 1,     /* the same, said as the archive's last start + 1 */
    ARCHIVE,                 /* at the end */
    0x10000u,                /* past the end */
    0x80000000u,             /* negative */
    0xFFFFFFF0u,             /* negative */
};

static int checkBadOffsets(void) {
    XgBeastPlace p[16];
    for (size_t i = 0; i < sizeof badOffsets / sizeof badOffsets[0]; i++) {
        badOffset = badOffsets[i];
        /* alone */
        build();
        zone(3, badOffsets[i]);
        CHECK(places(p, 16) == 0);
        /* next to a valid zone (before and after it): only the valid one's places */
        build();
        zone(0, badOffsets[i]);
        zone(5, TABLE);
        zone(15, badOffsets[i]);
        CHECK(places(p, 16) == 4);
        CHECK(checkValidZone(p, 5) == 0);
    }
    badOffset = 0;
    return 0;
}

static int checkShortAndMissing(void) {
    XgBeastPlace p[4];
    build();
    zone(3, TABLE);
    archiveSize = 0x6B; /* shorter than the zone offsets */
    CHECK(places(p, 4) == 0);
    archiveSize = 0x6C; /* the offsets, but no room for a table at 0x80 */
    CHECK(places(p, 4) == 0);
    build();
    zone(3, TABLE);
    archiveMissing = 1;
    CHECK(places(p, 4) == 0);
    return 0;
}

/* ---- the caches (xg-fnukp) ------------------------------------------------------------------ */

#define DISC_A 0x1111111111111111ull /* two discs' fingerprints */
#define DISC_B 0x2222222222222222ull

static void put16(uint8_t* p, int v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

#define NAME_BANK 0x80 /* the weapons bank (category 0, the bundle's bank 23) */

/* A text bundle whose weapon 2 is called name. */
static void bundle(const char* name) {
    memset(archive, 0, sizeof archive);
    archiveSize = 0x100;
    archiveMissing = 0;
    put32(archive, 52); /* the bank count */
    put32(archive + 4 + 4 * 23, NAME_BANK);
    put32(archive + NAME_BANK, 3); /* three weapons */
    put16(archive + NAME_BANK + 4, 0x10);
    put16(archive + NAME_BANK + 6, 0x18);
    put16(archive + NAME_BANK + 8, 0x20);
    memcpy(archive + NAME_BANK + 0x10, "Dummy", 6);
    memcpy(archive + NAME_BANK + 0x18, "Spare", 6);
    memcpy(archive + NAME_BANK + 0x20, name, strlen(name) + 1);
}

static int itemName(char* out, int size) {
    memset(out, 0xCD, (size_t)size);
    return xgBeastItemName((XgDisc*)&testDisc, 0, 2, out, size);
}

static int checkItemNameCache(void) {
    char name[32];
    otherDir = -1;
    /* disc A, then disc B closed and opened at the same address: B's bundle */
    fingerprint = DISC_A;
    bundle("Ashen Pike");
    reads = 0;
    CHECK(itemName(name, sizeof name) && strcmp(name, "Ashen Pike") == 0);
    CHECK(reads == 1 && readDir == 1 && readFile == 7);
    fingerprint = DISC_B;
    bundle("Brine Hook");
    CHECK(itemName(name, sizeof name) && strcmp(name, "Brine Hook") == 0);
    CHECK(reads == 2 && readDir == 1 && readFile == 7);
    /* the same disc again and again: read once, then served from the cache
     * (A's bundle put back in the file goes unseen) */
    bundle("Ashen Pike");
    for (int i = 0; i < 4; i++) CHECK(itemName(name, sizeof name) && strcmp(name, "Brine Hook") == 0);
    CHECK(reads == 2);
    return 0;
}

#define SET_BLOCK 0x1A4   /* type 0's scripts, past its record (0x32 + XG_BEAST_RECORD) */
#define SET_STRINGS 0x200 /* the strings (none used): the scripts' end */
#define ATTACK 5          /* the attack record type 0's turn performs */
#define ATTACK_AT 0x20    /* the attack table in the 0C/03 archive */

/* A set file of one enemy type whose turn script performs attack ATTACK. */
static void setFile(void) {
    static const uint8_t turn[] = {
        0x01, 1, ATTACK, 0, /* m1 = the attack record */
        0x01, 0, 1,      0, /* m0 = 1: perform it */
        0xFF, 0, 0,      0, /* the end (scripts 1 to 3 start here) */
    };
    memset(archive, 0, sizeof archive);
    archiveSize = ARCHIVE;
    archiveMissing = 0;
    put16(archive, SET_BLOCK); /* type 1's 0: one type */
    put16(archive + 0x30, SET_STRINGS);
    uint8_t* s = archive + SET_BLOCK;
    put16(s + 0, 8);
    put16(s + 2, 0x10);
    put16(s + 4, 0x10);
    put16(s + 6, 0x10);
    memcpy(s + 8, turn, sizeof turn);
}

/* The 0C/03 archive: five members, member 3 the attack table, ATTACK's power set. */
static void attackArchive(int power) {
    memset(other, 0, sizeof other);
    otherDir = 0x0C;
    otherSize = ATTACK_AT + (ATTACK + 1) * 0x28;
    put32(other, 5);
    put32(other + 4 + 4 * 3, ATTACK_AT);
    put32(other + 4 + 4 * 4, (uint32_t)otherSize);
    other[ATTACK_AT + ATTACK * 0x28 + 0x11] = (uint8_t)power;
}

static int attackPower(void) {
    XgBeastAttack a[4];
    memset(a, 0, sizeof a);
    int n = xgBeastAttacks((XgDisc*)&testDisc, 0, 0, a, 4);
    return n == 1 && a[0].kind == 1 && a[0].attack == ATTACK ? a[0].power : -1;
}

static int checkAttackCache(void) {
    setFile();
    fingerprint = DISC_A;
    attackArchive(42);
    otherReads = 0;
    CHECK(attackPower() == 42);
    CHECK(otherReads == 1 && readDir == 0x0C && readFile == 3);
    /* disc B at the same address: its table is read */
    fingerprint = DISC_B;
    attackArchive(77);
    CHECK(attackPower() == 77);
    CHECK(otherReads == 2 && readDir == 0x0C && readFile == 3);
    /* B again: from the cache (A's table put back in the file goes unseen) */
    attackArchive(42);
    CHECK(attackPower() == 77);
    CHECK(attackPower() == 77);
    CHECK(otherReads == 2 && readDir == 0x0D && readFile == 2);
    otherDir = -1;
    return 0;
}

/* ---- a string table's last entry (xg-l87zq) -------------------------------------------------- */

#define DISC_C 0x3333333333333333ull /* these bundles' discs count up from here */

static const char threeTexts[] = "Dummy\0Spare\0Brass Fan"; /* 6 bytes apart */

/* A text bundle, on a disc of its own, whose weapons bank has this header word,
 * count offsets 6 apart from first on, zeros up to first, and the texts there. */
static void stringBank(uint32_t header, int first, int count, const char* texts, size_t size) {
    static uint64_t disc = DISC_C;
    fingerprint = disc++;
    bundle("");
    uint8_t* b = archive + NAME_BANK;
    memset(b, 0, (size_t)(archiveSize - NAME_BANK));
    put32(b, header);
    for (int k = 0; k < count; k++) put16(b + 4 + 2 * k, first + 6 * k);
    memcpy(b + first, texts, size);
}

/* Item i of the weapons bank is called want; "" is none: 0 and an empty string. */
static void expectItem(const char* bank, int i, const char* want) {
    char name[32];
    memset(name, 0xCD, sizeof name);
    int got = xgBeastItemName((XgDisc*)&testDisc, 0, i, name, sizeof name);
    EXPECTF(got == (want[0] != '\0'), "%s: item %d returned %d", bank, i, got);
    EXPECTF(strcmp(name, want) == 0, "%s: item %d is \"%.31s\", not \"%s\"", bank, i, name, want);
}

static void checkLastString(void) {
    /* the header word is the last index: three strings */
    stringBank(2, 10, 3, threeTexts, sizeof threeTexts);
    expectItem("header 2", 0, "Dummy");
    expectItem("header 2", 1, "Spare");
    expectItem("header 2", 2, "Brass Fan");
    expectItem("header 2", 3, "");
    expectItem("header 2", -1, "");
    /* one more than its offsets: the last one's slot would lie in the first text */
    stringBank(3, 10, 3, threeTexts, sizeof threeTexts);
    expectItem("header 3, texts at 10", 1, "Spare");
    expectItem("header 3, texts at 10", 2, "Brass Fan");
    expectItem("header 3, texts at 10", 3, "");
    /* the same with zeros before the texts: the last one's offset is 0, below the first */
    stringBank(3, 16, 3, threeTexts, sizeof threeTexts);
    expectItem("header 3, texts at 16", 2, "Brass Fan");
    expectItem("header 3, texts at 16", 3, "");
    /* one string */
    stringBank(0, 6, 1, "Lone", sizeof "Lone");
    expectItem("header 0", 0, "Lone");
    expectItem("header 0", 1, "");
}

/* Banks far outside the text: no name, and nothing read there. */
static void checkFarBanks(void) {
    static const uint32_t banks[] = {
        0x7FFFFFFCu, /* INT32_MAX - 3: the bank + 4 is exactly 2^31 */
        0x7FFFFFFFu, /* INT32_MAX */
        0x7FFFFFFBu, /* the bank + 4 is INT32_MAX */
        0x80000000u, /* negative */
    };
    for (size_t k = 0; k < sizeof banks / sizeof banks[0]; k++) {
        badOffset = banks[k];
        stringBank(2, 10, 3, threeTexts, sizeof threeTexts);
        put32(archive + 4 + 4 * 23, banks[k]);
        expectItem("far bank", 0, "");
    }
    badOffset = 0;
}

/* ---- the enemy sets a directory holds (xg-9s8xp) --------------------------------------------- */

#define BEAST_HP 321 /* the base HP of the set file's one type */

static void checkSetCount(void) {
    EXPECT(setCount(2) == 0);
    EXPECT(setCount(3) == 1); /* set 0's visuals are the last file */
    EXPECT(setCount(4) == 1);
    EXPECT(setCount(5) == 2);
    EXPECT(setCount(153) == 76);
    EXPECT(setCount(154) == 76);
}

/* xgBeastsRead on a directory of this many files, each the one-type set file. */
static int readBeasts(int files, XgBeast** list, int count) {
    setFile();
    put16(archive + 0x32 + 0x4E, BEAST_HP);
    otherDir = -1;
    reads = 0;
    readDir = readFile = -1;
    dirFiles = files;
    int n = xgBeastsRead((XgDisc*)&testDisc, list, count);
    dirFiles = 0;
    return n;
}

/* Record i of the n in list is type 0 of this set. */
static void expectBeast(const XgBeast* list, int n, int i, int set) {
    EXPECTF(i < n && list[i].disc == 2 && list[i].set == set && list[i].type == 0 && list[i].hp == BEAST_HP,
            "record %d of %d, set %d", i, n, set);
}

static void checkBeastsRead(void) {
    /* the directory ends with set 0's visuals */
    XgBeast* list = NULL;
    int n = readBeasts(3, &list, 0);
    EXPECTF(n == 1, "3 files: %d records", n);
    expectBeast(list, n, 0, 0);
    EXPECT(reads == 2 && readDir == 0x0D && readFile == 3);
    free(list);
    /* a file more, not a whole set: the same */
    list = NULL;
    n = readBeasts(4, &list, 0);
    EXPECTF(n == 1, "4 files: %d records", n);
    expectBeast(list, n, 0, 0);
    EXPECT(reads == 2 && readDir == 0x0D && readFile == 3);
    free(list);
    /* two whole sets */
    list = NULL;
    n = readBeasts(5, &list, 0);
    EXPECTF(n == 2, "5 files: %d records", n);
    expectBeast(list, n, 0, 0);
    expectBeast(list, n, 1, 1);
    EXPECT(reads == 4 && readDir == 0x0D && readFile == 5);
    free(list);
    /* set 0 without its visuals: no set, nothing read */
    list = NULL;
    n = readBeasts(2, &list, 0);
    EXPECTF(n == 0, "2 files: %d records", n);
    EXPECT(reads == 0);
    free(list);
    /* after a record already in the list, which stays as it is */
    static XgBeast before;
    memset(&before, 0x5A, sizeof before);
    list = malloc(sizeof *list);
    EXPECT(list != NULL);
    if (list == NULL) return;
    memcpy(list, &before, sizeof before);
    n = readBeasts(3, &list, 1);
    EXPECTF(n == 2, "3 files after a record: %d records", n);
    EXPECT(memcmp(list, &before, sizeof before) == 0);
    expectBeast(list, n, 1, 0);
    free(list);
}

int main(void) {
    if (checkValid() || checkBadOffsets() || checkShortAndMissing() || checkItemNameCache() || checkAttackCache())
        return 1;
    checkLastString();
    /* only past those: a far bank read without its bounds is 2 GB outside the text */
    if (failures == 0) checkFarBanks();
    checkSetCount();
    checkBeastsRead();
    if (failures) return 1;
    printf("bestiary_datatest: %d checks passed\n", checks);
    return 0;
}
