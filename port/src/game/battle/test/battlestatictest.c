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
#include "pc_modelportrait.h"
#include "pc_partylead.h"
#include "pc_perfectworks.h"
#include "pc_pwbattle.h"
#include "pc_turnorder.h"
#include "pc_wide.h"

u8 pcScratchpad[0x400];
GameState gameState;
BattleBss_800CCCE8 battleEntities;
BattleBss_800C48E8 performAttackSub3_var0;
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
static sBattleRenderStruct2 render2;
sBattleVar0* battleVar0 = &var0;
sBattleVar1* battleVar1 = &var1;
sBattleVar2* battleVar2 = &var2;
sBattleRenderStruct2* pBattleRenderStruct2 = &render2;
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
s32* pcTurnSelectVisible(void) { static s32 visible; return &visible; }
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
sBattleDialogWindow2* battleDialogWindows2[7];
sBattleTextImage itemLabelsIds[10];
u16 fontPalettes[16];
BattleSlotTicks battleSlotStatusVar0;
sLoadedMechas* battleMechas[BATTLE_MECHA_COUNT];
u8 battleConfigs[0x220];
u8 battleMusic[0x200];
u8 battleInitVar0, battleInitVar1, battleTransitionEffect, requestedBattleConfig;
s32 runningOnDTL;
u8 autoPartyMemberTurnActive, drawBattleMode1Disabled, renderBattleSceneDisabled, battleMechaVar5;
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
u8 battleSpritesDisabled, battleCameraControlSpriteActiveCount;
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
static struct {
    int session, solo, practice, story, opponent, knownOnly, beaten;
    int padReads, ports, readouts;
} info = {.story = 1};
/* The custom match a case plays: its first enemy's slot and player 2's first
 * slot; opponentHud: a party against a custom team, player 2's side shown. */
static struct CustomMatch {
    int active, mixed, teams, first, second, hudSide, opponentHud;
} custom = {.first = 3, .second = 3};
/* The names the enemy window asks for and renders. */
static struct {
    int asked, askedCount, askedOther; /* a custom team's: slots (bits), calls, calls for another string */
    int rendered, renderedCount;       /* those rendered: slots (bits), calls */
    int battle[8], battleCount;        /* the battle's strings: indices in order, calls */
    int party, partyCount;             /* gameState's: characters (bits), calls */
    int partyRendered;                 /* those rendered: characters (bits) */
    int outside;                       /* calls with an empty slot's number */
} names;
#define PARTY_MARK 0x80 /* pcVersusGameText's first byte here: this and the character */
static u8 teamNames[11];
/* What the enemy window draws since a case began. */
static struct {
    int slashes;                /* one per HP or EP readout */
    POLY_FT4 (*slash[16])[2];   /* which, in order */
    int slashX[16];             /* and where: further left the longer the maximum */
    int x, y, w, height;        /* the window's inner edges */
    int lines, lineX[24], lineY[24]; /* names, "EP" and statuses, in order */
    int moved;                  /* what goes to an edge of a wide picture */
    int whole;                  /* what a wide picture never stretches */
} drawn;
static int textWidth = 24;        /* every rendered line's */
static int namedStatuses;         /* the bits of a fighter's first status word that have a name */
static int enemyRing, mirrorPad2; /* player 2's command rings */
/* The tints asked for since a case began, and the last one's colour. */
static struct {
    int calls, color;
} tinted;
int pcArenaRosterSide(int e) { return e < custom.second ? 0 : 1; }
int pcVersusSession(void) { return info.session; }
int pcArenaMatchSolo(void) { return info.solo; }
int pcArenaPractice(void) { return info.practice; }
int pcComSide(int s) { (void)s; return 1; }
int pcComLevel(void) { return 1; }
int pcComShow(void) { return 0; }
int pcPartyLead(int place) { (void)place; return PC_LEAD_YOU; }
int pcPartyTurnPlace(void) { return -1; }
void updateCharacterBlinkingTask(u16 mask) { (void)mask; }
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
static int reachCalls, reachFighter;
static float reachMiddle, reachNearest, reachFarthest;
void pcSceneBattleReach(unsigned fighter, float middle, float nearest, float farthest) {
    reachCalls++, reachFighter = (int)fighter, reachMiddle = middle, reachNearest = nearest, reachFarthest = farthest;
}
int pcInterpolationBuilding(void) { return 0; }
int interpolationEnabled(void) { return 0; }
int pcGameplayBattle60(void) { return 0; }
static int photoDrawing;
int pcPhotoDrawing(void) { return photoDrawing; }
const char* portOption(const char* name) { (void)name; return NULL; }
int portSweepEnabled(void) { return 0; }
void portSweepLog(const char* tag, const s32* v, s32 n) { (void)tag, (void)v, (void)n; }
s32 VSync(s32 mode) { (void)mode; return 10; }
void battleSpriteEffect_18(SpriteActorCore* a, u8* args) { (void)a, (void)args; }
void playFxScreenRipple(void) {}
void createFxCircleWarp(void) {}
static int cameraMask, drewGears;
void setCameraVisibleEntities(s32 m) { cameraMask = m; }
s32 battleRenderCount;
void battlePreviewBeginFrame(void);
void battlePreviewEndFrame(void);
void battleRender(void) {
    battlePreviewBeginFrame();
    battleRenderCount++;
    drewGears = battleMechaVar5;
    battlePreviewEndFrame();
    battleRenderCount--;
}
void* allocateHeap(s32 n, s32 m) { (void)n, (void)m; return NULL; }
s32 freeHeap(void* p) { (void)p; return 0; }
Fx08Effect* createBattleStartEffect(void) { return NULL; }
void fxScreenRipple_update(TaskHeader* t) { (void)t; rippleUpdates++; }
void fxScreenRipple_draw(TaskHeader* t) { (void)t; rippleDraws++; }
s32 StoreImage(RECT* r, u32* p) { (void)r, (void)p; return 0; }
void LoadImage(RECT* r, void* p) { (void)r, (void)p; }
int pcGameplayEnemyInfo(void) { return info.story; }
int pcGameplayEnemyInfoKnown(void) { return info.knownOnly; }
u8 makeBattleTimeProgress;
u8 bBattleTickMode1;
u8 battleTickMain_var2;
s16 spriteCallback2Var4;
int ps1timeFrameRateActive(void) { return 0; }
static struct {
    int limit, always, reads, drawn, readied, logs, holds, empty;
    u16 held;
    PcTurnPicture last;
} turnOrder;
int pcGameplayTurnOrder(void) { turnOrder.reads++; return turnOrder.limit; }
int pcGameplayTurnOrderAlways(void) { return turnOrder.always; }
void pcTurnOrderLog(const PcTurnClock* c) { (void)c; turnOrder.logs++; }
s32 pcTurnOrderDraw(const PcTurnPicture* p, OTag* o, s32 odd) {
    (void)o, (void)odd;
    turnOrder.last = *p;
    if (p->hidden) {
        turnOrder.readied++;
        return 0;
    }
    turnOrder.drawn++;
    return p->shown && !turnOrder.empty;
}
void pcTurnHold(PcTurnClock* c, u16* s) { turnOrder.holds++; if (turnOrder.held) c->entry = 7, *s = turnOrder.held; }
s32 pcTurnNextWait(s32 agility, s32 penalty, s32 party) { (void)penalty, (void)party; return agility; }
static int boosterFixes;
int pcPerfectWorks(int f) { return f == PW_BOOSTER && boosterFixes; }
int pcPerfectWorksFixes(void) { return boosterFixes; }
s32 pwbAtbHasted(s32 s) { return boosterFixes && (battleEntities.m0_entities[s].m0_base.m84_statusFlags2[0] & 0x8000); }
static s32 padHeld;
int pcGameplaySelectTap(int prev, int held, int* chord) { (void)chord; return (prev & ~held & 0x100) != 0; }
s32 pcPadHeldRemapped(void) { info.padReads++; return padHeld; }
s32 pcPadHeldRemappedPort(s32 p) { info.ports |= 1 << p; return 0; }
int pcVersusOpponentHpSetting(void) { return info.opponent; }
int pcVersusPerspective(void) { return 0; }
int pcVersusInfoFirst(void) { return 3; }
int pcVersusInfoName(int s) { return s; }
int pcArenaRosterActive(void) { return custom.active; }
int pcArenaRosterMixed(void) { return custom.mixed; }
int pcArenaRosterEnemyTeams(void) { return custom.teams; }
int pcArenaRosterFirstEnemy(void) { return custom.first; }
const u8* pcArenaRosterPortrait(int slot, const u16** palette) { (void)slot, (void)palette; return NULL; }
static int snapshots;
enum { PAGE = 5, CLUT = 448 << 6 }; /* where the sprite below has its texture (320, 0) and its colours (0, 448) */
void gpuReadVramPart(u16* dst, int x, int y, int w, int h) {
    if (x <= 320 && x + w > 324 && y == 0 && h > 0) {
        snapshots++;
        dst[320 + 3] = 0x21; /* u = 12, 13: colours 1 and 2 */
        dst[320 + 4] = 1;    /* u = 16, 17: colour 1 and clear */
    }
    if (x == 0 && w > 2 && y <= 448 && y + h > 448) {
        dst[448 * 1024 + 1] = 0x4210;
        dst[448 * 1024 + 2] = 0x001F; /* the other colour */
    }
}
static struct {
    const sLoadedMechas* asked;
    s32 ready;
} models;
s32 pcModelPortrait(const sLoadedMechas* m, const u16 (*vram)[1024], u16* palette, u8* pixels, u16* cells) {
    models.asked = m;
    palette[7] = vram[448][1];
    pixels[30] = 7;
    if (cells != NULL) cells[90] = 0x8007;
    return models.ready;
}
int pcVersusHudSide(void) { return custom.hudSide; }
int pcVersusEnemyRing(void) { return enemyRing; }
int pcVersusMirrorPad2(void) { return mirrorPad2; }
int pcVersusRosterOpponentHud(void) { return custom.opponentHud; }
u8* pcVersusEnemyText(int s, int k) {
    names.asked |= 1 << s;
    names.askedCount++;
    if (k != -1) names.askedOther++;
    return &teamNames[s];
}
void pcVersusWord(u8* out, const char* s) { (void)s; out[0] = 0; }
u8* getDialogParamPointer(u8* buf, s32 idx) {
    if (buf == currentBattleSpecificStrings) { /* a name, not a status */
        if (idx >= 0x80) names.outside++; /* an empty slot's number */
        if (names.battleCount < 8) names.battle[names.battleCount] = idx;
        names.battleCount++;
    }
    return buf;
}
s32 renderString(u8* text, u16* img, s16 units, s32 flag) {
    (void)units, (void)flag;
    img[0] = 2; /* a pixel of outline at its left upper corner: one rectangle */
    for (int s = 0; s < 11; s++) {
        if (text == &teamNames[s]) names.rendered |= 1 << s, names.renderedCount++;
    }
    if (text[0] & PARTY_MARK) names.partyRendered |= 1 << (text[0] & ~PARTY_MARK);
    renderLineCalls++;
    return textWidth;
}
void setStatusEffectMessage(u8 type, u16 flag) {
    if (type == 0 && (flag & namedStatuses)) pBattleEntities->m5FC7_battleTickMain_var1 = flag;
}
void setGearStatusEffectMessage(u8 type, u16 mask) { (void)type, (void)mask; }
s32 battleSetupStringInPolyFT4Large(s32 c, POLY_FT4 (*p)[2], s16 x, s16 y) {
    (void)y;
    if (c == 0x71) { /* one slash per HP or EP readout */
        info.readouts++;
        if (drawn.slashes < 16) drawn.slash[drawn.slashes] = p, drawn.slashX[drawn.slashes] = x;
        drawn.slashes++;
    }
    return 0;
}
s32 battleSetupStringInPolyFT4Small(s32 c, POLY_FT4 (*p)[2], s16 x, s16 y) { (void)c, (void)p, (void)x, (void)y; return 0; }
void battleSetupTextPoly(POLY_FT4* p) { (void)p; }
void tintFT4(POLY_FT4* p, s32 a, s32 b, u8 c) { (void)p, (void)a, (void)b; tinted.calls++, tinted.color = c; }
void battleRenderPolyArray(POLY_FT4* p, s32 n, s32 odd) { (void)p, (void)n, (void)odd; }
void setupBattleDialogWindow(u8 idx) { (void)idx; }
void drawBattleDialogWindow(u8 idx, u16 x, u16 y, u16 w, u16 h) {
    (void)idx;
    drawn.x = (s16)x;
    drawn.y = y;
    drawn.w = w;
    drawn.height = h;
}
void pcTextureTextPrim(void* ot, void* p) {
    (void)ot;
    if (drawn.lines < 24) drawn.lineX[drawn.lines] = ((TILE*)p)->x0, drawn.lineY[drawn.lines] = ((TILE*)p)->y0;
    drawn.lines++;
}
void pcWidePrim(void* p, int dx, unsigned int flags) {
    (void)p;
    drawn.moved += dx != 0;
    drawn.whole += flags == PC_WIDE_NOEXTEND;
}
static int hudPieces;
void pcTextureClass(void* p, int cls) { (void)p; hudPieces += cls == PC_TEX_HUD; }
void pcSkipHiPrim(void* p) { (void)p; }
void pcNativeTexelPrim(void* p) { (void)p; }
static int sampledKinds, images, otherImages, hudGlyphs;
void pcBattleHudGlyphPrim(void* p) { (void)p; hudGlyphs++; }
void pcHostImagePrim(void* p, const void* rgba, int w, int h, int scale, int texClass, int dx, unsigned int flags,
                     unsigned long long rev) {
    (void)p, (void)rgba, (void)w, (void)h, (void)scale, (void)dx, (void)flags, (void)rev;
    if (texClass == PC_TEX_BATTLE_TEXT) images++;
    else otherImages++;
}
int pcPreLookSampled(int kind) { return sampledKinds >> kind & 1; }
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

