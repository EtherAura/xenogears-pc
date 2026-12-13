#include <stdlib.h>
#include <string.h>

#include "battle/battle.h"

void battleUpdateInputs_mode0(u8 arg0);

static sBattleVar1 battle;
static sBattleResultChar windows[3];
sBattleVar1* battleVar1 = &battle;
sBattleResultChar* battleResultCharWindows[3] = { &windows[0], &windows[1], &windows[2] };
BattleBss_800C3EB0 battleBssBlock;
s32 g_playTimeInVsync;
u16 newPadButtonForDialogs;
u16 newPadButtonForField;
u8 battleIsPaused;
u8 battleInputButton;

static int checks;
static int tick;
static int inputReads;
static int expValueCalls;
static int expGainedCalls;
#define CHECK_CONTEXT fprintf(stderr, "battle EXP showEther=%u, tick %d: ", \
                              (unsigned)windows[0].m15F8_showEther, tick + 1)
#include "test/check.h"

static void unexpectedCall(const char* name) {
    CHECK_CONTEXT;
    fprintf(stderr, "unexpected %s\n", name);
    exit(EXIT_FAILURE);
}

s32 isControllerConnected(s32 pad) {
    return 1;
}

s32 getInputOverflowed(void) {
    return 0;
}

void setupResultExpValues(void) {
    expValueCalls++;
}

void setupResultExpGainedValues(void) {
    expGainedCalls++;
}

void resetInputs(void) {
    unexpectedCall(__func__);
}

void pauseMusic(void) {
    unexpectedCall(__func__);
}

void resumeMusic(void) {
    unexpectedCall(__func__);
}

void uploadBuiltinTexture(s32 texture, s32 y) {
    unexpectedCall(__func__);
}

void portYield(void) {
    unexpectedCall(__func__);
}

s32 loadInputFromVSyncBuffer(void) {
    if (inputReads++ != 0) {
        unexpectedCall(__func__);
    }
    newPadButtonForDialogs = tick == 0 ? 0x20 : 0;
    newPadButtonForField = 0;
    return tick == 0;
}

static const s32 initialShown[3][2] = { { 10, 20 }, { 30, 40 }, { 50, 60 } };

static int runScenario(u8 showEther, s32 etherRemaining) {
    static const struct ExpectedTick {
        s32 etherRemaining;
        s32 etherShown;
        u8 expDone;
        u8 etherDone;
        u8 counting;
        int calls;
    } expected[2][3] = {
        [0] = { /* Ether hidden */
            { 2, 21, 0, 0, 1, 1 },
            { 1, 22, 1, 0, 0, 1 },
            { 1, 22, 1, 0, 0, 1 },
        },
        [1] = { /* Ether shown */
            { 1, 21, 0, 0, 1, 1 },
            { 0, 22, 1, 0, 1, 2 },
            { 0, 22, 1, 1, 0, 2 },
        },
    };
    static const u8 buttons[] = { 4, 255, 255 };

    memset(&battle, 0, sizeof(battle));
    memset(windows, 0, sizeof(windows));
    memset(&battleBssBlock, 0, sizeof(battleBssBlock));
    g_playTimeInVsync = 0;
    newPadButtonForDialogs = 0;
    newPadButtonForField = 0;
    battleIsPaused = 0;
    battleInputButton = 7;
    expValueCalls = 0;
    expGainedCalls = 0;

    battle.mA0_drawResultCharacterWindows = 1;
    windows[0].m15F8_showEther = showEther;
    windows[0].m15F9_isCountingExp = 1;
    battleBssBlock.m9E20_experienceToAdd[0][0] = 1;
    battleBssBlock.m9E20_experienceToAdd[0][1] = etherRemaining;
    memcpy(battleBssBlock.m9E08_shownExperience, initialShown, sizeof(initialShown));

    for (tick = 0; tick < 3; tick++) {
        const struct ExpectedTick* result = &expected[showEther][tick];
        inputReads = 0;
        battleUpdateInputs_mode0(0);

        CHECK(inputReads == 1);
        CHECK(battleInputButton == buttons[tick]);
        CHECK(battleBssBlock.m9E20_experienceToAdd[0][0] == 0);
        CHECK(battleBssBlock.m9E20_experienceToAdd[0][1] == result->etherRemaining);
        CHECK(battleBssBlock.m9E08_shownExperience[0][0] == 11);
        CHECK(battleBssBlock.m9E08_shownExperience[0][1] == result->etherShown);
        CHECK(windows[0].m15FA_expCountDone == result->expDone);
        CHECK(windows[0].m15FB_etherExpCountDone == result->etherDone);
        CHECK(windows[0].m15F9_isCountingExp == result->counting);
        CHECK(expValueCalls == result->calls);
        CHECK(expGainedCalls == result->calls);

        for (int slot = 1; slot < 3; slot++) {
            CHECK(battleBssBlock.m9E20_experienceToAdd[slot][0] == 0);
            CHECK(battleBssBlock.m9E20_experienceToAdd[slot][1] == 0);
            CHECK(battleBssBlock.m9E08_shownExperience[slot][0] == initialShown[slot][0]);
            CHECK(battleBssBlock.m9E08_shownExperience[slot][1] == initialShown[slot][1]);
            CHECK(windows[slot].m15FA_expCountDone == 1);
            CHECK(windows[slot].m15FB_etherExpCountDone == 1);
        }
    }
    return 0;
}

int main(void) {
    if (runScenario(1, 2) || runScenario(0, 3)) {
        return EXIT_FAILURE;
    }
    printf("battle EXP tick: %d checks passed\n", checks);
    return 0;
}
