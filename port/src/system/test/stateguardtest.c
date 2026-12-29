/* The guard over a conversion's result (stateconvert.c stateConvertGuard; docs/CANONICAL_STATES.md 20): the words of a
 * state the game takes for addresses, whatever a state from elsewhere put there. Each row sets one word of a small
 * program's state and says what of it stays; then the memory's blocks, their parts, and the platform's parts. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../stateconvert.h"
#include "../stateschema.h"
#include "stateprogram.h"

static int failures, checks;

static void check(int ok, const char* what) {
    checks++;
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static StateConvertResult result;
static char error[300];

static int guard(ProgState* st, const StateSchema* s, int stackless) {
    stateConvertResultFree(&result);
    return stateConvertGuard(st->body, st->n, s, stackless, &result, error, sizeof error);
}

static int64_t takenOut(void) {
    int64_t n = 0;
    for (int32_t i = 0; i < result.decodeWarningCount; i++) n += result.decodeWarnings[i].count;
    return n;
}

/* ---- the words ------------------------------------------------------------------------------------- */

#define END UINT64_C(0x00FFFFFFFFFFFFFF)

typedef struct {
    int at;
    uint64_t word, stays;
    const char* what;
} Row;

static const Row rows[] = {
    {PTR, DATA + COUNTER, DATA + COUNTER, "a pointer to a variable"},
    {PTR, HEAP + BLOCK + 8, HEAP + BLOCK + 8, "a pointer into a block"},
    {PTR, HEAP + BLOCK + 64, HEAP + BLOCK + 64, "a pointer to a block's end"},
    {PTR, HEAP, HEAP, "a pointer to a block's header"},
    {PTR, SOUND + 40, SOUND + 40, "a pointer into a sound block"},
    {PTR, PAD + 16, PAD + 16, "a pointer into the scratchpad"},
    {PTR, STACK, STACK, "a pointer to the stack's far end"},
    {PTR, STACK + 0x800, 0, "a pointer among the loading game's frames"},
    {PTR, CONSTANT + 4, CONSTANT + 4, "a pointer to a named constant"},
    {PTR, CONSTANT + 200, CONSTANT + 200, "a pointer to a constant without a name"},
    {PTR, PORTDATA + 4, 0, "a pointer to a table of the port's"},
    {PTR, PORTDATA + 200, 0, "a pointer to the port's own data"},
    {PTR, THING, THING, "a pointer to a platform variable the state holds"},
    {PTR, SECRET, 0, "a pointer to a platform variable no part of the state holds"},
    {PTR, 0xDEAD0000, 0, "a pointer to nothing known"},
    {PTR, 5, 0, "a number for a pointer"},
    {PTR, UINT64_C(0xFFFFFFFFFFFFFFF0), 0, "an address at the end of all"},
    {PTR, GAMEFN, 0, "a data pointer to a function"},
    {ANY, GAMEFN, GAMEFN, "an untyped pointer to a game function"},
    {ANY, PORTFN, 0, "an untyped pointer to a function of the port's"},
    {TEXT, CONSTANT + 100, CONSTANT + 100, "a string of the game's"},
    {TEXT, PORTDATA + 100, 0, "a string of the port's"},
    {TEXT, PORTFN, 0, "a string that is a function of the port's"},
    {FN, GAMEFN, GAMEFN, "a function pointer to a game function"},
    {FN, PORTFN, 0, "a function pointer to a function of the port's"},
    {FN, GAMEFN + 4, 0, "a function pointer into a function"},
    {FN, DATA + COUNTER, 0, "a function pointer to a variable"},
    {FN, HEAP + BLOCK, 0, "a function pointer into a block"},
    {FN, CONSTANT, 0, "a function pointer to a constant"},
    {FN, 0xDEAD0000, 0, "a function pointer to nothing known"},
    {NUMBER, 5, 5, "a small number where the game keeps an address"},
    {NUMBER, 0x80010000, 0x80010000, "a PS1 address there"},
    {NUMBER, UINT64_C(0xFFFFFFFF80010000), UINT64_C(0xFFFFFFFF80010000), "a PS1 address there, its sign carried on"},
    {NUMBER, UINT64_C(0x7F0012345678), 0, "an address of the saving game's there"},
    {NUMBER, DATA + COUNTER, DATA + COUNTER, "an address of the game's there"},
    {NUMBER, GAMEFN, GAMEFN, "a function of the game's there"},
    {NUMBER, PORTFN, 0, "a function of the port's there"},
    {NUMBER, SECRET, 0, "a variable of the port's there"},
    {NUMBER, CONSTANT + 4, CONSTANT + 4, "a number there that falls into the game's constant data"},
    {NUMBER, PORTDATA + 4, PORTDATA + 4, "a number there that falls into a table of the port's"},
    {LINK, UINT64_C(0x0500000000000000) | (HEAP + BLOCK), UINT64_C(0x0500000000000000) | (HEAP + BLOCK), "a link"},
    {LINK, UINT64_C(0x0500000000000000) | END, UINT64_C(0x0500000000000000) | END, "the end of a list"},
    {LINK, UINT64_C(0x05000000DEAD0000), UINT64_C(0x0500000000000000) | END, "a link to nothing known"},
    {LINK, UINT64_C(0x0500000000000000) | PORTFN, UINT64_C(0x0500000000000000) | END, "a link to the port's code"},
    {LINK, UINT64_C(0x0500000000000000) | GAMEFN, UINT64_C(0x0500000000000000) | END, "a link to the game's code"},
    {LINK, UINT64_C(0x0500000000000000) | CONSTANT, UINT64_C(0x0500000000000000) | END, "a link to a constant"},
    {LINK, UINT64_C(0x0500000000000000) | SECRET, UINT64_C(0x0500000000000000) | END, "a link to the port's variable"},
    {BOTH, DATA + COUNTER, DATA + COUNTER, "a union's word that one view takes for data"},
    {BOTH, GAMEFN, GAMEFN, "a union's word that one view takes for a function"},
    {BOTH, PORTFN, 0, "a union's word that is a function of the port's"},
    {BOTH, 0xDEAD0000, 0, "a union's word that names nothing known"},
    {ARG, 5, 5, "an event's number"},
    {ARG, DATA + COUNTER, DATA + COUNTER, "an event's pointer"},
    {ARG, SECRET, 0, "an event's pointer to a variable of the port's"},
    {MIXED, UINT64_C(0x0500000000000000) | (HEAP + BLOCK), UINT64_C(0x0500000000000000) | (HEAP + BLOCK),
     "a union's word that one view takes for a link"},
    {MIXED, UINT64_C(0x0500000000000000) | END, UINT64_C(0x0500000000000000) | END, "a union's word that ends a list"},
    {MIXED, DATA + COUNTER, DATA + COUNTER, "a union's word that one view takes for a pointer, another for a link"},
    {MIXED, UINT64_C(0x05000000DEAD0000), 0, "a union's word that is neither a link nor a pointer"},
    {FLAGS, UINT64_C(0xDEADBEEFDEADBEEF), UINT64_C(0xDEADBEEFDEADBEEF), "bitfields"},
    {RANGES + 8, HEAP + BLOCK, HEAP + BLOCK, "a recorded range's place"},
    {RANGES + 8, UINT64_C(0x7F0012345678), 0, "a recorded range's place in the saving game's memory"},
};