int pcBestiaryKnown(int set, int type) {
    CHECK(set == 12 && type == 5);
    return info.beaten;
}

/* A party member's name, whole and with its terminator, told apart by where it is read from. */
void pcVersusGameText(u8* out, const u8* s, s32 max) {
    int character = (int)((s - gameState.m0_names[0]) / (s32)sizeof gameState.m0_names[0]);
    CHECK(character >= 0 && character < 3 && s == gameState.m0_names[character]);
    CHECK(max >= (s32)sizeof gameState.m0_names[0] - 1 && max < VERSUS_LABEL);
    names.party |= 1 << (character & 31);
    names.partyCount++;
    out[0] = (u8)(PARTY_MARK | character);
    out[1] = 0;
}

/* The box's frame is the interface's artwork all round: its sides take the look of its corners. */
static void enemyFrame(void) {
    static OTag ot[4];
    hudPieces = 0;
    frame.m5A0_cornerCount = 4;
    linkFrame(ot);
    CHECK(hudPieces == 4 + 2 * 4);
}

/* The same cached name and six digits (100/100) must change filters together, with Battle text and nothing else. */
static void enemyInfoFilters(void) {
    static const int kinds[] = {PC_TEX_BATTLE_TEXT, PC_TEX_BATTLE_HUD, PC_TEX_TEXT};
    u16 digit[HP_STRIDE * ROWS] = {1};
    itemLabelsIds[0].m0_image = itemLabelsIds[1].m0_image = digit;
    for (int mask = 0; mask < 8; mask++) {
        sampledKinds = images = otherImages = hudGlyphs = 0;
        for (int k = 0; k < 3; k++) sampledKinds |= (mask >> k & 1) << kinds[k];
        pcBattleEnemyInfo();
        CHECK(images == (mask & 1 ? 7 : 0));
        CHECK(otherImages == 0 && hudGlyphs == 0); /* the slash too */
    }
    sampledKinds = 0;
    itemLabelsIds[0].m0_image = itemLabelsIds[1].m0_image = NULL;
}

/* The same enemy has EP and a different name index in the versus view. */
static void enemyWindow(void) {
    info.session = PC_VERSUS_IN;
    info.solo = info.knownOnly = 1;
    currentBattleConfig[0] = 12;
    battleMonsterMapping[3] = 6;
    battleEntities.m0_entities[3].m0_base.m52_MaxMP = 20;
    shown = 1;
    g_playTimeInVsync += 10;
    info.padReads = info.ports = info.readouts = 0;
    info.story = 0;
    info.opponent = 1;
    pcBattleEnemyInfo();
    CHECK(!info.padReads && !info.ports && lastDrawn != g_playTimeInVsync);

    info.story = 1;
    info.opponent = 0;
    pcBattleEnemyInfo();
    CHECK(info.padReads == 1 && !info.ports && lastDrawn == g_playTimeInVsync);
    CHECK(texts[0].nameId == 6 && !info.readouts && epWidth == -1);
    info.beaten = 1;
    pcBattleEnemyInfo();
    CHECK(info.readouts == 1 && epWidth == -1);

    info.solo = info.beaten = 0;
    info.practice = 1; /* the player's own setting, including HP once beaten */
    info.padReads = info.readouts = 0;
    g_playTimeInVsync += 10;
    pcBattleEnemyInfo();
    CHECK(info.padReads == 1 && !info.ports && !info.readouts && lastDrawn == g_playTimeInVsync);
    info.beaten = 1;
    pcBattleEnemyInfo();
    CHECK(info.readouts == 1);
    info.practice = info.beaten = 0;
    info.padReads = info.readouts = 0;
    g_playTimeInVsync += 10;
    pcBattleEnemyInfo();
    CHECK(!info.padReads && !info.ports && lastDrawn != g_playTimeInVsync);
    info.story = 0;
    info.opponent = 1;
    pcBattleEnemyInfo();
    CHECK(!info.padReads && info.ports == 3 && lastDrawn == g_playTimeInVsync);
    CHECK(texts[0].nameId == 3 && info.readouts == 2 && epWidth == 24);
}

/* One press of Select, over three pictures. */
static void tapSelect(void) {
    pcBattleEnemyInfo();
    padHeld = 0x100;
    pcBattleEnemyInfo();
    padHeld = 0;
    pcBattleEnemyInfo();
}

/* The window alone, then each combination of Enemy info and the two
 * ways to show the column. Holding Select toggles just once. */
