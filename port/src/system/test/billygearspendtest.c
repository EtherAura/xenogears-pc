#include <stddef.h>
#include <string.h>

#include "battle/battle.h"
#include "main/game_state.h"

static int checks;
static int failures;
#include "test/check.h"

GameState gameState;
static BattleBss_800CCCE8 testBattleEntities;
BattleBss_800CCCE8* pBattleEntities = &testBattleEntities;
GameStateGear* battleGetSlotStatusSub_currentBattleEntityGear = &testBattleEntities.m0_entities[0].mA4_gear;

void spendBillyGearAmmo(void);
static int practice;
int pcArenaPractice(void) { return practice; }

int main(void) {
    enum { SLOT0_ITEM = 2, SLOT3_ITEM = 3, SENTINEL = 0x5a };
    static const struct {
        u8 selector;
        u8 before[2];
        u8 after[2];
        int calls;
    } cases[] = {
        {  0, {1, 1}, {0, 1}, 1 },
        {  1, {1, 1}, {1, 1}, 1 },
        {  2, {1, 1}, {1, 0}, 1 },
        {  3, {1, 1}, {0, 0}, 1 },
        {  4, {1, 1}, {0, 0}, 1 },
        {  5, {1, 1}, {0, 0}, 1 },
        {  6, {1, 1}, {0, 0}, 1 },
        {  7, {1, 1}, {0, 0}, 1 },
        {  8, {1, 1}, {0, 0}, 1 },
        {  9, {1, 1}, {0, 0}, 1 },
        { 10, {1, 1}, {0, 0}, 1 },
        { 11, {1, 1}, {0, 0}, 1 },
        { 12, {1, 1}, {0, 0}, 1 },
        { 13, {1, 1}, {0, 0}, 1 },
        { 14, {1, 1}, {0, 0}, 1 },
        { 15, {1, 1}, {0, 1}, 1 },
        { 16, {1, 1}, {1, 1}, 1 },
        { 17, {1, 1}, {1, 0}, 1 },
        {255, {1, 1}, {1, 1}, 1 },
        {  3, {0, 1}, {0, 0}, 1 },
        {  3, {1, 0}, {0, 0}, 1 },
        {  3, {0, 0}, {0, 0}, 2 },
    };

    GameStateGear* gear = battleGetSlotStatusSub_currentBattleEntityGear;
    gear->m4_slotItem[0] = SLOT0_ITEM;
    gear->m4_slotItem[1] = 4;
    gear->m4_slotItem[2] = 5;
    gear->m4_slotItem[3] = SLOT3_ITEM;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        // Guard every item index that falls within the synthetic save state.
        u8 expected[sizeof(GameState) - offsetof(GameState, m22B6_gameFlags)];
        memset(expected, SENTINEL, sizeof(expected));
        memcpy(gameStateAmmoByGearItem, expected, sizeof(expected));
        gameStateAmmoByGearItem[SLOT0_ITEM] = cases[i].before[0];
        gameStateAmmoByGearItem[SLOT3_ITEM] = cases[i].before[1];
        expected[SLOT0_ITEM] = cases[i].after[0];
        expected[SLOT3_ITEM] = cases[i].after[1];
        testBattleEntities.m5FC2_battleGetSlotStatusSub_current28Index = cases[i].selector;

        practice = 1;
        spendBillyGearAmmo();
        CHECK(gameStateAmmoByGearItem[SLOT0_ITEM] == cases[i].before[0]);
        CHECK(gameStateAmmoByGearItem[SLOT3_ITEM] == cases[i].before[1]);
        practice = 0;
        for (int call = 0; call < cases[i].calls; call++) {
            spendBillyGearAmmo();
            for (size_t item = 0; item < sizeof(expected); item++) {
                EXPECTF(gameStateAmmoByGearItem[item] == expected[item],
                        "selector %d, start (%d,%d), call %d, item %zu: got %d, expected %d",
                        cases[i].selector, cases[i].before[0], cases[i].before[1], call + 1, item,
                        gameStateAmmoByGearItem[item], expected[item]);
            }
        }
    }

    printf("Billy Gear ammo spending: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
