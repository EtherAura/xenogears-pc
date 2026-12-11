#ifndef PORT_UI_MENU_SOUNDS_H
#define PORT_UI_MENU_SOUNDS_H

#include "sfx.h"

namespace menu {

struct SoundDirections {
    bool step;
    bool held;
};

template <typename ReadDirections>
void requestMenuSounds(unsigned long frame, unsigned nav, bool navVisible, bool activated,
                       bool directionsEnabled, ReadDirections readDirections,
                       unsigned& lastNav, unsigned& playsSeen, unsigned long& quietUntil) {
    const bool other = sfx::plays() != playsSeen;
    const SoundDirections directions = directionsEnabled && !other ? readDirections() : SoundDirections{};

    // An explicit request owns this frame, including any focus change it caused.
    if (sfx::plays() != playsSeen) quietUntil = frame + 4;
    const bool moved = nav != lastNav && nav != 0 && lastNav != 0 && navVisible &&
                       !directions.held && frame >= quietUntil;
    if (directions.step || moved) sfx::play(sfx::MOVE);
    lastNav = nav;
    if (activated && frame >= quietUntil) sfx::play(sfx::CHOOSE);

    if (sfx::plays() != playsSeen) quietUntil = frame + 4;
    playsSeen = sfx::plays();
}

} // namespace menu

#endif
