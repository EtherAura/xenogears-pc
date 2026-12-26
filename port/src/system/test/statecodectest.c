/* The save states' codec (statecodec.h): round trips of memory-like data,
 * worst cases and damaged streams; a body's chunks, stack bounds and the game's random seed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../statecodec.h"
#include "../savestate.c" /* XgState and the pass modes are private to this file. */

static int failures;

static void check(int ok, const char* what) {
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static uint32_t rng = 12345;
static uint32_t next(void) {
    rng = rng * 1103515245u + 12345u;
    return rng >> 8;
}

static void roundTrip(const char* name, const uint8_t* data, size_t n, int timing) {
    uint8_t* packed = malloc(statePackBound(n));
    uint8_t* back = malloc(n + 1);
    clock_t t0 = clock();
    size_t size = statePack(data, n, packed);
    clock_t t1 = clock();
    int ok = stateUnpack(packed, size, back, n);
    clock_t t2 = clock();
    char what[200];
    snprintf(what, sizeof what, "%s: round trip (%zu bytes)", name, n);
    check(ok && memcmp(back, data, n) == 0, what);
    snprintf(what, sizeof what, "%s: within the bound", name);
    check(size <= statePackBound(n), what);
    if (timing) {
        double pack = (double)(t1 - t0) / CLOCKS_PER_SEC, unpack = (double)(t2 - t1) / CLOCKS_PER_SEC;
        printf("%-12s %9zu -> %9zu bytes (%5.1f%%), pack %6.0f MB/s, unpack %6.0f MB/s\n", name, n, size,
               100.0 * (double)size / (double)(n ? n : 1), n / 1e6 / (pack > 0 ? pack : 1e-9),
               n / 1e6 / (unpack > 0 ? unpack : 1e-9));
    }
    /* Damaged: every truncation point near the start and end, flipped bytes. */
    if (size > 16 && n > 0) {
        for (size_t cut = 0; cut < size; cut += size / 13 + 1) {
            stateUnpack(packed, cut, back, n); /* must not crash */
        }
        for (int i = 0; i < 50; i++) {
            uint8_t* bad = malloc(size);
            memcpy(bad, packed, size);
            bad[next() % size] ^= (uint8_t)(1 + next() % 255);
            stateUnpack(bad, size, back, n); /* must not crash or overrun */
            free(bad);
        }
        snprintf(what, sizeof what, "%s: a wrong raw size is refused", name);
        check(!stateUnpack(packed, size, back, n - 1), what);
    }
    free(packed);
    free(back);
}

static void backReferences(void) {
    uint8_t packed[] = {
        5, 0, 0, 0,       /* raw size */
        4, 0, 0, 0,       /* packed size */
        0x10, 'A', 1, 0,  /* one literal, four match bytes, distance one */
    };
    /* Leave one byte before the output so a regressed distance-two copy
     * stays within this array and can be reported by check(). */
    uint8_t back[6] = {0};
    uint8_t* out = back + 1;
    size_t rawSize = sizeof back - 1;

    check(stateUnpack(packed, sizeof packed, out, rawSize) == 1 && memcmp(out, "AAAAA", rawSize) == 0,
          "back-reference: distance one repeats the literal");

    packed[10] = 0;
    check(stateUnpack(packed, sizeof packed, out, rawSize) == 0, "back-reference: distance zero is refused");
    packed[10] = 2;
    check(stateUnpack(packed, sizeof packed, out, rawSize) == 0,
          "back-reference: distance beyond the decoded prefix is refused");
}

static void distanceEightTail(void) {
    static const uint8_t packed[] = {
        22, 0, 0, 0, /* raw size */
        13, 0, 0, 0, /* packed size */
        0x89,        /* eight literals, then 9 + MIN_MATCH (4) match bytes */
        'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H',
        8, 0,       /* distance eight, little-endian u16 */
        0x10, 'Z',  /* final literal-only sequence */
    };
    static const char want[] = "ABCDEFGHABCDEFGHABCDEZ";
    const size_t rawSize = sizeof want - 1;
    const uint8_t guard[8] = {0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE};
    uint8_t out[sizeof want - 1 + sizeof guard];

    /* The five-byte tail reads from the eight bytes just copied. */
    memset(out, 0xEE, sizeof out);
    check(stateUnpack(packed, sizeof packed, out, rawSize) == 1 && memcmp(out, want, rawSize) == 0,
          "back-reference: distance eight copies a full group and an overlapping tail");
    check(memcmp(out + rawSize, guard, sizeof guard) == 0,
          "back-reference: distance eight leaves the output guard intact");
}

/* This stream pins the on-disk packed format: it is built here by hand, not
 * by statePack, so changing the encoder and decoder together still fails.
 * One block: 272 literals (token nibble 15, extension bytes 255 and 2), a
 * match at distance 3 of 277 bytes (nibble 15 + MIN_MATCH 4, extension bytes
 * 255 and 3), then a literal-only sequence of three bytes ending the block. */
#define PIN_LIT (15 + 255 + 2)
#define PIN_MATCH (15 + 4 + 255 + 3)
#define PIN_RAW (PIN_LIT + PIN_MATCH + 3)
#define PIN_PACKED (1 + 2 + PIN_LIT + 2 + 2 + 1 + 3)

static void putLe32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t getLe32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void malformedFraming(void) {
    uint8_t emptyBlock[8] = {0};
    uint8_t out[2];
    check(stateUnpack(emptyBlock, 4, out, 0) == 0, "framing: a partial block header is refused");
    check(stateUnpack(emptyBlock, sizeof emptyBlock, out, 0) == 1,
          "framing: completing the empty block header is accepted");

    uint8_t stream[8 + 2] = {0};
    putLe32(stream, sizeof out);
    putLe32(stream + 4, sizeof out);
    check(stateUnpack(stream, sizeof stream - 1, out, sizeof out) == 0,
          "framing: a stored payload missing one byte is refused");
    check(stateUnpack(stream, sizeof stream, out, sizeof out) == 1,
          "framing: restoring the missing payload byte is accepted");

    const uint8_t literal = 'L';
    uint8_t packedLiteral[8 + 2];
    putLe32(packedLiteral, 1);
    putLe32(packedLiteral + 4, 2);
    packedLiteral[8] = 0x10; /* final sequence with one literal */
    packedLiteral[9] = literal;
    check(stateUnpack(packedLiteral, sizeof packedLiteral, out, 1) == 0,
          "framing: a complete packed block larger than its raw size is refused");

    uint8_t storedLiteral[8 + 1];
    putLe32(storedLiteral, 1);
    putLe32(storedLiteral + 4, 1);
    storedLiteral[8] = literal;
    out[0] = 0;
    check(stateUnpack(storedLiteral, sizeof storedLiteral, out, 1) == 1 && out[0] == literal,
          "framing: an equal-size stored block decodes to the literal");

    const size_t oversized = STATE_PACK_BLOCK + 1;
    uint8_t* largeStream = calloc(8 + oversized, 1);
    uint8_t* largeOut = malloc(oversized);
    int allocated = largeStream && largeOut;
    check(allocated, "framing: oversized block buffers allocated");
    if (allocated) {
        putLe32(largeStream, oversized);
        putLe32(largeStream + 4, oversized);
        check(stateUnpack(largeStream, 8 + oversized, largeOut, oversized) == 0,
              "framing: a stored block one byte over the raw size limit is refused");

        putLe32(largeStream, STATE_PACK_BLOCK);
        putLe32(largeStream + 4, STATE_PACK_BLOCK);
        check(stateUnpack(largeStream, 8 + STATE_PACK_BLOCK, largeOut, STATE_PACK_BLOCK) == 1,
              "framing: a stored block at the raw size limit is accepted");
    }
    free(largeStream);
    free(largeOut);
}

static void blockBoundary(void) {
    const size_t n = STATE_PACK_BLOCK;
    const uint8_t last = 0xA5;
    const size_t bound = statePackBound(n + 1);
    uint8_t* data = calloc(n + 1, 1);
    uint8_t* single = malloc(statePackBound(n));
    uint8_t* split = malloc(bound);
    uint8_t* back = malloc(n + 1);
    int allocated = data && single && split && back;
    check(allocated, "block boundary: buffers allocated");
    if (!allocated) {
        goto cleanup;
    }

    data[n] = last;
    size_t singleSize = statePack(data, n, single);
    size_t splitSize = statePack(data, n + 1, split);
    size_t packedSize = singleSize >= 8 ? getLe32(single + 4) : 0;
    int singleBlock = singleSize >= 8 && getLe32(single) == n && packedSize > 0 && packedSize < n &&
                      singleSize == 8 + packedSize;
    check(singleBlock, "block boundary: one full block is compressed with no trailing bytes");

    int splitBlocks = singleBlock && splitSize == singleSize + 9;
    check(splitBlocks && memcmp(split, single, singleSize) == 0,
          "block boundary: the longer stream begins with the identical compressed block and has nine more bytes");
    check(splitBlocks && getLe32(split + singleSize) == 1 && getLe32(split + singleSize + 4) == 1 &&
              split[singleSize + 8] == last,
          "block boundary: the second block stores the final byte");
    check(splitSize <= bound && stateUnpack(split, splitSize, back, n + 1) == 1 &&
              memcmp(back, data, n + 1) == 0,
          "block boundary: the full split stream decodes to the original bytes");

cleanup:
    free(data);
    free(single);
    free(split);
    free(back);
}

static void pinnedStream(void) {
    uint8_t stream[8 + PIN_PACKED];
    uint8_t want[PIN_RAW];
    uint8_t out[PIN_RAW + 8];
    size_t p = 0;

    putLe32(stream, PIN_RAW);        /* raw size */
    putLe32(stream + 4, PIN_PACKED); /* packed size (< raw: a packed block) */
    p = 8;
    stream[p++] = 0xFF; /* literal count nibble 15 (high), match nibble 15 (low) */
    stream[p++] = 255;  /* literal count extension: 255 continues */
    stream[p++] = 2;    /* ... and 2 ends it: 15 + 255 + 2 literals */
    for (size_t i = 0; i < PIN_LIT; i++) {
        stream[p++] = (uint8_t)(i + 1);
    }
    stream[p++] = 3;    /* distance, little-endian u16: 3 */
    stream[p++] = 0;
    stream[p++] = 255;  /* match length extension: 255 continues */
    stream[p++] = 3;    /* ... and 3 ends it: 15 + 4 + 255 + 3 bytes */
    stream[p++] = 0x30; /* the last sequence: three literals, no match */
    stream[p++] = 'X';
    stream[p++] = 'Y';
    stream[p++] = 'Z';
    check(p == sizeof stream, "pinned stream: built to its declared size");

    /* The expected bytes, by hand: the literals, the last three repeated, XYZ. */
    for (size_t i = 0; i < PIN_LIT; i++) {
        want[i] = (uint8_t)(i + 1);
    }
    for (size_t i = 0; i < PIN_MATCH; i++) {
        want[PIN_LIT + i] = (uint8_t)(PIN_LIT - 3 + i % 3 + 1);
    }
    memcpy(want + PIN_LIT + PIN_MATCH, "XYZ", 3);

    memset(out, 0xEE, sizeof out);
    check(stateUnpack(stream, sizeof stream, out, PIN_RAW) == 1 && memcmp(out, want, PIN_RAW) == 0,
          "pinned stream: extended literal and match lengths decode to the expected bytes");

    /* One extension byte dropped, the packed size fixed to the shorter stream. */
    uint8_t shorter[sizeof stream - 1];
    const uint8_t guard[8] = {0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE};

    /* The match's 255 dropped (stream offset 8 + 3 + 272 + 2): its length is
     * 15 + 4 + 3 = 22, so the block decodes 272 + 22 + 3 bytes, short of raw. */
    size_t at = 8 + 3 + PIN_LIT + 2;
    memcpy(shorter, stream, at);
    memcpy(shorter + at, stream + at + 1, sizeof stream - at - 1);
    putLe32(shorter + 4, PIN_PACKED - 1);
    memset(out, 0xEE, sizeof out);
    check(stateUnpack(shorter, sizeof shorter, out, PIN_RAW) == 0,
          "pinned stream: a dropped match length extension byte is refused");
    check(memcmp(out + PIN_RAW, guard, sizeof guard) == 0, "pinned stream: a dropped match byte stays in bounds");

    /* The literal count's 255 dropped (stream offset 9): 17 literals, then
     * literals 18 and 19 read as distance 0x1312, past the 17 bytes decoded. */
    at = 9;
    memcpy(shorter, stream, at);
    memcpy(shorter + at, stream + at + 1, sizeof stream - at - 1);
    putLe32(shorter + 4, PIN_PACKED - 1);
    memset(out, 0xEE, sizeof out);
    check(stateUnpack(shorter, sizeof shorter, out, PIN_RAW) == 0,
          "pinned stream: a dropped literal count extension byte is refused");
    check(memcmp(out + PIN_RAW, guard, sizeof guard) == 0, "pinned stream: a dropped literal byte stays in bounds");
}

/* A chunk appended to a body at *n (its head by stateChunkHead). */
static void put(uint8_t* body, size_t* n, const char* tag, const void* data, size_t size) {
    *n += stateChunkHead(body + *n, (const uint8_t*)tag, (int)strlen(tag), size);
    memcpy(body + *n, data, size);
    *n += size;
}

/* A body's chunks: walked in order, written as the format says, damaged bodies stopped at. */
static void chunks(void) {
    uint8_t body[256];
    size_t n = 0;
    put(body, &n, "mem.heap", "abcd", 4);
    put(body, &n, "gpu.empty", "", 0);
    put(body, &n, "x", "\x01\x02\x03", 3);
    check(n == (1 + 8 + 4 + 4) + (1 + 9 + 4) + (1 + 1 + 4 + 3), "chunks: the heads' size");
    static const uint8_t head[] = {8, 'm', 'e', 'm', '.', 'h', 'e', 'a', 'p', 4, 0, 0, 0};
    check(memcmp(body, head, sizeof head) == 0, "chunks: a head is the tag's length, the tag, a u32 size");

    StateChunkIter it;
    StateChunk c;
    stateChunkBegin(&it, body, n);
    int ok = stateChunkNext(&it, &c) && stateChunkIs(&c, "mem.heap") && c.size == 4 && !memcmp(c.data, "abcd", 4) &&
             c.at == 0;
    ok = ok && stateChunkNext(&it, &c) && stateChunkIs(&c, "gpu.empty") && c.size == 0 && c.at == 17;
    ok = ok && stateChunkNext(&it, &c) && stateChunkIs(&c, "x") && !stateChunkIs(&c, "xy") && c.size == 3;
    ok = ok && !stateChunkNext(&it, &c) && !it.damaged && it.pos == n;
    check(ok, "chunks: walked in order, to the end");

    for (size_t cut = 1; cut < n; cut++) { /* every truncation: inside a chunk, or between two */
        int between = cut == 17 || cut == 31;
        stateChunkBegin(&it, body, cut);
        while (stateChunkNext(&it, &c)) {
            check(c.data + c.size <= body + cut, "chunks: a chunk never runs past a truncated body");
        }
        check(it.damaged == !between && (between || it.pos <= cut), "chunks: a truncated body is damaged");
        check(!stateChunkNext(&it, &c), "chunks: a damaged body stays stopped");
    }
    uint8_t big[16] = {2, 'a', 'b', 0xFF, 0xFF, 0xFF, 0x7F};
    stateChunkBegin(&it, big, sizeof big);
    check(!stateChunkNext(&it, &c) && it.damaged, "chunks: a size past the end is damaged");
    stateChunkBegin(&it, body, 0);
    check(!stateChunkNext(&it, &c) && !it.damaged, "chunks: an empty body has none");

    /* A portable slot's wide chunks: the older readers' give way to wide.full's. */
    uint8_t wide[256], inner[64];
    size_t w = 0, k = 0;
    put(inner, &k, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_HEAD), "exact", 5);
    put(wide, &w, "mem.heap", "h", 1);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_HEAD), "old", 3);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_TARGET), "px", 2);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_FULL_CHUNK), inner, k);
    put(wide, &w, "prim.p", "z", 1);
    uint8_t want[256];
    size_t m = 0;
    put(want, &m, "mem.heap", "h", 1);
    memcpy(want + m, inner, k);
    m += k;
    put(want, &m, "prim.p", "z", 1);
    size_t got = stateUnwrapWideBody(wide, w);
    check(got == m && memcmp(wide, want, m) == 0, "chunks: wide.full replaces the wide part's older chunks");

    w = 0;
    put(wide, &w, "mem.heap", "h", 1);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_HEAD), "old", 3);
    put(wide, &w, "prim.q", "q", 1);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_FULL_CHUNK), inner, k);
    put(wide, &w, "prim.p", "z", 1);
    memcpy(want, wide, w);
    got = stateUnwrapWideBody(wide, w);
    check(got == 0, "chunks: wide.full separated from the wide header is refused");
    check(memcmp(wide, want, w) == 0, "chunks: refusing a separated wide.full leaves the body unchanged");

    w = 0; /* the wide header and target with no wide.full */
    put(wide, &w, "mem.heap", "h", 1);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_HEAD), "old", 3);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_TARGET), "px", 2);
    put(wide, &w, "prim.p", "z", 1);
    memcpy(want, wide, w);
    got = stateUnwrapWideBody(wide, w);
    check(got == 0, "chunks: a body with no wide.full is refused");
    check(memcmp(wide, want, w) == 0, "chunks: refusing a missing wide.full leaves the body unchanged");

    w = 0; /* the wide header followed by an empty wide.full */
    put(wide, &w, "mem.heap", "h", 1);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_HEAD), "old", 3);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_FULL_CHUNK), "", 0);
    put(wide, &w, "prim.p", "z", 1);
    memcpy(want, wide, w);
    got = stateUnwrapWideBody(wide, w);
    check(got == 0, "chunks: an empty wide.full is refused");
    check(memcmp(wide, want, w) == 0, "chunks: refusing an empty wide.full leaves the body unchanged");

    w = 0; /* the wide header followed by a wide.full whose size runs past the body's end */
    put(wide, &w, "mem.heap", "h", 1);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_HEAD), "old", 3);
    put(wide, &w, STATE_TAG(STATE_WIDE_PART, STATE_WIDE_FULL_CHUNK), inner, k);
    size_t cut = w - 2;
    stateChunkBegin(&it, wide, cut);
    while (stateChunkNext(&it, &c)) {
    }
    check(it.damaged, "chunks: a truncated wide.full stops the walk damaged");
    memcpy(want, wide, w);
    got = stateUnwrapWideBody(wide, cut);
    check(got == 0, "chunks: a truncated wide.full is refused");
    check(memcmp(wide, want, w) == 0, "chunks: refusing a truncated wide.full leaves the body unchanged");
}

