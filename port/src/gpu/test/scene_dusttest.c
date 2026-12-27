/* Footstep dust's steps (scene_dust.h, xg-12d2): puffs left and right of the
 * line walked, as many at any frame rate, faint at a walk, and in place on the
 * ground while the world map's origin moves with the player. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gpu/scene_dust.h"
#include "test/check.h"

static int checks;

static const float still[2] = {0, 0};

/* A separate toe, a heel and the shin. The shin is above the slice used
 * for the footprint and the toe is just clear as the heel comes down. */
static GearSole boot(float x, float gap) {
    GearSole foot = {0};
    gearSolePoint(&foot, x - 40, gap + 12, -60, 500);
    gearSolePoint(&foot, x + 40, gap, 120, 500);
    gearSolePoint(&foot, x, gap, 100, 500);
    gearSolePoint(&foot, x, gap + 160, 280, 500);
    return foot;
}

static int gearSteps(void) {
    for (int every = 1; every <= 4; every++) {
        SceneDust d = {0};
        for (int t = 0; t <= 48; t += every) {
            int root[3] = {0, 31, t * 8};
            GearSole feet[2] = {boot(-56, t >= 8 && t < 16 ? 55 : 7),
                                boot(56, t >= 16 && t < 24 ? 42 : 3)};
            if (t == 32) feet[0] = boot(-56, 25); /* rock onto the toe */
            gearDustStep(&d.gear, 1000u + (unsigned)t, 2, 1, root, 31, 500, feet);
            CHECK(d.gear.next == (t >= 16) + (t >= 24));
        }
        CHECK(d.gear.plant[0].room[0] == -56 && d.gear.plant[1].room[0] == 56);
        CHECK(d.gear.plant[0].room[1] == 31 && d.gear.plant[0].room[2] == 30);
        CHECK(d.gear.plant[0].born - 1016u < (unsigned)every && d.gear.plant[1].born == 1024);
        CHECK(d.gear.plant[0].radius == 90 && d.next == 0 && d.rng == 0);
        d.vblank = 1048;
        dustStep(&d, 1050, 1, NULL, 0, still);
        CHECK(!d.gear.next && !d.gear.plant[0].radius);
    }
    /* No plant across a replaced model, missing pose, teleport or pause. */
    int root[3] = {0};
    GearDust g = {0};
    GearSole up[2] = {boot(0, 50)}, down[2] = {boot(0, 0)};
    gearDustStep(&g, 10, 0, 1, root, 0, 500, up);
    gearDustStep(&g, 12, 0, 2, root, 0, 500, down);
    gearDustStep(&g, 14, 0, 2, root, 0, 500, up);
    gearDustStep(&g, 16, 0, 2, root, 0, 500, (GearSole[2]){{0}});
    gearDustStep(&g, 18, 0, 2, root, 0, 500, down);
    gearDustStep(&g, 20, 0, 2, root, 0, 500, up);
    root[0] = 500;
    gearDustStep(&g, 22, 0, 2, root, 0, 500, down);
    gearDustStep(&g, 24, 0, 2, root, 0, 500, up);
    gearDustStep(&g, 25 + DUST_PAUSE, 0, 2, root, 0, 500, down);
    CHECK(g.next == 0);
    return 0;
}

/* A foot going `speed` room units a vblank up the room (z), a scene every
 * `every` vblanks for `vblanks`; as on the world map with `map`: the foot
 * stays and the origin moves. Returns how many puffs it dropped. */
static int walk(SceneDust* dust, float speed, int every, int vblanks, int map) {
    int dropped = 0, last = dust->next;
    for (int v = 0; v <= vblanks; v += every) {
        float z = speed * (float)v, foot[1][3] = {{0, 10, map ? 0 : z}}, origin[2] = {0, map ? z : 0};
        dustStep(dust, 1000u + (uint32_t)v, 7, (const float (*)[3])foot, 1, origin);
        dropped += (dust->next - last + SCENE_DUST) % SCENE_DUST;
        last = dust->next;
    }
    return dropped;
}

