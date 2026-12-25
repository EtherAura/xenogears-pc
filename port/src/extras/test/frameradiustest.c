/* The radius the model viewer frames a scene by (frame_radius.h): small models
 * without a skeleton by their own size, the others as before, on made-up
 * bounds. */
#include "frame_radius.h"

#include <stdio.h>

static int checks, failures;
#include "test/check.h"

#define TOLERANCE 0.001f

static const struct {
    float min[3], max[3];
    int bones;
    float radius;
} scenes[] = {
    /* Small, no skeleton. */
    {{-8, -8, -8}, {8, 8, 8}, 0, 13.8564f},
    {{90, 0, 0}, {110, 0, 0}, 0, 10}, /* away from the origin */
    {{0, 0, 0}, {2, 0, 0}, 0, 8},     /* held at the least radius */
    {{-16, 0, 0}, {16, 0, 0}, 0, 16},
    /* Larger. */
    {{-100, -200, -50}, {100, 200, 50}, 0, 229.1288f},
    {{-17, 0, 0}, {17, 0, 0}, 0, 17},
    /* Without bounds. */
    {{0, 0, 0}, {0, 0, 0}, 0, 1000},
    /* On a skeleton. */
    {{-8, -8, -8}, {8, 8, 8}, 20, 1000},
    {{-10, -10, -10}, {10, 10, 10}, 20, 17.3205f},
};

int main(void) {
    for (int i = 0; i < (int)(sizeof(scenes) / sizeof(scenes[0])); i++) {
        float r = xgFrameRadius(scenes[i].min, scenes[i].max, scenes[i].bones);
        EXPECTF(fabsf(r - scenes[i].radius) <= TOLERANCE, "scene %d: %f, not %f", i, r, scenes[i].radius);
    }
    if (failures) {
        fprintf(stderr, "frame radius: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("frame radius: %d checks passed\n", checks);
    return 0;
}
