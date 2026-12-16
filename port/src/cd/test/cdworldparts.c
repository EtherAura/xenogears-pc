/*
 * A world of its own for the drive (port/src/cd/world.c: cdWorldCreate,
 * cdWorldSwap, cdWorldDestroy), no disc: each file's part is a stub that
 * records the blob it was given. Checks that a disc that cannot be opened
 * makes no world and inits nothing; that a world inits each of its six parts
 * once on six distinct blobs, the drive's with the opened disc; that a swap
 * swaps every part with its own blob; that destroying frees the drive's part
 * and leaves the disc to it (no discClose), NULL doing nothing; and that a part
 * whose allocation fails makes no world, closes the disc once and inits
 * nothing. Run:
 *
 *   cmake --build <build> --target cd_cdworldparts && <build>/cd_cdworldparts
 */

#include "cd/cd_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#include "test/check.h"

enum { DRIVE, LIBCD, STREAM, XA, REGIONAL, MOVIEVIDEO, PARTS };

static const char* const partName[PARTS] = { "drive", "libcd", "stream", "xa", "regional", "movievideo" };

/* ---- the stubbed disc ---- */

static char sentinel; /* the disc discOpen hands out: never dereferenced */
#define SENTINEL_DISC ((CdDisc*)&sentinel)

static int openFails;   /* discOpen returns NULL */
static int opens;       /* discOpen calls */
static int closes;      /* discClose calls */
static CdDisc* closed;  /* the last disc discClose was given */

CdDisc* discOpen(const char* path) {
    (void)path;
    opens++;
    return openFails ? NULL : SENTINEL_DISC;
}

void discClose(CdDisc* disc) {
    closes++;
    closed = disc;
}

/* ---- the parts, recorded ---- */

/* malloc(SIZE_MAX) fails: no allocator can hand out the whole address space
 * (glibc returns NULL for it; this build has no sanitizer allocator). */
static int failPart = -1; /* the part whose size is SIZE_MAX, -1 for none */

static int inits[PARTS];
static void* initBlob[PARTS];
static int swaps[PARTS];
static void* swapBlob[PARTS]; /* the last one */
static int swapMismatch[PARTS]; /* swaps given a blob other than the last init's */
static CdDisc* driveDisc;
static int driveFrees;
static void* driveFreeBlob;
static int order[64]; /* every init and swap call, by part, in order */
static int orderCount;

static size_t partSize(int part) {
    return part == failPart ? SIZE_MAX : 16 + (size_t)part * 8;
}

static void recordInit(int part, void* blob) {
    inits[part]++;
    initBlob[part] = blob;
    if (orderCount < (int)(sizeof order / sizeof order[0])) {
        order[orderCount] = part;
    }
    orderCount++;
}

static void recordSwap(int part, void* blob) {
    swaps[part]++;
    swapBlob[part] = blob;
    if (blob != initBlob[part]) {
        swapMismatch[part]++;
    }
    if (orderCount < (int)(sizeof order / sizeof order[0])) {
        order[orderCount] = part;
    }
    orderCount++;
}

size_t drivePartSize(void) {
    return partSize(DRIVE);
}

void drivePartInit(void* blob, CdDisc* disc) {
    driveDisc = disc;
    recordInit(DRIVE, blob);
}

void drivePartFree(void* blob) {
    driveFrees++;
    driveFreeBlob = blob;
}

void drivePartSwap(void* blob) {
    recordSwap(DRIVE, blob);
}

size_t libcdPartSize(void) {
    return partSize(LIBCD);
}

void libcdPartInit(void* blob) {
    recordInit(LIBCD, blob);
}

void libcdPartSwap(void* blob) {
    recordSwap(LIBCD, blob);
}

size_t streamPartSize(void) {
    return partSize(STREAM);
}

void streamPartInit(void* blob) {
    recordInit(STREAM, blob);
}

void streamPartSwap(void* blob) {
    recordSwap(STREAM, blob);
}

size_t xaPartSize(void) {
    return partSize(XA);
}

void xaPartInit(void* blob) {
    recordInit(XA, blob);
}

void xaPartSwap(void* blob) {
    recordSwap(XA, blob);
}

size_t regionalPartSize(void) {
    return partSize(REGIONAL);
}

void regionalPartInit(void* blob) {
    recordInit(REGIONAL, blob);
}

void regionalPartSwap(void* blob) {
    recordSwap(REGIONAL, blob);
}

size_t movieVideoPartSize(void) {
    return partSize(MOVIEVIDEO);
}

void movieVideoPartInit(void* blob) {
    recordInit(MOVIEVIDEO, blob);
}

void movieVideoPartSwap(void* blob) {
    recordSwap(MOVIEVIDEO, blob);
}

