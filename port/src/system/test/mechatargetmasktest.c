#include "battle/battle.h"

u8 getMechaBitfieldForAnim_battle(sLoadedMechas* mecha, u8 selector, u16* mask);

u16 mechaAnimSelfIndex = 6;
u16 mechaPlayAnimationVar0_battle;

int pcArenaMatchGear(int actions) { (void)actions; return 0; }

static int checks;
static int failures;
#include "test/check.h"

int main(void) {
    static const struct {
        u16 targets;
        u8 selector;
        u8 expectedId;
        u16 expectedMask;
    } cases[] = {
        { 0x0108, 0xFF,    3, 0x0008 },
        { 0x0108, 0xFE,    6, 0x0040 },
        { 0x0108, 0xFD,    1, 0x0002 },
        { 0x0108, 0xF9,    1, 0x0002 },
        { 0x0108, 0xFC,    4, 0x0010 },
        { 0x0108, 0xFA,   31, 0x0000 },
        { 0x0108, 0xF8,   15, 0x8000 },
        { 0x0108, 0xF7,   16, 0x0000 },
        { 0x0000, 0xFF,   13, 0x2000 },
        { 0x2000, 0xFF,   13, 0x2000 },
        { 0x0108,   15,   15, 0x8000 },
        { 0x0108,   16,   16, 0x0000 },
        { 0x0108, 0xFB, 0xFB, 0x0000 },
    };
    sLoadedMechas mecha = { .m20_mechaEntryId = 1, .m21_sourceEntryId = 4 };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        u16 mask = 0xFFFF;
        mechaPlayAnimationVar0_battle = cases[i].targets;
        u8 id = getMechaBitfieldForAnim_battle(&mecha, cases[i].selector, &mask);

        EXPECTF(id == cases[i].expectedId, "selector 0x%02X, targets 0x%04X: ID 0x%02X, expected 0x%02X",
                (unsigned)cases[i].selector, (unsigned)cases[i].targets, (unsigned)id, (unsigned)cases[i].expectedId);
        EXPECTF(mask == cases[i].expectedMask, "selector 0x%02X, targets 0x%04X: mask 0x%04X, expected 0x%04X",
                (unsigned)cases[i].selector, (unsigned)cases[i].targets, (unsigned)mask, (unsigned)cases[i].expectedMask);
    }

    printf("battle mecha animation target masks: %d/%d checks passed\n", checks - failures, checks);
    return failures != 0;
}
