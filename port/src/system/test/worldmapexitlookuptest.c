#include "worldmap/worldmap.h"

s16 worldmapExitVar0, worldmapExitVar1;
sWorldmapExitDef** worldmapExitsDefs;
sWorldmapExitDef* worldmapCurrentExit;

s32 setupWorldmapExits(VECTOR* pos, s32 set);
s32 findWorldmapExitOfType(VECTOR* pos, s32 set, s32 type);

static sWorldmapExitDef* const noExit = (sWorldmapExitDef*)-1;
static int checks;
static const char* caseName;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", caseName)
#include "test/check.h"

static void resetSelection(void) {
    worldmapCurrentExit = NULL;
    worldmapExitVar0 = worldmapExitVar1 = -1;
}

int main(void) {
    sWorldmapExitDef groundRows[] = {
        { .m0_X = 10, .m2_Y = 20, .m4_width = 6, .m6_height = 8,
          .m8_destinationField = 101, .mC_newWorldmapMode = 2 },
        { .m0_X = 13, .m2_Y = 24, .m4_width = 3, .m6_height = 4,
          .m8_destinationField = 102, .mC_newWorldmapMode = 3, .mE_type = 1 },
        { .m0_X = 30, .m2_Y = 40, .m4_width = 4, .m6_height = 4,
          .m8_destinationField = 103, .mC_newWorldmapMode = 5, .mE_type = 4 },
        { .m8_destinationField = -1 },
    };
    sWorldmapExitDef handoffRows[] = {
        { .m0_X = 50, .m2_Y = 60, .m4_width = 8, .m6_height = 8,
          .m8_destinationField = 104, .mE_type = 2 },
        { .m0_X = 53, .m2_Y = 63, .m4_width = 4, .m6_height = 4,
          .m8_destinationField = 105, .mE_type = 3 },
        { .m8_destinationField = -1 },
    };
    sWorldmapExitDef emptyRows[] = { { .m8_destinationField = -1 } };
    sWorldmapExitDef* groups[] = { groundRows, emptyRows, emptyRows, handoffRows };
    const struct {
        const char* name;
        s32 x, z;
        const sWorldmapExitDef* selected;
        s16 exitIndex, infoIndex;
    } groundCases[] = {
        { "inclusive maximum X", 16, 22, &groundRows[0], 2, -1 },
        { "inclusive maximum Z", 12, 28, &groundRows[0], 2, -1 },
        { "overlap selects first row", 14, 25, &groundRows[0], 2, -1 },
        { "type-4 info only", 32, 42, noExit, -1, 5 },
    };
    VECTOR outside = { .vx = 17 << 12, .vz = 25 << 12 };
    worldmapExitsDefs = groups;

    for (size_t i = 0; i < sizeof(groundCases) / sizeof(groundCases[0]); ++i) {
        VECTOR pos = { .vx = groundCases[i].x << 12, .vz = groundCases[i].z << 12 };

        caseName = groundCases[i].name;
        resetSelection();
        CHECK(setupWorldmapExits(&pos, 0) == 1);
        CHECK(worldmapCurrentExit == groundCases[i].selected);
        CHECK(worldmapExitVar0 == groundCases[i].exitIndex);
        CHECK(worldmapExitVar1 == groundCases[i].infoIndex);

        CHECK(setupWorldmapExits(&outside, 0) == 0);
        CHECK(worldmapCurrentExit == noExit);
        CHECK(worldmapExitVar0 == -1);
        CHECK(worldmapExitVar1 == -1);
    }

    VECTOR handoffHit = { .vx = 55 << 12, .vz = 65 << 12 };
    VECTOR handoffMiss = { .vx = 52 << 12, .vz = 65 << 12 };
    caseName = "group-3 type filter";
    resetSelection();
    CHECK(findWorldmapExitOfType(&handoffHit, 3, 3) == 1);
    CHECK(worldmapCurrentExit == &handoffRows[1]);
    CHECK(findWorldmapExitOfType(&handoffMiss, 3, 3) == 0);
    CHECK(worldmapCurrentExit == &handoffRows[1]);

    printf("world-map exit lookup: %d checks passed\n", checks);
    return 0;
}
