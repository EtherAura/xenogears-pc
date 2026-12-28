/* Cheats (F1 > Battles > Cheats; xg-htn.35.170): the settings (gameplay.c:
 * off by default, kept, one-hit kills by battle class) and the battle's side
 * (port/src/game/battle/cheats.c): party damage, EP and fuel drains zeroed,
 * an enemy's HP brought down to a party hit's damage, EP and fuel filled as a
 * battle loads, costs waived, knock-out statuses refused; none of it in a
 * regular versus match, practice independent of settings, and invincibility and one-hit kills not in a battle the story
 * means the party to lose. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "main/battle.h"
#include "battle/battle.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "system/gameplay.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

#ifndef _WIN32
/* What cheats.c reads of the battle. */
BattleBss_800CCCE8 battleEntities;
BattleBss_800D2DCC isBattleSlotFilled;
sBattleVar48 battleCurrentDamages[32];
sBattleVisualEntity battleVisualEntities[11];
sUnkMonsterStatus unknownMonsterStatus0[8];
u8 needBattleEventOverlay;
u8 battleEventMenuEnabled;
static int versusState = PC_VERSUS_IDLE;
static int rosterActive;
static int practice;
int pcArenaPractice(void) { return practice; }
int pcVersusSession(void) { return versusState; }
int pcArenaRosterActive(void) { return rosterActive; }

static void cheatsOff(void) {
    for (int i = 0; i < PC_CHEAT_COUNT; i++) {
        char name[64];
        snprintf(name, sizeof name, "XG_%s", pcGameplayCheatKey(i));
        for (char* c = name; *c; c++) *c = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
        testSetEnv(name, "0");
    }
}

/* A fresh battle: party 0-2 and enemies 3-4 filled, one queue entry. */
static void battle(void) {
    memset(&battleEntities, 0, sizeof battleEntities);
    memset(&isBattleSlotFilled, 0, sizeof isBattleSlotFilled);
    memset(battleCurrentDamages, 0, sizeof battleCurrentDamages);
    memset(battleVisualEntities, 0, sizeof battleVisualEntities);
    for (int i = 0; i < 5; i++) {
        sBattleEntity* e = &battleEntities.m0_entities[i];
        isBattleSlotFilled.m0_isBattleSlotFilled[i] = 1;
        e->m0_base.m4C_HP = 500;
        e->m0_base.m4E_MaxHP = 900;
        e->m0_base.m50_MP = 10;
        e->m0_base.m52_MaxMP = 60;
        e->mA4_gear.m38_fuel = 100;
        e->mA4_gear.m3A_maxFuel = 3000;
        e->mA4_gear.m60_hp = 80000;
    }
    needBattleEventOverlay = 0;
    battleEventMenuEnabled = 0;
    versusState = PC_VERSUS_IDLE;
    rosterActive = 0;
    practice = 0;
}

/* Queue entry 0: `damage` of `type` to `entity` from `attacker`, the entry
 * still naming `owner`, who used it before. */
static u16 hitOwned(int entity, int type, u16 damage, int owner, int attacker) {
    sBattleVar48* d = &battleCurrentDamages[0];
    d->m18_damageType[entity] = (u8)type;
    d->m0_damageValue[entity] = damage;
    d->m23_battleEntityIndex = (u8)owner;
    battleEntities.m5FC1_performAttackSub3_attacker = (u8)attacker;
    pcCheatDamage(0, entity);
    return d->m0_damageValue[entity];
}

/* The same, the entry naming the attacker. */
static u16 hit(int entity, int type, u16 damage, int attacker) {
    return hitOwned(entity, type, damage, attacker, attacker);
}

