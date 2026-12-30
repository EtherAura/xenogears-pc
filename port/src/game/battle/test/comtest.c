/* The party COM's plan on foot (port/src/game/battle/com.c, xg-9rjj.9): revive a fallen ally, the healing
 * item it picks, the Combo, else attack or defend, each with the first button the COM presses for it. The
 * battle is synthetic: entity 0 on foot with ally 1 on side 0 and an opponent 3 on side 1, a versus battle
 * whose side 0 is the COM's, its level per case, its turns not shown. The battle's helpers the planner calls
 * are this test's own (a target bit per entity, an ability bit per place, the cursor's moves from a table), and
 * rand() is scripted. Then the plans in a Gear, the whole way out of a plan given up on the Combo's or the
 * Special's place, and the presses that follow a plan: the item list's rows and columns, its target, its waits
 * and refusals, an attack's opponent with the cursor's way there, and an attack's hits on foot: the Deathblow or
 * the plain hits its AP pay for, a press that is lost and one that is never taken. Finally the story party's
 * hidden turns, changes of assignment on load, and a stalled turn given back to the player. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "main/game_state.h"
#include "battle/battle.h"
#include "pc_arena.h"
#include "pc_partylead.h"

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
static int session, autoParty, turnPlace, leader;
int pcArenaRosterSide(int entity) { return entity < 3 ? 0 : 1; }
int pcVersusSession(void) { return session; }
int pcComSide(int side) { return side == 0 && (session == PC_VERSUS_IN || autoParty); }
int pcPartyTurnPlace(void) { return turnPlace; }
int pcPartyLead(int place) { return place == turnPlace ? leader : PC_LEAD_YOU; }
int pcComLevel(void) { return comLevel; }
static int comShow; /* the COM's turns are shown, at a player's pace */
int pcComShow(void) { return comShow; }
int pcVersusMirrorSlot(int entity) { (void)entity; return 0; }
sBattle800CDD40Sub* pcVersusMirrorRows(int entity, int gear) { (void)entity; (void)gear; return NULL; }
static int canExitGear; /* a versus battle with Allow dismounting (the Special's place is the dismount's) */
int pcVersusPartyCanExitGear(int slot) { (void)slot; return canExitGear; }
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
static int randCalls;
s32 rand(void) {
    randCalls++;
    return randAt < randCount ? randScript[randAt++] : 0;
}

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
u8 previousNewBattleInputButton[2]; /* the last two directions pressed, the later one second */

static u8 slotMoves[11][4]; /* where the cursor goes from a slot by a direction (B_RIGHT..B_UP); reset(): it stays */
static int blinkCalls;
static u16 blinkMasks[2];
void updateCharacterBlinkingTask(u16 mask) {
    if (blinkCalls < 2) blinkMasks[blinkCalls] = mask;
    blinkCalls++;
}

/* The test's own conventions: entity i is target bit i; ability place i is bit 15 - i of a learned mask. */
u16 characterIdToTargetBitmask(u8 i) { return (u16)(1u << i); }
u16 bitmaskCharacterCheck(u16 mask, u8 i) { return (u16)(mask & (1u << i)); }
u16 bitmaskCharacterCheckReverse(u16 a, u8 b) { return (u16)(a & (0x8000u >> b)); }
u8 selectNewSlotByDirection(u8 inputSlot, u8 direction) { return slotMoves[inputSlot][direction]; }
s32 isGearComboAttackAvailable(s32 cmd, u8 entity) { (void)cmd; (void)entity; return 1; } /* every Gear attack is open */

#define B_RIGHT 0
#define B_DOWN 1
#define B_LEFT 2
#define B_UP 3
#define B_CROSS 4
#define B_TRIANGLE 6
#define B_SQUARE 7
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
    int i;
    memset(&gameState, 0, sizeof gameState);
    memset(&battleEntities, 0, sizeof battleEntities);
    memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
    memset(battleVisualEntities, 0, sizeof battleVisualEntities);
    memset(apConfigArray, 0, sizeof apConfigArray);
    memset(&battleEffectBF, 0, sizeof battleEffectBF);
    memset(&var1, 0, sizeof var1);
    memset(&var2, 0, sizeof var2);
    memset(battlePartyCharacterIds, 0, sizeof battlePartyCharacterIds);
    memset(&D_800D2C0A, 0, sizeof D_800D2C0A);
    memset(gearDeathblowAbilityIds, 0, sizeof gearDeathblowAbilityIds);
    memset(previousNewBattleInputButton, 0xFF, sizeof previousNewBattleInputButton); /* as the turn's start does */
    memset(targetsPerPriority, 0xFF, sizeof targetsPerPriority); /* no opponent listed */
    battleMenuScrollRequest = 0;
    abilityTargetBitmask = 0;
    abilitySelectedTarget = 0;
    for (i = 0; i < 11; i++) {
        memset(slotMoves[i], i, sizeof slotMoves[i]);
    }
    canExitGear = 0;
    session = PC_VERSUS_IN;
    autoParty = 0;
    turnPlace = -1;
    leader = PC_LEAD_YOU;
    blinkCalls = randCalls = 0;
    comShow = 0;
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

/* ---- in a Gear (xg-9rjj.10): entity 0 in its Gear, ally 1 and opponent 3 on foot ---- */

#define LEVEL_HARD 2
#define GEAR_ETHER 0x15         /* a Gear's Ethers in its command rows, */
#define GEAR_SPECIAL 37         /* and its four Specials */
#define GEAR_EFFECT_REPAIR 4    /* HP by the row's power */
#define F_ENEMIES 0x1000
#define BOOSTED 0x8000

/* Entity 0 in its Gear, with these HP and fuel; its attacks of 1, 2, 3 AP cost 10, 20, 30 fuel. */
static void gear(int hp, int maxHp, int fuel, int maxFuel) {
    GameStateGear* g = &battleEntities.m0_entities[0].mA4_gear;
    apConfigArray[0].m1_gearState = 1;
    g->m60_hp = hp;
    g->m64_maxHp = maxHp;
    g->m38_fuel = (u16)fuel;
    g->m3A_maxFuel = (u16)maxFuel;
    D_800D2C0A.m0_fuelCosts[1] = 10;
    D_800D2C0A.m0_fuelCosts[2] = 20;
    D_800D2C0A.m0_fuelCosts[3] = 30;
}

