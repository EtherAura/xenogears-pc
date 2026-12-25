/* The units the model viewer draws a field model in (view_units.h): the number
 * chosen for known views, then points projected by the GTE in those units. */
#include "view_units.h"

#include <stdio.h>

#include "gte_pc.h"

static int checks, failures;
#include "test/check.h"

static const struct {
    float screen, distance, nearest, reach;
    int units;
} views[] = {
    {720, 2000, 1000, 1000, 1},
    {720, 722, 361, 361, 1}, /* the nearest vertex just past the cap */
    {720, 720, 360, 360, 5}, /* and just under it */
    {720, 80, 40, 40, 37},
    {720, 80, 40, 3000, 10}, /* held back by the coordinates */
    {480, 240, 120, 100, 9},
    {28800, 2000, 1000, 1000, 21}, /* held back by the depth */
    {40960, 60000, 30000, 30000, 1},
    {720, 0, 0, 10, 1},
};

static const struct {
    int units, x, depth, screenX;
} points[] = {
    {37, 40, 80, 359},
    {37, -40, 80, -360},
    {37, 20, 40, 360},
    {1, 1000, 2000, 360},
};

/* The screen x of a point, its x and depth times k: identity rotation, no
 * translation or offset, H 720. */
static int project(int k, int x, int depth) {
    GteState s = {0};
    gteLoad(&s);
    gteCtc2(0, 4096); /* R11 */
    gteCtc2(2, 4096); /* R22 */
    gteCtc2(4, 4096); /* R33 */
    gteCtc2(26, 720); /* H */
    s16 v[4] = {(s16)(x * k), 0, (s16)(depth * k), 0};
    s16 xy[2];
    gte_ldv0(v);
    gte_rtps();
    gte_stsxy(xy);
    return xy[0];
}

int main(void) {
    for (int i = 0; i < (int)(sizeof(views) / sizeof(views[0])); i++) {
        int k = xgViewUnits(views[i].screen, views[i].distance, views[i].nearest, views[i].reach);
        EXPECTF(k == views[i].units, "view %d: %d, not %d", i, k, views[i].units);
    }
    for (int i = 0; i < (int)(sizeof(points) / sizeof(points[0])); i++) {
        int x = project(points[i].units, points[i].x, points[i].depth);
        EXPECTF(x == points[i].screenX, "point %d: %d, not %d", i, x, points[i].screenX);
    }
    if (failures) {
        fprintf(stderr, "view units: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("view units: %d checks passed\n", checks);
    return 0;
}
