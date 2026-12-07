/* Perfect Works Build's battle rules in the real battle C (src/battle/b_800941A4.c with
 * port/src/game/battle/pwb_*.c): each feature on and off, against the numbers in docs/pwb/battle-statuses.md and
 * battle-attacks-gears.md (each section's test idea). The features and the fixes setting are this test's own
 * switches (pcPerfectWorks below); with every feature off the release's numbers come out. */
#include <stdio.h>
#include <string.h>
#include "main/game_state.h"
#include "battle/battle.h"
#include "pc_perfectworks.h"
#include "pc_pwbattle.h"

static int checks;
#include "test/check.h"

static unsigned long long features;
static int fixes;
int pcPerfectWorks(int feature) { return (int)(features >> feature & 1); }
int pcPerfectWorksFixes(void) { return fixes; }

static int nextRand;
s32 rand(void) { return nextRand; }

#ifndef _WIN32
GameState gameState;
BattleBss_800CCCE8 battleEntities;
BattleBss_800CCCE8* pBattleEntities = &battleEntities;
BattleBss_800C3EB0 battleBssBlock;
u8 battleCharacters[4];
/* The battle overlay's state the attack resolution reads (b_800941A4.c). */
u8 startBattleAttackAnimationVar0, startBattleAttackAnimationVar1, startBattleAttackAnimationVar2;
u8 startBattleAttackAnimationVar3, startBattleAttackAnimationVar4;
sBattleEntity* startBattleAttackAnimationVar5;
GameStateGear* startBattleAttackAnimationVar6;
u8* startBattleAttackAnimationVar7;
sBattleEntity* battleGetSlotStatusSub_currentBattleEntity;
GameStateGear* battleGetSlotStatusSub_currentBattleEntityGear;
sBattle800CDD40Sub* currentEntityBattleStats;
u8* pAttackerGearMode;
u8 battlePartyMemberCount;
u16 partySavedCommandEnabledBF[16];
s32 damageDonePerAttack[11];
static void noEffect(void) {}
void (*startBattleAttackAnimationVar8[8])(void) = {noEffect, noEffect, noEffect, noEffect,
                                                   noEffect, noEffect, noEffect, noEffect};
void (*startGearAttackAnimationVar8[8])(void) = {noEffect, noEffect, noEffect, noEffect,
                                                 noEffect, noEffect, noEffect, noEffect};
void spendBillyGearAmmo(void) {}
void setGearStatusEffectMessage(u8 type, u16 mask) { (void)type; (void)mask; }
int pcArenaRosterMixed(void) { return 0; }
int pcArenaRosterActive(void) { return 0; }
int pcArenaRosterSide(int entity) { (void)entity; return 0; }
u8 initBattleAttackStatusArray0[11];
int pcVersusMirrorSlot(int entity) { (void)entity; return 0; }
int pcCheatShielded(int entity) { (void)entity; return 0; } /* cheats (cheats.c): off */
sBattle800CDD40Sub* pcVersusMirrorRows(int entity, int gear) { (void)entity; (void)gear; return NULL; }
int pcVersusPartySlot(int slot) { return slot; }

/* The two attack-ring pages as PW's Japanese controls leave them (docs/pwb/battle-attacks-gears.md 20). */
static u16 ring4[] = {3, 214, 110, 0x2002, 0, 176, 144, 0, 1, 140, 112, 0x2000, 2, 176, 72, 0x2001,
                      0xB, 192, 112, 0x2002, 0xC, 176, 128, 0, 0xD, 160, 112, 0x2000, 0xE, 176, 96, 0x2001, 0xFFFF};
static u16 ring18[] = {6, 214, 110, 0x2002, 0x4018, 193, 68, 0x2002, 0x4019, 199, 68, 0x2002, 0x401A, 194, 69, 0x2002,
                       0, 176, 144, 0, 4, 140, 112, 0x2000, 0x4010, 144, 69, 0x2000, 0x4011, 149, 69, 0x2000,
                       0x4012, 145, 69, 0x2000, 5, 176, 72, 0x2001, 0x4014, 169, 49, 0x2001, 0x4015, 175, 49, 0x2001,
                       0x4016, 170, 49, 0x2001, 0xB, 192, 112, 0x2002, 0xC, 176, 128, 0, 0xD, 160, 112, 0x2000,
                       0xE, 176, 96, 0x2001, 0xFFFF};
u16* battleMenuGraphicConfigs2[19] = {[4] = ring4, [18] = ring18};

s16 computeBattleDamageSub2(void);
void characterPerformDefendAction(u8 idx);
void startBattleAttackAnimationVar8_0(void);
void startBattleAttackAnimationVar8_2Sub1(u8 entity, u8 type, u16 flag, u8 duration);
void setStatusEffectMessage(u8 type, u16 flag);
u16 updateBattleEntityStatus(u8 idx);
void rollEtherAttackMiss(void);
void applyPinchAndCriticalBonus(u16* damage);
void battleStartPartyFixups(void);
void initPartyBattleStats(void);
void setEtherAbilitiesTargetAll(u8 idx);
void startBattleAttackAnimationSub0(u8 idx, u8 arg1);
u8 hasPassiveModifierEndOfTurn(u8 idx, s32* out);
void postComputeGearAttackDone(void);
u16 computeGearBattleDamageSub1(void);
void startGearAttackAnimationVar8_0(void);

