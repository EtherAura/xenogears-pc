#include "battle/battle.h"

static int checks;
#include "test/check.h"

sLoadedMechas* battleMechas[BATTLE_MECHA_COUNT];
u8 battleMechaVar5;

void swapBattleMechaSlots(s32 a, s32 b);
void setBattleMechasVisible(s32 visible);

int main(void) {
    sLoadedMechas a = {0};
    sLoadedMechas b = {0};

    a.m34_visible = 1;
    battleMechas[2] = &a;
    battleMechas[5] = &b;
    swapBattleMechaSlots(2, 5);
    CHECK(battleMechas[2] == &b);
    CHECK(battleMechas[5] == &a);
    CHECK(a.m34_visible == 0);
    CHECK(b.m34_visible == 1);

    a.m34_visible = 1;
    battleMechas[2] = &a;
    battleMechas[5] = NULL;
    swapBattleMechaSlots(2, 5);
    CHECK(battleMechas[2] == NULL);
    CHECK(battleMechas[5] == &a);
    CHECK(a.m34_visible == 0);

    swapBattleMechaSlots(2, 5);
    CHECK(battleMechas[2] == &a);
    CHECK(battleMechas[5] == NULL);
    CHECK(a.m34_visible == 1);

    a.m2A_animQueue[1] = 3;
    setBattleMechaIdleAnimation(2, 0x85);
    CHECK(a.m2A_animQueue[0] == 0x85);
    CHECK(a.m2A_animQueue[1] == 3);
    setBattleMechaIdleAnimation(5, 0x86);
    CHECK(battleMechas[5] == NULL);

    battleMechaVar5 = 1;
    setBattleMechasVisible(2);
    CHECK(battleMechaVar5 == 0);
    setBattleMechasVisible(3);
    CHECK(battleMechaVar5 == 1);

    printf("battle mecha slots: %d checks passed\n", checks);
    return 0;
}
