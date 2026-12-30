/* The real battle input and party command loop marker, with buffered pad samples. */
#include <stdlib.h>
#include <string.h>
#include "battle/battle.h"
#include "main/debug_font.h"
#include "pc_arena.h"
#include "pc_camera.h"
#include "pc_gameplay.h"
#include "pc_partylead.h"

static int checks;
#include "test/check.h"

#ifndef _WIN32
void battleHandleInput(u8 arg);
static s32 retail = -1;
static sBattleVar2 var2;
sBattleVar2* battleVar2 = &var2;
BattleBss_800CCCE8 battleEntities;
sApStruct apConfigArray[11];
u8 battleRunningVar1[1], battleInputButton, battleIsPaused, battleTimeEnabled = 1;
u8 previousNewBattleInputButton[2], battleDebugFontInitialized, battleDebugDisplay;
s32 g_playTimeInVsync, *pRunningOnDTL = &retail;
u16 newPadButtonForField, newPadButtonForField2, newPadButtonForDialogs, newPadButtonForDialogs2;

static int session, mirror, connected = 1, pauses, resumes;
int pcVersusSession(void) { return session; }
int pcVersusMirrorPad2(void) { return mirror; }
int pcGauntletState(void) { return 0; }
int pcComTurnOn(void) { return 0; }
u8 pcComBattleButton(u8 b) { return b; }
u16 pcBattleCameraButtons(u16 pressed) { return pressed; }
s32 isControllerConnected(s32 port) { return port == 0 || (port == 1 && connected); }
s32 getInputOverflowed(void) { return 0; }
void battleSoundEffect2(u8 id) {}
void resetInputs(void) {}
void resumeMusic(void) { resumes++; }
void pauseMusic(void) { pauses++; }
void uploadBuiltinTexture(s32 x, s32 y) {}
void setDebugFontBuffer(sptr v) {}
struct DebugFont* initDebugFont(s32 x, s32 y, s32 w, s32 h, s32 size, u32 flags,
                               s32 tx, s32 ty, s32 cx, s32 cy, u8* font) { return NULL; }

typedef struct {
    u16 field, dialogs, field2, dialogs2;
    int pad2;
} Sample;
static const Sample* next;
static int remaining;

s32 loadInputFromVSyncBuffer(void) {
    if (!remaining) return 0;
    newPadButtonForField = next->field;
    newPadButtonForDialogs = next->dialogs;
    newPadButtonForField2 = next->field2;
    newPadButtonForDialogs2 = next->dialogs2;
    connected = next->pad2;
    next++;
    remaining--;
    return 1;
}

void portYield(void) {
    if (!remaining) {
        fprintf(stderr, "battle still paused after the last sample\n");
        exit(1);
    }
}

static int input(const Sample* samples, int count) {
    next = samples;
    remaining = count;
    battleHandleInput(0);
    return battleInputButton;
}

static int press(u16 field, u16 dialogs, u16 field2, u16 dialogs2) {
    Sample sample = {field, dialogs, field2, dialogs2, connected};
    return input(&sample, 1);
}

static int player1(void) {
    CHECK(!pcPartyTurnPad2() && !pcVersusChoosing());
    CHECK(press(0x2004, 0x820, 0x4008, 0x40) == 0);
    CHECK(newPadButtonForField == 0x2004 && newPadButtonForDialogs == 0x820);
    CHECK(newPadButtonForField2 == 0x4008 && newPadButtonForDialogs2 == 0x40);
    return 0;
}

static int player2(void) {
    static const u16 buttons[] = {0x20, 0x40, 0x80, 0x10}; /* confirm, cancel, other attacks */
    static const Sample pause[] = {
        {0, 0x800, 0, 0, 1}, {0, 0, 0, 0x800, 1}, {0, 0x800, 0, 0, 1}
    };
    static const Sample unplug[] = {
        {0, 0x20, 0, 0, 1}, {0, 0x40, 0, 0x20, 0}
    };
    CHECK(pcPartyTurnPad2() && pcVersusChoosing());
    CHECK(press(0x2000, 0, 0, 0) == 8);
    CHECK(press(0, 0, 0x2000, 0) == 0);
    /* Only the newly pressed word splits Start from the other buttons. */
    CHECK(press(0x2004, 0x820, 0x4808, 0x40) == 1);
    CHECK(newPadButtonForField == 0x4808 && newPadButtonForDialogs == 0x840);
    for (int i = 0; i < 4; i++) {
        CHECK(press(0, buttons[i], 0, 0) == 8);
        CHECK(press(0, 0, 0, buttons[i]) == 4 + i);
    }
    CHECK(press(0, 0, 0, 0x800) == 8 && pauses == 0);
    CHECK(input(pause, 3) == 0xE && remaining == 0);
    CHECK(pauses == 1 && resumes == 1 && !battleIsPaused);

    /* Disconnect between reads of one call. The next press is player 1's. */
    CHECK(input(unplug, 2) == 5 && remaining == 0);
    if (player1()) return 1;
    connected = 1;
    CHECK(press(0x2000, 0x20, 0, 0x840) == 5);
    CHECK(newPadButtonForField == 0 && newPadButtonForDialogs == 0x40);
    CHECK(pcVersusChoosing());
    return 0;
}
#endif

int main(int argc, char** argv) {
#ifndef _WIN32
    int enabled = argc == 1;
    CHECK(enabled || (argc == 2 && strcmp(argv[1], "unset") == 0));
    CHECK(enabled ? setenv("XG_PARTY_LEAD", "y2y", 1) == 0 : unsetenv("XG_PARTY_LEAD") == 0);
    for (int place = 0; place < 3; place++) {
        var2.m2D3_currentEntityTurn = place;
        pcVersusPartySelection(1);
        CHECK(pcPartyTurnPlace() == place);
        if (enabled && place == 1) {
            connected = 0;
            CHECK(pcPartyPad2Playing());
            if (player1()) return 1;
            connected = 1;
            if (player2()) return 1;
        } else if (player1()) return 1;
        pcVersusPartySelection(0);
        CHECK(pcPartyTurnPlace() == -1);
        if (player1()) return 1; /* the slot is still set between turns */
    }

    var2.m2D3_currentEntityTurn = 1;
    pcVersusPartySelection(2);
    CHECK(pcPartyTurnPlace() == -1 && !pcPartyTurnPad2());
    session = PC_VERSUS_IN;
    pcVersusPartySelection(1);
    CHECK(pcPartyTurnPlace() == -1);
    if (player1()) return 1;
    pcVersusPartySelection(2);
    mirror = 1;
    CHECK(pcVersusChoosing());
    CHECK(press(0x2004, 0x20, 0x4008, 0x840) == 1);
    CHECK(newPadButtonForField == 0x4008 && newPadButtonForDialogs == 0x840);
    /* The second party's native lists and targets back out on their own.
     * Player 1 can resume if the other controller goes away during pause. */
    connected = 0;
    CHECK(press(0, 0x20, 0, 0) == 5);
    CHECK(input(NULL, 0) == 5);
    static const Sample lostOnPause[] = {
        {0, 0, 0, 0x800, 1}, {0, 0x800, 0, 0, 0}
    };
    CHECK(input(lostOnPause, 2) == 5 && !battleIsPaused && remaining == 0);
    connected = 1;
    CHECK(press(0, 0, 0, 0x20) == 4);
#endif
    printf("party input: %d checks passed\n", checks);
    return 0;
}
