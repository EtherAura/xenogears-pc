/* A made-up versus battle with a stub for the ordinary enemy command picker. */
#include <string.h>
#include "main/battle.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "system/gameplay.h"
#include "system/settings.h"
#include "../practice.h"
#include "../versus.h"

static int checks;
#include "test/check.h"

BattleBss_800CCCE8 battleEntities;
BattleBss_800D2DCC isBattleSlotFilled;
sBattleVar48 battleCurrentDamages[32];
sBattleVisualEntity battleVisualEntities[11];
sUnkMonsterStatus unknownMonsterStatus0[8];
u8 needBattleEventOverlay, battleEventMenuEnabled;

static int practice, choices, lastEntity, lastStatus;
static int match, secondPad, com[2];
int pcArenaPractice(void) { return practice; }
int pcArenaMatchOn(void) { return match; }
int pcComSide(int side) { return com[side]; }
s32 isControllerConnected(s32 port) { return port == 0 || (port == 1 && secondPad); }
int pcVersusSession(void) { return PC_VERSUS_IN; }
int pcArenaRosterActive(void) { return 0; }
int pcVersusChooseMonsterTurn(u8 entity, s32 status) {
    choices++;
    lastEntity = entity;
    lastStatus = status;
    return 0; /* a script for battleTickMain to play */
}

static int fight(int on) {
    practice = on;
    choices = 0;
    sUnkMonsterStatus loaded[8];
    for (int i = 0; i < 8; i++) {
        loaded[i] = (sUnkMonsterStatus){i & 1, (i >> 1) & 1, 1, 0};
    }
    memcpy(unknownMonsterStatus0, loaded, sizeof loaded);
    sBattleEntity* member = &battleEntities.m0_entities[1];
    sBattleEntity* gear = &battleEntities.m0_entities[10];
    isBattleSlotFilled.m0_isBattleSlotFilled[1] = 1;
    isBattleSlotFilled.m0_isBattleSlotFilled[10] = 1;
    member->m0_base.m7C_statusFlags[0] = 0x8800;
    gear->mA4_gear.m7C_statusFlags = 0x4080;
    member->m0_base.m50_MP = 4;
    member->m0_base.m52_MaxMP = 52;
    member->mA4_gear.m38_fuel = 400;
    member->mA4_gear.m3A_maxFuel = 2500;
    pcCheatBattleLoaded();
    CHECK(member->m0_base.m7C_statusFlags[0] == (on ? 0x800 : 0x8800));
    CHECK(gear->mA4_gear.m7C_statusFlags == (on ? 0x80 : 0x4080));
    CHECK(member->m0_base.m50_MP == (on ? 52 : 4));
    CHECK(member->mA4_gear.m38_fuel == (on ? 2500 : 400));
    CHECK(!pcPracticeStill(2) && !pcPracticeStill(11));
    CHECK(!pcPracticeScripts(2) && !pcPracticeScripts(11));
    for (int i = 0; i < 8; i++) {
        int entity = i + 3;
        const sUnkMonsterStatus* saved = pcPracticeScripts(entity);
        sUnkMonsterStatus* enemy = &unknownMonsterStatus0[i];
        CHECK(pcPracticeStill(entity) == on);
        if (on) {
            CHECK(saved && !memcmp(saved, &loaded[i], sizeof *saved));
            CHECK(!enemy->m0_hasWhenAttackedScript && !enemy->m1_hasEndOfTurnScript);
            CHECK(enemy->m2_wasHit && !enemy->m3_removed);
        } else {
            CHECK(!saved && !memcmp(enemy, &loaded[i], sizeof *enemy));
        }
        pcVersusMonsterTurn(entity, i & 1 ? 0x2000 : 0);
        CHECK(pcVersusEnemyTurnResolved() == on);
        CHECK(choices == (on ? 0 : i + 1));
        if (!on) CHECK(lastEntity == entity && lastStatus == (i & 1 ? 0x2000 : 0));
    }

    sBattleVar48* hit = &battleCurrentDamages[2];
    for (int i = 0; i < 11; i++) {
        hit->m18_damageType[i] = 0;
        hit->m0_damageValue[i] = 700;
        pcCheatDamage(2, i);
        CHECK(hit->m0_damageValue[i] == (on ? 0 : 700));
        CHECK(pcCheatShielded(i) == on);
        CHECK(pcCheatFree(PC_CHEAT_INFINITE_EP, i) == (on && i < 3));
        CHECK(pcCheatFree(PC_CHEAT_INFINITE_FUEL, i) == (on && i < 3));
        CHECK(pcCheatFree(PC_CHEAT_KEEP_ITEMS, i) == (on && i < 3));
    }
    return 0;
}

static int endings(void) {
    const u8 results[] = {1, 0x81, 0x40};
    const char* logs[] = {"player 1 won", "player 2 won", "player 1 escaped"};
#if VERSION_JP
    const char* lines[] = {"PLAYER 1", "PLAYER 2", "ESCAPE"};
    const char* neutral = "PRACTICE";
#else
    const char* lines[] = {"Player 1 wins", "Player 2 wins", "Player 1 escaped"};
    const char* neutral = "Practice is over";
#endif
    match = 1;
    for (int pad = 0; pad <= 1; pad++) {
        secondPad = pad;
        for (int i = 0; i < 3; i++) {
            practice = 1;
            VersusEnding end = pcVersusEnding(results[i]);
            CHECK(!strcmp(end.line, neutral));
            CHECK(!strcmp(end.log, "practice is over"));
            CHECK(end.solo && end.players == 1);

            practice = 0;
            end = pcVersusEnding(results[i]);
            CHECK(!strcmp(end.line, lines[i]));
            CHECK(!strcmp(end.log, logs[i]));
            CHECK(!end.solo && end.players == 1 + pad);
        }
    }
    for (int side = 0; side < 2; side++) {
        com[side] = 1;
        VersusEnding end = pcVersusEnding(1);
        CHECK(end.solo && end.players == 1);
        com[side] = 0;
    }
    secondPad = 0;
    match = 2;
    CHECK(pcVersusEnding(1).players == 2);
    match = 0;
    CHECK(pcVersusEnding(1).players == 0);
    return 0;
}

int main(void) {
    for (int i = 0; i < PC_CHEAT_COUNT; i++) settingsPin(pcGameplayCheatKey(i), "0");
    CHECK(!fight(1));
    CHECK(!fight(0)); /* the next match neither passes turns nor exposes the previous scripts */
    CHECK(!endings());
    printf("practice: %d checks passed\n", checks);
    return 0;
}
