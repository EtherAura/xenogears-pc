/* Exercise the real battle loader, combat stats, and turn scheduler. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "battle/battle.h"
#include "battle_loader/battle_loader.h"
#include "game/battle/practice.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "pc_perfectworks.h"
#include "system/gameplay.h"
#include "system/settings.h"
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
#if defined(PLATFORM_PC) && !defined(_WIN32)
static int arenaRosterActive;
int pcArenaRosterActive(void) { return arenaRosterActive; }
#else
int pcArenaRosterActive(void) { return 0; }
#endif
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
u16 allPlayerCharacterBitmask;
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
u8 executeMonsterScriptUpper(sBattleScriptExecutionContext*, u8);
void skipScriptIfFalse(sBattleScriptExecutionContext*);
#ifdef PLATFORM_PC
u8 getBattleSlotLayout(u8);
void monsterBattleOpcode_addByteVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_subByteVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_mulByteVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_divByteVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_moduloByteVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_addWordVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_subWordVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_mulWordVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_divWordVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_moduloWordVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_addByteVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_subByteVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_mulByteVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_divByteVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_moduloByteVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_addWordVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_subWordVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_mulWordVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_divWordVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_moduloWordVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_setDwordVar(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_subDwordVars(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_divDwordVar(sBattleScriptExecutionContext*, u8);
#endif
void monsterBattleOpcode_selectRandomPC(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_selectRandPCByStat(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_selectAnyPCByStat(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_selectRandomHiddenEnemy(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_selectNextReadyPC(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_selectNextReadyEnemy(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_selectLowestHpPC(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_selectLowestHpEnemy(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_selectLowestHpGearPC(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_selectLowestHpGearEnemy(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_countAlivePCs(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_countAliveEnemies(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_countPCsInRow(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_countEnemiesInRow(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_countPCsSameRow(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_countEnemiesSameRow(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_getAlivePCsMask(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_getAliveEnemiesMask(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_getPCsSameRowMask(sBattleScriptExecutionContext*, u8);
void monsterBattleOpcode_getEnemiesSameRowMask(sBattleScriptExecutionContext*, u8);

/* Presentation calls on a selector cancel, counted only while a case arms the trace. */
typedef struct {
    unsigned jumpCancels, cursorRemovals, windowCleanups;
    u8 windowEntity, windowMode;
} SelectorCancelTrace;
static SelectorCancelTrace* selectorCancelTrace;

#ifdef PLATFORM_PC
u8 battleInputButton;
u8 newBattleInputButton2;
static unsigned battleSoundRequests;
static u8 lastBattleSound;

enum { GEAR_ACTOR = 1, GEAR_TARGET = 3, GEAR_COST = 10, GEAR_MENU = 0x19, GEAR_ATTACK_MENU = 0x65 };
enum { GEAR_ATTACK_EVENT = 0x100, GEAR_HUD_EVENT, GEAR_GATED_SOUND = 0x200 };
typedef struct {
    unsigned kind;
    u16 fuel;
    u8 actor, command, target, confirmed, menu, attackCount, soundGate;
} GearFuelEvent;
typedef struct {
    unsigned count;
    GearFuelEvent events[3];
} GearFuelTrace;
static GearFuelTrace* gearFuelTrace;
BattleBss_800D2C0A D_800D2C0A;
BattleBss_800C48E8 performAttackSub3_var0;
u8 startCharacterJumpToEnemyVar0;
u8 gearDeathblowAbilityIds[16];
s32 handleGearMenuSelectEnemy(u8 actor);

static void recordGearFuelEvent(unsigned kind, u8 actor, u8 command) {
    if (!gearFuelTrace) abort();
    unsigned index = gearFuelTrace->count++;
    if (index >= sizeof(gearFuelTrace->events) / sizeof(gearFuelTrace->events[0])) return;
    gearFuelTrace->events[index] = (GearFuelEvent){
        .kind = kind,
        .fuel = battleEntities.m0_entities[GEAR_ACTOR].mA4_gear.m38_fuel,
        .actor = actor,
        .command = command,
        .target = battleVar2->m0_entityMenus[GEAR_ACTOR].m3C_currentTarget,
        .confirmed = battleVar2->m2E9_targetConfirmed,
        .menu = battleVar2->m2DD_currentActiveBattleMenu,
        .attackCount = battleVar2->m2E7_gearAttackCount,
        .soundGate = startCharacterJumpToEnemyVar0,
    };
}

void __wrap_battleSoundEffect(u8 id) {
    recordGearFuelEvent(id, GEAR_ACTOR, 0);
}

void battleSoundEffect2(u8 id) {
    if (gearFuelTrace) {
        recordGearFuelEvent(GEAR_GATED_SOUND | id, GEAR_ACTOR, 0);
        return;
    }
    battleSoundRequests++;
    lastBattleSound = id;
}

s32 __wrap_performAttack(u8 actor, u8 command) {
    recordGearFuelEvent(GEAR_ATTACK_EVENT, actor, command);
    /* The Gear handoff advances the attack index before the caller debits fuel. */
    battleVar2->m2DC_attackIndex++;
    return 0;
}

void __wrap_updateGearHudFuel(u8 actor) { recordGearFuelEvent(GEAR_HUD_EVENT, actor, 0); }
void __wrap_updateTargetSelectionMarkerSub1(u8 actor) { (void)actor; }
void __wrap_cancelJumpAnim(void) {
    if (!selectorCancelTrace) abort();
    selectorCancelTrace->jumpCancels++;
}

/* Keep native combo selection linked. An ordinary attack never renders combo text. */
sBattleRenderStruct2* pBattleRenderStruct2;
BattleBss_800CCB04 D_800CCB04;
sBattleTextImage itemLabelsIds[10];
u8 printIntegerToStringBattleBuffer[9];
u16* deathblowNameImages[3];

u16* allocateTextureRamForText(s32 size) { (void)size; abort(); }
u8* getGearDeathblowName(s32 bank, s32 index) { (void)bank; (void)index; abort(); }
void printIntegerToStringBattle(u32 value) { (void)value; abort(); }
s32 freeHeap(void* ptr) { (void)ptr; abort(); }
void __wrap_battleInitPoly4(POLY_FT4* polys, u8 odd, u8 mode) {
    (void)polys; (void)odd; (void)mode;
    abort();
}
void __wrap_loadImageSync(RECT* rect, void* data) { (void)rect; (void)data; abort(); }
s32 __wrap_battleSetupStringInPolyFT4Large(s32 character, POLY_FT4 (*polys)[2], s16 x, s16 y) {
    (void)character; (void)polys; (void)x; (void)y;
    abort();
}

/* Exercise enemy actions without moving a model or drawing text. */
void executeBattleCode(u8 entity);
void executeBattleCode_performAttack(u8 entity, u8 idx, u8 target);
void executeBattleCode_playAbility(u8 entity, u8 idx, u8 target);
void executeBattleCode_hideMonsterName(u8 entity);
void executeBattleCode_setMonsterRestoreMask(u8 entity, u8 idx, u8 target);
void executeBattleCode_removeMonster(u8 entity, u8 idx, u8 target);
void executeBattleCode_setByteStat(u8 entity, u8 idx, u8 target);
void executeBattleCode_addByteStat(u8 entity, u8 idx, u8 target);
void executeBattleCode_setWordStat(u8 entity, u8 idx, u8 target);
void executeBattleCode_addWordStat(u8 entity, u8 idx, u8 target);
s32* pRunningOnDTL;
u16 entitiesHitInCurrentAttackBF[1];
u8 battleTickMain_var0;
sMonsterTurnDisplay previousEntityTurn;
u8 battleTickMainSub0Var1[11];
s16 battleTickMainSub0Var0[11];
s32 damageDonePerAttack[11];
u8 initBattleAttackStatusArray0[11];
void battleTickMainSub0(void);
void performAttackSub2(void);
void setDamageDone(u8 index);
void __real_performAttackSub6(u8 index);

typedef struct {
    unsigned resolutions, damageCalls;
    u16 hitMask, requestedMask, animation;
    u8 actor, attackIndex, damageIndex;
} EnemyAttackTrace;
static EnemyAttackTrace* enemyAttackTrace;

void __wrap_performAttackSub3(u8 actor, u16 mask, u16 animation) {
    EnemyAttackTrace* trace = enemyAttackTrace;
    if (!trace) abort();
    trace->resolutions++;
    trace->actor = actor;
    trace->requestedMask = mask;
    trace->animation = animation;
    trace->attackIndex = battleVar2->m2DC_attackIndex;
    entitiesHitInCurrentAttackBF[0] = trace->hitMask;
}

void __wrap_performAttackSub6(u8 index) {
    EnemyAttackTrace* trace = enemyAttackTrace;
    if (!trace) abort();
    trace->damageCalls++;
    trace->damageIndex = index;
    /* Only mark damage after resolution and while this slot is still current. */
    if (trace->resolutions == 1 && index == battleVar2->m2DA_indexInBattleVar48 &&
        index < sizeof(battleCurrentDamages) / sizeof(battleCurrentDamages[0])) {
        battleCurrentDamages[index].m0_damageValue[0] = 1234;
    }
}

void __real_moveEntityToOtherEntity(u8 actor, u8 target);
void __wrap_moveEntityToOtherEntity(u8 actor, u8 target) { (void)actor; (void)target; abort(); }
void __wrap_moveEntityToShootEntity(u8 actor, u8 target) { (void)actor; (void)target; abort(); }
void logToScreen(const char* fmt, ...) { (void)fmt; abort(); }

typedef struct {
    unsigned textCalls, renders, uploads, syncs;
    int actor, scriptIndex;
    u8 text[2];
    u8* renderedText;
    u16* renderedImage;
    s16 width;
    s32 odd, resultWidth;
    RECT* uploadRect;
    void* uploadData;
    s32 syncMode;
} EnemyAbilityTrace;
static EnemyAbilityTrace* enemyAbilityTrace;

u8* pcVersusMoveText(int entity, int idx) {
    EnemyAbilityTrace* trace = enemyAbilityTrace;
    if (!trace) abort();
    trace->textCalls++;
    trace->actor = entity;
    trace->scriptIndex = idx;
    return trace->text;
}

s32 renderString(u8* text, u16* image, s16 width, s32 odd) {
    EnemyAbilityTrace* trace = enemyAbilityTrace;
    if (!trace) abort();
    trace->renders++;
    trace->renderedText = text;
    trace->renderedImage = image;
    trace->width = width;
    trace->odd = odd;
    return trace->resultWidth;
}

void LoadImage(RECT* rect, void* data) {
    EnemyAbilityTrace* trace = enemyAbilityTrace;
    if (!trace) abort();
    trace->uploads++;
    trace->uploadRect = rect;
    trace->uploadData = data;
}

s32 DrawSync(s32 mode) {
    EnemyAbilityTrace* trace = enemyAbilityTrace;
    if (!trace) abort();
    trace->syncs++;
    trace->syncMode = mode;
    return 0;
}

typedef struct {
    unsigned jumps, cameras;
    u8 actors[2], targets[2];
    s32 masks[2];
} EnemyTurnTrace;
static EnemyTurnTrace* enemyTurnTrace;

s32 __wrap_initJumpData(u8 actor, u8 target) {
    if (!enemyTurnTrace) abort();
    unsigned i = enemyTurnTrace->jumps++;
    if (i < 2) {
        enemyTurnTrace->actors[i] = actor;
        enemyTurnTrace->targets[i] = target;
    }
    return 0;
}

static int checkEnemyTurns(const EnemyTurnTrace* trace) {
    enum { ACTOR = 5 };
    const u8 types[] = {3, 4, 14, 15};
    const struct {
        u8 animation;
        u16 param, mask;
    } expected[] = {
        {0xFD, 1, 6}, {0xFD, 1, 0},
        {0xFC, 0x8123, 0x102}, {0x23, 0x8123, 0x103},
        {0xF7, 0x23, 0x104}, {0xF6, 0x8123, 0x203},
    };

    memset(battleScriptContext, 0, sizeof(battleScriptContext));
    memset(battleCurrentDamages, 0, sizeof(battleCurrentDamages));
    battleScriptContext[0] = (sBattleScriptContext){ .m0_attackType = 2, .m4_valueLow = 1, .m6_mask = 6 };
    battleScriptContext[1] = (sBattleScriptContext){ .m0_attackType = 2, .m4_valueLow = 1, .m6_mask = 0 };
    /* Type zero leaves a gap. Only the special animation copies its mask over the seed. */
    for (int i = 0; i < 4; i++) {
        battleScriptContext[28 + i] = (sBattleScriptContext){
            .m0_attackType = types[i], .m2_animationId = 7, .m4_valueLow = 0x23,
            .m5_valueHigh = 0x81, .m6_mask = 0x200 + i,
        };
    }
    for (int i = 0; i < 6; i++) battleCurrentDamages[i].m16_targetBitMask = 0x100 + i;

    executeBattleCode(ACTOR);
    CHECK(battleVar2->m2DA_indexInBattleVar48 == 6);
    CHECK(trace->jumps == 2);
    CHECK(trace->actors[0] == ACTOR && trace->actors[1] == ACTOR);
    CHECK(trace->targets[0] == 1 && trace->targets[1] == 0);
    CHECK(trace->cameras == 2);
    CHECK(trace->masks[0] == 0x26 && trace->masks[1] == 0x20);
    for (int i = 0; i < 6; i++) {
        const sBattleVar48* entry = &battleCurrentDamages[i];
        CHECK(entry->m23_battleEntityIndex == ACTOR);
        CHECK(entry->m47_battleAnimationToPlay == expected[i].animation);
        CHECK((u16)entry->m3A_animationParam == expected[i].param);
        CHECK(entry->m16_targetBitMask == expected[i].mask);
    }

    /* An empty turn still resets all four arrays at the current queue index. */
    memset(battleScriptContext, 0, sizeof(battleScriptContext));
    sBattleVar48* current = &battleCurrentDamages[6];
    memset(current, 0x5A, sizeof(*current));
    executeBattleCode(ACTOR);
    CHECK(battleVar2->m2DA_indexInBattleVar48 == 6);
    CHECK(trace->jumps == 2 && trace->cameras == 2);
    for (int i = 0; i < 11; i++) {
        CHECK(current->m0_damageValue[i] == 0);
        CHECK(current->m18_damageType[i] == 0xFF);
        CHECK(current->m24_totalDamages[i] == 0);
        CHECK(current->m3C_totalDamageColors[i] == 0xFF);
    }
    return 0;
}

static int enemyTurns(void) {
    sBattleScriptContext savedScript[32];
    sBattleVar48 savedDamages[32];
    sBattleVar2 vars = {0};
    sBattleVar2* savedVars = battleVar2;
    s32 dtl = -1;
    s32* savedDTL = pRunningOnDTL;
    EnemyTurnTrace trace = {0};
    EnemyTurnTrace* savedTrace = enemyTurnTrace;
    memcpy(savedScript, battleScriptContext, sizeof(savedScript));
    memcpy(savedDamages, battleCurrentDamages, sizeof(savedDamages));
    battleVar2 = &vars;
    pRunningOnDTL = &dtl;
    enemyTurnTrace = &trace;

    int failed = checkEnemyTurns(&trace);

    enemyTurnTrace = savedTrace;
    pRunningOnDTL = savedDTL;
    battleVar2 = savedVars;
    memcpy(battleCurrentDamages, savedDamages, sizeof(savedDamages));
    memcpy(battleScriptContext, savedScript, sizeof(savedScript));
    return failed;
}

static int checkEnemyAttack(const EnemyAttackTrace* trace, u16 firstMask, u16 expectedFirstMask) {
    enum { ACTOR = 5, IDX = 7, OPERAND = 9, ANIMATION = 0x32, QUEUE = 4 };
    sBattleVar48 expected[QUEUE];
    memset(battleScriptContext, 0, sizeof(battleScriptContext));
    battleScriptContext[IDX] = (sBattleScriptContext){
        .m0_attackType = 1, .m1_operand = OPERAND, .m2_animationId = ANIMATION, .m3_nameIndex = 0,
        .m4_valueLow = 0x23, .m5_valueHigh = 0x81, .m6_mask = 6,
    };

    /* A leading animation puts the first approach away from slot zero. */
    memset(expected, 0x5A, sizeof(expected));
    expected[0].m47_battleAnimationToPlay = 0xFC;
    expected[0].m16_targetBitMask = 0x100;
    expected[1].m47_battleAnimationToPlay = 0xFD;
    expected[1].m16_targetBitMask = firstMask;
    expected[2].m47_battleAnimationToPlay = 0x23;
    expected[2].m16_targetBitMask = 0x40;
    expected[3].m47_battleAnimationToPlay = 0xFD;
    expected[3].m16_targetBitMask = 0x80;
    memset(battleCurrentDamages, 0, sizeof(battleCurrentDamages));
    memcpy(battleCurrentDamages, expected, sizeof(expected));
    expected[1].m16_targetBitMask = expectedFirstMask;
    battleVar2->m2DA_indexInBattleVar48 = QUEUE;
    entitiesHitInCurrentAttackBF[0] = 0;

    executeBattleCode_performAttack(ACTOR, IDX, 1);
    CHECK(trace->resolutions == 1);
    CHECK(trace->actor == ACTOR);
    CHECK(trace->requestedMask == 6);
    CHECK(trace->animation == ANIMATION);
    CHECK(trace->attackIndex == OPERAND + 1);
    CHECK(trace->damageCalls == 1);
    CHECK(trace->damageIndex == QUEUE);
    CHECK(battleVar2->m2DA_indexInBattleVar48 == QUEUE + 1);
    CHECK(memcmp(battleCurrentDamages, expected, sizeof(expected)) == 0);

    const sBattleVar48* strike = &battleCurrentDamages[QUEUE];
    CHECK(strike->m0_damageValue[0] == 1234);
    CHECK(strike->m23_battleEntityIndex == ACTOR);
    CHECK(strike->m16_targetBitMask == trace->hitMask);
    CHECK(strike->m47_battleAnimationToPlay == ANIMATION);
    CHECK((u16)strike->m3A_animationParam == 0x8123);
    return 0;
}

static int enemyAttack(u16 hitMask, u16 firstMask, u16 expectedFirstMask) {
    sBattleScriptContext savedScript[32];
    sBattleVar48 savedDamages[32];
    sBattleVar2 vars = {0};
    sBattleVar2* savedVars = battleVar2;
    u16 savedHitMask = entitiesHitInCurrentAttackBF[0];
    EnemyAttackTrace trace = { .hitMask = hitMask };
    EnemyAttackTrace* savedTrace = enemyAttackTrace;
    memcpy(savedScript, battleScriptContext, sizeof(savedScript));
    memcpy(savedDamages, battleCurrentDamages, sizeof(savedDamages));
    battleVar2 = &vars;
    enemyAttackTrace = &trace;

    int failed = checkEnemyAttack(&trace, firstMask, expectedFirstMask);

    enemyAttackTrace = savedTrace;
    entitiesHitInCurrentAttackBF[0] = savedHitMask;
    battleVar2 = savedVars;
    memcpy(battleCurrentDamages, savedDamages, sizeof(savedDamages));
    memcpy(battleScriptContext, savedScript, sizeof(savedScript));
    return failed;
}

typedef struct {
    s32 amount;
    u8 kind;
    u16 total;
    u8 color;
} DamageHit;

static int resetDamageTotals(void) {
    sBattleVar48 queued[32];
    u8 index = battleVar2->m2DA_indexInBattleVar48;
    memcpy(queued, battleCurrentDamages, sizeof(queued));
    for (int i = 0; i < 11; i++) {
        damageDonePerAttack[i] = 1234;
        initBattleAttackStatusArray0[i] = 4;
    }

    battleTickMainSub0();
    CHECK(battleVar2->m2DA_indexInBattleVar48 == index);
    for (int i = 0; i < 11; i++) {
        CHECK(battleTickMainSub0Var0[i] == 0);
        CHECK(battleTickMainSub0Var1[i] == 0xFF);
        CHECK(damageDonePerAttack[i] == 1234);
        CHECK(initBattleAttackStatusArray0[i] == 4);
    }
    CHECK(memcmp(battleCurrentDamages, queued, sizeof(queued)) == 0);
    return 0;
}

static int queueDamageHits(u8 index, const DamageHit hits[11], int apply) {
    /* Only the four arrays in this entry may change. Keep the full queue for both checks. */
    sBattleVar48 expected[32];
    sBattleVar48* entry = &expected[index];
    memcpy(expected, battleCurrentDamages, sizeof(expected));
    battleVar2->m2DA_indexInBattleVar48 = index;
    for (int i = 0; i < 11; i++) {
        damageDonePerAttack[i] = hits[i].amount;
        initBattleAttackStatusArray0[i] = hits[i].kind;
        entry->m0_damageValue[i] = 0;
        entry->m18_damageType[i] = 0xFF;
        entry->m24_totalDamages[i] = 0;
        entry->m3C_totalDamageColors[i] = 0xFF;
    }
    performAttackSub2();
    CHECK(battleVar2->m2DA_indexInBattleVar48 == index);
    CHECK(memcmp(battleCurrentDamages, expected, sizeof(expected)) == 0);

    for (int i = 0; i < 11; i++) {
        entry->m0_damageValue[i] = hits[i].amount;
        entry->m18_damageType[i] = hits[i].kind;
        entry->m24_totalDamages[i] = hits[i].total;
        entry->m3C_totalDamageColors[i] = hits[i].color;
    }
    if (apply) {
        CHECK(battleVar1->mAD_drawGearHud == 1);
        __real_performAttackSub6(index);
    } else {
        setDamageDone(index);
    }

    for (int i = 0; i < 11; i++) {
        CHECK((u16)battleTickMainSub0Var0[i] == hits[i].total);
        CHECK(battleTickMainSub0Var1[i] == hits[i].color);
    }
    CHECK(memcmp(battleCurrentDamages, expected, sizeof(expected)) == 0);
    return 0;
}

