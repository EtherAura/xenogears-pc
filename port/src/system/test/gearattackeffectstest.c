#include "battle/battle.h"
#include "main/game_state.h"

static int checks;
#include "test/check.h"

enum { TARGET = 2, TIMER = 6 };

BattleBss_800CCCE8 battleEntities;
BattleBss_800CCCE8* pBattleEntities = &battleEntities;
u8 startBattleAttackAnimationVar4 = TARGET;
sBattleEntity* startBattleAttackAnimationVar5 = &battleEntities.m0_entities[TARGET];
GameStateGear* startBattleAttackAnimationVar6 = &battleEntities.m0_entities[TARGET].mA4_gear;
u8* startBattleAttackAnimationVar7 = &battleEntities.m0_entities[TARGET].m148_gearMode;
static sBattle800CDD40Sub attackStats;
sBattle800CDD40Sub* currentEntityBattleStats = &attackStats;

void startGearAttackAnimationVar8_2(void);
void startGearAttackAnimationVar8_5(void);
void startGearAttackAnimationVar8_6(void);
void startGearAttackAnimationVar8_7(void);
void startGearAttackAnimationVar8_8(void);

static int check_slot(int slot, u8 defenceDown, u8 mode, u8 timer,
                      u8 result, s32 amount, u16 statusFlags, u16 commandFlags) {
    const sBattleEntity* entity = &battleEntities.m0_entities[slot];
    CHECK(entity->mA4_gear.m99_defenceDown == defenceDown);
    CHECK(entity->m148_gearMode == mode);
    CHECK(entity->m15C_statusTimers[TIMER] == timer);
    CHECK(pBattleEntities->m5FA0_initBattleAttackStatusArray0[slot] == result);
    CHECK(pBattleEntities->m5F6C_damageDonePerAttack[slot] == amount);
    CHECK(entity->mA4_gear.m7C_statusFlags == statusFlags);
    CHECK(entity->m0_base.m7A_commandEnabledBF == commandFlags);
    return 0;
}

int main(void) {
    static const struct {
        void (*handler)(void);
        u8 defenceDown;
        u8 mode;
        u8 timer;
        u8 result;
        s32 amount;
        u16 statusFlags;
        u16 commandFlags;
    } cases[] = {
        { startGearAttackAnimationVar8_2, 0, 5, 9,  8, 1234, 0xFFFF, 0xFFFF },
        { startGearAttackAnimationVar8_5, 7, 4, 3,  8, 1234, 0xFFFF, 0xFFFF },
        { startGearAttackAnimationVar8_6, 7, 5, 9, 10,   15, 0xFFFF, 0xFFFF },
        { startGearAttackAnimationVar8_7, 7, 5, 9, 11,   15, 0xFFFF, 0xFFFF },
        { startGearAttackAnimationVar8_8, 7, 5, 9,  8, 1234, 0xF80B, 0xFFDF },
    };

    startBattleAttackAnimationVar6->m3A_maxFuel = 101;
    attackStats.m11_power = 3;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (int slot = TARGET - 1; slot <= TARGET + 1; slot++) {
            sBattleEntity* entity = &battleEntities.m0_entities[slot];
            entity->mA4_gear.m99_defenceDown = 5 + slot;
            entity->m148_gearMode = slot == TARGET ? 5 : 20 + slot;
            entity->m15C_statusTimers[TIMER] = 7 + slot;
            pBattleEntities->m5FA0_initBattleAttackStatusArray0[slot] = 6 + slot;
            pBattleEntities->m5F6C_damageDonePerAttack[slot] = 1232 + slot;
            entity->mA4_gear.m7C_statusFlags = 0xFFFF;
            entity->m0_base.m7A_commandEnabledBF = 0xFFFF;
        }

        cases[i].handler();

        CHECK(check_slot(TARGET - 1, 6, 21, 8, 7, 1233, 0xFFFF, 0xFFFF) == 0);
        CHECK(check_slot(TARGET, cases[i].defenceDown, cases[i].mode, cases[i].timer,
                         cases[i].result, cases[i].amount, cases[i].statusFlags, cases[i].commandFlags) == 0);
        CHECK(check_slot(TARGET + 1, 8, 23, 10, 9, 1235, 0xFFFF, 0xFFFF) == 0);
    }

    printf("Gear attack effects: %d checks passed\n", checks);
    return 0;
}
