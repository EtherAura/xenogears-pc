/*
 * LIBCD's position conversion (port/src/cd/libcd.c: CdIntToPos, CdPosToInt)
 * and its last Setloc position (CdLastPos), no disc. Run:
 *
 *   cmake --build <build> --target cd_libcdpostest && <build>/cd_libcdpostest
 *
 * A position is minute:second:sector, each byte in BCD, counted from the
 * start of the disc: 75 sectors a second, 60 seconds a minute, and sector 0
 * of the data (the integer 0) at 00:02:00, after the 150-sector lead-in. The
 * expected values below are worked out by hand from those rules.
 *
 * The drive is stubbed: a command is acknowledged at once, as a complete
 * response with the motor on, so CdControl(CdlSetloc) returns without a
 * clock. Every other hook libcd.c calls does nothing.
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

CdlLOC* CdLastPos(void); /* libcd.c; the game's headers do not declare it */

/* ---- the stubbed drive and machine ---- */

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
    memset(dst, 0, (size_t)bytes);
}

void driveFlush(void) {
}

double hwNow(void) {
    return 0.0;
}

void hwYield(void) {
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

/* ---- cases ---- */

static int isPos(const CdlLOC* p, int minute, int second, int sector, int track) {
    return p->minute == minute && p->second == second && p->sector == sector && p->track == track;
}

/* CdIntToPos(i) is minute:second:sector (BCD), track left as it was. */
static int expectPos(s32 i, int minute, int second, int sector) {
    CdlLOC p;
    p.minute = p.second = p.sector = 0xEE;
    p.track = 0x5A;
    CdlLOC* r = CdIntToPos(i, &p);
    EXPECTF(r == &p, "%d: returned another pointer", (int)i);
    EXPECTF(isPos(&p, minute, second, sector, 0x5A), "%d: %02X:%02X:%02X track %02X, expected %02X:%02X:%02X track 5A",
            (int)i, p.minute, p.second, p.sector, p.track, minute, second, sector);
    EXPECTF(CdPosToInt(&p) == i, "%d: back to %d", (int)i, (int)CdPosToInt(&p));
    return 0;
}

static int testKnown(void) {
    expectPos(0, 0x00, 0x02, 0x00);      /* the lead-in's 150 sectors: 2 seconds */
    expectPos(16, 0x00, 0x02, 0x16);     /* 166: 2 s, sector 16 */
    expectPos(74, 0x00, 0x02, 0x74);     /* 224: the last sector of second 2 */
    expectPos(75, 0x00, 0x03, 0x00);     /* 225: 3 s */
    expectPos(4350, 0x01, 0x00, 0x00);   /* 4500 = 60 * 75: one minute */
    expectPos(200000, 0x44, 0x28, 0x50); /* 200150 = 2668 * 75 + 50, 2668 = 44 * 60 + 28 */
    /* 450150 = 6002 * 75, 6002 = 100 * 60 + 2: minute 100 is no BCD byte (10 tens: 0xA0). */
    expectPos(450000, 0xA0, 0x02, 0x00);
    return 0;
}

static int bcd(int b) {
    return (b >> 4) < 10 && (b & 15) < 10;
}

/* Every position from 0 to 450000: its bytes, decoded by nibble, are the
 * sector's minute, second and sector (BCD below minute 100), the track byte
 * stays, and CdPosToInt gives the integer back. */
static int testRoundTrip(void) {
    int bad = 0;
    for (s32 i = 0; i <= 450000; i++) {
        CdlLOC p;
        p.track = (u8)(i * 7);
        CdIntToPos(i, &p);
        int abs = i + 150;
        int minute = (p.minute >> 4) * 10 + (p.minute & 15);
        int second = (p.second >> 4) * 10 + (p.second & 15);
        int sector = (p.sector >> 4) * 10 + (p.sector & 15);
        int ok = minute == abs / 4500 && second == abs / 75 % 60 && sector == abs % 75 && p.track == (u8)(i * 7) &&
                 bcd(p.second) && bcd(p.sector) && (abs / 4500 >= 100 || bcd(p.minute)) && CdPosToInt(&p) == i;
        if (!ok && bad++ < 8) {
            fprintf(stderr, "%d: %02X:%02X:%02X track %02X, back to %d\n", (int)i, p.minute, p.second, p.sector,
                    p.track, (int)CdPosToInt(&p));
        }
    }
    EXPECTF(bad == 0, "%d positions wrong", bad);
    return 0;
}

/* Before any Setloc the last position is 02:00:00, in the file's own state and
 * in a world's part as libcdPartInit makes it; a Setloc replaces it. */
static int testLastPos(void) {
    CdlLOC* last = CdLastPos();
    CHECK(last != NULL);
    EXPECTF(isPos(last, 2, 0, 0, 0), "%02X:%02X:%02X track %02X", last->minute, last->second, last->sector,
            last->track);

    CdlLOC to = { 0x12, 0x34, 0x56, 0x01 };
    EXPECT(CdControl(CDC_SETLOC, (u8*)&to, NULL) == 1);
    EXPECT(isPos(CdLastPos(), 0x12, 0x34, 0x56, 0x01));

    size_t size = libcdPartSize();
    CHECK(size > 0);
    void* part = malloc(size);
    CHECK(part != NULL);
    memset(part, 0xEE, size);
    libcdPartInit(part);
    libcdPartSwap(part); /* into the new part's state */
    last = CdLastPos();
    EXPECTF(isPos(last, 2, 0, 0, 0), "a new part: %02X:%02X:%02X track %02X", last->minute, last->second,
            last->sector, last->track);
    libcdPartSwap(part); /* back */
    EXPECT(isPos(CdLastPos(), 0x12, 0x34, 0x56, 0x01));
    free(part);
    return 0;
}

int main(void) {
    int status = testKnown();
    status |= testRoundTrip();
    status |= testLastPos();
    printf("cd_libcdpostest: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