static void selectToggles(void) {
    u8 mode = currentBattleMode;

    currentBattleMode = 1;
    for (int on = 1; on <= 5; on++) {
        info.story = on & 1;
        turnOrder.limit = on > 1 ? 8 : 0;
        turnOrder.always = on >= 4;
        shown = 0;
        for (int press = 0; press <= 4; press++) {
            int window = info.story && (press & 1);
            int column = turnOrder.limit && (turnOrder.always || (press & 1));
            if (press) tapSelect();
            turnOrder.drawn = turnOrder.readied = 0;
            g_playTimeInVsync += 10;
            pcBattleEnemyInfo();
            CHECK(shown == (press & 1)); /* old states store the Select toggle alone */
            CHECK(pcBattleSelectShown() == (window || column));
            CHECK(turnOrder.drawn == column);
            CHECK(turnOrder.readied == (turnOrder.limit && !column)); /* closed: only the pictures get ready */
            CHECK((lastDrawn == g_playTimeInVsync) == window);
        }
    }
    /* States made while the toggle also carried the visible bit. */
    for (int saved = 2; saved <= 3; saved++) {
        shown = saved;
        pcBattleEnemyInfo();
        CHECK(shown == (saved & 1) && pcBattleSelectShown());
        tapSelect();
        CHECK(shown == !(saved & 1));
    }
    turnOrder.always = turnOrder.readied = 0; /* closed, and before the first turn: nothing yet */
    shown = 0;
    makeBattleTimeProgress = 1;
    pcBattleEnemyInfo();
    CHECK(!turnOrder.readied);
    makeBattleTimeProgress = 0;
    turnOrder.always = 1;
    /* Always alone, including the first picture of an opening list. */
    var1.mB8_isDialogWindowInitialized2[2] = 1;
    pcBattleEnemyInfo();
    CHECK(!pcBattleSelectShown());
    var1.mB8_isDialogWindowInitialized2[2] = 0;
    var1.mC9_dialog = 1;
    pcBattleEnemyInfo();
    CHECK(!pcBattleSelectShown());
    var1.mC9_dialog = 0;
    pcBattleEnemyInfo();
    CHECK(pcBattleSelectShown());
    drawBattleMode1Disabled = 1;
    CHECK(!pcBattleSelectShown());
    drawBattleMode1Disabled = 0;
    currentBattleMode = 2;
    CHECK(!pcBattleSelectShown());
    currentBattleMode = 1;
    info.story = turnOrder.limit = turnOrder.always = 0;
    shown = 0;
    tapSelect();
    CHECK(!pcBattleSelectShown()); /* both off: Select is the game's alone */
    currentBattleMode = mode;
}

/* Two sprites in a single read, then a replacement and a new battle with the window off. */
static void orderPortraits(void) {
    SubSprite part = {.m4_texcoordX = 12, .m6_width = 1, .m7_height = 1, .mA_tpage = PAGE, .mC_clut = CLUT};
    SpriteObject object = {.m30_subSprites = &part};
    SpriteVramData vram = {0};
    SpriteActorCore sprite = {.m20_object = &object, .m24_vramData = &vram, .m3C_x0_type = 1};
    PcTurnPortrait pictures[PC_TURN_SLOTS] = {0};
    SpriteActorCore** actors = battleBssBlock.m8C8C_spriteActorCores;
    SpriteActorCore* saved3 = actors[3];
    SpriteActorCore* saved4 = actors[4];
    u8 filled = isBattleSlotFilled.m0_isBattleSlotFilled[4];

    isBattleSlotFilled.m0_isBattleSlotFilled[4] = 1;
    actors[3] = actors[4] = &sprite;
    sprite.m40_draw.bits.x2_subSpriteCount = 1;
    CHECK((turnOrder.last.fresh & 0x18) == 0x18 && !snapshots);
    CHECK(turnOrder.last.capture(0x18, pictures) == 0x18 && snapshots == 1);
    CHECK(pictures[3].pixels[25] == 1 && pictures[3].palette[1] == 0x4210 && pictures[4].pixels[25] == 1);
    part.m6_width = 2; /* the stored portrait faces left */
    CHECK(turnOrder.last.capture(8, pictures) == 8 && snapshots == 2);
    CHECK(pictures[3].palette[pictures[3].pixels[10 * 24 + 1]] == 0x001F);
    CHECK(pictures[3].palette[pictures[3].pixels[10 * 24 + 22]] == 0x4210);
    sprite.mAC_x3 = 1; /* a frame with its own mirror bit */
    CHECK(turnOrder.last.capture(8, pictures) == 8 && snapshots == 3);
    CHECK(pictures[3].palette[pictures[3].pixels[10 * 24 + 1]] == 0x4210);
    CHECK(pictures[3].palette[pictures[3].pixels[10 * 24 + 22]] == 0x001F);
    part.m6_width = 0;
    CHECK(!captureRosterPortraits(0x18, NULL) && snapshots == 3); /* the team's boxes keep ready pictures */
    pictures[3].pixels = NULL;
    CHECK(turnOrder.last.capture(8, pictures) == 8 && snapshots == 4 && !pictures[3].pixels);
    pcBattleEnemyInfo();
    CHECK(!(turnOrder.last.fresh & 0x18));
    memset(rosterSpritePortrait, 0, sizeof rosterSpritePortrait); /* a fresh battle overlay */
    pcBattleEnemyInfo();
    CHECK((turnOrder.last.fresh & 0x18) == 0x18);
    /* Half-empty source: the arena keeps the original rectangle, the order
     * fits its ink to the square and keeps the outer pixel transparent. */
    sprite.mAC_x3 = 0;
    part.m6_width = 2;
    part.m4_texcoordX = 16;
    CHECK(captureRosterPortraits(8, NULL) == 8);
    CHECK(rosterSpritePortrait[0].pixels[6 * 24 + 1] && !rosterSpritePortrait[0].pixels[6 * 24 + 22]);
    CHECK(turnOrder.last.capture(8, pictures) == 8);
    for (int i = 0; i < 24 * 24; i++) {
        int edge = i % 24 == 0 || i % 24 == 23 || i / 24 == 0 || i / 24 == 23;
        CHECK(pictures[3].pixels[i] == !edge);
    }
    /* A thin tail as long as the body should not halve the picture. */
    u16 flat[24 * 24] = {0};
    for (int y = 8; y < 16; y++) {
        for (int x = 2; x < 12; x++) flat[y * 24 + x] = 1;
    }
    for (int x = 12; x < 23; x++) flat[12 * 24 + x] = 2;
    frameOrderSprite(flat);
    CHECK(flat[5 * 24 + 2] == 1 && flat[17 * 24 + 19] == 1);
    CHECK(flat[11 * 24 + 22] == 2 && !flat[11 * 24 + 23]);
    isBattleSlotFilled.m0_isBattleSlotFilled[4] = filled;
    actors[3] = saved3;
    actors[4] = saved4;
}

/* The finer picture's cells come with the small one, for one slot a call: a sprite's whole outline looking the same
 * way, forty cells long, in the middle. */
static void finerPortraits(void) {
    enum { FINE = PC_TURN_FINE };
    static u16 cells[FINE * FINE];
    SubSprite part = {.m4_texcoordX = 12, .m6_width = 2, .m7_height = 1, .mA_tpage = PAGE, .mC_clut = CLUT};
    SpriteObject object = {.m30_subSprites = &part};
    SpriteVramData vram = {0};
    SpriteActorCore sprite = {.m20_object = &object, .m24_vramData = &vram, .m3C_x0_type = 1};
    sLoadedMechas gear = {0};
    PcTurnPortrait pictures[PC_TURN_SLOTS] = {0};
    SpriteActorCore** actors = battleBssBlock.m8C8C_spriteActorCores;
    SpriteActorCore* saved3 = actors[3];
    SpriteActorCore* saved4 = actors[4];
    u8 filled = isBattleSlotFilled.m0_isBattleSlotFilled[4];
    u8 small[24 * 24];
    s32 i;

    isBattleSlotFilled.m0_isBattleSlotFilled[4] = 1;
    actors[3] = actors[4] = &sprite;
    sprite.m40_draw.bits.x2_subSpriteCount = 1;
    memset(rosterSpritePortrait, 0, sizeof rosterSpritePortrait);
    CHECK(captureRosterPortraits(8, pictures) == 8);
    memcpy(small, pictures[3].pixels, sizeof small);
    pictures[3].cells = pictures[4].cells = cells;
    CHECK(captureRosterPortraits(0x10, pictures) == 0x18 && pictures[3].cells == cells && !pictures[4].cells);
    CHECK(!memcmp(small, pictures[3].pixels, sizeof small) && pictures[4].pixels);
    for (i = 0; i < FINE * FINE; i++) {
        s32 x = i % FINE, y = i / FINE;
        s32 inside = x >= 4 && x < FINE - 4 && y >= FINE / 2 - 10 && y < FINE / 2 + 10; /* twice as wide as high */

        CHECK(cells[i] == (!inside ? 0 : x < FINE / 2 ? 0x801F : 0xC210)); /* the second colour on the side it looks to */
    }
    part.m4_texcoordX = 16; /* its left half in ink: only that counts */
    CHECK(captureRosterPortraits(0, pictures) == 8 && pictures[3].cells == cells);
    for (i = 0; i < FINE * FINE; i++) {
        s32 x = i % FINE, y = i / FINE;

        CHECK(cells[i] == (x >= 4 && x < FINE - 4 && y >= 4 && y < FINE - 4 ? 0xC210 : 0));
    }
    part.m6_width = 8; /* an eighth of it: no larger than a pixel of the drawn one for a cell, so it has no holes */
    CHECK(captureRosterPortraits(0, pictures) == 8 && pictures[3].cells == cells);
    for (i = 0; i < FINE * FINE; i++) {
        s32 x = i % FINE - FINE / 2, y = i / FINE - FINE / 2;

        CHECK((x >= -11 && x < 11 && y >= -11 && y < 11) == (cells[i] != 0));
    }
    part.m4_texcoordX = 11; /* half-covered cells along its edges are no paler, only the middle ones mix */
    part.m6_width = 3;
    CHECK(captureRosterPortraits(0, pictures) == 8 && pictures[3].cells == cells);
    for (i = 0; i < FINE * FINE; i++) {
        s32 x = i % FINE;

        CHECK(!cells[i] || cells[i] == (x < FINE / 2 ? 0x801F : 0xC210) || x == FINE / 2 - 1 || x == FINE / 2);
    }
    part.m4_texcoordX = 12;
    part.m6_width = 2;
    pictures[3].cells = NULL;
    pictures[4].cells = cells;
    CHECK(captureRosterPortraits(0, pictures) == 0x10 && pictures[4].cells == cells);
    pictures[3].cells = cells;
    part.m6_width = 0; /* empty: it was tried */
    CHECK(captureRosterPortraits(0, pictures) == 8 && !pictures[3].cells);
    CHECK(captureRosterPortraits(0, pictures) == 0x10 && !pictures[4].cells);
    CHECK(!captureRosterPortraits(0, pictures));

    battleMechas[4] = &gear; /* a sprite's small one and a model's, the finer one is the model's */
    part.m6_width = 2;
    models.ready = 1;
    pictures[4].cells = cells;
    CHECK(captureRosterPortraits(8, pictures) == 0x18 && pictures[4].cells == cells && cells[90] == 0x8007);
    battleMechas[4] = NULL;
    memset(rosterSpritePortrait, 0, sizeof rosterSpritePortrait);
    isBattleSlotFilled.m0_isBattleSlotFilled[4] = filled;
    actors[3] = saved3;
    actors[4] = saved4;
}

