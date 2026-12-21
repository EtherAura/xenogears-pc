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
 * Settings (settings.ini, XG_<KEY>):
 *   minigame_cards_opponent  the card game's opponent, 0 (default) to 4 in
 *                            the order above
 * XG_ARENA_MATCH=<vblank>:minigame,cards[,<opponent>] asks for a match as the
 * menu does (system/arena.c's header); XG_MINIGAME_END=<vblank>:<result> ends
 * its game there (1 player 1 wins, 2 the opponent, 3 a draw), as the
 * minigame's own script ends it.
 */

#include "pc_minigame.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MINIGAME_CARD_OPPONENTS 5 /* (the minigames, MINIGAME_*: include/pc_minigame.h) */

/* A minigame's word in XG_ARENA_MATCH ("cards"); NULL past the list. The
 * minigame of a word; -1 none. */
const char* pcMinigameId(int game);
int pcMinigameFind(const char* id);
/* A match's terms: the arena match's config for this minigame against that
 * opponent (-1 where there is no such match), and whether a config is one. */
int pcMinigameTerms(int game, int opponent);
int pcMinigameValid(int game, int config);
int pcMinigameOpponent(int config);

int pcMinigameCardsOpponentSetting(void);
void pcMinigameSetCardsOpponent(int opponent);

#ifdef __cplusplus
}
#endif

#endif /* PORT_MINIGAME_H */
