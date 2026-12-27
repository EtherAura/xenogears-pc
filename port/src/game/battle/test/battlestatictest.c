/* Battle module statics (game/battle/com.c, gearpose.c, widetest.c, preview.c, fxview.c, enemyinfo.c, and
 * game/battle_fx_screen_ripple/fxview.c): hostile saved indices, counts, and cache widths stay in bounds. */
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "gte_pc.h"
#include "main/game_state.h"
#include "main/battle.h"
#include "main/dialog.h"
#include "main/memory.h"
#include "battle/battle.h"
#include "battle_fx_screen_ripple/battle_fx_screen_ripple.h"

u8 pcScratchpad[0x400];
GameState gameState;
BattleBss_800CCCE8 battleEntities;
BattleBss_800D2DCC isBattleSlotFilled;
sBattleVisualEntity battleVisualEntities[11];
sApStruct apConfigArray[11];
sBattleItemList battleEffectBF;
BattleBss_800D2C0A D_800D2C0A;
BattleBss_800CCB04 D_800CCB04;
BattleBss_800C3EB0 battleBssBlock;
BattleBss_800CCCE8* pBattleEntities = &battleEntities;
static sBattleVar0 var0;
static sBattleVar1 var1;
static sBattleVar2 var2;
sBattleVar0* battleVar0 = &var0;
sBattleVar1* battleVar1 = &var1;
sBattleVar2* battleVar2 = &var2;
u8 targetsPerPriority[12];
u8 abilitySelectedTarget;
u16 abilityTargetBitmask;
u8 battleMenuScrollRequest;
u8* deathblowInputSequences[13];
u8* deathblowAbilityIdsByLoadout[10];
u8 gearDeathblowAbilityIds[16];
u16 party1C_InitialValues[16];
u8 battlePartyCharacterIds[3];
u8 previousNewBattleInputButton[2];
u8 currentBattleMode;
u8 currentBattleConfig[0x20];
u8* battleAttackNameStrings;
u8* currentBattleSpecificStrings;
u8 battleMonsterMapping[11];
u8 isEntityReadyForBattle[11];
u16 partyMemberSpritesOffset[9];
u16 updateTargetSelectionMarkerSub0_var0;
void* battleFont;
s32 g_playTimeInVsync;
sBattleDialogWindow* battleDialogWindows[7];
sBattleTextImage itemLabelsIds[10];
u16 fontPalettes[16];
BattleSlotTicks battleSlotStatusVar0;
sLoadedMechas* battleMechas[BATTLE_MECHA_COUNT];
u8 battleConfigs[0x220];
u8 battleMusic[0x200];
u8 battleInitVar0, battleInitVar1, battleTransitionEffect, requestedBattleConfig;
s32 runningOnDTL;
u8 autoPartyMemberTurnActive, drawBattleMode1Disabled;
s32 fieldDrawEnvsInitialized;
u16 abilityAnimationTable0[16], abilityAnimationTable1[16];
s32 battlePartyFileMapping[14][2];
s8 battleDebugSelectorGearMapping[16], battleDebugSelectorOmniGearMapping[16];
s16 startJumpAnimationVar2;
s32 allocateJumpAnimationStructVar0;
sJumpAnimationControlStruct* jumpAnimationControlStruct;
u8 battleTickMain_var0;
u16 entitiesHitInCurrentAttackBF[16];
MATRIX battleIdentityMatrix;
sMechaInitVar3 battleMechaInitVar3;
SpriteActorCore* processBattleAnimationSub0_var1;
u8 battleSpritesDisabled;
SVECTOR battleCameraEye, battleCameraAt, battleSceneRenderingMatrixOffset;
FP_VEC3 previousCameraEye2;
BattleCamera_800D309C battleCameraBlock;
s16 battleEnvTextureRectW, battleEnvTextureRectH, battleEnvTextureRectX, battleEnvTextureRectY;
s16 effectMechaEventCount, pendingEffectMechaEvents;
SVECTOR* battleTerrainVertices;
sBattleTerrainTriangle* battleTerrainTriangles;
s32 battleTerrainTriangleCount;
u8 fxScreenRippleAnimatePhase;
OTag* fxScreenRippleOT;
int pcWideView;

