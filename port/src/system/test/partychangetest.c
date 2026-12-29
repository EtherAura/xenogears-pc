/* On-foot Party Change with a synthetic field and the production menu gates. */
#include <stdio.h>
#include <string.h>
#include "field/field.h"
#include "main/game_state.h"
#include "game/field/partychange.h"
#include "pc_arena.h"
#include "pc_minigame.h"
#include "system/gameplay.h"
#include "system/selectchord.h"
#include "test/env.h"

int checks, failures;
#include "test/check.h"

static int online;
int netplayActive(void) { return online; }

#ifndef _WIN32
#include "main/filesystem.h"
#include "main/memory.h"
#include "main/menu.h"
#include "pc_game.h"
#include "pc_gameplay.h"
#include "pc_retail_heap.h"
#include "pc_speedup.h"
#include "pc_state.h"
#include "system/pad.h"
#include "system/savestate.h"

enum { EMPTY = 0xFF, L2 = 1, R2 = 2, CROSS = 0x40, SELECT = 0x100, L3 = 0x200, UP = 0x1000 };
enum { ACTIVE = (1 << 10) | (1 << 3) | (1 << 6), RESERVE = (1 << 0) | (1 << 2) };
GameState gameState = {
    .m1D30_partyMemberBitField = ACTIVE | RESERVE,
    .m1D32_partyFrameMask = 0xFFFF,
    .m1D34_currentParty = { 10, 3, 6 },
};
s32 currentParty[3] = { 10, 3, 6 };
enum { ACTORS = 6 };
static const u8 characters[ACTORS] = { EMPTY, 10, 3, 6, 0, 2 };
typedef struct {
    sFieldEntity actors[ACTORS];
    sFieldScriptEntity scripts[ACTORS];
    SpriteActorCore sprites[ACTORS];
    SpriteActorExtra extra[ACTORS];
    void* bundles[ACTORS];
} PartyRoom;
static PartyRoom room, savedRoom;
sFieldEntity* D_800AFB10 = room.actors;
s32 g_totalActors = 2, g_playerControlledActor = 1;
FieldBss_800B2184 op9DVar1;
u8 g_menuDisabled, renderCharsDisabled, fieldTransitionCompleted = 1;
s32 g_menuIdToOpen = EMPTY, g_menuOpenCount, playerCanRun = 1;
s16 fieldRandomBattleVar, windowOpenBF;
s32 bootModeReady = -1, fieldExecuteVar3 = -1, fieldChangePrevented = -1;
s32 fieldTransitionInProgress, iRam800adb70, fieldMapNumber;
s32 playMusicAuthorized = -1, musicVar2, battlingModeReady = -1;
s32 fieldBattleRequested, bBattleSequenceInitialized, fieldBattleMusicPending, battleStartSaveWritePending;
s32 characterOrGearsLoadingInProgress;
s32 g_playTimeInVsync;
u16 padButtonForScripts;
u16 inputAllowedMask = 0xFFFF, inputAllowedMask2 = 0xFFFF;
s32 g_updateAllEntitiesSub2Var0;
extern u8 dpadButtonMapping[8];

/* Exercise padStateIo's load path. The fixture has no pad or motor buffers. */
struct XgState { int loading; };
int xgStateLoading(const XgState* s) { return s->loading; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {}
void hwSafePoint(void) {}
uint32_t hwVSyncCount(void) { return g_playTimeInVsync; }

/* isFieldTransitionPermittedByLoading comes from f_80078B5C.c. */
s32 loadCompleted, fieldMusicLoadPending, load2dAnimVar, isBackBufferRamCopyEnabled, asyncLoadingVar1 = EMPTY;
static int busy, polls;
s32 isCDBusy(void) { polls++; return busy; }

static int arena, versus, match, gauntlet, mini = -1, arenaPending, versusPending;
int pcArenaMatchOn(void) { return match; }
int pcArenaSession(void) { return arena; }
int pcVersusSession(void) { return versus; }
int pcGauntletState(void) { return gauntlet; }
int pcMinigameMatch(int* terms) { return mini; }
int pcArenaPending(void) { return arenaPending; }
int pcVersusPending(int* table, int* config) { return versusPending; }

/* openFieldMenu runs its own fade and reload loops. Stub the display, heap
 * and drive, carrying each file number through to its destination buffer. */
void openFieldMenu(void);
int partyMenuStateStart(const char* scratch);
void partyMenuStateEnd(void);
void partyMenuWriter(int convert, int legacy);
int loadPartyMenuState(void);
GameState* pKernelGameState = &gameState;
FieldBss_800AF880 fieldSceneState;
sFieldRenderContext fieldRenderContext[2], *pCurrentFieldRenderingContext = fieldRenderContext;
TILE fieldMenuFadeTiles[2];
DR_MODE fieldMenuFadeDrawModes[2];
RECT fieldMenuMoveRect;
OTag* gearShopOrderingTables[2];
s16 menuVramSaveSources[12], menuVramSaveDestinations[12], partyGearSwitchFlags[3];
u8 useDebugMenuList, menuToEnter, menuReturnState0, kernelAndFieldStatesSynced, gearSwitchDisabled;
s32 gearSwitchingEnabled, g_frameOddOrEven, gDepthDivider, sceneSCRZ, fieldGraphicsUploaded, OPX_86Param, D_800ADB50;
s32 NumMechas, mechaOverlayLoadingMode;
uptr fieldHeapTopMarker;
void* mechaOverlayBuffer;
void* menuSharedResources;
u16 g_padButtonForField;

static int expectDiscard;
void partyMenuDiscardQueuedFieldStart(void) { EXPECT(expectDiscard); expectDiscard = 0; }
void pcBootResume(void) {}
void portTodo(const char* func, const char* why) { EXPECTF(0, "%s: %s", func, why); }
void pcTransitionMenu(int on) {}
void pcFieldWideMenu(s32 open) {}
int pcWideSetMode(int kind) { return 0; }
void pcPrimLinked(void) {}
void SetSemiTrans(void* p, s32 abe) {}
void SetDrawMode(DR_MODE* p, s32 dfe, s32 dtd, s32 tpage, RECT* tw) {}
u16 GetTPage(s32 tp, s32 abr, s32 x, s32 y) { return 0; }
void partyMenuClearOT(void) {}
void partyMenuCopyScreen(void) {}
s32 MoveImage(RECT* rect, s32 x, s32 y) { return 0; }
s32 StoreImage(RECT* rect, u32* p) { return 0; }
void LoadImage(RECT* rect, void* data) {}
s32 DrawSync(s32 mode) { return 0; }
void DrawOTag(OTag* p) {}
DISPENV* PutDispEnv(DISPENV* env) { return env; }
DRAWENV* PutDrawEnv(DRAWENV* env) { return env; }
void flushFrame(void) {}
void deinitDebugFont(void) {}
void partyMenuInitFont(void) {}
void loadFieldGraphics(void) {}
void freeFieldGraphics(void) {}
void EnterCriticalSection(void) {}
void ExitCriticalSection(void) {}
void FlushCache(void) {}
void partyMenuSetVar(s32 index, s32 value) { EXPECT(0); }
s32 portOverlayCd(void) { return 0; }
void* portOverlayScratch(s32 slot, s32 size) { return NULL; }
void portResetModule(const char* name) {}
void* portSaveModule(const char* name) { return NULL; }
void portRestoreModule(const char* name, void* copy) {}
void resetMemoryAllocStats(s32 a, sptr b) {}
s32 pcHeapRequest(s32 size, s32 retail) { return size; }
s32 pcHeapRequestBytes(s32 size) { return size; }
s32 pcHeapReservation(const void* top, u32 destination) { return 4; }
typedef struct {
    int freed, allocated, entered, reads, decompressed, updates, processed, scripts, restores, sprites;
    int heapAllocations, heapFrees;
    u32 loops;
} PartyCalls;
static PartyCalls calls;
static int allowFailure, failFile, failAllocation;
s32 setHeapAllowFailure(s32 on) {
    int previous = allowFailure;
    allowFailure = on;
    return previous;
}
s32 partyHeapTokens[32]; /* the schema's heapArena includes the menu buffer */
void* allocateHeap(s32 size, s32 flags) {
    static unsigned next;
    calls.heapAllocations++;
    if (allowFailure && failAllocation && --failAllocation == 0) return NULL;
    return &partyHeapTokens[next++ % 32];
}
static s16 rotation[6];
static Vec2s16 zone[4];
static u8 animation[4];
static int released[3];
s32 freeHeap(void* ptr) {
    calls.heapFrees++;
    if (ptr == rotation) released[0]++;
    if (ptr == zone) released[1]++;
    if (ptr == animation) released[2]++;
    return 0;
}
s32 setCurrentDirectory(s32 dir, s32 offset) { return 0; }
s32 getFileSizeAligned(s32 file) { return 4; }
s32 getPartyMemberGearNum(s32 id) { return gameState.m26C_party[id].mA0_gearNum; }
s32 waitReadCompletion(s32 mode) { return 0; }
s32 batchStartLoadingFiles(LoadingBatchCommand* batch, s32 a, s32 b) { return 0; }

s32 fieldRequestedGears, typeOfPlayableCharacterLoaded, asyncPartyCharacterLoadingTable[3];
static const s32 oldFiles[3] = { 7, EMPTY, 4 };
static s32 loaded[3];
void* partyCharacterBuffers[3] = { &loaded[0], &loaded[1], &loaded[2] };

void freePartyCharacterBuffers(void) { calls.freed++; }
void allocatePartyCharacterBuffers(void) {
    calls.allocated++;
    memset(loaded, 0, sizeof loaded);
}
s32 readFile(s32 file, void* dest, s32 a, s32 b) {
    calls.reads++;
    if (file == failFile) return -3;
    *(s32*)dest = file;
    return 0;
}
void decompress(void* src, void* dest) {
    calls.decompressed++;
    *(s32*)dest = *(s32*)src;
}
void updatePartyFileSet(void) {
    calls.updates++;
    for (int i = 0; i < 3; i++) EXPECT(asyncPartyCharacterLoadingTable[i] == EMPTY);
    EXPECT(fieldRequestedGears == 0 && typeOfPlayableCharacterLoaded == 0);
}
void processLoadedPartyFiles(void) { calls.processed++; }
void partyMenuReturnScript(void) { calls.scripts++; }
static u32 loopMask;
u32 pcFieldSfxLoopingMask(void) { return loopMask; }
void pcFieldSfxRestore(u32 mask) {
    calls.restores++;
    calls.loops = mask;
}

static const u8 changedParty[3] = { 0, 2, 3 };
static const u8 openingParty[3] = { 10, 3, 6 };
static const u8* selection;
static int saveInMenu, changeParty, expectRefusal, scriptedState;
static void checkChoice(const u8* party, int allowed);

void enterMenu(void) {
    int resumed = pcResumeMenu();
    calls.entered++;
    EXPECT(menuToEnter == (g_menuIdToOpen & 0x7F));
    if (resumed) {
        EXPECT(resumed == PC_SAFE_SUB_PARTY);
        pcResumeDone();
    }
    if (saveInMenu) {
        EXPECT(pcMenuSafeId(PC_SAFE_SUB_PARTY) == (PC_SAFE_FIELD | PC_SAFE_SUB_PARTY));
        pcSafePoint(pcMenuSafeId(PC_SAFE_SUB_PARTY));
    }
    if (scriptedState) {
        EXPECT(!pcFieldPartyChangeIsFreePlay());
        checkChoice((u8[]){ 10, 2, 6 }, 1); /* script choices bypass the field's restrictions */
    } else if (saveInMenu || resumed) {
        EXPECT(pcFieldPartyChangeIsFreePlay());
        /* Trade 10 for 0, then 3 for 2. Even if the kernel already
         * reflects the first choice, the field still has the opening party. */
        checkChoice((u8[]){ 0, 3, 6 }, 1);
        gameState.m1D34_currentParty[0] = 0;
        checkChoice((u8[]){ 0, 2, 6 }, 1);
        /* Only a full undo can bring back 10, whose entry has no binding. */
        checkChoice((u8[]){ 10, 2, 6 }, 0);
        checkChoice(openingParty, 1);
        gameState.m1D34_currentParty[0] = openingParty[0];
    }
    if (changeParty) {
        checkChoice(selection, !expectRefusal);
        /* Pass even a refused choice through to exercise the last guard. */
        memcpy(gameState.m1D34_currentParty, selection, sizeof changedParty);
    }
}

/* Change just one condition of the same playable field each time. */
#define DENY(field, value) do {                                      \
    int saved = (field);                                             \
    (field) = (value);                                               \
    EXPECTF(!pcFieldPartyChangeAvailable(), "allowed with %s",       \
            #field " = " #value);                                   \
    (field) = saved;                                                 \
} while (0)

static void prepareMenu(void);

static int eligibility(void) {
    prepareMenu();
    CHECK(!pcFieldPartyChangeAvailable());
    CHECK(polls == 0);
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "on");
    CHECK(pcFieldPartyChangeAvailable());
    CHECK(polls == 1);
    DENY(online, 1);
    CHECK(polls == 1);
    DENY(g_menuDisabled, 1);
    DENY(g_menuIdToOpen, 0x80);
    DENY(g_menuIdToOpen, 1);
    DENY(g_menuOpenCount, 1);
    DENY(playerCanRun, 0);
    DENY(fieldRandomBattleVar, -1);
    DENY(renderCharsDisabled, 1);
    DENY(room.scripts[1].m0_fieldScriptFlags, 0x800);
    DENY(room.scripts[1].m0_fieldScriptFlags, 0x1000);
    DENY(op9DVar1.m48_noUpdatesToPartyMembers, 1);
    DENY(op9DVar1.m4B_partyFollowDisabled, 1);
    DENY(op9DVar1.m1CA_playerIsntPartyLeader, 1);
    DENY(g_playerControlledActor, -1);
    DENY(g_playerControlledActor, ACTORS);
    DENY(g_playerControlledActor, 2);
    room.actors[0].m4C_scriptEntity = NULL;
    DENY(g_playerControlledActor, 0); /* no script entity */
    room.actors[0].m4C_scriptEntity = &room.scripts[0];
    D_800AFB10 = NULL;
    CHECK(!pcFieldPartyChangeAvailable());
    D_800AFB10 = room.actors;
    DENY(bootModeReady, 0);
    DENY(fieldExecuteVar3, 0);
    DENY(fieldChangePrevented, 0);
    DENY(fieldTransitionCompleted, 0);
    DENY(fieldTransitionInProgress, 1);
    DENY(iRam800adb70, 1);
    DENY(playMusicAuthorized, 0);
    DENY(musicVar2, 1);
    DENY(fieldBattleRequested, 1);
    DENY(bBattleSequenceInitialized, 1);
    DENY(fieldBattleMusicPending, 1);
    DENY(battleStartSaveWritePending, 1);
    DENY(battlingModeReady, 0);
    DENY(characterOrGearsLoadingInProgress, 1);
    DENY(loadCompleted, 1);
    DENY(busy, 1);
    DENY(fieldMusicLoadPending, -1);
    DENY(load2dAnimVar, 1);
    DENY(isBackBufferRamCopyEnabled, 1);
    DENY(asyncLoadingVar1, 1);
    DENY(arena, PC_ARENA_STARTING);
    DENY(versus, PC_VERSUS_IN);
    DENY(arenaPending, 1);
    DENY(versusPending, 1);
    DENY(match, 1);
    DENY(gauntlet, 1);
    DENY(gauntlet, 2);
    DENY(mini, 0);
    DENY(fieldMapNumber, 172); /* a scripted departure, even with available members */
    DENY(fieldVars[0], 180);
    fieldMapNumber = 301;
    fieldVars[0] = 187;
    CHECK(pcFieldPartyChangeAvailable());
    DENY(fieldVars[0], 164);
    gameState.m1D34_currentParty[2] = currentParty[2] = EMPTY;
    CHECK(!pcFieldPartyChangeAvailable());
    gameState.m1D34_currentParty[2] = currentParty[2] = openingParty[2];
    DENY(fieldVars[0x400 / 2], 1);
    fieldVars[0] = 340;
    CHECK(!pcFieldPartyChangeAvailable());
    fieldVars[0x402 / 2] = 1;
    CHECK(pcFieldPartyChangeAvailable());
    DENY(fieldVars[0], 354);
    fieldVars[0x402 / 2] = 0;
    fieldVars[0x1CA / 2] = 0x140;
    CHECK(pcFieldPartyChangeAvailable());
    DENY(fieldVars[0x1CA / 2], 0x40);
    DENY(fieldVars[0x1CA / 2], 0x100);
    fieldVars[0x1CA / 2] = 0;
    fieldVars[0] = 234;
    fieldVars[0x14C / 2] = 110;
    gameState.m2318_partyFrameLock = 1;
    gameState.m1D32_partyFrameMask &= ~(1 << 8);
    for (fieldMapNumber = 596; fieldMapNumber <= 606; fieldMapNumber++) {
        CHECK(pcFieldPartyChangeAvailable());
        DENY(fieldVars[0], 233);
        DENY(fieldVars[0x14C / 2], 105);
        DENY(gameState.m2318_partyFrameLock, 0);
        DENY(gameState.m1D32_partyFrameMask, 0xFFFF);
    }
    CHECK(!pcFieldPartyChangeAvailable()); /* 607 */
    gameState.m1D32_partyFrameMask = 0xFFFF;
    prepareMenu();
    DENY(fieldMapNumber, 0x4000);
    DENY(fieldMapNumber, 0x8000);
    for (int i = 0; i < 3; i++) {
        DENY(gameState.m22B1_isOnGear[i], 1);
    }
    CHECK(pcFieldPartyChangeAvailable());
    return 0;
}

