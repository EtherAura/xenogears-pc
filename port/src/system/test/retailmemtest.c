/* The game's memory by PS1 address (system/retailmem.c, with system/memory.c's overlay loads) on a small schema
 * written here, whose variables are this file's own: each type's PS1 layout, who owns an address as overlays and
 * blocks of the heap (game/main/retailheap.c) come and go, the last value while nobody does, and pointers. */
#define _GNU_SOURCE 1
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/memory.h"
#include "pc_host.h"
#include "pc_retail_heap.h"
#include "system/portmodules.h"
#include "system/retailmem.h"
#include "system/savestate.h"
#include "system/stateportable.h"
#include "system/stateschema.h"
#include "system/system.h"

static int checks;
static int failures;
#include "test/check.h"

extern unsigned char pcScratchpad[]; /* memory.c */
void portModulesInit(void);
void portResetModule(const char* name);
static int inPhoto;
int photoActive(void) { return inPhoto; }

/* ---- the "game": on the PS1 a Node is 0x18 bytes */

typedef struct Node {
    struct Node* m0_next;
    int32_t m4_value;
    int32_t pcOnly;
    int8_t m8_small;
    uint16_t mA_list[5]; /* two on the PS1 */
    uint16_t mE_end;
    struct {
        uint32_t m10_kind : 4, m10_x4 : 12, m10_x10 : 16;
    };
    union {
        uint32_t word;
        uint16_t half;
    } m14_either;
} Node;

typedef struct {
    int8_t a;
    int32_t b;
} Plain; /* no tags: laid out as C does */

typedef struct {
    uint16_t m0_id;
    union {
        struct {
            uint16_t mA_flags;
            uint16_t mC_status;
        } item;
    } mA;
    uint16_t mE_kind;
} OuterItem; /* inner struct carries outer-relative mA/mC tags */

typedef struct {
    uint32_t m0_id;
    union {
        struct {
            uint8_t m14_a;
            uint8_t m15_b;
        } s;
    } u14; /* untagged union whose inner struct carries outer-relative m14/m15 tags */
    uint16_t m16_tail;
} OuterSeq;

typedef struct {
    uint8_t m0_type;
    union {
        struct {
            void* m4_ptr;
            uint32_t m8_val;
        } a;
        struct {
            uint16_t m4_x;
            uint16_t m6_y;
            uint32_t m8_z;
        } b;
    } m4_view;
} Effect; /* discriminated union: m0_type picks a or b */

static Node nodes[2];
static uint32_t party[3];
static uint32_t next = 0x55667788; /* right behind party */
static uint8_t text[400];          /* a string whose size here runs over what follows it */
static void* pointers[12];
static uint64_t tags[2];
static Plain plains[2];
static OuterItem outerItem;
static OuterSeq outerSeq;
static Effect effect;
static uint32_t cutScalar = 0x11223344; /* truncated to 2 bytes by afterCut */
static uint16_t afterCut = 0xAABB;
static uint32_t gapBefore = 0x11223344, gapAfter = 0x55667788; /* 1-byte unserved gap between them */
static uint16_t preSounds = 0x1234, preMainEnd = 0x5678;
static uint32_t fieldValue = 111, battleValue = 222, menuValue = 333, shopValue = 444;
static uint32_t battleBssUnion[3] = {0xCAFE, 1, 0xBEEF}, battleInside = 555; /* a name inside the block */
static uint32_t constant = 9;
static uint8_t unknown;
static uint32_t drawEnvCode[15];

typedef struct { /* on the PS1 a Track is 8 bytes, a Sounds 0x18 and more tracks */
    void* m0_data;
    int32_t m4_count;
} Track;
typedef struct {
    void* m0_next;
    int32_t m4[3];
    Track m10_tracks[1];
} Sounds;
static struct {
    Sounds first;
    Track more[15];
} sounds;
static Sounds* pSoundEffectsInstances;
static uint32_t* battleVar2; /* points at a block without a type */

/* the heap's blocks: each its header first */
static struct {
    HeapBlock header;
    union {
        Node nodes[2];
        uint32_t words[4];
        uint8_t bytes[128];
    };
} blocks[6];
static void callback(void) {}

enum { NODES = 0x80040010, PARTY = 0x80040100, TEXT = 0x80040180, POINTERS = 0x80040200, TAGS = 0x80040240,
       PLAINS = 0x80040260, OUTER_ITEM = 0x80040300, OUTER_SEQ = 0x80040320, EFFECT = 0x80040340,
       CUT = 0x80040360, GAP = 0x80040380, MAIN_END = 0x8006F000, SHARED = 0x80080000, MENU = 0x801D0000,
       SHOP_CODE = 0x801C8000, CALLBACK = 0x80012340, HEAP = 0x80090000, NODE_TYPE = 0x1234,
       NODE_ONE_TYPE = 0x5678 };
#ifdef VERSION_JP
#define BATTLE_BSS 0x800C35D0u
#define DRAW_ENV_CODE 0x80055FA0u
#define SOUNDS 0x80065270u
#else
#define BATTLE_BSS 0x800C3EB0u
#define DRAW_ENV_CODE 0x80056900u
#define SOUNDS 0x80065BE0u
#endif

PortModule portModules[] = {
    {.name = "main", .retailStart = 0x80010000, .retailData = 0x80040000, .retailEnd = MAIN_END},
    {.name = "battle", .retailStart = MAIN_END, .retailData = 0x80078000, .retailEnd = 0x80081000},
    {.name = "field", .retailStart = MAIN_END, .retailData = 0x80078000, .retailEnd = 0x80079000},
    {.name = "menu", .retailStart = 0x801C5000, .retailData = 0x801D0000, .retailEnd = 0x801D1000},
    {.name = "menu_shop", .retailStart = SHOP_CODE - 0x1000, .retailData = 0x801D8000, .retailEnd = 0x801D9000},
};
const int portModuleCount = sizeof portModules / sizeof portModules[0];

