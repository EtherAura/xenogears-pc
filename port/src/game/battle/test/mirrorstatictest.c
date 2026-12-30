/* Mirror match and party-vs-party statics (game/battle/mirror.c): hostile saved mirrorChar, p2Count, p2Layout,
 * p2Hud1.m97_apMarkCount, Billy equipment indices, and viewSwapped/hudSaved0 stay within bounds. And a revived
 * fighter of player 2's party or a custom match gets its turns again at the turn's end. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "battle/battle.h"
#include "battle_loader/battle_loader.h"

GameState gameState;
BattleBss_800CCCE8 battleEntities;
BattleBss_800D2DCC isBattleSlotFilled;
sBattleVisualEntity battleVisualEntities[11];
sApStruct apConfigArray[11];
sBattleItemList battleEffectBF;
BattleBss_800CCB04 D_800CCB04;
BattleBss_800C3EB0 battleBssBlock;
static sBattleVar0 var0;
static sBattleVar1 var1;
static sBattleVar2 var2;
sBattleVar0* battleVar0 = &var0;
sBattleVar1* battleVar1 = &var1;
sBattleVar2* battleVar2 = &var2;
u8 battleCharacters[4];
u8 battlePartyMemberCount;
u8 battlePartyLayoutType;
u8 battleMonsterMapping[11];
u8* currentBattleSpecificStrings;
u8 battleConfigs[0x220];
u8 requestedBattleConfig;
u8 battleAmmoItemIds[0x30];
u8 battleAmmoItemCounts[0x30];
u16 partyMemberSpritesOffset[9];
sBattleConfig currentBattleConfig;
u8* battleCommandsSetups[19];
u16 party1C_InitialValues[16];
u16 partySavedCommandEnabledBF[16];
sBattleScriptEntity monstersScriptsEntities[8];
sUnkMonsterStatus unknownMonsterStatus0[8];
sBattleEntity* battleGetSlotStatusSub_currentBattleEntity;
GameStateGear* battleGetSlotStatusSub_currentBattleEntityGear;
s32 battlePartyFileMapping[14][2];
u8 battleSpriteWidthPerCharacter[12];
u8 currentBattleLoaderTransitionEffect;
s16 currentEntityMaxHpCopy, currentEntityMaxHpForDisplay, currentEntityHpCopy, currentEntityHpForDisplay;
s32 currentEntityGearHpCopy, currentEntityGearMaxHpForDisplay, currentEntityGearHpForDisplay;
u8 currentEntityHpForDisplayBuffer[3], currentEntityMaxHpForDisplayBuffer[3];
u8 currentEntityGearMaxHpForDisplayBuffer[5], printIntegerToStringBattleBuffer[9];
u8 battleInputButton;
u8 previousNewBattleInputButton[2];
u8 startCharacterJumpToEnemyVar0;
sMonsterTurnDisplay previousEntityTurn;

static int primAdds;
static int connected = 1, com;
s32 isControllerConnected(s32 port) { return port == 0 || connected; }
int pcComTurnOn(void) { return com; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
unsigned int hwVSyncCount(void) { return 0; }
static int versusMirror = 1;
static int versusGears, equalRules;
int pcVersusPartyRulesSetting(void) { return equalRules; }
int pcVersusMirror(void) { return versusMirror; }
int pcVersusPartyMatch(void) { return 0; }
static int rosterActive; /* a custom match is on */
int pcArenaRosterActive(void) { return rosterActive; }
int pcArenaRosterMixed(void) { return 0; }
int pcArenaRosterCallGear(void) { return 0; }
int pcArenaRosterStartInGear(void) { return 0; }
int pcArenaMatchGear(int actions) { (void)actions; return 0; }
int pcVersusGears(void) { return versusGears; }
const u8* pcVersusPartyRecord(int side) { (void)side; return NULL; }
int pcVersusStage(u8 party[3], u8 places[3]) { (void)party, (void)places; return -1; }
int pcVersusPrivateSelection(void) { return 0; }
int pcVersusPerspective(void) { return 0; }
void pcVersusWord(u8* out, const char* s) { (void)s; out[0] = 0; }
void pcVersusGameText(u8* out, const u8* s, s32 max) { (void)s, (void)max; out[0] = 0; }
static int rosterGaugeHudClasses;
void pcTextureClass(void* p, int kind) { (void)p; if (kind == PC_TEX_HUD) rosterGaugeHudClasses++; }
void pcNativeTexelPrim(void* p) { (void)p; }
void battleRenderPolyArray(POLY_FT4* p, s32 n, s32 odd) { (void)p, (void)n, (void)odd; }
void pcBattleRenderDigits(POLY_FT4* p, s32 n, s32 odd) { (void)p, (void)n, (void)odd; }
void AddPrim(void* ot, void* p) { (void)ot, (void)p; primAdds++; }
u16 bitmaskCharacterCheck(u16 m, u8 i) { return (u16)(m & (1u << (i & 15))); }
void initPartyBattleStats(void) {}

