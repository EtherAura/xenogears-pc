/* Exercise the real battle loader, combat stats, and turn scheduler. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "battle/battle.h"
#include "battle_loader/battle_loader.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "pc_perfectworks.h"
#include "system/gameplay.h"
#include "test/env.h"

sBattleConfig currentBattleConfig;
BattleBss_800C3EB0 battleBssBlock;
BattleBss_800CCCE8 battleEntities;
sUnkMonsterStatus unknownMonsterStatus0[8];
sBattleScriptContext battleScriptContext[32];
u8 battleMonsterMapping[11];
GameState gameState;
u8 accessBattleEntityByteStat(u8, u8, u8, u8);
u16 accessBattleEntityWordStat(u8, u8, u16, u8);
void monsterBattleOpcode_loadGearHpOrGold(sBattleScriptExecutionContext*, u8);
u8 monsterBattleOpcode_setTargetGearHp(sBattleScriptExecutionContext*, u8, u8);
void executeBattleCode_copyMonsterToSlot(u8, u8, u8);
sBattleScriptEntity monstersScriptsEntities[8];
u8* battleConfigFile2;
u8* currentBattleSpecificStrings;
u16 bBattleTickMode0;
void loadEnemies(void);
int pcArenaRosterActive(void) { return 0; }
void bzero(void* p, size_t n) { memset(p, 0, n); }
static int checks;
#include "test/check.h"

static void normal(void) {
    testSetEnv("XG_DIFFICULTY", "normal");
    for (int i = 0; i < GAMEPLAY_ENEMY_STAT_COUNT; i++) {
        char key[96] = "XG_";
        const char* k = pcGameplayEnemyKey(i);
        for (int j = 0; k[j]; j++) key[j+3] = k[j] >= 'a' && k[j] <= 'z' ? k[j]-'a'+'A' : k[j];
        testSetEnv(key, "100");
    }
}

#ifndef _WIN32
BattleBss_800D2DCC isBattleSlotFilled;
sBattleVar48 battleCurrentDamages[32];
static sBattleVar2 nativeBattleVars;
sBattleVar2* battleVar2 = &nativeBattleVars;
sBattleVisualEntity battleVisualEntities[11];
sBattleSlotLayout battleSlotLayout[32];
sApStruct apConfigArray[11];
u8 healWhileOnGear;
u16 bitmaskCharacter[16] = {1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768};
void applyChangeToHpOrMp(u8);
BattleSlotTicks battleSlotStatusVar0;
u8 isEntityReadyForBattle[11];
u8 makeBattleTimeProgress;
void battleTimeProgress(void);
void battleGetSlotStatus(u8* slotStatus);
BattleBss_800CCCE8* pBattleEntities = &battleEntities;
sBattleEntity* battleGetSlotStatusSub_currentBattleEntity;
GameStateGear* battleGetSlotStatusSub_currentBattleEntityGear;
sBattle800CDD40Sub* currentEntityBattleStats;
u16 partySavedCommandEnabledBF[16];
static sBattleMechaInitData nativeMechaInitData;
sBattleMechaInitData* battleMechaInitData = &nativeMechaInitData;
u8 targetsPerPriority[12];
u8 numValidTarget;
u8 getEntityToFace(u8 attacker);
u8 selectNewSlotByDirection(u8 inputSlot, u8 direction);
void removeBattleCursorDuringAttack(u8 attacker);

#ifdef PLATFORM_PC
u8 battleInputButton;
u8 newBattleInputButton2;
static unsigned battleSoundRequests;
static u8 lastBattleSound;

void battleSoundEffect2(u8 id) {
    battleSoundRequests++;
    lastBattleSound = id;
}

static int defendEscapeGate(u8 escapeEntry, u8 expectedMenu, unsigned expectedSounds, u8 expectedSound) {
    enum { OTHER = 0, ACTOR = 1, ESCAPE_COMMAND = 8, DEFEND_MENU = 3 };
    enum { ACTION_PENDING = 0, REMAINING_AP = 4, TARGET = 5 };

    memset(&nativeBattleVars, 0, sizeof(nativeBattleVars));
    battleSoundRequests = 0;
    lastBattleSound = 0;
    battleInputButton = 2;
    newBattleInputButton2 = 0;
    nativeBattleVars.m2D3_currentEntityTurn = ACTOR;
    nativeBattleVars.m2DD_currentActiveBattleMenu = DEFEND_MENU;
    nativeBattleVars.m2DE_actionDone = ACTION_PENDING;
    nativeBattleVars.m2D4_remainingAP = REMAINING_AP;
    nativeBattleVars.m2E8_currentTarget = TARGET;
    nativeBattleVars.m0_entityMenus[ACTOR].m1C_isCommandEnabled[ESCAPE_COMMAND] = escapeEntry;
    nativeBattleVars.m0_entityMenus[OTHER].m1C_isCommandEnabled[ESCAPE_COMMAND] = !escapeEntry;

    drawCircleMenuDefend(ACTOR);
    CHECK(nativeBattleVars.m2DD_currentActiveBattleMenu == expectedMenu);
    CHECK(battleSoundRequests == expectedSounds);
    CHECK(lastBattleSound == expectedSound);
    CHECK(nativeBattleVars.m2DE_actionDone == ACTION_PENDING);
    CHECK(nativeBattleVars.m2D4_remainingAP == REMAINING_AP);
    CHECK(nativeBattleVars.m2E8_currentTarget == TARGET);
    return 0;
}
#endif

/* Story battle fixture: arena routing, mirror stats and logging are inactive. */
int pcArenaRosterEnemyTeams(void) { return 0; }
int pcArenaRosterMixed(void) { return 0; }
int pcArenaRosterSide(int entity) { (void)entity; return 0; }
int pcVersusMirrorSlot(int entity) { (void)entity; return 0; }
sBattle800CDD40Sub* pcVersusMirrorRows(int entity, int gear) {
    (void)entity;
    (void)gear;
    abort();
}
void pcVersusSpeedLog(int entity, int wait) { (void)entity; (void)wait; }
u8 pcBattleCharacter(u32 entity) { (void)entity; return 0; }

