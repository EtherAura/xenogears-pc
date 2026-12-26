#ifndef PORT_SYSTEM_TEST_STATEHOSTILE_H
#define PORT_SYSTEM_TEST_STATEHOSTILE_H

/*
 * A platform file's xxxStateIo given what a hostile state holds (docs/CANONICAL_STATES.md 20). This header stands in
 * for savestate.c in the test of one file, which includes that file itself (its statics are then the test's to look
 * at). The test sets the part up as a game has it, takes its state (hostileTake), then loads it back many times over,
 * with other numbers in it each time (hostileLoad), looks at what the part made of them and runs it: nothing may touch
 * memory that is not its own, divide by zero or run for ever. tools/test_state_fuzz.py builds these tests with
 * AddressSanitizer and UndefinedBehaviorSanitizer; the unit tests run them too, as they are.
 *
 * What the guard over a converted state sees to (stateconvert.c) is not the part's business and is given here as the
 * guard leaves it: a word that is a pointer (hostilePointer) is 0 or names the game's memory (hostileMemory), at its
 * start, inside it, at its last byte or just past it; a function (hostileFunction) stays or is 0. Everything else is any
 * number at all. A length (xgStateLen) may be any too, and what it sizes then has that size.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system/savestate.h"

enum { HOSTILE_SAVE, HOSTILE_CHECK, HOSTILE_LOAD, HOSTILE_CHUNKS = 256, HOSTILE_WORDS = 64, HOSTILE_PLACES = 32 };
#define HOSTILE_MOST ((size_t)16 << 20) /* a chunk of more is refused: no state is so large (statefile.h's own bounds) */

struct XgState {
    int mode;
    int at;      /* the chunk that comes next */
    int refused; /* xgStateRefuse, or a chunk the part cannot have */
};

typedef struct {
    char tag[64];
    uint8_t* data;
    size_t size;
    int length; /* an xgStateLen */
} HostileChunk;

static HostileChunk hostileSaved[HOSTILE_CHUNKS], hostileNow[HOSTILE_CHUNKS];
static int hostileCount;
static struct {
    char tag[64];
    size_t off, stride;
    int function;
} hostileWords[HOSTILE_WORDS]; /* the words that hold addresses */
static int hostileWordCount;
static struct {
    uint8_t* p;
    size_t n;
    int games; /* the game's memory (xgStateMemory), not a static of the port's */
} hostilePlaces[HOSTILE_PLACES];
static int hostilePlaceCount;
static uint64_t hostileState;
static const char* hostileChanged; /* the last chunk changed: for a failure's message */

static void hostileStop(const char* what, const char* tag) {
    fprintf(stderr, "statehostile: %s: %s\n", what, tag);
    abort();
}

static uint64_t hostileRandom(void) { /* splitmix64 */
    uint64_t z = (hostileState += UINT64_C(0x9E3779B97F4A7C15));
    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    return z ^ (z >> 31);
}

static size_t hostileBelow(size_t n) { return n ? (size_t)(hostileRandom() % n) : 0; }

/* n bytes of the game's memory (games), or of the port's own that a pointer of the state may name. */
static void hostilePlace(void* p, size_t n, int games) {
    if (hostilePlaceCount == HOSTILE_PLACES) hostileStop("too many places", "");
    hostilePlaces[hostilePlaceCount].p = p;
    hostilePlaces[hostilePlaceCount].n = n;
    hostilePlaces[hostilePlaceCount++].games = games;
}
static inline void hostileMemory(void* p, size_t n) { hostilePlace(p, n, 1); }

/* The words of the chunk `tag` at off and every stride bytes from there (0: that one alone) are pointers, functions. */
static void hostileWord(const char* tag, size_t off, size_t stride, int function) {
    if (hostileWordCount == HOSTILE_WORDS) hostileStop("too many words", tag);
    snprintf(hostileWords[hostileWordCount].tag, sizeof hostileWords[0].tag, "%s", tag);
    hostileWords[hostileWordCount].off = off;
    hostileWords[hostileWordCount].stride = stride;
    hostileWords[hostileWordCount++].function = function;
}
static inline void hostilePointer(const char* tag, size_t off, size_t stride) { hostileWord(tag, off, stride, 0); }
static inline void hostileFunction(const char* tag, size_t off, size_t stride) { hostileWord(tag, off, stride, 1); }

/* ---- savestate.c's part ---------------------------------------------------------------------------------------- */

