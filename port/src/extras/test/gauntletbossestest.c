/* The gauntlets' boss list (gauntlet_bosses.c), included here with realloc
 * routed through a hook that can fail: a failed growth keeps the entries
 * already read and their capacity. The disc readers are stubs, no disc needed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void* testRealloc(void* p, size_t size);
#define realloc testRealloc
#include "../gauntlet_bosses.c"
#undef realloc

static int checks, failures;
#include "test/check.h"

static int reallocCalls, reallocFailAt = -1; /* the call (counted from 0) that fails, -1 none */

static void* testRealloc(void* p, size_t size) {
    if (reallocCalls++ == reallocFailAt) return NULL;
    return realloc(p, size);
}

/* The file's callees. With `synthetic` 0 (the grow() checks) they have
 * trivial bodies: no disc. With it 1 they serve two made-up discs: the
 * fields of testFields (each with its places and its 16-config table), the
 * random battles of one world map (one, or testWorldCount of them) and the
 * beasts of testBeasts. Nothing here comes from a disc: every set, type, name
 * and number is invented. */
#define TEST_FIELDS 8
#define TEST_PLACES 4
#define TEST_BEASTS 16

typedef struct {
    int disc, field, story; /* story: what xgBeastFieldPlaces reports, -1 none */
    int placeCount;
    XgBeastPlace places[TEST_PLACES];
    unsigned char table[PC_GAUNTLET_TABLE];
} TestField;

static int synthetic;
static TestField testFields[TEST_FIELDS];
static int testFieldCount;
static XgBeastPlace testWorld; /* disc 1, world map configuration 0 */
static XgBeastPlace testWorldLast; /* its last place, when it has several */
static int testWorldCount = 1;
static int testWorldMax; /* the room the last call of xgBeastWorldPlaces had */
static XgBeast testBeasts[TEST_BEASTS];
static int testBeastCount;
static char testDiscs[2]; /* the discs' handles: their addresses */

static TestField* testField(int disc, int field) {
    for (int i = 0; i < testFieldCount; i++) {
        if (testFields[i].disc == disc && testFields[i].field == field) return &testFields[i];
    }
    return NULL;
}

static int testDiscNumber(const XgDisc* d) {
    const char* p = (const char*)d;
    return p == &testDiscs[0] ? 1 : p == &testDiscs[1] ? 2 : 0;
}

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

const char* cdSwapPath(int which) {
    if (!synthetic) return NULL;
    return which == 0 ? "disc1" : which == 1 ? "disc2" : NULL;
}
int cdDiscIsJapanese(void) {
    return 0;
}
XgDisc* xgDiscOpen(const char* path, const char** why) {
    (void)why;
    if (!synthetic || path == NULL) return NULL;
    if (strcmp(path, "disc1") == 0) return (XgDisc*)&testDiscs[0];
    if (strcmp(path, "disc2") == 0) return (XgDisc*)&testDiscs[1];
    return NULL;
}
void xgDiscClose(XgDisc* d) {
    (void)d;
}
int xgDiscNumber(const XgDisc* d) {
    return synthetic ? testDiscNumber(d) : 0;
}
/* A field archive (04/B8+2n) exists for a made-up field: its entry index is
 * disc * 1000 + field. */
int xgDiscFileEntry(const XgDisc* d, int dir, int file) {
    if (!synthetic || dir != 4 || file < 0xB8 || (file - 0xB8) % 2) return -1;
    int disc = testDiscNumber(d), field = (file - 0xB8) / 2;
    return testField(disc, field) != NULL ? disc * 1000 + field : -1;
}
XgEntry xgDiscEntry(const XgDisc* d, int index) {
    (void)d;
    XgEntry e;
    memset(&e, 0, sizeof e);
    if (synthetic && index >= 0) e.size = 0x190;
    return e;
}
/* The archive: 0x190 bytes, section 6 at 0x180 (unpacked size 0x200),
 * holding the disc and field for xgLzssDecompress to find the table by. */