/* Omit presentation callbacks, including those defined in linked battle objects. */
void __wrap_freeBattleVar1_AE(void) {}
void __wrap_freeBattleVar1_96(void) {}
void __wrap_removeTargetSelectionCursors(void) {}
static u16 blinkMask;
static s32 cameraMask;
static u16 previousBlinkMask;
static s32 previousCameraMask;
void updateCharacterBlinkingTask(u16 mask) { previousBlinkMask = blinkMask; blinkMask = mask; }
void setCameraVisibleEntities(s32 mask) { previousCameraMask = cameraMask; cameraMask = mask; }
void __wrap_removeBillyWindow(u8 entity, u8 mode) { (void)entity; (void)mode; }

#ifdef PLATFORM_PC
static sBattleVar1 nativeBattleDisplay;
sBattleVar1* battleVar1 = &nativeBattleDisplay;
static sBattle800c3e24 nativeTargetCursor;
sBattle800c3e24* battleG3 = &nativeTargetCursor;
sBattleItemList battleEffectBF;
sBattle800D2204 D_800D2204[256];
u8 battleAmmoItemIds[48];
u8 battleAmmoItemCounts[48];
u8 abilitySelectedTarget;
u16 abilityTargetBitmask;
u8 useItemInSlot(u8 entity, u8 col, u8 row, u8 mode);

int pcVersusEnemyItemMenu(void) { return 0; }
int pcVersusEnemyItemTarget(u8 entity, u16 flags) { (void)entity; (void)flags; return -1; }
int pcVersusInitCommandTargets(u8 actor, u16 flags, int useSelfTargets) {
    (void)actor; (void)flags; (void)useSelfTargets;
    return 0;
}
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcVersusPartySlot(int slot) { return slot; }
u16 pcVersusGroupTargets(u8 selected, u16 eligible, int rowOnly) {
    (void)selected; (void)eligible; (void)rowOnly;
    abort();
}

static int targetChoiceButton = -1;
static unsigned targetChoiceReads;

void __wrap_battleRenderDebugAndMain(void) {
    if (targetChoiceButton < 0 || targetChoiceReads != 0) {
        fputs("Unexpected battle target input pump call\n", stderr);
        abort();
    }
    battleInputButton = targetChoiceButton;
    targetChoiceReads++;
}

static int itemTargetReopen(void) {
    enum { FIRST_ALLY = 0, SECOND_ALLY = 1, ACTOR = 2, PRIOR_TARGET = 3 };
    enum { ITEM = 1, COUNT = 3, ROW = 1, COL = 1, SLOT = ROW * 2 + COL };
    enum { ITEM_MENU = 2, SAME_POSITION_GROUP = 2, REMAINING_AP = 4, DAMAGE_INDEX = 1 };
    enum { CONFIRM_BUTTON = 4, CANCEL_BUTTON = 5 };
    const int buttons[] = { CANCEL_BUTTON, CONFIRM_BUTTON };
    const u16 groupMask = (1u << FIRST_ALLY) | (1u << SECOND_ALLY);
    const u16 priorBlink = 1u << PRIOR_TARGET;
    const s32 priorCamera = priorBlink | (1u << ACTOR);
    sBattleVar48 savedDamages[32];

    memset(&nativeBattleDisplay, 0, sizeof(nativeBattleDisplay));
    memset(&nativeBattleVars, 0, sizeof(nativeBattleVars));
    memset(&nativeTargetCursor, 0, sizeof(nativeTargetCursor));
    memset(&battleEntities, 0, sizeof(battleEntities));
    memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
    memset(battleVisualEntities, 0, sizeof(battleVisualEntities));
    memset(apConfigArray, 0, sizeof(apConfigArray));
    memset(&battleEffectBF, 0, sizeof(battleEffectBF));
    memset(D_800D2204, 0, sizeof(D_800D2204));
    memset(battleCurrentDamages, 0, sizeof(battleCurrentDamages));
    battleCurrentDamages[0].m16_targetBitMask = priorBlink;
    memcpy(savedDamages, battleCurrentDamages, sizeof(savedDamages));
    memset(targetsPerPriority, 0xff, sizeof(targetsPerPriority));
    numValidTarget = 0;
    abilitySelectedTarget = 0xff;
    abilityTargetBitmask = 0;

    for (int slot = FIRST_ALLY; slot <= PRIOR_TARGET; slot++) {
        isBattleSlotFilled.m0_isBattleSlotFilled[slot] = 1;
        battleEntities.m0_entities[slot].m0_base.m4C_HP = 100;
    }
    /* The caster is eligible but stands apart from the two grouped allies. */
    battleVisualEntities[FIRST_ALLY].m0_positionSlot = 1;
    battleVisualEntities[SECOND_ALLY].m0_positionSlot = 1;

    battleEffectBF.m42_ids[SLOT] = ITEM;
    battleEffectBF.m12_counts[SLOT] = COUNT;
    D_800D2204[ITEM].m0_targetFlags = SAME_POSITION_GROUP;
    nativeBattleDisplay.mB7_openMenuType = ITEM_MENU;
    nativeBattleDisplay.m9C_renderBA8 = 1;
    nativeBattleDisplay.m9D_render1E68 = 1;
    nativeBattleDisplay.m9E_render27C8 = 1;
    nativeBattleDisplay.mB0_isDialogWindowInitialized[0] = 1;
    nativeBattleDisplay.mB0_isDialogWindowInitialized[1] = 1;
    nativeBattleVars.m2D3_currentEntityTurn = ACTOR;
    nativeBattleVars.m0_entityMenus[ACTOR].m3C_currentTarget = PRIOR_TARGET;
    nativeBattleVars.m2E8_currentTarget = PRIOR_TARGET;
    nativeBattleVars.m2D4_remainingAP = REMAINING_AP;
    nativeBattleVars.m2DA_indexInBattleVar48 = DAMAGE_INDEX;
    cameraMask = priorCamera;
    blinkMask = priorBlink;
    previousCameraMask = 0;
    previousBlinkMask = 0;
    battleInputButton = 8;
    /* Reopen the same slot using the battle and menu state left by cancel. */
    for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); i++) {
        int confirm = buttons[i] == CONFIRM_BUTTON;
        targetChoiceButton = buttons[i];
        targetChoiceReads = 0;

        u8 result = useItemInSlot(ACTOR, COL, ROW, 0);
        targetChoiceButton = -1;

        CHECK(targetChoiceReads == 1);
        CHECK(result == confirm);
        CHECK(nativeBattleDisplay.mC6_isTargetSelectionCursorVisible == confirm);
        CHECK(nativeBattleDisplay.mB7_openMenuType == (confirm ? 0 : ITEM_MENU));
        CHECK(nativeBattleDisplay.m9C_renderBA8 == !confirm);
        CHECK(nativeBattleDisplay.m9D_render1E68 == !confirm);
        CHECK(nativeBattleDisplay.m9E_render27C8 == !confirm);
        CHECK(nativeBattleDisplay.mB0_isDialogWindowInitialized[0] == !confirm);
        CHECK(nativeBattleDisplay.mB0_isDialogWindowInitialized[1] == !confirm);
        CHECK(cameraMask == (confirm ? groupMask : priorCamera));
        CHECK(blinkMask == (confirm ? groupMask : priorBlink));
        if (confirm) {
            CHECK(abilitySelectedTarget == FIRST_ALLY);
            CHECK(abilityTargetBitmask == groupMask);
        } else {
            CHECK(previousCameraMask == groupMask);
            CHECK(previousBlinkMask == groupMask);
        }
        CHECK(battleEffectBF.m42_ids[SLOT] == ITEM);
        CHECK(battleEffectBF.m12_counts[SLOT] == COUNT);
        CHECK(nativeBattleVars.m2D4_remainingAP == REMAINING_AP);
        CHECK(nativeBattleVars.m2DA_indexInBattleVar48 == DAMAGE_INDEX);
        CHECK(memcmp(battleCurrentDamages, savedDamages, sizeof(savedDamages)) == 0);
        CHECK(nativeBattleVars.m2DE_actionDone == 0);
        CHECK(nativeBattleVars.m2DB_turnEnded == 0);
        printf("Item target %s: %u scripted input consumed\n",
               confirm ? "reopen and confirm" : "cancel", targetChoiceReads);
    }
    return 0;
}
#endif

