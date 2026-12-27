/* The room the scene effects go by (scene_room.h): a field's number turns to
 * the next room's while the old room is still drawn. */
#include <math.h>
#include <stdio.h>

#include "gpu/scene_room.h"
#include "gpu/scene_fixtures.h"
#include "test/check.h"

static int checks;

enum { FIELD = 62, HOUSE = 63, BATTLE = 0x10000, MAP = 0x20000 };

/* A run of scenes: what the game gives, and what each is drawn as. */
static struct { int room, have, loaded; } now;
static int scene(int given) {
    now.room = sceneRoom(given, now.room, now.have, &now.loaded);
    now.have = 1;
    return now.room;
}

int main(void) {
    /* The first scene of all has nothing before it. */
    CHECK(scene(FIELD) == FIELD);
    CHECK(scene(FIELD) == FIELD);
    /* A way out: the number is the house's while the field waits for the disc and fades. */
    CHECK(scene(HOUSE) == FIELD);
    CHECK(scene(HOUSE) == FIELD);
    now.loaded = 1;
    CHECK(scene(HOUSE) == HOUSE);
    CHECK(now.loaded == 0);
    CHECK(scene(HOUSE) == HOUSE);
    /* Asked for and taken back: the room was never another. */
    CHECK(scene(FIELD) == HOUSE);
    CHECK(scene(HOUSE) == HOUSE);
    /* A battle or the world map is never late, and a field after one is its own, loaded or not. */
    CHECK(scene(FIELD) == HOUSE);
    CHECK(scene(BATTLE) == BATTLE);
    CHECK(scene(FIELD) == FIELD);
    now.loaded = 1; /* told before the battle's scenes: kept for the field's */
    CHECK(scene(MAP) == MAP);
    CHECK(now.loaded == 1);
    CHECK(scene(HOUSE) == HOUSE);
    CHECK(now.loaded == 0);
    /* The same room loaded again (after a menu or a battle) stays the same. */
    now.loaded = 1;
    CHECK(scene(HOUSE) == HOUSE);
    CHECK(scene(FIELD) == HOUSE);
    /* Each field supplies at most as many lights as fit in the shader
     * block. A camera turn moves the source without changing its colour. */
    CHECK(!roomFixtures(BATTLE) && !roomFixtures(MAP) && !roomFixtures(17));
    const int lit[] = {9, 25, 26, 44, 78, 79, 95, 96, 98, 150, 151, 237, 282, 295, 369, 373, 400, 460, 614, 616, 670};
    const float view[3][3] = {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}}, origin[3] = {12, 8, 100};
    for (unsigned i = 0; i < sizeof(lit) / sizeof(lit[0]); ++i) {
        const RoomFixtures* f = roomFixtures(lit[i]);
        CHECK(f && f->room == lit[i] && f->count > 0 && f->count <= SCENE_FIXTURES);
        CHECK(f->sprites > 0 && f->sprites <= 1 && f->scenery >= 0 && f->scenery <= 1);
        float block[8 * SCENE_FIXTURES] = {0};
        fixturesInView(block, f, 2, view, origin);
        for (int k = 0; k < f->count; ++k) {
            const RoomLight* s = &f->light[k];
            const float* at = block + 8 * k;
            for (int j = 0; j < 8; ++j) CHECK(isfinite(at[j]));
            CHECK(s->radius > 0 && s->power > 0);
            CHECK(s->red >= 0 && s->green >= 0 && s->blue >= 0);
            CHECK(s->red > 0 || s->green > 0 || s->blue > 0);
            CHECK(at[0] == 12 - 2 * s->z && at[1] == 8 + 2 * s->y);
            CHECK(at[2] == 100 + 2 * s->x && at[3] == 2 * s->radius);
            CHECK(at[4] == s->red && at[5] == s->green && at[6] == s->blue && at[7] == s->power);
        }
        for (int j = 8 * f->count; j < 8 * SCENE_FIXTURES; ++j) CHECK(block[j] == 0);
    }
    /* The two campsite scenes mirror the same fire along Z. Both leave
     * the painted light on the ground alone. */
    const RoomFixtures* camp = roomFixtures(25);
    const RoomFixtures* other = roomFixtures(26);
    CHECK(camp && other && camp->count == 1 && other->count == 1);
    CHECK(camp->scenery == 0 && other->scenery == 0 && camp->sprites == other->sprites);
    const RoomLight *a = camp->light, *b = other->light;
    CHECK(a->x == b->x && a->y == b->y && a->z < 0 && a->z == -b->z);
    CHECK(a->radius == b->radius && a->power == b->power);
    CHECK(a->red == b->red && a->green == b->green && a->blue == b->blue);
    /* The window and pendants stay in place across the two portrait
     * scenes. Lacan's canvas moves closer to the floor and off centre. */
    const RoomFixtures* portrait = roomFixtures(98);
    const RoomFixtures* memory = roomFixtures(670);
    CHECK(portrait && memory && portrait->count == 4 && memory->count == 4);
    for (int i = 0; i < 3; ++i) {
        a = &portrait->light[i];
        b = &memory->light[i];
        CHECK(a->x == b->x && a->y == b->y && a->z == b->z);
        CHECK(a->radius == b->radius && a->red == b->red && a->green == b->green && a->blue == b->blue);
    }
    CHECK(memory->light[3].x != portrait->light[3].x && memory->light[3].y > portrait->light[3].y);
    printf("scene_roomtest: %d checks passed\n", checks);
    return 0;
}