/* VERIFY needs the saved length to walk the payload, but must leave its bytes alone. */
static void savedLength(void) {
    uint8_t payload[] = {1, 2, 3};
    const uint8_t sentinel[] = {0xAA, 0xBB, 0xCC};
    uint8_t dest[sizeof sentinel];
    XgState save = {.mode = MODE_SAVE, .part = "probe"};
    check(xgStateLen(&save, "length", sizeof payload) == sizeof payload, "length: SAVE returns the live length");
    xgStateIo(&save, "payload", payload, sizeof payload);
    check(!save.failed, "length: SAVE writes the length and payload");

    XgState verify = {.mode = MODE_VERIFY, .part = save.part};
    stateChunkBegin(&verify.in, save.out, save.size);
    memcpy(dest, sentinel, sizeof dest);
    size_t n = xgStateLen(&verify, "length", 1);
    check(n == sizeof payload, "length: VERIFY returns the saved length");
    check(verify.mode == MODE_VERIFY && !xgStateLoading(&verify), "length: VERIFY resumes after reading the length");
    if (n == sizeof dest) xgStateIo(&verify, "payload", dest, n);
    check(!verify.failed && verify.in.pos == save.size, "length: VERIFY consumes the body");
    check(memcmp(dest, sentinel, sizeof dest) == 0, "length: VERIFY leaves the destination unchanged");

    XgState load = {.mode = MODE_LOAD, .part = save.part};
    stateChunkBegin(&load.in, save.out, save.size);
    memcpy(dest, sentinel, sizeof dest);
    n = xgStateLen(&load, "length", 1);
    check(n == sizeof payload, "length: LOAD returns the saved length");
    if (n == sizeof dest) xgStateIo(&load, "payload", dest, n);
    check(!load.failed && load.in.pos == save.size, "length: LOAD consumes the body");
    check(memcmp(dest, payload, sizeof dest) == 0, "length: LOAD restores the payload");
    free(save.out);
}

