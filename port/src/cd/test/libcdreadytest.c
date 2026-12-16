/*
 * LIBCD's ready side (port/src/cd/libcd.c: cdInterrupt's DataReady, DataEnd
 * and DiskError, CdReady, CdGetSector and the deferred data callback, and a
 * world's part through libcdPartInit/libcdPartSwap), no disc. Run:
 *
 *   cmake --build <build> --target cd_libcdreadytest && <build>/cd_libcdreadytest
 *
 * The expected behaviour is the game's own library (src/main/psyq/libcd/bios.c
 * getintr, callback, CD_ready): INT1 is CdlDataReady unless its status has an
 * error bit and the response is longer than one byte (then CdlDiskError);
 * INT4 sets both the data-end and the ready slot, and CD_ready returns the
 * data-end slot first; INT5 sets both the sync and the ready slot; the ready
 * callback runs before the sync callback. The data callback stands for the
 * DMA interrupt of CdGetSector's transfer: inside the CD interrupt handler it
 * follows once the handler returns, outside it is an event on the queue.
 *
 * Interrupts are delivered by calling cdInterrupt directly. The drive is
 * stubbed (driveCommand answers each command with an acknowledge, which only
 * the setup of distinct state for the swap check uses); hwScheduleAt records
 * the event instead of queueing it, and the test fires it by hand.
 */

#include "common.h"
#include "psyq.h"
#include "cd/cd_internal.h"
#include "system/hw.h"
#include "system/savestate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#include "test/check.h"

/* libcd.c; the game's headers do not declare them. */
typedef struct {
    u8 val0;
    u8 val1;
    u8 val2;
    u8 val3;
} CdAudioMix;
s32 CdSync(s32 mode, u8* result);
s32 CdReady(s32 mode, u8* result);
CdlCB CdReadCallback(CdlCB func);
s32 CdMix(CdAudioMix* vol);
s32 CdStatus(void);
s32 CdMode(void);
s32 CdLastCom(void);
CdlLOC* CdLastPos(void);
void cdGetAudioMix(uint8_t atv[4]);

/* CdlIntrResult values (libcd's). */
enum { NOINTR = 0, DATAREADY = 1, COMPLETE = 2, DATAEND = 4, DISKERROR = 5 };

/* ---- the stubbed drive and machine ---- */

static int fifoReads;   /* driveReadFifo calls */
static int fifoBytes;   /* the last one's size */
static double clockNow;

static int scheduled;   /* hwScheduleAt calls */
static HwEvent scheduledFn;
static void* scheduledArg;
static double scheduledAt;
static HwEvent registered[8]; /* HW_EVENT_HANDLER registrations */
static int nRegistered;

static int delivered;   /* slowdownCdDelivered calls */
static int completes;   /* slowdownCdComplete calls */
static int lastComplete;

void driveCommand(uint8_t com, const uint8_t* param, int paramCount) {
    (void)com;
    (void)param;
    (void)paramCount;
    const uint8_t ack[1] = { CDS_MOTOR };
    cdInterrupt(CDI_ACKNOWLEDGE, ack, 1);
}

int drivePoll(void) {
    return 0;
}

int driveOverdue(double slack) {
    (void)slack;
    return 0;
}

void driveReadFifo(void* dst, int bytes) {
    fifoReads++;
    fifoBytes = bytes;
    memset(dst, 0xA5, (size_t)bytes);
}

void driveFlush(void) {
}

double hwNow(void) {
    clockNow += 0.001;
    return clockNow;
}

void hwYield(void) {
}

void hwSafePoint(void) {
}

void hwScheduleAt(double at, HwEvent fn, void* arg) {
    scheduled++;
    scheduledAt = at;
    scheduledFn = fn;
    scheduledArg = arg;
}

void hwEventHandler(HwEvent fn) {
    if (nRegistered < 8) {
        registered[nRegistered] = fn;
    }
    nRegistered++;
}

void slowdownCdDelivered(void) {
    delivered++;
}

void slowdownCdComplete(int status) {
    completes++;
    lastComplete = status;
}

unsigned char portSpuRegisters[0x200];

void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    (void)tag;
    (void)p;
    (void)n;
}

/* ---- the callbacks: one log of what ran, in order ---- */

