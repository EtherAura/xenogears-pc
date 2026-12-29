#ifndef PORT_SYSTEM_TEST_STATEPROGRAM_H
#define PORT_SYSTEM_TEST_STATEPROGRAM_H

/*
 * A small program and a state of it, for the tests of what a state from elsewhere may do to one: the guard over a
 * conversion's result (stateguardtest.c) and the hostile states and schemas (statefuzz.c). Where its memory is, what
 * its schema says is there, and its state with nothing wrong in it, a body of chunks as savestate.c writes one.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../stateschema.h"

/* ---- where its memory is, and what is there -------------------------------------------------------- */

enum {
    DATA = 0x1000,
    CONSTANT = 0x2000,  /* the game's constants */
    PORTDATA = 0x2800,  /* the port's own data: read-only by the schema's "ro", which has every file-backed byte */
    SOUND = 0x3000,     /* pcSoundArena */
    THING = 0x5000,     /* a platform variable a part saves */
    SECRET = 0x5010,    /* one that no part of the state saves */
    HOLDER = 0x5030,
    WIDE = 0x6000,
    HEAP = 0x10000,
    STACK = 0x20000,
    PAD = 0x30000,
    GAMEFN = 0x400000,
    PORTFN = 0x500000,
    DATA_SIZE = 0x100,
    CONSTANT_SIZE = 0x100,
    SOUND_SIZE = 0x100,
    HEAP_SIZE = 0x200,
    PAD_SIZE = 0x400,
};

/* main.data's variables, by their offsets */
enum {
    COUNTER = 0,
    SAFEPOINT = 4,
    PTR = 8,
    FN = 16,
    ANY = 24,
    NUMBER = 32,
    LINK = 40,
    BOTH = 48,
    TEXT = 56,
    FIRST = 64,
    ARG = 72,
    MIXED = 80,   /* a link or a pointer */
    CHOSEN = 88,  /* which (s32), then at 8 what it says: a number, a function, a pointer */
    FLAGS = 104,  /* bitfields */
    SPEED = 112,  /* a float */
    WORK = 120,   /* a register's scratch, never a state's */
    RANGES = 128, /* pcStateRanges: count, overflow, then four times at, type, count */
    LAST = 200,   /* a link */
};

/* The heap's block types; RANGED is a block of bytes with a recorded range in it (progRange). */
enum { PAIR = 0x11, WORDS = 0x12, TAGS = 0x13, PRIMS = 0x14, LISTED = 0x15, SAMPLES = 0x16, LONG = 0x17,
       PLAIN = 0x18, RANGED = 0 };

