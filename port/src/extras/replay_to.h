#ifndef PORT_EXTRAS_REPLAY_TO_H
#define PORT_EXTRAS_REPLAY_TO_H

/*
 * The sprite viewer's way back to an animation's step (sprites.cpp).
 */

#include <algorithm>

namespace extras {

/* Starts the animation over and runs it to the step it was at; returns the step
 * reached. restart() draws the first step itself and returns whether the
 * animation started: 0 when it did not. step() runs one more, at most 10000
 * times, as many as a bookmark replays. */
template <class Restart, class Step> int replayTo(int steps, Restart restart, Step step) {
    if (!restart()) {
        return 0;
    }
    const int more = std::clamp(steps, 1, 10001) - 1;
    for (int k = 0; k < more; k++) {
        step();
    }
    return 1 + more;
}

} // namespace extras

#endif