#include "../mirror.c"

static int phase2Calls;
static unsigned int phase2GearMask;
static int applySavedGearsCalls;
static s32 savedGearHp[20];

void pcVersusApplySavedGears(const XgPartyRecord* party) {
    int i;
    (void)party;
    applySavedGearsCalls++;
    for (i = 0; i < 20; i++) gameState.m978_gears[i].m60_hp = savedGearHp[i];
}

void batteLoaderPhase2_1(void) {
    int i;
    phase2Calls++;
    phase2GearMask = 0;
    for (i = 0; i < 6; i++) {
        if (battleEntities.m0_entities[i].m15A_flags & 0x80) phase2GearMask |= 1u << i;
    }
}

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

/* A revived fighter's turns (pcVersusViewHpShown). Every slot starts marked fallen, with a wait of its own (m24)
 * and other ticks left (m3A); then the turn's end with these revive flags and these slots filled. */
#define SLOTS 0x7FF /* all eleven */
#define WAIT(i) (100 + (i) * 7)
#define TICKS(i) (1000 + (i))
static void turnEnd(u16 flags, u16 filled) {
    int i;
    for (i = 0; i < 11; i++) {
        isBattleSlotFilled.m0_isBattleSlotFilled[i] = filled >> i & 1;
        isBattleSlotFilled.m18_isEntityReadyForBattle[i] = 0xFF;
        isBattleSlotFilled.m24_battleSlotStatusVar0[i] = WAIT(i);
        isBattleSlotFilled.m3A_numTicksBeforeReady[i] = TICKS(i);
    }
    battleEffectBF.m0_flags = flags;
    pcVersusViewHpShown();
}

/* Only the slots in `back` may act again (0: waiting for the turn), the others still never. */
static int readyAre(u16 back) {
    int i;
    for (i = 0; i < 11; i++)
        if (isBattleSlotFilled.m18_isEntityReadyForBattle[i] != (back >> i & 1 ? 0 : 0xFF)) return 0;
    return 1;
}

/* Only the slots in `back` wait anew, each its own wait; the waits themselves stay. */
static int waitsAre(u16 back) {
    int i;
    for (i = 0; i < 11; i++) {
        if (isBattleSlotFilled.m3A_numTicksBeforeReady[i] != (back >> i & 1 ? WAIT(i) : TICKS(i))) return 0;
        if (isBattleSlotFilled.m24_battleSlotStatusVar0[i] != WAIT(i)) return 0;
    }
    return 1;
}

/* The flags stay as they were: applyBattleEffectBF7 clears them, after its own slots 0-2. */
#define REVIVE(flags, filled, back) do { \
        turnEnd(flags, filled); \
        CHECK(readyAre(back)); \
        CHECK(waitsAre(back)); \
        CHECK(battleEffectBF.m0_flags == (flags)); \
    } while (0)