/* A union whose struct says which view it holds: judged by that one alone, by them all where it says none. */
static void chosenChecks(const StateSchema* s) {
    static const struct {
        uint32_t which;
        uint64_t word, stays;
        const char* what;
    } some[] = {{0, 0xDEAD0000, 0xDEAD0000, "a number: any"},
                {1, GAMEFN, GAMEFN, "a function: the game's"},
                {1, PORTFN, 0, "a function: the port's"},
                {1, DATA + COUNTER, 0, "a function: a variable"},
                {2, DATA + COUNTER, DATA + COUNTER, "a pointer: to a variable"},
                {2, GAMEFN, 0, "a pointer: to a function"},
                {7, GAMEFN, GAMEFN, "none of the views: a function"},
                {7, DATA + COUNTER, DATA + COUNTER, "none of the views: a pointer"},
                {7, 0xDEAD0000, 0, "none of the views: neither"}};
    ProgState* st = malloc(sizeof *st);
    if (!st) return;
    for (size_t i = 0; i < sizeof some / sizeof some[0]; i++) {
        progSound(st, PAIR);
        progPut(st->data + CHOSEN, some[i].which, 4);
        progPut(st->data + CHOSEN + 8, some[i].word, 8);
        check(guard(st, s, 1) && takenOut() == (some[i].stays != some[i].word) && progGet(st->data + CHOSEN + 8) == some[i].stays,
              some[i].what);
    }
    free(st);
}

