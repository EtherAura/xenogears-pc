/*
 * The movie stream's state (port/src/cd/stream.c) taken out and put back, no
 * disc: a world of its own (streamPartInit/streamPartSwap, as cd/world.c's
 * cdWorldSwap uses them) holds no ring, so nothing is handed out, nothing is
 * freed and a sector leaves the game's ring alone, and swapping back hands
 * out the frame as before; and the save-state hook (streamStateIo) lists the
 * stream's 16 statics, whose bytes, saved mid-frame and put back with the
 * ring, let the stream go on from where it was saved. Run:
 *
 *   cmake --build <build> --target cd_streamworldtest && <build>/cd_streamworldtest
 *
 * The stubbed drive is cd_streamtest's: one sector at a time through
 * driveReadFifo, a 32-byte STR header the test makes up and 2016 data bytes
 * of a pattern of the frame and sector, served by calling the ready callback
 * CdRead2 installs as the drive's interrupt would.
 */

#include "common.h"
#include "psyq.h"
#include "video_player/video_player.h"
#include "cd/cd_internal.h"
#include "system/savestate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#include "test/check.h"

enum {
    HEADER = 32,
    DATA = 2016,
    SLOT = HEADER + DATA,
    SLOTS = 8,
    MAGIC = 0x0160,
    TYPE = 0x8001, /* bits 10-14: 0, the type StSetStream asks for */
    MAX_VARS = 32,
    STREAM_VARS = 16,
};

/* ---- the stubbed drive ---- */

static unsigned char sector[HEADER + DATA];
static int sectorPos;
static int fifoReads; /* driveReadFifo calls since the last feed */
static CdlCB readyCallback;

static unsigned char dataByte(int frame, int sec, int j) {
    return j < 4 ? 0 : (unsigned char)(j * 7 + sec * 13 + frame * 29 + 1);
}

static void put16(unsigned char* p, unsigned v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void put32(unsigned char* p, unsigned v) {
    put16(p, v & 0xFFFF);
    put16(p + 2, v >> 16);
}

/* One sector of a frame arrives: sec of nSectors, frame number frame. */
static void feed(int frame, int sec, int nSectors) {
    memset(sector, 0, sizeof sector);
    put16(sector + 0, MAGIC);
    put16(sector + 2, TYPE);
    put16(sector + 4, (unsigned)sec);
    put16(sector + 6, (unsigned)nSectors);
    put32(sector + 8, (unsigned)frame);
    for (int j = 0; j < DATA; j++) {
        sector[HEADER + j] = dataByte(frame, sec, j);
    }
    sectorPos = 0;
    fifoReads = 0;
    if (readyCallback != NULL) {
        readyCallback(1, NULL);
    }
}

void driveReadFifo(void* dst, int bytes) {
    if (sectorPos + bytes > (int)sizeof sector) {
        fprintf(stderr, "driveReadFifo: %d bytes past the sector\n", sectorPos + bytes - (int)sizeof sector);
        exit(1);
    }
    memcpy(dst, sector + sectorPos, (size_t)bytes);
    sectorPos += bytes;
    fifoReads++;
}

s32 CdReady(s32 mode, u8* result) {
    (void)mode;
    memset(result, 0, 8);
    return 1; /* data ready, no seek error */
}

s32 CdControl(u8 com, u8* param, u8* result) {
    (void)com;
    (void)param;
    (void)result;
    return 1;
}

void* CdDataCallback(void* func) {
    (void)func;
    return NULL;
}

CdlCB CdReadyCallback(CdlCB func) {
    CdlCB old = readyCallback;
    readyCallback = func;
    return old;
}

CdlLOC* CdIntToPos(s32 i, CdlLOC* p) {
    memset(p, 0, sizeof *p);
    p->sector = (u8)i;
    return p;
}

s32 CdPosToInt(CdlLOC* p) {
    return p->sector;
}

void hwSafePoint(void) {
}

/* ---- the save-state hook, recorded ---- */

static int vars;
static const char* varTag[MAX_VARS];
static void* varPtr[MAX_VARS];
static size_t varSize[MAX_VARS];

void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    if (vars < MAX_VARS) {
        varTag[vars] = tag;
        varPtr[vars] = p;
        varSize[vars] = n;
    }
    vars++;
}

static void listVars(void) {
    vars = 0;
    streamStateIo(NULL);
}

/* The recorded variable named tag, -1 if none. */
static int findVar(const char* tag) {
    for (int i = 0; i < vars && i < MAX_VARS; i++) {
        if (strcmp(varTag[i], tag) == 0) {
            return i;
        }
    }
    return -1;
}

