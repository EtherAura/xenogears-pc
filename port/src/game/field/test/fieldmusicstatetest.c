#include <stdlib.h>

#include "main/filesystem.h"
#include "main/memory.h"
#include "main/sound.h"
#include "pc_gameplay.h"
#include "pc_retail_heap.h"
#include "../../../test/check.h"

s32 updateMusicState2(s32 musicId);
void clearMusic2(void);

u8 musicLookupTable[74][2];
u8 battleMusic[0x3200];
s32 musicVar1;
s32 musicVar2;
s32 currentlyLoadedMusic;
s32 isMusicLoadingStartPending;
s32 updateMusicState2Var1;
s32 updateMusicState2Var2;
s32 updateMusicState2Var3;
s32 needStartMusicInstanceSub0;
SoundInstance* pMusic;
SoundInstance* savedMusicInstance;

u8* musicLoadBuffer;
s32* musicLoadBuffer2;
u8* lastStreamedMusicSector;
s32 loadCompleted;
void (*musicLoadedCallback)(u8*);
s32 needReloadWds;
s32 currentlyLoadedWave;
void* residentWdsBuffer;
s32 playMusicSubVar0;
s32 playMusicSubVar2;
s16 playWorldmapMusic;
Wds* wdsFile3;
Wds* fieldWdsSlots[4];

typedef enum {
    SET_DIRECTORY,
    READ_FILE,
    QUERY_BUSY,
    RESUME_MUSIC,
    START_CLEANUP,
    FREE_SOUND
} CallKind;

typedef struct {
    CallKind kind;
    void* ptr;
    s32 a;
    s32 b;
    s32 c;
} Call;

static Call calls[6];
static size_t callCount;
static s32 cdBusy;
static int checks;
static SoundInstance savedInstance;
static SoundInstance cleanupInstance;

static void record(Call call) {
    if (callCount == sizeof(calls) / sizeof(calls[0])) {
        fprintf(stderr, "too many music state calls\n");
        abort();
    }
    calls[callCount++] = call;
}

s32 setCurrentDirectory(s32 directory, s32 offset) {
    record((Call){SET_DIRECTORY, NULL, directory, offset, 0});
    return 0;
}

s32 readFile(s32 fileIndex, void* dest, s32 a2, s32 a3) {
    record((Call){READ_FILE, dest, fileIndex, a2, a3});
    return 0;
}

s32 isCDBusy(void) {
    record((Call){QUERY_BUSY, NULL, cdBusy, 0, 0});
    return cdBusy;
}

void resumeMusicInstance(void* inst, s32 vol, s32 arg2) {
    record((Call){RESUME_MUSIC, inst, vol, arg2, 0});
}

void startMusicInstanceSub0(SoundInstance* inst) {
    record((Call){START_CLEANUP, inst, 0, 0, 0});
}

void freeSoundInstance(SoundInstance* inst) {
    record((Call){FREE_SOUND, inst, 0, 0, 0});
}

/* Other branches in the linked functions must stay idle in these cases. */
static void unexpectedCall(const char* name) {
    fprintf(stderr, "unexpected call to %s\n", name);
    abort();
}

u8* getNextStreamedSector(void) {
    unexpectedCall(__func__);
    return NULL;
}

s32 waitForMusic(s32 wait) {
    (void)wait;
    unexpectedCall(__func__);
    return 0;
}

s32 freeHeap(void* ptr) {
    (void)ptr;
    unexpectedCall(__func__);
    return 0;
}

s32 getFileSizeAligned(s32 fileIndex) {
    (void)fileIndex;
    unexpectedCall(__func__);
    return 0;
}

s32 pcHeapRequestBytes(s32 size) {
    (void)size;
    unexpectedCall(__func__);
    return 0;
}

void* allocateHeap(s32 size, s32 flags) {
    (void)size;
    (void)flags;
    unexpectedCall(__func__);
    return NULL;
}

Wds* loadWds(Wds* wds, s32 addr) {
    (void)wds;
    (void)addr;
    unexpectedCall(__func__);
    return NULL;
}

void* createMusicInstance(void* seq) {
    (void)seq;
    unexpectedCall(__func__);
    return NULL;
}

void startMusicInstance(void* inst, s32 vol, s32 arg2) {
    (void)inst;
    (void)vol;
    (void)arg2;
    unexpectedCall(__func__);
}

void playBattleMusic(SoundInstance* inst, s32 vol, s32 dur) {
    (void)inst;
    (void)vol;
    (void)dur;
    unexpectedCall(__func__);
}

void pcFieldMusicStarted(int music, void* instance) {
    (void)music;
    (void)instance;
    unexpectedCall(__func__);
}

static int callIs(size_t index, CallKind kind, void* ptr, s32 a, s32 b, s32 c) {
    const Call* call = &calls[index];
    return call->kind == kind && call->ptr == ptr &&
           call->a == a && call->b == b && call->c == c;
}

static int testSavedInstanceHandoff(void) {
    musicVar2 = 0;
    musicLookupTable[7][1] = 1;
    currentlyLoadedMusic = 2;
    isMusicLoadingStartPending = 1;
    updateMusicState2Var2 = 1;
    savedMusicInstance = &savedInstance;

    CHECK(updateMusicState2(7) == -1);
    CHECK(callCount == 3);
    CHECK(callIs(0, SET_DIRECTORY, NULL, 0x1C, 0, 0));
    CHECK(callIs(1, READ_FILE, battleMusic, 0x22, 0, 0x80));
    CHECK(callIs(2, SET_DIRECTORY, NULL, 4, 0, 0));
    CHECK(isMusicLoadingStartPending == 0);
    CHECK(updateMusicState2Var1 == 1);

    cdBusy = 1;
    CHECK(updateMusicState2(7) == -1);
    CHECK(callCount == 4);
    CHECK(callIs(3, QUERY_BUSY, NULL, 1, 0, 0));
    CHECK(currentlyLoadedMusic == 2);
    CHECK(savedMusicInstance == &savedInstance);
    CHECK(pMusic == NULL);
    CHECK(updateMusicState2Var1 == 1);
    CHECK(updateMusicState2Var2 == 1);

    cdBusy = 0;
    CHECK(updateMusicState2(7) == 0);
    CHECK(callCount == 6);
    CHECK(callIs(4, QUERY_BUSY, NULL, 0, 0, 0));
    CHECK(callIs(5, RESUME_MUSIC, &savedInstance, 127, 0xF0, 0));
    CHECK(pMusic == &savedInstance);
    CHECK(savedMusicInstance == NULL);
    CHECK(updateMusicState2Var1 == 0);
    CHECK(updateMusicState2Var2 == 0);
    CHECK(needStartMusicInstanceSub0 == 1);
    CHECK(updateMusicState2Var3 == 1);
    CHECK(currentlyLoadedMusic == 7);
    CHECK(musicVar1 == -1);
    return 0;
}

static int testClearSavedInstance(void) {
    callCount = 0;
    savedMusicInstance = &cleanupInstance;

    clearMusic2();
    CHECK(callCount == 2);
    CHECK(callIs(0, START_CLEANUP, &cleanupInstance, 0, 0, 0));
    CHECK(callIs(1, FREE_SOUND, &cleanupInstance, 0, 0, 0));
    CHECK(savedMusicInstance == NULL);

    clearMusic2();
    CHECK(callCount == 2);
    CHECK(savedMusicInstance == NULL);
    return 0;
}

int main(void) {
    if (testSavedInstanceHandoff() || testClearSavedInstance()) {
        return 1;
    }
    printf("fieldmusicstatetest: %d checks passed\n", checks);
    return 0;
}