uint8_t* xgDiscReadEntry(XgDisc* d, int index, int* size) {
    (void)d;
    if (size) *size = 0;
    if (!synthetic || index < 0) return NULL;
    uint8_t* a = calloc(1, 0x190);
    if (a == NULL) return NULL;
    put32(a + 0x130 + 4 * 6, 0x180);
    put32(a + 0x10C + 4 * 6, PC_GAUNTLET_TABLE);
    put32(a + 0x180, (uint32_t)(index / 1000));
    put32(a + 0x184, (uint32_t)(index % 1000));
    if (size) *size = 0x190;
    return a;
}
uint8_t* xgLzssDecompress(const uint8_t* data, int size, int* outSize) {
    if (outSize) *outSize = 0;
    if (!synthetic || size < 8) return NULL;
    TestField* f = testField((int)rd32(data), (int)rd32(data + 4));
    if (f == NULL) return NULL;
    uint8_t* b = malloc(PC_GAUNTLET_TABLE);
    if (b == NULL) return NULL;
    memcpy(b, f->table, PC_GAUNTLET_TABLE);
    if (outSize) *outSize = PC_GAUNTLET_TABLE;
    return b;
}
int xgBeastFieldPlaces(XgDisc* disc, int field, XgBeastPlace* out, int max, int* story) {
    if (story) *story = -1;
    TestField* f = synthetic ? testField(testDiscNumber(disc), field) : NULL;
    if (f == NULL) return 0;
    if (story) *story = f->story;
    int n = f->placeCount < max ? f->placeCount : max;
    memcpy(out, f->places, sizeof *out * (size_t)n);
    return n;
}
int xgBeastWorldPlaces(XgDisc* disc, int world, XgBeastPlace* out, int max) {
    testWorldMax = max;
    if (!synthetic || max < 1 || world != 0 || testDiscNumber(disc) != testWorld.disc) return 0;
    int n = testWorldCount < max ? testWorldCount : max;
    for (int i = 0; i < n; i++) out[i] = i > 0 && i == testWorldCount - 1 ? testWorldLast : testWorld;
    return n;
}
int xgBeastsRead(XgDisc* disc, XgBeast** out, int count) {
    if (!synthetic) return count;
    int n = testDiscNumber(disc);
    for (int i = 0; i < testBeastCount; i++) {
        if (testBeasts[i].disc != n) continue;
        XgBeast* p = realloc(*out, sizeof *p * (size_t)(count + 1));
        if (p == NULL) return -1;
        *out = p;
        p[count++] = testBeasts[i];
    }
    return count;
}
/* Room 42 on disc 2 starts battle 8 without a theme, then changes
 * the music twice before starting battle 6. */
static int scriptsOpen, walkFails;
int xgFieldScriptRead(XgDisc* disc, int field, XgFieldScript* out) {
    static uint8_t code[] = {0x71, 8, 0x80, 0x72, 17, 0x80, 0x75, 29, 0x80, 0xFE, 0x84, 6, 0x80};
    if (!synthetic || testDiscNumber(disc) != 2 || field != 42) return 0;
    *out = (XgFieldScript){.code = code, .codeSize = sizeof code};
    scriptsOpen++;
    return 1;
}
void xgFieldScriptFree(XgFieldScript* fs) {
    (void)fs;
    scriptsOpen--;
}
int xgFieldEndsFlow(int op) {
    (void)op;
    return 1;
}
uint8_t* xgFieldScriptWalk(const XgFieldScript* fs) {
    if (walkFails) return NULL;
    uint8_t* marks = calloc((size_t)fs->codeSize, 1);
    if (marks != NULL) {
        marks[0] = marks[3] = marks[6] = 3;
        marks[9] = 4;
    }
    return marks;
}
const int* xgTablesFieldExits(int field) {
    (void)field;
    return NULL;
}
int xgFieldPlace(int field) {
    (void)field;
    return -1;
}
int tablesGameText(const uint8_t* text, int max, int region, char* out, int outSize) {
    (void)text;
    (void)max;
    (void)region;
    if (out && outSize > 0) out[0] = 0;
    return 0;
}

static uint64_t key(int disc, int set, int type) {
    return (uint64_t)disc << 16 | (uint64_t)set << 8 | (uint64_t)type;
}

/* A random battle of set `set` with enemy types 1..n (the rest empty). */
static XgBeastPlace place(int disc, int set, int n) {
    XgBeastPlace p;
    memset(&p, 0, sizeof p);
    p.disc = disc;
    p.kind = XG_PLACE_FIELD_RANDOM;
    p.set = set;
    for (int i = 0; i < 8; i++) p.types[i] = i < n ? i + 1 : 0x7F;
    return p;
}