static int intVar(const char* tag) {
    int i = findVar(tag);
    return i < 0 ? -12345 : *(int*)varPtr[i];
}

/* ---- the ring ---- */

static u32 memory[SLOTS * SLOT / 4];
static int framesReady, streamEnds;

static void onFrame(void) {
    framesReady++;
}

static void onEnd(void) {
    streamEnds++;
}

static void start(void) {
    memset(memory, 0xEE, sizeof memory);
    StSetRing(memory, SLOTS);
    StSetStream(0, 0, 100, onFrame, onEnd);
    CdRead2(0x100); /* the ring, 800h-byte sectors */
    framesReady = streamEnds = 0;
}

static unsigned char* bytes(void) {
    return (unsigned char*)memory;
}

static unsigned slotState(int i) {
    const unsigned char* h = bytes() + i * HEADER;
    return h[0] | h[1] << 8;
}

static u32* slotData(int i) {
    return (u32*)(bytes() + SLOTS * HEADER + i * DATA);
}

static int frameBad(const u32* addr, int frame, int nSectors) {
    const unsigned char* d = (const unsigned char*)addr;
    for (int s = 0; s < nSectors; s++) {
        for (int j = 0; j < DATA; j++) {
            if (d[s * DATA + j] != dataByte(frame, s, j)) {
                return s * DATA + j;
            }
        }
    }
    return -1;
}

static unsigned headerFrame(const u32* header) {
    const unsigned char* h = (const unsigned char*)header;
    return h[8] | h[9] << 8 | (unsigned)h[10] << 16 | (unsigned)h[11] << 24;
}

/* StGetNext hands out frame `frame` of nSectors at slot `at`, and StFreeRing takes it back. */
static int expectFrame(int frame, int nSectors, int at) {
    u32* addr = NULL;
    u32* header = NULL;
    CHECK(StGetNext(&addr, &header) == 0);
    EXPECTF(addr == slotData(at), "frame %d", frame);
    EXPECTF(header == (u32*)(bytes() + at * HEADER), "frame %d", frame);
    EXPECTF(headerFrame(header) == (unsigned)frame, "frame %d: header says %u", frame, headerFrame(header));
    int bad = frameBad(addr, frame, nSectors);
    EXPECTF(bad < 0, "frame %d: byte %d", frame, bad);
    EXPECT(StFreeRing(addr) == 0);
    return 0;
}

static int nothingReady(void) {
    u32* addr = NULL;
    u32* header = NULL;
    return StGetNext(&addr, &header) != 0;
}

/* ---- cases ---- */

static unsigned char ringCopy[sizeof memory];

/* (a) A fresh world has no ring; swapping back gives the game's ring and its
 * ready frame as they were. */
static int testWorldSwap(void) {
    start();
    feed(1, 0, 3);
    feed(1, 1, 3);
    feed(1, 2, 3);
    CHECK(framesReady == 1);
    CHECK(slotState(0) == 2);
    memcpy(ringCopy, memory, sizeof memory);

    size_t size = streamPartSize();
    CHECK(size > 0);
    unsigned char* blob = malloc(size);
    CHECK(blob != NULL);
    memset(blob, 0x5A, size);
    streamPartInit(blob);
    streamPartSwap(blob); /* into the new world */

    u32* addr = slotData(0);
    u32* header = NULL;
    EXPECT(StGetNext(&addr, &header) == 1);
    EXPECT(addr == slotData(0) && header == NULL); /* nothing written */
    EXPECT(StFreeRing(slotData(0)) == 1);
    feed(2, 0, 3);
    EXPECT(fifoReads == 0); /* the sector is not read: no ring */
    EXPECT(framesReady == 1);
    EXPECT(memcmp(ringCopy, memory, sizeof memory) == 0);

    streamPartSwap(blob); /* back */
    EXPECT(memcmp(ringCopy, memory, sizeof memory) == 0);
    if (expectFrame(1, 3, 0)) {
        free(blob);
        return 1;
    }
    EXPECT(nothingReady());
    /* The stream goes on where it was: the next frame after frame 1's slots. */
    feed(2, 0, 3);
    feed(2, 1, 3);
    feed(2, 2, 3);
    EXPECT(framesReady == 2);
    if (expectFrame(2, 3, 3)) {
        free(blob);
        return 1;
    }

    /* The other world, swapped out, held no ring all along. */
    streamPartSwap(blob);
    EXPECT(nothingReady());
    streamPartSwap(blob);
    free(blob);
    EXPECT(streamEnds == 0);
    return 0;
}

