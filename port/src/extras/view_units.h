#ifndef PORT_EXTRAS_VIEW_UNITS_H
#define PORT_EXTRAS_VIEW_UNITS_H

/*
 * The units the model viewer draws a field model in (models.c).
 */

#include <math.h>

/* How many GTE units one model unit is drawn as, 1 or more. The GTE caps
 * screen / depth just under 2, so a vertex with 2 * depth <= screen is drawn too
 * near the middle; the coordinates and the depth times k project the same but
 * leave the cap behind. screen is the projection's distance (SetGeomScreen),
 * distance the camera's, nearest the smallest vertex depth, reach the largest
 * vertex coordinate, either way.
 * 4 * screen / distance: no cap down to an eighth of the camera's distance.
 * 30000 / reach: the coordinates stay in 16 bits.
 * 43000 / distance: so does the depth, up to one and a half times the camera's
 * distance (a framed model's far side). */
static inline int xgViewUnits(float screen, float distance, float nearest, float reach) {
    if (!(distance > 0) || 2 * nearest > screen) {
        return 1;
    }
    float k = floorf(4 * screen / distance) + 1;
    k = fminf(k, floorf(30000 / fmaxf(reach, 1)));
    k = fminf(k, floorf(43000 / distance));
    return k > 1 ? (int)k : 1;
}

#endif
