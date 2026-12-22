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
static int twoSetting;
static int levelSetting;
static char gameSetting[16];
static int saves;

unsigned int hwVSyncCount(void) { return vblank; }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) {
    if (strcmp(key, "minigame_level") == 0) return levelSetting;
    return strcmp(key, "minigame_cards_opponent") == 0 ? opponentSetting : def;
}
int settingsBool(const char* key, int def) { return strcmp(key, "minigame_two_players") == 0 ? twoSetting : def; }
void settingsSetInt(const char* key, int value) {
    if (strcmp(key, "minigame_cards_opponent") == 0) opponentSetting = value;
    if (strcmp(key, "minigame_two_players") == 0) twoSetting = value;
    if (strcmp(key, "minigame_level") == 0) levelSetting = value;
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
    CHECK(!pcMinigameValid(MINIGAME_CARDS, 0x10 | MINIGAME_CARD_OPPONENTS) && !pcMinigameValid(MINIGAME_CARDS, 0x20));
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

    /* One player or two. */
    CHECK(pcMinigamePlayersSetting() == 1);
    pcMinigameSetPlayers(2);
    CHECK(twoSetting == 1 && saves == 3 && pcMinigamePlayersSetting() == 2);
    pcMinigameSetPlayers(1);
    CHECK(twoSetting == 0 && saves == 4 && pcMinigamePlayersSetting() == 1);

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
