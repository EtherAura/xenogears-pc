#include "system/env.h"

#include <limits.h>

static const char* loadValue;
static const char* slotLoadValue;
static const char* slotSaveValue;
static const char* saveValue;
static const char* safeSaveValue;
static const char* everyValue;
static int reloadValue;
static const char* testEnvText(const char* name);
static int testEnvFlag(const char* name);

/* Supply a private environment and keep the harness state accessible for each case. */
#define envText testEnvText
#define envFlag testEnvFlag
#include "../stateharness.c"
#undef envText
#undef envFlag

static int loadCount;
static int loadedSlot;
static int slotSaveRequests;
static int savedSlot;
static int unexpectedRequests;
static int failures;
static int busy;
static int online;
static int fileCount;
static int fileLoad;
static const char* filePath;
static int fileSafe;
static int fileRequestResult;
static int fileResult;
static unsigned envTextReads;

static const char* testEnvText(const char* name) {
    envTextReads++;
    if (strcmp(name, "XG_STATE_LOAD") == 0) {
        return loadValue;
    }
    if (strcmp(name, "XG_STATE_SAVE") == 0) {
        return saveValue;
    }
    if (strcmp(name, "XG_STATE_SAVE_SAFE") == 0) {
        return safeSaveValue;
    }
    if (strcmp(name, "XG_STATE_EVERY") == 0) {
        return everyValue;
    }
    if (strcmp(name, "XG_STATE_SLOT_SAVE") == 0) {
        return slotSaveValue;
    }
    return strcmp(name, "XG_STATE_SLOT_LOAD") == 0 ? slotLoadValue : NULL;
}

static int testEnvFlag(const char* name) {
    return strcmp(name, "XG_STATE_RELOAD") == 0 ? reloadValue : 0;
}

int netplayActive(void) {
    return online;
}

int stateBusy(void) {
    return busy;
}

int stateRequestFile(int load, const char* path, int safe) {
    fileCount++;
    fileLoad = load;
    filePath = path;
    fileSafe = safe;
    fileResult = fileRequestResult;
    if (saveValue == NULL && safeSaveValue == NULL &&
        !(load == 0 && everyValue != NULL) && !(load == 1 && loadValue != NULL)) {
        unexpectedRequests++;
    }
    return fileResult;
}

void stateRequestLoad(int slot) {
    loadCount++;
    loadedSlot = slot;
}

void stateRequestSave(int slot) {
    if (slotSaveValue == NULL) {
        unexpectedRequests++;
    }
    slotSaveRequests++;
    savedSlot = slot;
}

static void checkSlotLoad(const char* value, int64_t firstLoadAt) {
    memset(&harness, 0, sizeof harness);
    slotLoadValue = value;
    saveValue = NULL;
    safeSaveValue = NULL;
    loadCount = 0;
    loadedSlot = 0;
    unexpectedRequests = 0;

    const uint32_t parks[] = {0, 11, 12, 13, UINT32_MAX - 1, UINT32_MAX, UINT32_MAX};
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        stateHarnessCheck(parks[i]);
        int expectedCount = firstLoadAt >= 0 && parks[i] >= (uint32_t)firstLoadAt;
        if (loadCount != expectedCount || (expectedCount && loadedSlot != 7) || unexpectedRequests) {
            fprintf(stderr, "XG_STATE_SLOT_LOAD=\"%s\" at vblank %u: expected %d load(s) of slot 7, "
                    "got %d load(s), last slot %d, and %d other request(s)\n",
                    value, (unsigned)parks[i], expectedCount, loadCount, loadedSlot, unexpectedRequests);
            failures++;
            return;
        }
    }
}