static int roster(void) {
    DENY(gameState.m2318_partyFrameLock, ACTIVE);
    DENY(gameState.m2318_partyFrameLock, RESERVE);
    DENY(gameState.m1D30_partyMemberBitField, ACTIVE);
    DENY(gameState.m1D30_partyMemberBitField, ACTIVE | 0xF800);
    DENY(gameState.m1D32_partyFrameMask, ACTIVE);
    DENY(gameState.m1D32_partyFrameMask, 0xFFFF ^ (1 << 3)); /* would lose an active member on exit */
    DENY(currentParty[1], 2); /* a script changed the field after the last sync */

    /* Only ID 10 and ID 0 can trade places. */
    gameState.m2318_partyFrameLock = (1 << 3) | (1 << 6) | (1 << 2);
    CHECK(pcFieldPartyChangeAvailable());
    DENY(gameState.m1D32_partyFrameMask, ACTIVE | (1 << 2));
    gameState.m2318_partyFrameLock = 0;
    gameState.m1D34_currentParty[1] = currentParty[1] = EMPTY;
    CHECK(!pcFieldPartyChangeAvailable()); /* hole */
    gameState.m1D34_currentParty[2] = currentParty[2] = EMPTY;
    CHECK(pcFieldPartyChangeAvailable()); /* one member, two empty slots */
    DENY(gameState.m2318_partyFrameLock, 1 << 10);
    gameState.m1D34_currentParty[0] = currentParty[0] = EMPTY;
    CHECK(!pcFieldPartyChangeAvailable());
    gameState.m1D34_currentParty[0] = currentParty[0] = 10;
    gameState.m1D34_currentParty[1] = currentParty[1] = 10;
    CHECK(!pcFieldPartyChangeAvailable()); /* duplicate */
    gameState.m1D34_currentParty[1] = currentParty[1] = 32;
    CHECK(!pcFieldPartyChangeAvailable()); /* invalid ID */
    gameState.m1D34_currentParty[1] = currentParty[1] = 3;
    gameState.m1D34_currentParty[2] = currentParty[2] = 6;
    CHECK(pcFieldPartyChangeAvailable());
    return 0;
}

static int filterSelect;
int speedControlHoldsSelect(void) { return filterSelect; }

static PcPartyChangeHold hold;
static int step, camera;
static u16 mask = 0xFFFF;

static int sample(unsigned buttons) {
    padPartyChangeSample(buttons, camera);
    u16 field = selectChordFilter(buttons) & mask;
    padButtonForScripts = field;
    int requested = pcFieldPartyChangeHold(&hold, buttons, camera);
    pcFieldPartyChangeTick();
    EXPECTF(g_menuIdToOpen == (requested ? 1 : EMPTY) && !g_menuOpenCount,
            "buttons %04x field %04x time %d", buttons, field, g_playTimeInVsync);
    if (requested) {
        EXPECT(pcFieldPartyChangeReturn());
        g_menuIdToOpen = EMPTY;
    }
    EXPECT(padButtonForScripts == field);
    g_playTimeInVsync += step;
    return requested;
}

