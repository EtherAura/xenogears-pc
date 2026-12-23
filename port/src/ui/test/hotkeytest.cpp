// parseHotkey: the settings.ini text of a hotkey (perf_overlay_key,
// present_shader_next_key...) to its key and modifiers, hotkeyMatches against
// SDL keyboard input, and hotkeyLabel: the hotkey as the menu shows it, the
// key's name in the menu's language (a stand-in for l10n.cpp here).

#include "ui/hotkey.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

int failures = 0;

// The stand-in's language: English, or a made-up one with these key names.
bool translated = false;
std::string longName; // Home's name in it
int lookups = 0;
std::string askedContext, askedText; // the last lookup

const char* const madeUpNames[][2] = {
    {"Insert", "挿入キー"},
    {"PageUp", "Página ↑"},
    {"Keypad +/-", "Clé ±"},
    {"F5", "Ф5"},
};

} // namespace

// (l10n.h) As l10n.cpp's: the chosen language's text in the sense, else the English.
// Other senses have other words, the modifiers' and "none" too: none may show.
extern "C" const char* l10nTextIn(const char* context, const char* english) {
    lookups++;
    askedContext = context;
    askedText = english;
    if (!translated) return english;
    if (askedContext != "key") return "(another sense)";
    if (askedText == "Home") return longName.c_str();
    for (const auto& name : madeUpNames) {
        if (askedText == name[0]) return name[1];
    }
    return "(no such key)";
}

namespace {

void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "ui_hotkeytest: %s\n", what);
    failures++;
}

// The label made now: its text, and one lookup, of the key's SDL name in the sense "key" (none for no key).
void expectLabel(const menu::Hotkey& hotkey, const char* shown) {
    lookups = 0;
    askedContext.clear();
    askedText.clear();
    const menu::HotkeyLabel label = menu::hotkeyLabel(hotkey);
    const bool named = hotkey.key != SDL_SCANCODE_UNKNOWN;
    const bool asked = lookups == (named ? 1 : 0) && askedContext == (named ? "key" : "") &&
                       askedText == (named ? SDL_GetScancodeName(hotkey.key) : "");
    if (asked && std::strcmp(label.text, shown) == 0) return;
    std::fprintf(stderr,
                 "ui_hotkeytest: hotkeyLabel(\"%s\") %s gave \"%s\", expected \"%s\" (%d lookups, the last \"%s\" in "
                 "the sense \"%s\")\n",
                 hotkey.text, translated ? "translated" : "in English", label.text, shown, lookups, askedText.c_str(),
                 askedContext.c_str());
    failures++;
}

// A name too long for the label, of one repeated character after `pad` ASCII ones (so that the
// cut falls on each of its bytes in turn): cut after a whole character, and no sooner than needed.
void expectCut(const char* character, size_t pad) {
    const std::string prefix = "Ctrl+Alt+Shift+" + std::string(pad, 'x');
    const size_t size = std::strlen(character);
    longName = std::string(pad, 'x');
    while (longName.size() < 2 * sizeof(menu::HotkeyLabel::text)) longName += character;
    const menu::HotkeyLabel label = menu::hotkeyLabel(menu::parseHotkey("Ctrl+Alt+Shift+Home", "F10"));
    const size_t length = SDL_strnlen(label.text, sizeof(label.text));
    const size_t room = sizeof(label.text) - 1;
    std::string whole = prefix;
    while (whole.size() + size <= room) whole += character;
    if (length <= room && whole == label.text) return;
    std::fprintf(stderr, "ui_hotkeytest: a long name of \"%s\" after %zu letters was cut to %zu bytes, expected %zu\n",
                 character, pad, length, whole.size());
    failures++;
}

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

    // The label: Hotkey::text in English; in another language the key's name alone changes. Each
    // hotkey is parsed once, before the language is switched there and back.
    std::string plusMinusText = SDL_GetScancodeName(plusMinus);
    const struct {
        menu::Hotkey hotkey;
        std::string english, other;
    } labels[] = {
        {menu::parseHotkey("Insert", "F10"), "Insert", "挿入キー"},
        {menu::parseHotkey("F5", "F10"), "F5", "Ф5"},
        {menu::parseHotkey("Ctrl+PageUp", "F10"), "Ctrl+PageUp", "Ctrl+Página ↑"},
        {menu::parseHotkey("Alt+PageUp", "F10"), "Alt+PageUp", "Alt+Página ↑"},
        {menu::parseHotkey("Shift+PageUp", "F10"), "Shift+PageUp", "Shift+Página ↑"},
        {menu::parseHotkey("Shift+Alt+Control+Insert", "F10"), "Ctrl+Alt+Shift+Insert", "Ctrl+Alt+Shift+挿入キー"},
        {menu::parseHotkey("Keypad +/-", "F10"), plusMinusText, "Clé ±"},
        {menu::parseHotkey("Shift+Keypad +/-", "F10"), "Shift+" + plusMinusText, "Shift+Clé ±"},
        {none, "none", "none"},
        {menu::parseHotkey("Shift+none", "F10"), "none", "none"},
    };
    for (bool on : {false, true, false}) {
        translated = on;
        for (const auto& l : labels) {
            expectLabel(l.hotkey, (on ? l.other : l.english).c_str());
            check(l.english == l.hotkey.text, "a label changed Hotkey::text");
        }
    }

    // Two labels in one call (shaders.cpp's hint), and one kept while the next is made.
    translated = true;
    const menu::Hotkey next = menu::parseHotkey("Shift+PageUp", "F10");
    const menu::Hotkey prev = menu::parseHotkey("Ctrl+Insert", "F10");
    char both[2 * sizeof(menu::HotkeyLabel::text)];
    std::snprintf(both, sizeof(both), "%s, %s", menu::hotkeyLabel(next).text, menu::hotkeyLabel(prev).text);
    check(std::strcmp(both, "Shift+Página ↑, Ctrl+挿入キー") == 0, "two labels in one call are not both right");
    const menu::HotkeyLabel first = menu::hotkeyLabel(next);
    const menu::HotkeyLabel second = menu::hotkeyLabel(prev);
    check(std::strcmp(first.text, "Shift+Página ↑") == 0, "the second label changed the first");
    check(std::strcmp(second.text, "Ctrl+挿入キー") == 0, "the second label is wrong");

    // Characters of 1 to 4 bytes.
    for (const char* character : {"w", "é", "キ", "𝄞"}) {
        for (size_t pad = 0; pad < 4; pad++) expectCut(character, pad);
    }

    // settings.ini's text is English in every language, and names the same hotkey again.
    expect("Shift+Alt+Control+Insert", "F10", SDL_SCANCODE_INSERT, allMods, "Ctrl+Alt+Shift+Insert");
    expect("Ctrl+Alt+Shift+Insert", "F10", SDL_SCANCODE_INSERT, allMods, "Ctrl+Alt+Shift+Insert");
    for (const auto& l : labels) {
        const menu::Hotkey& h = l.hotkey;
        expect(h.text, "F10", h.key, h.key != SDL_SCANCODE_UNKNOWN ? h.mods : 0, h.text);
    }

    if (failures) return 1;
    std::puts("ui_hotkeytest: parsing, matching and labels passed");
    return 0;
}
