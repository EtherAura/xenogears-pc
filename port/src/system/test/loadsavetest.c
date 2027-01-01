/* Made-up cards and drive. Run the restart dispatcher, reset and undo writer
 * together. gameplay_loadsavetest exercises the game's restore separately. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "card/savecheck.h"
#include "cd/verify.h"
#include "pc_wide.h"
#include "system/gameplay.h"
#include "system/hw.h"
#include "system/loadsave.h"
#include "system/statefile.h"
#include "test/env.h"

static int serveSave(void) { abort(); }
struct XgState;
static void parkedGameIo(struct XgState* s);
static void restore(const StateHeader* h, const uint8_t* body, int converted);
#define XG_STATE_RESTART_TEST
#include "../savestate.c"

/* Supply the images in memory. Count even a lookup that finds no save. */
static int opens, lists, reads;
#define cardImagesInit() ((void)++opens)
#define cardGameSaves(...) (++lists, cardGameSaves(__VA_ARGS__))
#define cardGameSaveBlock(save) (++reads, cardGameSaveBlock(save))
#include "../loadsave.c"
#undef cardGameSaveBlock
#undef cardGameSaves
#undef cardImagesInit

static int checks, failures;
#include "test/check.h"

GameState gameState;
s16 musicStatusFlag = 1;
static int drive, other, wrongRegion, swaps, reloads, probes, restores, reject;
static int online, connecting, overlay, ps1, cardInUse, moduleOnHeap;
static int parked, parks, resets, captures, noMemory, notices;
static uint32_t frame;
static void (*nextEntry)(void);
static char notice[128], undo[1100];
static uint8_t original[CARD_BLOCK];

int cardSaveGameTables(CardSaveTables* out) {
    *out = (CardSaveTables){0};
    for (int i = 0; i < CARD_LIMITS; i++) out->limit[i] = 128;
    return 1;
}

int cdBootDiscNumber(void) { return drive; }
const char* cdSwapPath(int which) { return which && other ? "other.cue" : NULL; }
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    (void)why;
    (void)size;
    probes++;
    EXPECT(!strcmp(path, "other.cue"));
    info->disc = other;
    strcpy(info->region, wrongRegion ? "XX" : REGION);
    return 1;
}
int cdSwapForReset(void) {
    swaps++;
    if (!other) return 0;
    int old = drive;
    drive = other;
    other = old;
    return 1;
}
void cdBootTablesReload(void) { reloads++; }

int netplayActive(void) { return online; }
int netplayWaiting(void) { return connecting; }
int32_t portOverlayCd(void) { return overlay; }
int ps1StartPending(void) { return ps1; }
int cardBusy(int slot) { return slot == 1 && cardInUse; }
int portSavedModuleOnHeap(void) { return moduleOnHeap; }
int vramBookkeepingHeld(void) { return 0; }
void presentNotice(const char* fmt, ...) {
    notices++;
    snprintf(notice, sizeof notice, "%s", fmt);
}
void presentNoticeText(const char* text, const char* why) {
    (void)why;
    presentNotice(text);
}
void presentNoticeWhy(const char* why, const char* fmt, ...) {
    (void)why;
    notices++;
    snprintf(notice, sizeof notice, "%s", fmt);
}

/* Limit the parked game to gameState and the real battle speed chunks. */
static void parkedGameIo(XgState* s) {
    XG_STATE_VAR(s, gameState);
    battleSpeedStateIo(s);
}

uint8_t* stateCapture(size_t* size, uint32_t flags) {
    EXPECT(parked && !flags);
    captures++;
    if (noMemory) return NULL;
    XgState s = {.mode = MODE_SAVE, .part = "test"};
    parkedGameIo(&s);
    EXPECT(!s.failed);
    *size = s.size;
    return s.out;
}
static int fromSlot, convertedSlot;
static void restore(const StateHeader* h, const uint8_t* body, int converted) {
    EXPECT(parked && !stateKept() && !portDebugMenuActive());
    if (req.kind == REQ_LOAD) {
        fromSlot++;
        convertedSlot = converted;
    } else {
        EXPECT(!converted);
    }
    XgState s = {.mode = MODE_LOAD, .part = "test"};
    stateChunkBegin(&s.in, body, h->bodySize);
    parkedGameIo(&s);
    EXPECT(!s.failed && xgStateAtEnd(&s));
}
void pcResumeGame(void) { abort(); }
void stateFillHeader(StateHeader* h, size_t size, const uint8_t* body) {
    *h = (StateHeader){.disc = drive, .vblank = frame, .bodySize = size, .bodyHash = stateHash(body, size, 0)};
    strcpy(h->region, REGION);
}
void stateFillAbout(StateAbout* about) {
    int field = gameState.m231A_fieldID & 0x3FFF;
    *about = (StateAbout){.room = field < 0x400 ? field : -1, .party = {-1, -1, -1}};
}
uint8_t* stateThumbnail(void) { return NULL; }
int statePortableMake(const uint8_t* body, size_t size, StatePortable* out, char* why, size_t whySize) {
    (void)body; (void)size; (void)out; (void)why; (void)whySize;
    abort(); /* undo is raw */
}
/* The converter receives a layout from the clean boot, never the debug
 * session. A different build here uses the same two chunks as ours. */
