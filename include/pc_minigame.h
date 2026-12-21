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
 *                                          (Rematch / Leave), and what a
 *                                          minigame's script needs changed
 *   port/src/ui/arena.cpp                  the menu's page (minigamesMenu)
 *
 * A minigame runs as the story plays it, from its own field script. The
 * match ends where that script leaves the field (the story's way back to
 * the room it was started from): the field holds there, the players choose
 * Rematch or Leave, and nothing the script wrote (gold, items, story
 * variables) outlives the match, since the kept game comes back whole.
 */

#ifdef __cplusplus
extern "C" {
#endif

enum {
    MINIGAME_CARDS, /* the card game */
    MINIGAME_COUNT,
};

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
/* fieldEntryPoint, each frame: the prompt's step. */
void pcMinigameFieldTick(void);

#ifdef __cplusplus
}
#endif

#endif /* PC_MINIGAME_H */
