#include "battle/battle.h"
#include "main/game_state.h"

static int checks;
#include "test/check.h"

GameState gameState;
static BattleBss_800CCCE8 testBattleEntities;
BattleBss_800CCCE8* pBattleEntities = &testBattleEntities;

s32 isBillyGearAmmoLoaded(u8 item);
void loadBillyGearAmmo(u8 item, u8 slot);

int main(void) {
    enum { ITEM = 12 };
    GameStateGear* gears[] = {
        &gameState.m978_gears[5],
        &testBattleEntities.m0_entities[0].mA4_gear,
        &testBattleEntities.m0_entities[1].mA4_gear,
        &testBattleEntities.m0_entities[2].mA4_gear,
    };
    sBattleData5750* item = &testBattleEntities.m5750_gearItems[ITEM];

    gameState.m26C_party[4].mA0_gearNum = 5;
    testBattleEntities.m0_entities[0].m0_base.m56_battleCommandLoadout = 4;
    testBattleEntities.m0_entities[1].m0_base.m56_battleCommandLoadout = 3;
    testBattleEntities.m0_entities[2].m0_base.m56_battleCommandLoadout = 4;
    for (int copy = 0; copy < 4; copy++) {
        for (int slot = 0; slot < 4; slot++) {
            GameStateGearSlot* weapon = &gears[copy]->m12_slots[slot];
            // Each field has a distinct sentinel across all four copies.
            int seed = 40 + copy * 20 + slot * 5;
            weapon->m0_weaponPower = seed;
            weapon->m1_weaponStatusChance = seed + 1;
            weapon->m2_weaponStatusType = seed + 2;
            weapon->m3_weaponId = copy == 0 ? 21 + slot : seed + 3;
            gears[copy]->m4_slotItem[slot] = seed + 4;
        }
    }

    for (int slot = 0; slot < 4; slot++) {
        testBattleEntities.m5B38_gearAmmoItems[ITEM + slot].mF_id = 21 + slot;
    }
    CHECK(isBillyGearAmmoLoaded(ITEM) == 1);
    CHECK(isBillyGearAmmoLoaded(ITEM + 1) == 1);
    CHECK(isBillyGearAmmoLoaded(ITEM + 2) == 1);
    CHECK(isBillyGearAmmoLoaded(ITEM + 3) == 0);

    item->mF_id = 23;
    item->mE_power = 31;
    item->m11_statusType = 6;
    item->m10_statusChance = 17;
    item->mC_ammoCount = 1;
    gameStateAmmoByWeaponItem[ITEM] = 8;
    gameStateAmmoByGearItem[ITEM] = 9;

    loadBillyGearAmmo(ITEM, 1);

    for (int copy = 0; copy < 4; copy++) {
        for (int slot = 0; slot < 4; slot++) {
            const GameStateGearSlot* weapon = &gears[copy]->m12_slots[slot];
            int seed = 40 + copy * 20 + slot * 5;
            // A slot 2 match redirects the write to slot 3.
            int loaded = slot == 3 && copy != 2;
            CHECK(weapon->m0_weaponPower == (loaded ? 31 : seed));
            CHECK(weapon->m1_weaponStatusChance == (loaded ? 17 : seed + 1));
            CHECK(weapon->m2_weaponStatusType == (loaded ? 6 : seed + 2));
            CHECK(weapon->m3_weaponId == (copy == 0 ? 21 + slot : seed + 3));
            CHECK(gears[copy]->m4_slotItem[slot] == (loaded ? ITEM : seed + 4));
        }
    }
    CHECK(gameStateAmmoByWeaponItem[ITEM] == 1);
    CHECK(gameStateAmmoByGearItem[ITEM] == 9);

    printf("Billy Gear ammo loading: %d checks passed\n", checks);
    return 0;
}