#define ON(f) (1ull << (f))
static sBattle800CDD40Sub row;

/* attacker 0 hits target 3 with the row, on foot */
static void setup(void) {
    memset(&battleEntities, 0, sizeof(battleEntities));
    memset(&battleBssBlock, 0, sizeof(battleBssBlock));
    memset(&row, 0, sizeof(row));
    features = 0;
    fixes = 0;
    nextRand = 99;
    startBattleAttackAnimationVar2 = 0;
    startBattleAttackAnimationVar4 = 3;
    battleGetSlotStatusSub_currentBattleEntity = &battleEntities.m0_entities[0];
    battleGetSlotStatusSub_currentBattleEntityGear = &battleEntities.m0_entities[0].mA4_gear;
    startBattleAttackAnimationVar5 = &battleEntities.m0_entities[3];
    startBattleAttackAnimationVar6 = &battleEntities.m0_entities[3].mA4_gear;
    currentEntityBattleStats = &row;
}

static int defence(void) {
    GameStateCharacter* t = &battleEntities.m0_entities[3].m0_base;

    /* Statuses 1.1-1.2: Bart (m59 40, m2D 30) with Def UP: 70 in the release, 90 with either PW rule. */
    setup();
    t->m59_defence = 40;
    t->m2D_accessoryDefence = 30;
    t->m84_statusFlags2[0] = 0x4000;
    CHECK(computeBattleDamageSub2() == 70);
    features = ON(PW_DEF_UP_FIX);
    CHECK(computeBattleDamageSub2() == 90);
    features = ON(PW_DEF_UP_FIX) | ON(PW_DEFENCE_STATUS);
    CHECK(computeBattleDamageSub2() == 90);
    /* An enemy with m59 50 under Def Down: 25; Def UP too: 50. */
    t->m59_defence = 50;
    t->m2D_accessoryDefence = 0;
    t->m84_statusFlags2[0] = 0;
    t->m7C_statusFlags[0] = 0x40;
    CHECK(computeBattleDamageSub2() == 25);
    t->m84_statusFlags2[1] = 0x4000;
    CHECK(computeBattleDamageSub2() == 50);
    features = 0;
    CHECK(computeBattleDamageSub2() == 50);
    /* Eth Def UP against an Ether attack: x1.5 in the release, nothing as PW ships it, x1.5 with the fixes; with
     * Eth Def Down too x1. */
    row.mA_attackFlags = 0x100;
    row.m1B_defenceFormula = 1;
    t->m5C_etherDefence = 40;
    t->m84_statusFlags2[2] = 0x4000;
    CHECK(computeBattleDamageSub2() == 60);
    features = ON(PW_DEFENCE_STATUS);
    CHECK(computeBattleDamageSub2() == 40);
    fixes = 1;
    CHECK(computeBattleDamageSub2() == 60);
    t->m7C_statusFlags[2] = 0x200;
    CHECK(computeBattleDamageSub2() == 40);
    /* A Gear target with Gear Wither: armour 301 -> 151. */
    setup();
    battleEntities.m0_entities[3].m15A_flags = 0x80;
    startBattleAttackAnimationVar6->m70_defence = 301;
    startBattleAttackAnimationVar6->m80_statusFlags2 = 0x2000;
    CHECK(computeBattleDamageSub2() == 301);
    features = ON(PW_DEFENCE_STATUS);
    CHECK(computeBattleDamageSub2() == 151);
    return 0;
}

/* Var8_0 with attack 100 against defence 20 at power 20. */
static s32 footDamage(void) {
    battleEntities.m0_entities[0].m0_base.m58_attack = 100;
    battleEntities.m0_entities[0].m0_base.m5E_hitPercentage = 100;
    startBattleAttackAnimationVar5->m0_base.m59_defence = 20;
    row.m11_power = 20;
    startBattleAttackAnimationVar8_0();
    return battleEntities.m5F6C_damageDonePerAttack[startBattleAttackAnimationVar4];
}