static int zeroWaitJitter;
int __real_rand(void);
int __wrap_rand(void) { return zeroWaitJitter ? 4 : __real_rand(); }

static int attackTargetEligibility(void) {
    enum { ATTACKER = 0, FIRST = 3, EMPTY, HIDDEN, KO, BLOCKED, SECOND };
    enum { ATTACKER_POSITION = 0, TARGET_POSITION = 1, BLOCKED_POSITION = 2 };

    memset(&battleEntities, 0, sizeof(battleEntities));
    memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
    memset(battleVisualEntities, 0, sizeof(battleVisualEntities));
    memset(apConfigArray, 0, sizeof(apConfigArray));
    memset(&nativeMechaInitData, 0, sizeof(nativeMechaInitData));
    memset(targetsPerPriority, 0xa5, sizeof(targetsPerPriority));
    numValidTarget = 0xa5;

    isBattleSlotFilled.m0_isBattleSlotFilled[ATTACKER] = 1;
    battleVisualEntities[ATTACKER].m0_positionSlot = ATTACKER_POSITION;
    for (int slot = FIRST; slot <= SECOND; slot++) {
        isBattleSlotFilled.m0_isBattleSlotFilled[slot] = slot != EMPTY;
        battleVisualEntities[slot].m0_positionSlot = TARGET_POSITION;
        battleEntities.m0_entities[slot].m0_base.m4C_HP = 100;
    }
    battleVisualEntities[HIDDEN].m3_hidden = 1;
    battleEntities.m0_entities[KO].m0_base.m4C_HP = 0;
    battleEntities.m0_entities[KO].m0_base.m7C_statusFlags[0] = 0x8000;
    battleVisualEntities[BLOCKED].m0_positionSlot = BLOCKED_POSITION;
    nativeMechaInitData.m140_jumpPaths[ATTACKER_POSITION][BLOCKED_POSITION][0] = 1;

    CHECK(getEntityToFace(ATTACKER) == FIRST);
    CHECK(numValidTarget == 2);
    CHECK(targetsPerPriority[0] == FIRST);
    CHECK(targetsPerPriority[1] == SECOND);
    for (size_t i = 2; i < sizeof(targetsPerPriority); i++) {
        CHECK(targetsPerPriority[i] == 0xff);
    }
    return 0;
}

static int attackTargetDirection(void) {
    enum { ATTACKER = 0, FIRST = 3, HIDDEN, NEAR, EDGE };
    const s16 positions[] = {0, 10, 20, 30};

    memset(&battleEntities, 0, sizeof(battleEntities));
    memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
    memset(battleVisualEntities, 0, sizeof(battleVisualEntities));
    memset(apConfigArray, 0, sizeof(apConfigArray));
    memset(&nativeMechaInitData, 0, sizeof(nativeMechaInitData));
    memset(targetsPerPriority, 0xa5, sizeof(targetsPerPriority));
    numValidTarget = 0xa5;

    isBattleSlotFilled.m0_isBattleSlotFilled[ATTACKER] = 1;
    for (int slot = FIRST; slot <= EDGE; slot++) {
        isBattleSlotFilled.m0_isBattleSlotFilled[slot] = 1;
        battleVisualEntities[slot].mA_X = positions[slot - FIRST];
        battleEntities.m0_entities[slot].m0_base.m4C_HP = 100;
    }
    battleVisualEntities[HIDDEN].m3_hidden = 1;
    /* Put the farthest target first in the real list to exercise distance selection. */
    battleEntities.m0_entities[EDGE].m0_base.m4C_HP = 50;
    CHECK(getEntityToFace(ATTACKER) == EDGE);
    CHECK(numValidTarget == 3);
    CHECK(selectNewSlotByDirection(FIRST, 0) == NEAR);
    CHECK(selectNewSlotByDirection(NEAR, 0) == EDGE);
    CHECK(selectNewSlotByDirection(EDGE, 0) == EDGE);
    return 0;
}

