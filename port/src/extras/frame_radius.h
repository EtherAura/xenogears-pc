#ifndef PORT_EXTRAS_FRAME_RADIUS_H
#define PORT_EXTRAS_FRAME_RADIUS_H

/*
 * The radius the model viewer frames a scene by (models.cpp).
 */

#include <math.h>

/* Half the diagonal of the scene's bounds. A scene without bounds, or a small
 * one on a skeleton, is framed as 1000. Any other small one is framed by its own
 * size, but by 8 or more: the nearest polygons keep a depth to be sorted by. */
static inline float xgFrameRadius(const float min[3], const float max[3], int bones) {
    float r = 0;
    for (int k = 0; k < 3; k++) {
        float h = (max[k] - min[k]) / 2;
        r += h * h;
    }
    r = sqrtf(r);
    if (r > 16) {
        return r;
    }
    if (bones > 0 || r == 0) {
        return 1000;
    }
    return fmaxf(r, 8);
}

#endif