/* An enemy that is a 3D model has its picture from there, one a call. A team's boxes never ask for one. */
static void modelPortraits(void) {
    sLoadedMechas gears[2] = {0};
    PcTurnPortrait pictures[PC_TURN_SLOTS] = {0};
    SpriteActorCore* saved = battleBssBlock.m8C8C_spriteActorCores[3];
    u8 filled = isBattleSlotFilled.m0_isBattleSlotFilled[4];
    int reads = snapshots;

    isBattleSlotFilled.m0_isBattleSlotFilled[4] = 1;
    battleBssBlock.m8C8C_spriteActorCores[3] = NULL;
    battleMechas[3] = &gears[0];
    battleMechas[4] = &gears[1];
    CHECK(!captureRosterPortraits(8, NULL) && !models.asked && snapshots == reads);
    models.ready = 1;
    CHECK(captureRosterPortraits(0x18, pictures) == 8 && models.asked == &gears[0] && snapshots == reads + 1);
    CHECK(pictures[3].pixels[30] == 7 && pictures[3].palette[7] == 0x4210 && pictures[3].size == PC_TURN_PICTURE);
    CHECK(!pictures[4].pixels && !rosterSpritePortrait[1].tried && !rosterSpritePortrait[0].ready);
    CHECK(captureRosterPortraits(0x10, pictures) == 0x10 && models.asked == &gears[1] && pictures[4].pixels[30] == 7);
    models.ready = 0; /* nothing to draw: it was tried, there is no picture */
    pictures[3].pixels = NULL;
    CHECK(captureRosterPortraits(8, pictures) == 8 && !pictures[3].pixels);
    battleMechas[3] = battleMechas[4] = NULL;
    battleBssBlock.m8C8C_spriteActorCores[3] = saved;
    isBattleSlotFilled.m0_isBattleSlotFilled[4] = filled;
}

static int inOrder(s32 slot) {
    PcTurnClock clock;

    pcTurnClockRead(&clock);
    return pcTurnShown(&clock) >> slot & 1;
}

/* Who stands in the order: whoever takes turns and can be seen, with a name or without one. */
static void whoIsInOrder(void) {
    PcTurnClock clock;
    sBattleEntity* e = &battleEntities.m0_entities[4];
    u8* hidden = &battleVisualEntities[4].m3_hidden;
    const sBattleEntity saved = *e;
    const u8 filled = isBattleSlotFilled.m0_isBattleSlotFilled[4];
    sMechaBone root = {0};
    sLoadedMechas model = {.m4_bones = &root, .m60_groundY = -1072};

    memset(e, 0, sizeof *e);
    e->m0_base.m4C_HP = 450;
    e->m0_base.m34_monsterFlags = 0x400; /* no name: the window leaves it out */
    isBattleSlotFilled.m0_isBattleSlotFilled[4] = 1;
    CHECK(inOrder(4) && !pcEnemyInfoListed(e, 4, 0x7F8, 1, 0, -1));
    boosterFixes = 1;
    e->m0_base.m84_statusFlags2[0] = 0x8000; /* Speed UP ends on the next turn */
    e->m15C_statusTimers[4] = 1;
    pcTurnClockRead(&clock);
    CHECK(clock.speed[4] == 2 && clock.hasteTurns[4] == 1);
    boosterFixes = 0;
    e->m0_base.m84_statusFlags2[0] = e->m15C_statusTimers[4] = 0;
    *hidden = 0x80; /* still to come on */
    CHECK(!inOrder(4));
    *hidden = 1; /* nobody can aim at it: a sprite stands there, a model as long as it is drawn and hasn't flown off */
    CHECK(inOrder(4));
    battleMechas[4] = &model;
    root.m5C_translation[1] = -1056;
    CHECK(!inOrder(4));
    model.m34_visible = 1;
    CHECK(inOrder(4));
    root.m5C_translation[1] = -2937;
    CHECK(!inOrder(4));
    *hidden = model.m34_visible = 0;
    CHECK(inOrder(4));
    battleMechas[4] = NULL;
    isEntityReadyForBattle[4] = 0xFF; /* it has left the battle, HP and all */
    CHECK(!inOrder(4));
    isEntityReadyForBattle[4] = 0;
    e->m0_base.m4C_HP = 0; /* a helper, or fallen */
    CHECK(!inOrder(4));
    battleTickMain_var2 = 4; /* but it is its turn */
    CHECK(inOrder(4));
    battleTickMain_var2 = 0;
    e->m0_base.m4C_HP = 450;
    e->m0_base.m7C_statusFlags[0] = 0x80; /* its clock stands */
    CHECK(!inOrder(4));
    e->m0_base.m7C_statusFlags[0] = 0;
    CHECK(inOrder(4));
    isBattleSlotFilled.m0_isBattleSlotFilled[4] = 0;
    CHECK(!inOrder(4));
    isBattleSlotFilled.m0_isBattleSlotFilled[4] = filled;
    *e = saved;
}

/* Who acts next (pcGameplayTurnOrder) on the same Select: apart from the window, never in a versus battle, and not
 * behind a list or a dialogue. */
static void whoActsNext(void) {
    sBattleEntity* e = battleEntities.m0_entities;
    sBattleEntity member = e[1];
    s32 filled = isBattleSlotFilled.m0_isBattleSlotFilled[1];

    memset(&names, 0, sizeof names);
    battleMonsterMapping[5] = 0x80; /* nobody stands there */
    info.session = PC_VERSUS_IN;
    info.solo = 1; /* the boss gauntlet */
    info.story = info.opponent = 0;
    memset(&turnOrder, 0, sizeof turnOrder);
    shown = 1;
    info.padReads = 0;
    pcBattleEnemyInfo();
    CHECK(turnOrder.reads && !info.padReads && !turnOrder.logs && !turnOrder.drawn); /* both off: as ever */

    turnOrder.limit = 1;
    isBattleSlotFilled.m0_isBattleSlotFilled[1] = 1;
    e[1].m0_base.m4C_HP = 5;
    e[1].m0_base.m7C_statusFlags[0] = e[1].m0_base.m7C_statusFlags[2] = 0;
    e[1].m15A_flags = 0;
    g_playTimeInVsync += 10;
    pcBattleEnemyInfo();
    CHECK(info.padReads == 1 && turnOrder.logs == 1 && turnOrder.drawn == 1 && lastDrawn != g_playTimeInVsync);
    CHECK((turnOrder.last.shown & 0xA) == 0xA && turnOrder.last.clock.who[3] == battleMonsterMapping[3]);
    CHECK(turnOrder.last.limit == 1 && turnOrder.last.after == &var0.m8908_drMode[0]);
    CHECK(turnOrder.last.portraits[1] == &var0.m818_portraits[1][var1.m83_portraitsOddOrEven]);
    performAttackSub3_var0.m2_battleRunningVar1 = 0x40; /* escaping: the battle still draws, nobody acts */
    pcBattleEnemyInfo();
    CHECK(turnOrder.logs == 1 && turnOrder.drawn == 1);
    performAttackSub3_var0.m2_battleRunningVar1 = 0;
    e[1].m0_base.m7C_statusFlags[0] = 0x80; /* a clock that stands */
    e[3].m0_base.m34_monsterFlags |= 0x400; /* the game has no name for it, and yet it stands there */
    pcBattleEnemyInfo();
    CHECK(turnOrder.drawn == 2 && (turnOrder.last.shown & 0xA) == 8);
    e[3].m0_base.m34_monsterFlags &= ~0x400;

    info.story = 1; /* and the window with it, as wide as it can be: only the column moves it from the middle */
    info.knownOnly = 0;
    textWidth = 140;
    e[3].mA4_gear.m60_hp = e[3].mA4_gear.m64_maxHp = 12000;
    e[3].m15A_flags |= 0x80;
    turnOrder.held = 0x15; /* the turn's order, as it was when it began */
    pcBattleEnemyInfo();
    CHECK(turnOrder.drawn == 3 && lastDrawn == g_playTimeInVsync);
    CHECK(turnOrder.last.shown == 0x15 && turnOrder.last.clock.entry == 7);
    turnOrder.held = 0;
    CHECK(drawn.w == 252 && drawn.x + drawn.w == 280);
    turnOrder.limit = 8;
    var1.mAD_drawGearHud = 1;
    updateTargetSelectionMarkerSub0_var0 = 8;
    pcBattleEnemyInfo();
    CHECK(drawn.x + drawn.w == 280);
    CHECK(turnOrder.last.limit == 8 && turnOrder.last.gearHud && turnOrder.last.marked == 8);
    var1.mAD_drawGearHud = updateTargetSelectionMarkerSub0_var0 = 0;
    var1.mB7_openMenuType = 1;
    pcBattleEnemyInfo();
    CHECK(2 * drawn.x + drawn.w == 320); /* no column behind a list */
    var1.mB7_openMenuType = 0;
    turnOrder.empty = 1; /* everyone hidden or unable to take a turn */
    pcBattleEnemyInfo();
    CHECK(2 * drawn.x + drawn.w == 320);
    turnOrder.empty = 0;
    e[3].m15A_flags &= ~0x80;
    textWidth = 24;
    info.story = 0;
    var1.mB0_isDialogWindowInitialized[1] = 1;
    pcBattleEnemyInfo();
    var1.mB0_isDialogWindowInitialized[1] = 0;
    shown = 0;
    pcBattleEnemyInfo();
    shown = 1;
    CHECK(turnOrder.drawn == 5 && turnOrder.logs == 8);
    fakeSandbox = 1; /* the battle viewer */
    pcBattleEnemyInfo();
    fakeSandbox = 0;
    CHECK(turnOrder.drawn == 5 && turnOrder.logs == 8);
    whoIsInOrder();
    orderPortraits();
    modelPortraits();
    finerPortraits();

    info.solo = 0; /* a versus battle */
    info.opponent = 1;
    pcBattleEnemyInfo();
    CHECK(turnOrder.drawn == 7 && turnOrder.logs == 10 && turnOrder.holds == 10); /* in every picture, shown or not */
    info.practice = 1;
    info.opponent = 0;
    e[1].m0_base.m7C_statusFlags[0] = 0;
    pcBattleEnemyInfo();
    CHECK(turnOrder.drawn == 8 && (turnOrder.last.shown & 2) && !(turnOrder.last.shown & ~7));
    info.practice = 0;
    info.solo = 1;
    info.opponent = 0;
    selectToggles();
    shown = 1;
    CHECK(!names.outside);
    e[1] = member;
    isBattleSlotFilled.m0_isBattleSlotFilled[1] = filled;
}