/* Special 0 learned: a repair of its own side, 20 fuel. */
static void repairSpecial(void) {
    sBattle800CDD40Sub* row = &battleEntities.m2228_mechaBattleStats[0][GEAR_SPECIAL];
    gameState.m16C0_abilities[0].m1A_unlockedGearAbilities = 0x8000;
    row->m0_flags = F_SELF;
    row->m16_effectType = GEAR_EFFECT_REPAIR;
    row->m11_power = 10;
    row->m24_fuelCost = 20;
}

/* (a) Gear HP 30 of 100 at Normal: the repair Special; where the Special's place is the dismount's, none. */
static int gearRepair(void) {
    reset(LEVEL_NORMAL);
    gear(30, 100, 50, 100);
    repairSpecial();
    CHECK(firstPress() == B_UP);
    CHECK(logHas("COM: entity 0 plans a Special"));
    CHECK(logHas("COM: Special 0"));

    reset(LEVEL_NORMAL);
    gear(30, 100, 50, 100);
    repairSpecial();
    canExitGear = 1;
    CHECK(firstPress() == B_RIGHT);
    CHECK(!logHas("plans a Special"));
    CHECK(!logHas("COM: Special"));
    CHECK(logHas("COM: entity 0 plans an attack"));

    /* comparison: the same Special aimed at the other side is not a repair */
    reset(LEVEL_NORMAL);
    gear(30, 100, 50, 100);
    repairSpecial();
    battleEntities.m2228_mechaBattleStats[0][GEAR_SPECIAL].m0_flags = F_ENEMIES;
    CHECK(firstPress() == B_RIGHT);
    CHECK(!logHas("COM: Special"));
    return 0;
}

/* (b) Hard, HP full: the Booster with 70 of 100 fuel; not with 50, nor while it is on. */
static int gearBooster(void) {
    reset(LEVEL_HARD);
    gear(100, 100, 70, 100);
    CHECK(firstPress() == B_RIGHT);
    CHECK(logHas("COM: entity 0 plans the Booster"));

    reset(LEVEL_HARD);
    gear(100, 100, 50, 100);
    CHECK(firstPress() == B_RIGHT);
    CHECK(!logHas("the Booster"));
    CHECK(logHas("COM: entity 0 plans an attack"));

    reset(LEVEL_HARD);
    gear(100, 100, 70, 100);
    battleEntities.m0_entities[0].mA4_gear.m80_statusFlags2 = BOOSTED;
    CHECK(firstPress() == B_RIGHT);
    CHECK(!logHas("the Booster"));
    CHECK(logHas("COM: entity 0 plans an attack"));
    return 0;
}

/* (c) Fuel below every attack's cost and no damage Ether: Charge (left on the ring); fuel for one: attack. */
static int gearCharge(void) {
    reset(LEVEL_NORMAL);
    gear(100, 100, 5, 100);
    CHECK(firstPress() == B_LEFT);
    CHECK(logHas("COM: entity 0 plans to defend"));

    reset(LEVEL_NORMAL);
    gear(100, 100, 30, 100);
    CHECK(firstPress() == B_RIGHT);
    CHECK(logHas("COM: entity 0 plans an attack"));
    return 0;
}

/* (d) Attack level 2 and a learned Deathblow for a 2 AP attack then a 3 AP one (35 fuel after the first): on
 * the target menu, its target confirmed, the first attack is Square, which lets the Deathblow follow. */
static void deathblowReady(int level, int fuel, int learned) {
    reset(level);
    gear(100, 100, fuel, 100);
    D_800D2C0A.m2A_mode = 2;
    D_800D2C0A.m0_fuelCosts[2 * 3 + 3] = 15;
    gearDeathblowAbilityIds[2 * 3 + 3 - 1] = 4;
    if (learned) {
        gameState.m16C0_abilities[0].m0_unlockedAbilitiesBitField[2] = 0x8000 >> 4;
    }
    battleVar2->m2DD_currentActiveBattleMenu = 0x19; /* M_GEAR_TARGET */
    battleVar2->m2E9_targetConfirmed = 1;
}

static int gearDeathblow(void) {
    deathblowReady(LEVEL_NORMAL, 100, 1);
    CHECK(firstPress() == B_SQUARE);
    CHECK(logHas("COM: entity 0 plans an attack"));

    deathblowReady(LEVEL_EASY, 100, 1); /* Easy: the strongest */
    CHECK(firstPress() == B_CROSS);

    deathblowReady(LEVEL_NORMAL, 100, 0); /* not learned */
    CHECK(firstPress() == B_CROSS);

    deathblowReady(LEVEL_NORMAL, 30, 1); /* 30 fuel: 10 after Square, the Deathblow's 15 not paid */
    CHECK(firstPress() == B_CROSS);
    return 0;
}

/* (e) Attack level 4, infinity: only a learned infinity Deathblow attacks, at its own cost (60 fuel each), also
 * while the plan is made and no combo input has begun. The three have ability bits 5, 6, 7, the plain attacks'
 * places 1, 2, 3; `learned` has bit n - 1 for the one of n AP. */
#define INFINITY_ALL 7
static void infinityReady(int attackLevel, int fuel, int learned) {
    int i;
    reset(LEVEL_NORMAL);
    gear(100, 100, fuel, 100);
    D_800D2C0A.m2A_mode = (u8)attackLevel;
    D_800D2C0A.m0_fuelCosts[4 * 3 + 1] = 60;
    D_800D2C0A.m0_fuelCosts[4 * 3 + 2] = 60;
    D_800D2C0A.m1E = 60; /* 4 * 3 + 3: one past the array */
    for (i = 0; i < 3; i++) {
        gearDeathblowAbilityIds[i] = (u8)(1 + i);
        gearDeathblowAbilityIds[4 * 3 + i] = (u8)(5 + i);
        if (learned & (1 << i)) {
            gameState.m16C0_abilities[0].m0_unlockedAbilitiesBitField[2] |= (u16)(0x8000 >> (5 + i));
        }
    }
    randScript[0] = 99; /* no Ether in place of an attack */
    randCount = 1;
}