static int controls(int hz) {
    step = 60 / hz;
    int before = polls;
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "0");
    for (int i = 0; i < hz; i++) CHECK(!sample(L2));
    CHECK(!sample(0));
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "1");
    online = 1;
    for (int i = 0; i < hz; i++) CHECK(!sample(L2));
    CHECK(!sample(0));
    online = 0;
    CHECK(polls == before); /* neither hold reached the drive */

    g_playTimeInVsync = -12; /* the unsigned timer crosses zero during the hold */
    CHECK(!sample(0));
    for (int i = 0; i < hz * 2; i++) {
        CHECK(sample(L2) == (i == hz / 2));
    }
    CHECK(!sample(0));
    for (int i = 0; i < hz / 2; i++) CHECK(!sample(L2));
    CHECK(!sample(0)); /* released at the threshold */

    const unsigned partners[] = { R2, SELECT, L3, 0x1000, R2 | SELECT };
    for (filterSelect = 0; filterSelect <= 1; filterSelect++) {
        for (size_t p = 0; p < sizeof(partners) / sizeof(partners[0]); p++) {
            unsigned other = partners[p];
            for (int order = 0; order < 3; order++) {
                /* Together, partner first, or partner joining at the last possible sample. */
                if (order == 1) CHECK(!sample(other));
                if (order == 2) {
                    for (int i = 0; i < hz / 2; i++) CHECK(!sample(L2));
                }
                CHECK(!sample(other | L2));
                if (filterSelect && other == SELECT && order == 2) CHECK(padButtonForScripts == L2);
                for (int i = 0; i < hz; i++) CHECK(!sample(other | L2));
                for (int i = 0; i < hz; i++) CHECK(!sample(L2)); /* partner up first */
                CHECK(!sample(0));
            }
        }
    }
    filterSelect = 0;

    /* A single frame of zoom, a script mask or a story lock breaks a hold.
     * Restoring eligibility cannot turn the same press into a new request. */
    for (int reason = 0; reason < 3; reason++) {
        CHECK(!sample(L2));
        camera = reason == 0;
        mask = reason == 1 ? 0xFFFE : 0xFFFF;
        gameState.m2318_partyFrameLock = reason == 2 ? ACTIVE : 0;
        CHECK(!sample(L2));
        camera = 0;
        mask = 0xFFFF;
        gameState.m2318_partyFrameLock = 0;
        for (int i = 0; i < hz; i++) CHECK(!sample(L2));
        CHECK(!sample(0));
    }
    for (int i = 0; i <= hz / 2; i++) CHECK(sample(L2) == (i == hz / 2));
    CHECK(!sample(0));
    return 0;
}

/* A real field script header and actor directory. Entry zero deliberately
 * disagrees with the player's floor, position, facing and camera. */
typedef struct {
    HeapBlock block;
    u8 mask[0x80];
    s32 count;
    u16 entries[ACTORS][32];
    u8 code[128];
    u8 padding[0x10]; /* the loader's extra space after the script */
    HeapBlock end;
} ScriptFile;
static ScriptFile file, savedFile;
FieldScriptData* rawFieldScriptData;
u8* pCurrentFieldScriptFile;
s16 fieldVars[0x400], OPX_21_Sub0;
sFieldEntity* pCurrentFieldEntity;
sFieldScriptEntity* pCurrentFieldScriptActor;
s32 currentFieldActorId, fieldExectuteMaxCycles, g_breakCurrentScript, currentScriptFinished;
s32 fieldExecuteVar1, fieldExecuteVar2, fieldDebugDisable, fieldScriptInitVar0;
s32 opA0_var0, opA0_var1, partyFieldActorIds[3], partyGearActorIds[3];
u8 characterMappingTable[11], *fieldActorSetupParams;
s32 partyToFollowStructMapping[3], entityUpdateVar0;
u8 noUpdatesToPartyMembers;
_Alignas(VECTOR) u8 followDataTable[32][0x48];
static sWalkMeshTriangle triangles[4] = { { .m0_verticeIndex = { 0, 1, 2 } } };
static SVECTOR vertices[] = { { 0, 8, 0 }, { 100, 8, 0 }, { 0, 8, 100 } };
static s32 materials[1];
sWalkMeshTriangle* walkMeshTriangle[4] = { triangles, triangles, triangles, triangles };
SVECTOR* walkMeshVertices[4] = { vertices, vertices, vertices, vertices };
s32 g_walkMeshNumTrianglePerBlock[4] = { 4, 4, 4, 4 };
s32* walkMeshVar1 = materials;

void OP_STOP(void);
void OP_INIT_ENTITY_PC(void);
void OP_SET_BOUNDING_VOLUME(void);
void OP_1F(void);
void OP_SET_CURRENT_ACTOR_FLAGS(void);
void OP_MAKE_VISIBLE_ACTIVE(void);
void OP_WAIT(void);
void DISABLE_DIALOG_ACTIVATION(void);
void OP_5C(void);
void OP_EXTENDED_OPCODE(void);
void OP_SET_DIALOG_PORTRAIT(void);
void OPX_21(void);
void OP_FF(void);
s32 executeFieldScript(s32 maxCycles);
void (*fieldScriptOpcodes_EX[227])(void) = { [0x0D] = OP_SET_DIALOG_PORTRAIT, [0x21] = OPX_21 };
void (*fieldScriptOpcodes[256])(void) = {
    [0] = OP_STOP, [0x16] = OP_INIT_ENTITY_PC, [0x18] = OP_SET_BOUNDING_VOLUME, [0x1F] = OP_1F,
    [0x20] = OP_SET_CURRENT_ACTOR_FLAGS, [0x22] = OP_MAKE_VISIBLE_ACTIVE, [0x26] = OP_WAIT,
    [0x2A] = DISABLE_DIALOG_ACTIVATION, [0x5C] = OP_5C, [0xFE] = OP_EXTENDED_OPCODE, [0xFF] = OP_FF,
};

void sprintf_screen(const char* format, ...) { EXPECT(0); }
s32 getAllocationSize(HeapBlock* data) {
    EXPECT((void*)data == file.mask);
    return (u8*)&file.end - file.mask;
}

/* resetFieldScriptEntityGraphicEntity assigns the source, CLUT and VRAM.
 * Stub the sprite factory below it, recording which file each actor uses. */
FieldVramMappingTable fieldVramMapping;
s32 fieldScriptEntityAlreadyInitialized;
void deleteFieldEntitySub4(SpriteActorCore* sprite) {
    EXPECT(sprite == &room.sprites[currentFieldActorId]);
}
SpriteActorCore* createSpriteActor(void* setup, s16 cx, s16 cy, s16 x, s16 y, s16 count) {
    int id = currentFieldActorId;
    int borrowed = room.scripts[id].m130_x1C == 2;
    int slot = cy - (borrowed ? 0xE3 : 0xE0);
    EXPECT(!borrowed || id == 0);
    EXPECT(cx == 0x100 && x == (borrowed ? 0x2A0 : 0x280) && y == 0x100 + slot * 0x40 && count == 8);
    EXPECT(slot >= 0 && slot < 3 && setup == partyCharacterBuffers[slot] && loaded[slot] != 0);
    EXPECT(calls.allocated == 1);
    room.bundles[id] = setup;
    room.sprites[id] = (SpriteActorCore){ .m7C_extra = &room.extra[id] };
    calls.sprites++;
    return &room.sprites[id];
}
SpriteActorCore* createSpriteActorEX(void* setup, s16 cx, s16 cy, s16 x, s16 y, s16 count, s32 param) {
    EXPECT(0);
    return NULL;
}
void getBoundingVolumeFromSprite(SpriteActorCore* sprite, s32 unused, s32* x, s32* y, s32* z) {
    *x = *y = *z = 1;
}
void OP_INIT_ENTITY_SCRIPT_sub0Sub3(SpriteActorCore* sprite, s32 count) { EXPECT(count == 32); }
void OP_INIT_ENTITY_SCRIPT_sub0Sub5(SpriteActorCore* sprite, s32 value) {}
void OP_INIT_ENTITY_SCRIPT_sub0Sub9(SpriteActorCore* sprite) { EXPECT(0); }
void execSpritesCallbacksList2(void) { EXPECT(0); }
void spriteActorSetPlayingAnimation(SpriteActorCore* sprite, s32 animation) { EXPECT(animation == 0); }
void spriteActorSetDirection(void* sprite, s32 direction) {}
void spriteActorSetCallback(SpriteActorCore* sprite, void (*callback)(SpriteActorCore*)) {}
void spriteActorSetTimeScale(SpriteActorCore* sprite, s32 scale) { sprite->mAC_x7_timeScale = scale; }
void spriteActorSetSpecialAnimation(SpriteActorCore* sprite, void* data) { sprite->m4C_specialAnimation = data; }

static sFieldScriptEntity openingPlayer;

static void prepareInterpreter(void) {
    pCurrentFieldEntity = NULL;
    pCurrentFieldScriptActor = NULL;
    currentFieldActorId = -1;
    fieldExectuteMaxCycles = 61;
    g_breakCurrentScript = 5;
    currentScriptFinished = 0;
    fieldExecuteVar1 = fieldExecuteVar2 = 1;
    fieldScriptInitVar0 = 33;
    OPX_21_Sub0 = 51;
}

static void prepareRoom(void) {
    const u8 entrance[] = { 0xFF, 9, 0, 18, 0, 0, 1, 2 };
    memset(&room, 0, sizeof room);
    memset(&file, 0, sizeof file);
    file.block.m0_next = &file.end + 1;
    rawFieldScriptData = (FieldScriptData*)file.mask;
    pCurrentFieldScriptFile = file.code;
    memcpy(file.code, entrance, sizeof entrance);
    g_totalActors = file.count = ACTORS;
    fieldMapNumber = 466;
    fieldVars[0] = 181;
    file.entries[0][3] = 15; /* director returns immediately */
    pcFieldPartyScriptSize(0x84 + sizeof file.entries + sizeof file.code);
    fieldSceneState.m290_actorArray = room.actors;
    fieldSceneState.m2D4_numWalkMesh = 4;
    fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy = 0x327;
    opA0_var0 = 0x345;
    opA0_var1 = 0x3561234;
    g_playerControlledActor = op9DVar1.mE8_playerControlledActor = op9DVar1.m1BA_actorCameraTracked = 1;
    for (int i = 0; i < ACTORS; i++) {
        sFieldEntity* entity = &room.actors[i];
        sFieldScriptEntity* actor = &room.scripts[i];
        entity->m4C_scriptEntity = actor;
        entity->m4_pVramSpriteSheet = &room.sprites[i];
        entity->m5A_spriteFlags = 1;
        room.sprites[i].m7C_extra = &room.extra[i];
        room.extra[i].m14_actorId = i;
        actor->mCC_scriptPC = 700 + i;
        if (!i) {
            actor->m126_spriteSource = 0x80; /* a room sprite */
            actor->mE4_playableCharacterId = EMPTY;
            continue;
        }
        int active = i <= 3;
        int slot = active ? i - 1 : 0;
        u8 init[] = { 0x16, characters[i], 0x80, 0x18, 9, 10, 11, 12, 0 };
        file.entries[i][0] = 16 * i;
        memcpy(file.code + file.entries[i][0], init, sizeof init);
        actor->mE4_playableCharacterId = characters[i];
        actor->m124_special2dAnimationId = -1;
        actor->m76_timeScale = 0x100;
        actor->m0_fieldScriptFlags = active ? (i == 1 ? 0x24430 : 0x10204B0) : 0x200B1;
        actor->m4_flags = active ? 0x400 : 0x100C00;
        entity->m58_flags = active ? 0x240 : 0x260;
        actor->m126_spriteSource = actor->m127_vramSlot = slot;
        actor->m130_x1C = 1;
        room.bundles[i] = partyCharacterBuffers[slot];
        actor->m8C_scriptSlots[0].m4_x12_priority = 7;
        actor->m8C_scriptSlots[0].m0_scriptPC = 900 + i;
        if (active) partyFieldActorIds[slot] = i;
    }
    sFieldScriptEntity* player = &room.scripts[1];
    player->m20_position = (VECTOR){ 1234, (29 << 16) + 91, (37 << 16) + 18 };
    player->m10_walkmeshId = 1;
    for (int i = 0; i < 4; i++) player->m8_currentWalkMeshTriangle[i] = 3 - i;
    player->m14_currentTriangleFlag = 0x810;
    player->m50_surfaceNormal = (VECTOR){ 3, 4094, -2 };
    player->m72_elevation = 27;
    player->mEC_elevation = 26;
    player->m104_rotation = 123;
    player->m106_currentRotation = 456;
    player->m108_rotation3 = 789;
    player->mCC_scriptPC = 789;
    room.sprites[1].m0_position = (FP_VEC3){ player->m20_position.vx, player->m20_position.vy, player->m20_position.vz };
    room.sprites[1].m84_maxY = 28;
    room.actors[1].mC_matrix.t[1] = 29;
    room.actors[1].mC_matrix.t[2] = 37;
    room.actors[1].m2C_matrixBackup = room.actors[1].mC_matrix;
    openingPlayer = *player;
    memset(followDataTable, 0x77, sizeof followDataTable);
    for (int i = 0; i < 3; i++) partyToFollowStructMapping[i] = 13 + i;
    prepareInterpreter();
}