static void checkBlockedSave(const char* label, int blockedByBusy, int blockedByOnline) {
    const char* initialSaveValue = saveValue;
    memset(&harness, 0, sizeof harness);
    slotLoadValue = NULL;
    saveValue = "20:scheduled.state";
    safeSaveValue = NULL;
    busy = blockedByBusy;
    online = blockedByOnline;
    loadCount = 0;
    unexpectedRequests = 0;
    fileCount = 0;
    filePath = NULL;

    const int initialSlotSaveRequests = slotSaveRequests;
    const uint32_t parks[] = {19, 20, 21, 22, 23, UINT32_MAX};
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        int expectedCount = parks[i] >= 22;
        if (parks[i] == 22) {
            busy = 0;
            online = 0;
        }
        const unsigned readsBefore = envTextReads;
        stateHarnessCheck(parks[i]);
        if (i == 0 && envTextReads <= readsBefore) {
            fprintf(stderr, "%s at vblank %u: expected environment text reads on the first blocked check\n",
                    label, (unsigned)parks[i]);
            failures++;
        }
        if (i != 0 && envTextReads != readsBefore) {
            fprintf(stderr, "%s at vblank %u: expected zero additional environment text reads, got %u\n",
                    label, (unsigned)parks[i], envTextReads - readsBefore);
            failures++;
        }
        const int slotSaves = slotSaveRequests - initialSlotSaveRequests;
        if (fileCount != expectedCount || loadCount || slotSaves || unexpectedRequests) {
            fprintf(stderr, "%s at vblank %u: expected %d total file request(s) and no other requests, "
                    "got %d file request(s), %d slot load(s), %d slot save(s), and %d unexpected request(s)\n",
                    label, (unsigned)parks[i], expectedCount, fileCount, loadCount, slotSaves,
                    unexpectedRequests);
            failures++;
            break;
        }
        if (expectedCount && (fileLoad != 0 || filePath == NULL ||
                              strcmp(filePath, "scheduled.state") != 0 || fileSafe != 0)) {
            fprintf(stderr, "%s at vblank %u: expected scheduled.state with load=0 and safe=0, "
                    "got %s with load=%d and safe=%d\n",
                    label, (unsigned)parks[i], filePath != NULL ? filePath : "(null)", fileLoad, fileSafe);
            failures++;
            break;
        }
        if (i == 0) {
            saveValue = "20:replacement.state";
        }
    }
    saveValue = initialSaveValue;
    busy = 0;
    online = 0;
}

static void resetStartupLoad(void) {
    memset(&harness, 0, sizeof harness);
    loadValue = NULL;
    slotLoadValue = NULL;
    slotSaveValue = NULL;
    saveValue = NULL;
    safeSaveValue = NULL;
    everyValue = NULL;
    busy = 0;
    online = 0;
    envTextReads = 0;
    fileCount = 0;
    fileLoad = 0;
    filePath = NULL;
    fileSafe = 0;
    fileRequestResult = 0;
    fileResult = 0;
    loadCount = 0;
    loadedSlot = 0;
    slotSaveRequests = 0;
    savedSlot = 0;
    unexpectedRequests = 0;
}

static void checkStartupLoadPathLength(void) {
    const uint32_t parks[] = {0, 1, 2, UINT32_MAX};
    char path[1100 + 1];
    memset(path, 'a', 1099);
    path[1099] = '\0';

    resetStartupLoad();
    loadValue = path;
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        stateHarnessCheck(parks[i]);
        if (fileCount != 1 || fileLoad != 1 || fileSafe != 0 || filePath == NULL ||
            strlen(filePath) != 1099 || strcmp(filePath, path) != 0 ||
            loadCount || slotSaveRequests || unexpectedRequests) {
            fprintf(stderr, "1099-byte XG_STATE_LOAD at vblank %u: expected one unchanged file load "
                    "with safe=0, got %d file request(s) (load=%d, safe=%d), %d slot load(s), "
                    "%d slot save(s), and %d unexpected request(s)\n",
                    (unsigned)parks[i], fileCount, fileLoad, fileSafe, loadCount,
                    slotSaveRequests, unexpectedRequests);
            failures++;
            break;
        }
    }

    resetStartupLoad();
    path[1099] = 'b';
    path[1100] = '\0';
    loadValue = path;
    slotLoadValue = "7";
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        stateHarnessCheck(parks[i]);
        if (fileCount || loadCount != 1 || loadedSlot != 7 || slotSaveRequests || unexpectedRequests) {
            fprintf(stderr, "1100-byte XG_STATE_LOAD at vblank %u: expected only one load of slot 7, "
                    "got %d file request(s), %d slot load(s), last slot %d, %d slot save(s), "
                    "and %d unexpected request(s)\n",
                    (unsigned)parks[i], fileCount, loadCount, loadedSlot, slotSaveRequests, unexpectedRequests);
            failures++;
            break;
        }
    }
    resetStartupLoad();
}

