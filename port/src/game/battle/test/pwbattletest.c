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
static int japanesePictures;
int pcPadDiscButtonPictures(void) { return japanesePictures; }

static int nextRand, draws;
s32 rand(void) { ++draws; return nextRand; }

#ifndef _WIN32
GameState gameState;
BattleBss_800CCCE8 battleEntities;
BattleBss_800CCCE8* pBattleEntities = &battleEntities;
BattleBss_800C3EB0 battleBssBlock;
sBattleItemList battleEffectBF;
BattleBss_800D2CA4 D_800D2CA4;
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
static int practice;
int pcArenaPractice(void) { return practice; }
int pcArenaRosterSide(int entity) { (void)entity; return 0; }
u8 initBattleAttackStatusArray0[11];
static u8 mirrorSlots[6];
int pcVersusMirrorSlot(int entity) { return entity >= 3 && entity < 6 && mirrorSlots[entity]; }
static int partyRules;
int pcVersusPartyRules(int entity) { return partyRules && pcVersusMirrorSlot(entity); }
static int revivedSlot;
void pcVersusRevivePlace(int slot) {
    if (battleEntities.m0_entities[slot].m0_base.m7C_statusFlags[0] & 0x8000) revivedSlot = slot;
}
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

s16 computeBattleDamageSub1(void);
s16 computeBattleDamageSub2(void);
void characterPerformDefendAction(u8 idx);
void startBattleAttackAnimationVar8_0(void);
void startBattleAttackAnimationVar8_2(void);
s8 startBattleAttackAnimationVar8_2Sub0(u8 chance, u8 type, u16 mask);
s8 rollGearStatusEffect(u8 fromWeapon);
void startBattleAttackAnimationVar8_2Sub1(u8 entity, u8 type, u16 flag, u8 duration);
void rollStatusClearOnHit(void);
void startBattleAttackAnimationVar8_5(void);
void startBattleAttackAnimationVar8_6(void);
void applyBattleItemToEntity(u8 target, u8 item);
u8 canDisableAnotherPartyMember(void);
void setStatusEffectMessage(u8 type, u16 flag);
void postComputeAttachDone(void);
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
    memset(mirrorSlots, 0, sizeof(mirrorSlots));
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

/* The attack before defence. Use the same row in either direction. */
static int mirrorFootDamage(void) {
    for (int slot = 0; slot <= 6; slot++) {
        setup();
        int target = slot < 3 ? 3 : 0;
        sBattleEntity* actor = &battleEntities.m0_entities[slot];
        sBattleEntity* victim = &battleEntities.m0_entities[target];
        startBattleAttackAnimationVar2 = slot;
        startBattleAttackAnimationVar4 = target;
        battleGetSlotStatusSub_currentBattleEntity = actor;
        battleGetSlotStatusSub_currentBattleEntityGear = &actor->mA4_gear;
        startBattleAttackAnimationVar5 = victim;
        startBattleAttackAnimationVar6 = &victim->mA4_gear;
        mirrorSlots[3] = mirrorSlots[4] = mirrorSlots[5] = 1;

        actor->m0_base.m56_battleCommandLoadout = 10; /* adult Emeralda */
        actor->m0_base.m58_attack = 50;
        partyRules = 0;
        CHECK(computeBattleDamageSub1() == (slot < 3 ? 60 : 50));
        partyRules = 1;
        CHECK(computeBattleDamageSub1() == (slot < 6 ? 60 : 50));

        actor->m0_base.m56_battleCommandLoadout = 8; /* Maria */
        actor->mA4_gear.m9E_etherAmp = 6;
        actor->m0_base.m5B_ether = 40;
        row.m1A_attackFormula = 1;
        row.mA_attackFlags = 0x100;
        CHECK(computeBattleDamageSub1() == (slot < 6 ? 60 : 40));
        actor->m15A_flags = 0x80;
        CHECK(computeBattleDamageSub1() == 40);
        actor->m15A_flags = 0;

        actor->m0_base.m56_battleCommandLoadout = 4; /* Billy */
        victim->m0_base.m38_weaknessFlags = 0x20;
        CHECK(computeBattleDamageSub1() == (slot < 6 ? 50 : 40));
        actor->m0_base.m56_battleCommandLoadout = 1;
        row.m22_elementFlags = 0x20;
        victim->m0_base.m38_weaknessFlags = 0x60;
        CHECK(computeBattleDamageSub1() == (slot < 6 ? 62 : 40));
        row.m22_elementFlags = victim->m0_base.m38_weaknessFlags = 0x10;
        CHECK(computeBattleDamageSub1() == (slot < 6 ? 62 : 40));

        /* Chu-Chu counts Fei on foot and Bart in his Gear on her side alone.
         * An enemy in an unused party slot can have the same loadout number. */
        row.m22_elementFlags = 0;
        actor->m0_base.m56_battleCommandLoadout = 7;
        int before = draws;
        if (slot >= 3) {
            mirrorSlots[3] = mirrorSlots[4] = mirrorSlots[5] = 0;
            CHECK(computeBattleDamageSub1() == 40 && draws == before);
            if (slot == 6) continue;
            mirrorSlots[slot] = 1;
        }
        int side = slot < 3 ? 0 : 3;
        int fei = side + (slot + 1) % 3, bart = side + (slot + 2) % 3;
        victim->m0_base.m4E_MaxHP = 100; /* fallen opponent */
        battleEntities.m0_entities[fei].m0_base.m4E_MaxHP = 100;
        battleEntities.m0_entities[fei].m0_base.m4C_HP = 30;
        battleEntities.m0_entities[bart].m0_base.m56_battleCommandLoadout = 3;
        battleEntities.m0_entities[bart].m15A_flags = 0x80;
        battleEntities.m0_entities[bart].mA4_gear.m64_maxHp = 1000;
        battleEntities.m0_entities[bart].mA4_gear.m60_hp = 200;
        if (side) {
            mirrorSlots[fei] = 1;
            CHECK(computeBattleDamageSub1() == 60 && draws == before + 1);
            before++;
            mirrorSlots[bart] = 1;
            partyRules = 0;
            CHECK(computeBattleDamageSub1() == 40 && draws == before); /* old replay: no critical roll */
            partyRules = 1;
        }
        CHECK(computeBattleDamageSub1() == 100 && draws == before + 1);
        nextRand = 9;
        CHECK(computeBattleDamageSub1() == 150 && draws == before + 2);
    }
    partyRules = 0;
    return 0;
}

