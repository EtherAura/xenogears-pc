#ifndef PORT_EXTRAS_ZOOMED_DRAW_H
#define PORT_EXTRAS_ZOOMED_DRAW_H

/*
 * The sprite viewer's draw at a wanted zoom (sprites.cpp).
 */

#include <math.h>

namespace extras {

/* Calls draw(), which draws view, once, with the zoom wanted. want: game pixels
 * a sprite pixel; 0: fitted; -1: as it is; -2: fitted, then at the next draw
 * (-3) down to whole game pixels. u: window pixels a game pixel; units: scene
 * units a sprite pixel. A new scene's first draw fits the picture over a zoom
 * set before it, so a wanted zoom is set again after the draw: a bookmark sets
 * its source and its zoom with no draw between them. */
template <class View, class Draw> void drawZoomed(View& view, float& want, float u, int units, Draw draw) {
    const float wanted = want;
    if (wanted == -2) {
        view.fit();
        want = -3;
    } else if (wanted >= 0) {
        if (wanted == 0) {
            view.fit();
        } else {
            view.setZoom(wanted * u / units);
        }
        want = -1;
    }
    draw();
    if (wanted > 0) {
        view.setZoom(wanted * u / units);
    } else if (wanted == -3) {
        float k = floorf(view.zoom() * units / u);
        if (k >= 1) {
            view.setZoom(k * u / units);
        }
        want = -1;
    }
}

} // namespace extras

#endif