static void checkBlockedStartupLoad(const char* label, int blockedByBusy, int blockedByOnline) {
    resetStartupLoad();
    loadValue = "startup.xgs";
    busy = blockedByBusy;
    online = blockedByOnline;

    const uint32_t firstEligiblePark = 3;
    const uint32_t parks[] = {0, 1, 2, firstEligiblePark, 4, UINT32_MAX};
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        int expectedCount = parks[i] >= firstEligiblePark;
        if (parks[i] == firstEligiblePark) {
            busy = 0;
            online = 0;
        }
        stateHarnessCheck(parks[i]);
        if (fileCount != expectedCount || loadCount || slotSaveRequests || unexpectedRequests) {
            fprintf(stderr, "%s at vblank %u: expected %d total file request(s) and no other requests, "
                    "got %d file request(s), %d slot load(s), %d slot save(s), and %d unexpected request(s)\n",
                    label, (unsigned)parks[i], expectedCount, fileCount,
                    loadCount, slotSaveRequests, unexpectedRequests);
            failures++;
            break;
        }
        if (expectedCount && (fileLoad != 1 || filePath == NULL ||
                              strcmp(filePath, loadValue) != 0 || fileSafe != 0)) {
            fprintf(stderr, "%s at vblank %u: expected %s with load=1 and safe=0, "
                    "got %s with load=%d and safe=%d\n",
                    label, (unsigned)parks[i], loadValue,
                    filePath != NULL ? filePath : "(null)", fileLoad, fileSafe);
            failures++;
            break;
        }
    }
    loadValue = NULL;
    busy = 0;
    online = 0;
}

static void checkRefusedFileRequests(void) {
    memset(&harness, 0, sizeof harness);
    loadValue = "startup.xgs";
    slotLoadValue = NULL;
    slotSaveValue = NULL;
    saveValue = "20:first.xgs,30:later.xgs";
    safeSaveValue = NULL;
    everyValue = NULL;
    busy = 0;
    online = 0;
    fileCount = 0;
    filePath = NULL;
    loadCount = 0;
    slotSaveRequests = 0;
    unexpectedRequests = 0;

    const struct {
        uint32_t vblank;
        int count;
        const char* path;
        int load;
        int result;
    } parks[] = {
        {0,          1, "startup.xgs", 1, 0},
        {19,         1, "startup.xgs", 1, 0},
        {20,         2, "first.xgs",   0, 0},
        {21,         2, "first.xgs",   0, 0},
        {29,         2, "first.xgs",   0, 0},
        {30,         3, "later.xgs",   0, 1},
        {31,         3, "later.xgs",   0, 1},
        {UINT32_MAX, 3, "later.xgs",   0, 1},
    };
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        fileRequestResult = parks[i].vblank == 30;
        stateHarnessCheck(parks[i].vblank);
        if (fileCount != parks[i].count || loadCount || slotSaveRequests || unexpectedRequests ||
            fileLoad != parks[i].load || filePath == NULL || strcmp(filePath, parks[i].path) != 0 ||
            fileSafe != 0 || fileResult != parks[i].result) {
            fprintf(stderr, "refused file requests at vblank %u: expected %d total file request(s), "
                    "last %s (load=%d, safe=0, return=%d), and no other requests, "
                    "got %d file request(s), last %s (load=%d, safe=%d, return=%d), "
                    "%d slot load(s), %d slot save(s), and %d unexpected request(s)\n",
                    (unsigned)parks[i].vblank, parks[i].count, parks[i].path, parks[i].load,
                    parks[i].result, fileCount, filePath != NULL ? filePath : "(null)", fileLoad,
                    fileSafe, fileResult, loadCount, slotSaveRequests, unexpectedRequests);
            failures++;
            break;
        }
    }
    loadValue = NULL;
    saveValue = NULL;
    fileRequestResult = 0;
}

