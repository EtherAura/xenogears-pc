/*
 * Cheats in battle (F1 > Battles > Cheats, each off by default; the settings
 * are port/src/system/gameplay.c's; xg-htn.35.170).
 *
 *   Invincible party: a party member's HP, on foot or in a Gear, never drops.
 *     Each damage queue entry's HP damage to entities 0-2 is zeroed just before
 *     applyChangeToHpOrMp (src/battle/b_80085350.c) applies it, so the number
 *     still shows and nothing is taken; a status that knocks a member out
 *     does not take (startBattleAttackAnimationVar8_2Sub0, b_800941A4.c).
 *   Infinite EP, infinite Gear fuel: the party's EP and fuel fill as the
 *     battle loads (battleMain, b_80070E2C.c); Ethers and foot abilities
 *     (b_8008AC88.c, b_80080AE4.c), Gear attacks and Gear abilities
 *     (b_80080AE4.c, b_8008B478.c) pay nothing, and an enemy's EP or fuel
 *     drain takes nothing. The full EP and tanks go back with the party as
 *     the battle ends, as any battle's do.
 *   Items not used up: a battle item keeps its count (executeItem,
 *     b_8008B478.c); the field menu's is src/menu/m_801D9F98.c's.
 *   One-hit kills: a party member's hit that does damage first brings the
 *     enemy's HP (on foot or in a Gear) down to that damage, so the game's
 *     own code knocks it out as from a lethal hit, rewards and all. In random
 *     battles, or in every battle (gameplay.c pcGameplayCheat). The attacker
 *     is the one performAttackSub3 or performItemOnTargets noted before the
 *     damage was worked out; the queue entry may still name who used it
 *     before. The end-of-turn loss (type 8) has no attacker: left alone.
 *
 * Invincibility and one-hit kills leave a battle whose loss its battle event
 * turns into the story's own outcome as written (needBattleEventOverlay with
 * battleEventMenuEnabled: retry.c's and gauntlet.c's test), so a fight the
 * story means the party to lose still goes that way. Ordinary cheats are off
 * in versus matches and party-vs-party arenas.
 *
 * Practice uses these hooks independently of settings and story events.
 * Both sides keep their HP and resist knock-outs, the party keeps its EP,
 * fuel and items, and enemies do not answer (practice.c). End-of-turn
 * losses use the same queue (types 8..10). Billy's shots and reload items
 * are kept at the point of use. One-hit kills never apply.
 */
#include "common.h"
#include "main/battle.h"
#include "battle/battle.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "practice.h"

extern u8 needBattleEventOverlay;
extern u8 battleEventMenuEnabled;

/* Damage kinds by the queue's damage type (applyChangeToHpOrMp's cases). */
enum { KIND_NONE, KIND_HP, KIND_EP, KIND_FUEL };

static s32 kindOf(u8 type) {
    switch (type) {
    case 0:
    case 5:
    case 7:
    case 8:
        return KIND_HP;
    case 1:
    case 9:
        return KIND_EP;
    case 10:
        return KIND_FUEL;
    }
    return KIND_NONE;
}

/* Both sides of a versus match or a party-vs-party arena are players. */
static s32 cheatsHere(void) {
    return pcVersusSession() == PC_VERSUS_IDLE && !pcArenaRosterActive();
}

/* The battle event makes a lost battle the story's outcome. */
static s32 storyLoss(void) {
    return needBattleEventOverlay && battleEventMenuEnabled;
}

void pcCheatBattleLoaded(void) {
    s32 practice = pcPracticeSilenceEnemies();
    s32 ep = practice || pcGameplayCheat(PC_CHEAT_INFINITE_EP);
    s32 fuel = practice || pcGameplayCheat(PC_CHEAT_INFINITE_FUEL);
    s32 i;

    if (!practice && ((!ep && !fuel) || !cheatsHere())) {
        return;
    }
    for (i = 0; i < (practice ? 11 : 3); i++) {
        sBattleEntity* e = &battleEntities.m0_entities[i];
        if (!isBattleSlotFilled.m0_isBattleSlotFilled[i]) {
            continue;
        }
        if (practice) {
            /* checkWinConditions turns a loaded knock-out into zero HP immediately. */
            e->m0_base.m7C_statusFlags[0] &= ~0xC000;
            e->mA4_gear.m7C_statusFlags &= ~0xC000;
            if (i >= 3) continue;
        }
        if (ep) {
            e->m0_base.m50_MP = e->m0_base.m52_MaxMP;
        }
        if (fuel) {
            e->mA4_gear.m38_fuel = e->mA4_gear.m3A_maxFuel;
        }
    }
}

void pcCheatDamage(s32 queue, s32 entity) {
    sBattleVar48* d = &battleCurrentDamages[queue];
    s32 kind = kindOf(d->m18_damageType[entity]);
    u16 damage = d->m0_damageValue[entity];
    sBattleEntity* e;

    if (pcArenaPractice()) {
        if (kind == KIND_HP || (entity < 3 && (kind == KIND_EP || kind == KIND_FUEL))) {
            d->m0_damageValue[entity] = 0;
        }
        return;
    }
    if (kind == KIND_NONE || !cheatsHere()) {
        return;
    }
    if (entity < 3) {
        if ((kind == KIND_HP && pcGameplayCheat(PC_CHEAT_INVINCIBLE) && !storyLoss()) ||
            (kind == KIND_EP && pcGameplayCheat(PC_CHEAT_INFINITE_EP)) ||
            (kind == KIND_FUEL && pcGameplayCheat(PC_CHEAT_INFINITE_FUEL))) {
            d->m0_damageValue[entity] = 0;
        }
        return;
    }
    /* One-hit kills: a party member's hit, never the end-of-turn loss (type 8). */
    if (kind != KIND_HP || d->m18_damageType[entity] == 8 || damage == 0 ||
        battleEntities.m5FC1_performAttackSub3_attacker >= 3 || !pcGameplayCheat(PC_CHEAT_ONE_HIT_KILLS) ||
        storyLoss()) {
        return;
    }
    e = &battleEntities.m0_entities[entity];
    if (battleVisualEntities[entity].m4_isGear) {
        if (e->mA4_gear.m60_hp > damage) {
            e->mA4_gear.m60_hp = damage;
        }
    } else if (e->m0_base.m4C_HP > damage) {
        e->m0_base.m4C_HP = damage;
    }
}

s32 pcCheatFree(s32 cheat, s32 entity) {
    if (entity < 0 || entity >= 3) return 0;
    if (pcArenaPractice()) {
        return cheat == PC_CHEAT_INFINITE_EP || cheat == PC_CHEAT_INFINITE_FUEL || cheat == PC_CHEAT_KEEP_ITEMS;
    }
    return pcGameplayCheat(cheat) && cheatsHere();
}

s32 pcCheatShielded(s32 entity) {
    if (pcArenaPractice()) return entity >= 0 && entity < 11;
    return entity >= 0 && entity < 3 && pcGameplayCheat(PC_CHEAT_INVINCIBLE) && cheatsHere() && !storyLoss();
}