void snapshotPartyRoom(int load) {
    if (load) {
        room = savedRoom;
        file = savedFile;
    } else {
        savedRoom = room;
        savedFile = file;
    }
}

static void checkChoice(const u8* party, int allowed) {
    PartyRoom before = room;
    ScriptFile script = file;
    GameState state = gameState;
    PartyCalls counters = calls;
    int drivePolls = polls, menu = g_menuIdToOpen, count = g_menuOpenCount;
    s32 ids[3], active[3];
    memcpy(ids, partyFieldActorIds, sizeof ids);
    memcpy(active, currentParty, sizeof active);

    EXPECTF(pcFieldPartyChangeCanSwap(party) == allowed, "party %d %d %d, expected %d",
            party[0], party[1], party[2], allowed);
    EXPECT(!memcmp(&room, &before, sizeof room) && !memcmp(&file, &script, sizeof file));
    EXPECT(!memcmp(&gameState, &state, sizeof gameState));
    EXPECT(!memcmp(partyFieldActorIds, ids, sizeof ids) && !memcmp(currentParty, active, sizeof active));
    EXPECT(g_menuIdToOpen == menu && g_menuOpenCount == count);
    EXPECT(!memcmp(&calls, &counters, sizeof calls) && polls == drivePolls);
}

static void prepareMenu(void) {
    prepareRoom();
    memset(&calls, 0, sizeof calls);
    memcpy(asyncPartyCharacterLoadingTable, oldFiles, sizeof oldFiles);
    fieldRequestedGears = 5;
    typeOfPlayableCharacterLoaded = 2;
    fieldChangePrevented = -1;
    renderCharsDisabled = 0;
    loopMask = 0x12;
    saveInMenu = changeParty = expectRefusal = scriptedState = failFile = failAllocation = 0;
    selection = changedParty;
    gameState.m2318_partyFrameLock = 0;
    for (int i = 0; i < 3; i++) gameState.m1D34_currentParty[i] = currentParty[i] = openingParty[i];
}

static int returnedToField(int mainMenu, int resumed) {
    CHECK(calls.entered == 1 && calls.freed == !resumed && calls.allocated == 1);
    CHECK(calls.updates == 0 && calls.processed == 0);
    CHECK(!memcmp(asyncPartyCharacterLoadingTable, oldFiles, sizeof oldFiles));
    CHECK(fieldRequestedGears == 5 && typeOfPlayableCharacterLoaded == 2);
    CHECK(calls.reads == 2 && calls.decompressed == 2);
    CHECK(loaded[0] == oldFiles[0] + 5 && loaded[1] == 0 && loaded[2] == oldFiles[2] + 5);
    CHECK(fieldChangePrevented == -1 && !renderCharsDisabled && !fieldTransitionInProgress);
    CHECK(!memcmp(&openingPlayer, &room.scripts[1], sizeof openingPlayer));
    CHECK(calls.scripts == mainMenu);
    CHECK(calls.restores == 1 && calls.loops == 0x12);
    CHECK(g_menuIdToOpen == EMPTY && g_menuOpenCount == 0 && !pcResumeAt());
    CHECK(!memcmp(gameState.m1D34_currentParty, openingParty, sizeof openingParty));
    for (int i = 0; i < 3; i++) CHECK(currentParty[i] == openingParty[i]);
    return 0;
}

/* At the end of a native frame the field word can be older than the
 * latest vblank. Extra vblanks before this one use padPartyChangeSample. */
static int fieldFrame(int now, unsigned raw, u16 field) {
    u16 edges = g_padButtonForField;
    g_playTimeInVsync = now;
    padButtonForScripts = field;
    padPartyChangeSample(raw, 0);
    pcFieldPartyChangeTick();
    EXPECT(padButtonForScripts == field && g_playTimeInVsync == now);
    EXPECT(g_padButtonForField == edges);
    return g_menuIdToOpen;
}

/* Release at 98. The field still sees the button sampled at 97 when
 * L2 goes down at 100, in the next frame of two or four vblanks. */
static int startAfterRelease(u16 previous, int end) {
    CHECK(fieldFrame(94, previous, 0) == EMPTY);
    CHECK(fieldFrame(96, previous, previous) == EMPTY);
    padPartyChangeSample(previous, 0);
    CHECK(fieldFrame(98, 0, previous) == EMPTY);
    padPartyChangeSample(0, 0);
    for (int t = 100; t < end; t++) padPartyChangeSample(L2, 0);
    CHECK(fieldFrame(end, L2, previous) == EMPTY);
    return 0;
}

static int spentUntilRelease(void) {
    CHECK(fieldFrame(130, L2, L2) == EMPTY);
    CHECK(fieldFrame(164, L2, L2) == EMPTY && !pcFieldPartyChangeReturn());
    CHECK(fieldFrame(166, 0, L2) == EMPTY);
    CHECK(fieldFrame(168, L2, 0) == EMPTY);
    CHECK(fieldFrame(197, L2, L2) == EMPTY);
    CHECK(fieldFrame(198, L2, L2) == 1 && pcFieldPartyChangeReturn());
    g_menuIdToOpen = EMPTY;
    return 0;
}

static int requestOnce(int press, unsigned raw) {
    CHECK(fieldFrame(press + 29, raw, L2) == EMPTY);
    CHECK(fieldFrame(press + 30, raw, L2) == 1 && !g_menuOpenCount && pcFieldPartyChangeReturn());
    g_menuIdToOpen = EMPTY;
    CHECK(fieldFrame(press + 32, raw, L2) == EMPTY);
    CHECK(fieldFrame(press + 62, raw, L2) == EMPTY && !pcFieldPartyChangeReturn());
    return 0;
}

static int shortcutAfterRelease(void) {
    const u16 previous[] = { UP, CROSS };
    prepareMenu();
    pcFieldPartyChangeReset();
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "1");
    for (size_t i = 0; i < sizeof(previous) / sizeof(previous[0]); i++) {
        for (int end = 100; end <= 102; end += 2) {
            CHECK(!startAfterRelease(previous[i], end));
            CHECK(fieldFrame(end + 2, L2, L2) == EMPTY);
            CHECK(fieldFrame(129, L2, L2) == EMPTY);
            EXPECTF(fieldFrame(130, L2, L2) == 1 && !g_menuOpenCount && pcFieldPartyChangeReturn(),
                    "previous %04x, first frame ended at %d", previous[i], end);
            g_menuIdToOpen = EMPTY;
            CHECK(fieldFrame(162, L2, L2) == EMPTY);
        }
    }

    /* The very next frame must be clean in both the samples and the field. */
    CHECK(!startAfterRelease(UP, 102));
    padPartyChangeSample(L2 | R2, 0);
    CHECK(fieldFrame(104, L2, L2) == EMPTY);
    CHECK(!spentUntilRelease());
    CHECK(!startAfterRelease(UP, 102));
    padPartyChangeSample(UP, 0); /* L2 was already down going into this frame */
    CHECK(fieldFrame(104, L2, L2) == EMPTY);
    CHECK(!spentUntilRelease());
    CHECK(!startAfterRelease(UP, 102));
    CHECK(fieldFrame(104, L2, L2 | UP) == EMPTY);
    CHECK(!spentUntilRelease());

    /* In the same frame, go straight to L2, or take both samples before
     * pressing it. In a four-vblank frame the press precedes the tick. */
    const u16 released[][2] = { { UP, 0 }, { CROSS, 0 }, { UP | CROSS, CROSS } };
    for (size_t i = 0; i < sizeof(released) / sizeof(released[0]); i++) {
        for (int length = 2; length <= 4; length++) {
            CHECK(fieldFrame(99, 0, 0) == EMPTY);
            padPartyChangeSample(released[i][0], 0);
            if (length >= 3) padPartyChangeSample(released[i][1], 0);
            if (length == 4) padPartyChangeSample(L2, 0);
            CHECK(fieldFrame(99 + length, L2, 0) == EMPTY);
            EXPECTF(!requestOnce(length == 2 ? 101 : 102, L2), "before %04x %04x, frame length %d",
                    released[i][0], released[i][1], length);
        }
    }

    /* A brief partner at or after the press counts even if the last
     * sample in the frame is L2 alone. */
    const u16 starts[][2] = {
        { R2, R2 | L2 }, { L2, L2 | R2 }, { L2, L2 | UP }, { L2, L2 | CROSS },
        { SELECT, SELECT | L2 }, { L2, L2 | SELECT },
        { L2, SELECT | 0x10 | L2 }, /* one sample with the language swap */
    };
    for (size_t i = 0; i < sizeof(starts) / sizeof(starts[0]); i++) {
        CHECK(fieldFrame(99, 0, 0) == EMPTY);
        padPartyChangeSample(starts[i][0], 0);
        padPartyChangeSample(starts[i][1], 0);
        CHECK(fieldFrame(102, L2, 0) == EMPTY);
        CHECK(!spentUntilRelease());
    }
    CHECK(fieldFrame(99, 0, 0) == EMPTY);
    padPartyChangeSample(UP, 0);
    padPartyChangeSample(L2, 0);
    padPartyChangeSample(L2 | UP, 0); /* the same button pressed again */
    CHECK(fieldFrame(103, L2, 0) == EMPTY);
    CHECK(!spentUntilRelease());

    /* A long gap must neither carry earlier camera motion into a press
     * nor lose one vblank of zoom at its start. */
    CHECK(fieldFrame(0, 0, 0) == EMPTY);
    for (int t = 1; t < 1000; t++) padPartyChangeSample(UP, 0);
    padPartyChangeSample(0, 1);
    padPartyChangeSample(L2, 0);
    CHECK(fieldFrame(1002, L2, 0) == EMPTY);
    EXPECT(!requestOnce(1001, L2));
    CHECK(fieldFrame(-902, 0, 0) == EMPTY);
    padPartyChangeSample(L2, 1);
    for (int t = 0; t < 1000; t++) padPartyChangeSample(L2, 0);
    CHECK(fieldFrame(100, L2, L2) == EMPTY);
    CHECK(!spentUntilRelease());

    filterSelect = 1;
    CHECK(fieldFrame(99, 0, selectChordFilter(0)) == EMPTY);
    padPartyChangeSample(L2, 0);
    CHECK(selectChordFilter(L2) == L2);
    u16 filtered = selectChordFilter(L2 | SELECT);
    CHECK(filtered == L2);
    CHECK(fieldFrame(101, L2 | SELECT, filtered) == EMPTY);
    CHECK(!spentUntilRelease());
    filterSelect = 0;
    CHECK(selectChordFilter(0) == 0);
    return 0;
}

