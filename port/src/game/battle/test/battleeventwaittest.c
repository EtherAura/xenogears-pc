#include <stdlib.h>

#include "battle/battle.h"

void battleUpdateInputs_mode2(u8 arg0);

static sBattleVar1 battle = { .mCF_isWaitingForInput = 0 };
static sBattleRunningVar0 event;
static s32 dtlState = -1;
sBattleVar1* battleVar1 = &battle;
sBattleRunningVar0* battleEventVar0 = &event;
s32* pRunningOnDTL = &dtlState;
s32 g_playTimeInVsync;
u16 newPadButtonForDialogs;
u16 newPadButtonForField;
u8 battleIsPaused = 0;
u8 battleTimeEnabled = 0;
u8 battleInputButton = 7;
u8 battleRunningVar1[1] = { 0 };

static int checks;
static int tick;
static int slot;
static int inputReads;
static int chiTicks;
#define CHECK_CONTEXT fprintf(stderr, "battle event tick %d, slot %d: ", tick + 1, slot)
#include "test/check.h"

static void unexpectedCall(const char* name) {
    fprintf(stderr, "battle event tick %d: unexpected %s\n", tick + 1, name);
    exit(EXIT_FAILURE);
}

s32 isControllerConnected(s32 pad) {
    return 1;
}

s32 getInputOverflowed(void) {
    return 0;
}

void battleChiMenuTextScrollTick(void) {
    chiTicks++;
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
    static const u16 dialogScript[] = { 0, 0, 0x20 }; /* EOF, EOF, Confirm */

    if (inputReads != tick || inputReads >= (int)(sizeof(dialogScript) / sizeof(dialogScript[0]))) {
        unexpectedCall(__func__);
    }
    newPadButtonForDialogs = dialogScript[inputReads++];
    newPadButtonForField = 0;
    return newPadButtonForDialogs != 0;
}

int main(void) {
    static const u8 waiting[16] = { [0] = 1, [1] = 1, [2] = 1, [15] = 1 };
    static const struct {
        u8 eventPoly;
        u8 button;
        s16 timers[16];
    } expected[] = {
        { 0, 255, { [0] = 2, [1] = 1, [3] = 7, [15] = 3 } },
        { 1, 255, { [0] = 1, [3] = 7, [15] = 2 } },
        { 1,   4, { [3] = 7, [15] = 1 } },
    };

    for (slot = 0; slot < 16; slot++) {
        event.m0_scriptEntities[slot].m28_isWaiting = waiting[slot];
        event.m0_scriptEntities[slot].m26_waitTimer = expected[0].timers[slot];
    }

    for (tick = 0; tick < (int)(sizeof(expected) / sizeof(expected[0])); tick++) {
        battle.mCA_battleEventPoly = expected[tick].eventPoly;
        battleUpdateInputs_mode2(0);

        slot = -1;
        CHECK(inputReads == tick + 1);
        CHECK(chiTicks == tick + 1);
        CHECK(battleInputButton == expected[tick].button);
        for (slot = 0; slot < 16; slot++) {
            CHECK(event.m0_scriptEntities[slot].m26_waitTimer == expected[tick].timers[slot]);
            CHECK(event.m0_scriptEntities[slot].m28_isWaiting == waiting[slot]);
        }
    }

    printf("battle event wait timers: %d checks passed\n", checks);
    return 0;
}