/* Fill random to its first capacity (64), fail the growth, then grow. */
static int checkRandomGrowFails(void) {
    XgGauntletScan* s = calloc(1, sizeof *s);
    CHECK(s != NULL);
    XgBeastPlace full = place(1, 5, 8);
    reallocCalls = 0;
    reallocFailAt = -1;
    for (int i = 0; i < 8; i++) addRandom(s, &full); /* 64 keys: one realloc */
    CHECK(reallocCalls == 1 && s->randomCount == 64 && s->randomCap == 64 && s->random != NULL);

    uint64_t* before = s->random;
    XgBeastPlace next = place(2, 9, 3);
    reallocFailAt = reallocCalls;
    addRandom(s, &next); /* its first enemy's growth fails: addRandom stops there */
    CHECK(reallocCalls == 2);
    CHECK(s->random == before && s->randomCount == 64 && s->randomCap == 64);
    for (int i = 0; i < 64; i++) CHECK(s->random[i] == key(1, 5, i % 8 + 1));

    reallocFailAt = -1;
    addRandom(s, &next); /* the old crash: count < the doubled cap, through NULL */
    CHECK(s->random != NULL && s->randomCount == 67 && s->randomCap == 128);
    for (int i = 0; i < 64; i++) CHECK(s->random[i] == key(1, 5, i % 8 + 1));
    for (int i = 0; i < 3; i++) CHECK(s->random[64 + i] == key(2, 9, i + 1));
    xgGauntletScanFree(s);
    return 0;
}

/* The first growth (from no array) failing leaves it empty, then grows. */
static int checkFirstGrowFails(void) {
    XgGauntletScan* s = calloc(1, sizeof *s);
    CHECK(s != NULL);
    XgBeastPlace p = place(1, 3, 2);
    reallocCalls = 0;
    reallocFailAt = 0;
    addRandom(s, &p);
    CHECK(s->random == NULL && s->randomCount == 0 && s->randomCap == 0);
    reallocFailAt = -1;
    addRandom(s, &p);
    CHECK(s->random != NULL && s->randomCount == 2 && s->randomCap == 64);
    CHECK(s->random[0] == key(1, 3, 1) && s->random[1] == key(1, 3, 2));
    xgGauntletScanFree(s);
    return 0;
}

/* ---- the boss list over made-up discs ---- */

static TestField* addField(int disc, int field, int story) {
    TestField* f = &testFields[testFieldCount++];
    memset(f, 0, sizeof *f);
    f->disc = disc;
    f->field = field;
    f->story = story;
    return f;
}

/* Config k of f's table: set, flags (m1) and up to two enemy slots (0x7F
 * empty, 0x80 a Gear), the rest empty; and a scripted place starting it. */
static void addScripted(TestField* f, int k, int set, int flags, int slot0, int slot1) {
    unsigned char* c = f->table + 0x20 * k;
    memset(c, 0, 0x20);
    c[0] = (unsigned char)set;
    c[1] = (unsigned char)flags;
    for (int i = 0; i < 8; i++) c[8 + i] = 0x7F;
    c[8] = (unsigned char)slot0;
    c[9] = (unsigned char)slot1;
    XgBeastPlace* p = &f->places[f->placeCount++];
    memset(p, 0, sizeof *p);
    p->disc = f->disc;
    p->kind = XG_PLACE_FIELD_SCRIPTED;
    p->field = f->field;
    p->config = k;
    p->set = set;
    p->flags = flags;
    for (int i = 0; i < 8; i++) p->types[i] = c[8 + i];
}

static void addRandomPlace(TestField* f, int set, int type) {
    XgBeastPlace* p = &f->places[f->placeCount++];
    *p = place(f->disc, set, 0);
    p->field = f->field;
    p->types[0] = type;
}

static void addBeast(int disc, int set, int type, const char* name, int hp, uint64_t identity) {
    XgBeast* b = &testBeasts[testBeastCount++];
    memset(b, 0, sizeof *b);
    b->disc = disc;
    b->set = set;
    b->type = type;
    snprintf(b->name, sizeof b->name, "%s", name);
    b->hp = hp;
    b->identity = identity;
}