static GameState cleanBoot;
static int conversions;
int engineThis(void) { return ENGINE_ORIGINAL; }
const char* engineTitle(int e) { (void)e; return "Original"; }
const char* engineExecutable(int e) { (void)e; return NULL; }
uint64_t stateDiscIdentity(const char* path) { (void)path; abort(); }
SDL_Window* presentWindow(void) { return NULL; }
int stateAnchorEnabled(void) { return 0; }
void gvkPrepareAnchorReadback(void) { abort(); }
void stateAnchorFromFile(const StateFileImage* file, int exact) { (void)file; EXPECT(!exact && !portDebugMenuActive()); }
void statePortableWriter(const StateHeader* h, char* out, size_t size) { (void)h; snprintf(out, size, "fixture"); }
int statePortableOwnSchema(uint64_t hash) { (void)hash; return 0; }
int statePortableCanLoad(const StateHeader* h, const StateFileImage* file, const char* path, char* why, size_t size) {
    (void)h; (void)file; (void)path; (void)why; (void)size;
    return 1;
}
int statePortableConvertEx(const StateHeader* h, const uint8_t* body, const StateFileImage* file, const char* path,
                           const uint8_t* now, size_t nowSize, int cache, StateConvertResult* out, char* why, size_t size) {
    (void)file; (void)path; (void)cache; (void)why; (void)size;
    XgState s = {.mode = MODE_LOAD, .part = "test"};
    stateChunkBegin(&s.in, now, nowSize);
    GameState gameState;
    XG_STATE_VAR(&s, gameState);
    EXPECT(portDebugMenuActive() && !s.failed && !memcmp(&cleanBoot, &gameState, sizeof gameState));
    conversions++;
    out->size = h->bodySize;
    out->body = malloc(out->size);
    if (!out->body) abort();
    memcpy(out->body, body, out->size);
    return 1;
}
void stateConvertResultFree(StateConvertResult* out) { free(out->body); }
void hwPause(int on) { (void)on; }
void hwPausedFrame(void) {}
uint32_t hwVSyncCount(void) { return frame; }
HwWorld* hwWorldCurrent(void) { return NULL; }
static int gameSpeed = 1;
int pcGameplayBattleClass(void) { return GAMEPLAY_BATTLE_SCRIPTED; }
int pcPhotoDrawing(void) { return 0; }
int hwInWorld(void) { return 0; }
double hwNow(void) { return (double)frame / 60.0; }
double hwAudioTime(double now) { return now; }
void hwSetGameSpeed(int factor) { gameSpeed = factor; }
int hwGameSpeed(void) { return gameSpeed; }
uint32_t spuCdQueued(void) { return 0; }
int slowdownLogVBlank(int64_t* replay) { (void)replay; return 0; }
void spuOutputStatePause(int on) { (void)on; }
void stateHarnessCheck(uint32_t count) { (void)count; }
int stateHarnessReload(void) { return 0; }
int stateAnchorBetween(void) { return 0; }
void stateAnchorDrop(void) {}
void stateAnchorTake(void) { abort(); }
void stateAnchorRewound(uint32_t count) { (void)count; abort(); }
void safeAuditVBlank(void) {}
void rewindReset(void) {}
void rewindSettle(void) {}
void rewindServe(int what) { (void)what; abort(); }
int rewindWanted(uint32_t count) { (void)count; return 0; }
void photoServe(void) { abort(); }
int photoActive(void) { return 0; }
const uint16_t* gvkLateWait(int set) { (void)set; abort(); }
void parCopy(const ParCopyJob* jobs, int count) { (void)jobs; (void)count; abort(); }

void regionalMovieEnd(void) {}
void portClearModuleBss(const char* name) { EXPECT(!strcmp(name, "main")); }
void portResetModule(const char* name) { (void)name; abort(); }
void memorySoftReset(void) {}
void etcSoftReset(void) {}
void apiSoftReset(void) {}
void precisionStateLoaded(void) {}
void etcStateLoaded(void) {}
void pcGameplaySetSpritePrecise(int on) { EXPECT(!on); }
void retailMemForget(void) {}
int pcWideSetMode(int kind) { EXPECT(kind == PC_WIDE_KERNEL); return 0; }