static int damage(void) {
    GameStateCharacter* a = &battleEntities.m0_entities[0].m0_base;
    GameStateCharacter* t = &battleEntities.m0_entities[3].m0_base;

    /* Attacks 5.1: 340 in the release, 335 in PW, plus the random part (99 % (damage / 10 + 2)). */
    setup();
    CHECK(footDamage() == 340 + 99 % 36);
    setup();
    features = ON(PW_DAMAGE_FORMULA);
    CHECK(footDamage() == 335 + 99 % 35);
    /* Pierce (row flag 8): defence 0 at power 20. */
    setup();
    features = ON(PW_DAMAGE_FORMULA) | ON(PW_PIERCE);
    row.mA_attackFlags = 8;
    CHECK(footDamage() == 395 + 99 % 41);
    /* A Deathblow (0x400) keeps its own power in PW (40: 400 - 25 + 40 - 60 = 355, x2); the release forces 20. */
    setup();
    features = ON(PW_DAMAGE_FORMULA) | ON(PW_PIERCE);
    row.mA_attackFlags = 0x400;
    battleEntities.m0_entities[0].m0_base.m58_attack = 100;
    battleEntities.m0_entities[0].m0_base.m5E_hitPercentage = 100;
    battleEntities.m0_entities[3].m0_base.m59_defence = 20;
    row.m11_power = 40;
    startBattleAttackAnimationVar8_0();
    CHECK(battleEntities.m5F6C_damageDonePerAttack[3] == 710 + 99 % 73);
    /* D+ 10% on foot is 0x200 in PW (bit 2 was D- 10%). */
    setup();
    features = ON(PW_DAMAGE_FORMULA) | ON(PW_ATK_DEF_MODS);
    t->m84_statusFlags2[2] = 0x0002;
    CHECK(footDamage() == 335 + 99 % 35);
    /* Wither (target m80 0x40): a quarter off the defence (20 -> 15); as PW ships it, it stays on foot. */
    setup();
    features = ON(PW_DAMAGE_FORMULA) | ON(PW_WITHER_WEAKEN);
    t->m7C_statusFlags[2] = 0x40;
    CHECK(footDamage() == 350 + 99 % 37 && (t->m7C_statusFlags[2] & 0x40));
    fixes = 1;
    CHECK(footDamage() == 350 + 99 % 37 && !(t->m7C_statusFlags[2] & 0x40));
    CHECK(footDamage() == 335 + 99 % 35);
    /* Weaken (attacker m80 0x80): attack 75: 300 - 18 + 20 - 60 = 242; ends. */
    setup();
    features = ON(PW_DAMAGE_FORMULA) | ON(PW_WITHER_WEAKEN);
    a->m7C_statusFlags[2] = 0x80;
    CHECK(footDamage() == 242 + 99 % 26 && !(a->m7C_statusFlags[2] & 0x80));
    /* Resist Down (target m88 0x400) against a Wind attack: defence x0.8 (16): 395 - 48 = 347. */
    setup();
    features = ON(PW_DAMAGE_FORMULA) | ON(PW_RESIST_WEAK);
    row.m22_elementFlags = 8;
    t->m84_statusFlags2[2] = 0x400;
    CHECK(footDamage() == 347 + 99 % 36);
    /* Bart's Weak to Wind (type 9 0x40): no effect as PW ships it; with the fixes attack x1.3 (130):
     * 520 - 32 + 20 - 60 = 448. */
    setup();
    features = ON(PW_DAMAGE_FORMULA) | ON(PW_RESIST_WEAK);
    row.m22_elementFlags = 8;
    t->m84_statusFlags2[4] = 0x40;
    CHECK(footDamage() == 335 + 99 % 35);
    fixes = 1;
    CHECK(footDamage() == 448 + 99 % 46);
    /* Elly's crit: x2 in PW, /3 in the release. */
    setup();
    startBattleAttackAnimationVar3 = 1;
    row.mA_attackFlags = 0x100;
    row.m1B_defenceFormula = 0;
    CHECK(footDamage() == (500 - 80 + 99 % 44) / 3);
    setup();
    startBattleAttackAnimationVar3 = 1;
    features = ON(PW_DAMAGE_FORMULA) | ON(PW_ELLY_ETHER);
    row.mA_attackFlags = 0x100;
    CHECK(footDamage() == (335 + 99 % 35) * 2);
    startBattleAttackAnimationVar3 = 0;
    return 0;
}

static int footDefend(void) {
    const u8 target = 1;
    static const struct {
        int roll;
        int defended;
        s32 damage;
        u8 result;
    } cases[] = {
        {94, 0, 362, 0},
        {94, 1, 181, 5},
        {95, 0, 363, 0},
        {95, 1, 363, 0},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        setup();
        startBattleAttackAnimationVar4 = target;
        startBattleAttackAnimationVar5 = &battleEntities.m0_entities[target];
        startBattleAttackAnimationVar6 = &startBattleAttackAnimationVar5->mA4_gear;
        nextRand = cases[i].roll;
        battleEntities.m5FA0_initBattleAttackStatusArray0[target] = 0xFF;
        if (cases[i].defended) {
            characterPerformDefendAction(target);
        }
        CHECK(footDamage() == cases[i].damage);
        CHECK(battleEntities.m5FA0_initBattleAttackStatusArray0[target] == cases[i].result);
    }
    setup();
    return 0;
}