int main(void) {
    CHECK(gearSteps() == 0);
    const float run = 9.3f, stroll = 2.4f, step = DUST_STEP * DUST_HEIGHT; /* Fei in the fields, measured */

    /* A run: a puff each step at full strength, beside the line, left and right in turn. */
    static SceneDust a;
    int steps = (int)(run * 120 / step), dropped = walk(&a, run, 1, 120, 0);
    CHECK(dropped == steps && steps > 20 && steps < SCENE_DUST);
    CHECK(fabsf(a.fastest - run / DUST_HEIGHT) < 0.001f);
    for (int i = 0; i < dropped; i++) {
        float x = a.puff[i].map[0], z = a.puff[i].map[2];
        CHECK(a.puff[i].strength == 1.0f && a.puff[i].map[1] == 10);
        CHECK(fabsf(x) >= 0.99f * (DUST_SIDE - DUST_STRAY) * DUST_HEIGHT && fabsf(x) <= 1.01f * (DUST_SIDE + DUST_STRAY) * DUST_HEIGHT);
        CHECK(i == 0 || (x > 0) != (a.puff[i - 1].map[0] > 0));
        CHECK(fabsf(z - run * (float)(a.puff[i].born - 1000u)) <= 1.01f * DUST_STRAY * DUST_HEIGHT);
    }

    /* As many in a room of 30, 20 or 15 scenes a second. */
    for (int every = 2; every <= 4; every++) {
        static SceneDust b;
        memset(&b, 0, sizeof(b));
        CHECK(walk(&b, run, every, 120, 0) == steps);
    }

    /* A walk: about every other step, faint; standing: none. */
    static SceneDust w;
    int slow = walk(&w, stroll, 2, 1200, 0), paces = (int)(stroll * 1200 / step);
    CHECK(paces < SCENE_DUST + 10 && slow > paces / 4 && slow < 3 * paces / 4);
    for (int i = 0; i < slow; i++) CHECK(w.puff[i].strength > 0 && w.puff[i].strength < 0.45f);
    static SceneDust s;
    CHECK(walk(&s, 0, 1, 600, 0) == 0 && s.fastest == 0);

    /* The world map: the player's point stays, the origin moves; the puffs lie where they do in a field. */
    static SceneDust m;
    CHECK(walk(&m, run, 1, 120, 1) == steps && memcmp(m.puff, a.puff, sizeof(m.puff)) == 0);

    /* Two side by side, half a height apart: each its own way and steps. */
    static SceneDust two;
    for (int v = 0; v <= 120; v++) {
        float feet[2][3] = {{0, 0, run * (float)v}, {42, 0, run * (float)v}};
        dustStep(&two, 1000u + (uint32_t)v, 7, (const float (*)[3])feet, 2, still);
        CHECK(two.count == 2 && fabsf(two.travel[0] - run * (float)v) < 0.5f && fabsf(two.travel[1] - run * (float)v) < 0.5f);
    }

    /* A jump farther than a foot goes, or after a pause (a menu): the foot starts again, with no puff. */
    static SceneDust j;
    float at[1][3] = {{0, 0, 0}};
    dustStep(&j, 1000, 7, (const float (*)[3])at, 1, still);
    at[0][2] = 200;
    dustStep(&j, 1001, 7, (const float (*)[3])at, 1, still);
    CHECK(j.next == 0 && j.travel[0] == 0);
    at[0][2] = 240;
    dustStep(&j, 1001 + DUST_PAUSE + 1, 7, (const float (*)[3])at, 1, still);
    CHECK(j.next == 0 && j.travel[0] == 0);

    /* Another room starts with none. */
    CHECK(a.puff[0].strength > 0);
    dustStep(&a, 1121, 8, (const float (*)[3])at, 1, still);
    for (int i = 0; i < SCENE_DUST; i++) CHECK(a.puff[i].strength == 0);

    /* More feet than there is room for: the first ones only. */
    static float many[SCENE_FIGURES + 3][3];
    dustStep(&a, 1122, 8, (const float (*)[3])many, SCENE_FIGURES + 3, still);
    CHECK(a.count == SCENE_FIGURES);

    printf("scene_dusttest: %d checks passed\n", checks);
    return 0;
}