static const char progSchemaText[] =
    "{\"version\": \"us\", \"exe\": \"\", \"types\": {"
    " \"s32\": {\"k\": \"int\", \"size\": 4, \"signed\": true, \"name\": \"s32\"},"
    " \"s64\": {\"k\": \"int\", \"size\": 8, \"signed\": true, \"name\": \"s64\"},"
    " \"char\": {\"k\": \"int\", \"size\": 1, \"signed\": true, \"name\": \"char\"},"
    " \"addr\": {\"k\": \"int\", \"size\": 8, \"name\": \"uptr\"},"
    " \"OTag\": {\"k\": \"int\", \"size\": 8, \"name\": \"OTag\"},"
    " \"ps32\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false, \"to\": \"s32\"},"
    " \"pchar\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false, \"to\": \"char\"},"
    " \"pvoid\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false},"
    " \"arenas\": {\"k\": \"arr\", \"of\": \"bytes\", \"n\": 3, \"size\": 768},"
    " \"wide\": {\"k\": \"struct\", \"size\": 784, \"name\": \"Wide\", \"owner\": \"port\", \"fields\": ["
    "   {\"name\": \"arenaMem\", \"off\": 16, \"type\": \"arenas\", \"retail\": null}]},"
    " \"cmd\": {\"k\": \"arr\", \"of\": \"pvoid\", \"n\": 16, \"size\": 128},"
    " \"gpu\": {\"k\": \"struct\", \"size\": 128, \"name\": \"Gpu\", \"owner\": \"port\", \"fields\": ["
    "   {\"name\": \"cmdAddr\", \"off\": 0, \"type\": \"cmd\", \"retail\": null}]},"
    " \"pfn\": {\"k\": \"ptr\", \"size\": 8, \"fn\": true},"
    " \"arg\": {\"k\": \"struct\", \"size\": 0, \"name\": \"HwEventArg\", \"owner\": \"port\", \"fields\": []},"
    " \"parg\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false, \"to\": \"arg\"},"
    " \"both\": {\"k\": \"union\", \"size\": 8, \"name\": \"Both\", \"owner\": \"game\", \"fields\": ["
    "   {\"name\": \"number\", \"off\": 0, \"type\": \"s64\", \"retail\": null},"
    "   {\"name\": \"call\", \"off\": 0, \"type\": \"pfn\", \"retail\": null},"
    "   {\"name\": \"data\", \"off\": 0, \"type\": \"ps32\", \"retail\": null}]},"
    " \"pair\": {\"k\": \"struct\", \"size\": 16, \"name\": \"Pair\", \"owner\": \"game\", \"fields\": ["
    "   {\"name\": \"a\", \"off\": 0, \"type\": \"s32\", \"retail\": null},"
    "   {\"name\": \"p\", \"off\": 8, \"type\": \"ps32\", \"retail\": null}]},"
    " \"ppair\": {\"k\": \"ptr\", \"size\": 8, \"fn\": false, \"to\": \"pair\"},"
    " \"four\": {\"k\": \"arr\", \"of\": \"ps32\", \"n\": 4, \"size\": 32},"
    " \"listed\": {\"k\": \"struct\", \"size\": 40, \"name\": \"Listed\", \"owner\": \"port\", \"fields\": ["
    "   {\"name\": \"count\", \"off\": 0, \"type\": \"s32\", \"retail\": null},"
    "   {\"name\": \"items\", \"off\": 8, \"type\": \"four\", \"retail\": null}]},"
    " \"float\": {\"k\": \"float\", \"size\": 4, \"name\": \"f32\"},"
    " \"work\": {\"k\": \"scratch\", \"size\": 8, \"name\": \"scratch64\"},"
    " \"mixed\": {\"k\": \"union\", \"size\": 8, \"name\": \"Mixed\", \"owner\": \"game\", \"fields\": ["
    "   {\"name\": \"tag\", \"off\": 0, \"type\": \"OTag\", \"retail\": null},"
    "   {\"name\": \"data\", \"off\": 0, \"type\": \"ps32\", \"retail\": null}]},"
    " \"chosen\": {\"k\": \"struct\", \"size\": 16, \"name\": \"Chosen\", \"owner\": \"port\", \"fields\": ["
    "   {\"name\": \"which\", \"off\": 0, \"type\": \"s32\", \"retail\": null},"
    "   {\"name\": \"what\", \"off\": 8, \"type\": \"both\", \"retail\": null}]},"
    " \"flags\": {\"k\": \"struct\", \"size\": 8, \"name\": \"Flags\", \"owner\": \"port\", \"fields\": ["
    "   {\"name\": \"low\", \"off\": 0, \"type\": \"s32\", \"bits\": 5, \"bit\": 0, \"retail\": null},"
    "   {\"name\": \"mid\", \"off\": 0, \"type\": \"s32\", \"bits\": 20, \"bit\": 5, \"retail\": null},"
    "   {\"name\": \"over\", \"off\": 3, \"type\": \"s32\", \"bits\": 15, \"bit\": 25, \"retail\": null},"
    "   {\"name\": \"high\", \"off\": 5, \"type\": \"s32\", \"bits\": 24, \"bit\": 40, \"retail\": null}]},"
    " \"range\": {\"k\": \"struct\", \"size\": 16, \"name\": \"StateRange\", \"owner\": \"port\", \"fields\": ["
    "   {\"name\": \"at\", \"off\": 0, \"type\": \"addr\", \"retail\": null},"
    "   {\"name\": \"type\", \"off\": 8, \"type\": \"s32\", \"retail\": null},"
    "   {\"name\": \"count\", \"off\": 12, \"type\": \"s32\", \"retail\": null}]},"
    " \"ranges\": {\"k\": \"arr\", \"of\": \"range\", \"n\": 4, \"size\": 64},"
    " \"recorded\": {\"k\": \"struct\", \"size\": 72, \"name\": \"StateRanges\", \"owner\": \"port\", \"fields\": ["
    "   {\"name\": \"count\", \"off\": 0, \"type\": \"s32\", \"retail\": null},"
    "   {\"name\": \"overflow\", \"off\": 4, \"type\": \"s32\", \"retail\": null},"
    "   {\"name\": \"ranges\", \"off\": 8, \"type\": \"ranges\", \"retail\": null}]},"
    " \"numbers\": {\"k\": \"arr\", \"of\": \"s32\", \"n\": 4, \"size\": 16},"
    " \"samples\": {\"k\": \"struct\", \"size\": 20, \"name\": \"Samples\", \"owner\": \"port\", \"fields\": ["
    "   {\"name\": \"count\", \"off\": 0, \"type\": \"s32\", \"retail\": null},"
    "   {\"name\": \"items\", \"off\": 4, \"type\": \"numbers\", \"retail\": null}]},"
    " \"long\": {\"k\": \"struct\", \"size\": 48, \"name\": \"Long\", \"owner\": \"port\", \"fields\": ["
    "   {\"name\": \"a\", \"off\": 0, \"type\": \"s32\", \"retail\": null},"
    "   {\"name\": \"p\", \"off\": 8, \"type\": \"ps32\", \"retail\": null},"
    "   {\"name\": \"pairs\", \"off\": 16, \"type\": \"pair\", \"retail\": null},"
    "   {\"name\": \"rest\", \"off\": 32, \"type\": \"pair\", \"retail\": null}]},"
    " \"bytes\": {\"k\": \"arr\", \"of\": \"char\", \"n\": 256, \"size\": 256}},"
    " \"type_names\": {\"Pair\": \"pair\", \"Listed\": \"listed\", \"OTag\": \"OTag\", \"Samples\": \"samples\","
    "                 \"Long\": \"long\"},"
    " \"variables\": ["
    "%s"
    "  {\"name\": \"pcSoundArena\", \"addr\": 12288, \"size\": 256, \"module\": \"main\", \"section\": \"bss\","
    "   \"retail\": null, \"platform\": null, \"tid\": \"bytes\"},"
    "  {\"name\": \"thing\", \"addr\": 20480, \"size\": 4, \"module\": null, \"section\": null, \"retail\": null,"
    "   \"platform\": \"system/hw.c\", \"tid\": \"s32\"},"
    "  {\"name\": \"adjacent\", \"addr\": 20484, \"size\": 4, \"module\": null, \"section\": null, \"retail\": null,"
    "   \"platform\": \"system/hw.c\", \"tid\": \"s32\"},"
    "  {\"name\": \"secret\", \"addr\": 20496, \"size\": 4, \"module\": null, \"section\": null, \"retail\": null,"
    "   \"platform\": \"system/hw.c\", \"tid\": \"s32\"},"
    "  {\"name\": \"wd\", \"addr\": 24576, \"size\": 784, \"module\": null, \"section\": null, \"retail\": null,"
    "   \"platform\": \"gpu/wide.c\", \"tid\": \"wide\"},"
    "  {\"name\": \"gp\", \"addr\": 28672, \"size\": 128, \"module\": null, \"section\": null, \"retail\": null,"
    "   \"platform\": \"gpu/gp0.c\", \"tid\": \"gpu\"},"
    "  {\"name\": \"queue\", \"addr\": 20512, \"size\": 8, \"module\": null, \"section\": null, \"retail\": null,"
    "   \"platform\": \"system/hw.c\", \"tid\": \"ppair\"},"
    "  {\"name\": \"holder\", \"addr\": 20528, \"size\": 16, \"module\": null, \"section\": null, \"retail\": null,"
    "   \"platform\": \"system/hw.c\", \"tid\": \"pair\"}],"
    " \"functions\": [{\"name\": \"gameFn\", \"addr\": 4194304, \"side\": \"game\", \"retail\": 2147614720},"
    "                 {\"name\": \"portFn\", \"addr\": 5242880, \"side\": \"port\", \"retail\": null}],"
    " \"symbols\": [[\"gameFn\", 4194304, 16, \"T\"], [\"portFn\", 5242880, 16, \"T\"],"
    "               [\"table\", 8192, 64, \"r\"], [\"portTable\", 10240, 64, \"r\"]],"
    " \"ro\": [[8192, 8448, 0], [10240, 10496, 256]],"
    "%s"
    " \"sections\": {\"main.data\": [4096, 4352], \"main.bss\": [12288, 12544]},"
    " \"regions\": {\"heapArena\": [65536, 66048], \"gameStack\": [131072, 135168], \"pcScratchpad\": [196608, 197632]},"
    " \"parts\": {\"hw\": \"system/hw.c\", \"wide\": \"gpu/wide.c\", \"gp0\": \"gpu/gp0.c\"},"
    " \"heap_types\": {\"00000011\": {\"name\": \"Pair\", \"spec\": {\"tid\": \"pair\"}},"
    "                \"00000012\": {\"name\": \"uptr\", \"spec\": \"ptrs\"},"
    "                \"00000013\": {\"name\": \"OTag\", \"spec\": \"otags\"},"
    "                \"00000014\": {\"name\": \"PRIMS\", \"spec\": \"prims\"},"
    "                \"00000015\": {\"name\": \"Listed\", \"spec\": {\"tid\": \"listed\"}},"
    "                \"00000016\": {\"name\": \"Samples\", \"spec\": {\"tid\": \"samples\"}},"
    "                \"00000017\": {\"name\": \"Long\", \"spec\": {\"tid\": \"long\"}},"
    "                \"00000018\": {\"name\": \"s32*\", \"spec\": {\"tid\": \"ps32\"}}},"
    " \"counted\": {\"listed\": {\"name\": \"Listed\", \"array\": \"items\", \"count\": \"count\"},"
    "             \"samples\": {\"name\": \"Samples\", \"array\": \"items\", \"count\": \"count\"}},"
    " \"unions\": {\"chosen\": {\"name\": \"Chosen\", \"member\": \"what\", \"selector\": \"which\","
    "                        \"views\": [\"number\", \"call\", \"data\"]}}}";

