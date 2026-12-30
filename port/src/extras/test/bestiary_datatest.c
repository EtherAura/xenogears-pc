/* The world map's random battle places (bestiary_data.c xgBeastWorldPlaces),
 * included here with the disc readers stubbed: xgDiscReadFile hands out a
 * made-up world archive and xgLzssDecompress copies it. A zone offset past
 * the archive, near INT32_MAX or negative gives no places and reads nothing
 * outside it (xg-p2zyg). The archive's first word says how many of its
 * offsets are there: a zone past them has none, whatever stands in its
 * place. Every byte of the archive is invented here.
 *
 * Then the item-name and attack caches (xg-fnukp): a disc closed and another
 * opened can come back at the same address, so the caches key on the disc's
 * fingerprint as well (stubbed here). The text bundle, set file and attack
 * archive are made up too: invented names, powers and offsets.
 *
 * Then a string table's last entry, whose index is the table's header word,
 * and bank offsets near 2^31, which give no name (xg-l87zq).
 *
 * Then the attacks of made-up turn scripts: the fields each op writes, the op
 * that completes an action, and what a guarded block starts from (xg-w12uh).
 *
 * Then the enemy sets xgBeastsRead finds for a directory's file count (stubbed
 * here), the last one included when its visuals end the directory (xg-9s8xp).
 *
 * Then a field's battles (xgBeastFieldPlaces) from a made-up field archive and
 * script: the random places of op F7, the scripted ones of ops 71 and FE 84,
 * each config once however often the script repeats an op, and the story of
 * op 87 (xg-618cq). Every place, the world map's too, carries its config's
 * 32 bytes as they stand.
 *
 * Then the place an enemy's Fight button plays (xgBeastFightPlace). */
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
/* The field cases: the archive handed out for reads of directory 4, and the
 * script with its marks (an op's length at its first byte); size 0 none. */