static void wordChecks(const StateSchema* s) {
    ProgState* st = malloc(sizeof *st);
    ProgState* was = malloc(sizeof *was);
    if (!st || !was) return;
    progSound(st, PAIR);
    memcpy(was, st, sizeof *st);
    check(guard(st, s, 1) && takenOut() == 0 && memcmp(st->body, was->body, st->n) == 0, "a sound state stays as it is");
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        char what[200];
        progSound(st, PAIR);
        progPut(st->data + rows[i].at, rows[i].word, 8);
        memcpy(was, st, sizeof *st);
        progPut(was->body + (st->data - st->body) + rows[i].at, rows[i].stays, 8);
        snprintf(what, sizeof what, "%s: %s", rows[i].what, rows[i].stays == rows[i].word ? "stays" : "taken out");
        check(guard(st, s, 1) && takenOut() == (rows[i].stays != rows[i].word) && memcmp(st->body, was->body, st->n) == 0,
              what);
    }
    /* a chunk that ends inside a word: what is left of it goes, and as zero, for a list's end does not fit there */
    st->n = 0;
    st->data = progChunk(st, "mem.main.data", LAST + 4);
    progPut(st->data + LAST, 0xDEAD0000, 4);
    uint8_t* after = progChunk(st, "hw.thing", 4);
    progPut(after, 0x12345678, 4);
    check(guard(st, s, 1) && takenOut() == 1 && !st->data[LAST + 2] && !st->data[LAST + 3] && after[0] == 0x78 && after[-1] == 0,
          "a link cut short by its chunk's end: taken out, what follows as it was");
    /* with its frames the state's stack is the reader's */
    progSound(st, PAIR);
    progPut(st->data + PTR, STACK + 0x800, 8);
    check(guard(st, s, 0) && takenOut() == 0 && progGet(st->data + PTR) == STACK + 0x800, "a pointer among its own frames: stays");
    free(st);
    free(was);
}

/* A schema from before the two lists: any function, and every read-only range. */
static void olderSchemaChecks(void) {
    StateSchema* s = progSchema("");
    ProgState* st = malloc(sizeof *st);
    if (!s || !st) return;
    progSound(st, PAIR);
    progPut(st->data + FN, PORTFN, 8);
    progPut(st->data + PTR, PORTDATA + 4, 8);
    progPut(st->data + ANY, SECRET, 8);
    check(guard(st, s, 1) && takenOut() == 1 && progGet(st->data + FN) == PORTFN && progGet(st->data + PTR) == PORTDATA + 4 &&
              progGet(st->data + ANY) == 0,
          "a schema without the lists: functions and read-only data as they are, the port's variables not");
    free(st);
    stateSchemaFree(s);
    s = progSchema(" \"state_functions\": [], \"constants\": [],");
    st = malloc(sizeof *st);
    if (!s || !st) return;
    progSound(st, PAIR);
    progPut(st->data + FN, GAMEFN, 8);
    progPut(st->data + PTR, CONSTANT + 4, 8);
    check(guard(st, s, 1) && takenOut() == 2 && !progGet(st->data + FN) && !progGet(st->data + PTR),
          "empty lists: no function and no constant may be named");
    free(st);
    stateSchemaFree(s);
}

/* ---- the blocks' parts ------------------------------------------------------------------------------ */

/* ClearOTag ends a list at libgpu's empty packet. Only a link may name that exact object. */
static void endPacketChecks(void) {
    static const char vars[] =
        "{\"name\":\"heapFirstBlockData\",\"addr\":4160,\"size\":8,\"module\":\"main\",\"section\":\"data\",\"tid\":\"pvoid\"},"
        "{\"name\":\"mixed\",\"addr\":4176,\"size\":8,\"module\":\"main\",\"section\":\"data\",\"tid\":\"mixed\"},"
        "{\"name\":\"terminator\",\"addr\":32768,\"size\":8,\"platform\":\"gpu/libgpu.c\",\"tid\":\"OTag\"},"
        "{\"name\":\"terminator\",\"addr\":32776,\"size\":8,\"platform\":\"gpu/other.c\",\"tid\":\"OTag\"},";
    char json[sizeof progSchemaText + sizeof vars + sizeof progLists];
    snprintf(json, sizeof json, progSchemaText, vars, progLists);
    StateSchema* s = stateSchemaParse(json, strlen(json), error, sizeof error);
    check(s != NULL, "the end packet's schema");
    if (!s) return;
    const uint64_t packet = 32768, count = UINT64_C(4) << 56;
    ProgState st;
    for (int stackless = 0; stackless <= 1; stackless++) {
        progSound(&st, PRIMS);
        uint8_t* b = st.heap + BLOCK;
        progPut(b, count | packet, 8);
        progPut(b + 8, 0xDEAD0000, 8); /* command data */
        progPut(b + 24, packet, 8);
        progPut(b + 32, packet + 1, 8);
        progPut(b + 40, packet + 7, 8);
        progPut(b + 48, packet + 8, 8); /* same name in a different file */
        progPut(b + 56, 0xDEAD0000, 8);
        progPut(st.holder + 8, packet, 8); /* a data pointer */
        progPut(st.data + MIXED, packet, 8); /* a link and a pointer share this word */
        check(guard(&st, s, stackless) && takenOut() == 6 && progGet(b) == (count | packet) &&
                  progGet(b + 8) == 0xDEAD0000 && progGet(b + 24) == packet && progGet(b + 32) == END &&
                  progGet(b + 40) == END && progGet(b + 48) == END && progGet(b + 56) == END &&
                  !progGet(st.holder + 8) && !progGet(st.data + MIXED),
              stackless ? "only exact links to the end packet stay without frames"
                        : "only exact links to the end packet stay with frames");
    }
    stateSchemaFree(s);
}

