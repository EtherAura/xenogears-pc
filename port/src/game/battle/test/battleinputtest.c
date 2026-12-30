/* The real battle input loop, with one buffered sample. Check that L2 is
 * removed after choosing whose controller owns the menu, before any sound. */
#include "battle/battle.h"
#include "main/debug_font.h"
#include "pc_arena.h"
#include "pc_camera.h"
#include "system/settings.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

void battleHandleInput(u8 arg);
static s32 retail = -1;
static sBattleVar2 var2;
sBattleVar2* battleVar2 = &var2;
BattleBss_800CCCE8 battleEntities;
sApStruct apConfigArray[11];
u8 battleRunningVar1[1], battleInputButton, battleIsPaused, battleTimeEnabled;
u8 previousNewBattleInputButton[2], battleDebugFontInitialized, battleDebugDisplay;
s32 g_playTimeInVsync, *pRunningOnDTL = &retail;
u16 newPadButtonForField, newPadButtonForField2, newPadButtonForDialogs, newPadButtonForDialogs2;

static int pad2, pending, sound, connected = 1, com;
int pcVersusMirrorPad2(void) { return pad2 == 1; }
int pcVersusEnemyItemPad2(void) { return pad2 == 2; }
int pcPartyTurnPad2(void) { return 0; }
int pcComTurnOn(void) { return com; }
u8 pcComBattleButton(u8 b) { return b; }
s32 isControllerConnected(s32 port) { return port == 0 || connected; }
s32 getInputOverflowed(void) { return 0; }
s32 loadInputFromVSyncBuffer(void) { return pending-- > 0; }
void battleSoundEffect2(u8 id) { sound = id; }
void resetInputs(void) {}
void resumeMusic(void) {}
void pauseMusic(void) {}
void portYield(void) {}
void uploadBuiltinTexture(s32 x, s32 y) {}
void setDebugFontBuffer(sptr v) {}
struct DebugFont* initDebugFont(s32 x, s32 y, s32 w, s32 h, s32 size, u32 flags,
                               s32 tx, s32 ty, s32 cx, s32 cy, u8* font) { return NULL; }

static int press(u16 buttons) {
    newPadButtonForDialogs = pad2 ? 0x20 : buttons;
    newPadButtonForDialogs2 = pad2 ? buttons : 0x20;
    pending = 1;
    sound = 0;
    battleHandleInput(0);
    return battleInputButton;
}

int main(void) {
    CHECK(!testSetEnv("XG_SETTINGS", "none"));
    for (pad2 = 0; pad2 <= 2; pad2++) {
        settingsSetInt("battle_camera", 1);
        CHECK(press(1) == 8 && sound == 0);
        CHECK(press(0x41) == 5 && sound == 0x4E && newPadButtonForDialogs == 0x40);
        settingsSetInt("battle_camera", 0);
        CHECK(press(1) == 0xC);
#if VERSION_JP
        CHECK(sound == 0x4D);
#else
        CHECK(sound == 0);
#endif
        CHECK(press(0x41) == 5 && sound == 0x4E && newPadButtonForDialogs == 0x41);
    }
    /* Losing player 2's pad in an enemy's Item list, including the list
     * reopened by a cancelled target. No button or sound from player 1. */
    pad2 = 2;
    connected = 0;
    CHECK(press(0) == 5 && sound == 0);
    battleHandleInput(0); /* no buffered sample */
    CHECK(battleInputButton == 5);
    var2.m2DB_turnEnded = 1;
    CHECK(press(0) == 0xFF);
    var2.m2DB_turnEnded = 0;
    com = 1;
    CHECK(press(0) == 8);
    com = 0;
    pad2 = 0;
    CHECK(press(0) == 8);
    pad2 = 2;
    connected = 1;
    CHECK(press(0x20) == 4);
    printf("battle menu input: %d checks passed\n", checks);
    return 0;
}