static char order[32]; /* 'r' ready, 's' sync, 'd' data */
static int nOrder;
static int readyCalls, syncCalls, dataCalls;
static uint8_t readyLastIntr, syncLastIntr;
static uint8_t readyLastResult[8];
static int readerSize;          /* >=0: the ready callback calls CdGetSector(readerBuf, readerSize) */
static int dataCallsInReady;    /* dataCalls just after that CdGetSector */
static u32 readerBuf[16];

static void note(char c) {
    if (nOrder < (int)sizeof order - 1) {
        order[nOrder] = c;
    }
    nOrder++;
}

static void onReady(u8 intr, u8* result) {
    readyCalls++;
    readyLastIntr = intr;
    memcpy(readyLastResult, result, 8);
    note('r');
    if (readerSize >= 0) {
        CdGetSector(readerBuf, readerSize);
        dataCallsInReady = dataCalls;
    }
}

static void onSync(u8 intr, u8* result) {
    (void)result;
    syncCalls++;
    syncLastIntr = intr;
    note('s');
}

static void onData(void) {
    dataCalls++;
    note('d');
}

static void onRead(u8 intr, u8* result) {
    (void)intr;
    (void)result;
}

static void resetLog(void) {
    memset(order, 0, sizeof order);
    nOrder = 0;
    readyCalls = syncCalls = dataCalls = 0;
    readyLastIntr = syncLastIntr = 0xFF;
    readerSize = -1;
    dataCallsInReady = -1;
    fifoReads = 0;
    fifoBytes = -1;
    scheduled = 0;
    scheduledFn = NULL;
    scheduledArg = (void*)1;
    delivered = 0;
    completes = 0;
    lastComplete = -1;
}

/* Empty the ready and sync slots. */
static void drain(void) {
    while (CdReady(1, NULL) != NOINTR) {
    }
    CdSync(1, NULL);
}

/* ---- cases ---- */

/* INT1 with {0x01}: the error bit of a one-byte response is ignored, the
 * ready callback sees CdlDataReady and its result; with {0x01,0x40} it is
 * CdlDiskError. Neither runs the sync callback. */
static int testDataReady(void) {
    drain();
    resetLog();
    const uint8_t one[1] = { CDS_ERROR };
    cdInterrupt(CDI_DATAREADY, one, 1);
    EXPECTF(readyCalls == 1, "ready callback %d times", readyCalls);
    EXPECTF(readyLastIntr == DATAREADY, "one byte: intr %d", readyLastIntr);
    EXPECT(readyLastResult[0] == CDS_ERROR && readyLastResult[1] == 0);
    EXPECTF(syncCalls == 0, "sync callback %d times", syncCalls);
    EXPECTF(CdStatus() == CDS_ERROR, "status %02X", (int)CdStatus());
    EXPECTF(delivered == 1, "slowdownCdDelivered %d times", delivered);
    EXPECTF(completes == 0, "slowdownCdComplete %d times", completes);
    u8 result[8];
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdReady(1, result) == DATAREADY, "CdReady after one byte");
    EXPECT(result[0] == CDS_ERROR && result[1] == 0 && result[7] == 0);
    EXPECTF(CdReady(1, NULL) == NOINTR, "CdReady again");

    resetLog();
    const uint8_t two[2] = { CDS_ERROR, 0x40 };
    cdInterrupt(CDI_DATAREADY, two, 2);
    EXPECTF(readyCalls == 1, "ready callback %d times", readyCalls);
    EXPECTF(readyLastIntr == DISKERROR, "two bytes: intr %d", readyLastIntr);
    EXPECT(readyLastResult[0] == CDS_ERROR && readyLastResult[1] == 0x40);
    EXPECTF(syncCalls == 0, "sync callback %d times", syncCalls);
    EXPECTF(delivered == 0, "slowdownCdDelivered %d times for a DiskError", delivered);
    EXPECTF(CdReady(1, NULL) == DISKERROR, "CdReady after two bytes");

    /* Two bytes without an error bit are CdlDataReady. */
    resetLog();
    const uint8_t fine[2] = { CDS_MOTOR | CDS_READ, 0x40 };
    cdInterrupt(CDI_DATAREADY, fine, 2);
    EXPECTF(readyLastIntr == DATAREADY, "two clean bytes: intr %d", readyLastIntr);
    EXPECTF(delivered == 1, "slowdownCdDelivered %d times", delivered);
    EXPECTF(CdReady(1, NULL) == DATAREADY, "CdReady after two clean bytes");
    return 0;
}

