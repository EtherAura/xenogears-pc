#include <stdlib.h>
#include "worldmap/worldmap.h"

u16 worldmapInput1_0, worldmapInput2_0;
u8 adjustLocationAfterCollisionVar0;
s16 worldmapExitVar0, worldmapExitVar1;
s32 worldmapExitVar2;
s32 worldmapGearToggleHeld, worldmapGearTogglePrevHeld, worldmapGearTogglePressed;
SVECTOR worldmapRotation;
sWorldmapExitDef** worldmapExitsDefs;
sWorldmapExitDef* worldmapCurrentExit;

s32 setupWorldmapExits(VECTOR* pos, s32 set);
s32 worldmapUpdatePlayerControls(sWorldmapStateEntry* player);
s32 worldmapUpdatePlayerGearsControls(sWorldmapStateEntry* player);

/* Movement is neutral in every case. */
s32 pcWorldWalkAngle(u16 held, s32 yaw, s32 direction) { abort(); }
s32 getAngleCos(s32 angle) { abort(); }
s32 getAngleSin(s32 angle) { abort(); }

/* Enhanced controls run the same cases on a regular tick. */
s32 pcWm60OffTick(void) { return 0; }
s16 pcFirstPersonMovementHeading(s16 heading) { abort(); }

static int checks;
static const char* pathName;
static const char* caseName;
#define CHECK_CONTEXT fprintf(stderr, "%s, %s: ", pathName, caseName)
#include "test/check.h"

int main(void) {
    static const struct {
        const char* name;
        s32 (*update)(sWorldmapStateEntry*);
        s32 automaticEntry;
    } paths[] = {
        { "on foot", worldmapUpdatePlayerControls, 1 },
        { "Gear", worldmapUpdatePlayerGearsControls, 0 },
    };
    const sWorldmapExitDef* const noExit = (sWorldmapExitDef*)-1;

    for (size_t path = 0; path < sizeof(paths) / sizeof(paths[0]); ++path) {
        sWorldmapExitDef rows[] = {
            { .m0_X = 1, .m8_destinationField = 10, .mC_newWorldmapMode = 2 },
            { .m0_X = 2, .m8_destinationField = 11, .mC_newWorldmapMode = 3, .mE_type = 4 },
            { .m0_X = 3, .m8_destinationField = 12, .mC_newWorldmapMode = 4, .mE_type = 1 },
            { .m8_destinationField = -1 },
        };
        sWorldmapExitDef* exitSets[] = { rows };
        const struct {
            const char* name;
            s32 x;
            u16 pressed;
            u8 collisionAction;
            s32 hit;
            s16 exitText;
            s16 infoText;
            const sWorldmapExitDef* selected;
            s32 result;
        } cases[] = {
            { "enter ordinary exit", 1, 0x20, 0, 1, 2, -1, &rows[0], 1 },
            { "enter with no exit", 0, 0x20, 0, 0, -1, -1, noExit, 0 },
            { "enter at info hit", 2, 0x20, 0, 1, -1, 3, noExit, 0 },
            { "collision action at ordinary exit", 1, 0x20, 1, 1, 2, -1, &rows[0], 3 },
            { "menu at ordinary exit", 1, 0x10, 0, 1, 2, -1, &rows[0], 0 },
            { "type-1 exit without input", 3, 0, 0, 1, 4, -1, &rows[2], paths[path].automaticEntry },
        };

        pathName = paths[path].name;
        worldmapExitsDefs = exitSets;
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            sWorldmapStateEntry player = {0};
            VECTOR position = { .vx = cases[i].x << 12 };

            caseName = cases[i].name;
            worldmapInput1_0 = 0;
            worldmapInput2_0 = cases[i].pressed;
            adjustLocationAfterCollisionVar0 = cases[i].collisionAction;
            worldmapGearToggleHeld = worldmapGearTogglePrevHeld = worldmapGearTogglePressed = 0;
            worldmapCurrentExit = NULL;
            worldmapExitVar0 = worldmapExitVar1 = -1;
            worldmapExitVar2 = 0;

            CHECK(setupWorldmapExits(&position, 0) == cases[i].hit);
            CHECK(worldmapExitVar0 == cases[i].exitText);
            CHECK(worldmapExitVar1 == cases[i].infoText);
            CHECK(worldmapCurrentExit == cases[i].selected);

            const s32 menuRequest = worldmapExitVar2;
            CHECK(paths[path].update(&player) == cases[i].result);
            CHECK(worldmapCurrentExit == cases[i].selected);
            CHECK(worldmapExitVar2 == menuRequest);
        }
    }
    printf("world-map entry input: %d checks passed\n", checks);
    return 0;
}