/* ---- what retailmem.c and memory.c take from the rest of the port */

const char* engineName(int e) { return e ? "enhanced" : "original"; }
int engineThis(void) { return 0; }
void slowdownModeEntry(int mode) { (void)mode; }
int statePortableOn(void) { return 1; }
const uint32_t* gpuLastDrawEnvCode(void) { return drawEnvCode; }

static char json[32000];
static size_t jsonSize;

static void add(const char* format, ...) {
    va_list args;
    va_start(args, format);
    jsonSize += (size_t)vsnprintf(json + jsonSize, sizeof json - jsonSize, format, args);
    va_end(args);
}

/* Fields: name, native offset, type, PS1 offset (-1: none); a bitfield's width and first bit too. */
static void field(const char* name, size_t off, const char* type, int retail, int bits, int bit) {
    add("%s{\"name\": \"%s\", \"type\": \"%s\", \"off\": %zu", json[jsonSize - 1] == '}' ? ", " : "", name, type, off);
    if (retail >= 0) add(", \"retail\": %d", retail);
    if (bits != 0) add(", \"bits\": %d, \"bit\": %d", bits, bit);
    add("}");
}

static void variable(const char* module, const char* name, void* p, size_t size, const char* type, uint32_t retail) {
    add("%s{\"module\": \"%s\", \"name\": \"%s\", \"addr\": %llu, \"size\": %zu, \"tid\": \"%s\"",
        json[jsonSize - 1] == '}' ? ", " : "", module, name, (unsigned long long)(uintptr_t)p, size, type);
    if (retail != 0) add(", \"retail\": %u", retail);
    add("}");
}
#define VARIABLE(module, v, type, retail) variable(module, #v, &(v), sizeof(v), type, retail)

