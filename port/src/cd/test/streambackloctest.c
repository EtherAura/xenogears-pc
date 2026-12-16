/*
 * The movie stream's header-ful sectors and StGetBackloc (port/src/cd/stream.c)
 * on synthetic sectors, no disc. With CdRead2(0x120) each sector comes with
 * the CD header in front: stream.c reads its 4-byte position into the slot's
 * m1C_loc and skips the next 8 bytes before the STR header; when a frame is
 * whole, the frame's first slot gives its position and frame number to
 * StGetBackloc (LIBCD C_004: data_ready_callback, StGetBackloc), which hands
 * out the sector after that position. With CdRead2(0x100) (800h-byte
 * sectors) StGetBackloc says -1 and writes nothing. Run:
 *
 *   cmake --build <build> --target cd_streambackloctest && <build>/cd_streambackloctest
 *
 * The stubbed drive serves one sector at a time through driveReadFifo: with
 * the header, a 4-byte position, 8 filler bytes, the 32-byte STR header and
 * 2016 data bytes (2060 in all); without it, the last two only. The position
 * is a plain sector count: the CdlLOC's four bytes (minute, second, sector,
 * track) are the count's bytes, low first, and the CdPosToInt/CdIntToPos
 * stubs read and write it so, so that N + 1 carries across bytes as an
 * integer would.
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
    LOC = 4,
    FILLER = 8,
    PREFIX = LOC + FILLER, /* what stream.c consumes before the STR header */
    HEADER = 32,
    DATA = 2016,
    SECTOR = PREFIX + HEADER + DATA, /* 2060 */
    SLOT = HEADER + DATA,
    MAX_SLOTS = 8,
    MAGIC = 0x0160,
    TYPE = 0x8001, /* bits 10-14: 0, the type StSetStream asks for */
    FILL = 0xA5,   /* the filler: data that took it would fail the pattern */
};

/* ---- the stubbed drive ---- */

static unsigned char sector[SECTOR];
static int sectorLen;
static int sectorPos;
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

static unsigned get32(const unsigned char* p) {
    return p[0] | p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

static unsigned locCount(const CdlLOC* l) {
    return get32((const unsigned char*)l);
}

/* One sector of a frame arrives, at position pos when withLoc. */
static void feed(int withLoc, unsigned pos, int frame, int sec, int nSectors) {
    memset(sector, 0, sizeof sector);
    unsigned char* h = sector;
    if (withLoc) {
        put32(sector, pos);
        memset(sector + LOC, FILL, FILLER);
        h += PREFIX;
    }
    put16(h + 0, MAGIC);
    put16(h + 2, TYPE);
    put16(h + 4, (unsigned)sec);
    put16(h + 6, (unsigned)nSectors);
    put32(h + 8, (unsigned)frame);
    for (int j = 0; j < DATA; j++) {
        h[HEADER + j] = dataByte(frame, sec, j);
    }
    sectorLen = (int)(h + HEADER + DATA - sector);
    sectorPos = 0;
    if (readyCallback != NULL) {
        readyCallback(1, NULL);
    }
}

static int sectorsWhole; /* sectors read to their last byte, no more */

static void feedFrame(int withLoc, unsigned pos, int frame, int nSectors) {
    for (int s = 0; s < nSectors; s++) {
        feed(withLoc, pos + (unsigned)s, frame, s, nSectors);
        sectorsWhole += sectorPos == sectorLen;
    }
}

void driveReadFifo(void* dst, int bytes) {
    if (sectorPos + bytes > sectorLen) {
        fprintf(stderr, "driveReadFifo: %d bytes past the sector\n", sectorPos + bytes - sectorLen);
        exit(1);
    }
    memcpy(dst, sector + sectorPos, (size_t)bytes);
    sectorPos += bytes;
}

s32 CdReady(s32 mode, u8* result) {
    (void)mode;
    memset(result, 0, 8);
    return 1;
}

static int lastMode = -1;

s32 CdControl(u8 com, u8* param, u8* result) {
    (void)result;
    if (com == CDC_SETMODE && param != NULL) {
        lastMode = param[0];
    }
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
    put32((unsigned char*)p, (unsigned)i);
    return p;
}

s32 CdPosToInt(CdlLOC* p) {
    return (s32)locCount(p);
}

void hwSafePoint(void) {
}

void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    (void)tag;
    (void)p;
    (void)n;
}

