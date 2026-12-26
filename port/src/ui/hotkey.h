// A hotkey the player can set in settings.ini (diagnostics.cpp's perf_overlay_key,
// shaders.cpp's present_shader_next_key...): an SDL key name with "Shift+",
// "Ctrl+" or "Alt+" before it, or "none".

#ifndef PORT_UI_HOTKEY_H
#define PORT_UI_HOTKEY_H

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "l10n.h"
#include "system/keyname.h"

namespace menu {

enum { HOTKEY_SHIFT = 1, HOTKEY_CTRL = 2, HOTKEY_ALT = 4 };

struct Hotkey {
    SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
    int mods = 0;
    char text[48] = ""; // in English, as settings.ini names it ("Shift+F5", "none"); the menu shows hotkeyLabel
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
        // Only a known modifier name before the '+' is a modifier; anything else
        // ("Bogus+F5", SDL's "Keypad +/-") stays whole as the key name.
        size_t len = (size_t)(plus - name);
        int mod = 0;
        if (len == 5 && !SDL_strncasecmp(name, "shift", len)) mod = HOTKEY_SHIFT;
        else if ((len == 4 && !SDL_strncasecmp(name, "ctrl", len)) ||
                 (len == 7 && !SDL_strncasecmp(name, "control", len)))
            mod = HOTKEY_CTRL;
        else if (len == 3 && !SDL_strncasecmp(name, "alt", len)) mod = HOTKEY_ALT;
        if (mod == 0) break;
        h.mods |= mod;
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

// A hotkey as the menu shows it: Hotkey::text with the key's name in the menu's
// language (the sense "key": sections.cpp keyLabels). The modifiers and "none"
// have no entry in that sense and stay as they are. Make it where it is drawn, so
// that it follows a change of language; each label holds its own text, so one
// hint can show two.
struct HotkeyLabel {
    char text[128]; // a longer name is cut after a whole UTF-8 character
};

inline HotkeyLabel hotkeyLabel(const Hotkey& h) {
    HotkeyLabel label;
    if (h.key == SDL_SCANCODE_UNKNOWN) {
        SDL_strlcpy(label.text, h.text, sizeof(label.text));
        return label;
    }
    const int mods = snprintf(label.text, sizeof(label.text), "%s%s%s", h.mods & HOTKEY_CTRL ? "Ctrl+" : "",
                              h.mods & HOTKEY_ALT ? "Alt+" : "", h.mods & HOTKEY_SHIFT ? "Shift+" : "");
    SDL_utf8strlcpy(label.text + mods, trc("key", padKeyDisplayName(h.key)), sizeof(label.text) - (size_t)mods);
    return label;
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