static void reviveCases(void) {
    BattleBss_800D2DCC savedSlots = isBattleSlotFilled;
    u16 savedFlags = battleEffectBF.m0_flags;
    s32 savedMirror = mirrorOn, savedHud = p2HudReady;
    int savedRoster = rosterActive;
    u8 savedChar[3], savedDirty[3];
    int k;

    memcpy(savedChar, mirrorChar, sizeof savedChar);
    memcpy(savedDirty, p2Hud1.m7C_hpDisplayDirty, sizeof savedDirty);
    for (k = 0; k < 3; k++) mirrorChar[k] = (u8)k;

    /* a mirror match: player 2's party in slots 3-5 */
    mirrorOn = 1;
    rosterActive = 0;
    p2HudReady = 1;
    REVIVE(1 << 4, SLOTS, 1 << 4);
    REVIVE(0x38, SLOTS, 0x38);
    /* whether its status bar is built or not */
    p2HudReady = 0;
    REVIVE(1 << 4, SLOTS, 1 << 4);
    REVIVE(0x38, SLOTS, 0x38);
    p2HudReady = 1;
    /* the party's slots are applyBattleEffectBF7's */
    REVIVE(7, SLOTS, 0);
    /* nobody revived (the turn's second call too), or an item without effect */
    REVIVE(0, SLOTS, 0);
    REVIVE(0x8000, SLOTS, 0);
    /* an empty slot */
    REVIVE(1 << 4, SLOTS & ~(1 << 4), 0);
    /* a slot past player 2's party */
    REVIVE(0x7C0, SLOTS, 0);

    /* a custom match: its teams in slots 3-10 */
    mirrorOn = 0;
    rosterActive = 1;
    REVIVE(1 << 8, SLOTS, 1 << 8);
    REVIVE(0x7FF, SLOTS, 0x7F8);

    /* neither: a story battle, versus against monsters */
    rosterActive = 0;
    REVIVE(1 << 4, SLOTS, 0);
    REVIVE(0x7F8, SLOTS, 0);

    /* player 2's bar shows its numbers now as before: in a mirror match, once it is built */
    memset(p2Hud1.m7C_hpDisplayDirty, 0, sizeof savedDirty);
    turnEnd(0, SLOTS);
    CHECK(p2Hud1.m7C_hpDisplayDirty[0] == 0 && p2Hud1.m7C_hpDisplayDirty[1] == 0 && p2Hud1.m7C_hpDisplayDirty[2] == 0);
    mirrorOn = 1;
    p2HudReady = 0;
    turnEnd(1 << 4, SLOTS);
    CHECK(p2Hud1.m7C_hpDisplayDirty[0] == 0 && p2Hud1.m7C_hpDisplayDirty[1] == 0 && p2Hud1.m7C_hpDisplayDirty[2] == 0);
    p2HudReady = 1;
    turnEnd(0, SLOTS);
    CHECK(p2Hud1.m7C_hpDisplayDirty[0] == 1 && p2Hud1.m7C_hpDisplayDirty[1] == 1 && p2Hud1.m7C_hpDisplayDirty[2] == 1);

    memcpy(p2Hud1.m7C_hpDisplayDirty, savedDirty, sizeof savedDirty);
    memcpy(mirrorChar, savedChar, sizeof savedChar);
    rosterActive = savedRoster;
    p2HudReady = savedHud;
    mirrorOn = savedMirror;
    battleEffectBF.m0_flags = savedFlags;
    isBattleSlotFilled = savedSlots;
}

/* Opening ATB waits in Party vs party with Start in Gear: during batteLoaderPhase2_1(),
 * player 2's fighters that will board a working Gear must have m15A_flags & 0x80 set, then
 * cleared again until pcVersusDeployMirrorGears() boards them. Plain Mirror match, mixed
 * teams, and Start in Gear off stay untouched. */