static int gearInfinity(void) {
    static const int button[3] = {B_TRIANGLE, B_SQUARE, B_CROSS};
    sBattle800CDD40Sub* ether;
    int i;

    /* 40 fuel pays for every plain attack and no infinity Deathblow: Charge */
    infinityReady(4, 40, INFINITY_ALL);
    CHECK(firstPress() == B_LEFT);
    CHECK(logHas("COM: entity 0 plans to defend"));

    infinityReady(4, 100, INFINITY_ALL);
    CHECK(firstPress() == B_RIGHT);
    CHECK(logHas("COM: entity 0 plans an attack"));

    infinityReady(4, 100, 0); /* none learned */
    CHECK(firstPress() == B_LEFT);
    CHECK(logHas("COM: entity 0 plans to defend"));

    infinityReady(4, 40, 1); /* only the 1 AP one, which the fuel pays for */
    D_800D2C0A.m0_fuelCosts[4 * 3 + 1] = 30;
    CHECK(firstPress() == B_RIGHT);
    CHECK(logHas("COM: entity 0 plans an attack"));

    /* no attack the fuel pays for, and a learned damage Ether the EP pay for */
    infinityReady(4, 40, INFINITY_ALL);
    gameState.m16C0_abilities[0].m0_unlockedAbilitiesBitField[3] = 0x8000; /* the list's first */
    battleEntities.m0_entities[0].m0_base.m50_MP = 10;
    ether = &battleEntities.m2228_mechaBattleStats[0][GEAR_ETHER];
    ether->m0_flags = F_ENEMIES;
    ether->m11_power = 10;
    ether->m13_cost = 5;
    CHECK(firstPress() == B_UP);
    CHECK(logHas("COM: entity 0 plans an Ether"));

    /* attack level 3 keeps the plain attacks: their costs, and nothing to learn */
    infinityReady(3, 40, 0);
    CHECK(firstPress() == B_RIGHT);
    CHECK(logHas("COM: entity 0 plans an attack"));

    /* on the target menu, its target confirmed: the one that is learned, and alone paid for, is the one pressed */
    for (i = 0; i < 3; i++) {
        infinityReady(4, 40, 1 << i);
        if (i == 2) {
            D_800D2C0A.m1E = 30;
        } else {
            D_800D2C0A.m0_fuelCosts[4 * 3 + 1 + i] = 30;
        }
        battleVar2->m2DD_currentActiveBattleMenu = 0x19; /* M_GEAR_TARGET */
        battleVar2->m2E9_targetConfirmed = 1;
        CHECK(firstPress() == button[i]);
    }
    return 0;
}

/* ---- a plan given up on the Combo's or the Special's place (xg-0mkb8): the way to Defend is past Escape ---- */

#define B_CANCEL 5
#define C_ESCAPE 8
#define M_DEFEND 3
#define M_COMBO 7
#define M_ESCAPE 9
#define M_GEAR_CHARGE 0x12
#define M_GEAR_ESCAPE 0x17
#define M_GEAR_SPECIAL 0x18
#define ASKS 400 /* more than a list is waited for (300) and the longest pause between presses */

static int confirmedAt; /* the place the last Cross was pressed on */

/* The ring's answer to a button on these six places, by the game's rules (src/battle/b_80080AE4.c): Left goes to
 * Escape when it is open; when it is closed, the first Left only buzzes and the second goes past it, if the
 * last direction recorded is Left. The other directions are not the way and move nothing here. */
static void ringPress(int b) {
    u8* menu = &battleVar2->m2DD_currentActiveBattleMenu;
    int shut = battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_ESCAPE] != 0;
    int gear = *menu >= 0x10;
    int guard = gear ? M_GEAR_CHARGE : M_DEFEND;
    int escape = gear ? M_GEAR_ESCAPE : M_ESCAPE;
    int from = *menu;

    if (b == B_CROSS) {
        confirmedAt = from;
        if (from == guard || from == escape) {
            battleVar2->m2DE_actionDone = 1;
        } else {
            battleVar1->mCB_drawCommandRing = 0; /* its list is being loaded */
        }
    } else if (b == B_CANCEL) {
        battleVar1->mCB_drawCommandRing = 1; /* the ring again, where it was */
    } else if (b == B_LEFT) {
        if (from == escape) {
            *menu = (u8)guard;
        } else if (!shut) {
            *menu = (u8)escape;
        } else if (from != guard) {
            if (battleVar2->m2F6_doublePressPending != 0 && previousNewBattleInputButton[1] == B_LEFT) {
                *menu = (u8)guard;
            } else {
                battleVar2->m2F6_doublePressPending = 1;
            }
        }
        if (*menu != from) {
            battleVar2->m2F6_doublePressPending = 0; /* the command loop's, for a new place */
        }
    }
}

/* The COM's next button, which the ring takes; -1 when it presses none in ASKS frames. */
static int nextPress(void) {
    int i;
    for (i = 0; i < ASKS; i++) {
        u8 b = pcComBattleButton(B_NONE);
        if (b != B_NONE) {
            ringPress(b);
            return b;
        }
    }
    return -1;
}

/* A turn that begins on the Combo's place with a Combo to plan (in a Gear: the Special's, with a repair). */
static void beginOnPlace(int inGear, int shut, int show) {
    reset(LEVEL_NORMAL);
    if (inGear) {
        gear(30, 100, 50, 100);
        repairSpecial();
    } else {
        comboReady();
        randScript[0] = 0; /* even: Normal takes the Combo */
        randCount = 1;
    }
    comShow = show;
    confirmedAt = -1;
    battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_ESCAPE] = (u16)shut;
    battleVar2->m2DD_currentActiveBattleMenu = inGear ? M_GEAR_SPECIAL : M_COMBO;
    pcComTurnBegin(0);
}

/* The command is confirmed and its list never opens: Cancel, Left, Left, Cross on Defend (a Gear: Charge), and
 * nothing else; Escape is on the way when it is open, and is not confirmed. */
static int givenUp(int inGear, int shut, int show) {
    int from = inGear ? M_GEAR_SPECIAL : M_COMBO;

    beginOnPlace(inGear, shut, show);
    CHECK(nextPress() == B_CROSS && confirmedAt == from);
    CHECK(logHas(inGear ? "COM: entity 0 plans a Special" : "COM: entity 0 plans a Combo"));
    CHECK(nextPress() == B_CANCEL);
    CHECK(logHas(inGear ? "the list did not open" : "the Combo list did not open"));
    CHECK(nextPress() == B_LEFT);
    CHECK(battleVar2->m2DD_currentActiveBattleMenu == (shut ? from : inGear ? M_GEAR_ESCAPE : M_ESCAPE));
    CHECK(nextPress() == B_LEFT);
    CHECK(battleVar2->m2DD_currentActiveBattleMenu == (inGear ? M_GEAR_CHARGE : M_DEFEND));
    CHECK(nextPress() == B_CROSS);
    CHECK(confirmedAt == (inGear ? M_GEAR_CHARGE : M_DEFEND));
    CHECK(nextPress() == -1);
    return 0;
}

