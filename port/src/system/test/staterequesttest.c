/* Portable slot requests, safe-point parking, schema and replay refusal, a load's notice and what it resets. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_stdinc.h>

#include "../hw.h"

static int failRealloc;
static void* testRealloc(void* p, size_t size) {
    return failRealloc ? NULL : realloc(p, size);
}

#define realloc testRealloc
#include "../savestate.c" /* The pass modes and late read queues are private. */
#undef realloc

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static struct {
    int calls, set, wide;
    VRect rect;
    ptrdiff_t offset;
} lateRead;

ptrdiff_t gvkLateRead(int set, int wide, VRect r) {
    lateRead.calls++;
    lateRead.set = set;
    lateRead.wide = wide;
    lateRead.rect = r;
    return lateRead.offset;
}

static void checkLateEmpty(int set) {
    CHECK(lateq[set].r == NULL);
    CHECK(lateq[set].cap == 0);
    CHECK(lateq[set].count == 0);
}

static void checkLateRead(int mode, int set, int wide) {
    XgState s = {.mode = mode, .late = 1};
    uint16_t dst[3 * 8];
    int other = set == GVK_LATE_LIST ? GVK_LATE_BODY : GVK_LATE_LIST;
    checkLateEmpty(set);
    checkLateEmpty(other);
    lateRead.calls = 0;
    lateRead.offset = 37;
    failRealloc = 1;
    CHECK(xgStateLate(&s, wide, 11, 17, 5, 3, dst, 8) == 0);
    failRealloc = 0;
    CHECK(lateRead.calls == 0);
    checkLateEmpty(set);
    checkLateEmpty(other);

    lateRead.calls = 0;
    CHECK(xgStateLate(&s, wide, 11, 17, 5, 3, dst, 8) == 1);
    CHECK(lateRead.calls == 1);
    CHECK(lateRead.set == set && lateRead.wide == wide);
    CHECK(lateRead.rect.x0 == 11 && lateRead.rect.y0 == 17);
    CHECK(lateRead.rect.x1 == 15 && lateRead.rect.y1 == 19);
    CHECK(lateq[set].count == 1 && lateq[set].r != NULL);
    if (lateq[set].count == 1 && lateq[set].r != NULL) {
        const LateRead* r = lateq[set].r;
        CHECK(r->at == lateRead.offset && r->dst == dst);
        CHECK(r->w == 5 && r->h == 3 && r->pitch == 8);
    }
    checkLateEmpty(other);

    lateRead.offset = -1;
    CHECK(xgStateLate(&s, wide, 11, 17, 5, 3, dst, 8) == 0);
    CHECK(lateRead.calls == 2);
    CHECK(lateq[set].count == 1);
    checkLateEmpty(other);
    free(lateq[set].r);
    memset(&lateq[set], 0, sizeof lateq[set]);
}

static uint32_t vblank;
static int parks;
static int notices;
static char notice[80], reason[80];
static int portableOn = 1;
static int busyCard[2];
static int savedModuleOnHeap;
static int expectedSaveSlot;
static int parkedSaveOwned;
static int stackActive = 1;
static unsigned char* stackBase;
static int anchorDue;
static int anchorBetween;
static int safePointCalls;
static int harnessLoadArmed;
static int rewindDue;
static int rewindPolls;
static int rewindPhotoEnds;
static HwWorld* currentWorld;

/* The deferral cases with an expected slot probe save ownership at park time.
 * Other cases leave the request queued for checks after parking. */
int gameStackActive(void) { return stackActive; }
unsigned char* gameStackBase(void) { return stackBase; }
static int servesRestart; /* a restart's park runs its entry, as the host side does (stateServe, gameStackRestart) */
void gameStackPark(void) {
    parks++;
    if (servesRestart && req.kind == REQ_RESTART) {
        req.kind = REQ_NONE;
        req.entry();
    }
    if (expectedSaveSlot > 0) {
        stateRequestDropSave(expectedSaveSlot + 1);
        int queuedAfterOtherSlot = stateBusy();
        stateRequestDropSave(expectedSaveSlot);
        parkedSaveOwned = queuedAfterOtherSlot && !stateBusy();
    }
}
uint32_t hwVSyncCount(void) { return vblank; }
HwWorld* hwWorldCurrent(void) { return currentWorld; }

int statePortableOn(void) { return portableOn; }
/* The slot path is only stored by the dispatcher. noFolder makes it fail, as with
 * XG_SETTINGS=none and no XG_STATE_DIR. */
static int pathSlot;
static int noFolder;
static const char* requestPath;
static size_t requestPathSize;
static int recoveries;
int stateSlotPath(int slot, char* out, size_t size) {
    pathSlot = slot; /* only a request taken asks for its path */
    if (noFolder) {
        errno = noFolder;
        return 0;
    }
    requestPath = out; /* The request buffer has static storage. */
    requestPathSize = size;
    int len = snprintf(out, size, "slot%d.state", slot);
    return len >= 0 && (size_t)len < size;
}
void stateSlotsRecover(void) { recoveries++; }
void stateWriteFinish(int wait) { (void)wait; }

/* Automatic work is disabled by default. */
void stateHarnessCheck(uint32_t count) {
    (void)count;
    if (harnessLoadArmed && !stateBusy()) {
        harnessLoadArmed = 0;
        stateRequestFile(1, "harness-load.state", 0);
    }
}
void safeAuditVBlank(void) {}
void safeAuditSafePoint(void) { safePointCalls++; }
int stateAnchorBetween(void) { return anchorBetween; }
int stateAnchorSafePoint(void) { return anchorDue; }
static int anchorDrops, rewindResets;
void stateAnchorDrop(void) { anchorDrops++; }
void rewindReset(void) { rewindResets++; }
void rewindPhotoEnd(void) { rewindPhotoEnds++; }
int rewindWanted(uint32_t count) {
    (void)count;
    rewindPolls++;
    return rewindDue;
}
int cardBusy(int slot) { return busyCard[slot]; }
int portSavedModuleOnHeap(void) { return savedModuleOnHeap; }
static int32_t overlayCd;
int32_t portOverlayCd(void) { return overlayCd; }
static int bookkeepingHeld; /* battling's picture between drawn and put back (xg-9mlq) */
int vramBookkeepingHeld(void) { return bookkeepingHeld; }

void presentNoticeText(const char* text, const char* why) {
    notices++;
    snprintf(notice, sizeof notice, "%s", text);
    snprintf(reason, sizeof reason, "%s", why ? why : "");
}
void presentNotice(const char* fmt, ...) {
    presentNoticeText(fmt, NULL);
}
void presentNoticeWhy(const char* why, const char* fmt, ...) {
    presentNoticeText(fmt, why);
}

/* What a slot's load says and logs (stateThisVersions has its own test, stateusabletest.c). */
static int ownVersion;
int stateThisVersions(const StateHeader* h) {
    (void)h;
    return ownVersion;
}
static void checkLoadedReport(int how, int ownMoved, int own, const char* writer, int earlier, int64_t dropped,
                              const char* why, const char* expectedLog) {
    StateHeader h = {0};
    snprintf(h.label, sizeof h.label, "Field 10");
    char line[300];
    notices = 0;
    ownVersion = own;
    loadedSlotLog(line, sizeof line, 2, &h, how, ownMoved, writer, earlier, dropped);
    loadedNotice(&h, how, ownMoved);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Loaded slot %d") == 0);
    CHECK(strcmp(reason, why) == 0);
    CHECK(strcmp(line, expectedLog) == 0);
    notices = 0;
}

/* What a load resets once the state is in place (loadedHooks): each hook as it is called. The sprites' extra
 * precision is kept as gameplay.c keeps it, the loaded state's mode as memory.c does. */