/* The window's next frame (after 1 vsync) or its first in another battle
 * (after 10), its names counted afresh. */
static void nameFrame(int vsyncs) {
    memset(&names, 0, sizeof names);
    renderLineCalls = 0;
    g_playTimeInVsync += vsyncs;
    pcBattleEnemyInfo();
}

static void rideGear(int slot, int in) {
    sBattleEntity* e = &battleEntities.m0_entities[slot];
    e->mA4_gear.m60_hp = e->mA4_gear.m64_maxHp = in ? 500 : 0;
    e->m15A_flags = in ? e->m15A_flags | 0x80 : e->m15A_flags & ~0x80;
}

static void fillSlots(int last) {
    for (int s = 3; s < 11; s++) {
        isBattleSlotFilled.m0_isBattleSlotFilled[s] = s <= last;
        battleEntities.m0_entities[s].m0_base.m4C_HP = battleEntities.m0_entities[s].m0_base.m4E_MaxHP = 100;
    }
}

/* A custom team's fighters are named from their own banks, on foot and in a
 * Gear; every other fighter from the battle's strings. */
static void enemyNames(void) {
    static u8 messages[4];
    u8* savedMessages = battleAttackNameStrings;
    battleAttackNameStrings = messages; /* apart from the names' strings */
    info.session = PC_VERSUS_IN;
    info.solo = info.story = 0;
    info.opponent = 1;

    /* A party against a custom team. */
    custom = (struct CustomMatch){.active = 1, .first = 3, .second = 3};
    fillSlots(4);
    nameFrame(10);
    CHECK(names.asked == (1 << 3 | 1 << 4) && names.askedCount == 2 && !names.askedOther);
    CHECK(names.rendered == (1 << 3 | 1 << 4) && names.renderedCount == 2 && !names.battleCount);
    nameFrame(1);
    CHECK(!renderLineCalls);

    /* Slot 3 into its Gear, then out: another name each time, rendered once. */
    for (int in = 1; in >= 0; in--) {
        rideGear(3, in);
        nameFrame(1);
        CHECK(names.asked == 1 << 3 && names.rendered == 1 << 3 && names.renderedCount == 1);
        CHECK(!names.askedOther && !names.battleCount);
        nameFrame(1);
        CHECK(!renderLineCalls);
    }

    /* Enemy teams: the side this screen does not show. */
    custom = (struct CustomMatch){.active = 1, .teams = 1, .first = 3, .second = 5};
    fillSlots(6);
    nameFrame(10);
    CHECK(names.asked == (1 << 5 | 1 << 6) && names.renderedCount == 2 && !names.askedOther && !names.battleCount);
    custom.hudSide = 1;
    nameFrame(10);
    CHECK(names.asked == (1 << 3 | 1 << 4) && names.renderedCount == 2 && !names.askedOther && !names.battleCount);

    /* Mixed: player 2's party in slots 3 and 4, its first enemy in slot 5. */
    custom = (struct CustomMatch){.active = 1, .mixed = 1, .first = 5, .second = 3};
    fillSlots(5);
    nameFrame(10);
    CHECK(names.battleCount == 2 && names.battle[0] == 3 && names.battle[1] == 4);
    CHECK(names.asked == 1 << 5 && names.rendered == 1 << 5 && names.renderedCount == 1 && !names.askedOther);

    /* Stock versus, on foot and in a Gear: the same string. */
    custom = (struct CustomMatch){.first = 3, .second = 3};
    fillSlots(3);
    nameFrame(10);
    CHECK(names.battleCount == 1 && names.battle[0] == 3 && !names.askedCount);
    rideGear(3, 1);
    nameFrame(1);
    CHECK(!renderLineCalls);
    nameFrame(10);
    CHECK(names.battleCount == 1 && names.battle[0] == 3 && !names.askedCount);
    rideGear(3, 0);

    /* A story battle. */
    info.session = PC_VERSUS_IDLE;
    info.story = 1;
    info.opponent = 0;
    nameFrame(10);
    CHECK(names.battleCount == 1 && names.battle[0] == 6 && !names.askedCount);

    info.session = PC_VERSUS_IN;
    info.story = 0;
    info.opponent = 1;
    battleAttackNameStrings = savedMessages;
}

/* A new battle's first frame of the window, a stock versus match's or a story
 * battle's: enemies in the first slots, the first withEp of them with EP, all
 * on foot and without a status; marked: the targets' bits. */
static void rowsFrame(int versus, int enemies, int withEp, int marked) {
    info.session = versus ? PC_VERSUS_IN : PC_VERSUS_IDLE;
    info.opponent = versus;
    info.story = !versus;
    info.solo = info.knownOnly = 0;
    custom = (struct CustomMatch){.first = 3, .second = 3};
    shown = 1;
    fillSlots(2 + enemies);
    for (int s = 3; s < 11; s++) {
        sBattleEntity* e = &battleEntities.m0_entities[s];
        rideGear(s, 0);
        e->m0_base.m50_MP = e->m0_base.m52_MaxMP = s < 3 + withEp ? 20 : 0;
        memset(e->m0_base.m7C_statusFlags, 0, sizeof e->m0_base.m7C_statusFlags);
        memset(e->m0_base.m84_statusFlags2, 0, sizeof e->m0_base.m84_statusFlags2);
    }
    updateTargetSelectionMarkerSub0_var0 = marked;
    memset(&drawn, 0, sizeof drawn);
    nameFrame(10);
    updateTargetSelectionMarkerSub0_var0 = 0;
}

/* Whether the window drew the HP of rows 0 to count - 1, each with its own EP
 * right after it where epRows has the row's bit, and nothing else. */
static int rowsDrawn(int count, int epRows) {
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (drawn.slash[n++] != &slashPolys[i]) return 0;
        if ((epRows & 1 << i) && drawn.slash[n++] != &epSlashPolys[i]) return 0;
    }
    return drawn.slashes == n;
}

/* A list too tall for the window loses EP lines from the last row up, and a
 * whole row only when no EP line is left. */
static void enemyRows(void) {
    rowsFrame(1, 5, 2, 0);
    CHECK(rowsDrawn(5, 0x3));
    CHECK(drawn.height == 68);
    rowsFrame(1, 5, 3, 0);
    CHECK(rowsDrawn(5, 0x7));
    CHECK(drawn.height == 68);
    rowsFrame(1, 5, 5, 0);
    CHECK(rowsDrawn(5, 0x1F));
    CHECK(drawn.height == 96);
    rowsFrame(1, 4, 4, 0);
    CHECK(rowsDrawn(4, 0xF));
    CHECK(drawn.height == 68);
    rowsFrame(1, 8, 8, 0);
    CHECK(rowsDrawn(8, 0x1F));
    CHECK(drawn.height == 110);

    /* The one marked target, the fifth, keeps its EP. */
    rowsFrame(1, 5, 5, 1 << 7);
    CHECK(rowsDrawn(1, 0x1));
    CHECK(drawn.height == 40);
    CHECK(names.battleCount == 1 && names.battle[0] == 7);

    /* Keep all eight names and HP even where two columns do not fit. */
    rowsFrame(0, 8, 8, 0);
    CHECK(rowsDrawn(8, 0));
    CHECK(drawn.height == 68);
    textWidth = 52;
    turnOrder.held = 8;
    for (int beside = 0; beside <= 1; beside++) {
        turnOrder.limit = beside * 8;
        rowsFrame(0, 8, 8, 0);
        CHECK(rowsDrawn(8, 0) && drawn.lines == 8);
        CHECK(drawn.y == 0x48 && drawn.height == 116);
        for (int i = 0; i < 8; i++) CHECK(drawn.lineY[i] == drawn.y + 6 + 13 * i);
    }
    turnOrder.limit = turnOrder.held = 0;
    textWidth = 24;
}

/* Whether the window stands in the middle of the picture with its bottom edge there, all of it in one place. */
static int inTheMiddle(int bottom) {
    return drawn.x + drawn.w / 2 == 160 && drawn.y + drawn.height == bottom && !drawn.moved && drawn.whole == 1;
}

/* The same picture once more, with what the case has changed since rowsFrame. */
static void again(void) {
    memset(&drawn, 0, sizeof drawn);
    nameFrame(1);
}

/* Fighter s has these of its named statuses (bits). */
static void giveStatuses(int s, int bits) {
    battleEntities.m0_entities[s].m0_base.m7C_statusFlags[0] = bits;
}

