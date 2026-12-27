#ifndef PC_TURNORDER_H
#define PC_TURNORDER_H

#ifdef PLATFORM_PC
#include "common.h"

/* Who acts next in battle (port/src/game/main/turnorder.c): the battle's clock
 * run ahead on a copy. It reads nothing of the game and draws no random
 * number; port/src/game/battle/turnclock.h fills the copy. */
#define PC_TURN_SLOTS 11 /* 0..2 the party, 3..10 the enemies */

typedef struct {
    u8 ready[PC_TURN_SLOTS];  /* 0 waits, 1 ready to act, 0xFF takes no turn */
    u8 speed[PC_TURN_SLOTS];  /* what a step takes off: 1, or 2 when hasted */
    u8 slowed[PC_TURN_SLOTS]; /* only the steps that turn the toggle to 0 count */
    u8 toggle[PC_TURN_SLOTS];
    u8 still[PC_TURN_SLOTS];  /* the wait stands still (an empty slot's too) */
    u8 held[PC_TURN_SLOTS];   /* a status timer runs down before the wait does */
    u8 timer[PC_TURN_SLOTS];  /* over only at exactly 0: at speed 2 an odd one never is */
    s16 wait[PC_TURN_SLOTS];  /* steps until ready */
    s16 after[PC_TURN_SLOTS]; /* the wait after its next turn, an estimate (pcTurnNextWait) */
    u8 order[PC_TURN_SLOTS];  /* the battle's random order of the slots, which settles who of several goes first */
    u8 entry;                 /* where in it the next look begins */
    s32 acting;               /* whose turn it is, -1 between turns */
    s32 forced;               /* who a script has made next, -1 nobody */
} PcTurnClock;

/* The next turns in order, at most max: their slots, and how many. The one
 * whose turn it is comes first, then the forced one. Fewer than max when
 * nobody else's clock runs. sure[i] is 1 for the turn going on and for a
 * fighter's first turn after it, whose wait the game has set already; 0 for a
 * later one, whose wait the game will roll.
 *
 * The clock is taken one step a picture. Where fighters become ready within a
 * few steps of each other, a slower picture or an estimated turn between them
 * can still swap two sure ones. */
s32 pcTurnForecast(const PcTurnClock* clock, u8* slots, u8* sure, s32 max);

/* The wait the game sets after a turn, without its random -3 to +4 and
 * without the used command's penalty. party: a party member's rule. */
s32 pcTurnNextWait(s32 agility, s32 party);

/* XG_TURN_ORDER: called once a picture, logs the order when a turn has begun
 * (pcArenaLog): who acts, then the next seven, the estimates in brackets. */
void pcTurnOrderLog(const PcTurnClock* clock);
#endif

#endif