static void reset(void) {
    openFails = 0;
    opens = closes = 0;
    closed = NULL;
    failPart = -1;
    memset(inits, 0, sizeof inits);
    memset(initBlob, 0, sizeof initBlob);
    memset(swaps, 0, sizeof swaps);
    memset(swapBlob, 0, sizeof swapBlob);
    memset(swapMismatch, 0, sizeof swapMismatch);
    driveDisc = NULL;
    driveFrees = 0;
    driveFreeBlob = NULL;
    orderCount = 0;
}

static int initsTotal(void) {
    int n = 0;
    for (int i = 0; i < PARTS; i++) {
        n += inits[i];
    }
    return n;
}

/* ---- cases ---- */

/* (a) No disc: no world, nothing made, nothing closed. */
static int testOpenFails(void) {
    reset();
    openFails = 1;
    CdWorld* w = cdWorldCreate("nowhere.cue");
    EXPECT(w == NULL);
    EXPECT(opens == 1);
    EXPECT(initsTotal() == 0);
    EXPECT(closes == 0);
    EXPECT(driveFrees == 0);
    cdWorldDestroy(w); /* NULL: nothing */
    EXPECT(driveFrees == 0 && closes == 0);
    return 0;
}

/* (b), (c), (d): a world made, swapped once and twice, and destroyed. */
static int testLifecycle(void) {
    reset();
    CdWorld* w = cdWorldCreate("disc.cue");
    CHECK(w != NULL);
    EXPECT(opens == 1);
    EXPECT(closes == 0);
    for (int i = 0; i < PARTS; i++) {
        EXPECTF(inits[i] == 1, "%s: %d inits", partName[i], inits[i]);
        EXPECTF(initBlob[i] != NULL, "%s", partName[i]);
        for (int j = i + 1; j < PARTS; j++) {
            EXPECTF(initBlob[i] != initBlob[j], "%s and %s share a blob", partName[i], partName[j]);
        }
    }
    EXPECT(driveDisc == SENTINEL_DISC);
    /* The drive's part first (it takes the disc), then the rest in world.c's order. */
    EXPECT(orderCount == PARTS);
    for (int i = 0; i < PARTS && i < orderCount; i++) {
        EXPECTF(order[i] == i, "init %d: %s", i, partName[order[i]]);
    }
    for (int i = 0; i < PARTS; i++) {
        EXPECTF(swaps[i] == 0, "%s swapped at create", partName[i]);
    }

    /* One swap: every part, each with its own blob. */
    orderCount = 0;
    cdWorldSwap(w);
    EXPECT(orderCount == PARTS);
    for (int i = 0; i < PARTS; i++) {
        EXPECTF(swaps[i] == 1, "%s: %d swaps", partName[i], swaps[i]);
        EXPECTF(swapBlob[i] == initBlob[i], "%s swapped with another blob", partName[i]);
    }
    /* A second (back out): each again, with the same blob. */
    cdWorldSwap(w);
    EXPECT(orderCount == 2 * PARTS);
    for (int i = 0; i < PARTS; i++) {
        EXPECTF(swaps[i] == 2, "%s: %d swaps", partName[i], swaps[i]);
        EXPECTF(swapMismatch[i] == 0, "%s: %d swaps with another blob", partName[i], swapMismatch[i]);
        EXPECTF(inits[i] == 1, "%s re-inited by a swap", partName[i]);
    }
    EXPECT(closes == 0);
    EXPECT(driveFrees == 0);

    /* Destroy: the drive's part freed with its blob; the disc is the part's to close. */
    cdWorldDestroy(w);
    EXPECT(driveFrees == 1);
    EXPECT(driveFreeBlob == initBlob[DRIVE]);
    EXPECT(closes == 0);
    for (int i = 0; i < PARTS; i++) {
        EXPECTF(swaps[i] == 2, "%s swapped by destroy", partName[i]);
    }

    /* Destroying NULL calls nothing. */
    reset();
    cdWorldDestroy(NULL);
    EXPECT(driveFrees == 0 && closes == 0 && orderCount == 0);
    return 0;
}

/* (e) Each part's allocation failing in turn: no world, the disc closed once, nothing inited. */
static int testAllocFails(void) {
    for (int part = 0; part < PARTS; part++) {
        reset();
        failPart = part;
        CdWorld* w = cdWorldCreate("disc.cue");
        EXPECTF(w == NULL, "%s fails", partName[part]);
        if (w != NULL) {
            cdWorldDestroy(w);
            continue;
        }
        EXPECTF(opens == 1, "%s fails", partName[part]);
        EXPECTF(closes == 1, "%s fails: %d discClose calls", partName[part], closes);
        EXPECTF(closed == SENTINEL_DISC, "%s fails: closed another disc", partName[part]);
        EXPECTF(initsTotal() == 0, "%s fails: %d inits", partName[part], initsTotal());
        EXPECTF(driveFrees == 0, "%s fails: drivePartFree called", partName[part]);
    }
    return 0;
}

int main(void) {
    int status = testOpenFails();
    status |= testLifecycle();
    status |= testAllocFails();
    printf("cd_cdworldparts: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
