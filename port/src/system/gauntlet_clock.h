#ifndef PORT_GAUNTLET_CLOCK_H
#define PORT_GAUNTLET_CLOCK_H

/* The stopwatch and the records lists use the same rounded game time. */
#include <math.h>
#include <stdio.h>
#include "system/touch.h"

static inline const char* gauntletTimeText(unsigned vblanks, char* out, size_t size) {
    unsigned s = (unsigned)(vblanks / 59.94 + 0.5);
    snprintf(out, size, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    return out;
}

/* The second line of a notice, in whole multiples of the dialogue font. */
static inline int gauntletClockSize(int unit) {
    return 14 * (unit < 3 ? unit : unit * 3 / 4);
}

typedef struct {
    int x, y;
    int best;
} GauntletClockLayout;

/* Widths in window pixels, measured with and without the translated best time.
 * Keep the line above the battle display (the top 16 of 240 lines). */
static inline GauntletClockLayout gauntletClockPlace(int w, int h, int unit, int elapsedWidth, int fullWidth,
                                                    const TouchControl* controls, int count) {
    int left = 0, right = w - 16 * unit;
    for (int i = 0; i < count; i++) {
        const TouchControl* c = &controls[i];
        if (c->kind == TOUCH_R2) right = (int)floorf(c->x - c->w / 2) - 3 * unit;
        if (c->kind == TOUCH_MENU) left = (int)ceilf(c->x + c->w / 2) + 3 * unit;
    }
    GauntletClockLayout at;
    at.best = fullWidth > 0 && fullWidth <= right - left;
    at.x = right - (at.best ? fullWidth : elapsedWidth);
    if (at.x < left) at.x = -1; /* too narrow even for the elapsed time */
    int last = h * 16 / 240 - gauntletClockSize(unit);
    at.y = last < 4 * unit ? last : 4 * unit;
    if (at.y < 0) at.y = 0;
    return at;
}

#endif
