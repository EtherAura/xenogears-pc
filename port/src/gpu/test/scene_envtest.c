/* XG_TILT_RADIUS's clamp (scene_env.h sceneEnvTilt, xg-i7nb4): NaN and
 * negative values mean no override, larger ones stop at what DofConstants'
 * 16-bit field holds, and every value in range is kept as before. */
#include <math.h>
#include <stdint.h>

#include "gpu/scene_env.h"
#include "test/check.h"

static int checks;

/* The packing vk_scene.c gives dof.comp: the radius in 16ths, low 16 bits. */
static int fits(float r) {
    if (r < 0) return 1; /* no override: never packed */
    return (int32_t)(r * 16.0f + 0.5f) <= 0xFFFF;
}

int main(void) {
    CHECK(sceneEnvTilt(5000.0) == 4095.9375f);
    CHECK(sceneEnvTilt(INFINITY) == 4095.9375f);
    CHECK(sceneEnvTilt(1e10) == 4095.9375f);
    CHECK(sceneEnvTilt(4095.9375) == 4095.9375f);
    CHECK(sceneEnvTilt(4095.96) == 4095.9375f);
    CHECK(sceneEnvTilt(NAN) == -1.0f);
    CHECK(sceneEnvTilt(-2.0) == -1.0f);
    CHECK(sceneEnvTilt(-INFINITY) == -1.0f);
    CHECK(sceneEnvTilt(-1.0) == -1.0f); /* envNumber's default: unset */
    CHECK(sceneEnvTilt(3.0) == 3.0f);
    CHECK(sceneEnvTilt(0.0) == 0.0f); /* 0: no tilt, as before */
    CHECK(sceneEnvTilt(12.34) == (float)12.34);
    CHECK(sceneEnvTilt(4095.5) == 4095.5f);

    /* Every returned radius packs into 16 bits. */
    static const double in[] = {0, 0.03, 1, 3, 12.34, 1024, 4095, 4095.9, 4095.93, 4095.9375, 4095.95, 4096, 5000,
                                65536, 1e10, 1e300, INFINITY, -2, -INFINITY, NAN};
    for (unsigned i = 0; i < sizeof in / sizeof in[0]; i++) CHECK(fits(sceneEnvTilt(in[i])));
    CHECK((int32_t)(sceneEnvTilt(5000.0) * 16.0f + 0.5f) == 0xFFFF);
    for (double v = 0; v <= 4200; v += 0.0078125) {
        float r = sceneEnvTilt(v);
        CHECK(fits(r));
        if (v <= 4095.9375) CHECK(r == (float)v);
    }

    /* sceneEnvNumber (xg-wluu4): NaN, infinities and negatives give the
     * default; everything else, 0 and the documented 1e9 band too, is kept. */
    static const double defs[] = {-1.0, 1.0};
    for (unsigned i = 0; i < sizeof defs / sizeof defs[0]; i++) {
        double def = defs[i];
        CHECK(sceneEnvNumber(NAN, def) == def);
        CHECK(sceneEnvNumber(-NAN, def) == def);
        CHECK(sceneEnvNumber(INFINITY, def) == def);
        CHECK(sceneEnvNumber(-INFINITY, def) == def);
        CHECK(sceneEnvNumber(-1.0, def) == def);
        CHECK(sceneEnvNumber(-2.5, def) == def);
        CHECK(sceneEnvNumber(-1e-300, def) == def);
        CHECK(sceneEnvNumber(1e9, def) == 1e9);
        CHECK(sceneEnvNumber(0.0, def) == 0.0);
        CHECK(sceneEnvNumber(-0.0, def) == 0.0);
        CHECK(sceneEnvNumber(2.5, def) == 2.5);
        CHECK(sceneEnvNumber(1e300, def) == 1e300);
        CHECK(sceneEnvNumber(4.9e-324, def) == 4.9e-324);
    }

    printf("scene_envtest: %d checks passed\n", checks);
    return 0;
}