static void gearStartWaitCases(void) {
    static u8 dummySetup[8];
    int i;

    for (i = 0; i < 19; i++) battleCommandsSetups[i] = dummySetup;

    /* Reset party-vs-party fixture: P1 slot 0 in Gear; P2 slots 3 (working Gear), 4 (no Gear), 5 (0-HP Gear). */
    memset(&battleEntities, 0, sizeof battleEntities);
    memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
    memset(&gameState, 0, sizeof gameState);
    memset(p2Record, 0, sizeof p2Record);
    memset(p2Party, 0, sizeof p2Party);
    memset(savedGearHp, 0, sizeof savedGearHp);
    savedGearHp[0] = 5000;
    savedGearHp[1] = 0;

    battleCharacters[0] = 0;
    battleCharacters[1] = 0x7F;
    battleCharacters[2] = 0x7F;
    battleEntities.m0_entities[0].m15A_flags = 0x80;
    isBattleSlotFilled.m0_isBattleSlotFilled[0] = 1;
    isBattleSlotFilled.m0_isBattleSlotFilled[3] = 1;
    isBattleSlotFilled.m0_isBattleSlotFilled[4] = 1;
    isBattleSlotFilled.m0_isBattleSlotFilled[5] = 1;

    p2Count = 3;
    p2Record[PC_PARTY_MEMBERS + 0] = 0;
    p2Record[PC_PARTY_MEMBERS + 1] = 1;
    p2Record[PC_PARTY_MEMBERS + 2] = 2;
    p2Party[0].mA0_gearNum = 0;
    p2Party[0].m56_battleCommandLoadout = 0;
    p2Party[1].mA0_gearNum = 0xFF;
    p2Party[1].m56_battleCommandLoadout = 1;
    p2Party[2].mA0_gearNum = 1;
    p2Party[2].m56_battleCommandLoadout = 2;

    /* 1. Party vs party + Start in Gear: only slot 3 boards among P2 (plus P1 slot 0), cleared afterwards. */
    mirrorOn = 1;
    partyOn = 1;
    versusMirror = 1;
    versusGears = 1;
    phase2Calls = 0;
    phase2GearMask = 0;
    applySavedGearsCalls = 0;
    pcVersusBattleLoaded();
    CHECK(applySavedGearsCalls == 1);
    CHECK(phase2Calls == 1);
    CHECK(phase2GearMask == ((1u << 0) | (1u << 3)));
    CHECK((battleEntities.m0_entities[0].m15A_flags & 0x80) != 0);
    CHECK((battleEntities.m0_entities[3].m15A_flags & 0x80) == 0);
    CHECK((battleEntities.m0_entities[4].m15A_flags & 0x80) == 0);
    CHECK((battleEntities.m0_entities[5].m15A_flags & 0x80) == 0);

    /* 2. Party vs party without Start in Gear: P2 stays on foot during batteLoaderPhase2_1(). */
    versusGears = 0;
    phase2Calls = 0;
    phase2GearMask = 0;
    pcVersusBattleLoaded();
    CHECK(phase2Calls == 1);
    CHECK(phase2GearMask == (1u << 0));

    /* 3. Mixed teams (pcVersusMirror() == 0): P2 stays on foot during batteLoaderPhase2_1(). */
    versusMirror = 0;
    versusGears = 1;
    phase2Calls = 0;
    phase2GearMask = 0;
    pcVersusBattleLoaded();
    CHECK(phase2Calls == 1);
    CHECK(phase2GearMask == (1u << 0));

    /* 4. Plain Mirror match (partyOn == 0): batteLoaderPhase2_1() is not called; waits copy from P1 unchanged. */
    partyOn = 0;
    versusMirror = 1;
    versusGears = 1;
    isBattleSlotFilled.m24_battleSlotStatusVar0[0] = 75;
    isBattleSlotFilled.m3A_numTicksBeforeReady[0] = 1;
    isBattleSlotFilled.m24_battleSlotStatusVar0[3] = 0;
    isBattleSlotFilled.m3A_numTicksBeforeReady[3] = 0;
    phase2Calls = 0;
    pcVersusBattleLoaded();
    CHECK(phase2Calls == 0);
    CHECK(isBattleSlotFilled.m24_battleSlotStatusVar0[3] == 75);
    CHECK(isBattleSlotFilled.m3A_numTicksBeforeReady[3] == 1);
    CHECK((battleEntities.m0_entities[3].m15A_flags & 0x80) == 0);
}

static void lostController(void) {
    static const u8 attacks[] = {5, 100, 25, 101};
    battleVar2 = &var2;
    var2.m2DD_currentActiveBattleMenu = 1;
    var2.m2E1_waitBeforeNextAttackInput = 0;
    CHECK(!skipUnattendedRing());
    connected = 0;
    CHECK(skipUnattendedRing());
    var2.m2DD_currentActiveBattleMenu = 16;
    CHECK(skipUnattendedRing());
    com = 1;
    CHECK(!skipUnattendedRing());
    com = 0;
    var2.m2E1_waitBeforeNextAttackInput = 1;
    CHECK(!skipUnattendedRing());
    var2.m2E1_waitBeforeNextAttackInput = 0;
    for (int i = 0; i < 4; i++) {
        var2.m2DD_currentActiveBattleMenu = attacks[i];
        CHECK(!skipUnattendedRing());
    }
    connected = 1;
}

