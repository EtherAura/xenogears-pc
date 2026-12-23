#include "../model_trs.h"

#include <stdio.h>

static int checks;
static char at[48]; /* the case under test */
#define CHECK_CONTEXT fprintf(stderr, "%s: ", at)
#include "test/check.h"

typedef struct {
    char rotation;
    float scale[3];
} Case;

/* Rotations, as rows: a quarter turn about y and about x, the axes in turn, none. */
static const float Y[3][3] = {{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}};
static const float X[3][3] = {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}};
static const float C[3][3] = {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}};
static const float I[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

static const Case cases[] = {
    /* Flat on an axis the rotation moves: the missing column is not the identity's. */
    {'Y', {0, 1, 1}},
    {'Y', {0, -1, 1}},
    {'Y', {2, 0, 0}},
    {'X', {1, 0, 1}},
    {'C', {0, 2, 3}},
    {'C', {0, 0, 2}},
    /* Nothing missing, or the identity's column is the right one. */
    {'I', {1, 1, 1}},
    {'I', {0, 1, 1}},
    {'I', {1, 0, 0}},
    {'I', {0, 0, 0}},
    {'Y', {1, 2, 3}},
    {'Y', {1, 0, 1}},
    {'Y', {1, 1, -2}},
};

static int near(float a, float b) {
    return fabsf(a - b) <= 1e-5f;
}

static int isUnit(const float q[4]) {
    return near(sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]), 1);
}

/* q's rotation with its columns times s is m again. */
static int givesBack(const float q[4], const float s[3], const float m[3][3]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    const float r[3][3] = {
        {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)},
        {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)},
        {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)},
    };
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (!near(r[i][j] * s[j], m[i][j])) return 0;
        }
    }
    return 1;
}

int main(void) {
    float q[4], s[3];
    for (unsigned n = 0; n < sizeof(cases) / sizeof(cases[0]); ++n) {
        const Case* c = &cases[n];
        const float(*r)[3] = c->rotation == 'Y' ? Y : c->rotation == 'X' ? X : c->rotation == 'C' ? C : I;
        float m[3][3];
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) m[i][j] = r[i][j] * c->scale[j];
        }
        snprintf(at, sizeof(at), "%c (%g,%g,%g)", c->rotation, c->scale[0], c->scale[1], c->scale[2]);
        modelDecompose(m, q, s);
        CHECK(isUnit(q) && givesBack(q, s, m));
    }
    /* Two parallel columns leave nothing to fill the third from. */
    static const float parallel[3][3] = {{0, 0, 0}, {0, 1, 1}, {0, 0, 0}};
    snprintf(at, sizeof(at), "parallel columns");
    modelDecompose(parallel, q, s);
    CHECK(isUnit(q));
    printf("Model transforms: %d checks passed\n", checks);
    return 0;
}
