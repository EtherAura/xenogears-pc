#include "battle/battle.h"

u8 peekNextBattleAnimation(s32 i);

sBattleVar48 battleCurrentDamages[32];

static int checks;
#include "test/check.h"

int main(void) {
    static const u8 animations[] = { 0x24, 0xF7, 0xF7, 0x19, 0xF7, 0xFF, 0x2B };

    for (size_t i = 0; i < sizeof(animations); ++i) {
        battleCurrentDamages[i].m47_battleAnimationToPlay = animations[i];
    }

    CHECK(peekNextBattleAnimation(0) == 0x24);
    CHECK(peekNextBattleAnimation(1) == 0x19);
    CHECK(peekNextBattleAnimation(3) == 0x19);
    CHECK(peekNextBattleAnimation(4) == 0xFE);
    CHECK(peekNextBattleAnimation(5) == 0xFE);
    CHECK(peekNextBattleAnimation(6) == 0x2B);

    for (size_t i = 0; i < sizeof(animations); ++i) {
        CHECK(battleCurrentDamages[i].m47_battleAnimationToPlay == animations[i]);
    }

    printf("battle mecha animation lookahead: %d checks passed\n", checks);
    return 0;
}
