/* Who acts next in battle (include/pc_turnorder.h): the rules of the battle's
 * clock and of its pick, battleTimeProgress() and battleTickGameplay()
 * (src/battle/b_80070E2C.c), on a copy of their values. */
#include "common.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "pc_turnorder.h"

#define LOG_TURNS 8 /* the one who acts and the next seven */

s32 pcTurnNextWait(s32 agility, s32 party) {
    u16 gain = (party && agility < 1 ? 1 : agility) * 9;

    if (gain > 0xA5) {
        gain = 0xA0;
    }
    return 0xA5 - gain;
}

/* One step of the clock, as battleTimeProgress() takes it. */
static void clockStep(PcTurnClock* c) {
    s32 i;

    for (i = 0; i < PC_TURN_SLOTS; i++) {
        if (c->ready[i] != 0 || (c->slowed[i] && (c->toggle[i] ^= 1))) {
            continue;
        }
        if (c->held[i]) {
            c->timer[i] -= c->speed[i];
            if (c->timer[i] == 0) {
                c->held[i] = 0;
            }
        } else if (!c->still[i]) {
            c->wait[i] -= c->speed[i];
            if (c->wait[i] <= 0) {
                c->wait[i] = 0;
                c->ready[i] = 1;
            }
        }
    }
}

/* Whether the clock will bring anyone up. A timer that never ends is the
 * hasted fighter's odd one: it passes 0 for ever. */
static s32 someoneComes(const PcTurnClock* c) {
    s32 i;

    for (i = 0; i < PC_TURN_SLOTS; i++) {
        if (c->ready[i] == 0 && !c->still[i] && !(c->held[i] && c->speed[i] == 2 && (c->timer[i] & 1))) {
            return 1;
        }
    }
    return 0;
}

/* The first ready one in the random order, as battleTickGameplay() picks it;
 * the entry after it begins the next look. -1: nobody is ready. */
static s32 pickReady(PcTurnClock* c) {
    s32 n;

    for (n = 0; n < PC_TURN_SLOTS; n++) {
        s32 at = (c->entry + n) % PC_TURN_SLOTS;
        s32 slot = c->order[at];

        if (slot < PC_TURN_SLOTS && c->ready[slot] == 1) {
            c->entry = (at + 1) % PC_TURN_SLOTS;
            return slot;
        }
    }
    return -1;
}

s32 pcTurnForecast(const PcTurnClock* clock, u8* slots, u8* sure, s32 max) {
    PcTurnClock c = *clock;
    u32 rolled = 0; /* a bit per slot whose wait is an estimate by now */
    s32 turn = c.acting;
    s32 count = 0;

    while (count < max) {
        if (turn >= 0) {
            slots[count] = turn;
            sure[count] = !(rolled & (1 << turn));
            count++;
            rolled |= 1 << turn;
            if (c.ready[turn] != 0xFF) {
                c.ready[turn] = 0;
            }
            c.wait[turn] = c.after[turn];
        }
        /* A picture is drawn after a turn too, and the clock steps before the next pick. */
        clockStep(&c);
        turn = c.forced;
        c.forced = -1;
        if (turn < 0) {
            turn = pickReady(&c);
        }
        if (turn < 0 && !someoneComes(&c)) {
            break;
        }
    }
    return count;
}

void pcTurnOrderLog(const PcTurnClock* clock) {
    u8 slots[LOG_TURNS];
    u8 sure[LOG_TURNS];
    char next[(LOG_TURNS - 1) * 5 + 1]; /* " (10)" each */
    char* at = next;
    s32 count;
    s32 i;

    if (!pcGameplayTurnBegan(clock->acting)) {
        return;
    }
    count = pcTurnForecast(clock, slots, sure, LOG_TURNS);
    for (i = 1; i < count; i++) {
        *at++ = ' ';
        if (!sure[i]) {
            *at++ = '(';
        }
        if (slots[i] >= 10) {
            *at++ = '1';
        }
        *at++ = '0' + slots[i] % 10;
        if (!sure[i]) {
            *at++ = ')';
        }
    }
    *at = 0;
    pcArenaLog("turn order: slot %d acts, then%s", slots[0], count > 1 ? next : " nobody");
}
