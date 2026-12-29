/* Port 1's live buttons, from the press through the last release. */
#include "system/photo.h"
#include "system/selectchord.h"
#include "test/env.h"

static int checks, photos, menuOpen, stateButtons;
#include "test/check.h"

enum { R1 = 8, TRIANGLE = 16, CIRCLE = 32, SQUARE = 128, SELECT = 256, L3 = 512, START = 2048 };
enum { TAP = 6 }; /* selectchord.c: a lone Select handed on */

extern unsigned photoPad(unsigned buttons);
void photoWant(void) { photos++; }
int uiIsOpen(void) { return menuOpen; }
int statePadHoldsSelect(void) { return stateButtons; }

/* What pad.c hands the game of one vblank. */
static unsigned sample(unsigned live) {
    unsigned taken = photoPad(live), game = selectChordFilter(live);
    if (taken & SELECT) selectChordTaken();
    return game & ~taken;
}

static int same(unsigned live, unsigned game, int vblanks) {
    for (int i = 0; i < vblanks; i++) {
        unsigned got = sample(live);
        if (got == game) continue;
        fprintf(stderr, "vblank %d of %04x: %04x, expected %04x\n", i, live, got, game);
        return 0;
    }
    return 1;
}

static int off(void) {
    for (unsigned word = 0; word <= 0xffff; word++) CHECK(sample(word) == word);
    CHECK(sample(0) == 0 && !photos);
    return 0;
}

static int on(void) {
    int n = photos;
    /* Either button may be let go first. */
    CHECK(same(SELECT, 0, 30));
    CHECK(sample(SELECT | CIRCLE) == 0 && photos == n + 1);
    CHECK(same(SELECT | CIRCLE, 0, 30) && photos == n + 1);
    CHECK(same(SELECT, 0, 3) && same(0, 0, 20));
    CHECK(same(SELECT, 0, 3) && sample(SELECT | CIRCLE) == 0 && photos == n + 2);
    CHECK(same(CIRCLE, 0, 30) && same(0, 0, 20) && photos == n + 2);
    CHECK(same(CIRCLE, CIRCLE, 3) && same(0, 0, 3)); /* the game's again */

    /* Together in one vblank: neither button reaches the game. */
    CHECK(sample(SELECT | CIRCLE) == 0 && photos == n + 3 && same(0, 0, 20));

    /* Circle already seen by the game (even one vblank before Select) must not
     * open Photo mode; Select stays the area map's on the run... */
    for (int lead = 1; lead <= 6; lead++) {
        CHECK(same(CIRCLE, CIRCLE, lead) && same(SELECT | CIRCLE, CIRCLE, 10) && photos == n + 3);
        CHECK(same(CIRCLE, SELECT | CIRCLE, TAP) && same(CIRCLE, CIRCLE, 3) && same(0, 0, 3));
    }
    /* ... until Circle is pressed anew. */
    CHECK(same(CIRCLE, CIRCLE, 30) && same(SELECT | CIRCLE, CIRCLE, 3) && same(SELECT, 0, 2));
    CHECK(sample(SELECT | CIRCLE) == 0 && photos == n + 4 && same(SELECT, 0, 2) && same(0, 0, 20));

    /* Select alone, and with buttons that ask for no photo. */
    CHECK(same(SELECT, 0, 30) && same(0, SELECT, TAP) && same(0, 0, 3));
    CHECK(same(SELECT, 0, 2) && same(SELECT | TRIANGLE | L3, TRIANGLE | L3, 5));
    CHECK(same(0, 0, TAP));
    CHECK(sample(SELECT) == 0);
    CHECK(same(SELECT | R1 | SQUARE, stateButtons ? 0 : R1 | SQUARE, 5));
    CHECK(same(0, 0, TAP) && same(0, 0, 3) && photos == n + 4);

    /* The soft reset's buttons, and an open menu. */
    CHECK(same(SELECT, 0, 2) && same(SELECT | CIRCLE | START, CIRCLE | START, 3));
    CHECK(same(0, 0, 3) && photos == n + 4);
    menuOpen = 1;
    CHECK(same(SELECT, 0, 2));
    sample(SELECT | CIRCLE);
    CHECK(photos == n + 4);
    menuOpen = 0;
    for (int i = 0; i < 20; i++) sample(0);
    return 0;
}

int main(void) {
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    CHECK(testSetEnv("XG_PHOTO_MODE", "") == 0);
    CHECK(!photoModeOn());
    if (off()) return 1;
    for (stateButtons = 0; stateButtons <= 1; stateButtons++) {
        photoModeSet(1);
        CHECK(photoModeOn());
        if (on()) return 1;
    }
    stateButtons = 0;
    photos = 0;
    photoModeSet(0);
    if (off()) return 1;
    printf("photochordtest: %d checks passed\n", checks);
    return 0;
}
