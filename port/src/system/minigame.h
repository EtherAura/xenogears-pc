#ifndef PORT_MINIGAME_H
#define PORT_MINIGAME_H

/*
 * Minigames (F1 > Extras > Minigames, port/src/ui/arena.cpp; xg-4zrl):
 * the game's own field minigames as Extra matches. A match is one of the
 * Battle arena's (system/arena.c ARENA_MATCH_MINIGAME: the game kept in
 * memory, a soft reset into the minigame's canonical start, Rematch / Leave
 * at its end, the kept game back exactly as it was, so nothing a match wins
 * or loses reaches the save). This file knows each minigame's start; the
 * game's side is include/pc_minigame.h and port/src/game/field/
 * minigame_field.c.
 *
 * The card game (MINIGAME_CARDS): the Thames card table, field 321, the
 * same script on every disc. It reads no story state and writes none: the
 * opponent is the entrance it is entered by, and its prizes are the rooms'
 * it returns to. Entrances 0-3 explain the rules first; 4-8 are the games,
 * in the order of their skill (how often the opponent plays a card that
 * fits, and how fast it walks to it):
 *   4  the boy at the supply entrance      7  Queenie, on the working deck
 *   5  the man in the beer hall            8  Kanna, in the snowfield hideout
 *   6  Big Joe, on the gangplank              (never a wrong card)
 * A match enters at 4 + the opponent, with the kept game's party to choose
 * the player from (Fei before a game is loaded).
 *
 * Two players (the terms' bit 4): the same game, with the second controller
 * playing the opponent's side in place of the COM (minigame_field.c says
 * how); the opponent chosen is then who player 2 plays as. The keyboard can
 * be player 2's, as in the other matches (arena_player2_keyboard).
 *
 * Online (system/netplay.c, NP_MODE_MINIGAME): the two-player match with
 * player 2 on the other machine, the host's choice of minigame and terms.
 * Its start has no kept game (arena.c pcArenaSessionMinigame): Fei plays
 * (the fair's games: Fei, and Elly as player 2). The minigames offered
 * online are pcMinigameOnline's.
 *
 * Rock-paper-scissors (MINIGAME_RPS): the game in the Lahan house, field 7,
 * Fei against the husband, from the village's door (entrance 0) in a fresh
 * game, where the house is as the story first shows it. The husband's talk
 * is the whole game, one decided throw a talk for a stake of 50G; a match
 * is the first to MINIGAME_RPS_WINS throws (minigame_field.c says how the
 * talks follow each other). The script plays Fei's own actor, so Fei plays
 * alone, with gold for any number of throws. Its opponent is 0. For two
 * players the husband is player 2, and both choose their throw unseen.
 *
 * The metronome (MINIGAME_METRONOME): the "Metronome Piggy Bank" in a room
 * in Nortune, field 237. Its talk is the whole game: it swings the arm, a
 * press stops it, a stop in the middle pays and counts a run, and after
 * each stop the bank asks whether to go on. A match is one such sitting,
 * from the first talk to the answer that ends it; its result is the longest
 * run. The start is the kept game's leader alone (Fei before a game is
 * loaded) in the room as the story leaves it once its scenes are over (its
 * variable 0x204 with 0x48 set: nobody else in it, nothing to walk into),
 * with the music of the house around it, which the room's script does not
 * start by then. The bank's own counters (the run, the longest run, what it
 * has paid of its 60000G) start at zero in the fresh game. For two players
 * the stops are taken in turns at the same arm, MINIGAME_METRONOME_STOPS
 * each, and the one with more stops in the middle wins (minigame_field.c).
 *
 * Merry Go Pop (MINIGAME_POP): the balloon game in the fair's tent, field
 * 127. Loading the field starts it: its barker's update routine is the
 * game (the tent's own barker, field 126, only takes the 10G, asks who
 * plays and sends that one member in). So the start is the kept game's
 * leader alone in field 127, with the story's "played before" flag
 * (variable 0x88 bit 10), which makes the barker offer the levels in place
 * of a first play's explanation; the match's level (its terms' opponent: 0
 * Easy, 1 Hard) answers that choice. The game then runs to its own "Time's
 * up", score and prize, and the match ends where the script leaves for the
 * tent. The fee, the party change and the prize never reach the kept game.
 * For two players both walk the tent: the start keeps the party's second
 * member for player 2 (with a party of one, or none, Elly beside Fei, and
 * Fei beside Elly), the balloons each pops are counted apart, and the
 * player with more points wins (minigame_field.c).
 *
 * Whose Balloons (MINIGAME_BALLOONS): the tent's other game, field 128,
 * started and ended the same way (its "played before" flag is bit 11): the
 * children who drop in, their balloons to catch and give back, the bingo
 * board and the time are the script's. Its result is the balloons returned
 * and the bingos made. For two players both walk the tent as in Merry Go
 * Pop, each holds a balloon of their own, and the player who gave more
 * balloons back wins (minigame_field.c).
 *
 * Settings (settings.ini, XG_<KEY>):
 *   minigame                 the minigame chosen: cards (default), rps,
 *                            metronome, pop or balloons
 *   minigame_cards_opponent  the card game's opponent, 0 (default) to 4 in
 *                            the order above
 *   minigame_two_players     1: a second player plays the opponent's side,
 *                            or the fair's games beside player 1 (default
 *                            0: the COM does, or one plays alone)
 *   minigame_level           the fair's games' level: 0 Easy (default), 1 Hard
 * XG_ARENA_MATCH=<vblank>:minigame,<cards|rps|metronome|pop|balloons>[,<opponent>
 * [,<players>]] asks for a match as the menu does (system/arena.c's header;
 * players 1 or 2, the settings' without them); XG_MINIGAME_END=<vblank>:
 * <result> ends its game there (1 player 1 wins, 2 the opponent, 3 a draw),
 * as the minigame's own script ends it (rock-paper-scissors: at its next
 * throw's end; the metronome: once no talk runs, with the run it has; the
 * fair's games: their time runs out at the game's next test of it).
 */