/* In the middle of every picture, in slot order down the first column and then the second. */
static void windowPlace(void) {
    static const int views[] = {0, 56, 120}; /* 4:3, 16:9, 21:9 */

    for (int v = 0; v < 3; v++) {
        pcWideView = views[v];
        rowsFrame(0, 5, 0, 1 << 6); /* one marked target */
        CHECK(inTheMiddle(0xBC) && drawn.w == 104 && drawn.height == 26 && rowsDrawn(1, 0));
        for (int n = 1; n <= 5; n++) {
            int high = (n + 1) / 2;
            rowsFrame(0, n, 0, 0);
            CHECK(inTheMiddle(0xBC) && drawn.height == 12 + 14 * high && drawn.w == (high < n ? 208 : 104));
            CHECK(rowsDrawn(n, 0) && drawn.lines == n);
            for (int i = 0; i < n; i++) {
                int second = i >= high;
                CHECK(drawn.lineX[i] == drawn.x + 8 + 104 * second);
                CHECK(drawn.lineY[i] == drawn.y + 6 + 14 * (i - high * second));
                CHECK(drawn.slashX[i] == drawn.lineX[i] + 24 + 8 + 24 + 4);
            }
        }
    }

    /* Two columns only where both fit in the middle: beside the column of who acts next, and without it. */
    pcWideView = 0;
    turnOrder.held = 8;
    for (int beside = 1; beside >= 0; beside--) {
        turnOrder.limit = beside * 8;
        for (textWidth = 30; textWidth <= 60; textWidth++) {
            int one = textWidth + 8 + 56 + 16, two = 2 * one;
            int fits = two <= (beside ? 240 : 260);
            rowsFrame(0, 4, 0, 0);
            CHECK(inTheMiddle(0xBC) && drawn.w == (fits ? two : one) && drawn.height == (fits ? 40 : 68));
        }
    }
    turnOrder.limit = turnOrder.held = 0;
    textWidth = 24;
}

/* Each enemy's statuses stand under its name. Where not all fit, whoever has the most loses the last one, and nobody
 * a name. */
static void statusLines(void) {
    namedStatuses = 0x1F;
    rowsFrame(0, 2, 0, 0);
    giveStatuses(3, 0x3);
    again();
    CHECK(inTheMiddle(0xBC) && drawn.lines == 4 && drawn.height == 50);
    CHECK(drawn.lineX[1] == drawn.lineX[0] + 8 && drawn.lineY[1] == drawn.lineY[0] + 14);
    CHECK(drawn.lineX[2] == drawn.lineX[1] && drawn.lineY[2] == drawn.lineY[1] + 12);
    CHECK(drawn.lineX[3] == drawn.lineX[0] + 104 && drawn.lineY[3] == drawn.lineY[0]);
    CHECK(renderLineCalls == 2);

    /* A status wider than its row makes the window wider. */
    textWidth = 100;
    rowsFrame(0, 1, 0, 0);
    texts[0].nameWidth = 24;
    giveStatuses(3, 0x1);
    again();
    CHECK(inTheMiddle(0xBC) && drawn.w == 16 + 8 + 100);
    textWidth = 24;

    /* Four each at most, and of these twelve one each goes. */
    rowsFrame(0, 5, 0, 0);
    for (int s = 3; s < 6; s++) giveStatuses(s, 0x1F);
    again();
    CHECK(rowsDrawn(5, 0) && inTheMiddle(0xBC));
    CHECK(drawn.lines == 5 + 9 && drawn.height == 12 + 2 * (14 + 3 * 12));
    namedStatuses = 0;
}

/* What the game shows itself keeps its place. */
static void besideTheGame(void) {
    static sBattleDialogWindow up;
    static sBattleDialogWindow2 opening;
    static const struct {
        int slot, x, y, w, h;
        int bottom; /* where the window ends then, 0 when it isn't drawn */
    } windows[] = {
        {4, 0x20, 0xC8, 0xF4, 0x12, 0xBC}, /* the message line */
        {4, 0x20, 0xA1, 0xF4, 0x39, 0x95}, /* with more rows, in versus */
        {0, 0x98, 0xA8, 0x8C, 0x28, 0x9C}, /* Billy's ammunition */
        {0, 0x64, 0x4C, 0x78, 0x2C, 0xBC}, /* the question after a lost battle */
        {5, 8, 0x2A, 0x70, 0x12, 0xBC},    /* the name label */
        {0, 0x20, 0x58, 0x118, 0x78, 0},   /* items */
        {0, 0x1C, 0xA0, 0xAC, 0x38, 0},    /* ether, its first window and its second */
        {1, 0x20, 0x2C, 0x118, 0x70, 0},
        {0, 0x16, 0x5C, 0x122, 0x4C, 0},   /* deathblows */
        {0, 0x74, 0xA0, 0xAC, 0x38, 0},    /* a Gear's */
    };
    u8 mode = currentBattleMode;

    currentBattleMode = 1;
    for (int n = 0; n < (int)(sizeof windows / sizeof *windows); n++) {
        int slot = windows[n].slot;
        opening = (sBattleDialogWindow2){windows[n].x, windows[n].y, windows[n].w, windows[n].h, 0, 0, slot};
        up.m5A4_oddOrEven = n & 1;
        memset(up.m3C0_polyG4, 0, sizeof up.m3C0_polyG4);
        setXYWH(&up.m3C0_polyG4[n & 1], windows[n].x, windows[n].y, windows[n].w, windows[n].h);
        battleDialogWindows[slot] = &up;
        battleDialogWindows2[slot] = &opening;
        for (int growing = 0; growing < 2; growing++) {
            (growing ? var1.mB8_isDialogWindowInitialized2 : var1.mB0_isDialogWindowInitialized)[slot] = 1;
            rowsFrame(0, 1, 0, 0);
            CHECK(windows[n].bottom ? inTheMiddle(windows[n].bottom) : !drawn.height && !drawn.lines);
            CHECK(!pcBattleSelectShown() == !windows[n].bottom);
            var1.mB0_isDialogWindowInitialized[slot] = var1.mB8_isDialogWindowInitialized2[slot] = 0;
        }
        battleDialogWindows[slot] = NULL;
        battleDialogWindows2[slot] = NULL;
    }
    currentBattleMode = mode;

    /* The Deathblows a combo can still end in, one line each, the first below the window. */
    for (int listed = 0; listed <= 3; listed++) {
        render2.m5D70_count[0x10] = listed;
        var1.mA8_drawComboInput = 1;
        rowsFrame(0, 1, 0, 0);
        CHECK(inTheMiddle(listed < 2 ? 0xBC : 0xBC - 16 * (listed - 1)));
        var1.mA8_drawComboInput = 0;
        rowsFrame(0, 1, 0, 0);
        CHECK(inTheMiddle(0xBC));
    }

    /* A Gear's attack level in the lower left corner: beside it, else above it, and above that list with it. */
    var1.mC7_drawGearFuel = 1;
    turnOrder.held = 8;
    turnOrder.limit = 8;
    rowsFrame(0, 1, 0, 0);
    CHECK(inTheMiddle(0xBC));
    textWidth = 100;
    rowsFrame(0, 1, 0, 0);
    CHECK(drawn.w == 180 && drawn.x == 100 && drawn.y + drawn.height == 0xBC);
    textWidth++;
    rowsFrame(0, 1, 0, 0);
    CHECK(inTheMiddle(0xA0));
    var1.mA8_drawComboInput = 1;
    rowsFrame(0, 1, 0, 0);
    CHECK(inTheMiddle(0x9C));
    var1.mA8_drawComboInput = 0;
    pcWideView = 56;
    rowsFrame(0, 1, 0, 0);
    CHECK(inTheMiddle(0xBC));
    textWidth = 60;
    rowsFrame(0, 2, 0, 0); /* side by side the two would stand above it, and so higher */
    CHECK(inTheMiddle(0xBC) && drawn.w == 140 && drawn.height == 40);
    var1.mC7_drawGearFuel = 0;
    rowsFrame(0, 2, 0, 0);
    CHECK(inTheMiddle(0xBC) && drawn.w == 280 && drawn.height == 26);
    pcWideView = 0;
    turnOrder.limit = turnOrder.held = 0;
    textWidth = 24;

    /* The command ring, at the picture's left edge: below it where the window reaches under it. */
    namedStatuses = 0xF;
    var1.mCB_drawCommandRing = 1;
    for (int ring = 0; ring < 5; ring++) {
        /* the game's, player 2's lower one, two in a wide picture (at its edge or not), and a combo's black one */
        static const int height[] = {76, 64, 88, 76, 88};
        mirrorPad2 = ring == 1;
        pcWideView = ring == 2 || ring == 3 ? 56 : 0;
        enemyRing = ring == 3;
        var2.m2E0_isBattleMenuDisabled = ring == 4;
        rowsFrame(1, 5, 5, 0);
        giveStatuses(4, 0xF);
        updateTargetSelectionMarkerSub0_var0 = 1 << 4;
        again();
        updateTargetSelectionMarkerSub0_var0 = 0;
        CHECK(inTheMiddle(0xBC) && rowsDrawn(1, 1) && drawn.height == height[ring]);
    }
    mirrorPad2 = enemyRing = pcWideView = var1.mCB_drawCommandRing = var2.m2E0_isBattleMenuDisabled = 0;

    /* Four boxes of this screen's team stand in two lines at 4:3, in one in a wide picture. */
    for (pcWideView = 0; pcWideView <= 56; pcWideView += 56) {
        rowsFrame(1, 8, 8, 0);
        custom = (struct CustomMatch){.active = 1, .teams = 1, .first = 3, .second = 7};
        for (int s = 7; s < 11; s++) giveStatuses(s, s == 7 ? 3 : 1);
        again();
        CHECK(rowsDrawn(4, 0xF));
        CHECK(inTheMiddle(0xBC) && drawn.height == (pcWideView ? 104 : 92));
    }
    pcWideView = namedStatuses = 0;
    custom = (struct CustomMatch){.first = 3, .second = 3};
}