/* Minimal stubs for the tested entry points (GC drops unused callers). */
struct XgSandbox;
static int fakeSandbox, spyPreviewHits, spyFxHits;
struct XgSandbox* xgSandboxCurrent(void) { return fakeSandbox ? (struct XgSandbox*)&fakeSandbox : NULL; }
static void spyPreviewCapture(void* data, s32 a, s32 b) { (void)data, (void)a, (void)b; spyPreviewHits++; }
static void spyFxCapture(void* data) { (void)data; spyFxHits++; }
static s32 spyFxBounds(void* data, const void* args, s32 n) { (void)data, (void)args, (void)n; spyFxHits++; return 1; }
static s32 spyFxModel(void* data, s32 op, s32 arg) { (void)data, (void)op, (void)arg; spyFxHits++; return 1; }
static int rippleUpdates, rippleDraws, renderLineCalls;
int pcArenaRosterSide(int e) { return e < 3 ? 0 : 1; }
int pcVersusSession(void) { return 0; }
int pcComSide(int s) { (void)s; return 1; }
int pcComLevel(void) { return 1; }
int pcComShow(void) { return 0; }
int pcVersusMirrorSlot(int e) { (void)e; return 0; }
sBattle800CDD40Sub* pcVersusMirrorRows(int e, int g) { (void)e, (void)g; return NULL; }
int pcVersusPartyCanExitGear(int s) { (void)s; return 0; }
u8 pcBattleCharacter(u32 e) { return (u8)e; }
unsigned int hwVSyncCount(void) { return 0; }
void battleSoundEffect2(u8 id) { (void)id; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
s32 rand(void) { return 0; }
u16 characterIdToTargetBitmask(u8 i) { return (u16)(1u << (i & 15)); }
u16 bitmaskCharacterCheck(u16 m, u8 i) { return (u16)(m & (1u << (i & 15))); }
u16 bitmaskCharacterCheckReverse(u16 a, u8 b) { return (u16)(a & (0x8000u >> (b & 15))); }
u8 selectNewSlotByDirection(u8 i, u8 d) { (void)d; return i; }
s32 isGearComboAttackAvailable(s32 c, u8 e) { (void)c, (void)e; return 1; }
void hwClockHold(int on) { (void)on; }
void gteSave(GteState* s) { memset(s, 0, sizeof *s); }
void gteLoad(const GteState* s) { (void)s; }
s32 updateMechAnimSub1_battle(sMechaBone* b, s32 s) { (void)b, (void)s; return 0; }
s32 updateMechAnimSub2_battle(sMechaBone* b, s32 s) { (void)b, (void)s; return 0; }
s32 updateMechAnimSub1(sMechaBone* b, s32 s) { (void)b, (void)s; return 0; }
s32 updateMechAnimSub2(sMechaBone* b, s32 s) { (void)b, (void)s; return 0; }
MATRIX* MulMatrix0(MATRIX* a, MATRIX* b, MATRIX* c) { (void)a, (void)b; memset(c, 0, sizeof *c); return c; }
MATRIX* MulMatrix2(MATRIX* a, MATRIX* b) { (void)a; return b; }
MATRIX* CompMatrix(MATRIX* a, MATRIX* b, MATRIX* c) { (void)a, (void)b; memset(c, 0, sizeof *c); return c; }
int pcInterpolationHighRate(void) { return 0; }
int pcInterpolationBuilding(void) { return 0; }
int interpolationEnabled(void) { return 0; }
int pcGameplayBattle60(void) { return 0; }
const char* portOption(const char* name) { (void)name; return NULL; }
int portSweepEnabled(void) { return 0; }
void portSweepLog(const char* tag, const s32* v, s32 n) { (void)tag, (void)v, (void)n; }
s32 VSync(s32 mode) { (void)mode; return 10; }
void battleSpriteEffect_18(SpriteActorCore* a, u8* args) { (void)a, (void)args; }
void playFxScreenRipple(void) {}
void createFxCircleWarp(void) {}
void setCameraVisibleEntities(s32 m) { (void)m; }
void battleRender(void) {}
void* allocateHeap(s32 n, s32 m) { (void)n, (void)m; return NULL; }
s32 freeHeap(void* p) { (void)p; return 0; }
Fx08Effect* createBattleStartEffect(void) { return NULL; }
void fxScreenRipple_update(TaskHeader* t) { (void)t; rippleUpdates++; }
void fxScreenRipple_draw(TaskHeader* t) { (void)t; rippleDraws++; }
s32 StoreImage(RECT* r, u32* p) { (void)r, (void)p; return 0; }
void LoadImage(RECT* r, void* p) { (void)r, (void)p; }
int pcGameplayEnemyInfo(void) { return 1; }
int pcGameplayEnemyInfoKnown(void) { return 0; }
int pcGameplaySelectTap(int prev, int held, int* chord) { (void)prev, (void)held, (void)chord; return 0; }
s32 pcPadHeldRemapped(void) { return 0; }
s32 pcPadHeldRemappedPort(s32 p) { (void)p; return 0; }
int pcVersusOpponentHpSetting(void) { return 0; }
int pcVersusPerspective(void) { return 0; }
int pcVersusInfoFirst(void) { return 3; }
int pcVersusInfoName(int s) { return s; }
int pcArenaRosterMixed(void) { return 0; }
int pcArenaRosterEnemyTeams(void) { return 0; }
int pcArenaRosterFirstEnemy(void) { return 3; }
int pcVersusHudSide(void) { return 0; }
int pcVersusRosterOpponentHud(void) { return 0; }
u8* pcVersusEnemyText(int s, int k) { (void)s, (void)k; return NULL; }
void pcVersusWord(u8* out, const char* s) { (void)s; out[0] = 0; }
u8* getDialogParamPointer(u8* buf, s32 idx) { (void)idx; return buf; }
s32 renderString(u8* text, u16* img, s16 units, s32 flag) { (void)text, (void)img, (void)units, (void)flag; renderLineCalls++; return 24; }
void setStatusEffectMessage(u8 type, u16 flag) { (void)type, (void)flag; }
void setGearStatusEffectMessage(u8 type, u16 mask) { (void)type, (void)mask; }
s32 battleSetupStringInPolyFT4Large(s32 c, POLY_FT4 (*p)[2], s16 x, s16 y) { (void)c, (void)p, (void)x, (void)y; return 0; }
s32 battleSetupStringInPolyFT4Small(s32 c, POLY_FT4 (*p)[2], s16 x, s16 y) { (void)c, (void)p, (void)x, (void)y; return 0; }
void battleSetupTextPoly(POLY_FT4* p) { (void)p; }
void tintFT4(POLY_FT4* p, s32 a, s32 b, u8 c) { (void)p, (void)a, (void)b, (void)c; }
void battleRenderPolyArray(POLY_FT4* p, s32 n, s32 odd) { (void)p, (void)n, (void)odd; }
void setupBattleDialogWindow(u8 idx) { (void)idx; }
void drawBattleDialogWindow(u8 idx, u16 x, u16 y, u16 w, u16 h) { (void)idx, (void)x, (void)y, (void)w, (void)h; }
void pcTextureTextPrim(void* ot, void* p) { (void)ot, (void)p; }
void pcWidePrim(void* p, int dx, unsigned int flags) { (void)p, (void)dx, (void)flags; }
void pcTextureClass(void* p, int cls) { (void)p, (void)cls; }
void AddPrim(void* ot, void* p) { (void)ot, (void)p; }

#include "../com.c"
#define frame gearPoseFrame
#include "../gearpose.c"
#undef frame
#include "../widetest.c"
#include "../preview.c"
#include "../fxview.c"
#include "../../battle_fx_screen_ripple/fxview.c"
#include "../enemyinfo.c"

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

int main(void) {
    static u8 dummyStrings[32];
    static OTag ot[8];
    s32 i;

    /* com.c: out-of-range T.entity (> 10) and T.pressAt / T.pressCount (> 8). */
    memset(&T, 0, sizeof T);
    T.on = 1;
    T.entity = 200;
    CHECK(pcComBattleButton(B_NONE) == B_NONE);

    memset(&T, 0, sizeof T);
    T.on = 1;
    T.entity = 0;
    T.planned = 1;
    T.plan = PLAN_ATTACK;
    T.strung = 1;
    T.pressCount = 200;
    T.pressAt = 200;
    T.pending = 1;
    T.retry = 121;
    battleVar2->m2DD_currentActiveBattleMenu = M_TARGET;
    battleVar2->m2E9_targetConfirmed = 1;
    (void)stepAttack(0);
    CHECK(T.pressCount <= sizeof T.presses);

    /* Also verify T.pressAt = 200 with T.pending = 0 does not index T.presses[200]. */
    T.pending = 0;
    T.pressAt = 200;
    T.pressCount = 250;
    (void)stepAttack(0);
    CHECK(T.pressCount <= sizeof T.presses);

    /* gearpose.c: hostile slots[s].n, slot indices, and bone indices. */
    {
        MATRIX gameMat;
        sLoadedMechas m, parent;
        sMechaBone bones[2];
        memset(&gameMat, 0, sizeof gameMat);
        memset(&m, 0, sizeof m);
        memset(&parent, 0, sizeof parent);
        memset(bones, 0, sizeof bones);
        m.m4_bones = bones;
        m.m34_visible = 1;
        bones[0].mA_numBones = 100; /* > GEAR_BONES */
        slots[0].mecha = &m;
        slots[0].n = 100;
        slots[0].saved = gearPoseFrame;
        slots[0].built = gearPoseFrame;
        build(&m, 0, 0, 0, 1, 2);
        CHECK(pcGearPoseRoot(-1, &gameMat) == &gameMat);
        CHECK(pcGearPoseRoot(GEAR_SLOTS + 5, &gameMat) == &gameMat);
        CHECK(pcGearPoseFinal(0, -1, &gameMat) == &gameMat);
        CHECK(pcGearPoseFinal(0, GEAR_BONES + 5, &gameMat) == &gameMat);

        slots[1].mecha = &parent;
        slots[1].n = 100;
        slots[1].built = gearPoseFrame;
        m.m5E_attachBone = GEAR_BONES + 5;
        pcGearPoseAttach(&m, &parent);
        CHECK(slots[0].built == 0);
    }

    /* widetest.c: hostile loaded=1 with count > WIDETEST_MAX or < 0. */
    loaded = 1;
    count = 1000;
    portBattleWideTest();
    CHECK(count == 0);
    count = -50;
    portBattleWideTest();
    CHECK(count == 0);

    /* preview.c & fxview.c: forged battle.bss callbacks and flags must do nothing in a live battle (!xgSandboxCurrent). */
    {
        SpriteActorCore core;
        SpriteObject obj;
        u8 args[4] = {1, 2, 0, 0};
        memset(&core, 0, sizeof core);
        memset(&obj, 0, sizeof obj);
        core.m3C_x0_type = 1;
        core.m20_object = &obj;
        core.mAF_animationId = 7;
        fakeSandbox = 0;
        spyPreviewHits = spyFxHits = 0;

        previewOwned = 1;
        previewLoading = 1;
        previewFull = 0;
        previewAbility = 5;
        previewActor = 0;
        previewCapture = spyPreviewCapture;
        previewCaptureData = &spyPreviewHits;
        battleBssBlock.m8C50_currentRenderStruct = &battleBssBlock.mB70_renderStructs[0];
        battlePreviewBeginFrame();
        battlePreviewEndFrame();
        CHECK(spyPreviewHits == 0);
        CHECK(battlePreviewLoading() == 0);
        CHECK(battlePreviewAbility(99) == 99);
        CHECK(battlePreviewAbilityLimit(99) == 99);
        CHECK(battlePreviewHide(&core) == 0);

        fxViewEnabled = 1;
        fxViewCapture = spyFxCapture;
        fxViewBounds = spyFxBounds;
        fxViewModelCommand = spyFxModel;
        fxViewCaptureData = &spyFxHits;
        battleFxViewInitActor(&core);
        CHECK(core.mAF_animationId == 7);
        CHECK(battleFxViewCommand(&core, 0x0D, args) == 0);
        CHECK(battleFxViewCommand(&core, 0x18, args) == 0);
        CHECK(battleFxViewCommand(&core, 0x46, args) == 0);
        CHECK(battleFxViewCommand(&core, 0x54, args) == 0);
        CHECK(spyFxHits == 0);
    }

    /* preview.c: hostile previewActor (< 0 or >= 11) in extras sandbox hooks. */
    fakeSandbox = 1;
    previewCapture = NULL;
    {
        static const s32 badActors[] = {INT_MIN, -10, -1, 3, 11, 1000, INT_MAX};
        SpriteActorCore core;
        memset(&core, 0, sizeof core);
        previewOwned = 1;
        previewFull = 0;
        previewAbility = 5;
        for (i = 0; i < (s32)(sizeof badActors / sizeof badActors[0]); i++) {
            previewActor = badActors[i];
            (void)battlePreviewAbilityLimit(99);
            (void)battlePreviewHide(&core);
            battlePreviewDump();
        }
        CHECK(1);
    }

    /* fxview.c: op 0x27 with NULL m30_subSprites must not dereference NULL inside extras sandbox. */
    fxViewCapture = NULL;
    fxViewBounds = NULL;
    fxViewModelCommand = NULL;
    {
        SpriteActorCore core;
        SpriteObject obj;
        u8 args[4] = {1, 2, 0, 0};
        memset(&core, 0, sizeof core);
        memset(&obj, 0, sizeof obj);
        core.m3C_x0_type = 1;
        core.m20_object = &obj;
        core.m40_draw.bits.x2_subSpriteCount = 4;
        fxViewEnabled = 1;
        CHECK(battleFxViewCommand(&core, 0x27, args) == 1);
    }
    fakeSandbox = 0;

    /* battle_fx_screen_ripple/fxview.c: NULL viewRipple or negative viewFrames must do nothing. */
    viewRipple = NULL;
    viewFrames = 10;
    CHECK(battleFxScreenViewActive() == 0);
    battleFxScreenViewStep(ot, 0, 1);
    viewFrames = -5;
    CHECK(battleFxScreenViewActive() == 0);
    battleFxScreenViewStep(ot, 0, 1);
    CHECK(rippleUpdates == 0 && rippleDraws == 0);

    /* enemyinfo.c: hostile cached nameWidth / epWidth / lastDrawn re-render instead of overflowing. */
    D_800CCB04.m0_pCurrentBattleOT = ot;
    D_800CCB04.m30_battleOddOrEven = 0;
    battleFont = dummyStrings;
    battleAttackNameStrings = dummyStrings;
    currentBattleSpecificStrings = dummyStrings;
    isBattleSlotFilled.m0_isBattleSlotFilled[3] = 1;
    battleEntities.m0_entities[3].m0_base.m4C_HP = 100;
    battleEntities.m0_entities[3].m0_base.m4E_MaxHP = 100;
    battleMonsterMapping[3] = 1;
    shown = 1;
    g_playTimeInVsync = 100;
    lastDrawn = 100;
    texts[0].nameId = 1;
    texts[0].nameWidth = INT_MAX - 2;
    epWidth = INT_MAX - 2;
    renderLineCalls = 0;
    pcBattleEnemyInfo();
    CHECK(renderLineCalls >= 1 && texts[0].nameWidth == 24);

    lastDrawn = INT_MIN;
    pcBattleEnemyInfo();
    CHECK(lastDrawn == g_playTimeInVsync);

    printf("battlestatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
