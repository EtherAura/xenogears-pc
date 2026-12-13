#include "battle/battle.h"

u8 printIntegerToStringBattleBuffer[9];

static int checks;
static int failures;
#include "test/check.h"

int main(void) {
    static const struct {
        u32 value;
        u8 digits[9];
    } cases[] = {
        { 123456789, { 1, 2, 3, 4, 5, 6, 7, 8, 9 } },
        { 1002, { 255, 255, 255, 255, 255, 1, 0, 0, 2 } },
        { 0, { 255, 255, 255, 255, 255, 255, 255, 255, 0 } },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        printIntegerToStringBattle(cases[i].value);
        for (size_t digit = 0; digit < sizeof(printIntegerToStringBattleBuffer); digit++) {
            unsigned actual = printIntegerToStringBattleBuffer[digit];
            unsigned expected = cases[i].digits[digit];
            EXPECTF(actual == expected, "value %u, byte %zu: got %u, expected %u",
                    (unsigned)cases[i].value, digit, actual, expected);
        }
    }

    printf("battle digits: %d/%d checks passed\n", checks - failures, checks);
    return failures != 0;
}
