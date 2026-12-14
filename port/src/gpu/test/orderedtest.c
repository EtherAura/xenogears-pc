/* The ordered passes' CPU half (ordered.c, xg-trmx8): a batch's bounds, the
 * band estimate, the band planner and the rectangle check, with no device.
 * Each expected value names the ordered.c line it comes from. */
#include <math.h>
#include <stdio.h>

#include "gpu/ordered.h"

static int failures;

#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        if (!(cond)) {                                                                                                \
            fprintf(stderr, "orderedtest: line %d: ", __LINE__);                                                      \
            fprintf(stderr, __VA_ARGS__);                                                                             \
            fprintf(stderr, "\n");                                                                                    \
            failures++;                                                                                               \
        }                                                                                                             \
    } while (0)

/* A vertex: position, then a projected W at offset 8. */
typedef struct {
    float x, y, w;
} Vertex;
#define W_OFFSET 8

static int boxIs(OrderedBox b, int x0, int y0, int x1, int y1) {
    return b.x0 == x0 && b.y0 == y0 && b.x1 == x1 && b.y1 == y1;
}

#define CHECK_BOX(b, X0, Y0, X1, Y1, what)                                                                            \
    CHECK(boxIs(b, X0, Y0, X1, Y1), "%s: {%d,%d,%d,%d}, expected {%d,%d,%d,%d}", what, (b).x0, (b).y0, (b).x1,         \
          (b).y1, X0, Y0, X1, Y1)

static void bounds(void) {
    Vertex v[4] = {{1.5f, 2.25f, 1}, {10, 2.25f, 1}, {1.5f, 8, 1}, {90, 90, 1}};
    OrderedBox b;

    /* floor(3)-1, floor(4.5)-1, ceil(20)+2, ceil(16)+2 (:26-29) */
    b = orderedBatchBounds(v, sizeof(Vertex), 3, 2, 100, 100, 0);
    CHECK_BOX(b, 2, 3, 22, 18, "triangle at scale 2");
    b = orderedBounds(v, sizeof(Vertex), 2, 100, 100);
    CHECK_BOX(b, 2, 3, 22, 18, "orderedBounds of the triangle");
    /* no complete triangle: the empty box {w,h,0,0} (:8) */
    b = orderedBatchBounds(v, sizeof(Vertex), 2, 2, 100, 100, 0);
    CHECK_BOX(b, 100, 100, 0, 0, "count 2");
    /* the fourth vertex is not part of a complete triangle (:7) */
    b = orderedBatchBounds(v, sizeof(Vertex), 4, 2, 100, 100, 0);
    CHECK_BOX(b, 2, 3, 22, 18, "count 4");
    /* the same W is fine when it is positive (:16) */
    b = orderedBatchBounds(v, sizeof(Vertex), 3, 2, 100, 100, W_OFFSET);
    CHECK_BOX(b, 2, 3, 22, 18, "positive W");

    /* W 0, -1 or NaN: the whole target (:16) */
    static const float badW[] = {0.0f, -1.0f, NAN};
    for (unsigned i = 0; i < sizeof(badW) / sizeof(badW[0]); i++) {
        Vertex t[3] = {{1.5f, 2.25f, 1}, {10, 2.25f, badW[i]}, {1.5f, 8, 1}};
        b = orderedBatchBounds(t, sizeof(Vertex), 3, 2, 100, 100, W_OFFSET);
        CHECK_BOX(b, 0, 0, 100, 100, "bad W");
        /* without a W offset the W is not read (:13) */
        b = orderedBatchBounds(t, sizeof(Vertex), 3, 2, 100, 100, 0);
        CHECK_BOX(b, 2, 3, 22, 18, "bad W, no offset");
    }
    /* a non-finite position: the whole target (:19) */
    {
        Vertex t[3] = {{1.5f, 2.25f, 1}, {INFINITY, 2.25f, 1}, {1.5f, 8, 1}};
        b = orderedBatchBounds(t, sizeof(Vertex), 3, 1, 100, 100, 0);
        CHECK_BOX(b, 0, 0, 100, 100, "infinite x");
    }

    /* off the target: x0 floor(-5)-1 clamps to 0, x1 ceil(30)+2 stays (:26-29) */
    {
        Vertex t[3] = {{-5, 10, 1}, {30, 10, 1}, {30, 20, 1}};
        b = orderedBatchBounds(t, sizeof(Vertex), 3, 1, 100, 100, 0);
        CHECK_BOX(b, 0, 9, 32, 22, "vertex at -5");
    }
    /* x1 ceil(200)+2 clamps to w 100 (:28) */
    {
        Vertex t[3] = {{50, 50, 1}, {200, 50, 1}, {50, 60, 1}};
        b = orderedBatchBounds(t, sizeof(Vertex), 3, 1, 100, 100, 0);
        CHECK_BOX(b, 49, 49, 100, 62, "vertex at 200");
    }
}

static void estimate(void) {
    OrderedBox band = {0, 0, 8, 8};
    OrderedBox boxes[3] = {{0, 0, 10, 10}, {5, 5, 15, 15}, {10, 10, 0, 0}};
    /* 8*8 + 3*3 inside the band (:38-40) */
    uint64_t e = orderedEstimate(boxes, 2, band);
    CHECK(e == 73, "estimate %llu, expected 73", (unsigned long long)e);
    /* an inverted box has no positive width or height and adds 0 (:40) */
    e = orderedEstimate(boxes, 3, band);
    CHECK(e == 73, "estimate with an inverted box %llu, expected 73", (unsigned long long)e);
    e = orderedEstimate(boxes + 2, 1, band);
    CHECK(e == 0, "inverted box alone %llu, expected 0", (unsigned long long)e);
}