int xgStateLoading(const XgState* s) { return s->mode == HOSTILE_LOAD; }
int xgStateSaving(const XgState* s) { return s->mode == HOSTILE_SAVE; }
int xgStateListing(const XgState* s) { return s ? 0 : 0; }

void xgStateRefuse(XgState* s, const char* why) {
    if (s->mode != HOSTILE_CHECK) hostileStop("a state refused when its parts are in place already", why);
    s->refused = 1;
}

int xgStateMemory(const void* p, size_t n) {
    for (int i = 0; i < hostilePlaceCount; i++) {
        uintptr_t lo = (uintptr_t)hostilePlaces[i].p, at = (uintptr_t)p;
        if (hostilePlaces[i].games && at >= lo && at - lo <= hostilePlaces[i].n && n <= hostilePlaces[i].n - (at - lo)) return 1;
    }
    return 0;
}

static uint64_t hostileNumber(void) {
    static const uint64_t some[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 15, 16, 31, 32, 63, 64, 65, 127, 128, 255, 256, 511, 512, 1023, 1024, 4095,
                                    4096, 65535, 65536, 0xFFFFFF, 0x7FFFFFFF, 0x80000000, 0x80000001, 0xFFFFFFFE, 0xFFFFFFFF,
                                    0x7FC00000, 0x7F800000, 0xFF800000, 0x7F7FFFFF, UINT64_C(0x100000000), UINT64_C(0x7FF8000000000000),
                                    UINT64_C(0x7FF0000000000000), UINT64_C(0xFFF0000000000000), UINT64_C(0x7FEFFFFFFFFFFFFF),
                                    INT64_MAX, UINT64_C(0x8000000000000000), UINT64_MAX, UINT64_C(0x4270000000000000)};
    switch (hostileBelow(4)) {
    case 0: return hostileRandom();
    case 1: return hostileRandom() >> hostileBelow(64);
    default: return some[hostileBelow(sizeof some / sizeof some[0])];
    }
}

static uint64_t hostileAddress(void) {
    size_t i = hostileBelow((size_t)hostilePlaceCount + 1);
    if (i == (size_t)hostilePlaceCount) return 0;
    uintptr_t p = (uintptr_t)hostilePlaces[i].p, n = hostilePlaces[i].n;
    switch (hostileBelow(5)) {
    case 0: return p;
    case 1: return p + (hostileBelow(n) & ~(size_t)7);
    case 2: return p + n - 1;
    case 3: return p + n;
    default: return p + hostileBelow(n);
    }
}

/* n bytes at p of any numbers: whole ones of 1, 2, 4 or 8 bytes. */
static void hostileFill(uint8_t* p, size_t n) {
    size_t width = (size_t)1 << hostileBelow(4);
    if (n == 2 || n == 4 || n == 8) width = n;
    int same = hostileBelow(4) == 0;
    uint64_t v = hostileNumber();
    for (size_t at = 0; at < n; at += width) {
        if (!same) v = hostileNumber();
        memcpy(p + at, &v, n - at < width ? n - at : width);
    }
}

/* What the guard leaves in the words that hold addresses. was: the bytes the game saved there. */
static void hostileAddresses(HostileChunk* c, const HostileChunk* was) {
    for (int i = 0; i < hostileWordCount; i++) {
        if (strcmp(hostileWords[i].tag, c->tag) != 0) continue;
        size_t stride = hostileWords[i].stride;
        for (size_t at = hostileWords[i].off; at + 8 <= c->size; at += stride) {
            uint64_t v = hostileWords[i].function || at + 8 > was->size ? 0 : hostileAddress();
            if (at + 8 <= was->size && (hostileWords[i].function ? hostileBelow(4) != 0 : hostileBelow(3) == 0)) {
                memcpy(&v, was->data + at, 8);
            }
            memcpy(c->data + at, &v, 8);
            if (!stride) break;
        }
    }
}

static void hostileSize(HostileChunk* c, size_t n) {
    if (n == c->size) return;
    uint8_t* p = realloc(c->data, n ? n : 1);
    if (!p) hostileStop("out of memory", c->tag);
    c->data = p;
    if (n > c->size) hostileFill(p + c->size, n - c->size);
    c->size = n;
}

/* One chunk with other numbers: all of it, or one of its words. */
static void hostileChange(int i) {
    HostileChunk* c = &hostileNow[i];
    hostileChanged = c->tag;
    if (c->size > 8 && hostileBelow(3)) {
        size_t width = (size_t)1 << (1 + hostileBelow(3)), at = hostileBelow(c->size / width) * width;
        hostileFill(c->data + at, width);
    } else {
        hostileFill(c->data, c->size);
    }
    if (c->length) { /* (a length of what no state holds is refused by its size alone) */
        uint64_t v;
        memcpy(&v, c->data, 8);
        if (v > HOSTILE_MOST && hostileBelow(8)) v = hostileBelow(70000), memcpy(c->data, &v, 8);
    }
    hostileAddresses(c, &hostileSaved[i]);
}