static int deathblows(void) {
    GameStateCharacter* a = &battleEntities.m0_entities[0].m0_base;

    /* Attacks 5.3 through a Gear's attack value: engine 50 x multiplier 10 (500), formula 2 at power 48:
     * the release 500 * 48 / 20 = 1200, PW (24000 * 0x6667 >> 16) + 48 >> 3 = 1206. */
    setup();
    battleEntities.m0_entities[0].m15A_flags = 0x80;
    battleGetSlotStatusSub_currentBattleEntityGear->m3C_engineOutput = 50;
    battleGetSlotStatusSub_currentBattleEntityGear->m3F_attackMultiplier = 10;
    row.m1A_attackFormula = 2;
    row.m11_power = 48;
    CHECK(computeGearBattleDamageSub1() == 1200);
    features = ON(PW_DAMAGE_FORMULA);
    CHECK(computeGearBattleDamageSub1() == 1206);
    /* "Uses the Ether stat" (0x2000): the pilot's Ether in place of the weapons. */
    a->m5B_ether = 100;
    row.mA_attackFlags = 0x2000;
    CHECK(computeGearBattleDamageSub1() == (u16)(((((s64)600 * 48 * 0x6667) >> 16) + 48) >> 3));
    /* Attacks 14: a Gear's Ether amp 15 under ETH Down: 7 (the release resets it to 4). */
    setup();
    battleEntities.m0_entities[0].m15A_flags = 0x80;
    a->m5B_ether = 100;
    row.mA_attackFlags = 0x100;
    row.m1A_attackFormula = 1;
    battleGetSlotStatusSub_currentBattleEntityGear->m9E_etherAmp = 15;
    battleGetSlotStatusSub_currentBattleEntityGear->m7C_statusFlags = 0x100;
    CHECK(computeGearBattleDamageSub1() == 100);
    features = ON(PW_GEAR_ETHER_AMP);
    CHECK(computeGearBattleDamageSub1() == 175);
    return 0;
}

/* A Gear's attack (startGearAttackAnimationVar8_0) on a Gear: a sure hit (row flag 0x8000), power 20. */
static s32 gearDamage(u8 engine, u8 multiplier, u16 armour) {
    battleEntities.m0_entities[0].m15A_flags = 0x80;
    battleEntities.m0_entities[3].m15A_flags = 0x80;
    battleGetSlotStatusSub_currentBattleEntityGear->m3C_engineOutput = engine;
    battleGetSlotStatusSub_currentBattleEntityGear->m3F_attackMultiplier = multiplier;
    startBattleAttackAnimationVar6->m70_defence = armour;
    row.mA_attackFlags = 0x8000;
    row.m11_power = 20;
    startGearAttackAnimationVar8_0();
    return battleEntities.m5F6C_damageDonePerAttack[3];
}

static int gearAttacks(void) {
    /* Attacks 5.2: attack 1000 against armour 200: the release 3400, PW 4000 - 125 + 20 - 600 = 3295 (plus
     * 99 % (damage / 15 + 2)). */
    setup();
    CHECK(gearDamage(100, 10, 200) == 3400 + 99 % 228);
    features = ON(PW_DAMAGE_FORMULA);
    CHECK(gearDamage(100, 10, 200) == 3295 + 99 % 221);
    /* Attacks 4: the target Gear's D- 10% (gear.m80 0x20): armour 180 in PW; the release has no such bit. */
    startBattleAttackAnimationVar6->m80_statusFlags2 = 0x20;
    features = ON(PW_DAMAGE_FORMULA) | ON(PW_ATK_DEF_MODS);
    CHECK(gearDamage(100, 10, 200) == 3355 + 99 % 225);
    features = 0;
    CHECK(gearDamage(100, 10, 200) == 3400 + 99 % 228);
    /* Attacks 8: the damage cap: 9999 in the release, none in PW. */
    setup();
    CHECK(gearDamage(255, 40, 0) == 9999);
    features = ON(PW_DAMAGE_FORMULA) | ON(PW_NO_DAMAGE_CAP);
    CHECK(gearDamage(255, 40, 0) == 39545 + 99 % 2638);
    return 0;
}