/* A party in slots 0 to 2 against a custom team in the first slots from 3, seen
 * by player 1 or 2: everyone on foot with HP and EP, none with a status,
 * hidden or marked. */
static void partyMatch(int team, int player) {
    info.session = PC_VERSUS_IN;
    info.opponent = 1;
    info.story = info.solo = info.knownOnly = 0;
    custom = (struct CustomMatch){.active = 1, .first = 3, .second = 3};
    custom.hudSide = custom.opponentHud = player == 2;
    shown = 1;
    fillSlots(2 + team);
    for (int s = 0; s < 11; s++) {
        sBattleEntity* e = &battleEntities.m0_entities[s];
        if (s < 3) {
            isBattleSlotFilled.m0_isBattleSlotFilled[s] = 1;
            e->m0_base.m4C_HP = e->m0_base.m4E_MaxHP = 100;
        }
        rideGear(s, 0);
        e->m0_base.m50_MP = e->m0_base.m52_MaxMP = 20;
        memset(e->m0_base.m7C_statusFlags, 0, sizeof e->m0_base.m7C_statusFlags);
        memset(e->m0_base.m84_statusFlags2, 0, sizeof e->m0_base.m84_statusFlags2);
        battleVisualEntities[s].m3_hidden = 0;
    }
    updateTargetSelectionMarkerSub0_var0 = 0;
}

static void partyFrame(int vsyncs) {
    memset(&drawn, 0, sizeof drawn);
    nameFrame(vsyncs);
}

/* Whether the last frame asked for and rendered the names of these party
 * members (bits), each once, and no other fighter's. */
static int partyNamed(int members) {
    return names.party == members && names.partyRendered == members &&
           names.partyCount == __builtin_popcount(members) && !names.askedCount && !names.battleCount;
}

/* The same for a custom team's fighters (bits by slot). */
static int teamNamed(int slots) {
    return names.asked == slots && names.rendered == slots && names.renderedCount == __builtin_popcount(slots) &&
           !names.askedOther && !names.partyCount && !names.battleCount;
}

/* A party against a custom team: player 2's window lists the party, player
 * 1's the team. */
static void partyListed(void) {
    static sBattleEntity savedEntities[3];
    static sBattleVisualEntity savedVisuals[3];
    const BattleBss_800D2DCC savedFilled = isBattleSlotFilled;
    const struct CustomMatch savedCustom = custom;
    u8 savedMapping[sizeof battleMonsterMapping];
    static u8 messages[4];
    u8* savedMessages = battleAttackNameStrings;

    memcpy(savedEntities, battleEntities.m0_entities, sizeof savedEntities);
    memcpy(savedVisuals, battleVisualEntities, sizeof savedVisuals);
    memcpy(savedMapping, battleMonsterMapping, sizeof savedMapping);
    battleAttackNameStrings = messages; /* apart from the names' strings */

    partyMatch(5, 2);
    partyFrame(10);
    CHECK(partyNamed(0x7));
    CHECK(rowsDrawn(3, 0x7));

    /* Knocked out: left out. */
    partyMatch(5, 2);
    battleEntities.m0_entities[1].m0_base.m4C_HP = 0;
    battleEntities.m0_entities[1].m0_base.m7C_statusFlags[0] = PC_ENEMY_INFO_KO;
    partyFrame(10);
    CHECK(partyNamed(1 << 0 | 1 << 2));
    CHECK(rowsDrawn(2, 0x3));

    /* In a Gear: its HP, two digits longer than on foot, and no EP. */
    partyMatch(5, 2);
    rideGear(1, 1);
    battleEntities.m0_entities[1].mA4_gear.m60_hp = battleEntities.m0_entities[1].mA4_gear.m64_maxHp = 12000;
    partyFrame(10);
    CHECK(partyNamed(0x7));
    CHECK(rowsDrawn(3, 0x5)); /* HP, EP, the Gear's HP, and beside them HP, EP */
    CHECK(drawn.slashX[2] == drawn.slashX[0] - 2 * HP_CELL);
    CHECK(drawn.slashX[3] == drawn.slashX[0] + WIN_COLUMN_GAP + 32 + WIN_GAP + 7 * HP_CELL);

    /* The one marked member. */
    partyMatch(5, 2);
    updateTargetSelectionMarkerSub0_var0 = 1 << 1;
    partyFrame(10);
    CHECK(partyNamed(1 << 1));
    CHECK(rowsDrawn(1, 0x1));

    /* One screen: the view changes with the turn, and with it every name, also
     * where slot 0 maps to the name id of slot 3. */
    battleMonsterMapping[0] = 3;
    partyMatch(3, 1);
    partyFrame(10);
    CHECK(teamNamed(1 << 3 | 1 << 4 | 1 << 5));
    for (int turn = 0; turn < 4; turn++) {
        int player = turn & 1 ? 1 : 2;
        partyMatch(3, player);
        partyFrame(1);
        CHECK(player == 2 ? partyNamed(0x7) : teamNamed(1 << 3 | 1 << 4 | 1 << 5));
        CHECK(rowsDrawn(3, 0x7));
        partyFrame(1);
        CHECK(!renderLineCalls);
        CHECK(rowsDrawn(3, 0x7));
    }

    /* Player 1's view. */
    partyMatch(2, 1);
    partyFrame(10);
    CHECK(teamNamed(1 << 3 | 1 << 4));
    CHECK(rowsDrawn(2, 0x3));

    /* A stock versus match on player 2's screen: the enemies, as on player 1's. */
    partyMatch(2, 1);
    custom = (struct CustomMatch){.first = 3, .second = 3, .hudSide = 1};
    partyFrame(10);
    CHECK(names.battleCount == 2 && names.battle[0] == 3 && names.battle[1] == 4);
    CHECK(!names.partyCount && !names.askedCount);
    CHECK(rowsDrawn(2, 0x3));

    memcpy(battleEntities.m0_entities, savedEntities, sizeof savedEntities);
    memcpy(battleVisualEntities, savedVisuals, sizeof savedVisuals);
    memcpy(battleMonsterMapping, savedMapping, sizeof savedMapping);
    isBattleSlotFilled = savedFilled;
    custom = savedCustom;
    battleAttackNameStrings = savedMessages;
}

/* The colour drawRosterHp tints the fighter in slot 3 with, or -1 for none. */
static int rosterTint(void) {
    const RosterHud hud = {0};
    memset(&tinted, 0, sizeof tinted);
    drawRosterHp(&hud, 0, 3, 0, 0, 68);
    CHECK(tinted.calls <= 1);
    return tinted.calls ? tinted.color : -1;
}

static int footTint(int hp) {
    battleEntities.m0_entities[3].m0_base.m4C_HP = hp;
    return rosterTint();
}

static int gearTint(int hp) {
    battleEntities.m0_entities[3].mA4_gear.m60_hp = hp;
    return rosterTint();
}

/* The team display's HP is red (2) up to an eighth of the maximum and yellow
 * (1) up to a quarter, by the HP it prints: a Gear's own, not its pilot's. */
static void rosterHpTint(void) {
    Readout hp;
    sBattleEntity* e = &battleEntities.m0_entities[3];
    const sBattleEntity saved = *e;

    e->m0_base.m4E_MaxHP = 800;
    e->mA4_gear.m60_hp = e->mA4_gear.m64_maxHp = 8000;
    e->m15A_flags &= ~0x80;
    CHECK(footTint(100) == 2);
    CHECK(footTint(101) == 1);
    CHECK(footTint(200) == 1);
    CHECK(footTint(201) == -1);

    e->m15A_flags |= 0x80;
    e->m0_base.m4C_HP = 800;
    CHECK(gearTint(1000) == 2);
    CHECK(gearTint(1001) == 1);
    CHECK(gearTint(2000) == 1);
    CHECK(gearTint(2001) == -1);
    CHECK(gearTint(-1) == 2); /* below 0 counts as 0 */
    e->m0_base.m4C_HP = 1;
    CHECK(gearTint(8000) == -1);

    e->mA4_gear.m60_hp = 104000;
    e->mA4_gear.m64_maxHp = 160000;
    entityHp(e, &hp);
    CHECK(hp.hpCount == 6 && hp.maxCount == 6 &&
          !memcmp(hp.digits, (u8[]){1, 0, 4, 0, 0, 0, 1, 6, 0, 0, 0, 0}, 12));
    hpDigits(0xFFFFFFFFu, 0xFFFFFFFFu, &hp);
    CHECK(hp.hpCount == 10 && hp.maxCount == 10 && hp.digits[0] == 4 && hp.digits[19] == 5);

    *e = saved;
}

/* A point through a matrix as the GTE takes it, in the open. */
static void through(const MATRIX* m, const double in[3], double out[3]) {
    for (int r = 0; r < 3; r++) out[r] = m->t[r] + (m->m[r][0] * in[0] + m->m[r][1] * in[1] + m->m[r][2] * in[2]) / 4096.0;
}

/* gearpose.c: a Gear that Photo mode turned is drawn with the game's own
 * matrices. The half steps start from the pose before the turn. */
static void photoTurnTest(void) {
    sLoadedMechas m;
    sMechaBone bone;
    memset(&m, 0, sizeof m);
    memset(&bone, 0, sizeof bone);
    m.m4_bones = &bone;
    bone.mA_numBones = 1;
    pcGearPoseField(1);
    for (int i = 0; i < 4; i++) {
        int turned = i & 1;
        photoDrawing = i >> 1;
        m.m4A_flags = turned ? PC_PHOTO_GEAR_TURNED : 0;
        memset(slots, 0, sizeof slots);
        pcGearPoseFrame();
        pcGearPoseBefore(&m, 1);
        CHECK((slots[0].kept == gearPoseFrame) == !(photoDrawing && turned));
    }
    photoDrawing = 0;
    pcGearPoseField(0);
    memset(slots, 0, sizeof slots);
}