static int shortcut(void) {
    prepareMenu();
    pcFieldPartyChangeReset();
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "0");
    GameState state = gameState;
    PartyRoom before = room;
    PartyCalls counters = calls;
    int drivePolls = polls;
    for (int t = 0; t <= 60; t += 2) CHECK(fieldFrame(t, L2, L2) == EMPTY);
    CHECK(!startAfterRelease(UP, 102));
    CHECK(fieldFrame(130, L2, L2) == EMPTY);
    CHECK(fieldFrame(164, L2, L2) == EMPTY);
    CHECK(!g_menuOpenCount && !pcFieldPartyChangeReturn() && polls == drivePolls);
    CHECK(!memcmp(&gameState, &state, sizeof state) && !memcmp(&room, &before, sizeof before));
    CHECK(!memcmp(&calls, &counters, sizeof calls));

    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "1");
    CHECK(fieldFrame(98, 0, 0) == EMPTY);
    padPartyChangeSample(0, 0);
    padPartyChangeSample(L2, 0); /* pressed during drawing, at 100 */
    padPartyChangeSample(L2, 0);
    CHECK(fieldFrame(102, L2, 0) == EMPTY);
    CHECK(fieldFrame(129, L2, L2) == EMPTY);
    CHECK(!pcFieldPartyChangeIsFreePlay());
    CHECK(fieldFrame(130, L2, L2) == 1 && !g_menuOpenCount);
    CHECK(pcFieldPartyChangeIsFreePlay());
    CHECK(fieldFrame(132, L2, L2) == 1); /* waiting for menu parity */
    openFieldMenu();
    CHECK(!pcFieldPartyChangeIsFreePlay());
    CHECK(!returnedToField(0, 0));
    CHECK(fieldFrame(200, L2, L2) == EMPTY);
    CHECK(fieldFrame(230, L2, L2) == EMPTY);
    CHECK(fieldFrame(232, 0, L2) == EMPTY);
    CHECK(fieldFrame(234, L2, L2) == EMPTY);
    CHECK(fieldFrame(264, L2, L2) == 1 && pcFieldPartyChangeReturn());
    g_menuIdToOpen = EMPTY;

    /* Only one vblank of the last frame spoils an otherwise full hold.
     * For the first two releases L2 goes back down before the field reads it. */
    enum { RELEASE, LEADING_RELEASE, CHORD, ZOOM, SCRIPT, TRIANGLE, PAUSE, PAD_WAIT, CASES };
    for (int i = 0; i < CASES; i++) {
        CHECK(fieldFrame(0, 0, 0) == EMPTY);
        CHECK(fieldFrame(1, L2, L2) == EMPTY);
        CHECK(fieldFrame(28, L2, L2) == EMPTY);
        if (i != LEADING_RELEASE) padPartyChangeSample(L2, 0);
        switch (i) {
        case RELEASE:
        case LEADING_RELEASE: padPartyChangeSample(0, 0); break;
        case CHORD: padPartyChangeSample(L2 | R2, 0); break;
        case ZOOM: padPartyChangeSample(L2, 1); break;
        case SCRIPT: g_menuIdToOpen = 5; g_menuOpenCount = 1; break;
        case TRIANGLE: g_padButtonForField = 0x10; break;
        case PAUSE:
        case PAD_WAIT:
            pcFieldWaitSafePoint(i == PAUSE ? PC_FIELD_WAIT_PAUSE : PC_FIELD_WAIT_PAD, 28, 0, 0);
            for (int n = 0; n < 60; n++) padPartyChangeSample(L2, 0);
            break;
        }
        CHECK(fieldFrame(31, L2, L2) == (i == SCRIPT ? 5 : EMPTY));
        CHECK(g_menuOpenCount == (i == SCRIPT) && g_padButtonForField == (i == TRIANGLE ? 0x10 : 0));
        g_menuIdToOpen = EMPTY;
        g_menuOpenCount = g_padButtonForField = 0;
        CHECK(fieldFrame(62, L2, L2) == EMPTY && !pcFieldPartyChangeReturn());
        if (i == RELEASE || i == LEADING_RELEASE) CHECK(!spentUntilRelease());
    }
    for (int i = 0; i < 3; i++) {
        CHECK(fieldFrame(0, 0, 0) == EMPTY);
        if (i == 0) gameState.m2318_partyFrameLock = ACTIVE;
        if (i == 1) inputAllowedMask2 &= ~L2;
        if (i == 2) g_updateAllEntitiesSub2Var0 = 1;
        CHECK(fieldFrame(1, L2, i == 0 ? L2 : 0) == EMPTY);
        gameState.m2318_partyFrameLock = g_updateAllEntitiesSub2Var0 = 0;
        inputAllowedMask2 = 0xFFFF;
        CHECK(fieldFrame(31, L2, L2) == EMPTY);
        CHECK(fieldFrame(61, L2, L2) == EMPTY);
    }
    return 0;
}

static int notices;
void presentNotice(const char* text, ...) {
    EXPECT(!strcmp(text, "Party change isn't possible here"));
    notices++;
}

static int shortcutNotice(void) {
    prepareMenu();
    pcFieldPartyChangeReset();
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "1");
    fieldMapNumber = 0xC000 | 628; /* a Gear field with the leader on foot */
    CHECK(!pcFieldPartyChangeAvailable() && !notices);
    CHECK(fieldFrame(99, 0, 0) == EMPTY);
    padPartyChangeSample(L2, 0); /* pressed at 100, before the next field frame */
    CHECK(fieldFrame(101, L2, 0) == EMPTY);
    CHECK(fieldFrame(129, L2, L2) == EMPTY && notices == 0);
    CHECK(fieldFrame(130, L2, L2) == EMPTY && notices == 1);
    CHECK(fieldFrame(210, L2, L2) == EMPTY && notices == 1);
    CHECK(fieldFrame(212, 0, L2) == EMPTY);
    CHECK(fieldFrame(214, L2, 0) == EMPTY);
    CHECK(fieldFrame(244, L2, L2) == EMPTY && notices == 2);
    CHECK(!pcFieldPartyChangeReturn());

    enum { OFF, ONLINE, SCENE, DIALOGUE, MENU, GEAR, GEAR_ACTOR, CHORD, CASES };
    for (int i = 0; i < CASES; i++) {
        CHECK(fieldFrame(250, 0, 0) == EMPTY);
        if (i == OFF) testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "0");
        online = i == ONLINE;
        CHECK(fieldFrame(252, L2, L2) == EMPTY);
        /* A loss of control on the last frame must spend the press too. */
        playerCanRun = i != SCENE;
        windowOpenBF = i == DIALOGUE;
        g_menuIdToOpen = i == MENU ? 5 : EMPTY;
        gameState.m22B1_isOnGear[0] = i == GEAR;
        if (i == GEAR_ACTOR) room.scripts[1].m0_fieldScriptFlags ^= 0x600;
        unsigned buttons = i == CHORD ? L2 | R2 : L2;
        CHECK(fieldFrame(282, buttons, buttons) == (i == MENU ? 5 : EMPTY));
        playerCanRun = 1;
        windowOpenBF = gameState.m22B1_isOnGear[0] = 0;
        room.scripts[1].m0_fieldScriptFlags = openingPlayer.m0_fieldScriptFlags;
        g_menuIdToOpen = EMPTY;
        CHECK(fieldFrame(314, L2, L2) == EMPTY && notices == 2);
        online = 0;
        testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "1");
    }

    prepareMenu();
    CHECK(fieldFrame(320, 0, 0) == EMPTY);
    CHECK(fieldFrame(322, L2, L2) == EMPTY);
    CHECK(fieldFrame(352, L2, L2) == 1 && pcFieldPartyChangeReturn());
    g_menuIdToOpen = EMPTY;
    CHECK(fieldFrame(354, 0, L2) == EMPTY && notices == 2);
    return 0;
}

static int shortcutMapping(void) {
    /* Swap Cross and L2 in the game's mapping, and both face pairs in
     * the port. JP's script buttons skip the game's remap. */
    dpadButtonMapping[1] = 5;
    dpadButtonMapping[5] = 1;
#if VERSION_JP
    const char* setting = "XG_US_CONTROLS_JP";
    unsigned raw = L2;
#else
    const char* setting = "XG_JP_CONTROLS_US";
    unsigned raw = 0x20;
#endif
    testSetEnv(setting, "1");
    CHECK(pcPadRegionalButtons(0x20) == 0x40);
    CHECK(fieldFrame(0, 0, 0) == EMPTY);
    CHECK(fieldFrame(1, raw, L2) == EMPTY);
    CHECK(fieldFrame(31, raw, L2) == 1 && pcFieldPartyChangeReturn());
    g_menuIdToOpen = EMPTY;

    /* Identical first, last, union and releases. Only the second press
     * overlaps R2 for a vblank. */
    CHECK(fieldFrame(99, 0, 0) == EMPTY);
    padPartyChangeSample(R2, 0);
    padPartyChangeSample(0, 0);
    CHECK(fieldFrame(102, raw, 0) == EMPTY);
    CHECK(!requestOnce(102, raw));
    CHECK(fieldFrame(99, 0, 0) == EMPTY);
    padPartyChangeSample(R2, 0);
    padPartyChangeSample(R2 | raw, 0);
    CHECK(fieldFrame(102, raw, 0) == EMPTY);
    CHECK(fieldFrame(131, raw, L2) == EMPTY);
    CHECK(fieldFrame(165, raw, L2) == EMPTY && !pcFieldPartyChangeReturn());
    CHECK(fieldFrame(167, 0, L2) == EMPTY);
    CHECK(fieldFrame(169, raw, 0) == EMPTY);
    CHECK(!requestOnce(169, raw));
    dpadButtonMapping[1] = 1;
    dpadButtonMapping[5] = 5;
    testSetEnv(setting, "0");
    return 0;
}

static int loadFieldHold(void) {
    XgState load = {.loading = 1};
    s32 first, combo, playTime;
    padStateIo(&load);
    CHECK(!loadPartyMenuState());
    expectDiscard = 1;
    CHECK(pcFieldResume(&first, &combo, &playTime) == 1 && !expectDiscard);
    return 0;
}

