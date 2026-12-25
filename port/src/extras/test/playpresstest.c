/* What a press of the model viewer's Play button does (play_press.h): a program
 * that ended with Loop off starts over, any other goes on from where it is, and
 * one that plays pauses. */
#include "play_press.h"

#include <stdio.h>

static int checks, failures;
#include "test/check.h"

static const char* const names[] = {
    [XG_PLAY_PAUSE] = "PAUSE",
    [XG_PLAY_GO] = "GO",
    [XG_PLAY_RESTART] = "RESTART",
};

static const char* name(int press) {
    return press >= 0 && press < (int)(sizeof(names) / sizeof(names[0])) ? names[press] : "no such press";
}

static const struct {
    int playing, ended, loop, anim;
    int press;
} presses[] = {
    /* Ended, Loop off. */
    {0, 1, 0, 0, XG_PLAY_RESTART},
    {0, 1, 0, 7, XG_PLAY_RESTART},
    /* Paused in the middle. */
    {0, 0, 0, 3, XG_PLAY_GO},
    {0, 0, 1, 3, XG_PLAY_GO},
    /* Ended, Loop on: the loop holds the last pose, then repeats. */
    {0, 1, 1, 3, XG_PLAY_GO},
    /* No program. */
    {0, 1, 0, -1, XG_PLAY_GO},
    {0, 0, 0, -1, XG_PLAY_GO},
    /* Playing. */
    {1, 0, 0, 3, XG_PLAY_PAUSE},
    {1, 0, 1, 3, XG_PLAY_PAUSE},
    {1, 1, 0, 3, XG_PLAY_PAUSE},
    {1, 1, 1, 3, XG_PLAY_PAUSE},
    {1, 0, 1, -1, XG_PLAY_PAUSE},
};

int main(void) {
    for (int i = 0; i < (int)(sizeof(presses) / sizeof(presses[0])); i++) {
        int playing = presses[i].playing, ended = presses[i].ended, loop = presses[i].loop, anim = presses[i].anim;
        int press = xgPlayPress(playing, ended, loop, anim);
        EXPECTF(press == presses[i].press, "playing %d, ended %d, loop %d, anim %d: expected %s, came %s (%d)", playing,
                ended, loop, anim, name(presses[i].press), name(press), press);
    }
    if (failures) {
        fprintf(stderr, "play press: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("play press: %d checks passed\n", checks);
    return 0;
}