#define FIELD_TABLE 0x190 /* the archive's section 6, right past the header */
static uint8_t fieldArchive[FIELD_TABLE + 0x210];
static uint8_t script[0x100], scriptMarks[0x100];
static int fieldSize, scriptSize, scriptReads, scriptsOpen;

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
    if (dir == 4 && fieldSize > 0) {
        uint8_t* f = malloc((size_t)fieldSize);
        if (f == NULL) return NULL;
        memcpy(f, fieldArchive, (size_t)fieldSize);
        if (size) *size = fieldSize;
        return f;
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
    if (scriptSize == 0) return 0;
    memset(out, 0, sizeof *out);
    out->code = malloc((size_t)scriptSize);
    if (out->code == NULL) return 0;
    memcpy(out->code, script, (size_t)scriptSize);
    out->codeSize = scriptSize;
    scriptReads++;
    scriptsOpen++;
    return 1;
}
void xgFieldScriptFree(XgFieldScript* s) {
    free(s->code);
    scriptsOpen--;
}
uint8_t* xgFieldScriptWalk(const XgFieldScript* s) {
    uint8_t* marks = malloc((size_t)s->codeSize);
    if (marks != NULL) memcpy(marks, scriptMarks, (size_t)s->codeSize);
    return marks;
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

/* The bytes of config k that no field of a place names, each its own value: only raw has them. */
static void fillRest(uint8_t* c, int k) {
    for (int i = 4; i < 0x20; i++)
        if (i < 8 || i >= 16) c[i] = (uint8_t)(7 * i + 0x25 * k + 1);
}

/* Zone offsets all 0 (no table) and one zone table at TABLE: 16 configs of
 * 0x20 bytes (every enemy slot empty but those set below), then weights[4][16]. */
static void build(void) {
    memset(archive, 0, sizeof archive);
    put32(archive, 10 + 16); /* its offsets: ten parts, sixteen zones */
    archiveSize = ARCHIVE;
    archiveMissing = 0;
    uint8_t* t = archive + TABLE;
    for (int k = 0; k < 16; k++) {
        memset(t + 0x20 * k + 8, 0x7F, 8);
        fillRest(t + 0x20 * k, k);
    }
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
    CHECK(sizeof p->raw == 0x20 && memcmp(p->raw, archive + TABLE + 0x20 * config, 0x20) == 0);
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

/* As many zones as the first word leaves after the ten parts. */
static int checkZoneCount(void) {
    static const struct {
        uint32_t offsets;
        int zones; /* those read */
    } some[] = {{10, 0}, {11, 1}, {14, 4}, {25, 15}, {26, 16}, {27, 16}, {0, 0}, {9, 0}, {0x7FFFFFFF, 16},
                {0x80000000u, 16}, {0xFFFFFFFFu, 16}};
    XgBeastPlace p[16 * 4];
    for (size_t i = 0; i < sizeof some / sizeof some[0]; i++) {
        for (int z = 0; z < 16; z++) {
            build();
            put32(archive, some[i].offsets);
            zone(z, TABLE);
            int n = places(p, 16);
            CHECK(n == (z < some[i].zones ? 4 : 0));
            if (n) CHECK(checkValidZone(p, z) == 0);
        }
        build();
        put32(archive, some[i].offsets);
        for (int z = 0; z < 16; z++) zone(z, TABLE);
        CHECK(places(p, 16 * 4) == 4 * some[i].zones);
    }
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

/* A set file of one enemy type with this turn script, whose last op is the
 * end (scripts 1 to 3 start there). */
static void setFileScript(const uint8_t* turn, int size) {
    memset(archive, 0, sizeof archive);
    archiveSize = ARCHIVE;
    archiveMissing = 0;
    put16(archive, SET_BLOCK); /* type 1's 0: one type */
    put16(archive + 0x30, SET_STRINGS);
    uint8_t* s = archive + SET_BLOCK;
    put16(s + 0, 8);
    for (int k = 1; k < 4; k++) put16(s + 2 * k, 8 + size - 4);
    memcpy(s + 8, turn, (size_t)size);
}

/* The one whose turn script performs attack ATTACK. */
static void setFile(void) {
    static const uint8_t turn[] = {
        0x01, 1, ATTACK, 0, /* m1 = the attack record */
        0x01, 0, 1,      0, /* m0 = 1: perform it */
        0xFF, 0, 0,      0, /* the end */
    };
    setFileScript(turn, sizeof turn);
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

/* ---- the script fields and guarded blocks (xg-w12uh) ----------------------------------------- */

#define DISC_D 0x4444444444444444ull /* the disc of these scripts' attack table */
#define POWER 42                     /* ATTACK's power there; the table has no later record */
#define NAME 2                       /* an attack's name in the set's strings */
#define SPEECH 3                     /* a line the enemy says there */
#define ABILITY 0x0201               /* an ability's value */

static const char nameText[] = "Cinder Arc", speechText[] = "\"Halt!\"";

/* Script ops, 4 bytes each. */
#define SET(x, v) 0x01, x, v, 0      /* field x = v; x 0 performs the action */
#define SET_VAR(x) 0x02, x, 0, 0     /* field x from a variable */
#define SET2(x, v, w) 0x3D, x, v, w  /* fields x and x + 1 */
#define SET2_VAR(x) 0x52, x, 0, 0    /* the same from a variable */
#define GUARD 0x81, 0, 0, 0
#define END 0xFF, 0, 0, 0            /* a block's, or the script's */
#define HIT SET(0, 1)
#define SHOW(i) SET(3, i), SET(0, 12) /* show string i */

typedef struct {
    int kind, attack, animation, nameIndex, value;
} Action;

typedef struct {
    const char* label;
    uint8_t turn[SET_STRINGS - SET_BLOCK - 8]; /* zeros after the last op used */
    int ops;
    Action want[2];
    int count;
} ScriptCase;

#define OPS(...) {__VA_ARGS__}, (int)(sizeof((const uint8_t[]){__VA_ARGS__}) / 4)
#define ATTACKS(a, m, name) {1, a, m, name, 0}

static const ScriptCase scriptCases[] = {
    /* a word from a variable is two fields */
    {"0x52 at 1", OPS(SET(1, 5), SET(2, 7), SET2_VAR(1), HIT, END), {ATTACKS(-1, -1, -1)}, 1},
    {"0x52 at 2", OPS(SET(1, 5), SET(3, NAME), SET2_VAR(2), HIT, END), {ATTACKS(5, -1, -1)}, 1},
    {"0x52 at 3, an ability", OPS(SET2_VAR(3), SET(0, 13), END), {{13, -1, -1, -1, -1}}, 1},
    {"an ability", OPS(SET2(4, ABILITY & 0xFF, ABILITY >> 8), SET(0, 13), END), {{13, -1, -1, -1, ABILITY}}, 1},
    /* only 0x01 at 0 completes an action */
    {"0x02 at 0", OPS(SET(1, 5), SET(2, 7), SET_VAR(0), HIT, END), {ATTACKS(5, 7, -1)}, 1},
    {"0x52 at 0", OPS(SET(1, 5), SET(2, 7), SET2_VAR(0), HIT, END), {ATTACKS(-1, 7, -1)}, 1},
    {"0x3D at 0", OPS(SET2(0, 1, 5), SET(2, 7), HIT, END), {ATTACKS(5, 7, -1)}, 1},
    {"0x52 at 6", OPS(SET2_VAR(6), SET(1, 5), SET(2, 7), HIT, END), {ATTACKS(5, 7, -1)}, 1},
    {"0x52 at 7", OPS(SET2_VAR(7), SET(1, 5), SET(2, 7), HIT, END), {ATTACKS(5, 7, -1)}, 1},
    /* each guarded block starts from the fields and the name before its guards */
    {"a name before two blocks",
     OPS(SHOW(NAME), GUARD, SET(1, 5), SET(2, 7), HIT, END, GUARD, SET(1, 6), SET(2, 8), HIT, END, END),
     {ATTACKS(5, 7, NAME), ATTACKS(6, 8, NAME)}, 2},
    {"a name before the same attack twice",
     OPS(SHOW(NAME), GUARD, SET(1, 5), SET(2, 7), HIT, END, GUARD, SET(1, 5), SET(2, 7), HIT, END, END),
     {ATTACKS(5, 7, NAME)}, 1},
    {"a field before two blocks",
     OPS(SET(1, 5), GUARD, SET(2, 7), HIT, END, GUARD, SET(2, 8), HIT, END, END),
     {ATTACKS(5, 7, -1), ATTACKS(5, 8, -1)}, 2},
    {"a variable before two blocks",
     OPS(SET_VAR(1), GUARD, SET(1, 5), SET(2, 7), HIT, END, GUARD, SET(2, 8), HIT, END, END),
     {ATTACKS(5, 7, -1), ATTACKS(-1, 8, -1)}, 2},
    {"two guards in a row",
     OPS(SET(1, 5), GUARD, GUARD, SET(2, 7), HIT, END, GUARD, SET(2, 8), HIT, END, END),
     {ATTACKS(5, 7, -1), ATTACKS(5, 8, -1)}, 2},
    {"a field between two guards", /* only the first guard's fields come back */
     OPS(SET(1, 5), GUARD, SET(1, 9), GUARD, SET(2, 7), HIT, END, GUARD, SET(2, 8), HIT, END, END),
     {ATTACKS(9, 7, -1), ATTACKS(5, 8, -1)}, 2},
    {"a block ended by 0xFD",
     OPS(SET(1, 5), GUARD, SET(2, 7), HIT, 0xFD, 0, 0, 0, GUARD, SET(2, 8), HIT, END, END),
     {ATTACKS(5, 7, -1), ATTACKS(5, 8, -1)}, 2},
    {"a block's unfinished field", OPS(GUARD, SET(1, 9), END, GUARD, SET(2, 8), HIT, END, END),
     {ATTACKS(0, 8, -1)}, 1},
    {"a block's name", OPS(GUARD, SHOW(NAME), END, GUARD, SET(1, 5), SET(2, 7), HIT, END, END),
     {ATTACKS(5, 7, -1)}, 1},
    {"a line said twice", OPS(SHOW(SPEECH), SHOW(SPEECH), SET(1, 5), SET(2, 7), HIT, END),
     {{12, -1, -1, SPEECH, 0}, ATTACKS(5, 7, -1)}, 2},
};

/* The set's strings: an empty one, the enemy's name, NAME and SPEECH. */
static void setStrings(void) {
    static const char* const texts[] = {"", "Moth", nameText, speechText};
    uint8_t* t = archive + SET_STRINGS;
    int at = 4 + 2 * 4;
    put32(t, 3); /* the last index */
    for (int i = 0; i < 4; i++) {
        put16(t + 4 + 2 * i, at);
        memcpy(t + at, texts[i], strlen(texts[i]) + 1);
        at += (int)strlen(texts[i]) + 1;
    }
}

static void expectAction(const char* label, int i, const XgBeastAttack* a, const Action* want) {
    const char* name = want->nameIndex == NAME ? nameText : want->nameIndex == SPEECH ? speechText : "";
    EXPECTF(a->kind == want->kind && a->script == 0, "%s: action %d is kind %d of script %d", label, i, a->kind,
            a->script);
    EXPECTF(a->attack == want->attack && a->animation == want->animation, "%s: action %d is %d/%d, not %d/%d", label, i,
            a->attack, a->animation, want->attack, want->animation);
    EXPECTF(a->nameIndex == want->nameIndex && strcmp(a->name, name) == 0,
            "%s: action %d has name %d \"%.63s\", not %d \"%s\"", label, i, a->nameIndex, a->name, want->nameIndex, name);
    EXPECTF(a->value == want->value, "%s: action %d has value %d, not %d", label, i, a->value, want->value);
    EXPECTF(a->power == (want->attack == ATTACK ? POWER : 0) && a->elements == 0 && a->flags == 0 && a->hitBonus == 0 &&
                a->statusType == 0 && a->statusMask == 0 && a->statusChance == 0,
            "%s: action %d has power %d or another record's fields", label, i, a->power);
}

static void checkAttackScripts(void) {
    fingerprint = DISC_D;
    attackArchive(POWER);
    for (size_t k = 0; k < sizeof scriptCases / sizeof scriptCases[0]; k++) {
        const ScriptCase* c = &scriptCases[k];
        XgBeastAttack a[4];
        memset(a, 0xCD, sizeof a);
        setFileScript(c->turn, 4 * c->ops);
        setStrings();
        int n = xgBeastAttacks((XgDisc*)&testDisc, 0, 0, a, 4);
        EXPECTF(n == c->count, "%s: %d actions, not %d", c->label, n, c->count);
        for (int i = 0; i < n && i < c->count; i++) expectAction(c->label, i, &a[i], &c->want[i]);
    }
    otherDir = -1;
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

/* ---- where a field's battles happen (xg-618cq) ----------------------------------------------- */

#define FIELD_NUMBER 3
#define FIELD_MAX 8 /* more places than any case has */

static const uint8_t fieldWeights[16] = {10, 20, 5}; /* the total 35, + 1 for no battle */

/* A field archive whose section 6 is this many bytes of a table: 16 configs,
 * each with numbers of its own and two enemies (config 2 none), and the weights. */
static void buildField(int bytes) {
    memset(fieldArchive, 0, sizeof fieldArchive);
    put32(fieldArchive + 0x10C + 4 * 6, (uint32_t)bytes);
    put32(fieldArchive + 0x130 + 4 * 6, FIELD_TABLE);
    uint8_t* t = fieldArchive + FIELD_TABLE;
    for (int k = 0; k < 16; k++) {
        uint8_t* c = t + 0x20 * k;
        for (int i = 0; i < 4; i++) c[i] = (uint8_t)(0x20 * (i + 1) + k); /* set, flags, arena, event */
        memset(c + 8, 0x7F, 8);
        fillRest(c, k);
        if (k == 2) continue;
        c[8] = (uint8_t)k;
        c[9] = (uint8_t)(0x80 | k);
    }
    memcpy(t + 0x200, fieldWeights, sizeof fieldWeights);
    fieldSize = FIELD_TABLE + bytes;
}

/* Append an op of len bytes to the script; its operands go where this points. */
static uint8_t* addOp(int op, int len) {
    uint8_t* p = script + scriptSize;
    p[0] = (uint8_t)op;
    scriptMarks[scriptSize] = (uint8_t)len;
    scriptSize += len;
    return p + 1;
}
static void opF7(int timer, int count) {
    uint8_t* p = addOp(0xF7, 5);
    put16(p, timer);
    put16(p + 2, count);
}
static void op71(int config) {
    put16(addOp(0x71, 3), config);
}
static void opFE84(int config) {
    uint8_t* p = addOp(0xFE, 4);
    p[0] = 0x84;
    put16(p + 1, config);
}
static void op87(int story) {
    put16(addOp(0x87, 3), story);
}

static void dropScript(void) {
    memset(script, 0, sizeof script);
    memset(scriptMarks, 0, sizeof scriptMarks);
    scriptSize = scriptReads = scriptsOpen = 0;
}

typedef struct {
    int kind, config, maybe;
} FieldPlace;

#define RANDOM(k, maybe) {XG_PLACE_FIELD_RANDOM, k, maybe}
#define SCRIPTED(k) {XG_PLACE_FIELD_SCRIPTED, k, 0}
#define PLACES(...) (const FieldPlace[]){__VA_ARGS__}, (int)(sizeof((const FieldPlace[]){__VA_ARGS__}) / sizeof(FieldPlace))
#define NO_PLACES NULL, 0

static void expectFieldPlace(const char* label, int i, const XgBeastPlace* p, const FieldPlace* want) {
    int k = want->config, random = want->kind == XG_PLACE_FIELD_RANDOM;
    EXPECTF(p->kind == want->kind && p->config == k, "%s: place %d is kind %d config %d, not %d/%d", label, i, p->kind,
            p->config, want->kind, k);
    EXPECTF(p->disc == 2 && p->field == FIELD_NUMBER && p->world == 0 && p->zone == 0 && p->range == 0,
            "%s: place %d is on disc %d, field %d", label, i, p->disc, p->field);
    EXPECTF(p->weight == (random ? fieldWeights[k] : 0) && p->total == (random ? 36 : 0) && p->randomMaybe == want->maybe,
            "%s: place %d has weight %d of %d, maybe %d", label, i, p->weight, p->total, p->randomMaybe);
    EXPECTF(p->set == 0x20 + k && p->flags == 0x40 + k && p->arena == 0x60 + k && p->event == 0x80 + k,
            "%s: place %d has set %d, flags %d, arena %d, event %d", label, i, p->set, p->flags, p->arena, p->event);
    int empty = 0;
    for (int j = 2; j < 8; j++) empty += p->types[j] == 0x7F;
    EXPECTF(p->types[0] == k && p->types[1] == (0x80 | k) && empty == 6, "%s: place %d has types %d, %d and %d empty",
            label, i, p->types[0], p->types[1], empty);
    EXPECTF(memcmp(p->raw, fieldArchive + FIELD_TABLE + 0x20 * k, 0x20) == 0, "%s: place %d's raw is not its config's bytes",
            label, i);
}

/* The field's places, at most max, and its story, by the script added so far,
 * which is then dropped. */
static void expectField(const char* label, int max, const FieldPlace* want, int count, int wantStory) {
    XgBeastPlace p[FIELD_MAX + 1], untouched;
    memset(p, 0xCD, sizeof p);
    memset(&untouched, 0xCD, sizeof untouched);
    int story = 0x5A5A;
    reads = 0;
    readDir = readFile = -1;
    int n = xgBeastFieldPlaces((XgDisc*)&testDisc, FIELD_NUMBER, p, max, &story);
    EXPECTF(n == count, "%s: %d places, not %d", label, n, count);
    EXPECTF(story == wantStory, "%s: story %d, not %d", label, story, wantStory);
    EXPECTF(reads == 1 && readDir == 4 && readFile == 0xB8 + 2 * FIELD_NUMBER, "%s: %d reads, the last of %d/%d", label,
            reads, readDir, readFile);
    EXPECTF(scriptReads == 1 && scriptsOpen == 0, "%s: %d scripts read, %d not freed", label, scriptReads, scriptsOpen);
    for (int i = 0; i < n && i < count; i++) expectFieldPlace(label, i, &p[i], &want[i]);
    EXPECTF(memcmp(&p[n], &untouched, sizeof untouched) == 0, "%s: written past the %d places", label, n);
    dropScript();
}

static void checkFieldPlaces(void) {
    dropScript();
    buildField(0x210);
    opF7(0x8001, 0x8002);
    expectField("F7", FIELD_MAX, PLACES(RANDOM(0, 0), RANDOM(1, 0)), -1);
    opF7(0x0001, 0x8002);
    expectField("F7, a variable timer", FIELD_MAX, PLACES(RANDOM(0, 1), RANDOM(1, 1)), -1);
    opF7(0x8001, 0x8002);
    opF7(0x0001, 0x8002);
    expectField("F7 both ways", FIELD_MAX, PLACES(RANDOM(0, 0), RANDOM(1, 0)), -1);
    opF7(0x8000, 0x8002);
    expectField("F7, timer 0", FIELD_MAX, NO_PLACES, -1);
    /* the order of first use */
    op71(0x8005);
    opFE84(0x8003);
    op71(0x8005);
    expectField("a repeated 71", FIELD_MAX, PLACES(SCRIPTED(5), SCRIPTED(3)), -1);
    /* many ops that add nothing, then a new config */
    for (int i = 0; i < 64; i++) op71(0x8010);
    op71(0x8003);
    expectField("64 configs past the table", FIELD_MAX, PLACES(SCRIPTED(3)), -1);
    for (int i = 0; i < 64; i++) op71(0x8001);
    opFE84(0x8003);
    expectField("64 repeats", FIELD_MAX, PLACES(SCRIPTED(1), SCRIPTED(3)), -1);
    op71(0x8002);
    op71(0x0003);
    expectField("no enemies, a variable config", FIELD_MAX, NO_PLACES, -1);
    /* at most max, the random ones first */
    opF7(0x8001, 0x8002);
    op71(0x8001);
    expectField("F7 and 71", FIELD_MAX, PLACES(RANDOM(0, 0), RANDOM(1, 0), SCRIPTED(1)), -1);
    opF7(0x8001, 0x8002);
    op71(0x8001);
    expectField("F7 and 71, max 2", 2, PLACES(RANDOM(0, 0), RANDOM(1, 0)), -1);
    /* the lowest story set (-1 in the scripts above, without an op 87) */
    op87(0x8050);
    op87(0x8030);
    op87(0x0010);
    expectField("87", FIELD_MAX, NO_PLACES, 0x30);
    /* a table a byte short: the story alone */
    buildField(0x20F);
    opF7(0x8001, 0x8002);
    op71(0x8001);
    op87(0x8030);
    expectField("a short table", FIELD_MAX, NO_PLACES, 0x30);
    fieldSize = 0;
}

/* ---- the place a Fight button plays --------------------------------------------------------- */

#define ROOM XG_PLACE_FIELD_RANDOM
#define SCENE XG_PLACE_FIELD_SCRIPTED
#define MAP XG_PLACE_WORLD
#define MAX_PLACES 4

typedef struct {
    const char* label;
    int want, count;
    struct {
        int allMet, enemies, kind, story, flags;
    } p[MAX_PLACES];
} FightCase;

/* Where a case is about one rule, the places passed over are the better ones by the rules after it. */
static const FightCase fightCases[] = {
    {"no places", -1, 0, {{0}}},
    {"story events alone", 0, 2, {{1, 1, ROOM, 0, 0x20}, {1, 1, SCENE, 0, 0xE0}}},
    {"any ordinary battle first", 1, 3, {{1, 1, ROOM, 0, 0x20}, {0, 8, SCENE, -1, 0}, {1, 1, SCENE, 0, 0xA0}}},
    {"no Gears and no escape are no story event", 1, 2, {{1, 3, ROOM, 1, 0}, {1, 2, ROOM, 1, 0xC0}}},
    {"every enemy met first", 1, 3, {{0, 1, ROOM, 0, 0}, {1, 8, SCENE, -1, 0}, {0, 1, MAP, 0, 0}}},
    {"then the fewest enemies", 2, 3, {{1, 4, ROOM, 0, 0}, {1, 3, ROOM, 0, 0}, {1, 2, SCENE, -1, 0}}},
    {"then a room's random battle before a scripted one", 1, 2, {{1, 2, SCENE, 0, 0}, {1, 2, ROOM, -1, 0}}},
    {"then a world map's before a scripted one", 1, 2, {{1, 2, SCENE, 0, 0}, {1, 2, MAP, -1, 0}}},
    {"a room's and a world map's are alike", 1, 3, {{1, 2, ROOM, 0x40, 0}, {1, 2, MAP, 0x30, 0}, {1, 2, ROOM, 0x38, 0}}},
    {"then the earliest", 2, 4, {{1, 2, ROOM, 0x40, 0}, {1, 2, ROOM, 0x30, 0}, {1, 2, ROOM, 0, 0}, {1, 2, ROOM, 0x10, 0}}},
    {"an unknown story last", 1, 3, {{1, 2, ROOM, -1, 0}, {1, 2, ROOM, 0x154, 0}, {1, 2, ROOM, -1, 0}}},
    {"the first of equals", 1, 4, {{1, 2, ROOM, 0x31, 0}, {1, 2, ROOM, 0x30, 0}, {1, 2, ROOM, 0x30, 0}, {1, 2, MAP, 0x30, 0}}},
    {"the first of equals of unknown story", 0, 2, {{1, 2, SCENE, -1, 0}, {1, 2, SCENE, -1, 0}}},
    {"nobody met: the other rules", 1, 2, {{0, 3, ROOM, 0, 0}, {0, 2, ROOM, 0, 0}}},
};

static void checkFightPlace(void) {
    for (size_t c = 0; c < sizeof fightCases / sizeof *fightCases; c++) {
        const FightCase* f = &fightCases[c];
        XgBeastPlace p[MAX_PLACES];
        int story[MAX_PLACES];
        unsigned char allMet[MAX_PLACES];
        int ordinary = 0;
        memset(p, 0, sizeof p);
        for (int i = 0; i < f->count; i++) {
            p[i].kind = f->p[i].kind;
            p[i].flags = f->p[i].flags;
            ordinary += !(p[i].flags & 0x20);
            story[i] = f->p[i].story;
            allMet[i] = (unsigned char)f->p[i].allMet;
            /* from the last slot down, every other one a Gear; an empty one may have the Gear bit */
            for (int k = 0; k < 8; k++) p[i].types[7 - k] = k < f->p[i].enemies ? k | (k & 1 ? 0x80 : 0) : k & 1 ? 0xFF : 0x7F;
        }
        int got = xgBeastFightPlace(p, story, allMet, f->count);
        EXPECTF(got == f->want, "%s: place %d, not %d", f->label, got, f->want);
        /* The same tie-breakers with only story events to choose from. */
        if (ordinary == f->count) {
            for (int i = 0; i < f->count; i++) p[i].flags |= 0x20;
            got = xgBeastFightPlace(p, story, allMet, f->count);
            EXPECTF(got == f->want, "%s (story events): place %d, not %d", f->label, got, f->want);
        }
    }
}

static void checkFightGears(void) {
    unsigned char config[0x20] = {0};
    memset(config + 8, 0xFF, 8); /* the scene actors are gone */
    config[12] = 0x7F;
    EXPECT(xgBeastFightGears(config, 0x20) == -1);
    EXPECT(xgBeastFightGears(config, 0x30) == -1); /* even a forced Gear party has nobody to fight */
    config[15] = 0;
    EXPECT(xgBeastFightGears(config, 0x20) == 0);
    EXPECT(xgBeastFightGears(config, 0x30) == 1);
    EXPECT(xgBeastFightGears(config, 0x10) == 0); /* an ordinary fight is unchanged */
    config[1] = 0xC1;
    EXPECT(xgBeastFightGears(config, 0xE1) == 0 && config[1] == 0xC1);
    EXPECT(xgBeastFightGears(config, 0xF1) == 1 && config[1] == 0x81); /* forced Gears, still no escape */
    config[15] = 0x80;
    config[1] = 0;
    EXPECT(xgBeastFightGears(config, 0) == 1);
    config[1] = 0xC0;
    EXPECT(xgBeastFightGears(config, 0xC0) == 0 && config[1] == 0xC0);
    EXPECT(xgBeastFightGears(config, 0xE0) == 1 && config[1] == 0x80);
}

int main(void) {
    if (checkValid() || checkZoneCount() || checkBadOffsets() || checkShortAndMissing() || checkItemNameCache() || checkAttackCache())
        return 1;
    checkLastString();
    /* only past those: a far bank read without its bounds is 2 GB outside the text */
    if (failures == 0) checkFarBanks();
    checkAttackScripts();
    checkSetCount();
    checkBeastsRead();
    checkFieldPlaces();
    checkFightPlace();
    checkFightGears();
    if (failures) return 1;
    printf("bestiary_datatest: %d checks passed\n", checks);
    return 0;
}