static int checkDamageMerges(void) {
    /* Each pair starts at six. A third hit changes only the per-hit fields. */
    const struct {
        u8 firstKind;
        DamageHit second;
        u8 otherKind;
    } pairs[] = {
        {5, {4, 0, 10, 5}, 1},  /* MP */
        {0, {8, 5, 14, 0}, 10}, /* fuel */
        {2, {6, 2, 12, 2}, 4},  /* miss */
        {2, {4, 5, 2, 2}, 3},
        {2, {6, 5, 0, 0}, 7},
        {2, {8, 5, 2, 0}, 9},
        {5, {4, 2, 2, 5}, 6},
        {5, {6, 2, 0, 2}, 8},
        {5, {8, 2, 2, 2}, 11},
    };
    DamageHit hits[11];
    for (int i = 0; i < 9; i++) hits[i] = (DamageHit){6, pairs[i].firstKind, 6, pairs[i].firstKind};
    hits[9] = (DamageHit){0, 0xFF, 0, 0xFF};
    hits[10] = (DamageHit){9000, 0, 9000, 0};
    CHECK(queueDamageHits(1, hits, 0) == 0);

    for (int i = 0; i < 9; i++) hits[i] = pairs[i].second;
    hits[10].total = 18000;
    CHECK(queueDamageHits(2, hits, 0) == 0);

    for (int i = 0; i < 9; i++) {
        hits[i].amount = 1;
        hits[i].kind = pairs[i].otherKind;
    }
    hits[10].total = 27000;
    CHECK(queueDamageHits(3, hits, 0) == 0);

    /* The queue stores the unsigned bits, but the next heal uses the signed sum. */
    hits[10].total = 36000;
    CHECK(queueDamageHits(4, hits, 0) == 0);
    CHECK(battleTickMainSub0Var0[10] == -29536);
    hits[10] = (DamageHit){1, 2, 29537, 2};
    CHECK(queueDamageHits(5, hits, 0) == 0);
    return 0;
}

enum { DAMAGE_TARGET = 1, DAMAGE_ATTACK = 7 };

static int checkDamageAttack(void) {
    DamageHit hits[11];
    CHECK(resetDamageTotals() == 0);
    for (int i = 0; i < 11; i++) hits[i] = (DamageHit){0, 0xFF, 0, 0xFF};
    hits[DAMAGE_TARGET] = (DamageHit){6, 5, 6, 5};
    CHECK(queueDamageHits(6, hits, 0) == 0);

    memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
    isBattleSlotFilled.m0_isBattleSlotFilled[DAMAGE_TARGET] = 1;
    battleEntities.m0_entities[DAMAGE_TARGET] = (sBattleEntity){ .m0_base.m4C_HP = 100 };
    battleBssBlock.m4_visualEntities[DAMAGE_TARGET].m4_isGear = 0;
    /* The fixture keeps the amount read by applyChangeToHpOrMp in a separate queue. */
    battleBssBlock.m138_currentDamages[DAMAGE_ATTACK].m0_damageValue[DAMAGE_TARGET] = 4;
    battleVar1->mAD_drawGearHud = 1;
    hits[DAMAGE_TARGET] = (DamageHit){4, 0, 10, 5};
    CHECK(queueDamageHits(DAMAGE_ATTACK, hits, 1) == 0);
    CHECK(battleEntities.m0_entities[DAMAGE_TARGET].m0_base.m4C_HP == 96);
    CHECK(battleVar2->m2EB_hpChanged[DAMAGE_TARGET] == 1);
    CHECK(battleVar1->mAD_drawGearHud == 0);
    return 0;
}

static int multiHitTotals(void) {
    sBattleVar1 display = {0};
    sBattleVar2 vars = {0};
    sBattleVar1* savedDisplay = battleVar1;
    sBattleVar2* savedVars = battleVar2;
    BattleBss_800D2DCC savedFilled = isBattleSlotFilled;
    sBattleEntity savedTarget = battleEntities.m0_entities[DAMAGE_TARGET];
    u8 savedGear = battleBssBlock.m4_visualEntities[DAMAGE_TARGET].m4_isGear;
    u16 savedAmount = battleBssBlock.m138_currentDamages[DAMAGE_ATTACK].m0_damageValue[DAMAGE_TARGET];
    sBattleVar48 savedDamages[32];
    s32 savedHits[11];
    s16 savedTotals[11];
    u8 savedKinds[11], savedColors[11];
    memcpy(savedDamages, battleCurrentDamages, sizeof(savedDamages));
    memcpy(savedHits, damageDonePerAttack, sizeof(savedHits));
    memcpy(savedKinds, initBattleAttackStatusArray0, sizeof(savedKinds));
    memcpy(savedTotals, battleTickMainSub0Var0, sizeof(savedTotals));
    memcpy(savedColors, battleTickMainSub0Var1, sizeof(savedColors));
    battleVar1 = &display;
    battleVar2 = &vars;
    memset(battleCurrentDamages, 0x5A, sizeof(battleCurrentDamages));
    memset(battleTickMainSub0Var0, 0x5A, sizeof(battleTickMainSub0Var0));
    memset(battleTickMainSub0Var1, 0x5A, sizeof(battleTickMainSub0Var1));

    int failed = resetDamageTotals() || checkDamageMerges() || checkDamageAttack();

    memcpy(battleTickMainSub0Var1, savedColors, sizeof(savedColors));
    memcpy(battleTickMainSub0Var0, savedTotals, sizeof(savedTotals));
    memcpy(initBattleAttackStatusArray0, savedKinds, sizeof(savedKinds));
    memcpy(damageDonePerAttack, savedHits, sizeof(savedHits));
    memcpy(battleCurrentDamages, savedDamages, sizeof(savedDamages));
    battleBssBlock.m138_currentDamages[DAMAGE_ATTACK].m0_damageValue[DAMAGE_TARGET] = savedAmount;
    battleBssBlock.m4_visualEntities[DAMAGE_TARGET].m4_isGear = savedGear;
    battleEntities.m0_entities[DAMAGE_TARGET] = savedTarget;
    isBattleSlotFilled = savedFilled;
    battleVar2 = savedVars;
    battleVar1 = savedDisplay;
    return failed;
}

enum { ABILITY_ACTOR = 5, ABILITY_QUEUE = 2 };

static int checkAbilityQueue(const EnemyAbilityTrace* trace, int count) {
    const struct {
        u8 animation;
        u16 param;
    } expected[] = {
        {0xFA, 7}, {0xF7, 0x1E}, {0xF8, 7}, {0xF4, 0x8123},
        {0xF7, 0x1E}, {0xF8, 7}, {0xF4, 0x45D6},
        {0xF4, 0x2B94},
    };
    const sBattleVar48* queue = &battleCurrentDamages[ABILITY_QUEUE];
    const sBattleVar48 next = { .m16_targetBitMask = 0x100 + count };

    CHECK(battleVar2->m2DA_indexInBattleVar48 == ABILITY_QUEUE + count);
    for (int i = 0; i < count; i++) {
        CHECK(queue[i].m23_battleEntityIndex == ABILITY_ACTOR);
        CHECK(queue[i].m47_battleAnimationToPlay == expected[i].animation);
        CHECK((u16)queue[i].m3A_animationParam == expected[i].param);
        CHECK(queue[i].m16_targetBitMask == 0x100 + i);
    }
    CHECK(memcmp(&queue[count], &next, sizeof(next)) == 0);
    CHECK(trace->textCalls == 1);
    CHECK(trace->renders == 1);
    CHECK(trace->uploads == 1);
    CHECK(trace->syncs == 1);
    return 0;
}

static int checkEnemyAbilities(const EnemyAbilityTrace* trace) {
    enum { FIRST = 9, SECOND, UNNAMED };
    u16 image[0x3C * 13] = {0};
    sMonsterTurnDisplay expectedTurn = {0};
    sMonsterTurnSub* label = &previousEntityTurn.m8_nameLabels[7];
    for (int i = 0; i < 8; i++) expectedTurn.m8_nameLabels[i].m5E_currentMonsterNameStringWidth = 10 + i;
    expectedTurn.m8_nameLabels[7].m58_ramBufferFromMonsterName = image;
    expectedTurn.m8_nameLabels[7].m50_monsterNameVRamRect = (RECT){12, 34, 0x3C, 13};
    memcpy(&previousEntityTurn, &expectedTurn, sizeof(expectedTurn));
    expectedTurn.m8_nameLabels[7].m5E_currentMonsterNameStringWidth = trace->resultWidth;
    battleTickMain_var0 = 7;

    memset(battleScriptContext, 0, sizeof(battleScriptContext));
    battleScriptContext[FIRST] = (sBattleScriptContext){
        .m3_nameIndex = 3, .m4_valueLow = 0x23, .m5_valueHigh = 0x81,
    };
    battleScriptContext[SECOND] = (sBattleScriptContext){
        .m3_nameIndex = 4, .m4_valueLow = 0xD6, .m5_valueHigh = 0x45,
    };
    battleScriptContext[UNNAMED] = (sBattleScriptContext){
        .m3_nameIndex = 0, .m4_valueLow = 0x94, .m5_valueHigh = 0x2B,
    };
    memset(battleCurrentDamages, 0, sizeof(battleCurrentDamages));
    battleVar2->m2DA_indexInBattleVar48 = ABILITY_QUEUE;
    for (int i = 0; i <= 8; i++) battleCurrentDamages[ABILITY_QUEUE + i].m16_targetBitMask = 0x100 + i;

    executeBattleCode_playAbility(ABILITY_ACTOR, FIRST, 1);
    CHECK(checkAbilityQueue(trace, 4) == 0);
    CHECK(battleTickMain_var0 == 8);
    CHECK(trace->actor == ABILITY_ACTOR && trace->scriptIndex == FIRST);
    CHECK(trace->renderedText == trace->text && trace->renderedImage == image);
    CHECK(trace->width == 0x39 && trace->odd == 1);
    CHECK(trace->uploadRect == &label->m50_monsterNameVRamRect && trace->uploadData == image);
    CHECK(trace->syncMode == 0);
    CHECK(label->m5E_currentMonsterNameStringWidth == trace->resultWidth);

    /* Hiding the last label does not free it. Only the show is suppressed. */
    executeBattleCode_playAbility(ABILITY_ACTOR, SECOND, 1);
    CHECK(checkAbilityQueue(trace, 7) == 0);
    CHECK(battleTickMain_var0 == 8);
    CHECK(memcmp(&previousEntityTurn, &expectedTurn, sizeof(expectedTurn)) == 0);

    executeBattleCode_playAbility(ABILITY_ACTOR, UNNAMED, 1);
    CHECK(checkAbilityQueue(trace, 8) == 0);
    CHECK(battleTickMain_var0 == 8);

    battleTickMain_var0 = 0;
    executeBattleCode_hideMonsterName(ABILITY_ACTOR);
    CHECK(checkAbilityQueue(trace, 8) == 0);
    CHECK(battleTickMain_var0 == 0);
    CHECK(memcmp(&previousEntityTurn, &expectedTurn, sizeof(expectedTurn)) == 0);
    return 0;
}