enum { FIELD_MODE = 1, BATTLE_MODE = 2 }; /* kernel.c's numbers */
static char hookOrder[240];
static uint64_t hookDumpFrames;
static int spritePrecise;
static int gameMode;
static int inPhoto;
int photoActive(void) { return inPhoto; }
static void noteHook(const char* name) {
    size_t len = strlen(hookOrder);
    snprintf(hookOrder + len, sizeof hookOrder - len, "%s%s", len ? " " : "", name);
}
int portGameMode(void) { return gameMode; }
GameState gameState;
extern s32 fieldMapNumber;
s16 fieldVars[0x400];
u8 kernelAndFieldStatesSynced;
FieldScriptData* rawFieldScriptData;
void stateMadeIn(int32_t headerMode, int32_t headerPlace, int* mode, int* room) {
    *mode = headerMode;
    *room = headerMode == 1 && headerPlace >= 0 && headerPlace <= 0xFFFF && (headerPlace & 0x3FFF) < 0x400
                ? headerPlace & 0xFFF
                : -1;
}
void pcGameplaySetSpritePrecise(int on) {
    noteHook(on ? "sprites-on" : "sprites-off");
    spritePrecise = on != 0;
}
void precisionStateLoaded(void) { noteHook("precision"); }
void etcStateLoaded(void) { noteHook("etc"); }
void mouseStateLoaded(void) { noteHook("mouse"); }
void mouseBattleStateLoaded(void) { noteHook("mouse-battle"); }
void rumbleGameStateLoaded(void) { noteHook("rumble"); }
void wideRoomClear(void) { noteHook("wide-room"); }
void spuOutputStateLoaded(uint64_t dumpFrames) {
    noteHook("spu");
    hookDumpFrames = dumpFrames;
}
void gpuStateLoaded(void) { noteHook("gpu"); }
void dumpStateLoaded(void) { noteHook("dump"); }
void retailMemForget(void) { noteHook("retail"); }
void achievementsStateLoaded(void) { noteHook("achievements"); }

static void checkLoadHooks(int mode, int before, int after) {
    const int priorFailures = failures;
    const uint64_t dumpFrames = hookDumpFrames + 600;
    const char* order = mode == FIELD_MODE
        ? "precision etc mouse mouse-battle rumble wide-room spu gpu dump retail achievements"
        : "precision etc sprites-off mouse mouse-battle rumble wide-room spu gpu dump retail achievements";
    gameMode = mode;
    pcGameplaySetSpritePrecise(before);
    hookOrder[0] = '\0';
    loadedHooks(dumpFrames);
    CHECK(spritePrecise == after);
    CHECK(strcmp(hookOrder, order) == 0);
    CHECK(hookDumpFrames == dumpFrames);
    if (failures != priorFailures) {
        fprintf(stderr, "Load of a state in mode %d, extra precision %d before and %d after: %s\n", mode, before,
                spritePrecise, hookOrder);
    }
}

/* A load can interrupt a field frame that has the sprites' extra precision on. Any other mode's state goes on
 * without it, every time. A field state may go on inside such a frame: it is left as it was. */
static void checkLoadResetsSpritePrecision(void) {
    static const int others[] = {-1, 0, BATTLE_MODE, 3, 4, 5, 6}; /* -1: before the first mode */
    for (size_t i = 0; i < sizeof others / sizeof *others; i++) {
        checkLoadHooks(others[i], 0, 0);
        checkLoadHooks(others[i], 1, 0);
        checkLoadHooks(others[i], 1, 0); /* on again, and the next load */
    }
    checkLoadHooks(FIELD_MODE, 0, 0);
    checkLoadHooks(FIELD_MODE, 1, 1);
    checkLoadHooks(BATTLE_MODE, 1, 0); /* a battle's after the field's */
}

/* On a room exit the number in game memory can already be the next
 * room's. Keep the unpacked room's sides until its picture fades. */
static void checkPhotoKeepsRoom(void) {
    gameMode = FIELD_MODE;
    hookOrder[0] = '\0';
    inPhoto = 1;
    loadedHooks(0);
    inPhoto = 0;
    CHECK(strstr(hookOrder, "wide-room") == NULL);
    checkLoadHooks(FIELD_MODE, 0, 0); /* a real load still clears it */
}

static void checkBusyCardDefersSave(int card, int saveSlot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    parkedSaveOwned = 0;
    expectedSaveSlot = saveSlot;
    busyCard[card] = 1;
    stateRequestSave(saveSlot);

    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(stateBusy());

    busyCard[card] = 0;
    stateSafePark();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(parkedSaveOwned);
    CHECK(!stateBusy());

    stateRequestDropSave(saveSlot);
    expectedSaveSlot = 0;
    if (failures != priorFailures) {
        fprintf(stderr, "Busy memory card %d, save slot %d\n", card, saveSlot);
    }
}

static void checkSavedModuleDefersSave(int saveSlot) {
    notices = 0;
    parks = 0;
    parkedSaveOwned = 0;
    expectedSaveSlot = saveSlot;
    CHECK(!busyCard[0] && !busyCard[1]);
    CHECK(!bookkeepingHeld);
    CHECK(currentWorld == NULL);
    CHECK(stackActive);
    CHECK(!stateBusy());
    savedModuleOnHeap = 1;
    stateRequestSave(saveSlot);

    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(stateBusy());

    savedModuleOnHeap = 0;
    stateSafePark();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(parkedSaveOwned);
    CHECK(!stateBusy());

    stateRequestDropSave(saveSlot);
    expectedSaveSlot = 0;
}

static void checkBetweenAnchorsParksSave(int saveSlot) {
    notices = 0;
    parks = 0;
    parkedSaveOwned = 0;
    expectedSaveSlot = saveSlot;
    anchorBetween = 0;
    safePointCalls = 0;
    CHECK(stateSlotsPortable());
    CHECK(!stateBusy());
    stateRequestSave(saveSlot);
    CHECK(stateBusy());
    CHECK(parks == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 0);

    /* The second VBlank is still well before the 120-VBlank wait notice. */
    anchorBetween = 1;
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(safePointCalls == 0);
    CHECK(parkedSaveOwned);
    CHECK(!stateBusy());

    stateRequestDropSave(saveSlot);
    expectedSaveSlot = 0;
    anchorBetween = 0;
}

static void checkSeparateWorldDefersSave(int saveSlot) {
    max_align_t worldMarker;
    notices = 0;
    parks = 0;
    parkedSaveOwned = 0;
    expectedSaveSlot = saveSlot;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestSave(saveSlot);
    CHECK(stateBusy());

    currentWorld = (HwWorld*)&worldMarker; /* Only the pointer is checked. */
    stateSafePark();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 0);

    currentWorld = NULL;
    stateSafePark();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(parkedSaveOwned);
    CHECK(!stateBusy());

    stateRequestDropSave(saveSlot);
    expectedSaveSlot = 0;
}

static void restartEntry(void) {}

static void checkReturnWithoutKeptGamePreservesSave(int slot) {
    notices = 0;
    parks = 0;
    CHECK(!stateKept());
    CHECK(!stateBusy());
    stateRequestSave(slot);
    CHECK(stateBusy());

    stateRequestReturn();
    CHECK(notices == 0);
    CHECK(stateBusy());
    CHECK(!stateRestartPending());

    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(stateBusy());

    stateSafePark();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(stateBusy());

    stateRequestDropSave(slot);
    CHECK(!stateBusy());
}

static void checkRestartWaitsForActiveVBlank(void) {
    parks = 0;
    notices = 0;
    stackActive = 1;
    anchorDue = 1;
    CHECK(!stateBusy());
    stateRequestRestart(0, restartEntry);
    CHECK(stateBusy());

    stateSafePark();
    CHECK(stateBusy());
    CHECK(parks == 0);

    stackActive = 0;
    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 0);

    stackActive = 1;
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
}

/* The game's own soft reset, for a restart asked for while the game boots: softReboot (src/main/kernel.c) and
 * shutdownSoundSystem (src/main/sound.c) as they are, on stubs of what they shut down. The driver's shutdown before
 * its set-up is a sound error, whose own sound needs the memory that set-up takes (the game would crash here). */
