/* Visits before and after the first save, an older save of that same game,
 * another game and a save without an ID. No real memory card or settings. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "extras/save_vars.h"
#include "main/game_state.h"
#include "pc_gameid.h"
#include "system/gameid.h"
#include "system/savestate.h"

static int checks;
#include "test/check.h"

GameState gameState;
s32 fieldMapNumber, g_playTimeInVsync;
static int mode = 1, kept, match, gauntlet, replay, missing, loadingFile;
static uint8_t block[8192];
static char settings[4096];
const char* settingsPath(void) { return settings; }
int stateKept(void) { return kept; }
int stateLoadingFile(void) { return loadingFile; }
int pcArenaGameLoaded(void) { return 1; }
int pcArenaMatchOn(void) { return match; }
int pcGauntletLaunchActive(void) { return gauntlet; }
int portSceneReplayActive(void) { return replay; }
int portGameMode(void) { return mode; }
const uint8_t* cardGameSaveBlock(const CardGameSave* save) { return missing ? NULL : block; }
int xgStateLoading(const XgState* s) { return 1; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {}

static void enter(int room, int time) {
    g_playTimeInVsync = time;
    fieldMapNumber = gameState.m231A_fieldID = room;
    xgVisitField();
}

int main(int argc, char** argv) {
    CHECK(argc == 2 && snprintf(settings, sizeof settings, "%s/settings.ini", argv[1]) < (int)sizeof settings);
    uint8_t rooms[730];
    CardGameSave card = {0};
    uint8_t* field = block + CARD_SAVE_AT(offsetof(GameState, m231A_fieldID));
    pcGameIdNewGame();
    enter(1, 0);
    enter(0xC011, 30);
    gameIdStateIo(NULL); /* a rewind within the fresh game */
    enter(22, 40);
    xgSaveVisited(NULL, rooms);
    CHECK(rooms[1] && rooms[17] && rooms[22]);
    pcGameIdSaveTail(block + CARD_SAVE_DATA);
    card.id = portGameId();
    CHECK(card.id != 0);
    card.playTime = 40;
    field[0] = 22;
    enter(47, 80);
    xgSaveVisited(&card, rooms);
    CHECK(rooms[1] && rooms[17] && rooms[22] && !rooms[47]);
    xgSaveVisited(NULL, rooms);
    CHECK(rooms[47]);
    pcGameIdNewGame();
    enter(59, 120);
    xgSaveVisited(NULL, rooms);
    CHECK(!rooms[1] && !rooms[17] && !rooms[47] && rooms[59]);
    xgSaveVisited(&card, rooms); /* first game's file, no longer in memory */
    CHECK(rooms[1] && rooms[17] && rooms[22] && !rooms[47] && !rooms[59]);
    card.playTime = 81;
    xgSaveVisited(&card, rooms);
    CHECK(rooms[47]);
    pcGameIdLoadTail(block + CARD_SAVE_DATA);
    enter(60, 100);
    xgSaveVisited(NULL, rooms);
    CHECK(rooms[47] && rooms[60] && !rooms[59]);
    kept = 1;
    pcGameIdNewGame(); /* arena has parked the story */
    kept = 0;
    match = 1;
    enter(61, 110);
    match = 0;
    gauntlet = 1;
    enter(62, 111);
    gauntlet = 0;
    replay = 1;
    enter(63, 112);
    replay = 0;
    mode = 3;
    enter(64, 113);
    mode = 1;
    enter(490, 114);
    enter(730, 115);
    enter(0x400, 116);
    gameState.m231A_fieldID = 65;
    xgVisitField(); /* the previous field is still loaded */
    mode = 3;
    xgSaveVisited(NULL, rooms);
    CHECK(rooms[60] && !rooms[61] && !rooms[62] && !rooms[63] && !rooms[64] && !rooms[65] && !rooms[490]);

    card.id = 0;
    field[0] = 0xA2;
    field[1] = 0xC1;
    xgSaveVisited(&card, rooms);
    CHECK(rooms[418] && !rooms[1] && !rooms[47]);
    field[1] = 4; /* a world map save */
    xgSaveVisited(&card, rooms);
    CHECK(!rooms[418]);
    field[1] = 0;
    missing = 1;
    xgSaveVisited(&card, rooms);
    for (int i = 0; i < 730; ++i) CHECK(!rooms[i]);
    memset(block, 0, sizeof block);
    pcGameIdLoadTail(block + CARD_SAVE_DATA);
    mode = 1;
    enter(67, 120);
    pcGameIdLoadTail(block + CARD_SAVE_DATA); /* unrelated legacy save */
    enter(68, 150);
    xgSaveVisited(NULL, rooms);
    CHECK(!rooms[67] && rooms[68] && !rooms[60]);
    loadingFile = 1;
    gameIdStateIo(NULL); /* another game without an ID, loaded from a slot */
    loadingFile = 0;
    enter(69, 160);
    xgSaveVisited(NULL, rooms);
    CHECK(!rooms[67] && !rooms[68] && rooms[69]);
    printf("visits: %d checks passed\n", checks);
    return 0;
}