/* Two retired arenas and one that can still hold a pending draw. */
static void packetChecks(const StateSchema* s) {
    static const struct {
        int stackless, arena, count, other, warnings;
        const char* what;
    } cases[] = {
        {1, 2, 0, 0, 0, "eight spent links and nine idle command addresses are cleared quietly"},
        {1, 2, 0, 1, 1, "a separate pointer into the same arena still warns"},
        {1, 2, 1, 0, 9, "command in progress"},
        {1, 2, -1, 0, 9, "missing command count"},
        {1, 0, 0, 0, 4, "four links to the active arena"},
        {1, 1, 0, 0, 13, "four links and nine addresses in the active arena"},
        {1, 3, 0, 0, 17, "invalid arena index"},
        {1, -1, 0, 0, 17, "missing arena index"},
        {0, 2, 0, 0, 17, "outside a stackless conversion"},
    };
    const uint64_t length = UINT64_C(4) << 56;
    ProgState st;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        progSound(&st, TAGS);
        if (cases[i].arena >= 0) progPut(progChunk(&st, "wide.wd.arena", 4), cases[i].arena, 4);
        progChunk(&st, "wide.wd.arenaMem", 32);
        if (cases[i].count >= 0) progPut(progChunk(&st, "gp0.gp.count", 4), cases[i].count, 4);
        uint8_t* cmd = progChunk(&st, "gp0.gp.cmdAddr", 128);
        uint8_t* ot = st.heap + BLOCK;
        for (int j = 0; j < 8; j++) progPut(ot + 8 * j, length | (WIDE + 16 + 256 * (j % 2)), 8);
        for (int j = 0; j < 9; j++) progPut(cmd + 8 * j, WIDE + 16 + 256 + 4 * j, 8);
        if (cases[i].other) progPut(st.data + PTR, WIDE + 16, 8);
        int ok = guard(&st, s, cases[i].stackless) && takenOut() == cases[i].warnings && !progGet(st.data + PTR);
        for (int j = 0; j < 8; j++) ok = ok && progGet(ot + 8 * j) == (length | END);
        for (int j = 0; j < 9; j++) ok = ok && progGet(cmd + 8 * j) == 0;
        check(ok, cases[i].what);
    }
    progSound(&st, TAGS);
    progPut(progChunk(&st, "wide.wd.arena", 4), 2, 4);
    progChunk(&st, "wide.wd.arenaMem", 32);
    progChunk(&st, "gp0.gp.count", 4);
    uint8_t* cmd = progChunk(&st, "gp0.gp.cmdAddr", 128);
    progPut(cmd, WIDE + 8, 8);
    progPut(st.data + LINK, length | (WIDE + 8), 8);
    check(guard(&st, s, 1) && takenOut() == 2 && !progGet(cmd) && progGet(st.data + LINK) == (length | END),
          "links and idle commands pointing outside the packet array still warn");
}