/* ---- the ring ---- */

static u32 memory[MAX_SLOTS * SLOT / 4];
static int framesReady;

static void onFrame(void) {
    framesReady++;
}

static void start(s32 mode) {
    memset(memory, 0, sizeof memory);
    StSetRing(memory, MAX_SLOTS);
    StSetStream(0, 0, 100, onFrame, NULL);
    CdRead2(mode);
    framesReady = 0;
    sectorsWhole = 0;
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

/* StGetNext hands out frame `frame` of nSectors whose header's m1C_loc is pos. */
static int expectFrame(int frame, int nSectors, unsigned pos) {
    u32* addr = NULL;
    u32* header = NULL;
    CHECK(StGetNext(&addr, &header) == 0);
    const unsigned char* h = (const unsigned char*)header;
    EXPECTF(get32(h + 8) == (unsigned)frame, "frame %d: header says %u", frame, get32(h + 8));
    EXPECTF(get32(h + 0x1C) == pos, "frame %d: m1C_loc %#x, not %#x", frame, get32(h + 0x1C), pos);
    int bad = frameBad(addr, frame, nSectors);
    EXPECTF(bad < 0, "frame %d: byte %d", frame, bad);
    EXPECT(StFreeRing(addr) == 0);
    return 0;
}

/* StGetBackloc says frame and the position after pos. */
static int expectBackloc(int frame, unsigned pos) {
    CdlLOC loc;
    memset(&loc, 0x77, sizeof loc);
    s32 got = StGetBackloc(&loc);
    EXPECTF(got == frame, "StGetBackloc %d, not %d", (int)got, frame);
    EXPECTF(locCount(&loc) == pos + 1, "loc %#x, not %#x", locCount(&loc), pos + 1);
    return 0;
}

/* ---- cases ---- */

/* Positions chosen so N + 1 carries out of the low byte (sector) and further. */
enum {
    POS_A = 0x0001FFFEu, /* frame 7: sectors 0x1FFFE..0x20000, back loc 0x1FFFF */
    POS_B = 0x000300FFu, /* frame 9: back loc 0x30100 (carry out of byte 0) */
};

static int testHeaderful(void) {
    start(0x120);
    EXPECT(lastMode == 0x20);
    feedFrame(1, POS_A, 7, 3);
    EXPECT(framesReady == 1);
    EXPECT(sectorsWhole == 3); /* loc, 8 bytes, header and data: all 2060 */
    if (expectFrame(7, 3, POS_A) || expectBackloc(7, POS_A)) {
        return 1;
    }

    feedFrame(1, POS_B, 9, 2);
    EXPECT(framesReady == 2);
    EXPECT(sectorsWhole == 5);
    /* StGetBackloc reports the last whole frame, before it is handed out too. */
    if (expectBackloc(9, POS_B) || expectFrame(9, 2, POS_B)) {
        return 1;
    }

    /* A frame begun but not finished leaves the last whole frame's report. */
    feed(1, 0x500, 11, 0, 3);
    if (expectBackloc(9, POS_B)) {
        return 1;
    }
    return 0;
}

static int testHeaderless(void) {
    /* After a header-ful frame, CdRead2(0x100): StGetBackloc says -1 and
     * leaves loc as it was. */
    start(0x120);
    feedFrame(1, POS_A, 7, 3);
    CHECK(framesReady == 1);
    CdRead2(0x100);
    EXPECT(lastMode == 0x00);

    CdlLOC loc;
    memset(&loc, 0x77, sizeof loc);
    EXPECT(StGetBackloc(&loc) == -1);
    EXPECT(locCount(&loc) == 0x77777777u);

    /* 800h-byte sectors still stream, and StGetBackloc still says -1. */
    start(0x100);
    feedFrame(0, 0, 3, 2);
    EXPECT(framesReady == 1);
    EXPECT(sectorsWhole == 2);
    u32* addr = NULL;
    u32* header = NULL;
    CHECK(StGetNext(&addr, &header) == 0);
    EXPECT(frameBad(addr, 3, 2) < 0);
    EXPECT(StFreeRing(addr) == 0);
    memset(&loc, 0x77, sizeof loc);
    EXPECT(StGetBackloc(&loc) == -1);
    EXPECT(locCount(&loc) == 0x77777777u);
    return 0;
}

int main(void) {
    int status = testHeaderful();
    status |= testHeaderless();
    printf("cd_streambackloctest: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