/* Simulate the handoff in gameStackRun: the scheduled entry cannot run
 * until stateServe has returned to the host. */
int gameStackActive(void) { return !parked; }
unsigned char* gameStackBase(void) { return NULL; }
void gameStackRestart(void (*entry)(void)) {
    EXPECT(parked && stateRestartPending() && !nextEntry);
    nextEntry = entry;
}
void softReboot(void) {
    resets++;
    portSoftReset();
}
void gameStackPark(void) {
    int returning = req.kind == REQ_RETURN || req.kind == REQ_LOAD;
    parks++;
    parked = 1;
    stateServe();
    parked = 0;
    if (returning) {
        EXPECT(!stateBusy() && !stateKept() && !nextEntry);
        return;
    }
    EXPECT(!stateBusy() && nextEntry == softReboot);
    void (*entry)(void) = nextEntry;
    nextEntry = NULL;
    if (entry) entry();
}

#define AT(field) CARD_SAVE_AT(offsetof(GameState, field))
int pcLoadSaveState(const unsigned char* block) {
    restores++;
    EXPECT(!memcmp(block, original, sizeof original));
    EXPECT(drive == 1 + original[AT(m1930_fieldVarsBackup[82])]);
    if (reject) return 0;
    memcpy(&gameState.m231A_fieldID, block + AT(m231A_fieldID), sizeof gameState.m231A_fieldID);
    return 1;
}

static void seal(uint8_t* b) {
    unsigned sum = 0;
    for (int i = CARD_SAVE_DATA; i < CARD_BLOCK - 1; i++) sum += b[i];
    b[CARD_BLOCK - 1] = (uint8_t)sum;
}

static uint8_t* fixture(CardGameSave* save, int slot, int disc, u16 field) {
    memset(cards, 0, sizeof cards);
    uint8_t* image = cards[slot].data;
    cards[slot].present = 1;
    cardFormatImage(image);
    const char* name = cardGameRegion() == 'J' ? "BISLPS-01160" : "BASLUS-00664";
    EXPECT(cardCreateFile(image, name, 1, NULL) == 1);
    uint8_t* b = image + CARD_BLOCK;
    memset(b, 0, CARD_BLOCK);
    memcpy(b, "SC", 2);
    b[3] = 1;
    memcpy(b + 4, "No.07", 5); /* title number, distinct from block 1 */
    for (int c = 0; c < CARD_SAVE_MEMBERS; c++) {
        uint8_t* member = b + CARD_SAVE_PARTY + c * sizeof(GameStateCharacter);
        member[offsetof(GameStateCharacter, m62_Level)] = 3;
        member[offsetof(GameStateCharacter, m63_Level2)] = 4;
        member[offsetof(GameStateCharacter, m44_expToNextLevel)] = 5;
        member[offsetof(GameStateCharacter, m48_expToNextLevel2)] = 6;
        b[CARD_SAVE_ABILITIES + c * sizeof(GameStateSize20) + offsetof(GameStateSize20, m17_energyPerTurn)] = 3;
    }
    memcpy(b + AT(m231A_fieldID), &field, sizeof field);
    b[AT(m2320_worldmapMode)] = 2;
    b[AT(m1930_fieldVarsBackup[82])] = disc - 1;
    b[CARD_BLOCK - 2] = 71;
    seal(b);
    EXPECT(cardGameSaves(save, 1, 0) == 1 && save->disc == disc && save->card == slot);
    EXPECT(cardGameSaveBlock(save) == b);
    memcpy(original, b, sizeof original);
    return b;
}

static int readUndo(uint32_t at, int disc, const GameState* before) {
    StateHeader header;
    uint8_t* body;
    char why[256];
    stateWriteFinish(1);
    CHECK(stateFileRead(undo, &header, &body, why, sizeof why));
    EXPECT(header.disc == (uint32_t)disc && header.vblank == at);
    StateChunkIter it;
    StateChunk chunk;
    stateChunkBegin(&it, body, header.bodySize);
    EXPECT(stateChunkNext(&it, &chunk) && stateChunkIs(&chunk, "test.gameState") &&
           chunk.size == sizeof *before && !memcmp(chunk.data, before, sizeof *before));
    free(body);
    return 0;
}

static void enter(int mode, u16 field) {
    int calls = restores;
    EXPECT(loadSavePending() && portStartWaiting() && !stateRestartPending() && !stateKept());
    EXPECT(portBootMode() == mode && !portSceneReplayActive());
    portStartState();
    EXPECT(portBootMode() == mode && !portSceneReplayActive());
    EXPECT(gameState.m231A_fieldID == field && restores == calls + 1);
    EXPECT(!loadSavePending() && !portStartWaiting() && !loadSaveStartState());
    portStartPrepare();
    EXPECT(portBootMode() == -1 && !loadSaveStartState() && restores == calls + 1);
}