static void partChecks(const StateSchema* s) {
    ProgState* st = malloc(sizeof *st);
    if (!st) return;
    uint8_t* b;

    progSound(st, PAIR); /* as many as fit: four */
    b = st->heap + BLOCK;
    progPut(b + 8, DATA + COUNTER, 8);
    progPut(b + 24, 0xDEAD0000, 8);
    progPut(b + 32, 0xDEAD0000, 4); /* a number, in the third's a */
    progPut(b + 56, SECRET, 8);
    check(guard(st, s, 1) && takenOut() == 2 && progGet(b + 8) == DATA + COUNTER && progGet(b + 24) == 0 &&
              progGet(b + 32) == 0xDEAD0000 && progGet(b + 56) == 0,
          "a block of structs: each one's pointers, its numbers as they are");

    progSound(st, WORDS);
    b = st->heap + BLOCK;
    progPut(b + 0, 7, 8);
    progPut(b + 8, HEAP + BLOCK2, 8);
    progPut(b + 16, 0x10000, 8); /* HEAP itself: the first block's header */
    progPut(b + 24, 0xDEAD0000, 8);
    progPut(b + 32, PORTFN, 8);
    progPut(b + 40, GAMEFN, 8);
    check(guard(st, s, 1) && takenOut() == 2 && progGet(b) == 7 && progGet(b + 8) == HEAP + BLOCK2 && progGet(b + 16) == HEAP &&
              progGet(b + 24) == 0 && progGet(b + 32) == 0 && progGet(b + 40) == GAMEFN,
          "a block of pointers: small numbers and what is the game's stay");

    progSound(st, TAGS);
    b = st->heap + BLOCK;
    progPut(b + 0, HEAP + BLOCK + 8, 8);
    progPut(b + 8, UINT64_C(0x04000000DEAD0000), 8);
    check(guard(st, s, 1) && takenOut() == 1 && progGet(b) == HEAP + BLOCK + 8 && progGet(b + 8) == (UINT64_C(0x0400000000000000) | END),
          "an ordering table: a link to nothing known ends its list");

    progSound(st, PRIMS); /* two primitives of three words each, their data as it is, then a bad length zeroed */
    b = st->heap + BLOCK;
    progPut(b + 0, UINT64_C(0x0300000000000000) | (HEAP + BLOCK2), 8);
    progPut(b + 8, 0xDEAD0000, 4);
    progPut(b + 24, UINT64_C(0x03000000DEAD0000), 8);
    progPut(b + 48, UINT64_C(0xFF000000DEAD0000), 8);
    check(guard(st, s, 1) && takenOut() == 2 && progGet(b) == (UINT64_C(0x0300000000000000) | (HEAP + BLOCK2)) &&
              progGet(b + 8) == 0xDEAD0000 && progGet(b + 24) == (UINT64_C(0x0300000000000000) | END) &&
              progGet(b + 48) == 0,
          "a block of primitives: each one's link, its words as they are, bad trailing length zeroed");

    progSound(st, PRIMS); /* bad length n = 17 at offset 0 zeroes trailing bytes */
    b = st->heap + BLOCK;
    progPut(b + 0, UINT64_C(0x11000000DEAD0000), 8);
    progPut(b + 8, PORTFN, 8);
    check(guard(st, s, 1) && takenOut() == 1 && progGet(b) == 0 && progGet(b + 8) == 0,
          "a block of primitives with n = 17 zeroes the unparsed tail");

    progSound(st, LISTED); /* two of four items counted: what follows is not the array's */
    b = st->heap + BLOCK;
    progPut(b + 0, 2, 4);
    progPut(b + 8, DATA + COUNTER, 8);
    progPut(b + 16, 0xDEAD0000, 8);
    progPut(b + 24, 0xDEAD0000, 8);
    progPut(b + 32, SECRET, 8);
    check(guard(st, s, 1) && takenOut() == 1 && progGet(b + 8) == DATA + COUNTER && progGet(b + 16) == 0 &&
              progGet(b + 24) == 0xDEAD0000 && progGet(b + 32) == SECRET,
          "a counted array: as many as it counts, and nothing after them");

    progSound(st, LISTED);
    b = st->heap + BLOCK;
    progPut(b + 0, 0x7FFFFFFF, 4); /* pointer-bearing counted array past block end: refused */
    progPut(b + 8, DATA + COUNTER, 8);
    check(!guard(st, s, 1) && error[0], "a counted pointer array that counts more than its block holds is refused");

    progSound(st, LISTED);
    b = st->heap + BLOCK;
    progPut(b + 0, (uint32_t)-1, 4); /* negative count on pointer-bearing counted struct: refused */
    progPut(b + 8, PORTFN, 8);
    check(!guard(st, s, 1) && error[0], "a counted pointer array with negative count is refused");

    progSound(st, PLAIN); /* a type that is no struct */
    b = st->heap + BLOCK;
    progPut(b + 0, DATA + COUNTER, 8);
    progPut(b + 8, 0xDEAD0000, 8);
    progPut(b + 16, GAMEFN, 8);
    progPut(b + 56, SECRET, 8);
    check(guard(st, s, 1) && takenOut() == 3 && progGet(b) == DATA + COUNTER && progGet(b + 8) == 0 && progGet(b + 16) == 0 &&
              progGet(b + 56) == 0,
          "a block of one pointer after another: each of its type");

    progSound(st, PAIR); /* a T's first fields only: the block ends inside it */
    b = st->heap + BLOCK;
    progBlock(st, 0, 12, 2, PAIR);
    progPut(st->heap, HEAP + BLOCK2, 8);
    progBlock(st, 0, 64, 2, LISTED);
    progPut(b + 0, 1, 4);
    progPut(b + 8, 0xDEAD0000, 8);
    check(guard(st, s, 1) && takenOut() == 1 && progGet(b + 8) == 0, "a block's counted struct with one item");
    free(st);
}

/* A block with only a struct's first fields (allocateHeap(offsetof(T, m))): the guard reads it from a copy, and what it
 * takes out must reach the state. */