static int shortcutState(void) {
    CHECK(fieldFrame(0, 0, 0) == EMPTY);
    CHECK(fieldFrame(1, L2, L2) == EMPTY);
    CHECK(fieldFrame(16, L2, L2) == EMPTY);
    pcFieldSafePoint(0, 0);
    CHECK(fieldFrame(31, L2, L2) == 1 && pcFieldPartyChangeReturn());
    g_menuIdToOpen = EMPTY;
    /* Without a fresh sample even a restored timer cannot fire. */
    padPartyChangeSample(L2, 0);
    CHECK(!loadFieldHold() && g_playTimeInVsync == 16);
    g_playTimeInVsync = 31;
    pcFieldPartyChangeTick();
    CHECK(g_menuIdToOpen == EMPTY);
    /* Nor should a chord from the discarded timeline spoil the hold. */
    padPartyChangeSample(L2 | R2, 1);
    CHECK(!loadFieldHold() && g_playTimeInVsync == 16);
    CHECK(fieldFrame(30, L2, L2) == EMPTY);
    CHECK(fieldFrame(31, L2, L2) == 1 && pcFieldPartyChangeReturn());
    g_menuIdToOpen = EMPTY;

    /* A stale press cannot start the clock, even with L2 in the field
     * word and no new vblank between the load and the first hook. */
    CHECK(fieldFrame(40, 0, 0) == EMPTY);
    pcFieldSafePoint(0, 0);
    padPartyChangeSample(L2, 0);
    CHECK(!loadFieldHold());
    padButtonForScripts = L2;
    pcFieldPartyChangeTick();
    CHECK(fieldFrame(70, L2, L2) == EMPTY);
    padPartyChangeSample(L2 | SELECT, 0);
    pcFieldPartyChangeReset();
    CHECK(fieldFrame(100, L2, L2) == EMPTY);
    CHECK(fieldFrame(130, L2, L2) == 1 && pcFieldPartyChangeReturn());
    g_menuIdToOpen = EMPTY;
    return 0;
}

static int restoredInterpreter(int caller) {
    CHECK(pCurrentFieldScriptFile == file.code && rawFieldScriptData == (FieldScriptData*)file.mask);
    CHECK(currentFieldActorId == caller);
    CHECK(pCurrentFieldEntity == (caller < 0 ? NULL : &room.actors[caller]));
    CHECK(pCurrentFieldScriptActor == (caller < 0 ? NULL : &room.scripts[caller]));
    if (caller >= 0) CHECK(pCurrentFieldScriptActor->mCC_scriptPC == 700 + caller);
    CHECK(fieldExectuteMaxCycles == 61 && g_breakCurrentScript == 5 && !currentScriptFinished);
    CHECK(fieldExecuteVar1 == 1 && fieldExecuteVar2 == 1 && fieldExecuteVar3 == -1);
    CHECK(fieldScriptInitVar0 == 33 && OPX_21_Sub0 == 51);
    CHECK(fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy == 0x327);
    CHECK(opA0_var0 == 0x345 && opA0_var1 == 0x3561234);
    CHECK(!allowFailure);
    return 0;
}

static int swapped(int resumed, int caller) {
    int count = 0;
    CHECK(calls.entered == 1 && calls.freed == !resumed && calls.allocated == 1);
    CHECK(!calls.updates && !calls.processed && !calls.scripts);
    CHECK(fieldRequestedGears == 5 && typeOfPlayableCharacterLoaded == 2);
    CHECK(fieldChangePrevented == -1 && !renderCharsDisabled && !fieldTransitionInProgress);
    CHECK(calls.restores == 1 && calls.loops == 0x12);
    CHECK(g_menuIdToOpen == EMPTY && g_menuOpenCount == 0 && !pcResumeAt());
    CHECK(!restoredInterpreter(caller));
    for (int i = 0; i < 3; i++) {
        CHECK(gameState.m1D34_currentParty[i] == selection[i] && currentParty[i] == selection[i]);
        CHECK(asyncPartyCharacterLoadingTable[i] == selection[i]);
        CHECK(fieldVars[0x1F + i] == selection[i]);
        CHECK(!gameState.m22B1_isOnGear[i] && !partyGearSwitchFlags[i]);
        if (selection[i] == EMPTY) {
            CHECK(partyFieldActorIds[i] == EMPTY && loaded[i] == 0);
        } else {
            count++;
            CHECK(loaded[i] == selection[i] + 5);
        }
    }
    CHECK(calls.reads == count && calls.decompressed == count);
    CHECK(g_playerControlledActor == partyFieldActorIds[0]);
    CHECK(op9DVar1.mE8_playerControlledActor == g_playerControlledActor);
    CHECK(op9DVar1.m1BA_actorCameraTracked == g_playerControlledActor);
    for (int i = 1; i < ACTORS; i++) {
        sFieldEntity* entity = &room.actors[i];
        sFieldScriptEntity* actor = &room.scripts[i];
        SpriteActorCore* sprite = entity->m4_pVramSpriteSheet;
        int slot = 0;
        while (slot < count && selection[slot] != characters[i]) slot++;
        if (slot == count) {
            CHECK(entity->m58_flags & 0x20);
            CHECK((actor->m4_flags & 0x100400) == 0x100400);
            CHECK((actor->m0_fieldScriptFlags & 0x24001) == 0x20001);
            if (i <= 3) CHECK(actor->m8C_scriptSlots[0].m4_x12_priority == 0xF);
            continue;
        }
        CHECK(partyFieldActorIds[slot] == i && actor->mE4_playableCharacterId == characters[i]);
        CHECK(room.bundles[i] == partyCharacterBuffers[slot]);
        CHECK(sprite->m7C_extra->m14_actorId == i);
        CHECK(actor->m126_spriteSource == slot && actor->m127_vramSlot == slot);
        CHECK(!(entity->m58_flags & 0x20) && !(actor->m4_flags & 0x100000));
        CHECK(!(actor->m0_fieldScriptFlags & 1));
        CHECK((actor->m0_fieldScriptFlags & 0x4480) == (slot ? 0x480 : 0x4400));
        if (!slot) CHECK(!(actor->m0_fieldScriptFlags & 0x1000000));
        if (i <= 3) {
            CHECK(actor->m8C_scriptSlots[0].m4_x12_priority == 7);
            CHECK(actor->m8C_scriptSlots[0].m0_scriptPC == 900 + i);
        } else {
            CHECK(actor->m1E_collisionRadius == 24); /* bounding volume after 0x16 */
            CHECK(actor->m8C_scriptSlots[0].m4_x12_priority == 0xF);
        }
        CHECK(actor->m20_position.vx == openingPlayer.m20_position.vx);
        CHECK(actor->m20_position.vy == openingPlayer.m20_position.vy);
        CHECK(actor->m20_position.vz == openingPlayer.m20_position.vz);
        CHECK(sprite->m0_position.vx == 1234 && sprite->m0_position.vy == actor->m20_position.vy);
        CHECK(sprite->m0_position.vz == actor->m20_position.vz && sprite->m84_maxY == 28);
        CHECK(entity->mC_matrix.t[0] == 0 && entity->mC_matrix.t[1] == 29 && entity->mC_matrix.t[2] == 37);
        CHECK(!memcmp(entity->mC_matrix.t, entity->m2C_matrixBackup.t, sizeof entity->mC_matrix.t));
        CHECK(actor->m10_walkmeshId == 1 && actor->m14_currentTriangleFlag == 0x810);
        CHECK(!memcmp(actor->m8_currentWalkMeshTriangle, openingPlayer.m8_currentWalkMeshTriangle,
                      sizeof actor->m8_currentWalkMeshTriangle));
        CHECK(!memcmp(&actor->m50_surfaceNormal, &openingPlayer.m50_surfaceNormal, sizeof(VECTOR)));
        CHECK(actor->m72_elevation == 27 && actor->mEC_elevation == 26);
        CHECK(actor->m104_rotation == 123 && actor->m106_currentRotation == 456 && actor->m108_rotation3 == 789);
    }
    for (int i = 0; i < 3; i++) CHECK(!partyToFollowStructMapping[i]);
    for (int i = 0; i < 32; i++) {
        /* sFollowStruct is private to f_8008083C.c. Check every history sample. */
        SVECTOR pos;
        s16 yaw;
        memcpy(&pos, followDataTable[i] + 8, sizeof pos);
        memcpy(&yaw, followDataTable[i] + 0x14, sizeof yaw);
        CHECK(pos.vx == 0 && pos.vy == 29 && pos.vz == 37 && yaw == 456);
        CHECK(followDataTable[i][0x44] == 1);
        CHECK(!memcmp(followDataTable[i] + 0x16, openingPlayer.m8_currentWalkMeshTriangle, 8));
    }
    return 0;
}

static int swapCases(void) {
    static const u8 parties[][3] = {
        { 10, 3, 0 }, { 10, 0, 2 }, { 0, 3, 6 }, { 3, 10, 6 }, { 10, 6, 3 },
        { 10, 0, EMPTY }, { 6, EMPTY, EMPTY },
    };
    for (unsigned n = 0; n < sizeof parties / sizeof parties[0]; n++) {
        prepareMenu();
        selection = parties[n];
        changeParty = 1;
        /* Include a caller whose actor itself joins or leaves. */
        int caller = n == 0 ? 4 : 3;
        pCurrentFieldEntity = &room.actors[caller];
        pCurrentFieldScriptActor = &room.scripts[caller];
        currentFieldActorId = caller;
        CHECK(pcFieldPartyChangeRequest());
        openFieldMenu();
        CHECK(!swapped(0, caller));
    }
    return 0;
}

/* Give the extra actor a sprite with its actual initialization handler. */
static int prepareBorrower(const u8* init, int length) {
    prepareMenu();
    allocatePartyCharacterBuffers();
    for (int i = 0; i < 3; i++) loaded[i] = currentParty[i] + 5;
    file.entries[0][0] = 8;
    memcpy(file.code + 8, init, length);
    currentFieldActorId = 0;
    pCurrentFieldEntity = &room.actors[0];
    pCurrentFieldScriptActor = &room.scripts[0];
    pCurrentFieldScriptActor->mCC_scriptPC = 8;
    executeFieldScript(0xFFFF);
    CHECK(currentScriptFinished && calls.sprites == 1 && room.scripts[0].mCC_scriptPC == 8 + length - 1);
    prepareInterpreter();
    memset(&calls, 0, sizeof calls);
    changeParty = 1;
    return 0;
}

