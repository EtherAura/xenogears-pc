/* Minigames, the platform's side (system/minigame.c): each minigame's terms,
 * the match's canonical start written into the fresh game, and the harness's
 * XG_MINIGAME_END, and the local player's mark. */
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
static int online, match;
static int opponentSetting;
static int seatSetting[2] = {0, -1};
static int levelSetting;
static int markerSetting = -1;
static int characterSetting[2] = {-1, -1};
static char gameSetting[16];
static int saves;

unsigned int hwVSyncCount(void) { return vblank; }
int netplayActive(void) { return online; }
int pcMinigameMatch(int* terms) { (void)terms; return match; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsBool(const char* key, int def) {
    return strcmp(key, "minigame_marker") == 0 && markerSetting >= 0 ? markerSetting : def;
}
int settingsInt(const char* key, int def) {
    if (strcmp(key, "minigame_level") == 0) return levelSetting;
    if (strcmp(key, "minigame_player1") == 0) return characterSetting[0];
    if (strcmp(key, "minigame_player2") == 0) return characterSetting[1];
    if (strcmp(key, "minigame_side1") == 0) return seatSetting[0];
    if (strcmp(key, "minigame_side2") == 0) return seatSetting[1];
    return strcmp(key, "minigame_cards_opponent") == 0 ? opponentSetting : def;
}
void settingsSetInt(const char* key, int value) {
    if (strcmp(key, "minigame_cards_opponent") == 0) opponentSetting = value;
    if (strcmp(key, "minigame_side1") == 0) seatSetting[0] = value;
    if (strcmp(key, "minigame_side2") == 0) seatSetting[1] = value;
    if (strcmp(key, "minigame_level") == 0) levelSetting = value;
    if (strcmp(key, "minigame_player1") == 0) characterSetting[0] = value;
    if (strcmp(key, "minigame_player2") == 0) characterSetting[1] = value;
}
const char* settingsGet(const char* key) {
    return strcmp(key, "minigame") == 0 && gameSetting[0] != 0 ? gameSetting : NULL;
}
void settingsSet(const char* key, const char* value) {
    if (strcmp(key, "minigame") == 0) snprintf(gameSetting, sizeof gameSetting, "%s", value);
}
int settingsSave(void) { saves++; return 1; }
static int keptMusic = -1;
void portStartKeepMusic(int music) { keptMusic = music; }

static void marker(void) {
    float x, y;

    online = 1;
    match = MINIGAME_POP;
    vblank = 100;
    CHECK(!minigameMarkGet(&x, &y));
    minigameMarkSet(95.5f, 42.25f, vblank);
    online = 0;
    CHECK(!minigameMarkGet(&x, &y));
    online = 1;
    match = -1;
    CHECK(!minigameMarkGet(&x, &y));
    match = MINIGAME_POP;
    CHECK(markerSetting == -1); /* unset: on */
    CHECK(minigameMarkGet(&x, &y) && x == 95.5f && y == 42.25f);
    markerSetting = 0;
    CHECK(!minigameMarkGet(&x, &y));
    markerSetting = 1;
    CHECK(minigameMarkGet(&x, &y) && x == 95.5f && y == 42.25f);
    vblank = 110;
    CHECK(minigameMarkGet(&x, &y) && x == 95.5f && y == 42.25f);
    vblank = 111;
    CHECK(!minigameMarkGet(&x, &y));

    minigameMarkSet(160, 112, vblank);
    minigameMarkClear();
    CHECK(!minigameMarkGet(&x, &y));
    minigameMarkSet(160, 112, vblank);
    vblank = 110; /* loaded an earlier state */
    CHECK(!minigameMarkGet(&x, &y));
    vblank = 111;
    CHECK(!minigameMarkGet(&x, &y));
    minigameMarkSet(160, 112, ~0u);
    vblank = 0; /* even a small unsigned difference is a step back */
    CHECK(!minigameMarkGet(&x, &y));
}

int main(void) {
    /* The minigames by their words, and their terms. */
    CHECK(strcmp(pcMinigameId(MINIGAME_CARDS), "cards") == 0 && strcmp(pcMinigameId(MINIGAME_RPS), "rps") == 0);
    CHECK(strcmp(pcMinigameId(MINIGAME_METRONOME), "metronome") == 0 &&
          pcMinigameFind("metronome") == MINIGAME_METRONOME);
    CHECK(pcMinigameId(MINIGAME_COUNT) == NULL && pcMinigameId(-1) == NULL);
    CHECK(pcMinigameFind("cards") == MINIGAME_CARDS && pcMinigameFind("card") == -1 && pcMinigameFind(NULL) == -1);
    CHECK(pcMinigameFind("rps") == MINIGAME_RPS);
    for (int o = 0; o < MINIGAME_CARD_OPPONENTS; o++) {
        for (int players = 1; players <= 2; players++) {
            int terms = pcMinigameTerms(MINIGAME_CARDS, o, players);
            CHECK(terms >= 0 && pcMinigameValid(MINIGAME_CARDS, terms) && pcMinigameOpponent(terms) == o);
            CHECK(pcMinigamePlayers(terms) == players);
            /* the game's side reads the same terms */
            CHECK(MINIGAME_TERMS_OPPONENT(terms) == o && MINIGAME_TERMS_TWO_PLAYERS(terms) == (players == 2));
        }
    }
    CHECK(pcMinigameTerms(MINIGAME_CARDS, -1, 1) == -1 &&
          pcMinigameTerms(MINIGAME_CARDS, MINIGAME_CARD_OPPONENTS, 1) == -1);
    CHECK(pcMinigameTerms(MINIGAME_CARDS, 0, 0) == -1 && pcMinigameTerms(MINIGAME_CARDS, 0, 3) == -1);
    CHECK(pcMinigameTerms(MINIGAME_COUNT, 0, 1) == -1);
    CHECK(!pcMinigameValid(MINIGAME_CARDS, -1) && !pcMinigameValid(MINIGAME_CARDS, MINIGAME_CARD_OPPONENTS));
    /* (the card table's far side has the game's own COM: the port's plays the near side alone) */
    CHECK(!pcMinigameValid(MINIGAME_CARDS, 0x10 | MINIGAME_CARD_OPPONENTS) && !pcMinigameValid(MINIGAME_CARDS, 0x40) &&
          !pcMinigameValid(MINIGAME_CARDS, 0x50) && pcMinigameValid(MINIGAME_CARDS, 0x20));
    CHECK(!pcMinigameValid(MINIGAME_COUNT, 0));
    /* online: the two-player matches, and every minigame has one */
    CHECK(pcMinigameOnline(MINIGAME_CARDS) == 1 && pcMinigameOnline(MINIGAME_RPS) == 1 &&
          pcMinigameOnline(MINIGAME_METRONOME) == 1);
    CHECK(pcMinigameOnline(MINIGAME_POP) == 1 && pcMinigameOnline(MINIGAME_BALLOONS) == 1);
    CHECK(pcMinigameOnline(MINIGAME_COUNT) == 0 && pcMinigameOnline(-1) == 0);
    /* the card table is on both discs; the other minigames' fields are disc 1's alone */
    CHECK(pcMinigameDisc1(MINIGAME_CARDS) == 0 && pcMinigameDisc1(MINIGAME_RPS) == 1 &&
          pcMinigameDisc1(MINIGAME_METRONOME) == 1 && pcMinigameDisc1(MINIGAME_POP) == 1 &&
          pcMinigameDisc1(MINIGAME_BALLOONS) == 1);
    CHECK(pcMinigameDisc1(MINIGAME_COUNT) == 0 && pcMinigameDisc1(-1) == 0);
    for (int g = 0; g < MINIGAME_COUNT; g++) { /* never one without a two-player match */
        if (pcMinigameOnline(g)) CHECK(pcMinigameTerms(g, 0, 2) >= 0);
    }
    /* rock-paper-scissors: one opponent, one player */
    CHECK(pcMinigameTerms(MINIGAME_RPS, 0, 1) == 0 && pcMinigameValid(MINIGAME_RPS, 0));
    CHECK(pcMinigamePlayers(pcMinigameTerms(MINIGAME_RPS, 0, 1)) == 1);
    CHECK(pcMinigameTerms(MINIGAME_RPS, 1, 1) == -1 && pcMinigameTerms(MINIGAME_RPS, 0, 2) == 0x10);
    CHECK(pcMinigameValid(MINIGAME_RPS, 0x10) && pcMinigamePlayers(0x10) == 2 && pcMinigameOpponent(0x10) == 0);
    CHECK(!pcMinigameValid(MINIGAME_RPS, 1) && !pcMinigameValid(MINIGAME_RPS, 0x11) && !pcMinigameValid(MINIGAME_RPS, -1));
    /* the metronome: one player and the arm, or two in turns at it */
    CHECK(pcMinigameTerms(MINIGAME_METRONOME, 0, 1) == 0 && pcMinigameValid(MINIGAME_METRONOME, 0));
    CHECK(pcMinigameTerms(MINIGAME_METRONOME, 0, 2) == 0x10 && pcMinigameTerms(MINIGAME_METRONOME, 1, 1) == -1);
    CHECK(pcMinigameValid(MINIGAME_METRONOME, 0x10) && !pcMinigameValid(MINIGAME_METRONOME, 1));
    CHECK(!pcMinigameValid(MINIGAME_METRONOME, 0x11) && !pcMinigameValid(MINIGAME_METRONOME, 0x20));
    /* Merry Go Pop: one player or two, and the level in the opponent's place */
    CHECK(strcmp(pcMinigameId(MINIGAME_POP), "pop") == 0 && pcMinigameFind("pop") == MINIGAME_POP);
    CHECK(pcMinigameTerms(MINIGAME_POP, 0, 1) == 0 && pcMinigameTerms(MINIGAME_POP, 1, 1) == 1);
    CHECK(pcMinigameTerms(MINIGAME_POP, 2, 1) == -1 && pcMinigameTerms(MINIGAME_POP, 0, 2) == 0x10);
    CHECK(pcMinigameTerms(MINIGAME_POP, 1, 2) == 0x11 && pcMinigameTerms(MINIGAME_POP, 2, 2) == -1);
    CHECK(pcMinigameTerms(MINIGAME_POP, 0, 3) == -1 && pcMinigameTerms(MINIGAME_POP, 0, 0) == -1);
    CHECK(pcMinigameValid(MINIGAME_POP, 0) && pcMinigameValid(MINIGAME_POP, 1) && !pcMinigameValid(MINIGAME_POP, 2));
    CHECK(pcMinigameValid(MINIGAME_POP, 0x10) && pcMinigameValid(MINIGAME_POP, 0x11));
    CHECK(!pcMinigameValid(MINIGAME_POP, 0x12) && !pcMinigameValid(MINIGAME_POP, 0x20) && !pcMinigameValid(MINIGAME_POP, -1));
    CHECK(pcMinigamePlayers(0x11) == 2 && pcMinigameOpponent(0x11) == 1);
    /* Whose Balloons: one player, the same levels */
    CHECK(strcmp(pcMinigameId(MINIGAME_BALLOONS), "balloons") == 0 && pcMinigameFind("balloons") == MINIGAME_BALLOONS);
    CHECK(pcMinigameTerms(MINIGAME_BALLOONS, 0, 1) == 0 && pcMinigameTerms(MINIGAME_BALLOONS, 1, 1) == 1);
    CHECK(pcMinigameTerms(MINIGAME_BALLOONS, 2, 1) == -1 && pcMinigameTerms(MINIGAME_BALLOONS, 0, 2) == 0x10);
    CHECK(pcMinigameTerms(MINIGAME_BALLOONS, 1, 2) == 0x11 && pcMinigameTerms(MINIGAME_BALLOONS, 2, 2) == -1);
    CHECK(pcMinigameValid(MINIGAME_BALLOONS, 1) && !pcMinigameValid(MINIGAME_BALLOONS, 2));
    CHECK(pcMinigameValid(MINIGAME_BALLOONS, 0x10) && pcMinigameValid(MINIGAME_BALLOONS, 0x11));
    CHECK(!pcMinigameValid(MINIGAME_BALLOONS, 0x12) && pcMinigameId(MINIGAME_BALLOONS + 1) == NULL);

    /* The minigame chosen: the card game unless the setting names another. */
    CHECK(pcMinigameGameSetting() == MINIGAME_CARDS);
    pcMinigameSetGame(MINIGAME_RPS);
    CHECK(strcmp(gameSetting, "rps") == 0 && saves == 1 && pcMinigameGameSetting() == MINIGAME_RPS);
    pcMinigameSetGame(MINIGAME_COUNT); /* no such minigame: nothing written */
    CHECK(strcmp(gameSetting, "rps") == 0 && saves == 1);
    snprintf(gameSetting, sizeof gameSetting, "chess");
    CHECK(pcMinigameGameSetting() == MINIGAME_CARDS);
    pcMinigameSetGame(MINIGAME_CARDS);
    CHECK(strcmp(gameSetting, "cards") == 0 && saves == 2);
    saves = 0;

    /* The opponent's setting: kept within the list. */
    opponentSetting = 3;
    CHECK(pcMinigameCardsOpponentSetting() == 3);
    opponentSetting = 9;
    CHECK(pcMinigameCardsOpponentSetting() == 0);
    pcMinigameSetCardsOpponent(4);
    CHECK(opponentSetting == 4 && saves == 1);
    pcMinigameSetCardsOpponent(-2);
    CHECK(opponentSetting == 0 && saves == 2);

    /* Seats: who plays each side. Until one is chosen the second side is the minigame's own: its COM (the card
     * players, the husband), or nobody (the arm, the fair's games). */
    CHECK(pcMinigameSeatSetting(MINIGAME_CARDS, 0) == MINIGAME_SEAT_PLAYER &&
          pcMinigameSeatSetting(MINIGAME_CARDS, 1) == MINIGAME_SEAT_COM);
    CHECK(pcMinigameSeatSetting(MINIGAME_RPS, 1) == MINIGAME_SEAT_COM &&
          pcMinigameSeatSetting(MINIGAME_METRONOME, 1) == MINIGAME_SEAT_NOBODY &&
          pcMinigameSeatSetting(MINIGAME_POP, 1) == MINIGAME_SEAT_NOBODY);
    pcMinigameSetSeat(1, MINIGAME_SEAT_PLAYER);
    CHECK(seatSetting[1] == 0 && saves == 3);
    for (int g = 0; g < MINIGAME_COUNT; g++) CHECK(pcMinigameSeatSetting(g, 1) == MINIGAME_SEAT_PLAYER);
    pcMinigameSetSeat(1, MINIGAME_SEAT_NOBODY); /* nobody: only where the story plays alone */
    CHECK(seatSetting[1] == 2 && saves == 4 && pcMinigameSeatSetting(MINIGAME_BALLOONS, 1) == MINIGAME_SEAT_NOBODY);
    CHECK(pcMinigameSeatSetting(MINIGAME_CARDS, 1) == MINIGAME_SEAT_COM &&
          pcMinigameSeatSetting(MINIGAME_RPS, 1) == MINIGAME_SEAT_COM);
    /* the first side's COM: where one can play it, and never beside nobody */
    seatSetting[0] = 1;
    seatSetting[1] = 0;
    for (int g = 0; g < MINIGAME_COUNT; g++) {
        CHECK(pcMinigameSeatSetting(g, 0) == ((pcMinigameComSides(g) & 1) ? MINIGAME_SEAT_COM : MINIGAME_SEAT_PLAYER));
    }
    CHECK(pcMinigameSeatSetting(MINIGAME_RPS, 0) == MINIGAME_SEAT_COM);
    seatSetting[1] = 2;
    for (int g = 0; g < MINIGAME_COUNT; g++) {
        if (pcMinigameAlone(g)) CHECK(pcMinigameSeatSetting(g, 0) == MINIGAME_SEAT_PLAYER);
    }
    seatSetting[1] = 7; /* no such seat: the minigame's own */
    CHECK(pcMinigameSeatSetting(MINIGAME_CARDS, 1) == MINIGAME_SEAT_COM &&
          pcMinigameSeatSetting(MINIGAME_POP, 1) == MINIGAME_SEAT_NOBODY);
    pcMinigameSetSeat(0, MINIGAME_SEAT_COM);
    pcMinigameSetSeat(1, 9);
    CHECK(seatSetting[0] == 1 && seatSetting[1] == -1 && saves == 6);
    pcMinigameSetSeat(0, MINIGAME_SEAT_PLAYER);
    pcMinigameSetSeat(1, MINIGAME_SEAT_PLAYER);
    pcMinigameSetSeat(1, -1);
    CHECK(seatSetting[0] == 0 && seatSetting[1] == -1 && saves == 9);
    saves = 4;
    /* The seats' terms: bit 4 where the second side is the port's to play, bit 5 the COM on the first side,
     * bit 6 the port's COM on the second; and back. */
    CHECK(pcMinigameAlone(MINIGAME_METRONOME) && pcMinigameAlone(MINIGAME_POP) && pcMinigameAlone(MINIGAME_BALLOONS));
    CHECK(!pcMinigameAlone(MINIGAME_CARDS) && !pcMinigameAlone(MINIGAME_RPS) && !pcMinigameAlone(MINIGAME_COUNT));
    CHECK(pcMinigameComSides(MINIGAME_CARDS) == 3 && pcMinigameComSides(MINIGAME_RPS) == 3 &&
          pcMinigameComSides(MINIGAME_COUNT) == 0 && pcMinigameComSides(-1) == 0);
    for (int g = 0; g < MINIGAME_COUNT; g++) {
        for (int one = MINIGAME_SEAT_PLAYER; one <= MINIGAME_SEAT_NOBODY; one++) {
            for (int two = MINIGAME_SEAT_PLAYER; two <= MINIGAME_SEAT_NOBODY; two++) {
                int terms = pcMinigameTermsSeats(g, 0, one, two);
                int sides = pcMinigameComSides(g);
                int can = one != MINIGAME_SEAT_NOBODY && !(one == MINIGAME_SEAT_COM && !(sides & 1)) &&
                          !(two == MINIGAME_SEAT_COM && !(sides & 2)) &&
                          !(two == MINIGAME_SEAT_NOBODY && (!pcMinigameAlone(g) || one != MINIGAME_SEAT_PLAYER));
                CHECK((terms >= 0) == can);
                if (terms < 0) continue;
                CHECK(pcMinigameValid(g, terms) && pcMinigameSeat(g, terms, 0) == one &&
                      pcMinigameSeat(g, terms, 1) == two);
                CHECK(MINIGAME_TERMS_COM(terms, 0) == (one == MINIGAME_SEAT_COM));
                /* bit 4: the second side is the port's to play, for a second player or its own COM */
                CHECK((pcMinigamePlayers(terms) == 2) ==
                      (two == MINIGAME_SEAT_PLAYER || (two == MINIGAME_SEAT_COM && pcMinigameAlone(g))));
            }
        }
    }
    CHECK(pcMinigameTermsSeats(MINIGAME_RPS, 0, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_COM) == 0 &&
          pcMinigameTermsSeats(MINIGAME_RPS, 0, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_PLAYER) == 0x10);
    CHECK(pcMinigameTermsSeats(MINIGAME_RPS, 0, MINIGAME_SEAT_COM, MINIGAME_SEAT_COM) == 0x20 &&
          pcMinigameTermsSeats(MINIGAME_RPS, 0, MINIGAME_SEAT_COM, MINIGAME_SEAT_PLAYER) == 0x30);
    CHECK(pcMinigameTermsSeats(MINIGAME_CARDS, 3, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_COM) == 3 &&
          pcMinigameTermsSeats(MINIGAME_CARDS, 3, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_PLAYER) == 0x13 &&
          pcMinigameTermsSeats(MINIGAME_CARDS, 5, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_COM) == -1);
    /* the card table's near side: the port's COM against the game's own, or against player 2 */
    CHECK(pcMinigameTermsSeats(MINIGAME_CARDS, 3, MINIGAME_SEAT_COM, MINIGAME_SEAT_COM) == 0x23 &&
          pcMinigameTermsSeats(MINIGAME_CARDS, 3, MINIGAME_SEAT_COM, MINIGAME_SEAT_PLAYER) == 0x33);
    CHECK(pcMinigameTermsSeats(MINIGAME_POP, 1, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_NOBODY) == 1 &&
          pcMinigameTermsSeats(MINIGAME_POP, 1, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_PLAYER) == 0x11);
    CHECK(pcMinigameTermsSeats(MINIGAME_COUNT, 0, MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_PLAYER) == -1 &&
          pcMinigameTermsSeats(MINIGAME_RPS, 0, 5, MINIGAME_SEAT_PLAYER) == -1 &&
          pcMinigameTermsSeats(MINIGAME_RPS, 0, MINIGAME_SEAT_PLAYER, 5) == -1);
    /* a COM bit with no COM for that side, or the second side's without the second side: no terms */
    CHECK(!pcMinigameValid(MINIGAME_RPS, 0x40) && !pcMinigameValid(MINIGAME_RPS, 0x50) &&
          !pcMinigameValid(MINIGAME_RPS, 0x80) && !pcMinigameValid(MINIGAME_POP, 0x40));

    /* The fair's level, kept within Easy and Hard; a minigame's opponent as set is its card player or its level. */
    CHECK(pcMinigameLevelSetting() == 0);
    pcMinigameSetLevel(1);
    CHECK(levelSetting == 1 && saves == 5 && pcMinigameLevelSetting() == 1);
    opponentSetting = 3;
    CHECK(pcMinigameOpponentSetting(MINIGAME_CARDS) == 3 && pcMinigameOpponentSetting(MINIGAME_POP) == 1);
    CHECK(pcMinigameOpponentSetting(MINIGAME_BALLOONS) == 1);
    CHECK(pcMinigameOpponentSetting(MINIGAME_RPS) == 0 && pcMinigameOpponentSetting(MINIGAME_METRONOME) == 0);
    levelSetting = 7;
    CHECK(pcMinigameLevelSetting() == 0);
    pcMinigameSetLevel(5);
    CHECK(levelSetting == 0 && saves == 6);

    /* The start without a kept game: Fei alone, on foot, at the opponent's entrance of the card table. */
    memset(&gameState, 0, sizeof gameState);
    gameState.m22B1_isOnGear[0] = 1;
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTerms(MINIGAME_CARDS, 0, 1), NULL);
    CHECK(gameState.m231A_fieldID == 321 && gameState.m2320_worldmapMode == 4);
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 255 &&
          gameState.m1D34_currentParty[2] == 255);
    CHECK(gameState.m1D30_partyMemberBitField & 1);
    CHECK(gameState.m22B1_isOnGear[0] == 0);

    /* With one: its members in their order (an empty slot between them closed up), by their names. */
    static GameState kept;
    static GameState alone;
    memset(&kept, 0, sizeof kept);
    kept.m1D34_currentParty[0] = 2;
    kept.m1D34_currentParty[1] = 255;
    kept.m1D34_currentParty[2] = 5;
    memcpy(kept.m0_names[2], "Hyuga", 6);
    memcpy(kept.m0_names[5], "Ricardo", 8);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTerms(MINIGAME_CARDS, 4, 2), &kept); /* two players: the same start */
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

    /* Rock-paper-scissors: Fei alone in the Lahan house from the village's door, with gold for the stakes,
     * whoever the kept game's party is; under the kept game's name for him. */
    memset(&kept, 0, sizeof kept);
    kept.m1D34_currentParty[0] = 2;
    kept.m1D34_currentParty[1] = 0;
    kept.m1D34_currentParty[2] = 255;
    memcpy(kept.m0_names[0], "Wong", 5);
    memcpy(kept.m0_names[2], "Hyuga", 6);
    memset(&gameState, 0, sizeof gameState);
    gameState.m2320_worldmapMode = 9;
    pcMinigameStartState(MINIGAME_RPS, 0, &kept);
    CHECK(gameState.m231A_fieldID == 7 && gameState.m2320_worldmapMode == 0);
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 255 &&
          gameState.m1D34_currentParty[2] == 255);
    CHECK(gameState.m1924_gold >= 50 * 2 * MINIGAME_RPS_WINS); /* the script's 50G a throw, however the match goes */
    CHECK(memcmp(gameState.m0_names[0], "Wong", 5) == 0 && gameState.m0_names[2][0] == 0);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_RPS, 0, NULL);
    CHECK(gameState.m231A_fieldID == 7 && gameState.m1D34_currentParty[0] == 0 && gameState.m1924_gold >= 500);

    /* The metronome: the kept game's leader alone in the room, with nobody else in it (its variable 0x204) and
     * the house's music asked of the start; the bank's counters (0x206, 0x208, 0x20A) at zero. */
    memset(&kept, 0, sizeof kept);
    kept.m1D34_currentParty[0] = 5;
    kept.m1D34_currentParty[1] = 0;
    kept.m1D34_currentParty[2] = 2;
    memcpy(kept.m0_names[5], "Ricardo", 8);
    memset(&gameState, 0, sizeof gameState);
    gameState.m2320_worldmapMode = 9;
    CHECK(keptMusic == -1);
    pcMinigameStartState(MINIGAME_METRONOME, 0, &kept);
    CHECK(gameState.m231A_fieldID == 237 && gameState.m2320_worldmapMode == 0);
    CHECK(gameState.m1D34_currentParty[0] == 5 && gameState.m1D34_currentParty[1] == 255 &&
          gameState.m1D34_currentParty[2] == 255);
    CHECK(memcmp(gameState.m0_names[5], "Ricardo", 8) == 0);
    CHECK((gameState.m1930_fieldVarsBackup[0x204 / 2] & 0x48) == 0x48);
    CHECK(gameState.m1930_fieldVarsBackup[0x206 / 2] == 0 && gameState.m1930_fieldVarsBackup[0x208 / 2] == 0 &&
          gameState.m1930_fieldVarsBackup[0x20A / 2] == 0);
    CHECK(keptMusic == 0x47);
    keptMusic = -1;
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_METRONOME, 0, NULL);
    CHECK(gameState.m231A_fieldID == 237 && gameState.m1D34_currentParty[0] == 0 &&
          gameState.m1D34_currentParty[1] == 255 && keptMusic == 0x47);
    keptMusic = -1;
    pcMinigameStartState(MINIGAME_CARDS, 0, NULL); /* the others ask for no music: their scripts play their own */
    pcMinigameStartState(MINIGAME_RPS, 0, NULL);
    CHECK(keptMusic == -1);

    /* Merry Go Pop: the kept game's leader alone in the balloon game's field, played before (variable 0x88 bit
     * 10: the barker offers the levels), on either level. */
    memset(&gameState, 0, sizeof gameState);
    gameState.m2320_worldmapMode = 9;
    pcMinigameStartState(MINIGAME_POP, 1, &kept);
    CHECK(gameState.m231A_fieldID == 127 && gameState.m2320_worldmapMode == 0);
    CHECK(gameState.m1D34_currentParty[0] == 5 && gameState.m1D34_currentParty[1] == 255 &&
          gameState.m1D34_currentParty[2] == 255);
    CHECK(gameState.m1930_fieldVarsBackup[0x88 / 2] == 1 << 10);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_POP, 0, NULL);
    CHECK(gameState.m231A_fieldID == 127 && gameState.m1D34_currentParty[0] == 0 &&
          gameState.m1D34_currentParty[1] == 255 && (gameState.m1930_fieldVarsBackup[0x88 / 2] & (1 << 10)));
    CHECK(keptMusic == -1);
    /* for two players the party's second member stays, as player 2's; a party of one (or no kept game) gets
     * Elly beside Fei, and Fei beside Elly */
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_POP, 0x10, &kept);
    CHECK(gameState.m231A_fieldID == 127 && gameState.m1D34_currentParty[0] == 5 &&
          gameState.m1D34_currentParty[1] == 0 && gameState.m1D34_currentParty[2] == 255);
    CHECK((gameState.m1D30_partyMemberBitField & ((1 << 5) | 1)) == ((1 << 5) | 1));
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_POP, 0x11, NULL);
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 1 &&
          gameState.m1D34_currentParty[2] == 255 && gameState.m1D30_partyMemberBitField == 3);
    alone = kept;
    alone.m1D34_currentParty[0] = 1;
    alone.m1D34_currentParty[1] = 255;
    alone.m1D34_currentParty[2] = 255;
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_POP, 0x10, &alone);
    CHECK(gameState.m1D34_currentParty[0] == 1 && gameState.m1D34_currentParty[1] == 0 &&
          gameState.m1D30_partyMemberBitField == 3);

    /* Whose Balloons: the same in its own field, its own "played before" bit (11). */
    memset(&gameState, 0, sizeof gameState);
    gameState.m2320_worldmapMode = 9;
    pcMinigameStartState(MINIGAME_BALLOONS, 0, &kept);
    CHECK(gameState.m231A_fieldID == 128 && gameState.m2320_worldmapMode == 0);
    CHECK(gameState.m1D34_currentParty[0] == 5 && gameState.m1D34_currentParty[1] == 255 &&
          gameState.m1D34_currentParty[2] == 255);
    CHECK(gameState.m1930_fieldVarsBackup[0x88 / 2] == 1 << 11 && keptMusic == -1);
    /* for two players the second member stays or is given, as in Merry Go Pop */
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_BALLOONS, 0x11, &kept);
    CHECK(gameState.m231A_fieldID == 128 && gameState.m1D34_currentParty[0] == 5 &&
          gameState.m1D34_currentParty[1] == 0 && gameState.m1D34_currentParty[2] == 255);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_BALLOONS, 0x10, NULL);
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 1 &&
          gameState.m1D34_currentParty[2] == 255 && gameState.m1D30_partyMemberBitField == 3);

    /* Who plays: how many of a match's players choose a character, and the terms that name them. */
    CHECK(pcMinigameChoosers(MINIGAME_RPS, 1) == 0 && pcMinigameChoosers(MINIGAME_RPS, 2) == 0);
    CHECK(pcMinigameChoosers(MINIGAME_CARDS, 2) == 2 && pcMinigameChoosers(MINIGAME_METRONOME, 2) == 1);
    CHECK(pcMinigameChoosers(MINIGAME_POP, 1) == 1 && pcMinigameChoosers(MINIGAME_POP, 2) == 2 &&
          pcMinigameChoosers(MINIGAME_BALLOONS, 2) == 2);
    int both = pcMinigameTermsAs(MINIGAME_POP, 0x11, 3, 6);
    CHECK(both == (0x11 | 4 << 8 | 7 << 13) && pcMinigameValid(MINIGAME_POP, both));
    CHECK(MINIGAME_TERMS_CHARACTER(both, 0) == 3 && MINIGAME_TERMS_CHARACTER(both, 1) == 6);
    CHECK(MINIGAME_TERMS_CHARACTER(0x11, 0) == -1 && MINIGAME_TERMS_CHARACTER(0x11, 1) == -1);
    CHECK(pcMinigameOpponent(both) == 1 && pcMinigamePlayers(both) == 2); /* the same terms beside them */
    CHECK(pcMinigameTermsAs(MINIGAME_POP, 0x11, -1, -1) == 0x11 &&
          pcMinigameTermsAs(MINIGAME_POP, 0x11, 10, -1) == (0x11 | 11 << 8));
    CHECK(pcMinigameTermsAs(MINIGAME_POP, 0x11, 3, 3) == -1 && pcMinigameTermsAs(MINIGAME_POP, 0x11, 11, -1) == -1);
    CHECK(pcMinigameTermsAs(MINIGAME_POP, 0x11, -2, -1) == -1 && pcMinigameTermsAs(MINIGAME_POP, -1, 0, 1) == -1);
    CHECK(pcMinigameTermsAs(MINIGAME_POP, 1, 3, 6) == -1); /* one player: no second character */
    CHECK(pcMinigameTermsAs(MINIGAME_RPS, 0, 0, -1) == -1 && pcMinigameTermsAs(MINIGAME_RPS, 0x10, -1, -1) == 0x10);
    /* the card table seats sixteen on either side: the eleven, then its own five card players */
    CHECK(pcMinigameLooks(MINIGAME_CARDS) == 16 && pcMinigameLooks(MINIGAME_POP) == 11 &&
          pcMinigameLooks(MINIGAME_COUNT) == 0);
    CHECK(pcMinigameChoosers(MINIGAME_CARDS, 1) == 2 && pcMinigameChoosers(MINIGAME_CARDS, 2) == 2);
    CHECK(pcMinigameTermsAs(MINIGAME_CARDS, 0x12, 2, 3) == (0x12 | 3 << 8 | 4 << 13) &&
          pcMinigameTermsAs(MINIGAME_CARDS, 0x12, 2, -1) == (0x12 | 3 << 8));
    CHECK(pcMinigameTermsAs(MINIGAME_CARDS, 2, 15, 11) == (2 | 16 << 8 | 12 << 13) &&
          pcMinigameValid(MINIGAME_CARDS, 2 | 16 << 8 | 12 << 13));
    CHECK(pcMinigameTermsAs(MINIGAME_CARDS, 2, 16, -1) == -1 && pcMinigameTermsAs(MINIGAME_CARDS, 2, 11, 11) == -1 &&
          pcMinigameTermsAs(MINIGAME_CARDS, 2, -1, 16) == -1);
    CHECK(MINIGAME_TERMS_CHARACTER(2 | 16 << 8 | 12 << 13, 0) == 15 && MINIGAME_TERMS_CHARACTER(2 | 16 << 8 | 12 << 13, 1) == 11);
    CHECK(!pcMinigameValid(MINIGAME_POP, 0x11 | 4 << 8 | 4 << 13) && !pcMinigameValid(MINIGAME_POP, 0x11 | 12 << 8));
    CHECK(!pcMinigameValid(MINIGAME_POP, 1 | 4 << 13) && !pcMinigameValid(MINIGAME_RPS, 1 << 8));
    CHECK(pcMinigameValid(MINIGAME_METRONOME, 0x10 | 6 << 8) && !pcMinigameValid(MINIGAME_METRONOME, 0x10 | 6 << 13));
    CHECK(pcMinigameValid(MINIGAME_CARDS, 0x14 | 10 << 8) && !pcMinigameValid(MINIGAME_CARDS, 0x15 | 10 << 8));
    CHECK(!pcMinigameValid(MINIGAME_POP, 0x40000 | 0x11));

    /* A character named plays, whoever the kept game's party is, under the kept game's name; in the card game
     * alone, where the party would have been asked who plays. */
    memset(&kept, 0, sizeof kept);
    kept.m1D34_currentParty[0] = 5;
    kept.m1D34_currentParty[1] = 0;
    kept.m1D34_currentParty[2] = 2;
    memcpy(kept.m0_names[8], "Balthasar", 10);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTermsAs(MINIGAME_CARDS, 2, 8, -1), &kept);
    CHECK(gameState.m231A_fieldID == 321 && gameState.m2320_worldmapMode == 6);
    CHECK(gameState.m1D34_currentParty[0] == 8 && gameState.m1D34_currentParty[1] == 255 &&
          gameState.m1D34_currentParty[2] == 255 && gameState.m1D30_partyMemberBitField == 1 << 8);
    CHECK(memcmp(gameState.m0_names[8], "Balthasar", 10) == 0);
    /* The card table's two sides. A character across the table is in the party too, beside the near side's
     * (the game loads the party's sprites); a card player on the near side is a look on the leader's actor,
     * which is Fei's whoever sits across (one pace for the five card players). */
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTermsAs(MINIGAME_CARDS, 4, 8, 1), &kept);
    CHECK(gameState.m2320_worldmapMode == 8 && gameState.m1D34_currentParty[0] == 8 &&
          gameState.m1D34_currentParty[1] == 1 && gameState.m1D34_currentParty[2] == 255);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTermsAs(MINIGAME_CARDS, 0x10, 14, 1), &kept);
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 1 &&
          gameState.m1D34_currentParty[2] == 255);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTermsAs(MINIGAME_CARDS, 0x10, 14, 0), &kept); /* Fei across */
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 255);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTermsAs(MINIGAME_CARDS, 0, 14, 12), &kept);
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 255);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTermsAs(MINIGAME_CARDS, 0, -1, 5), &kept); /* the kept leader across */
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 5 &&
          gameState.m1D34_currentParty[2] == 255);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_CARDS, pcMinigameTermsAs(MINIGAME_CARDS, 0, -1, 15), &kept); /* a card player across: the party */
    CHECK(gameState.m1D34_currentParty[0] == 5 && gameState.m1D34_currentParty[1] == 0 &&
          gameState.m1D34_currentParty[2] == 2);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_METRONOME, pcMinigameTermsAs(MINIGAME_METRONOME, 0x10, 3, -1), &kept);
    CHECK(gameState.m231A_fieldID == 237 && gameState.m1D34_currentParty[0] == 3 &&
          gameState.m1D34_currentParty[1] == 255);
    keptMusic = -1;
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_BALLOONS, pcMinigameTermsAs(MINIGAME_BALLOONS, 1, 4, -1), NULL);
    CHECK(gameState.m231A_fieldID == 128 && gameState.m1D34_currentParty[0] == 4 &&
          gameState.m1D34_currentParty[1] == 255);
    /* a fair game for two: both named; one named, and the other the party's next member who is not that one
     * (else Elly, or Fei beside Elly) */
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_POP, pcMinigameTermsAs(MINIGAME_POP, 0x10, 6, 7), &kept);
    CHECK(gameState.m1D34_currentParty[0] == 6 && gameState.m1D34_currentParty[1] == 7 &&
          gameState.m1D34_currentParty[2] == 255 && gameState.m1D30_partyMemberBitField == (1 << 6 | 1 << 7));
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_POP, pcMinigameTermsAs(MINIGAME_POP, 0x10, 0, -1), &kept); /* the party's second */
    CHECK(gameState.m1D34_currentParty[0] == 0 && gameState.m1D34_currentParty[1] == 5);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_POP, pcMinigameTermsAs(MINIGAME_POP, 0x10, -1, 5), &kept); /* the party's leader */
    CHECK(gameState.m1D34_currentParty[0] == 5 && gameState.m1D34_currentParty[1] == 0);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_POP, pcMinigameTermsAs(MINIGAME_POP, 0x10, -1, 9), &kept);
    CHECK(gameState.m1D34_currentParty[0] == 5 && gameState.m1D34_currentParty[1] == 9);
    memset(&gameState, 0, sizeof gameState);
    pcMinigameStartState(MINIGAME_BALLOONS, pcMinigameTermsAs(MINIGAME_BALLOONS, 0x10, 1, -1), NULL);
    CHECK(gameState.m1D34_currentParty[0] == 1 && gameState.m1D34_currentParty[1] == 0);

    /* Who a match would start with, from the game in memory (the menu's rows): the same answer as the start's. */
    int who[2] = {7, 7};
    memset(&gameState, 0, sizeof gameState);
    gameState.m1D34_currentParty[0] = 2;
    gameState.m1D34_currentParty[1] = 3;
    gameState.m1D34_currentParty[2] = 255;
    pcMinigameWho(MINIGAME_POP, 0x10, 1, who);
    CHECK(who[0] == 2 && who[1] == 3);
    pcMinigameWho(MINIGAME_POP, 0x10, 0, who); /* no game loaded: Fei's party */
    CHECK(who[0] == 0 && who[1] == 1);
    pcMinigameWho(MINIGAME_POP, pcMinigameTermsAs(MINIGAME_POP, 0x10, 3, -1), 1, who);
    CHECK(who[0] == 3 && who[1] == 2);
    pcMinigameWho(MINIGAME_POP, 1, 1, who);
    CHECK(who[0] == 2 && who[1] == -1);
    pcMinigameWho(MINIGAME_CARDS, 0x12, 1, who); /* across the table: the card player of the opponent's number */
    CHECK(who[0] == 2 && who[1] == MINIGAME_CHARACTERS + 2);
    pcMinigameWho(MINIGAME_CARDS, pcMinigameTermsAs(MINIGAME_CARDS, 2, 13, -1), 1, who); /* ... or the next */
    CHECK(who[0] == 13 && who[1] == 14);
    pcMinigameWho(MINIGAME_CARDS, pcMinigameTermsAs(MINIGAME_CARDS, 4, -1, 2), 1, who); /* the leader across: the next member */
    CHECK(who[0] == 3 && who[1] == 2);
    pcMinigameWho(MINIGAME_METRONOME, pcMinigameTermsAs(MINIGAME_METRONOME, 0x10, 10, -1), 1, who);
    CHECK(who[0] == 10 && who[1] == -1);
    pcMinigameWho(MINIGAME_RPS, 0x10, 1, who); /* Fei's game */
    CHECK(who[0] == 0 && who[1] == -1);

    /* The characters' settings: none chosen, or one of the eleven. */
    saves = 0;
    CHECK(pcMinigameCharacterSetting(MINIGAME_POP, 0) == -1 && pcMinigameCharacterSetting(MINIGAME_POP, 1) == -1);
    pcMinigameSetCharacter(0, 4);
    pcMinigameSetCharacter(1, 10);
    CHECK(characterSetting[0] == 4 && characterSetting[1] == 10 && saves == 2);
    CHECK(pcMinigameCharacterSetting(MINIGAME_POP, 0) == 4 && pcMinigameCharacterSetting(MINIGAME_POP, 1) == 10);
    pcMinigameSetCharacter(1, 11); /* a card player: at the card table alone */
    CHECK(characterSetting[1] == 11 && pcMinigameCharacterSetting(MINIGAME_POP, 1) == -1 &&
          pcMinigameCharacterSetting(MINIGAME_CARDS, 1) == 11);
    pcMinigameSetCharacter(1, 16);
    CHECK(characterSetting[1] == -1 && pcMinigameCharacterSetting(MINIGAME_CARDS, 1) == -1);
    characterSetting[0] = 42;
    CHECK(pcMinigameCharacterSetting(MINIGAME_POP, 0) == -1);

    /* XG_MINIGAME_END=<vblank>:<result>: nothing before that vblank, the result once at or after it. */
    setenv("XG_MINIGAME_END", "500:2", 1);
    vblank = 499;
    CHECK(pcMinigameEndAsked() == 0);
    vblank = 503;
    CHECK(pcMinigameEndAsked() == 2);
    CHECK(pcMinigameEndAsked() == 0);
    vblank = 9000;
    CHECK(pcMinigameEndAsked() == 0);

    marker();

    if (failures) {
        fprintf(stderr, "minigametest: %d failure(s)\n", failures);
        return 1;
    }
    printf("minigametest: ok\n");
    return 0;
}
