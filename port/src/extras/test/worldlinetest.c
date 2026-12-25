/* The world map viewer's overlay lines (world_line.h): a mark kept whole half a
 * map away, and its lines cut rather than dropped, on made-up marks and ends. */
#include "world_line.h"

#include <stdio.h>

static int checks, failures;
static const char* what; /* the cases under test */
static int at;
#define CHECK_CONTEXT fprintf(stderr, "%s case %d: ", what, at)
#include "test/check.h"

typedef struct {
    float p[3], mid[3];
    float out[3];
} NearCase;

/* From 100, 100 on a map 32768 across: half a map away is 16484. */
static const NearCase nearCases[] = {
    /* Two corners of an exit whose middle is just past it: both on the middle's side. */
    {{16400, 0, 200}, {16500, 0, 300}, {-16468, 0, -100}},
    {{16600, 0, 200}, {16500, 0, 300}, {-16268, 0, -100}},
    /* The same along z. */
    {{200, 0, 16400}, {200, 0, 16500}, {100, 0, 16468}},
    /* Nearer round the map's edge; the height kept. */
    {{32700, -50, 40}, {32600, -50, 40}, {-168, -50, 60}},
};

typedef struct {
    float a[3], b[3];
    int drawn;
    int xy[4];
} LineCase;

static const LineCase lineCases[] = {
    /* An end behind the camera: cut at the near plane. */
    {{0, 500, 4000}, {0, 500, -4000}, 1, {160, 152, 160, 8120}},
    /* Past the limit at both ends, a part between them within. */
    {{-3000, 8, 16}, {3000, 8, 16}, 1, {-30000, 248, 30000, 248}},
    /* An end nearer than the near plane, but on the screen's scale: as projected. */
    {{100, 10, 5}, {100, 10, 20}, 1, {5280, 632, 1440, 248}},
    {{-100, 50, 1000}, {200, -50, 2000}, 1, {134, 133, 186, 114}},
    /* Nothing of it past the near plane. */
    {{0, 0, 10}, {5, 5, -50}, 0, {0}},
};

static void nearMarks(void) {
    static const int pos[2] = {100, 100}, chunks[2] = {16, 16};
    what = "near";
    for (at = 0; at < (int)(sizeof(nearCases) / sizeof(nearCases[0])); at++) {
        const NearCase* c = &nearCases[at];
        float out[3];
        xgWorldNear(c->p, c->mid, pos, chunks, out);
        for (int k = 0; k < 3; k++) {
            EXPECTF(out[k] == c->out[k], "coordinate %d is %f, not %f", k, out[k], c->out[k]);
        }
    }
}

static void lines(void) {
    what = "line";
    for (at = 0; at < (int)(sizeof(lineCases) / sizeof(lineCases[0])); at++) {
        const LineCase* c = &lineCases[at];
        int16_t xy[4] = {0};
        int drawn = xgWorldLine(c->a, c->b, 256, 120, xy);
        EXPECTF(drawn == c->drawn, "%d", drawn);
        for (int k = 0; k < 4 && c->drawn; k++) {
            EXPECTF(xy[k] == c->xy[k], "coordinate %d is %d, not %d", k, xy[k], c->xy[k]);
        }
    }
}

int main(void) {
    nearMarks();
    lines();
    if (failures) {
        fprintf(stderr, "world map lines: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("world map lines: %d checks passed\n", checks);
    return 0;
}