static int statuses(void) {
    sBattleEntity* elly = &battleEntities.m0_entities[0];
    sBattleEntity* enemy = &battleEntities.m0_entities[3];

    /* Statuses 2: Def UP gets no timer in PW (slot 5 untouched), Can't use Eth Ability none as shipped. */
    setup();
    startBattleAttackAnimationVar8_2Sub1(3, 5, 0x4000, 5);
    CHECK(enemy->m15C_statusTimers[5] == 5);
    setup();
    features = ON(PW_STATUS_TIMERS);
    startBattleAttackAnimationVar8_2Sub1(3, 5, 0x4000, 5);
    startBattleAttackAnimationVar8_2Sub1(3, 2, 0x800, 3);
    CHECK(enemy->m15C_statusTimers[5] == 0 && enemy->m15C_statusTimers[3] == 0);
    fixes = 1;
    startBattleAttackAnimationVar8_2Sub1(3, 2, 0x800, 3);
    CHECK(enemy->m15C_statusTimers[3] == 3);
    /* Statuses 4: Def Down says "Def DOWN"; Can't use Eth Ability "Block ETH effects" as shipped. */
    setup();
    features = ON(PW_STATUS_MESSAGES);
    setStatusEffectMessage(0, 0x40);
    CHECK(battleEntities.m5FC7_battleTickMain_var1 == 0x28);
    setStatusEffectMessage(2, 0x800);
    CHECK(battleEntities.m5FC7_battleTickMain_var1 == 0x0D);
    features = 0;
    setStatusEffectMessage(2, 0x800);
    CHECK(battleEntities.m5FC7_battleTickMain_var1 == 0x0B);
    /* Statuses 3.3: Elly's row 8 (0x0C80, Speed UP on herself, m12 3) on enemy 3: Elly gets m84 0x8000; as
     * shipped the timer (3) lands in the enemy's slot 4, with the fixes in hers. */
    setup();
    features = ON(PW_EFFECT_SEPARATION) | ON(PW_STATUS_TIMERS);
    row.mA_attackFlags = 0x0C80;
    row.m1C_chance = 100;
    row.m1D_statusType = 5;
    row.m1E_statusMask = 0x8000;
    row.m12 = 3;
    pwbEffectDispatch();
    CHECK((elly->m0_base.m84_statusFlags2[0] & 0x8000) && !(enemy->m0_base.m84_statusFlags2[0] & 0x8000));
    CHECK(enemy->m15C_statusTimers[4] == 3 && elly->m15C_statusTimers[4] == 0);
    CHECK(battleEntities.m5FC7_battleTickMain_var1 == 0x0E && startBattleAttackAnimationVar5 == enemy);
    elly->m0_base.m84_statusFlags2[0] = 0;
    enemy->m15C_statusTimers[4] = 0;
    fixes = 1;
    pwbEffectDispatch();
    CHECK((elly->m0_base.m84_statusFlags2[0] & 0x8000) && elly->m15C_statusTimers[4] == 3 && enemy->m15C_statusTimers[4] == 0);
    /* The same inside a Combo: no row effect. */
    elly->m0_base.m84_statusFlags2[0] = 0;
    battleBssBlock.mA78_startPlayingAttackAnimationVar0 = 1;
    pwbEffectDispatch();
    CHECK(elly->m0_base.m84_statusFlags2[0] == 0);
    /* Statuses 3.1: a whip Deathblow (0x4C00) rolls the weapon's status and then its own (ACC DOWN). */
    setup();
    features = ON(PW_EFFECT_SEPARATION);
    nextRand = 0;
    elly->m0_base.m2_weaponStatusChance = 90;
    elly->m0_base.m3_weaponStatusType = 2;
    elly->m0_base.m0_weaponStatusMask = 0x2000; /* confusion */
    row.mA_attackFlags = 0x4C00;
    row.m1C_chance = 100;
    row.m1D_statusType = 0;
    row.m1E_statusMask = 0x400;
    pwbEffectDispatch();
    CHECK((enemy->m0_base.m7C_statusFlags[2] & 0x2000) && (enemy->m0_base.m7C_statusFlags[0] & 0x400));
    /* Statuses 9: the status cure's message shows only with mask 0x400 as shipped. */
    setup();
    features = ON(PW_EFFECT_SEPARATION);
    nextRand = 0;
    row.mA_attackFlags = 4;
    row.m1C_chance = 100;
    row.m1D_statusType = 0x6E;
    row.m1E_statusMask = 0xA800;
    enemy->m0_base.m84_statusFlags2[0] = 0x8000;
    pwbEffectDispatch();
    CHECK(enemy->m0_base.m84_statusFlags2[0] == 0 && battleEntities.m5FC7_battleTickMain_var1 == 0);
    fixes = 1;
    pwbEffectDispatch();
    CHECK(battleEntities.m5FC7_battleTickMain_var1 == 0x3A);
    return 0;
}

static int speedUpExpiration(void) {
    setup();
    sBattleEntity* entity = &battleEntities.m0_entities[0];
    entity->m0_base.m84_statusFlags2[0] = 0xC000; /* Speed UP and Def UP */
    entity->m0_base.m84_statusFlags2[1] = 0;
    entity->m15C_statusTimers[4] = 2;
    entity->m15C_statusTimers[5] = 4;

    CHECK(updateBattleEntityStatus(0) == 0);
    CHECK(entity->m0_base.m84_statusFlags2[0] == 0xC000);
    CHECK(entity->m15C_statusTimers[4] == 1);
    CHECK(entity->m15C_statusTimers[5] == 3);

    CHECK(updateBattleEntityStatus(0) == 0x0800);
    CHECK(entity->m0_base.m84_statusFlags2[0] == 0x4000);
    CHECK(entity->m15C_statusTimers[4] == 0);
    CHECK(entity->m15C_statusTimers[5] == 2);

    CHECK(updateBattleEntityStatus(0) == 0);
    CHECK(entity->m0_base.m84_statusFlags2[0] == 0x4000);
    CHECK(entity->m15C_statusTimers[4] == 0);
    CHECK(entity->m15C_statusTimers[5] == 1);
    return 0;
}

/* An accessory's lock word (m84[1], set by accessory type 3 at equipment
 * recompute) keeps a Speed UP an item also cast (m84[0] 0x8000) from ticking,
 * while the cast Def UP runs out on its own timer. */
static int lockedSpeedUp(void) {
    setup();
    sBattleEntity* entity = &battleEntities.m0_entities[0];
    entity->m0_base.m84_statusFlags2[0] = 0xC000; /* Speed UP and Def UP */
    entity->m0_base.m84_statusFlags2[1] = 0x8000; /* Speed UP locked */
    entity->m15C_statusTimers[4] = 1;
    entity->m15C_statusTimers[5] = 1;

    CHECK(updateBattleEntityStatus(0) == 0x0400);
    CHECK(entity->m0_base.m84_statusFlags2[0] == 0x8000);
    CHECK(entity->m15C_statusTimers[4] == 1);
    CHECK(entity->m15C_statusTimers[5] == 0);

    CHECK(updateBattleEntityStatus(0) == 0);
    CHECK(entity->m15C_statusTimers[4] == 1);
    return 0;
}