void softReboot(void);
#define DRIVER_ON ((s16)0xB801) /* initSoundSystem(0)'s first step; 0 before it, and after shutdownSoundSystem */
s16 musicStatusFlag = DRIVER_ON; /* every other check: a game past its boot */
s16 soundErrorCode;
s32 audioTickEvent;
static int soundErrors, kernelStarts;
void setSoundError(s16 code) { (void)code; soundErrors++; }
void startKernel(void) { kernelStarts++; } /* the next boot */
void SwEnterCriticalSection(void) {}
void SwExitCriticalSection(void) {}
void EnterCriticalSection(void) {}
void ExitCriticalSection(void) {}
s32 ResetGraph(s32 mode) { return mode; }
void* DrawSyncCallback(void (*func)(void)) { (void)func; return NULL; }
void* VSyncCallback(void (*func)(void)) { (void)func; return NULL; }
void setVsyncUserCallback(void (*callback)(void)) { (void)callback; }
void shutdownCDAndFileSystem(void) {}
void CdFlush(void) {}
void StopPAD(void) {}
void SpuQuit(void) {}
void SpuSetIRQ(s32 on) { (void)on; }
void* SpuSetTransferCallback(void* func) { (void)func; return NULL; }
void* SpuSetIRQCallback(void* func) { (void)func; return NULL; }
void SpuSetReverbModeDepth(s32 left, s32 right) { (void)left, (void)right; }
void SpuSetReverbModeType(s32 type) { (void)type; }
s32 StopRCnt(s32 spec) { return spec; }
void CloseEvent(s32 event) { (void)event; }
void setSpuVoiceRelease(s32 voice, s32 rate, s32 mode) { (void)voice, (void)rate, (void)mode; }
void setSpuKeyOff(s32 mask) { (void)mask; }

/* The park stub leaves a load or restart pending: the slowdown replay drops it at the next
 * VSync (with its note), so the next check starts clean. */
static void dropPendingBySlowdown(void) {
    stackActive = 1;
    CHECK(SDL_setenv_unsafe("XG_SLOWDOWN", "1", 1) == 0);
    vblank++;
    stateVBlankPoint();
    CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN") == 0);
    CHECK(!stateBusy());
    CHECK(!stateRestartPending());
}

/* The return to a kept game is pending as a restart is, until it is dropped; the game stays kept. */
static void checkReturnIsPending(void) {
    CHECK(!stateBusy());
    CHECK(!stateKept());
    kept.body = malloc(1); /* Only whether there is one is checked. */
    CHECK(stateKept());
    CHECK(!stateRestartPending());

    stateRequestReturn();
    CHECK(stateBusy());
    CHECK(stateRestartPending());

    dropPendingBySlowdown();
    CHECK(stateKept());
    stateKeptDrop();
    CHECK(!stateKept());
}

/* A harness load owns its VSync before rewind can capture or step back. */
static void checkHarnessLoadPrecedesRewind(int due) {
    const int beforeParks = parks;
    const int beforePolls = rewindPolls;
    const int beforeNotices = notices;
    CHECK(!stateBusy());
    stackActive = 1;
    rewindDue = due;
    harnessLoadArmed = 1;

    vblank++;
    stateVBlankPoint();
    CHECK(parks == beforeParks + 1);
    CHECK(rewindPolls == beforePolls);
    CHECK(stateBusy());
    CHECK(notices == beforeNotices);

    harnessLoadArmed = 0;
    rewindDue = 0;
    dropPendingBySlowdown();
}

static void checkSlowdownDropsRewind(void) {
    const int beforeParks = parks;
    const int beforeNotices = notices;
    CHECK(!stateBusy());

    rewindDue = REWIND_CAPTURE;
    dropPendingBySlowdown();
    CHECK(parks == beforeParks);
    CHECK(notices == beforeNotices);

    rewindDue = REWIND_BACK;
    dropPendingBySlowdown();
    CHECK(parks == beforeParks);
    CHECK(notices == beforeNotices);

    /* The helper clears slowdown. A new request can now reach the park. */
    rewindDue = REWIND_CAPTURE;
    vblank++;
    stateVBlankPoint();
    CHECK(parks == beforeParks + 1);
    CHECK(stateBusy());
    CHECK(!stateRestartPending());

    rewindDue = 0;
    dropPendingBySlowdown();
    CHECK(parks == beforeParks + 1);
    CHECK(notices == beforeNotices);
}

static void checkVramHoldDropsRewind(int due) {
    const int priorFailures = failures;
    const int beforeParks = parks;
    const int beforePolls = rewindPolls;
    const int beforeNotices = notices;
    CHECK(!stateBusy());
    stackActive = 1;

    bookkeepingHeld = 1;
    rewindDue = due;
    vblank++;
    stateVBlankPoint();
    CHECK(rewindPolls == beforePolls + 1);
    CHECK(parks == beforeParks);
    CHECK(notices == beforeNotices);
    CHECK(!stateBusy());

    bookkeepingHeld = 0;
    rewindDue = 0;
    vblank++;
    stateVBlankPoint();
    CHECK(rewindPolls == beforePolls + 2);
    CHECK(parks == beforeParks);
    CHECK(notices == beforeNotices);
    CHECK(!stateBusy());

    rewindDue = due;
    vblank++;
    stateVBlankPoint();
    CHECK(rewindPolls == beforePolls + 3);
    CHECK(parks == beforeParks + 1);
    CHECK(stateBusy());

    rewindDue = 0;
    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "VRAM bookkeeping hold with rewind %d\n", due);
    }
}

static void checkPendingLoadRefusesLoad(int first, int second) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(first);
    CHECK(stateBusy());
    CHECK(pathSlot == first);
    CHECK(notices == 0);

    stateRequestLoad(second);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "Another save or load is under way") == 0);
    CHECK(stateBusy());
    CHECK(pathSlot == first); /* the second never took the request */
    CHECK(parks == 0);

    /* The first is still a load: no save drop clears it, and it parks at the next VSync. */
    stateRequestDropSave(first);
    stateRequestDropSave(second);
    CHECK(stateBusy());
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(stateBusy());
    CHECK(notices == 1);

    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d pending, load of slot %d asked\n", first, second);
    }
}

static void checkPendingLoadRefusesSave(int loadSlot, int saveSlot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(loadSlot);
    CHECK(stateBusy());
    CHECK(pathSlot == loadSlot);
    CHECK(notices == 0);

    stateRequestSave(saveSlot);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not saved") == 0);
    CHECK(strcmp(reason, "Another save or load is under way") == 0);
    CHECK(stateBusy());
    CHECK(pathSlot == loadSlot);
    CHECK(parks == 0);

    stateRequestDropSave(loadSlot);
    CHECK(stateBusy());
    stateRequestDropSave(saveSlot);
    CHECK(stateBusy());
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(stateBusy());
    CHECK(notices == 1);

    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d pending, save of slot %d asked\n", loadSlot, saveSlot);
    }
}

/* Whether the restart is what is pending: no park while the game is off its stack, one at the
 * first active VSync, a later load still refused for the mode change. */
static void checkRestartParksAtActiveVBlank(int slot) {
    const int priorNotices = notices;
    parks = 0;
    stackActive = 0;
    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == priorNotices);

    stackActive = 1;
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(stateBusy());
    CHECK(notices == priorNotices);

    stateRequestLoad(slot);
    CHECK(notices == priorNotices + 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "The game is changing mode") == 0);
    CHECK(stateBusy());
}

static void checkPendingRestartRefusesLoad(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestRestart(0, restartEntry);
    CHECK(stateBusy());

    stateRequestLoad(slot);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "The game is changing mode") == 0);
    CHECK(stateBusy());
    CHECK(pathSlot == 0); /* the load never took the request */
    CHECK(parks == 0);

    checkRestartParksAtActiveVBlank(slot);
    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Restart pending, load of slot %d asked\n", slot);
    }
}

/* A restart asked for before the boot has set the sound driver up waits for it, pending as any
 * other, and is served at the first VSync after it: on the first boot, and on the one that each
 * soft reset leads to. Past the boot the next VSync serves it. */
