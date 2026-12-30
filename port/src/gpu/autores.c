/* A sustained overload reduces one step; recovery needs five seconds of
 * headroom for the next step. The conservative N-squared prediction includes
 * native work too. This can leave spare capacity, but avoids repeated probes
 * into an expensive scale. No wall clock or game state enters this policy. */
#include "autores.h"
#include <math.h>
#include <string.h>

void autoResolutionReset(AutoResolution* a, int ceiling) {
    memset(a, 0, sizeof(*a));
    a->ceiling = a->limit = ceiling;
    a->factor = 1;
}

void autoResolutionRestart(AutoResolution* a) {
    a->scale = 0;
    a->cooldown = a->count = a->shown = a->over = a->headroom = 0;
    a->total = a->mean = a->lost = 0;
}

/* (since and failed stay: what the floor costs does not depend on the ceiling, and a fight's picture, 216 lines high, can
 * have another one than the field's, 240 lines high.) */
void autoResolutionCeiling(AutoResolution* a, int ceiling) {
    if (ceiling == a->ceiling) return;
    if (!a->constrained || a->limit > ceiling) a->limit = ceiling;
    a->ceiling = ceiling;
    a->count = a->shown = a->over = a->headroom = 0;
    a->total = a->lost = 0;
}

static void raiseToFloor(AutoResolution* a) {
    if (a->limit >= a->floor || a->limit >= a->ceiling) return;
    a->limit = a->floor < a->ceiling ? a->floor : a->ceiling;
    a->constrained = a->limit < a->ceiling;
    a->count = a->shown = a->over = a->headroom = 0;
    a->total = a->lost = 0;
}

void autoResolutionFloor(AutoResolution* a, int floor, double frame) {
    a->frame = frame;
    if (floor == a->floor) return;
    a->floor = floor;
    a->since = a->failed = 0;
    raiseToFloor(a);
}

void autoResolutionBrief(AutoResolution* a, int on) {
    if (on == a->brief) return;
    a->brief = on;
    a->since = a->failed = 0;
    a->lost = 0;
}

/* Restarting sets a new-scale warm-up (60 vblanks), which also discards the
 * samples of the old speed that arrive late (about one vblank). */
void autoResolutionSpeed(AutoResolution* a, int factor) {
    factor = factor > 1 ? factor : 1;
    if (factor == a->factor) return;
    a->factor = factor;
    autoResolutionRestart(a);
}

/* The pictures missing on a 60 Hz screen. Once a picture takes longer than a vblank the next one is left out, and the time
 * per vblank stays at 13 ms whether a fifth of them is missing or none; where none is left out, the game slows down. One
 * in 30 may be missing, and AUTO_LOST more take the floor away: after a second where a fifth is missing, after five
 * where a fifteenth is. (Recorded on a Pixel 10 Pro XL in December 2026, 27 runs: 0 to 4 where 2x keeps up, 30 to 440 where not.) */
#define AUTO_LOST 10
static void countLost(AutoResolution* a) {
    double due = (double)a->count / a->factor, each = a->total / due;
    double lost = a->shown < due ? due - a->shown : 0;
    if (each > a->frame && lost < due - due * a->frame / each) lost = due - due * a->frame / each;
    if (each < a->frame * 2 / 3) lost = 0; /* not the GPU's doing: a loading screen, a game that draws every other one */
    /* Nothing is shown, or a quarter of the time (1x) is too long as well: a room's opening effect. */
    if (!a->shown || a->total / a->shown >= a->frame * 4) return;
    a->lost += lost - due / 30;
    if (a->lost < 0) a->lost = 0;
}

void autoResolutionSample(AutoResolution* a, int scale, double budget, double ms, unsigned frames, unsigned shown) {
    if (scale < 1 || scale > 12 || !isfinite(budget) || budget <= 0 ||
        !isfinite(ms) || ms < 0 || frames == 0 || frames > 120) return;
    int kept = a->floor > 1 && scale <= a->floor;
    double most = kept && a->frame > budget ? a->frame : budget;
    if (a->factor > 1) budget /= a->factor, most /= a->factor; /* a video frame's budget shared by its game vblanks */
    if (scale != a->scale) {
        a->scale = scale;
        a->cooldown = 60; /* discard allocation/refill and shader warm-up */
        a->count = a->shown = a->over = a->headroom = 0;
        a->total = a->lost = 0;
    }
    if (a->cooldown) {
        a->cooldown = frames >= a->cooldown ? 0 : a->cooldown - frames;
        return;
    }
    a->total += ms;
    a->count += frames;
    a->shown += shown;
    if (a->count < 30) return;
    a->mean = a->total / a->count;
    if (a->floor > 1 && (scale >= a->floor || a->factor == 1)) a->since += a->count;
    if (scale >= a->floor && a->since >= 3600) a->failed = 0;
    int brief = a->brief && kept, leave = 0;
    if (brief) {
        countLost(a);
        leave = a->lost >= AUTO_LOST;
    }
    if (a->mean > most && !brief) {
        a->over++;
        a->headroom = 0;
    } else {
        a->over = 0;
        double ratio = (scale + 1.0) / scale;
        /* What the floor costs does not show below it: without a copy at 1x, 2x takes seven times as long, and on a
         * chip that lowers its clock when it has little to do, no longer at all. So it is tried. */
        unsigned wait = a->failed < 3 ? 0 : 3600;
        if (brief && a->failed) wait = 3600u << (a->failed < 3 ? a->failed - 1 : 2);
        int again = scale < a->floor && a->factor == 1 && a->since >= wait;
        if (a->constrained && scale == a->limit && scale < a->ceiling &&
            (again || a->mean * ratio * ratio < budget * 0.7))
            a->headroom += a->count;
        else a->headroom = 0;
    }
    /* (Not five seconds at a battle speed: it comes and goes with the fight's turns.) */
    if ((leave || a->over >= (kept && a->factor == 1 && a->failed < 3 ? 10 : 2)) && scale > 1) {
        if (kept) {
            if (a->factor == 1) a->failed++;
            a->since = 0;
        }
        a->limit = scale - 1;
        if (a->limit > a->ceiling) a->limit = a->ceiling;
        a->constrained = 1;
        a->over = a->headroom = 0;
        a->lost = 0;
    } else if (a->headroom >= 300) {
        a->limit = scale + 1;
        if (a->limit == a->floor) a->since = 0;
        a->constrained = a->limit < a->ceiling;
        a->over = a->headroom = 0;
    }
    a->total = 0;
    a->count = a->shown = 0;
}
