#ifndef PC_TURNORDER_H
#define PC_TURNORDER_H

#ifdef PLATFORM_PC
#include "common.h"
#include "psyq.h"

/* Who acts next in battle: the battle's clock run ahead on a copy
 * (port/src/game/main/turnforecast.c), and the order as it is drawn
 * (turnorder.c). The forecast reads nothing of the game and draws no random
 * number; port/src/game/battle/turnclock.h fills the copy. */
#define PC_TURN_SLOTS 11 /* 0..2 the party, 3..10 the enemies */

/* Whether this picture shows the column or the enemy window. Separate from the saved Select toggle. */
s32* pcTurnSelectVisible(void);

typedef struct {
    u8 ready[PC_TURN_SLOTS];  /* 0 waits, 1 ready to act, 0xFF takes no turn */
    u8 speed[PC_TURN_SLOTS];  /* what a step takes off: 1, or 2 when hasted */
    u8 slowed[PC_TURN_SLOTS]; /* only the steps that turn the toggle to 0 count */
    u8 toggle[PC_TURN_SLOTS];
    u8 still[PC_TURN_SLOTS];  /* the wait stands still (an empty slot's too) */
    u8 held[PC_TURN_SLOTS];   /* a status timer runs down before the wait does */
    u8 timer[PC_TURN_SLOTS];  /* over only at exactly 0: at speed 2 an odd one never is */
    u8 slowTurns[PC_TURN_SLOTS];  /* the turns of its own until it is no longer slowed, 0 for good */
    u8 hasteTurns[PC_TURN_SLOTS]; /* the same for its haste */
    s16 wait[PC_TURN_SLOTS];  /* steps until ready */
    s16 after[PC_TURN_SLOTS]; /* the wait after its next turn, an estimate (pcTurnNextWait) */
    s16 low[PC_TURN_SLOTS];   /* the least and the most it can be: the random part and a command not used yet */
    s16 high[PC_TURN_SLOTS];
    u8 who[PC_TURN_SLOTS];    /* the slot's occupant in this battle (battleMonsterMapping): a turn can change its form */
    u8 order[PC_TURN_SLOTS];  /* the battle's random order of the slots, which settles who of several goes first */
    u8 entry;                 /* where in it the next look begins */
    u8 late;                  /* the clock's steps in a picture beside the first (PS1 frame rate) */
    u8 mostLate;              /* the most there can be */
    u8 extra;                 /* this picture's, whatever the frame rate: pcTurnHold looks for a slow device */
    s32 acting;               /* whose turn it is, -1 between turns */
    s32 forced;               /* who a script has made next, -1 nobody */
} PcTurnClock;

/* The next turns in order, at most max: their slots, and how many. The one
 * whose turn it is comes first, then the forced one. Fewer than max when
 * nobody else's clock runs. The list is sure from the top down (sure[i] is 1)
 * until a wait the game has yet to roll, or a command a member has yet to
 * choose, can bring another fighter up first; from there on it is an estimate.
 *
 * What a turn does can still change a sure place: someone falls or is brought
 * back, a status begins or ends, a script steps in. */
s32 pcTurnForecast(const PcTurnClock* clock, u8* slots, u8* sure, s32 max);

/* Holds the order still while a turn runs, so that it doesn't tell what an attack does before it lands: from a turn's
 * first picture, which comes before anything the turn does, until the turn ends, clock and shown (who stands in the
 * order, a bit per slot) are what they were in that picture. Called once a picture. In a turn it hasn't seen begin
 * (the order was off) it holds what is there now.
 *
 * It also sets mostLate on a device that doesn't hold 60 pictures a second: there late pictures are the rule too. */
void pcTurnHold(PcTurnClock* clock, u16* shown);

/* The clock takes at most so many steps in a picture beside the first (b_800BD1FC.c). */
#define PC_TURN_MOST_LATE 4

/* The random part of a wait. */
#define PC_TURN_ROLL_LOW (-3)
#define PC_TURN_ROLL_HIGH 4

/* The wait the game sets after a turn, without its random part. party: a
 * party member's rule, with what the used command takes off their agility. */
s32 pcTurnNextWait(s32 agility, s32 penalty, s32 party);

#define PC_TURN_PICTURE 16 /* the size of a place in the column */

/* An enemy's portrait, facing left. Entry zero and the outer pixel are clear. */
typedef struct {
    const u16* palette;
    const u8* pixels;
    s32 size;   /* PC_TURN_PICTURE each way: drawn as it is. Otherwise 24, made smaller here */
    u16* cells; /* asked for: room for the finer picture's cells too, or NULL */
} PcTurnPortrait;

/* The same portrait finer, for the enhanced display copy: PC_TURN_FINE cells each way, three to a pixel, the outer
 * three clear. It is kept as rectangles in the order they are painted. */
#define PC_TURN_FINE 48
#define PC_TURN_COLORS 16
#define PC_TURN_BOXES 300 /* at most: a polygon each, in every picture the game draws */
typedef struct {
    u8 color[PC_TURN_COLORS][3];
    u16 count;                /* 0: there is no such picture */
    u32 box[PC_TURN_BOXES];   /* x, y, width and height, six bits each, then the colour */
} PcTurnFine;

/* From the cells, a colour with bit 15 set each, 0 clear (port/src/game/main/turnpicture.c). */
void pcTurnFineMake(PcTurnFine* fine, const u16* cells);

/* One picture's order as it is shown in battle. port/src/game/battle/enemyinfo.c fills it from the battle. */
typedef struct {
    s32 limit;                      /* the most places to show, 1..8 */
    u8 hidden;                      /* not shown yet: draw nothing, only get the enemies' pictures ready */
    PcTurnClock clock;
    u16 shown;                      /* who stands in it, a bit per slot; the others take their turns unseen */
    const POLY_FT4* portraits[3];   /* the members' portraits as this picture draws them */
    const DR_MODE* after;           /* the draw mode what is drawn after it expects */
    const DR_MODE* highlightMode;   /* the subtractive blend of the party's turn pulse */
    u8 highlight, level, fadingOut; /* follow the game's pulse while it runs */
    u16 marked;                     /* the target marker, a bit per slot */
    u8 gearHud;                     /* the Gear panel takes the top of the column */
    u16 fresh;                      /* slots not yet sampled in this battle */
    /* Returns the slots actually tried, even if a picture came out empty. */
    u16 (*capture)(u16 wanted, PcTurnPortrait* portraits);
} PcTurnPicture;

/* A column at the right edge, up to the last fighter's first appearance.
 * The two pictures the game draws in turn have separate pools (odd).
 * Returns the number of visible places, zero if the column is empty. */
s32 pcTurnOrderDraw(const PcTurnPicture* picture, OTag* ot, s32 odd);

/* XG_TURN_ORDER: called once a picture, logs the order when a turn has begun
 * (pcArenaLog): who acts, then the next seven, the estimates in brackets. */
void pcTurnOrderLog(const PcTurnClock* clock);
#endif

#endif
