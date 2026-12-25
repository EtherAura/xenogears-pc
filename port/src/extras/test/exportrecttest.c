/* The picture rectangle of the sprite viewer's exports (export_rect.h): the
 * held frames' box with its margin, moved out to what an animation draws
 * outside it, on made-up boxes. */
#include "export_rect.h"

#include <stdio.h>
#include <string.h>

static int checks, failures;
#include "test/check.h"

#define BOX_A {-20, -60, 20, 4}, 1
#define BOX_B {-31, -100, 32, 5}, 3

static const struct {
    const char* name;
    int box[4], u;
    int haveDrawn, drawn[4];
    int out[4]; /* x0, y0, w, h */
} cases[] = {
    /* Drawn outside the box. */
    {"A, above", BOX_A, 1, {-18, -130, 18, -66}, {-22, -130, 44, 136}},
    {"A, left, right and below", BOX_A, 1, {-90, -50, 75, 40}, {-90, -62, 165, 102}},
    {"B, right", BOX_B, 1, {-31, -100, 80, 5}, {-39, -108, 40, 40}},
    {"B, left and above", BOX_B, 1, {-61, -160, 32, 5}, {-63, -162, 34, 58}},
    /* Nothing drawn, or inside the box and its margin. */
    {"A, none", BOX_A, 0, {0}, {-22, -62, 44, 68}},
    {"A, inside", BOX_A, 1, {-10, -50, 10, 0}, {-22, -62, 44, 68}},
    {"A, up to the margin's edge", BOX_A, 1, {-22, -62, 22, 6}, {-22, -62, 44, 68}},
    {"B, none", BOX_B, 0, {0}, {-39, -108, 26, 40}},
    {"B, inside", BOX_B, 1, {-30, -90, 30, 3}, {-39, -108, 26, 40}},
    {"no bounds, none", {-96, -96, 96, 96}, 3, 0, {0}, {-102, -102, 68, 68}},
};

int main(void) {
    for (int i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++) {
        const int* e = cases[i].out;
        int r[4];
        xgExportRect(cases[i].box, cases[i].haveDrawn ? cases[i].drawn : NULL, cases[i].u, r);
        EXPECTF(memcmp(r, e, sizeof(r)) == 0, "%s: expected %d,%d,%d,%d, got %d,%d,%d,%d", cases[i].name, e[0], e[1],
                e[2], e[3], r[0], r[1], r[2], r[3]);
    }
    if (failures) {
        fprintf(stderr, "export rect: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("export rect: %d checks passed\n", checks);
    return 0;
}