static void checkRestartWaitsForBoot(int slot) {
    const int priorFailures = failures;
    stackActive = 1;
    anchorDue = 0;
    servesRestart = 1;
    musicStatusFlag = 0; /* power-on */
    for (int boot = 0; boot < 3; boot++) {
        parks = notices = soundErrors = kernelStarts = 0;
        CHECK(musicStatusFlag == 0);
        CHECK(!stateBusy());
        stateRequestRestart(0, softReboot);
        for (int i = 0; i < 2 * SAFE_WAIT; i++) { /* a slow start */
            vblank++;
            stateVBlankPoint();
            stateSafePark();
        }
        CHECK(soundErrors == 0);
        CHECK(kernelStarts == 0);
        CHECK(parks == 0);
        CHECK(notices == 0);
        CHECK(stateBusy());
        CHECK(stateRestartPending());

        stateRequestLoad(slot);
        CHECK(notices == 1);
        CHECK(strcmp(reason, "The game is changing mode") == 0);
        CHECK(stateRestartPending());

        musicStatusFlag = DRIVER_ON;
        vblank++;
        stateVBlankPoint();
        CHECK(parks == 1);
        CHECK(soundErrors == 0);
        CHECK(kernelStarts == 1);
        CHECK(!stateBusy());
    }

    musicStatusFlag = DRIVER_ON;
    parks = notices = soundErrors = kernelStarts = 0;
    stateRequestRestart(0, softReboot);
    CHECK(parks == 0);
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(soundErrors == 0);
    CHECK(kernelStarts == 1);
    CHECK(notices == 0);
    CHECK(!stateBusy());
    servesRestart = 0;

    /* A load shuts nothing down: at the boot's first VSync, as XG_STATE's (main.c). */
    CHECK(musicStatusFlag == 0);
    parks = 0;
    stateRequestLoad(slot);
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    dropPendingBySlowdown();
    musicStatusFlag = DRIVER_ON;
    if (failures != priorFailures) {
        fprintf(stderr, "Restart asked for while the game boots\n");
    }
}

static void checkRestartReplacesPendingLoad(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(slot);
    CHECK(stateBusy());
    CHECK(!stateRestartPending());
    CHECK(pathSlot == slot);

    stateRequestRestart(0, restartEntry);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "The game is changing mode") == 0);
    CHECK(stateBusy());
    CHECK(stateRestartPending());
    CHECK(parks == 0);

    checkRestartParksAtActiveVBlank(slot);
    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d pending, restart asked\n", slot);
    }
}

static void checkRestartReplacesPendingSave(int slot) {
    const uint32_t noticeDelay = 120; /* SAFE_WAIT in savestate.c */
    const uint32_t queuedAt = vblank;
    notices = 0;
    parks = 0;
    pathSlot = 0;
    stackActive = 1;
    anchorDue = 0;
    CHECK(!stateBusy());
    CHECK(!stateRestartPending());
    stateRequestSave(slot);
    CHECK(stateBusy());
    CHECK(!stateRestartPending());
    CHECK(pathSlot == slot);
    CHECK(notices == 0);
    CHECK(parks == 0);

    stateRequestRestart(0, restartEntry);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not saved") == 0);
    CHECK(strcmp(reason, "The game is changing mode") == 0);
    CHECK(stateBusy());
    CHECK(stateRestartPending());

    stateRequestDropSave(slot);
    CHECK(stateBusy());
    stateSafePark();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 1);

    vblank = queuedAt + noticeDelay;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 1);
    CHECK(notices == 1);

    dropPendingBySlowdown();
}

/* A slot number outside the request's range is ignored: nothing queued, no notice. */
static void checkSlotIgnored(int load, int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = -2;
    stackActive = 1;
    CHECK(!stateBusy());
    if (load) {
        stateRequestLoad(slot);
    } else {
        stateRequestSave(slot);
    }
    CHECK(!stateBusy());
    CHECK(notices == 0);
    CHECK(pathSlot == -2);
    CHECK(parks == 0);
    if (failures != priorFailures) {
        fprintf(stderr, "%s of slot %d out of range\n", load ? "Load" : "Save", slot);
        /* A request wrongly taken is cleared so the later checks start clean. */
        if (load) {
            if (stateBusy()) dropPendingBySlowdown();
        } else {
            stateRequestDropSave(slot);
        }
    }
}

/* A load of a slot at either end of its range (the undo file, the last slot) is taken. */
static void checkLoadSlotTaken(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = -2;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(slot);
    CHECK(stateBusy());
    CHECK(notices == 0);
    CHECK(pathSlot == slot);
    CHECK(parks == 0);

    dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d in range\n", slot);
    }
}

/* A slot load the player asked for: no safe point parks it; a VSync with a busy card (card 0
 * or 1) or held VRAM bookkeeping (card -1) keeps it queued without a notice; the first VSync
 * after the hold ends parks once. The park stub leaves the load pending, so a further VSync
 * would park it again: the slowdown replay drops it instead. */
static void checkHoldDefersLoad(int card, int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(slot);
    CHECK(stateBusy());
    CHECK(pathSlot == slot);
    CHECK(notices == 0);

    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(stateBusy());

    if (card >= 0) {
        busyCard[card] = 1;
    } else {
        bookkeepingHeld = 1;
    }
    for (int i = 0; i < 3; i++) {
        vblank++;
        stateVBlankPoint();
        CHECK(parks == 0);
        CHECK(notices == 0);
        CHECK(stateBusy());
    }
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(stateBusy());

    if (card >= 0) {
        busyCard[card] = 0;
    } else {
        bookkeepingHeld = 0;
    }
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(stateBusy());

    dropPendingBySlowdown();
    CHECK(parks == 1);
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d held by %s\n", slot,
                card == 0 ? "busy memory card 0" : card == 1 ? "busy memory card 1" : "VRAM bookkeeping");
    }
}

/* Without a folder for save states a slot load or save is refused with a notice and leaves
 * nothing pending; a load from a named file (XG_STATE) takes its path as given and is still
 * taken, parking at the next active VSync. */
static void checkNoFolderRefusesSlots(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    stackActive = 1;
    noFolder = ENOENT;
    CHECK(!stateBusy());

    stateRequestLoad(slot);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "No folder for save states") == 0);
    CHECK(strcmp(reason, "") == 0);
    CHECK(!stateBusy());

    stateRequestSave(slot);
    CHECK(notices == 2);
    CHECK(strcmp(notice, "No folder for save states") == 0);
    CHECK(strcmp(reason, "") == 0);
    CHECK(!stateBusy());

    vblank++;
    stateVBlankPoint();
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 2);
    CHECK(!stateBusy());

    pathSlot = -2;
    stateRequestLoadFile("x.state");
    CHECK(stateBusy());
    CHECK(notices == 2);
    CHECK(pathSlot == -2); /* the file's path, not a slot's */
    CHECK(parks == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(stateBusy());
    CHECK(notices == 2);

    dropPendingBySlowdown();
    noFolder = ENAMETOOLONG;
    stateRequestSave(slot);
    CHECK(!strcmp(notice, "The file's path is too long") && !stateBusy());
    noFolder = 0;
    if (failures != priorFailures) {
        fprintf(stderr, "No folder for save states, slot %d\n", slot);
    }
}

/* An online session (netplay.c's netplayActive, weak in savestate_internal.h): save states stay
 * off so both players' games stay the same. Off by default, so every other check runs offline. */
static int online, connecting;
int netplayActive(void) { return online; }
int netplayWaiting(void) { return connecting; }
int cdBootDiscNumber(void) { return 1; }
int cdSwapForReset(void) { abort(); }
void cdBootTablesReload(void) {}

static const char onlineOff[] = "Save states are off during an online session";
static const char debugMenuOff[] = "In the Debug menu, you can only load a slot";

/* A player's load or save asked while online is refused with the notice and leaves nothing
 * pending; nothing parks at the next VSync or safe point. */
static void checkOnlineRefusesRequests(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = -2;
    stackActive = 1;
    CHECK(!stateBusy());
    online = !connecting;

    stateRequestLoad(slot);
    CHECK(notices == 1);
    CHECK(strcmp(notice, onlineOff) == 0);
    CHECK(strcmp(reason, "") == 0);
    CHECK(!stateBusy());
    CHECK(pathSlot == -2); /* never taken */

    stateRequestSave(slot);
    CHECK(notices == 2);
    CHECK(strcmp(notice, onlineOff) == 0);
    CHECK(strcmp(reason, "") == 0);
    CHECK(!stateBusy());
    CHECK(pathSlot == -2);

    vblank++;
    stateVBlankPoint();
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 2);
    CHECK(!stateBusy());

    online = 0;
    if (stateBusy()) dropPendingBySlowdown();
    stateRequestDropSave(slot);
    if (failures != priorFailures) {
        fprintf(stderr, "Online session, slot %d asked\n", slot);
    }
}

/* A load taken before the session starts is dropped at the next VSync with the notice, not
 * parked. */
