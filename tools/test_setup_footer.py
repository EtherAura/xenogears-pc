#!/usr/bin/env python3
"""Exercise menu.cpp's footer labels and the first-launch wizard's Back action.

Compile the real menu with its configured UI flags, as in test_field_speed_ui.
Link only the reached sections and provide explicit stubs for their dependencies.
"""

import argparse
import os
import re
from pathlib import Path
from tempfile import TemporaryDirectory

import l10n
import test_field_speed_ui as fx


# The keyboard reset hint's Delete key: the key's name (msgctxt "key"), not the
# verb "Delete" the catalogs also have.
DELETE_KEY = "key" + l10n.CONTEXT_END + "Delete"
# The keyboard legend's fixed Enter and Esc keys, looked up the same way.
ENTER_KEY = "key" + l10n.CONTEXT_END + "Enter"
ESC_KEY = "key" + l10n.CONTEXT_END + "Esc"
# A configured key whose SDL name is words (Left Shift; the legend leaves out
# the menu's own keys, Return among them): sections.cpp's table of key names
# (msgctxt "key"), looked up by buttonKeyName.
SECTIONS = fx.UI / "sections.cpp"


def key_text_of(menu: Path, english: str) -> str:
    """The real French catalog's text for a key's name menu.cpp looks up
    (msgctxt "key"): the extractor must find that key in menu.cpp, and fr.po
    must translate it to something other than the English (and, for Delete,
    the verb)."""
    found = l10n.extract([menu])
    wanted = "key" + l10n.CONTEXT_END + english
    if wanted not in found:
        raise fx.Broken(f"{menu.name} does not look up the {english} key's name (NC_(\"key\", \"{english}\"))")
    catalog = fx.UI / "lang/fr.po"
    entries = {e.key: e for e in l10n.read_po(catalog) if not e.obsolete}
    key = entries.get(wanted)
    if key is None or l10n.usable(key) is not None:
        raise fx.Broken(f"{catalog.name} has no usable msgctxt \"key\" entry for {english}")
    verb = entries.get(english) if english == "Delete" else None
    if key.msgstr in (english, verb.msgstr if verb else None):
        raise fx.Broken(f"{catalog.name}'s {english} key is not told from the English or the verb")
    return key.msgstr


