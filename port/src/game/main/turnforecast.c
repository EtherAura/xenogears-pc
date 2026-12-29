/* Who acts next in battle (include/pc_turnorder.h): the battle's clock run
 * ahead on a copy of its values. The rules are battleTimeProgress() and the
 * pick of battleTickGameplay() (src/battle/b_80070E2C.c), and the statuses
 * that end as a turn begins, updateBattleEntityStatus() (b_800941A4.c).
 *
 * A wait the game has yet to set is only known to lie between two values, so
 * a fighter is ready between an earliest and a latest step. Walked with one
 * value for each wait the clock gives the list; with the least and the most
 * it goes as far as nobody else can come next, and so far the list is sure. */
#include "common.h"
#include "pc_turnorder.h"

extern s32 g_playTimeInVsync; /* a gap in it means that the order was off, or another battle */

#define NEVER 0x7FFFFFFF
#define GAP 60 /* pictures of one turn come closer together */

typedef struct {
    PcTurnClock c;
    s32 from[PC_TURN_SLOTS]; /* the earliest and the latest step each fighter is ready at, counted from now */
    s32 to[PC_TURN_SLOTS];
    s32 nowFrom; /* the same for the last turn */
    s32 nowTo;
    s32 pace; /* the clock's steps in a picture, and how many more there can be */
    s32 late;
} Walk;

s32 pcTurnNextWait(s32 agility, s32 penalty, s32 party) {
    u16 gain = (!party ? agility : agility > penalty ? agility - penalty : 1) * 9;

    if (gain > 0xA5) {
        gain = 0xA0;
    }
    return 0xA5 - gain;
}

/* The steps the clock needs to bring up a fighter with so long to wait. */
static s32 stepsToReady(const PcTurnClock* c, s32 slot, s32 wait) {
    s32 speed = c->speed[slot];
    s32 counted = wait > speed ? (wait + speed - 1) / speed : 1;

    if (c->still[slot]) {
        return NEVER;
    }
    if (c->held[slot]) {
        /* A byte, over at exactly 0: 0 goes round once, and a hasted fighter's odd one passes 0 for ever. */
        s32 timer = c->timer[slot] ? c->timer[slot] : 0x100;
        if (timer % speed) {
            return NEVER;
        }
        counted += timer / speed;
    }
    return c->slowed[slot] ? counted * 2 - (c->toggle[slot] & 1) : counted;
}

/* A turn begins: the fighter's wait is over, and with it what held it back. early: a script has called them after a
 * single step of it. */
static void beginTurn(PcTurnClock* c, s32 slot, s32 early) {
    if (c->ready[slot] == 0 && !early) {
        c->toggle[slot] = c->held[slot] = 0;
    } else if (c->ready[slot] == 0 && !(c->slowed[slot] && (c->toggle[slot] ^= 1)) && c->held[slot]) {
        c->timer[slot] -= c->speed[slot];
        c->held[slot] = c->timer[slot] != 0;
    }
    /* What ends after so many turns of the fighter's own does so as one begins. */
    if (c->slowTurns[slot] && --c->slowTurns[slot] == 0) {
        c->slowed[slot] = 0;
    }
    if (c->hasteTurns[slot] && --c->hasteTurns[slot] == 0) {
        c->speed[slot] = 1;
    }
}

/* The first picture after now in which next has come. */
static s32 pictureOf(s32 now, s32 next, s32 pace) {
    return now + (next > now ? (next - now + pace - 1) / pace : 1) * pace;
}

/* Who takes the next turn. -1: nobody comes, or one of several can. */
static s32 nextTurn(Walk* w) {
    PcTurnClock* c = &w->c;
    s32 entry = c->entry;
    s32 from = NEVER;
    s32 to = NEVER;
    s32 found = c->forced;
    s32 n;

    if (found >= 0) {
        c->forced = -1;
        w->nowFrom += w->pace;
        w->nowTo += w->pace + w->late;
        beginTurn(c, found, w->from[found] > w->nowFrom);
        return found;
    }
    for (n = 0; n < PC_TURN_SLOTS; n++) {
        from = w->from[n] < from ? w->from[n] : from;
        to = w->to[n] < to ? w->to[n] : to;
    }
    if (from == NEVER) {
        return -1;
    }
    /* A picture is drawn after a turn too, and the clock steps before the next pick. */
    w->nowFrom = pictureOf(w->nowFrom, from, w->pace);
    w->nowTo = pictureOf(w->nowTo, to, w->pace) + w->late;
    /* The first ready one in the battle's random order; the entry after it begins the next look. */
    for (n = 0; n < PC_TURN_SLOTS; n++) {
        s32 at = (entry + n) % PC_TURN_SLOTS;
        s32 slot = c->order[at];

        if (slot >= PC_TURN_SLOTS || w->from[slot] > w->nowTo) {
            continue;
        }
        if (found >= 0) {
            return -1; /* this one, as long as the one before isn't ready */
        }
        found = slot;
        c->entry = (at + 1) % PC_TURN_SLOTS;
        if (w->to[slot] <= w->nowFrom) {
            break;
        }
    }
    if (found >= 0) {
        beginTurn(c, found, 0);
    }
    return found;
}