static int footStatusExpiration(void) {
    setup();
    sBattleEntity* entity = &battleEntities.m0_entities[0];
    entity->m0_base.m7C_statusFlags[2] = 0x0800;
    entity->m0_base.m7A_commandEnabledBF = 0x0060;
    entity->m15C_statusTimers[3] = 2;

    CHECK(updateBattleEntityStatus(0) == 0);
    CHECK(entity->m15C_statusTimers[3] == 1);
    CHECK(entity->m0_base.m7C_statusFlags[2] == 0x0800);
    CHECK(entity->m0_base.m7A_commandEnabledBF == 0x0060);

    CHECK(updateBattleEntityStatus(0) == 0x1000);
    CHECK(entity->m15C_statusTimers[3] == 0);
    CHECK(entity->m0_base.m7C_statusFlags[2] == 0);
    CHECK(entity->m0_base.m7A_commandEnabledBF == 0x0040);

    CHECK(updateBattleEntityStatus(0) == 0);
    CHECK(entity->m15C_statusTimers[3] == 0);
    CHECK(entity->m0_base.m7C_statusFlags[2] == 0);
    CHECK(entity->m0_base.m7A_commandEnabledBF == 0x0040);
    return 0;
}

/* Word 4 holds two item statuses as nibbles: 0xF000 on timer 0xC (returns 8)
 * and 0x0F00 on timer 0xD (returns 4). Each nibble clears only itself. */
static int nibbleStatusExpiration(void) {
    setup();
    sBattleEntity* entity = &battleEntities.m0_entities[0];
    entity->m0_base.m84_statusFlags2[4] = 0x1200;
    entity->m0_base.m84_statusFlags2[5] = 0;
    entity->m15C_statusTimers[0xC] = 1;
    entity->m15C_statusTimers[0xD] = 2;

    CHECK(updateBattleEntityStatus(0) == 8);
    CHECK(entity->m0_base.m84_statusFlags2[4] == 0x0200);
    CHECK(entity->m15C_statusTimers[0xC] == 0);
    CHECK(entity->m15C_statusTimers[0xD] == 1);

    CHECK(updateBattleEntityStatus(0) == 4);
    CHECK(entity->m0_base.m84_statusFlags2[4] == 0);
    CHECK(entity->m15C_statusTimers[0xD] == 0);

    /* Equal timers: both nibbles run out on the same tick. */
    entity->m0_base.m84_statusFlags2[4] = 0x1200;
    entity->m0_base.m84_statusFlags2[5] = 0;
    entity->m15C_statusTimers[0xC] = 1;
    entity->m15C_statusTimers[0xD] = 1;
    CHECK(updateBattleEntityStatus(0) == 0x000C);
    CHECK(entity->m0_base.m84_statusFlags2[4] == 0);
    return 0;
}

static int crits(void) {
    u16 value;

    /* Statuses 5: Elly, Ether 20, a Tier 1 spell (m14 40): crit when rand() % 100 < 60. */
    setup();
    features = ON(PW_ELLY_ETHER);
    battleEntities.m0_entities[0].m0_base.m5B_ether = 20;
    row.m14_etherHitBonus = 40;
    nextRand = 59;
    rollEtherAttackMiss();
    CHECK(startBattleAttackAnimationVar3 == 1 && battleEntities.m5FC7_battleTickMain_var1 == 0x38);
    startBattleAttackAnimationVar3 = 0;
    nextRand = 60;
    rollEtherAttackMiss();
    CHECK(startBattleAttackAnimationVar3 == 0);
    /* Attacks 10: Chu-Chu crits below 25 (the release 10), always with the Bart Jr Doll (0x200). */
    setup();
    battleEntities.m0_entities[0].m0_base.m56_battleCommandLoadout = 7;
    battleEntities.m0_entities[1].m0_base.m56_battleCommandLoadout = 7;
    battleEntities.m0_entities[2].m0_base.m56_battleCommandLoadout = 7;
    nextRand = 24;
    value = 100;
    applyPinchAndCriticalBonus(&value);
    CHECK(value == 100);
    features = ON(PW_CHUCHU_CRIT);
    applyPinchAndCriticalBonus(&value);
    CHECK(value == 150);
    nextRand = 99;
    battleEntities.m0_entities[0].m0_base.m32_accessoryFlags = 0x200;
    value = 100;
    applyPinchAndCriticalBonus(&value);
    CHECK(value == 150);
    return 0;
}

