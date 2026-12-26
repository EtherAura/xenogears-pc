#ifndef PORT_CD_TEST_HOSTILECD_H
#define PORT_CD_TEST_HOSTILECD_H

/*
 * What the CD drive stands on in its hostile-state tests (drivehostiletest.c, libcdhostiletest.c; included after the
 * files they test and system/test/statehostile.h): system/hw.c's clock and its queue of interrupts, one at a time and
 * none inside another, and a made-up disc:
 *
 *   0 to 999        data
 *   MOVIE_LBA on    a movie: groups of 8 sectors, a frame of 7 (STR headers, numbered from 1) and one of XA audio
 *   ENDLESS_LBA on  video sectors of one frame that never ends (each says 0 of 0 follow)
 *   AUDIO_LBA on    a CD-DA track
 */

#include "cd/cd_internal.h"
#include "system/hw.h"

#include <string.h>

/* ---- the clock and the interrupts ---------------------------------------------------------------------------- */

static double clockNow;
typedef struct {
    double at;
    HwEvent fn;
    void* arg;
} Waiting;
static Waiting waiting[32768], waitingWas[1024]; /* (a minute of sectors played in one go queues 9,000) */
static int waitingFirst, waitingCount, waitingCountWas, delivering;

double hwNow(void) { return clockNow; }
void hwEventHandler(HwEvent fn) { (void)fn; }

void hwScheduleAt(double at, HwEvent fn, void* arg) {
    const int room = (int)(sizeof waiting / sizeof waiting[0]);
    if (waitingFirst + waitingCount == room) {
        if (waitingFirst == 0) hostileStop("too many interrupts waiting", "");
        memmove(waiting, waiting + waitingFirst, sizeof waiting[0] * (size_t)waitingCount);
        waitingFirst = 0;
    }
    int i = waitingFirst + waitingCount++;
    for (; i > waitingFirst && waiting[i - 1].at > at; i--) waiting[i] = waiting[i - 1];
    waiting[i] = (Waiting){at, fn, arg};
}

/* The next one's time, or `none`. */
static double nextAt(double none) { return waitingCount > 0 ? waiting[waitingFirst].at : none; }

static int deliverDue(void) {
    int n = 0;
    if (delivering) return 0;
    delivering = 1;
    while (waitingCount > 0 && nextAt(0) <= clockNow) {
        Waiting w = waiting[waitingFirst++];
        waitingCount--;
        w.fn(w.arg);
        n++;
    }
    delivering = 0;
    return n;
}

void hwSafePoint(void) {
    clockNow += 1e-6;
    deliverDue();
}

/* A step of a wait: to the next interrupt, 5 ms at the most. */
void hwYield(void) {
    if (delivering) {
        clockNow += 0.001;
        return;
    }
    if (deliverDue() > 0) return;
    double next = nextAt(clockNow + 1);
    clockNow = next < clockNow + 0.005 ? next : clockNow + 0.005;
    deliverDue();
}

/* The game does something else for so long: what comes due is delivered at its time. */
static void pass(double seconds) {
    double end = clockNow + seconds;
    while (waitingCount > 0 && nextAt(0) <= end) {
        if (nextAt(0) > clockNow) clockNow = nextAt(0);
        deliverDue();
    }
    if (end > clockNow) clockNow = end;
}

/* The queue as it is now (hw.c saves it with the drive's state), and back. */
static void keepWaiting(void) {
    if (waitingCount > (int)(sizeof waitingWas / sizeof waitingWas[0])) hostileStop("too many interrupts waiting", "");
    memcpy(waitingWas, waiting + waitingFirst, sizeof waiting[0] * (size_t)waitingCount);
    waitingCountWas = waitingCount;
}
static void backWaiting(void) {
    memcpy(waiting, waitingWas, sizeof waiting[0] * (size_t)waitingCountWas);
    waitingFirst = 0;
    waitingCount = waitingCountWas;
    delivering = 0;
}

/* ---- the disc ------------------------------------------------------------------------------------------------ */

enum {
    DISC_SECTORS = 40000,
    MOVIE_LBA = 1000,
    ENDLESS_LBA = 30000,
    AUDIO_LBA = 36000,
    FRAME_SECTORS = 7,
};