static int enemyAbilities(void) {
    sBattleScriptContext savedScript[32];
    sBattleVar48 savedDamages[32];
    sBattleVar2 vars = {0};
    sBattleVar2* savedVars = battleVar2;
    u8 savedCount = battleTickMain_var0;
    sMonsterTurnDisplay savedTurn = previousEntityTurn;
    EnemyAbilityTrace trace = { .text = {0x42, 0}, .resultWidth = 23 };
    EnemyAbilityTrace* savedTrace = enemyAbilityTrace;
    memcpy(savedScript, battleScriptContext, sizeof(savedScript));
    memcpy(savedDamages, battleCurrentDamages, sizeof(savedDamages));
    battleVar2 = &vars;
    enemyAbilityTrace = &trace;

    int failed = checkEnemyAbilities(&trace);

    enemyAbilityTrace = savedTrace;
    previousEntityTurn = savedTurn;
    battleTickMain_var0 = savedCount;
    battleVar2 = savedVars;
    memcpy(battleCurrentDamages, savedDamages, sizeof(savedDamages));
    memcpy(battleScriptContext, savedScript, sizeof(savedScript));
    return failed;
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

#if defined(VERSION_US)
static int defendConfirmation(void) {
    enum { OTHER = 0, ACTOR = 1, DEFEND_MENU = 3, CONFIRM = 4 };
    sBattleVar2 vars = {
        .m2D3_currentEntityTurn = ACTOR,
        .m2DD_currentActiveBattleMenu = DEFEND_MENU,
        .m2EA_notDefending = 1,
    };
    sBattleVar2* savedVars = battleVar2;
    sBattleEntity* actor = &pBattleEntities->m0_entities[ACTOR];
    sBattleEntity* other = &pBattleEntities->m0_entities[OTHER];
    sBattleEntity savedActor, savedOther, expectedOther;
    BattleBss_800D2DCC savedSlots = isBattleSlotFilled;
    u8 savedInput = battleInputButton;
    u8 savedIndex = pBattleEntities->m5FC2_battleGetSlotStatusSub_current28Index;
    u8 savedMode = battleEntities.m5F24_gearTurn.m28_mode;
    u8 savedTick = pBattleEntities->m5FC7_battleTickMain_var1;

    /* The host fixture has no detected Perfect Works disc parts. */
    CHECK(!pcPerfectWorks(PW_DEFEND_AP));
    memcpy(&savedActor, actor, sizeof(savedActor));
    memcpy(&savedOther, other, sizeof(savedOther));
    actor->m15A_flags = 0x10;
    other->m15A_flags = 0x20;
    memcpy(&expectedOther, other, sizeof(expectedOther));
    isBattleSlotFilled.m0_isBattleSlotFilled[ACTOR] = 1;
    isBattleSlotFilled.m0_isBattleSlotFilled[OTHER] = 1;
    battleEntities.m5F24_gearTurn.m28_mode = 0;
    pBattleEntities->m5FC2_battleGetSlotStatusSub_current28Index = 5;
    battleVar2 = &vars;
    battleInputButton = CONFIRM;

    drawCircleMenuDefend(ACTOR);
    u8 actorFlags = actor->m15A_flags;
    int otherUnchanged = memcmp(other, &expectedOther, sizeof(expectedOther)) == 0;
    u8 otherOccupied = isBattleSlotFilled.m0_isBattleSlotFilled[OTHER];
    u8 index = pBattleEntities->m5FC2_battleGetSlotStatusSub_current28Index;

    memcpy(actor, &savedActor, sizeof(savedActor));
    memcpy(other, &savedOther, sizeof(savedOther));
    isBattleSlotFilled = savedSlots;
    battleEntities.m5F24_gearTurn.m28_mode = savedMode;
    pBattleEntities->m5FC2_battleGetSlotStatusSub_current28Index = savedIndex;
    pBattleEntities->m5FC7_battleTickMain_var1 = savedTick;
    battleVar2 = savedVars;
    battleInputButton = savedInput;

    CHECK(actorFlags == 0x11);
    CHECK(otherUnchanged);
    CHECK(otherOccupied == 1);
    CHECK(index == 0);
    CHECK(vars.m2DE_actionDone == 1);
    CHECK(vars.m2EA_notDefending == 0);
    CHECK(vars.m2DB_turnEnded == 0);
    CHECK(vars.m2E3_hasAttacked == 0);
    return 0;
}
#endif

static int gearCharge(u16 startingFuel, u16 expectedFuel) {
    sBattleVar2 vars = {0};
    sBattleVar2* savedVars = battleVar2;
    sBattleEntity* actor = &battleEntities.m0_entities[GEAR_ACTOR];
    sBattleEntity savedActor = *actor;
    BattleBss_800D2C0A savedFuelCosts = D_800D2C0A;
    u8 savedInput = battleInputButton;
    u8 savedIndex = pBattleEntities->m5FC2_battleGetSlotStatusSub_current28Index;
    u8 savedTick = pBattleEntities->m5FC7_battleTickMain_var1;

    *actor = (sBattleEntity){ .m15A_flags = 0x80, .mA4_gear = {
        .m38_fuel = startingFuel, .m3A_maxFuel = 1000,
    } };
    vars.m2EB_hpChanged[GEAR_ACTOR] = 0;
    vars.m2EA_notDefending = 1;
    vars.m2DE_actionDone = 0;
    battleVar2 = &vars;
    battleInputButton = 4;
    D_800D2C0A = (BattleBss_800D2C0A){ .m28_refuel = 70 };

    drawGearCircleMenuCharge(GEAR_ACTOR);
    u16 fuel = actor->mA4_gear.m38_fuel;

    *actor = savedActor;
    battleVar2 = savedVars;
    battleInputButton = savedInput;
    D_800D2C0A = savedFuelCosts;
    pBattleEntities->m5FC2_battleGetSlotStatusSub_current28Index = savedIndex;
    pBattleEntities->m5FC7_battleTickMain_var1 = savedTick;

    CHECK(fuel == expectedFuel);
    CHECK(vars.m2EB_hpChanged[GEAR_ACTOR] == 1);
    CHECK(vars.m2EA_notDefending == 0);
    CHECK(vars.m2DE_actionDone == 1);
    return 0;
}

/* Story answers by default. In the synthetic roster, slots 3 and 4 belong to Player 1. */
typedef enum { ROSTER_STORY, ROSTER_ENEMY_TEAMS, ROSTER_MIXED } TestRoster;
static TestRoster testRoster;
int pcArenaRosterEnemyTeams(void) { return testRoster == ROSTER_ENEMY_TEAMS; }
int pcArenaRosterMixed(void) { return testRoster == ROSTER_MIXED; }
int pcArenaRosterSide(int entity) { return testRoster != ROSTER_STORY && entity >= 5; }
int pcVersusRosterResult(unsigned mask) { (void)mask; abort(); } /* practice uses the ordinary win conditions */
u16 jumpAnimationActiveActorBF;
void checkWinConditions(void);
void pcVersusRosterSpaceTeams(void) {}
void pcGauntletSpaceGears(void) {}
u8 battlePartyLayoutType;
sBattleMechaInitData* battleLoadDataVar2 = &nativeMechaInitData;
void batteLoaderPhase1_1(void);
#endif

/* Only the formation cases put party members on the second side. */
static int mirrorParty, partyRules;
int pcVersusMirrorSlot(int entity) { return mirrorParty && entity >= 3 && entity < 6; }
int pcVersusPartyRules(int entity) { return partyRules && pcVersusMirrorSlot(entity); }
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
void __wrap_removeTargetSelectionCursors(void) {
    if (selectorCancelTrace) selectorCancelTrace->cursorRemovals++;
}
static u16 blinkMask;
static s32 cameraMask;
static u16 previousBlinkMask;
static s32 previousCameraMask;
void updateCharacterBlinkingTask(u16 mask) { previousBlinkMask = blinkMask; blinkMask = mask; }
void setCameraVisibleEntities(s32 mask) {
#ifdef PLATFORM_PC
    if (enemyTurnTrace) {
        unsigned i = enemyTurnTrace->cameras++;
        if (i < 2) enemyTurnTrace->masks[i] = mask;
        return;
    }
#endif
    previousCameraMask = cameraMask;
    cameraMask = mask;
}
void __wrap_removeBillyWindow(u8 entity, u8 mode) {
    if (!selectorCancelTrace) return;
    selectorCancelTrace->windowCleanups++;
    selectorCancelTrace->windowEntity = entity;
    selectorCancelTrace->windowMode = mode;
}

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
u8 useAbility(u8 entity, u8 cmd, u8 page);
u16 bitmaskCharacterReverse[16] = {
    1u << 15, 1u << 14, 1u << 13, 1u << 12, 1u << 11, 1u << 10, 1u << 9, 1u << 8,
    1u << 7, 1u << 6, 1u << 5, 1u << 4, 1u << 3, 1u << 2, 1u << 1, 1u
};

int pcVersusEnemyItemMenu(void) { return 0; }
int pcVersusEnemyItemTarget(u8 entity, u16 flags) { (void)entity; (void)flags; return -1; }
int pcVersusInitCommandTargets(u8 actor, u16 flags, int useSelfTargets) {
    (void)actor; (void)flags; (void)useSelfTargets;
    return 0;
}
static int practice;
int pcVersusSession(void) { return practice ? PC_VERSUS_IN : PC_VERSUS_IDLE; }
int pcArenaPractice(void) { return practice; }

/* The last reload must still refill Billy's gun without removing the item in practice. */
static int reloadAmmo(void) {
    enum { ITEM = 50, SLOT = 3 };
    battleAmmoItemIds[SLOT] = ITEM;
    battleAmmoItemCounts[SLOT] = 1;
    battleEntities.m5518_items[ITEM - 2].m6_id = 9;
    battleEntities.m5518_items[ITEM - 2].m3_ammoCount = 12;
    gameState.m26C_party[4].m4_weaponSlots[0].m1[1] = 9;
    for (int on = 1; on >= 0; on--) {
        practice = on;
        gameStateAmmoByWeaponItem[ITEM] = 0;
        CHECK(useItemInSlot(0, 1, 1, 1) == 2);
        CHECK(gameStateAmmoByWeaponItem[ITEM] == 12);
        CHECK(battleAmmoItemIds[SLOT] == (on ? ITEM : 0));
        CHECK(battleAmmoItemCounts[SLOT] == on);
    }
    return 0;
}

/* The battle event's flags cheats.c reads (no battle event here). */
u8 needBattleEventOverlay;
u8 battleEventMenuEnabled;
int pcVersusPartySlot(int slot) { return slot; }
u16 pcVersusGroupTargets(u8 selected, u16 eligible, int rowOnly) {
    (void)selected; (void)eligible; (void)rowOnly;
    abort();
}

static int targetChoiceButton = -1;
static unsigned targetChoiceReads;
typedef struct {
    const u16* casterEP;
    u16 epAtInput;
} TargetChoiceEP;
static TargetChoiceEP* targetChoiceEP;
/* A multi-frame picker script: one button per pump call, in order. When it is
 * set it replaces targetChoiceButton; a read past its end aborts. */
static const int* targetChoiceScript;
static unsigned targetChoiceScriptLength;

void __wrap_battleRenderDebugAndMain(void) {
    int button;

    if (enemyTurnTrace) abort();
    if (targetChoiceScript) {
        if (targetChoiceReads >= targetChoiceScriptLength) {
            fputs("Battle target input pump read past its script\n", stderr);
            abort();
        }
        button = targetChoiceScript[targetChoiceReads];
    } else {
        if (targetChoiceButton < 0 || targetChoiceReads != 0) {
            fputs("Unexpected battle target input pump call\n", stderr);
            abort();
        }
        button = targetChoiceButton;
    }
    if (targetChoiceEP) {
        targetChoiceEP->epAtInput = *targetChoiceEP->casterEP;
    }
    battleInputButton = button;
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

/* Right then Confirm in the real Item target picker: the cursor moves off the
 * default recipient before it is confirmed. sameGroup 0: single target (flags
 * 0), Right skips the KO ally 1 and lands on ally 2. sameGroup 1: same
 * position group (flags 2), Right leaves the default group {0, 1} for ally 2,
 * whose group Confirm hands off. */
static int itemTargetMove(int sameGroup) {
    enum { FIRST_ALLY = 0, SECOND_ALLY = 1, THIRD_ALLY = 2, ACTOR = 2, PRIOR_TARGET = 3 };
    enum { ITEM = 1, COUNT = 3, ROW = 1, COL = 1, SLOT = ROW * 2 + COL };
    enum { ITEM_MENU = 2, SINGLE_TARGET = 0, SAME_POSITION_GROUP = 2 };
    enum { REMAINING_AP = 4, DAMAGE_INDEX = 1, KO_STATUS = 0x8000 };
    enum { RIGHT_BUTTON = 0, CONFIRM_BUTTON = 4, SENTINEL_MASK = 0x0800 };
    static const int script[] = { RIGHT_BUTTON, CONFIRM_BUTTON };
    const u16 moved = 1u << THIRD_ALLY;
    /* What the picker shows on the first frame, before Right is read. */
    const u16 firstFrame = sameGroup ? (1u << FIRST_ALLY) | (1u << SECOND_ALLY) : 1u << FIRST_ALLY;
    const u16 eligible = sameGroup ? 0x0007 : (1u << FIRST_ALLY) | (1u << THIRD_ALLY);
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

    /* On-foot allies 0-2, filled and visible on one line (Z = 0). */
    for (int slot = FIRST_ALLY; slot <= THIRD_ALLY; slot++) {
        isBattleSlotFilled.m0_isBattleSlotFilled[slot] = 1;
        battleEntities.m0_entities[slot].m0_base.m4C_HP = 100;
    }
    if (sameGroup) {
        /* Allies 0 and 1 share position group 1; ally 1 stands left of ally 0
         * and ally 2 alone, to its right. mA_X is u16 (retail reads lhu), so
         * the line sits at X >= 0: at X = -10 ally 1 would read as 65526, to
         * the right, and its squared distance would overflow s32 below ally
         * 2's in selectNewSlotByDirection. */
        battleVisualEntities[FIRST_ALLY].m0_positionSlot = 1;
        battleVisualEntities[SECOND_ALLY].m0_positionSlot = 1;
        battleVisualEntities[THIRD_ALLY].m0_positionSlot = 0;
        battleVisualEntities[FIRST_ALLY].mA_X = 20;
        battleVisualEntities[SECOND_ALLY].mA_X = 10;
        battleVisualEntities[THIRD_ALLY].mA_X = 30;
    } else {
        /* Ally 1 is KO and nearer to the right than ally 2. */
        battleEntities.m0_entities[SECOND_ALLY].m0_base.m4C_HP = 0;
        battleEntities.m0_entities[SECOND_ALLY].m0_base.m7C_statusFlags[0] = KO_STATUS;
        battleVisualEntities[FIRST_ALLY].mA_X = 0;
        battleVisualEntities[SECOND_ALLY].mA_X = 10;
        battleVisualEntities[THIRD_ALLY].mA_X = 20;
    }

    battleEffectBF.m42_ids[SLOT] = ITEM;
    battleEffectBF.m12_counts[SLOT] = COUNT;
    D_800D2204[ITEM].m0_targetFlags = sameGroup ? SAME_POSITION_GROUP : SINGLE_TARGET;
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
    previousCameraMask = SENTINEL_MASK;
    previousBlinkMask = SENTINEL_MASK;
    battleInputButton = 8;

    targetChoiceButton = -1;
    targetChoiceScript = script;
    targetChoiceScriptLength = sizeof(script) / sizeof(script[0]);
    targetChoiceReads = 0;

    u8 result = useItemInSlot(ACTOR, COL, ROW, 0);
    unsigned reads = targetChoiceReads;
    targetChoiceScript = NULL;
    targetChoiceScriptLength = 0;

    /* Both scripted buttons consumed, one per frame, and no more. */
    CHECK(reads == 2);
    CHECK(result == 1);
    CHECK(abilitySelectedTarget == THIRD_ALLY);
    /* Confirm hands off the moved slot's mask, not the default's. */
    CHECK(abilityTargetBitmask == (sameGroup ? moved : eligible));
    CHECK(blinkMask == moved);
    CHECK(cameraMask == moved);
    /* The first frame followed the default before Right moved the cursor. */
    CHECK(previousBlinkMask == firstFrame);
    CHECK(previousCameraMask == firstFrame);
    /* From ally 2 only Left leads anywhere (to an eligible ally). */
    CHECK(battleG3->mE6_isDirectionEnabled[0] == 0);
    CHECK(battleG3->mE6_isDirectionEnabled[1] == 0);
    CHECK(battleG3->mE6_isDirectionEnabled[2] == 1);
    CHECK(battleG3->mE6_isDirectionEnabled[3] == 0);
    CHECK(nativeBattleDisplay.mC6_isTargetSelectionCursorVisible == 1);
    CHECK(nativeBattleDisplay.mB7_openMenuType == 0);
    CHECK(battleEffectBF.m42_ids[SLOT] == ITEM);
    CHECK(battleEffectBF.m12_counts[SLOT] == COUNT);
    CHECK(nativeBattleVars.m2D4_remainingAP == REMAINING_AP);
    CHECK(nativeBattleVars.m2DA_indexInBattleVar48 == DAMAGE_INDEX);
    CHECK(memcmp(battleCurrentDamages, savedDamages, sizeof(savedDamages)) == 0);
    CHECK(nativeBattleVars.m2DE_actionDone == 0);
    CHECK(nativeBattleVars.m2DB_turnEnded == 0);
    printf("Item target move (%s): Right then Confirm, %u scripted inputs, target %u, mask 0x%04X\n",
           sameGroup ? "same group" : "single", reads, abilitySelectedTarget, abilityTargetBitmask);
    return 0;
}

/* Confirm on an empty Item cell buzzes and leaves the list, picker and turn alone. */
static int itemEmptySlotReject(void) {
    enum { ACTOR = 2, PRIOR_TARGET = 3 };
    enum { ITEM = 1, COUNT = 3, ITEM_SLOT = 3, EMPTY_COL = 0, EMPTY_ROW = 0 };
    enum { ITEM_MENU = 2, SAME_POSITION_GROUP = 2, REMAINING_AP = 4, DAMAGE_INDEX = 1 };
    enum { PRESET_TARGET = 0x5A, PRESET_BITMASK = 0x1234, EMPTY_SOUND = 0x4F };
    const u16 priorBlink = 1u << PRIOR_TARGET;
    const s32 priorCamera = priorBlink | (1u << ACTOR);
    unsigned savedSounds = battleSoundRequests;
    u8 savedSound = lastBattleSound;
    sBattleVar48 savedDamages[32];
    u8 presetPriorities[sizeof(targetsPerPriority)];

    memset(&nativeBattleDisplay, 0, sizeof(nativeBattleDisplay));
    memset(&nativeBattleVars, 0, sizeof(nativeBattleVars));
    memset(&nativeTargetCursor, 0, sizeof(nativeTargetCursor));
    memset(&battleEffectBF, 0, sizeof(battleEffectBF));
    memset(D_800D2204, 0, sizeof(D_800D2204));
    memset(battleCurrentDamages, 0, sizeof(battleCurrentDamages));
    battleCurrentDamages[0].m16_targetBitMask = priorBlink;
    memcpy(savedDamages, battleCurrentDamages, sizeof(savedDamages));
    for (size_t i = 0; i < sizeof(targetsPerPriority); i++) {
        targetsPerPriority[i] = (u8)(0x10 + i);
    }
    memcpy(presetPriorities, targetsPerPriority, sizeof(presetPriorities));
    abilitySelectedTarget = PRESET_TARGET;
    abilityTargetBitmask = PRESET_BITMASK;

    /* One occupied control cell; the confirmed cell (col 0, row 0) is empty. */
    battleEffectBF.m42_ids[ITEM_SLOT] = ITEM;
    battleEffectBF.m12_counts[ITEM_SLOT] = COUNT;
    D_800D2204[ITEM].m0_targetFlags = SAME_POSITION_GROUP;
    nativeBattleDisplay.mB7_openMenuType = ITEM_MENU;
    nativeBattleDisplay.mC6_isTargetSelectionCursorVisible = 0;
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
    battleSoundRequests = 0;
    lastBattleSound = 0;
    /* No scripted picker input: entering the target pump aborts. */
    targetChoiceButton = -1;
    targetChoiceReads = 0;
    CHECK(battleEffectBF.m42_ids[EMPTY_ROW * 2 + EMPTY_COL] == 0);

    u8 result = useItemInSlot(ACTOR, EMPTY_COL, EMPTY_ROW, 0);
    unsigned sounds = battleSoundRequests;
    u8 sound = lastBattleSound;
    battleSoundRequests = savedSounds;
    lastBattleSound = savedSound;

    CHECK(result == 0);
    CHECK(targetChoiceReads == 0);
    CHECK(sounds == 1);
    CHECK(sound == EMPTY_SOUND);
    CHECK(nativeBattleDisplay.mC6_isTargetSelectionCursorVisible == 0);
    CHECK(nativeBattleDisplay.mB7_openMenuType == ITEM_MENU);
    CHECK(nativeBattleDisplay.m9C_renderBA8 == 1);
    CHECK(nativeBattleDisplay.m9D_render1E68 == 1);
    CHECK(nativeBattleDisplay.m9E_render27C8 == 1);
    CHECK(nativeBattleDisplay.mB0_isDialogWindowInitialized[0] == 1);
    CHECK(nativeBattleDisplay.mB0_isDialogWindowInitialized[1] == 1);
    CHECK(cameraMask == priorCamera);
    CHECK(blinkMask == priorBlink);
    CHECK(previousCameraMask == 0);
    CHECK(previousBlinkMask == 0);
    CHECK(abilitySelectedTarget == PRESET_TARGET);
    CHECK(abilityTargetBitmask == PRESET_BITMASK);
    CHECK(memcmp(targetsPerPriority, presetPriorities, sizeof(presetPriorities)) == 0);
    CHECK(battleEffectBF.m42_ids[ITEM_SLOT] == ITEM);
    CHECK(battleEffectBF.m12_counts[ITEM_SLOT] == COUNT);
    CHECK(nativeBattleVars.m0_entityMenus[ACTOR].m3C_currentTarget == PRIOR_TARGET);
    CHECK(nativeBattleVars.m2E8_currentTarget == PRIOR_TARGET);
    CHECK(nativeBattleVars.m2D4_remainingAP == REMAINING_AP);
    CHECK(nativeBattleVars.m2DA_indexInBattleVar48 == DAMAGE_INDEX);
    CHECK(memcmp(battleCurrentDamages, savedDamages, sizeof(savedDamages)) == 0);
    CHECK(nativeBattleVars.m2DE_actionDone == 0);
    CHECK(nativeBattleVars.m2DB_turnEnded == 0);
    printf("Item empty slot: rejected with sound 0x%02X, %u picker input\n",
           sound, targetChoiceReads);
    return 0;
}

enum { ETHER_ACTOR = 1, ETHER_CHARACTER = 0, ETHER_CMD = 1, ETHER_PAGE = 1 };
enum { ETHER_COST = 5, ETHER_FLAGS = 2, ETHER_MENU = 1, ETHER_PRIOR_SELECTION = 6 };
enum { ETHER_REMAINING_AP = 4, ETHER_PRIOR_TARGET = 2 };
static int observeEtherHandoff;
static unsigned etherHandoffs;
static int etherHandoffFailed;

static int checkEtherSelection(void) {
    CHECK(battleVar2->m2E6_menuSelection == ETHER_PRIOR_SELECTION);
    CHECK(battleVar2->m2E8_currentTarget == ETHER_PRIOR_TARGET);
    CHECK(battleVar2->m0_entityMenus[ETHER_ACTOR].m3C_currentTarget == ETHER_PRIOR_TARGET);
    CHECK(battleVar2->m2D4_remainingAP == ETHER_REMAINING_AP);
    CHECK(battleVar2->m2D3_currentEntityTurn == ETHER_ACTOR);
    CHECK(battleVar2->m2DE_actionDone == 0);
    CHECK(battleVar2->m2DB_turnEnded == 0);
    return 0;
}

static int checkEtherList(u8 open) {
    CHECK(battleVar1->mB7_openMenuType == (open ? ETHER_MENU : 0));
    CHECK(battleVar1->m9C_renderBA8 == open);
    CHECK(battleVar1->m9D_render1E68 == open);
    CHECK(battleVar1->m9E_render27C8 == open);
    for (int i = 0; i < 4; i++) {
        CHECK(battleVar1->mB0_isDialogWindowInitialized[i] == open);
    }
    return 0;
}

static int checkEtherHandoff(u16 flags, u8 self, u8 useSelfTargets) {
    CHECK(flags == ETHER_FLAGS && self == ETHER_ACTOR && useSelfTargets == 0);
    CHECK(checkEtherList(0) == 0);
    CHECK(battleVar1->mC6_isTargetSelectionCursorVisible == 1);
    CHECK(battleSoundRequests == 0);
    CHECK(battleEntities.m0_entities[ETHER_ACTOR].m0_base.m50_MP == ETHER_COST);
    CHECK(checkEtherSelection() == 0);
    return 0;
}

u8 __real_abilitySelectTarget(u16 flags, u8 self, u8 useSelfTargets);
u8 __wrap_abilitySelectTarget(u16 flags, u8 self, u8 useSelfTargets) {
    if (!observeEtherHandoff) {
        return __real_abilitySelectTarget(flags, self, useSelfTargets);
    }
    etherHandoffs++;
    etherHandoffFailed |= checkEtherHandoff(flags, self, useSelfTargets);
    /* Treat the intercepted picker as canceled so useAbility can't charge EP. */
    return 0;
}

static int checkEtherResult(u8 ep, u8 result) {
    CHECK(result == 0);
    CHECK(!etherHandoffFailed);
    CHECK(battleEntities.m0_entities[ETHER_ACTOR].m0_base.m50_MP == ep);
    if (ep == ETHER_COST) {
        CHECK(etherHandoffs == 1);
        CHECK(battleSoundRequests == 0);
    } else {
        CHECK(etherHandoffs == 0);
        CHECK(checkEtherList(1) == 0);
        CHECK(battleVar1->mC6_isTargetSelectionCursorVisible == 0);
        CHECK(battleSoundRequests == 1 && lastBattleSound == 0x4F);
        CHECK(checkEtherSelection() == 0);
    }
    return 0;
}

static int storyEtherAdmission(u8 ep) {
    enum { ENTRY = ETHER_PAGE * 2 + ETHER_CMD };
    sBattleVar1 display = {0};
    sBattleVar2 vars = {0};
    sBattleVar1* savedDisplay = battleVar1;
    sBattleVar2* savedVars = battleVar2;
    sBattleEntity* actor = &battleEntities.m0_entities[ETHER_ACTOR];
    sBattle800CDD40Sub* command = &BATTLE_FOOT_COMMANDS(ETHER_ACTOR)[0x16 + ENTRY];
    u16* learned = &gameState.m16C0_abilities[ETHER_CHARACTER].m0_unlockedAbilitiesBitField[1];
    u16 savedLearned = *learned;
    sBattle800CDD40Sub savedCommand = *command;
    u16 savedEP = actor->m0_base.m50_MP;
    u8 savedGear = apConfigArray[ETHER_ACTOR].m1_gearState;
    unsigned savedSounds = battleSoundRequests;
    u8 savedSound = lastBattleSound;
    u16 savedBlink = blinkMask, savedPreviousBlink = previousBlinkMask;
    s32 savedCamera = cameraMask, savedPreviousCamera = previousCameraMask;

    battleVar1 = &display;
    battleVar2 = &vars;
    display.mB7_openMenuType = ETHER_MENU;
    display.m9C_renderBA8 = display.m9D_render1E68 = display.m9E_render27C8 = 1;
    memset(display.mB0_isDialogWindowInitialized, 1, 4);
    vars.m2D3_currentEntityTurn = ETHER_ACTOR;
    vars.m2E6_menuSelection = ETHER_PRIOR_SELECTION;
    vars.m2E8_currentTarget = ETHER_PRIOR_TARGET;
    vars.m0_entityMenus[ETHER_ACTOR].m3C_currentTarget = ETHER_PRIOR_TARGET;
    vars.m2D4_remainingAP = ETHER_REMAINING_AP;
    apConfigArray[ETHER_ACTOR].m1_gearState = 0;
    *command = (sBattle800CDD40Sub){ .m0_flags = ETHER_FLAGS, .m13_cost = ETHER_COST };
    *learned = 0x8000u >> ENTRY;
    actor->m0_base.m50_MP = ep;
    battleSoundRequests = 0;
    lastBattleSound = 0;
    etherHandoffs = 0;
    etherHandoffFailed = 0;

    observeEtherHandoff = 1;
    u8 result = useAbility(ETHER_ACTOR, ETHER_CMD, ETHER_PAGE);
    observeEtherHandoff = 0;
    int failed = checkEtherResult(ep, result);

    battleVar1 = savedDisplay;
    battleVar2 = savedVars;
    *learned = savedLearned;
    *command = savedCommand;
    actor->m0_base.m50_MP = savedEP;
    apConfigArray[ETHER_ACTOR].m1_gearState = savedGear;
    battleSoundRequests = savedSounds;
    lastBattleSound = savedSound;
    blinkMask = savedBlink;
    previousBlinkMask = savedPreviousBlink;
    cameraMask = savedCamera;
    previousCameraMask = savedPreviousCamera;
    etherHandoffs = 0;
    etherHandoffFailed = 0;

    if (!failed) {
        printf("Story Ether at %u EP: %s checks passed\n", ep,
               ep == ETHER_COST ? "pre-target admission" : "pre-target refusal");
    }
    return failed;
}

static int checkEtherConfirm(u8 result, u16 epAtInput, u16 finalEP,
                             const sBattleVar48 savedDamages[32], u8 savedIndex,
                             u16 expectedMask, u8 expectedSlot) {
    CHECK(targetChoiceReads == 1);
    CHECK(abilitySelectedTarget == expectedSlot);
    CHECK(abilityTargetBitmask == expectedMask);
    CHECK(epAtInput == 9);
    CHECK(result == 1);
    CHECK(finalEP == (practice ? 9 : 4));
    CHECK(memcmp(battleCurrentDamages, savedDamages, sizeof(battleCurrentDamages)) == 0);
    CHECK(battleVar2->m2DA_indexInBattleVar48 == savedIndex);
    return 0;
}

static int checkEtherAllyCancel(u8 result, u16 expectedMask, u8 expectedSlot) {
    CHECK(targetChoiceReads == 1);
    CHECK(abilityTargetBitmask == expectedMask);
    CHECK(abilitySelectedTarget == expectedSlot);
    CHECK(result == 0);
    return 0;
}

enum { ETHER_CONFIRM_BUTTON = 4, ETHER_CANCEL_BUTTON = 5 };

static int storyEtherPicker(u8 button, u16 flags, u16 expectedMask, u8 expectedSlot) {
    enum { ETHER_ENEMY = 3, KO_ALLY = 2, INITIAL_EP = 9 };
    const int confirm = button == ETHER_CONFIRM_BUTTON;
    const u8 slots[] = { ETHER_ACTOR, confirm ? ETHER_ENEMY : 0, KO_ALLY };
    const size_t slotCount = confirm ? 2 : 3;
    sBattleEntity savedEntities[3];
    u8 savedHidden[3], savedGear[3];
    BattleBss_800D2DCC savedFilled = isBattleSlotFilled;
    sBattleVar1 display = {0};
    sBattleVar2 vars = {0};
    sBattle800c3e24 cursor = {0};
    sBattleVar1* savedDisplay = battleVar1;
    sBattleVar2* savedVars = battleVar2;
    sBattle800c3e24* savedCursor = battleG3;
    sBattle800CDD40Sub* command = &BATTLE_FOOT_COMMANDS(ETHER_ACTOR)[0x19];
    sBattle800CDD40Sub savedCommand = *command;
    u16* learned = &gameState.m16C0_abilities[ETHER_CHARACTER].m0_unlockedAbilitiesBitField[1];
    u16 savedLearned = *learned;
    u8 savedSelected = abilitySelectedTarget, savedTargetCount = numValidTarget;
    u16 savedMask = abilityTargetBitmask;
    u8 savedPriorities[sizeof(targetsPerPriority)];
    u16 savedBlink = blinkMask, savedPreviousBlink = previousBlinkMask;
    s32 savedCamera = cameraMask, savedPreviousCamera = previousCameraMask;
    unsigned savedSounds = battleSoundRequests;
    u8 savedSound = lastBattleSound;
    u8 savedInput = battleInputButton;
    int savedButton = targetChoiceButton;
    unsigned savedReads = targetChoiceReads;
    TargetChoiceEP* savedSample = targetChoiceEP;
    int savedObserveHandoff = observeEtherHandoff;
    sBattleVar48 savedDamages[32];
    u16* casterEP = &battleEntities.m0_entities[ETHER_ACTOR].m0_base.m50_MP;
    TargetChoiceEP sample = { .casterEP = casterEP };

    battleVar1 = &display;
    battleVar2 = &vars;
    battleG3 = &cursor;
    display.mB7_openMenuType = ETHER_MENU;
    vars.m2D3_currentEntityTurn = ETHER_ACTOR;
    memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
    for (size_t i = 0; i < slotCount; i++) {
        u8 slot = slots[i];
        sBattleEntity* entity = &battleEntities.m0_entities[slot];
        memcpy(&savedEntities[i], entity, sizeof(*entity));
        savedHidden[i] = battleVisualEntities[slot].m3_hidden;
        savedGear[i] = apConfigArray[slot].m1_gearState;
        isBattleSlotFilled.m0_isBattleSlotFilled[slot] = 1;
        battleVisualEntities[slot].m3_hidden = 0;
        apConfigArray[slot].m1_gearState = 0;
        entity->m0_base.m4C_HP = 100;
        memset(entity->m0_base.m7C_statusFlags, 0, sizeof(entity->m0_base.m7C_statusFlags));
    }
    if (!confirm) {
        sBattleEntity* koAlly = &battleEntities.m0_entities[KO_ALLY];
        koAlly->m0_base.m4C_HP = 0;
        koAlly->m0_base.m7C_statusFlags[0] = 0x8000;
    }
    *casterEP = INITIAL_EP;
    *learned = 0x1000;
    *command = (sBattle800CDD40Sub){ .m0_flags = flags, .m13_cost = confirm ? ETHER_COST : 0 };
    abilitySelectedTarget = 0xFF;
    abilityTargetBitmask = 0;
    memcpy(savedPriorities, targetsPerPriority, sizeof(savedPriorities));
    vars.m2DA_indexInBattleVar48 = 1;
    const u8 savedIndex = vars.m2DA_indexInBattleVar48;
    memcpy(savedDamages, battleCurrentDamages, sizeof(savedDamages));
    targetChoiceButton = button;
    targetChoiceReads = 0;
    targetChoiceEP = confirm ? &sample : NULL;
    observeEtherHandoff = 0;

    u8 result = useAbility(ETHER_ACTOR, ETHER_CMD, ETHER_PAGE);
    int failed = confirm
        ? checkEtherConfirm(result, sample.epAtInput, *casterEP, savedDamages, savedIndex,
                            expectedMask, expectedSlot)
        : checkEtherAllyCancel(result, expectedMask, expectedSlot);
    if (!failed && !confirm) {
        printf("Story Ether ally picker: flags 0x%04x, mask 0x%04x, slot %u, %u cancel input\n",
               flags, abilityTargetBitmask, abilitySelectedTarget, targetChoiceReads);
    }

    observeEtherHandoff = savedObserveHandoff;
    targetChoiceEP = savedSample;
    targetChoiceButton = savedButton;
    targetChoiceReads = savedReads;
    battleInputButton = savedInput;
    memcpy(battleCurrentDamages, savedDamages, sizeof(savedDamages));
    memcpy(targetsPerPriority, savedPriorities, sizeof(savedPriorities));
    numValidTarget = savedTargetCount;
    abilitySelectedTarget = savedSelected;
    abilityTargetBitmask = savedMask;
    *command = savedCommand;
    *learned = savedLearned;
    for (size_t i = 0; i < slotCount; i++) {
        u8 slot = slots[i];
        memcpy(&battleEntities.m0_entities[slot], &savedEntities[i], sizeof(savedEntities[i]));
        battleVisualEntities[slot].m3_hidden = savedHidden[i];
        apConfigArray[slot].m1_gearState = savedGear[i];
    }
    isBattleSlotFilled = savedFilled;
    battleSoundRequests = savedSounds;
    lastBattleSound = savedSound;
    blinkMask = savedBlink;
    previousBlinkMask = savedPreviousBlink;
    cameraMask = savedCamera;
    previousCameraMask = savedPreviousCamera;
    battleG3 = savedCursor;
    battleVar2 = savedVars;
    battleVar1 = savedDisplay;

    if (!failed && confirm) {
        puts(practice ? "Practice Ether confirm: EP kept and damage queue unchanged" :
                        "Story Ether confirm: EP debit and unchanged damage queue checks passed");
    }
    return failed;
}

static int checkEtherNoKOAlly(u8 result, const u8 savedPriorities[11],
                              const sBattleVar48 savedDamages[32], u8 savedIndex) {
    const u16 storedTarget = characterIdToTargetBitmask(ETHER_PRIOR_TARGET);
    CHECK(result == 0);
    CHECK(targetChoiceReads == 0);
    CHECK(abilitySelectedTarget == 0xFF);
    CHECK(abilityTargetBitmask == 0);
    for (int i = 0; i < 11; i++) {
        CHECK(savedPriorities[i] != 0xFF);
        CHECK(targetsPerPriority[i] == 0xFF);
    }
    CHECK(battleEntities.m0_entities[ETHER_ACTOR].m0_base.m50_MP == 9);
    CHECK(battleSoundRequests == 0);
    CHECK(battleVar1->mC6_isTargetSelectionCursorVisible == 0);
    CHECK(checkEtherList(1) == 0);
    CHECK(cameraMask == (s32)(characterIdToTargetBitmask(ETHER_ACTOR) | storedTarget));
    CHECK(blinkMask == storedTarget);
    CHECK(memcmp(battleCurrentDamages, savedDamages, sizeof(battleCurrentDamages)) == 0);
    CHECK(battleVar2->m2DA_indexInBattleVar48 == savedIndex);
    CHECK(battleVar2->m2D4_remainingAP == ETHER_REMAINING_AP);
    CHECK(battleVar2->m2DE_actionDone == 0);
    CHECK(battleVar2->m2DB_turnEnded == 0);
    return 0;
}

/* KO-only story Ether (flags 0x8000) with every ally alive: the real picker finds no
 * target, never pumps input, and useAbility takes its cancel arm. */
static int storyEtherNoKOAlly(void) {
    enum { ALLY = 0, INITIAL_EP = 9 };
    const u8 slots[] = { ETHER_ACTOR, ALLY, ETHER_PRIOR_TARGET };
    const size_t slotCount = sizeof(slots) / sizeof(slots[0]);
    sBattleEntity savedEntities[3];
    u8 savedHidden[3], savedGear[3];
    BattleBss_800D2DCC savedFilled = isBattleSlotFilled;
    sBattleVar1 display = {0};
    sBattleVar2 vars = {0};
    sBattle800c3e24 cursor = {0};
    sBattleVar1* savedDisplay = battleVar1;
    sBattleVar2* savedVars = battleVar2;
    sBattle800c3e24* savedCursor = battleG3;
    sBattle800CDD40Sub* command = &BATTLE_FOOT_COMMANDS(ETHER_ACTOR)[0x19];
    sBattle800CDD40Sub savedCommand = *command;
    u16* learned = &gameState.m16C0_abilities[ETHER_CHARACTER].m0_unlockedAbilitiesBitField[1];
    u16 savedLearned = *learned;
    u8 savedSelected = abilitySelectedTarget, savedTargetCount = numValidTarget;
    u16 savedMask = abilityTargetBitmask;
    u8 savedPriorities[sizeof(targetsPerPriority)];
    u8 presetPriorities[11];
    u16 savedBlink = blinkMask, savedPreviousBlink = previousBlinkMask;
    s32 savedCamera = cameraMask, savedPreviousCamera = previousCameraMask;
    unsigned savedSounds = battleSoundRequests;
    u8 savedSound = lastBattleSound;
    u8 savedInput = battleInputButton;
    int savedButton = targetChoiceButton;
    unsigned savedReads = targetChoiceReads;
    TargetChoiceEP* savedSample = targetChoiceEP;
    int savedObserveHandoff = observeEtherHandoff;
    sBattleVar48 savedDamages[32];
    sBattleVar48 presetDamages[32];
    u16* casterEP = &battleEntities.m0_entities[ETHER_ACTOR].m0_base.m50_MP;

    memcpy(savedPriorities, targetsPerPriority, sizeof(savedPriorities));
    memcpy(savedDamages, battleCurrentDamages, sizeof(savedDamages));

    battleVar1 = &display;
    battleVar2 = &vars;
    battleG3 = &cursor;
    display.mB7_openMenuType = ETHER_MENU;
    display.m9C_renderBA8 = display.m9D_render1E68 = display.m9E_render27C8 = 1;
    memset(display.mB0_isDialogWindowInitialized, 1, 4);
    vars.m2D3_currentEntityTurn = ETHER_ACTOR;
    vars.m0_entityMenus[ETHER_ACTOR].m3C_currentTarget = ETHER_PRIOR_TARGET;
    vars.m2D4_remainingAP = ETHER_REMAINING_AP;
    vars.m2DA_indexInBattleVar48 = 1;
    const u8 savedIndex = vars.m2DA_indexInBattleVar48;
    memset(&isBattleSlotFilled, 0, sizeof(isBattleSlotFilled));
    for (size_t i = 0; i < slotCount; i++) {
        u8 slot = slots[i];
        sBattleEntity* entity = &battleEntities.m0_entities[slot];
        memcpy(&savedEntities[i], entity, sizeof(*entity));
        savedHidden[i] = battleVisualEntities[slot].m3_hidden;
        savedGear[i] = apConfigArray[slot].m1_gearState;
        isBattleSlotFilled.m0_isBattleSlotFilled[slot] = 1;
        battleVisualEntities[slot].m3_hidden = 0;
        apConfigArray[slot].m1_gearState = 0;
        entity->m0_base.m4C_HP = 100;
        memset(entity->m0_base.m7C_statusFlags, 0, sizeof(entity->m0_base.m7C_statusFlags));
    }
    *casterEP = INITIAL_EP;
    *learned = 0x1000;
    *command = (sBattle800CDD40Sub){ .m0_flags = 0x8000, .m13_cost = ETHER_COST };
    abilitySelectedTarget = 0;
    abilityTargetBitmask = 0xFFFF;
    /* Stale entries prove the picker rewrites every priority slot. */
    memset(targetsPerPriority, 0, sizeof(targetsPerPriority));
    memcpy(presetPriorities, targetsPerPriority, sizeof(presetPriorities));
    memcpy(presetDamages, battleCurrentDamages, sizeof(presetDamages));
    cameraMask = previousCameraMask = 0;
    blinkMask = previousBlinkMask = 0;
    battleSoundRequests = 0;
    lastBattleSound = 0;
    targetChoiceButton = ETHER_CANCEL_BUTTON;
    targetChoiceReads = 0;
    targetChoiceEP = NULL;
    observeEtherHandoff = 0;

    u8 result = useAbility(ETHER_ACTOR, ETHER_CMD, ETHER_PAGE);
    int failed = checkEtherNoKOAlly(result, presetPriorities, presetDamages, savedIndex);
    if (!failed) {
        printf("Story Ether with no KO ally: no target, %u inputs, cancel arm reopened the list\n",
               targetChoiceReads);
    }

    observeEtherHandoff = savedObserveHandoff;
    targetChoiceEP = savedSample;
    targetChoiceButton = savedButton;
    targetChoiceReads = savedReads;
    battleInputButton = savedInput;
    memcpy(battleCurrentDamages, savedDamages, sizeof(savedDamages));
    memcpy(targetsPerPriority, savedPriorities, sizeof(savedPriorities));
    numValidTarget = savedTargetCount;
    abilitySelectedTarget = savedSelected;
    abilityTargetBitmask = savedMask;
    *command = savedCommand;
    *learned = savedLearned;
    for (size_t i = 0; i < slotCount; i++) {
        u8 slot = slots[i];
        memcpy(&battleEntities.m0_entities[slot], &savedEntities[i], sizeof(savedEntities[i]));
        battleVisualEntities[slot].m3_hidden = savedHidden[i];
        apConfigArray[slot].m1_gearState = savedGear[i];
    }
    isBattleSlotFilled = savedFilled;
    battleSoundRequests = savedSounds;
    lastBattleSound = savedSound;
    blinkMask = savedBlink;
    previousBlinkMask = savedPreviousBlink;
    cameraMask = savedCamera;
    previousCameraMask = savedPreviousCamera;
    battleG3 = savedCursor;
    battleVar2 = savedVars;
    battleVar1 = savedDisplay;
    return failed;
}

static int checkGearFuel(u16 fuel, const GearFuelTrace* trace) {
    const int admitted = fuel == GEAR_COST;
    CHECK(trace->count == (admitted ? 3u : 1u));
    CHECK(trace->events[0].kind == (admitted ? 0x4D : (GEAR_GATED_SOUND | 0x4F)));
    CHECK(trace->events[0].soundGate == !admitted);
    CHECK(trace->events[0].fuel == fuel);
    CHECK(trace->events[0].confirmed == 0 && trace->events[0].menu == GEAR_MENU);
    if (admitted) {
        CHECK(trace->events[1].kind == GEAR_ATTACK_EVENT);
        CHECK(trace->events[1].actor == GEAR_ACTOR && trace->events[1].command == 1);
        CHECK(trace->events[1].target == GEAR_TARGET && trace->events[1].confirmed == 1);
        CHECK(trace->events[1].menu == GEAR_ATTACK_MENU);
        CHECK(trace->events[1].fuel == GEAR_COST && trace->events[1].attackCount == 0);
        CHECK(trace->events[2].kind == GEAR_HUD_EVENT && trace->events[2].actor == GEAR_ACTOR);
        CHECK(trace->events[2].fuel == 0 && trace->events[2].attackCount == 0);
    }
    CHECK(battleEntities.m0_entities[GEAR_ACTOR].mA4_gear.m38_fuel == (admitted ? 0 : fuel));
    CHECK(battleVar2->m2DD_currentActiveBattleMenu == (admitted ? GEAR_ATTACK_MENU : GEAR_MENU));
    CHECK(battleVar2->m2E9_targetConfirmed == admitted);
    CHECK(battleVar2->m0_entityMenus[GEAR_ACTOR].m3C_currentTarget == (admitted ? GEAR_TARGET : 0));
    CHECK(battleVar2->m2E8_currentTarget == GEAR_TARGET);
    CHECK(battleVar2->m2E7_gearAttackCount == admitted);
    CHECK(startCharacterJumpToEnemyVar0 == 0);
    return 0;
}

static int storyGearFuelBoundary(u16 fuel) {
    sBattleVar1 display = {0};
    sBattleVar2 vars = {0};
    sBattle800c3e24 cursor = {0};
    GearFuelTrace trace = {0};
    sBattleVar1* savedDisplay = battleVar1;
    sBattleVar2* savedVars = battleVar2;
    sBattle800c3e24* savedCursor = battleG3;
    GearFuelTrace* savedTrace = gearFuelTrace;
    u16* actorFuel = &battleEntities.m0_entities[GEAR_ACTOR].mA4_gear.m38_fuel;
    u16 savedFuel = *actorFuel;
    u8 savedGear = apConfigArray[GEAR_ACTOR].m1_gearState;
    u8 savedTargetFlags = battleEntities.m0_entities[GEAR_TARGET].m15A_flags;
    BattleGearTurn savedGearTurn = battleEntities.m5F24_gearTurn;
    BattleBss_800D2C0A savedFuelCosts = D_800D2C0A;
    sBattleVar48 savedDamage = battleCurrentDamages[0];
    u8 savedInput = battleInputButton, savedSoundGate = startCharacterJumpToEnemyVar0;
    u8 savedAttackFlag = battleBssBlock.mA79;
    u16 savedBlink = blinkMask, savedPreviousBlink = previousBlinkMask;
    s32 savedCamera = cameraMask, savedPreviousCamera = previousCameraMask;
    u8 savedTargets[sizeof(targetsPerPriority)];
    memcpy(savedTargets, targetsPerPriority, sizeof(savedTargets));

    battleVar1 = &display;
    battleVar2 = &vars;
    battleG3 = &cursor;
    display.mCB_drawCommandRing = 1;
    vars.m2D3_currentEntityTurn = GEAR_ACTOR;
    vars.m2DD_currentActiveBattleMenu = GEAR_MENU;
    vars.m2E8_currentTarget = GEAR_TARGET;
    /* Zero means enabled. The zeroed fixture also starts with an empty combo. */
    vars.m0_entityMenus[GEAR_ACTOR].m1C_isCommandEnabled[0] = 0;
    battleInputButton = 6;
    apConfigArray[GEAR_ACTOR].m1_gearState = 1;
    memset(targetsPerPriority, 0xff, sizeof(targetsPerPriority));
    targetsPerPriority[0] = GEAR_TARGET;
    battleEntities.m0_entities[GEAR_TARGET].m15A_flags = 0;
    battleEntities.m5F24_gearTurn = (BattleGearTurn){0};
    D_800D2C0A = (BattleBss_800D2C0A){ .m0_fuelCosts = {0, GEAR_COST} };
    *actorFuel = fuel;

    gearFuelTrace = &trace;
    handleGearMenuSelectEnemy(GEAR_ACTOR);
    gearFuelTrace = savedTrace;
    int failed = checkGearFuel(fuel, &trace);

    battleVar1 = savedDisplay;
    battleVar2 = savedVars;
    battleG3 = savedCursor;
    *actorFuel = savedFuel;
    apConfigArray[GEAR_ACTOR].m1_gearState = savedGear;
    battleEntities.m0_entities[GEAR_TARGET].m15A_flags = savedTargetFlags;
    battleEntities.m5F24_gearTurn = savedGearTurn;
    D_800D2C0A = savedFuelCosts;
    battleCurrentDamages[0] = savedDamage;
    battleInputButton = savedInput;
    startCharacterJumpToEnemyVar0 = savedSoundGate;
    battleBssBlock.mA79 = savedAttackFlag;
    blinkMask = savedBlink;
    previousBlinkMask = savedPreviousBlink;
    cameraMask = savedCamera;
    previousCameraMask = savedPreviousCamera;
    memcpy(targetsPerPriority, savedTargets, sizeof(savedTargets));

    if (!failed) printf("Story Gear at %u fuel: boundary checks passed\n", fuel);
    return failed;
}

enum { GEAR_STORED_TARGET = 4, GEAR_CANCEL_INPUT = 5, GEAR_CANCEL_MENU = 0x10, GEAR_CANCEL_FUEL = 40 };

static int checkGearCancel(s32 result, const sBattleVar1* display, const sBattleVar2* vars,
                           const GearFuelTrace* events, const SelectorCancelTrace* cancel) {
    CHECK(result == 0);
    CHECK(cancel->jumpCancels == 1);
    CHECK(cancel->cursorRemovals == 1);
    CHECK(cancel->windowCleanups == 1);
    CHECK(cancel->windowEntity == GEAR_ACTOR && cancel->windowMode == 1);
    CHECK(vars->m2DD_currentActiveBattleMenu == GEAR_CANCEL_MENU);
    CHECK(display->mA8_drawComboInput == 0);
    CHECK(startCharacterJumpToEnemyVar0 == 1);
    CHECK(display->m7C_hpDisplayDirty[GEAR_ACTOR] == 1);
    CHECK(vars->m2E8_currentTarget == GEAR_TARGET);
    CHECK(vars->m0_entityMenus[GEAR_ACTOR].m3C_currentTarget == GEAR_STORED_TARGET);
    CHECK(vars->m2E9_targetConfirmed == 0);
    CHECK(vars->m2E1_waitBeforeNextAttackInput == 0);
    CHECK(vars->m2E7_gearAttackCount == 0);
    CHECK(vars->m2D6_comboInputLength == 0);
    CHECK(battleEntities.m0_entities[GEAR_ACTOR].mA4_gear.m38_fuel == GEAR_CANCEL_FUEL);
    /* No sound, attack or fuel HUD event: the selector leaves without acting. */
    CHECK(events->count == 0);
    return 0;
}

static int storyGearSelectorCancel(void) {
    sBattleVar1 display = {0};
    sBattleVar2 vars = {0};
    sBattle800c3e24 cursor = {0};
    GearFuelTrace events = {0};
    SelectorCancelTrace cancel = {0};
    sBattleVar1* savedDisplay = battleVar1;
    sBattleVar2* savedVars = battleVar2;
    sBattle800c3e24* savedCursor = battleG3;
    GearFuelTrace* savedEvents = gearFuelTrace;
    SelectorCancelTrace* savedCancel = selectorCancelTrace;
    u16* actorFuel = &battleEntities.m0_entities[GEAR_ACTOR].mA4_gear.m38_fuel;
    u16 savedFuel = *actorFuel;
    u8 savedTargetFlags = battleEntities.m0_entities[GEAR_TARGET].m15A_flags;
    BattleBss_800D2C0A savedFuelCosts = D_800D2C0A;
    u8 savedInput = battleInputButton, savedSoundGate = startCharacterJumpToEnemyVar0;
    u8 savedAttackFlag = battleBssBlock.mA79;
    u16 savedBlink = blinkMask, savedPreviousBlink = previousBlinkMask;
    s32 savedCamera = cameraMask, savedPreviousCamera = previousCameraMask;
    u8 savedTargets[sizeof(targetsPerPriority)];
    memcpy(savedTargets, targetsPerPriority, sizeof(savedTargets));

    battleVar1 = &display;
    battleVar2 = &vars;
    battleG3 = &cursor;
    display.mA8_drawComboInput = 1;
    display.mC6_isTargetSelectionCursorVisible = 1;
    vars.m2D3_currentEntityTurn = GEAR_ACTOR;
    vars.m2DD_currentActiveBattleMenu = GEAR_MENU;
    vars.m2E8_currentTarget = GEAR_TARGET;
    vars.m0_entityMenus[GEAR_ACTOR].m3C_currentTarget = GEAR_STORED_TARGET;
    /* The zeroed fixture starts unconfirmed with no wait and an empty combo. */
    battleInputButton = GEAR_CANCEL_INPUT;
    memset(targetsPerPriority, 0xff, sizeof(targetsPerPriority));
    targetsPerPriority[0] = GEAR_TARGET;
    battleEntities.m0_entities[GEAR_TARGET].m15A_flags = 0;
    /* Ordinary mode: not the deathblow-learning mode 4. */
    D_800D2C0A = (BattleBss_800D2C0A){ .m0_fuelCosts = {0, GEAR_COST}, .m2A_mode = 0 };
    *actorFuel = GEAR_CANCEL_FUEL;

    gearFuelTrace = &events;
    selectorCancelTrace = &cancel;
    s32 result = handleGearMenuSelectEnemy(GEAR_ACTOR);
    selectorCancelTrace = savedCancel;
    gearFuelTrace = savedEvents;
    int failed = checkGearCancel(result, &display, &vars, &events, &cancel);

    battleVar1 = savedDisplay;
    battleVar2 = savedVars;
    battleG3 = savedCursor;
    *actorFuel = savedFuel;
    battleEntities.m0_entities[GEAR_TARGET].m15A_flags = savedTargetFlags;
    D_800D2C0A = savedFuelCosts;
    battleInputButton = savedInput;
    startCharacterJumpToEnemyVar0 = savedSoundGate;
    battleBssBlock.mA79 = savedAttackFlag;
    blinkMask = savedBlink;
    previousBlinkMask = savedPreviousBlink;
    cameraMask = savedCamera;
    previousCameraMask = savedPreviousCamera;
    memcpy(targetsPerPriority, savedTargets, sizeof(savedTargets));

    if (!failed) puts("Story Gear selector cancel: checks passed");
    return failed;
}
#endif

static int zeroWaitJitter;
#ifdef PLATFORM_PC
static int escapeRoll = -1, escapeDraws;
u8 battleCharacters[4];
u8 battleRunningVar1[1];
u8 battleEventMoviePending, battleEventEndBattleFlag, battleEventIsRunningFlag, isBattleAnEvent;
u8 D_800D2D44, drawBattleMode1Disabled, bBattleTickMode1, battleForceOnGear, battleEventReturnMode;
u8 battlePartyCharacterIds[3];
u16 battleNonDefendTurnCount, party1C_InitialValues[16];
u8* battleCommandsSetups[19];
void batteLoaderPhase1_0(void);
void batteLoaderPhase2_2(void);

/* An empty party slot has no character record. The eight enemy slots have no party Gear flags. */
static int shortParty(void) {
    static u8 commands[8];
    for (int i = 0; i < 19; i++) battleCommandsSetups[i] = commands;
    memset(&gameState, 0, sizeof gameState);
    memset(&battleEntities, 0, sizeof battleEntities);
    memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
    battleCharacters[0] = 10;
    battleCharacters[1] = battleCharacters[2] = 0x7F;
    gameState.m16C0_abilities[10].m17_energyPerTurn = 6;
    gameState.m22B1_isOnGear[0] = 1;
    gameState.m22B4[0] = 1; /* immediately after the last party flag */
    apConfigArray[1].m4_currentAP = apConfigArray[2].m4_currentAP = 9;
    batteLoaderPhase1_0();
    batteLoaderPhase2_2();
    CHECK(apConfigArray[0].m4_currentAP == 6 && !apConfigArray[1].m4_currentAP && !apConfigArray[2].m4_currentAP);
    CHECK(battleVisualEntities[0].m4_isGear == 1);
    for (int i = 3; i < 11; i++) CHECK(battleVisualEntities[i].m4_isGear == 0);
    return 0;
}

/* Entities 8..10 read past m18_monsterPositions[8] on the PS1 (spuAllocatedBlocks[0]: 0x81, 5, next < 12).
 * Phase 1 matches that without reading out of bounds, and phase 2 overwrites every entity's facing. */
static int sixthEnemyDirection(void) {
    static u8 commands[8];
    for (int i = 0; i < 19; i++) battleCommandsSetups[i] = commands;
    for (int gear = 0; gear < 2; gear++) {
        testRoster = ROSTER_STORY;
        memset(&gameState, 0, sizeof gameState);
        memset(&battleEntities, 0, sizeof battleEntities);
        memset(&battleBssBlock, 0, sizeof battleBssBlock);
        memset(battleVisualEntities, 0, sizeof battleVisualEntities);
        memset(apConfigArray, 0, sizeof apConfigArray);
        memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
        memset(&nativeMechaInitData, 0, sizeof nativeMechaInitData);
        currentBattleConfig = (sBattleConfig){0};
        battleCharacters[0] = 0;
        battleCharacters[1] = battleCharacters[2] = 0x7F;
        battleVisualEntities[0].m2_characterId = 0;
        battleVisualEntities[1].m2_characterId = battleVisualEntities[2].m2_characterId = 0x7F;
        nativeMechaInitData.m4_slotPositions[0].m0_party[0].vx = 100;
        for (int s = 0; s < 7; s++) {
            for (int p = 0; p < 3; p++) nativeMechaInitData.m4_slotPositions[s].mC_monsters[p].vx = 200;
        }
        for (int s = 0; s < 8; s++) {
            int slot = s % 7;
            nativeMechaInitData.m100_gearPositions[slot][1].vx = 200;
            currentBattleConfig.m4_entityIds[s + 4] = (u8)(s | (gear ? 0x80 : 0));
            currentBattleConfig.m18_monsterPositions[s] = (u8)(slot | ((s & 1) ? 0x80 : 0));
        }
        batteLoaderPhase1_1();
        for (int i = 3; i < 8; i++) {
            CHECK(battleVisualEntities[i].m6_direction == (currentBattleConfig.m18_monsterPositions[i] & 0x80));
        }
        CHECK(battleVisualEntities[8].m6_direction == 0x80);
        CHECK(battleVisualEntities[9].m6_direction == 0);
        CHECK(battleVisualEntities[10].m6_direction == 0);
        batteLoaderPhase2_2();
        for (int i = 3; i < 11; i++) CHECK(battleVisualEntities[i].m6_direction == 1);
    }
    return 0;
}
#endif
int __real_rand(void);
int __wrap_rand(void) {
#ifdef PLATFORM_PC
    if (escapeRoll >= 0) {
        escapeDraws++;
        return escapeRoll;
    }
#endif
    return zeroWaitJitter ? 4 : __real_rand();
}

#ifdef PLATFORM_PC
/* With dismounting off the left slot is Escape. Neither Call Gear nor Special should run. */
int pcVersusPartyCanExitGear(int slot) { (void)slot; return 0; }
int pcVersusCallPartyGear(int slot) { (void)slot; abort(); }
void __wrap_loadGearCommandText(u8 entity) { (void)entity; abort(); }
u8 __wrap_drawCircleMenuGearSpecial_update(u8 entity) { (void)entity; abort(); }
void __wrap_executeAbility(u8 entity) { (void)entity; abort(); }

static int escapeConfirmation(int roll, int gear, u8 members, u8 slot, u8 confirm) {
    enum { ESCAPE_MENU = 9, GEAR_ESCAPE_MENU = 0x17 };
    enum { FIELD_HP = 72, FIELD_MP = 16, GEAR_WITHOUT_WRITEBACK = 7 };
    sBattleVar2 menu = {
        .m2D3_currentEntityTurn = slot,
        .m2DD_currentActiveBattleMenu = gear ? GEAR_ESCAPE_MENU : ESCAPE_MENU,
    };
    sBattleEntity* actors = battleEntities.m0_entities;
    GameStateCharacter* field = gameState.m26C_party;
    u8* slotStatus = &pBattleEntities->m5FC2_battleGetSlotStatusSub_current28Index;
    sBattleEntity savedActors[3];
    GameStateCharacter savedField[3], fieldBefore[3];
    memcpy(savedActors, actors, sizeof savedActors);
    memcpy(savedField, field, sizeof savedField);
    sBattleVar2* savedMenu = battleVar2;
    u8 savedInput = battleInputButton;
    u8 savedResult = battleRunningVar1[0];
    u8 savedSlotStatus = *slotStatus;
    int savedRoll = escapeRoll;
    u8 savedCharacters[sizeof(battleCharacters)];
    memcpy(savedCharacters, battleCharacters, sizeof(savedCharacters));

    memset(battleCharacters, 0x7f, sizeof(battleCharacters));
    for (u8 i = 0; i < members; i++) {
        battleCharacters[i] = i;
        actors[i] = (sBattleEntity){ .m15A_flags = gear ? 0x80 : 0, .m0_base = {
            .m4C_HP = 31 + i, .m50_MP = 9 + i,
            .m56_battleCommandLoadout = i, .mA0_gearNum = GEAR_WITHOUT_WRITEBACK,
        } };
        field[i] = (GameStateCharacter){
            .m4C_HP = FIELD_HP, .m4E_MaxHP = FIELD_HP,
            .m50_MP = FIELD_MP, .m52_MaxMP = FIELD_MP,
        };
    }
    memcpy(fieldBefore, field, sizeof fieldBefore);
    battleVar2 = &menu;
    battleInputButton = confirm;
    battleRunningVar1[0] = 0;
    *slotStatus = 5;
    escapeRoll = roll;
    escapeDraws = 0;

    if (gear) drawGearBattleMenuEscape(slot);
    else drawBattleMenuEscape(slot);
    u8 result = battleRunningVar1[0];
    u8 slotStatusAfter = *slotStatus;
    int escaped = practice || roll % 100 < 50;
    if (escaped) {
        for (u8 i = 0; i < members; i++) {
            CHECK(field[i].m4C_HP == 31 + i);
            CHECK(field[i].m50_MP == 9 + i);
        }
    } else {
        CHECK(!memcmp(fieldBefore, field, sizeof fieldBefore));
    }

    escapeRoll = savedRoll;
    *slotStatus = savedSlotStatus;
    battleRunningVar1[0] = savedResult;
    battleInputButton = savedInput;
    battleVar2 = savedMenu;
    memcpy(field, savedField, sizeof savedField);
    memcpy(actors, savedActors, sizeof savedActors);
    memcpy(battleCharacters, savedCharacters, sizeof(savedCharacters));

    CHECK(menu.m2DE_actionDone == 1);
    CHECK(slotStatusAfter == 0);
    CHECK(escapeDraws == 1);
    CHECK(result == (escaped ? 0x40 : 0));
    return 0;
}
#endif

enum { MONSTER = 1, CASTER = MONSTER + 3 };
typedef void (*MonsterOpcode)(sBattleScriptExecutionContext*, u8);

typedef struct {
    const u8* rolls;
    size_t count, used;
    s32 max;
} TargetRolls;
static TargetRolls targetRolls;

/* A fallback roll could leave the PC selector retrying the same slot forever. */
u8 randomInRange(s32 min, s32 max) {
    if (targetRolls.used >= targetRolls.count || min != 0 || max != targetRolls.max) {
        fprintf(stderr, "unexpected randomInRange(%d, %d) after %zu of %zu rolls for 0..%d\n",
                min, max, targetRolls.used, targetRolls.count, targetRolls.max);
        abort();
    }
    return targetRolls.rolls[targetRolls.used++];
}

static u16 scriptMask(MonsterOpcode opcode, u8 monster, u8 operand) {
    u8 script[4] = {0, 5, operand, 0};
    sBattleScriptExecutionContext ctx = { .m0_scriptPtr = script };
    u16* result = &monstersScriptsEntities[monster].m20_s16Vars[script[1]];

    *result = 0xa5a5;
    opcode(&ctx, monster);
    return *result;
}

static u16 scriptTarget(MonsterOpcode selectTarget, u8 monster) {
    return scriptMask(selectTarget, monster, 0);
}

static u8 scriptCount(MonsterOpcode opcode, u8 monster, u8 operand) {
    u8 script[4] = {0, 5, operand, 0};
    sBattleScriptExecutionContext ctx = { .m0_scriptPtr = script };
    u8* result = &monstersScriptsEntities[monster].m30_s8Vars[script[1]];

    *result = 0xa5;
    opcode(&ctx, monster);
    return *result;
}

static int checkScriptTargets(void) {
    const u8 slots[] = {1, 2, 3, CASTER, 10};
    sBattleEntity* entities = battleEntities.m0_entities;
    u8* filled = isBattleSlotFilled.m0_isBattleSlotFilled;
    s16* ticks = battleSlotStatusVar0.m16_numTicksBeforeReady;

    for (size_t i = 0; i < sizeof(slots) / sizeof(slots[0]); i++) {
        int slot = slots[i];
        filled[slot] = 1;
        ticks[slot] = 8;
        entities[slot].m0_base.m4C_HP = 50;
    }
    /* Ties go to the later slot. Only the readiness search skips the caster. */
    ticks[CASTER] = 1;
    entities[CASTER].m0_base.m4C_HP = 5;
    CHECK(scriptTarget(monsterBattleOpcode_selectNextReadyPC, MONSTER) == 0x4);
    CHECK(scriptTarget(monsterBattleOpcode_selectNextReadyEnemy, MONSTER) == 0x400);
    CHECK(scriptTarget(monsterBattleOpcode_selectLowestHpPC, MONSTER) == 0x4);
    CHECK(scriptTarget(monsterBattleOpcode_selectLowestHpEnemy, MONSTER) == 0x10);

    /* Reverse the HP ordering in Gear. The caster stays on foot. */
    apConfigArray[1].m1_gearState = apConfigArray[2].m1_gearState = 1;
    apConfigArray[3].m1_gearState = apConfigArray[10].m1_gearState = 1;
    entities[1].m0_base.m4C_HP = entities[3].m0_base.m4C_HP = 10;
    entities[2].m0_base.m4C_HP = entities[10].m0_base.m4C_HP = 30;
    entities[1].mA4_gear.m60_hp = entities[3].mA4_gear.m60_hp = 70000;
    entities[2].mA4_gear.m60_hp = entities[10].mA4_gear.m60_hp = 60000;
    CHECK(scriptTarget(monsterBattleOpcode_selectLowestHpGearPC, MONSTER) == 0x4);
    CHECK(scriptTarget(monsterBattleOpcode_selectLowestHpGearEnemy, MONSTER) == 0x8);

    /* With no eligible slot, each selector still writes the slot-zero mask. */
    memset(filled, 0, sizeof(isBattleSlotFilled.m0_isBattleSlotFilled));
    CHECK(scriptTarget(monsterBattleOpcode_selectNextReadyPC, MONSTER) == 0x1);
    CHECK(scriptTarget(monsterBattleOpcode_selectNextReadyEnemy, MONSTER) == 0x1);
    CHECK(scriptTarget(monsterBattleOpcode_selectLowestHpPC, MONSTER) == 0x1);
    CHECK(scriptTarget(monsterBattleOpcode_selectLowestHpEnemy, MONSTER) == 0x1);
    CHECK(scriptTarget(monsterBattleOpcode_selectLowestHpGearPC, MONSTER) == 0x1);
    CHECK(scriptTarget(monsterBattleOpcode_selectLowestHpGearEnemy, MONSTER) == 0x1);
    return 0;
}

static int checkRandomTargets(void) {
    static const u8 retry[] = {0, 0, 1, 2};
    static const u8 hiddenFirst[] = {2, 0};
    static const u8 onlyCandidate[] = {0};
    const TargetRolls single = { .rolls = onlyCandidate, .count = sizeof(onlyCandidate), .max = 0 };
    sBattleEntity* entities = battleEntities.m0_entities;
    u8* filled = isBattleSlotFilled.m0_isBattleSlotFilled;
    u16* words = monstersScriptsEntities[MONSTER].m20_s16Vars;
    u8 script[] = {0, 3, 2, 5};
    sBattleScriptExecutionContext ctx = { .m0_scriptPtr = script };

    filled[0] = filled[1] = filled[2] = 1;
    entities[0].m0_base.m84_statusFlags2[0] = 0x20;
    apConfigArray[1].m1_gearState = 1;
    battleVisualEntities[2].m3_hidden = 1;

    /* Repeating slot 0 still leaves two distinct PCs to test. */
    targetRolls = (TargetRolls){ .rolls = retry, .count = sizeof(retry), .max = 2 };
    CHECK(scriptMask(monsterBattleOpcode_selectRandomPC, MONSTER, 0) == 0);
    CHECK(targetRolls.used == 4);

    /* The flag admits slot 0 with status 0x20. Hidden slot 2 stays ineligible. */
    targetRolls = (TargetRolls){ .rolls = hiddenFirst, .count = sizeof(hiddenFirst), .max = 2 };
    CHECK(scriptMask(monsterBattleOpcode_selectRandomPC, MONSTER, 1) == 0x1);
    CHECK(targetRolls.used == 2);

    /* Both PCs match field 3. Only the Any selector accepts slot 0. */
    entities[0].m0_base.m7C_statusFlags[1] = entities[2].m0_base.m7C_statusFlags[1] = 4;
    words[5] = 12;
    words[2] = 0xa5a5;
    targetRolls = (TargetRolls){0};
    monsterBattleOpcode_selectRandPCByStat(&ctx, MONSTER);
    CHECK(words[2] == 0);
    CHECK(words[5] == 12);
    CHECK(targetRolls.used == 0);

    words[2] = 0xa5a5;
    targetRolls = single;
    monsterBattleOpcode_selectAnyPCByStat(&ctx, MONSTER);
    CHECK(words[2] == 0x1);
    CHECK(words[5] == 12);
    CHECK(targetRolls.used == 1);

    /* Hidden enemy selection requires bit 0x80 even when status 0x20 is allowed. */
    filled[3] = filled[10] = 1;
    battleVisualEntities[3].m3_hidden = 1;
    battleVisualEntities[10].m3_hidden = 0x80;
    entities[10].m0_base.m84_statusFlags2[0] = 0x20;
    targetRolls = (TargetRolls){0};
    CHECK(scriptMask(monsterBattleOpcode_selectRandomHiddenEnemy, MONSTER, 0) == 0);
    CHECK(targetRolls.used == 0);

    targetRolls = single;
    CHECK(scriptMask(monsterBattleOpcode_selectRandomHiddenEnemy, MONSTER, 1) == 0x400);
    CHECK(targetRolls.used == 1);
    return 0;
}

static int checkScriptRows(void) {
    enum { ROW_A = 2, ROW_B = 3, REFERENCE = 6 };
    u8* filled = isBattleSlotFilled.m0_isBattleSlotFilled;
    u16* reference = &monstersScriptsEntities[MONSTER].m20_s16Vars[REFERENCE];

    for (int i = 0; i < 11; i++) battleVisualEntities[i].m0_positionSlot = ROW_A;
    battleVisualEntities[CASTER].m0_positionSlot = ROW_B;
    filled[0] = filled[2] = filled[3] = filled[CASTER] = filled[10] = 1;
    battleVisualEntities[2].m3_hidden = 1;
    apConfigArray[3].m1_gearState = 1;
    battleEntities.m0_entities[3].m0_base.m7C_statusFlags[0] = 0x0002;
    battleEntities.m0_entities[CASTER].m0_base.m84_statusFlags2[0] = 0x20;
    *reference = 0x11; /* Slot 0 selects row A before the caster in row B. */

    /* The alive PC count includes empty slot 1 and hidden slot 2. */
    CHECK(scriptCount(monsterBattleOpcode_countAlivePCs, MONSTER, 0) == 3);
    CHECK(scriptCount(monsterBattleOpcode_countAliveEnemies, MONSTER, 0) == 3);
    CHECK(scriptMask(monsterBattleOpcode_getAlivePCsMask, MONSTER, 0) == 0x1);
    CHECK(scriptMask(monsterBattleOpcode_getAliveEnemiesMask, MONSTER, 0) == 0x418);
    CHECK(scriptMask(monsterBattleOpcode_getAlivePCsMask, MONSTER, 1) == 0);
    CHECK(scriptMask(monsterBattleOpcode_getAliveEnemiesMask, MONSTER, 1) == 0x8);
    CHECK(scriptMask(monsterBattleOpcode_getAlivePCsMask, MONSTER, 2) == 0x1);
    CHECK(scriptMask(monsterBattleOpcode_getAliveEnemiesMask, MONSTER, 2) == 0x410);

    /* Status 0x0002 excludes slot 3 from row counts but leaves its mask bit set. */
    CHECK(scriptCount(monsterBattleOpcode_countPCsInRow, MONSTER, ROW_A) == 1);
    CHECK(scriptCount(monsterBattleOpcode_countEnemiesInRow, MONSTER, ROW_A) == 1);
    CHECK(scriptCount(monsterBattleOpcode_countPCsSameRow, MONSTER, REFERENCE) == 1);
    CHECK(scriptCount(monsterBattleOpcode_countEnemiesSameRow, MONSTER, REFERENCE) == 1);
    CHECK(scriptMask(monsterBattleOpcode_getPCsSameRowMask, MONSTER, REFERENCE) == 0x1);
    CHECK(scriptMask(monsterBattleOpcode_getEnemiesSameRowMask, MONSTER, REFERENCE) == 0x408);
    CHECK(*reference == 0x11);
    return 0;
}

static int checkScriptConditions(void) {
    enum { NEG_VAR = 1, POS_VAR = 2, WORD_VAR = 5 };
    sBattleScriptEntity* monster = &monstersScriptsEntities[MONSTER];
    u8 branch[] = {
        0x94, NEG_VAR, POS_VAR, 0,
        0x80, 0, 0, 0,
        0x04, 0, 0, 0,
        0x05, 0, 0, 0,
        0xf0, 0, 0, 0,
        0x9a, 0, 0, 0,
        0x04, 0, 0, 0,
    };
    u8 group[] = {
        0x99, 0, 0, 0,
        0x82, WORD_VAR, 0x34, 0x12,
        0x94, NEG_VAR, POS_VAR, 0,
        0x04, 0, 0, 0,
    };
    u8 unlisted[] = {0xa0, 0, 0, 0, 0x04, 0, 0, 0};

    /* The dword comparison is unsigned. A false branch skips every action through 0xf0. */
    monster->m10_s32Vars[NEG_VAR] = -1;
    monster->m10_s32Vars[POS_VAR] = 1;
    sBattleScriptExecutionContext forward = { .m0_scriptPtr = branch };
    CHECK(executeMonsterScriptUpper(&forward, MONSTER) == 0);
    CHECK(forward.m0_scriptPtr == branch + 4);
    CHECK(*forward.m0_scriptPtr == 0x80);
    skipScriptIfFalse(&forward);
    CHECK(forward.m0_scriptPtr == branch + 20);
    CHECK(*forward.m0_scriptPtr == 0x9a);

    branch[1] = POS_VAR;
    branch[2] = NEG_VAR;
    sBattleScriptExecutionContext reverse = { .m0_scriptPtr = branch };
    CHECK(executeMonsterScriptUpper(&reverse, MONSTER) == 1);
    CHECK(reverse.m0_scriptPtr == branch + 4);

    /* The group keeps the first condition's success across the false comparison. */
    monster->m20_s16Vars[WORD_VAR] = 0x1234;
    sBattleScriptExecutionContext equal = { .m0_scriptPtr = group };
    CHECK(executeMonsterScriptUpper(&equal, MONSTER) == 1);
    CHECK(equal.m0_scriptPtr == group + 12);

    monster->m20_s16Vars[WORD_VAR] = 0x1334;
    sBattleScriptExecutionContext unequal = { .m0_scriptPtr = group };
    CHECK(executeMonsterScriptUpper(&unequal, MONSTER) == 0);
    CHECK(unequal.m0_scriptPtr == group + 12);

    sBattleScriptExecutionContext unknown = { .m0_scriptPtr = unlisted };
    CHECK(executeMonsterScriptUpper(&unknown, MONSTER) == 0);
    CHECK(unknown.m0_scriptPtr == unlisted + 4);
    return 0;
}

static int scriptTargets(int (*check)(void)) {
    sBattleScriptEntity savedScript = monstersScriptsEntities[MONSTER];
    TargetRolls savedRolls = targetRolls;
    sBattleEntity savedEntities[11];
    sBattleVisualEntity savedVisuals[11];
    sApStruct savedConfig[11];
    u8 savedFilled[11];
    BattleSlotTicks savedTicks = battleSlotStatusVar0;
    memcpy(savedEntities, battleEntities.m0_entities, sizeof(savedEntities));
    memcpy(savedVisuals, battleVisualEntities, sizeof(savedVisuals));
    memcpy(savedConfig, apConfigArray, sizeof(savedConfig));
    memcpy(savedFilled, isBattleSlotFilled.m0_isBattleSlotFilled, sizeof(savedFilled));

    memset(battleEntities.m0_entities, 0, sizeof(savedEntities));
    memset(battleVisualEntities, 0, sizeof(savedVisuals));
    memset(apConfigArray, 0, sizeof(savedConfig));
    memset(isBattleSlotFilled.m0_isBattleSlotFilled, 0, sizeof(savedFilled));
    memset(&battleSlotStatusVar0, 0, sizeof(battleSlotStatusVar0));
    int failed = check();

    targetRolls = savedRolls;
    monstersScriptsEntities[MONSTER] = savedScript;
    battleSlotStatusVar0 = savedTicks;
    memcpy(isBattleSlotFilled.m0_isBattleSlotFilled, savedFilled, sizeof(savedFilled));
    memcpy(apConfigArray, savedConfig, sizeof(savedConfig));
    memcpy(battleVisualEntities, savedVisuals, sizeof(savedVisuals));
    memcpy(battleEntities.m0_entities, savedEntities, sizeof(savedEntities));
    return failed;
}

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

#if defined(PLATFORM_PC) && !defined(_WIN32)
enum { RESOURCE_TARGET = 1, RESOURCE_QUEUE = 3 };

typedef struct {
    int hp, gearHp, mp, fuel;
} BattleResources;

typedef struct {
    u8 type, mounted, healPilot;
    u16 startingFuel, amount;
    u8 changed;
    BattleResources bss, entity;
} ResourceChange;

static int checkResources(const sBattleEntity* e, const sBattleEntity* before, BattleResources expected) {
    CHECK(e->m0_base.m4C_HP == expected.hp);
    CHECK(e->mA4_gear.m60_hp == expected.gearHp);
    CHECK(e->m0_base.m50_MP == expected.mp);
    CHECK(e->mA4_gear.m38_fuel == expected.fuel);
    CHECK(e->m0_base.m4E_MaxHP == before->m0_base.m4E_MaxHP);
    CHECK(e->mA4_gear.m64_maxHp == before->mA4_gear.m64_maxHp);
    CHECK(e->m0_base.m52_MaxMP == before->m0_base.m52_MaxMP);
    CHECK(e->mA4_gear.m3A_maxFuel == before->mA4_gear.m3A_maxFuel);
    CHECK(e->m0_base.m7C_statusFlags[0] == before->m0_base.m7C_statusFlags[0]);
    CHECK(e->mA4_gear.m7C_statusFlags == before->mA4_gear.m7C_statusFlags);
    return 0;
}

static int checkResourceChange(const ResourceChange* change) {
    const sBattleEntity start = {
        .m0_base = { .m4C_HP = 100, .m4E_MaxHP = 150, .m50_MP = 10, .m52_MaxMP = 25, .m7C_statusFlags = {2} },
        .mA4_gear = { .m38_fuel = change->startingFuel, .m3A_maxFuel = 60, .m60_hp = 70000, .m64_maxHp = 70100,
                      .m7C_statusFlags = 4 },
    };
    /* Distinct values expose reads from the fixture's separate healing destination. */
    const sBattleEntity bssStart = {
        .m0_base = { .m4C_HP = 1, .m4E_MaxHP = 500, .m50_MP = 3, .m52_MaxMP = 50, .m7C_statusFlags = {8} },
        .mA4_gear = { .m38_fuel = 4, .m3A_maxFuel = 90, .m60_hp = 2, .m64_maxHp = 80000, .m7C_statusFlags = 16 },
    };
    const u8 changed[11] = { [RESOURCE_TARGET] = change->changed };
    sBattleEntity* e = &battleEntities.m0_entities[RESOURCE_TARGET];
    sBattleEntity* bss = &battleBssBlock.m8E38_entities[RESOURCE_TARGET];
    *e = start;
    *bss = bssStart;
    healWhileOnGear = change->healPilot;
    battleBssBlock.m4_visualEntities[RESOURCE_TARGET].m4_isGear = change->mounted;
    battleCurrentDamages[RESOURCE_QUEUE].m18_damageType[RESOURCE_TARGET] = change->type;
    battleBssBlock.m138_currentDamages[RESOURCE_QUEUE].m0_damageValue[RESOURCE_TARGET] = change->amount;
    memset(battleVar2->m2EB_hpChanged, 0, sizeof(battleVar2->m2EB_hpChanged));
    applyChangeToHpOrMp(RESOURCE_QUEUE);

    CHECK(checkResources(bss, &bssStart, change->bss) == 0);
    CHECK(checkResources(e, &start, change->entity) == 0);
    CHECK(memcmp(battleVar2->m2EB_hpChanged, changed, sizeof(changed)) == 0);
    CHECK(battleBssBlock.mA38_performAttackSub3_var0 == 0);
    if (change->type == 4 || change->type == 6) {
        CHECK(memcmp(e, &start, sizeof(start)) == 0);
        CHECK(memcmp(bss, &bssStart, sizeof(bssStart)) == 0);
    }
    return 0;
}

static int checkResourceCases(void) {
    const BattleResources bss = {1, 2, 3, 4}, entity = {100, 70000, 10, 40};
    const ResourceChange cases[] = {
        /* Type, mounted, heal pilot, starting fuel, amount, flag, BSS sum, final entity. */
        { 2, 0x80, 0, 40,     17, 1, {1, 70017, 3, 4}, entity},
        { 2, 0x80, 0, 40,    123, 1, {1, 70123, 3, 4}, {100, 70100, 10, 40}},
        { 2, 0x80, 1, 40,     17, 1, {117, 2, 3, 4},   entity},
        { 2, 0x80, 1, 40,    123, 1, {223, 2, 3, 4},   {150, 70000, 10, 40}},
        { 2,    0, 0, 40,     17, 1, {117, 2, 3, 4},   entity},
        { 3, 0x80, 0, 40,     23, 0, bss,              entity},
        { 3, 0x80, 1, 40,      5, 0, {1, 2, 15, 4},    entity},
        { 3, 0x80, 1, 40,     23, 0, {1, 2, 33, 4},    {100, 70000, 25, 40}},
        { 3,    0, 0, 40,      8, 0, {1, 2, 18, 4},    entity},
        { 3,    0, 0, 40,     31, 0, {1, 2, 41, 4},    {100, 70000, 25, 40}},
        { 1,    0, 0, 40,      3, 0, bss,              {100, 70000,  7, 40}},
        { 1,    0, 0, 40,     13, 0, bss,              {100, 70000,  0, 40}},
        { 9, 0x80, 0, 40,      6, 0, bss,              {100, 70000,  4, 40}},
        { 9, 0x80, 0, 40,     16, 0, bss,              {100, 70000,  0, 40}},
        {10, 0x80, 0, 40,      7, 1, bss,              {100, 70000, 10, 33}},
        {10, 0x80, 0, 40,     45, 1, bss,              {100, 70000, 10,  0}},
        {11, 0x80, 0, 40,      7, 1, {1, 2, 3, 47},    entity},
        {11, 0x80, 0, 40,     35, 1, {1, 2, 3, 75},    {100, 70000, 10, 60}},
        /* Only the MP comparison treats this amount as negative. */
        { 1, 0x80, 0, 10, 0xFFFE, 0, bss,              {100, 70000, 12, 10}},
        { 9, 0x80, 0, 10, 0xFFFE, 0, bss,              {100, 70000, 12, 10}},
        {10, 0x80, 0, 10, 0xFFFE, 1, bss,              {100, 70000, 10,  0}},
        { 4,    0, 0, 40,      9, 0, bss,              entity},
        { 6, 0x80, 0, 40,      9, 0, bss,              entity},
    };
    for (int i = 0; i < PC_CHEAT_COUNT; i++) CHECK(pcGameplayCheatSetting(i) == 0);
    for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        if (checkResourceChange(&cases[i])) {
            fprintf(stderr, "resource change type %u, amount %u, mounted %u, heal pilot %u\n",
                    cases[i].type, cases[i].amount, cases[i].mounted, cases[i].healPilot);
            return 1;
        }
    }
    return 0;
}

static int nativeResourceChanges(void) {
    sBattleVar2 vars = {0};
    sBattleVar2* savedVars = battleVar2;
    BattleBss_800D2DCC savedFilled = isBattleSlotFilled;
    sBattleEntity savedEntity = battleEntities.m0_entities[RESOURCE_TARGET];
    sBattleEntity savedBss = battleBssBlock.m8E38_entities[RESOURCE_TARGET];
    sBattleVar48 savedDamage = battleCurrentDamages[RESOURCE_QUEUE];
    sBattleVar48 savedAmounts = battleBssBlock.m138_currentDamages[RESOURCE_QUEUE];
    u8 savedGear = battleBssBlock.m4_visualEntities[RESOURCE_TARGET].m4_isGear;
    u8 savedHeal = healWhileOnGear;
    u16 savedMask = battleBssBlock.mA38_performAttackSub3_var0;

    for (int i = 0; i < PC_CHEAT_COUNT; i++) settingsPin(pcGameplayCheatKey(i), "0");
    battleVar2 = &vars;
    isBattleSlotFilled = (BattleBss_800D2DCC){ .m0_isBattleSlotFilled[RESOURCE_TARGET] = 1 };
    battleBssBlock.mA38_performAttackSub3_var0 = 0;
    battleCurrentDamages[RESOURCE_QUEUE] = (sBattleVar48){0};
    battleBssBlock.m138_currentDamages[RESOURCE_QUEUE] = (sBattleVar48){0};

    int failed = checkResourceCases();

    battleBssBlock.mA38_performAttackSub3_var0 = savedMask;
    healWhileOnGear = savedHeal;
    battleBssBlock.m4_visualEntities[RESOURCE_TARGET].m4_isGear = savedGear;
    battleBssBlock.m138_currentDamages[RESOURCE_QUEUE] = savedAmounts;
    battleCurrentDamages[RESOURCE_QUEUE] = savedDamage;
    battleBssBlock.m8E38_entities[RESOURCE_TARGET] = savedBss;
    battleEntities.m0_entities[RESOURCE_TARGET] = savedEntity;
    isBattleSlotFilled = savedFilled;
    battleVar2 = savedVars;
    settingsUnpinAll();
    return failed;
}

enum { PASSIVE_ACTOR = 1, PASSIVE_OTHER = 2 };

typedef struct {
    int queue, entity;
    u8 type;
    u16 amount;
} PassiveHit;

typedef struct {
    unsigned count, displays, countAtDisplay;
    PassiveHit hits[6];
    s32 actor, displayed[3];
} PassiveTrace;
static PassiveTrace* passiveTrace;

void __real_pcCheatDamage(int queue, int entity);
void __wrap_pcCheatDamage(int queue, int entity) {
    PassiveTrace* trace = passiveTrace;
    if (!trace) {
        __real_pcCheatDamage(queue, entity);
        return;
    }
    const sBattleVar48* entry = &battleCurrentDamages[queue];
    unsigned i = trace->count++;
    if (i < sizeof(trace->hits) / sizeof(trace->hits[0])) {
        trace->hits[i] = (PassiveHit){queue, entity, entry->m18_damageType[entity], entry->m0_damageValue[entity]};
    }
    __real_pcCheatDamage(queue, entity);
    /* The game aliases these queues. Mirror the amount left by the real hook. */
    battleBssBlock.m138_currentDamages[queue].m0_damageValue[entity] = entry->m0_damageValue[entity];
}

void displayPassiveModifiers(s32 actor, s32 hp, s32 mp, s32 fuel) {
    PassiveTrace* trace = passiveTrace;
    if (!trace) abort();
    trace->displays++;
    trace->countAtDisplay = trace->count;
    trace->actor = actor;
    trace->displayed[0] = hp;
    trace->displayed[1] = mp;
    trace->displayed[2] = fuel;
}

typedef struct {
    u16 hp, mp, fuel;
} PassiveResources;

typedef struct {
    u16 status0, status2, gearStatus, gearStatus2;
    PassiveResources start;
    s32 loss[3];
    PassiveResources end;
} PassiveCase;

static int checkPassiveTurn(const PassiveCase* test) {
    const u8 types[] = {8, 9, 10};
    PassiveTrace trace = {0};
    sBattleEntity* actor = &battleEntities.m0_entities[PASSIVE_ACTOR];
    sBattleEntity* other = &battleEntities.m0_entities[PASSIVE_OTHER];
    *actor = (sBattleEntity){
        .m0_base = { .m4C_HP = test->start.hp, .m4E_MaxHP = 220, .m50_MP = test->start.mp, .m52_MaxMP = 60,
                     .m7C_statusFlags = {test->status0, 0, test->status2} },
        .mA4_gear = { .m38_fuel = test->start.fuel, .m3A_maxFuel = 500,
                      .m7C_statusFlags = test->gearStatus, .m80_statusFlags2 = test->gearStatus2 },
    };
    *other = (sBattleEntity){ .m0_base = { .m4C_HP = 70, .m50_MP = 15 }, .mA4_gear.m38_fuel = 90 };
    *battleVar2 = (sBattleVar2){ .m2DA_indexInBattleVar48 = 4 };
    battleBssBlock.mA38_performAttackSub3_var0 = 0;
    battleCurrentDamages[0] = (sBattleVar48){ .m18_damageType[PASSIVE_OTHER] = 8, .m0_damageValue[PASSIVE_OTHER] = 7 };

    passiveTrace = &trace;
    applyPassiveModifiersAtEndOfTurn(PASSIVE_ACTOR);
    passiveTrace = NULL;

    unsigned n = 0;
    for (int i = 0; i < 3; i++) {
        if (!test->loss[i]) continue;
        /* After lethal HP damage only the other slot reaches the hook. */
        if (i == 0 || test->end.hp) {
            const PassiveHit* hit = &trace.hits[n++];
            CHECK(hit->queue == 0 && hit->entity == PASSIVE_ACTOR);
            CHECK(hit->type == types[i]);
            CHECK(hit->amount == test->loss[i]);
        }
        const PassiveHit* otherHit = &trace.hits[n++];
        CHECK(otherHit->queue == 0 && otherHit->entity == PASSIVE_OTHER);
        CHECK(otherHit->type == 0xFF && otherHit->amount == 0);
    }
    CHECK(trace.count == n);
    CHECK(trace.displays == !(test->status0 & 0x8000));
    if (trace.displays) {
        CHECK(trace.countAtDisplay == n);
        CHECK(trace.actor == PASSIVE_ACTOR);
        CHECK(memcmp(trace.displayed, test->loss, sizeof(test->loss)) == 0);
        CHECK(battleVar2->m2DA_indexInBattleVar48 == 0);
    }
    CHECK(actor->m0_base.m4C_HP == test->end.hp);
    CHECK(actor->m0_base.m50_MP == test->end.mp);
    CHECK(actor->mA4_gear.m38_fuel == test->end.fuel);
    CHECK(actor->m0_base.m7C_statusFlags[0] == (test->status0 | (test->end.hp ? 0 : 0x8000)));
    CHECK(other->m0_base.m4C_HP == 70 && other->m0_base.m50_MP == 15 && other->mA4_gear.m38_fuel == 90);
    CHECK(!battleVar2->m2EB_hpChanged[PASSIVE_OTHER]);
    return 0;
}

static int endOfTurnLosses(void) {
    const PassiveCase cases[] = {
        /* Character and Gear flags, then HP/MP/fuel at start, requested losses and final values. */
        {0x0800, 0x200, 0x280, 0x8000, {100, 30, 200}, {11, 3, 20}, { 89, 27, 180}},
        {0x0800,     0, 0x080,      0, {100, 30, 200}, {11, 0, 10}, { 89, 30, 190}},
        {     0, 0x200,     0,      0, {100, 30, 200}, { 0, 3,  0}, {100, 27, 200}},
        {     0,     0, 0x200, 0x8000, {100,  2,   6}, { 0, 3, 10}, {100,  0,   0}},
        {0x8800, 0x200, 0x280, 0x8000, {100, 30, 200}, { 0, 0,  0}, {100, 30, 200}},
        {0x0800, 0x200, 0x280, 0x8000, {  5, 30, 200}, {11, 3, 20}, {  0, 30, 200}},
    };
    CHECK(!pcPerfectWorks(PW_BOOSTER));
    sBattleVar2 vars;
    sBattleVar2* savedVars = battleVar2;
    BattleBss_800D2DCC savedFilled = isBattleSlotFilled;
    sBattleVar48 savedDamage = battleCurrentDamages[0];
    sBattleVar48 savedAmounts = battleBssBlock.m138_currentDamages[0];
    u16 savedMask = battleBssBlock.mA38_performAttackSub3_var0;
    sBattleEntity savedActor = battleEntities.m0_entities[PASSIVE_ACTOR];
    sBattleEntity savedOther = battleEntities.m0_entities[PASSIVE_OTHER];
    u8 savedActorGear = battleBssBlock.m4_visualEntities[PASSIVE_ACTOR].m4_isGear;
    u8 savedOtherGear = battleBssBlock.m4_visualEntities[PASSIVE_OTHER].m4_isGear;

    for (int i = 0; i < PC_CHEAT_COUNT; i++) settingsPin(pcGameplayCheatKey(i), "0");
    battleVar2 = &vars;
    isBattleSlotFilled = (BattleBss_800D2DCC){ .m0_isBattleSlotFilled = { [PASSIVE_ACTOR] = 1, [PASSIVE_OTHER] = 1 } };
    battleBssBlock.m4_visualEntities[PASSIVE_ACTOR].m4_isGear = 0;
    battleBssBlock.m4_visualEntities[PASSIVE_OTHER].m4_isGear = 0;

    int failed = 0;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        if (checkPassiveTurn(&cases[i])) {
            fprintf(stderr, "end-of-turn loss case %u\n", i);
            failed = 1;
            break;
        }
    }
    /* Poison would be lethal. Neither that nor EP and stacked fuel losses are paid. */
    const PassiveCase protected = {0x0800, 0x200, 0x280, 0x8000, {5, 2, 6}, {11, 3, 20}, {5, 2, 6}};
    practice = 1;
    if (checkPassiveTurn(&protected)) failed = 1;
    practice = 0;

    battleBssBlock.m4_visualEntities[PASSIVE_OTHER].m4_isGear = savedOtherGear;
    battleBssBlock.m4_visualEntities[PASSIVE_ACTOR].m4_isGear = savedActorGear;
    battleEntities.m0_entities[PASSIVE_OTHER] = savedOther;
    battleEntities.m0_entities[PASSIVE_ACTOR] = savedActor;
    battleBssBlock.mA38_performAttackSub3_var0 = savedMask;
    battleBssBlock.m138_currentDamages[0] = savedAmounts;
    battleCurrentDamages[0] = savedDamage;
    isBattleSlotFilled = savedFilled;
    battleVar2 = savedVars;
    settingsUnpinAll();
    return failed;
}