/* The two bytes the ring reads are written as a pad's press writes them: by a direction, and by nothing else. */
static int recordedAs(int before, int last) {
    return previousNewBattleInputButton[0] == before && previousNewBattleInputButton[1] == last;
}

static int recorded(int show) {
    beginOnPlace(0, 1, show);
    CHECK(nextPress() == B_CROSS);
    CHECK(recordedAs(0xFF, 0xFF));
    CHECK(nextPress() == B_CANCEL);
    CHECK(recordedAs(0xFF, 0xFF));
    CHECK(nextPress() == B_LEFT);
    CHECK(recordedAs(0xFF, B_LEFT));
    CHECK(nextPress() == B_LEFT);
    CHECK(recordedAs(B_LEFT, B_LEFT));
    CHECK(nextPress() == B_CROSS);
    CHECK(recordedAs(B_LEFT, B_LEFT));
    return 0;
}

static int giveUps(void) {
    int show;
    for (show = 0; show < 2; show++) {
        if (givenUp(0, 1, show) || givenUp(0, 0, show) || givenUp(1, 1, show) || givenUp(1, 0, show) || recorded(show)) {
            return 1;
        }
    }
    return 0;
}

/* ---- the presses that follow a plan (xg-ahiy3): the item list, its target, an attack's opponent ---- */

#define M_ITEM 2
#define M_TARGET 5
#define OPEN_ITEM 2
#define ITEM_GROUP 0x0001 /* target flags: more than one target */

/* The COM's next button, which the case itself answers; -1 when it presses none in this many frames. */
static int pressWithin(int asks) {
    while (asks-- > 0) {
        u8 b = pcComBattleButton(B_NONE);
        if (b != B_NONE) {
            return b;
        }
    }
    return -1;
}

/* Member 1 is low and the one item, in this slot, heals it: the ring's Item is confirmed, its list not up yet. */
static int itemConfirmed(int slot, u16 targetFlags) {
    reset(LEVEL_NORMAL);
    member(1, 300, 1000);
    stock(slot, 1, targetFlags, ITEM_HEAL, 20);
    pcComTurnBegin(0);
    CHECK(pressWithin(ASKS) == B_DOWN);
    battleVar2->m2DD_currentActiveBattleMenu = M_ITEM;
    CHECK(pressWithin(ASKS) == B_CROSS);
    battleVar1->mCB_drawCommandRing = 0;
    return 0;
}

/* The item in slot 0 is taken from the list. The case says what the list and the target cursor do then: `open` is
 * the list still up, `cursor` the target's shown, on member 0, with both members to choose from. */
static int itemTaken(u16 targetFlags, int open, int cursor) {
    if (itemConfirmed(0, targetFlags)) {
        return 1;
    }
    battleVar1->mB7_openMenuType = OPEN_ITEM;
    CHECK(pressWithin(ASKS) == B_CROSS);
    battleVar1->mB7_openMenuType = open ? OPEN_ITEM : 0;
    battleVar1->mC6_isTargetSelectionCursorVisible = (u8)cursor;
    abilityTargetBitmask = 3;
    abilitySelectedTarget = 0;
    return 0;
}

/* (a) Two columns: down by rows, right for an odd slot, Cross. */
static int listRows(void) {
    static const int way[3][5] = {{5, B_DOWN, B_DOWN, B_RIGHT, B_CROSS}, {4, B_DOWN, B_DOWN, B_CROSS}, {0, B_CROSS}};
    int i;
    int k;
    for (i = 0; i < 3; i++) {
        if (itemConfirmed(way[i][0], 0)) {
            return 1;
        }
        battleVar1->mB7_openMenuType = OPEN_ITEM;
        for (k = 1; k < 5; k++) {
            CHECK(pressWithin(ASKS) == way[i][k]);
            if (way[i][k] == B_CROSS) {
                break;
            }
        }
    }
    return 0;
}

/* (b) Nothing is pressed while the list scrolls, nor before it opens; one that never opens is given up. */
static int listWaits(void) {
    if (itemConfirmed(4, 0)) {
        return 1;
    }
    battleVar1->mB7_openMenuType = OPEN_ITEM;
    CHECK(pressWithin(ASKS) == B_DOWN);
    battleMenuScrollRequest = 1;
    CHECK(pressWithin(ASKS) == -1);
    battleMenuScrollRequest = 0;
    CHECK(pressWithin(1) == B_DOWN);

    if (itemConfirmed(0, 0)) {
        return 1;
    }
    CHECK(pressWithin(300) == -1);
    CHECK(!logHas("the list did not open"));
    CHECK(pressWithin(ASKS) == B_CANCEL);
    CHECK(logHas("the list did not open"));
    return 0;
}

/* (c) The item's target: the cursor's move to ally 1, then Cross, and nothing more; a group has none to go to. */
static int listTarget(void) {
    if (itemTaken(0, 0, 1)) {
        return 1;
    }
    slotMoves[0][B_LEFT] = 1;
    CHECK(pressWithin(ASKS) == B_LEFT);
    abilitySelectedTarget = 1;
    CHECK(pressWithin(ASKS) == B_CROSS);
    battleVar1->mC6_isTargetSelectionCursorVisible = 0;
    CHECK(pressWithin(ASKS) == -1);

    if (itemTaken(ITEM_GROUP, 0, 1)) {
        return 1;
    }
    slotMoves[0][B_LEFT] = 1;
    CHECK(pressWithin(ASKS) == B_CROSS);
    return 0;
}

/* (d) Given up: no move leads to the ally; the list stays up; the target cursor never shows. */
static int listRefused(void) {
    int open;
    if (itemTaken(0, 0, 1)) {
        return 1;
    }
    CHECK(pressWithin(ASKS) == B_CANCEL);
    CHECK(logHas("the cursor does not reach the target"));

    for (open = 0; open < 2; open++) {
        if (itemTaken(0, open, open)) { /* one of the two signs each time */
            return 1;
        }
        slotMoves[0][B_LEFT] = 1;
        CHECK(pressWithin(ASKS) == B_CANCEL);
        CHECK(logHas("the choice was refused"));
    }
    return 0;
}

