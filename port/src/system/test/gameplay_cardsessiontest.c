#include <stdlib.h>

#include "menu/menu.h"

static MenuContext_32C card;
static MenuContext_33C drawFlags;
static MenuContext menu = {
    .m32C_memoryCardContext = &card,
    .m33C_drawFlags = &drawFlags,
};
MenuContext* gMenuContext = &menu;

CdlCB memoryCard_backupSyncCallback;
CdlCB memoryCard_backupReadyCallback;
CdlCB memoryCard_backupReadCallback;
s32 processLoadSaveMenuSub6Var2[2];

enum Call { ENTER, EXIT, SYNC_CALLBACK, READY_CALLBACK, READ_CALLBACK, SHOW, POLL, DISMISS };
static enum Call calls[16];
static size_t callCount;
static u8 pollResult;
static int checks;
static int failures;
#define CHECK_CONTEXT fprintf(stderr, "poll result %u: ", (unsigned)pollResult)
#include "test/check.h"

static void record(enum Call call) {
    if (callCount == sizeof(calls) / sizeof(calls[0])) {
        fprintf(stderr, "unexpected extra session call %d\n", call);
        exit(EXIT_FAILURE);
    }
    calls[callCount++] = call;
}

static void syncSentinel(u8 status, u8* result) { }
static void readySentinel(u8 status, u8* result) { }
static void readSentinel(u8 status, u8* result) { }

static CdlCB syncCallback;
static CdlCB readyCallback;
static CdlCB readCallback;

CdlCB CdSyncCallback(CdlCB callback) {
    CdlCB previous = syncCallback;
    record(SYNC_CALLBACK);
    syncCallback = callback;
    return previous;
}

CdlCB CdReadyCallback(CdlCB callback) {
    CdlCB previous = readyCallback;
    record(READY_CALLBACK);
    readyCallback = callback;
    return previous;
}

CdlCB CdReadCallback(CdlCB callback) {
    CdlCB previous = readCallback;
    record(READ_CALLBACK);
    readCallback = callback;
    return previous;
}

void EnterCriticalSection(void) { record(ENTER); }
void ExitCriticalSection(void) { record(EXIT); }
void closeMemoryCardsEvents(void) { }
void InitCARD(s32 padEnable) { }
void StartCARD(void) { }
void _bu_init(void) { }
s32 OpenEvent(u32 desc, s32 spec, s32 mode, void* handler) { return 1; }
s32 EnableEvent(u32 handle) { return 1; }
s32 VSync(s32 mode) { return 0; }
s32 DrawSync(s32 mode) { return 0; }
void menuDraw(void) { }
void clearSaveTitleImage(void) { }
void freeMemoryCardTiles(void) { }
void freeMenuContext34C(void) { }

void processLoadSaveMenuSub5(u8 message) {
    record(SHOW);
    EXPECT(message == 0x20);
}

u8 processLoadSaveMenuSub6(void) {
    record(POLL);
    EXPECT(syncCallback == NULL);
    EXPECT(readyCallback == NULL);
    EXPECT(readCallback == NULL);
    EXPECT(card.m4FE8_prevCardPresent[0] == 0xFF);
    EXPECT(card.m4FE8_prevCardPresent[1] == 0xFF);
    EXPECT(card.m4F88_dirScanned[0] == 0);
    EXPECT(card.m4F88_dirScanned[1] == 0);
    EXPECT(drawFlags.m33_cardMessageShown == 1);
    return pollResult;
}

void processLoadSaveMenuSub7(void) { record(DISMISS); }

static void checkCalls(const enum Call* expected, size_t count) {
    EXPECTF(callCount == count, "expected %zu calls, got %zu", count, callCount);
    for (size_t i = 0; i < count && i < callCount; i++) {
        EXPECTF(calls[i] == expected[i], "call %zu expected %d, got %d", i, expected[i], calls[i]);
    }
}

static void runSession(u8 result) {
    static const enum Call startCalls[] = {
        SHOW, ENTER, EXIT, /* Card event registration. */
        ENTER, SYNC_CALLBACK, READY_CALLBACK, READ_CALLBACK, EXIT, POLL, DISMISS,
    };
    static const enum Call endCalls[] = {
        ENTER, SYNC_CALLBACK, READY_CALLBACK, READ_CALLBACK, EXIT,
    };

    pollResult = result;
    callCount = 0;
    syncCallback = syncSentinel;
    readyCallback = readySentinel;
    readCallback = readSentinel;
    memoryCard_backupSyncCallback = NULL;
    memoryCard_backupReadyCallback = NULL;
    memoryCard_backupReadCallback = NULL;
    menu.m329_animationState = 0;
    menu.m4D8_cardTilesMode = 1;
    drawFlags.m33_cardMessageShown = 0;
    for (size_t i = 0; i < 32; i++) {
        card.m0_files[i].m58_loaded = 1;
    }
    for (size_t i = 0; i < 2; i++) {
        card.m4FE8_prevCardPresent[i] = i;
        card.m4F88_dirScanned[i] = 1;
        card.m4F8C_loadedFileCount[i] = i + 1;
        processLoadSaveMenuSub6Var2[i] = i + 2;
    }

    u8 started = processLoadSaveMenuSub4();
    EXPECT(started == (result != 0));
    EXPECT(drawFlags.m33_cardMessageShown == (result != 0));
    checkCalls(startCalls, sizeof(startCalls) / sizeof(startCalls[0]) - (result != 0));

    callCount = 0;
    endMemoryCardSession();
    checkCalls(endCalls, sizeof(endCalls) / sizeof(endCalls[0]));
    EXPECT(syncCallback == syncSentinel);
    EXPECT(readyCallback == readySentinel);
    EXPECT(readCallback == readSentinel);
    EXPECT(menu.m4D8_cardTilesMode == 0);
    for (size_t i = 0; i < 32; i++) {
        EXPECTF(card.m0_files[i].m58_loaded == 0, "file slot %zu", i);
    }
    for (size_t i = 0; i < 2; i++) {
        EXPECTF(card.m4F8C_loadedFileCount[i] == 0xFF, "card slot %zu", i);
        EXPECTF(processLoadSaveMenuSub6Var2[i] == 0, "card slot %zu", i);
    }
}

int main(void) {
    runSession(0);
    runSession(7);
    printf("memory card session (poll results 0 and 7): %d checks, %d failed\n", checks, failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