/* INT4: the ready callback sees CdlDataEnd; CdReady(1) returns 4 from the
 * data-end slot (its result), then 4 from the ready slot, then 0. */
static int testDataEnd(void) {
    drain();
    resetLog();
    const uint8_t end[2] = { CDS_MOTOR, 0x77 };
    cdInterrupt(CDI_DATAEND, end, 2);
    EXPECTF(readyCalls == 1, "ready callback %d times", readyCalls);
    EXPECTF(readyLastIntr == DATAEND, "intr %d", readyLastIntr);
    EXPECTF(syncCalls == 0, "sync callback %d times", syncCalls);
    EXPECTF(delivered == 0, "slowdownCdDelivered %d times for a DataEnd", delivered);
    EXPECTF(completes == 0, "slowdownCdComplete %d times", completes);
    u8 result[8];
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdReady(1, result) == DATAEND, "first CdReady");
    EXPECT(result[0] == CDS_MOTOR && result[1] == 0x77 && result[2] == 0);
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdReady(1, result) == DATAEND, "second CdReady");
    EXPECT(result[0] == CDS_MOTOR && result[1] == 0x77 && result[2] == 0);
    EXPECTF(CdReady(1, NULL) == NOINTR, "third CdReady");

    /* A DataReady after the DataEnd: the data-end slot still comes first. */
    resetLog();
    cdInterrupt(CDI_DATAEND, end, 2);
    const uint8_t ready[1] = { CDS_MOTOR | CDS_READ };
    cdInterrupt(CDI_DATAREADY, ready, 1);
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdReady(1, result) == DATAEND, "data end first");
    EXPECT(result[1] == 0x77);
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdReady(1, result) == DATAREADY, "then the ready slot's DataReady");
    EXPECT(result[0] == (CDS_MOTOR | CDS_READ));
    EXPECTF(CdReady(1, NULL) == NOINTR, "then nothing");
    return 0;
}

/* INT5: sync and ready slots are both CdlDiskError; the ready callback runs
 * before the sync callback; the slowdown replay sees the completion. */
static int testDiskError(void) {
    drain();
    resetLog();
    const uint8_t err[2] = { CDS_ERROR | CDS_MOTOR, 0x20 };
    cdInterrupt(CDI_DISKERROR, err, 2);
    EXPECTF(readyCalls == 1 && readyLastIntr == DISKERROR, "ready %d times, intr %d", readyCalls, readyLastIntr);
    EXPECTF(syncCalls == 1 && syncLastIntr == DISKERROR, "sync %d times, intr %d", syncCalls, syncLastIntr);
    EXPECTF(strcmp(order, "rs") == 0, "order %s", order);
    EXPECTF(completes == 1 && lastComplete == DISKERROR, "slowdownCdComplete %d times (%d)", completes,
            lastComplete);
    EXPECTF(delivered == 0, "slowdownCdDelivered %d times", delivered);
    u8 result[8];
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdSync(1, result) == DISKERROR, "CdSync");
    EXPECT(result[0] == (CDS_ERROR | CDS_MOTOR) && result[1] == 0x20);
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdReady(1, result) == DISKERROR, "CdReady");
    EXPECT(result[0] == (CDS_ERROR | CDS_MOTOR) && result[1] == 0x20);
    EXPECTF(CdReady(1, NULL) == NOINTR, "CdReady again");
    EXPECTF(CdSync(1, NULL) == COMPLETE, "CdSync again (the completed state)");
    return 0;
}

/* CdGetSector inside the ready callback: the FIFO is read at once, the data
 * callback runs after the ready callback returns (and after the sync
 * callback), exactly once, and nothing is put on the event queue. */