static int boots(void) {
    for (int disc = 1; disc <= 2; disc++) {
        for (int swap = 0; swap <= 1; swap++) {
            int mode = disc == 1 + swap ? 3 : 1;
            u16 field = mode == 1 ? 0xC012 : 0x8400;
            CardGameSave save;
            uint8_t* b = fixture(&save, disc - 1, disc, field);
            save.disc = 3 - disc; /* stale list */
            drive = swap ? 3 - disc : disc;
            other = swap ? disc : 0;
            swaps = reloads = probes = 0;
            const char* why = "old reason";
            CHECK(loadSaveCan(&save, &why) && !why && probes == swap);
            CHECK(loadSaveRequest(&save) && probes == 2 * swap);
            EXPECT(loadSavePending() && portStartWaiting() && stateRestartPending());
            EXPECT(!loadSaveRequest(&save) && !portRequestDebugMenu());
            memset(b, 0xCC, CARD_BLOCK);
            cards[save.card].present = 0;
            int mounted = drive, previous = resets;
            gameState.m231A_fieldID = 100 + frame;
            GameState before = gameState;
            frame++;
            stateVBlankPoint();
            EXPECT(resets == previous + 1 && drive == disc && swaps == swap && reloads == 1);
            EXPECT(!loadSaveCan(&save, &why) && !strcmp(why, "Another start is already waiting."));
            enter(mode, field);
            CHECK(!readUndo(frame, mounted, &before));
        }
    }
    return 0;
}

/* A request during the current kernel's boot cannot be used by that boot.
 * Its own reset must still capture this game and prepare the right disc. */
static int duringBoot(void) {
    CardGameSave save;
    fixture(&save, 1, 2, 0x400);
    drive = 1;
    other = 2;
    swaps = reloads = 0;
    int calls = restores, previous = resets, count = parks;
    CHECK(!testSetEnv("XG_BOOT_MODE", "4"));
    portStartPrepare();
    musicStatusFlag = 0;
    CHECK(loadSaveRequest(&save));
    stateVBlankPoint();
    EXPECT(stateRestartPending() && parks == count);
    EXPECT(loadSaveBootMode() == -1 && portBootMode() == 4);
    portStartState();
    EXPECT(!loadSaveStartState() && loadSavePending());
    EXPECT(loadSaveBootMode() == -1 && portBootMode() == 4);
    EXPECT(restores == calls && !swaps && !reloads && drive == 1);
    CHECK(!testSetEnv("XG_BOOT_MODE", ""));
    GameState before = gameState;
    musicStatusFlag = 1;
    frame++;
    stateVBlankPoint();
    EXPECT(parks == count + 1 && resets == previous + 1 && !stateRestartPending());
    EXPECT(drive == 2 && swaps == 1 && reloads == 1);
    enter(3, 0x400);
    CHECK(!readUndo(frame, 1, &before));
    return 0;
}

static const PortStartRequest scene = {.field = 10, .disc = 1, .party = {0, 255, 255}};

static int fromEnv(const char* spec) {
    EXPECT(!testSetEnv("XG_LOAD_SAVE", spec));
    opens = lists = reads = 0;
    return loadSaveEnv();
}