static void checkTimedFileSaves(void) {
    memset(&harness, 0, sizeof harness);
    slotLoadValue = NULL;
    saveValue = "20:ordinary.xgs";
    safeSaveValue = "30:safe.xgs";
    busy = 0;
    online = 0;
    loadCount = 0;
    unexpectedRequests = 0;
    fileCount = 0;
    filePath = NULL;

    const uint32_t parks[] = {19, 20, 21, 29, 30, 31, UINT32_MAX};
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        stateHarnessCheck(parks[i]);
        int expectedSafe = parks[i] >= 30;
        int expectedCount = (parks[i] >= 20) + expectedSafe;
        if (fileCount != expectedCount || loadCount || unexpectedRequests) {
            fprintf(stderr, "timed file saves at vblank %u: expected %d file request(s) and no slot requests, "
                    "got %d file request(s), %d slot load(s), and %d other request(s)\n",
                    (unsigned)parks[i], expectedCount, fileCount, loadCount, unexpectedRequests);
            failures++;
            return;
        }
        const char* expectedPath = expectedSafe ? "safe.xgs" : "ordinary.xgs";
        if (expectedCount && (fileLoad != 0 || filePath == NULL ||
                              strcmp(filePath, expectedPath) != 0 || fileSafe != expectedSafe)) {
            fprintf(stderr, "timed file saves at vblank %u: expected %s with load=0 and safe=%d, "
                    "got %s with load=%d and safe=%d\n",
                    (unsigned)parks[i], expectedPath, expectedSafe,
                    filePath != NULL ? filePath : "(null)", fileLoad, fileSafe);
            failures++;
            return;
        }
    }
}

static void checkFileSaveRange(const char* value, int safe, int64_t saveAt) {
    memset(&harness, 0, sizeof harness);
    slotLoadValue = NULL;
    saveValue = safe ? NULL : value;
    safeSaveValue = safe ? value : NULL;
    loadCount = 0;
    slotSaveRequests = 0;
    unexpectedRequests = 0;
    fileCount = 0;
    filePath = NULL;

    const uint32_t parks[] = {0, 1, 19, 20, 21, UINT32_MAX - 1, UINT32_MAX, UINT32_MAX};
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        stateHarnessCheck(parks[i]);
        int expectedCount = saveAt >= 0 && parks[i] >= (uint32_t)saveAt;
        if (fileCount != expectedCount || loadCount || slotSaveRequests || unexpectedRequests ||
            (expectedCount && (fileLoad != 0 || filePath == NULL ||
                               strcmp(filePath, "save.xgs") != 0 || fileSafe != safe))) {
            fprintf(stderr, "%s=\"%s\" at vblank %u: expected %d save.xgs request(s), "
                    "got %d file request(s), last path %s (load=%d, safe=%d), "
                    "%d slot load(s), %d slot save(s), and %d unexpected request(s)\n",
                    safe ? "XG_STATE_SAVE_SAFE" : "XG_STATE_SAVE", value, (unsigned)parks[i],
                    expectedCount, fileCount, filePath != NULL ? filePath : "(null)", fileLoad,
                    fileSafe, loadCount, slotSaveRequests, unexpectedRequests);
            failures++;
            return;
        }
    }
}

static void checkSlotSaves(const char* value, int saveAt12, int saveAt14) {
    memset(&harness, 0, sizeof harness);
    slotLoadValue = NULL;
    slotSaveValue = value;
    saveValue = NULL;
    safeSaveValue = NULL;
    loadCount = 0;
    fileCount = 0;
    slotSaveRequests = 0;
    savedSlot = 0;

    const uint32_t parks[] = {11, 12, 13, 14, 15, UINT32_MAX};
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        int expect7 = saveAt12 && parks[i] >= 12;
        int expect8 = saveAt14 && parks[i] >= 14;
        int expectedCount = expect7 + expect8;
        int expectedSlot = expect8 ? 8 : expect7 ? 7 : 0;
        stateHarnessCheck(parks[i]);
        if (slotSaveRequests != expectedCount || savedSlot != expectedSlot || loadCount || fileCount) {
            fprintf(stderr, "XG_STATE_SLOT_SAVE=\"%s\" at vblank %u: expected %d save(s), last slot %d, "
                    "got %d save(s), last slot %d, %d slot load(s), and %d file request(s)\n",
                    value, (unsigned)parks[i], expectedCount, expectedSlot, slotSaveRequests, savedSlot,
                    loadCount, fileCount);
            failures++;
            break;
        }
    }
    slotSaveValue = NULL;
}