/* Disc 1:
 *   field 10 (its scripts set progress 50): config 0 set 0 (the debug set,
 *     its enemy would count as a boss), config 1 set 30 "Alpha", config 2
 *     set 40 "Shade" (the same monster as a random battle's);
 *   field 12 (35): config 4 set 50 with a Gear slot, config 5 set 51 with
 *     the config's Gear flag (m1 0x10);
 *   field 20 (20): config 3 the same bytes as field 10's config 1, config 6
 *     set 45 "Drifter" (the same monster as the world map's);
 *   field 30: a random battle, set 60 "Shade";
 *   world map 0: a random battle, set 61 "Drifter"; with testWorldCount above
 *     1 that many, the last one field 12's set 51 "Rider".
 * Disc 2:
 *   field 40 (no progress anywhere): config 7 set 70, an enemy with no
 *     spelled name, config 8 set 71 "Guard".
 * From every scripted battle but the guard's there is no escape (m1 0x80). */
static void syntheticDiscs(void) {
    testFieldCount = testBeastCount = 0;
    TestField* f10 = addField(1, 10, 50);
    addScripted(f10, 0, 0, 0x80, 1, 0x7F);
    addScripted(f10, 1, 30, 0x80, 1, 0x7F);
    addScripted(f10, 2, 40, 0x80, 2, 0x7F);
    TestField* f12 = addField(1, 12, 35);
    addScripted(f12, 4, 50, 0x80, 0x81, 0x7F);
    addScripted(f12, 5, 51, 0x90, 1, 0x7F);
    TestField* f20 = addField(1, 20, 20);
    addScripted(f20, 3, 30, 0x80, 1, 0x7F);
    addScripted(f20, 6, 45, 0x80, 3, 0x7F);
    TestField* f30 = addField(1, 30, -1);
    addRandomPlace(f30, 60, 1);
    TestField* f40 = addField(2, 40, -1);
    addScripted(f40, 7, 70, 0x80, 1, 0x7F);
    addScripted(f40, 8, 71, 0x40, 1, 0x7F);

    testWorld = place(1, 61, 0);
    testWorld.kind = XG_PLACE_WORLD;
    testWorld.types[0] = 3;
    testWorldLast = place(1, 51, 1);
    testWorldLast.kind = XG_PLACE_WORLD;

    addBeast(1, 0, 1, "Debug", 999, 1);
    addBeast(1, 30, 1, "Alpha", 500, 101);
    addBeast(1, 40, 2, "Shade", 400, 777);
    addBeast(1, 60, 1, "Shade", 400, 777);
    addBeast(1, 45, 3, "Drifter", 200, 888);
    addBeast(1, 61, 3, "Drifter", 200, 888);
    addBeast(1, 50, 1, "Steel", 1000, 201);
    addBeast(1, 51, 1, "Rider", 900, 202);
    addBeast(2, 70, 1, "", 300, 301);
    addBeast(2, 71, 1, "Guard", 80, 302);
}

static PcGauntletBoss* bosses;
static int bossCount;

static const PcGauntletBoss* bossOfSet(int set) {
    for (int i = 0; i < bossCount; i++) {
        if (bosses[i].set == set) return &bosses[i];
    }
    return NULL;
}

static int countOfSet(int set) {
    int n = 0;
    for (int i = 0; i < bossCount; i++) n += bosses[i].set == set;
    return n;
}

/* Scan both made-up discs in small steps, then build the list. */
static int checkScan(void) {
    synthetic = 1;
    reallocCalls = 0;
    reallocFailAt = -1;
    syntheticDiscs();
    XgGauntletScan* s = xgGauntletScanBegin();
    CHECK(s != NULL);
    CHECK(xgGauntletScanDiscs(s) == 3);
    CHECK(xgGauntletScanProgress(s) == 0.0);
    int steps = 0;
    while (!xgGauntletScanStep(s, 100)) steps++;
    CHECK(steps > 2 && xgGauntletScanProgress(s) == 1.0);
    CHECK(s->beastCount == testBeastCount && s->tableCount == 4 && s->scriptedCount == 9);
    bossCount = xgGauntletScanResult(s, &bosses);
    CHECK(bosses != NULL);
    CHECK(bossCount == 4); /* Alpha (merged), Steel, Rider, the nameless one */
    xgGauntletScanFree(s);
    synthetic = 0;
    return 0;
}

/* With no disc image the scan does not begin. */
static int checkNoDisc(void) {
    synthetic = 0;
    CHECK(xgGauntletScanBegin() == NULL);
    return 0;
}

/* An enemy also in a random battle (a field's or the world map's; the same
 * monster in another set) is no boss. */