static int attackTargetHandoff(void) {
    enum { ATTACKER = 0, STORED = 3, SELECTED = 5, NEXT = 6 };
    sBattleVar48* entry = &battleCurrentDamages[0];

    memset(&nativeBattleVars, 0, sizeof(nativeBattleVars));
    memset(battleCurrentDamages, 0, sizeof(battleCurrentDamages));
    entry->m23_battleEntityIndex = 0xff;
    nativeBattleVars.m0_entityMenus[ATTACKER].m3C_currentTarget = STORED;
    nativeBattleVars.m2E8_currentTarget = SELECTED;

    removeBattleCursorDuringAttack(ATTACKER);
    CHECK(nativeBattleVars.m2E9_targetConfirmed == 1);
    CHECK(nativeBattleVars.m0_entityMenus[ATTACKER].m3C_currentTarget == SELECTED);
    CHECK(nativeBattleVars.m2DA_indexInBattleVar48 == 1);
    CHECK(entry->m47_battleAnimationToPlay == 0xfd);
    CHECK(entry->m23_battleEntityIndex == ATTACKER);
    CHECK(entry->m16_targetBitMask == (1u << SELECTED));

    nativeBattleVars.m2E8_currentTarget = NEXT;
    removeBattleCursorDuringAttack(ATTACKER);
    CHECK(nativeBattleVars.m0_entityMenus[ATTACKER].m3C_currentTarget == SELECTED);
    CHECK(nativeBattleVars.m2DA_indexInBattleVar48 == 1);
    CHECK(entry->m16_targetBitMask == (1u << SELECTED));

    memset(&nativeBattleVars, 0, sizeof(nativeBattleVars));
    memset(battleCurrentDamages, 0, sizeof(battleCurrentDamages));
    return 0;
}

static int initialWait(void) {
    enum { FOOT = 0, GEAR = 1, ENEMY = 3 };
    const s16 waits[] = {75, 93, 255, 111, 255, 255, 255, 255, 255, 255, 255};
    u8 slotStatus[11];

    /* Zeroed stat rows give both party members zero agility penalties. */
    memset(&battleEntities, 0, sizeof(battleEntities));
    memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
    isBattleSlotFilled.m0_isBattleSlotFilled[FOOT] = 1;
    isBattleSlotFilled.m0_isBattleSlotFilled[GEAR] = 1;
    isBattleSlotFilled.m0_isBattleSlotFilled[ENEMY] = 1;
    battleEntities.m0_entities[FOOT].m0_base.m5A_agility = 10;
    battleEntities.m0_entities[GEAR].m15A_flags = 0x80;
    battleEntities.m0_entities[GEAR].m0_base.m5A_agility = 12;
    battleEntities.m0_entities[GEAR].mA4_gear.m98_agility = 8;
    battleEntities.m0_entities[ENEMY].m0_base.m5A_agility = 6;

    for (int i = 0; i < 11; i++) {
        battleSlotStatusVar0.m0_battleSlotStatusVar0[i] = 20 + i;
        battleSlotStatusVar0.m16_numTicksBeforeReady[i] = 40 + i;
        battleSlotStatusVar0.m2C_battleSlotHalfSpeedToggle[i] = 1;
        isEntityReadyForBattle[i] = 1;
        slotStatus[i] = 0xa5;
    }

    zeroWaitJitter = 1;
    battleGetSlotStatus(slotStatus);
    zeroWaitJitter = 0;

    for (int i = 0; i < 11; i++) {
        CHECK(battleSlotStatusVar0.m0_battleSlotStatusVar0[i] == waits[i]);
        CHECK(battleSlotStatusVar0.m16_numTicksBeforeReady[i] == waits[i]);
        CHECK(battleSlotStatusVar0.m2C_battleSlotHalfSpeedToggle[i] == 0);
        CHECK(isEntityReadyForBattle[i] == 0);
        CHECK(slotStatus[i] == 0);
    }
    return 0;
}

static int turnEligibility(void) {
    enum { NORMAL, HALF_SPEED, BLOCKED, READY, DISABLED, TWO_TICKS, BLOCKED_WORD2 };
    const s16 waits[][11] = {
        {1, 1, 1, 7, 9, 2, 1},
        {0, 1, 1, 7, 9, 1, 1},
        {0, 0, 1, 7, 9, 0, 1},
    };
    const u8 ready[][11] = {
        {0, 0, 0, 1, 0xff, 0, 0},
        {1, 0, 0, 1, 0xff, 0, 0},
        {1, 1, 0, 1, 0xff, 1, 0},
    };
    const s16 halfSpeedToggle[] = {0, 1, 0};

    /* No Perfect Works parts are detected in this fixture. */
    CHECK(!pcPerfectWorks(PW_BOOSTER));
    memset(&battleEntities, 0, sizeof(battleEntities));
    memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
    memset(&battleSlotStatusVar0, 0, sizeof(battleSlotStatusVar0));
    for (int i = NORMAL; i <= BLOCKED_WORD2; i++) {
        isBattleSlotFilled.m0_isBattleSlotFilled[i] = 1;
    }
    memcpy(battleSlotStatusVar0.m16_numTicksBeforeReady, waits[0], sizeof waits[0]);
    memcpy(isEntityReadyForBattle, ready[0], sizeof ready[0]);
    battleEntities.m0_entities[HALF_SPEED].m0_base.m7C_statusFlags[0] = 0x1000;
    battleEntities.m0_entities[BLOCKED].m0_base.m7C_statusFlags[0] = 0x80;
    battleEntities.m0_entities[BLOCKED_WORD2].m0_base.m7C_statusFlags[2] = 0x1000;

    for (int call = 0; call < 3; call++) {
        makeBattleTimeProgress = call != 0;
        battleTimeProgress();
        CHECK(memcmp(battleSlotStatusVar0.m16_numTicksBeforeReady, waits[call], sizeof waits[call]) == 0);
        CHECK(memcmp(isEntityReadyForBattle, ready[call], sizeof ready[call]) == 0);
        CHECK(battleSlotStatusVar0.m2C_battleSlotHalfSpeedToggle[HALF_SPEED] == halfSpeedToggle[call]);
    }
    return 0;
}

