/* The sprite viewer's draw at a wanted zoom (zoomed_draw.h), on a small view of
 * the test's own: a wanted zoom also when the draw fits a new scene, as after a
 * bookmark, and the fits and the whole game pixels as before. */
#include "zoomed_draw.h"

#include <cmath>
#include <cstdio>

static int checks, failures;
#include "test/check.h"

static const float tolerance = 0.0001f;

/* A pending fit is carried out by the draw, as View's (view.cpp). */
struct FitView {
    bool fitPending;
    float now, fitted; /* the zoom, and the one a fit gives */
    float drawn;       /* the zoom of the last draw's picture */
    int draws;

    void fit() { fitPending = true; }
    void setZoom(float z) { now = z; }
    float zoom() const { return now; }
    void draw() {
        if (fitPending) now = fitted;
        fitPending = false;
        drawn = now;
        draws++;
    }
};

static const struct {
    float want;
    bool fitPending;
    float u;
    int units;
    float before, fitted;
    float drawn, zoom, after; /* the picture's zoom in the draw, the view's and want after it */
} cases[] = {
    /* A zoom wanted for a new scene. */
    {2, true, 2, 3, 1, 5, 5, 4 / 3.0f, -1},
    {0.5f, true, 2, 3, 1, 5, 5, 1 / 3.0f, -1},
    {4, true, 1, 1, 1, 3, 3, 4, -1},
    /* For the scene shown. */
    {2, false, 2, 3, 1, 5, 4 / 3.0f, 4 / 3.0f, -1},
    /* Fit. */
    {0, false, 2, 3, 1, 5, 5, 5, -1},
    /* None wanted. */
    {-1, true, 2, 3, 1, 5, 5, 5, -1},
    {-1, false, 2, 3, 1.25f, 5, 1.25f, 1.25f, -1},
    /* Fitted, then down to whole game pixels, but not below one. */
    {-2, false, 2, 3, 1, 5, 5, 5, -3},
    {-3, false, 2, 3, 5, 5, 5, 14 / 3.0f, -1},
    {-3, false, 2, 3, 0.5f, 5, 0.5f, 0.5f, -1},
};

static bool about(float a, float b) {
    return std::fabs(a - b) <= tolerance;
}

int main() {
    for (int i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++) {
        const auto& c = cases[i];
        FitView view = {c.fitPending, c.before, c.fitted, 0, 0};
        float want = c.want;
        auto draw = [&] { view.draw(); };
        extras::drawZoomed(view, want, c.u, c.units, draw);
        EXPECTF(about(view.zoom(), c.zoom) && want == c.after,
                "case %d, want %g: expected zoom %.4f, want %g after; came zoom %.4f, want %g", i, c.want, c.zoom,
                c.after, view.zoom(), want);
        EXPECTF(about(view.drawn, c.drawn), "case %d, want %g: expected drawn at %.4f, came %.4f", i, c.want, c.drawn,
                view.drawn);
        EXPECTF(view.draws == 1, "case %d, want %g: expected 1 draw, came %d", i, c.want, view.draws);
        if (c.after != -1) continue;
        /* The next draw, with none wanted, keeps it. */
        want = -1;
        extras::drawZoomed(view, want, c.u, c.units, draw);
        EXPECTF(about(view.zoom(), c.zoom) && about(view.drawn, c.zoom) && want == -1 && view.draws == 2,
                "case %d, want %g, second draw: expected zoom %.4f, drawn at it, want -1, 2 draws; came zoom %.4f, "
                "drawn at %.4f, want %g, %d draws",
                i, c.want, c.zoom, view.zoom(), view.drawn, want, view.draws);
    }
    if (failures) {
        fprintf(stderr, "zoomed draw: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("zoomed draw: %d checks passed\n", checks);
    return 0;
}
