/* The facing the sprite viewer keeps from one animation to the next
 * (facing_kept.h): the same way round when the number of facings changes, and
 * the front after an animation with one facing. */
#include "facing_kept.h"

#include <stdio.h>

static int checks, failures;
#include "test/check.h"

static const struct {
    int from, to, dir;
    int facing;
} steps[] = {
    /* 8 facings to 4. */
    {8, 4, 4, 2},
    {8, 4, 2, 1},
    {8, 4, 5, 2},
    {8, 4, 0, 0},
    {8, 4, 7, 3},
    /* 4 facings to 8. */
    {4, 8, 2, 4},
    {4, 8, 1, 2},
    {4, 8, 3, 6},
    {4, 8, 0, 0},
    /* From one facing: the front. */
    {1, 8, 0, 4},
    {1, 4, 0, 2},
    /* To one facing. */
    {8, 1, 4, 0},
    {1, 1, 0, 0},
    /* The same number of facings. */
    {8, 8, 5, 5},
    {4, 4, 3, 3},
};

int main(void) {
    for (int i = 0; i < (int)(sizeof(steps) / sizeof(steps[0])); i++) {
        int from = steps[i].from, to = steps[i].to, dir = steps[i].dir;
        int facing = xgFacingKept(from, to, dir);
        EXPECTF(facing == steps[i].facing, "from %d facings to %d, facing %d: expected %d, came %d", from, to, dir,
                steps[i].facing, facing);
    }
    if (failures) {
        fprintf(stderr, "facing kept: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("facing kept: %d checks passed\n", checks);
    return 0;
}