/* What a state's pointer may name of the program's code and constants (a schema from before the two lists: ""). */
static const char progLists[] = " \"state_functions\": [4194304], \"constants\": [[8192, 8448]],";

/* The schema's text, malloc'd. */
static char* progSchemaJson(const char* lists) {
    static const struct {
        const char* name;
        int off, size;
        const char* type;
    } vars[] = {{"counter", COUNTER, 4, "s32"},      {"safePointId", SAFEPOINT, 4, "s32"}, {"ptr", PTR, 8, "ps32"},
                {"fn", FN, 8, "pfn"},                {"any", ANY, 8, "pvoid"},             {"number", NUMBER, 8, "addr"},
                {"link", LINK, 8, "OTag"},           {"both", BOTH, 8, "both"},            {"text", TEXT, 8, "pchar"},
                {"heapFirstBlockData", FIRST, 8, "pvoid"}, {"arg", ARG, 8, "parg"},        {"mixed", MIXED, 8, "mixed"},
                {"chosen", CHOSEN, 16, "chosen"},    {"flags", FLAGS, 8, "flags"},         {"speed", SPEED, 4, "float"},
                {"work", WORK, 8, "work"},           {"pcStateRanges", RANGES, 72, "recorded"},
                {"last", LAST, 8, "OTag"}};
    char list[4096], *json = malloc(sizeof progSchemaText + sizeof list + sizeof progLists);
    size_t n = 0;
    for (size_t i = 0; i < sizeof vars / sizeof vars[0]; i++) {
        n += (size_t)snprintf(list + n, sizeof list - n,
                              "{\"name\": \"%s\", \"addr\": %d, \"size\": %d, \"module\": \"main\", \"section\": \"data\","
                              " \"retail\": null, \"platform\": null, \"tid\": \"%s\"}, ",
                              vars[i].name, DATA + vars[i].off, vars[i].size, vars[i].type);
    }
    if (json) sprintf(json, progSchemaText, list, lists);
    return json;
}