static void wrongLengthSize(void) {
    const char expected[] = "probe.length: 4 bytes in the state, 8 in this build";
    uint8_t body[64], dest[3] = {0};
    size_t size = 0;
    uint32_t length = 3;
    put(body, &size, "probe.length", &length, sizeof length);

    XgState verify = {.mode = MODE_VERIFY, .part = "probe"};
    stateChunkBegin(&verify.in, body, size);
    check(xgStateLen(&verify, "length", 1) == 0, "length: VERIFY returns zero for a four-byte length");
    check(verify.mode == MODE_VERIFY && !xgStateLoading(&verify), "length: VERIFY resumes even on failure");
    check(verify.failed && !verify.in.damaged && strcmp(verify.why, expected) == 0,
          "length: VERIFY reports the size mismatch in a complete chunk");
    xgStateIo(&verify, "payload", dest, sizeof dest);
    check(verify.failed && strcmp(verify.why, expected) == 0, "length: subsequent I/O preserves the first failure");
    /* I/O skips failed states, so also exercise the first-error guard in fail itself. */
    fail(&verify, "second failure");
    check(strcmp(verify.why, expected) == 0, "length: a second failure cannot replace the first diagnostic");
}

/* Run walk()'s memoryRegions alone, with an empty module table and a parked game stack. */
PortModule portModules[1];
const int portModuleCount = 0;
unsigned char pcScratchpad[SCRATCHPAD_SIZE];
static unsigned char testHeap[32], testStack[64];
static unsigned char* testLow;
static int lowWaterCalls, parkedSpCalls;

