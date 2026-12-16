/*
 * A world of its own for the interrupt side and the SPU (port/src/system/world.c:
 * hwWorldCreate, hwWorldDestroy), no SPU, no clock: each file's part is a stub
 * that records the blob it was given. Checks that a world inits the hw, api and
 * libspu parts once on distinct blobs, powers the SPU on inside it, and that
 * destroying frees the hw part with the blob its init was given; and that a
 * part whose allocation fails (api, libspu, cdin in turn) makes no world,
 * inits and swaps nothing, and never hands hwWorldPartFree a blob that
 * hwWorldPartInit did not init (hw.c frees the part's queue pointer). Run:
 *
 *   cmake --build <build> --target system_hwworldparts && <build>/system_hwworldparts
 */

#include "spu/spu_internal.h"
#include "system/system.h"
#include "system/hw.h"
#include "system/world.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#include "test/check.h"

/* The SPU's state and register block world.c swaps (spu core, spu.c). */
SpuState spu;
SpuRegs portSpuRegisters;

enum { HW, API, LIBSPU, CDIN, PARTS };

static const char* const partName[PARTS] = { "hw", "api", "libspu", "cdin" };

/* ---- the parts, recorded ---- */

/* malloc(SIZE_MAX) fails: no allocator can hand out the whole address space. */
static int failPart = -1; /* the part whose size is SIZE_MAX, -1 for none */

static int inits[PARTS];      /* cdin has no init: zeroed by calloc */
static void* initBlob[PARTS];
static int swaps[PARTS];
static int swapMismatch[PARTS]; /* swaps given a blob other than the init's */
static void* cdinSwapBlob;
static int hwFrees;
static int hwFreesUninit; /* hwWorldPartFree given a blob hwWorldPartInit did not init */
static void* hwFreeBlob;
static int powerOns;
static int powerOnOutside; /* spuWorldPowerOn called with no world entered */

static size_t partSize(int part) {
    return part == failPart ? SIZE_MAX : 16 + (size_t)part * 8;
}

static void recordInit(int part, void* blob) {
    inits[part]++;
    initBlob[part] = blob;
}

static void recordSwap(int part, void* blob) {
    swaps[part]++;
    if (part == CDIN) {
        if (cdinSwapBlob == NULL) {
            cdinSwapBlob = blob;
        } else if (blob != cdinSwapBlob) {
            swapMismatch[part]++;
        }
    } else if (inits[part] == 0 || blob != initBlob[part]) {
        swapMismatch[part]++;
    }
}

size_t hwWorldPartSize(void) {
    return partSize(HW);
}

void hwWorldPartInit(void* blob) {
    recordInit(HW, blob);
}

void hwWorldPartFree(void* blob) {
    hwFrees++;
    hwFreeBlob = blob;
    if (inits[HW] == 0 || blob != initBlob[HW]) {
        hwFreesUninit++;
        fprintf(stderr, "hwWorldPartFree called on an uninitialised blob\n");
    }
}

void hwWorldPartSwap(void* blob) {
    recordSwap(HW, blob);
}

size_t apiWorldPartSize(void) {
    return partSize(API);
}

void apiWorldPartInit(void* blob) {
    recordInit(API, blob);
}

void apiWorldPartSwap(void* blob) {
    recordSwap(API, blob);
}

size_t spuWorldPartSize(void) {
    return partSize(LIBSPU);
}

void spuWorldPartInit(void* blob) {
    recordInit(LIBSPU, blob);
}

void spuWorldPartSwap(void* blob) {
    recordSwap(LIBSPU, blob);
}

size_t spuCdStateSize(void) {
    return partSize(CDIN);
}

void spuCdStateSwap(void* other) {
    recordSwap(CDIN, other);
}

void spuWorldPowerOn(void) {
    powerOns++;
    if (hwWorldCurrent() == NULL) {
        powerOnOutside++;
    }
}

