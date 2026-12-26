/* Display name of a physical key for the player's active keyboard layout
 * (AZERTY Q->A, Z->W; QWERTZ Y<->Z; etc.). Persistence (settings.ini) and logs
 * still use SDL_GetScancodeName() so bindings stay layout-independent. */

#ifndef PORT_SYSTEM_KEYNAME_H
#define PORT_SYSTEM_KEYNAME_H

#include <SDL3/SDL.h>

static inline const char* padKeyDisplayName(SDL_Scancode scancode) {
    if (scancode == SDL_SCANCODE_UNKNOWN) {
        return "";
    }
    SDL_Keycode key = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false);
    if (key != SDLK_UNKNOWN) {
        const char* name = SDL_GetKeyName(key);
        if (name != NULL && (unsigned char)name[0] >= 0x21u && (unsigned char)name[0] <= 0x7eu &&
            name[1] == '\0') {
            return name;
        }
    }
    return SDL_GetScancodeName(scancode);
}

#endif