unsigned char* portHeapStart(void) { return testHeap; }
unsigned char* portHeapEnd(void) { return testHeap + sizeof testHeap; }
unsigned char* gameStackBase(void) { return testStack; }
size_t gameStackSize(void) { return sizeof testStack; }
unsigned char* gameStackLowWater(void) { return testLow; }
void* gameStackParkedSp(void) { return testLow; }
void gameStackSetLowWater(unsigned char* low) { (void)low; lowWaterCalls++; }
void gameStackSetParkedSp(void* sp) { (void)sp; parkedSpCalls++; }

static void verifyStackBody(const XgState* save, int valid, const char* what) {
    unsigned char stack[sizeof testStack], heap[sizeof testHeap], scratch[sizeof pcScratchpad];
    memcpy(stack, testStack, sizeof stack);
    memcpy(heap, testHeap, sizeof heap);
    memcpy(scratch, pcScratchpad, sizeof scratch);
    lowWaterCalls = parkedSpCalls = 0;

    XgState verify = {.mode = MODE_VERIFY};
    stateChunkBegin(&verify.in, save->out, save->size);
    memoryRegions(&verify);
    if (valid) {
        check(!verify.failed && verify.in.pos == save->size, what);
    } else {
        check(verify.failed && strcmp(verify.why, "the state's stack is not on this build's game stack") == 0, what);
    }
    check(lowWaterCalls == 0 && parkedSpCalls == 0, "stack: VERIFY calls neither stack setter");
    check(memcmp(testStack, stack, sizeof stack) == 0, "stack: VERIFY leaves the entire stack unchanged");
    check(memcmp(testHeap, heap, sizeof heap) == 0, "stack: VERIFY leaves the heap unchanged");
    check(memcmp(pcScratchpad, scratch, sizeof scratch) == 0, "stack: VERIFY leaves the scratchpad unchanged");
}

