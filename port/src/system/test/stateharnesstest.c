#include "system/env.h"

static const char* slotLoadValue;
static const char* saveValue;
static const char* safeSaveValue;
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
static int unexpectedRequests;
static int failures;
static int busy;
static int online;
static int fileCount;
static int fileLoad;
static const char* filePath;
static int fileSafe;

static const char* testEnvText(const char* name) {
    if (strcmp(name, "XG_STATE_SAVE") == 0) {
        return saveValue;
    }
    if (strcmp(name, "XG_STATE_SAVE_SAFE") == 0) {
        return safeSaveValue;
    }
    return strcmp(name, "XG_STATE_SLOT_LOAD") == 0 ? slotLoadValue : NULL;
}

static int testEnvFlag(const char* name) {
    (void)name;
    return 0;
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
    if (saveValue == NULL && safeSaveValue == NULL) {
        unexpectedRequests++;
    }
    return 0;
}

void stateRequestLoad(int slot) {
    loadCount++;
    loadedSlot = slot;
}

void stateRequestSave(int slot) {
    (void)slot;
    unexpectedRequests++;
}

static void checkSlotLoad(const char* value, int firstLoadAt) {
    memset(&harness, 0, sizeof harness);
    slotLoadValue = value;
    saveValue = NULL;
    safeSaveValue = NULL;
    loadCount = 0;
    loadedSlot = 0;
    unexpectedRequests = 0;

    const uint32_t parks[] = {11, 12, 13, UINT32_MAX};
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

    const uint32_t parks[] = {19, 20, 21, 22, 23, UINT32_MAX};
    for (size_t i = 0; i < sizeof parks / sizeof parks[0]; i++) {
        int expectedCount = parks[i] >= 22;
        if (parks[i] == 22) {
            busy = 0;
            online = 0;
        }
        stateHarnessCheck(parks[i]);
        if (fileCount != expectedCount || loadCount || unexpectedRequests) {
            fprintf(stderr, "%s at vblank %u: expected %d total file request(s) and no other requests, "
                    "got %d file request(s), %d slot load(s), and %d other request(s)\n",
                    label, (unsigned)parks[i], expectedCount, fileCount, loadCount, unexpectedRequests);
            failures++;
            return;
        }
        if (expectedCount && (fileLoad != 0 || filePath == NULL ||
                              strcmp(filePath, "scheduled.state") != 0 || fileSafe != 0)) {
            fprintf(stderr, "%s at vblank %u: expected scheduled.state with load=0 and safe=0, "
                    "got %s with load=%d and safe=%d\n",
                    label, (unsigned)parks[i], filePath != NULL ? filePath : "(null)", fileLoad, fileSafe);
            failures++;
            return;
        }
    }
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

int main(void) {
    checkSlotLoad("7:", -1);
    checkSlotLoad("12:7junk", -1);
    checkSlotLoad("7x", -1);
    checkSlotLoad("", -1);
    checkSlotLoad("7", 11);
    checkSlotLoad("12:7", 12);
    checkBlockedSave("busy save", 1, 0);
    checkBlockedSave("online save", 0, 1);
    checkTimedFileSaves();

    if (failures) {
        fprintf(stderr, "stateharnesstest: %d case(s) failed\n", failures);
    } else {
        printf("stateharnesstest: all checks passed (6 slot-load cases, busy and online save cases, "
               "ordinary and safe timed file saves)\n");
    }
    return failures != 0;
}
