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
 * for two players, once both have made the match's count of stops): the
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
#define MINIGAME_METRONOME_STOPS 5 /* the metronome for two players: the stops each makes */

/* A match's terms (the arena match's config): the opponent in the low four
 * bits (the card game's: 0..4; the fair's games: the level, 0 Easy, 1 Hard),
 * and bit 4 set where a second player plays the opponent's side on the
 * second controller. */
#define MINIGAME_TERMS_OPPONENT(terms) ((terms) & 0xF)
#define MINIGAME_TERMS_TWO_PLAYERS(terms) (((terms) >> 4) & 1)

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

/* Field (port/src/game/field/minigame_field.c).
 * A script's change of field (src/field/f_80091944.c): 1 in a minigame match,
 * where the change is the match's end: the op does nothing and runs again
 * next frame, as it does while the field cannot leave yet. */
int pcMinigameHoldsFieldChange(void);
/* updateFieldInputs: while the match's end asks Rematch / Leave, the
 * dialogue's own presses are the prompt's (1: none reach the windows). */
int pcMinigamePromptOn(void);
/* fieldEntryPoint, each frame: a counted match's throws, the second player's
 * play, the prompt's step. */
void pcMinigameFieldTick(void);

#ifdef __cplusplus
}
#endif

#endif /* PC_MINIGAME_H */
