/*
 * The movie stream's filters (port/src/cd/stream.c) on synthetic sectors, no
 * disc: StSetStream's start frame skipping every sector until that frame comes
 * by, a sector of another type dropped, the end frame dropping its frame and
 * calling the end callback, the end-of-ring marker of a stream without an end
 * frame (state 1, which StGetNext follows to slot 0 and leaves), and
 * StClearRing emptying the ring. The behaviour followed is LIBCD's
 * (src/video_player/psyq/libcd: StCdInterrupt in c_011.c, StGetNext in
 * c_009.c, StClearRing in c_002.c). Run:
 *
 *   cmake --build <build> --target cd_streamfiltertest && <build>/cd_streamfiltertest
 *
 * The stubbed drive is streamtest.c's: one sector at a time through
 * driveReadFifo, a 32-byte STR header the test makes up (the magic, a type,
 * the sector's number, the frame's sector count, the frame number) and 2016
 * data bytes of a pattern of the frame and sector. The ring sits at the start
 * of a buffer whose rest is a guard filled with one byte that must stay as it
 * is.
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

void StClearRing(void);

enum {
    HEADER = 32,
    DATA = 2016,
    SLOT = HEADER + DATA, /* a slot's share of the ring: its header and its data */
    MAX_SLOTS = 8,
    GUARD = 4096,
    UNTOUCHED = 0xEE,
    MAGIC = 0x0160,
    TYPE = 0x8001,       /* bits 10-14: 0, the type StSetStream asks for */
    OTHER_TYPE = 0x8401, /* bits 10-14: 1 */
};

/* ---- the stubbed drive ---- */

static unsigned char sector[HEADER + DATA];
static int sectorPos;
static CdlCB readyCallback;

/* The pattern of a sector's data. Its first bytes are 0, so that a header read
 * from it (as ring[ringSize] would be) looks like a free slot. */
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

/* One sector of a frame arrives: sec of nSectors, frame number frame, of a type. */
static void feedType(int frame, int sec, int nSectors, unsigned type) {
    memset(sector, 0, sizeof sector);
    put16(sector + 0, MAGIC);
    put16(sector + 2, type);
    put16(sector + 4, (unsigned)sec);
    put16(sector + 6, (unsigned)nSectors);
    put32(sector + 8, (unsigned)frame);
    for (int j = 0; j < DATA; j++) {
        sector[HEADER + j] = dataByte(frame, sec, j);
    }
    sectorPos = 0;
    if (readyCallback != NULL) {
        readyCallback(1, NULL);
    }
}

static void feed(int frame, int sec, int nSectors) {
    feedType(frame, sec, nSectors, TYPE);
}

static void feedFrame(int frame, int nSectors) {
    for (int s = 0; s < nSectors; s++) {
        feed(frame, s, nSectors);
    }
}

void driveReadFifo(void* dst, int bytes) {
    if (sectorPos + bytes > (int)sizeof sector) {
        fprintf(stderr, "driveReadFifo: %d bytes past the sector\n", sectorPos + bytes - (int)sizeof sector);
        exit(1);
    }
    memcpy(dst, sector + sectorPos, (size_t)bytes);
    sectorPos += bytes;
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

/* ---- stream.c's state, through its save-state hook ---- */

static int* stateWriteSlot;
static int* stateReadSlot;

void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    if (n == sizeof(int) && strcmp(tag, "writeSlot") == 0) {
        stateWriteSlot = p;
    }
    if (n == sizeof(int) && strcmp(tag, "readSlot") == 0) {
        stateReadSlot = p;
    }
}

/* ---- the ring ---- */

static u32 memory[(MAX_SLOTS * SLOT + GUARD) / 4];
static int slots;
static int framesReady, streamEnds;

static void onFrame(void) {
    framesReady++;
}

static void onEnd(void) {
    streamEnds++;
}

/* A ring of n slots, a ReadS stream into it from startFrame (0: the first)
 * up to endFrame (0: no end). */