static int switchStarts(void) {
    CardGameSave save;
    uint8_t* b = fixture(&save, 0, 1, 43);
    CHECK(save.number == 7);
    drive = 1;
    other = 2;
    CHECK(!fromEnv("")); /* envText treats empty as unset */
    stateVBlankPoint();
    EXPECT(!opens && !lists && !reads && !portStartWaiting());

    const char* bad[] = {
        ".", "1", "1.", ".7", ":1.7", "5:", "5:.7", "5:1.", "5::1.7", "0.7", "3.7", "1.0",
        "-1.7", "+2.7", "1.-7", "1.+7", "-5:1.7", "+5:1.7", " 1.7", "1. 7", "5: 1.7", "1.7 ",
        "1.7\n", "1.7x", "1.7.2", "5:1.7:2", "4294967296:1.7", "4294967297.7", "1.2147483648",
        "1.4294967303", "18446744073709551616:1.7", "1.b", "1.b0", "1.b16", "5:2.b-1", "2.b1x"
    };
    frame = UINT32_MAX;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        EXPECTF(!fromEnv(bad[i]), "accepted '%s'", bad[i]);
        stateVBlankPoint();
        EXPECTF(!opens && !lists && !reads && !portStartWaiting() && !stateBusy(), "read for '%s'", bad[i]);
    }
    CHECK(!fromEnv("1.1") && opens == 1 && lists == 1 && !reads); /* not the block number */
    CHECK(!fromEnv("1.b7") && opens == 1 && lists == 1 && !reads); /* not the title number */
    CHECK(!fromEnv("2.7") && lists == 1 && !reads);
    CHECK(!fromEnv("4294967295:1.2147483647")); /* both upper bounds are valid */
    frame = UINT32_MAX - 1;
    stateVBlankPoint();
    EXPECT(!opens && !lists && !reads);
    frame++;
    stateVBlankPoint();
    stateVBlankPoint();
    EXPECT(opens == 1 && lists == 1 && !reads);
    CHECK(!portStartWaiting() && !stateBusy());
    CHECK(portRequestStart(&scene));
    EXPECT(!fromEnv("1.7") && !opens && !lists && !reads);
    portStartPrepare();
    portStartState();
    EXPECT(portSceneReplayActive() && gameState.m231A_fieldID == scene.field);
    portStartPrepare();
    ps1 = 1;
    EXPECT(!fromEnv("1.7") && !opens && !lists && !reads && !loadSavePending());
    ps1 = 0;
    online = 1;
    EXPECT(!fromEnv("1.7") && !opens && !lists && !reads);
    online = 0;
    b[AT(m1930_fieldVarsBackup[82])] = 2; /* good checksum, invalid record */
    seal(b);
    EXPECT(!fromEnv("1.7") && reads == 1 && !portStartWaiting());
    b[AT(m1930_fieldVarsBackup[82])] = 0;
    seal(b);
    drive = 2;
    other = 0;
    EXPECT(!fromEnv("1.7") && reads == 1 && !portStartWaiting());
    other = 1;

    /* The host before gameStackRun. Neither a restart nor an undo is needed. */
    swaps = reloads = 0;
    parked = 1;
    CHECK(fromEnv("1.07") && opens == 1 && lists == 1 && reads == 1);
    EXPECT(loadSavePending() && !stateBusy() && !loadSaveStartState());
    memset(b, 0, CARD_BLOCK);
    portStartPrepare();
    EXPECT(drive == 1 && swaps == 1 && reloads == 1);
    parked = 0;
    enter(1, 43);
    stateVBlankPoint();
    stateWriteFinish(1);
    EXPECT(!parks && !resets && !captures && !SDL_GetPathInfo(undo, NULL));

    /* A Japanese title can show the play time without a save number. */
    b = fixture(&save, 0, 1, 43);
    memcpy(b + 4, "00:10", 5);
    memcpy(original, b, sizeof original);
    CHECK(!fromEnv("1.1") && !reads);
    CHECK(fromEnv("1.b1") && reads == 1 && loadSavePending());
    portStartPrepare();
    enter(1, 43);

    /* The refusal applies at the specified VBlank, even zero, and is final. */
    fixture(&save, 1, 2, 0x400);
    CHECK(!fromEnv("0:2.7") && !opens && !lists && !reads);
    frame = 0;
    connecting = 1;
    stateVBlankPoint();
    connecting = 0;
    frame++;
    stateVBlankPoint();
    EXPECT(opens == 1 && lists == 1 && !reads && !stateBusy() && !portStartWaiting() && !parks);

    CHECK(!fromEnv("25:2.b1") && !opens && !lists && !reads);
    frame = 24;
    stateVBlankPoint();
    EXPECT(!opens && !lists && !reads && !stateBusy() && !portStartWaiting());
    /* Change the save before the request and again while the park waits. */
    b = fixture(&save, 1, 2, 0x8401);
    GameState before = gameState;
    cardInUse = 1;
    frame = 25;
    stateVBlankPoint();
    CHECK(opens == 1 && lists == 1 && reads == 1 && stateRestartPending() && loadSavePending());
    memset(b, 0, CARD_BLOCK);
    cardInUse = 0;
    frame++;
    stateVBlankPoint();
    EXPECT(parks == 1 && resets == 1 && captures == 1 && drive == 2);
    enter(3, 0x8401);
    CHECK(!readUndo(26, 1, &before));
    frame = 0;
    stateVBlankPoint();
    frame = 25;
    stateVBlankPoint();
    EXPECT(opens == 1 && lists == 1 && reads == 1 && resets == 1 && !stateBusy() && !portStartWaiting());
    return 0;
}

static void refused(const CardGameSave* save, const char* expected) {
    const char* why = NULL;
    int kind = req.kind;
    EXPECT(!loadSaveCan(save, &why));
    EXPECT(why && !strchr(why, '\n') && !strcmp(why, expected));
    EXPECT(!loadSaveRequest(save) && req.kind == kind && !loadSavePending());
}

