/*
 * Select as the port's chord button (selectchord.h; xg-mrj.6).
 *
 * Only the game thread touches hold, at pad.c's vblank and on a load with
 * the game parked. This live input never goes into a save state.
 */

#include "selectchord.h"

#include <stddef.h>

/* Chord owners are weak so tests can link this file without them. */
extern int speedControlHoldsSelect(void) __attribute__((weak));
extern int backlogHoldsSelect(void) __attribute__((weak));
extern int statePadHoldsSelect(void) __attribute__((weak));
extern int secondTextHoldsSelect(void) __attribute__((weak));
extern unsigned secondTextSwapButton(void) __attribute__((weak));
extern int photoHoldsSelect(void) __attribute__((weak));
extern int battleSpeedWaitsForSelect(void) __attribute__((weak));
extern int rewindWaitsForSelect(void) __attribute__((weak));

#define PAD_L2 0x0001u
#define PAD_R2 0x0002u
#define PAD_L1 0x0004u
#define PAD_R1 0x0008u
#define PAD_CROSS 0x0040u
#define PAD_SQUARE 0x0080u
#define PAD_SELECT 0x0100u
#define PAD_START 0x0800u
#define SOFT_RESET (PAD_START | PAD_SELECT | PAD_L1 | PAD_R1)
#define SHOULDERS (PAD_L1 | PAD_R1 | PAD_L2 | PAD_R2)
/* Buttons kept from the game as well as Select, when holding(). */
#define PARTNERS (SHOULDERS | PAD_SQUARE)
/* A Select let go on its own: the vblanks the game is handed it. The field
 * reads the pad once a frame of its own, two to four vblanks. */
#define SELECT_TAP 6

static struct {
    unsigned last; /* the live buttons at the last vblank */
    unsigned kept; /* the other buttons of a chord, kept from the game until let go */
    int pending;   /* Select is down and kept from the game */
    int chord;     /* a chord or a load has consumed this press */
    int treasure;  /* this Select began on the active controller in a playable room */
    int tap;       /* vblanks left of a lone Select handed to the game after its release */
} hold;

void selectChordTaken(void) {
    hold.tap = 0;
    if (hold.pending) hold.chord = 1;
}

void selectChordStateLoaded(void) {
    /* Keep held buttons hidden and preserve their edges. Treat the old
     * Select as a chord so even heldAfterMenu's first zero starts no tap. */
    selectChordTaken();
}

static int holding(void) {
    return (speedControlHoldsSelect != NULL && speedControlHoldsSelect()) ||
           (backlogHoldsSelect != NULL && backlogHoldsSelect()) ||
           (statePadHoldsSelect != NULL && statePadHoldsSelect()) ||
           (secondTextHoldsSelect != NULL && secondTextHoldsSelect());
}

/* A held confirm belongs to the game. Do not take a chord assembled
 * from different devices, a second use of Select, or another shortcut.
 * Keep deferring through the release so a lone Select still opens the map. */
int selectChordTreasure(unsigned live, unsigned pad, int enabled) {
    const unsigned pair = PAD_SELECT | PAD_CROSS;
    if (!enabled || (!hold.pending && !hold.tap && !(hold.kept & PAD_CROSS))) hold.treasure = 0;
    if (enabled && (live & PAD_SELECT) && !(hold.last & PAD_SELECT)) hold.treasure = (pad & PAD_SELECT) != 0;
    if (!hold.treasure || (hold.pending && hold.chord) || (hold.last & PAD_CROSS) ||
        (pad & pair) != pair || (live & 0xfffu) != pair) return 0;
    hold.kept |= PAD_CROSS;
    return 1;
}

/* These controls only need us to defer Select. Do not hide any other
 * game button here. Photo and swap claim their own pairs in pad.c. */
static int waiting(void) {
    return hold.treasure || (battleSpeedWaitsForSelect != NULL && battleSpeedWaitsForSelect()) ||
           (rewindWaitsForSelect != NULL && rewindWaitsForSelect()) ||
           (photoHoldsSelect != NULL && photoHoldsSelect()) || /* Circle: a photo (photo_mode.c) */
           (secondTextSwapButton != NULL && (secondTextSwapButton() & PAD_SELECT)); /* Triangle: swap languages */
}

unsigned selectChordFilter(unsigned live) {
    unsigned pressed = live & ~hold.last, partners = holding() ? PARTNERS : 0;
    hold.last = live;
    /* A real soft reset goes through. Never complete one with a delayed tap. */
    if ((live & PAD_START) && !(live & PAD_SELECT)) selectChordTaken();
    if ((live & SOFT_RESET) == SOFT_RESET || (!partners && !waiting())) {
        hold.kept = 0;
        hold.pending = hold.chord = hold.tap = 0;
        return live;
    }
    if (pressed & PAD_SELECT) {
        hold.pending = 1;
        /* A shoulder can complete a chord in either order, even when
         * only Photo mode or language swap is waiting for Select. */
        hold.chord = (live & (partners | SHOULDERS | PAD_START)) != 0;
        hold.tap = 0;
    }
    if (hold.pending) {
        if (live & PAD_SELECT) {
            /* Every new press spends Select. Only the controls that own
             * the other button may keep that button from the game. */
            if (pressed & ~PAD_SELECT) hold.chord = 1;
            hold.kept |= pressed & partners;
        } else {
            hold.pending = 0;
            hold.tap = hold.chord ? 0 : SELECT_TAP;
        }
    }
    hold.kept &= live;
    unsigned out = live & ~hold.kept;
    if (hold.pending) {
        out &= ~PAD_SELECT;
    } else if (hold.tap > 0) {
        out |= PAD_SELECT;
        hold.tap--;
    }
    return out;
}