static void checkOnlineDropsPendingLoad(int slot) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    pathSlot = -2;
    stackActive = 1;
    CHECK(!stateBusy());
    stateRequestLoad(slot);
    CHECK(stateBusy());
    CHECK(pathSlot == slot);
    CHECK(notices == 0);

    online = 1;
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    CHECK(!stateBusy());
    CHECK(notices == 1);
    CHECK(strcmp(notice, onlineOff) == 0);
    CHECK(strcmp(reason, "") == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    CHECK(notices == 1);
    CHECK(!stateBusy());

    online = 0;
    if (stateBusy()) dropPendingBySlowdown();
    if (failures != priorFailures) {
        fprintf(stderr, "Load of slot %d pending, online session started\n", slot);
    }
}

/* An anchor due at a safe point while online is dropped quietly: no park, no notice, nothing
 * left pending. Offline the same safe point parks for it. */
static void checkOnlineDropsAnchorQuietly(void) {
    const int priorFailures = failures;
    notices = 0;
    parks = 0;
    stackActive = 1;
    CHECK(!stateBusy());
    anchorDue = 1;
    online = 1;
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(!stateBusy());

    online = 0;
    stateSafePark();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(!stateBusy());

    anchorDue = 0;
    if (failures != priorFailures) {
        fprintf(stderr, "Anchor due at a safe point, online session\n");
    }
}

static void checkSeparateWorldDropsAnchorQuietly(void) {
    const int priorFailures = failures;
    max_align_t worldMarker;
    stackActive = 1;
    parks = notices = 0;
    CHECK(!stateBusy());

    anchorDue = 1;
    currentWorld = (HwWorld*)&worldMarker; /* Only the pointer is checked. */
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(!stateBusy());

    currentWorld = NULL;
    anchorDue = 0;
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 0);
    CHECK(!stateBusy());

    anchorDue = 1;
    stateSafePark();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(!stateBusy());

    anchorDue = 0;
    currentWorld = NULL;
    if (failures != priorFailures) {
        fprintf(stderr, "Anchor due at a safe point, separate hardware world\n");
    }
}

#if defined(__x86_64__) || defined(__aarch64__)
static void checkInactiveStackRequests(int slot) {
    static unsigned char stackMarker;
    static const char slotRefusal[] = "Save states need the game on its own stack (not in this build)";
    const char* why = NULL;
    notices = 0;
    pathSlot = -2;
    stackActive = 0;
    stackBase = NULL;
    CHECK(!stateBusy());

    stateRequestSave(slot);
    CHECK(notices == 1);
    CHECK(strcmp(notice, slotRefusal) == 0);
    CHECK(strcmp(reason, "") == 0);
    CHECK(pathSlot == -2);
    CHECK(!stateBusy());

    stateRequestLoad(slot);
    CHECK(notices == 2);
    CHECK(strcmp(notice, slotRefusal) == 0);
    CHECK(strcmp(reason, "") == 0);
    CHECK(pathSlot == -2);
    CHECK(!stateBusy());

    CHECK(!stateRestartAvailable(&why));
    CHECK(why != NULL && strcmp(why, "Needs the game on its own stack (not in this build)") == 0);

    stackBase = &stackMarker; /* Availability only checks whether the base exists. */
    why = "prefilled reason";
    CHECK(stateRestartAvailable(&why));
    CHECK(why == NULL);
    stateRequestSave(slot);
    CHECK(stateBusy());
    CHECK(pathSlot == slot);
    CHECK(notices == 2);
    stateRequestDropSave(slot);
    CHECK(!stateBusy());

    stackActive = 1;
    stackBase = NULL;
}
#endif

static void checkSafeFileSaveParksAtSafePoint(void) {
    stackActive = 1;
    parks = 0;
    notices = 0;
    CHECK(!stateBusy());
    CHECK(stateRequestFile(0, "safe-replay.state", 1));
    CHECK(stateBusy());

    /* Slot saves report a wait after 120 VBlanks. File saves wait quietly. */
    for (int i = 0; i < 120; i++) {
        vblank++;
        stateVBlankPoint();
        CHECK(stateBusy());
        CHECK(parks == 0);
        CHECK(notices == 0);
    }

    stateSafePark();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(stateBusy());
    stateRequestDropSave(-1); /* File requests use slot -1. */
    CHECK(!stateBusy());
}

static void checkRegularFileSaveParksAtVBlank(void) {
    stackActive = 1;
    parks = 0;
    notices = 0;
    CHECK(!stateBusy());
    CHECK(stateRequestFile(0, "regular-replay.state", 0));
    CHECK(stateBusy());

    stateSafePark();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(parks == 1);
    CHECK(notices == 0);
    CHECK(stateBusy());
    stateRequestDropSave(-1);
    CHECK(!stateBusy());
}

static void checkLongFileRequests(int slot) {
    stackActive = 1;
    parks = notices = 0;
    CHECK(!stateBusy());
    stateRequestSave(slot);
    CHECK(stateBusy());
    CHECK(requestPathSize > sizeof "/tmp/");
    if (requestPathSize <= sizeof "/tmp/") {
        stateRequestDropSave(slot);
        return;
    }

    char* path = malloc(requestPathSize + 1);
    CHECK(path != NULL);
    if (path == NULL) {
        stateRequestDropSave(slot);
        return;
    }
    memset(path, 'a', requestPathSize);
    memcpy(path, "/tmp/", sizeof "/tmp/" - 1);
    path[requestPathSize] = '\0';

    /* A refused named load leaves the slot save's path and ownership intact. */
    char slotPath[32];
    snprintf(slotPath, sizeof slotPath, "slot%d.state", slot);
    const int beforeRecovery = recoveries;
    CHECK(!stateRequestFile(1, path, 0));
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "The file's path is too long") == 0);
    CHECK(recoveries == beforeRecovery);
    CHECK(strcmp(requestPath, slotPath) == 0);
    stateRequestDropSave(-1);
    CHECK(stateBusy());
    stateRequestDropSave(slot);
    CHECK(!stateBusy());

    /* Try both file entry points with one byte too many. */
    notices = 0;
    CHECK(!stateRequestFile(0, path, 1));
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not saved") == 0);
    CHECK(strcmp(reason, "The file's path is too long") == 0);
    CHECK(!stateBusy());
    stateSafePark();
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    CHECK(notices == 1);
    CHECK(!stateBusy());
    stateRequestDropSave(-1);

    notices = 0;
    stateRequestLoadFile(path);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "The file's path is too long") == 0);
    CHECK(!stateBusy());
    vblank++;
    stateVBlankPoint();
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 1);
    CHECK(!stateBusy());
    CHECK(recoveries == beforeRecovery);
    if (stateBusy()) dropPendingBySlowdown();

    path[requestPathSize - 1] = '\0';
    notices = 0;
    CHECK(stateRequestFile(0, path, 1));
    CHECK(stateBusy());
    CHECK(strcmp(requestPath, path) == 0);
    stateRequestDropSave(-1);
    CHECK(!stateBusy());

    stateRequestLoadFile(path);
    CHECK(stateBusy());
    CHECK(strcmp(requestPath, path) == 0);
    CHECK(notices == 0);
    dropPendingBySlowdown();
    free(path);
}

/* The photo request arrives at its own frame point. An earlier request
 * still parks at its original point, with its original slot or direction. */