static int party(void) {
    GameStateCharacter* c = &battleEntities.m0_entities[0].m0_base;
    u8* drive = (u8*)c + 0x20;

    /* Attacks 12: before story point 187 Weltall's multiplier is 21 in PW (10 in the release). */
    setup();
    memset(&gameState, 0, sizeof(gameState));
    battleCharacters[0] = battleCharacters[1] = battleCharacters[2] = 0x7F;
    battleStartPartyFixups();
    CHECK(gameState.m978_gears[0].m74_baseAttackMultiplier == 10);
    features = ON(PW_WELTALL_ATTACK);
    battleStartPartyFixups();
    CHECK(gameState.m978_gears[0].m74_baseAttackMultiplier == 21 && gameState.m978_gears[1].m74_baseAttackMultiplier == 21);
    CHECK(gameState.m978_gears[11].m74_baseAttackMultiplier == 9);
    /* Attacks 11: the second bonus, and as PW ships it no agility cap (16 with the fixes). */
    setup();
    memset(&gameState, 0, sizeof(gameState));
    battleCharacters[0] = 0;
    battleCharacters[1] = battleCharacters[2] = 0x7F;
    c->m5A_agility = 15;
    c->m2A_agilityBonus = 3;
    drive[0] = 5;
    drive[4] = 1;
    c->m58_attack = 10;
    initPartyBattleStats();
    CHECK(c->m5A_agility == 16 && c->m58_attack == 10);
    setup();
    battleCharacters[0] = 0;
    c->m5A_agility = 15;
    c->m2A_agilityBonus = 3;
    drive[0] = 5;
    drive[4] = 1;
    c->m58_attack = 10;
    features = ON(PW_DRIVE_BONUS);
    initPartyBattleStats();
    CHECK(c->m5A_agility == 19 && c->m58_attack == 15);
    setup();
    battleCharacters[0] = 0;
    c->m5A_agility = 15;
    c->m2A_agilityBonus = 3;
    features = ON(PW_DRIVE_BONUS);
    fixes = 1;
    initPartyBattleStats();
    CHECK(c->m5A_agility == 16);
    /* Attacks 1: Billy's second Ether shot takes the element of the ammo in gun 1 (item 52: record 50). */
    setup();
    c->m56_battleCommandLoadout = 4;
    c->m6F_equipment[1] = 52;
    c->m4_weaponSlots[1].m0_weaponPower = 2;
    battleEntities.m5518_items[50].mA.ammo.mC_power = 1;
    battleEntities.m5FC2_battleGetSlotStatusSub_current28Index = 4;
    pwbBillyAmmoElement();
    CHECK(c->m4_weaponSlots[1].m0_weaponPower == 1);
    return 0;
}

static int divvy(void) {
    sBattle800CDD40Sub* bart = battleEntities.m1058_partyBattleStats[0];
    sBattle800CDD40Sub* flat = &battleEntities.m1058_partyBattleStats[0][0];
    int i;

    /* Statuses 8: Bart with Divvy Up: rows 25, 26, 28-31 target all, then 0x4000 / 0x2000 after his Ether. */
    setup();
    features = ON(PW_DIVVY_UP);
    battleEntities.m0_entities[0].m0_base.m56_battleCommandLoadout = 3;
    battleEntities.m0_entities[0].m0_base.m84_statusFlags2[2] = 0x400;
    setEtherAbilitiesTargetAll(0);
    CHECK(bart[25].m0_flags == 1 && bart[26].m0_flags == 1 && bart[27].m0_flags == 0 && bart[24].m0_flags == 0);
    for (i = 28; i <= 31; i++) CHECK(bart[i].m0_flags == 1);
    CHECK(bart[22].m0_flags == 0 && bart[32].m0_flags == 0);
    row.mA_attackFlags = 0x100;
    startBattleAttackAnimationSub0(0, 1);
    CHECK(bart[25].m0_flags == 0x4000 && bart[26].m0_flags == 0x4000 && bart[28].m0_flags == 0x2000 && bart[31].m0_flags == 0x2000);
    CHECK(!(battleEntities.m0_entities[0].m0_base.m84_statusFlags2[2] & 0x400));
    /* Anyone else: the release's rows 22, 24-32. */
    setup();
    features = ON(PW_DIVVY_UP);
    battleEntities.m0_entities[1].m0_base.m84_statusFlags2[2] = 0x400;
    setEtherAbilitiesTargetAll(1);
    CHECK(battleEntities.m1058_partyBattleStats[1][22].m0_flags == 1 && battleEntities.m1058_partyBattleStats[1][23].m0_flags == 0);
    CHECK(battleEntities.m1058_partyBattleStats[1][32].m0_flags == 1);
    /* An enemy with Resist Down that attacks: as shipped its slot's "rows" past the party's; with the fixes none. */
    setup();
    features = ON(PW_DIVVY_UP);
    battleEntities.m0_entities[5].m0_base.m84_statusFlags2[2] = 0x400;
    setEtherAbilitiesTargetAll(5);
    CHECK(flat[5 * 38 + 22].m0_flags == 1);
    setup();
    features = ON(PW_DIVVY_UP);
    fixes = 1;
    battleEntities.m0_entities[5].m0_base.m84_statusFlags2[2] = 0x400;
    setEtherAbilitiesTargetAll(5);
    CHECK(flat[5 * 38 + 22].m0_flags == 0);
    row.mA_attackFlags = 0x100;
    startBattleAttackAnimationSub0(5, 1);
    CHECK(!(battleEntities.m0_entities[5].m0_base.m84_statusFlags2[2] & 0x400));
    return 0;
}

