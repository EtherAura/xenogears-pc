// parseHotkey: the settings.ini text of a hotkey (perf_overlay_key,
// present_shader_next_key...) to its key and modifiers, and hotkeyMatches
// against SDL keyboard input.

#include "ui/hotkey.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int failures = 0;

void expect(const char* text, const char* def, SDL_Scancode key, int mods, const char* shown) {
    menu::Hotkey h = menu::parseHotkey(text, def);
    if (h.key == key && h.mods == mods && std::strcmp(h.text, shown) == 0) return;
    std::fprintf(stderr,
                 "ui_hotkeytest: parseHotkey(\"%s\", \"%s\") gave key %d mods %d \"%s\", expected key %d mods %d "
                 "\"%s\"\n",
                 text ? text : "(null)", def, (int)h.key, h.mods, h.text, (int)key, mods, shown);
    failures++;
}

void expectMatch(const menu::Hotkey& hotkey, SDL_Scancode key, int mods, bool expected) {
    const bool matched = menu::hotkeyMatches(hotkey, key, mods);
    if (matched == expected) return;
    std::fprintf(stderr, "ui_hotkeytest: hotkeyMatches(\"%s\", key %d, mods %#x) gave %d, expected %d\n",
                 hotkey.text, (int)key, (unsigned)mods, matched, expected);
    failures++;
}

} // namespace

int main() {
    using menu::HOTKEY_ALT;
    using menu::HOTKEY_CTRL;
    using menu::HOTKEY_SHIFT;

    // What it did already.
    expect("Shift+F5", "F10", SDL_SCANCODE_F5, HOTKEY_SHIFT, "Shift+F5");
    expect("Ctrl+Alt+F10", "F5", SDL_SCANCODE_F10, HOTKEY_CTRL | HOTKEY_ALT, "Ctrl+Alt+F10");
    expect("control+shift+f10", "F5", SDL_SCANCODE_F10, HOTKEY_CTRL | HOTKEY_SHIFT, "Ctrl+Shift+F10");
    expect("F5", "Shift+F5", SDL_SCANCODE_F5, 0, "F5");
    expect("", "Shift+F5", SDL_SCANCODE_F5, HOTKEY_SHIFT, "Shift+F5");
    expect(nullptr, "Shift+F5", SDL_SCANCODE_F5, HOTKEY_SHIFT, "Shift+F5");
    expect("none", "Shift+F5", SDL_SCANCODE_UNKNOWN, 0, "none");
    expect("NoSuchKey", "Shift+F5", SDL_SCANCODE_F5, HOTKEY_SHIFT, "Shift+F5");

    // An unknown name before a '+' is not dropped: the whole text names no key, so the default.
    expect("Bogus+F5", "Shift+F5", SDL_SCANCODE_F5, HOTKEY_SHIFT, "Shift+F5");
    expect("Super+F5", "Shift+F5", SDL_SCANCODE_F5, HOTKEY_SHIFT, "Shift+F5");
    expect("Shift+Bogus+F5", "F10", SDL_SCANCODE_F10, 0, "F10");

    // An SDL key name with a '+' inside it can be bound, with or without modifiers.
    SDL_Scancode plusMinus = SDL_GetScancodeFromName("Keypad +/-");
    if (plusMinus == SDL_SCANCODE_UNKNOWN) {
        std::fprintf(stderr, "ui_hotkeytest: SDL names no \"Keypad +/-\" key\n");
        return 1;
    }
    char shown[64];
    std::snprintf(shown, sizeof(shown), "%s", SDL_GetScancodeName(plusMinus));
    expect("Keypad +/-", "F10", plusMinus, 0, shown);
    std::snprintf(shown, sizeof(shown), "Shift+%s", SDL_GetScancodeName(plusMinus));
    expect("Shift+Keypad +/-", "F10", plusMinus, HOTKEY_SHIFT, shown);

    expect("shift+f5", "F10", SDL_SCANCODE_F5, HOTKEY_SHIFT, "Shift+F5");
    expect("sHiFt+f5", "F10", SDL_SCANCODE_F5, HOTKEY_SHIFT, "Shift+F5");
    const int allMods = HOTKEY_CTRL | HOTKEY_ALT | HOTKEY_SHIFT;
    expect("Shift+Alt+Control+F5", "F10", SDL_SCANCODE_F5, allMods, "Ctrl+Alt+Shift+F5");
    const menu::Hotkey combined = menu::parseHotkey("Shift+Alt+Control+F5", "F10");
    expect(combined.text, "F10", combined.key, combined.mods, "Ctrl+Alt+Shift+F5");

    const menu::Hotkey shiftF5 = menu::parseHotkey("Shift+F5", "F10");
    expectMatch(shiftF5, SDL_SCANCODE_F5, SDL_KMOD_LSHIFT, true);
    expectMatch(shiftF5, SDL_SCANCODE_F5, SDL_KMOD_RSHIFT, true);
    expectMatch(shiftF5, SDL_SCANCODE_F5, SDL_KMOD_LSHIFT | SDL_KMOD_LCTRL, false);
    expectMatch(shiftF5, SDL_SCANCODE_F5, SDL_KMOD_NONE, false);
    expectMatch(shiftF5, SDL_SCANCODE_F6, SDL_KMOD_LSHIFT, false);
    expectMatch(shiftF5, SDL_SCANCODE_F5, SDL_KMOD_LSHIFT | SDL_KMOD_NUM | SDL_KMOD_CAPS, true);

    const menu::Hotkey none = menu::parseHotkey("none", "Shift+F5");
    for (int key = SDL_SCANCODE_UNKNOWN; key < SDL_SCANCODE_COUNT; ++key) {
        expectMatch(none, static_cast<SDL_Scancode>(key), SDL_KMOD_NONE, false);
    }

    if (failures) return 1;
    std::puts("ui_hotkeytest: parsing and matching passed");
    return 0;
}