static void start(int n, int startFrame, int endFrame) {
    memset(memory, UNTOUCHED, sizeof memory);
    slots = n;
    StSetRing(memory, (u32)n);
    StSetStream(0, (u32)startFrame, (u32)endFrame, onFrame, onEnd);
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

/* Every slot of the ring free. */
static int allFree(void) {
    for (int i = 0; i < slots; i++) {
        if (slotState(i) != 0) {
            return 0;
        }
    }
    return 1;
}

static u32* slotData(int i) {
    return (u32*)(bytes() + slots * HEADER + i * DATA);
}

static int guardUntouched(void) {
    for (size_t i = (size_t)slots * SLOT; i < sizeof memory; i++) {
        if (bytes()[i] != UNTOUCHED) {
            return 0;
        }
    }
    return 1;
}

/* The first data byte of a handed-out frame not of its pattern, -1 if all are. */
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

/* (a) A start frame: every sector before it comes by is dropped, its slot left free. */
static int testStartFrame(void) {
    start(8, 5, 100);
    feedFrame(3, 3);
    feedFrame(4, 3);
    EXPECT(framesReady == 0);
    EXPECT(allFree());
    EXPECT(*stateWriteSlot == 0);
    EXPECT(nothingReady());

    feedFrame(5, 3);
    EXPECT(framesReady == 1);
    if (expectFrame(5, 3, 0)) {
        return 1;
    }
    /* Once the start frame has come by, later frames are taken. */
    feedFrame(6, 3);
    EXPECT(framesReady == 2);
    if (expectFrame(6, 3, 3)) {
        return 1;
    }
    EXPECT(streamEnds == 0);
    EXPECT(guardUntouched());
    return 0;
}

/* (b) A sector whose type (bits 10-14) is not the stream's is dropped. */
static int testType(void) {
    start(8, 0, 100);
    feedType(1, 0, 3, OTHER_TYPE);
    EXPECT(slotState(0) == 0);
    EXPECT(*stateWriteSlot == 0);
    feedType(1, 1, 3, OTHER_TYPE);
    feedType(1, 2, 3, OTHER_TYPE);
    EXPECT(framesReady == 0);
    EXPECT(allFree());
    EXPECT(nothingReady());

    feedFrame(2, 3);
    EXPECT(framesReady == 1);
    if (expectFrame(2, 3, 0)) {
        return 1;
    }
    EXPECT(guardUntouched());
    return 0;
}

/* (c) The end frame's first sector drops it and calls the end callback once;
 * the frames before it are handed out. */
static int testEndFrame(void) {
    start(8, 0, 4);
    feedFrame(1, 2); /* slots 0-1 */
    feedFrame(2, 2); /* slots 2-3 */
    feedFrame(3, 2); /* slots 4-5 */
    EXPECT(framesReady == 3);
    EXPECT(streamEnds == 0);
    feed(4, 0, 2);
    EXPECT(streamEnds == 1);
    EXPECT(slotState(6) == 0);
    EXPECT(*stateWriteSlot == 6);
    feed(4, 1, 2); /* the rest of frame 4: dropped as missed, no second call */
    EXPECT(streamEnds == 1);
    EXPECT(framesReady == 3);
    EXPECT(slotState(6) == 0 && slotState(7) == 0);

    if (expectFrame(1, 2, 0) || expectFrame(2, 2, 2) || expectFrame(3, 2, 4)) {
        return 1;
    }
    EXPECT(nothingReady());
    EXPECT(guardUntouched());
    return 0;
}

/* (d) No end frame: a frame that does not fit before the ring's end marks its
 * slot (state 1) and ends the stream; StGetNext follows the marker to slot 0
 * and leaves it. */
static int testEndOfRing(void) {
    start(8, 0, 0);
    feedFrame(1, 3); /* slots 0-2 */
    feedFrame(2, 3); /* slots 3-5 */
    EXPECT(framesReady == 2);
    feed(3, 0, 3); /* 1 slot after slot 6: no room */
    EXPECT(slotState(6) == 1);
    EXPECT(streamEnds == 1);
    EXPECT(*stateWriteSlot == 6);
    feed(3, 1, 3); /* lost: the marker's slot is not free */
    EXPECT(sectorPos == 0);
    EXPECT(slotState(6) == 1);
    EXPECT(slotState(0) == 2); /* frame 1 not overwritten */
    EXPECT(streamEnds == 1);
    EXPECT(framesReady == 2);

    if (expectFrame(1, 3, 0) || expectFrame(2, 3, 3)) {
        return 1;
    }
    EXPECT(*stateReadSlot == 6);
    EXPECT(nothingReady());
    EXPECT(*stateReadSlot == 0);
    EXPECT(slotState(6) == 1); /* kept without an end frame */
    EXPECT(guardUntouched());
    return 0;
}

/* (e) StClearRing frees every slot, a frame handed out and one being filled
 * too, and the next frame starts at slot 0. */
static int testClearRing(void) {
    start(8, 0, 100);
    feedFrame(1, 2); /* slots 0-1 */
    feedFrame(2, 2); /* slots 2-3 */
    feed(3, 0, 2);   /* slot 4, filling */
    u32* addr = NULL;
    u32* header = NULL;
    CHECK(StGetNext(&addr, &header) == 0); /* frame 1 handed out */
    EXPECT(slotState(0) == 4 && slotState(2) == 2 && slotState(4) == 3);

    StClearRing();
    EXPECT(allFree());
    EXPECT(*stateWriteSlot == 0 && *stateReadSlot == 0);
    EXPECT(nothingReady());

    feed(3, 1, 2); /* the frame being filled is forgotten: dropped as missed */
    EXPECT(framesReady == 2);
    EXPECT(allFree());
    feedFrame(4, 2);
    EXPECT(framesReady == 3);
    if (expectFrame(4, 2, 0)) {
        return 1;
    }
    EXPECT(nothingReady());
    EXPECT(guardUntouched());
    return 0;
}

int main(void) {
    streamStateIo(NULL);
    if (stateWriteSlot == NULL || stateReadSlot == NULL) {
        fprintf(stderr, "streamStateIo: no writeSlot or readSlot\n");
        return 1;
    }
    int status = testStartFrame();
    status |= testType();
    status |= testEndFrame();
    status |= testEndOfRing();
    status |= testClearRing();
    printf("cd_streamfiltertest: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
