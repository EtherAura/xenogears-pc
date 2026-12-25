#ifndef PORT_EXTRAS_PLAY_PRESS_H
#define PORT_EXTRAS_PLAY_PRESS_H

/*
 * What a press of a viewer's Play button does: the model viewer's (models.cpp)
 * and the battle effects' (battlefx.cpp).
 */

enum { XG_PLAY_PAUSE, XG_PLAY_GO, XG_PLAY_RESTART };

/* playing: the program runs now. ended: it is at its end. loop: the Loop box
 * (the battle effects have none: 0). anim: the program, below 0 for none. With
 * Loop off an ended program would stop again at once, so it starts over; with
 * Loop on playback itself repeats it, after holding the last pose. */
static inline int xgPlayPress(int playing, int ended, int loop, int anim) {
    if (playing) {
        return XG_PLAY_PAUSE;
    }
    return ended && !loop && anim >= 0 ? XG_PLAY_RESTART : XG_PLAY_GO;
}

/* A battle effect's end: no program says where it is, so it plays until `most`
 * ticks are done or its sprites fill the heap (heapFull), which only a new
 * start clears. */
static inline int xgTicksSpent(int tick, int most, int heapFull) {
    return heapFull || tick >= most;
}

#endif
