/* The room the scene effects go by (scene_room.h): a field's number turns to
 * the next room's while the old room is still drawn. */
#include <stdio.h>

#include "gpu/scene_room.h"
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
    printf("scene_roomtest: %d checks passed\n", checks);
    return 0;
}
