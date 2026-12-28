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
static struct {
    int session, solo, story, opponent, knownOnly, beaten;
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
} names;
#define PARTY_MARK 0x80 /* pcVersusGameText's first byte here: this and the character */
static u8 teamNames[11];
/* What the enemy window draws since a case began. */
static struct {
    int slashes;                /* one per HP or EP readout */
    POLY_FT4 (*slash[16])[2];   /* which, in order */
    int slashX[16];             /* and where: further left the longer the maximum */
    int height;
} drawn;
/* The tints asked for since a case began, and the last one's colour. */
static struct {
    int calls, color;
} tinted;
int pcArenaRosterSide(int e) { return e < custom.second ? 0 : 1; }
int pcVersusSession(void) { return info.session; }
int pcArenaMatchSolo(void) { return info.solo; }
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
static int reachCalls, reachFighter;
static float reachMiddle, reachNearest, reachFarthest;
void pcSceneBattleReach(unsigned fighter, float middle, float nearest, float farthest) {
    reachCalls++, reachFighter = (int)fighter, reachMiddle = middle, reachNearest = nearest, reachFarthest = farthest;
}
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
int pcGameplayEnemyInfo(void) { return info.story; }
int pcGameplayEnemyInfoKnown(void) { return info.knownOnly; }
int pcGameplaySelectTap(int prev, int held, int* chord) { (void)prev, (void)held, (void)chord; return 0; }
s32 pcPadHeldRemapped(void) { info.padReads++; return 0; }
s32 pcPadHeldRemappedPort(s32 p) { info.ports |= 1 << p; return 0; }
int pcVersusOpponentHpSetting(void) { return info.opponent; }
int pcVersusPerspective(void) { return 0; }
int pcVersusInfoFirst(void) { return 3; }
int pcVersusInfoName(int s) { return s; }
int pcArenaRosterActive(void) { return custom.active; }
int pcArenaRosterMixed(void) { return custom.mixed; }
int pcArenaRosterEnemyTeams(void) { return custom.teams; }
int pcArenaRosterFirstEnemy(void) { return custom.first; }
int pcVersusHudSide(void) { return custom.hudSide; }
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
        if (names.battleCount < 8) names.battle[names.battleCount] = idx;
        names.battleCount++;
    }
    return buf;
}
s32 renderString(u8* text, u16* img, s16 units, s32 flag) {
    (void)img, (void)units, (void)flag;
    for (int s = 0; s < 11; s++) {
        if (text == &teamNames[s]) names.rendered |= 1 << s, names.renderedCount++;
    }
    if (text[0] & PARTY_MARK) names.partyRendered |= 1 << (text[0] & ~PARTY_MARK);
    renderLineCalls++;
    return 24;
}
void setStatusEffectMessage(u8 type, u16 flag) { (void)type, (void)flag; }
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
void drawBattleDialogWindow(u8 idx, u16 x, u16 y, u16 w, u16 h) { (void)idx, (void)x, (void)y, (void)w; drawn.height = h; }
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
    rowsFrame(1, 5, 2, 0); /* just fits */
    CHECK(rowsDrawn(5, 0x3));
    CHECK(drawn.height == 110);
    rowsFrame(1, 5, 3, 0);
    CHECK(rowsDrawn(5, 0x3));
    CHECK(drawn.height == 110);
    rowsFrame(1, 5, 5, 0);
    CHECK(rowsDrawn(5, 0x3));
    CHECK(drawn.height == 110);
    rowsFrame(1, 4, 4, 0);
    CHECK(rowsDrawn(4, 0x7));
    CHECK(drawn.height == 110);

    /* The one marked target, the fifth, keeps its EP. */
    rowsFrame(1, 5, 5, 1 << 7);
    CHECK(rowsDrawn(1, 0x1));
    CHECK(drawn.height == 40);
    CHECK(names.battleCount == 1 && names.battle[0] == 7);

    /* A story battle has no EP line to drop: the eighth enemy goes. */
    rowsFrame(0, 8, 8, 0);
    CHECK(rowsDrawn(7, 0));
    CHECK(drawn.height == 110);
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
    CHECK(rowsDrawn(3, 0x5)); /* HP, EP, the Gear's HP, HP, EP */
    CHECK(drawn.slashX[0] == drawn.slashX[3] && drawn.slashX[2] == drawn.slashX[0] - 2 * HP_CELL);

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

    *e = saved;
}

/* A point through a matrix as the GTE takes it, in the open. */
static void through(const MATRIX* m, const double in[3], double out[3]) {
    for (int r = 0; r < 3; r++) out[r] = m->t[r] + (m->m[r][0] * in[0] + m->m[r][1] * in[1] + m->m[r][2] * in[2]) / 4096.0;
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
    enemyWindow();
    enemyNames();
    enemyRows();
    partyListed();
    rosterHpTint();

    printf("battlestatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