const struct StateSchema* statePortableSchema(char* why, size_t size) {
    int bits = (int)offsetof(Node, m14_either) - 4; /* the bitfields' word, in bytes from the struct's start */
    add("{\"version\": \"us\", \"types\": {"
        "\"i1\": {\"k\": \"int\", \"size\": 1}, \"i2\": {\"k\": \"int\", \"size\": 2}, "
        "\"i4\": {\"k\": \"int\", \"size\": 4}, \"tag\": {\"k\": \"otag\", \"size\": 8}, "
        "\"ptr\": {\"k\": \"ptr\", \"size\": 8, \"to\": \"node\"}, "
        "\"list\": {\"k\": \"arr\", \"of\": \"i2\", \"n\": 5, \"size\": 10}, "
        "\"party\": {\"k\": \"arr\", \"of\": \"i4\", \"n\": 3, \"size\": 12}, "
        "\"text\": {\"k\": \"arr\", \"of\": \"i1\", \"n\": 400, \"size\": 400}, "
        "\"ptrs\": {\"k\": \"arr\", \"of\": \"ptr\", \"n\": 12, \"size\": 96}, "
        "\"tags\": {\"k\": \"arr\", \"of\": \"tag\", \"n\": 2, \"size\": 16}, ");
    add("\"plains\": {\"k\": \"arr\", \"of\": \"plain\", \"n\": 2, \"size\": %zu}, ", sizeof plains);
    add("\"nodes\": {\"k\": \"arr\", \"of\": \"node\", \"n\": 2, \"size\": %zu}, ", sizeof nodes);
    add("\"either\": {\"k\": \"union\", \"size\": 4, \"fields\": [");
    field("word", 0, "i4", -1, 0, 0);
    field("half", 0, "i2", -1, 0, 0);
    add("]}, \"plain\": {\"k\": \"struct\", \"size\": %zu, \"fields\": [", sizeof(Plain));
    field("a", offsetof(Plain, a), "i1", -1, 0, 0);
    field("b", offsetof(Plain, b), "i4", -1, 0, 0);
    add("]}, \"node\": {\"k\": \"struct\", \"size\": %zu, \"fields\": [", sizeof(Node));
    field("m0_next", offsetof(Node, m0_next), "ptr", 0, 0, 0);
    field("m4_value", offsetof(Node, m4_value), "i4", 4, 0, 0);
    field("pcOnly", offsetof(Node, pcOnly), "i4", -1, 0, 0);
    field("m8_small", offsetof(Node, m8_small), "i1", 8, 0, 0);
    field("mA_list", offsetof(Node, mA_list), "list", 0xA, 0, 0);
    field("mE_end", offsetof(Node, mE_end), "i2", 0xE, 0, 0);
    field("m10_kind", (size_t)bits, "i4", 0x10, 4, bits * 8);
    field("m10_x4", (size_t)bits, "i4", 0x10, 12, bits * 8 + 4);
    field("m10_x10", (size_t)bits, "i4", 0x10, 16, bits * 8 + 16);
    field("m14_either", offsetof(Node, m14_either), "either", 0x14, 0, 0);
    add("]}, \"psounds\": {\"k\": \"ptr\", \"size\": 8, \"to\": \"sounds\"}, "
        "\"pwords\": {\"k\": \"ptr\", \"size\": 8, \"to\": \"words\"}, "
        "\"words\": {\"k\": \"arr\", \"of\": \"i4\", \"n\": 4, \"size\": 16}, "
        "\"m4\": {\"k\": \"arr\", \"of\": \"i4\", \"n\": 3, \"size\": 12}, "
        "\"tracks\": {\"k\": \"arr\", \"of\": \"track\", \"n\": 1, \"size\": %zu}, "
        "\"track\": {\"k\": \"struct\", \"size\": %zu, \"fields\": [",
        sizeof(Track), sizeof(Track));
    field("m0_data", offsetof(Track, m0_data), "ptr", 0, 0, 0);
    field("m4_count", offsetof(Track, m4_count), "i4", 4, 0, 0);
    add("]}, \"sounds\": {\"k\": \"struct\", \"size\": %zu, \"fields\": [", sizeof(Sounds));
    field("m0_next", offsetof(Sounds, m0_next), "ptr", 0, 0, 0);
    field("m4", offsetof(Sounds, m4), "m4", 4, 0, 0);
    field("m10_tracks", offsetof(Sounds, m10_tracks), "tracks", 0x10, 0, 0);
    add("]}, \"outer_item_arm\": {\"k\": \"struct\", \"size\": %zu, \"fields\": [", sizeof outerItem.mA.item);
    field("mA_flags", 0, "i2", 0xA, 0, 0);
    field("mC_status", 2, "i2", 0xC, 0, 0);
    add("]}, \"outer_item_u\": {\"k\": \"union\", \"size\": %zu, \"fields\": [", sizeof outerItem.mA);
    field("item", 0, "outer_item_arm", -1, 0, 0);
    add("]}, \"outer_item\": {\"k\": \"struct\", \"size\": %zu, \"fields\": [", sizeof(OuterItem));
    field("m0_id", offsetof(OuterItem, m0_id), "i2", 0, 0, 0);
    field("mA", offsetof(OuterItem, mA), "outer_item_u", 0xA, 0, 0);
    field("mE_kind", offsetof(OuterItem, mE_kind), "i2", 0xE, 0, 0);
    add("]}, \"outer_seq_arm\": {\"k\": \"struct\", \"size\": %zu, \"fields\": [", sizeof outerSeq.u14.s);
    field("m14_a", 0, "i1", 0x14, 0, 0);
    field("m15_b", 1, "i1", 0x15, 0, 0);
    add("]}, \"outer_seq_u\": {\"k\": \"union\", \"size\": %zu, \"fields\": [", sizeof outerSeq.u14);
    field("s", 0, "outer_seq_arm", -1, 0, 0);
    add("]}, \"outer_seq\": {\"k\": \"struct\", \"size\": %zu, \"fields\": [", sizeof(OuterSeq));
    field("m0_id", offsetof(OuterSeq, m0_id), "i4", 0, 0, 0);
    field("u14", offsetof(OuterSeq, u14), "outer_seq_u", -1, 0, 0);
    field("m16_tail", offsetof(OuterSeq, m16_tail), "i2", 0x16, 0, 0);
    add("]}, \"eff_a\": {\"k\": \"struct\", \"size\": %zu, \"fields\": [", sizeof effect.m4_view.a);
    field("m4_ptr", 0, "ptr", 4, 0, 0);
    field("m8_val", offsetof(Effect, m4_view.a.m8_val) - offsetof(Effect, m4_view), "i4", 8, 0, 0);
    add("]}, \"eff_b\": {\"k\": \"struct\", \"size\": %zu, \"fields\": [", sizeof effect.m4_view.b);
    field("m4_x", 0, "i2", 4, 0, 0);
    field("m6_y", 2, "i2", 6, 0, 0);
    field("m8_z", 4, "i4", 8, 0, 0);
    add("]}, \"eff_u\": {\"k\": \"union\", \"size\": %zu, \"fields\": [", sizeof effect.m4_view);
    field("a", 0, "eff_a", -1, 0, 0);
    field("b", 0, "eff_b", -1, 0, 0);
    add("]}, \"effect\": {\"k\": \"struct\", \"name\": \"Effect\", \"size\": %zu, \"fields\": [", sizeof(Effect));
    field("m0_type", offsetof(Effect, m0_type), "i1", 0, 0, 0);
    field("m4_view", offsetof(Effect, m4_view), "eff_u", 4, 0, 0);
    add("]}}, \"unions\": {\"effect\": {\"name\": \"Effect\", \"member\": \"m4_view\", \"selector\": \"m0_type\", "
        "\"views\": [\"a\", \"b\"]}}, \"heap_types\": {\"%x\": {\"name\": \"Node\", \"spec\": {\"tid\": \"node\"}}, "
        "\"%x\": {\"name\": \"NodeOne\", \"spec\": {\"tid\": \"node\", \"one\": true}}}, \"variables\": [",
        NODE_TYPE, NODE_ONE_TYPE);
    VARIABLE("main", nodes, "nodes", NODES);
    VARIABLE("main", party, "party", PARTY);
    VARIABLE("main", next, "i4", PARTY + 12);
    VARIABLE("main", text, "text", TEXT);
    VARIABLE("main", pointers, "ptrs", POINTERS);
    VARIABLE("main", tags, "tags", TAGS);
    VARIABLE("main", plains, "plains", PLAINS);
    VARIABLE("main", outerItem, "outer_item", OUTER_ITEM);
    VARIABLE("main", outerSeq, "outer_seq", OUTER_SEQ);
    VARIABLE("main", effect, "effect", EFFECT);
    VARIABLE("main", cutScalar, "i4", CUT);
    VARIABLE("main", afterCut, "i2", CUT + 2);
    VARIABLE("main", gapBefore, "i4", GAP);
    VARIABLE("main", gapAfter, "i4", GAP + 5);
    VARIABLE("main", preSounds, "i2", SOUNDS - 2);
    VARIABLE("main", preMainEnd, "i2", MAIN_END - 2);
    VARIABLE("main", constant, "i4", 0x80020000);
    VARIABLE("main", pSoundEffectsInstances, "psounds", 0x80040280);
    VARIABLE("main", battleVar2, "pwords", 0x80040290);
    VARIABLE("field", fieldValue, "i4", SHARED);
    VARIABLE("battle", battleValue, "i4", SHARED);
    VARIABLE("battle", battleBssUnion, "party", 0);
    VARIABLE("battle", battleInside, "i4", BATTLE_BSS + 4);
    VARIABLE("menu", menuValue, "i4", MENU);
    VARIABLE("menu_shop", shopValue, "i4", 0x801D8000);
    add("], \"functions\": [{\"name\": \"callback\", \"side\": \"game\", \"addr\": %llu, \"retail\": %u}],",
        (unsigned long long)(uintptr_t)&callback, CALLBACK);
    add("\"regions\": {\"pcScratchpad\": [%llu, %llu]}}", (unsigned long long)(uintptr_t)pcScratchpad,
        (unsigned long long)(uintptr_t)pcScratchpad + 4096);
    return stateSchemaParse(json, jsonSize, why, size);
}

