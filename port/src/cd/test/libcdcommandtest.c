/*
 * LIBCD's command protocol (port/src/cd/libcd.c: command, sendCommand,
 * syncWait through CdControl, CdControlB, CdControlF and CdSync), no disc.
 * Run:
 *
 *   cmake --build <build> --target cd_libcdcommandtest && <build>/cd_libcdcommandtest
 *
 * The expected behaviour is the game's own library (src/main/psyq/libcd/sys.c
 * cd_retry, CdControl, CdControlB; bios.c getintr, CD_sync, CD_cw): up to four
 * tries; a Nop first while the status reports the shell open; Setloc first
 * for a command given a position, with the caller's sync callback cleared
 * around it; an acknowledge completes a command unless the command has a
 * second response; an acknowledge with an error bit is CdlDiskError; and a
 * GetlocL/GetlocP acknowledge carries no status.
 *
 * The drive is stubbed: driveCommand records each command and answers at once
 * with an acknowledge (INT3). For the commands with a second response
 * (MotorOn, Stop, Pause, Init, SetSession, SeekL, SeekP, GetID) it queues a
 * complete (INT2) that hwYield or drivePoll delivers, as an interrupt arriving
 * while libcd waits. The clock advances on every read, so a wait that never
 * ends becomes libcd's timeout rather than a hang.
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
s32 CdSync(s32 mode, u8* result);
s32 CdStatus(void);
s32 CdMode(void);
CdlLOC* CdLastPos(void);

/* CdlIntrResult values (libcd's). */
enum { NOINTR = 0, COMPLETE = 2, ACKNOWLEDGE = 3, DISKERROR = 5 };

/* ---- the stubbed drive and machine ---- */

typedef struct {
    uint8_t com;
    int paramCount;
    uint8_t param[8];
} Sent;

#define MAX_SENT 64
static Sent sent[MAX_SENT];
static int nSent;

static uint8_t ackStat = CDS_MOTOR;  /* the stat byte of every acknowledge */
static int nextAckLen;               /* >0: the next acknowledge is nextAck instead */
static uint8_t nextAck[8];
static int pendingComplete;          /* an INT2 queued for hwYield/drivePoll */
static int yieldDelivers = 1;        /* hwYield delivers the queued INT2 */
static double clockNow;

static int hasSecondResponse(uint8_t com) {
    switch (com) {
    case CDC_MOTORON:
    case CDC_STOP:
    case CDC_PAUSE:
    case CDC_INIT:
    case CDC_SETSESSION:
    case CDC_SEEKL:
    case CDC_SEEKP:
    case CDC_GETID:
        return 1;
    }
    return 0;
}

void driveCommand(uint8_t com, const uint8_t* param, int paramCount) {
    if (nSent < MAX_SENT) {
        Sent* s = &sent[nSent];
        s->com = com;
        s->paramCount = paramCount;
        memset(s->param, 0, sizeof s->param);
        if (param != NULL && paramCount > 0) {
            memcpy(s->param, param, (size_t)(paramCount < 8 ? paramCount : 8));
        }
    }
    nSent++;
    if (nextAckLen > 0) {
        int len = nextAckLen;
        nextAckLen = 0;
        cdInterrupt(CDI_ACKNOWLEDGE, nextAck, len);
        return;
    }
    const uint8_t ack[1] = { ackStat };
    cdInterrupt(CDI_ACKNOWLEDGE, ack, 1);
    if (hasSecondResponse(com) && !(ackStat & (CDS_ERROR | CDS_SEEKERROR | CDS_IDERROR | CDS_SHELLOPEN))) {
        pendingComplete = 1;
    }
}

static int deliverComplete(void) {
    if (!pendingComplete) {
        return 0;
    }
    pendingComplete = 0;
    const uint8_t done[1] = { ackStat };
    cdInterrupt(CDI_COMPLETE, done, 1);
    return 1;
}

int drivePoll(void) {
    return deliverComplete();
}

int driveOverdue(double slack) {
    (void)slack;
    return 0;
}

void driveReadFifo(void* dst, int bytes) {
    memset(dst, 0, (size_t)bytes);
}

void driveFlush(void) {
}

double hwNow(void) {
    clockNow += 0.001;
    return clockNow;
}

void hwYield(void) {
    if (yieldDelivers) {
        deliverComplete();
    }
}

void hwSafePoint(void) {
}

void hwScheduleAt(double at, HwEvent fn, void* arg) {
    (void)at;
    (void)fn;
    (void)arg;
}

void hwEventHandler(HwEvent fn) {
    (void)fn;
}

void slowdownCdDelivered(void) {
}

void slowdownCdComplete(int status) {
    (void)status;
}

unsigned char portSpuRegisters[0x200];

void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    (void)s;
    (void)tag;
    (void)p;
    (void)n;
}

/* ---- the sync callback ---- */

static int syncCalls;
static uint8_t syncLastIntr;

static void onSync(u8 intr, u8* result) {
    (void)result;
    syncCalls++;
    syncLastIntr = intr;
}