static void checkSlotSaveRange(const char* value, uint32_t saveAt, int slot) {
    memset(&harness, 0, sizeof harness);
    slotLoadValue = NULL;
    slotSaveValue = value;
    saveValue = NULL;
    safeSaveValue = NULL;
    loadCount = 0;
    fileCount = 0;
    slotSaveRequests = 0;
    savedSlot = 0;

    const uint32_t parks[] = {2, 3, 5, 11, 12, 13, 14, 15, UINT32_MAX - 1, UINT32_MAX, UINT32_MAX};
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        stateHarnessCheck(parks[i]);
        int expectedCount = slot != 0 && parks[i] >= saveAt;
        int expectedSlot = expectedCount ? slot : 0;
        if (slotSaveRequests != expectedCount || savedSlot != expectedSlot || loadCount || fileCount) {
            fprintf(stderr, "XG_STATE_SLOT_SAVE=\"%s\" at vblank %u: expected %d save(s), last slot %d, "
                    "got %d save(s), last slot %d, %d slot load(s), and %d file request(s)\n",
                    value, (unsigned)parks[i], expectedCount, expectedSlot, slotSaveRequests, savedSlot,
                    loadCount, fileCount);
            failures++;
            break;
        }
    }
    slotSaveValue = NULL;
}

static void checkFileSaveCapacity(void) {
    memset(&harness, 0, sizeof harness);
    loadValue = NULL;
    slotLoadValue = NULL;
    slotSaveValue = NULL;
    saveValue = "1:save1.xgs,2:save2.xgs,3:save3.xgs,4:save4.xgs,5:save5.xgs,"
                "6:save6.xgs,7:save7.xgs,8:save8.xgs,9:save9.xgs,10:save10.xgs,"
                "11:save11.xgs,12:save12.xgs,13:save13.xgs,14:save14.xgs,15:save15.xgs";
    safeSaveValue = "16:save16.xgs,17:save17.xgs";
    everyValue = NULL;
    busy = 0;
    online = 0;
    fileCount = 0;
    filePath = NULL;
    loadCount = 0;
    slotSaveRequests = 0;
    unexpectedRequests = 0;

    for (int check = 1; check <= 20; check++) {
        uint32_t vblank = check == 20 ? UINT32_MAX : (uint32_t)check;
        int expectedCount = check <= 16 ? check : 16;
        int expectedSafe = expectedCount == 16;
        char expectedPath[32];
        snprintf(expectedPath, sizeof expectedPath, "save%d.xgs", expectedCount);
        stateHarnessCheck(vblank);
        if (fileCount != expectedCount || fileLoad != 0 || fileSafe != expectedSafe ||
            filePath == NULL || strcmp(filePath, expectedPath) != 0 ||
            loadCount || slotSaveRequests || unexpectedRequests) {
            fprintf(stderr, "file save capacity at vblank %u: expected %d file save(s), last %s (safe=%d), "
                    "got %d file request(s), last %s (load=%d, safe=%d), "
                    "%d slot load(s), %d slot save(s), and %d unexpected request(s)\n",
                    (unsigned)vblank, expectedCount, expectedPath, expectedSafe, fileCount,
                    filePath != NULL ? filePath : "(null)", fileLoad, fileSafe,
                    loadCount, slotSaveRequests, unexpectedRequests);
            failures++;
            return;
        }
    }
}

