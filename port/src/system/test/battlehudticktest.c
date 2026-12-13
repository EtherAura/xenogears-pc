#include "battle/battle.h"
#include "pc_arena.h"

void battleUpdateInputs_mode1(u8 arg);

static sBattleVar0 hud = {
    .m6410_highlightLevel = 124,
    .m6415_drawHighlight = 1,
    .m6416_highlightFadingOut = 0,
};
static sBattleVar1 timeBar = {
    .mA9_timeBarNumMoveSteps = 250,
    .mAB_timeBarNumAnimationSteps = 255,
};
sBattleVar0* battleVar0 = &hud;
sBattleVar1* battleVar1 = &timeBar;
u8 battleTimeEnabled;
u8 battleMenuScrollRequest;
s32 battleMenuScrollOffset = 10;

static int timeCalls;
static int inputCalls;
static u8 inputArg = 0xff;
static int chiCalls;
static int mirrorCalls;

void battleTimeProgress(void) {
    timeCalls++;
}

void battleHandleInput(u8 arg) {
    inputCalls++;
    inputArg = arg;
}

void battleChiMenuTextScrollTick(void) {
    chiCalls++;
}

void pcVersusViewTick(void) {
    mirrorCalls++;
}

static int checks;
#define CHECK_CONTEXT fprintf(stderr, "scroll request %u: ", (unsigned)battleMenuScrollRequest)
#include "test/check.h"

int main(void) {
    static const struct {
        u8 request;
        s32 offset;
        u8 moveSteps;
        u8 animationSteps;
        s32 highlightLevel;
        u8 fadingOut;
    } cases[] = {
        { 1, 11,  0, 0, 128, 0 },
        { 3, 12,  6, 1, 124, 1 },
        { 2, 11, 12, 2,   0, 1 },
        { 4, 10, 18, 3,   4, 0 },
        { 0, 10, 24, 4,   4, 0 },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        battleMenuScrollRequest = cases[i].request;
        battleTimeEnabled = i == 0;
        if (battleMenuScrollRequest == 2) {
            hud.m6410_highlightLevel = 4;
            hud.m6416_highlightFadingOut = 1;
        }
        if (battleMenuScrollRequest == 0) {
            hud.m6415_drawHighlight = 0;
        }

        battleUpdateInputs_mode1(i != 0);

        CHECK(battleMenuScrollOffset == cases[i].offset);
        CHECK(timeBar.mA9_timeBarNumMoveSteps == cases[i].moveSteps);
        CHECK(timeBar.mAB_timeBarNumAnimationSteps == cases[i].animationSteps);
        CHECK(hud.m6410_highlightLevel == cases[i].highlightLevel);
        CHECK(hud.m6416_highlightFadingOut == cases[i].fadingOut);
        CHECK(timeCalls == 1);
        CHECK(inputCalls == 1);
        CHECK(inputArg == 0);
        CHECK(chiCalls == (int)i + 1);
        CHECK(mirrorCalls == (int)i + 1);
    }

    printf("battle HUD tick: %d checks passed\n", checks);
    return 0;
}