/* The attack's target menu, the cursor on opponent 3 (1000 HP), with 4, 5 and 6 at 500, 200 and 800 HP listed too.
 * Cross is closed and 2 AP are left: the attack is one Square. */
static void attackMenu(int level) {
    int i;
    reset(level);
    member(4, 500, 1000);
    member(5, 200, 1000);
    member(6, 800, 1000);
    for (i = 0; i < 4; i++) {
        targetsPerPriority[i] = (u8)(3 + i);
    }
    battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_CROSS] = 1;
    battleVar2->m2D4_remainingAP = 2;
    battleVar2->m2DD_currentActiveBattleMenu = M_TARGET;
    battleVar2->m2E8_currentTarget = 3;
    pcComTurnBegin(0);
}

/* (e) Whom it attacks, each in a direction of its own: Normal the one with the least HP, Easy the one rand() names. */
static int attackTarget(void) {
    static const int direction[3] = {B_RIGHT, B_DOWN, B_LEFT}; /* to 4, 5 and 6 */
    int easy;
    int i;
    for (easy = 0; easy < 4; easy++) {
        attackMenu(easy ? LEVEL_EASY : LEVEL_NORMAL);
        for (i = 0; i < 3; i++) {
            slotMoves[3][direction[i]] = (u8)(4 + i);
        }
        randScript[0] = 99; /* Easy: no Ether in place of the attack, */
        randScript[1] = easy; /* then its place in the list, 3 first */
        randCount = 2;
        CHECK(pressWithin(ASKS) == (easy ? direction[easy - 1] : B_DOWN));
        CHECK(logHas("COM: entity 0 plans an attack"));
    }
    return 0;
}

/* (f) The shortest way from 3 to 4 is by 5, not by 6 and 7; an opponent no move leads to: the one under the cursor. */
static int attackWay(void) {
    attackMenu(LEVEL_NORMAL);
    member(4, 100, 1000);
    slotMoves[3][B_RIGHT] = 5;
    slotMoves[3][B_LEFT] = 6;
    slotMoves[5][B_DOWN] = 4;
    slotMoves[6][B_DOWN] = 7;
    slotMoves[7][B_DOWN] = 4;
    CHECK(pressWithin(ASKS) == B_RIGHT);
    battleVar2->m2E8_currentTarget = 5;
    CHECK(pressWithin(ASKS) == B_DOWN);
    battleVar2->m2E8_currentTarget = 4;
    CHECK(pressWithin(ASKS) == B_SQUARE);

    attackMenu(LEVEL_NORMAL);
    CHECK(pressWithin(ASKS) == B_SQUARE);
    return 0;
}

/* ---- an attack's hits on foot (xg-ov3fs): a Deathblow's string and its finisher, else hits to the AP's end ---- */

#define M_ATTACK 1
#define IN_TRIANGLE 2 /* a sequence's inputs; 0xFF ends it */
#define IN_SQUARE 3

/* Three Deathblows made up for this test, by their places among the 13 sequences; a place is its ability bit too.
 * With the finisher A is Triangle, Triangle (5 AP), B Triangle, Square (6 AP) and C Square, Triangle (6 AP). */
enum { AT_B = 1, AT_A = 4, AT_C = 9 };
#define BIT_A (0x8000 >> AT_A)
#define BIT_B (0x8000 >> AT_B)
#define BIT_C (0x8000 >> AT_C)

/* The attack's opponent is confirmed and this many AP are left: the hits are next. */
static void hitsReady(int level, int learned, int ap) {
    static u8 inputs[13][7];
    static u8 abilityBits[13];
    int k;
    memset(inputs, 0xFF, sizeof inputs);
    for (k = 0; k < 13; k++) {
        deathblowInputSequences[k] = inputs[k];
        abilityBits[k] = (u8)k;
    }
    inputs[AT_A][0] = inputs[AT_A][1] = inputs[AT_B][0] = inputs[AT_C][1] = IN_TRIANGLE;
    inputs[AT_B][1] = inputs[AT_C][0] = IN_SQUARE;
    deathblowAbilityIdsByLoadout[0] = abilityBits;
    reset(level);
    gameState.m16C0_abilities[0].m0_unlockedAbilitiesBitField[0] = (u16)learned;
    battleVar2->m2DD_currentActiveBattleMenu = M_TARGET;
    battleVar2->m2E9_targetConfirmed = 1;
    battleVar2->m2D4_remainingAP = (u8)ap;
    randScript[0] = 99; /* no Ether in place of the attack */
    randCount = 1;
    pcComTurnBegin(0);
}

/* The COM's next button: a hit the battle takes spends its AP, one that is lost does not. */
static int hit(int taken) {
    int b = pressWithin(ASKS);
    if (taken) {
        battleVar2->m2D4_remainingAP -= b == B_TRIANGLE ? 1 : b == B_SQUARE ? 2 : b == B_CROSS ? 3 : 0;
    }
    return b;
}

