/* The setting photo_mode and the ways into a photo (photo.h). */
#include <SDL3/SDL.h>

#include "photo.h"
#include "settings.h"
#include "uihooks.h"

int photoModeOn(void) { return settingsBool("photo_mode", 0); }

void photoModeSet(int on) {
    settingsDescribe("photo_mode", "photo_mode: 1 to pause for a photo with P or Select+Circle, 0 off (default)");
    settingsSetInt("photo_mode", !!on);
    settingsSave();
}

/* pad.c leaves a key bound to a game button alone. The touch pad's Photo
 * button comes here directly, whatever the player has bound P to. */
int photoKey(int scancode, int mod) {
    if (scancode != SDL_SCANCODE_P || (mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_SHIFT | SDL_KMOD_GUI)) ||
        !photoModeOn() || uiIsOpen()) return 0;
    photoWant();
    return 1;
}

#define PAD_CIRCLE 0x0020u
#define PAD_SELECT 0x0100u
#define PAD_START 0x0800u
#define PAIR (PAD_SELECT | PAD_CIRCLE)

int photoHoldsSelect(void) { return photoModeOn(); }

/* Port 1's live buttons, each vblank. Returns the pair that asked for the
 * photo, to be kept from everything else until each button is let go.
 * Circle already down belongs to the game (run, cancel or confirm). */
unsigned photoPad(unsigned buttons) {
    static unsigned last, taken;
    unsigned down = buttons & ~last;
    last = buttons;
    taken &= buttons;
    if (buttons & PAD_START) return taken = 0; /* never hold back the game's soft reset */
    if ((buttons & PAIR) == PAIR && (down & PAD_CIRCLE) && photoModeOn() && !uiIsOpen()) {
        photoWant();
        taken = PAIR;
    }
    return taken;
}