static void resetLog(void) {
    nSent = 0;
    syncCalls = 0;
    syncLastIntr = 0xFF;
}

/* ---- cases ---- */

/* CdInit: Nop, Init (its INT2 arrives while Demute waits for the previous
 * command), Demute. */
static int testInit(void) {
    resetLog();
    EXPECT(CdInit() == 1);
    EXPECTF(nSent == 3, "%d commands", nSent);
    EXPECT(sent[0].com == CDC_NOP && sent[1].com == CDC_INIT && sent[2].com == CDC_DEMUTE);
    EXPECT(!pendingComplete);
    EXPECTF(CdStatus() == CDS_MOTOR, "status %02X", (int)CdStatus());
    return 0;
}

/* CdControlB(Setloc, pos): one Setloc with its three bytes, returns 1, and
 * CdLastPos is pos. */
static int testSetloc(void) {
    resetLog();
    CdlLOC pos = { 0x01, 0x23, 0x45, 0x07 };
    u8 result[8];
    memset(result, 0xEE, sizeof result);
    EXPECT(CdControlB(CDC_SETLOC, (u8*)&pos, result) == 1);
    EXPECTF(nSent == 1, "%d commands", nSent);
    EXPECT(sent[0].com == CDC_SETLOC && sent[0].paramCount == 3);
    EXPECT(sent[0].param[0] == 0x01 && sent[0].param[1] == 0x23 && sent[0].param[2] == 0x45);
    EXPECT(memcmp(CdLastPos(), &pos, sizeof pos) == 0);
    EXPECTF(result[0] == CDS_MOTOR, "result %02X", result[0]);
    return 0;
}

/* CdControlB(Setmode, {0xA0}): CdMode is 0xA0, one parameter byte sent. */
static int testSetmode(void) {
    resetLog();
    u8 mode[1] = { 0xA0 };
    EXPECT(CdControlB(CDC_SETMODE, mode, NULL) == 1);
    EXPECTF(CdMode() == 0xA0, "mode %02X", (int)CdMode());
    EXPECTF(nSent == 1, "%d commands", nSent);
    EXPECT(sent[0].com == CDC_SETMODE && sent[0].paramCount == 1 && sent[0].param[0] == 0xA0);
    return 0;
}

/* CdControlB(SeekL, pos): Setloc then SeekL; the sync callback sees exactly
 * one CdlComplete, the SeekL's INT2 (not the Setloc's acknowledge, nor the
 * SeekL's). */
static int testSeekBlocking(void) {
    resetLog();
    CdlCB old = CdSyncCallback(onSync);
    CdlLOC pos = { 0x00, 0x02, 0x16, 0x00 };
    EXPECT(CdControlB(CDC_SEEKL, (u8*)&pos, NULL) == 1);
    EXPECTF(nSent == 2, "%d commands", nSent);
    EXPECT(sent[0].com == CDC_SETLOC && sent[0].paramCount == 3 && sent[0].param[2] == 0x16);
    EXPECT(sent[1].com == CDC_SEEKL && sent[1].paramCount == 0);
    EXPECTF(syncCalls == 1, "sync callback %d times", syncCalls);
    EXPECTF(syncLastIntr == COMPLETE, "sync callback intr %d", syncLastIntr);
    EXPECT(memcmp(CdLastPos(), &pos, sizeof pos) == 0);
    EXPECT(CdSyncCallback(old) == onSync);
    return 0;
}

/* CdControl(SeekL, pos) returns at the acknowledge: CdSync(1) is 0 (no
 * interrupt) until the INT2, then CdlComplete (2), then CdlComplete again
 * (the completed state stays). */
static int testSyncPoll(void) {
    resetLog();
    CdlLOC pos = { 0x00, 0x03, 0x00, 0x00 };
    yieldDelivers = 0;
    EXPECT(CdControl(CDC_SEEKL, (u8*)&pos, NULL) == 1);
    EXPECT(pendingComplete);
    EXPECTF(CdSync(1, NULL) == NOINTR, "between INT3 and INT2");
    EXPECTF(CdSync(1, NULL) == NOINTR, "between INT3 and INT2, again");
    yieldDelivers = 1;
    CHECK(deliverComplete());
    u8 result[8];
    memset(result, 0xEE, sizeof result);
    EXPECTF(CdSync(1, result) == COMPLETE, "after INT2");
    EXPECTF(result[0] == CDS_MOTOR, "result %02X", result[0]);
    EXPECTF(CdSync(1, NULL) == COMPLETE, "after INT2, again");
    EXPECTF(nSent == 2, "%d commands", nSent);
    return 0;
}

/* With the shell reported open (stat 0x10) a Nop precedes the command. The
 * open stat arrives on an asynchronous Nop (CdControlF does not wait, so its
 * error does not retry). */
