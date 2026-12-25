/* What a press of the battle effects' Play button does (play_press.h): an effect
 * at the last tick, or stopped by a full sprite heap, starts over, any other goes
 * on from where it is, and one that plays pauses. */
#include "play_press.h"

#include <stdio.h>

static int checks, failures;
#include "test/check.h"

#define MOST 10000 /* battlefx.cpp's LIMIT */

static const char* const names[] = {
    [XG_PLAY_PAUSE] = "PAUSE",
    [XG_PLAY_GO] = "GO",
    [XG_PLAY_RESTART] = "RESTART",
};

static const char* name(int press) {
    return press >= 0 && press < (int)(sizeof(names) / sizeof(names[0])) ? names[press] : "no such press";
}

static const struct {
    int playing, tick, heapFull, anim;
    int press;
} presses[] = {
    /* At the last tick. */
    {0, 10000, 0, 0, XG_PLAY_RESTART},
    {0, 10000, 0, 5, XG_PLAY_RESTART},
    /* The heap is full, at any tick. */
    {0, 412, 1, 3, XG_PLAY_RESTART},
    {0, 0, 1, 3, XG_PLAY_RESTART},
    /* At the start, in the middle and one tick before the last. */
    {0, 0, 0, 0, XG_PLAY_GO},
    {0, 412, 0, 3, XG_PLAY_GO},
    {0, 9999, 0, 3, XG_PLAY_GO},
    /* No animation. */
    {0, 10000, 0, -1, XG_PLAY_GO},
    {0, 412, 1, -1, XG_PLAY_GO},
    /* Playing. */
    {1, 412, 0, 3, XG_PLAY_PAUSE},
    {1, 10000, 0, 3, XG_PLAY_PAUSE},
    {1, 412, 1, 3, XG_PLAY_PAUSE},
};

int main(void) {
    for (int i = 0; i < (int)(sizeof(presses) / sizeof(presses[0])); i++) {
        int playing = presses[i].playing, tick = presses[i].tick, heapFull = presses[i].heapFull, anim = presses[i].anim;
        int press = xgPlayPress(playing, xgTicksSpent(tick, MOST, heapFull), 0, anim);
        EXPECTF(press == presses[i].press, "playing %d, tick %d, heap full %d, anim %d: expected %s, came %s (%d)",
                playing, tick, heapFull, anim, name(presses[i].press), name(press), press);
    }
    if (failures) {
        fprintf(stderr, "battle effects play press: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("battle effects play press: %d checks passed\n", checks);
    return 0;
}
