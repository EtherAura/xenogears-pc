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
#include "start.h"

#define CARDS_FIELD 321    /* the Thames card table (every disc, US and JP) */
#define CARDS_ENTRANCE 4   /* its script's entrances 4-8: the five opponents' games (0-3: the rules first) */
#define RPS_FIELD 7        /* the Lahan house (rock-paper-scissors with the husband) */
#define RPS_GOLD 1000      /* the script asks for 50G a throw: enough, whatever a match's throws cost */
#define METRONOME_FIELD 237 /* the room in Nortune with the Metronome Piggy Bank */
#define METRONOME_ROOM 0x204 /* the room's story variable: */
#define METRONOME_EMPTY 0x48 /* its scenes are over (0x40) and nobody is left in it (0x08) */
#define METRONOME_MUSIC 0x47 /* the music of the house around it, which the story has playing by then */
#define POP_FIELD 127       /* the fair's Merry Go Pop: the field's barker runs the game from its load */
#define FAIR_PLAYED 0x88    /* the story's variable of the fair's games played before: */
#define POP_PLAYED (1 << 10) /* Merry Go Pop (its barker then offers the levels, where a first play explains) */
#define BALLOONS_FIELD 128  /* the fair's Whose Balloons: its barker runs the game likewise */
#define BALLOONS_PLAYED (1 << 11)
#define PARTY_NONE 255
#define CHARACTERS 11      /* character ids 0..10 */

static const char* const ids[MINIGAME_COUNT] = {
    [MINIGAME_CARDS] = "cards",
    [MINIGAME_RPS] = "rps",
    [MINIGAME_METRONOME] = "metronome",
    [MINIGAME_POP] = "pop",
    [MINIGAME_BALLOONS] = "balloons",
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

int pcMinigameTerms(int game, int opponent, int players) {
    if (players < 1 || players > 2) return -1;
    if (game == MINIGAME_CARDS && opponent >= 0 && opponent < MINIGAME_CARD_OPPONENTS) {
        return opponent | (players == 2) << 4;
    }
    if ((game == MINIGAME_RPS || game == MINIGAME_METRONOME) && opponent == 0) return (players == 2) << 4;
    if ((game == MINIGAME_POP || game == MINIGAME_BALLOONS) && opponent >= 0 && opponent < MINIGAME_LEVELS) {
        return opponent | (players == 2) << 4;
    }
    return -1;
}

int pcMinigameValid(int game, int config) {
    if (game == MINIGAME_CARDS) {
        return config >= 0 && (config & ~0x1F) == 0 && MINIGAME_TERMS_OPPONENT(config) < MINIGAME_CARD_OPPONENTS;
    }
    if (game == MINIGAME_POP || game == MINIGAME_BALLOONS) return config >= 0 && (config & ~0x10) < MINIGAME_LEVELS;
    return (game == MINIGAME_RPS || game == MINIGAME_METRONOME) && (config & ~0x10) == 0;
}

int pcMinigameOnline(int game) { /* the two-player matches: every minigame has one */
    return game >= 0 && game < MINIGAME_COUNT;
}

int pcMinigameDisc1(int game) {
    return game > MINIGAME_CARDS && game < MINIGAME_COUNT;
}

int pcMinigameOpponent(int config) {
    return MINIGAME_TERMS_OPPONENT(config);
}

int pcMinigamePlayers(int config) {
    return 1 + MINIGAME_TERMS_TWO_PLAYERS(config);
}

int pcMinigameGameSetting(void) {
    settingsDescribe("minigame", "Minigames: the minigame chosen, cards, rps, metronome, pop or balloons (F1 > "
                                 "Extras > Minigames)");
    int game = pcMinigameFind(settingsGet("minigame"));
    return game >= 0 ? game : MINIGAME_CARDS;
}

void pcMinigameSetGame(int game) {
    if (pcMinigameId(game) == NULL) return;
    settingsSet("minigame", pcMinigameId(game));
    settingsSave();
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

int pcMinigameLevelSetting(void) {
    settingsDescribe("minigame_level", "Minigames: the fair's games' level, 0 Easy or 1 Hard (F1 > Extras > "
                                       "Minigames)");
    int v = settingsInt("minigame_level", 0);
    return v >= 0 && v < MINIGAME_LEVELS ? v : 0;
}

void pcMinigameSetLevel(int level) {
    settingsSetInt("minigame_level", level >= 0 && level < MINIGAME_LEVELS ? level : 0);
    settingsSave();
}

int pcMinigameOpponentSetting(int game) {
    if (game == MINIGAME_CARDS) return pcMinigameCardsOpponentSetting();
    return game == MINIGAME_POP || game == MINIGAME_BALLOONS ? pcMinigameLevelSetting() : 0;
}

int pcMinigamePlayersSetting(void) {
    settingsDescribe("minigame_two_players", "Minigames: a second player plays the opponent's side on the second "
                                             "controller (0/1; F1 > Extras > Minigames)");
    return settingsBool("minigame_two_players", 0) ? 2 : 1;
}

void pcMinigameSetPlayers(int players) {
    settingsSetInt("minigame_two_players", players == 2);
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
    if (game == MINIGAME_RPS) {
        /* the house's game is Fei's (the script plays his actor's routines): alone, under the kept game's name */
        startParty(NULL);
        if (kept != NULL) {
            memcpy(gameState.m0_names[0], ((const GameState*)kept)->m0_names[0], sizeof gameState.m0_names[0]);
        }
        gameState.m231A_fieldID = RPS_FIELD;
        gameState.m2320_worldmapMode = 0; /* the field's entrance: the village's door */
        gameState.m1924_gold = RPS_GOLD;
    } else {
        startParty((const GameState*)kept);
    }
    if (game == MINIGAME_METRONOME) {
        /* the kept game's leader alone, in the room as the story leaves it; its script plays no music then */
        gameState.m1D34_currentParty[1] = PARTY_NONE;
        gameState.m1D34_currentParty[2] = PARTY_NONE;
        gameState.m231A_fieldID = METRONOME_FIELD;
        gameState.m2320_worldmapMode = 0; /* the field's entrance: the room's door */
        gameState.m1930_fieldVarsBackup[METRONOME_ROOM / 2] |= METRONOME_EMPTY;
        portStartKeepMusic(METRONOME_MUSIC);
    }
    if (game == MINIGAME_POP || game == MINIGAME_BALLOONS) {
        /* the kept game's leader alone, as the tent's barker sends one member in; played before, so that the
         * field's barker offers the levels, and the match answers with its own (minigame_field.c) */
        if (pcMinigamePlayers(config) == 2) {
            /* two players: the party's second member is player 2's (the field has an actor for every
             * character); without one, Elly beside Fei, or Fei beside Elly */
            if (gameState.m1D34_currentParty[1] == PARTY_NONE) {
                int second = gameState.m1D34_currentParty[0] == 1 ? 0 : 1;
                gameState.m1D34_currentParty[1] = (u8)second;
                gameState.m1D30_partyMemberBitField |= 1 << second;
            }
        } else {
            gameState.m1D34_currentParty[1] = PARTY_NONE;
        }
        gameState.m1D34_currentParty[2] = PARTY_NONE;
        gameState.m231A_fieldID = game == MINIGAME_POP ? POP_FIELD : BALLOONS_FIELD;
        gameState.m2320_worldmapMode = 0; /* the field's entrance (its script reads none) */
        gameState.m1930_fieldVarsBackup[FAIR_PLAYED / 2] |= game == MINIGAME_POP ? POP_PLAYED : BALLOONS_PLAYED;
    }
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