static int checkRandomDropped(void) {
    CHECK(countOfSet(40) == 0); /* Shade: field 30's random battle */
    CHECK(countOfSet(45) == 0); /* Drifter: world map 0's random battle */
    CHECK(countOfSet(60) == 0 && countOfSet(61) == 0);
    for (int i = 0; i < bossCount; i++) {
        CHECK(strstr(bosses[i].name, "Shade") == NULL && strstr(bosses[i].name, "Drifter") == NULL);
    }
    return 0;
}

/* A battle the party can escape from is no boss's, though its enemy is in no random battle. */
static int checkEscapeDropped(void) {
    CHECK(countOfSet(71) == 0);
    for (int i = 0; i < bossCount; i++) CHECK(bosses[i].table[0x20 * bosses[i].config + 1] & 0x80);
    return 0;
}

/* The debug set 0 is skipped though its enemy is in no random battle. */
static int checkSetZeroSkipped(void) {
    CHECK(countOfSet(0) == 0);
    for (int i = 0; i < bossCount; i++) {
        CHECK(!(bosses[i].field == 10 && bosses[i].config == 0));
        CHECK(strstr(bosses[i].name, "Debug") == NULL);
    }
    return 0;
}

/* The same config on fields 10 (progress 50, scanned first) and 20
 * (progress 20): one boss, at field 20. */
static int checkMergedEarliest(void) {
    CHECK(countOfSet(30) == 1);
    const PcGauntletBoss* b = bossOfSet(30);
    CHECK(b != NULL);
    CHECK(b->disc == 1 && b->field == 20 && b->config == 3 && b->story == 20);
    CHECK(strcmp(b->name, "Alpha") == 0 && !b->gear && !b->dated && b->music == -1);
    CHECK(b->table[0x20 * 3] == 30 && b->table[0x20 * 3 + 8] == 1);
    CHECK(b->table[0x20 * 6] == 45); /* field 20's whole table */
    return 0;
}

/* A Gear slot (0x80) or the config's Gear flag (m1 0x10) makes a Gear battle. */
static int checkGear(void) {
    const PcGauntletBoss* slot = bossOfSet(50);
    const PcGauntletBoss* flag = bossOfSet(51);
    CHECK(slot != NULL && flag != NULL);
    CHECK(slot->gear && slot->field == 12 && slot->config == 4 && strcmp(slot->name, "Steel") == 0);
    CHECK(flag->gear && flag->field == 12 && flag->config == 5 && strcmp(flag->name, "Rider") == 0);
    CHECK(slot->story == 35 && flag->story == 35);
    for (int i = 0; i < bossCount; i++) {
        if (bosses[i].set != 50 && bosses[i].set != 51) CHECK(!bosses[i].gear);
    }
    return 0;
}

/* An enemy with no spelled name: the field and config instead. */
static int checkFallbackName(void) {
    const PcGauntletBoss* b = bossOfSet(70);
    CHECK(b != NULL);
    CHECK(b->disc == 2 && b->field == 40 && b->config == 7);
    CHECK(strcmp(b->name, "Field 40, battle 7") == 0);
    return 0;
}

/* Story order, ties by disc, field and config; -1 (unknown) last. */
static int checkStoryOrder(void) {
    CHECK(bossCount == 4);
    CHECK(bosses[0].set == 30 && bosses[0].story == 20);
    CHECK(bosses[1].set == 50 && bosses[1].story == 35); /* field 12 after field 20: story first */
    CHECK(bosses[2].set == 51 && bosses[2].story == 35); /* config 5 after config 4 */
    CHECK(bosses[3].set == 70 && bosses[3].story == -1);
    for (int i = 0; i + 1 < bossCount; i++) CHECK(compareBosses(&bosses[i], &bosses[i + 1]) < 0);
    return 0;
}

/* The discs again with n random battles on world map 0, the last one with
 * Rider: read to the last one (a configuration has at most 1024), Rider is no
 * boss and the others stay. EXPECT: every n is tried, whichever fails. */