/* gearpose.c gearReach: the depths of a drawn model's nearest and farthest
 * points, every point taken through the part, the body and the view. */
static void reachTest(void) {
    static SVECTOR arm[3] = {{0, 0, 0, 0}, {900, -40, 10, 0}, {-30, 20, 700, 0}}, shell[2] = {{0, -300, 0, 0}, {50, 60, -80, 0}};
    static sModelBlock blocks[2] = {{.m2_numVertices = 3, .m8_vertices = arm}, {.m2_numVertices = 2, .m8_vertices = shell}};
    static sModelBlock* list[2] = {&blocks[0], &blocks[1]};
    static sMechaInitVar4 model = {.m0_blocks = list, .m4_count = 2};
    static sMechaBone bones[4];
    static sLoadedMechas body, blade, loose;
    sLoadedMechas* mechas[14] = {[3] = &body, [12] = &blade, [13] = &loose};
    /* The view turned about y and tilted, the body turned about y, the arm lying across it. */
    MATRIX view = {{{3547, 0, 2048}, {-700, 3848, 1213}, {-1925, -1401, 3333}}, {30, -200, 2500}};
    bones[0].mA_numBones = 4;
    bones[0].mC_localMatrix = (MATRIX){{{2896, 0, -2896}, {0, 4096, 0}, {2896, 0, 2896}}, {400, -100, 250}};
    bones[1].m7_isEnabled = bones[2].m7_isEnabled = 1;
    bones[1].m2C_boneFinalMatrix = (MATRIX){{{0, -4096, 0}, {4096, 0, 0}, {0, 0, 4096}}, {60, -500, 90}};
    bones[2].m8_geometryId = 0xFFFF;
    bones[3].m2C_boneFinalMatrix.t[2] = 30000; /* switched off: not drawn */
    body.m0_model = blade.m0_model = loose.m0_model = &model;
    body.m1C_scale = 8192, body.m24_dimensions[0] = 600, bones[0].m4C_scale[1] = 2048;
    body.m4_bones = blade.m4_bones = loose.m4_bones = bones;
    body.m5C_attachMecha = loose.m5C_attachMecha = 0xFF;
    blade.m5C_attachMecha = 3;
    double nearest = 1e9, farthest = -1e9;
    for (int i = 0; i < 3; i++) {
        double p[3] = {arm[i].vx, arm[i].vy, arm[i].vz}, q[3];
        through(&bones[1].m2C_boneFinalMatrix, p, q);
        through(&bones[0].mC_localMatrix, q, p);
        through(&view, p, q);
        nearest = q[2] < nearest ? q[2] : nearest, farthest = q[2] > farthest ? q[2] : farthest;
    }
    double foot[3] = {400, -100 - 300, 250}, middle[3]; /* 600 tall at this size: half way up */
    through(&view, foot, middle);
    gearReach(&body, &view, -1, mechas, 14);
    CHECK(reachCalls == 1 && reachFighter == 3 && farthest - nearest > 500);
    CHECK(reachMiddle > middle[2] - 0.1 && reachMiddle < middle[2] + 0.1);
    CHECK(reachNearest > nearest - 0.1 && reachNearest < nearest + 0.1);
    CHECK(reachFarthest > farthest - 0.1 && reachFarthest < farthest + 0.1);
    /* A part of its own counts for the fighter whose bone holds it, whatever circle a state file names. */
    gearReach(&blade, &view, -1, mechas, 14);
    CHECK(reachCalls == 2 && reachFighter == 3 && reachMiddle == 0);
    body.m5C_attachMecha = 12;
    gearReach(&blade, &view, -1, mechas, 14);
    body.m5C_attachMecha = 200;
    gearReach(&blade, &view, -1, mechas, 14);
    body.m5C_attachMecha = 0xFF;
    /* Neither the scenery nor a model outside the battle's list is a fighter. */
    int before = reachCalls;
    gearReach(&loose, &view, -1, mechas, 14);
    gearReach(&loose, &view, -1, mechas, 13);
    CHECK(reachCalls == before);
    /* A part turned to the camera lies along the view: its own z is its depth. */
    bones[1].m52_billboardMode = 2;
    bones[1].m8_geometryId = 1;
    body.m1C_scale = 2048;
    gearReach(&body, &view, -1, mechas, 14);
    CHECK(reachFarthest - reachNearest > 39.9 && reachFarthest - reachNearest < 40.1);
    bones[1].m52_billboardMode = 1; /* only about the body's height */
    gearReach(&body, &view, -1, mechas, 14);
    CHECK(reachFarthest - reachNearest > 163.0 && reachFarthest - reachNearest < 163.3); /* 80 / 2 + 360 * 1401 / 4096 */
    /* No model yet, and an index past it. */
    before = reachCalls;
    bones[1].m8_geometryId = 2;
    gearReach(&body, &view, -1, mechas, 14);
    body.m0_model = NULL;
    gearReach(&body, &view, -1, mechas, 14);
    CHECK(reachCalls == before);
}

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
    reachTest();
    photoTurnTest();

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

    /* The viewer can hide a summon while its animation still drives
     * effects. A running camera sprite owns the camera until it ends. */
    {
        sLoadedMechas summon = {0};
        fakeSandbox = 1;
        previewOwned = 1;
        previewCapture = NULL;
        previewFull = previewActor = 0;
        battleBssBlock.m4_visualEntities[0].m4_isGear = 0;
        battleMechas[11] = &summon;
        battleMechaVar5 = summon.m34_visible = 1;
        cameraMask = 0;
        battleCameraControlSpriteActiveCount = 1;
        battlePreviewFrame(0);
        CHECK(summon.m34_visible == 1 && !drewGears && battleMechaVar5 == 1);
        CHECK(cameraMask == 0);
        battleCameraControlSpriteActiveCount = 0;
        battlePreviewFrame(0);
        CHECK(cameraMask == 1);
        previewFull = 1;
        cameraMask = 0;
        battlePreviewFrame(0);
        CHECK(drewGears == 1 && cameraMask == 0);
        battleMechas[11] = NULL;
        fakeSandbox = 0;
    }

    /* A turn can render its first frames directly from startJumpAnimation.
     * A sprite can also re-enable Gear drawing before a nested render. */
    {
        sLoadedMechas party = {0}, enemy = {0};
        fakeSandbox = previewOwned = 1;
        previewFull = 0;
        previewActor = 3;
        battleBssBlock.m4_visualEntities[3].m4_isGear = 0;
        battleBssBlock.m4_visualEntities[0].m4_isGear = 1;
        battleMechas[0] = &party;
        battleMechaVar5 = party.m34_visible = 1;
        battleRender();
        CHECK(!drewGears && battleMechaVar5 == 1 && party.m34_visible == 1);
        battlePreviewBeginFrame();
        battleRenderCount++;
        CHECK(!battleMechaVar5);
        battleRender();
        CHECK(!drewGears && !battleMechaVar5);
        battleMechaVar5 = 1; /* sprite command 0x57 */
        battleRender();
        CHECK(!drewGears && !battleMechaVar5);
        battlePreviewEndFrame();
        battleRenderCount--;
        CHECK(battleMechaVar5 == 1);
        battleMechaVar5 = 0;
        battleRender();
        CHECK(!drewGears && !battleMechaVar5);
        battleMechas[0] = NULL;
        battleMechas[3] = &enemy;
        previewActor = 0;
        battleBssBlock.m4_visualEntities[0].m4_isGear = 0;
        battleMechaVar5 = enemy.m34_visible = 1;
        battleRender();
        CHECK(!drewGears && battleMechaVar5 == 1 && enemy.m34_visible == 1);
        battleMechas[3] = NULL;
        fakeSandbox = 0;
    }

    /* Switching actor and then showing the full scene mid-summon must
     * leave its live animation events intact, even in a formerly empty slot. */
    {
        SpriteActorCore core = {0};
        sLoadedMechas summon = {0}, enemy = {0};
        fakeSandbox = previewOwned = 1;
        battleBssBlock.m8C8C_spriteActorCores[0] = &core;
        battleBssBlock.m8C8C_spriteActorCores[3] = &core;
        battleMechas[11] = &summon;
        summon.m34_visible = 1;
        CHECK(battlePreviewPresentation(3, 0));
        CHECK(battlePreviewPresentation(3, 1));
        CHECK(summon.m34_visible == 1);
        battleMechas[11] = NULL;
        battleMechas[3] = &enemy;
        enemy.m34_visible = 1;
        battleBssBlock.m4_visualEntities[0].m4_isGear = 1;
        CHECK(battlePreviewPresentation(0, 0));
        battleRender();
        battleRender();
        CHECK(drewGears && !enemy.m34_visible);
        CHECK(battlePreviewPresentation(0, 1));
        CHECK(enemy.m34_visible == 1);
        enemy.m34_visible = 0;
        CHECK(battlePreviewPresentation(0, 1));
        CHECK(!enemy.m34_visible);
        battleMechas[3] = NULL;
        battleBssBlock.m8C8C_spriteActorCores[0] = battleBssBlock.m8C8C_spriteActorCores[3] = NULL;
        battleBssBlock.m4_visualEntities[0].m4_isGear = 0;
        fakeSandbox = 0;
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
    enemyInfoFilters();
    enemyFrame();
    enemyWindow();
    whoActsNext();
    enemyNames();
    enemyRows();
    windowPlace();
    statusLines();
    besideTheGame();
    partyListed();
    rosterHpTint();

    printf("battlestatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
