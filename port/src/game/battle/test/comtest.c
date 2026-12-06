/* The party COM's plan on foot (port/src/game/battle/com.c, xg-9rjj.9): revive a fallen ally, the healing
 * item it picks, the Combo, else attack or defend, each with the first button the COM presses for it. The
 * battle is synthetic: entity 0 on foot with ally 1 on side 0 and an opponent 3 on side 1, a versus battle
 * whose side 0 is the COM's, its level per case, its turns not shown. The battle's helpers the planner calls
 * are this test's own (a target bit per entity, an ability bit per place), and rand() is scripted. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "main/game_state.h"
#include "battle/battle.h"
#include "pc_arena.h"

static int checks;
#ifndef _WIN32
static void dumpLog(void); /* a failed check shows the COM's log */
#define CHECK_CONTEXT dumpLog()
#endif
#include "test/check.h"

#ifndef _WIN32
#include "main/battle.h"

/* ---- the platform's answers ---- */

static int comLevel;
int pcArenaRosterSide(int entity) { return entity < 3 ? 0 : 1; }
int pcVersusSession(void) { return PC_VERSUS_IN; }
int pcComSide(int side) { return side == 0; }
int pcComLevel(void) { return comLevel; }
int pcComShow(void) { return 0; }
int pcVersusMirrorSlot(int entity) { (void)entity; return 0; }
sBattle800CDD40Sub* pcVersusMirrorRows(int entity, int gear) { (void)entity; (void)gear; return NULL; }
int pcVersusPartyCanExitGear(int slot) { (void)slot; return 0; }
u8 pcBattleCharacter(u32 entity) { return (u8)entity; }
unsigned int hwVSyncCount(void) { return 0; }
void battleSoundEffect2(u8 id) { (void)id; }

/* The log, line by line. */
#define LOG_LINES 64
static char logLines[LOG_LINES][256];
static int logCount;
void pcArenaLog(const char* fmt, ...) {
    va_list ap;
    if (logCount >= LOG_LINES) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(logLines[logCount++], sizeof logLines[0], fmt, ap);
    va_end(ap);
}

static int logHas(const char* text) {
    int i;
    for (i = 0; i < logCount; i++) {
        if (strstr(logLines[i], text) != NULL) {
            return 1;
        }
    }
    return 0;
}

/* rand(): the script's values in turn, then 0. */
static int randScript[8];
static int randCount;
static int randAt;
s32 rand(void) { return randAt < randCount ? randScript[randAt++] : 0; }

/* ---- the battle's state and helpers ---- */

GameState gameState;
BattleBss_800CCCE8 battleEntities;
BattleBss_800D2DCC isBattleSlotFilled;
sBattleVisualEntity battleVisualEntities[11];
sApStruct apConfigArray[11];
sBattleItemList battleEffectBF;
BattleBss_800D2C0A D_800D2C0A;
static sBattleVar1 var1;
static sBattleVar2 var2;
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

/* The test's own conventions: entity i is target bit i; ability place i is bit 15 - i of a learned mask. */
u16 characterIdToTargetBitmask(u8 i) { return (u16)(1u << i); }
u16 bitmaskCharacterCheck(u16 mask, u8 i) { return (u16)(mask & (1u << i)); }
u16 bitmaskCharacterCheckReverse(u16 a, u8 b) { return (u16)(a & (0x8000u >> b)); }
u8 selectNewSlotByDirection(u8 inputSlot, u8 direction) { (void)direction; return inputSlot; }
s32 isGearComboAttackAvailable(s32 cmd, u8 entity) { (void)cmd; (void)entity; return 0; }

#define B_RIGHT 0
#define B_DOWN 1
#define B_LEFT 2
#define B_NONE 8
#define C_TRIANGLE 0
#define C_SQUARE 1
#define C_CROSS 2
#define C_COMBO 5
#define C_CALL_GEAR 7
#define C_ATTACK 9
#define LEVEL_EASY 0
#define LEVEL_NORMAL 1
#define F_SELF 0x4000
#define F_FALLEN 0x8000
#define ITEM_HEAL ((s16)0x8000)
#define ITEM_REVIVE 0x0100