int main(void) {
    static OTag ot[8];

    D_800CCB04.m0_pCurrentBattleOT = ot;
    D_800CCB04.m30_battleOddOrEven = 0;

    /* The match reads its rule once, including for a COM. Old states held
     * 1 in mirrorOn. Loading that value cannot opt a match into new rules. */
    pcVersusMirrorSetup();
    mirrorChar[0] = 10;
    CHECK(mirrorOn == 1 && pcVersusMirrorSlot(3) && !pcVersusPartyRules(3));
    equalRules = 1;
    CHECK(!pcVersusPartyRules(3));
    pcVersusMirrorSetup();
    mirrorChar[0] = 10;
    equalRules = 0;
    CHECK(pcVersusPartyRules(3) && !pcVersusPartyRules(4) && !pcVersusPartyRules(2));
    partyOn = 1;
    u32 equalHash = pcVersusPartyHash();
    s32 saved = mirrorOn;
    mirrorOn = 1;
    equalRules = 1;
    CHECK(pcVersusMirrorSlot(3) && !pcVersusPartyRules(3));
    CHECK(pcVersusPartyHash() != equalHash);
    mirrorOn = saved;
    CHECK(pcVersusPartyRules(3) && pcVersusPartyHash() == equalHash);
    versusMirror = 0;
    pcVersusMirrorSetup();
    mirrorChar[0] = 10;
    CHECK(!pcVersusMirrorSlot(3) && !pcVersusPartyRules(3));
    versusMirror = 1;
    equalRules = 0;

    /* Out-of-range mirrorChar (>= 11) must be skipped by slot check, swapRows, buildNames, and saved portrait. */
    mirrorOn = 1;
    partyOn = 1;
    mirrorChar[0] = 200;
    mirrorChar[1] = 11;
    mirrorChar[2] = 0xFF;
    CHECK(pcVersusMirrorSlot(3) == 0 && pcVersusMirrorSlot(4) == 0 && pcVersusMirrorSlot(5) == 0);
    {
        const u16* pal = NULL;
        CHECK(pcVersusSavedPortrait(-1, &pal) == NULL);
        CHECK(pcVersusSavedPortrait(6, &pal) == NULL);
        CHECK(pcVersusSavedPortrait(3, &pal) == NULL);
    }
    swapRows();
    buildNames();

    /* Out-of-range p2Count (> 3) must not write past p2Party[3] in partyRecordRows. */
    p2Count = 200;
    partyRecordRows();
    CHECK(1);

    /* Out-of-range Billy weapon equipment indices must not read outside p2Ammo[]. */
    mirrorChar[0] = 4;
    p2Party[0].m6F_equipment[0] = 0x00; /* < 0x32 */
    p2Party[0].m6F_equipment[3] = 0xFF; /* past sizeof(p2Ammo) */
    partyLogBilly();
    CHECK(1);

    /* Out-of-range p2Layout (> 2) must clamp to 0 in hudIn, and NULL hudSaved0 must not clobber battleVar0 in hudOut. */
    p2Layout = 200;
    battleVar0 = &var0;
    battleVar1 = &var1;
    hudIn();
    CHECK(battlePartyLayoutType == 0);
    hudSaved0 = NULL;
    hudSaved1 = NULL;
    viewSwapped = 1;
    pcVersusViewSwap(0);
    CHECK(battleVar0 != NULL && battleVar1 != NULL);

    /* Out-of-range m97_apMarkCount (> 6) and m98_apMarksOddOrEven (> 1) must not read past m908_apMarks[12]. */
    battleVar0 = &p2Hud0;
    battleVar1 = &p2Hud1;
    p2Hud1.m74_timeBarsLengths[3] = 2;
    p2Hud1.m84_timeBarsOddOrEven[3] = 0;
    p2Hud1.m97_apMarkCount = 250;
    p2Hud1.m98_apMarksOddOrEven = 250;
    primAdds = 0;
    rosterGaugeHudClasses = 0;
    drawRosterTurnGauge();
    CHECK(primAdds == 6 && rosterGaugeHudClasses == 2);

    /* Out-of-range slot in pcVersusMirrorGearHud must not write outside m835C_apFuelLabels[3]. */
    p2HudReady = 1;
    pcVersusMirrorGearHud(-1, 1);
    pcVersusMirrorGearHud(2, 1);
    pcVersusMirrorGearHud(6, 1);
    pcVersusMirrorGearHud(100, 1);
    CHECK(1);

    reviveCases();
    gearStartWaitCases();
    lostController();

    printf("mirrorstatictest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
