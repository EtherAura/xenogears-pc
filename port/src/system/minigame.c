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
#include "netplay.h"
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
#define CHARACTERS MINIGAME_CHARACTERS /* character ids 0..10 */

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

int pcMinigameComSides(int game) {
    /* the card game's and rock-paper-scissors' second side has the game's own COM (the card players, the
     * husband); every other COM is the port's (port/src/game/field/minigame_field.c) */
    static const unsigned char sides[MINIGAME_COUNT] = {
        [MINIGAME_CARDS] = 3,
        [MINIGAME_RPS] = 3,
        [MINIGAME_METRONOME] = 3,
        [MINIGAME_POP] = 3,
        [MINIGAME_BALLOONS] = 3,
    };
    return game >= 0 && game < MINIGAME_COUNT ? sides[game] : 0;
}

int pcMinigameAlone(int game) {
    return game == MINIGAME_METRONOME || game == MINIGAME_POP || game == MINIGAME_BALLOONS;
}

int pcMinigameTermsSeats(int game, int opponent, int seat1, int seat2) {
    int alone = pcMinigameAlone(game); /* (those minigames have no COM of their own for the second side either) */
    int sides = pcMinigameComSides(game);
    int terms;
    if (seat1 != MINIGAME_SEAT_PLAYER && seat1 != MINIGAME_SEAT_COM) return -1;
    if (seat2 == MINIGAME_SEAT_NOBODY) {
        return alone && seat1 == MINIGAME_SEAT_PLAYER ? pcMinigameTerms(game, opponent, 1) : -1;
    }
    if (seat2 != MINIGAME_SEAT_PLAYER && seat2 != MINIGAME_SEAT_COM) return -1;
    if ((seat1 == MINIGAME_SEAT_COM && !(sides & 1)) || (seat2 == MINIGAME_SEAT_COM && !(sides & 2))) return -1;
    /* the second side is the port's to play for a second player, and for the port's own COM */
    terms = pcMinigameTerms(game, opponent, seat2 == MINIGAME_SEAT_PLAYER || alone ? 2 : 1);
    if (terms < 0) return -1;
    return terms | (seat1 == MINIGAME_SEAT_COM) << 5 | (seat2 == MINIGAME_SEAT_COM && alone) << 6;
}

int pcMinigameSeat(int game, int terms, int side) {
    if (side == 0) return MINIGAME_TERMS_COM(terms, 0) ? MINIGAME_SEAT_COM : MINIGAME_SEAT_PLAYER;
    if (MINIGAME_TERMS_TWO_PLAYERS(terms)) {
        return MINIGAME_TERMS_COM(terms, 1) ? MINIGAME_SEAT_COM : MINIGAME_SEAT_PLAYER;
    }
    return pcMinigameAlone(game) ? MINIGAME_SEAT_NOBODY : MINIGAME_SEAT_COM;
}

int pcMinigameChoosers(int game, int players) {
    if (game == MINIGAME_CARDS) return 2; /* both sides of the table, whoever plays them */
    if (game == MINIGAME_METRONOME) return 1;
    return game == MINIGAME_POP || game == MINIGAME_BALLOONS ? (players == 2 ? 2 : 1) : 0;
}

int pcMinigameLooks(int game) {
    return game >= 0 && game < MINIGAME_COUNT ? MINIGAME_LOOKS(game) : 0;
}

int pcMinigameTermsAs(int game, int terms, int character1, int character2) {
    int choosers = terms < 0 ? 0 : pcMinigameChoosers(game, pcMinigamePlayers(terms));
    int looks = pcMinigameLooks(game);
    if (terms < 0 || (terms & ~0xFF) != 0 || character1 < -1 || character1 >= looks || character2 < -1 ||
        character2 >= looks) {
        return -1;
    }
    if ((character1 >= 0 && choosers < 1) || (character2 >= 0 && choosers < 2) ||
        (character1 >= 0 && character1 == character2)) {
        return -1;
    }
    return terms | (character1 + 1) << 8 | (character2 + 1) << 13;
}

int pcMinigameValid(int game, int config) {
    int base = config & 0xFF;
    if (config < 0 || (config & ~0x3FFFF) != 0 || game < 0 || game >= MINIGAME_COUNT) return 0;
    /* the terms its seats make, and no other bit */
    if (pcMinigameTermsSeats(game, MINIGAME_TERMS_OPPONENT(base), pcMinigameSeat(game, base, 0),
                             pcMinigameSeat(game, base, 1)) != base) {
        return 0;
    }
    return pcMinigameTermsAs(game, base, MINIGAME_TERMS_CHARACTER(config, 0), MINIGAME_TERMS_CHARACTER(config, 1)) ==
           config;
}