struct CdDisc {
    int unused;
};
static CdDisc theDisc;
static unsigned long discReads;

static uint8_t bcdOf(int v) { return (uint8_t)(v / 10 * 16 + v % 10); }

int discRead(CdDisc* disc, int lba, uint8_t* out) {
    (void)disc;
    if (lba < 0 || lba >= DISC_SECTORS) return 0;
    discReads++;
    memset(out, 0, CD_RAW_SECTOR);
    if (lba >= AUDIO_LBA) return 1;
    int a = lba + 150;
    memset(out + 1, 0xFF, 10);
    out[12] = bcdOf(a / 4500);
    out[13] = bcdOf(a / 75 % 60);
    out[14] = bcdOf(a % 75);
    out[15] = 2;
    out[18] = out[22] = 0x08;
    out[24] = (uint8_t)lba;
    out[24 + 2047] = (uint8_t)(lba * 7);
    int group = (lba - MOVIE_LBA) / 8, at = (lba - MOVIE_LBA) % 8;
    if (lba >= MOVIE_LBA && at == FRAME_SECTORS) { /* XA: file 1, channel 1, stereo at 37.8 kHz */
        out[16] = out[20] = 1;
        out[17] = out[21] = 1;
        out[18] = out[22] = 0x64;
        out[19] = out[23] = 0x01;
        for (int i = 0; i < 18 * 128; i++) out[24 + i] = (uint8_t)(i * 31 + lba);
    } else if (lba >= MOVIE_LBA) {
        int frame = lba >= ENDLESS_LBA ? 1 : group + 1, sectors = lba >= ENDLESS_LBA ? 0 : FRAME_SECTORS;
        if (lba >= ENDLESS_LBA) at = lba - ENDLESS_LBA - (lba - ENDLESS_LBA) / 8;
        out[24 + 0] = 0x60;
        out[24 + 1] = 0x01;
        out[24 + 2] = 0x01;
        out[24 + 3] = 0x80;
        out[24 + 4] = (uint8_t)at;
        out[24 + 5] = (uint8_t)(at >> 8);
        out[24 + 6] = (uint8_t)sectors;
        out[24 + 8] = (uint8_t)frame;
        out[24 + 9] = (uint8_t)(frame >> 8);
    }
    return 1;
}

CdDisc* discOpen(const char* path) { return path[0] ? &theDisc : NULL; }
void discClose(CdDisc* disc) { (void)disc; }
void discWarm(const CdDisc* disc) { (void)disc; }
int discCooked(const CdDisc* disc) { return disc == NULL; }
int discSectorCount(const CdDisc* disc) { return disc ? DISC_SECTORS : 0; }
int discTrackCount(const CdDisc* disc) { return disc ? 2 : 0; }
int discTrackNumber(const CdDisc* disc, int i) { return disc ? i + 1 : 0; }
int discTrackStart(const CdDisc* disc, int i) { return disc && i ? AUDIO_LBA : 0; }
int discTrackIsAudio(const CdDisc* disc, int i) { return disc && i == 1; }
int discTrackAt(const CdDisc* disc, int lba) { /* (disc.c adds the image's origin: a number too large would overflow) */
    int at = lba + 150;
    return disc && at >= AUDIO_LBA + 150;
}

/* ---- the rest of the console and the port -------------------------------------------------------------------- */

static int heldLba = -1; /* the slowdown replay holds this sector for so long */
static double heldFor;

double slowdownCdHold(double at, int32_t lba) { return lba == heldLba ? at + heldFor : at; }
double slowdownCdCommand(int command) { return command < 0 ? 0 : -1; }
void slowdownCdRead(int command, int32_t lba) { (void)command, (void)lba; }
double slowdownCdFirst(void) { return -1; }
int speedupEnabled(void) { return 0; }
void cdSwapInit(const char* firstDisc) { (void)firstDisc; }
void cdSwapNoteCommand(uint8_t com) { (void)com; }

static int64_t xaHeard; /* what the XA decoder sent the SPU, so that every sample is looked at */
void spuCdSubmit(const int16_t* lr, int frames, int rate) {
    for (int i = 0; i < 2 * frames; i++) xaHeard += lr[i];
    xaHeard += rate;
}

#endif /* PORT_CD_TEST_HOSTILECD_H */