static void savedStackBounds(void) {
    unsigned char* low = testStack + 16;
    testLow = low;
    XgState save = {.mode = MODE_SAVE};
    memoryRegions(&save);

    /* Check both saved addresses without assuming a chunk offset or alignment. */
    StateChunkIter it;
    StateChunk c;
    uint64_t sp = (uintptr_t)low;
    uint8_t* savedSp = NULL;
    const uint8_t* savedLow = NULL;
    stateChunkBegin(&it, save.out, save.size);
    while (stateChunkNext(&it, &c)) {
        if (c.size != sizeof sp) continue;
        if (stateChunkIs(&c, "mem.stack.sp")) savedSp = save.out + (it.pos - c.size);
        if (stateChunkIs(&c, "mem.stack.low")) savedLow = c.data;
    }
    int ready = !save.failed && savedSp && savedLow && memcmp(savedSp, &sp, sizeof sp) == 0 &&
                memcmp(savedLow, &sp, sizeof sp) == 0;
    check(ready, "stack: SAVE records both the parked pointer and low-water mark at the same in-range byte");
    if (ready) {
        /* Distinguish live bytes and bounds from those in the saved body. */
        memset(testStack, 0xA5, sizeof testStack);
        memset(testHeap, 0xB6, sizeof testHeap);
        memset(pcScratchpad, 0xC7, sizeof pcScratchpad);
        testLow = testStack + 8;
        verifyStackBody(&save, 1, "stack: VERIFY accepts the pointer at the saved low-water mark");

        sp = (uintptr_t)(testStack + sizeof testStack);
        memcpy(savedSp, &sp, sizeof sp);
        verifyStackBody(&save, 0, "stack: VERIFY refuses the exclusive stack top");

        sp = (uintptr_t)(low - 1);
        memcpy(savedSp, &sp, sizeof sp);
        verifyStackBody(&save, 0, "stack: VERIFY refuses one byte below the saved low-water mark");
    }
    free(save.out);
}

