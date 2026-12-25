#ifndef PORT_EXTRAS_MAP_LINE_H
#define PORT_EXTRAS_MAP_LINE_H

/*
 * A line of the map viewer's overlays, from camera space to the screen
 * (mapfield.c).
 */

#include <math.h>
#include <stdint.h>

#define XG_MAP_LINE_NEAR 16.0f /* the near plane's depth */
#define XG_MAP_LINE_MAX 30000  /* the farthest screen coordinate, either way */

/* Narrows t[0]..t[1], the part kept of a segment, to where p + d * t is within
 * +-XG_MAP_LINE_MAX. 0 when nothing is left. */
static inline int xgMapLineCut(double p, double d, double t[2]) {
    if (d == 0) {
        return fabs(p) <= XG_MAP_LINE_MAX;
    }
    double low = (-XG_MAP_LINE_MAX - p) / d, high = (XG_MAP_LINE_MAX - p) / d;
    t[0] = fmax(t[0], d > 0 ? low : high);
    t[1] = fmin(t[1], d > 0 ? high : low);
    return t[0] <= t[1];
}

/* p + d * t, the rounding's overshoot past the limit taken off. */
static inline float xgMapLineAt(double p, double d, double t) {
    return (float)fmax(-XG_MAP_LINE_MAX, fmin(XG_MAP_LINE_MAX, p + d * t));
}

/* The line from a to b (x, y, depth) on the screen: xa, ya, xb, yb in xy, cut
 * at the near plane and at +-XG_MAP_LINE_MAX. h is the projection's distance,
 * ofx, ofy the screen's middle. 0 when nothing of the line is left. */
static inline int xgMapLine(const float a[3], const float b[3], float h, float ofx, float ofy, int16_t xy[4]) {
    const float zn = XG_MAP_LINE_NEAR;
    float ax = a[0], ay = a[1], az = a[2], bx = b[0], by = b[1], bz = b[2];
    if (az < zn && bz < zn) {
        return 0;
    }
    if (az < zn || bz < zn) {
        float t = (zn - az) / (bz - az);
        float mx = ax + (bx - ax) * t, my = ay + (by - ay) * t;
        if (az < zn) {
            ax = mx, ay = my, az = zn;
        } else {
            bx = mx, by = my, bz = zn;
        }
    }
    float xa = ofx + h * ax / az, ya = ofy + h * ay / az;
    float xb = ofx + h * bx / bz, yb = ofy + h * by / bz;
    if (!isfinite(xa) || !isfinite(ya) || !isfinite(xb) || !isfinite(yb)) {
        return 0;
    }
    if (fabsf(xa) > XG_MAP_LINE_MAX || fabsf(ya) > XG_MAP_LINE_MAX || fabsf(xb) > XG_MAP_LINE_MAX ||
        fabsf(yb) > XG_MAP_LINE_MAX) {
        /* doubles: an end can be millions away */
        const double x = xa, y = ya, dx = (double)xb - x, dy = (double)yb - y;
        double t[2] = {0, 1};
        if (!xgMapLineCut(x, dx, t) || !xgMapLineCut(y, dy, t)) {
            return 0;
        }
        if (t[0] > 0) {
            xa = xgMapLineAt(x, dx, t[0]);
            ya = xgMapLineAt(y, dy, t[0]);
        }
        if (t[1] < 1) {
            xb = xgMapLineAt(x, dx, t[1]);
            yb = xgMapLineAt(y, dy, t[1]);
        }
    }
    xy[0] = (int16_t)lrintf(xa);
    xy[1] = (int16_t)lrintf(ya);
    xy[2] = (int16_t)lrintf(xb);
    xy[3] = (int16_t)lrintf(yb);
    return 1;
}

#endif