static void loadFormationRows(TestRoster roster, int monsters, int gearSlot, int secondRow) {
    testRoster = roster;
    memset(&battleEntities, 0, sizeof(battleEntities));
    memset(&battleBssBlock, 0, sizeof(battleBssBlock));
    memset(battleVisualEntities, 0, sizeof(battleVisualEntities));
    memset(apConfigArray, 0, sizeof(apConfigArray));
    memset(&nativeMechaInitData, 0, sizeof(nativeMechaInitData));
    currentBattleConfig = (sBattleConfig){0};
    /* Separate coordinates for every place on each side of the two rows. */
    for (int i = 0; i < 2; i++) {
        sBattleSlotPositions* row = &nativeMechaInitData.m4_slotPositions[i];
        for (int j = 0; j < 3; j++) row->m0_party[j] = (Vec2s16){100 + 10 * i + j, 200 + 10 * i + j};
        for (int j = 0; j < 5; j++) row->mC_monsters[j] = (Vec2s16){300 + 10 * i + j, 400 + 10 * i + j};
    }
    /* One party member in row zero. Enemy teams hide the party. */
    battleVisualEntities[1].m2_characterId = battleVisualEntities[2].m2_characterId = 0x7F;
    for (int i = 0; i < 8; i++) {
        currentBattleConfig.m4_entityIds[i + 4] = i < monsters ? i : 0x7F;
        if (i >= 2) currentBattleConfig.m18_monsterPositions[i] = secondRow;
        if (i + 3 == gearSlot) currentBattleConfig.m4_entityIds[i + 4] |= 0x80;
    }
    batteLoaderPhase1_1();
    /* Damage reads the aggregate visuals, while removal reads the loader's array. */
    memcpy(battleBssBlock.m4_visualEntities, battleVisualEntities, sizeof(battleVisualEntities));
}