static int testShellOpen(void) {
    resetLog();
    ackStat = CDS_MOTOR | CDS_SHELLOPEN;
    EXPECT(CdControlF(CDC_NOP, NULL) == 1);
    ackStat = CDS_MOTOR;
    EXPECTF(CdStatus() & CDS_SHELLOPEN, "status %02X", (int)CdStatus());
    resetLog();
    u8 mode[1] = { 0x80 };
    EXPECT(CdControl(CDC_SETMODE, mode, NULL) == 1);
    EXPECTF(nSent == 2, "%d commands", nSent);
    EXPECT(sent[0].com == CDC_NOP && sent[1].com == CDC_SETMODE);
    EXPECTF(CdStatus() == CDS_MOTOR, "status %02X", (int)CdStatus());
    /* Shell closed: no Nop. */
    resetLog();
    EXPECT(CdControl(CDC_SETMODE, mode, NULL) == 1);
    EXPECTF(nSent == 1, "%d commands", nSent);
    EXPECT(sent[0].com == CDC_SETMODE);
    return 0;
}

/* An acknowledge with stat 0x01 (error) is CdlDiskError: four tries, the sync
 * callback sees CdlDiskError, CdControl returns 0. */
static int testDiskError(void) {
    resetLog();
    CdlCB old = CdSyncCallback(onSync);
    ackStat = CDS_ERROR;
    u8 result[8];
    memset(result, 0xEE, sizeof result);
    EXPECT(CdControl(CDC_PAUSE, NULL, result) == 0);
    ackStat = CDS_MOTOR;
    EXPECTF(nSent == 4, "%d tries", nSent);
    for (int i = 0; i < nSent && i < 4; i++) {
        EXPECTF(sent[i].com == CDC_PAUSE, "try %d sent %02X", i, sent[i].com);
    }
    EXPECTF(syncCalls == 4, "sync callback %d times", syncCalls);
    EXPECTF(syncLastIntr == DISKERROR, "sync callback intr %d", syncLastIntr);
    EXPECTF(result[0] == CDS_ERROR, "result %02X", result[0]);
    EXPECT(!pendingComplete);
    EXPECTF(CdSync(1, NULL) == DISKERROR, "CdSync after the error");
    EXPECT(CdSyncCallback(old) == onSync);

    /* CdControlB fails the same way, returning 0. */
    resetLog();
    ackStat = CDS_ERROR;
    EXPECT(CdControlB(CDC_PAUSE, NULL, NULL) == 0);
    ackStat = CDS_MOTOR;
    EXPECTF(nSent == 4, "CdControlB: %d tries", nSent);

    /* Recovered: the status is the next acknowledge's. */
    resetLog();
    EXPECT(CdControlB(CDC_PAUSE, NULL, NULL) == 1);
    EXPECTF(nSent == 1, "%d commands", nSent);
    EXPECTF(CdStatus() == CDS_MOTOR, "status %02X", (int)CdStatus());
    return 0;
}

/* CdControl(Setloc, NULL): no parameter, never sent, returns 0. */
static int testSetlocNoParam(void) {
    resetLog();
    CdlLOC before = *CdLastPos();
    EXPECT(CdControl(CDC_SETLOC, NULL, NULL) == 0);
    EXPECTF(nSent == 0, "%d commands sent", nSent);
    EXPECT(memcmp(CdLastPos(), &before, sizeof before) == 0);
    EXPECT(CdControlB(CDC_SETMODE, NULL, NULL) == 0);
    EXPECTF(nSent == 0, "Setmode: %d commands sent", nSent);
    return 0;
}

/* A GetlocL acknowledge is the sector header, not a status: CdStatus stays,
 * and the result carries the header. */
static int testGetlocAck(void) {
    resetLog();
    EXPECT(CdControl(CDC_NOP, NULL, NULL) == 1);
    EXPECTF(CdStatus() == CDS_MOTOR, "status %02X", (int)CdStatus());
    /* 0x11 would be error and shell open as a status. */
    static const uint8_t header[8] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88 };
    memcpy(nextAck, header, sizeof header);
    nextAckLen = 8;
    u8 result[8];
    memset(result, 0, sizeof result);
    EXPECT(CdControl(CDC_GETLOCL, NULL, result) == 1);
    EXPECTF(CdStatus() == CDS_MOTOR, "status %02X after GetlocL", (int)CdStatus());
    EXPECT(memcmp(result, header, sizeof header) == 0);
    EXPECTF(nSent == 2, "%d commands", nSent);
    EXPECT(sent[1].com == CDC_GETLOCL);
    /* The same response to another command is a status (and an error). */
    resetLog();
    memcpy(nextAck, header, sizeof header);
    nextAckLen = 8;
    EXPECT(CdControl(CDC_NOP, NULL, NULL) == 1); /* the error retries, the next Nop succeeds */
    EXPECTF(nSent == 2, "%d tries", nSent);
    EXPECTF(CdStatus() == CDS_MOTOR, "status %02X", (int)CdStatus());
    return 0;
}

int main(void) {
    int status = testInit();
    status |= testSetloc();
    status |= testSetmode();
    status |= testSeekBlocking();
    status |= testSyncPoll();
    status |= testShellOpen();
    status |= testDiskError();
    status |= testSetlocNoParam();
    status |= testGetlocAck();
    printf("cd_libcdcommandtest: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