static int refusals(void) {
    CardGameSave save;
    uint8_t* b = fixture(&save, 0, 1, 10);
    drive = 1;
    const char* waiting = "Another start is already waiting.";
    CHECK(loadSaveCan(&save, NULL));
    online = 1;
    refused(&save, "Not in an online session's window.");
    online = 0;
    connecting = 1;
    refused(&save, "Not in an online session's window.");
    connecting = 0;
    CHECK(!testSetEnv("XG_SLOWDOWN", "1"));
    refused(&save, "Not during the slowdown replay or with XG_OVERLAY_CD");
    CHECK(!testSetEnv("XG_SLOWDOWN", ""));
    overlay = 1;
    refused(&save, "Not during the slowdown replay or with XG_OVERLAY_CD");
    overlay = 0;
    parked = 1;
    refused(&save, "Needs the game on its own stack (not in this build)");
    parked = 0;
    CHECK(portRequestStart(&scene));
    refused(&save, waiting);
    portStartPrepare();
    refused(&save, waiting);
    portStartState();
    CHECK(loadSaveCan(&save, NULL) && portSceneReplayActive());
    portStartPrepare();
    CHECK(portRequestDebugMenu());
    refused(&save, waiting);
    EXPECT(!portRequestStart(&scene));
    portStartPrepare();
    EXPECT(portTakeDebugMenu());
    portStartPrepare();
    ps1 = 1;
    refused(&save, waiting);
    EXPECT(!portRequestStart(&scene) && !portRequestDebugMenu());
    ps1 = 0;
    save.region = cardGameRegion() == 'J' ? 'U' : 'J';
    refused(&save, "This save is of the other region's game.");
    save.region = cardGameRegion();
    refused(NULL, "This save is damaged.");
    cards[0].present = 0;
    refused(&save, "This save is damaged.");
    cards[0].present = 1;
    b[CARD_BLOCK - 1] ^= 1;
    refused(&save, "This save is damaged.");
    b[AT(m1930_fieldVarsBackup[82])] = 2;
    seal(b);
    refused(&save, "This save is damaged.");
    for (int disc = 1; disc <= 2; disc++) {
        fixture(&save, 0, disc, 10);
        drive = 3 - disc;
        other = 0;
        const char* missing = disc == 1 ? "Disc 1 is not set up." : "Disc 2 is not set up.";
        refused(&save, missing);
        other = drive; /* duplicate */
        refused(&save, missing);
        other = disc;
        wrongRegion = 1;
        refused(&save, missing);
        wrongRegion = 0;
        EXPECT(loadSaveCan(&save, NULL));
    }
    CHECK(loadSaveRequest(&save));
    EXPECT(!portRequestStart(&scene) && !portRequestDebugMenu());
    /* A connection begun while waiting for the park drops both parts. */
    connecting = 1;
    stateVBlankPoint();
    connecting = 0;
    EXPECT(!stateBusy() && !portStartWaiting());
    return 0;
}

static int cancelAndFallback(void) {
    CardGameSave save;
    fixture(&save, 1, 2, 0x400);
    drive = 2;
    CHECK(loadSaveRequest(&save));
    stateVBlankPoint();
    XgState out = {.mode = MODE_SAVE, .part = "options"};
    optionsStateIo(&out);
    CHECK(!out.failed && loadSavePending());
    for (int mode = MODE_VERIFY; mode <= MODE_LOAD; mode++) {
        XgState in = {.mode = mode, .part = "options"};
        stateChunkBegin(&in.in, out.out, out.size);
        optionsStateIo(&in);
        EXPECT(!in.failed && xgStateAtEnd(&in));
        EXPECT(loadSavePending() == (mode == MODE_VERIFY));
    }
    free(out.out);
    EXPECT(!portStartWaiting() && portBootMode() == -1 && !loadSaveStartState());
    for (int lost = 0; lost < 2; lost++) {
        drive = lost ? 1 : 2;
        other = 3 - drive;
        CHECK(loadSaveRequest(&save));
        if (lost) other = 0;
        stateVBlankPoint();
        EXPECT(portBootMode() == (lost ? 1 : 3));
        int calls = restores;
        reject = !lost;
        notices = 0;
        gameState.m231A_fieldID = 12;
        gameState.m1924_gold = 26;
        portStartState();
        EXPECT(portBootMode() == 1 && gameState.m231A_fieldID == 490 && gameState.m1924_gold == 26);
        EXPECT(notices == 1 && !strcmp(notice, "Could not load this save"));
        EXPECT(restores == calls + !lost && !loadSaveStartState() && !portSceneReplayActive());
        reject = 0;
        portStartPrepare();
        EXPECT(portBootMode() == -1);
    }
    stateWriteFinish(1);
    return 0;
}