static void loadFormation(TestRoster roster, int monsters, int gearSlot) {
    loadFormationRows(roster, monsters, gearSlot, 0);
}

/* The two enemies in the loader fixture now have both response scripts.
 * Exercise battleMain's order with a knock-out on each side at load. */
static int practiceLoad(u8* file, u16 scripts) {
    const u16 responses[] = {8, 12};
    sUnkMonsterStatus loaded[2];
    sBattleEntity enemy = {0};
    enemy.m0_base.m4C_HP = 30;
    enemy.m0_base.m7C_statusFlags[0] = 0x8000;
    enemy.mA4_gear.m60_hp = 400;
    enemy.mA4_gear.m7C_statusFlags = 0x4000;
    memcpy(file + 0x32, &enemy, sizeof enemy);
    memcpy(file + 0x32 + sizeof enemy, &enemy, sizeof enemy);
    memcpy(file + scripts + 4, responses, sizeof responses);
    battleConfigFile2 = file;
    practice = 1;
    normal();
    pcGameplayBattleStart(0, 0);
    loadFormation(ROSTER_STORY, 2, 4);
    battleEntities.m0_entities[0].m0_base.m4C_HP = 20;
    battleEntities.m0_entities[0].m0_base.m7C_statusFlags[0] = 0x8000;
    performAttackSub3_var0.m2_battleRunningVar1 = 0;
    loadEnemies();
    memcpy(loaded, unknownMonsterStatus0, sizeof loaded);
    pcCheatBattleLoaded();
    checkWinConditions();
    for (int i = 0; i < 2; i++) {
        const sUnkMonsterStatus* saved = pcPracticeScripts(i + 3);
        CHECK(loaded[i].m0_hasWhenAttackedScript && loaded[i].m1_hasEndOfTurnScript);
        CHECK(!unknownMonsterStatus0[i].m0_hasWhenAttackedScript && !unknownMonsterStatus0[i].m1_hasEndOfTurnScript);
        CHECK(saved && !memcmp(saved, &loaded[i], sizeof *saved));
    }
    CHECK(battleEntities.m0_entities[0].m0_base.m4C_HP == 20);
    CHECK(battleEntities.m0_entities[3].m0_base.m4C_HP == 30);
    CHECK(battleEntities.m0_entities[4].mA4_gear.m60_hp == 400);
    CHECK(allPlayerCharacterBitmask == ((1 << 0) | (1 << 3) | (1 << 4)));
    CHECK(performAttackSub3_var0.m2_battleRunningVar1 == 0);
    practice = 0;
    return 0;
}