static void checkPhotoPriority(int slot) {
    stackActive = 1;
    parks = notices = 0;
    CHECK(!stateBusy());
    stateRequestSave(slot);
    CHECK(statePhotoPark() == STATE_PHOTO_BUSY);
    CHECK(!parks && req.kind == REQ_SAVE && req.slot == slot && req.safe);
    stateVBlankPoint();
    CHECK(!parks);
    stateSafePark();
    CHECK(parks == 1 && !notices);
    stateRequestDropSave(slot);

    stateRequestLoad(slot);
    CHECK(statePhotoPark() == STATE_PHOTO_BUSY);
    CHECK(parks == 1 && req.kind == REQ_LOAD && req.slot == slot);
    stateVBlankPoint();
    CHECK(parks == 2 && !notices);
    dropPendingBySlowdown();

    notices = 0;
    rewindDue = REWIND_BACK;
    CHECK(statePhotoPark() == STATE_PHOTO_BUSY);
    CHECK(!stateBusy() && parks == 2);
    stateVBlankPoint();
    CHECK(statePhotoPark() == STATE_PHOTO_BUSY);
    CHECK(parks == 3 && req.kind == REQ_REWIND && req.rewind == REWIND_BACK);
    rewindDue = 0;
    dropPendingBySlowdown();

    /* A card access, world, intermediate picture or replay gets no
     * pending request and no save-state notice. */
    max_align_t world;
    busyCard[1] = 1;
    CHECK(statePhotoPark() == STATE_PHOTO_REFUSED);
    busyCard[1] = 0;
    currentWorld = (HwWorld*)&world;
    CHECK(statePhotoPark() == STATE_PHOTO_REFUSED);
    currentWorld = NULL;
    bookkeepingHeld = 1;
    CHECK(statePhotoPark() == STATE_PHOTO_REFUSED);
    bookkeepingHeld = 0;
    savedModuleOnHeap = 1;
    CHECK(statePhotoPark() == STATE_PHOTO_REFUSED);
    savedModuleOnHeap = 0;
    online = 1;
    CHECK(statePhotoPark() == STATE_PHOTO_REFUSED);
    online = 0;
    CHECK(SDL_setenv_unsafe("XG_SLOWDOWN", "1", 1) == 0);
    CHECK(statePhotoPark() == STATE_PHOTO_REFUSED);
    CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN") == 0);
    CHECK(!stateBusy() && parks == 3 && !notices);

    CHECK(statePhotoPark() == STATE_PHOTO_PARKED);
    CHECK(req.kind == REQ_PHOTO && parks == 4 && !stateAvailable(NULL));
    stateVBlankPoint();
    stateSafePark();
    CHECK(parks == 4 && req.kind == REQ_PHOTO);
    CHECK(rewindPhotoEnds == 0);
    statePhotoDrop();
    CHECK(rewindPhotoEnds == 1);
    req.kind = REQ_NONE; /* the stand-in leaves the park pending */
    CHECK(stateAvailable(NULL));

    kept.body = malloc(1);
    CHECK(stateKept());
    CHECK(statePhotoPark() == STATE_PHOTO_PARKED);
    stateRequestReturn();
    CHECK(parks == 5 && req.kind == REQ_PHOTO && stateKept());
    req.kind = REQ_NONE;
    stateKeptDrop();
}

static void checkWaitingStart(void) {
    const PortStartRequest scene = {.field = 12, .disc = 1, .party = {0, 255, 255}};
    const char* why;
    CHECK(stateRestartAvailable(NULL));
    CHECK(portRequestStart(&scene));
    CHECK(!stateRestartAvailable(&why) && why && !strcmp(why, "Another start is already waiting."));
    portStartPrepare();
    CHECK(!stateRestartAvailable(NULL));
    portStartState();
    CHECK(portSceneReplayActive() && stateRestartAvailable(&why) && !why);
    portStartPrepare();
}

static void checkDebugMenuRequests(int saveSlot, int loadSlot) {
    const int priorFailures = failures;
    const char* why = NULL;
    notices = parks = 0;
    pathSlot = -2;
    stackActive = 1;
    CHECK(!stateBusy());
    CHECK(portRequestDebugMenu());
    portStartPrepare();
    CHECK(portTakeDebugMenu() && portDebugMenuActive());

    CHECK(!stateAvailable(&why) && why != NULL && strcmp(why, debugMenuOff) == 0);
    CHECK(stateRestartAvailable(&why) && why == NULL);

    stateRequestSave(saveSlot);
    CHECK(notices == 1 && strcmp(notice, debugMenuOff) == 0 && strcmp(reason, "") == 0);
    CHECK(!stateBusy() && pathSlot == -2);

    stateRequestLoad(loadSlot);
    CHECK(notices == 1 && stateBusy() && req.kind == REQ_LOAD && pathSlot == loadSlot && portDebugMenuActive());
    req.kind = REQ_NONE;
    pathSlot = -2;
    stateRequestLoadFile("named.state");
    CHECK(notices == 2 && strcmp(notice, debugMenuOff) == 0 && strcmp(reason, "") == 0);
    CHECK(!stateBusy() && pathSlot == -2);

    stateRequestLoad(STATE_UNDO);
    CHECK(notices == 3 && strcmp(notice, debugMenuOff) == 0 && strcmp(reason, "") == 0);
    CHECK(!stateBusy() && pathSlot == -2);

    online = 1;
    stateRequestLoad(loadSlot);
    CHECK(!stateBusy() && pathSlot == -2 && !strcmp(notice, onlineOff));
    online = 0;
    stackActive = 0;
    stackBase = NULL;
    stateRequestLoad(loadSlot);
    CHECK(!stateBusy() && pathSlot == -2 && portDebugMenuActive());
    stackActive = 1;

    /* Photo mode remains allowed while the Debug menu runs and does not ask
     * rewindWanted when save states are already off. */
    rewindDue = REWIND_BACK;
    CHECK(statePhotoPark() == STATE_PHOTO_PARKED);
    statePhotoDrop();
    req.kind = REQ_NONE;
    rewindDue = 0;

    portDebugMenuClear();
    CHECK(stateAvailable(&why) && why == NULL);
    if (failures != priorFailures) {
        fprintf(stderr, "Debug menu slot request checks failed\n");
    }
}

static void checkSoftReset(int saveSlot, int loadSlot) {
    const int priorFailures = failures;
    notices = parks = anchorDrops = rewindResets = 0;
    stackActive = 1;
    CHECK(!stateBusy());

    /* A pending save waiting for a safe point is dropped on soft reset, along with the old anchor and rewind history. */
    stateRequestSave(saveSlot);
    CHECK(stateBusy() && req.kind == REQ_SAVE && req.safe && req.notifyPending);
    stateSoftReset();
    CHECK(!stateBusy() && req.kind == REQ_NONE && !req.safe && !req.exact && !req.notifyPending);
    CHECK(anchorDrops == 1 && rewindResets == 1);
    vblank += 200;
    stateVBlankPoint();
    stateSafePark();
    CHECK(parks == 0 && notices == 0);

    /* After a soft reset, loading a slot, undoing the last load, saving again, and starting rewind anew all work. */
    stateRequestLoad(loadSlot);
    CHECK(stateBusy() && req.kind == REQ_LOAD && req.slot == loadSlot);
    stateVBlankPoint();
    CHECK(parks == 1);
    dropPendingBySlowdown();

    notices = parks = 0;
    stateRequestLoad(STATE_UNDO);
    CHECK(stateBusy() && req.kind == REQ_LOAD && req.slot == STATE_UNDO);
    stateVBlankPoint();
    CHECK(parks == 1);
    dropPendingBySlowdown();

    notices = parks = 0;
    stateRequestSave(saveSlot);
    CHECK(stateBusy() && req.kind == REQ_SAVE && req.slot == saveSlot);
    stateSafePark();
    CHECK(parks == 1);
    stateRequestDropSave(saveSlot);

    notices = parks = 0;
    rewindDue = REWIND_CAPTURE;
    stateVBlankPoint();
    CHECK(parks == 1 && req.kind == REQ_REWIND && req.rewind == REWIND_CAPTURE);
    rewindDue = 0;
    req.kind = REQ_NONE;

    /* A soft reset asked for in the middle of a pending load leaves the load untouched. */
    notices = parks = 0;
    stateRequestLoad(loadSlot);
    approvedLoad.active = 1;
    stateSoftReset();
    CHECK(stateBusy() && req.kind == REQ_LOAD && req.slot == loadSlot && approvedLoad.active == 1);
    CHECK(anchorDrops == 1 && rewindResets == 1);
    approvedLoad.active = 0;
    dropPendingBySlowdown();

    /* Pending restart, return, and photo requests are left untouched. */
    notices = parks = 0;
    stateRequestRestart(0, restartEntry);
    stateSoftReset();
    CHECK(stateBusy() && req.kind == REQ_RESTART && req.entry == restartEntry);
    CHECK(anchorDrops == 1 && rewindResets == 1);
    req.kind = REQ_NONE;

    kept.body = malloc(1);
    stateRequestReturn();
    stateSoftReset();
    CHECK(stateBusy() && req.kind == REQ_RETURN && stateKept());
    CHECK(anchorDrops == 1 && rewindResets == 1);
    req.kind = REQ_NONE;
    stateKeptDrop();

    CHECK(statePhotoPark() == STATE_PHOTO_PARKED);
    stateSoftReset();
    CHECK(req.kind == REQ_PHOTO && anchorDrops == 1 && rewindResets == 1);
    statePhotoDrop();
    req.kind = REQ_NONE;

    /* A match taking over the game keeps its restart, even while waiting. */
    connecting = 1;
    stateRequestRestart(1, softReboot);
    stateSoftReset();
    CHECK(req.kind == REQ_RESTART && req.keep && req.entry == softReboot);
    CHECK(anchorDrops == 1 && rewindResets == 1);
    req.kind = REQ_NONE;
    connecting = 0;

    /* A save can have been asked for before the wait. A running match
     * protects it, but a host still playing alone leaves that game on reset. */
    stateRequestSave(saveSlot);
    CHECK(req.kind == REQ_SAVE && req.safe && req.notifyPending);
    online = 1;
    stateSoftReset();
    CHECK(req.kind == REQ_SAVE && req.safe && req.notifyPending);
    CHECK(anchorDrops == 1 && rewindResets == 1);
    online = 0;

    connecting = 1;
    stateSoftReset();
    CHECK(req.kind == REQ_NONE && !req.safe && !req.exact && !req.notifyPending);
    CHECK(anchorDrops == 2 && rewindResets == 2);
    stateRequestDropSave(saveSlot); /* leave later checks independent on failure */
    connecting = 0;

    if (failures != priorFailures) {
        fprintf(stderr, "Soft reset state cleanup failed\n");
    }
}