static int checkWorldCount(int n) {
    synthetic = 1;
    reallocFailAt = -1;
    syntheticDiscs();
    testWorldCount = n;
    testWorldMax = 0;
    XgGauntletScan* s = xgGauntletScanBegin();
    CHECK(s != NULL);
    PcGauntletBoss* list = NULL;
    int count = xgGauntletScanResult(s, &list);
    xgGauntletScanFree(s);
    synthetic = 0;
    testWorldCount = 1;
    int riders = 0, others = 0; /* others: the other bosses' sets in order, two digits each */
    for (int i = 0; i < count; i++) {
        if (list[i].set == 51) riders++;
        else others = others * 100 + list[i].set;
    }
    free(list);
    EXPECTF(count == 3, "%d bosses with %d places", count, n);
    EXPECTF(riders == 0, "%d with %d places", riders, n);
    EXPECTF(others == 305070, "%d with %d places", others, n);
    EXPECTF(testWorldMax == 1024, "%d with %d places", testWorldMax, n);
    return 0;
}

/* The last battles (rooms 717 to 719, which name no progress) come after everything, not beside the earlier visit of
 * the rooms before them. */
static int checkLastBattles(void) {
    synthetic = 1;
    reallocFailAt = -1;
    testFieldCount = testBeastCount = 0;
    testWorldCount = 0;
    const int rooms[][2] = {{660, 320}, {713, 300}, {717, -1}, {719, -1}};
    for (int i = 0; i < 4; i++) {
        char name[8];
        snprintf(name, sizeof name, "Boss %d", i);
        addScripted(addField(2, rooms[i][0], rooms[i][1]), i, 80 + i, 0x80, 1, 0x7F);
        addBeast(2, 80 + i, 1, name, 500, 400 + i);
    }
    XgGauntletScan* s = xgGauntletScanBegin();
    CHECK(s != NULL);
    PcGauntletBoss* list = NULL;
    int count = xgGauntletScanResult(s, &list);
    xgGauntletScanFree(s);
    synthetic = 0;
    testWorldCount = 1;
    CHECK(count == 4);
    const int order[][2] = {{713, 300}, {660, 320}, {717, 350}, {719, 350}};
    for (int i = 0; i < 4; i++) EXPECTF(list[i].field == order[i][0] && list[i].story == order[i][1], "%d at %d", list[i].field, list[i].story);
    free(list);
    return 0;
}

/* The three bosses that are far too strong for their place name the progress of a party that is a match for them; they
 * stay where they are, and the others of their rooms name none. */
static int checkStrongBosses(void) {
    static const struct {
        int field, story, config, match;
    } fights[] = {{160, 72, 14, 187}, {160, 72, 13, 0},     {161, 72, 14, 0}, {199, 99, 3, 0},
                  {199, 99, 7, 187},  {270, 138, 15, 233}, {383, 166, 15, 0}};
    enum { COUNT = sizeof fights / sizeof fights[0] };
    synthetic = 1;
    reallocFailAt = -1;
    testFieldCount = testBeastCount = 0;
    testWorldCount = 0;
    TestField* f = NULL;
    for (int i = 0; i < COUNT; i++) {
        char name[8];
        snprintf(name, sizeof name, "Boss %d", i);
        if (i == 0 || fights[i].field != fights[i - 1].field) f = addField(1, fights[i].field, fights[i].story);
        addScripted(f, fights[i].config, 80 + i, 0x80, 1, 0x7F);
        addBeast(1, 80 + i, 1, name, 500, 400 + i);
    }
    XgGauntletScan* s = xgGauntletScanBegin();
    CHECK(s != NULL);
    PcGauntletBoss* list = NULL;
    int count = xgGauntletScanResult(s, &list), found = 0;
    xgGauntletScanFree(s);
    synthetic = 0;
    testWorldCount = 1;
    CHECK(count == COUNT);
    for (int i = 0; i < count; i++) {
        for (int k = 0; k < COUNT; k++) {
            if (list[i].field != fights[k].field || list[i].config != fights[k].config) continue;
            found++;
            EXPECTF(list[i].match == fights[k].match, "field %d battle %d: %d", list[i].field, list[i].config, list[i].match);
            EXPECTF(list[i].story == fights[k].story, "field %d battle %d at %d", list[i].field, list[i].config, list[i].story);
        }
    }
    CHECK(found == COUNT);
    free(list);
    return 0;
}

/* A Gear slot makes no Gear battle where nobody can call a Gear (m1 0x40), unless the battle has an event (0x20) or puts
 * the party in Gears itself (0x10). */