/* Run the libc part alone, with the name walk() gives it from parts[]. */
static void libcSeedRoundTrip(void) {
    const uint32_t saved = 0x92345678u;
    const uint32_t live = 0x13579BDFu;
    const uint32_t advanced = saved * 0x41C64E6Du + 12345u;
    XgState save = {.mode = MODE_SAVE, .part = "libc"};
    srand(saved);
    libcStateIo(&save);
    check(!save.failed && portRandSeed() == saved, "libc: SAVE preserves the seed");

    StateChunkIter it;
    StateChunk c;
    stateChunkBegin(&it, save.out, save.size);
    check(stateChunkNext(&it, &c) && stateChunkIs(&c, "libc.seed") && c.size == sizeof saved &&
              memcmp(c.data, &saved, sizeof saved) == 0 && it.pos == save.size,
          "libc: the entire body is one libc.seed chunk holding the saved u32");

    int result = rand();
    check(portRandSeed() == advanced && result == (int)((advanced >> 16) & 0x7FFF),
          "libc: rand advances the PsyQ generator and returns bits 16..30");

    srand(live);
    XgState verify = {.mode = MODE_VERIFY, .part = save.part};
    stateChunkBegin(&verify.in, save.out, save.size);
    libcStateIo(&verify);
    check(!verify.failed && verify.in.pos == save.size, "libc: VERIFY consumes the body");
    check(portRandSeed() == live, "libc: VERIFY leaves the live seed unchanged");

    XgState load = {.mode = MODE_LOAD, .part = save.part};
    stateChunkBegin(&load.in, save.out, save.size);
    libcStateIo(&load);
    check(!load.failed && load.in.pos == save.size, "libc: LOAD consumes the body");
    check(portRandSeed() == saved, "libc: LOAD restores the saved seed");
    check(rand() == result && portRandSeed() == advanced, "libc: the next result and seed repeat after LOAD");
    free(save.out);
}