#include "pc_minigame.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MINIGAME_CARD_OPPONENTS 5 /* (the minigames, MINIGAME_*: include/pc_minigame.h) */
#define MINIGAME_LEVELS 2         /* the fair's games: Easy, Hard */

/* A minigame's word in XG_ARENA_MATCH and the settings ("cards", "rps",
 * "metronome", "pop", "balloons"); NULL past the list. The minigame of a
 * word; -1 none. */
const char* pcMinigameId(int game);
int pcMinigameFind(const char* id);
/* A match's terms: the arena match's config for this minigame against that
 * opponent, for one player or two (-1 where there is no such match), and
 * whether a config is one. */
int pcMinigameTerms(int game, int opponent, int players);
int pcMinigameValid(int game, int config);
int pcMinigameOnline(int game); /* 1: its two-player match can be an online session's */
/* 1: its field is Disc 1's alone, so a match of it starts from that disc (arena.c pcArenaMinigameReady). The
 * card table is on both discs; Disc 2 keeps the Lahan house, the metronome's room and the fair's two tents
 * only as placeholders (port/src/cd/placeholder.c), on the US and the JP release alike. */
int pcMinigameDisc1(int game);
int pcMinigameOpponent(int config);
int pcMinigamePlayers(int config); /* 1 (against the COM, or alone), 2 */

int pcMinigameGameSetting(void); /* the minigame chosen (MINIGAME_*) */
void pcMinigameSetGame(int game);
int pcMinigameCardsOpponentSetting(void);
void pcMinigameSetCardsOpponent(int opponent);
int pcMinigameLevelSetting(void); /* the fair's games' level: 0 Easy, 1 Hard */
void pcMinigameSetLevel(int level);
int pcMinigameOpponentSetting(int game); /* a minigame's opponent as set: the card player, the level; else 0 */
int pcMinigamePlayersSetting(void); /* 1 or 2 */
void pcMinigameSetPlayers(int players);

#ifdef __cplusplus
}
#endif

#endif /* PORT_MINIGAME_H */