void spuWorldSetSink(void (*fn)(void* user, const int16_t* frames, uint32_t count), void* user) {
    (void)fn;
    (void)user;
}

void spuWorldSetRun(int on) {
    (void)on;
}

double hwNow(void) {
    return 0;
}

static void reset(void) {
    failPart = -1;
    memset(inits, 0, sizeof inits);
    memset(initBlob, 0, sizeof initBlob);
    memset(swaps, 0, sizeof swaps);
    memset(swapMismatch, 0, sizeof swapMismatch);
    cdinSwapBlob = NULL;
    hwFrees = hwFreesUninit = 0;
    hwFreeBlob = NULL;
    powerOns = powerOnOutside = 0;
}

static int initsTotal(void) {
    int n = 0;
    for (int i = 0; i < PARTS; i++) {
        n += inits[i];
    }
    return n;
}

static int swapsTotal(void) {
    int n = 0;
    for (int i = 0; i < PARTS; i++) {
        n += swaps[i];
    }
    return n;
}

/* ---- cases ---- */

/* A world made and destroyed: each part inited once, the SPU powered on inside,
 * every part swapped in and out, the hw part freed with its own blob. */
static int testLifecycle(void) {
    reset();
    HwWorld* w = hwWorldCreate();
    CHECK(w != NULL);
    EXPECT(hwWorldCurrent() == NULL);
    for (int i = HW; i <= LIBSPU; i++) {
        EXPECTF(inits[i] == 1, "%s: %d inits", partName[i], inits[i]);
        EXPECTF(initBlob[i] != NULL, "%s", partName[i]);
        for (int j = i + 1; j <= LIBSPU; j++) {
            EXPECTF(initBlob[i] != initBlob[j], "%s and %s share a blob", partName[i], partName[j]);
        }
    }
    EXPECT(powerOns == 1);
    EXPECT(powerOnOutside == 0);
    for (int i = 0; i < PARTS; i++) {
        EXPECTF(swaps[i] == 2, "%s: %d swaps (in and out)", partName[i], swaps[i]);
        EXPECTF(swapMismatch[i] == 0, "%s: %d swaps with another blob", partName[i], swapMismatch[i]);
    }
    EXPECT(hwFrees == 0);

    hwWorldDestroy(w);
    EXPECT(hwFrees == 1);
    EXPECT(hwFreeBlob == initBlob[HW]);
    EXPECT(hwFreesUninit == 0);

    /* Destroying NULL calls nothing. */
    reset();
    hwWorldDestroy(NULL);
    EXPECT(hwFrees == 0 && swapsTotal() == 0);
    return 0;
}

/* Each later part's allocation failing in turn: no world, nothing inited or
 * swapped, and the hw part (allocated, never inited) not handed to its free. */
static int testAllocFails(void) {
    static const int failing[] = { API, LIBSPU, CDIN };
    for (size_t k = 0; k < sizeof failing / sizeof failing[0]; k++) {
        int part = failing[k];
        reset();
        failPart = part;
        HwWorld* w = hwWorldCreate();
        EXPECTF(w == NULL, "%s fails", partName[part]);
        if (w != NULL) {
            hwWorldDestroy(w);
            continue;
        }
        EXPECTF(hwFreesUninit == 0, "%s fails: hwWorldPartFree called on an uninitialised blob (%d)", partName[part],
                hwFreesUninit);
        EXPECTF(initsTotal() == 0, "%s fails: %d inits", partName[part], initsTotal());
        EXPECTF(swapsTotal() == 0, "%s fails: %d swaps", partName[part], swapsTotal());
        EXPECTF(powerOns == 0, "%s fails: SPU powered on", partName[part]);
        EXPECT(hwWorldCurrent() == NULL);
    }
    return 0;
}

int main(void) {
    int status = testLifecycle();
    status |= testAllocFails();
    printf("system_hwworldparts: %d checks, %d failed\n", checks, failures);
    return status || failures ? 1 : 0;
}