static int borrowedSprites(void) {
    static const u8 replaceLeader[] = { 0, 3, 6 };
    const u8 active[] = { 0xFE, 0x21, 3, 0x80, 0 };
    const u8 absent[] = { 0xFE, 0x21, 2, 0x80, 0 };
    const u8 gear[] = { 0x5C, 1, 0x80, 0 };
    CHECK(!prepareBorrower(active, sizeof active));
    CHECK(room.scripts[0].m130_x1C == 2 && room.scripts[0].m126_spriteSource == 1);
    CHECK(!(room.scripts[0].m0_fieldScriptFlags & 1) && !(room.scripts[0].m4_flags & 0x100000));
    CHECK(pcFieldPartyChangeMask() == RESERVE); /* slots 0 and 2 are free */
    PartyRoom before = room;
    CHECK(pcFieldPartyChangeRequest());
    checkChoice((u8[]){ 10, 0, 6 }, 0);
    checkChoice(replaceLeader, 1);
    expectRefusal = 1;
    openFieldMenu(); /* changedParty replaces the borrowed slot */
    CHECK(!calls.sprites && !memcmp(&before, &room, sizeof room));
    CHECK(!returnedToField(0, 0)); /* just the cancel reload, no swap reads */
    CHECK(!restoredInterpreter(-1));

    CHECK(!prepareBorrower(active, sizeof active));
    before = room;
    selection = replaceLeader;
    CHECK(pcFieldPartyChangeRequest());
    openFieldMenu();
    CHECK(!swapped(0, -1));
    CHECK(room.actors[0].m4_pVramSpriteSheet == before.actors[0].m4_pVramSpriteSheet);
    CHECK(!memcmp(&room.sprites[0], &before.sprites[0], sizeof room.sprites[0]));
    CHECK(room.bundles[0] == partyCharacterBuffers[1] && *(s32*)room.bundles[0] == 3 + 5);

    /* Both FE 21 and the absent PC for character 2 have dummy sprites. */
    CHECK(!prepareBorrower(absent, sizeof absent));
    CHECK(room.bundles[0] == partyCharacterBuffers[0] && room.bundles[5] == partyCharacterBuffers[0]);
    CHECK((room.scripts[0].m0_fieldScriptFlags & 1) && (room.scripts[0].m4_flags & 0x100000));
    CHECK((room.scripts[5].m0_fieldScriptFlags & 1) && (room.scripts[5].m4_flags & 0x100000));
    selection = replaceLeader;
    CHECK(pcFieldPartyChangeRequest());
    openFieldMenu();
    CHECK(!swapped(0, -1));

    CHECK(!prepareBorrower(active, sizeof active));
    gameState.m2318_partyFrameLock = (1 << 10) | (1 << 6);
    CHECK(!pcFieldPartyChangeMask() && !pcFieldPartyChangeRequest());
    room.scripts[0].m0_fieldScriptFlags |= 1;
    room.scripts[0].m4_flags |= 0x100000;
    CHECK(!pcFieldPartyChangeMask()); /* bank 2 is still bound */
    /* OP_5C can hide a Gear away from its field while keeping its sprite. */
    fieldVars[0x30 / 2] = fieldMapNumber ^ 1;
    CHECK(!prepareBorrower(gear, sizeof gear));
    fieldVars[0x30 / 2] = 0;
    CHECK(room.scripts[0].m130_x1C == 1 && room.scripts[0].m126_spriteSource == 1);
    CHECK(room.actors[0].m58_flags & 0x20);
    gameState.m2318_partyFrameLock = (1 << 10) | (1 << 6);
    CHECK(!pcFieldPartyChangeMask() && !pcFieldPartyChangeRequest());
    CHECK(!calls.entered && g_menuIdToOpen == EMPTY);
    return 0;
}

static int roomCandidates(void) {
    prepareMenu();
    CHECK(pcFieldPartyChangeMask() == RESERVE);
    fieldMapNumber = 301;
    file.code[file.entries[5][0] + 1] = 7;
    gameState.m1D30_partyMemberBitField |= 1 << 7;
    CHECK(pcFieldPartyChangeMask() == 1); /* character 7 has a separate NPC */
    gameState.m1D30_partyMemberBitField = ACTIVE | RESERVE;
    prepareMenu();
    room.scripts[4].m0_fieldScriptFlags &= ~1;
    CHECK(pcFieldPartyChangeMask() == (1 << 2)); /* a script reactivated the reserve actor */
    room.scripts[4].m0_fieldScriptFlags |= 1;
    file.code[15] = 0xFF; /* a non-empty director script 3 */
    CHECK(!pcFieldPartyChangeMask());
    file.code[15] = 0;
    file.entries[0][3] = sizeof file.code;
    CHECK(!pcFieldPartyChangeMask());
    file.entries[0][3] = 15;
    gameState.m2318_partyFrameLock = 1 << 2;
    CHECK(pcFieldPartyChangeMask() == (1 << 0));
    gameState.m2318_partyFrameLock = 0;
    gameState.m1D32_partyFrameMask = ACTIVE | (1 << 2);
    CHECK(pcFieldPartyChangeMask() == (1 << 2));
    gameState.m1D32_partyFrameMask = 0xFFFF;
    gameState.m1D30_partyMemberBitField = ACTIVE | (1 << 0);
    CHECK(pcFieldPartyChangeMask() == (1 << 0));
    gameState.m1D30_partyMemberBitField = ACTIVE | RESERVE;
    file.code[file.entries[5][0] + 3] = 0x26; /* wait */
    CHECK(pcFieldPartyChangeMask() == (1 << 0) && pcFieldPartyChangeAvailable());
    CHECK(pcFieldPartyChangeRequest());
    checkChoice((u8[]){ 10, 3, 0 }, 1);
    checkChoice((u8[]){ 10, 3, 2 }, 0);
    CHECK(pcFieldPartyChangeReturn()); /* neither choice consumed the request */
    g_menuIdToOpen = EMPTY;
    room.actors[4].m4_pVramSpriteSheet = NULL;
    CHECK(!pcFieldPartyChangeMask());
    room.actors[4].m4_pVramSpriteSheet = &room.sprites[4];
    file.code[file.entries[4][0] + 2] = 0; /* variable binding */
    CHECK(!pcFieldPartyChangeMask() && !pcFieldPartyChangeAvailable());
    CHECK(!pcFieldPartyChangeRequest() && g_menuIdToOpen == EMPTY);
    CHECK(!calls.entered && !calls.reads && !calls.sprites);
    file.entries[4][0] = sizeof file.code - 3;
    memcpy(file.code + file.entries[4][0], (u8[]){ 0x16, 0, 0x80 }, 3); /* no STOP before padding */
    CHECK(!pcFieldPartyChangeRequest() && g_menuIdToOpen == EMPTY);
    /* The last real byte may be STOP, the first padding byte may not. */
    file.entries[4][0] = sizeof file.code - 4;
    memcpy(file.code + file.entries[4][0], (u8[]){ 0x16, 0, 0x80, 0 }, 4);
    CHECK(pcFieldPartyChangeMask() == 1);
    pcFieldPartyScriptSize(0); /* old state, alignment unknown */
    CHECK(!pcFieldPartyChangeMask());
    pcFieldPartyScriptSize(getAllocationSize((HeapBlock*)file.mask)); /* includes spare space */
    CHECK(!pcFieldPartyChangeMask());
    pcFieldPartyScriptSize(0x84 + sizeof file.entries + sizeof file.code);
    file.entries[4][0] = 0xFFFF;
    CHECK(!pcFieldPartyChangeRequest() && g_menuIdToOpen == EMPTY);

    /* Replay all admitted setup instructions in the game VM. The player
     * keeps running, so its own entry can contain a wait. */
    prepareMenu();
    const u8 tail[] = { 0xFE, 0x0D, 2, 0x80, 0x1F, 0x53, 0x20, 0x6C, 0x80, 0x22, 0x2A, 0xFF, 0 };
    int pc = file.entries[5][0] + 8; /* after the binding and bounding volume */
    memcpy(file.code + pc, tail, sizeof tail);
    file.code[file.entries[1][0] + 3] = 0x26;
    static const u8 replaceFollower[] = { 10, 3, 2 };
    selection = replaceFollower;
    changeParty = 1;
    CHECK(pcFieldPartyChangeRequest());
    openFieldMenu();
    CHECK(!swapped(0, -1));
    CHECK(room.scripts[5].mCC_scriptPC == pc + sizeof tail - 1);
    CHECK(room.scripts[5].m80_dialogPortrait == 2);
    CHECK((room.scripts[5].m4_flags & 0x3F) == 0x2B);
    CHECK((room.scripts[5].m0_fieldScriptFlags & 0x802003C) == 0x8020034);
    CHECK(room.scripts[5].mE8_currentAnimationId == 0xFF);
    return 0;
}

static int consecutiveSwaps(void) {
    static const u8 first[] = { 3, 6, EMPTY }, second[] = { 3, 10, EMPTY };
    prepareMenu();
    room.scripts[1].m134_x7 = 1;
    room.scripts[1].m110_modelRotation2 = rotation;
    room.scripts[1].m12C_xC = 1;
    room.scripts[1].m114_movementBoundingZone = zone;
    room.scripts[3].m124_special2dAnimationId = 12;
    room.scripts[3].m120_special2dAnimation = animation;
    room.scripts[3].m76_timeScale = 0x180;
    room.scripts[3].mE8_currentAnimationId = 2;
    selection = first;
    changeParty = 1;
    CHECK(pcFieldPartyChangeRequest());
    openFieldMenu();
    CHECK(!swapped(0, -1));
    CHECK(released[0] == 1 && released[1] == 1 && !released[2]);
    CHECK(room.sprites[3].m4C_specialAnimation == animation && room.sprites[3].mAC_x7_timeScale == 0x180);
    CHECK(room.scripts[3].mE8_currentAnimationId == 0);

    /* Keep playing with two members. Rejoin the old leader as a follower. */
    memset(&calls, 0, sizeof calls);
    gameState.m22B1_isOnGear[2] = 1; /* unused slot */
    selection = second;
    CHECK(pcFieldPartyChangeRequest());
    openFieldMenu();
    CHECK(!restoredInterpreter(-1));
    CHECK(released[0] == 1 && released[1] == 1 && released[2] == 1);
    CHECK(g_playerControlledActor == 2 && op9DVar1.m1BA_actorCameraTracked == 2);
    CHECK(partyFieldActorIds[0] == 2 && partyFieldActorIds[1] == 1 && partyFieldActorIds[2] == EMPTY);
    CHECK(calls.reads == 2 && calls.decompressed == 2 && loaded[0] == 8 && loaded[1] == 15 && !loaded[2]);
    CHECK(!(room.actors[1].m58_flags & 0x20) && (room.actors[3].m58_flags & 0x20));
    CHECK((room.scripts[1].m0_fieldScriptFlags & 0x4481) == 0x480);
    CHECK(room.scripts[1].m20_position.vx == 1234 && room.scripts[1].m106_currentRotation == 456);
    CHECK(room.bundles[1] == partyCharacterBuffers[1] && room.scripts[1].m127_vramSlot == 1);
    for (int i = 0; i < 3; i++) {
        CHECK(currentParty[i] == second[i] && asyncPartyCharacterLoadingTable[i] == second[i]);
        CHECK(!gameState.m22B1_isOnGear[i] && !partyGearSwitchFlags[i]);
    }
    return 0;
}