/* a state of one chunk: memory.c's list of loads */
static uint32_t saved[16];
static int loading;
int xgStateLoading(const XgState* s) { (void)s; return loading; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    if (strcmp(tag, "loadedModules") != 0) return;
    EXPECT(n == sizeof saved);
    memcpy(loading ? p : (void*)saved, loading ? (const void*)saved : p, n);
}

/* ---- the checks */

static uint32_t valueAt(uint32_t address, uint32_t n) {
    uint32_t v = 0;
    EXPECTF(retailMemRead(address, (uint8_t*)&v, n) == n, "%u bytes at %08x", n, address);
    return v;
}

static void layouts(void) {
    nodes[1] = (Node){.m0_next = &nodes[0], .m4_value = -5, .pcOnly = 77, .m8_small = -2, .mE_end = 0xBEEF,
                      .m10_kind = 9, .m10_x4 = 0xABC, .m10_x10 = 0x1234, .m14_either.word = 0x89ABCDEF};
    for (int i = 0; i < 5; i++) nodes[1].mA_list[i] = (uint16_t)(0x1111 * (i + 1));
    EXPECT(valueAt(NODES + 0x18, 4) == NODES);
    EXPECT(valueAt(NODES + 0x1C, 4) == (uint32_t)-5);
    EXPECT(valueAt(NODES + 0x20, 4) == 0x111100FEu); /* the byte, its padding, the list's first */
    EXPECT(valueAt(NODES + 0x24, 4) == 0xBEEF2222u); /* the list's second and last on the PS1, the field behind it */
    EXPECT(valueAt(NODES + 0x28, 4) == 0x1234ABC9u);
    EXPECT(valueAt(NODES + 0x29, 1) == 0xAB && valueAt(NODES + 0x2A, 2) == 0x1234);
    EXPECT(valueAt(NODES + 0x2C, 4) == 0x89ABCDEFu && valueAt(NODES + 0x2E, 1) == 0xAB);
    EXPECT(valueAt(NODES + 0x1A, 4) == 0xFFFB8004u); /* half of a pointer, then half of the next field */
    plains[1] = (Plain){7, 0x01020304};
    EXPECT(valueAt(PLAINS + 8, 1) == 7 && valueAt(PLAINS + 12, 4) == 0x01020304);
    /* the same with and without the segment bits, and each read again */
    EXPECT(valueAt((NODES + 0x1C) & 0x1FFFFFFF, 4) == (uint32_t)-5 && valueAt((NODES + 0x1C) | 0xA0000000, 4) == (uint32_t)-5);
    nodes[1].m4_value = 6;
    EXPECT(valueAt(NODES + 0x1C, 4) == 6);

    char name[100];
    EXPECT(retailMemName(NODES + 0x24, name, sizeof name) && strcmp(name, "main:nodes[1].mA_list[1]") == 0);
    EXPECT(retailMemName(NODES + 0x2C, name, sizeof name) && strcmp(name, "main:nodes[1].m14_either.word") == 0);
    EXPECT(!retailMemName(0x80040008, name, sizeof name));

    /* Inner structs with outer-relative mXX tags (battleBssUnion.m5518_items[].mA, SeqFile.u14). */
    outerItem.m0_id = 0x42;
    outerItem.mA.item.mA_flags = 0x1234;
    outerItem.mA.item.mC_status = 0x5678;
    outerItem.mE_kind = 0x99;
    EXPECT(valueAt(OUTER_ITEM + 0xA, 2) == 0x1234 && valueAt(OUTER_ITEM + 0xC, 2) == 0x5678);
    EXPECT(valueAt(OUTER_ITEM + 0xE, 2) == 0x99);
    EXPECT(retailMemName(OUTER_ITEM + 0xC, name, sizeof name) && strcmp(name, "main:outerItem.mA.item.mC_status") == 0);
    outerSeq.m0_id = 1;
    outerSeq.u14.s.m14_a = 0xAB;
    outerSeq.u14.s.m15_b = 0xCD;
    outerSeq.m16_tail = 0xEF01;
    EXPECT(valueAt(OUTER_SEQ + 0x14, 1) == 0xAB && valueAt(OUTER_SEQ + 0x15, 1) == 0xCD &&
           valueAt(OUTER_SEQ + 0x16, 2) == 0xEF01);
    EXPECT(retailMemName(OUTER_SEQ + 0x15, name, sizeof name) && strcmp(name, "main:outerSeq.u14.s.m15_b") == 0);

    /* Discriminated union: selector chooses active arm, and cached watches follow selector changes. */
    effect.m0_type = 0;
    effect.m4_view.a.m4_ptr = &nodes[0];
    effect.m4_view.a.m8_val = 0x12345678;
    EXPECT(valueAt(EFFECT + 4, 4) == NODES && valueAt(EFFECT + 8, 4) == 0x12345678);
    EXPECT(retailMemName(EFFECT + 4, name, sizeof name) && strcmp(name, "main:effect.m4_view.a.m4_ptr") == 0);
    effect.m0_type = 1;
    effect.m4_view.b.m4_x = 0x1122;
    effect.m4_view.b.m6_y = 0x3344;
    effect.m4_view.b.m8_z = 0x55667788;
    EXPECT(valueAt(EFFECT + 4, 4) == 0x33441122u && valueAt(EFFECT + 8, 4) == 0x55667788u);
    EXPECT(retailMemName(EFFECT + 4, name, sizeof name) && strcmp(name, "main:effect.m4_view.b.m4_x") == 0);
    effect.m0_type = 99; /* out-of-range selector: reads 0, stays dynamic */
    EXPECT(valueAt(EFFECT + 4, 4) == 0);
    effect.m0_type = 0;
    effect.m4_view.a.m4_ptr = &nodes[1];
    EXPECT(valueAt(EFFECT + 4, 4) == NODES + 0x18);
}