/* Verify xgStateOptionalIo across SAVE, VERIFY, LOAD and rewind chunk lists (both present and absent). */
static void optionalBlobRoundTrip(void) {
    static const uint8_t payload[] = {0x52, 0x43, 0x48, 0x56, 0x11, 0x22, 0x33, 0x44};
    uint32_t marker = 0xCAFEBABEu, loadedMarker = 0;

    /* 1. Absent optional chunk writes 0 extra bytes and loads cleanly as absent. */
    XgState saveEmpty = {.mode = MODE_SAVE, .part = "libc"};
    xgStateIo(&saveEmpty, "seed", &marker, sizeof marker);
    saveEmpty.part = "achievements";
    check(xgStateOptionalIo(&saveEmpty, "progress", NULL, 0, 4096, NULL, NULL) == 1 && !saveEmpty.failed,
          "optional: SAVE with 0 bytes omits chunk");

    XgState verifyEmpty = {.mode = MODE_VERIFY, .part = "libc"};
    stateChunkBegin(&verifyEmpty.in, saveEmpty.out, saveEmpty.size);
    xgStateIo(&verifyEmpty, "seed", &loadedMarker, sizeof loadedMarker);
    verifyEmpty.part = "achievements";
    size_t gotSize = 99;
    check(xgStateOptionalIo(&verifyEmpty, "progress", NULL, 0, 4096, NULL, &gotSize) == 1 && !verifyEmpty.failed &&
              gotSize == 0 && verifyEmpty.in.pos == saveEmpty.size,
          "optional: VERIFY accepts older state with absent trailing chunk");

    XgState loadEmpty = {.mode = MODE_LOAD, .part = "libc"};
    stateChunkBegin(&loadEmpty.in, saveEmpty.out, saveEmpty.size);
    xgStateIo(&loadEmpty, "seed", &loadedMarker, sizeof loadedMarker);
    loadEmpty.part = "achievements";
    uint8_t* loadedData = NULL;
    gotSize = 99;
    check(xgStateOptionalIo(&loadEmpty, "progress", NULL, 0, 4096, &loadedData, &gotSize) == 1 && !loadEmpty.failed &&
              loadedMarker == marker && loadedData == NULL && gotSize == 0 && loadEmpty.in.pos == saveEmpty.size,
          "optional: LOAD accepts older state with absent trailing chunk");
    free(saveEmpty.out);

    /* 2. Present optional chunk round-trips via body and via rewind chunk list. */
    XgState saveFull = {.mode = MODE_SAVE, .part = "libc"};
    xgStateIo(&saveFull, "seed", &marker, sizeof marker);
    saveFull.part = "achievements";
    check(xgStateOptionalIo(&saveFull, "progress", payload, sizeof payload, 4096, NULL, NULL) == 1 && !saveFull.failed,
          "optional: SAVE with payload writes chunk");

    XgState verifyFull = {.mode = MODE_VERIFY, .part = "libc"};
    stateChunkBegin(&verifyFull.in, saveFull.out, saveFull.size);
    xgStateIo(&verifyFull, "seed", &loadedMarker, sizeof loadedMarker);
    verifyFull.part = "achievements";
    gotSize = 0;
    check(xgStateOptionalIo(&verifyFull, "progress", NULL, 0, 4096, NULL, &gotSize) == 1 && !verifyFull.failed &&
              gotSize == sizeof payload && verifyFull.in.pos == saveFull.size,
          "optional: VERIFY reads present chunk size");

    /* Oversized optional chunk is refused cleanly. */
    XgState verifyTooBig = {.mode = MODE_VERIFY, .part = "libc"};
    stateChunkBegin(&verifyTooBig.in, saveFull.out, saveFull.size);
    xgStateIo(&verifyTooBig, "seed", &loadedMarker, sizeof loadedMarker);
    verifyTooBig.part = "achievements";
    check(xgStateOptionalIo(&verifyTooBig, "progress", NULL, 0, 4, NULL, &gotSize) == 0 && verifyTooBig.failed,
          "optional: VERIFY rejects chunk larger than maxSize");

    XgState loadFull = {.mode = MODE_LOAD, .part = "libc"};
    stateChunkBegin(&loadFull.in, saveFull.out, saveFull.size);
    loadedMarker = 0;
    xgStateIo(&loadFull, "seed", &loadedMarker, sizeof loadedMarker);
    loadFull.part = "achievements";
    loadedData = NULL;
    gotSize = 0;
    check(xgStateOptionalIo(&loadFull, "progress", NULL, 0, 4096, &loadedData, &gotSize) == 1 && !loadFull.failed &&
              loadedMarker == marker && loadedData != NULL && gotSize == sizeof payload &&
              memcmp(loadedData, payload, sizeof payload) == 0 && loadFull.in.pos == saveFull.size,
          "optional: LOAD restores present chunk bytes");
    free(loadedData);
    free(saveFull.out);

    /* 3. Rewind chunk-list mode (MODE_LIST -> VERIFY/LOAD with chunks != NULL). */
    XgState list = {.mode = MODE_LIST, .part = "libc"};
    xgStateIo(&list, "seed", &marker, sizeof marker);
    list.part = "achievements";
    check(xgStateOptionalIo(&list, "progress", payload, sizeof payload, 4096, NULL, NULL) == 1 && !list.failed &&
              list.listCount == 2,
          "optional: LIST appends optional chunk");
    StateChunkRef refs[2];
    for (int i = 0; i < 2; i++) {
        refs[i].tag = (const char*)list.out + list.list[i].tagOff;
        refs[i].tagLen = list.list[i].tagLen;
        refs[i].data = list.list[i].data != NULL ? list.list[i].data : list.out + list.list[i].dataOff;
        refs[i].size = list.list[i].size;
        refs[i].late = 0;
        refs[i].stable = 1;
    }
    XgState loadList = {.mode = MODE_LOAD, .chunks = refs, .chunkCount = 2, .part = "libc"};
    loadedMarker = 0;
    xgStateIo(&loadList, "seed", &loadedMarker, sizeof loadedMarker);
    loadList.part = "achievements";
    loadedData = NULL;
    gotSize = 0;
    check(xgStateOptionalIo(&loadList, "progress", NULL, 0, 4096, &loadedData, &gotSize) == 1 && !loadList.failed &&
              loadedMarker == marker && loadedData != NULL && gotSize == sizeof payload &&
              memcmp(loadedData, payload, sizeof payload) == 0 && loadList.chunk == 2,
          "optional: chunk-list LOAD restores optional chunk");
    free(loadedData);

    /* Chunk-list LOAD with only 1 chunk (optional absent) also succeeds cleanly. */
    XgState loadShort = {.mode = MODE_LOAD, .chunks = refs, .chunkCount = 1, .part = "libc"};
    loadedMarker = 0;
    xgStateIo(&loadShort, "seed", &loadedMarker, sizeof loadedMarker);
    loadShort.part = "achievements";
    loadedData = NULL;
    gotSize = 99;
    check(xgStateOptionalIo(&loadShort, "progress", NULL, 0, 4096, &loadedData, &gotSize) == 1 && !loadShort.failed &&
              loadedMarker == marker && loadedData == NULL && gotSize == 0 && loadShort.chunk == 1,
          "optional: chunk-list LOAD accepts absent optional chunk");
    free(list.out);
    free(list.list);
}

