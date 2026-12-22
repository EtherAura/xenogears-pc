#include "menu/menu.h"
#include "main/memory.h"

static MenuContext_33C drawFlags = { .m30_partyMemberId = { 2, 0xFF, 5 } };
static MenuContext menuContext = { .m33C_drawFlags = &drawFlags };
MenuContext* gMenuContext = &menuContext;

s32 scaledStatsVar0;
s32 scaledStatsVar1;
s32 scaledStatsVar2;
s32 scaledStatsVar3;
s32 scaledStatsVar4;
u8 scaledStatsVar5;
u8 scaledStatsVar6;

void scaleStatsForMax(u16 value, u16 value2, s32 max);
void setStatDigitsColor(POLY_FT4* polys, u8 mode, u8 count, u8 odd);
void setupStatsPolyG4(POLY_G4* polys, u8 mode);

static int checks;
#include "test/check.h"

static struct {
    int calls;
    void* ptr;
    u8 draw440;
    u8 arrowsAllocated;
} freeRecord;

s32 freeHeap(void* ptr) {
    freeRecord.calls++;
    freeRecord.ptr = ptr;
    freeRecord.draw440 = drawFlags.m53_draw440;
    freeRecord.arrowsAllocated = drawFlags.m67_arrowsAllocated;
    return 0;
}

static int checkFreeCharacterSwitchArrows(void) {
    static MenuContext_440 arrows;
    menuContext.m440_arrows = &arrows;
    freeRecord.calls = 0;

    drawFlags.m53_draw440 = 1;
    drawFlags.m67_arrowsAllocated = 0;
    freeCharacterSwitchArrows();
    CHECK(freeRecord.calls == 0);
    CHECK(drawFlags.m53_draw440 == 1);
    CHECK(drawFlags.m67_arrowsAllocated == 0);

    drawFlags.m67_arrowsAllocated = 1;
    freeCharacterSwitchArrows();
    CHECK(freeRecord.calls == 1);
    CHECK(freeRecord.ptr == &arrows);
    CHECK(freeRecord.draw440 == 0);
    CHECK(freeRecord.arrowsAllocated == 0);
    CHECK(drawFlags.m53_draw440 == 0);
    CHECK(drawFlags.m67_arrowsAllocated == 0);

    freeCharacterSwitchArrows();
    CHECK(freeRecord.calls == 1);
    CHECK(drawFlags.m53_draw440 == 0);
    CHECK(drawFlags.m67_arrowsAllocated == 0);
    return 0;
}

static int checkStatDigitsColor(void) {
    static const u8 colors[][3] = { { 128, 64, 64 }, { 64, 64, 128 }, { 64, 64, 64 } };
    static const u8 seedColor[] = { 1, 2, 3 };

    for (u8 mode = 0; mode < sizeof(colors) / sizeof(colors[0]); mode++) {
        POLY_FT4 polys[6];
        for (int i = 0; i < 6; i++) {
            polys[i] = (POLY_FT4){ .code = 0x2D, .r0 = 1, .g0 = 2, .b0 = 3 };
        }

        setStatDigitsColor(polys, mode, 2, 1);

        for (int i = 0; i < 6; i++) {
            int tinted = i == 1 || i == 3;
            const u8* expected = tinted ? colors[mode] : seedColor;
            CHECK(polys[i].code == (tinted ? 0x2C : 0x2D));
            CHECK(polys[i].r0 == expected[0]);
            CHECK(polys[i].g0 == expected[1]);
            CHECK(polys[i].b0 == expected[2]);
        }
    }
    return 0;
}

