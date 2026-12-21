/* Minigames, the platform's side (system/minigame.c): each minigame's terms,
 * the match's canonical start written into the fresh game, and the harness's
 * XG_MINIGAME_END. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "pc_minigame.h"

#include "../minigame.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

GameState gameState;
static unsigned vblank;
static int opponentSetting;
static int saves;

unsigned int hwVSyncCount(void) { return vblank; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) { return strcmp(key, "minigame_cards_opponent") == 0 ? opponentSetting : def; }
void settingsSetInt(const char* key, int value) {
    if (strcmp(key, "minigame_cards_opponent") == 0) opponentSetting = value;
}
int settingsSave(void) { saves++; return 1; }

int main(void) {
    /* The minigames by their words, and their terms. */
    CHECK(strcmp(pcMinigameId(MINIGAME_CARDS), "cards") == 0);
    CHECK(pcMinigameId(MINIGAME_COUNT) == NULL && pcMinigameId(-1) == NULL);
    CHECK(pcMinigameFind("cards") == MINIGAME_CARDS && pcMinigameFind("card") == -1 && pcMinigameFind(NULL) == -1);
    for (int o = 0; o < MINIGAME_CARD_OPPONENTS; o++) {
        int terms = pcMinigameTerms(MINIGAME_CARDS, o);
        CHECK(terms >= 0 && pcMinigameValid(MINIGAME_CARDS, terms) && pcMinigameOpponent(terms) == o);
    }
    CHECK(pcMinigameTerms(MINIGAME_CARDS, -1) == -1 && pcMinigameTerms(MINIGAME_CARDS, MINIGAME_CARD_OPPONENTS) == -1);
    CHECK(pcMinigameTerms(MINIGAME_COUNT, 0) == -1);
    CHECK(!pcMinigameValid(MINIGAME_CARDS, -1) && !pcMinigameValid(MINIGAME_CARDS, MINIGAME_CARD_OPPONENTS));
    CHECK(!pcMinigameValid(MINIGAME_COUNT, 0));

    /* The opponent's setting: kept within the list. */
    opponentSetting = 3;
    CHECK(pcMinigameCardsOpponentSetting() == 3);
    opponentSetting = 9;
    CHECK(pcMinigameCardsOpponentSetting() == 0);
    pcMinigameSetCardsOpponent(4);
    CHECK(opponentSetting == 4 && saves == 1);
    pcMinigameSetCardsOpponent(-2);
    CHECK(opponentSetting == 0 && saves == 2);

    /* The start without a kept game: Fei alone, on foot, at the opponent's entrance of the card table. */
    memset(&gameState, 0, sizeof gameState);
    gameState.m22B1_isOnGear[0] = 1;
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTerms(MINIGAME_CARDS, 0), NULL);
    CHECK(gameState.m231A_fieldID == 321 && gameState.m2320_worldmapMode == 4);
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 255 &&
          gameState.m1D34_currentParty[2] == 255);
    CHECK(gameState.m1D30_partyMemberBitField & 1);
    CHECK(gameState.m22B1_isOnGear[0] == 0);

    /* With one: its members in their order (an empty slot between them closed up), by their names. */
    static GameState kept;
    memset(&kept, 0, sizeof kept);
    kept.m1D34_currentParty[0] = 2;
    kept.m1D34_currentParty[1] = 255;
    kept.m1D34_currentParty[2] = 5;
    memcpy(kept.m0_names[2], "Hyuga", 6);
    memcpy(kept.m0_names[5], "Ricardo", 8);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTerms(MINIGAME_CARDS, 4), &kept);
    CHECK(gameState.m231A_fieldID == 321 && gameState.m2320_worldmapMode == 8);
    CHECK(gameState.m1D34_currentParty[0] == 2 && gameState.m1D34_currentParty[1] == 5 &&
          gameState.m1D34_currentParty[2] == 255);
    CHECK((gameState.m1D30_partyMemberBitField & ((1 << 2) | (1 << 5))) == ((1 << 2) | (1 << 5)));
    CHECK(memcmp(gameState.m0_names[2], "Hyuga", 6) == 0 && memcmp(gameState.m0_names[5], "Ricardo", 8) == 0);

    /* A kept game whose party holds no character (ids past the eleven): Fei alone. */
    kept.m1D34_currentParty[0] = 11;
    kept.m1D34_currentParty[2] = 255;
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_CARDS, 0, &kept);
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 255);

    /* XG_MINIGAME_END=<vblank>:<result>: nothing before that vblank, the result once at or after it. */
    setenv("XG_MINIGAME_END", "500:2", 1);
    vblank = 499;
    CHECK(pcMinigameEndAsked() == 0);
    vblank = 503;
    CHECK(pcMinigameEndAsked() == 2);
    CHECK(pcMinigameEndAsked() == 0);
    vblank = 9000;
    CHECK(pcMinigameEndAsked() == 0);

    if (failures) {
        fprintf(stderr, "minigametest: %d failure(s)\n", failures);
        return 1;
    }
    printf("minigametest: ok\n");
    return 0;
}