static int refusedSwaps(void) {
    static const u8 invalid[][3] = {
        { EMPTY, EMPTY, EMPTY }, { 10, EMPTY, 0 }, { 10, 0, 0 }, { 10, 3, 11 }, { 10, 3, 1 },
    };
    enum { MISSING, LOCK_LEAVE, LOCK_JOIN, MASK, WAIT, VARIABLE, INVALID };
    for (unsigned n = 0; n < INVALID + sizeof invalid / sizeof invalid[0]; n++) {
        prepareMenu();
        changeParty = 1;
        expectRefusal = 1;
        switch (n) {
        case MISSING: file.code[file.entries[5][0]] = 0; break;
        case LOCK_LEAVE: gameState.m2318_partyFrameLock = 1 << 6; break;
        case LOCK_JOIN: gameState.m2318_partyFrameLock = 1 << 2; break;
        case MASK: gameState.m1D32_partyFrameMask &= ~(1 << 2); break;
        case WAIT: file.code[file.entries[5][0] + 3] = 0x26; break;
        case VARIABLE: file.code[file.entries[5][0] + 2] = 0; break;
        default: selection = invalid[n - INVALID]; break;
        }
        PartyRoom before = room;
        CHECK(pcFieldPartyChangeRequest());
        openFieldMenu();
        CHECK(!returnedToField(0, 0));
        CHECK(!restoredInterpreter(-1));
        CHECK(!calls.sprites && !memcmp(&before, &room, sizeof room));
        CHECK(g_playerControlledActor == 1 && op9DVar1.m1BA_actorCameraTracked == 1);
        for (int i = 0; i < 3; i++) {
            CHECK(partyFieldActorIds[i] == i + 1 && partyToFollowStructMapping[i] == 13 + i);
        }
        gameState.m1D32_partyFrameMask = 0xFFFF;
    }
    /* The second allocation or read fails after the first file was staged. */
    for (int read = 0; read <= 1; read++) {
        prepareMenu();
        PartyRoom before = room;
        if (read) failFile = 2 + 5;
        else failAllocation = 2;
        changeParty = 1;
        CHECK(pcFieldPartyChangeRequest());
        openFieldMenu();
        CHECK(!memcmp(&before, &room, sizeof room) && !calls.sprites);
        CHECK(!memcmp(gameState.m1D34_currentParty, openingParty, sizeof openingParty));
        CHECK(!memcmp(asyncPartyCharacterLoadingTable, oldFiles, sizeof oldFiles));
        CHECK(calls.reads == 3 + read && calls.decompressed == 2 && loaded[0] == 12 && !loaded[1] && loaded[2] == 9);
        CHECK(!restoredInterpreter(-1));
    }
    return 0;
}

static int scriptedResult(void) {
    CHECK(calls.entered == 1 && calls.updates == 1 && calls.processed == 1);
    CHECK(!calls.reads && !calls.decompressed && !calls.scripts && !calls.restores);
    CHECK(fieldChangePrevented == 0 && renderCharsDisabled == 1);
    CHECK(!memcmp(gameState.m1D34_currentParty, changedParty, sizeof changedParty));
    CHECK(g_menuIdToOpen == EMPTY && g_menuOpenCount == 0);
    CHECK(!pcResumeAt());
    return 0;
}

static int scriptedReturn(int count) {
    prepareMenu();
    file.code[file.entries[5][0] + 3] = 0x26; /* 2 would be refused in free play */
    g_menuIdToOpen = 1;
    g_menuOpenCount = count;
    CHECK(!pcFieldPartyChangeIsFreePlay());
    changeParty = 1;
    openFieldMenu();
    return scriptedResult();
}

static int resumePartyMenu(void) {
    s32 first, combo, playTime;
    CHECK(!loadPartyMenuState());
    CHECK(pcFieldResume(&first, &combo, &playTime) == 2);
    CHECK(pcResumeMenu() == PC_SAFE_SUB_PARTY);
    return 0;
}

static int freePlaySlot(void) {
    prepareMenu();
    file.code[file.entries[1][0]] = 0; /* 10 has no binding, even after a resume */
    CHECK(fieldFrame(50, 0, 0) == EMPTY);
    CHECK(fieldFrame(51, L2, L2) == EMPTY);
    pcFieldPartyChangeWait(); /* keep both a nonzero timer and a spent press in the file */
    CHECK(pcFieldPartyChangeRequest());
    changeParty = saveInMenu = 1;
    openFieldMenu();
    CHECK(!swapped(0, -1));
    CHECK(!scriptedReturn(1));

    /* Overwrite both saved locals and opening IDs, then resume inside the
     * earlier menu. Neither the current option nor the new mask applies. */
    prepareMenu();
    gameState.m1D34_currentParty[2] = currentParty[2] = EMPTY;
    CHECK(pcFieldPartyChangeRequest());
    loopMask = 0x20;
    openFieldMenu();
    CHECK(calls.loops == 0x20 && gameState.m1D34_currentParty[2] == EMPTY);
    prepareMenu();
    loopMask = 0;
    gameState.m1D34_currentParty[2] = currentParty[2] = EMPTY;
    room.scripts[1].m20_position.vx = 999;
    partyFieldActorIds[0] = EMPTY;
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "0");
    CHECK(!resumePartyMenu());
    changeParty = 1;
    openFieldMenu();
    CHECK(!swapped(1, -1));
    CHECK(!scriptedReturn(0));
    CHECK(!scriptedReturn(1)); /* OPX_56 and OPX_CF with the option off */

    /* Cancel from the same slot after the previous return consumed the request. */
    prepareMenu();
    memcpy(gameState.m1D34_currentParty, changedParty, sizeof changedParty);
    loopMask = 0;
    CHECK(!resumePartyMenu());
    openFieldMenu();
    CHECK(!returnedToField(0, 1));
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "1");
    return 0;
}

static int scriptedSlot(int count) {
    prepareMenu();
    if (count) CHECK(pcFieldPartyChangeRequest()); /* script took over a pending request */
    file.code[file.entries[5][0] + 3] = 0x26;
    g_menuIdToOpen = 1;
    g_menuOpenCount = count;
    scriptedState = saveInMenu = changeParty = 1;
    openFieldMenu();
    CHECK(!scriptedResult());
    prepareMenu();
    CHECK(!resumePartyMenu());
    scriptedState = changeParty = 1;
    openFieldMenu();
    CHECK(calls.freed == 0 && calls.allocated == 1);
    return scriptedResult();
}

static int menus(void) {
    prepareMenu();
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "0");
    CHECK(!pcFieldPartyChangeRequest() && g_menuIdToOpen == EMPTY);
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "1");
    g_menuDisabled = 1;
    CHECK(!pcFieldPartyChangeRequest() && g_menuIdToOpen == EMPTY);
    g_menuDisabled = 0;
    CHECK(!scriptedReturn(1));

    prepareMenu();
    CHECK(pcFieldPartyChangeRequest() && g_menuIdToOpen == 1 && !g_menuOpenCount);
    CHECK(!pcFieldPartyChangeRequest() && g_menuIdToOpen == 1);
    openFieldMenu(); /* cancel */
    CHECK(!returnedToField(0, 0));
    CHECK(!scriptedReturn(0)); /* even without the script counter, the origin was consumed */

    for (int convert = 0; convert <= 1; convert++) {
        partyMenuWriter(convert, 0);
        CHECK(!freePlaySlot());
        CHECK(!scriptedSlot(1));
        CHECK(!scriptedSlot(0));
    }
    partyMenuWriter(1, 1);
    CHECK(!scriptedSlot(0)); /* no counter to hide a stale request from the reader */

    /* One more field frame before the menu opens, even with no new pad
     * sample. A story change withdraws only the shortcut request. */
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "1");
    prepareMenu();
    CHECK(pcFieldPartyChangeRequest());
    pcFieldPartyChangeTick();
    CHECK(pcFieldPartyChangeIsFreePlay());
    fieldVars[0] = 182;
    pcFieldPartyChangeTick();
    CHECK(g_menuIdToOpen == EMPTY && !pcFieldPartyChangeReturn());
    prepareMenu();
    CHECK(pcFieldPartyChangeRequest());
    g_menuOpenCount = 1;
    fieldVars[0] = 182;
    pcFieldPartyChangeTick();
    CHECK(g_menuIdToOpen == 1 && !pcFieldPartyChangeReturn());
    g_menuOpenCount = 0;
    g_menuIdToOpen = EMPTY;

    /* A script takes over a pending request, and a normal menu still
     * gets its director script as well as the old files and sounds. */
    testSetEnv("XG_PARTY_CHANGE_ANYWHERE", "1");
    prepareMenu();
    CHECK(pcFieldPartyChangeRequest());
    CHECK(!scriptedReturn(1));
    prepareMenu();
    g_menuIdToOpen = 0x80;
    openFieldMenu();
    CHECK(!returnedToField(1, 0));

    /* Even a replacement menu refused before enterMenu consumes the origin. */
    prepareMenu();
    CHECK(pcFieldPartyChangeRequest());
    g_menuIdToOpen = 0x80;
    CHECK(!pcFieldPartyChangeIsFreePlay());
    checkChoice((u8[]){ 10, 3, 1 }, 1); /* another menu took over */
    g_menuDisabled = 1;
    openFieldMenu();
    CHECK(!calls.entered && !calls.freed && g_menuIdToOpen == 0x80);
    g_menuDisabled = 0;
    CHECK(!scriptedReturn(0));
    CHECK(!swapCases());
    CHECK(!borrowedSprites());
    CHECK(!roomCandidates());
    CHECK(!consecutiveSwaps());
    CHECK(!refusedSwaps());
    return 0;
}
#endif

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    char path[1200];
    snprintf(path, sizeof(path), "%s/partychange.ini", argv[1]);
    testSetEnv("XG_SETTINGS", path);
    if (!strcmp(argv[2], "write")) {
        CHECK(!pcGameplayPartyChangeAnywhereSetting());
        pcGameplaySetPartyChangeAnywhere(1);
        CHECK(pcGameplayPartyChangeAnywhere());
    } else if (!strcmp(argv[2], "read")) {
        CHECK(pcGameplayPartyChangeAnywhereSetting());
        CHECK(pcGameplayPartyChangeAnywhere());
        online = 1;
        CHECK(pcGameplayPartyChangeAnywhereSetting());
        CHECK(!pcGameplayPartyChangeAnywhere());
        online = 0;
        CHECK(pcGameplayPartyChangeAnywhere());
        pcGameplaySetPartyChangeAnywhere(0);
        CHECK(!pcGameplayPartyChangeAnywhereSetting());
    } else {
        CHECK(!pcGameplayPartyChangeAnywhereSetting());
        CHECK(!pcGameplayPartyChangeAnywhere());
#ifndef _WIN32
        CHECK(!partyMenuStateStart(argv[1]));
        int failed = eligibility() || roster() || controls(30) || controls(60) || shortcut() || shortcutAfterRelease() ||
                     shortcutNotice() || shortcutMapping() || shortcutState() || menus();
        partyMenuStateEnd();
        if (failed) return 1;
#endif
    }
    printf("party change %s: %d checks, %d failures\n", argv[2], checks, failures);
    return failures != 0;
}