/* (g) Which hits, each one taken: until the AP are spent, or to the Cancel that keeps the rest. */
static int attackHits(void) {
    static const struct {
        int level, learned, ap;
        int closed;    /* the attack button that is closed, -1 none */
        int loadout;
        int random[3]; /* rand()'s values after the plan's */
        int way[4];
        int kept;
    } cases[] = {
        /* the dearest learned Deathblow the AP pay for */
        {LEVEL_NORMAL, BIT_A | BIT_B, 7, -1, 0, {0}, {B_TRIANGLE, B_SQUARE, B_CROSS, B_CANCEL}, 1},
        {LEVEL_NORMAL, BIT_A | BIT_B, 5, -1, 0, {0}, {B_TRIANGLE, B_TRIANGLE, B_CROSS}, 0},
        /* none: not learned; Triangle closed, which both strings have; Cross closed, the finisher */
        {LEVEL_NORMAL, 0, 7, -1, 0, {0}, {B_CROSS, B_CROSS, B_TRIANGLE}, 0},
        {LEVEL_NORMAL, BIT_A | BIT_B, 7, C_TRIANGLE, 0, {0}, {B_CROSS, B_CROSS, B_CANCEL}, 1},
        {LEVEL_NORMAL, BIT_A | BIT_B, 7, C_CROSS, 0, {0}, {B_SQUARE, B_SQUARE, B_SQUARE, B_TRIANGLE}, 0},
        /* two of equal cost: the later one when rand() is odd */
        {LEVEL_NORMAL, BIT_B | BIT_C, 6, -1, 0, {0}, {B_TRIANGLE, B_SQUARE, B_CROSS}, 0},
        {LEVEL_NORMAL, BIT_B | BIT_C, 6, -1, 0, {1}, {B_SQUARE, B_TRIANGLE, B_CROSS}, 0},
        /* Easy: 99 is no Deathblow, then 1 + value % 3 AP for each hit */
        {LEVEL_EASY, BIT_A | BIT_B, 3, -1, 0, {99, 0, 1}, {B_TRIANGLE, B_SQUARE}, 0},
        /* a loadout past the tables reads the first one */
        {LEVEL_NORMAL, BIT_A | BIT_C, 6, -1, 12, {0}, {B_SQUARE, B_TRIANGLE, B_CROSS}, 0},
    };
    int i;
    int k;
    for (i = 0; i < (int)(sizeof cases / sizeof cases[0]); i++) {
        hitsReady(cases[i].level, cases[i].learned, cases[i].ap);
        battleEntities.m0_entities[0].m0_base.m56_battleCommandLoadout = (u8)cases[i].loadout;
        if (cases[i].closed >= 0) {
            battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[cases[i].closed] = 1;
        }
        memcpy(&randScript[1], cases[i].random, sizeof cases[i].random);
        randCount = 4;
        for (k = 0; k < 4 && battleVar2->m2D4_remainingAP > 0; k++) {
            CHECK(hit(1) == cases[i].way[k]);
            if (cases[i].way[k] == B_CANCEL) {
                break;
            }
        }
        CHECK(battleVar2->m2D4_remainingAP == cases[i].kept);
    }
    return 0;
}

/* (h) A press that is lost: the same button until its AP are seen spent, then the next one. */
static int attackLost(void) {
    hitsReady(LEVEL_NORMAL, BIT_B, 7);
    CHECK(hit(0) == B_TRIANGLE);
    CHECK(hit(0) == B_TRIANGLE);
    CHECK(hit(1) == B_TRIANGLE);
    CHECK(hit(0) == B_SQUARE);
    CHECK(hit(1) == B_SQUARE);
    CHECK(hit(1) == B_CROSS);
    return 0;
}

/* (i) Never taken: the first press and 120 more, then the attack is given up, and from the ring it defends. */
static int attackNeverTaken(void) {
    int presses;
    int b = B_NONE;
    hitsReady(LEVEL_NORMAL, BIT_B, 7);
    for (presses = 0; presses < 200 && (b = hit(0)) == B_TRIANGLE; presses++) {
        logCount = 0; /* a line for each press would fill the log */
    }
    CHECK(presses == 121);
    CHECK(b == B_CANCEL);
    CHECK(logHas("COM: entity 0: attack button 6 was not taken"));
    battleVar1->mCB_drawCommandRing = 1;
    battleVar2->m2DD_currentActiveBattleMenu = M_ATTACK;
    CHECK(pressWithin(ASKS) == B_LEFT);
    battleVar2->m2DD_currentActiveBattleMenu = M_DEFEND;
    CHECK(pressWithin(ASKS) == B_CROSS);
    return 0;
}

/* ---- individual places of the story party ---- */

#define M_CHI 4
#define M_GEAR_ATTACK 0x10
#define M_GEAR_CHI 0x13
#define M_GEAR_TARGET 0x19

static void story(int place) {
    session = PC_VERSUS_IDLE;
    turnPlace = place;
    leader = PC_LEAD_COMPUTER;
    comLevel = LEVEL_EASY;
    comShow = 1; /* both settings should be ignored */
}

/* Two learned Deathblows tie at 6 AP. There is a useful item, a Gear to call and
 * a damage Ether. The computer just hits the first of two equally weak enemies. */
static int storyFoot(void) {
    hitsReady(LEVEL_EASY, BIT_B | BIT_C, 7);
    story(0);
    member(1, 100, 1000);
    healItems(3);
    battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_CALL_GEAR] = 0;
    gameState.m16C0_abilities[0].m0_unlockedAbilitiesBitField[1] = 0x8000;
    battleEntities.m0_entities[0].m0_base.m50_MP = 10;
    battleEntities.m1058_partyBattleStats[0][0x16].m0_flags = F_ENEMIES;
    battleEntities.m1058_partyBattleStats[0][0x16].m13_cost = 5;
    battleVar2->m2DD_currentActiveBattleMenu = M_ATTACK;
    battleVar2->m2E9_targetConfirmed = 0;
    pcComTurnBegin(0);
    CHECK(pcComTurnOn() && pcComTurnHidden());
    CHECK(pressWithin(2) == B_CROSS);
    CHECK(logHas("plans an attack"));
    member(4, 250, 1000);
    member(5, 250, 1000);
    for (int i = 0; i < 3; i++) targetsPerPriority[i] = (u8)(3 + i);
    slotMoves[3][B_UP] = 4;
    slotMoves[3][B_RIGHT] = 5;
    battleVar2->m2DD_currentActiveBattleMenu = M_TARGET;
    battleVar2->m2E8_currentTarget = 3;
    CHECK(pressWithin(1) == B_UP);
    battleVar2->m2E8_currentTarget = 4;
    CHECK(hit(1) == B_CROSS);
    battleVar2->m2E9_targetConfirmed = 1;
    battleVar2->m2DD_currentActiveBattleMenu = 100;
    CHECK(hit(1) == B_CROSS);
    CHECK(hit(1) == B_TRIANGLE);
    CHECK(!battleVar2->m2D4_remainingAP && !logHas("Deathblow"));
    CHECK(battleEffectBF.m12_counts[2] == 1 && battleEntities.m0_entities[0].m0_base.m50_MP == 10);
    CHECK(randCalls == 0);
    return 0;
}