static int behavior(void) {
    cheatsOff();

    /* Every cheat off: nothing changes. */
    battle();
    CHECK(hit(0, 0, 300, 3) == 300);
    CHECK(hit(1, 1, 5, 3) == 5);
    CHECK(hit(2, 10, 50, 3) == 50);
    CHECK(hit(3, 0, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500);
    pcCheatBattleLoaded();
    CHECK(battleEntities.m0_entities[0].m0_base.m50_MP == 10 && battleEntities.m0_entities[0].mA4_gear.m38_fuel == 100);
    CHECK(!pcCheatFree(PC_CHEAT_INFINITE_EP, 0) && !pcCheatFree(PC_CHEAT_KEEP_ITEMS, 0) && !pcCheatShielded(0));

    /* Practice needs no settings, including in a formation with a battle event. */
    battle();
    practice = 1;
    versusState = PC_VERSUS_IN;
    needBattleEventOverlay = battleEventMenuEnabled = 1;
    isBattleSlotFilled.m0_isBattleSlotFilled[2] = 0;
    pcCheatBattleLoaded();
    CHECK(battleEntities.m0_entities[0].m0_base.m50_MP == 60 && battleEntities.m0_entities[1].mA4_gear.m38_fuel == 3000);
    CHECK(battleEntities.m0_entities[2].m0_base.m50_MP == 10 && battleEntities.m0_entities[3].mA4_gear.m38_fuel == 100);
    CHECK(pcCheatShielded(0) && pcCheatShielded(10) && !pcCheatShielded(11) && !pcCheatShielded(-1));
    CHECK(pcCheatFree(PC_CHEAT_INFINITE_EP, 0) && pcCheatFree(PC_CHEAT_INFINITE_FUEL, 1) && pcCheatFree(PC_CHEAT_KEEP_ITEMS, 0));
    CHECK(!pcCheatFree(PC_CHEAT_KEEP_ITEMS, 3) && !pcCheatFree(PC_CHEAT_ONE_HIT_KILLS, 0));
    CHECK(hit(0, 0, 300, 3) == 0 && hit(3, 5, 300, 0) == 0 && hit(1, 7, 300, 0) == 0 && hit(4, 8, 300, 4) == 0);
    CHECK(hit(0, 1, 5, 3) == 0 && hit(1, 9, 5, 1) == 0 && hit(0, 10, 50, 0) == 0);
    CHECK(hit(3, 1, 5, 0) == 5 && hit(4, 10, 50, 0) == 50);
    CHECK(hit(0, 2, 40, 0) == 40 && hit(1, 3, 5, 1) == 5 && hit(1, 11, 50, 1) == 50);
    needBattleEventOverlay = battleEventMenuEnabled = 0;
    testSetEnv("XG_CHEAT_ONE_HIT_KILLS", "2");
    CHECK(pcGameplayCheat(PC_CHEAT_ONE_HIT_KILLS));
    battleVisualEntities[4].m4_isGear = 1;
    CHECK(hit(3, 0, 40, 0) == 0 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500);
    CHECK(hit(4, 0, 40, 0) == 0 && battleEntities.m0_entities[4].mA4_gear.m60_hp == 80000);

    /* An ordinary versus match ignores even a full set of cheats. */
    battle();
    versusState = PC_VERSUS_IN;
    testSetEnv("XG_CHEAT_INVINCIBLE", "1");
    testSetEnv("XG_CHEAT_INFINITE_EP", "1");
    testSetEnv("XG_CHEAT_INFINITE_FUEL", "1");
    testSetEnv("XG_CHEAT_KEEP_ITEMS", "1");
    pcCheatBattleLoaded();
    CHECK(battleEntities.m0_entities[0].m0_base.m50_MP == 10 && battleEntities.m0_entities[1].mA4_gear.m38_fuel == 100);
    CHECK(!pcCheatShielded(0) && !pcCheatShielded(3));
    CHECK(!pcCheatFree(PC_CHEAT_INFINITE_EP, 0) && !pcCheatFree(PC_CHEAT_INFINITE_FUEL, 1) && !pcCheatFree(PC_CHEAT_KEEP_ITEMS, 0));
    CHECK(hit(0, 0, 300, 3) == 300 && hit(1, 9, 5, 1) == 5 && hit(0, 10, 50, 0) == 50);
    CHECK(hit(3, 0, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500);
    cheatsOff();

    /* Invincible party: HP damage of every kind to the party is zeroed, on
     * foot and in a Gear; an enemy still takes its damage; a knock-out
     * status is refused for the party only. */
    testSetEnv("XG_CHEAT_INVINCIBLE", "1");
    battle();
    CHECK(hit(0, 0, 300, 3) == 0 && hit(1, 5, 300, 3) == 0 && hit(2, 7, 300, 3) == 0 && hit(0, 8, 300, 3) == 0);
    battleVisualEntities[1].m4_isGear = 1;
    CHECK(hit(1, 0, 9000, 3) == 0);
    CHECK(hit(0, 2, 120, 0) == 120); /* a heal is a heal */
    CHECK(hit(0, 1, 5, 3) == 5);     /* EP is the other cheat's */
    CHECK(hit(3, 0, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500);
    CHECK(pcCheatShielded(0) && pcCheatShielded(2) && !pcCheatShielded(3) && !pcCheatShielded(-1));
    /* ... but not in a battle the story means the party to lose ... */
    needBattleEventOverlay = 1;
    CHECK(hit(0, 0, 300, 3) == 0); /* the event menu is not on yet */
    battleEventMenuEnabled = 1;
    CHECK(hit(0, 0, 300, 3) == 300 && !pcCheatShielded(0));
    /* ... nor in a versus match or a party-vs-party arena. */
    battle();
    versusState = PC_VERSUS_IN;
    CHECK(hit(0, 0, 300, 3) == 300 && !pcCheatShielded(0));
    battle();
    rosterActive = 1;
    CHECK(hit(0, 0, 300, 3) == 300);
    testSetEnv("XG_CHEAT_INVINCIBLE", "0");

    /* Infinite EP: full as the battle loads (filled slots only), no cost,
     * no drain; the story's losses do not matter to it. */
    testSetEnv("XG_CHEAT_INFINITE_EP", "1");
    battle();
    isBattleSlotFilled.m0_isBattleSlotFilled[2] = 0;
    pcCheatBattleLoaded();
    CHECK(battleEntities.m0_entities[0].m0_base.m50_MP == 60 && battleEntities.m0_entities[1].m0_base.m50_MP == 60);
    CHECK(battleEntities.m0_entities[2].m0_base.m50_MP == 10 && battleEntities.m0_entities[3].m0_base.m50_MP == 10);
    CHECK(battleEntities.m0_entities[0].mA4_gear.m38_fuel == 100); /* fuel is the other cheat's */
    CHECK(hit(0, 1, 5, 3) == 0 && hit(1, 9, 5, 3) == 0 && hit(0, 0, 300, 3) == 300);
    CHECK(hit(3, 1, 5, 0) == 5);
    CHECK(pcCheatFree(PC_CHEAT_INFINITE_EP, 0) && pcCheatFree(PC_CHEAT_INFINITE_EP, 2) && !pcCheatFree(PC_CHEAT_INFINITE_EP, 3));
    CHECK(!pcCheatFree(PC_CHEAT_INFINITE_FUEL, 0));
    needBattleEventOverlay = battleEventMenuEnabled = 1;
    CHECK(hit(0, 1, 5, 3) == 0);
    battle();
    versusState = PC_VERSUS_IN;
    pcCheatBattleLoaded();
    CHECK(battleEntities.m0_entities[0].m0_base.m50_MP == 10 && hit(0, 1, 5, 3) == 5 && !pcCheatFree(PC_CHEAT_INFINITE_EP, 0));
    testSetEnv("XG_CHEAT_INFINITE_EP", "0");

    /* Infinite Gear fuel: full as the battle loads, no cost, no drain. */
    testSetEnv("XG_CHEAT_INFINITE_FUEL", "1");
    battle();
    pcCheatBattleLoaded();
    CHECK(battleEntities.m0_entities[0].mA4_gear.m38_fuel == 3000 && battleEntities.m0_entities[2].mA4_gear.m38_fuel == 3000);
    CHECK(battleEntities.m0_entities[3].mA4_gear.m38_fuel == 100 && battleEntities.m0_entities[0].m0_base.m50_MP == 10);
    CHECK(hit(0, 10, 50, 3) == 0 && hit(3, 10, 50, 0) == 50);
    CHECK(pcCheatFree(PC_CHEAT_INFINITE_FUEL, 1) && !pcCheatFree(PC_CHEAT_INFINITE_FUEL, 4));
    testSetEnv("XG_CHEAT_INFINITE_FUEL", "0");

    /* Items not used up: a party member's battle item, and the menu's. */
    testSetEnv("XG_CHEAT_KEEP_ITEMS", "1");
    battle();
    CHECK(pcCheatFree(PC_CHEAT_KEEP_ITEMS, 0) && !pcCheatFree(PC_CHEAT_KEEP_ITEMS, 5) && pcGameplayCheat(PC_CHEAT_KEEP_ITEMS));
    versusState = PC_VERSUS_IN;
    CHECK(!pcCheatFree(PC_CHEAT_KEEP_ITEMS, 0));
    testSetEnv("XG_CHEAT_KEEP_ITEMS", "0");

    /* One-hit kills, every battle: a party hit that does damage brings the
     * enemy's HP down to it, on foot or in a Gear; the damage stays. */
    testSetEnv("XG_CHEAT_ONE_HIT_KILLS", "2");
    pcGameplaySetBattleClass(GAMEPLAY_BATTLE_SCRIPTED);
    battle();
    CHECK(hit(3, 0, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 40);
    battleVisualEntities[4].m4_isGear = 1;
    CHECK(hit(4, 5, 1200, 2) == 1200 && battleEntities.m0_entities[4].mA4_gear.m60_hp == 1200);
    battle();
    battleEntities.m0_entities[3].m0_base.m4C_HP = 20;
    CHECK(hit(3, 0, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 20); /* already lethal */
    battle();
    CHECK(hit(3, 0, 0, 0) == 0 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500);  /* a miss */
    CHECK(hit(3, 0, 40, 4) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500); /* an enemy's hit */
    CHECK(hit(3, 2, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500); /* a heal */
    CHECK(hit(0, 0, 300, 3) == 300 && battleEntities.m0_entities[0].m0_base.m4C_HP == 500); /* the party: off */
    needBattleEventOverlay = battleEventMenuEnabled = 1;
    CHECK(hit(3, 0, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500); /* the story's loss */
    battle();
    versusState = PC_VERSUS_IN;
    CHECK(hit(3, 0, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500); /* versus */
    /* The attacker counts, not the queue entry's last owner: a member's hit
     * after an enemy used the entry ... */
    battle();
    CHECK(hitOwned(3, 0, 40, 4, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 40);
    battle();
    battleVisualEntities[4].m4_isGear = 1;
    CHECK(hitOwned(4, 0, 1200, 4, 0) == 1200 && battleEntities.m0_entities[4].mA4_gear.m60_hp == 1200);
    /* ... and an enemy's hit on an enemy after a member used it. */
    battle();
    CHECK(hitOwned(4, 0, 40, 0, 3) == 40 && battleEntities.m0_entities[4].m0_base.m4C_HP == 500);
    battle();
    battleVisualEntities[4].m4_isGear = 1;
    CHECK(hitOwned(4, 0, 1200, 0, 3) == 1200 && battleEntities.m0_entities[4].mA4_gear.m60_hp == 80000);
    /* The end-of-turn loss is nobody's hit. */
    battle();
    CHECK(hitOwned(3, 8, 40, 0, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500);
    /* A member's other kinds of HP damage. */
    battle();
    CHECK(hit(3, 5, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 40);
    battle();
    CHECK(hit(3, 7, 40, 2) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 40);
    /* A hit on the party, whoever used the entry before. */
    battle();
    CHECK(hitOwned(0, 0, 300, 0, 3) == 300 && battleEntities.m0_entities[0].m0_base.m4C_HP == 500);
    battle();
    CHECK(hitOwned(1, 0, 300, 4, 0) == 300 && battleEntities.m0_entities[1].m0_base.m4C_HP == 500);
    /* Random battles only: a scripted battle keeps its enemies' HP. */
    testSetEnv("XG_CHEAT_ONE_HIT_KILLS", "1");
    battle();
    CHECK(hit(3, 0, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500);
    pcGameplaySetBattleClass(GAMEPLAY_BATTLE_RANDOM);
    CHECK(hit(3, 0, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 40);
    testSetEnv("XG_CHEAT_ONE_HIT_KILLS", "0");
    battle();
    CHECK(hit(3, 0, 40, 0) == 40 && battleEntities.m0_entities[3].m0_base.m4C_HP == 500);
    return 0;
}
#endif

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    char path[1200];
    snprintf(path, sizeof(path), "%s/cheats.ini", argv[1]);
    testSetEnv("XG_SETTINGS", path);
    if (!strcmp(argv[2], "write")) {
        for (int i = 0; i < PC_CHEAT_COUNT; i++) CHECK(pcGameplayCheatSetting(i) == 0);
        pcGameplaySetCheat(PC_CHEAT_INVINCIBLE, 1);
        pcGameplaySetCheat(PC_CHEAT_INFINITE_FUEL, 7); /* on */
        pcGameplaySetCheat(PC_CHEAT_ONE_HIT_KILLS, 9);  /* clamped to every battle */
        CHECK(pcGameplayCheatSetting(PC_CHEAT_INVINCIBLE) == 1 && pcGameplayCheatSetting(PC_CHEAT_INFINITE_EP) == 0);
        CHECK(pcGameplayCheatSetting(PC_CHEAT_INFINITE_FUEL) == 1);
        CHECK(pcGameplayCheatSetting(PC_CHEAT_ONE_HIT_KILLS) == GAMEPLAY_ONE_HIT_ALL);
    } else if (!strcmp(argv[2], "read")) {
        CHECK(pcGameplayCheatSetting(PC_CHEAT_INVINCIBLE) == 1 && pcGameplayCheatSetting(PC_CHEAT_INFINITE_EP) == 0);
        CHECK(pcGameplayCheatSetting(PC_CHEAT_INFINITE_FUEL) == 1 && pcGameplayCheatSetting(PC_CHEAT_KEEP_ITEMS) == 0);
        CHECK(pcGameplayCheatSetting(PC_CHEAT_ONE_HIT_KILLS) == GAMEPLAY_ONE_HIT_ALL);
    } else {
        /* Off by default; the keys; one-hit kills by battle class. */
        for (int i = 0; i < PC_CHEAT_COUNT; i++) CHECK(pcGameplayCheatSetting(i) == 0 && !pcGameplayCheat(i));
        CHECK(!strcmp(pcGameplayCheatKey(PC_CHEAT_INVINCIBLE), "cheat_invincible"));
        CHECK(!strcmp(pcGameplayCheatKey(PC_CHEAT_ONE_HIT_KILLS), "cheat_one_hit_kills"));
        CHECK(pcGameplayCheatKey(PC_CHEAT_COUNT) == NULL && pcGameplayCheatKey(-1) == NULL);
        testSetEnv("XG_CHEAT_ONE_HIT_KILLS", "1");
        pcGameplaySetBattleClass(GAMEPLAY_BATTLE_SCRIPTED);
        CHECK(pcGameplayCheatSetting(PC_CHEAT_ONE_HIT_KILLS) == GAMEPLAY_ONE_HIT_RANDOM && !pcGameplayCheat(PC_CHEAT_ONE_HIT_KILLS));
        pcGameplaySetBattleClass(GAMEPLAY_BATTLE_RANDOM);
        CHECK(pcGameplayCheat(PC_CHEAT_ONE_HIT_KILLS));
        testSetEnv("XG_CHEAT_ONE_HIT_KILLS", "2");
        pcGameplaySetBattleClass(GAMEPLAY_BATTLE_SCRIPTED);
        CHECK(pcGameplayCheat(PC_CHEAT_ONE_HIT_KILLS));
        testSetEnv("XG_CHEAT_ONE_HIT_KILLS", "-4");
        CHECK(pcGameplayCheatSetting(PC_CHEAT_ONE_HIT_KILLS) == GAMEPLAY_ONE_HIT_OFF);
        testSetEnv("XG_CHEAT_KEEP_ITEMS", "on");
        CHECK(pcGameplayCheat(PC_CHEAT_KEEP_ITEMS));
#ifndef _WIN32
        if (behavior()) return 1;
#endif
    }
    printf("cheats %s: %d checks passed\n", argv[2], checks);
    return 0;
}