static void servedAddresses(void) {
    party[2] = 3;
    uint8_t out[16];
    uint32_t v[4];
    EXPECT(retailMemRead(PARTY, out, 16) == 16); /* across two variables */
    memcpy(v, out, sizeof v);
    EXPECT(v[2] == 3 && v[3] == 0x55667788);
    EXPECT(valueAt(PARTY + 14, 4) == 0x5566); /* past the last: still all the bytes */
    /* Multi-byte scalar truncated by the next variable's start (v->hi). */
    EXPECT(valueAt(CUT, 4) == 0xAABB3344u);
    /* Multi-chunk read spanning a 1-byte unserved gap still reads live bytes after the gap. */
    EXPECT(!retailMemServes(GAP + 4) && retailMemRead(GAP + 4, out, 4) == 0);
    EXPECT(retailMemRead(GAP, out, 12) == 12);
    uint32_t g0 = 0, g1 = 0;
    memcpy(&g0, out, 4);
    memcpy(&g1, out + 5, 4);
    EXPECT(g0 == 0x11223344u && out[4] == 0 && g1 == 0x55667788u);
    EXPECT(!retailMemServes(GAP + 4) && retailMemRead(GAP + 4, out, 4) == 0); /* still refused at byte 0 */
    text[0x7F] = 1;
    EXPECT(valueAt(TEXT + 0x7F, 1) == 1 && valueAt(TEXT + 0x80, 4) == 0); /* up to the next variable */
    EXPECT(valueAt(0, 4) == 0);
    pcScratchpad[0x3FC] = 0x5A;
    EXPECT(valueAt(PSX_SCRATCH_BASE + 0x3FC, 4) == 0x5A);
    static const uint32_t refused[] = {4,          0x80000100, 0x80012340, 0x80020000 /* a constant */, 0x80040000,
                                       MAIN_END - 4, 0x801FC000, 0x801FFFF0, 0x80200000, PSX_SCRATCH_BASE + 0x400, 0x1F801070};
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        EXPECTF(!retailMemServes(refused[i]) && retailMemRead(refused[i], out, 1) == 0, "%08x", refused[i]);
    }
    EXPECT(retailMemServes(MAIN_END) && retailMemServes(SHARED - 4)); /* [mainEnd, OVERLAYS_END) served for heap */
}

static void overlays(void) {
    EXPECT(retailMemServes(SHARED) && retailMemServes(MENU) && valueAt(SHARED, 4) == 0);
    portResetGameMode(1);
    EXPECT(valueAt(SHARED, 4) == 111 && valueAt(MENU, 4) == 0);
    char name[100];
    EXPECT(retailMemName(SHARED, name, sizeof name) && strcmp(name, "field:fieldValue") == 0);
    EXPECT(retailMemName(MENU, name, sizeof name) && strcmp(name, "menu:menuValue") == 0); /* once it is loaded */
    fieldValue = 112;
    EXPECT(valueAt(SHARED, 4) == 112);
    portResetModule("menu");
    EXPECT(valueAt(MENU, 4) == 333 && valueAt(SHARED, 4) == 112);
    portResetModule("menu_shop"); /* its code lies over the menu's variables */
    menuValue = 334;
    EXPECT(valueAt(MENU, 4) == 333 && valueAt(0x801D8000, 4) == 444);
    portResetModule("menu");
    EXPECT(valueAt(MENU, 4) == 334);

    loading = 0;
    memoryStateIo(NULL); /* a state with the field, the shop and the menu */
    portResetGameMode(2);
    EXPECT(valueAt(SHARED, 4) == 222 && valueAt(MENU, 4) == 334); /* the menu's bytes stay */
    EXPECT(valueAt(BATTLE_BSS, 4) == 0xCAFE && valueAt(BATTLE_BSS + 4, 4) == 555 && valueAt(BATTLE_BSS + 8, 4) == 0xBEEF);
    EXPECT(retailMemName(BATTLE_BSS + 8, name, sizeof name) && strcmp(name, "battle:battleBssUnion[2]") == 0);
    portResetGameMode(5);
    battleValue = 223;
    EXPECT(valueAt(SHARED, 4) == 222 && valueAt(PARTY + 8, 4) == 3);
    retailMemForget();
    EXPECT(valueAt(SHARED, 4) == 0);

    loading = 1;
    memoryStateIo(NULL);
    retailMemForget();
    EXPECT(valueAt(SHARED, 4) == 112 && valueAt(MENU, 4) == 334);
    portResetGameMode(1);
    memset(saved, 0, sizeof saved); /* an older state: no list */
    memoryStateIo(NULL);
    retailMemForget();
    EXPECT(valueAt(SHARED, 4) == 112 && valueAt(MENU, 4) == 0);

    /* 4-byte read whose byte 0 is unowned (SHARED - 2) still reads owned bytes 2..3, and retains on unload. */
    EXPECT(valueAt(SHARED - 2, 4) == ((112u & 0xFFFFu) << 16));
    portResetGameMode(5);
    fieldValue = 999;
    EXPECT(valueAt(SHARED - 2, 4) == ((112u & 0xFFFFu) << 16));
    fieldValue = 112;

    /* Soft reset clears gameModeNow and loadedModules before retailMemForget. */
    portResetGameMode(1);
    portResetModule("menu");
    uint32_t modChanges = portModuleChanges();
    memorySoftReset();
    retailMemForget();
    EXPECT(portGameMode() == -1 && portModuleLoaded(0) == -1 && portModuleChanges() != modChanges);
    EXPECT(valueAt(SHARED, 4) == 0 && valueAt(MENU, 4) == 0);
}

