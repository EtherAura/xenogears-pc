#include "battling/battling.h"

s32 popBattlingGearInput(BattlingGear* gear);
void pushBattlingGearInput(BattlingGear* gear, u8 input);
void clearBattlingGearInput(BattlingGear* gear);

static int checks;
static const char* caseName;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", caseName)
#include "test/check.h"

int main(void) {
    static BattlingGear gear;

    gear.m9C0_inputQueueWrite = 250;
    gear.m9C1_inputQueueRead = 250;

    caseName = "fill from cursor 250";
    for (u8 input = 1; input <= 32; ++input) {
        pushBattlingGearInput(&gear, input);
    }
    CHECK(gear.m9C2_inputQueueCount == 32);
    CHECK(gear.m9C0_inputQueueWrite == 26);

    caseName = "reject input at capacity";
    pushBattlingGearInput(&gear, 99);
    CHECK(gear.m9C2_inputQueueCount == 32);
    CHECK(gear.m9C0_inputQueueWrite == 26);

    caseName = "pop inputs 1 through 10 across cursor wrap";
    for (s32 expected = 1; expected <= 10; ++expected) {
        CHECK(popBattlingGearInput(&gear) == expected);
    }
    CHECK(gear.m9C2_inputQueueCount == 22);
    CHECK(gear.m9C1_inputQueueRead == 4);

    caseName = "refill freed slots";
    for (u8 input = 101; input <= 110; ++input) {
        pushBattlingGearInput(&gear, input);
    }
    CHECK(gear.m9C2_inputQueueCount == 32);
    CHECK(gear.m9C0_inputQueueWrite == 36);

    caseName = "drain remaining original inputs";
    for (s32 expected = 11; expected <= 32; ++expected) {
        CHECK(popBattlingGearInput(&gear) == expected);
    }
    caseName = "drain refilled inputs";
    for (s32 expected = 101; expected <= 110; ++expected) {
        CHECK(popBattlingGearInput(&gear) == expected);
    }
    CHECK(gear.m9C2_inputQueueCount == 0);
    CHECK(gear.m9C1_inputQueueRead == 36);

    caseName = "pop from empty queue";
    CHECK(popBattlingGearInput(&gear) == 0);
    CHECK(gear.m9C1_inputQueueRead == 36);

    caseName = "clear pending input and move";
    pushBattlingGearInput(&gear, 77);
    CHECK(gear.m9C2_inputQueueCount == 1);
    gear.m9C3_move = 9;
    clearBattlingGearInput(&gear);
    CHECK(gear.m9C2_inputQueueCount == 0);
    CHECK(gear.m9C0_inputQueueWrite == 0);
    CHECK(gear.m9C1_inputQueueRead == 0);
    CHECK(gear.m9C3_move == 0);

    caseName = "pop after clear";
    CHECK(popBattlingGearInput(&gear) == 0);

    printf("Battling Gear input queue: %d checks passed\n", checks);
    return 0;
}
