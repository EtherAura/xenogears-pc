/*
 * The movie stream's ring (port/src/cd/stream.c) on synthetic sectors, no
 * disc: whole frames handed out in order by StGetNext and given back with
 * StFreeRing, a missed sector dropping its frame, the wrap marker starting a
 * frame again at slot 0, a full ring losing sectors, and frames whose later
 * sectors claim more sectors than their first (or none at all), which must
 * never write past the ring. Run:
 *
 *   cmake --build <build> --target cd_streamtest && <build>/cd_streamtest
 *
 * The stubbed drive serves one sector at a time through driveReadFifo: a
 * 32-byte STR header the test makes up (the magic, a type whose bits 10-14
 * are 0, the sector's number, the frame's sector count, the frame number)
 * and 2016 data bytes of a pattern of the frame and sector. CdRead2 installs
 * stream.c's ready callback, and the test calls it once per sector as the
 * drive's interrupt would. The ring sits at the start of a buffer whose rest
 * is a guard filled with one byte that must stay as it is.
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
    TYPE = 0x8001, /* bits 10-14: 0, the type StSetStream asks for */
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
    if (readyCallback != NULL) {
        readyCallback(1, NULL);
    }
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

void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    if (n == sizeof(int) && strcmp(tag, "writeSlot") == 0) {
        stateWriteSlot = p;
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

/* A ring of n slots, a ReadS stream into it, frames up to endFrame (0: no end). */
static void start(int n, int endFrame) {
    memset(memory, UNTOUCHED, sizeof memory);
    slots = n;
    StSetRing(memory, (u32)n);
    StSetStream(0, 0, (u32)endFrame, onFrame, onEnd);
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

/* Whole frames, in order; one handed out is not handed out again, and is freed once. */
static int testInOrder(void) {
    start(8, 0);
    feedFrame(1, 3);
    EXPECT(framesReady == 1);
    feedFrame(2, 3);
    EXPECT(framesReady == 2);

    u32* addr = NULL;
    u32* header = NULL;
    CHECK(StGetNext(&addr, &header) == 0);
    EXPECT(addr == slotData(0) && headerFrame(header) == 1);
    EXPECT(frameBad(addr, 1, 3) < 0);
    EXPECT(nothingReady()); /* frame 1 is out until it is freed */
    EXPECT(StFreeRing(addr) == 0);
    EXPECT(StFreeRing(addr) != 0);
    EXPECT(slotState(0) == 0 && slotState(1) == 0 && slotState(2) == 0);

    if (expectFrame(2, 3, 3)) {
        return 1;
    }
    EXPECT(nothingReady());
    EXPECT(streamEnds == 0);
    EXPECT(guardUntouched());
    return 0;
}

/* A missed sector, or a sector of another frame, drops the frame being filled. */
static int testMissed(void) {
    start(8, 100);
    feed(1, 0, 3);
    feed(1, 2, 3); /* sector 1 missed */
    EXPECT(framesReady == 0);
    EXPECT(nothingReady());
    EXPECT(slotState(0) == 0 && slotState(1) == 0);
    EXPECT(*stateWriteSlot == 0);

    feed(2, 0, 3);
    feed(3, 1, 3); /* another frame's sector */
    EXPECT(framesReady == 0);
    EXPECT(nothingReady());
    EXPECT(*stateWriteSlot == 0);

    /* The next whole frame goes where the dropped one began. */
    feedFrame(4, 3);
    EXPECT(framesReady == 1);
    if (expectFrame(4, 3, 0)) {
        return 1;
    }
    EXPECT(guardUntouched());
    return 0;
}

/* A frame that does not fit before the ring's end marks its slot (state 1) and
 * starts again at slot 0; StGetNext follows the marker. */
static int testWrap(void) {
    start(8, 100);
    feedFrame(1, 3); /* slots 0-2 */
    feedFrame(2, 3); /* slots 3-5 */
    if (expectFrame(1, 3, 0)) {
        return 1;
    }
    feedFrame(3, 3); /* 2 slots left at 6: to 0-2 */
    EXPECT(framesReady == 3);
    EXPECT(slotState(6) == 1);
    EXPECT(*stateWriteSlot == 3);

    if (expectFrame(2, 3, 3)) {
        return 1;
    }
    if (expectFrame(3, 3, 0)) {
        return 1;
    }
    EXPECT(slotState(6) == 0); /* the marker is cleared with endFrame set */
    EXPECT(nothingReady());
    EXPECT(guardUntouched());
    return 0;
}

/* A full ring loses sectors and keeps the frames it holds. */
static int testFull(void) {
    /* No room at the end, slot 0 not free: frame 3's first sector is lost,
     * the rest dropped as missed. */
    start(8, 100);
    feedFrame(1, 3);
    feedFrame(2, 3);
    feedFrame(3, 3);
    EXPECT(framesReady == 2);
    EXPECT(slotState(6) == 0);
    if (expectFrame(1, 3, 0) || expectFrame(2, 3, 3)) {
        return 1;
    }
    EXPECT(nothingReady());

    /* After a wrap, the slot to write still holds a frame: its sectors are
     * lost, unread, and that frame stays whole. */
    start(8, 100);
    feedFrame(1, 3);
    feedFrame(2, 3);
    if (expectFrame(1, 3, 0)) {
        return 1;
    }
    feedFrame(3, 3); /* wraps to 0-2 */
    EXPECT(*stateWriteSlot == 3);
    feed(4, 0, 3);
    EXPECT(sectorPos == 0);
    feed(4, 1, 3);
    EXPECT(sectorPos == 0);
    EXPECT(framesReady == 3);
    if (expectFrame(2, 3, 3) || expectFrame(3, 3, 0)) {
        return 1;
    }
    EXPECT(nothingReady());
    EXPECT(guardUntouched());
    return 0;
}

/* Later sectors claiming more sectors than the frame's first: the ring's end
 * is never passed, and the stream goes on. */
static int testOverrun(void) {
    start(4, 100);
    feed(1, 0, 2); /* fits: 3 slots after slot 0 */
    for (int s = 1; s < 8; s++) {
        feed(1, s, 9);
    }
    EXPECT(guardUntouched());
    EXPECT(*stateWriteSlot >= 0 && *stateWriteSlot < slots);
    EXPECT(framesReady == 0);
    EXPECT(nothingReady());
    feedFrame(2, 2);
    EXPECT(framesReady == 1);
    if (expectFrame(2, 2, *stateWriteSlot - 2)) {
        return 1;
    }
    EXPECT(guardUntouched());
    return 0;
}

/* A frame none of whose sectors says it is the last (a count of 0). */
static int testNeverEnds(void) {
    start(4, 100);
    for (int s = 0; s < 8; s++) {
        feed(1, s, 0);
    }
    EXPECT(guardUntouched());
    EXPECT(*stateWriteSlot >= 0 && *stateWriteSlot < slots);
    EXPECT(framesReady == 0);
    EXPECT(nothingReady());
    feedFrame(2, 2);
    EXPECT(framesReady == 1);
    if (expectFrame(2, 2, *stateWriteSlot - 2)) {
        return 1;
    }
    EXPECT(guardUntouched());
    return 0;
}

int main(void) {
    streamStateIo(NULL);
    if (stateWriteSlot == NULL) {
        fprintf(stderr, "streamStateIo: no writeSlot\n");
        return 1;
    }
    int status = testInOrder();
    status |= testMissed();
    status |= testWrap();
    status |= testFull();
    status |= testOverrun();
    status |= testNeverEnds();
    printf("cd_streamtest: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