static void checkSlotSaveCapacity(void) {
    memset(&harness, 0, sizeof harness);
    loadValue = NULL;
    slotLoadValue = NULL;
    slotSaveValue = "1:1,2:2,3:3,4:4,5:5,6:6,7:7,8:8,"
                    "9:1,10:2,11:3,12:4,13:5,14:6,15:7,16:8,17:9";
    saveValue = NULL;
    safeSaveValue = NULL;
    everyValue = NULL;
    busy = 0;
    online = 0;
    fileCount = 0;
    loadCount = 0;
    slotSaveRequests = 0;
    savedSlot = 0;
    unexpectedRequests = 0;

    for (int check = 1; check <= 20; check++) {
        uint32_t vblank = check == 20 ? UINT32_MAX : (uint32_t)check;
        int expectedCount = check <= 16 ? check : 16;
        int expectedSlot = (expectedCount - 1) % 8 + 1;
        stateHarnessCheck(vblank);
        if (slotSaveRequests != expectedCount || savedSlot != expectedSlot ||
            loadCount || fileCount || unexpectedRequests) {
            fprintf(stderr, "slot save capacity at vblank %u: expected %d slot save(s), last slot %d, "
                    "got %d slot save(s), last slot %d, %d slot load(s), "
                    "%d file request(s), and %d unexpected request(s)\n",
                    (unsigned)vblank, expectedCount, expectedSlot, slotSaveRequests, savedSlot,
                    loadCount, fileCount, unexpectedRequests);
            failures++;
            break;
        }
    }
    slotSaveValue = NULL;
}

static void checkRequestOrder(void) {
    memset(&harness, 0, sizeof harness);
    loadValue = "startup.xgs";
    slotLoadValue = "10:3";
    slotSaveValue = "10:5";
    saveValue = "10:scheduled.xgs";
    safeSaveValue = NULL;
    busy = 0;
    online = 0;
    fileCount = 0;
    fileLoad = 0;
    filePath = NULL;
    fileSafe = 0;
    loadCount = 0;
    loadedSlot = 0;
    slotSaveRequests = 0;
    savedSlot = 0;
    unexpectedRequests = 0;

    const struct {
        uint32_t vblank;
        int busy;
        int files;
        int loadedSlot;
        int savedSlot;
    } parks[] = {
        {10, 0, 1, 0, 0}, /* Startup file load */
        {11, 0, 1, 3, 0}, /* Slot load */
        {12, 1, 1, 3, 0}, /* Busy with the slot and file saves still due */
        {13, 0, 1, 3, 5}, /* Deferred slot save */
        {14, 0, 2, 3, 5}, /* Deferred file save */
        {15, 0, 2, 3, 5},
        {UINT32_MAX, 0, 2, 3, 5},
    };
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        busy = parks[i].busy;
        stateHarnessCheck(parks[i].vblank);
        int expectedFileLoad = parks[i].files == 1;
        const char* expectedPath = expectedFileLoad ? loadValue : "scheduled.xgs";
        if (fileCount != parks[i].files || loadCount != (parks[i].loadedSlot != 0) ||
            loadedSlot != parks[i].loadedSlot || slotSaveRequests != (parks[i].savedSlot != 0) ||
            savedSlot != parks[i].savedSlot || unexpectedRequests ||
            fileLoad != expectedFileLoad || filePath == NULL || strcmp(filePath, expectedPath) != 0 ||
            fileSafe != 0) {
            fprintf(stderr, "request order at vblank %u (busy=%d): got %d file request(s), last %s "
                    "with load=%d and safe=%d, %d slot load(s), last slot %d, "
                    "%d slot save(s), last slot %d, and %d unexpected request(s)\n",
                    (unsigned)parks[i].vblank, busy, fileCount,
                    filePath != NULL ? filePath : "(null)", fileLoad, fileSafe,
                    loadCount, loadedSlot, slotSaveRequests, savedSlot, unexpectedRequests);
            failures++;
            break;
        }
    }
    loadValue = NULL;
}