/* Defence accessories count the wearer's fallen party members, even when
 * the attacker and the wearer have different party sizes. */
static int mirrorAccessories(void) {
    for (int slot = 3; slot < 6; slot++) {
        setup();
        sBattleEntity* team = battleEntities.m0_entities;
        int ally = 3 + (slot + 1) % 3, other = 3 + (slot + 2) % 3;
        startBattleAttackAnimationVar4 = slot;
        startBattleAttackAnimationVar5 = &team[slot];
        startBattleAttackAnimationVar6 = &team[slot].mA4_gear;
        GameStateCharacter* wearer = &team[slot].m0_base;
        wearer->m59_defence = wearer->m5C_etherDefence = 40;
        wearer->m32_accessoryFlags = 2;
        team[1].m0_base.m7C_statusFlags[0] = 0x8000;
        partyRules = 1;
        CHECK(computeBattleDamageSub2() == 60); /* story enemy */
        mirrorSlots[slot] = mirrorSlots[ally] = 1;
        partyRules = 0;
        CHECK(computeBattleDamageSub2() == 60); /* old match */
        partyRules = 1;
        CHECK(computeBattleDamageSub2() == 40); /* fallen opponent */
        team[other].m0_base.m7C_statusFlags[0] = 0x8000;
        CHECK(computeBattleDamageSub2() == 40); /* monster or unused place */
        team[1].m0_base.m7C_statusFlags[0] = 0;
        team[ally].m0_base.m7C_statusFlags[0] = 0x8000;
        CHECK(computeBattleDamageSub2() == 60);
        mirrorSlots[other] = 1;
        CHECK(computeBattleDamageSub2() == 80);
        wearer->m32_accessoryFlags = 4;
        CHECK(computeBattleDamageSub2() == 20);
        row.mA_attackFlags = 0x100;
        row.m1B_defenceFormula = 1;
        CHECK(computeBattleDamageSub2() == 40);
        wearer->m32_accessoryFlags = 1;
        CHECK(computeBattleDamageSub2() == 80);
        partyRules = 0;
        CHECK(computeBattleDamageSub2() == 40);

        /* Reverse the hit. Player 1 still counts slots 0 to 2. */
        partyRules = 1;
        startBattleAttackAnimationVar2 = slot;
        startBattleAttackAnimationVar4 = 0;
        startBattleAttackAnimationVar5 = &team[0];
        team[0].m0_base.m5C_etherDefence = 40;
        team[0].m0_base.m32_accessoryFlags = 1;
        CHECK(computeBattleDamageSub2() == 40);
        team[2].m0_base.m7C_statusFlags[0] = 0x8000;
        CHECK(computeBattleDamageSub2() == 60);
    }
    partyRules = 0;
    return 0;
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

enum { STATUS_MESSAGE_SEED = 0x55 };

static int checkStatusRoll(u8 type, u16 mask, const GameStateCharacter* before, const GameStateCharacter* after,
                           s8 result, u8 message) {
    GameStateCharacter* t = &battleEntities.m0_entities[3].m0_base;
    int i;

    setup();
    *t = *before;
    draws = 0;
    battleEntities.m5FC7_battleTickMain_var1 = STATUS_MESSAGE_SEED;
    CHECK(startBattleAttackAnimationVar8_2Sub0(100, type, mask) == result);
    CHECK(draws == 1);
    CHECK(battleEntities.m5FC7_battleTickMain_var1 == message);
    for (i = 0; i < 4; i++) {
        CHECK(t->m7C_statusFlags[i] == after->m7C_statusFlags[i]);
    }
    for (i = 0; i < 6; i++) {
        CHECK(t->m84_statusFlags2[i] == after->m84_statusFlags2[i]);
    }
    return 0;
}

static int footStatusRolls(void) {
    const GameStateCharacter base = {
        .m7C_statusFlags = {0x10, 0x20, 0x40, 0x80},
        .m84_statusFlags2 = {0x30, 0x50, 0x2160, 0x90, 0x12B8, 0xC0},
    };
    GameStateCharacter before, after;
    int i;

    /* Speed UP clears Slow unless either of the first two words blocks it. */
    before = base;
    before.m7C_statusFlags[0] |= 0x1000;
    after = base;
    after.m84_statusFlags2[0] |= 0x8000;
    CHECK(checkStatusRoll(5, 0x8000, &before, &after, 1, 0x0E) == 0);
    for (i = 0; i < 2; i++) {
        before = base;
        before.m7C_statusFlags[0] |= 0x1000;
        before.m7C_statusFlags[i] |= 1;
        CHECK(checkStatusRoll(5, 0x8000, &before, &before, 0, STATUS_MESSAGE_SEED) == 0);
    }

    /* Opposite low bits cancel without applying the new bit or changing the message. */
    before = base;
    before.m84_statusFlags2[2] |= 0x5;
    CHECK(checkStatusRoll(7, 0x2, &before, &base, 1, STATUS_MESSAGE_SEED) == 0);
    before = base;
    before.m84_statusFlags2[2] |= 0xA;
    CHECK(checkStatusRoll(7, 0x4, &before, &base, 1, STATUS_MESSAGE_SEED) == 0);
    after = base;
    after.m84_statusFlags2[2] |= 0x2;
    CHECK(checkStatusRoll(7, 0x2, &base, &after, 1, 0x19) == 0);
    for (i = 2; i < 4; i++) {
        before = base;
        before.m7C_statusFlags[i] |= 1;
        CHECK(checkStatusRoll(7, 0x2, &before, &before, 0, STATUS_MESSAGE_SEED) == 0);
    }

    /* Type 7 clears the selected nibble in word 4 and sets its flag in word 2.
     * Type 9 replaces the nibble in word 4. Only a lock in that nibble resists. */
    before = base;
    before.m84_statusFlags2[5] |= 0x0100;
    CHECK(checkStatusRoll(7, 0x0400, &before, &before, 0, 0x39) == 0);
    CHECK(checkStatusRoll(9, 0x0400, &before, &before, 0, 0x39) == 0);
    after = before;
    after.m84_statusFlags2[2] |= 0x4000;
    after.m84_statusFlags2[4] = 0x02B8;
    CHECK(checkStatusRoll(7, 0x4000, &before, &after, 1, 0x16) == 0);
    after = before;
    after.m84_statusFlags2[4] = 0x42B8;
    CHECK(checkStatusRoll(9, 0x4000, &before, &after, 1, 0x1C) == 0);

    before = base;
    before.m84_statusFlags2[5] |= 0x2000;
    CHECK(checkStatusRoll(7, 0x4000, &before, &before, 0, 0x39) == 0);
    CHECK(checkStatusRoll(9, 0x4000, &before, &before, 0, 0x39) == 0);
    after = before;
    after.m84_statusFlags2[2] |= 0x0400;
    after.m84_statusFlags2[4] = 0x10B8;
    CHECK(checkStatusRoll(7, 0x0400, &before, &after, 1, STATUS_MESSAGE_SEED) == 0);
    after = before;
    after.m84_statusFlags2[4] = 0x14B8;
    CHECK(checkStatusRoll(9, 0x0400, &before, &after, 1, 0x1F) == 0);
    return 0;
}

static const GameStateCharacter cureSeed = {
    .m7A_commandEnabledBF = 0x60,
    .m7C_statusFlags = {0xFFFF, 0x1111, 0x2222, 0x3333},
    .m84_statusFlags2 = {0x4444, 0x5555, 0x6666, 0x7777, 0x8888, 0x9999},
};

static void setupCure(void) {
    setup();
    battleEntities.m0_entities[3].m0_base = cureSeed;
    row.m1C_chance = 40;
}

static int checkCureWords(const GameStateCharacter* expected) {
    const GameStateCharacter* t = &battleEntities.m0_entities[3].m0_base;
    int i;

    CHECK(t->m7A_commandEnabledBF == expected->m7A_commandEnabledBF);
    for (i = 0; i < 4; i++) {
        CHECK(t->m7C_statusFlags[i] == expected->m7C_statusFlags[i]);
    }
    for (i = 0; i < 6; i++) {
        CHECK(t->m84_statusFlags2[i] == expected->m84_statusFlags2[i]);
    }
    return 0;
}

static int checkOnHitCure(u8 type, int roll, const GameStateCharacter* expected, u8 message) {
    setupCure();
    row.m1D_statusType = type;
    row.m1E_statusMask = 0x4800;
    nextRand = roll;
    battleEntities.m5FC7_battleTickMain_var1 = STATUS_MESSAGE_SEED;
    rollStatusClearOnHit();
    CHECK(battleEntities.m5FC7_battleTickMain_var1 == message);
    return checkCureWords(expected);
}

static int onHitCures(void) {
    GameStateCharacter cleared = cureSeed;

    /* The on-hit mask selects a lock word as well as an active word. */
    cleared.m84_statusFlags2[1] = 0;
    cleared.m84_statusFlags2[4] = 0;
    CHECK(checkOnHitCure(0x6E, 140, &cleared, 0x3A) == 0);
    CHECK(checkOnHitCure(0x6E, 141, &cureSeed, STATUS_MESSAGE_SEED) == 0);
    CHECK(checkOnHitCure(0x6F, 140, &cureSeed, STATUS_MESSAGE_SEED) == 0);
    return 0;
}

static int etherAndItemCures(void) {
    GameStateCharacter cured = cureSeed;

    /* Both clear command bit 0x20. Only Ether keeps bit 0x4000 in word 0. */
    cured.m7C_statusFlags[0] = 0xC000;
    cured.m7C_statusFlags[2] = 0;
    cured.m7A_commandEnabledBF = 0x40;
    setupCure();
    row.m1D_statusType = 0xC0;
    nextRand = 140;
    startBattleAttackAnimationVar8_5();
    CHECK(checkCureWords(&cured) == 0);

    cured.m7C_statusFlags[0] = 0x8000;
    setupCure();
    battleEntities.m5518_items[7].mA.item.mA_flags = 0x3000;
    applyBattleItemToEntity(3, 7);
    CHECK(checkCureWords(&cured) == 0);

    setupCure();
    row.m1D_statusType = 0xC0;
    nextRand = 141;
    battleEntities.m5FA0_initBattleAttackStatusArray0[3] = 0xFF;
    startBattleAttackAnimationVar8_5();
    CHECK(battleEntities.m5FA0_initBattleAttackStatusArray0[3] == 6);
    CHECK(checkCureWords(&cureSeed) == 0);
    return 0;
}

static int reviveCures(void) {
    GameStateCharacter revived = cureSeed;

    /* Both revives clear the active words and leave locks and commands alone. */
    revived.m7C_statusFlags[0] = 0;
    revived.m7C_statusFlags[2] = 0;
    revived.m84_statusFlags2[0] = 0;
    revived.m84_statusFlags2[2] = 0;
    revived.m84_statusFlags2[4] = 0;
    setupCure();
    revivedSlot = -1;
    startBattleAttackAnimationVar8_6();
    CHECK(revivedSlot == 3); /* the KO is still visible when the place is reclaimed */
    CHECK(checkCureWords(&revived) == 0);

    setupCure();
    revivedSlot = -1;
    battleEntities.m5518_items[7].mA.item.mA_flags = 0x100;
    applyBattleItemToEntity(3, 7);
    CHECK(revivedSlot == 3);
    CHECK(checkCureWords(&revived) == 0);
    return 0;
}

/* Gear and item effects write statuses directly, outside the foot status roll. */
static int practiceEffects(void) {
    for (int on = 1; on >= 0; on--) {
        practice = on;
        setup();
        startBattleAttackAnimationVar5->m15A_flags = 0x80;
        row.m1C_chance = 100;
        row.m1E_statusMask = 0x8000;
        CHECK(rollGearStatusEffect(0) == !on);
        CHECK(startBattleAttackAnimationVar6->m7C_statusFlags == (on ? 0 : 0x8000));

        setup();
        sBattleItemData* item = &battleEntities.m5518_items[7];
        GameStateCharacter* target = &startBattleAttackAnimationVar5->m0_base;
        item->mA.item.mA_flags = 1;
        item->m8_power = 11;
        item->mA.item.mC_status = 0x4000;
        applyBattleItemToEntity(3, 7);
        CHECK(target->m7C_statusFlags[0] == (on ? 0 : 0x4000));
        target->m4C_HP = 80;
        target->m4E_MaxHP = 100;
        item->mA.item.mA_flags = 0x100;
        item->m8_power = 5;
        applyBattleItemToEntity(3, 7);
        CHECK(target->m4C_HP == (on ? 80 : 50));
        battlePartyMemberCount = 2;
        item->mA.item.mA_flags = 0x80;
        item->mA.item.mC_status = 0x8002;
        applyBattleItemToEntity(0, 7);
        CHECK(battleEntities.m0_entities[0].m0_base.m7C_statusFlags[0] == (on ? 0 : 0x8002));
    }
    return 0;
}

/* Slot 1's saved commands differ from both neighbours and every current mask. */
static GameStateCharacter* setupPartyTarget(u8 count, u8 attacker) {
    sBattleEntity* entities = battleEntities.m0_entities;

    setup();
    battlePartyMemberCount = count;
    partySavedCommandEnabledBF[0] = 0xAAAA;
    partySavedCommandEnabledBF[1] = 0xBBBB;
    partySavedCommandEnabledBF[2] = 0xCCCC;
    entities[0].m0_base.m7A_commandEnabledBF = 0x1111;
    entities[1].m0_base.m7A_commandEnabledBF = 0x2222;
    entities[2].m0_base.m7A_commandEnabledBF = 0x3333;
    startBattleAttackAnimationVar2 = attacker;
    battleGetSlotStatusSub_currentBattleEntity = &entities[attacker];
    battleGetSlotStatusSub_currentBattleEntityGear = &entities[attacker].mA4_gear;
    startBattleAttackAnimationVar4 = 1;
    startBattleAttackAnimationVar5 = &entities[1];
    startBattleAttackAnimationVar6 = &entities[1].mA4_gear;
    return &entities[1].m0_base;
}

static int checkPartyDisable(u8 count, u16 slot0Status, u16 slot2Status, u16 immunity, u8 allowed) {
    GameStateCharacter* t = setupPartyTarget(count, 3);
    GameStateCharacter* first = &battleEntities.m0_entities[0].m0_base;
    GameStateCharacter* last = &battleEntities.m0_entities[2].m0_base;
    GameStateCharacter before0, before2;

    first->m7C_statusFlags[0] = slot0Status;
    last->m7C_statusFlags[0] = slot2Status;
    first->m7C_statusFlags[2] = 0x1000;
    last->m7C_statusFlags[2] = 0x2000;
    before0 = *first;
    before2 = *last;
    t->m7C_statusFlags[0] = 0x40;
    t->m7C_statusFlags[1] = immunity;
    battleEntities.m5FC7_battleTickMain_var1 = STATUS_MESSAGE_SEED;

    CHECK(canDisableAnotherPartyMember() == allowed);
    CHECK(startBattleAttackAnimationVar8_2Sub0(100, 0, 2) == 1);
    CHECK(battleEntities.m5FC7_battleTickMain_var1 == (allowed ? 0x31 : 0x32));
    CHECK(t->m7A_commandEnabledBF == (allowed ? 0xFFEF : 0x2222));
    CHECK(t->m7C_statusFlags[0] == (allowed ? 0x42 : 0x40));
    CHECK(t->m7C_statusFlags[1] == immunity);
    CHECK(first->m7A_commandEnabledBF == 0x1111);
    CHECK(memcmp(first->m7C_statusFlags, before0.m7C_statusFlags, sizeof(before0.m7C_statusFlags)) == 0);
    CHECK(memcmp(first->m84_statusFlags2, before0.m84_statusFlags2, sizeof(before0.m84_statusFlags2)) == 0);
    CHECK(last->m7A_commandEnabledBF == 0x3333);
    CHECK(memcmp(last->m7C_statusFlags, before2.m7C_statusFlags, sizeof(before2.m7C_statusFlags)) == 0);
    CHECK(memcmp(last->m84_statusFlags2, before2.m84_statusFlags2, sizeof(before2.m84_statusFlags2)) == 0);
    return 0;
}

static GameStateCharacter* hitDisabledMember(u8 attacker, u8 result, int roll) {
    GameStateCharacter* t = setupPartyTarget(3, attacker);

    t->m7A_commandEnabledBF = 0xFFEF;
    t->m7C_statusFlags[0] = 0x42;
    t->m7C_statusFlags[2] = 0x3008;
    t->m4C_HP = 100;
    battleEntities.m5F6C_damageDonePerAttack[1] = 10;
    battleEntities.m5FA0_initBattleAttackStatusArray0[1] = result;
    nextRand = roll;
    postComputeAttachDone();
    return t;
}

static int partyDisableLimits(void) {
    GameStateCharacter* t;

    /* Mask 2 leaves the roll's own success or refusal message in place. */
    setup();
    battleEntities.m5FC7_battleTickMain_var1 = STATUS_MESSAGE_SEED;
    setStatusEffectMessage(0, 2);
    CHECK(battleEntities.m5FC7_battleTickMain_var1 == STATUS_MESSAGE_SEED);

    CHECK(checkPartyDisable(1, 0, 0, 0, 0) == 0);
    CHECK(checkPartyDisable(2, 0, 0, 0, 1) == 0);
    CHECK(checkPartyDisable(2, 0, 0, 2, 1) == 0); /* bypasses immunity */
    CHECK(checkPartyDisable(2, 2, 0, 0, 0) == 0);

    /* Either state counts toward the same limit. */
    CHECK(checkPartyDisable(3, 0x8000, 0, 0, 1) == 0);
    CHECK(checkPartyDisable(3, 0, 2, 0, 1) == 0);
    CHECK(checkPartyDisable(3, 0x8000, 2, 0, 0) == 0);
    CHECK(checkPartyDisable(3, 2, 0x4000, 0, 0) == 0);
    CHECK(checkPartyDisable(3, 0x8000, 0x4000, 0, 0) == 0);
    CHECK(checkPartyDisable(3, 2, 2, 0, 0) == 0);

    /* A teammate restores commands on either side of the word 2 cutoff. */
    t = hitDisabledMember(2, 0, 69);
    CHECK(t->m7C_statusFlags[0] == 0x40);
    CHECK(t->m7A_commandEnabledBF == 0xBBBB);
    CHECK(t->m7C_statusFlags[2] == 0x0008);
    t = hitDisabledMember(2, 0, 70);
    CHECK(t->m7C_statusFlags[0] == 0x40);
    CHECK(t->m7A_commandEnabledBF == 0xBBBB);
    CHECK(t->m7C_statusFlags[2] == 0x2008);

    /* Self and enemy hits still remove word 2 statuses. */
    t = hitDisabledMember(1, 0, 69);
    CHECK(t->m7C_statusFlags[0] == 0x42);
    CHECK(t->m7A_commandEnabledBF == 0xFFEF);
    CHECK(t->m7C_statusFlags[2] == 0x0008);
    t = hitDisabledMember(3, 0, 70);
    CHECK(t->m7C_statusFlags[0] == 0x42);
    CHECK(t->m7A_commandEnabledBF == 0xFFEF);
    CHECK(t->m7C_statusFlags[2] == 0x2008);

    /* A non-hit skips both removals even with the same teammate and roll. */
    t = hitDisabledMember(2, 1, 69);
    CHECK(t->m7C_statusFlags[0] == 0x42);
    CHECK(t->m7A_commandEnabledBF == 0xFFEF);
    CHECK(t->m7C_statusFlags[2] == 0x3008);

    battlePartyMemberCount = 0;
    memset(partySavedCommandEnabledBF, 0, sizeof(partySavedCommandEnabledBF));
    return 0;
}

/* A sure hit with zero attack takes no random draws before the status roll. */
static sBattle800CDD40Sub* setupStatusAttack(u16 flags, int roll) {
    const u8 index = 7;
    GameStateCharacter* a = &battleEntities.m0_entities[0].m0_base;
    sBattleEntity* enemy = &battleEntities.m0_entities[3];
    sBattle800CDD40Sub* attack = &battleEntities.m1058_partyBattleStats[0][index];

    setup();
    nextRand = roll;
    draws = 0;
    battleEntities.m5FC1_performAttackSub3_attacker = 0;
    battleEntities.m5FC2_battleGetSlotStatusSub_current28Index = index;
    battleEntities.m5FAC_entitiesHitInCurrentAttackBF = 1 << 3;
    a->m2_weaponStatusChance = 0;
    a->m3_weaponStatusType = 2;
    a->m0_weaponStatusMask = 0x800;
    attack->mA_attackFlags = 0x8000 | flags;
    attack->m16_effectType = 0;
    attack->m11_power = 9;
    attack->m1C_chance = 100;
    attack->m1D_statusType = 0;
    attack->m1E_statusMask = 0x1000;
    enemy->m15C_statusTimers[1] = 7;
    enemy->m15C_statusTimers[3] = 11;
    return attack;
}

static u8 dispatchStatusAttack(void) {
    void (*saved)(void) = startBattleAttackAnimationVar8[0];
    startBattleAttackAnimationVar8[0] = startBattleAttackAnimationVar8_0;
    startBattleAttackAnimation();
    startBattleAttackAnimationVar8[0] = saved;
    return battleEntities.m5FA0_initBattleAttackStatusArray0[3];
}

static int stockStatusDispatch(void) {
    sBattleEntity* enemy = &battleEntities.m0_entities[3];
    GameStateCharacter* t = &enemy->m0_base;
    sBattle800CDD40Sub* attack;

    /* The weapon wins at roll 0 but starts the row's timer, leaving its own stale. */
    setupStatusAttack(0x800 | 0x4000 | 4, 0);
    CHECK(dispatchStatusAttack() == 0 && draws == 1);
    CHECK(t->m7C_statusFlags[2] == 0x800 && t->m7A_commandEnabledBF == 0x20);
    CHECK(t->m7C_statusFlags[0] == 0);
    CHECK(enemy->m15C_statusTimers[1] == 5 && enemy->m15C_statusTimers[3] == 11);

    /* At roll 1 the weapon fails. The guaranteed row never gets a turn. */
    setupStatusAttack(0x800 | 0x4000 | 4, 1);
    CHECK(dispatchStatusAttack() == 0 && draws == 1);
    CHECK(t->m7C_statusFlags[2] == 0 && t->m7A_commandEnabledBF == 0);
    CHECK(t->m7C_statusFlags[0] == 0);
    CHECK(enemy->m15C_statusTimers[1] == 7 && enemy->m15C_statusTimers[3] == 11);

    /* The row precedes the cure, even with the cure's type 0x6E and mask. */
    setupStatusAttack(0x4000 | 4, 1);
    CHECK(dispatchStatusAttack() == 0 && draws == 1);
    CHECK(t->m7C_statusFlags[0] == 0x1000 && t->m7C_statusFlags[2] == 0);
    CHECK(enemy->m15C_statusTimers[1] == 5 && enemy->m15C_statusTimers[3] == 11);
    attack = setupStatusAttack(0x4000 | 4, 0);
    attack->m1D_statusType = 0x6E;
    attack->m1E_statusMask = 0x8000;
    t->m84_statusFlags2[0] = 0x8000;
    CHECK(dispatchStatusAttack() == 0 && draws == 1);
    CHECK(t->m84_statusFlags2[0] == 0x8000);
    attack->mA_attackFlags &= ~0x4000;
    draws = 0;
    CHECK(dispatchStatusAttack() == 0 && draws == 1);
    CHECK(t->m84_statusFlags2[0] == 0);

    /* A failed on-hit row still starts its timer and keeps the hit result. */
    attack = setupStatusAttack(0x4000, 1);
    attack->m1C_chance = 0;
    CHECK(dispatchStatusAttack() == 0 && draws == 1);
    CHECK(t->m7C_statusFlags[0] == 0 && t->m7C_statusFlags[2] == 0);
    CHECK(enemy->m15C_statusTimers[1] == 5 && enemy->m15C_statusTimers[3] == 11);

    /* As a direct effect the same failure uses power for duration and reports 6. */
    attack = setupStatusAttack(0, 1);
    attack->m1C_chance = 0;
    currentEntityBattleStats = attack;
    startBattleAttackAnimationVar8_2();
    CHECK(battleEntities.m5FA0_initBattleAttackStatusArray0[3] == 6 && draws == 1);
    CHECK(t->m7C_statusFlags[0] == 0 && t->m7C_statusFlags[2] == 0);
    CHECK(enemy->m15C_statusTimers[1] == 9 && enemy->m15C_statusTimers[3] == 11);

    /* A Gear refuses both statuses before the roll. Only the row sets a timer. */
    setupStatusAttack(0x800, 0);
    enemy->m15A_flags = 0x80;
    CHECK(dispatchStatusAttack() == 0 && draws == 0);
    CHECK(t->m7C_statusFlags[0] == 0 && t->m7C_statusFlags[2] == 0 && t->m7A_commandEnabledBF == 0);
    CHECK(enemy->mA4_gear.m7C_statusFlags == 0 && enemy->mA4_gear.m80_statusFlags2 == 0);
    CHECK(enemy->m15C_statusTimers[1] == 7 && enemy->m15C_statusTimers[3] == 11);
    setupStatusAttack(0x4000, 0);
    enemy->m15A_flags = 0x80;
    CHECK(dispatchStatusAttack() == 0 && draws == 0);
    CHECK(t->m7C_statusFlags[0] == 0 && t->m7C_statusFlags[2] == 0 && t->m7A_commandEnabledBF == 0);
    CHECK(enemy->mA4_gear.m7C_statusFlags == 0 && enemy->mA4_gear.m80_statusFlags2 == 0);
    CHECK(enemy->m15C_statusTimers[1] == 5 && enemy->m15C_statusTimers[3] == 11);

    /* postComputeAttachDone changes the hit to result 2 before dispatch. */
    setupStatusAttack(0x800 | 0x4000 | 4, 0);
    t->m36_monsterFlags2 = 0x8000;
    CHECK(dispatchStatusAttack() == 2 && draws == 0);
    CHECK(t->m7C_statusFlags[0] == 0 && t->m7C_statusFlags[2] == 0 && t->m7A_commandEnabledBF == 0);
    CHECK(enemy->m15C_statusTimers[1] == 7 && enemy->m15C_statusTimers[3] == 11);
    return 0;
}

static int stockStatusTimers(void) {
    sBattleEntity* attacker = &battleEntities.m0_entities[0];
    sBattleEntity* modifier = &battleEntities.m0_entities[3];
    sBattleEntity* recipient = &battleEntities.m0_entities[4];
    const size_t timerCount = sizeof(recipient->m15C_statusTimers);
    size_t i;

    setup();
    memset(attacker->m15C_statusTimers, 0xAA, timerCount);
    memset(modifier->m15C_statusTimers, 0xBB, timerCount);
    memset(recipient->m15C_statusTimers, 0xCC, timerCount);

    /* Each doubling stores a byte. The second wraps 260 to 4 before halving. */
    attacker->m0_base.m84_statusFlags2[3] = 0x2000;
    modifier->m0_base.m84_statusFlags2[2] = 1;
    modifier->m0_base.m84_statusFlags2[3] = 2;
    startBattleAttackAnimationVar8_2Sub1(4, 7, 0x4000, 65);
    CHECK(recipient->m15C_statusTimers[10] == 2);
    recipient->m0_base.m32_accessoryFlags = 0x40;
    startBattleAttackAnimationVar8_2Sub1(4, 7, 0x4000, 65);
    CHECK(recipient->m15C_statusTimers[10] == 4);

    /* Types 0 and 2 take only the attacker's doubling. */
    startBattleAttackAnimationVar8_2Sub1(4, 0, 0x2000, 65);
    startBattleAttackAnimationVar8_2Sub1(4, 2, 0x1000, 67);
    CHECK(recipient->m15C_statusTimers[0] == 130);
    CHECK(recipient->m15C_statusTimers[2] == 134);

    /* Halving 5 loses the odd tick before the accessory doubles it. */
    attacker->m0_base.m84_statusFlags2[3] = 0;
    modifier->m0_base.m84_statusFlags2[2] = 0;
    startBattleAttackAnimationVar8_2Sub1(4, 5, 0x8000, 5);
    CHECK(recipient->m15C_statusTimers[4] == 4);

    /* Each flag is inert on the other two records. */
    memset(recipient->m15C_statusTimers, 0xCC, timerCount);
    recipient->m0_base.m32_accessoryFlags = 0;
    modifier->m0_base.m84_statusFlags2[3] = 0x2000;
    recipient->m0_base.m84_statusFlags2[3] = 0x2000;
    startBattleAttackAnimationVar8_2Sub1(4, 7, 0x4000, 7);
    CHECK(recipient->m15C_statusTimers[10] == 7);
    attacker->m0_base.m84_statusFlags2[2] = 1;
    recipient->m0_base.m84_statusFlags2[2] = 1;
    startBattleAttackAnimationVar8_2Sub1(4, 7, 0x4000, 9);
    CHECK(recipient->m15C_statusTimers[10] == 9);
    /* At 129 a stray doubling and halving cannot cancel. */
    attacker->m0_base.m84_statusFlags2[3] = 2;
    recipient->m0_base.m84_statusFlags2[3] |= 2;
    startBattleAttackAnimationVar8_2Sub1(4, 7, 0x4000, 129);
    CHECK(recipient->m15C_statusTimers[10] == 129);
    attacker->m0_base.m32_accessoryFlags = 0x40;
    modifier->m0_base.m32_accessoryFlags = 0x40;
    startBattleAttackAnimationVar8_2Sub1(4, 7, 0x4000, 11);
    CHECK(recipient->m15C_statusTimers[10] == 11);
    for (i = 0; i < timerCount; i++) {
        CHECK(attacker->m15C_statusTimers[i] == 0xAA);
        CHECK(modifier->m15C_statusTimers[i] == 0xBB);
        CHECK(recipient->m15C_statusTimers[i] == (i == 10 ? 11 : 0xCC));
    }

    /* Type 9 requires a single bit in either nibble. */
    setup();
    memset(recipient->m15C_statusTimers, 0xCC, timerCount);
    startBattleAttackAnimationVar8_2Sub1(4, 9, 0x8000, 5);
    CHECK(recipient->m15C_statusTimers[12] == 5 && recipient->m15C_statusTimers[13] == 0xCC);
    startBattleAttackAnimationVar8_2Sub1(4, 9, 0x400, 7);
    CHECK(recipient->m15C_statusTimers[12] == 5 && recipient->m15C_statusTimers[13] == 7);
    memset(recipient->m15C_statusTimers, 0xCC, timerCount);
    startBattleAttackAnimationVar8_2Sub1(4, 9, 0x8400, 9);
    for (i = 0; i < timerCount; i++) {
        CHECK(recipient->m15C_statusTimers[i] == 0xCC);
    }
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

static int mirrorGearAgility(void) {
    sBattleEntity* e = battleEntities.m0_entities;
    sBattleEntity expected[3];
    int failures = 0;
    int i;

    /* Identical Gears on both sides. Only parts for active terrain count, and the cap comes last. */
    setup();
    battleEntities.m6028_terrainAgility[0] = 2;
    battleEntities.m6028_terrainAgility[2] = 1;
    battleEntities.m6028_terrainAgility[3] = 3;
    e[0].mA4_gear.m98_agility = 14;
    e[1].mA4_gear.m98_agility = 15;
    e[1].mA4_gear.m50_terrainAgility[0] = 1;
    e[1].mA4_gear.m50_terrainAgility[1] = 7;
    e[1].mA4_gear.m50_terrainAgility[3] = 2;
    e[2].mA4_gear.m98_agility = 19;
    for (i = 0; i < 3; i++) {
        battleCharacters[i] = i;
        e[i].m0_base.m7A_commandEnabledBF = 0x100 + i;
        e[3 + i] = e[i];
        mirrorSlots[3 + i] = 1;
        partySavedCommandEnabledBF[3 + i] = 0x200 + i;
    }
    battleStartPartyFixups();
    EXPECT(e[0].mA4_gear.m98_agility == 8);
    EXPECT(e[1].mA4_gear.m98_agility == 12);
    EXPECT(e[2].mA4_gear.m98_agility == 13);
    for (i = 0; i < 3; i++) {
        EXPECTF(e[3 + i].mA4_gear.m98_agility == e[i].mA4_gear.m98_agility, "slot %d got %d, expected %d",
                3 + i, e[3 + i].mA4_gear.m98_agility, e[i].mA4_gear.m98_agility);
        EXPECT(partySavedCommandEnabledBF[i] == 0x100 + i);
        EXPECT(partySavedCommandEnabledBF[3 + i] == 0x200 + i);
    }
    EXPECT(battleGetSlotStatusSub_currentBattleEntity == &e[2]);
    EXPECT(battleGetSlotStatusSub_currentBattleEntityGear == &e[2].mA4_gear);

    /* Even without terrain, cap above 16 and leave the rest alone. */
    setup();
    mirrorSlots[3] = mirrorSlots[4] = mirrorSlots[5] = 1;
    e[3].mA4_gear.m98_agility = 20;
    e[4].mA4_gear.m98_agility = 12;
    e[5].mA4_gear.m98_agility = 16;
    battleStartPartyFixups();
    EXPECT(e[3].mA4_gear.m98_agility == 16);
    EXPECT(e[4].mA4_gear.m98_agility == 12);
    EXPECT(e[5].mA4_gear.m98_agility == 16);

    /* A normal battle, then a second party with just slot 4 and no counterpart in slot 1. */
    for (int mirror = 0; mirror <= 1; mirror++) {
        setup();
        battleCharacters[1] = battleCharacters[2] = 0x7F;
        mirrorSlots[4] = mirror;
        battleEntities.m6028_terrainAgility[1] = 4;
        for (i = 3; i < 6; i++) e[i].mA4_gear.m98_agility = 15 + i;
        memcpy(expected, &e[3], sizeof(expected));
        if (mirror) expected[1].mA4_gear.m98_agility = 15; /* 19 - 4 */
        battleStartPartyFixups();
        EXPECTF(memcmp(&e[3], expected, sizeof(expected)) == 0, "slot 4 mirror flag %d", mirror);
        EXPECT(battleGetSlotStatusSub_currentBattleEntity == &e[0]);
        EXPECT(battleGetSlotStatusSub_currentBattleEntityGear == &e[0].mA4_gear);
    }
    return failures != 0;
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

/* The battle's sprite table: 97 sprites of two pieces, a button of one. A piece's halfwords name its sprite; 4 and 5
 * are its place on the screen. */
enum { SPRITES = 97, PIECE = 0x1C, SPRITE = 4 + 2 * PIECE, FIRST_SPRITE = 200, CIRCLE_U = 208 };
static u32 spriteTable[(FIRST_SPRITE + SPRITES * SPRITE) / 4];

static s16* tablePiece(int sprite, int piece) {
    return (s16*)((u8*)spriteTable + ((u16*)spriteTable)[2 + sprite] + 4 + PIECE * piece);
}

static int buttonPieces(int sprite) {
    return (sprite >= 7 && sprite <= 0xE) || sprite >= 93 ? 1 : 2;
}

static void makeSprites(int confirmU) {
    memset(spriteTable, 0, sizeof(spriteTable));
    spriteTable[0] = SPRITES;
    for (int k = 0; k < SPRITES; k++) {
        ((u16*)spriteTable)[2 + k] = (u16)(FIRST_SPRITE + SPRITE * k);
        spriteTable[(FIRST_SPRITE + SPRITE * k) / 4] = (u32)buttonPieces(k);
        for (int i = 0; i < 2; i++) {
            s16* piece = tablePiece(k, i);
            for (int h = 0; h < PIECE / 2; h++) piece[h] = (s16)(100 * k + 20 * i + h);
            piece[4] = (s16)(k - 40 + 8 * i);
            piece[5] = (s16)(k - 50 - 3 * i);
        }
    }
    tablePiece(93, 0)[0] = (s16)confirmU;
}

/* A mod's table for its Japanese buttons: the attack page's words, the Combo menu's and the pressed buttons change
 * places again, 0 to 6 stand where the release has them, and the next presses show the release's plain buttons. */
static int buttonPictures(void) {
    static const s16 places[7][2] = {{-32, -57}, {-21, -45}, {-30, -25}, {-45, -44}, {-20, -45}, {-32, -25}, {-70, -23}};
    static u32 before[sizeof(spriteTable) / sizeof(spriteTable[0])];
    static const int pairs[][2] = {{0, 3}, {1, 2}, {50, 51}, {93, 96}, {94, 95}};

    makeSprites(CIRCLE_U);
    memcpy(before, spriteTable, sizeof(before));
    japanesePictures = 0;
    pwbBattleSprites((u8*)spriteTable);
    CHECK(!memcmp(before, spriteTable, sizeof(before))); /* another disc */
    japanesePictures = 1;
    pwbBattleSprites(NULL);
    spriteTable[0] = 96;
    pwbBattleSprites((u8*)spriteTable);
    CHECK(!memcmp(before + 1, spriteTable + 1, sizeof(before) - 4)); /* too short a table */
    spriteTable[0] = SPRITES;
    pwbBattleSprites((u8*)spriteTable);
    for (int k = 0; k < SPRITES; k++) {
        int from = k, plain = k == 7 ? 0xC : k == 8 ? 0xE : k == 9 ? 0xD : k;
        for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
            if (pairs[i][0] == k || pairs[i][1] == k) from = pairs[i][0] + pairs[i][1] - k;
        }
        CHECK(spriteTable[((u16*)spriteTable)[2 + k] / 4] == (u32)buttonPieces(k));
        for (int i = 0; i < buttonPieces(k); i++) {
            const s16* piece = tablePiece(k, i);
            for (int h = 0; h < PIECE / 2; h++) {
                int want = 100 * (plain != k ? plain : from) + 20 * i + h;
                if (h == 4) want = k < 7 ? places[k][0] + 8 * i : from - 40 + 8 * i;
                if (h == 5) want = k < 7 ? places[k][1] + 3 - 3 * i : from - 50 - 3 * i;
                if (h == 0 && from == 93) want = CIRCLE_U;
                CHECK(piece[h] == want);
            }
        }
    }
    memcpy(before, spriteTable, sizeof(before));
    pwbBattleSprites((u8*)spriteTable);
    CHECK(!memcmp(before, spriteTable, sizeof(before))); /* the release's buttons already */
    japanesePictures = 0;
    return 0;
}
#endif

int main(void) {
#ifndef _WIN32
    if (defence() || footDefend() || damage() || deathblows() || gearAttacks() || statuses() || footStatusRolls() ||
        onHitCures() || etherAndItemCures() || reviveCures() || practiceEffects() ||
        partyDisableLimits() || stockStatusDispatch() || stockStatusTimers() || speedUpExpiration() || lockedSpeedUp() ||
        footStatusExpiration() || nibbleStatusExpiration() || crits() || party() || divvy() || gears() ||
        deus() || rings() || mirrorGearAgility() || mirrorFootDamage() || mirrorAccessories() || buttonPictures()) {
        return 1;
    }
#endif
    printf("pwbattle: %d checks passed\n", checks);
    return 0;
}