static int nativeHp(void) {
    const unsigned bases[] = {1, 16383, 16384, 32767, 32768, 50000, 65535};
    const unsigned damageTypes[] = {0, 5, 7, 8};
    for (int hard = 0; hard < 2; hard++)
    for (int custom = 100; custom <= 400; custom += 100)
    for (unsigned b = 0; b < sizeof(bases) / sizeof(*bases); b++)
    for (unsigned t = 0; t < sizeof(damageTypes) / sizeof(*damageTypes); t++) {
        /* Unmodified out-of-range retail values keep their original behavior. */
        if (!hard && custom == 100) continue;
        normal();
        testSetEnv("XG_DIFFICULTY", hard ? "hard" : "normal");
        char text[16]; snprintf(text, sizeof(text), "%d", custom);
        testSetEnv("XG_ENEMY_HP", text);
        memset(&battleEntities, 0, sizeof(battleEntities));
        memset(&battleBssBlock, 0, sizeof(battleBssBlock));
        memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
        memset(&nativeBattleVars, 0, sizeof(nativeBattleVars));
        memset(battleCurrentDamages, 0, sizeof(battleCurrentDamages));
        sBattleEntity* e = &battleEntities.m0_entities[3];
        e->m0_base.m4C_HP = e->m0_base.m4E_MaxHP = bases[b];
        e->mA4_gear.m60_hp = e->mA4_gear.m64_maxHp = 99999;
        pcGameplayEnemyStats(e);
        unsigned hp = e->m0_base.m4C_HP;
        CHECK(hp > 1 && hp <= 32767 && e->m0_base.m4E_MaxHP == hp);
        isBattleSlotFilled.m0_isBattleSlotFilled[3] = 1;
        battleSlotLayout[8].m0_count = battleSlotLayout[8].m1_mask = 1;
        battleCurrentDamages[0].m18_damageType[3] = damageTypes[t];
        battleBssBlock.m138_currentDamages[0].m0_damageValue[3] = 1;
        applyChangeToHpOrMp(0);
        if (e->m0_base.m4C_HP != hp - 1) {
            fprintf(stderr, "native HP: hard=%d custom=%d base=%u loaded=%u after 1 damage=%u\n",
                    hard, custom, bases[b], hp, e->m0_base.m4C_HP);
        }
        CHECK(e->m0_base.m4C_HP == hp - 1);
        CHECK(!(e->m0_base.m7C_statusFlags[0] & 0x8000));
        CHECK(battleBssBlock.mA38_performAttackSub3_var0 == 0);
        CHECK(battleSlotLayout[8].m0_count == 1 && nativeBattleVars.m2EB_hpChanged[3] == 1);

        /* The standalone fixtures do not alias the aggregates as the game
         * linker does. Healing's store is in battleBssBlock; its cap store
         * and subsequent reads are in battleEntities. Check each address. */
        battleCurrentDamages[0].m18_damageType[3] = 2;
        applyChangeToHpOrMp(0);
        CHECK(battleBssBlock.m8E38_entities[3].m0_base.m4C_HP == hp);
        e->m0_base.m4C_HP = hp;
        applyChangeToHpOrMp(0);
        CHECK(e->m0_base.m4C_HP == hp);
        CHECK(!(e->m0_base.m7C_statusFlags[0] & 0x8000));

        battleCurrentDamages[0].m18_damageType[3] = damageTypes[t];
        battleBssBlock.m138_currentDamages[0].m0_damageValue[3] = hp;
        applyChangeToHpOrMp(0);
        CHECK(e->m0_base.m4C_HP == 0 && (e->m0_base.m7C_statusFlags[0] & 0x8000));
        CHECK(battleBssBlock.mA38_performAttackSub3_var0 == characterIdToTargetBitmask(3));
        CHECK(battleSlotLayout[8].m0_count == 0);

        /* Gear HP follows its independent signed 32-bit path. */
        battleBssBlock.mA38_performAttackSub3_var0 = 0;
        e->m0_base.m7C_statusFlags[0] = 0;
        battleBssBlock.m4_visualEntities[3].m4_isGear = 0x80;
        battleBssBlock.m138_currentDamages[0].m0_damageValue[3] = 1;
        int gearHp = e->mA4_gear.m60_hp;
        applyChangeToHpOrMp(0);
        CHECK(e->mA4_gear.m60_hp == gearHp - 1 && gearHp > 99999);
        CHECK(!(e->m0_base.m7C_statusFlags[0] & 0x8000));
    }
    normal();
    return 0;
}
#endif

/* Native VM access, phase changes, capped HP, story controls and copied
 * summons. Values below are the independently read Ramsus/Deus scripts. */
