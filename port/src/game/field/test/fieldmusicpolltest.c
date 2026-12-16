#include "main/filesystem.h"
#include "main/memory.h"
#include "../../../test/check.h"

s32 updateMusicLoadingState(void);

s32* musicLoadBuffer2;
u8* lastStreamedMusicSector;
s32 loadCompleted;
void (*musicLoadedCallback)(u8*);

static s32 musicBuffer[8];
static u8 sector[2048];
static s32 cdBusy;
static int sectorRequests;
static int busyQueries;
static int callbackCalls;
static int freeCalls;
static u8* callbackSector;
static void* freedBuffer;
static int checks;

u8* getNextStreamedSector(void) {
    sectorRequests++;
    return sectorRequests == 1 ? sector : NULL;
}

s32 isCDBusy(void) {
    busyQueries++;
    return cdBusy;
}

s32 freeHeap(void* ptr) {
    freeCalls++;
    freedBuffer = ptr;
    return 0;
}

static void recordSector(u8* ptr) {
    callbackCalls++;
    callbackSector = ptr;
}

int main(void) {
    musicLoadBuffer2 = musicBuffer;
    loadCompleted = 1;
    musicLoadedCallback = recordSector;
    cdBusy = 1;

    CHECK(updateMusicLoadingState() == -1);
    CHECK(sectorRequests == 5);
    CHECK(busyQueries == 4);
    CHECK(callbackCalls == 1);
    CHECK(callbackSector == sector);
    CHECK(freeCalls == 0);
    CHECK(loadCompleted == 1);

    cdBusy = 0;

    CHECK(updateMusicLoadingState() == 0);
    CHECK(sectorRequests == 6);
    CHECK(busyQueries == 5);
    CHECK(callbackCalls == 1);
    CHECK(freeCalls == 1);
    CHECK(freedBuffer == musicBuffer);
    CHECK(lastStreamedMusicSector == NULL);
    CHECK(loadCompleted == 0);

    printf("fieldmusicpolltest: %d checks passed\n", checks);
    return 0;
}
