/* The map viewer's free camera directions (orbit_axes.h): known angles, then
 * against the rows of the view drawn, for fields and for the world map (z
 * negated). */
#include "orbit_axes.h"

#include <stdio.h>

static int checks, failures;
static float yaw, pitch; /* the case under test, degrees */
static int mirrored;
#define CHECK_CONTEXT fprintf(stderr, "yaw %g, pitch %g, mirrored %d: ", yaw, pitch, mirrored)
#include "test/check.h"

#define TOLERANCE 1e-5f

typedef struct {
    float yaw, pitch;
    float right[3], up[3], fwd[3]; /* right: not mirrored */
} Case;

static const Case cases[] = {
    {0, 0, {1, 0, 0}, {0, -1, 0}, {0, 0, 1}},
    {90, 0, {0, 0, -1}, {0, -1, 0}, {1, 0, 0}},
    {0, 30, {1, 0, 0}, {0, -0.866025f, 0.5f}, {0, 0.5f, 0.866025f}},
    {90, 30, {0, 0, -1}, {0.5f, -0.866025f, 0}, {0.866025f, 0.5f, 0}},
};

static void axes(float right[3], float up[3], float fwd[3]) {
    const float radians = 3.14159265f / 180.0f;
    xgOrbitAxes(yaw * radians, pitch * radians, mirrored, right, up, fwd);
}

static int near(float a, float b) {
    return fabsf(a - b) <= TOLERANCE;
}

static float dot(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void knownAngles(void) {
    for (int i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++) {
        const Case* c = &cases[i];
        yaw = c->yaw, pitch = c->pitch;
        for (mirrored = 0; mirrored < 2; mirrored++) {
            float right[3], up[3], fwd[3];
            axes(right, up, fwd);
            for (int k = 0; k < 3; k++) {
                float r = mirrored ? -c->right[k] : c->right[k];
                EXPECTF(near(right[k], r), "right[%d] is %f, not %f", k, right[k], r);
                EXPECTF(near(up[k], c->up[k]), "up[%d] is %f, not %f", k, up[k], c->up[k]);
                EXPECTF(near(fwd[k], c->fwd[k]), "fwd[%d] is %f, not %f", k, fwd[k], c->fwd[k]);
            }
        }
    }
}

/* The view's rows, right and down, as lookAt (mapworld.c) makes them. */
static void viewRows(void) {
    static const float yaws[] = {40, 200}, pitches[] = {-50, 35};
    for (int i = 0; i < 8; i++) {
        yaw = yaws[i >> 2], pitch = pitches[i >> 1 & 1], mirrored = i & 1;
        float right[3], up[3], f[3];
        axes(right, up, f);
        if (mirrored) {
            right[2] = -right[2], up[2] = -up[2], f[2] = -f[2];
        }
        float len = sqrtf(f[2] * f[2] + f[0] * f[0]);
        float r[3] = {f[2] / len, 0, -f[0] / len};
        float d[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
        EXPECTF(near(dot(r, right), 1), "%f", dot(r, right));
        EXPECTF(near(dot(d, up), -1), "%f", dot(d, up));
        EXPECTF(near(dot(r, up), 0), "%f", dot(r, up));
        EXPECTF(near(dot(d, right), 0), "%f", dot(d, right));
    }
}

int main(void) {
    knownAngles();
    viewRows();
    if (failures) {
        fprintf(stderr, "orbit axes: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("orbit axes: %d checks passed\n", checks);
    return 0;
}