static int testGetSectorInHandler(void) {
    drain();
    resetLog();
    readerSize = 4;
    const uint8_t ready[1] = { CDS_MOTOR | CDS_READ };
    cdInterrupt(CDI_DATAREADY, ready, 1);
    EXPECTF(fifoReads == 1 && fifoBytes == 16, "FIFO read %d times, %d bytes", fifoReads, fifoBytes);
    EXPECTF(dataCallsInReady == 0, "data callback ran %d times inside the ready callback", dataCallsInReady);
    EXPECTF(dataCalls == 1, "data callback %d times", dataCalls);
    EXPECTF(strcmp(order, "rd") == 0, "order %s", order);
    EXPECTF(scheduled == 0, "hwScheduleAt %d times inside the handler", scheduled);

    /* The next interrupt without a CdGetSector runs no data callback. */
    resetLog();
    cdInterrupt(CDI_DATAREADY, ready, 1);
    EXPECTF(readyCalls == 1 && dataCalls == 0, "ready %d, data %d", readyCalls, dataCalls);

    /* INT5 with a CdGetSector in the ready callback: data after sync. */
    resetLog();
    readerSize = 2;
    const uint8_t err[1] = { CDS_ERROR };
    cdInterrupt(CDI_DISKERROR, err, 1);
    EXPECTF(strcmp(order, "rsd") == 0, "order %s", order);
    EXPECTF(dataCalls == 1, "data callback %d times", dataCalls);
    EXPECTF(fifoBytes == 8, "%d bytes", fifoBytes);

    /* Size 0 reads nothing, the data callback still follows. */
    resetLog();
    readerSize = 0;
    cdInterrupt(CDI_DATAREADY, ready, 1);
    EXPECTF(fifoReads == 0, "FIFO read %d times", fifoReads);
    EXPECTF(dataCalls == 1, "data callback %d times", dataCalls);

    /* No data callback set: none runs, and the pending DMA does not carry
     * over to the next interrupt. */
    resetLog();
    readerSize = 4;
    EXPECT(CdDataCallback(NULL) == (void*)onData);
    cdInterrupt(CDI_DATAREADY, ready, 1);
    EXPECT(CdDataCallback((void*)onData) == NULL);
    readerSize = -1;
    cdInterrupt(CDI_DATAREADY, ready, 1);
    EXPECTF(dataCalls == 0, "data callback %d times", dataCalls);
    drain();
    return 0;
}

/* CdGetSector outside a handler: the data callback is an event at hwNow,
 * on dmaEvent (a registered handler); it runs when the event fires, once. */
static int testGetSectorOutside(void) {
    resetLog();
    u32 buf[8];
    EXPECT(CdGetSector(buf, 8) == 1);
    EXPECTF(fifoReads == 1 && fifoBytes == 32, "FIFO read %d times, %d bytes", fifoReads, fifoBytes);
    EXPECTF(scheduled == 1, "hwScheduleAt %d times", scheduled);
    EXPECTF(dataCalls == 0, "data callback ran %d times before the event", dataCalls);
    EXPECT(scheduledArg == NULL);
    EXPECTF(scheduledAt > 0.0 && scheduledAt <= clockNow, "at %f, now %f", scheduledAt, clockNow);
    CHECK(scheduledFn != NULL);
    int known = 0;
    for (int i = 0; i < nRegistered && i < 8; i++) {
        known |= registered[i] == scheduledFn;
    }
    EXPECTF(known, "the event's function is not a registered handler (%d registered)", nRegistered);
    scheduledFn(scheduledArg);
    EXPECTF(dataCalls == 1, "data callback %d times", dataCalls);
    /* No pending DMA was left for the next interrupt. */
    const uint8_t ready[1] = { CDS_MOTOR | CDS_READ };
    cdInterrupt(CDI_DATAREADY, ready, 1);
    EXPECTF(dataCalls == 1, "data callback %d times after an interrupt", dataCalls);
    drain();

    /* Without a data callback nothing is scheduled. */
    resetLog();
    EXPECT(CdDataCallback(NULL) == (void*)onData);
    EXPECT(CdGetSector(buf, 8) == 1);
    EXPECTF(scheduled == 0, "hwScheduleAt %d times", scheduled);
    EXPECTF(fifoReads == 1, "FIFO read %d times", fifoReads);
    EXPECT(CdDataCallback((void*)onData) == NULL);
    return 0;
}

