#include "common.h"
#include "field_mecha/mecha.h"
#include "../../../test/check.h"

u16 mechaPlayAnimationVar0;
u16 mechaPlayAnimationVar1;

static int checks;
static int failures;

static void checkTarget(sLoadedMechas* mecha, u8 selector, u8 expectedId, u16 expectedMask) {
    u16 mask = 0;
    u8 id = getMechaBitfieldForAnim(mecha, selector, &mask);

    EXPECTF(id == expectedId, "selector %#04x returned ID %u, expected %u",
            (unsigned)selector, (unsigned)id, (unsigned)expectedId);
    EXPECTF(mask == expectedMask, "selector %#04x wrote mask %#06x, expected %#06x",
            (unsigned)selector, (unsigned)mask, (unsigned)expectedMask);
}

int main(void) {
    sLoadedMechas mecha = {0};
    mecha.m20_mechaEntryId = 2;
    mecha.m21_sourceEntryId = 4;
    mechaPlayAnimationVar0 = 0x0188;
    mechaPlayAnimationVar1 = 6;

    CHECK(getFirstAnimTargetMecha() == 3);
    checkTarget(&mecha, 0xFF, 3, 0x0008);
    checkTarget(&mecha, 0xFE, 6, 0x0040);
    checkTarget(&mecha, 0xFD, 2, 0x0004);
    checkTarget(&mecha, 0xF9, 2, 0x0004);
    checkTarget(&mecha, 0xFC, 4, 0x0010);
    checkTarget(&mecha, 0xFA, 10, 0x0400);
    checkTarget(&mecha, 0xF8, 12, 0x1000);
    checkTarget(&mecha, 0xF7, 13, 0x2000);
    checkTarget(&mecha, 5, 5, 0x0020);

    mechaPlayAnimationVar0 = 0x0000;
    CHECK(getFirstAnimTargetMecha() == 8);
    checkTarget(&mecha, 0xFF, 8, 0x0100);

    mechaPlayAnimationVar0 = 0x0100;
    CHECK(getFirstAnimTargetMecha() == 8);
    checkTarget(&mecha, 0xFF, 8, 0x0100);

    if (failures != 0) {
        return 1;
    }

    printf("gameplay_fieldmechatargettest: target priority, selectors and fallback passed (%d checks)\n",
           checks);
    return 0;
}