static void member(int e, int hp, int maxHp) {
    isBattleSlotFilled.m0_isBattleSlotFilled[e] = 1;
    battleEntities.m0_entities[e].m0_base.m4C_HP = (u16)hp;
    battleEntities.m0_entities[e].m0_base.m4E_MaxHP = (u16)maxHp;
}

/* Everything back to a quiet battle at the start of entity 0's command loop, at this level. */
static void reset(int level) {
    memset(&gameState, 0, sizeof gameState);
    memset(&battleEntities, 0, sizeof battleEntities);
    memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
    memset(battleVisualEntities, 0, sizeof battleVisualEntities);
    memset(apConfigArray, 0, sizeof apConfigArray);
    memset(&battleEffectBF, 0, sizeof battleEffectBF);
    memset(&var1, 0, sizeof var1);
    memset(&var2, 0, sizeof var2);
    memset(battlePartyCharacterIds, 0, sizeof battlePartyCharacterIds);
    memset(logLines, 0, sizeof logLines);
    logCount = 0;
    randCount = randAt = 0;
    comLevel = level;
    member(0, 1000, 1000);
    member(1, 1000, 1000);
    member(3, 1000, 1000);
    battleVar1->mCB_drawCommandRing = 1; /* the ring listens */
    battleVar2->m2DD_currentActiveBattleMenu = 0;
    battleVar2->m0_entityMenus[0].m3C_currentTarget = 3;
    battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_CALL_GEAR] = 1; /* no Gear to call */
}

static void stock(int slot, int id, u16 targetFlags, s16 flags, int power) {
    battleEffectBF.m42_ids[slot] = (u8)id;
    battleEffectBF.m12_counts[slot] = 1;
    battleEntities.m5518_items[id].m4_targetFlags = targetFlags;
    battleEntities.m5518_items[id].mA.item.mA_flags = flags;
    battleEntities.m5518_items[id].m8_power = (u8)power;
}

/* The turn begins and the COM is asked for the frame's button until it presses one (a planner that never
 * does fails: -1). */
static int firstPress(void) {
    int i;
    pcComTurnBegin(0);
    if (!pcComTurnOn()) {
        return -1;
    }
    for (i = 0; i < 16; i++) {
        u8 b = pcComBattleButton(B_NONE);
        if (b != B_NONE) {
            return b;
        }
    }
    return -1;
}

static void dumpLog(void) {
    int i;
    for (i = 0; i < logCount; i++) {
        fprintf(stderr, "  %s\n", logLines[i]);
    }
}

/* (a) A fallen ally, a revive item in slot 2 and no revive Ether: Normal revives with the item; Easy attacks. */
static int revive(void) {
    reset(LEVEL_NORMAL);
    battleEntities.m0_entities[1].m0_base.m4C_HP = 0;
    battleEntities.m0_entities[1].m0_base.m7C_statusFlags[0] = 0x8000;
    stock(2, 7, F_FALLEN, ITEM_REVIVE, 5);
    CHECK(firstPress() == B_DOWN);
    CHECK(logHas("COM: entity 0 plans an item"));
    CHECK(logHas("(slot 2,") && logHas(") for 1"));

    reset(LEVEL_EASY);
    battleEntities.m0_entities[1].m0_base.m4C_HP = 0;
    battleEntities.m0_entities[1].m0_base.m7C_statusFlags[0] = 0x8000;
    stock(2, 7, F_FALLEN, ITEM_REVIVE, 5);
    CHECK(firstPress() == B_RIGHT);
    CHECK(logHas("COM: entity 0 plans an attack"));
    CHECK(!logHas("COM: item"));
    return 0;
}

/* (b) No healing Ether; healing items of power 4, 10 and 20 (200, 500, 1000 HP) in slots 0, 1, 2. */
static void healItems(int slots) {
    static const int power[3] = {4, 10, 20};
    int s;
    for (s = 0; s < slots; s++) {
        stock(s, 1 + s, 0, ITEM_HEAL, power[s]);
    }
}