static int debugSlotLoad(void);
static int undoAndReset(void) {
    CardGameSave save;
    fixture(&save, 1, 2, 43);
    drive = 1;
    other = 2;
    frame = 60;
    gameState.m231A_fieldID = 25;
    GameState before = gameState;
    CHECK(loadSaveRequest(&save));
    stateVBlankPoint();
    enter(1, 43);
    CHECK(!readUndo(60, 1, &before));

    /* Both waits leave the player's own reset free to reach the title.
     * Once the wait ends, there must be no second reset or undo write. */
    drive = 1;
    other = 2;
    swaps = reloads = 0;
    for (int busy = 0; busy < 2; busy++) {
        int count = parks, previous = resets, copied = captures;
        cardInUse = busy;
        moduleOnHeap = !busy;
        CHECK(loadSaveRequest(&save));
        frame++;
        stateVBlankPoint();
        EXPECT(parks == count && stateRestartPending() && loadSavePending());
        portNotePlayerSoftReset();
        softReboot();
        EXPECT(!stateBusy() && !portStartWaiting() && !loadSaveStartState());
        EXPECT(portBypassBootSplash() && portBootMode() == -1 && drive == 1 && !swaps && !reloads);
        cardInUse = moduleOnHeap = 0;
        frame++;
        stateVBlankPoint();
        EXPECT(parks == count && resets == previous + 1 && captures == copied);
        CHECK(!readUndo(60, 1, &before));
    }

    int copied = captures;
    for (int keep = 0; keep <= 1; keep++) {
        stateRequestRestart(keep, softReboot);
        refused(&save, "Please wait for the current save, load or mode change.");
        stateDropCardRestart();
        CHECK(stateRestartPending());
        stateVBlankPoint();
        EXPECT(!stateBusy() && stateKept() == keep && captures == copied + keep);
        if (keep) {
            refused(&save, "Return to your game before starting another extra mode.");
            stateKeptDrop();
        }
        CHECK(!readUndo(60, 1, &before));
    }
    noMemory = 1;
    CHECK(loadSaveRequest(&save));
    stateVBlankPoint();
    enter(1, 43);
    noMemory = 0;
    CHECK(!readUndo(60, 1, &before));

    /* Leaving a Debug menu run must not make it playable via Undo. */
    size_t oldSize, newSize;
    void* old = SDL_LoadFile(undo, &oldSize);
    CHECK(old && oldSize);
    CHECK(portRequestDebugMenu());
    portStartPrepare();
    CHECK(portTakeDebugMenu() && portDebugMenuActive() && !stateAvailable(NULL));
    copied = captures;
    int previous = resets;
    CHECK(loadSaveRequest(&save) && portDebugMenuActive());
    frame++;
    stateVBlankPoint();
    EXPECT(resets == previous + 1 && !portDebugMenuActive() && captures == copied);
    enter(1, 43);
    stateWriteFinish(1);
    void* now = SDL_LoadFile(undo, &newSize);
    EXPECT(now && newSize == oldSize && !memcmp(now, old, oldSize));
    SDL_free(now);
    SDL_free(old);

    CHECK(!debugSlotLoad());

    /* A directory at the destination makes the final rename fail. */
    CHECK(SDL_RemovePath(undo) && SDL_CreateDirectory(undo));
    notices = 0;
    CHECK(loadSaveRequest(&save));
    stateVBlankPoint();
    enter(1, 43);
    stateWriteFinish(1);
    SDL_PathInfo info;
    EXPECT(!notices && SDL_GetPathInfo(undo, &info) && info.type == SDL_PATHTYPE_DIRECTORY);
    CHECK(SDL_RemovePath(undo));
    return 0;
}

/* Drive the same requests as F8, including failure, dispatch to the
 * parked game, file verification, Undo and the Debug menu exit. */
