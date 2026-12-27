#ifndef PORT_EXTRAS_BATTLE_SEEK_H
#define PORT_EXTRAS_BATTLE_SEEK_H

/*
 * The Attack viewer's Play button, and its way back to a frame (battle.cpp).
 */

#include "play_press.h"

namespace extras {

/* What a press of Play does (XG_PLAY_*). At frame `most`, or after a preview
 * that failed, no tick is left to play, so it starts over: a scene without a
 * move too. */
inline int battlePress(bool playing, int frame, int most, bool failed) {
    return xgPlayPress(playing, xgTicksSpent(frame, most, failed), 0, 0);
}

/* Starts the selected move over, or loads the scene again when it has none
 * (selected below 0), and runs it to the frame. play(selected) and build()
 * return whether they worked; returns that, with nothing run when not. */
template <class Play, class Build, class Step>
bool battleSeek(int selected, int frame, Play play, Build build, Step step) {
    if (!(selected >= 0 ? play(selected) : build())) {
        return false;
    }
    step(frame);
    return true;
}

} // namespace extras

#endif