static void translatedPointers(void) {
    pointers[0] = NULL;
    pointers[1] = &nodes[1].mE_end;
    pointers[2] = (void*)&callback;
    pointers[3] = pcScratchpad + 0x20;
    pointers[4] = &unknown;          /* nothing the schema knows */
    pointers[5] = &nodes[1].pcOnly;  /* the PS1 has no such field */
    pointers[6] = &battleBssUnion;
    pointers[7] = &nodes[1].mA_list[1]; /* inside PS1 room (4 B) */
    pointers[8] = &nodes[1].mA_list[3]; /* past PS1 room (4 B): refused */
    pointers[9] = &text[0x7F];          /* inside truncated v->hi */
    pointers[10] = &text[0x90];         /* past truncated v->hi: refused */
    effect.m0_type = 1;
    pointers[11] = &effect.m4_view.b.m8_z;
    static const uint32_t want[12] = {0, NODES + 0x26, CALLBACK, PSX_SCRATCH_BASE + 0x20, RETAIL_UNKNOWN_POINTER,
                                      RETAIL_UNKNOWN_POINTER, BATTLE_BSS, NODES + 0x24, RETAIL_UNKNOWN_POINTER,
                                      TEXT + 0x7F, RETAIL_UNKNOWN_POINTER, EFFECT + 8};
    for (uint32_t i = 0; i < 12; i++) {
        EXPECTF(valueAt(POINTERS + 4 * i, 4) == want[i], "pointer %u", i);
    }
    for (uint32_t i = 0; i < 4; i++) EXPECT(valueAt(POINTERS + 16 + i, 1) != 0);
    tags[0] = 0x00FFFFFFFFFFFFFFull | 3ull << 56; /* the end of a table */
    tags[1] = (uint64_t)(uintptr_t)&nodes[1] | 9ull << 56;
    EXPECT(valueAt(TAGS, 4) == 0x03FFFFFF && valueAt(TAGS + 4, 4) == (((NODES + 0x18) & 0xFFFFFF) | 9u << 24));
}

/* Main's two places without a variable: the drawing environment's packet, and the sound effects' tracks past the
 * one their type declares. */
static void otherPlaces(void) {
    drawEnvCode[8] = 0x00E00140;
    EXPECT(valueAt(DRAW_ENV_CODE + 33, 1) == 1 && valueAt(DRAW_ENV_CODE + 32, 4) == 0x00E00140);
    EXPECT(!retailMemServes(DRAW_ENV_CODE + 60) && !retailMemServes(DRAW_ENV_CODE - 4));
    const uint32_t last = SOUNDS + 0x10 + 15 * 8 + 4;
    EXPECT(retailMemServes(last) && valueAt(last, 1) == 0); /* before there are any */
    /* Read straddling SOUNDS before pSoundEffectsInstances is set, then verify it updates once set. */
    EXPECT(valueAt(SOUNDS - 2, 4) == 0x1234u);
    pSoundEffectsInstances = &sounds.first;
    sounds.first.m0_next = &nodes[0]; /* NODES = 0x80040010, low 16 bits = 0x0010 */
    sounds.first.m4[1] = 77;
    (&sounds.first.m10_tracks[0])[0].m4_count = 5;
    sounds.more[14].m4_count = 255;
    EXPECT(valueAt(SOUNDS - 2, 4) == 0x00101234u);
    EXPECT(valueAt(last, 1) == 255 && valueAt(SOUNDS + 0x14, 4) == 5 && valueAt(SOUNDS + 8, 4) == 77);
    EXPECT(valueAt(0x80040280, 4) == SOUNDS);
    /* Interior pointers within pSoundEffectsInstances (head and 16 tracks). */
    pointers[0] = &sounds.first.m4[1];
    pointers[1] = &sounds.more[14].m4_count;
    EXPECT(valueAt(POINTERS, 4) == SOUNDS + 8 && valueAt(POINTERS + 4, 4) == last);
    char name[100];
    EXPECT(retailMemName(last, name, sizeof name) &&
           strcmp(name, "main:pSoundEffectsInstances.m10_tracks[15].m4_count") == 0);
}

/* The heap: blocks by type and by their bytes, one that ends, a block over an overlay's variables, and one that
 * only keeps the overlay's place. */