static int gears(void) {
    sBattleEntity* e = &battleEntities.m0_entities[0];
    s32 out[3];

    /* Attacks 15: a Gear with maxFuel 4000: the release's Booster (m80) 80 a turn; PW's TurboEngine 60,
     * + HyperGenerator 0; SpellAmp alone 80 as shipped, nothing with the fixes. */
    setup();
    e->m15A_flags = 0x80;
    e->mA4_gear.m3A_maxFuel = 4000;
    e->mA4_gear.m80_statusFlags2 = 0x8000;
    CHECK(hasPassiveModifierEndOfTurn(0, out) == 1 && out[2] == 80);
    features = ON(PW_BOOSTER);
    CHECK(hasPassiveModifierEndOfTurn(0, out) == 0 && out[2] == 0);
    e->mA4_gear.m82_statusFlags3 = 0x8001;
    CHECK(hasPassiveModifierEndOfTurn(0, out) == 1 && out[2] == 60);
    e->mA4_gear.m82_statusFlags3 = 0x8005;
    CHECK(hasPassiveModifierEndOfTurn(0, out) == 1 && out[2] == 0);
    e->mA4_gear.m82_statusFlags3 = 0x0040;
    CHECK(hasPassiveModifierEndOfTurn(0, out) == 1 && out[2] == 80);
    fixes = 1;
    CHECK(hasPassiveModifierEndOfTurn(0, out) == 0 && out[2] == 0);
    /* The ATB: as shipped the Gear's Booster counts on foot and the timed Speed UP does not. */
    setup();
    features = ON(PW_BOOSTER);
    e->mA4_gear.m82_statusFlags3 = 0x8000;
    CHECK(pwbAtbHasted(0) && !pwbBoosterLook(0));
    e->mA4_gear.m82_statusFlags3 = 0;
    e->m0_base.m84_statusFlags2[0] = 0x8000;
    CHECK(!pwbAtbHasted(0) && pwbBoosterLook(0));
    fixes = 1;
    CHECK(pwbAtbHasted(0));
    /* The Booster command switches m82 and cures Slow. */
    setup();
    e->m0_base.m7C_statusFlags[0] = 0x1000;
    pwbBoosterToggle(0);
    CHECK(e->mA4_gear.m82_statusFlags3 == 0x8000 && e->m0_base.m7C_statusFlags[0] == 0 && e->m0_base.m84_statusFlags2[0] == 0);
    pwbBoosterToggle(0);
    CHECK(e->mA4_gear.m82_statusFlags3 == 0);
    /* Attacks 13: Weltall's XX Deathblow (command 11): +25 Hyper points (the release +6). */
    setup();
    pAttackerGearMode = &e->m148_gearMode;
    battleEntities.m5FC2_battleGetSlotStatusSub_current28Index = 11;
    battleEntities.m5FA0_initBattleAttackStatusArray0[3] = 1;
    postComputeGearAttackDone();
    CHECK(e->m0_base.m54_infinityCharge == 6);
    features = ON(PW_HYPER_POINTS);
    e->m0_base.m54_infinityCharge = 0;
    postComputeGearAttackDone();
    CHECK(e->m0_base.m54_infinityCharge == 25);
    return 0;
}

static int deus(void) {
    static const u8 script[] = {0x01, 0x00, 0x05, 0x07, 0x09};

    setup();
    features = ON(PW_DEUS_FIX) | ON(PW_DEFENCE_STATUS); /* a rebalanced image: the byte at 4 */
    pwbDeusFlagSet(script);
    CHECK(pwbDeusSkip() == 1 && pwbDeusSkip() == 0);
    features = ON(PW_DEUS_FIX); /* story mode's: the byte at 3 */
    pwbDeusFlagSet(script);
    pwbDeusClear();
    CHECK(pwbDeusSkip() == 0);
    return 0;
}

static int rings(void) {
    pwbRingLayouts();
    CHECK(ring4[3] == 0 && ring4[7] == 0x2002 && ring4[11] == 0x2001 && ring4[15] == 0x2000);
    CHECK(ring4[19] == 0 && ring4[23] == 0x2002 && ring4[27] == 0x2001 && ring4[31] == 0x2000 && ring4[32] == 0xFFFF);
    CHECK(ring18[0] == 6 && ring18[3] == 0x2002);
    CHECK(ring18[5] == 168 && ring18[6] == 89 && ring18[16] == 3 && ring18[17] == 213 && ring18[18] == 112);
    CHECK(ring18[23] == 0x2001 && ring18[36] == 5 && ring18[39] == 0x2000 && ring18[40] == 0x4014 && ring18[41] == 143);
    CHECK(ring18[55] == 0 && ring18[59] == 0x2002 && ring18[63] == 0x2001 && ring18[67] == 0x2000 && ring18[68] == 0xFFFF);
    return 0;
}
#endif

int main(void) {
#ifndef _WIN32
    if (defence() || footDefend() || damage() || deathblows() || gearAttacks() || statuses() || speedUpExpiration() ||
        lockedSpeedUp() || footStatusExpiration() || nibbleStatusExpiration() || crits() || party() || divvy() || gears() || deus() || rings()) {
        return 1;
    }
#endif
    printf("pwbattle: %d checks passed\n", checks);
    return 0;
}
