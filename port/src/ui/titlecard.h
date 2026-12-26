#ifndef PORT_UI_TITLECARD_H
#define PORT_UI_TITLECARD_H

#include <stdint.h>
#include "system/touch.h"

struct ImDrawList;

namespace titlecard {

// menu.cpp supplies SDL_GetTicks, the disc-free test its own clock.
uint64_t nowMs();

// Before starting an overlay frame. A blocked title waits even when there
// is nothing else to draw and the overlay can skip the frame altogether.
bool ready(bool menuOpen, bool movie);

// After ready: visible x,y,w,h and bottom of any corner panel in target pixels.
void draw(ImDrawList* dl, int look, const int picture[4], int unit, int below,
          const TouchControl* controls, int count);

} // namespace titlecard
#endif