/* The turns to come as far as they are certain, at most max, when each wait still to be set lies between low and high
 * and each picture takes pace steps, or up to late more. */
static s32 walk(const PcTurnClock* clock, const s16* low, const s16* high, s32 pace, s32 late, u8* slots, s32 max) {
    Walk w;
    s32 turn = clock->acting;
    s32 count = 0;
    s32 i;

    w.c = *clock;
    w.nowFrom = w.nowTo = 0;
    w.pace = pace;
    w.late = late;
    for (i = 0; i < PC_TURN_SLOTS; i++) {
        w.from[i] = w.to[i] = clock->ready[i] == 0   ? stepsToReady(clock, i, clock->wait[i])
                              : clock->ready[i] == 1 ? 0
                                                     : NEVER;
    }
    while (count < max) {
        if (turn >= 0) {
            slots[count++] = turn;
            if (w.c.ready[turn] != 0xFF) {
                s32 least = stepsToReady(&w.c, turn, low[turn]);

                w.c.ready[turn] = 0;
                w.from[turn] = least == NEVER ? NEVER : w.nowFrom + least;
                w.to[turn] = least == NEVER ? NEVER : w.nowTo + stepsToReady(&w.c, turn, high[turn]);
            }
        }
        turn = nextTurn(&w);
        if (turn < 0) {
            break;
        }
    }
    return count;
}

s32 pcTurnForecast(const PcTurnClock* clock, u8* slots, u8* sure, s32 max) {
    s32 count = walk(clock, clock->after, clock->after, 1 + clock->late, 0, slots, max);
    s32 certain = walk(clock, clock->low, clock->high, 1, clock->mostLate, sure, count);
    s32 i;

    for (i = 0; i < count; i++) {
        sure[i] = i < certain && sure[i] == slots[i];
    }
    return count;
}

/* The clock and who is shown, as the running turn's first picture had them. They go into save states with the turn. */
static PcTurnClock heldClock;
static u16 heldShown;
static u8 heldFor;   /* whose turn it is, slot + 1; 0 (memory a state doesn't have too): nothing is held */
static s32 heldTime; /* the play time in the last picture */

#define LATE_SPAN 60  /* the pictures looked back on, of those in which the clock ran */
#define LATE_OFTEN 15 /* so many of them late: the device is slow. Fewer than LATE_SELDOM: it no longer is */
#define LATE_SELDOM 6

static u64 latePictures; /* those pictures, a bit each, the last one lowest */
static u8 slowDevice;

/* Now and then a late picture is nothing to reckon with, but a device that doesn't hold 60 a second makes one after the
 * other. Settled only as a turn ends, when the order moves on anyway: its certain places are not to come and go. */
static void findSlowDevice(PcTurnClock* clock) {
    s32 late = 0;
    s32 i;

    if (clock->mostLate) {
        return; /* the PS1 frame rate: late by rule */
    }
    if (clock->acting < 0) {
        latePictures = latePictures << 1 | (clock->extra != 0);
        for (i = 0; i < LATE_SPAN; i++) {
            late += latePictures >> i & 1;
        }
        if (heldFor) {
            slowDevice = late >= (slowDevice ? LATE_SELDOM : LATE_OFTEN);
        }
    }
    clock->mostLate = slowDevice ? PC_TURN_MOST_LATE : 0;
}

void pcTurnHold(PcTurnClock* clock, u16* shown) {
    u32 gap = (u32)g_playTimeInVsync - (u32)heldTime;
    s32 same = heldFor != 0 && heldFor == clock->acting + 1;
    s32 i;

    /* After a gap the same fighter's turn can be another one. The others' waits tell: they stand still in a turn. */
    for (i = 0; i < PC_TURN_SLOTS && gap > GAP; i++) {
        same &= clock->order[i] == heldClock.order[i] && (i == clock->acting || clock->wait[i] == heldClock.wait[i]);
    }
    heldTime = g_playTimeInVsync;
    if (same) {
        *clock = heldClock;
        *shown = heldShown;
        return;
    }
    findSlowDevice(clock);
    heldClock = *clock;
    heldShown = *shown;
    heldFor = clock->acting + 1;
}