static StateSchema* progSchema(const char* lists) {
    char err[300], *json = progSchemaJson(lists);
    StateSchema* s = json ? stateSchemaParse(json, strlen(json), err, sizeof err) : NULL;
    if (json && !s) printf("  %s\n", err);
    free(json);
    return s;
}

/* ---- its state ------------------------------------------------------------------------------------ */

typedef struct {
    uint8_t body[4096];
    size_t n;
    uint8_t *data, *sound, *heap, *queue, *holder; /* in body */
} ProgState;

static void progPut(uint8_t* p, uint64_t v, int n) {
    for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint64_t progGet(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

static uint8_t* progChunk(ProgState* st, const char* tag, size_t size) {
    size_t tl = strlen(tag);
    st->body[st->n++] = (uint8_t)tl;
    memcpy(st->body + st->n, tag, tl);
    progPut(st->body + st->n + tl, size, 4);
    st->n += tl + 4;
    uint8_t* data = st->body + st->n;
    memset(data, 0, size);
    st->n += size;
    return data;
}

/* A block's header at the heap's offset `at`, its data `size` bytes, the next one's after it. */
static void progBlock(ProgState* st, int at, int size, int user, uint32_t type) {
    progPut(st->heap + at, (uint64_t)(HEAP + at + 16 + size + 16), 8);
    progPut(st->heap + at + 8, (uint64_t)user << 21, 4);
    progPut(st->heap + at + 12, type, 4);
}

static void progEnd(ProgState* st, int at) {
    progPut(st->heap + at, 0, 8);
    progPut(st->heap + at + 8, 1u << 21, 4);
}

enum { BLOCK = 16, BLOCK2 = BLOCK + 64 + 16 }; /* the two blocks' data, in the heap */

/* The next typed range the program recorded: `count` of `type` at `at`. */
static void progRange(ProgState* st, uint64_t at, uint32_t type, int32_t count) {
    uint8_t* r = st->data + RANGES;
    uint32_t n = (uint32_t)progGet(r) & 3;
    progPut(r, n + 1, 4);
    progPut(r + 8 + 16 * n, at, 8);
    progPut(r + 16 + 16 * n, type, 4);
    progPut(r + 20 + 16 * n, (uint32_t)count, 4);
}

/* The memory as shrinkAllocation leaves it: a file's block cut to 20 bytes, two Pairs made behind the cut, the free rest
 * up to the end. Between the cut and the end each place is 4 bytes past a multiple of 8. `off` and `end` put the
 * Pairs and the end so many bytes further than they belong. */
enum { CUT_PAIRS = BLOCK + 20 + 16, CUT_REST = CUT_PAIRS + 32 + 16, CUT_LAST = CUT_REST + 28 + 16 };

static void progCut(ProgState* st, int off, int end) {
    memset(st->heap, 0, HEAP_SIZE);
    progBlock(st, BLOCK - 16, 20 + off, 4, 0);
    progBlock(st, CUT_PAIRS + off - 16, 32, 4, PAIR);
    progBlock(st, CUT_REST + off - 16, 28 + end, 0, 0);
    if (CUT_LAST + off + end <= HEAP_SIZE) progEnd(st, CUT_LAST + off + end - 16);
}

/* A state with nothing wrong with it, at safe point 5: two heap blocks (the first of `type`), one sound block, the
 * platform's parts. */
static void progSound(ProgState* st, uint32_t type) {
    st->n = 0;
    st->data = progChunk(st, "mem.main.data", DATA_SIZE);
    st->sound = progChunk(st, "mem.main.bss", SOUND_SIZE);
    st->heap = progChunk(st, "mem.heap", HEAP_SIZE);
    progChunk(st, "hw.thing", 4);
    st->queue = progChunk(st, "hw.queue", 32);
    st->holder = progChunk(st, "hw.holder", 16);
    progPut(st->data + SAFEPOINT, 5, 4);
    progPut(st->data + FIRST, HEAP + BLOCK, 8);
    progBlock(st, 0, 64, 2, type);
    progBlock(st, BLOCK2 - 16, 32, 2, 0);
    progEnd(st, BLOCK2 + 32);
    progPut(st->sound + 8, SOUND + 32 + 48, 8); /* one block of 48 bytes, the last */
}

#endif /* PORT_SYSTEM_TEST_STATEPROGRAM_H */