int main(void) {
    chunks();
    savedLength();
    wrongLengthSize();
    savedStackBounds();
    libcSeedRoundTrip();
    optionalBlobRoundTrip();
    backReferences();
    distanceEightTail();
    pinnedStream();
    blockBoundary();
    malformedFraming();
    roundTrip("empty", (const uint8_t*)"", 0, 0);
    roundTrip("one", (const uint8_t*)"x", 1, 0);
    roundTrip("short", (const uint8_t*)"abcabcabcabcabcabcabc", 21, 0);

    size_t n = 17u << 20;
    uint8_t* mem = calloc(n, 1);
    /* Memory-like: zero pages, small structures repeated with variation,
     * random runs (packed data), long equal runs. */
    for (size_t at = 0; at < n;) {
        size_t len = 64 + next() % 8192;
        int kind = (int)(next() % 6);
        if (at + len > n) len = n - at;
        if (kind == 0) {
            for (size_t i = 0; i < len; i++) mem[at + i] = (uint8_t)next();
        } else if (kind == 1) {
            for (size_t i = 0; i < len; i++) mem[at + i] = (uint8_t)((i * 7) ^ (i >> 5));
        } else if (kind == 2) {
            memset(mem + at, 0x80, len);
        } else if (kind == 3 && at > 70000) {
            memmove(mem + at, mem + at - 1000 - next() % 60000, len);
        }
        at += len;
    }
    roundTrip("memory", mem, n, 1);
    memset(mem, 0, n);
    roundTrip("zeros", mem, n, 1);
    for (size_t i = 0; i < n; i++) mem[i] = (uint8_t)next();
    roundTrip("random", mem, 3u << 20, 1);
    for (size_t i = 0; i < 4096; i++) mem[i] = (uint8_t)(i % 3);
    roundTrip("period3", mem, 4096, 0);

    /* The hash: deterministic, sensitive to every byte and the length. */
    uint64_t h = stateHash(mem, 1000, 1);
    check(h == stateHash(mem, 1000, 1), "hash deterministic");
    mem[999] ^= 1;
    check(h != stateHash(mem, 1000, 1), "hash sees the last byte");
    check(stateHash(mem, 1000, 1) != stateHash(mem, 999, 1), "hash sees the length");
    check(stateHash(mem, 1000, 1) != stateHash(mem, 1000, 2), "hash sees the seed");
    static const uint8_t bytes[41] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
        16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
        32, 33, 34, 35, 36, 37, 38, 39, 40,
    };
    const uint64_t seed = 1;
    /* This value pins the on-disk checksum format. Changing it breaks existing save bodies. */
    check(stateHash(bytes, 41, seed) == 0x245ab6bd1de25dd5ull,
          "hash: fixed 41-byte vector gives the pinned value");
    /* Streaming StateHasher must equal one-shot stateHash across arbitrary chunk splits. */
    for (size_t len = 0; len <= 100; len++) {
        uint64_t want = stateHash(mem, len, seed);
        static const size_t steps[] = {1, 3, 7, 15, 31, 32, 33, 64};
        for (size_t s = 0; s < sizeof steps / sizeof steps[0]; s++) {
            StateHasher hs;
            stateHashBegin(&hs, seed);
            for (size_t off = 0; off < len; off += steps[s]) {
                size_t take = len - off < steps[s] ? len - off : steps[s];
                stateHashUpdate(&hs, mem + off, take);
            }
            check(stateHashFinish(&hs) == want, "streaming StateHasher matches one-shot stateHash");
        }
    }
    free(mem);
    if (failures == 0) {
        printf("statecodectest: all checks passed\n");
    }
    return failures != 0;
}