static void heap(void) {
    char name[100];
    void *typed = &blocks[0].nodes, *plain = &blocks[1].words, *longer = &blocks[2].bytes;
    void *extraA = &blocks[3].nodes, *extraB = &blocks[4].words, *extraC = &blocks[5].bytes;
    portResetGameMode(1);
    EXPECT(retailMemServes(HEAP) && retailMemServes(0x801FBFFF) && valueAt(HEAP + 8, 4) == 0);
    /* Read straddling MAIN_END before allocating below field.end, then verify live heap block below field.end. */
    EXPECT(valueAt(MAIN_END - 2, 4) == 0x5678u);
    pcHeapStartRetail(MAIN_END);
    pcHeapOwner(10);
    pcHeapAllocated(extraA, sizeof(Node), 0x18, 0);
    blocks[3].header.mC_pcType = NODE_TYPE;
    blocks[3].nodes[0].m4_value = 7777;
    EXPECT(valueAt(MAIN_END + 8 + 4, 4) == 7777);
    EXPECT(retailMemName(MAIN_END + 8 + 4, name, sizeof name) && strcmp(name, "heap:Node.m4_value") == 0);
    /* Straddling MAIN_END with a plain block right at MAIN_END (via start = MAIN_END - 8 -> data at MAIN_END). */
    pcHeapStartRetail(MAIN_END - 8);
    pcHeapAllocated(extraB, 16, 16, 0);
    blocks[4].words[0] = 0xCAFEBABEu;
    EXPECT(valueAt(MAIN_END - 2, 4) == 0xBABE5678u);

    pcHeapStartRetail(HEAP);
    pcHeapOwner(10);
    pcHeapAllocated(typed, sizeof blocks[0].nodes, 0x30, 0);
    blocks[0].header.mC_pcType = NODE_TYPE;
    pcHeapAllocated(plain, 16, 16, 0);
    blocks[0].nodes[0].m8_small = 0x55;
    blocks[0].nodes[0].mA_list[0] = 0x2233;
    blocks[0].nodes[1].m4_value = 1234;
    blocks[0].nodes[1].m0_next = &blocks[0].nodes[1];
    blocks[1].words[2] = 4321;
    battleVar2 = plain;
    const uint32_t first = HEAP + 8, second = first + 0x30 + 8;
    EXPECT(valueAt(first + 0x1C, 4) == 1234 && valueAt(second + 8, 4) == 4321);
    EXPECT(valueAt(first + 0x18, 4) == first + 0x18 && valueAt(0x80040290, 4) == second);
    EXPECT(retailMemName(first + 0x1C, name, sizeof name) && strcmp(name, "heap:Node[1].m4_value") == 0);
    EXPECT(retailMemName(second + 8, name, sizeof name) && strcmp(name, "heap:battleVar2[2]") == 0);
    /* Interior pointer into untyped nativeSize == retailSize block, and into typed block. */
    pointers[0] = &blocks[1].words[2];
    pointers[1] = &blocks[0].nodes[1].m4_value;
    EXPECT(valueAt(POINTERS, 4) == second + 8 && valueAt(POINTERS + 4, 4) == first + 0x1C);
    /* 4-byte read starting at padding byte (+9) inside live typed heap block reads live bytes right after it. */
    EXPECT(valueAt(first + 9, 4) == 0x00002233u << 8);
    EXPECT(valueAt(first + 9, 1) == 0);

    pcHeapFreed(plain); /* the bytes stay, whatever the memory holds here now */
    blocks[1].words[2] = 1;
    EXPECT(valueAt(second + 8, 4) == 4321 && valueAt(0x80040290, 4) == RETAIL_UNKNOWN_POINTER);
    /* A photo puts back the same moment before drawing and on exit.
     * The next achievement check must still see the last value read. */
    inPhoto = 1;
    retailMemForget();
    retailMemForget();
    inPhoto = 0;
    EXPECT(valueAt(second + 8, 4) == 4321 && valueAt(first + 0x1C, 4) == 1234);
    /* retailMemForget with pcHeapChanges() unchanged clears retained heap value while live blocks stay readable. */
    retailMemForget();
    EXPECT(valueAt(second + 8, 4) == 0 && valueAt(first + 0x1C, 4) == 1234);
    /* Prime retained non-zero byte at first + 9, then replace with live typed Node: padding (+9) reads 0, not retained. */
    pcHeapStartRetail(HEAP);
    pcHeapAllocated(longer, 32, 32, 0);
    blocks[2].bytes[9] = 0x77;
    EXPECT(valueAt(first + 9, 1) == 0x77);
    pcHeapFreed(longer);
    blocks[2].bytes[9] = 0;
    EXPECT(valueAt(first + 9, 1) == 0x77);
    pcHeapAllocated(typed, sizeof blocks[0].nodes, 0x30, 0);
    blocks[0].header.mC_pcType = NODE_TYPE;
    EXPECT(valueAt(first + 9, 1) == 0);
    /* Restore plain block for wider-untyped retention check. */
    pcHeapAllocated(plain, 16, 16, 0);
    blocks[1].words[2] = 4321;
    EXPECT(valueAt(second + 8, 4) == 4321);
    pcHeapFreed(plain);
    blocks[1].words[2] = 1;
    EXPECT(valueAt(second + 8, 4) == 4321);
    pcHeapAllocated(plain, 32, 16, 0); /* longer here, and no type says how */
    EXPECT(valueAt(second + 8, 4) == 4321 && valueAt(0x80040290, 4) == second);
    pointers[0] = &blocks[1].words[2]; /* interior pointer into wider untyped block: unknown */
    EXPECT(valueAt(POINTERS, 4) == RETAIL_UNKNOWN_POINTER);

    /* Both bounds of blockType()'s 8-byte PS1 size tolerance, and a single-object block with trailing bytes. */
    pcHeapStartRetail(HEAP);
    pcHeapAllocated(extraA, sizeof(Node), 16, 0); /* all=24, retailSize=16 -> all < retailSize + 8 fails */
    blocks[3].header.mC_pcType = NODE_TYPE;
    blocks[3].nodes[0].m4_value = 9999;
    uint32_t aSmall = pcHeapAddress(extraA);
    retailMemForget();
    EXPECT(valueAt(aSmall + 4, 4) == 0);
    EXPECT(!retailMemName(aSmall + 4, name, sizeof name));
    pcHeapAllocated(longer, sizeof(Node), sizeof(Node), 0); /* all=24, retailSize=sizeof(Node)>=32 -> raw bytes */
    blocks[2].header.mC_pcType = NODE_TYPE;
    blocks[2].bytes[sizeof(Node) - 1] = 7;
    uint32_t aBig = pcHeapAddress(longer);
    EXPECT(valueAt(aBig + (uint32_t)sizeof(Node) - 1, 1) == 7);
    EXPECT(retailMemName(aBig + 4, name, sizeof name) && strncmp(name, "heap:Node", 9) != 0);
    /* Single-object type ("one": true) accepts trailing bytes (all=24, retailSize=0x28) and types only the Node. */
    pcHeapAllocated(extraC, sizeof(Node) + 16, 0x28, 0);
    blocks[5].header.mC_pcType = NODE_ONE_TYPE;
    blocks[5].nodes[0].m4_value = 5432;
    blocks[5].bytes[sizeof(Node)] = 0x99;
    uint32_t aOne = pcHeapAddress(extraC);
    EXPECT(valueAt(aOne + 4, 4) == 5432 && valueAt(aOne + 0x18, 1) == 0);
    EXPECT(retailMemName(aOne + 4, name, sizeof name) && strcmp(name, "heap:NodeOne.m4_value") == 0);

    /* Mixed top-down (mode 1) and bottom-up (mode 0) blocks require sorting by address. */
    pcHeapStartRetail(HEAP);
    pcHeapAllocated(extraA, 16, 16, 1); /* high address first */
    pcHeapAllocated(extraB, 16, 16, 0); /* low address second */
    pcHeapAllocated(extraC, 16, 16, 1); /* mid-high address third */
    blocks[3].words[0] = 0xAA01;
    blocks[4].words[0] = 0xBB02;
    blocks[5].words[0] = 0xCC03;
    EXPECT(valueAt(pcHeapAddress(extraA), 4) == 0xAA01u);
    EXPECT(valueAt(pcHeapAddress(extraB), 4) == 0xBB02u);
    EXPECT(valueAt(pcHeapAddress(extraC), 4) == 0xCC03u);

    portResetModule("menu");
    EXPECT(valueAt(MENU, 4) == 334);
    pcHeapStartRetail(MENU - 0x100 - 8);
    pcHeapAllocated(longer, 4, 0x1000, 0);
    menuValue = 335;
    EXPECT(valueAt(MENU, 4) == 335);
    pcHeapStartRetail(MENU - 0x10 - 8);
    pcHeapAllocated(longer, 128, 128, 0);
    menuValue = 336;
    blocks[2].bytes[0x10] = 9;
    EXPECT(valueAt(MENU, 4) == 9);
    pcHeapInvalidate();
    retailMemForget();
    EXPECT(valueAt(MENU, 4) == 336);
}