static void bandEnd(void) {
    static OrderedBox boxes[ORDERED_TRIANGLES + 1];
    for (int i = 0; i <= ORDERED_TRIANGLES; i++) {
        boxes[i] = (OrderedBox){0, 0, 10, 100};
    }
    OrderedBox col = {0, 0, 10, 100};
    int r;

    /* the band grows while 10 columns * rows <= 50: 5 rows (:47-53) */
    r = orderedBandEnd(boxes, 1, col, 0, 50);
    CHECK(r == 5, "band end %d, expected 5", r);

    /* each refusal returns y unchanged (:46) */
    r = orderedBandEnd(boxes, 1, (OrderedBox){5, 0, 5, 100}, 7, 50);
    CHECK(r == 7, "width 0: %d, expected 7", r);
    r = orderedBandEnd(boxes, 1, (OrderedBox){5, 0, 3, 100}, 7, 50);
    CHECK(r == 7, "negative width: %d, expected 7", r);
    r = orderedBandEnd(boxes, 0, col, 7, 50);
    CHECK(r == 7, "count 0: %d, expected 7", r);
    r = orderedBandEnd(boxes, ORDERED_TRIANGLES + 1, col, 7, 1u << 20);
    CHECK(r == 7, "count 65: %d, expected 7", r);
    r = orderedBandEnd(boxes, 1, col, 100, 50);
    CHECK(r == 100, "y at col.y1: %d, expected 100", r);
    r = orderedBandEnd(boxes, 1, col, 120, 50);
    CHECK(r == 120, "y past col.y1: %d, expected 120", r);
    r = orderedBandEnd(boxes, 1, (OrderedBox){0, 0, 60, 100}, 7, 50);
    CHECK(r == 7, "width 60 > capacity 50 / count 1: %d, expected 7", r);
    r = orderedBandEnd(boxes, 6, col, 7, 50);
    CHECK(r == 7, "width 10 > capacity 50 / count 6: %d, expected 7", r);
}

static void independent(void) {
    /* corners: bit 1 (x0,y0), 2 (x1,y0), 4 (x0,y1), 8 (x1,y1) (:80) */
    Vertex rect[6] = {{0, 0, 1}, {20, 0, 1}, {20, 20, 1}, {0, 0, 1}, {20, 20, 1}, {0, 20, 1}};
    int r;

    /* a single triangle is always independent (:57) */
    r = orderedIndependent(rect, sizeof(Vertex), 3, W_OFFSET);
    CHECK(r == 1, "one triangle: %d", r);
    /* any count but 3 or 6 is not (:58) */
    r = orderedIndependent(rect, sizeof(Vertex), 4, W_OFFSET);
    CHECK(r == 0, "count 4: %d", r);

    /* split along the other diagonal: bits 11 and 13, common 9 (:85) */
    r = orderedIndependent(rect, sizeof(Vertex), 6, W_OFFSET);
    CHECK(r == 1, "rectangle on the (x0,y0)-(x1,y1) diagonal: %d", r);
    /* split along the (x1,y0)-(x0,y1) diagonal: common 6 (:85) */
    {
        Vertex t[6] = {{0, 0, 1}, {20, 0, 1}, {0, 20, 1}, {20, 0, 1}, {20, 20, 1}, {0, 20, 1}};
        r = orderedIndependent(t, sizeof(Vertex), 6, W_OFFSET);
        CHECK(r == 1, "rectangle on the (x1,y0)-(x0,y1) diagonal: %d", r);
    }

    /* unequal or bad W is read only with a W offset (:63, :64, :72) */
    {
        Vertex t[6];
        for (int i = 0; i < 6; i++) t[i] = rect[i];
        t[4].w = 2;
        r = orderedIndependent(t, sizeof(Vertex), 6, W_OFFSET);
        CHECK(r == 0, "unequal W accepted: %d", r);
        r = orderedIndependent(t, sizeof(Vertex), 6, 0);
        CHECK(r == 1, "unequal W without an offset refused: %d", r);
        t[4].w = NAN;
        r = orderedIndependent(t, sizeof(Vertex), 6, W_OFFSET);
        CHECK(r == 0, "NaN W accepted: %d", r);
        r = orderedIndependent(t, sizeof(Vertex), 6, 0);
        CHECK(r == 1, "NaN W without an offset refused: %d", r);
    }

    /* a corner repeated within one triangle (:81) */
    {
        Vertex t[6] = {{0, 0, 1}, {20, 0, 1}, {0, 0, 1}, {0, 0, 1}, {20, 20, 1}, {0, 20, 1}};
        r = orderedIndependent(t, sizeof(Vertex), 6, W_OFFSET);
        CHECK(r == 0, "repeated corner accepted: %d", r);
    }
    /* a rectangle of zero width (:76) */
    {
        Vertex t[6] = {{0, 0, 1}, {0, 0, 1}, {0, 20, 1}, {0, 0, 1}, {0, 20, 1}, {0, 20, 1}};
        r = orderedIndependent(t, sizeof(Vertex), 6, W_OFFSET);
        CHECK(r == 0, "zero-width rectangle accepted: %d", r);
    }
    /* a vertex off the rectangle's corners (:79) */
    {
        Vertex t[6] = {{0, 0, 1}, {20, 0, 1}, {20, 20, 1}, {0, 0, 1}, {20, 20, 1}, {10, 20, 1}};
        r = orderedIndependent(t, sizeof(Vertex), 6, W_OFFSET);
        CHECK(r == 0, "vertex off a corner accepted: %d", r);
    }
}

int main(void) {
    bounds();
    estimate();
    bandEnd();
    independent();
    if (failures == 0) {
        printf("orderedtest: ok\n");
    }
    return failures ? 1 : 0;
}