static void checkPeriodicSaves(void) {
    memset(&harness, 0, sizeof harness);
    loadValue = NULL;
    slotLoadValue = NULL;
    slotSaveValue = NULL;
    saveValue = NULL;
    safeSaveValue = NULL;
    everyValue = "5:periodic.xgs";
    online = 0;
    fileCount = 0;
    filePath = NULL;
    loadCount = 0;
    slotSaveRequests = 0;
    unexpectedRequests = 0;

    for (unsigned vblank = 1; vblank <= 16; vblank++) {
        busy = vblank == 10;
        stateHarnessCheck(vblank);
        int expectedCount = (vblank >= 5) + (vblank >= 15);
        if (fileCount != expectedCount || loadCount || slotSaveRequests || unexpectedRequests) {
            fprintf(stderr, "periodic saves at vblank %u (busy=%d): expected %d total file request(s) "
                    "and no slot or unexpected requests, got %d file request(s), %d slot load(s), "
                    "%d slot save(s), and %d unexpected request(s)\n",
                    vblank, busy, expectedCount, fileCount, loadCount, slotSaveRequests, unexpectedRequests);
            failures++;
            break;
        }
        if ((vblank == 5 || vblank == 15) &&
            (fileLoad != 0 || filePath == NULL || strcmp(filePath, "periodic.xgs") != 0 || fileSafe != 0)) {
            fprintf(stderr, "periodic saves at vblank %u: expected periodic.xgs with load=0 and safe=0, "
                    "got %s with load=%d and safe=%d\n",
                    vblank, filePath != NULL ? filePath : "(null)", fileLoad, fileSafe);
            failures++;
            break;
        }
    }
    busy = 0;
    everyValue = NULL;
}

static void checkPeriodicSaveRange(const char* value, int firesAtMax) {
    memset(&harness, 0, sizeof harness);
    loadValue = NULL;
    slotLoadValue = NULL;
    slotSaveValue = NULL;
    saveValue = NULL;
    safeSaveValue = NULL;
    everyValue = value;
    busy = 0;
    online = 0;
    fileCount = 0;
    filePath = NULL;
    loadCount = 0;
    slotSaveRequests = 0;
    unexpectedRequests = 0;

    for (uint32_t i = firesAtMax ? 1 : 0; i <= 21; i++) {
        uint32_t vblank = i == 21 ? UINT32_MAX : i;
        int expectedCount = firesAtMax && vblank == UINT32_MAX;
        stateHarnessCheck(vblank);
        if (fileCount != expectedCount || loadCount || slotSaveRequests || unexpectedRequests ||
            (expectedCount && (fileLoad != 0 || filePath == NULL ||
                               strcmp(filePath, "periodic.xgs") != 0 || fileSafe != 0))) {
            fprintf(stderr, "XG_STATE_EVERY=\"%s\" at vblank %u: expected %d periodic save(s), "
                    "got %d file request(s), last path %s (load=%d, safe=%d), "
                    "%d slot load(s), %d slot save(s), and %d unexpected request(s)\n",
                    value, (unsigned)vblank, expectedCount, fileCount,
                    filePath != NULL ? filePath : "(null)", fileLoad, fileSafe,
                    loadCount, slotSaveRequests, unexpectedRequests);
            failures++;
            break;
        }
    }
    everyValue = NULL;
}

static void checkReloadFlag(void) {
    unsigned char initialHarness[sizeof harness];
    memcpy(initialHarness, &harness, sizeof initialHarness);
    const unsigned initialEnvTextReads = envTextReads;
    const int initialLoads = loadCount;
    const int initialSlotSaves = slotSaveRequests;
    const int initialFiles = fileCount;
    const int initialUnexpected = unexpectedRequests;
    const int values[] = {0, 1, 0};

    for (size_t i = 0; i < sizeof values / sizeof values[0]; i++) {
        reloadValue = values[i];
        int actual = stateHarnessReload();
        if (actual != values[i]) {
            fprintf(stderr, "XG_STATE_RELOAD=%d: expected %d, got %d\n",
                    reloadValue, values[i], actual);
            failures++;
        }
        if (envTextReads != initialEnvTextReads ||
            memcmp(initialHarness, &harness, sizeof initialHarness) != 0) {
            fprintf(stderr, "XG_STATE_RELOAD=%d: harness parsed or changed state\n", reloadValue);
            failures++;
        }
        if (loadCount != initialLoads || slotSaveRequests != initialSlotSaves ||
            fileCount != initialFiles || unexpectedRequests != initialUnexpected) {
            fprintf(stderr, "XG_STATE_RELOAD=%d: dispatched a request\n", reloadValue);
            failures++;
        }
    }
}