/* slowdownCdDelivered: once per DataReady with a ready callback, outside a
 * world; not without a ready callback; not inside a world (libcdPartSwap of
 * a libcdPartInit blob), where the world's ready callback still runs. */
static int testSlowdownAndWorld(void) {
    drain();
    resetLog();
    const uint8_t ready[1] = { CDS_MOTOR | CDS_READ };
    for (int i = 0; i < 3; i++) {
        cdInterrupt(CDI_DATAREADY, ready, 1);
    }
    EXPECTF(delivered == 3, "slowdownCdDelivered %d times for 3", delivered);
    CdlCB old = CdReadyCallback(NULL);
    EXPECT(old == onReady);
    cdInterrupt(CDI_DATAREADY, ready, 1);
    EXPECTF(delivered == 3, "slowdownCdDelivered %d times without a ready callback", delivered);
    EXPECT(CdReadyCallback(onReady) == NULL);
    drain();

    void* blob = calloc(1, libcdPartSize());
    CHECK(blob != NULL);
    libcdPartInit(blob);
    libcdPartSwap(blob);
    resetLog();
    EXPECT(CdReadyCallback(onReady) != onReady); /* the world's own (libcd's default) */
    CdSyncCallback(onSync);
    cdInterrupt(CDI_DATAREADY, ready, 1);
    EXPECTF(readyCalls == 1 && readyLastIntr == DATAREADY, "world: ready %d times", readyCalls);
    EXPECTF(delivered == 0, "world: slowdownCdDelivered %d times", delivered);
    const uint8_t done[1] = { CDS_MOTOR };
    cdInterrupt(CDI_COMPLETE, done, 1);
    EXPECTF(syncCalls == 1, "world: sync %d times", syncCalls);
    EXPECTF(completes == 0, "world: slowdownCdComplete %d times", completes);
    libcdPartSwap(blob);

    /* Back outside: counted again. */
    resetLog();
    cdInterrupt(CDI_DATAREADY, ready, 1);
    EXPECTF(delivered == 1, "after the world: slowdownCdDelivered %d times", delivered);
    drain();
    free(blob);
    return 0;
}

/* Two swaps restore every field: distinct state outside, a swap in (the
 * world's state as libcdPartInit leaves it), a swap out: every field as it
 * was, and the blob as libcdPartInit made it. */