static void partialChecks(const StateSchema* s) {
    ProgState* st = malloc(sizeof *st);
    if (!st) return;
    progSound(st, 0);
    uint8_t* b = st->heap + BLOCK2;
    progPut(b - 4, LONG, 4); /* 32 bytes of a 48-byte T */
    progPut(b + 0, 0xDEAD0000, 4);
    progPut(b + 8, SECRET, 8);
    progPut(b + 24, 0xDEAD0000, 8);
    check(guard(st, s, 1) && takenOut() == 2 && progGet(b) == 0xDEAD0000 && progGet(b + 8) == 0 && progGet(b + 24) == 0,
          "a block with a struct's first fields: its pointers");
    progSound(st, 0);
    progPut(b - 4, LONG, 4);
    progPut(b + 8, DATA + COUNTER, 8);
    progPut(b + 24, HEAP + BLOCK, 8);
    check(guard(st, s, 1) && takenOut() == 0 && progGet(b + 8) == DATA + COUNTER && progGet(b + 24) == HEAP + BLOCK,
          "a block with a struct's first fields: what is right stays");
    progSound(st, 0);
    progPut(b - 4, LISTED, 4); /* 32 bytes, of a 40-byte T that counts its items: none */
    progPut(b + 8, 0xDEAD0000, 8);
    check(guard(st, s, 1), "a block smaller than its counted type");
    progSound(st, 0);
    st->heap[BLOCK2 - 16 + 0] = 0;
    progPut(st->heap + BLOCK2 - 16, HEAP + BLOCK2 + 16, 8); /* the second block 0 bytes long, the end after it */
    progEnd(st, BLOCK2);
    check(guard(st, s, 1) && takenOut() == 0, "a block of no bytes");
    free(st);
}

/* The typed ranges the game recorded in its blocks (PC_STATE_AT): each one's elements from its place, to the next
 * range, its count or the block's end; the bytes between them are bytes. */
static void rangeChecks(const StateSchema* s) {
    ProgState* st = malloc(sizeof *st);
    if (!st) return;
    static const struct {
        int64_t at; /* from the block */
        uint32_t type;
        int32_t count;
        int taken; /* of the four words at 8, 24, 40, 56 */
        const char* what;
    } some[] = {{0, PAIR, 4, 4, "a range over the block"},
                {16, PAIR, 2, 2, "a range inside the block"},
                {16, PAIR, 0x7FFFFFFF, 3, "a range that counts more than its block holds"},
                {16, PAIR, 0, 0, "a range of nothing"},
                {16, PAIR, -1, 0, "a range of less than nothing"},
                {48, PAIR, 1, 1, "a range at the block's last struct"},
                {56, PAIR, 1, 0, "a range that ends inside a struct: its number, its pointer past the end"},
                {64, PAIR, 1, 0, "a range at the block's end"},
                {-8, PAIR, 1, 0, "a range before the block"},
                {8, WORDS, 1, 1, "a range of one pointer"},
                {0, WORDS, -1, 0, "a range of pointers with negative count"},
                {0, TAGS, -100, 0, "an ordering-table range with negative count"},
                {0, 0x99, 4, 0, "a range of a type nobody knows"}};
    for (size_t i = 0; i < sizeof some / sizeof some[0]; i++) {
        progSound(st, RANGED);
        uint8_t* b = st->heap + BLOCK;
        for (int k = 8; k < 64; k += 16) progPut(b + k, 0xDEAD0000, 8);
        progRange(st, (uint64_t)(HEAP + BLOCK + some[i].at), some[i].type, some[i].count);
        int left = 0;
        int ok = guard(st, s, 1);
        for (int k = 8; k < 64; k += 16) left += progGet(b + k) == 0xDEAD0000;
        check(ok && takenOut() == some[i].taken && left == 4 - some[i].taken, some[i].what);
    }
    /* A bogus/zero-count range at offset 0 cannot hide a typed heap block's own pointers. */
    progSound(st, PAIR);
    uint8_t* bp = st->heap + BLOCK;
    for (int k = 8; k < 64; k += 16) progPut(bp + k, 0xDEAD0000, 8);
    progRange(st, HEAP + BLOCK, 0, 0);
    check(guard(st, s, 1) && takenOut() == 4 && progGet(bp + 8) == 0 && progGet(bp + 24) == 0 &&
              progGet(bp + 40) == 0 && progGet(bp + 56) == 0,
          "a zero-count unknown range at offset 0 cannot hide a typed block");
    progSound(st, PAIR);
    bp = st->heap + BLOCK;
    for (int k = 8; k < 64; k += 16) progPut(bp + k, 0xDEAD0000, 8);
    progRange(st, HEAP + BLOCK, WORDS, -1);
    check(guard(st, s, 1) && takenOut() == 4 && progGet(bp + 8) == 0 && progGet(bp + 56) == 0,
          "a negative-count WORDS range at offset 0 cannot hide a typed block");
    progSound(st, RANGED); /* two, the later one first */
    uint8_t* b = st->heap + BLOCK;
    for (int k = 8; k < 64; k += 16) progPut(b + k, 0xDEAD0000, 8);
    progRange(st, HEAP + BLOCK + 48, PAIR, 1);
    progRange(st, HEAP + BLOCK, PAIR, 9);
    check(guard(st, s, 1) && takenOut() == 4, "two ranges, the later one recorded first: the first to the second's start");
    progSound(st, RANGED);
    progRange(st, HEAP + BLOCK, PAIR, 1);
    progPut(st->data + RANGES, 0x7FFFFFFF, 4); /* more than there is room for: as many as there are */
    check(guard(st, s, 1) && takenOut() == 0, "a count of ranges past their table");
    free(st);
}