/* (b) streamStateIo's list, and a stream saved mid-frame and put back. */
static int testStateIo(void) {
    start();
    listVars();
    CHECK(vars == STREAM_VARS);

    /* Each static by name, with its type's size. */
    static const struct {
        const char* tag;
        size_t size;
    } want[STREAM_VARS] = {
        { "ring", sizeof(void*) },
        { "ringSize", sizeof(u32) },
        { "writeSlot", sizeof(int) },
        { "frameStart", sizeof(int) },
        { "readSlot", sizeof(int) },
        { "expectSector", sizeof(int) },
        { "frameNumber", sizeof(u32) },
        { "startFrame", sizeof(u32) },
        { "endFrame", sizeof(u32) },
        { "masked", sizeof(int) },
        { "typeBits", sizeof(int) },
        { "frameCallback", sizeof(void (*)(void)) },
        { "endCallback", sizeof(void (*)(void)) },
        { "headerless", sizeof(int) },
        { "lastLoc", sizeof(CdlLOC) },
        { "lastFrame", sizeof(u32) },
    };
    size_t wantSum = 0;
    size_t sum = 0;
    for (int i = 0; i < STREAM_VARS; i++) {
        wantSum += want[i].size;
        sum += varSize[i];
        int at = findVar(want[i].tag);
        EXPECTF(at >= 0, "%s missing", want[i].tag);
        if (at >= 0) {
            EXPECTF(varSize[at] == want[i].size, "%s: %zu bytes", want[i].tag, varSize[at]);
        }
    }
    EXPECTF(sum == wantSum, "%zu bytes, want %zu", sum, wantSum);
    for (int i = 0; i < STREAM_VARS; i++) {
        for (int j = i + 1; j < STREAM_VARS; j++) {
            const unsigned char* a = varPtr[i];
            const unsigned char* b = varPtr[j];
            EXPECTF(a != b, "%s and %s", varTag[i], varTag[j]);
            EXPECTF(a + varSize[i] <= b || b + varSize[j] <= a, "%s and %s overlap", varTag[i], varTag[j]);
        }
    }
    int ringAt = findVar("ring");
    CHECK(ringAt >= 0);
    EXPECT(*(void**)varPtr[ringAt] == (void*)memory);
    EXPECT(*(u32*)varPtr[findVar("ringSize")] == SLOTS);

    /* Frame 1 (4 sectors) half in: save the statics and the ring. */
    feed(1, 0, 4);
    feed(1, 1, 4);
    CHECK(framesReady == 0);
    CHECK(intVar("writeSlot") == 2 && intVar("expectSector") == 2);
    static unsigned char saved[MAX_VARS][16];
    for (int i = 0; i < STREAM_VARS; i++) {
        CHECK(varSize[i] <= sizeof saved[i]);
        memcpy(saved[i], varPtr[i], varSize[i]);
    }
    memcpy(ringCopy, memory, sizeof memory);

    /* The stream goes on: frame 1 completes, frame 2 begins. */
    feed(1, 2, 4);
    feed(1, 3, 4);
    feed(2, 0, 3);
    CHECK(framesReady == 1);
    CHECK(intVar("writeSlot") == 5 && intVar("frameStart") == 4);

    /* Put back what was saved (the ring is the game's heap, saved with it). */
    for (int i = 0; i < STREAM_VARS; i++) {
        memcpy(varPtr[i], saved[i], varSize[i]);
    }
    memcpy(memory, ringCopy, sizeof memory);
    framesReady = 0;
    EXPECT(intVar("writeSlot") == 2 && intVar("frameStart") == 0 && intVar("expectSector") == 2);
    EXPECT(nothingReady());

    /* As from the save: the frame completes after its last two sectors, not before. */
    feed(1, 2, 4);
    EXPECT(framesReady == 0);
    EXPECT(nothingReady());
    feed(1, 3, 4);
    EXPECT(framesReady == 1);
    EXPECT(slotState(0) == 2);
    if (expectFrame(1, 4, 0)) {
        return 1;
    }
    EXPECT(nothingReady());
    feed(2, 0, 3);
    feed(2, 1, 3);
    feed(2, 2, 3);
    EXPECT(framesReady == 2);
    if (expectFrame(2, 3, 4)) {
        return 1;
    }
    EXPECT(streamEnds == 0);
    return 0;
}

int main(void) {
    int status = testWorldSwap();
    status |= testStateIo();
    printf("cd_streamworldtest: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