static int testSwapRestores(void) {
    drain();
    resetLog();
    /* Distinct state: callbacks, debug level, Setloc/Setmode (lastPos,
     * lastMode, lastCom), a status, the mix, pending ready, data-end and
     * sync slots. */
    CdlLOC pos = { 0x12, 0x34, 0x56, 0x01 };
    EXPECT(CdControlB(CDC_SETLOC, (u8*)&pos, NULL) == 1);
    u8 mode[1] = { 0xA0 };
    EXPECT(CdControlB(CDC_SETMODE, mode, NULL) == 1);
    CdReadyCallback(onReady);
    CdSyncCallback(onSync);
    CdReadCallback(onRead);
    CdDataCallback((void*)onData);
    CdSetDebug(0);
    CdAudioMix m = { 0x11, 0x22, 0x33, 0x44 };
    EXPECT(CdMix(&m) == 1);
    const uint8_t end[2] = { CDS_MOTOR, 0x5A };
    cdInterrupt(CDI_DATAEND, end, 2);
    const uint8_t ready[2] = { CDS_MOTOR | CDS_READ, 0x6B };
    cdInterrupt(CDI_DATAREADY, ready, 2);
    const uint8_t done[2] = { CDS_MOTOR | CDS_SEEK, 0x7C };
    cdInterrupt(CDI_COMPLETE, done, 2);
    EXPECTF(CdStatus() == (CDS_MOTOR | CDS_SEEK), "status %02X", (int)CdStatus());

    void* blob = calloc(1, libcdPartSize());
    void* fresh = calloc(1, libcdPartSize());
    CHECK(blob != NULL && fresh != NULL);
    libcdPartInit(blob);
    memcpy(fresh, blob, libcdPartSize());

    libcdPartSwap(blob);
    /* The world's state, as libcdPartInit made it. */
    EXPECTF(CdStatus() == CDS_MOTOR, "world status %02X", (int)CdStatus());
    EXPECTF(CdMode() == 0, "world mode %02X", (int)CdMode());
    EXPECTF(CdLastCom() == 0, "world last command %02X", (int)CdLastCom());
    EXPECT(CdLastPos()->minute == 2 && CdLastPos()->second == 0 && CdLastPos()->sector == 0);
    uint8_t atv[4];
    cdGetAudioMix(atv);
    EXPECT(atv[0] == 0x80 && atv[1] == 0 && atv[2] == 0x80 && atv[3] == 0);
    EXPECTF(CdReady(1, NULL) == NOINTR, "world ready slots");
    EXPECTF(CdSync(1, NULL) == COMPLETE, "world sync slot");
    /* The world is left as it was found, so the second swap's blob can be
     * compared with a fresh one. CdReady(1)/CdSync(1) above left those slots
     * as they were (empty, completed). Callbacks and debug level are read
     * through their setters and put back. */
    CdlCB wReady = CdReadyCallback(NULL);
    CdlCB wSync = CdSyncCallback(NULL);
    CdlCB wRead = CdReadCallback(NULL);
    void* wData = CdDataCallback(NULL);
    s32 wDebug = CdSetDebug(0);
    EXPECT(wReady != NULL && wReady != onReady);
    EXPECT(wSync != NULL && wSync != onSync);
    EXPECT(wRead != NULL && wRead != onRead);
    EXPECT(wData == NULL);
    EXPECT(wDebug == 0);
    CdReadyCallback(wReady);
    CdSyncCallback(wSync);
    CdReadCallback(wRead);
    CdDataCallback(wData);
    CdSetDebug(wDebug);

    libcdPartSwap(blob);
    EXPECT(memcmp(blob, fresh, libcdPartSize()) == 0);
    /* Every field outside as it was. */
    EXPECTF(CdStatus() == (CDS_MOTOR | CDS_SEEK), "status %02X", (int)CdStatus());
    EXPECTF(CdMode() == 0xA0, "mode %02X", (int)CdMode());
    EXPECTF(CdLastCom() == CDC_SETMODE, "last command %02X", (int)CdLastCom());
    EXPECT(memcmp(CdLastPos(), &pos, sizeof pos) == 0);
    cdGetAudioMix(atv);
    EXPECT(atv[0] == 0x11 && atv[1] == 0x22 && atv[2] == 0x33 && atv[3] == 0x44);
    EXPECT(CdReadyCallback(onReady) == onReady);
    EXPECT(CdSyncCallback(onSync) == onSync);
    EXPECT(CdReadCallback(onRead) == onRead);
    EXPECT(CdDataCallback((void*)onData) == (void*)onData);
    EXPECT(CdSetDebug(0) == 0);
    u8 result[8];
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdReady(1, result) == DATAEND, "data-end slot");
    EXPECT(result[0] == CDS_MOTOR && result[1] == 0x5A);
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdReady(1, result) == DATAREADY, "ready slot");
    EXPECT(result[0] == (CDS_MOTOR | CDS_READ) && result[1] == 0x6B);
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdSync(1, result) == COMPLETE, "sync slot");
    EXPECT(result[0] == (CDS_MOTOR | CDS_SEEK) && result[1] == 0x7C);
    /* inWorld restored: counted; irqDepth restored: the deferred data
     * callback still follows its handler. */
    resetLog();
    readerSize = 1;
    const uint8_t r1[1] = { CDS_MOTOR | CDS_READ };
    cdInterrupt(CDI_DATAREADY, r1, 1);
    EXPECTF(delivered == 1, "slowdownCdDelivered %d times", delivered);
    EXPECTF(dataCalls == 1 && strcmp(order, "rd") == 0, "data %d, order %s", dataCalls, order);
    drain();
    free(fresh);
    free(blob);
    return 0;
}

int main(void) {
    resetLog();
    CdReadyCallback(onReady);
    CdSyncCallback(onSync);
    CdDataCallback((void*)onData);
    int status = testDataReady();
    status |= testDataEnd();
    status |= testDiskError();
    status |= testGetSectorInHandler();
    status |= testGetSectorOutside();
    status |= testSlowdownAndWorld();
    status |= testSwapRestores();
    printf("cd_libcdreadytest: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