int main(void) {
    const int saveSlot = 2, loadSlot = 3;
    checkLateRead(MODE_LIST, GVK_LATE_LIST, 0);
    checkLateRead(MODE_SAVE, GVK_LATE_BODY, 1);
    checkLoadedReport(LOADS_RAW, 0, 1, "this build", -1, 0, "", "Loaded slot 2 (Field 10)");
    /* Case 1: same build at another address (PIE release and dev builds), plain note and plain log. */
    checkLoadedReport(LOADS_CONVERTED, 1, 1, "this build", -1, 0, "", "Loaded slot 2 (Field 10)");
    checkLoadedReport(LOADS_CONVERTED, 1, 0, "this build", -1, 0, "", "Loaded slot 2 (Field 10)");
    checkLoadedReport(LOADS_CONVERTED, 1, 1, "this build", 4, 0, "",
                      "Loaded slot 2 (Field 10), 4 s before it was saved");
    checkLoadedReport(LOADS_CONVERTED, 1, 1, "this build", -1, 2, "",
                      "Loaded slot 2 (Field 10): 2 values not carried (the log lists them)");
    /* Case 2: another version keeps its notice and versioned log. */
    checkLoadedReport(LOADS_CONVERTED, 0, 0, "version 2026.12.20.0", -1, 0, "Converted from another version",
                      "Loaded slot 2 (Field 10), converted from version 2026.12.20.0");
    checkLoadedReport(LOADS_CONVERTED, 0, 0, "version 2026.12.20.0", 3, 5, "Converted from another version",
                      "Loaded slot 2 (Field 10), converted from version 2026.12.20.0, 3 s before it was saved: "
                      "5 values not carried (the log lists them)");
    /* Case 3: another build of the same version (and unversioned another build) keeps its converted log. */
    checkLoadedReport(LOADS_CONVERTED, 0, 1, "another build of the port", -1, 0, "",
                      "Loaded slot 2 (Field 10), converted from another build of the port");
    checkLoadedReport(LOADS_CONVERTED, 0, 0, "another build of the port", -1, 0, "Converted from another version",
                      "Loaded slot 2 (Field 10), converted from another build of the port");
    /* Same build without this installation's MAC (e.g. another machine or relocation check). */
    checkLoadedReport(LOADS_CONVERTED, 0, 1, "this version, not saved by this installation", -1, 0, "",
                      "Loaded slot 2 (Field 10), converted from this version, not saved by this installation");
    checkLoadResetsSpritePrecision();
    checkPhotoKeepsRoom();
    CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN") == 0);
    CHECK(stateSlotsPortable());
    CHECK(!stateBusy());
    const char* restartWhy = "prefilled reason";
    CHECK(stateRestartAvailable(&restartWhy));
    CHECK(restartWhy == NULL);

    const int priorParks = parks;
    const int priorNotices = notices;
    overlayCd = 1;
    CHECK(!stateRestartAvailable(&restartWhy));
    CHECK(restartWhy != NULL &&
          strcmp(restartWhy, "Not during the slowdown replay or with XG_OVERLAY_CD") == 0);
    CHECK(!stateBusy());
    CHECK(parks == priorParks);
    CHECK(notices == priorNotices);

    overlayCd = 0;
    restartWhy = "prefilled reason";
    CHECK(stateRestartAvailable(&restartWhy));
    CHECK(restartWhy == NULL);
    CHECK(!stateBusy());
    CHECK(parks == priorParks);
    CHECK(notices == priorNotices);

    stateRequestSave(saveSlot);
    CHECK(stateBusy());
    CHECK(!stateRestartAvailable(&restartWhy));
    CHECK(restartWhy != NULL &&
          strcmp(restartWhy, "Please wait for the current save, load or mode change.") == 0);
    CHECK(notices == 0);
    CHECK(parks == 0);

    stateRequestLoad(loadSlot);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Not loaded") == 0);
    CHECK(strcmp(reason, "Another save waits for a safe point") == 0);
    CHECK(stateBusy());
    CHECK(parks == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 1);

    stateSafePark();
    CHECK(parks == 1);
    CHECK(stateBusy());
    CHECK(notices == 1);

    stateRequestDropSave(loadSlot);
    CHECK(stateBusy());
    stateRequestDropSave(saveSlot);
    CHECK(!stateBusy());
    CHECK(stateRestartAvailable(&restartWhy));
    CHECK(restartWhy == NULL);

    notices = 0;
    parks = 0;
    portableOn = 0;
    stateRequestSave(saveSlot);
    CHECK(notices == 1);
    CHECK(strcmp(reason, "This build has no state schema") == 0);
    CHECK(!stateBusy());

    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    stateSafePark();
    CHECK(parks == 0);
    CHECK(notices == 1);
    CHECK(!stateBusy());

    portableOn = 1;
    stateRequestSave(saveSlot);
    CHECK(stateBusy());
    CHECK(notices == 1);
    stateRequestDropSave(saveSlot);
    CHECK(!stateBusy());

    /* SAFE_WAIT in savestate.c is 120 vblanks. */
    const uint32_t noticeDelay = 120;
    notices = 0;
    parks = 0;
    const uint32_t queuedAt = vblank;
    stateRequestSave(saveSlot);
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 0);

    while (vblank < queuedAt + noticeDelay - 1) {
        vblank++;
        stateVBlankPoint();
        CHECK(stateBusy());
        CHECK(parks == 0);
        CHECK(notices == 0);
    }

    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Saving to slot %d") == 0);
    CHECK(strcmp(reason, "Waiting for a safe point") == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 1);

    stateRequestDropSave(saveSlot);
    CHECK(!stateBusy());

    /* The wait notice is due at VBlank zero when the counter wraps. */
    notices = 0;
    vblank = UINT32_MAX - 119;
    stateRequestSave(saveSlot);
    CHECK(stateBusy());

    vblank += 119;
    stateVBlankPoint();
    CHECK(notices == 0);

    vblank++;
    CHECK(vblank == 0);
    stateVBlankPoint();
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Saving to slot %d") == 0);
    CHECK(strcmp(reason, "Waiting for a safe point") == 0);

    vblank++;
    stateVBlankPoint();
    CHECK(notices == 1);

    stateRequestDropSave(saveSlot);
    CHECK(!stateBusy());

    checkBusyCardDefersSave(0, saveSlot);
    checkBusyCardDefersSave(1, loadSlot);
    checkSeparateWorldDefersSave(saveSlot);
    checkSavedModuleDefersSave(saveSlot);
    checkSavedModuleDefersSave(loadSlot);
    checkBetweenAnchorsParksSave(saveSlot);

    notices = 0;
    parks = 0;
    CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN") == 0);
    stateRequestLoad(loadSlot);
    CHECK(stateBusy());
    CHECK(notices == 0);
    CHECK(parks == 0);

    CHECK(SDL_setenv_unsafe("XG_SLOWDOWN", "1", 1) == 0);
    vblank++;
    stateVBlankPoint();
    CHECK(parks == 0);
    CHECK(!stateBusy());
    CHECK(notices == 1);
    CHECK(strcmp(notice, "Save states are off") == 0);
    CHECK(strcmp(reason, "Not during the slowdown replay or with XG_OVERLAY_CD") == 0);

    CHECK(SDL_unsetenv_unsafe("XG_SLOWDOWN") == 0);
    vblank++;
    stateVBlankPoint();
    CHECK(!stateBusy());
    CHECK(parks == 0);
    CHECK(notices == 1);

    checkSlowdownDropsRewind();
    checkHarnessLoadPrecedesRewind(REWIND_CAPTURE);
    checkHarnessLoadPrecedesRewind(REWIND_BACK);
    checkReturnWithoutKeptGamePreservesSave(saveSlot);
    checkReturnIsPending();

    checkPendingLoadRefusesLoad(loadSlot, saveSlot);
    checkPendingLoadRefusesSave(loadSlot, saveSlot);
    checkPendingLoadRefusesSave(loadSlot, loadSlot);
    checkPendingRestartRefusesLoad(loadSlot);
    checkRestartReplacesPendingLoad(loadSlot);
    checkRestartReplacesPendingSave(saveSlot);
    checkRestartWaitsForBoot(loadSlot);

    checkSlotIgnored(1, -1);
    checkSlotIgnored(1, STATE_SLOTS + 1);
    checkSlotIgnored(0, STATE_UNDO);
    checkSlotIgnored(0, STATE_SLOTS + 1);
    checkLoadSlotTaken(STATE_UNDO);
    checkLoadSlotTaken(STATE_SLOTS);

    checkHoldDefersLoad(0, loadSlot);
    checkHoldDefersLoad(1, loadSlot);
    checkHoldDefersLoad(-1, loadSlot);
    checkVramHoldDropsRewind(REWIND_BACK);
    checkVramHoldDropsRewind(REWIND_CAPTURE);

    checkNoFolderRefusesSlots(saveSlot);

    checkOnlineRefusesRequests(loadSlot);
    checkOnlineRefusesRequests(saveSlot);
    connecting = 1;
    checkOnlineRefusesRequests(loadSlot);
    CHECK(!stateAvailable(NULL) && !stateRestartAvailable(NULL));
    CHECK(statePhotoPark() == STATE_PHOTO_REFUSED);
    rewindDue = REWIND_BACK;
    stateVBlankPoint();
    CHECK(!stateBusy() && !parks);
    rewindDue = 0;
    connecting = 0;
    checkOnlineDropsPendingLoad(loadSlot);
    checkOnlineDropsAnchorQuietly();
    checkSeparateWorldDropsAnchorQuietly();

    checkSafeFileSaveParksAtSafePoint();
    checkRegularFileSaveParksAtVBlank();
    checkLongFileRequests(saveSlot);