int main(void) {
    checkReloadFlag();
    checkStartupLoadPathLength();
    checkSlotLoad("7:", -1);
    checkSlotLoad("12:7junk", -1);
    checkSlotLoad("7x", -1);
    checkSlotLoad("", -1);
    checkSlotLoad("7", 0);
    checkSlotLoad("12:7", 12);
    char invalidSlot[32];
    snprintf(invalidSlot, sizeof invalidSlot, "12:%d", STATE_SLOTS + 1);
    checkSlotLoad(invalidSlot, -1);
    checkSlotLoad("4294967296:7", -1);
#if ULONG_MAX > UINT32_MAX
    checkSlotLoad("4294967308:7", -1);
    checkSlotLoad("4294967303", -1);
    checkSlotLoad("12:4294967303", -1);
#endif
    checkSlotLoad("4294967295:7", UINT32_MAX);
    checkBlockedSave("busy save", 1, 0);
    checkBlockedSave("online save", 0, 1);
    checkBlockedStartupLoad("busy startup load", 1, 0);
    checkBlockedStartupLoad("online startup load", 0, 1);
    checkTimedFileSaves();
    for (int safe = 0; safe <= 1; safe++) {
        checkFileSaveRange("-1:save.xgs", safe, -1);
        checkFileSaveRange("4294967316:save.xgs", safe, -1);
        checkFileSaveRange("0:save.xgs,4294967316:invalid.xgs,1:later.xgs", safe, 0);
        checkFileSaveRange("19:save.xgs,20:,21:later.xgs", safe, 19);
        checkFileSaveRange("20:", safe, -1);
        checkFileSaveRange("4294967295:save.xgs", safe, UINT32_MAX);
    }
    checkSlotSaves("12:7junk", 0, 0);
    checkSlotSaves("12:7,14:8", 1, 1);
    checkSlotSaves("12:7,14:8junk,15:9", 1, 0);
    checkSlotSaveRange("4294967308:7", 0, 0);
    checkSlotSaveRange("12:4294967303", 0, 0);
    checkSlotSaveRange("-1:3", 0, 0);
    checkSlotSaveRange("5:-2", 0, 0);
    checkSlotSaveRange("12:0", 0, 0);
    checkSlotSaveRange(invalidSlot, 0, 0);
    checkSlotSaveRange("3:2,4294967308:7,14:8", 3, 2);
    checkSlotSaveRange("4294967295:7", UINT32_MAX, 7);
    checkRequestOrder();
    checkRefusedFileRequests();
    checkPeriodicSaves();
    checkPeriodicSaveRange("5:", 0);
    checkPeriodicSaveRange("0:periodic.xgs", 0);
    checkPeriodicSaveRange("-5:periodic.xgs", 0);
    checkPeriodicSaveRange("4294967301:periodic.xgs", 0);
    checkPeriodicSaveRange("4294967296:periodic.xgs", 0);
    checkPeriodicSaveRange("+5:periodic.xgs", 0);
    checkPeriodicSaveRange(" 5:periodic.xgs", 0);
    checkPeriodicSaveRange("5junk:periodic.xgs", 0);
    checkPeriodicSaveRange("4294967295:periodic.xgs", 1);
    checkFileSaveCapacity();
    checkSlotSaveCapacity();

    if (failures) {
        fprintf(stderr, "stateharnesstest: %d case(s) failed\n", failures);
    } else {
        printf("stateharnesstest: all checks passed (slot-load cases, busy and online save cases, "
               "busy and online startup load cases, ordinary and safe timed file saves and ranges, 3 slot-save cases, "
               "request ordering, refused one-shot file requests, periodic saves)\n");
    }
    return failures != 0;
}
