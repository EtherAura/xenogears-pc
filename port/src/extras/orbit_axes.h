#ifndef PORT_EXTRAS_ORBIT_AXES_H
#define PORT_EXTRAS_ORBIT_AXES_H

/*
 * The directions of the map viewer's free camera (maps.cpp).
 */

#include <math.h>

/* The screen's right and up and the view's forward, in the world (y down), for
 * a camera at yaw and pitch (radians). mirrored: the picture is drawn with z
 * negated (the world map, mapworld.c), so its right is the other way. */
static inline void xgOrbitAxes(float yaw, float pitch, int mirrored, float right[3], float up[3], float fwd[3]) {
    float s = sinf(yaw), c = cosf(yaw), p = sinf(pitch), q = cosf(pitch);
    float side = mirrored ? -1.0f : 1.0f;
    fwd[0] = s * q;
    fwd[1] = p;
    fwd[2] = c * q;
    up[0] = s * p;
    up[1] = -q;
    up[2] = c * p;
    right[0] = side * c;
    right[1] = 0;
    right[2] = side * -s;
}

#endif
