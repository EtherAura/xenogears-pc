#ifndef PORT_EXTRAS_BATTLE_CLOCK_H
#define PORT_EXTRAS_BATTLE_CLOCK_H

#include <algorithm>

namespace extras {

struct BattleClock {
    double due = 0;
};

// Only whole native ticks advance the preview. Keep the fraction across
// frames and speed changes, but don't catch up a long time in the background.
inline int battleClockSteps(BattleClock& clock, double seconds, double tickRate, int speed) {
    double scale = speed == 0 ? 0.25 : speed == 1 ? 0.5 : 1.0;
    clock.due += std::clamp(seconds, 0.0, 0.1) * tickRate * scale;
    int ticks = int(clock.due);
    clock.due -= ticks;
    return ticks;
}

inline bool battleRepeatNow(bool repeat, bool playing, bool active, int ticksSinceEnd, int hold) {
    return repeat && playing && !active && ticksSinceEnd >= hold;
}

} // namespace extras

#endif
