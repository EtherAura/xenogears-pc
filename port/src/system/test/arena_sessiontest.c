/* An online session's minigame (system/arena.c pcArenaSessionMinigame): while the session is on, the
 * game's side sees the match with the session's terms, pad 2 has its player, the boot shows no logo and
 * holds no picture, and each boot writes the minigame's start with no kept game. Outside a session none of
 * it holds. Then a local Battling match's mode (pcArenaBattlingModeAsked): given once for each start, and
 * gone when the match is left before Battling asked for it. */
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
static int online;

int pcArenaStartState(void); /* system/arena.c: options.c's portStartState asks it */
int pcArenaBattleIntroHidden(void); /* ... and the presenter (gpu/vk_present.c) this */

/* What a match's start writes besides the game state: Battling's entry bytes, the start's music, and the columns of
 * VRAM its field's first picture reads (gpu/test/widestarttest.c checks those). */
u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
u8 battlingEntryWinsNeeded, battlingEntryComLevel;
void portStartKeepMusic(int music) { (void)music; }
void ClearImage(RECT* rect, s32 r, s32 g, s32 b) { (void)rect; (void)r; (void)g; (void)b; }

int netplayActive(void) { return online; }
int pcArenaSession(void) { return PC_ARENA_IDLE; }
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table; (void)config; return 0; }
int portGameMode(void) { return 1; }
uint32_t hwVSyncCount(void) { return 0; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) { (void)key; return def; }
int settingsBool(const char* key, int def) { (void)key; return def; }
int stateRestartAvailable(const char** why) { (void)why; return 1; }
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) { (void)keep; (void)entry; }
void stateRequestReturn(void) {}

/* Disc 1 is in the drive (a minigame whose field is that disc's can start). */
int cdBootDiscNumber(void) { return 1; }
int cdSwapOtherNumber(void) { return 2; }
const char* cdSwapPath(int which) { (void)which; return NULL; }

int main(void) {
    int terms = -1;
    int cards = pcMinigameTerms(MINIGAME_CARDS, 2, 2);

    /* the session's minigame counts only while the session is on */
    pcArenaSessionMinigame(MINIGAME_CARDS, cards);
    CHECK(pcMinigameMatch(&terms) == -1 && terms == -1);
    CHECK(pcArenaPad2Playing() == 0);
    CHECK(pcArenaStartState() == 0);

    online = 1;
    CHECK(pcMinigameMatch(&terms) == MINIGAME_CARDS && terms == cards);
    CHECK(pcMinigameMatch(NULL) == MINIGAME_CARDS);
    CHECK(pcArenaPad2Playing() == 1);
    CHECK(pcArenaMatchOn() == 2);
    /* its boot: no logo (1), and no picture held for a battle's shatter, which a field never draws */
    CHECK(pcArenaHoldBattleIntro() == 1);
    CHECK(pcArenaBattleIntroHidden() == 0);
    /* its start: the card table at the opponent's entrance, Fei alone (no kept game on either machine) */
    gameState.m1D34_currentParty[0] = 5;
    CHECK(pcArenaStartState() == 1);
    CHECK(gameState.m231A_fieldID == 321 && gameState.m2320_worldmapMode == 4 + 2);
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 255 &&
          gameState.m1D34_currentParty[2] == 255);
    /* a local match cannot be asked on top of a session */
    CHECK(!pcArenaMatchStart(ARENA_MATCH_MINIGAME, MINIGAME_CARDS, cards, NULL, 1));

    /* the session's end clears it (netplay.c: pcArenaSessionParties(NULL, NULL)) */
    pcArenaSessionParties(NULL, NULL);
    CHECK(pcMinigameMatch(NULL) == -1);
    CHECK(pcArenaPad2Playing() == 0);
    online = 0;
    CHECK(pcArenaMatchOn() == 0);

    /* a local Battling match for one mode: its start gives the mode and the COM level once */
    int level = -1;
    CHECK(pcArenaMatchStart(ARENA_MATCH_BATTLING, 1, 2, NULL, 0));
    CHECK(pcArenaStartState() == 1);
    CHECK(pcArenaBattlingModeAsked(&level) == 1 && level == 2);
    CHECK(pcArenaBattlingModeAsked(&level) == 0);
    /* the start written again, as after a soft reset: once more */
    level = -1;
    CHECK(pcArenaStartState() == 1);
    CHECK(pcArenaBattlingModeAsked(&level) == 1 && level == 2);
    /* left while Battling still loads: the kept game's next Battling is asked for no mode */
    CHECK(pcArenaStartState() == 1);
    pcArenaMatchQuit();
    CHECK(pcArenaBattlingModeAsked(&level) == 0);

    return failures != 0;
}