static int scriptStats(void) {
    sBattleEntity e = {0};
    e.m0_base.m4C_HP = e.m0_base.m4E_MaxHP = 800;
    e.m0_base.m58_attack = 48;
    e.m0_base.m5B_ether = 180;
    e.m0_base.m5A_agility = 20;
    e.mA4_gear.m60_hp = e.mA4_gear.m64_maxHp = 80000;
    e.mA4_gear.m3F_attackMultiplier = 10;
    for (int hard = 0; hard < 2; hard++) {
        normal(); testSetEnv("XG_DIFFICULTY", hard ? "hard" : "normal");
        for (int custom = 25; custom <= 400; custom += 25) {
            char text[16]; snprintf(text, sizeof text, "%d", custom);
            testSetEnv("XG_ENEMY_HP", text);
            sBattleEntity* enemy = &battleEntities.m0_entities[3];
            *enemy = e;
            pcGameplayEnemyLoaded(enemy, 3, 45, 1);
            int percent = (hard ? 200 : 100) * custom;
            CHECK(enemy->m0_base.m4C_HP == (800 * percent + 5000) / 10000);
            CHECK(pcGameplayEnemyScriptValue(3, 1, 1, enemy->m0_base.m4C_HP, 1) == 800);
            CHECK(pcGameplayEnemyScriptValue(3, 0, 9, enemy->m0_base.m5B_ether, 1) == 180);
            CHECK(pcGameplayEnemyScriptValue(3, 0, 6, enemy->m0_base.m5A_agility, 1) == 20);
#ifndef _WIN32
            /* Ramsus's second phase: 400 max / 350 current, one scaling. */
            accessBattleEntityWordStat(3, 0, 400, 0);
            accessBattleEntityWordStat(3, 1, 350, 0);
            CHECK(enemy->m0_base.m4E_MaxHP == (400 * percent + 5000) / 10000);
            CHECK(enemy->m0_base.m4C_HP == (350 * percent + 5000) / 10000);
            CHECK(accessBattleEntityWordStat(3, 1, 0, 1) == 350);
            accessBattleEntityByteStat(3, 9, 200, 0);
            CHECK(enemy->m0_base.m5B_ether == (hard ? 255 : 200));
            CHECK(accessBattleEntityByteStat(3, 9, 0, 1) == 200);
            /* Status masks, engine output and party fields are native. */
            accessBattleEntityWordStat(3, 3, 0xffff, 0);
            CHECK(accessBattleEntityWordStat(3, 3, 0, 1) == 0xffff);
            accessBattleEntityByteStat(3, 2, 95, 0);
            CHECK(accessBattleEntityByteStat(3, 2, 0, 1) == 95);
            accessBattleEntityWordStat(0, 0, 400, 0);
            CHECK(accessBattleEntityWordStat(0, 0, 0, 1) == 400);
            /* Final Deus's HP written from its dword variable. */
            unsigned char code[4] = {0x2f, 0, 0, 1};
            sBattleScriptExecutionContext ctx = {0}; ctx.m0_scriptPtr = code;
            monstersScriptsEntities[0].m20_s16Vars[1] = 1 << 3;
            monstersScriptsEntities[0].m10_s32Vars[0] = 80000;
            CHECK(monsterBattleOpcode_setTargetGearHp(&ctx, 0, 0) == 0);
            code[2] = 1;
            CHECK(monsterBattleOpcode_setTargetGearHp(&ctx, 0, 0) == 0);
            CHECK(enemy->mA4_gear.m60_hp == ((uint64_t)80000 * percent + 5000) / 10000);
            code[0] = 0x2e;
            monsterBattleOpcode_loadGearHpOrGold(&ctx, 0);
            CHECK(monstersScriptsEntities[0].m10_s32Vars[0] == 80000);
            /* Script copying a monster copies its scale metadata too. */
            battleScriptContext[0].m6_mask = 1 << 3;
            nativeBattleVars.m2DA_indexInBattleVar48 = 0;
            executeBattleCode_copyMonsterToSlot(4, 0, 0);
            CHECK(memcmp(enemy, &battleEntities.m0_entities[4], sizeof e) == 0);
            CHECK(accessBattleEntityWordStat(4, 1, 0, 1) == 350);
            CHECK(pcGameplayEnemyScriptValue(4, 2, 1, battleEntities.m0_entities[4].mA4_gear.m60_hp, 1) == 80000);
#endif
            for (int value = 0; value <= 1; value++) {
                CHECK(pcGameplayEnemyScriptValue(3, 1, 1, value, 0) == value);
                CHECK(pcGameplayEnemyScriptValue(3, 2, 1, value, 0) == value);
            }
        }
    }
    normal(); testSetEnv("XG_DIFFICULTY", "hard");
    const int story[][2] = {{11, 0}, {13, 1}, {45, 0}, {45, 2}};
    for (unsigned i = 0; i < sizeof story / sizeof *story; i++) {
        sBattleEntity actor = e;
        pcGameplayEnemyStatsForType(&actor, story[i][0], story[i][1]);
        CHECK(memcmp(&actor, &e, sizeof e) == 0);
    }
    sBattleEntity corporal = e;
    pcGameplayEnemyStatsForType(&corporal, 4, 3);
    CHECK(corporal.m0_base.m4E_MaxHP == 1200 && corporal.m0_base.m58_attack == 60);
    for (int set = 53; set <= 55; set += 2) {
        sBattleEntity boss = e;
        pcGameplayEnemyStatsForType(&boss, set, set == 55);
        CHECK(boss.m0_base.m4E_MaxHP == 1200);
        CHECK(boss.m0_base.m58_attack == 60);
        testSetEnv("XG_ENEMY_HP", "50");
        boss = e; pcGameplayEnemyStatsForType(&boss, set, set == 55);
        CHECK(boss.m0_base.m4E_MaxHP == 600);
        testSetEnv("XG_ENEMY_HP", "100");
    }
    testSetEnv("XG_ENEMY_HP", "200");
    sBattleEntity actor = e;
    pcGameplayEnemyStatsForType(&actor, 13, 1);
    CHECK(actor.mA4_gear.m60_hp == 160000);
    /* With a saturated custom HP maximum, half actual HP is still half
     * original HP to the script; it does not enter its phase prematurely. */
    e.m0_base.m4E_MaxHP = e.m0_base.m4C_HP = 20000;
    pcGameplayEnemyLoaded(&e, 3, 45, 1);
    CHECK(e.m0_base.m4E_MaxHP == 32767);
    CHECK(pcGameplayEnemyScriptValue(3, 1, 1, 16384, 1) == 10000);
    CHECK(pcGameplayEnemyScriptValue(3, 2, 1, -1, 0) == -1);
    normal();
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    char path[1200];
    snprintf(path, sizeof(path), "%s/combat.ini", argv[1]);
    testSetEnv("XG_SETTINGS", path);
    if (!strcmp(argv[2], "write")) {
        pcGameplaySetHardMode(1);
        pcGameplaySetEnemyMultiplier(GAMEPLAY_ENEMY_HP, 50);
        pcGameplaySetEnemyMultiplier(GAMEPLAY_ENEMY_ATTACK, 175);
        CHECK(pcGameplayHardMode());
        CHECK(pcGameplayEnemyMultiplier(GAMEPLAY_ENEMY_HP) == 50);
    } else if (!strcmp(argv[2], "read")) {
        CHECK(pcGameplayHardMode());
        CHECK(pcGameplayEnemyMultiplier(GAMEPLAY_ENEMY_HP) == 50);
        CHECK(pcGameplayEnemyMultiplier(GAMEPLAY_ENEMY_ATTACK) == 175);
    } else {
        CHECK(sizeof(sBattleEntity) == 0x170);
        CHECK(scriptStats() == 0);
#ifndef _WIN32
        CHECK(nativeHp() == 0);
#endif
        normal();
        sBattleEntity e, original;
        memset(&e, 0xa5, sizeof(e)); original = e;
        pcGameplayEnemyStats(&e); CHECK(memcmp(&e, &original, sizeof(e)) == 0);
        memset(&original, 0, sizeof(original));
        original.m0_base.m4C_HP = original.m0_base.m4E_MaxHP = 300;
        original.m0_base.m58_attack = original.m0_base.m5B_ether = 100;
        original.m0_base.m59_defence = original.m0_base.m5C_etherDefence = 20;
        original.m0_base.m5A_agility = 10;
        original.mA4_gear.m60_hp = original.mA4_gear.m64_maxHp = 5000;
        original.mA4_gear.m3F_attackMultiplier = 10;
        original.mA4_gear.m70_defence = original.mA4_gear.m72_etherDefence = 100;
        testSetEnv("XG_DIFFICULTY", "hard"); e = original;
        pcGameplayEnemyStats(&e);
        CHECK(e.m0_base.m4C_HP == 600 && e.m0_base.m4E_MaxHP == 600);
        CHECK(e.m0_base.m58_attack == 150 && e.m0_base.m5B_ether == 150);
        CHECK(e.mA4_gear.m60_hp == 10000 && e.mA4_gear.m64_maxHp == 10000);
        CHECK(e.mA4_gear.m3F_attackMultiplier == 15);
        CHECK(e.m0_base.m5A_agility == 10 && e.m0_base.m59_defence == 20);
        testSetEnv("XG_ENEMY_HP", "50"); testSetEnv("XG_ENEMY_ATTACK", "200");
        testSetEnv("XG_ENEMY_ETHER", "200"); testSetEnv("XG_ENEMY_DEFENCE", "50");
        testSetEnv("XG_ENEMY_ETHER_DEFENCE", "50"); testSetEnv("XG_ENEMY_AGILITY", "200");
        e = original; pcGameplayEnemyStats(&e);
        CHECK(e.m0_base.m4C_HP == 300 && e.mA4_gear.m60_hp == 5000);
        CHECK(e.m0_base.m58_attack == 255 && e.m0_base.m5B_ether == 255);
        CHECK(e.mA4_gear.m3F_attackMultiplier == 30);
        CHECK(e.m0_base.m59_defence == 10 && e.mA4_gear.m70_defence == 50);
        CHECK(e.m0_base.m5C_etherDefence == 10 && e.mA4_gear.m72_etherDefence == 50);
        CHECK(e.m0_base.m5A_agility == 16);
        normal(); testSetEnv("XG_DIFFICULTY", "hard"); testSetEnv("XG_ENEMY_HP", "400");
        e = original; e.m0_base.m4E_MaxHP = 50000; e.mA4_gear.m64_maxHp = INT32_MAX;
        e.m0_base.m4C_HP = 0; e.mA4_gear.m60_hp = -1;
        pcGameplayEnemyStats(&e);
        CHECK(e.m0_base.m4E_MaxHP == 32767 && e.mA4_gear.m64_maxHp == INT32_MAX);
        CHECK(e.m0_base.m4C_HP == 0 && e.mA4_gear.m60_hp == -1);
        /* Other modified stats must not clamp original HP. Hard x 50%
         * cancels before saturation, even for unused/sentinel high values. */
        for (int hard = 0; hard < 2; hard++) {
            normal(); testSetEnv("XG_DIFFICULTY", hard ? "hard" : "normal");
            testSetEnv("XG_ENEMY_HP", hard ? "50" : "100");
            testSetEnv("XG_ENEMY_ATTACK", "200");
            e = original;
            e.m0_base.m4C_HP = 50000; e.m0_base.m4E_MaxHP = 65535;
            pcGameplayEnemyStats(&e);
            CHECK(e.m0_base.m4C_HP == 50000 && e.m0_base.m4E_MaxHP == 65535);
            CHECK(e.mA4_gear.m60_hp == original.mA4_gear.m60_hp);
            CHECK(e.mA4_gear.m64_maxHp == original.mA4_gear.m64_maxHp);
        }
        normal(); testSetEnv("XG_ENEMY_HP", "25"); e = original;
        e.m0_base.m58_attack = 0; e.m0_base.m5A_agility = 20; pcGameplayEnemyStats(&e);
        CHECK(e.m0_base.m4C_HP == 75 && e.m0_base.m58_attack == 0 && e.m0_base.m5A_agility == 20);
        testSetEnv("XG_ENEMY_AGILITY", "150"); e = original; e.m0_base.m5A_agility = 20;
        pcGameplayEnemyStats(&e); CHECK(e.m0_base.m5A_agility == 20);
        testSetEnv("XG_ENEMY_AGILITY", "50"); e = original; e.m0_base.m5A_agility = 20;
        pcGameplayEnemyStats(&e); CHECK(e.m0_base.m5A_agility == 10);
        testSetEnv("XG_ENEMY_AGILITY", "100");
        testSetEnv("XG_ENEMY_ATTACK", "junk"); CHECK(pcGameplayEnemyMultiplier(GAMEPLAY_ENEMY_ATTACK) == 100);
        testSetEnv("XG_ENEMY_ATTACK", "0"); CHECK(pcGameplayEnemyMultiplier(GAMEPLAY_ENEMY_ATTACK) == 25);
        testSetEnv("XG_ENEMY_ATTACK", "999"); CHECK(pcGameplayEnemyMultiplier(GAMEPLAY_ENEMY_ATTACK) == 400);

#ifndef _WIN32
        /* Loader uses fresh copies on repeat loads and leaves PCs untouched. */
        unsigned char file[0x32 + 2 * 0x170 + 16] = {0};
        uint16_t scripts = 0x32 + 2 * 0x170;
        memcpy(file, &scripts, 2); memcpy(file + 2, &scripts, 2);
        memset(file + scripts + 4, 0xff, 4);
        memcpy(file + 0x32, &original, sizeof(original));
        memcpy(file + 0x32 + 0x170, &original, sizeof(original));
        unsigned char source[sizeof(file)]; memcpy(source, file, sizeof(file));
        battleConfigFile2 = file;
        memset(&battleEntities, 0, sizeof(battleEntities));
        memset(&battleBssBlock, 0, sizeof(battleBssBlock));
        memset(battleEntities.m0_entities, 0xa5, 3 * sizeof(sBattleEntity));
        sBattleEntity party[3]; memcpy(party, battleEntities.m0_entities, sizeof(party));
        for (int i = 3; i < 11; i++) battleBssBlock.m4_visualEntities[i].m2_characterId = 0x7f;
        battleBssBlock.m4_visualEntities[3].m2_characterId = 0;
        battleBssBlock.m4_visualEntities[4].m2_characterId = 1;
        battleBssBlock.m4_visualEntities[4].m4_isGear = 0x80;
        normal(); testSetEnv("XG_DIFFICULTY", "hard");
        for (int repeat = 0; repeat < 3; repeat++) {
            loadEnemies();
            CHECK(battleEntities.m0_entities[3].m0_base.m4C_HP == 600);
            CHECK(battleEntities.m0_entities[4].mA4_gear.m60_hp == 10000);
            CHECK(memcmp(party, battleEntities.m0_entities, sizeof(party)) == 0);
            CHECK(memcmp(file, source, sizeof(file)) == 0);
            CHECK(battleEntities.m0_entities[5].m0_base.m4C_HP == 0);
        }
        normal(); loadEnemies();
        CHECK(memcmp(&battleEntities.m0_entities[3], &original, sizeof(original)) == 0);
        CHECK(memcmp(&battleEntities.m0_entities[4], &original, sizeof(original)) == 0);

        sBattleEntity large = original;
        large.m0_base.m4C_HP = large.m0_base.m4E_MaxHP = 16384;
        memcpy(file + 0x32, &large, sizeof(large));
        memcpy(source, file, sizeof(file));
        testSetEnv("XG_DIFFICULTY", "hard");
        for (int repeat = 0; repeat < 3; repeat++) {
            loadEnemies();
            CHECK(battleEntities.m0_entities[3].m0_base.m4C_HP == 32767);
            CHECK(battleEntities.m0_entities[3].m0_base.m4E_MaxHP == 32767);
            CHECK(memcmp(party, battleEntities.m0_entities, sizeof(party)) == 0);
            CHECK(memcmp(file, source, sizeof(file)) == 0);
            memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
            isBattleSlotFilled.m0_isBattleSlotFilled[3] = 1;
            battleCurrentDamages[0].m18_damageType[3] = 0;
            battleBssBlock.m138_currentDamages[0].m0_damageValue[3] = 1;
            applyChangeToHpOrMp(0);
            CHECK(battleEntities.m0_entities[3].m0_base.m4C_HP == 32766);
            CHECK(!(battleEntities.m0_entities[3].m0_base.m7C_statusFlags[0] & 0x8000));
        }
        normal(); loadEnemies();
        CHECK(memcmp(&battleEntities.m0_entities[3], &large, sizeof(large)) == 0);

        /* A battle start forgets the last battle's scale metadata: a slot
         * the next battle leaves empty translates nothing, though the last
         * one scaled it under Hard. With the options off, every script value
         * is the original one. */
        testSetEnv("XG_DIFFICULTY", "hard");
        battleBssBlock.m4_visualEntities[5].m2_characterId = 1;
        pcGameplayBattleStart(0, 0); loadEnemies();
        CHECK(battleEntities.m0_entities[5].m0_base.m4E_MaxHP == 600);
        CHECK(pcGameplayEnemyScriptValue(5, 1, 0, 600, 1) == 300);
        normal();
        battleBssBlock.m4_visualEntities[5].m2_characterId = 0x7f;
        pcGameplayBattleStart(0, 0); loadEnemies();
        for (int field = 0; field <= 1; field++) {
            CHECK(pcGameplayEnemyScriptValue(5, 1, field, 300, 0) == 300);
            CHECK(pcGameplayEnemyScriptValue(5, 1, field, 300, 1) == 300);
        }
        CHECK(pcGameplayEnemyScriptValue(5, 0, 4, 100, 0) == 100);
        CHECK(turnEligibility() == 0);
        CHECK(initialWait() == 0);
        CHECK(attackTargetEligibility() == 0);
        CHECK(attackTargetDirection() == 0);
        CHECK(attackTargetHandoff() == 0);
#ifdef PLATFORM_PC
        CHECK(defendEscapeGate(1, 3, 1, 0x4F) == 0);
        CHECK(defendEscapeGate(0, 9, 0, 0) == 0);
        CHECK(itemTargetReopen() == 0);
#endif
#endif
    }
    printf("combat %s: %d checks passed\n", argv[2], checks);
    return 0;
}
