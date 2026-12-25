#ifndef PORT_SYSTEM_NEWGAMEPLUS_H
#define PORT_SYSTEM_NEWGAMEPLUS_H

#include "main/game_state.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    NGPLUS_LEVELS     = 1u << 0,
    NGPLUS_ITEMS      = 1u << 1,
    NGPLUS_GOLD       = 1u << 2,
    NGPLUS_EQUIPMENT  = 1u << 3,
    NGPLUS_DEATHBLOWS = 1u << 4,
    NGPLUS_ETHER      = 1u << 5,
    NGPLUS_GEARS      = 1u << 6
};

/* Carry the selected parts of a fully restored save into a separate New Game.
 * The story, including which members and Gears are available, stays fresh. */
void newGamePlusCarry(GameState* now, const GameState* old, unsigned what);

#ifdef __cplusplus
}
#endif

#endif