#if defined(__x86_64__) || defined(__aarch64__)
    checkInactiveStackRequests(saveSlot);
#endif

    checkPhotoPriority(saveSlot);
    checkWaitingStart();
    checkDebugMenuRequests(saveSlot, loadSlot);
    checkSoftReset(saveSlot, loadSlot);

    /* stateFillAbout filters m1D34_currentParty by m1D30_partyMemberBitField & m1D32_partyFrameMask,
     * as the game's menu and save summary do (m_801C65F4.c, m_801C8D78.c). */
    {
        static FieldScriptData loadedFieldScript;
        memset(&gameState, 0, sizeof gameState);
        gameMode = FIELD_MODE;
        rawFieldScriptData = &loadedFieldScript;
        kernelAndFieldStatesSynced = 0;
        fieldMapNumber = gameState.m231A_fieldID = 199;
        fieldVars[0] = 105;
        gameState.m1930_fieldVarsBackup[0] = 77;
        gameState.m1D34_currentParty[0] = 0;
        gameState.m1D34_currentParty[1] = 5;
        gameState.m1D34_currentParty[2] = 0xFF;
        gameState.m26C_party[0].m62_Level = 33;
        gameState.m26C_party[5].m62_Level = 26;
        gameState.m1D30_partyMemberBitField = 0x0821;
        gameState.m1D32_partyFrameMask = 0xF7DD; /* Rico masked out in Kislev Capital */
        StateAbout about;
        stateFillAbout(&about);
        CHECK(about.room == 199 && about.step == 105);
        CHECK(about.party[0] == 0 && about.level[0] == 33);
        CHECK(about.party[1] == -1 && about.level[1] == 0);
        CHECK(about.party[2] == -1 && about.level[2] == 0);

        /* Right after portResetGameMode(1) while bootField is still loading:
         * fieldVars, kernelAndFieldStatesSynced and rawFieldScriptData are zeroed
         * until initFieldData copies m1930_fieldVarsBackup into fieldVars. */
        rawFieldScriptData = NULL;
        fieldVars[0] = 0;
        gameState.m1930_fieldVarsBackup[0] = 105;
        stateFillAbout(&about);
        CHECK(about.room == 199 && about.step == 105);
        rawFieldScriptData = &loadedFieldScript;

        /* Right after Continue / a field change (kernelAndFieldStatesSynced == 1):
         * m1930_fieldVarsBackup[0] holds the loaded save's chapter while fieldVars[0] is still 0. */
        kernelAndFieldStatesSynced = 1;
        fieldVars[0] = 0;
        gameState.m1930_fieldVarsBackup[0] = 105;
        stateFillAbout(&about);
        CHECK(about.room == 199 && about.step == 105);
        kernelAndFieldStatesSynced = 0;

        /* Title > Continue > Load still says Finished. The title script
         * remains live while the card has already replaced gameState. */
        fieldMapNumber = 490;
        stateFillAbout(&about);
        CHECK(about.room == 199 && about.step == 105 && about.level[0] == 33);
        gameState.m231A_fieldID = 0x400;
        stateFillAbout(&about);
        CHECK(about.room == -1 && about.step == 105);
        /* Only the field flags changed: live script progress still wins. */
        fieldMapNumber = 199 | 0xC000;
        gameState.m231A_fieldID = 199;
        fieldVars[0] = 106;
        stateFillAbout(&about);
        CHECK(about.room == 199 && about.step == 106);

        /* Nothing masked: all three members appear in order. */
        gameState.m1D34_currentParty[0] = 0;
        gameState.m1D34_currentParty[1] = 2;
        gameState.m1D34_currentParty[2] = 1;
        gameState.m26C_party[0].m62_Level = 63;
        gameState.m26C_party[2].m62_Level = 62;
        gameState.m26C_party[1].m62_Level = 61;
        gameState.m1D30_partyMemberBitField = 0x09FF;
        gameState.m1D32_partyFrameMask = 0xF7FF;
        stateFillAbout(&about);
        CHECK(about.party[0] == 0 && about.level[0] == 63);
        CHECK(about.party[1] == 2 && about.level[1] == 62);
        CHECK(about.party[2] == 1 && about.level[2] == 61);

        /* Bit cleared in m1D30_partyMemberBitField omits that slot while keeping the rest. */
        gameState.m1D34_currentParty[1] = 5;
        gameState.m1D34_currentParty[2] = 2;
        gameState.m1D30_partyMemberBitField = 0x0005;
        gameState.m1D32_partyFrameMask = 0xFFFF;
        stateFillAbout(&about);
        CHECK(about.party[0] == 0 && about.level[0] == 63);
        CHECK(about.party[1] == -1 && about.level[1] == 0);
        CHECK(about.party[2] == 2 && about.level[2] == 62);
    }

    /* Run last because the park stub leaves the restart queued. */
    connecting = 1; /* the connection's own restart still gets through */
    checkRestartWaitsForActiveVBlank();

    if (failures == 0) puts("staterequesttest: ok");
    return failures != 0;
}
