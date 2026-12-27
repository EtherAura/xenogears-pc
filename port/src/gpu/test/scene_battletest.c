/* The battle's light follows the drawn burst and ends with it. */
#include "gpu/scene_battle.h"
#include "test/check.h"

static int checks;

static void add(BattleImpacts* hits, int n, float x, float z, int blend, int r, int b) {
    SceneVertex quad[4] = {{x - 3, 140, z}, {x + 3, 140, z}, {x - 3, 148, z}, {x + 3, 148, z}};
    for (int i = 0; i < n; i++) battleSpark(hits, quad, blend, r, 0, b);
}

int main(void) {
    BattleImpacts hits = {0};
    float light[2][4] = {0};
    /* No light from averaging, subtraction, black, a source behind the
     * camera or a single additive quad. */
    add(&hits, 5, 100, 6000, 0, 128, 0);
    add(&hits, 5, 100, 6000, 2, 128, 0);
    add(&hits, 5, 100, 6000, 1, 0, 0);
    add(&hits, 5, 100, -10, 1, 128, 0);
    add(&hits, 1, 100, 6000, 1, 128, 0);
    battleLight(light, &hits, 160, 164, 512, 1);
    CHECK(light[0][3] == 0 && light[1][3] == 0);
    /* A neighbouring spark at quarter strength moves the weighted centre.
     * At this projection distance one PS1 pixel spans ten view units. */
    hits = (BattleImpacts){0};
    add(&hits, 4, 160, 5120, 3, 0, 128);
    add(&hits, 1, 180, 5120, 1, 0, 128);
    battleLight(light, &hits, 160, 164, 512, 0);
    CHECK(light[0][3] == 0 && light[1][3] == 0);
    battleLight(light, &hits, 160, 164, 512, 1);
    CHECK(light[0][0] == 100 && light[0][1] == -200 && light[0][2] == 5120);
    CHECK(light[0][3] > 0 && light[1][0] == 0 && light[1][2] == 1);
    CHECK(light[1][3] > 0 && light[1][3] < 13);
    /* Keep simultaneous targets apart, including one projected over the
     * first at another depth. Use the strongest, bounded even at 100 cells. */
    add(&hits, 3, 160, 10240, 1, 128, 0);
    battleLight(light, &hits, 160, 164, 512, 1);
    CHECK(light[0][0] == 0 && light[0][2] == 10240 && light[1][0] == 1);
    add(&hits, 100, 100, 5120, 1, 128, 0);
    battleLight(light, &hits, 160, 164, 512, 1);
    CHECK(light[0][0] == -600 && light[0][2] == 5120 && light[1][3] == 13);
    printf("scene_battletest: %d checks passed\n", checks);
    return 0;
}