static int storyGear(void) {
    for (int infinity = 0; infinity <= 1; infinity++) {
        infinityReady(infinity ? 4 : 2, 100, INFINITY_ALL);
        story(0);
        repairSpecial();
        battleEntities.m0_entities[0].mA4_gear.m60_hp = 20;
        D_800D2C0A.m0_fuelCosts[2] = 5; /* Square costs less than Triangle */
        D_800D2C0A.m0_fuelCosts[4 * 3 + 1] = 40; /* at infinity, Triangle */
        battleVar2->m2DD_currentActiveBattleMenu = M_GEAR_ATTACK;
        CHECK(firstPress() == B_CROSS && pcComTurnHidden());
        CHECK(logHas("plans an attack"));
        battleVar2->m2DD_currentActiveBattleMenu = M_GEAR_TARGET;
        battleVar2->m2E8_currentTarget = targetsPerPriority[0] = 3;
        if (infinity) {
            /* The target menu has already counted its empty first input. */
            battleVar2->m2E7_gearAttackCount = battleVar2->m2D6_comboInputLength = 1;
            battleVar2->m2CC_comboInput[0] = 0xFF;
        }
        CHECK(pressWithin(2) == (infinity ? B_TRIANGLE : B_SQUARE));
        battleVar2->m2E9_targetConfirmed = 1;
        battleVar2->m2E7_gearAttackCount++;
        battleVar2->m2DD_currentActiveBattleMenu = 0x65;
        CHECK(pressWithin(2) == B_CANCEL); /* even with fuel left */
        CHECK(randCalls == 0);
    }
    return 0;
}

static int storyDefend(void) {
    for (int inGear = 0; inGear <= 1; inGear++) {
        reset(LEVEL_EASY);
        story(0);
        if (inGear) {
            gear(100, 100, 5, 100);
            gameState.m16C0_abilities[0].m0_unlockedAbilitiesBitField[3] = 0x8000;
            battleEntities.m0_entities[0].m0_base.m50_MP = 10;
            battleEntities.m2228_mechaBattleStats[0][GEAR_ETHER].m0_flags = F_ENEMIES;
            battleEntities.m2228_mechaBattleStats[0][GEAR_ETHER].m13_cost = 5;
        } else {
            battleVar2->m2D4_remainingAP = 1;
            battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_TRIANGLE] = 1;
        }
        battleVar2->m2DD_currentActiveBattleMenu = inGear ? M_GEAR_ATTACK : M_ATTACK;
        CHECK(firstPress() == B_LEFT);
        CHECK(logHas("plans to defend"));
        battleVar2->m2DD_currentActiveBattleMenu = inGear ? M_GEAR_CHARGE : M_DEFEND;
        CHECK(pressWithin(2) == B_CROSS);
        CHECK(randCalls == 0);
    }
    return 0;
}

/* Auto keeps the versus level, pace and random tie break, with either assignment. */
static int gauntletAuto(void) {
    for (int mode = 0; mode < 3; mode++) {
        hitsReady(LEVEL_NORMAL, BIT_B | BIT_C, 6);
        if (mode != 0) {
            session = PC_VERSUS_IDLE;
            autoParty = 1;
            turnPlace = 0;
            leader = mode == 1 ? PC_LEAD_YOU : PC_LEAD_COMPUTER;
        }
        comShow = 1;
        randScript[1] = 1;
        randCount = 2;
        pcComTurnBegin(0);
        CHECK(pcComTurnOn() && !pcComTurnHidden());
        CHECK(pressWithin(40) == -1);
        CHECK(pcComBattleButton(B_NONE) == B_SQUARE);
        battleVar2->m2D4_remainingAP -= 2;
        CHECK(pressWithin(30) == -1);
        CHECK(pcComBattleButton(B_NONE) == B_TRIANGLE);
        battleVar2->m2D4_remainingAP--;
        CHECK(pressWithin(30) == -1);
        CHECK(pcComBattleButton(B_NONE) == B_CROSS);
        CHECK(randCalls == 2 && logHas("Deathblow 9"));
        pcComTurnBegin(3);
        CHECK(!pcComTurnOn());
    }
    return 0;
}

/* A turn saved with a player at the controls, resumed with the place assigned to the computer. */
static void playerTurn(int place, int menu) {
    reset(LEVEL_NORMAL);
    story(place);
    leader = PC_LEAD_YOU;
    pcComTurnBegin(place);
    leader = PC_LEAD_COMPUTER;
    battleVar2->m2DD_currentActiveBattleMenu = (u8)menu;
    battleVar2->m0_entityMenus[place].m3C_currentTarget = 3;
    battleVar2->m2D4_remainingAP = 4;
    previousNewBattleInputButton[0] = B_UP;
    previousNewBattleInputButton[1] = B_LEFT;
    battleVar2->m2F6_doublePressPending = 1;
}

static int storyTakeOver(void) {
    for (int inGear = 0; inGear <= 1; inGear++) {
        for (int shut = 0; shut <= 1; shut++) {
            int place = inGear ? 2 : 1;
            playerTurn(place, inGear ? M_GEAR_ESCAPE : M_ESCAPE);
            if (inGear) {
                apConfigArray[place].m1_gearState = 1;
                battleEntities.m0_entities[place].mA4_gear.m38_fuel = 100;
            }
            battleVar2->m0_entityMenus[place].m1C_isCommandEnabled[C_ATTACK] = (u16)shut;
            CHECK(!pcComTurnOn());
            CHECK(pcComBattleButton(B_CROSS) == B_NONE);
            CHECK(pcComTurnHidden() && pcComTurnOn());
            CHECK(battleVar2->m2DD_currentActiveBattleMenu ==
                  (inGear ? (shut ? M_GEAR_CHI : M_GEAR_ATTACK) : (shut ? M_CHI : M_ATTACK)));
            CHECK(recordedAs(0xFF, 0xFF) && !battleVar2->m2F6_doublePressPending);
            CHECK(blinkCalls == 1 && blinkMasks[0] == 0);
            CHECK(pcComBattleButton(B_NONE) == (shut ? B_LEFT : B_CROSS));
            CHECK(randCalls == 0);
        }
    }
    return 0;
}

/* A list, its cursor, an attack target or a string belongs to the player through the next ring too. */
static int storyKeepTurn(void) {
    static const int menus[] = {M_ITEM, M_CHI, M_TARGET, M_GEAR_TARGET, 100, 0x65};
    for (int i = 0; i < (int)(sizeof menus / sizeof menus[0]); i++) {
        playerTurn(1, menus[i]);
        battleVar1->mB7_openMenuType = i == 0 ? OPEN_ITEM : 0;
        battleVar1->mC6_isTargetSelectionCursorVisible = i == 1;
        battleVar2->m2E9_targetConfirmed = i >= 4;
        CHECK(pcComBattleButton(B_CANCEL) == B_CANCEL);
        CHECK(!pcComTurnOn() && !pcComTurnHidden());
        CHECK(battleVar2->m2DD_currentActiveBattleMenu == menus[i]);
        CHECK(recordedAs(B_UP, B_LEFT) && battleVar2->m2F6_doublePressPending);
        battleVar1->mB7_openMenuType = battleVar1->mC6_isTargetSelectionCursorVisible = 0;
        battleVar2->m2E9_targetConfirmed = 0;
        battleVar2->m2DD_currentActiveBattleMenu = M_ITEM;
        CHECK(pcComBattleButton(B_DOWN) == B_DOWN && !pcComTurnOn());
        CHECK(blinkCalls == 0 && randCalls == 0);
        pcComTurnBegin(1);
        CHECK(pcComTurnOn() && pcComTurnHidden());
    }
    return 0;
}