static int knockOutMonster(int slot) {
    sBattleEntity* target = &battleEntities.m0_entities[slot];
    int gear = battleVisualEntities[slot].m4_isGear != 0;
    apConfigArray[slot].m1_gearState = gear;
    target->m0_base.m4C_HP = 10;
    target->mA4_gear.m60_hp = 10;
    memset(battleCurrentDamages[0].m18_damageType, 0xFF, sizeof(battleCurrentDamages[0].m18_damageType));
    battleCurrentDamages[0].m18_damageType[slot] = 0;
    battleBssBlock.m138_currentDamages[0].m0_damageValue[slot] = 10;
    applyChangeToHpOrMp(0);
    testRoster = ROSTER_STORY;
    CHECK((gear ? target->mA4_gear.m60_hp : target->m0_base.m4C_HP) == 0);
    CHECK(target->m0_base.m7C_statusFlags[0] & 0x8000);
    CHECK(battleBssBlock.mA38_performAttackSub3_var0 == characterIdToTargetBitmask(slot));
    return 0;
}

static int formationRowIs(int row, int count, int mask) {
    const sBattleSlotLayout* layout = &battleSlotLayout[row];
    if (layout->m0_count == count && layout->m1_mask == mask) return 1;
    fprintf(stderr, "formation row %d has count %d and mask %d\n", row, layout->m0_count, layout->m1_mask);
    return 0;
}

