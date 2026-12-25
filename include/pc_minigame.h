#ifndef PC_MINIGAME_H
#define PC_MINIGAME_H

/*
 * Minigames (F1 > Extras > Minigames; xg-4zrl): the game's own field
 * minigames, each played as an Extra match (the Battle arena's: include/
 * pc_arena.h "Matches").
 *
 *   port/src/system/minigame.c (.h)        each minigame's terms and its
 *                                          canonical start (platform layer)
 *   port/src/system/arena.c                the match: kept game, start, return
 *   port/src/system/netplay.c              the same match between two machines
 *   port/src/game/field/minigame_field.c   the field's side: the match's end
 *                                          (Rematch / Leave), and the second
 *                                          player's side of a minigame
 *   port/src/ui/arena.cpp                  the menu's page (minigamesMenu)
 *
 * A minigame runs as the story plays it, from its own field script. The
 * match ends where that script leaves the field (the story's way back to
 * the room it was started from), or, where the script plays one throw a
 * talk and never leaves, once a player has the match's count of them, or
 * where the script itself asks whether to go on, once the player says no (or,
 * for two players, once both have had the arm until their first miss): the
 * field holds there, the players choose Rematch or Leave, and nothing the
 * script wrote (gold, items, story variables) outlives the match, since the
 * kept game comes back whole.
 */

#ifdef __cplusplus
extern "C" {
#endif

enum {
    MINIGAME_CARDS, /* the card game */
    MINIGAME_RPS,   /* rock-paper-scissors */
    MINIGAME_METRONOME, /* the Metronome Piggy Bank */
    MINIGAME_POP,   /* the fair's Merry Go Pop */
    MINIGAME_BALLOONS, /* the fair's Whose Balloons */
    MINIGAME_COUNT,
};

#define MINIGAME_RPS_WINS 5 /* rock-paper-scissors: the throws that win a match */

/* A match's terms (the arena match's config): the opponent in the low four
 * bits (the card game's: 0..4; the fair's games: the level, 0 Easy, 1 Hard),
 * bit 4 set where the second side is the port's to play (the opponent's
 * side, or in the fair's games a character of their own): a second player's
 * on the second controller, or with bit 6 the port's COM's; bit 5 set where
 * the port's COM plays the first side in player 1's place; and who plays,
 * where the minigame's field has an actor for every character: the first
 * side's character in bits 8-12 and the second's in bits 13-17, each the
 * character's id plus one (0: no choice, the party's own; the card table's
 * far side: the card player the opponent number names). With bit 4 clear
 * the second side is the game's own: its COM (the card players, the
 * husband), or nobody (the metronome and the fair's games, played alone).
 * The card table seats sixteen: the eleven characters, then its own five
 * card players (ids 11..15, in the opponents' order), on either side; the
 * opponent number is then how its COM plays, whoever it plays as. */
#define MINIGAME_TERMS_OPPONENT(terms) ((terms) & 0xF)
#define MINIGAME_TERMS_TWO_PLAYERS(terms) (((terms) >> 4) & 1)
#define MINIGAME_TERMS_COM(terms, side) (((terms) >> (5 + (side))) & 1) /* the port's COM plays side 0 or 1 */
#define MINIGAME_TERMS_CHARACTER(terms, player) ((int)(((terms) >> (8 + 5 * (player))) & 0x1F) - 1)
#define MINIGAME_CHARACTERS 11 /* the characters' ids: 0..10 */
#define MINIGAME_CARD_PLAYERS 5 /* the card table's own players: ids 11..15 there */
#define MINIGAME_LOOKS(game) ((game) == MINIGAME_CARDS ? MINIGAME_CHARACTERS + MINIGAME_CARD_PLAYERS : MINIGAME_CHARACTERS)

/* Platform (port/src/system/arena.c): the running match's minigame
 * (MINIGAME_*) and its terms (unless NULL); -1 outside a minigame match. */
int pcMinigameMatch(int* terms);
/* Platform (port/src/system/minigame.c): the match's canonical start written
 * into the fresh game; `kept` the kept game's GameState, NULL before a game
 * was loaded. */
void pcMinigameStartState(int game, int config, const void* kept);

/* Platform (port/src/system/minigame.c): XG_MINIGAME_END=<vblank>:<result>,
 * a harness's: the result the minigame's script is to end with now (1 player
 * 1 wins, 2 the opponent, 3 a draw), once; else 0. */
int pcMinigameEndAsked(void);

/* This machine's player, at the head of the actor in display pixels.
 * The field leaves the point on the platform's side for the overlay. */
void minigameMarkSet(float x, float y, unsigned int vblank);
void minigameMarkClear(void);

/* Field (port/src/game/field/minigame_field.c).
 * An online match (port/src/system/netplay.c's state hash): the field's
 * variables, where a minigame keeps what the game state does not hold (the
 * cards, the piles, the result), then the match's own counts (its score,
 * the throws chosen, the turn), as FNV-1a 32. */
unsigned int pcMinigameStateHash(void);
/* A script's change of field (src/field/f_80091944.c): 1 in a minigame match,
 * where the change is the match's end: the op does nothing and runs again
 * next frame, as it does while the field cannot leave yet. */
int pcMinigameHoldsFieldChange(void);
/* updateFieldInputs: while the match's end asks Rematch / Leave, the
 * dialogue's own presses are the prompt's (1: none reach the windows). */
int pcMinigamePromptOn(void);
/* fieldEntryPoint, each frame: a counted match's throws, the second player's
 * play, the prompt's step. */
void pcMinigameFieldTick(void);
/* A match whose second player walks (the fair's games for two): the party's
 * second member is that player's.
 * OP_UPDATE_CHARACTER (src/field/f_8009DA1C.c): 1 when this actor is the
 * second player's, with the second pad's words for it to move by as the
 * leader moves by the first's (`held`: the directions in the high four
 * bits; `pressed`: 0x80 the jump); else 0, and the actor follows the leader. */
int pcMinigameSecondPlayer(const void* actor, int* held, int* pressed);
/* updateEntityEventCode3 (src/field/f_8008083C.c): 1 while that actor runs
 * (the second pad's run button held). */
int pcMinigameSecondPlayerRuns(const void* actor);
/* updateScriptAndMoveEntities, after the leader's: the routines the second
 * player's actor starts by touching the others. */
void pcMinigameSecondPlayerTouches(void);
/* startScriptsForCollisions: the actor `by` starts an actor's routine by
 * touching it (3) or talking to it (2). 0: it does not start (the other
 * player's touch has that actor already); 1 everywhere else. */
int pcMinigameTouched(int by, int actor, int routine);
/* exectueEntitiesUpdateFunction (src/field/f_800A19B0.c), around an actor's
 * turn of the frame's script pass (`runs`: 1 before it, 0 after): what the
 * script keeps for one player and a match has for each. */
void pcMinigameScriptRun(int actor, int runs);
/* addDialogWindowsToOT (src/field/f_8007DCF8.c): 1 when the second pad's
 * confirm turns the dialogue's page this frame, as the first pad's does. */
int pcMinigameSecondConfirm(void);

#ifdef __cplusplus
}
#endif

#endif /* PC_MINIGAME_H */
