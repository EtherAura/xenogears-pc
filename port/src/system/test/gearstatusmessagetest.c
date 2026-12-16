#include "battle/battle.h"

static int checks;
#include "test/check.h"

static BattleBss_800CCCE8 testBattleEntities;
BattleBss_800CCCE8* pBattleEntities = &testBattleEntities;

void setGearStatusEffectMessage(u8 group, u16 bit);

int main(void) {
    setGearStatusEffectMessage(0, 0x400);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x24);
    setGearStatusEffectMessage(1, 0x400);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x2F);
    setGearStatusEffectMessage(3, 0x400);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x1F);
    setGearStatusEffectMessage(3, 0x800);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x20);

    // Reset between aliases so each call must write the expected index.
    pBattleEntities->m5FC7_battleTickMain_var1 = 0x55;
    setGearStatusEffectMessage(1, 0x2);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x19);
    pBattleEntities->m5FC7_battleTickMain_var1 = 0x55;
    setGearStatusEffectMessage(1, 0x8);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x19);
    pBattleEntities->m5FC7_battleTickMain_var1 = 0x55;
    setGearStatusEffectMessage(1, 0x1);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x1A);
    pBattleEntities->m5FC7_battleTickMain_var1 = 0x55;
    setGearStatusEffectMessage(1, 0x4);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x1A);

    pBattleEntities->m5FC7_battleTickMain_var1 = 0x55;
    setGearStatusEffectMessage(0, 0x8);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x55);
    pBattleEntities->m5FC7_battleTickMain_var1 = 0x55;
    setGearStatusEffectMessage(1, 0xA);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x55);
    pBattleEntities->m5FC7_battleTickMain_var1 = 0x55;
    setGearStatusEffectMessage(2, 0x400);
    CHECK(pBattleEntities->m5FC7_battleTickMain_var1 == 0x55);

    printf("Gear status message lookup: %d checks passed\n", checks);
    return 0;
}