static int checkStatsPolyG4(void) {
    static const u8 colors[][3] = { { 255, 128, 128 }, { 128, 255, 128 }, { 255, 0, 0 }, { 0, 0, 255 } };
    static const u8 seedColor[] = { 1, 2, 3 };
    static const u8 black[] = { 0, 0, 0 };

    for (u8 mode = 0; mode < sizeof(colors) / sizeof(colors[0]); mode++) {
        POLY_G4 polys[3];
        for (int i = 0; i < 3; i++) {
            polys[i] = (POLY_G4){
                .code = 0,
                .r0 = 1, .g0 = 2, .b0 = 3,
                .r1 = 1, .g1 = 2, .b1 = 3,
                .r2 = 1, .g2 = 2, .b2 = 3,
                .r3 = 1, .g3 = 2, .b3 = 3,
            };
        }

        setupStatsPolyG4(polys, mode);

        for (int i = 0; i < 3; i++) {
            const u8* top = i < 2 ? colors[mode] : seedColor;
            const u8* bottom = i < 2 ? black : seedColor;
            CHECK(polys[i].code == (i < 2 ? 0x38 : 0));
            CHECK(polys[i].r0 == top[0]);
            CHECK(polys[i].g0 == top[1]);
            CHECK(polys[i].b0 == top[2]);
            CHECK(polys[i].r1 == top[0]);
            CHECK(polys[i].g1 == top[1]);
            CHECK(polys[i].b1 == top[2]);
            CHECK(polys[i].r2 == bottom[0]);
            CHECK(polys[i].g2 == bottom[1]);
            CHECK(polys[i].b2 == bottom[2]);
            CHECK(polys[i].r3 == bottom[0]);
            CHECK(polys[i].g3 == bottom[1]);
            CHECK(polys[i].b3 == bottom[2]);
        }
    }
    return 0;
}

int main(void) {
    enum { DOWN = 0, UP = 1 };

    CHECK(findNextPartySlot(0, DOWN, 0) == 2); /* skip slot 1 */
    CHECK(findNextPartySlot(2, DOWN, 0) == 0); /* wrap forward */
    CHECK(findNextPartySlot(2, UP, 0) == 0);   /* skip slot 1 */
    CHECK(findNextPartySlot(0, UP, 0) == 2);   /* wrap backward */

    drawFlags.m30_partyMemberId[0] = 0xFF;
    drawFlags.m30_partyMemberId[1] = 2;
    drawFlags.m30_partyMemberId[2] = 0xFF;
    CHECK(findNextPartySlot(1, DOWN, 0) == 1);
    CHECK(findNextPartySlot(1, UP, 0) == 1);

    u16 first[8] = { 1, 2, 3, 4, 5, 6, 50000, 65535 };
    u16 second[8] = { 7, 8, 9, 10, 11, 12, 40000, 65534 };
    CHECK(computeStatsMax(0, first, second) == 50000);

    first[6] = 40000;
    second[6] = 50000;
    CHECK(computeStatsMax(0, first, second) == 50000);

    u16 zeroFirst[7] = { 0 };
    u16 zeroSecond[7] = { 0 };
    CHECK(computeStatsMax(0, zeroFirst, zeroSecond) == 0);

    static const struct {
        u16 value;
        u16 candidate;
        s32 max;
        s32 expected[7];
    } scalingCases[] = {
        { 3, 5, 7, { 3, 5, 2, 26, 17, 2, 0xE3 } },
        { 5, 3, 7, { 5, 3, 2, 45, 17, 3, 0xE5 } },
        { 3, 3, 7, { 3, 3, 0, 26,  0, 2, 0xE3 } },
    };

    for (unsigned i = 0; i < sizeof(scalingCases) / sizeof(scalingCases[0]); i++) {
        scaledStatsVar0 = -1;
        scaledStatsVar1 = -2;
        scaledStatsVar2 = -3;
        scaledStatsVar3 = -4;
        scaledStatsVar4 = -5;
        scaledStatsVar5 = 0xFE;
        scaledStatsVar6 = 0xFF;

        scaleStatsForMax(scalingCases[i].value, scalingCases[i].candidate, scalingCases[i].max);

        const s32* expected = scalingCases[i].expected;
        CHECK(scaledStatsVar0 == expected[0]);
        CHECK(scaledStatsVar1 == expected[1]);
        CHECK(scaledStatsVar2 == expected[2]);
        CHECK(scaledStatsVar3 == expected[3]);
        CHECK(scaledStatsVar4 == expected[4]);
        CHECK(scaledStatsVar5 == expected[5]);
        CHECK(scaledStatsVar6 == expected[6]);
    }

    if (checkStatDigitsColor() || checkStatsPolyG4() || checkFreeCharacterSwitchArrows()) {
        return 1;
    }

    printf("menu item recipient: %d checks passed\n", checks);
    return 0;
}
