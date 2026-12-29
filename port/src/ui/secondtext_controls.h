#ifndef PORT_UI_SECONDTEXT_CONTROLS_H
#define PORT_UI_SECONDTEXT_CONTROLS_H

#include "menu.h"
extern "C" {
#include "system/secondtext.h"
}

namespace menu {

// No game vblanks pass while the window shows its second language. Read
// every member of a chord from the menu's live keys, pads and fingers.
inline bool secondTextControlHeld() {
    if (touchSecondTextHeld()) return true;
    const GameControl& c = *secondTextControl();
    if (c.key && keyIsHeld(c.key) &&
        (!(c.mods & CONTROL_SHIFT) || keyIsHeld(SDL_SCANCODE_LSHIFT) || keyIsHeld(SDL_SCANCODE_RSHIFT)) &&
        (!(c.mods & CONTROL_CTRL) || keyIsHeld(SDL_SCANCODE_LCTRL) || keyIsHeld(SDL_SCANCODE_RCTRL)) &&
        (!(c.mods & CONTROL_ALT) || keyIsHeld(SDL_SCANCODE_LALT) || keyIsHeld(SDL_SCANCODE_RALT))) return true;
    for (const auto& b : gameControlButtons)
        if ((c.button & b.bit) && !padHeld(b.name)) return false;
    return c.button != 0;
}

} // namespace menu

#endif