static int heal(void) {
    /* 700 missing (30%): only the 1000 restores it */
    reset(LEVEL_NORMAL);
    member(1, 300, 1000);
    healItems(3);
    CHECK(firstPress() == B_DOWN);
    CHECK(logHas("COM: entity 0 plans an item"));
    CHECK(logHas("(slot 2,") && logHas(") for 1"));

    /* none restores it: the largest there is */
    reset(LEVEL_NORMAL);
    member(1, 300, 1000);
    healItems(2);
    CHECK(firstPress() == B_DOWN);
    CHECK(logHas("COM: entity 0 plans an item"));
    CHECK(logHas("(slot 1,") && logHas(") for 1"));

    /* 400 missing (33%): the smallest that restores it */
    reset(LEVEL_NORMAL);
    member(1, 200, 600);
    healItems(3);
    CHECK(firstPress() == B_DOWN);
    CHECK(logHas("COM: entity 0 plans an item"));
    CHECK(logHas("(slot 1,") && logHas(") for 1"));
    return 0;
}

/* (c) A user-only item is not used on the ally: the same item aimed at an ally would be the choice. */
static int selfOnly(void) {
    /* control: slot 0's 1000 HP for an ally, slot 1's 200: slot 0 */
    reset(LEVEL_NORMAL);
    member(1, 300, 1000);
    stock(0, 1, 0, ITEM_HEAL, 20);
    stock(1, 2, 0, ITEM_HEAL, 4);
    CHECK(firstPress() == B_DOWN);
    CHECK(logHas("(slot 0,") && logHas(") for 1"));

    /* slot 0's only for its user: slot 1 */
    reset(LEVEL_NORMAL);
    member(1, 300, 1000);
    stock(0, 1, F_SELF, ITEM_HEAL, 20);
    stock(1, 2, 0, ITEM_HEAL, 4);
    CHECK(firstPress() == B_DOWN);
    CHECK(logHas("COM: entity 0 plans an item"));
    CHECK(!logHas("(slot 0,"));
    CHECK(logHas("(slot 1,") && logHas(") for 1"));
    return 0;
}

/* (d) Nothing to heal, no Gear to call; 12 stored AP and a learned Deathblow of 4 AP. */
static void comboReady(void) {
    apConfigArray[0].m0_storedAP = 12;
    battlePartyCharacterIds[0] = 0;
    gameState.m16C0_abilities[0].m0_unlockedAbilitiesBitField[0] = 0x8000; /* the list's first */
    battleEntities.m1058_partyBattleStats[0][7].m17_apCost = 4;
}

static int combo(void) {
    reset(LEVEL_NORMAL);
    comboReady();
    randScript[0] = 0; /* even: Normal takes the Combo */
    randCount = 1;
    CHECK(firstPress() == B_RIGHT);
    CHECK(logHas("COM: entity 0 plans a Combo"));
    CHECK(logHas("COM: Combo: Deathblow at 0 (4 AP) x3 of 12 stored"));

    reset(LEVEL_NORMAL);
    comboReady();
    randScript[0] = 1; /* odd: an attack */
    randScript[1] = 1;
    randCount = 2;
    CHECK(firstPress() == B_RIGHT);
    CHECK(logHas("COM: entity 0 plans an attack"));
    CHECK(!logHas("Combo"));
    return 0;
}

/* (e) No attack command or attack button and no damage Ether: defend. */
static int defend(void) {
    reset(LEVEL_NORMAL);
    battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_ATTACK] = 1;
    battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_TRIANGLE] = 1;
    battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_SQUARE] = 1;
    battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_CROSS] = 1;
    CHECK(firstPress() == B_LEFT);
    CHECK(logHas("COM: entity 0 plans to defend"));
    return 0;
}
#endif

int main(void) {
#ifndef _WIN32
    if (revive() || heal() || selfOnly() || combo() || defend()) {
        return 1;
    }
#endif
    printf("com: %d checks passed\n", checks);
    return 0;
}