static void watchRehash(void) {
    /* Trigger Watch table rehash past 768 entries (initial cap 1024, 75% load). */
    for (uint32_t i = 0; i < 900; i++) {
        EXPECT(valueAt(HEAP + 0x2000 + i, 1) == 0);
    }
    EXPECT(valueAt(NODES + 0x1C, 4) == 6 && valueAt(PARTY + 8, 4) == 3 && valueAt(MENU, 4) == 336);
}

static void setEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value != NULL ? value : "");
#else
    if (value != NULL) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

static void image(void) {
    static uint8_t ram[RETAIL_RAM_SIZE], answered[RETAIL_RAM_SIZE];
    portResetGameMode(1);
    portResetModule("menu");
    pcHeapStartRetail(HEAP);
    pcHeapAllocated(&blocks[0].nodes, sizeof blocks[0].nodes, 0x2E, 0); /* layout is 0x30: must stop at retailSize */
    pcHeapAllocated(&blocks[2].bytes, 4, 0x1000, 1); /* keepsPlace reservation block */
    blocks[0].header.mC_pcType = NODE_TYPE;
    retailMemImage(ram, answered);
    EXPECT(memcmp(ram + (HEAP + 8 + 0x1C - 0x80000000), &blocks[0].nodes[1].m4_value, 4) == 0);
    EXPECT(answered[HEAP + 8 + 0x1C - 0x80000000] == 1 + portModuleCount && answered[HEAP - 0x80000000] == 0);
    EXPECT(answered[HEAP + 8 + 0x2D - 0x80000000] == 1 + portModuleCount &&
           answered[HEAP + 8 + 0x2E - 0x80000000] == 0);
    EXPECT(memcmp(ram + (NODES + 0x1C - 0x80000000), &nodes[1].m4_value, 4) == 0);
    EXPECT(answered[NODES + 0x1C - 0x80000000] == 1 && answered[NODES + 0x21 - 0x80000000] == 0);
    EXPECT(memcmp(ram + (SHARED - 0x80000000), &fieldValue, 4) == 0 && answered[SHARED - 0x80000000] == 3);
    EXPECT(answered[MENU - 0x80000000] == 4 && answered[0x801D8000 - 0x80000000] == 0);
    EXPECT(answered[POINTERS + 4 - 0x80000000] == 1 && answered[POINTERS + 16 - 0x80000000] == 0);

    /* dumpImage() must omit keepsPlace reservation blocks from the .mask trailer. */
    const char* tmp = getenv("TMPDIR");
    if (tmp == NULL || tmp[0] == '\0') tmp = getenv("TEMP");
    if (tmp == NULL || tmp[0] == '\0') tmp = ".";
    char binPath[512], maskPath[520], spec[540];
    snprintf(binPath, sizeof binPath, "%s/retailmemtest_dump.bin", tmp);
    snprintf(maskPath, sizeof maskPath, "%s.mask", binPath);
    snprintf(spec, sizeof spec, "1:%s", binPath);
    setEnv("XG_RETAIL_DUMP", spec);
    retailMemVBlank(1);
    setEnv("XG_RETAIL_DUMP", NULL);
    FILE* mf = fopen(maskPath, "rb");
    EXPECT(mf != NULL);
    if (mf != NULL) {
        fseek(mf, RETAIL_RAM_SIZE, SEEK_SET);
        char tail[1024];
        size_t got = fread(tail, 1, sizeof tail - 1, mf);
        tail[got] = '\0';
        fclose(mf);
        char liveLine[64], resLine[64];
        snprintf(liveLine, sizeof liveLine, "block %08x ", pcHeapAddress(&blocks[0].nodes));
        snprintf(resLine, sizeof resLine, "block %08x ", pcHeapAddress(&blocks[2].bytes));
        EXPECT(strstr(tail, liveLine) != NULL);
        EXPECT(strstr(tail, resLine) == NULL);
    }
    remove(binPath);
    remove(maskPath);
}

int main(void) {
    char why[300] = "";
    uint8_t out[4];
    EXPECT(!retailMemServes(PARTY) && retailMemRead(PARTY, out, 4) == 0); /* before it is ready: nothing */
    portModulesInit();
    if (!retailMemReady(why, sizeof why)) {
        printf("retailmemtest: %s\n", why);
        return 1;
    }
    layouts();
    servedAddresses();
    overlays();
    translatedPointers();
    otherPlaces();
    heap();
    watchRehash();
    image();
    printf("retailmemtest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