void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    if (s->refused) return;
    if (s->at == HOSTILE_CHUNKS) hostileStop("too many chunks", tag);
    if (s->mode == HOSTILE_SAVE) {
        HostileChunk* c = &hostileSaved[s->at++];
        snprintf(c->tag, sizeof c->tag, "%s", tag);
        c->size = n;
        c->length = 0;
        c->data = malloc(n ? n : 1);
        if (!c->data) hostileStop("out of memory", tag);
        if (n) memcpy(c->data, p, n);
        hostileCount = s->at;
        return;
    }
    if (s->at >= hostileCount || strcmp(hostileNow[s->at].tag, tag) != 0) { /* (another list than was saved: refused) */
        s->refused = 1;
        return;
    }
    HostileChunk* c = &hostileNow[s->at++];
    if (n > HOSTILE_MOST) {
        s->refused = 1;
        return;
    }
    if (n != c->size) { /* a length says so: the state has as much */
        if (s->mode == HOSTILE_LOAD) hostileStop("another size than in the checking pass", tag);
        size_t was = c->size;
        hostileSize(c, n);
        if (n > was) hostileAddresses(c, &hostileSaved[s->at - 1]);
    }
    if (s->mode == HOSTILE_LOAD && n) memcpy(p, c->data, n);
}

void xgStateIoAside(XgState* s, const char* tag, void* p, size_t n) { xgStateIo(s, tag, p, n); }

size_t xgStateLen(XgState* s, const char* tag, size_t n) {
    uint64_t v = n;
    if (s->mode == HOSTILE_SAVE) {
        xgStateIo(s, tag, &v, sizeof v);
        hostileSaved[s->at - 1].length = 1;
        return n;
    }
    if (s->refused || s->at >= hostileCount || strcmp(hostileNow[s->at].tag, tag) != 0) {
        s->refused = 1;
        return 0;
    }
    memcpy(&v, hostileNow[s->at++].data, 8); /* read in both passes, as savestate.c does */
    return (size_t)v;
}

int xgStateLate(XgState* s, int wide, int x, int y, int w, int h, uint16_t* dst, int pitch) {
    (void)s, (void)wide, (void)x, (void)y, (void)w, (void)h, (void)dst, (void)pitch;
    return 0;
}

/* ---- for the test ------------------------------------------------------------------------------------------------ */

/* The part's state as it is now: what hostileLoad changes. */
static void hostileTake(void (*io)(XgState*)) {
    for (int i = 0; i < hostileCount; i++) free(hostileSaved[i].data);
    hostileCount = 0;
    XgState s = {HOSTILE_SAVE, 0, 0};
    io(&s);
}

/* That state loaded into the part, the numbers in it changed as `seed` says (0: none): 1, or 0 when the part refused it
 * in the checking pass (and has not changed). */
static int hostileLoad(void (*io)(XgState*), uint64_t seed) {
    hostileState = seed * UINT64_C(0xD1342543DE82EF95);
    hostileChanged = "nothing";
    for (int i = 0; i < hostileCount; i++) {
        HostileChunk* c = &hostileNow[i];
        uint8_t* p = realloc(c->data, hostileSaved[i].size ? hostileSaved[i].size : 1);
        if (!p) hostileStop("out of memory", hostileSaved[i].tag);
        memcpy(p, hostileSaved[i].data, hostileSaved[i].size);
        *c = hostileSaved[i];
        c->data = p;
    }
    if (seed) {
        if (hostileBelow(4) == 0) {
            for (int i = 0; i < hostileCount; i++) hostileChange(i);
        } else {
            for (size_t k = 1 + hostileBelow(3); k; k--) hostileChange((int)hostileBelow((size_t)hostileCount));
        }
    }
    XgState s = {HOSTILE_CHECK, 0, 0};
    io(&s);
    if (s.refused || s.at != hostileCount) return 0;
    s = (XgState){HOSTILE_LOAD, 0, 0};
    io(&s);
    if (s.refused || s.at != hostileCount) hostileStop("another list of chunks than in the checking pass", hostileChanged);
    return 1;
}

#endif /* PORT_SYSTEM_TEST_STATEHOSTILE_H */
