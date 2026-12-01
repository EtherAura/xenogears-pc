// A hotkey the player can set in settings.ini (diagnostics.cpp's perf_overlay_key,
// shaders.cpp's present_shader_next_key...): an SDL key name with "Shift+",
// "Ctrl+" or "Alt+" before it, or "none".

#ifndef PORT_UI_HOTKEY_H
#define PORT_UI_HOTKEY_H

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

namespace menu {

enum { HOTKEY_SHIFT = 1, HOTKEY_CTRL = 2, HOTKEY_ALT = 4 };

struct Hotkey {
    SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
    int mods = 0;
    char text[48] = ""; // as the menu shows it ("Shift+F5", "none")
};

// The key a setting's text names; def when it is unset or names no key.
inline Hotkey parseHotkey(const char* s, const char* def) {
    Hotkey h;
    if (s == nullptr || s[0] == '\0') s = def;
    char buf[64];
    SDL_strlcpy(buf, s, sizeof(buf));
    char* name = buf;
    for (;;) {
        char* plus = strchr(name, '+');
        if (plus == nullptr || plus[1] == '\0') break; // "Shift++"? a '+' key name stays
        *plus = '\0';
        if (!SDL_strcasecmp(name, "shift")) h.mods |= HOTKEY_SHIFT;
        else if (!SDL_strcasecmp(name, "ctrl") || !SDL_strcasecmp(name, "control")) h.mods |= HOTKEY_CTRL;
        else if (!SDL_strcasecmp(name, "alt")) h.mods |= HOTKEY_ALT;
        name = plus + 1;
    }
    if (SDL_strcasecmp(name, "none") != 0) h.key = SDL_GetScancodeFromName(name);
    if (h.key == SDL_SCANCODE_UNKNOWN && SDL_strcasecmp(name, "none") != 0 && s != def) return parseHotkey(def, def);
    if (h.key == SDL_SCANCODE_UNKNOWN) {
        SDL_strlcpy(h.text, "none", sizeof(h.text));
    } else {
        snprintf(h.text, sizeof(h.text), "%s%s%s%s", h.mods & HOTKEY_CTRL ? "Ctrl+" : "",
                 h.mods & HOTKEY_ALT ? "Alt+" : "", h.mods & HOTKEY_SHIFT ? "Shift+" : "", SDL_GetScancodeName(h.key));
    }
    return h;
}

// The key pressed (an SDL scancode and its SDL_Keymod) is the hotkey, with exactly its modifiers.
inline bool hotkeyMatches(const Hotkey& h, int scancode, int mod) {
    if (h.key == SDL_SCANCODE_UNKNOWN || scancode != (int)h.key) return false;
    int mods = (mod & SDL_KMOD_SHIFT ? HOTKEY_SHIFT : 0) | (mod & SDL_KMOD_CTRL ? HOTKEY_CTRL : 0) |
               (mod & SDL_KMOD_ALT ? HOTKEY_ALT : 0);
    return mods == h.mods;
}

} // namespace menu

#endif