/* ---- the chains --------------------------------------------------------------------------------------- */

static void chainChecks(const StateSchema* s) {
    ProgState* st = malloc(sizeof *st);
    if (!st) return;
    static const struct {
        uint64_t next;
        const char* what;
    } wrong[] = {{HEAP + BLOCK, "a block that is its own next"},
                 {HEAP + 8, "a next block before the memory's start"},
                 {HEAP + BLOCK2 + 4, "a next block 4 bytes into the one there"},
                 {HEAP + BLOCK2 + 2, "a misaligned next block"},
                 {HEAP + HEAP_SIZE + 64, "a next block past the memory's end"},
                 {0, "a chain without an end"},
                 {DATA, "a next block in a module's memory"},
                 {UINT64_C(0xFFFFFFFFFFFFFFF0), "a next block at the end of all"}};
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        progSound(st, PAIR);
        progPut(st->heap, wrong[i].next, 8);
        check(!guard(st, s, 1) && error[0], wrong[i].what);
    }
    progSound(st, PAIR);
    progPut(st->data + FIRST, HEAP + BLOCK + 4, 8);
    check(!guard(st, s, 1) && error[0], "a misaligned first block");
    progSound(st, PAIR);
    progPut(st->data + FIRST, 0, 8);
    check(!guard(st, s, 1), "no first block");

    /* a block cut at a multiple of 4: that alone is sound */
    static const struct {
        int off, end;
        const char* what;
    } cut[] = {{0, 4, "a cut that moves the memory's end off its multiple of 8"},
               {2, 6, "a cut at no multiple of 4"},
               {0, HEAP_SIZE, "a cut whose rest is longer than the memory"},
               {0, -32, "a cut whose rest ends before it starts"},
               {-24, 0, "a cut that starts the next block in this one's header"}};
    for (size_t i = 0; i < sizeof cut / sizeof cut[0]; i++) {
        progSound(st, RANGED);
        progCut(st, cut[i].off, cut[i].end);
        error[0] = 0;
        check(!guard(st, s, 1) && error[0], cut[i].what);
    }
    progSound(st, RANGED);
    progCut(st, 0, 0);
    progPut(st->heap + CUT_PAIRS + 8, HEAP + CUT_PAIRS + 16, 8);
    progPut(st->heap + CUT_PAIRS + 24, 0xDEAD0000, 8);
    progPut(st->data + PTR, HEAP + CUT_PAIRS + 16, 8);
    check(guard(st, s, 1), "a cut block and what was made behind it");
    check(takenOut() == 1 && progGet(st->heap + CUT_PAIRS + 8) == HEAP + CUT_PAIRS + 16 &&
              progGet(st->heap + CUT_PAIRS + 24) == 0 && progGet(st->data + PTR) == HEAP + CUT_PAIRS + 16,
          "behind a cut each word is held as anywhere");
    progSound(st, PAIR);
    progPut(st->heap + BLOCK2 + 32, 0xDEAD0000, 8); /* the end's own word */
    check(guard(st, s, 1) && takenOut() == 1 && progGet(st->heap + BLOCK2 + 32) == 0, "the end block's next: taken out");

    /* the sound arena: two blocks, then what is wrong with them */
    static const struct {
        uint64_t end, next, second;
        int ok;
        const char* what;
    } arena[] = {{SOUND + 80, SOUND + 96, SOUND + 160, 1, "two sound blocks"},
                 {SOUND + 80, SOUND + 64, SOUND + 160, 0, "a sound block inside the one before it"},
                 {SOUND + 80, SOUND, SOUND + 160, 0, "a sound block that is the first again"},
                 {SOUND + 80, SOUND + 96, SOUND + SOUND_SIZE + 8, 0, "a sound block longer than its memory"},
                 {SOUND + SOUND_SIZE + 8, 0, 0, 0, "the first sound block longer than its memory"},
                 {SOUND + 80, SOUND + SOUND_SIZE, 0, 0, "a sound block past its memory"},
                 {SOUND + 80, SOUND + 100, SOUND + 160, 0, "a misaligned sound block"},
                 {SOUND + 80, HEAP, 0, 0, "a sound block in the heap"}};
    for (size_t i = 0; i < sizeof arena / sizeof arena[0]; i++) {
        progSound(st, PAIR);
        progPut(st->sound + 8, arena[i].end, 8);
        progPut(st->sound + 16, arena[i].next, 8);
        progPut(st->sound + 96 + 8, arena[i].second, 8);
        check(!guard(st, s, 1) == !arena[i].ok, arena[i].what);
    }
    free(st);
}

