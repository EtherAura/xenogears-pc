#ifndef PORT_EXTRAS_EXPORT_RECT_H
#define PORT_EXTRAS_EXPORT_RECT_H

/*
 * The picture rectangle of the sprite viewer's exports (sprites.cpp).
 */

#include <math.h>
#include <stddef.h>

/* box (x0, y0, x1, y1, screen units) with a margin of 2 sprite pixels, u units
 * each. drawn, the bounds of what is drawn, or NULL: a side that it passes moves
 * out to it, to a whole sprite pixel. out: x0, y0 (units), w, h (sprite pixels). */
static inline void xgExportRect(const int box[4], const int* drawn, int u, int out[4]) {
    for (int k = 0; k < 2; k++) {
        int from = (int)floor((double)box[k] / u) * u - 2 * u;
        int to = from + ((int)ceil((double)(box[k + 2] - from) / u) + 2) * u;
        if (drawn != NULL) {
            int low = (int)floor((double)drawn[k] / u) * u;
            int high = (int)ceil((double)drawn[k + 2] / u) * u;
            from = low < from ? low : from;
            to = high > to ? high : to;
        }
        out[k] = from;
        out[k + 2] = (to - from) / u;
    }
}

#endif