int pcMinigameOnline(int game) { /* the two-player matches: every minigame has one */
    return game >= 0 && game < MINIGAME_COUNT;
}

/* The field tick and the present pass both run on the game thread. The
 * point belongs to this screen alone, outside the two games' shared state. */
static struct {
    float x, y;
    unsigned int vblank;
    int valid;
} mark;

void minigameMarkSet(float x, float y, unsigned int vblank) {
    mark.x = x;
    mark.y = y;
    mark.vblank = vblank;
    mark.valid = 1;
}

void minigameMarkClear(void) {
    mark.valid = 0;
}

int minigameMarkGet(float* x, float* y) {
    if (!mark.valid || !netplayActive() || pcMinigameMatch(NULL) < 0) return 0;
    unsigned int now = hwVSyncCount();
    if (now < mark.vblank || now - mark.vblank > 10) {
        minigameMarkClear(); /* a load can put the clock back */
        return 0;
    }
    if (!settingsBool("minigame_marker", MINIGAME_MARKER_DEFAULT)) return 0;
    *x = mark.x;
    *y = mark.y;
    return 1;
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

/* A side's seat as stored (the second's: -1 while none was chosen). */
static int seatStored(int side) {
    settingsDescribe("minigame_side1", "Minigames: who plays the first side, 0 player 1 or 1 the COM (F1 > Extras > "
                                       "Minigames)");
    settingsDescribe("minigame_side2", "Minigames: who plays the second side, 0 player 2, 1 the COM, 2 nobody; -1 "
                                       "the minigame's own: its COM, or nobody");
    return side != 0 ? settingsInt("minigame_side2", -1) : settingsInt("minigame_side1", 0);
}

int pcMinigameSeatSetting(int game, int side) {
    int sides = pcMinigameComSides(game);
    int alone = pcMinigameAlone(game);
    int own = alone ? MINIGAME_SEAT_NOBODY : MINIGAME_SEAT_COM; /* the minigame's own second side */
    int second = seatStored(1);
    if (second != MINIGAME_SEAT_PLAYER && !(second == MINIGAME_SEAT_COM && (sides & 2)) &&
        !(second == MINIGAME_SEAT_NOBODY && alone)) {
        second = own;
    }
    if (side != 0) return second;
    return seatStored(0) == MINIGAME_SEAT_COM && (sides & 1) && second != MINIGAME_SEAT_NOBODY ? MINIGAME_SEAT_COM
                                                                                                : MINIGAME_SEAT_PLAYER;
}

void pcMinigameSetSeat(int side, int seat) {
    if (side != 0) {
        settingsSetInt("minigame_side2", seat >= MINIGAME_SEAT_PLAYER && seat <= MINIGAME_SEAT_NOBODY ? seat : -1);
    } else {
        settingsSetInt("minigame_side1", seat == MINIGAME_SEAT_COM);
    }
    settingsSave();
}

int pcMinigameCharacterSetting(int game, int player) {
    static const char* const keys[2] = {"minigame_player1", "minigame_player2"};
    settingsDescribe("minigame_player1", "Minigames: the first side's character, 0 (Fei) to 10 in the game's order, "
                                         "11 to 15 the card table's own players; -1 the party's leader (F1 > Extras "
                                         "> Minigames)");
    settingsDescribe("minigame_player2", "Minigames: the second side's character in the card game and the fair's "
                                         "games, likewise; -1 the card player of the opponent's number, or the "
                                         "party's second member, or Elly");
    int v = settingsInt(keys[player != 0], -1);
    return v >= 0 && v < pcMinigameLooks(game) ? v : -1; /* (a card player sits at the card table alone) */
}

void pcMinigameSetCharacter(int player, int character) {
    settingsSetInt(player != 0 ? "minigame_player2" : "minigame_player1",
                   character >= 0 && character < MINIGAME_LOOKS(MINIGAME_CARDS) ? character : -1);
    settingsSave();
}

/* A party's members closed up (`kept` NULL, or nobody in it: Fei); how many. */
static int ownParty(const GameState* kept, int own[3]) {
    int n = 0;
    for (int i = 0; i < 3; i++) own[i] = -1;
    for (int i = 0; kept != NULL && i < 3; i++) {
        if (kept->m1D34_currentParty[i] < CHARACTERS) own[n++] = kept->m1D34_currentParty[i];
    }
    if (n == 0) own[n++] = 0;
    return n;
}

/* Who plays a match of these terms beside the party `own`: player 1 is the character the terms name, else the
 * party's leader; a fair game's player 2 the one they name, else the party's next member who is not player
 * 1, else Elly, or Fei beside Elly. The card table's far side: the one named, else the card player of the
 * opponent's number, else the next card player; its near side, where the terms name nobody: the party's
 * first member who is not the far side's. */
static void whoPlays(int game, int terms, const int own[3], int who[2]) {
    int choosers = pcMinigameChoosers(game, pcMinigamePlayers(terms));
    int named = MINIGAME_TERMS_CHARACTER(terms, 0);
    int second[6] = {MINIGAME_TERMS_CHARACTER(terms, 1), own[1], own[0], own[2], 1, 0};
    if (game == MINIGAME_CARDS) {
        int first[5] = {own[0], own[1], own[2], 0, 1};
        int own5 = CHARACTERS + MINIGAME_TERMS_OPPONENT(terms) % MINIGAME_CARD_PLAYERS;
        who[1] = second[0] >= 0 ? second[0] : own5 != named ? own5 : CHARACTERS + (own5 - CHARACTERS + 1) % MINIGAME_CARD_PLAYERS;
        who[0] = named;
        for (int i = 0; who[0] < 0 && i < 5; i++) {
            if (first[i] >= 0 && first[i] != who[1]) who[0] = first[i];
        }
        return;
    }
    who[0] = game == MINIGAME_RPS ? 0 : named >= 0 ? named : own[0];
    who[1] = -1;
    for (int i = 0; choosers == 2 && who[1] < 0 && i < 6; i++) {
        if (second[i] >= 0 && second[i] != who[0]) who[1] = second[i];
    }
}

void pcMinigameWho(int game, int terms, int loaded, int who[2]) {
    int own[3];
    ownParty(loaded ? &gameState : NULL, own);
    whoPlays(game, terms, own, who);
}

/* A member of the fresh game's party, under the kept game's name. */
static void startMember(int n, int c, const GameState* kept) {
    gameState.m1D34_currentParty[n] = (u8)c;
    gameState.m1D30_partyMemberBitField |= 1 << c;
    if (kept != NULL) memcpy(gameState.m0_names[c], kept->m0_names[c], sizeof gameState.m0_names[c]);
}

void pcMinigameStartState(int game, int config, const void* kept) {
    const GameState* k = (const GameState*)kept;
    int own[3], who[2];
    int members = ownParty(k, own);
    whoPlays(game, config, own, who);
    for (int i = 0; i < 3; i++) {
        gameState.m1D34_currentParty[i] = PARTY_NONE;
        gameState.m22B1_isOnGear[i] = 0;
    }
    if (game == MINIGAME_CARDS && MINIGAME_TERMS_CHARACTER(config, 0) < 0 && who[1] >= CHARACTERS) {
        /* nobody named for the near side, and no character of the party's across: the kept game's party, and
         * the table's script asks "Who will play?" by name */
        for (int i = 0; i < members; i++) startMember(i, own[i], k);
    } else if (game == MINIGAME_CARDS) {
        /* The table's two sides. A character's sprite is the party's to load, so one who sits at either side
         * is in it: the near side's leads (its actor is the one the player walks), the far side's beside it.
         * A card player on the near side is a look put on the leader's actor (minigame_field.c), and that
         * actor is Fei's whoever sits across: the script gives each character a pace of their own, so the
         * five card players all move at his. */
        if (who[0] < CHARACTERS) {
            startMember(0, who[0], k);
            if (who[1] < CHARACTERS) startMember(1, who[1], k);
        } else {
            startMember(0, 0, k);
            if (who[1] > 0 && who[1] < CHARACTERS) startMember(1, who[1], k);
        }
    } else {
        /* the one who plays, alone (rock-paper-scissors: Fei, whose actor's routines the house's script plays;
         * the metronome's room and the fair's tents: as the story sends one member in), and a fair game's
         * second player beside them (the field has an actor for every character) */
        startMember(0, who[0], k);
        if (who[1] >= 0) startMember(1, who[1], k);
    }
    if (game == MINIGAME_RPS) {
        gameState.m231A_fieldID = RPS_FIELD;
        gameState.m2320_worldmapMode = 0; /* the field's entrance: the village's door */
        gameState.m1924_gold = RPS_GOLD;
    }
    if (game == MINIGAME_METRONOME) {
        /* the room as the story leaves it; its script plays no music then */
        gameState.m231A_fieldID = METRONOME_FIELD;
        gameState.m2320_worldmapMode = 0; /* the field's entrance: the room's door */
        gameState.m1930_fieldVarsBackup[METRONOME_ROOM / 2] |= METRONOME_EMPTY;
        portStartKeepMusic(METRONOME_MUSIC);
    }
    if (game == MINIGAME_POP || game == MINIGAME_BALLOONS) {
        /* played before, so that the field's barker offers the levels, and the match answers with its own
         * (minigame_field.c) */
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