enum { GEAR_KO_QUEUE = 5 };

static int checkGearSlot(int slot, u16 hp, s32 gearHp, u16 status, u16 gearStatus) {
    const sBattleEntity* e = &battleEntities.m0_entities[slot];
    CHECK(e->m0_base.m4C_HP == hp);
    CHECK(e->mA4_gear.m60_hp == gearHp);
    CHECK(e->m0_base.m7C_statusFlags[0] == status);
    CHECK(e->mA4_gear.m7C_statusFlags == gearStatus);
    return 0;
}

static int checkGearKnockouts(void) {
    const struct {
        u8 slot, position, index;
        u16 hp, gearHp, status, gearStatus;
        u8 type;
        u16 amount;
    } hits[] = {
        /* Slot, position, index, pilot/Gear HP, pilot/Gear status, type, damage. */
        { 2, 1, 0, 101, 40, 0x0001, 0x0002, 5, 40},
        { 6, 3, 0, 102, 50, 0x8004, 0x0008, 7, 51}, /* Only the pilot is down. */
        { 8, 4, 0, 103, 60, 0x0010, 0x0020, 8, 61}, /* Empty despite the queued hit. */
        {10, 5, 1, 104, 70, 0x0040, 0x0080, 0, 90},
    };
    const u8 changed[2][11] = {{ [2] = 1, [10] = 1 }, {0}};
    sBattleSlotLayout expected[32] = {
        [0x01] = {2, 3}, [0x05] = {1, 1}, /* Party on foot */
        [0x09] = {1, 1}, [0x0D] = {3, 7}, /* Enemies on foot */
        [0x11] = {1, 1}, [0x15] = {1, 1}, /* Party Gears */
        [0x19] = {3, 7}, [0x1B] = {1, 1}, [0x1D] = {3, 7}, /* Enemy Gears */
    };
    sBattleVar48* entry = &battleCurrentDamages[GEAR_KO_QUEUE];
    sBattleVar48* amounts = &battleBssBlock.m138_currentDamages[GEAR_KO_QUEUE];
    for (int i = 0; i < PC_CHEAT_COUNT; i++) CHECK(pcGameplayCheatSetting(i) == 0);
    isBattleSlotFilled = (BattleBss_800D2DCC){ .m0_isBattleSlotFilled = { [2] = 1, [6] = 1, [10] = 1 } };
    battleBssBlock.mA38_performAttackSub3_var0 = 0x0200; /* Slot 9 was already recorded. */
    *entry = (sBattleVar48){0};
    *amounts = (sBattleVar48){0};
    memset(entry->m18_damageType, 0xFF, sizeof(entry->m18_damageType));
    memset(amounts->m18_damageType, 0xFF, sizeof(amounts->m18_damageType));
    for (unsigned i = 0; i < sizeof(hits) / sizeof(*hits); i++) {
        int slot = hits[i].slot;
        battleEntities.m0_entities[slot] = (sBattleEntity){
            .m0_base = { .m4C_HP = hits[i].hp, .m7C_statusFlags = {hits[i].status} },
            .mA4_gear = { .m60_hp = hits[i].gearHp, .m7C_statusFlags = hits[i].gearStatus },
        };
        apConfigArray[slot].m1_gearState = 1;
        battleBssBlock.m4_visualEntities[slot] = (sBattleVisualEntity){ .m4_isGear = 0x80 };
        battleVisualEntities[slot] = (sBattleVisualEntity){
            .m0_positionSlot = hits[i].position, .m1_indexInSlot = hits[i].index,
        };
        entry->m18_damageType[slot] = hits[i].type;
        amounts->m0_damageValue[slot] = hits[i].amount;
    }
    memcpy(battleSlotLayout, expected, sizeof(expected));
    /* Slot 10 vacates the middle position. Replaying the entry must leave both neighbours. */
    expected[0x1D] = (sBattleSlotLayout){2, 5};
    for (int pass = 0; pass < 2; pass++) {
        memset(battleVar2->m2EB_hpChanged, 0, sizeof(battleVar2->m2EB_hpChanged));
        applyChangeToHpOrMp(GEAR_KO_QUEUE);
        CHECK(memcmp(battleVar2->m2EB_hpChanged, changed[pass], sizeof(changed[pass])) == 0);
        CHECK(battleBssBlock.mA38_performAttackSub3_var0 == 0x0644);
        CHECK(checkGearSlot(2, 101, 0, 0x8001, 0x8002) == 0);
        CHECK(checkGearSlot(6, 102, 50, 0x8004, 0x0008) == 0);
        CHECK(checkGearSlot(8, 103, 60, 0x0010, 0x0020) == 0);
        CHECK(checkGearSlot(10, 104, 0, 0x8040, 0x8080) == 0);
        CHECK(getBattleSlotLayout(2) == 3);
        CHECK(getBattleSlotLayout(10) == 2);
        for (int row = 0; row < 32; row++) {
            CHECK(formationRowIs(row, expected[row].m0_count, expected[row].m1_mask));
            CHECK(battleSlotLayout[row].m2 == 0 && battleSlotLayout[row].m3 == 0);
        }
    }
    return 0;
}

static int nativeGearKnockouts(void) {
    sBattleVar2 vars = {0};
    sBattleVar2* savedVars = battleVar2;
    TestRoster savedRoster = testRoster;
    int savedArena = arenaRosterActive;
    BattleBss_800D2DCC savedFilled = isBattleSlotFilled;
    sBattleVar48 savedDamage = battleCurrentDamages[GEAR_KO_QUEUE];
    sBattleVar48 savedAmounts = battleBssBlock.m138_currentDamages[GEAR_KO_QUEUE];
    u16 savedMask = battleBssBlock.mA38_performAttackSub3_var0;
    sBattleEntity savedEntities[11];
    sBattleVisualEntity savedVisuals[11], savedBssVisuals[11];
    sApStruct savedConfig[11];
    sBattleSlotLayout savedLayout[32];
    memcpy(savedEntities, battleEntities.m0_entities, sizeof(savedEntities));
    memcpy(savedVisuals, battleVisualEntities, sizeof(savedVisuals));
    memcpy(savedBssVisuals, battleBssBlock.m4_visualEntities, sizeof(savedBssVisuals));
    memcpy(savedConfig, apConfigArray, sizeof(savedConfig));
    memcpy(savedLayout, battleSlotLayout, sizeof(savedLayout));

    for (int i = 0; i < PC_CHEAT_COUNT; i++) settingsPin(pcGameplayCheatKey(i), "0");
    battleVar2 = &vars;
    testRoster = ROSTER_STORY;
    arenaRosterActive = 0;
    int failed = checkGearKnockouts();

    arenaRosterActive = savedArena;
    testRoster = savedRoster;
    battleVar2 = savedVars;
    memcpy(battleSlotLayout, savedLayout, sizeof(savedLayout));
    memcpy(apConfigArray, savedConfig, sizeof(savedConfig));
    memcpy(battleBssBlock.m4_visualEntities, savedBssVisuals, sizeof(savedBssVisuals));
    memcpy(battleVisualEntities, savedVisuals, sizeof(savedVisuals));
    memcpy(battleEntities.m0_entities, savedEntities, sizeof(savedEntities));
    battleBssBlock.mA38_performAttackSub3_var0 = savedMask;
    battleBssBlock.m138_currentDamages[GEAR_KO_QUEUE] = savedAmounts;
    battleCurrentDamages[GEAR_KO_QUEUE] = savedDamage;
    isBattleSlotFilled = savedFilled;
    settingsUnpinAll();
    return failed;
}

static int atPlace(int slot, int row, int index, Vec2s16 position) {
    const sBattleVisualEntity* v = &battleVisualEntities[slot];
    return v->m0_positionSlot == row && v->m1_indexInSlot == index &&
           v->mA_X == position.vx && v->mC_Z == position.vy;
}

static int formationMoves(void) {
    const sBattleSlotPositions* pos = nativeMechaInitData.m4_slotPositions;
    for (TestRoster roster = ROSTER_ENEMY_TEAMS; roster <= ROSTER_MIXED; roster++) {
        int mixed = roster == ROSTER_MIXED;
        loadFormationRows(roster, 4, -1, 1);
        __real_moveEntityToOtherEntity(3, 5);
        CHECK(formationRowIs(0, mixed ? 2 : 1, mixed ? 5 : 2));
        CHECK(formationRowIs(1, 1, 1));
        CHECK(formationRowIs(9, 2, 3));
        CHECK(atPlace(3, 1, 0, pos[1].m0_party[0]));
        CHECK(atPlace(5, 1, 0, pos[1].mC_monsters[0]));

        loadFormationRows(roster, 4, -1, 1);
        __real_moveEntityToOtherEntity(5, mixed ? 0 : 3);
        CHECK(formationRowIs(0, mixed ? 3 : 2, mixed ? 7 : 3));
        CHECK(formationRowIs(8, 1, 1));
        CHECK(formationRowIs(9, 1, 2));
        CHECK(atPlace(5, 0, 0, pos[0].mC_monsters[0]));
        CHECK(knockOutMonster(5) == 0);
        CHECK(formationRowIs(8, 0, 0));
        CHECK(formationRowIs(9, 1, 2));
    }

    /* Same row, or four places already taken. */
    loadFormation(ROSTER_ENEMY_TEAMS, 4, -1);
    __real_moveEntityToOtherEntity(3, 5);
    CHECK(atPlace(3, 0, 0, pos[0].m0_party[0]));
    CHECK(formationRowIs(0, 2, 3) && formationRowIs(8, 2, 3));
    loadFormationRows(ROSTER_ENEMY_TEAMS, 4, -1, 1);
    battleSlotLayout[8] = (sBattleSlotLayout){4, 15};
    __real_moveEntityToOtherEntity(5, 3);
    CHECK(atPlace(5, 1, 0, pos[1].mC_monsters[0]));
    CHECK(formationRowIs(8, 4, 15) && formationRowIs(9, 2, 3));
    battleSlotLayout[8] = (sBattleSlotLayout){3, 7};
    __real_moveEntityToOtherEntity(5, 3);
    CHECK(atPlace(5, 0, 3, pos[0].mC_monsters[3]));
    CHECK(formationRowIs(8, 4, 15) && formationRowIs(9, 1, 2));

    /* The original game counts a move to an enemy on the party side,
     * even when the attacker uses the monsters' coordinates. */
    loadFormationRows(ROSTER_STORY, 4, -1, 1);
    __real_moveEntityToOtherEntity(3, 5);
    CHECK(atPlace(3, 1, 0, pos[1].mC_monsters[0]));
    CHECK(formationRowIs(1, 1, 1) && formationRowIs(9, 2, 3));
    loadFormationRows(ROSTER_STORY, 4, -1, 1);
    __real_moveEntityToOtherEntity(0, 5);
    CHECK(atPlace(0, 1, 0, pos[1].m0_party[0]));
    CHECK(formationRowIs(1, 1, 1) && formationRowIs(9, 2, 3));
    return 0;
}

static int formationRelease(void) {
    enum { PARTY = 0, ENEMY = 8, ENEMY_GEAR = 0x18, P1_SECOND = 4, P2_SECOND = 6 };
    CHECK(formationMoves() == 0);
    loadFormation(ROSTER_ENEMY_TEAMS, 4, -1);
    CHECK(formationRowIs(PARTY, 2, 3));
    CHECK(formationRowIs(ENEMY, 2, 3));
    CHECK(knockOutMonster(P1_SECOND) == 0);
    CHECK(formationRowIs(PARTY, 1, 1));
    CHECK(formationRowIs(ENEMY, 2, 3));

    /* The party member takes the first position ahead of both Player 1 monsters. */
    loadFormation(ROSTER_MIXED, 4, -1);
    CHECK(formationRowIs(PARTY, 3, 7));
    CHECK(formationRowIs(ENEMY, 2, 3));
    CHECK(knockOutMonster(P1_SECOND) == 0);
    CHECK(formationRowIs(PARTY, 2, 3));
    CHECK(formationRowIs(ENEMY, 2, 3));

    loadFormation(ROSTER_ENEMY_TEAMS, 2, -1);
    CHECK(formationRowIs(PARTY, 2, 3));
    CHECK(formationRowIs(ENEMY, 0, 0));
    CHECK(knockOutMonster(P1_SECOND) == 0);
    CHECK(formationRowIs(ENEMY, 0, 0));
    CHECK(formationRowIs(PARTY, 1, 1));

    loadFormation(ROSTER_STORY, 2, -1);
    CHECK(formationRowIs(PARTY, 1, 1));
    CHECK(formationRowIs(ENEMY, 2, 3));
    CHECK(knockOutMonster(4) == 0);
    CHECK(formationRowIs(PARTY, 1, 1));
    CHECK(formationRowIs(ENEMY, 1, 1));

    loadFormation(ROSTER_ENEMY_TEAMS, 4, -1);
    CHECK(formationRowIs(PARTY, 2, 3));
    CHECK(formationRowIs(ENEMY, 2, 3));
    CHECK(knockOutMonster(P2_SECOND) == 0);
    CHECK(formationRowIs(PARTY, 2, 3));
    CHECK(formationRowIs(ENEMY, 1, 1));

    /* Load a real Gear position before giving the victim Player 1's roster answer. */
    loadFormation(ROSTER_STORY, 2, P1_SECOND);
    CHECK(formationRowIs(ENEMY_GEAR, 1, 1));
    testRoster = ROSTER_ENEMY_TEAMS;
    CHECK(knockOutMonster(P1_SECOND) == 0);
    CHECK(formationRowIs(ENEMY_GEAR, 0, 0));
    CHECK(formationRowIs(PARTY, 1, 1));
    CHECK(formationRowIs(ENEMY, 1, 1));

    /* In older matches, or for enemies, a knockout still frees the place. */
    enum { MONSTERS, LEGACY_PARTY, EQUAL_PARTY };
    for (int mode = MONSTERS; mode <= EQUAL_PARTY; mode++) {
        mirrorParty = mode != MONSTERS;
        partyRules = mode != LEGACY_PARTY;
        int reserve = mirrorParty && partyRules;
        for (int slot = 3; slot <= 5; slot++) {
            loadFormation(ROSTER_STORY, 3, -1);
            CHECK(formationRowIs(ENEMY, 3, 7));
            CHECK(knockOutMonster(slot) == 0);
            CHECK(formationRowIs(ENEMY, reserve ? 3 : 2, reserve ? 7 : (7 ^ (1 << (slot - 3)))));
            if (reserve && slot == 3) {
                battleEntities.m0_entities[slot].m0_base.m7C_statusFlags[0] &= ~0x8000;
                battleBssBlock.mA38_performAttackSub3_var0 = 0;
                CHECK(knockOutMonster(slot) == 0);
                CHECK(formationRowIs(ENEMY, 3, 7));
            }
        }
        loadFormation(ROSTER_STORY, 3, 4);
        CHECK(formationRowIs(ENEMY_GEAR, 1, 1));
        CHECK(knockOutMonster(4) == 0);
        CHECK(battleEntities.m0_entities[4].mA4_gear.m7C_statusFlags & 0x8000);
        CHECK(formationRowIs(ENEMY_GEAR, reserve, reserve));
        CHECK(formationRowIs(ENEMY, 2, 3));
    }
    loadFormation(ROSTER_STORY, 4, -1);
    CHECK(formationRowIs(ENEMY, 4, 15));
    CHECK(knockOutMonster(6) == 0);
    CHECK(formationRowIs(ENEMY, 3, 7));
    mirrorParty = partyRules = 0;
    return 0;
}

