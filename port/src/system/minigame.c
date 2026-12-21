/*
 * Minigames, the platform's side (minigame.h has the story; xg-4zrl): each
 * minigame's terms and its canonical start, applied to the fresh game by the
 * arena's match (arena.c pcArenaStartState).
 */
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "arena.h"
#include "env.h"
#include "minigame.h"
#include "pc_arena.h"
#include "pc_host.h"
#include "pc_minigame.h"
#include "settings.h"

#define CARDS_FIELD 321    /* the Thames card table (every disc, US and JP) */
#define CARDS_ENTRANCE 4   /* its script's entrances 4-8: the five opponents' games (0-3: the rules first) */
#define PARTY_NONE 255
#define CHARACTERS 11      /* character ids 0..10 */

static const char* const ids[MINIGAME_COUNT] = {
    [MINIGAME_CARDS] = "cards",
};

const char* pcMinigameId(int game) {
    return game >= 0 && game < MINIGAME_COUNT ? ids[game] : NULL;
}

int pcMinigameFind(const char* id) {
    for (int i = 0; id != NULL && i < MINIGAME_COUNT; i++) {
        if (strcmp(ids[i], id) == 0) return i;
    }
    return -1;
}

int pcMinigameTerms(int game, int opponent) {
    if (game == MINIGAME_CARDS && opponent >= 0 && opponent < MINIGAME_CARD_OPPONENTS) return opponent;
    return -1;
}

int pcMinigameValid(int game, int config) {
    return game == MINIGAME_CARDS && config >= 0 && config < MINIGAME_CARD_OPPONENTS;
}

int pcMinigameOpponent(int config) {
    return config & 0xF;
}

int pcMinigameCardsOpponentSetting(void) {
    settingsDescribe("minigame_cards_opponent", "Minigames: the card game's opponent, 0 to 4 in the menu's order "
                                                "(F1 > Extras > Minigames)");
    int v = settingsInt("minigame_cards_opponent", 0);
    return v >= 0 && v < MINIGAME_CARD_OPPONENTS ? v : 0;
}

void pcMinigameSetCardsOpponent(int opponent) {
    settingsSetInt("minigame_cards_opponent", opponent >= 0 && opponent < MINIGAME_CARD_OPPONENTS ? opponent : 0);
    settingsSave();
}

/* The party the fresh game walks in with: the kept game's (its members' names
 * too: the game asks "Who will play?" by name), Fei alone without one. */
static void startParty(const GameState* kept) {
    int n = 0;
    for (int i = 0; i < 3; i++) gameState.m1D34_currentParty[i] = PARTY_NONE;
    for (int i = 0; kept != NULL && i < 3; i++) {
        int c = kept->m1D34_currentParty[i];
        if (c >= CHARACTERS) continue;
        gameState.m1D34_currentParty[n++] = (u8)c;
        gameState.m1D30_partyMemberBitField |= 1 << c;
        memcpy(gameState.m0_names[c], kept->m0_names[c], sizeof gameState.m0_names[c]);
    }
    if (n == 0) {
        gameState.m1D34_currentParty[0] = 0;
        gameState.m1D30_partyMemberBitField |= 1;
    }
    for (int i = 0; i < 3; i++) gameState.m22B1_isOnGear[i] = 0;
}

void pcMinigameStartState(int game, int config, const void* kept) {
    startParty((const GameState*)kept);
    if (game == MINIGAME_CARDS) {
        gameState.m231A_fieldID = CARDS_FIELD;
        gameState.m2320_worldmapMode = (u16)(CARDS_ENTRANCE + pcMinigameOpponent(config)); /* the field's entrance */
    }
    pcArenaLog("match start: minigame %s, terms %d, in field %d at entrance %d, party %d,%d,%d", pcMinigameId(game),
               config, gameState.m231A_fieldID, gameState.m2320_worldmapMode, gameState.m1D34_currentParty[0],
               gameState.m1D34_currentParty[1], gameState.m1D34_currentParty[2]);
}

/* XG_MINIGAME_END=<vblank>:<result>, a harness's (a match's end without
 * playing to it): once, at the first frame a minigame match is being played
 * at or after that vblank. */
static int endRead;
static long endAt = -1;
static int endResult;

int pcMinigameEndAsked(void) {
    if (!endRead) {
        const char* s = envText("XG_MINIGAME_END");
        unsigned at;
        int result;
        endRead = 1;
        if (s != NULL && sscanf(s, "%u:%d", &at, &result) == 2 && result >= 1 && result <= 3) {
            endAt = at;
            endResult = result;
        } else if (s != NULL) {
            fprintf(stderr, "minigame: XG_MINIGAME_END=<vblank>:<1 player 1 wins, 2 the opponent, 3 a draw>\n");
        }
    }
    if (endAt < 0 || (long)hwVSyncCount() < endAt) return 0;
    endAt = -1;
    return endResult;
}
