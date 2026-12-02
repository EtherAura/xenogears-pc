#ifndef PORT_GAME_BATTLE_FX_SCREEN_RIPPLE_FXVIEW_H
#define PORT_GAME_BATTLE_FX_SCREEN_RIPPLE_FXVIEW_H

/*
 * The screen ripple (the battle start's shatter) for the effects viewer
 * (fxview.c, PC only): its blocking loop stepped by the extras' clock, for
 * port/src/game/battle/fxview.c and port/src/extras/sprites_game.c.
 */

#include "common.h"
#include "psyq.h"

void battleFxScreenViewStart(void); /* the picture taken, the ripple started */
s32 battleFxScreenViewActive(void);
s32 battleFxScreenViewState(void);  /* frames left */
void battleFxScreenViewStep(OTag* ot, s32 parity, s32 advance);

#endif /* PORT_GAME_BATTLE_FX_SCREEN_RIPPLE_FXVIEW_H */