static int checkOnFoot(void) {
    static const struct {
        int flags, gear;
    } cases[TEST_PLACES] = {{0xC0, 0}, {0xE0, 1}, {0xD0, 1}, {0xA0, 1}};
    synthetic = 1;
    reallocFailAt = -1;
    testFieldCount = testBeastCount = 0;
    testWorldCount = 0;
    TestField* f = addField(1, 622, 262);
    for (int i = 0; i < TEST_PLACES; i++) {
        char name[8];
        snprintf(name, sizeof name, "Boss %d", i);
        addScripted(f, i, 90 + i, cases[i].flags, 0x81, 2);
        addBeast(1, 90 + i, 1, name, 900, 500 + 2 * i);
        addBeast(1, 90 + i, 2, "Small", 90, 501 + 2 * i);
    }
    XgGauntletScan* s = xgGauntletScanBegin();
    CHECK(s != NULL);
    PcGauntletBoss* list = NULL;
    int count = xgGauntletScanResult(s, &list);
    xgGauntletScanFree(s);
    synthetic = 0;
    testWorldCount = 1;
    CHECK(count == TEST_PLACES);
    for (int i = 0; i < count; i++) EXPECTF(list[i].gear == cases[i].gear, "%d with %02X", list[i].gear, cases[i].flags);
    free(list);
    return 0;
}

static int checkStoryBattle(void) {
    synthetic = 1;
    testFieldCount = testBeastCount = 0;
    testWorldCount = 0;
    TestField* f = addField(2, 42, 80);
    addScripted(f, 6, 68, 0xA0, 0x80, 0x81);
    f->table[6 * 0x20 + 10] = 3; /* no record */
    f->table[6 * 0x20 + 15] = 2;
    addScripted(f, 7, 68, 0xA0, 0x80, 1); /* only actors */
    addScripted(f, 8, 68, 0x80, 0x80, 1); /* no event: neither actor removed */
    addBeast(1, 68, 0, "Other disc", 100, 600);
    addBeast(2, 68, 0, "Stand-in", 99999, 601);
    addBeast(2, 68, 1, "Shadow", 0, 602);
    addBeast(2, 68, 2, "Keeper", 99999, 603);
    XgGauntletScan* s = xgGauntletScanBegin();
    CHECK(s != NULL);
    PcGauntletBoss* list = NULL;
    CHECK(xgGauntletScanResult(s, &list) == 2 && scriptsOpen == 0);
    CHECK(list[0].config == 6 && !list[0].gear && !strcmp(list[0].name, "Keeper"));
    CHECK(list[1].config == 8 && list[1].gear && !strcmp(list[1].name, "Stand-in"));
    CHECK(!memcmp(list[1].table, f->table, sizeof f->table));
    unsigned char expected[PC_GAUNTLET_TABLE];
    memcpy(expected, f->table, sizeof expected);
    expected[6 * 0x20 + 8] = expected[6 * 0x20 + 9] = 0xFF;
    CHECK(!memcmp(list[0].table, expected, sizeof expected));

    XgDisc* disc = s->discs[1];
    CHECK(list[0].music == 29 && xgGauntletFieldMusic(disc, 42, 6) == list[0].music);
    CHECK(list[1].music == -1 && xgGauntletFieldMusic(disc, 42, 8) == -1);
    CHECK(xgGauntletFieldMusic(disc, 42, 7) == -1 && xgGauntletFieldMusic(s->discs[0], 42, 6) == -1);
    CHECK(xgGauntletFieldMusic(disc, 42, -1) == -1 && scriptsOpen == 0);
    walkFails = 1;
    CHECK(xgGauntletFieldMusic(disc, 42, 6) == -1 && scriptsOpen == 0);
    walkFails = 0;
    xgGauntletScanFree(s);
    free(list);
    synthetic = 0;
    testWorldCount = 1;
    return 0;
}

int main(void) {
    if (checkRandomGrowFails() || checkFirstGrowFails()) return 1;
    if (checkNoDisc() || checkScan()) return 1;
    int failed = checkRandomDropped() || checkEscapeDropped() || checkSetZeroSkipped() || checkMergedEarliest() ||
                 checkGear() || checkFallbackName() || checkStoryOrder();
    free(bosses);
    if (failed) return 1;
    if (checkWorldCount(64) || checkWorldCount(65) || checkWorldCount(1024)) return 1;
    if (checkLastBattles() || checkStrongBosses() || checkOnFoot() || checkStoryBattle() || failures) return 1;
    printf("gauntletbossestest: %d checks passed\n", checks);
    return 0;
}
