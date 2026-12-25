/* The map viewer's overlay lines on the screen (map_line.h): cut at the near
 * plane and at the coordinate limit, on made-up ends in camera space. */
#include "map_line.h"

#include <stdio.h>

static int checks, failures;
static int at; /* the case under test */
#define CHECK_CONTEXT fprintf(stderr, "case %d: ", at)
#include "test/check.h"

typedef struct {
    float a[3], b[3];
    int drawn;
    int xy[4];
} Case;

static const Case cases[] = {
    /* Past the limit at one end, either way round. */
    {{0, 500, 4000}, {0, 500, -4000}, 1, {320, 365, 320, 30000}},
    {{0, 500, -4000}, {0, 500, 4000}, 1, {320, 30000, 320, 365}},
    {{-600, 100, 3000}, {-600, 100, -1000}, 1, {120, 273, -30000, 5293}},
    /* Past it at both ends, a part between them within. */
    {{-600, 8, 16}, {600, 8, 16}, 1, {-30000, 740, 30000, 740}},
    {{600, 0, 16}, {0, 600, 16}, 1, {30000, 8060, 8060, 30000}},
    /* Within it: the ends as projected. */
    {{-100, 50, 1000}, {200, -50, 2000}, 1, {220, 290, 420, 215}},
    {{10, 10, 1000}, {10, 10, -1000}, 1, {330, 250, 945, 865}},
    {{0, 0, 1000}, {400, 0, 16}, 1, {320, 240, 25320, 240}},
    /* All of it past the limit: along an axis, beside one, across a corner. */
    {{600, 0, 16}, {700, 0, 16}, 0, {0}},
    {{-600, 600, 16}, {600, 600, 16}, 0, {0}},
    {{460, 640, 16}, {640, 460, 16}, 0, {0}},
    /* All of it nearer than the near plane. */
    {{0, 0, 10}, {5, 5, -50}, 0, {0}},
};

int main(void) {
    for (at = 0; at < (int)(sizeof(cases) / sizeof(cases[0])); at++) {
        const Case* c = &cases[at];
        int16_t xy[4] = {0};
        int drawn = xgMapLine(c->a, c->b, 1000, 320, 240, xy);
        EXPECTF(drawn == c->drawn, "%d", drawn);
        for (int k = 0; k < 4 && c->drawn; k++) {
            EXPECTF(xy[k] == c->xy[k], "coordinate %d is %d, not %d", k, xy[k], c->xy[k]);
        }
    }
    if (failures) {
        fprintf(stderr, "map lines: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("map lines: %d checks passed\n", checks);
    return 0;
}
