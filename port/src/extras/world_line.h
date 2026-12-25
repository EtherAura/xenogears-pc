#ifndef PORT_EXTRAS_WORLD_LINE_H
#define PORT_EXTRAS_WORLD_LINE_H

/*
 * A line of the world map's overlays (mapworld.c): its ends beside the
 * position, and from camera space to the screen.
 */

#include <math.h>
#include <stdint.h>

#include "map_line.h"
#include "mapworld.h"

/* A distance along an axis of the world map (size: its chunks), the short way
 * round. */
static inline float wrapDelta(float d, int size) {
    float s = (float)(size * XG_WORLD_CHUNK);
    if (s <= 0) {
        return d;
    }
    while (d > s / 2) {
        d -= s;
    }
    while (d < -s / 2) {
        d += s;
    }
    return d;
}

/* The point p of a mark in the frame the world map draws in (z negated), for a
 * position and a map size in chunks, each x then z. The mark's middle is what
 * wraps, so all of the mark lies on one side. */
static inline void xgWorldNear(const float p[3], const float mid[3], const int pos[2], const int chunks[2],
                               float out[3]) {
    out[0] = wrapDelta(mid[0] - (float)pos[0], chunks[0]) + (p[0] - mid[0]);
    out[1] = p[1];
    out[2] = -(wrapDelta(mid[2] - (float)pos[1], chunks[1]) + (p[2] - mid[2]));
}

/* The line from a to b (x, y, depth) on the world map's screen: xa, ya, xb, yb
 * in xy, cut (map_line.h) only when an end is behind the camera or past the
 * coordinate limit. h is the projection's distance, cy its centre's height. 0
 * when nothing of the line is left. */
static inline int xgWorldLine(const float a[3], const float b[3], float h, float cy, int16_t xy[4]) {
    const float cx = XG_WORLD_SCREEN_W / 2;
    if (a[2] >= 1 && b[2] >= 1) {
        float xa = cx + h * a[0] / a[2], ya = cy + h * a[1] / a[2];
        float xb = cx + h * b[0] / b[2], yb = cy + h * b[1] / b[2];
        if (fabsf(xa) <= XG_MAP_LINE_MAX && fabsf(ya) <= XG_MAP_LINE_MAX && fabsf(xb) <= XG_MAP_LINE_MAX &&
            fabsf(yb) <= XG_MAP_LINE_MAX) {
            xy[0] = (int16_t)lrintf(xa);
            xy[1] = (int16_t)lrintf(ya);
            xy[2] = (int16_t)lrintf(xb);
            xy[3] = (int16_t)lrintf(yb);
            return 1;
        }
    }
    return xgMapLine(a, b, h, cx, cy, xy);
}

#endif