/* ---- the platform's parts ------------------------------------------------------------------------------ */

static void platformChecks(const StateSchema* s) {
    ProgState* st = malloc(sizeof *st);
    if (!st) return;
    progSound(st, PAIR);
    progPut(st->queue + 8, SECRET, 8);
    progPut(st->queue + 24, DATA + COUNTER, 8);
    progPut(st->holder + 8, 0xDEAD0000, 8);
    check(guard(st, s, 1) && takenOut() == 2 && progGet(st->queue + 8) == 0 && progGet(st->queue + 24) == DATA + COUNTER &&
              progGet(st->holder + 8) == 0,
          "the parts' pointers: an array a pointer points at, a struct");

    st->n = 0; /* a part's struct in a chunk of another size: its words cannot be told apart */
    st->data = progChunk(st, "mem.main.data", DATA_SIZE);
    st->holder = progChunk(st, "hw.holder", 24);
    memset(st->holder, 0x5A, 24);
    check(guard(st, s, 1) && takenOut() == 1 && progGet(st->holder) == 0 && progGet(st->holder + 16) == 0,
          "a part of another size than its type's, which holds a pointer: zeros");

    st->n = 0; /* where nothing in it is an address, the bytes are the part's own to read */
    st->data = progChunk(st, "mem.main.data", DATA_SIZE);
    st->holder = progChunk(st, "hw.thing", 24);
    memset(st->holder, 0x5A, 24);
    check(guard(st, s, 1) && takenOut() == 0 && st->holder[23] == 0x5A, "a part of another size that holds none: as it is");

    st->n = 0; /* THING is the state's only where a chunk saves it; THING + 4 is outside its half-open span */
    st->data = progChunk(st, "mem.main.data", DATA_SIZE);
    progPut(st->data + PTR, THING, 8);
    check(guard(st, s, 1) && takenOut() == 1 && progGet(st->data + PTR) == 0, "a platform variable the state does not hold");

    progSound(st, PAIR);
    progPut(st->data + PTR, THING + 4, 8);
    check(guard(st, s, 1) && takenOut() == 1 && progGet(st->data + PTR) == 0,
          "an address just past a saved platform variable (half-open span) is rejected");

    /* Standalone stackless guard rejects non-zero mem.stack.sp and non-empty mem.stack. */
    progSound(st, PAIR);
    uint8_t* sp = progChunk(st, "mem.stack.sp", 8);
    progPut(sp, STACK + 0x800, 8);
    check(!guard(st, s, 1) && error[0], "stackless guard refuses non-zero mem.stack.sp");

    progSound(st, PAIR);
    sp = progChunk(st, "mem.stack.sp", 8);
    progPut(sp, 0, 8);
    uint8_t* frames = progChunk(st, "mem.stack", 16);
    memset(frames, 0xAA, 16);
    check(!guard(st, s, 1) && error[0], "stackless guard refuses non-empty mem.stack");

    progSound(st, PAIR);
    sp = progChunk(st, "mem.stack.sp", 8);
    progPut(sp, 0, 8);
    (void)progChunk(st, "mem.stack", 0);
    check(guard(st, s, 1) && takenOut() == 0, "stackless guard accepts zero mem.stack.sp and empty mem.stack");

    progSound(st, PAIR); /* a body that ends in a chunk */
    check(!guard(&(ProgState){0}, s, 1) || takenOut() == 0, "an empty body");
    st->n -= 3;
    check(!guard(st, s, 1), "a body that ends inside a chunk");
    free(st);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    StateSchema* s = progSchema(progLists);
    check(s != NULL, "the program's schema");
    if (s) {
        wordChecks(s);
        chosenChecks(s);
        olderSchemaChecks();
        endPacketChecks();
        packetChecks(s);
        partChecks(s);
        partialChecks(s);
        rangeChecks(s);
        chainChecks(s);
        platformChecks(s);
    }
    stateConvertResultFree(&result);
    stateSchemaFree(s);
    printf("stateguardtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