static int debugSlotLoad(void) {
    char path[1100], why[256];
    CHECK(stateSlotPath(3, path, sizeof path));
    size_t oldSize;
    void* old = SDL_LoadFile(undo, &oldSize);
    CHECK(old && oldSize);
    SDL_RemovePath(path);
    memset(&gameState, 0x17, sizeof gameState);
    cleanBoot = gameState;
    parked = 1;
    stateRememberBoot();
    parked = 0;
    CHECK(stateBootAvailable());

    for (int i = 0; i < 3; i++) {
        int converted = i == 1;
        memset(&gameState, 0x31 + i, sizeof gameState);
        GameState expected = gameState;
        XgState s = {.mode = MODE_SAVE, .part = "test"};
        parkedGameIo(&s);
        CHECK(!s.failed);
        StateHeader h;
        stateFillHeader(&h, s.size, s.out);
        memcpy(h.buildId, stateBuildId(), sizeof h.buildId);
        h.buildId[0] ^= converted;
        CHECK(portRequestDebugMenu());
        portStartPrepare();
        CHECK(portTakeDebugMenu() && portDebugMenuActive());
        memset(&gameState, 0xDD, sizeof gameState);
        const int copied = captures, count = parks;
        stateRequestLoad(3);
        CHECK(stateBusy() && portDebugMenuActive());
        stateVBlankPoint();
        EXPECT(parks == count + 1 && portDebugMenuActive() && captures == copied && fromSlot == i);
        CHECK(stateFileWrite(path, &h, NULL, s.out, why, sizeof why));
        free(s.out);
        if (converted) {
            /* A clean template is required. Never substitute the Debug menu. */
            size_t size = bootPackedSize;
            bootPackedSize = 0;
            stateRequestLoad(3);
            stateVBlankPoint();
            EXPECT(portDebugMenuActive() && captures == copied && !conversions && fromSlot == 1);
            bootPackedSize = size;
        }
        stateRequestLoad(3);
        CHECK(stateBusy() && portDebugMenuActive());
        if (i == 2) {
            /* The card keeps the request waiting past the end of Debug. */
            cardInUse = 1;
            stateVBlankPoint();
            EXPECT(stateBusy() && portDebugMenuActive() && captures == copied);
            portDebugMenuClear();
            cardInUse = 0;
        }
        stateVBlankPoint();
        stateWriteFinish(1);
        EXPECT(!portDebugMenuActive() && !stateBusy() && captures == copied);
        EXPECT(fromSlot == i + 1 && convertedSlot == converted && conversions == (i >= 1));
        EXPECT(!memcmp(&gameState, &expected, sizeof gameState));
        size_t size;
        void* after = SDL_LoadFile(undo, &size);
        EXPECT(after && size == oldSize && !memcmp(after, old, size));
        SDL_free(after);
        CHECK(SDL_RemovePath(path));
    }
    SDL_free(old);
    return 0;
}

static int battleFrame(void) {
    battleSpeedBattleFrame(0, 0);
    battleSpeedVBlank();
    return hwGameSpeed();
}

static int keptBattleSpeed(void) {
    battleSpeedSetChosen(4);
    notices = 0;
    battleSpeedBattleStart();
    CHECK(battleFrame() == 1 && notices == 1);
    CHECK(battleSpeedStep() && battleFrame() == 2 && notices == 2);

    /* Change equipment keeps the game across a reset. Even an extra mode
     * running its own battle at 4x must leave this battle's 2x alone. */
    stateRequestRestart(1, softReboot);
    stateVBlankPoint();
    CHECK(stateKept() && !battleSpeedInBattle());
    CHECK(battleFrame() == 1 && notices == 3);
    CHECK(battleSpeedStep() && battleSpeedStep() && battleFrame() == 4);
    int before = notices;
    stateRequestReturn();
    stateVBlankPoint();
    CHECK(!stateKept() && battleSpeedInBattle());
    CHECK(battleFrame() == 2 && notices == before && battleSpeedChosen() == 4);

    /* Drop this game at 4x. Keep the next before its first frame, when
     * the notice is still due, and show it in the extra mode too. */
    CHECK(battleSpeedStep() && battleFrame() == 4);
    stateRequestRestart(1, softReboot);
    stateVBlankPoint();
    CHECK(stateKept());
    stateKeptDrop();
    CHECK(!kept.battleSpeed.speed && !kept.battleSpeed.noted);
    stateRequestReturn();
    CHECK(!stateKept() && !stateBusy());
    stateRequestRestart(1, softReboot);
    stateVBlankPoint();
    CHECK(stateKept() && battleFrame() == 1);
    before = notices;
    stateRequestReturn();
    stateVBlankPoint();
    CHECK(!stateKept() && battleFrame() == 1 && notices == before + 1);
    return 0;
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    int noFolder = !strcmp(argv[1], "none");
    CHECK(!testSetEnv("XG_SETTINGS", "none") && !testSetEnv("XG_STATE_KEY", "none"));
    CHECK(!testSetEnv("XG_STATE_DIR", noFolder ? "" : argv[1]));
    CHECK(!testSetEnv("XG_BOOT_MODE", "") && !testSetEnv("XG_FIELD", "") && !testSetEnv("XG_SLOWDOWN", ""));
    CHECK(stateSlotPath(STATE_UNDO, undo, sizeof undo) == !noFolder);
    if (noFolder) {
        CardGameSave save;
        fixture(&save, 0, 1, 32);
        drive = 1;
        CHECK(loadSaveRequest(&save));
        stateVBlankPoint();
        enter(1, 32);
        EXPECT(!captures && resets == 1);
    } else {
        CHECK(!switchStarts());
        CHECK(!boots());
        CHECK(!duringBoot());
        CHECK(!refusals());
        CHECK(!cancelAndFallback());
        CHECK(!undoAndReset());
        CHECK(!keptBattleSpeed());
    }
    printf("loadsavetest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
