/* A minigame match for two players gives pad 2 a player of its own from the
 * moment it is asked until it returns (system/arena.c pcArenaPad2Playing:
 * pad.c then keeps each controller on its pad instead of moving the one played
 * last to pad 1). */
#include <stdint.h>
#include <stdio.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "pc_minigame.h"

#include "../arena.h"
#include "../minigame.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

GameState gameState;
int pcWideView;
static int returns;

/* A local match can start, with no other session or start options. */
int pcArenaSession(void) { return PC_ARENA_IDLE; }
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table; (void)config; return 0; }
int portGameMode(void) { return 1; }
int pcPhotoDrawing(void) { return 0; }
int netplayActive(void) { return 0; }
uint32_t hwVSyncCount(void) { return 0; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) { (void)key; return def; }
int settingsBool(const char* key, int def) { (void)key; return def; }

/* Boot and return are deferred by the real save-state dispatcher. */
int stateRestartAvailable(const char** why) { (void)why; return 1; }
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) { (void)keep; (void)entry; }
void stateRequestReturn(void) { returns++; }

/* The drive: the disc in it, and whether the other disc's image is known. */
static int discIn = 1;
static int otherKnown;
int cdBootDiscNumber(void) { return discIn; }
int cdSwapOtherNumber(void) { return 3 - discIn; }
const char* cdSwapPath(int which) { return which == 0 || otherKnown ? "image" : NULL; }

int main(void) {
    CHECK(pcArenaPad2Playing() == 0);
    /* a minigame whose field is disc 1's alone needs that disc: in the drive, or its image known; without it
     * the match is not asked (from disc 2 the field is a placeholder) */
    CHECK(pcArenaMinigameReady(MINIGAME_RPS) == 1);
    discIn = 2;
    CHECK(pcArenaMinigameReady(MINIGAME_CARDS) == 1 && pcArenaMinigameReady(MINIGAME_RPS) == 0 &&
          pcArenaMinigameReady(MINIGAME_METRONOME) == 0 && pcArenaMinigameReady(MINIGAME_POP) == 0 &&
          pcArenaMinigameReady(MINIGAME_BALLOONS) == 0);
    CHECK(!pcArenaMatchStart(ARENA_MATCH_MINIGAME, MINIGAME_RPS, pcMinigameTerms(MINIGAME_RPS, 0, 1), NULL, 1));
    CHECK(pcArenaMatchPhase(NULL) == ARENA_PHASE_IDLE);
    otherKnown = 1;
    CHECK(pcArenaMinigameReady(MINIGAME_RPS) == 1 && pcArenaMinigameReady(MINIGAME_BALLOONS) == 1);
    discIn = 1;
    otherKnown = 0;
    /* terms that are no match's are refused */
    CHECK(!pcArenaMatchStart(ARENA_MATCH_MINIGAME, MINIGAME_CARDS, 0x25, NULL, 1));
    CHECK(pcArenaPad2Playing() == 0);
    CHECK(pcArenaMatchStart(ARENA_MATCH_MINIGAME, MINIGAME_CARDS, pcMinigameTerms(MINIGAME_CARDS, 2, 2), NULL, 1));
    CHECK(pcArenaPad2Playing() == 1);
    /* (the game's side sees the match once it is on, after the soft reset) */
    CHECK(pcMinigameMatch(NULL) == -1);
    pcArenaMatchQuit();
    CHECK(returns == 1);
    CHECK(pcArenaPad2Playing() == 0);

    return failures != 0;
}
