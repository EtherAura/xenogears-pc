#include "battle/battle.h"

static int checks;
static int failures;
#include "test/check.h"

sLoadedMechas* battleMechas[BATTLE_MECHA_COUNT];

s32 getMechaColliderRadius_battle(s32 index);
s32 initMechaForBattleSub0_battle(s32 index);

int main(void) {
    const s32 index = 2;
    sLoadedMechas* saved = battleMechas[index];
    sMechaBone root = {.m4C_scale = {2049, 4096, 8192}};
    sLoadedMechas mecha = {
        .m4_bones = &root,
        .m1C_scale = 6144,
        .m24_dimensions = {40, 4097, 30},
        .m4A_flags = 0,
    };

    battleMechas[index] = NULL;
    EXPECT(getMechaColliderRadius_battle(index) == 0);
    EXPECT(initMechaForBattleSub0_battle(index) == 0);

    battleMechas[index] = &mecha;
    EXPECT(getMechaColliderRadius_battle(index) == 90);
    EXPECT(initMechaForBattleSub0_battle(index) == 60);

    mecha.m4A_flags = 8;
    /* Scaling truncates 3073.5 to 3073 before the dimension multiply truncates again. */
    EXPECT(getMechaColliderRadius_battle(index) == 3073);
    EXPECT(initMechaForBattleSub0_battle(index) == 60);

    battleMechas[index] = saved;
    if (failures == 0) {
        printf("battle mecha collider: %d checks passed\n", checks);
    }
    return failures != 0;
}