static int storyGiveBack(void) {
    for (int confirmed = 0; confirmed <= 1; confirmed++) {
        reset(LEVEL_EASY);
        story(0);
        battleVar2->m2DD_currentActiveBattleMenu = M_ATTACK;
        battleVar2->m2D4_remainingAP = 5;
        CHECK(firstPress() == B_CROSS && pcComTurnHidden());
        battleVar2->m2DD_currentActiveBattleMenu = M_TARGET;
        battleVar2->m2E8_currentTarget = targetsPerPriority[0] = 4;
        member(4, 100, 1000);
        if (confirmed) {
            CHECK(hit(1) == B_CROSS);
            battleVar2->m2E9_targetConfirmed = 1;
            battleVar2->m2DD_currentActiveBattleMenu = 100;
        }
        leader = confirmed ? PC_LEAD_YOU : PC_LEAD_PLAYER2;
        CHECK(!pcComTurnOn() && !pcComTurnHidden()); /* before the pads are filtered */
        CHECK(pcComBattleButton(B_SQUARE) == B_SQUARE);
        CHECK(battleVar2->m2DD_currentActiveBattleMenu == (confirmed ? 100 : M_TARGET));
        CHECK(battleVar2->m2D4_remainingAP == (confirmed ? 2 : 5));
        CHECK(battleVar2->m2E8_currentTarget == 4 && battleVar2->m2E9_targetConfirmed == confirmed);
        if (confirmed) {
            CHECK(blinkCalls == 0);
        } else {
            CHECK(blinkCalls == 2 && blinkMasks[0] == 0 && blinkMasks[1] == characterIdToTargetBitmask(4));
        }
        leader = PC_LEAD_COMPUTER;
        CHECK(pcComBattleButton(B_CANCEL) == B_CANCEL && !pcComTurnOn());
        CHECK(randCalls == 0);
    }
    return 0;
}

/* The first five requests precede the plan. Attack then gets no answer.
 * On request 1801 Cancel brings back the ring, with Escape closed. */
static int storySilent(void) {
    reset(LEVEL_EASY);
    story(0);
    battleVar2->m2DD_currentActiveBattleMenu = M_ATTACK;
    battleVar2->m2D4_remainingAP = 6;
    battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_ESCAPE] = 1;
    battleVar1->mCB_drawCommandRing = 0;
    pcComTurnBegin(0);
    CHECK(pressWithin(5) == -1);
    battleVar1->mCB_drawCommandRing = 1;
    CHECK(pcComBattleButton(B_NONE) == B_NONE);
    CHECK(pcComBattleButton(B_NONE) == B_CROSS);
    ringPress(B_CROSS);
    CHECK(pressWithin(1800 - 7) == -1);
    CHECK(pcComBattleButton(B_NONE) == B_CANCEL);
    CHECK(logHas("the plan took too long"));
    ringPress(B_CANCEL);
    battleVar2->m2DD_currentActiveBattleMenu = M_COMBO;
    CHECK(nextPress() == B_LEFT && battleVar2->m2DD_currentActiveBattleMenu == M_COMBO);
    CHECK(nextPress() == B_LEFT && battleVar2->m2DD_currentActiveBattleMenu == M_DEFEND);
    CHECK(nextPress() == B_CROSS && confirmedAt == M_DEFEND);
    CHECK(battleVar2->m2DE_actionDone && randCalls == 0);
    return 0;
}

/* The ring never moves to Defend. Even while cancelling and defending,
 * every request counts up to the one that returns control to the player. */
static int storyTimeout(void) {
    int ask, left = 0;
    reset(LEVEL_EASY);
    story(0);
    battleVar2->m2DD_currentActiveBattleMenu = M_ATTACK;
    battleVar2->m0_entityMenus[0].m1C_isCommandEnabled[C_ESCAPE] = 1;
    pcComTurnBegin(0);
    CHECK(pcComBattleButton(0xE) == 0xE); /* pause */
    battleVar2->m2E1_waitBeforeNextAttackInput = 1;
    CHECK(pressWithin(10) == -1);
    battleVar2->m2E1_waitBeforeNextAttackInput = 0;
    for (ask = 12; ask < 3600; ask++) {
        u8 b = pcComBattleButton(B_UP);
        if (b == B_LEFT) left++;
        else if (b != B_NONE) break;
    }
    CHECK(ask == 3600 && left > 12 && pcComTurnOn());
    CHECK(pcComBattleButton(B_UP) == B_UP);
    CHECK(!pcComTurnOn() && !pcComTurnHidden());
    CHECK(battleVar2->m2DD_currentActiveBattleMenu == M_ATTACK);
    CHECK(blinkCalls == 2 && blinkMasks[0] == 0 && blinkMasks[1] == characterIdToTargetBitmask(3));
    CHECK(pcComBattleButton(B_CROSS) == B_CROSS && !pcComTurnOn());
    pcComTurnBegin(0);
    CHECK(pcComTurnOn() && pcComTurnHidden());
    CHECK(pressWithin(2) == B_LEFT && randCalls == 0);
    return 0;
}
#endif

int main(void) {
#ifndef _WIN32
    if (revive() || heal() || selfOnly() || combo() || defend() || gearRepair() || gearBooster() || gearCharge() ||
        gearDeathblow() || gearInfinity() || giveUps() || listRows() || listWaits() || listTarget() || listRefused() ||
        attackTarget() || attackWay() || attackHits() || attackLost() || attackNeverTaken()) {
        return 1;
    }
    if (storyFoot() || storyGear() || storyDefend() || gauntletAuto()) {
        return 1;
    }
    if (storyTakeOver() || storyKeepTurn() || storyGiveBack() || storySilent() || storyTimeout()) {
        return 1;
    }
#endif
    printf("com: %d checks passed\n", checks);
    return 0;
}