typedef struct {
    int bits;
    MonsterOpcode immediate, pair;
    u32 left, right, result;
} ScriptArithmeticCase;

static int checkScriptArithmetic(const ScriptArithmeticCase* test, int pair) {
    enum { LEFT = 3, RIGHT = 1, OUT = 2 };
    u8 script[] = {0, LEFT, pair ? RIGHT : (u8)test->right, pair ? OUT : (u8)(test->right >> 8)};
    sBattleScriptExecutionContext ctx = { .m0_scriptPtr = script };
    MonsterOpcode opcode = pair ? test->pair : test->immediate;
    int dst = pair ? OUT : LEFT;
    sBattleScriptEntity expected[8];
    sBattleScriptEntity* monster = &monstersScriptsEntities[MONSTER];
    sBattleScriptEntity* want = &expected[MONSTER];

    /* Every pair must overwrite a distinct destination and leave both inputs intact. */
    memset(monstersScriptsEntities, 0xa5, sizeof(monstersScriptsEntities));
    if (test->bits == 8) {
        monster->m30_s8Vars[LEFT] = test->left;
        if (pair) monster->m30_s8Vars[RIGHT] = test->right;
        memcpy(expected, monstersScriptsEntities, sizeof(expected));
        want->m30_s8Vars[dst] = test->result;
    } else if (test->bits == 16) {
        monster->m20_s16Vars[LEFT] = test->left;
        if (pair) monster->m20_s16Vars[RIGHT] = test->right;
        memcpy(expected, monstersScriptsEntities, sizeof(expected));
        want->m20_s16Vars[dst] = test->result;
    } else {
        monster->m10_s32Vars[LEFT] = (s32)test->left;
        if (pair) monster->m10_s32Vars[RIGHT] = (s32)test->right;
        memcpy(expected, monstersScriptsEntities, sizeof(expected));
        want->m10_s32Vars[dst] = (s32)test->result;
    }

    opcode(&ctx, MONSTER);
    if (test->bits == 32) CHECK((u32)monster->m10_s32Vars[dst] == test->result);
    CHECK(memcmp(monstersScriptsEntities, expected, sizeof(expected)) == 0);
    return 0;
}

static int scriptArithmetic(void) {
    /* Max times two saturates. Max squared goes negative in the signed s16
     * or s32 intermediate before the clamp, leaving just 1 at either width. */
    static const ScriptArithmeticCase cases[] = {
        {8, monsterBattleOpcode_addByteVar, monsterBattleOpcode_addByteVars, 0xff, 1, 0xff},
        {8, monsterBattleOpcode_subByteVar, monsterBattleOpcode_subByteVars, 0, 1, 0},
        {8, monsterBattleOpcode_mulByteVar, monsterBattleOpcode_mulByteVars, 0xff, 2, 0xff},
        {8, monsterBattleOpcode_mulByteVar, monsterBattleOpcode_mulByteVars, 0xff, 0xff, 1},
        {8, monsterBattleOpcode_divByteVar, monsterBattleOpcode_divByteVars, 0x5a, 0, 0xff},
        {8, monsterBattleOpcode_moduloByteVar, monsterBattleOpcode_moduloByteVars, 0x5a, 0, 0x5a},
        {16, monsterBattleOpcode_addWordVar, monsterBattleOpcode_addWordVars, 0xffff, 1, 0xffff},
        {16, monsterBattleOpcode_subWordVar, monsterBattleOpcode_subWordVars, 0, 1, 0},
        {16, monsterBattleOpcode_mulWordVar, monsterBattleOpcode_mulWordVars, 0xffff, 2, 0xffff},
        {16, monsterBattleOpcode_mulWordVar, monsterBattleOpcode_mulWordVars, 0xffff, 0xffff, 1},
        {16, monsterBattleOpcode_divWordVar, monsterBattleOpcode_divWordVars, 0x5aa5, 0, 0xffff},
        {16, monsterBattleOpcode_moduloWordVar, monsterBattleOpcode_moduloWordVars, 0x5aa5, 0, 0x5aa5},

        /* Require a change in place and make both bytes of each word immediate matter. */
        {8, monsterBattleOpcode_addByteVar, monsterBattleOpcode_addByteVars, 0x20, 0x13, 0x33},
        {8, monsterBattleOpcode_subByteVar, monsterBattleOpcode_subByteVars, 0x31, 0x13, 0x1e},
        {8, monsterBattleOpcode_mulByteVar, monsterBattleOpcode_mulByteVars, 11, 13, 143},
        {8, monsterBattleOpcode_divByteVar, monsterBattleOpcode_divByteVars, 0x5a, 7, 12},
        {8, monsterBattleOpcode_moduloByteVar, monsterBattleOpcode_moduloByteVars, 0x5a, 7, 6},
        {16, monsterBattleOpcode_addWordVar, monsterBattleOpcode_addWordVars, 0x2000, 0x1234, 0x3234},
        {16, monsterBattleOpcode_subWordVar, monsterBattleOpcode_subWordVars, 0x4567, 0x1234, 0x3333},
        {16, monsterBattleOpcode_mulWordVar, monsterBattleOpcode_mulWordVars, 3, 0x0123, 0x0369},
        {16, monsterBattleOpcode_divWordVar, monsterBattleOpcode_divWordVars, 0x369d, 0x1234, 3},
        {16, monsterBattleOpcode_moduloWordVar, monsterBattleOpcode_moduloWordVars, 0x369d, 0x1234, 1},

        {32, monsterBattleOpcode_setDwordVar, NULL, 0, 0x1234, 0x12340},
        {32, NULL, monsterBattleOpcode_subDwordVars, 0, 1, 0xffffffff},
        {32, monsterBattleOpcode_divDwordVar, NULL, 0xffffffff, 2, 0x7fffffff},
        {32, monsterBattleOpcode_divDwordVar, NULL, 0x89abcdef, 0, 0xffffffff},
    };
    sBattleScriptEntity saved[8];
    memcpy(saved, monstersScriptsEntities, sizeof(saved));
    const char* failedForm = NULL;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const ScriptArithmeticCase* test = &cases[i];
        if (test->immediate && checkScriptArithmetic(test, 0)) failedForm = "immediate";
        else if (test->pair && checkScriptArithmetic(test, 1)) failedForm = "pair";
        if (failedForm) {
            fprintf(stderr, "script arithmetic case %zu (%d-bit %s, inputs %#x and %#x, expected %#x)\n",
                    i, test->bits, failedForm, test->left, test->right, test->result);
            break;
        }
    }
    memcpy(monstersScriptsEntities, saved, sizeof(saved));
    return failedForm != NULL;
}

static int checkScriptStatAdds(u8 actor, u8 target) {
    enum { IDX = 1, QUEUE = 7 };
    sBattleEntity* enemy = &battleEntities.m0_entities[actor];
    sBattleEntity* other = &battleEntities.m0_entities[target];
    sBattleEntity expectedTarget;
    sBattleScriptContext* action = &battleScriptContext[IDX];

    normal();
    testSetEnv("XG_ENEMY_ATTACK", "200");
    *enemy = (sBattleEntity){ .m0_base = { .m58_attack = 40, .m7C_statusFlags[2] = 0x1234 } };
    *other = (sBattleEntity){ .m0_base = { .m58_attack = 21, .m7C_statusFlags[2] = 0x5678 } };
    pcGameplayEnemyLoaded(enemy, actor, 45, 1);
    pcGameplayEnemyLoaded(other, target, 45, 1);
    CHECK(enemy->m0_base.m58_attack == 80);
    CHECK(other->m0_base.m58_attack == 42);
    memcpy(&expectedTarget, other, sizeof(expectedTarget));

    nativeBattleVars.m2DA_indexInBattleVar48 = QUEUE;
    battleScriptContext[0] = (sBattleScriptContext){ .m1_operand = 5, .m4_valueLow = 1 };
    *action = (sBattleScriptContext){
        .m1_operand = 4, .m4_valueLow = 250, .m5_valueHigh = 0xA5, .m6_mask = 1 << target,
    };
    /* The script adds to 250 even though the stored attack has saturated. */
    executeBattleCode_setByteStat(actor, IDX, target);
    CHECK(enemy->m0_base.m58_attack == 255);
    CHECK(accessBattleEntityByteStat(actor, 4, 0, 1) == 250);
    CHECK(enemy->m0_base.m7C_statusFlags[2] == 0x1234);
    action->m4_valueLow = 12;
    executeBattleCode_addByteStat(actor, IDX, target);
    CHECK(enemy->m0_base.m58_attack == 12);
    CHECK(accessBattleEntityByteStat(actor, 4, 0, 1) == 6);
    CHECK(enemy->m0_base.m7C_statusFlags[2] == 0x1234);

    /* The same operand selects an unscaled status word for the word actions. */
    action->m4_valueLow = 0xF8;
    action->m5_valueHigh = 0xFE;
    executeBattleCode_setWordStat(actor, IDX, target);
    CHECK(enemy->m0_base.m7C_statusFlags[2] == 0xFEF8);
    CHECK(enemy->m0_base.m58_attack == 12);
    action->m4_valueLow = 0x35;
    action->m5_valueHigh = 0x02;
    executeBattleCode_addWordStat(actor, IDX, target);
    CHECK(enemy->m0_base.m7C_statusFlags[2] == 0x012D);
    CHECK(enemy->m0_base.m58_attack == 12);
    CHECK(memcmp(other, &expectedTarget, sizeof(expectedTarget)) == 0);
    CHECK(nativeBattleVars.m2DA_indexInBattleVar48 == QUEUE);
    return 0;
}

static int scriptStatAdds(void) {
    enum { ACTOR = 5, TARGET = 6 };
    sBattleEntity savedEntities[11];
    sBattleScriptContext savedScript[32];
    u8 savedIndex = nativeBattleVars.m2DA_indexInBattleVar48;
    memcpy(savedEntities, battleEntities.m0_entities, sizeof(savedEntities));
    memcpy(savedScript, battleScriptContext, sizeof(savedScript));

    int failed = checkScriptStatAdds(ACTOR, TARGET);

    /* Reset both slots' private scale snapshots before restoring the entity bytes. */
    normal();
    pcGameplayEnemyLoaded(&battleEntities.m0_entities[ACTOR], ACTOR, 45, 1);
    pcGameplayEnemyLoaded(&battleEntities.m0_entities[TARGET], TARGET, 45, 1);
    memcpy(battleEntities.m0_entities, savedEntities, sizeof(savedEntities));
    memcpy(battleScriptContext, savedScript, sizeof(savedScript));
    nativeBattleVars.m2DA_indexInBattleVar48 = savedIndex;
    return failed;
}

typedef struct {
    sBattleEntity entities[11];
    u8 mapping[11], ready[11];
    sBattleScriptEntity scripts[8];
    sUnkMonsterStatus status[8];
    sBattleScriptContext context[32];
    sBattleVar48 queue[32];
    u8 index;
    u16 restoreMask;
} MonsterSlots;

static void loadMonsterSlots(const MonsterSlots* slots) {
    memcpy(battleEntities.m0_entities, slots->entities, sizeof(slots->entities));
    memcpy(battleMonsterMapping, slots->mapping, sizeof(slots->mapping));
    memcpy(isEntityReadyForBattle, slots->ready, sizeof(slots->ready));
    memcpy(monstersScriptsEntities, slots->scripts, sizeof(slots->scripts));
    memcpy(unknownMonsterStatus0, slots->status, sizeof(slots->status));
    memcpy(battleScriptContext, slots->context, sizeof(slots->context));
    memcpy(battleCurrentDamages, slots->queue, sizeof(slots->queue));
    battleVar2->m2DA_indexInBattleVar48 = slots->index;
    bBattleTickMode0 = slots->restoreMask;
}

static int checkMonsterSlots(const MonsterSlots* expected) {
    CHECK(bBattleTickMode0 == expected->restoreMask);
    CHECK(battleVar2->m2DA_indexInBattleVar48 == expected->index);
    CHECK(memcmp(battleCurrentDamages, expected->queue, sizeof(expected->queue)) == 0);
    CHECK(memcmp(battleScriptContext, expected->context, sizeof(expected->context)) == 0);
    CHECK(memcmp(battleMonsterMapping, expected->mapping, sizeof(expected->mapping)) == 0);
    CHECK(memcmp(monstersScriptsEntities, expected->scripts, sizeof(expected->scripts)) == 0);
    CHECK(memcmp(unknownMonsterStatus0, expected->status, sizeof(expected->status)) == 0);
    CHECK(memcmp(battleEntities.m0_entities, expected->entities, sizeof(expected->entities)) == 0);
    CHECK(memcmp(isEntityReadyForBattle, expected->ready, sizeof(expected->ready)) == 0);
    return 0;
}

static int checkMonsterSlotActions(void) {
    enum { SRC = 3, DEST = 6, OTHER = 10, IDX = 5, QUEUE = 2 };
    u8 code[8][4] = {0};
    MonsterSlots initial = { .index = QUEUE, .restoreMask = 0x0200 };
    for (int i = 0; i < 32; i++) {
        initial.context[i].m6_mask = 1 << OTHER;
        memset(&initial.queue[i], 0x40 + i, sizeof(initial.queue[i]));
    }
    initial.context[IDX].m6_mask = 0x0408;
    for (int slot = 3; slot <= 10; slot++) {
        int m = slot - 3;
        initial.mapping[slot] = 0x10 + slot;
        initial.ready[slot] = 0x20 + slot;
        initial.status[m] = (sUnkMonsterStatus){0x30 + slot, 0x40 + slot, 0x50 + slot, 0x60 + slot};
        memset(&initial.entities[slot], slot, sizeof(initial.entities[slot]));
        memset(&initial.scripts[m], 0x70 + slot, sizeof(initial.scripts[m]));
        for (int i = 0; i < 4; i++) initial.scripts[m].m0_scripts[i] = &code[m][i];
    }
    loadMonsterSlots(&initial);

    arenaRosterActive = 1;
    executeBattleCode_setMonsterRestoreMask(DEST, IDX, OTHER);
    CHECK(checkMonsterSlots(&initial) == 0);
    executeBattleCode_copyMonsterToSlot(DEST, IDX, OTHER);
    CHECK(checkMonsterSlots(&initial) == 0);
    arenaRosterActive = 0;

    MonsterSlots expected = initial;
    executeBattleCode_setMonsterRestoreMask(DEST, IDX, OTHER);
    expected.restoreMask = 0x0408;
    CHECK(checkMonsterSlots(&expected) == 0);

    /* Copy the lowest selected slot's scripts, keeping the destination's locals and hit/removal flags. */
    executeBattleCode_copyMonsterToSlot(DEST, IDX, OTHER);
    expected.entities[DEST] = initial.entities[SRC];
    expected.mapping[DEST] = initial.mapping[SRC];
    memcpy(expected.scripts[DEST - 3].m0_scripts, initial.scripts[SRC - 3].m0_scripts,
           sizeof(expected.scripts[DEST - 3].m0_scripts));
    expected.status[DEST - 3].m0_hasWhenAttackedScript = initial.status[SRC - 3].m0_hasWhenAttackedScript;
    expected.status[DEST - 3].m1_hasEndOfTurnScript = initial.status[SRC - 3].m1_hasEndOfTurnScript;
    expected.queue[QUEUE].m47_battleAnimationToPlay = 0xFB;
    expected.queue[QUEUE].m23_battleEntityIndex = DEST;
    expected.queue[QUEUE].m3A_animationParam = SRC;
    expected.index++;
    CHECK(checkMonsterSlots(&expected) == 0);

    const u16 removals[][2] = {{0x8123, 0x8000}, {0x0123, 0}};
    for (int i = 0; i < 2; i++) {
        expected = initial;
        expected.status[DEST - 3].m3_removed = 0;
        expected.entities[DEST].m0_base.m7C_statusFlags[0] = removals[i][0];
        loadMonsterSlots(&expected);
        executeBattleCode_removeMonster(DEST, IDX, OTHER);
        expected.ready[DEST] = 0xFF;
        expected.status[DEST - 3].m3_removed = 1;
        expected.entities[DEST].m0_base.m7C_statusFlags[0] = removals[i][1];
        expected.queue[QUEUE].m47_battleAnimationToPlay = 0xF9;
        expected.queue[QUEUE].m23_battleEntityIndex = DEST;
        expected.queue[QUEUE].m3A_animationParam = 0;
        expected.index++;
        CHECK(checkMonsterSlots(&expected) == 0);
    }
    return 0;
}

static int monsterSlotActions(void) {
    MonsterSlots saved;
    memcpy(saved.entities, battleEntities.m0_entities, sizeof(saved.entities));
    memcpy(saved.mapping, battleMonsterMapping, sizeof(saved.mapping));
    memcpy(saved.ready, isEntityReadyForBattle, sizeof(saved.ready));
    memcpy(saved.scripts, monstersScriptsEntities, sizeof(saved.scripts));
    memcpy(saved.status, unknownMonsterStatus0, sizeof(saved.status));
    memcpy(saved.context, battleScriptContext, sizeof(saved.context));
    memcpy(saved.queue, battleCurrentDamages, sizeof(saved.queue));
    saved.index = battleVar2->m2DA_indexInBattleVar48;
    saved.restoreMask = bBattleTickMode0;

    int failed = checkMonsterSlotActions();

    arenaRosterActive = 0;
    loadMonsterSlots(&saved);
    return failed;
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
#if defined(PLATFORM_PC) && !defined(_WIN32)
        /* Both scale snapshots are empty before the first enemy load. */
        CHECK(monsterSlotActions() == 0);
#endif
        CHECK(scriptStats() == 0);
#ifndef _WIN32
#ifdef PLATFORM_PC
        CHECK(scriptStatAdds() == 0);
        CHECK(scriptArithmetic() == 0);
        CHECK(nativeResourceChanges() == 0);
        CHECK(nativeGearKnockouts() == 0);
        CHECK(endOfTurnLosses() == 0);
#endif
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
        CHECK(scriptTargets(checkScriptTargets) == 0);
        CHECK(scriptTargets(checkRandomTargets) == 0);
        CHECK(scriptTargets(checkScriptRows) == 0);
        CHECK(scriptTargets(checkScriptConditions) == 0);
        CHECK(attackTargetEligibility() == 0);
        CHECK(attackTargetDirection() == 0);
#ifdef PLATFORM_PC
        CHECK(enemyTurns() == 0);
        CHECK(enemyAttack(1, 0x08, 1) == 0);
        CHECK(enemyAttack(6, 0x10, 0x10) == 0);
        CHECK(multiHitTotals() == 0);
        CHECK(enemyAbilities() == 0);
        CHECK(storyGearFuelBoundary(GEAR_COST) == 0);
        CHECK(storyGearFuelBoundary(GEAR_COST - 1) == 0);
        CHECK(storyGearSelectorCancel() == 0);
#endif
        CHECK(attackTargetHandoff() == 0);
#ifdef PLATFORM_PC
        CHECK(defendEscapeGate(1, 3, 1, 0x4F) == 0);
        CHECK(defendEscapeGate(0, 9, 0, 0) == 0);
        CHECK(gearCharge(400, 470) == 0);
        CHECK(gearCharge(970, 1000) == 0);
        const u8 confirms[] = {4, 6, 7};
        for (int gear = 0; gear <= 1; gear++) {
            for (int roll = 0; roll < 200; roll++) {
                /* All 100 outcomes solo, then again with a full party and a rotating actor. */
                u8 members = roll < 100 ? 1 : 3;
                u8 slot = roll % members;
                practice = 1;
                CHECK(escapeConfirmation(roll, gear, members, slot, confirms[roll % 3]) == 0);
                practice = 0;
                CHECK(escapeConfirmation(roll, gear, members, slot, confirms[roll % 3]) == 0);
            }
        }
        CHECK(itemTargetReopen() == 0);
        CHECK(itemTargetMove(0) == 0);
        CHECK(itemTargetMove(1) == 0);
        CHECK(itemEmptySlotReject() == 0);
        CHECK(storyEtherAdmission(ETHER_COST) == 0);
        CHECK(storyEtherAdmission(ETHER_COST - 1) == 0);
        CHECK(storyEtherPicker(ETHER_CONFIRM_BUTTON, 0x1000, 0x0008, 3) == 0);
        practice = 1;
        CHECK(storyEtherPicker(ETHER_CONFIRM_BUTTON, 0x1000, 0x0008, 3) == 0);
        practice = 0;
        CHECK(storyEtherPicker(ETHER_CANCEL_BUTTON, 0x8000, 0x0004, 2) == 0);
        CHECK(storyEtherPicker(ETHER_CANCEL_BUTTON, 0x0000, 0x0003, 0) == 0);
        CHECK(storyEtherNoKOAlly() == 0);
        CHECK(formationRelease() == 0);
        CHECK(reloadAmmo() == 0);
        CHECK(practiceLoad(file, scripts) == 0);
        CHECK(shortParty() == 0);
        CHECK(sixthEnemyDirection() == 0);
#endif
#endif
    }
#if defined(PLATFORM_PC) && defined(VERSION_US) && !defined(_WIN32)
    CHECK(defendConfirmation() == 0);
#endif
    printf("combat %s: %d checks passed\n", argv[2], checks);
    return 0;
}