PROBE = r'''
#include "@MENU@"

static bool nativeSkin, translated = true, noDisc = true, boundReset = true;
static bool squareTranslation = true;
// The keyboard reset hint's Delete key (menu.cpp resetText): off, the catalog
// gives nothing for it (as before); on, the real catalog's key entry (@KEY_TEXT@,
// fr.po's msgctxt "key") and " or " answer.
static bool keyCatalog, keyEntry = true, boundKey = true;
static const char keyId[] = @KEY_ID@;
// The keyboard legend's Enter and Esc (menu.cpp legend): the same catalog
// switches, fr.po's msgctxt "key" entries (@ENTER_TEXT@, @ESC_TEXT@); with
// boundMenuKeys, Circle and Cross have keys C and V (the configured names).
static bool boundMenuKeys;
static const char enterId[] = @ENTER_ID@, escId[] = @ESC_ID@;
// With wordKey, Circle's key is Left Shift, words SDL names in English: its
// name in the sense "key" (fr.po's, @WORD_TEXT@), as buttonKeyName looks it up.
static bool wordKey;
static int padLookups;

namespace ImGui {
void MemFree(void* memory) { free(memory); }
}
namespace menu {
bool discSetupNoDisc() { return noDisc; }
}
namespace sfx {
void play(Sound) {}
}
namespace skin {
bool native() { return nativeSkin; }
const char* actionGlyph(const char* button) {
    if (!strcmp(button, "circle")) return "glyph-circle";
    if (!strcmp(button, "cross")) return "glyph-cross";
    if (!strcmp(button, "square")) return "glyph-square";
    return nullptr;
}
}
extern "C" {
const char* padConfirmButton() { return "circle"; }
const char* padCancelButton() { return "cross"; }
const char* padActionLabel(const char* button) {
    if (!strcmp(button, "circle")) return "Back";
    if (!strcmp(button, "cross")) return "Circle";
    if (!strcmp(button, "square")) return boundReset ? "Options" : "";
    if (!strcmp(button, "l1")) return "LB";
    return nullptr;
}
const char* l10nText(const char* english) {
    // l10n.cpp: "context\004text" (NC_) looks up the pair; the context is never shown.
    const char* plain = strchr(english, '\004') != nullptr ? strchr(english, '\004') + 1 : english;
    if (!keyCatalog || !translated) return plain;
    if (keyEntry && !strcmp(english, keyId)) return @KEY_TEXT@;
    if (keyEntry && !strcmp(english, enterId)) return @ENTER_TEXT@;
    if (keyEntry && !strcmp(english, escId)) return @ESC_TEXT@;
    if (!strcmp(english, " or ")) return " ou ";
    return plain;
}
const char* l10nTextIn(const char* context, const char* english) {
    if (!strcmp(context, "key"))
        return keyCatalog && translated && keyEntry && !strcmp(english, "Left Shift") ? @WORD_TEXT@ : english;
    if (strcmp(context, "pad")) return english;
    ++padLookups;
    if (!translated) return english;
    if (!strcmp(english, "Back")) return "Bouton retour";
    if (!strcmp(english, "Circle")) return "Rond";
    if (!strcmp(english, "Options")) return "Bouton options";
    if (squareTranslation && !strcmp(english, "Square")) return "Carré";
    return english;
}
const char* padButtonName(int button) {
    if (button == 0) return "square";
    if (boundMenuKeys && button == 1) return "circle";
    if (boundMenuKeys && button == 2) return "cross";
    return "";
}
SDL_Scancode padKey(int button, int slot) {
    if (slot != 0) return SDL_SCANCODE_UNKNOWN;
    if (button == 1) return wordKey ? SDL_SCANCODE_LSHIFT : SDL_SCANCODE_C;
    if (button == 2) return SDL_SCANCODE_V;
    return boundKey ? SDL_SCANCODE_X : SDL_SCANCODE_UNKNOWN;
}
const char* SDLCALL SDL_GetScancodeName(SDL_Scancode key) {
    if (key == SDL_SCANCODE_LSHIFT) return "Left Shift";
    return key == SDL_SCANCODE_X ? "X" : key == SDL_SCANCODE_C ? "C" : key == SDL_SCANCODE_V ? "V" : "";
}
SDL_JoystickID* SDLCALL SDL_GetGamepads(int* count) { *count = 0; return nullptr; }
void SDLCALL SDL_free(void*) {}
}

static int failures;
static void expect(const char* what, const char* actual, const char* expected) {
    const bool ok = !strcmp(actual, expected);
    printf("%s %s: %s (expected %s)\n", ok ? "ok" : "FAIL", what, actual, expected);
    failures += !ok;
}

static void expect(const char* what, bool ok) {
    printf("%s %s\n", ok ? "ok" : "FAIL", what);
    failures += !ok;
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    using namespace menu;
    st.setup = true;
    inputUse.note(LegendInputEvent::Controller);
    Legend labels = legend();
    expect("configured choose", labels.choose, "Bouton retour");
    expect("configured back", labels.back, "Rond");
    expect("configured reset", resetText(), "Bouton options");
    expect("missing catalog entry and missing R1", labels.section, "LB");
    boundReset = false;
    expect("translated empty reset binding", resetText(), "Carré");
    squareTranslation = false;
    expect("empty reset binding with missing catalog entry", resetText(), "Square");
    squareTranslation = true;
    boundReset = true;

    translated = false;
    labels = legend();
    expect("English choose", labels.choose, "Back");
    expect("English back", labels.back, "Circle");
    expect("English reset", resetText(), "Options");
    boundReset = false;
    expect("empty reset binding", resetText(), "Square");
    boundReset = true;

    translated = true;
    noDisc = false;
    labels = legend();
    expect("disc-loaded choose", labels.choose, "Back");
    expect("disc-loaded reset", resetText(), "Options");
    noDisc = true;
    st.setup = false;
    labels = legend();
    expect("outside setup choose", labels.choose, "Back");
    st.setup = true;

    padLookups = 0;
    nativeSkin = true;
    labels = legend();
    expect("native choose", labels.choose, "glyph-circle");
    expect("native back", labels.back, "glyph-cross");
    expect("native reset", resetText(), "glyph-square");
    expect("native skips pad translation", padLookups ? "lookup" : "none", "none");

    nativeSkin = false;
    inputUse.note(LegendInputEvent::KeyboardMouse);
    labels = legend();
    expect("keyboard choose", labels.choose, "Enter");
    expect("keyboard back", labels.back, "Esc");
    expect("keyboard movement", labels.move, "Arrows");
    expect("keyboard reset", resetText(), "X or Delete");
    expect("keyboard skips pad translation", padLookups ? "lookup" : "none", "none");

    // The Delete key's name from the catalog (the key, not the verb), with
    // the translated separator only after an assigned key.
    keyCatalog = true;
    expect("translated keyboard reset", resetText(), "X ou " @KEY_TEXT@);
    boundKey = false;
    expect("translated keyboard reset without a key", resetText(), @KEY_TEXT@);
    boundKey = true;
    keyEntry = false;
    expect("keyboard reset with missing key entry", resetText(), "X ou Delete");
    boundKey = false;
    expect("unassigned keyboard reset with missing key entry", resetText(), "Delete");
    boundKey = true;
    keyEntry = true;
    translated = false;
    expect("English keyboard reset", resetText(), "X or Delete");
    boundKey = false;
    expect("English keyboard reset without a key", resetText(), "Delete");
    boundKey = true;
    translated = true;

    // The legend's Enter and Esc from the catalog (the keys' names), after
    // the configured key's name (never translated) and the same "/".
    labels = legend();
    expect("translated keyboard choose", labels.choose, @ENTER_TEXT@);
    expect("translated keyboard back", labels.back, @ESC_TEXT@);
    expect("translated keyboard movement", labels.move, "Arrows");
    boundMenuKeys = true;
    labels = legend();
    expect("translated keyboard choose with a key", labels.choose, "C/" @ENTER_TEXT@);
    expect("translated keyboard back with a key", labels.back, "V/" @ESC_TEXT@);
    // A word key's name from the catalog; a letter key (V) stays as SDL names it.
    wordKey = true;
    labels = legend();
    expect("translated keyboard choose with a word key", labels.choose, @WORD_TEXT@ "/" @ENTER_TEXT@);
    expect("translated keyboard back with a letter key", labels.back, "V/" @ESC_TEXT@);
    wordKey = false;
    keyEntry = false;
    labels = legend();
    expect("keyboard choose with missing key entry", labels.choose, "C/Enter");
    expect("keyboard back with missing key entry", labels.back, "V/Esc");
    wordKey = true;
    labels = legend();
    expect("keyboard choose with a word key and missing key entry", labels.choose, "Left Shift/Enter");
    wordKey = false;
    boundMenuKeys = false;
    labels = legend();
    expect("unassigned keyboard choose with missing key entry", labels.choose, "Enter");
    expect("unassigned keyboard back with missing key entry", labels.back, "Esc");
    keyEntry = true;
    translated = false;
    labels = legend();
    expect("English keyboard choose", labels.choose, "Enter");
    expect("English keyboard back", labels.back, "Esc");
    boundMenuKeys = true;
    labels = legend();
    expect("English keyboard choose with a key", labels.choose, "C/Enter");
    expect("English keyboard back with a key", labels.back, "V/Esc");
    wordKey = true;
    labels = legend();
    expect("English keyboard choose with a word key", labels.choose, "Left Shift/Enter");
    wordKey = false;
    boundMenuKeys = false;
    translated = true;
    keyCatalog = false;
    labels = legend();
    expect("keyboard choose without the catalog", labels.choose, "Enter");
    expect("keyboard back without the catalog", labels.back, "Esc");
    expect("keyboard skips pad translation after key lookups", padLookups ? "lookup" : "none", "none");

    st.wizard = true;
    st.section = 1; // Game setup
    st.closing = false;
    st.resetScroll = false;
    st.enterContent = false;
    st.backWanted = true;
    bool clicked = backClicked();
    if (clicked) wizardBack();
    expect("Game setup Back consumed", clicked);
    expect("Game setup Back consumed once", !backClicked());
    expect("Back returns to Discs and languages", st.section == 0);
    expect("Back from Game setup keeps wizard open", !st.closing);
    expect("Back from Game setup requests scroll reset", st.resetScroll);
    expect("Back from Game setup requests content entry", st.enterContent);

    st.backWanted = true;
    clicked = backClicked();
    if (clicked) wizardBack();
    expect("Discs and languages Back consumed", clicked);
    expect("Discs and languages Back consumed once", !backClicked());
    expect("Back from Discs and languages requests close", st.closing);
    expect("Back from Discs and languages stays on first step", st.section == 0);

    // The wizard's Next on Discs and languages (sections.cpp): the real
    // showSetupSection(1), after every Back and footer check so none sees its state.
    st.wizard = true;
    st.section = 0; // Discs and languages
    st.opened = false;
    st.closing = false;
    st.resetScroll = false;
    st.enterContent = false;
    st.backWanted = false;
    st.preGameSettings = true;
    showSetupSection(1);
    expect("Next goes to Game setup", st.section == 1);
    expect("Next keeps the setup screen open", st.opened);
    expect("Next requests scroll reset", st.resetScroll);
    expect("Next requests content entry", st.enterContent);
    expect("Next clears pre-game routing", !st.preGameSettings);
    expect("Next keeps wizard from closing", !st.closing);
    expect("Next leaves no pending Back", !backClicked());
    return failures != 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ver", choices=("us", "jp"), default="us")
    parser.add_argument("--build", type=Path, help="configured PC build directory")
    args = parser.parse_args()
    default = "gates" if args.ver == "us" else "gates-jp"
    build = args.build.resolve() if args.build else fx.ROOT / "build/pc" / default
    try:
        cache = (build / "CMakeCache.txt").read_text()
        if not re.search(rf"^XG_VERSION:\w+={args.ver.upper()}$", cache, re.M):
            raise fx.Broken(f"{build} is not a configured {args.ver.upper()} PC build")
        menu = fx.UI / "menu.cpp"
        key_text = key_text_of(menu, "Delete")
        enter_text = key_text_of(menu, "Enter")
        esc_text = key_text_of(menu, "Esc")
        word_text = key_text_of(SECTIONS, "Left Shift")
        compiler, _ = fx.statement(build, "ui", menu)
        with TemporaryDirectory(prefix="setup-footer-", dir=build) as scratch:
            source = Path(scratch) / "probe.cpp"
            probe = (PROBE.replace("@MENU@", menu.as_posix())
                     .replace("@KEY_ID@", l10n.c_string(DELETE_KEY))
                     .replace("@KEY_TEXT@", l10n.c_string(key_text))
                     .replace("@ENTER_ID@", l10n.c_string(ENTER_KEY))
                     .replace("@ENTER_TEXT@", l10n.c_string(enter_text))
                     .replace("@ESC_ID@", l10n.c_string(ESC_KEY))
                     .replace("@ESC_TEXT@", l10n.c_string(esc_text))
                     .replace("@WORD_TEXT@", l10n.c_string(word_text)))
            source.write_text(probe, encoding="utf-8")
            exe = source.with_suffix("")
            compiled = fx.run([fx.ROOT / "tools/yield.sh", *compiler, *fx.EXTRA_FLAGS,
                               source, "-Wl,--gc-sections", "-o", exe], 900, cwd=build,
                              env={**os.environ, "TMPDIR": scratch})
            if compiled.returncode:
                raise fx.Broken(compiled.stdout + compiled.stderr)
            result = fx.run([fx.ROOT / "tools/yield.sh", exe], 30, cwd=scratch)
            print(result.stdout, end="")
            if result.stderr:
                print(result.stderr, end="")
            return result.returncode
    except (OSError, fx.Broken) as error:
        print(f"Fixture error: {error}")
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
