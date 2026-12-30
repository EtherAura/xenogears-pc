#!/usr/bin/env python3
"""Field speed in the F1 menu (xg-mrj.6): the Gameplay section's Field speed
row (port/src/ui/sections.cpp, drawn from the setting's entry in the menu's
options table, port/src/ui/options.cpp) and that entry, CPU only, no window.

    python tools/test_field_speed_ui.py --ver us|jp [--build DIR]

Three fixtures, built in <build>/fieldspeed-ui (removed when the run ends,
passed or failed):

  row       #includes options.cpp and sections.cpp whole and calls
            menu::gameplaySection() once per scripted frame (opt::row and
            opt::specRow as they are: the page's every row is laid out),
            after an opening frame that lists the page's groups and chooses
            Speed, as the player does (it must draw no row, call no setter
            and leave Speed open, or the fixture fails);
  registry  #includes options.cpp whole and drives opt::changed, the row
            reset (opt::finishPage over the row's keys) and opt::presetRows
            (same-frame Apply, multi-frame Cancel and Apply, "Save my current setup"), and
            opt::resetAllRow (open, Cancel, Escape and confirm).
  capture   #includes sections.cpp and exercises keyboard and gamepad capture,
            including timeout without drawing Bind, and the Default keys action
            against the real pad.c bindings with separate INIs.

The speed fixtures link fieldspeed.c, battlespeed.c, settings.c and gameplay.c,
so every value is read, set and saved by the real setters into a settings
file of the run's own (XG_SETTINGS in the scratch directory), which this
script reads back and hands to further processes.

Flags: each file is compiled with the compiler, DEFINES, INCLUDES and FLAGS
of its own statement in the build's build.ninja (targets ui and platform),
plus EXTRA_FLAGS below (the fixture's own; -fno-lto, sections for
--gc-sections, the ui directory for the copies). The link line is the
fixture's own (LINK_FLAGS below) with the libraries of fieldspeedtest.

What is not production code (the output lists it again):
  - HAND_STUBS below: the ImGui calls of the dropdown, preset rows and
    bulk reset modal, scripted; the table and the row's label (row fixture: a table
    always opens, every other row's dropdown stays closed); hint,
    overrideNote, textLines, scale; l10nText as English.
  - Every other symbol the kept code refers to and the four C files do not
    define gets a generated stub that returns 0 and records that it ran.
    The script prints the ones that ran: the row fixture's are the page's
    other calls; the registry fixture's are the getters and setters of the
    other settings, which My setup and the presets go through. Their values
    (0) are not evidence of anything and nothing here checks them.
  - fieldSpeedSetChosen and battleSpeedSetChosen are counted by ld --wrap
    and then run as they are.
  - The registry fixture pushes the row's keys into opt's rowsNow (what
    opt::row does in a real page) and tracks modal visibility across frames
    from the widget's open and close calls. For bulk reset it seeds the open Reset
    group, reads the dialogue source through an INI-backed getter stub,
    and counts calls to the dialogue setter stub.
    The noncompact preset check captures the built-in rows' selection and
    status text, with INI-backed adapters for the subsystem state it changes.

Negative controls: the same fixture over a copy of the production file with
one change must build, run to the end, and fail a named behavioural check
(a control that does not build or run is a failure of this script):
  battle-setter    the table's field_speed setter calls battleSpeedSetChosen
  swapped-2x-4x    the speeds' values are 0, 1, 4, 2
  no-registration  options.cpp has no field_speed entry

It proves the wiring and the settings; not the menu's look, not the game.
x86-64 only (the generated stubs are assembly). Exit 0 when everything held.
"""

from __future__ import annotations

import argparse
import os
import platform
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

from build_lock import folder_lock

ROOT = Path(__file__).resolve().parent.parent
UI = ROOT / "port/src/ui"
SECTIONS = UI / "sections.cpp"
OPTIONS = UI / "options.cpp"
C_FILES = ["fieldspeed.c", "battlespeed.c", "settings.c", "gameplay.c"]
EXTRA_FLAGS = ["-fno-lto", "-ffunction-sections", "-fdata-sections", f"-I{UI}"]
LINK_FLAGS = ["-no-pie", "-Wl,--gc-sections", "-Wl,--no-demangle", "-Wl,--wrap=fieldSpeedSetChosen",
              "-Wl,--wrap=battleSpeedSetChosen"]
HAND_STUBS = {
    "row": "skin::beginCombo, skin::comboItem, skin::endCombo (the scripted dropdown, Field speed's only), "
           "ImGui::Selectable (the page's groups: Speed chosen on the opening frame), "
           "ImGui::BeginTable (true), ImGui::TextUnformatted (the labels), ImGui::GetStyle (zeroed), menu::hint and "
           "menu::overrideNote (Field speed's kept), menu::scale, l10nText (English)",
    "registry": "ImGui::BeginCombo, Selectable, Text, TextUnformatted, Button, GetIO (presets), "
                "OpenPopup, BeginPopupModal, CloseCurrentPopup, "
                "BeginDisabled, EndDisabled, IsKeyPressed, GetCursorScreenPos (bulk reset), "
                "engine, aspect, vertical framing, Speedup and film grain settings adapters, rewindStats (zeroed), "
                "gameTextSource and gameTextSetSource (dialogue), GImGui (zeroed), menu::hint, "
                "menu::textLines, menu::scale, l10nText (English)",
    "capture": "gameStackOnHost (call directly), menu::scale, l10nText (English), "
               "opt::beginSubmenu and opt::plain (open Button bindings), "
               "ImGui::Button (click Default keys), BeginTable, CalcTextSize, GetContentRegionAvail, GetStyle",
}
LABELS = [("Off", 0), ("1x", 1), ("2x", 2), ("4x", 4)]
PRESETS = ["Faithful", "Enhanced 60 Hz", "Performance", "Streaming"]

COMMON = r"""
@INCLUDES@
#include <string>
extern "C" {
int gameSpeedToggleKey(int scancode, int mod);
static const char* stubNames[2048];
static int stubCount;
long fixtureStub(const char* name) {
    for (int i = 0; i < stubCount; i++) if (stubNames[i] == name) return 0;
    if (stubCount < 2048) stubNames[stubCount++] = name;
    return 0;
}
static int fieldSets, fieldLast = -1, battleSets;
void __real_fieldSpeedSetChosen(int);
void __wrap_fieldSpeedSetChosen(int v) { fieldSets++; fieldLast = v; __real_fieldSpeedSetChosen(v); }
void __real_battleSpeedSetChosen(int);
void __wrap_battleSpeedSetChosen(int v) { battleSets++; __real_battleSpeedSetChosen(v); }
const char* l10nText(const char* english) { return english; }
const char* l10nPlain(const char* english) { // l10n.cpp: an NC_() string without its context
    const char* end = strchr(english, '\004');
    return end != nullptr ? end + 1 : english;
}
}
static void stubsOut() {
    for (int i = 0; i < stubCount; i++) printf("stub\t%s\n", stubNames[i]);
    fflush(stdout);
}
namespace menu { float scale() { return 1.0f; } }
namespace skin {
float fontScale() { return 1.0f; }
void setRowTap(bool) {}
bool consumeRowTap() { return false; }
void setRowFit(void (*)(float)) {}
}
"""

ROW_FX = COMMON + r"""
static struct {
    int click, selects, rows;
    bool opening; // the first frame: the page lists its groups, Speed is chosen
    std::string id, preview, battlePreview, labels, keys, notes, before, last, hints, groups;
} fx;
ImGuiContext* GImGui;
// The row the page is in (options.cpp's own record of it): Field speed's dropdown, lines and note are kept.
static bool fieldRow() { return menu::opt::pg.rowLabel == "Field speed"; }
namespace skin {
bool beginCombo(const char* id, const char* preview, ImGuiComboFlags, float) {
    if (strcmp(id, "##battle_speed") == 0) fx.battlePreview = preview;
    if (!fieldRow()) return false; // every other row's dropdown stays closed
    fx.id = id;
    fx.preview = preview ? preview : "(null)";
    for (const menu::opt::Spec* s : menu::opt::pg.rowSpecs) fx.keys += (fx.keys.empty() ? "" : " ") + s->key;
    return true;
}
bool comboItem(const char* label, bool) {
    if (!fx.labels.empty()) fx.labels += ",";
    fx.labels += label;
    return fx.selects++ == fx.click;
}
void endCombo() {}
}
namespace ImGui {
bool BeginTable(const char*, int, ImGuiTableFlags, const ImVec2&, float) { return true; }
ImGuiStyle& GetStyle() { static ImGuiStyle* s = (ImGuiStyle*)calloc(1, sizeof(ImGuiStyle)); return *s; }
// The page's root lists its groups (opt::categories, one Selectable each, "<group>###category"); the opening frame
// chooses Speed there, as the player does. No other Selectable is ever chosen.
bool Selectable(const char* label, bool, ImGuiSelectableFlags, const ImVec2&) {
    const char* end = strstr(label, "###category");
    if (end == nullptr) return false;
    std::string group(label, end - label);
    fx.groups += (fx.groups.empty() ? "" : ",") + group;
    return fx.opening && group == "Speed";
}
// A row's label (opt::row draws it): the rows in their order.
void TextUnformatted(const char* text, const char*) {
    if (strcmp(text, "Field speed") == 0) {
        fx.rows++;
        fx.before = fx.last;
    }
    fx.last = text;
}
}
namespace menu {
void hint(const char* fmt, ...) {
    if (!fieldRow()) return;
    char t[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    fx.hints += t;
}
void overrideNote(const char* key) {
    if (!fieldRow()) return;
    fx.notes += key;
    fx.notes += ",";
}
}
int main(int argc, char** argv) {
    // Each F1 page opens on its groups: the first frame lists them and Speed is chosen; it draws no row and calls
    // no setter, and the page then has Speed open (the menu's submenu of the section), as in the real menu.
    fx = {};
    fx.opening = true;
    menu::opt::rowsNow.clear();
    menu::gameplaySection();
    const int section = menu::opt::pg.section;
    const bool listed = ("," + fx.groups + ",").find(",Speed,") != std::string::npos;
    if (!listed || fx.rows != 0 || !fx.id.empty() || fieldSets != 0 || battleSets != 0 ||
        menu::opt::sectionSubmenu[section] != "Speed") {
        fprintf(stderr, "opening the Speed group failed: groups=%s rows=%d combo=%s fieldSets=%d battleSets=%d open=%s\n",
                fx.groups.c_str(), fx.rows, fx.id.c_str(), fieldSets, battleSets,
                menu::opt::sectionSubmenu[section].c_str());
        return 2;
    }
    for (int a = 1; a < argc; a++) {
        fx = {};
        menu::opt::rowsNow.clear();
        const bool toggle = strcmp(argv[a], "toggle") == 0;
        fx.click = toggle ? -1 : atoi(argv[a]);
        if (toggle && !gameSpeedToggleKey(SDL_SCANCODE_SPACE, 0)) return 2;
        fieldSets = battleSets = 0;
        fieldLast = -1;
        menu::gameplaySection();
        printf("frame\tclick=%d\trows=%d\tid=%s\tpreview=%s\tlabels=%s\tkeys=%s\tnotes=%s\tbefore=%s\tfieldSets=%d\t"
               "fieldLast=%d\tbattleSets=%d\tfield=%d\tbattle=%d\tbattlePreview=%s\thint=%s\thelp=%s\n",
               fx.click, fx.rows, fx.id.c_str(), fx.preview.c_str(), fx.labels.c_str(), fx.keys.c_str(),
               fx.notes.c_str(), fx.before.c_str(), fieldSets, fieldLast, battleSets, fieldSpeedChosen(),
               battleSpeedChosen(), fx.battlePreview.c_str(), fx.hints.c_str(),
               menu::opt::findSpec("field_speed")->about.front());
    }
    stubsOut();
    return 0;
}
"""

INI_READER = r"""
#include <fstream>
#include <iterator>

static std::string iniBytes() {
    std::ifstream ini(getenv("XG_SETTINGS"), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(ini), std::istreambuf_iterator<char>());
}
"""

REGISTRY_FX = COMMON + INI_READER + r"""
static struct {
    const char* pick;
    const char* resetAction;
    const char* saveAction;
    bool apply, cancel, save, presetShown, resetShown, saveShown, iniUnchanged, disabled;
    bool capturePresetRows, awaitingPresetStatus;
    std::string lines, presetRows;
} fx;
static bool presetPopupOpen, resetPopupOpen, savePopupOpen;
static int dialogueSets;

int gameTextSource(int category) {
    const char* source = category == GT_DIALOGUE ? settingsGet("text_dialogue") : nullptr;
    return source != nullptr && strcmp(source, "other") == 0 ? GT_SOURCE_OTHER : GT_SOURCE_DISC;
}
void gameTextSetSource(int category, int, const char*) {
    if (category == GT_DIALOGUE) dialogueSets++;
}

// Keep the settings touched by this scenario observable without starting
// the engine or presentation subsystems.
int engineSetting() {
    const char* value = settingsGet("engine");
    if (!value) return -1;
    return strcmp(value, "enhanced") == 0 ? ENGINE_ENHANCED : ENGINE_ORIGINAL;
}
void engineSetSetting(int v) {
    settingsSet("engine", v == ENGINE_ENHANCED ? "enhanced" : "original");
}
const char* presentAspectText() {
    const char* value = settingsGet("aspect");
    return value ? value : "4:3tv";
}
int presentSetAspectText(const char* v) { settingsSet("aspect", v); return 1; }
int presentExpandedVertical() { return settingsInt("expanded_vertical", 0); }
void presentSetExpandedVertical(int v) { settingsSetInt("expanded_vertical", v); }
int speedupEnabled() { return settingsInt("speedup", 0); }
void speedupSetEnabled(int v) { settingsSetInt("speedup", v); }
// Film grain follows the matte setting unless set: a generated stub's 0 would be its Off, which no preset has.
int sceneLevelSetting(const char* key) {
    return settingsInt(key, strncmp(key, "film_grain_", 11) == 0 ? SCENE_GRAIN_MATTE : 0);
}
void sceneSetFilmGrainEnvironments(int v) { settingsSetInt("film_grain_environments", v); }
void sceneSetFilmGrainCharacters(int v) { settingsSetInt("film_grain_characters", v); }
// (A generated stub leaves the struct as it was: settings that differ from one read to the next.)
void rewindStats(RewindStats* out) { *out = {}; }

namespace ImGui {
void BeginDisabled(bool disabled) { fx.disabled = disabled; }
void EndDisabled() { fx.disabled = false; }
bool BeginCombo(const char*, const char*, ImGuiComboFlags) { return true; }
bool Selectable(const char* label, bool selected, ImGuiSelectableFlags, const ImVec2&) {
    if (fx.capturePresetRows) {
        if (!fx.presetRows.empty()) fx.presetRows += ";";
        fx.presetRows += label;
        fx.presetRows += selected ? "|1|" : "|0|";
        fx.awaitingPresetStatus = true;
    }
    return fx.pick != nullptr && strcmp(label, fx.pick) == 0;
}
void TextUnformatted(const char* text, const char* end) {
    if (fx.awaitingPresetStatus) {
        fx.presetRows.append(text, end ? end - text : strlen(text));
        fx.awaitingPresetStatus = false;
    }
}
void Text(const char* fmt, ...) {
    if (!fx.awaitingPresetStatus) return;
    char text[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    TextUnformatted(text);
}
bool Button(const char* label, const ImVec2&) {
    if (strcmp(label, "Apply") == 0) return fx.presetShown && !fx.disabled && fx.apply;
    if (strcmp(label, "Cancel") == 0 && fx.presetShown) return fx.cancel;
    if (strncmp(label, "Save my current setup", 21) == 0) return fx.save;
    if (fx.saveShown) return strcasecmp(label, fx.saveAction) == 0;
    if (strncmp(label, "Undo: ", 6) == 0) return fx.resetAction != nullptr && strcmp(fx.resetAction, "undo") == 0;
    if (fx.resetAction != nullptr) {
        if (strcmp(label, "Reset all to defaults") == 0) return !fx.disabled && strcmp(fx.resetAction, "open") == 0;
        if (fx.resetShown) {
            if (strcmp(label, "Cancel") == 0) return strcmp(fx.resetAction, "cancel") == 0;
            if (strcmp(label, "Reset all") == 0) return strcmp(fx.resetAction, "confirm") == 0;
        }
    }
    return false;
}
bool OpenPopup(const char* id, ImGuiPopupFlags) {
    if (strcmp(id, "##presetask") == 0) presetPopupOpen = true;
    else if (strcmp(id, "##resetallask") == 0) resetPopupOpen = true;
    else if (strcmp(id, "##savemineask") == 0) savePopupOpen = true;
    else return false;
    return true;
}
bool BeginPopupModal(const char* id, bool*, ImGuiWindowFlags) {
    if (strcmp(id, "##resetallask") == 0) return fx.resetShown = resetPopupOpen;
    if (strcmp(id, "##savemineask") == 0) return fx.saveShown = savePopupOpen;
    if (strcmp(id, "##presetask") == 0) return fx.presetShown = presetPopupOpen;
    return false;
}
void CloseCurrentPopup() {
    if (fx.presetShown) presetPopupOpen = false;
    if (fx.resetShown) resetPopupOpen = false;
    if (fx.saveShown) savePopupOpen = false;
}
bool IsKeyPressed(ImGuiKey key, bool) {
    if (key == ImGuiKey_Escape && fx.saveShown) return strcmp(fx.saveAction, "escape") == 0;
    return key == ImGuiKey_Escape && fx.resetShown && fx.resetAction != nullptr &&
           strcmp(fx.resetAction, "escape") == 0;
}
ImVec2 GetCursorScreenPos() { return ImVec2(0, 0); }
// A preset's confirmation with more than ten changes scrolls, sized by the display (a zero one here).
ImGuiIO& GetIO() { static ImGuiIO* io = (ImGuiIO*)calloc(1, sizeof(ImGuiIO)); return *io; }
}
// The page's end points at the cursor's row in the current window (ImGui::GetCurrentWindow, inline: a zeroed
// context and window here).
ImGuiContext* GImGui;
namespace menu {
void hint(const char*, ...) {}
void textLines(const char* text) { fx.lines += text; fx.lines += ";"; }
}
int main(int argc, char** argv) {
    GImGui = (ImGuiContext*)calloc(1, sizeof(ImGuiContext));
    GImGui->CurrentWindow = (ImGuiWindow*)calloc(1, sizeof(ImGuiWindow));
    const std::string originalIni = iniBytes();
    for (int a = 1; a < argc; a++) {
        const char* op = argv[a];
        const char* arg = strchr(op, '=') ? strchr(op, '=') + 1 : "";
        int result = 0;
        int latency = -1, latencyMax = -1;
        bool revisionUnchanged = false;
        fx = {};
        fieldSets = battleSets = dialogueSets = 0;
        fieldLast = -1;
        if (strncmp(op, "rowreset=", 9) == 0) {
            menu::opt::rowsNow.clear();
            menu::opt::rowsNow.push_back({0.0f, 0.0f, menu::opt::specsOf(arg)});
            result = menu::opt::finishPage(1.0f, true);
        } else if (strncmp(op, "preset=", 7) == 0) {
            fx.pick = arg;
            fx.apply = true;
            menu::opt::presetRows();
            result = menu::opt::asking;
        } else if (strncmp(op, "presetframe=", 12) == 0) {
            fx.cancel = strcmp(arg, "cancel") == 0;
            fx.apply = strcmp(arg, "apply") == 0;
            if (!fx.cancel && !fx.apply && strcmp(arg, "idle") != 0) fx.pick = arg;
            // Load the synthetic INI before taking the revision baseline.
            settingsInt("audio_latency", -1);
            unsigned revision = settingsRevision();
            menu::opt::presetRows();
            latency = settingsInt("audio_latency", -1);
            latencyMax = settingsInt("audio_latency_max", -1);
            revisionUnchanged = settingsRevision() == revision;
            fx.iniUnchanged = iniBytes() == originalIni;
        } else if (strcmp(op, "savemine") == 0 || strncmp(op, "saveframe=", 10) == 0) {
            // savemine: pressed, and the question about a saved setup that differs answered with Save.
            fx.save = !*arg || strcmp(arg, "press") == 0;
            fx.saveAction = *arg ? arg : "save";
            menu::opt::pg.groupOpen = true; // (the page's group: what was saved shows in it)
            menu::opt::presetRows();
            fx.iniUnchanged = iniBytes() == originalIni;
        } else if (strcmp(op, "presetrows") == 0 || strcmp(op, "originalframing") == 0) {
            if (strcmp(op, "originalframing") == 0) settingsSetInt("expanded_vertical", 0);
            fx.capturePresetRows = true;
            menu::opt::presetRows(false);
        } else if (strncmp(op, "bulkreset=", 10) == 0) {
            fx.resetAction = arg;
            menu::opt::rowsNow.clear();
            menu::opt::pg.group = "Reset";
            menu::opt::pg.groupOpen = true;
            menu::opt::resetAllRow();
            fx.iniUnchanged = iniBytes() == originalIni;
        }
        const menu::opt::Spec* s = menu::opt::findSpec("field_speed");
        std::string names = "-", def = "-", label = "-";
        if (s != nullptr) {
            names = s->show(0) + "," + s->show(1) + "," + s->show(2) + "," + s->show(4);
            def = s->showDefault();
            label = s->label;
        }
        printf("op\top=%s\tresult=%d\tfound=%d\tlabel=%s\tnames=%s\tdefault=%s\tchangedF=%d\tchangedB=%d\tfield=%d\t"
               "battle=%d\tfieldSets=%d\tfieldLast=%d\tbattleSets=%d\tdialogueSets=%d\tchangedDialogue=%d\t"
               "resetShown=%d\tresetOpen=%d\tpresetShown=%d\tpresetOpen=%d\tsaveShown=%d\tsaveOpen=%d\t"
               "undoCount=%d\tlatency=%d\tlatencyMax=%d\t"
               "revisionUnchanged=%d\tiniUnchanged=%d\tlines=%s\tpresetRows=%s\n",
               op, result, s != nullptr, label.c_str(), names.c_str(), def.c_str(), menu::opt::changed("field_speed"),
               menu::opt::changed("battle_speed"), fieldSpeedChosen(), battleSpeedChosen(), fieldSets, fieldLast,
               battleSets, dialogueSets, menu::opt::changed("text_dialogue"), fx.resetShown, resetPopupOpen,
               fx.presetShown, presetPopupOpen, fx.saveShown, savePopupOpen, menu::opt::undoCount(), latency, latencyMax,
               revisionUnchanged,
               fx.iniUnchanged, fx.lines.c_str(), fx.presetRows.c_str());
    }
    stubsOut();
    return 0;
}
"""

CAPTURE_FX = COMMON + INI_READER + r"""
#include "system/gamestack.h"
// The fixture already runs on the host stack. Let padPumpEvents poll SDL here.
extern "C" void gameStackOnHost(void (*fn)(void)) { fn(); }

static bool menuOpen;
extern "C" int uiIsOpen() { return menuOpen; }
// Route the prompt as uiEvent does in the menu. Let all other keys reach pad.c
// so the guard is exercised even for keys the settings screen passes through.
extern "C" int uiEvent(const SDL_Event* event) {
    return menuOpen && menu::capturing() && menu::captureEvent(event);
}

static void speedKeyGuards(int cross) {
    if (!SDL_Init(SDL_INIT_EVENTS)) abort();
    SDL_Event press = {};
    press.type = SDL_EVENT_KEY_DOWN;
    press.key.scancode = SDL_SCANCODE_SPACE;
    auto send = [&] {
        if (!SDL_PushEvent(&press)) abort();
        padPumpEvents();
    };
    send();
    const int enabled = fieldSpeedChosen();
    menuOpen = true;
    send();
    const int whileOpen = fieldSpeedChosen();
    menu::startCapture(false, cross, 1);
    send();
    const int captured = padKey(cross, 1) == SDL_SCANCODE_SPACE && !menu::capturing();
    const int whileCapturing = fieldSpeedChosen();
    menuOpen = false;
    send();
    const int whileBound = fieldSpeedChosen();
    padSetKey(cross, 1, SDL_SCANCODE_UNKNOWN);
    settingsSet("speed_key", "none");
    send();
    const int whileDisabled = fieldSpeedChosen();
    settingsSet("speed_key", "B");
    press.key.scancode = SDL_SCANCODE_B;
    send();
    printf("op\tenabled=%d\topen=%d\tcaptured=%d\tcapture=%d\tbound=%d\tdisabled=%d\trebound=%d\n",
           enabled, whileOpen, captured, whileCapturing, whileBound, whileDisabled, fieldSpeedChosen());
    SDL_Quit();
}

namespace menu::opt {
bool beginSubmenu(const char* id, const char* label, const char*, const char*) {
    return strcmp(id, "bindings") == 0 && strcmp(label, "Button bindings") == 0;
}
bool plain() { return true; }
}
namespace ImGui {
bool Button(const char* label, const ImVec2&) { return strcmp(label, "Default keys") == 0; }
bool BeginTable(const char*, int, ImGuiTableFlags, const ImVec2&, float) { return false; }
ImVec2 CalcTextSize(const char*, const char*, bool, float) { return ImVec2(); }
ImVec2 GetContentRegionAvail() { return ImVec2(400.0f, 0.0f); }
ImGuiStyle& GetStyle() { static ImGuiStyle style; return style; }
}

static void controlsDefaultKeys(int cross) {
    const SDL_Scancode first = padKey(cross, 0);
    const SDL_Scancode second = padKey(cross, 1);
    const int port = padProfilePort();
    const bool padUnbound = padGamepadInput(cross) == PAD_INPUT_NONE;
    menu::controlsSection();
    printf("op\tbeforeFirst=%s\tbeforeSecond=%s\tbeforePort=%d\tbeforePadUnbound=%d\t"
           "afterFirst=%s\tafterSecondEmpty=%d\tafterPort=%d\tafterPadUnbound=%d\n",
           SDL_GetScancodeName(first), SDL_GetScancodeName(second), port, padUnbound,
           SDL_GetScancodeName(padKey(cross, 0)), padKey(cross, 1) == SDL_SCANCODE_UNKNOWN,
           padProfilePort(), padGamepadInput(cross) == PAD_INPUT_NONE);
}

static void captureRightTrigger(int cross, int r2, SDL_JoystickID id, const char* guid,
                                bool distinctProfiles, const int original[2][PAD_BUTTONS], char** motions) {
    const std::string originalIni = iniBytes();
    menu::startCapture(true, cross, 0);
    printf("op\top=trigger-open\tguid=%s\tdistinctProfiles=%d\tstartedOn=%d\topened=%d\t"
           "crossWasSouth=%d\tr2WasTrigger=%d\n",
           guid, distinctProfiles, padProfilePort(), menu::capturing(),
           original[0][cross] == SDL_GAMEPAD_BUTTON_SOUTH, original[0][r2] == PAD_INPUT_RIGHT_TRIGGER);

    for (int i = 0; i < 3; i++) {
        const int value = SDL_atoi(motions[i]);
        SDL_Event event = {};
        event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
        event.gaxis.which = id;
        event.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
        event.gaxis.value = value;
        const bool consumed = menu::captureEvent(&event);
        const bool active = menu::capturing();

        bool bindingsMatch = true;
        for (int profile = 0; profile < 2; profile++) {
            padSelectProfile(profile);
            for (int b = 0; b < PAD_BUTTONS; b++) {
                int expected = original[profile][b];
                if (profile == 0 && value == 24000) {
                    if (b == cross) expected = PAD_INPUT_RIGHT_TRIGGER;
                    if (b == r2) expected = PAD_INPUT_NONE;
                }
                if (padGamepadInput(b) != expected) bindingsMatch = false;
            }
        }
        padSelectProfile(0);
        printf("op\top=trigger-motion\tvalue=%d\tconsumed=%d\tactive=%d\tbindingsMatch=%d\tiniUnchanged=%d\n",
               value, consumed, active, bindingsMatch, iniBytes() == originalIni);
    }
}

static bool bindingsAre(const int expected[2][PAD_BUTTONS]) {
    bool match = true;
    for (int profile = 0; profile < 2; profile++) {
        padSelectProfile(profile);
        for (int b = 0; b < PAD_BUTTONS; b++) {
            if (padGamepadInput(b) != expected[profile][b]) match = false;
        }
    }
    padSelectProfile(0);
    return match;
}

static void ageCapture() {
    // Both subtractions wrap modulo 2^64, so even before SDL has run for eight seconds
    // the elapsed time is just over the deadline when captureEvent reads the clock.
    menu::cap.since -= CAPTURE_TIMEOUT_NS + 1;
}

static void captureTimeout(int cross, SDL_JoystickID id, int expected[2][PAD_BUTTONS], const std::string& seededIni) {
    SDL_Event press = {};
    press.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    press.gbutton.which = id;
    press.gbutton.button = SDL_GAMEPAD_BUTTON_MISC1;
    auto late = [&](const char* op, const SDL_Event& event, const std::string& before) {
        ageCapture();
        padSelectProfile(1); // A late input must not even reselect the capturing profile.
        const bool consumed = menu::captureEvent(&event);
        const int selected = padProfilePort(); // bindingsAre switches profiles and returns to profile 0.
        printf("op\top=%s\tconsumed=%d\tactive=%d\tselected=%d\tbindingsMatch=%d\tiniUnchanged=%d\n",
               op, consumed, menu::capturing(), selected, bindingsAre(expected), iniBytes() == before);
    };
    late("late-button", press, seededIni);

    menu::startCapture(true, cross, 0);
    const bool consumed = menu::captureEvent(&press);
    expected[0][cross] = SDL_GAMEPAD_BUTTON_MISC1;
    printf("op\top=fresh-button\tconsumed=%d\tactive=%d\tbindingsMatch=%d\tiniHex=",
           consumed, menu::capturing(), bindingsAre(expected));
    for (unsigned char byte : iniBytes()) printf("%02x", byte);
    putchar('\n');

    SDL_Event motion = {};
    motion.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    motion.gaxis.which = id;
    motion.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    motion.gaxis.value = 24000;
    menu::startCapture(true, cross, 0);
    late("late-trigger", motion, iniBytes());
}

static void captureOtherDevice(int cross, const SDL_JoystickID ids[2], bool distinctProfiles,
                               const int original[2][PAD_BUTTONS]) {
    menu::startCapture(true, cross, 0);
    printf("op\top=other-open\tdistinctProfiles=%d\topened=%d\tcrossWasSouth=%d\n",
           distinctProfiles, menu::capturing(), original[0][cross] == SDL_GAMEPAD_BUTTON_SOUTH);
    const std::string originalIni = iniBytes();

    SDL_Event press = {};
    press.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    press.gbutton.which = ids[1];
    press.gbutton.button = SDL_GAMEPAD_BUTTON_MISC1;
    bool consumed = menu::captureEvent(&press);
    bool active = menu::capturing();
    printf("op\top=other-button\tconsumed=%d\tactive=%d\tbindingsMatch=%d\tiniUnchanged=%d\n",
           consumed, active, bindingsAre(original), iniBytes() == originalIni);

    SDL_Event motion = {};
    motion.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    motion.gaxis.which = ids[1];
    motion.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    motion.gaxis.value = 24000;
    consumed = menu::captureEvent(&motion);
    active = menu::capturing();
    printf("op\top=other-trigger\tconsumed=%d\tactive=%d\tbindingsMatch=%d\tiniUnchanged=%d\n",
           consumed, active, bindingsAre(original), iniBytes() == originalIni);

    press.gbutton.which = ids[0];
    consumed = menu::captureEvent(&press);
    active = menu::capturing();
    int expected[2][PAD_BUTTONS];
    for (int profile = 0; profile < 2; profile++) {
        for (int b = 0; b < PAD_BUTTONS; b++) expected[profile][b] = original[profile][b];
    }
    expected[0][cross] = SDL_GAMEPAD_BUTTON_MISC1;
    padSelectProfile(0);
    const bool crossIsMisc1 = padGamepadInput(cross) == SDL_GAMEPAD_BUTTON_MISC1;
    printf("op\top=owner-button\tconsumed=%d\tactive=%d\tcrossIsMisc1=%d\tbindingsMatch=%d\n",
           consumed, active, crossIsMisc1, bindingsAre(expected));
}

// Start profile 0's Cross capture with both mappings saved, then time it out or unplug one pad.
static void captureSavedProfiles(int cross, const SDL_JoystickID ids[2], const char guids[2][33], bool distinctProfiles,
                                 const int original[2][PAD_BUTTONS], int gone) {
    // Save profile 0 as it is (Cross stays South) and profile 1 with Cross moved to East, so the synthetic INI holds
    // two distinct saved mappings, one under each virtual pad's GUID, to protect.
    padSelectProfile(0);
    padSetGamepadInput(cross, original[0][cross]);
    const bool savedUnchanged = bindingsAre(original);
    padSelectProfile(1);
    padSetGamepadInput(cross, SDL_GAMEPAD_BUTTON_EAST);
    int seeded[2][PAD_BUTTONS];
    for (int profile = 0; profile < 2; profile++) {
        padSelectProfile(profile);
        for (int b = 0; b < PAD_BUTTONS; b++) seeded[profile][b] = padGamepadInput(b);
    }
    padSelectProfile(0);
    const bool seededDistinct = seeded[0][cross] == SDL_GAMEPAD_BUTTON_SOUTH
        && seeded[1][cross] == SDL_GAMEPAD_BUTTON_EAST;
    const std::string originalIni = iniBytes();
    // The seeded INI as saved on disk, for the Python checks to compare the final INI against.
    std::ofstream(std::string(getenv("XG_SETTINGS")) + ".seeded", std::ios::binary) << originalIni;
    menu::startCapture(true, cross, 0);
    printf("op\top=%s\tgone=%d\tguid=%s\tguid1=%s\tcrossName=%s\tcross1Name=%s\tmisc1Name=%s\t"
           "distinctProfiles=%d\tsavedUnchanged=%d\tseededDistinct=%d\topened=%d\tcaptureDevice0=%d\t"
           "crossWasSouth=%d\n",
           gone < 0 ? "timeout-open" : "removed-open", gone, guids[0], guids[1],
           padInputName(seeded[0][cross]), padInputName(seeded[1][cross]),
           padInputName(SDL_GAMEPAD_BUTTON_MISC1), distinctProfiles, savedUnchanged, seededDistinct,
           menu::capturing(), padProfileDevice(0) == ids[0], original[0][cross] == SDL_GAMEPAD_BUTTON_SOUTH);

    if (gone < 0) {
        captureTimeout(cross, ids[0], seeded, originalIni);
        return;
    }

    // Removal reaches pad.c and then captureEvent, as the frontend's event loop routes it.
    const bool detached = SDL_DetachVirtualJoystick(ids[gone]);
    SDL_Event removed = {};
    removed.type = SDL_EVENT_GAMEPAD_REMOVED;
    removed.gdevice.which = ids[gone];
    padDeviceEvent(&removed);
    const SDL_JoystickID device0 = padProfileDevice(0), device1 = padProfileDevice(1);
    const bool consumed = menu::captureEvent(&removed);
    const bool active = menu::capturing();
    // The pad still connected keeps its own profile; the INI (profile 0's saved bindings among it) is untouched.
    const int kept = 1 - gone;
    padSelectProfile(kept);
    bool keptUnchanged = true;
    for (int b = 0; b < PAD_BUTTONS; b++) {
        if (padGamepadInput(b) != seeded[kept][b]) keptUnchanged = false;
    }
    padSelectProfile(0);
    printf("op\top=removed\tdetached=%d\tdevice0Gone=%d\tdevice0Kept=%d\tdevice1Gone=%d\tdevice1Kept=%d\t"
           "consumed=%d\tactive=%d\tkeptUnchanged=%d\tiniUnchanged=%d\n",
           detached, device0 == 0, device0 == ids[0], device1 == 0, device1 == ids[1], consumed, active,
           keptUnchanged, iniBytes() == originalIni);
    if (gone == 0) return;

    SDL_Event press = {};
    press.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    press.gbutton.which = ids[0];
    press.gbutton.button = SDL_GAMEPAD_BUTTON_MISC1;
    const bool pressConsumed = menu::captureEvent(&press);
    const bool pressActive = menu::capturing();
    padSelectProfile(0);
    const bool crossIsMisc1 = padGamepadInput(cross) == SDL_GAMEPAD_BUTTON_MISC1;
    bool othersUnchanged = true;
    for (int b = 0; b < PAD_BUTTONS; b++) {
        if (b != cross && padGamepadInput(b) != seeded[0][b]) othersUnchanged = false;
    }
    // Profile 1's pad is gone, so its slot reads the shared defaults in memory; its saved mapping is checked in the INI.
    printf("op\top=owner-button\tconsumed=%d\tactive=%d\tcrossIsMisc1=%d\tothersUnchanged=%d\tdevice0Kept=%d\n",
           pressConsumed, pressActive, crossIsMisc1, othersUnchanged, padProfileDevice(0) == ids[0]);
}

enum class PadCase { SwitchProfile, OtherDevice, Timeout, RemoveOwner, RemoveOther, RightTrigger };

static int captureGamepadProfile(int cross, PadCase which, int r2 = -1, char** motions = nullptr) {
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "gamepad capture: SDL_Init: %s\n", SDL_GetError());
        return 2;
    }
    SDL_JoystickID ids[2] = {};
    char guids[2][33] = {};
    for (int profile = 0; profile < 2; profile++) {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.vendor_id = 0x1234;
        desc.product_id = 1 + profile;
        desc.name = "Capture fixture";
        ids[profile] = SDL_AttachVirtualJoystick(&desc);
        if (!ids[profile]) {
            fprintf(stderr, "gamepad capture: SDL_AttachVirtualJoystick: %s\n", SDL_GetError());
            SDL_Quit();
            return 2;
        }
        SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[profile]), guids[profile], sizeof(guids[profile]));
        SDL_Event added = {};
        added.type = SDL_EVENT_GAMEPAD_ADDED;
        added.gdevice.which = ids[profile];
        padDeviceEvent(&added);
    }

    const bool distinctProfiles = ids[0] != ids[1] && strcmp(guids[0], guids[1]) != 0
        && padProfileDevice(0) == ids[0] && padProfileDevice(1) == ids[1];
    int original[2][PAD_BUTTONS];
    for (int profile = 0; profile < 2; profile++) {
        padSelectProfile(profile);
        for (int b = 0; b < PAD_BUTTONS; b++) original[profile][b] = padGamepadInput(b);
    }
    padSelectProfile(0);
    if (which == PadCase::Timeout || which == PadCase::RemoveOwner || which == PadCase::RemoveOther) {
        const int gone = which == PadCase::Timeout ? -1 : which == PadCase::RemoveOwner ? 0 : 1;
        captureSavedProfiles(cross, ids, guids, distinctProfiles, original, gone);
        SDL_Quit();
        return 0;
    }
    if (which == PadCase::OtherDevice) {
        captureOtherDevice(cross, ids, distinctProfiles, original);
        SDL_Quit();
        return 0;
    }
    if (which == PadCase::RightTrigger) {
        captureRightTrigger(cross, r2, ids[0], guids[0], distinctProfiles, original, motions);
        SDL_Quit();
        return 0;
    }
    const int startedOn = padProfilePort();
    menu::startCapture(true, cross, 0);
    const bool opened = menu::capturing();
    padSelectProfile(1);
    const int selectedForDelivery = padProfilePort();
    SDL_Event press = {};
    press.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    press.gbutton.which = ids[0];
    press.gbutton.button = SDL_GAMEPAD_BUTTON_MISC1;
    const bool consumed = menu::captureEvent(&press);
    const bool active = menu::capturing();

    padSelectProfile(0);
    const int bound = padGamepadInput(cross);
    bool othersUnchanged = true;
    for (int b = 0; b < PAD_BUTTONS; b++) {
        if (b != cross && padGamepadInput(b) != original[0][b]) othersUnchanged = false;
    }
    padSelectProfile(1);
    bool secondUnchanged = true;
    for (int b = 0; b < PAD_BUTTONS; b++) {
        if (padGamepadInput(b) != original[1][b]) secondUnchanged = false;
    }
    printf("op\top=gamepad-profile-switch\tdistinctProfiles=%d\tstartedOn=%d\topened=%d\tselectedForDelivery=%d\t"
           "consumed=%d\tactive=%d\tcrossWasSouth=%d\tcrossIsMisc1=%d\tothersUnchanged=%d\tsecondUnchanged=%d\n",
           distinctProfiles, startedOn, opened, selectedForDelivery, consumed, active,
           original[0][cross] == SDL_GAMEPAD_BUTTON_SOUTH, bound == SDL_GAMEPAD_BUTTON_MISC1,
           othersUnchanged, secondUnchanged);
    SDL_Quit();
    return 0;
}

int main(int argc, char** argv) {
    int cross = -1, circle = -1;
    SDL_Scancode original[PAD_BUTTONS][PAD_KEYS];
    for (int b = 0; b < PAD_BUTTONS; b++) {
        if (strcmp(padButtonName(b), "cross") == 0) cross = b;
        if (strcmp(padButtonName(b), "circle") == 0) circle = b;
        for (int k = 0; k < PAD_KEYS; k++) original[b][k] = padKey(b, k);
    }
    if (cross < 0 || circle < 0) return 2;
    if (argc == 2 && strcmp(argv[1], "speed-key-guards") == 0) {
        speedKeyGuards(cross);
        stubsOut();
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "default-keys") == 0) {
        controlsDefaultKeys(cross);
        stubsOut();
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "gamepad-profile-switch") == 0) {
        const int result = captureGamepadProfile(cross, PadCase::SwitchProfile);
        stubsOut();
        return result;
    }
    if (argc == 5 && strcmp(argv[1], "gamepad-other-device") == 0 && strcmp(argv[2], "other-button") == 0
        && strcmp(argv[3], "other-trigger") == 0 && strcmp(argv[4], "owner-button") == 0) {
        const int result = captureGamepadProfile(cross, PadCase::OtherDevice);
        stubsOut();
        return result;
    }
    if (argc == 5 && strcmp(argv[1], "gamepad-timeout") == 0 && strcmp(argv[2], "late-button") == 0
        && strcmp(argv[3], "fresh-button") == 0 && strcmp(argv[4], "late-trigger") == 0) {
        const int result = captureGamepadProfile(cross, PadCase::Timeout);
        stubsOut();
        return result;
    }
    if (argc == 3 && strcmp(argv[1], "gamepad-owner-removed") == 0 && strcmp(argv[2], "removed") == 0) {
        const int result = captureGamepadProfile(cross, PadCase::RemoveOwner);
        stubsOut();
        return result;
    }
    if (argc == 4 && strcmp(argv[1], "gamepad-other-removed") == 0 && strcmp(argv[2], "removed") == 0
        && strcmp(argv[3], "owner-button") == 0) {
        const int result = captureGamepadProfile(cross, PadCase::RemoveOther);
        stubsOut();
        return result;
    }
    if (argc == 5 && strcmp(argv[1], "gamepad-right-trigger") == 0) {
        for (int b = 0; b < PAD_BUTTONS; b++) {
            if (strcmp(padButtonName(b), "r2") == 0) {
                const int result = captureGamepadProfile(cross, PadCase::RightTrigger, b, argv + 2);
                stubsOut();
                return result;
            }
        }
        return 2;
    }

    const std::string originalIni = iniBytes();
    int originalPad[PAD_BUTTONS];
    for (int b = 0; b < PAD_BUTTONS; b++) originalPad[b] = padGamepadInput(b);
    int slot = 1;
    for (int a = 1; a < argc; a++) {
        const char* op = argv[a];
        bool consumed = false;
        const bool expired = strcmp(op, "open-expired") == 0;
        const bool first = expired || strcmp(op, "open-first") == 0;
        const bool openCircle = strcmp(op, "open-circle") == 0;
        if (openCircle || first || strcmp(op, "open") == 0) {
            slot = openCircle || first ? 0 : 1;
            menu::startCapture(false, openCircle ? circle : cross, slot);
            if (expired) ageCapture();
        } else if (strcmp(op, "inspect") != 0) {
            SDL_Event event = {};
            event.type = SDL_EVENT_KEY_DOWN;
            if (strcmp(op, "F1") == 0) event.key.scancode = SDL_SCANCODE_F1;
            else if (strcmp(op, "Escape") == 0) event.key.scancode = SDL_SCANCODE_ESCAPE;
            else if (strcmp(op, "Unknown") == 0) event.key.scancode = SDL_SCANCODE_UNKNOWN;
            else if (strcmp(op, "Delete") == 0) event.key.scancode = SDL_SCANCODE_DELETE;
            else if (strcmp(op, "B") == 0) event.key.scancode = SDL_SCANCODE_B;
            else if (strcmp(op, "X") == 0) event.key.scancode = SDL_SCANCODE_X;
            else if (strcmp(op, "window") == 0) event.type = SDL_EVENT_WINDOW_MINIMIZED;
            else return 2;
            consumed = menu::capturing() && menu::captureEvent(&event);
        }
        const std::string ini = iniBytes();
        printf("op\top=%s\tconsumed=%d\tactive=%d", op, consumed, menu::capturing());
        if (menu::capturing() && !menu::cap.gamepad)
            printf("\ttarget=key_%s_%d", padButtonName(menu::cap.button), menu::cap.slot);
        bool othersUnchanged = true;
        for (int b = 0; b < PAD_BUTTONS; b++) {
            const int input = padGamepadInput(b);
            printf("\tpad_%s=%d", padButtonName(b), input);
            if (input != originalPad[b]) othersUnchanged = false;
            for (int k = 0; k < PAD_KEYS; k++) {
                const SDL_Scancode code = padKey(b, k);
                printf("\tkey_%s_%d=%s", padButtonName(b), k,
                       code == SDL_SCANCODE_UNKNOWN ? "none" : SDL_GetScancodeName(code));
                if (b == cross && k == slot) continue;
                if (code != original[b][k]) othersUnchanged = false;
            }
        }
        printf("\tcrossFirst=%s\tcrossSecond=%s\tcircleFirst=%s\t"
               "crossEmpty=%d\tothersUnchanged=%d\tiniUnchanged=%d\tiniHex=",
               SDL_GetScancodeName(padKey(cross, 0)),
               SDL_GetScancodeName(padKey(cross, 1)), SDL_GetScancodeName(padKey(circle, 0)),
               padKey(cross, 0) == SDL_SCANCODE_UNKNOWN && padKey(cross, 1) == SDL_SCANCODE_UNKNOWN,
               othersUnchanged, ini == originalIni);
        for (unsigned char byte : ini) printf("%02x", byte);
        putchar('\n');
    }
    stubsOut();
    return 0;
}
"""

# Each fixture's program and the production files it #includes, in order (tools/test_options_table.py adds its own).
TEMPLATES = {"row": ROW_FX, "registry": REGISTRY_FX, "capture": CAPTURE_FX}
SOURCES = {"row": [OPTIONS, SECTIONS], "registry": [OPTIONS], "capture": [SECTIONS]}

# name, fixture, file, the text as it is, the text instead, a check that must fail
MUTANTS = [
    ("battle-setter", "row", OPTIONS, "[](int, int v) { fieldSpeedSetChosen(v); }, 0, battleSpeedNames",
     "[](int, int v) { battleSpeedSetChosen(v); }, 0, battleSpeedNames",
     "row: choosing 2x calls fieldSpeedSetChosen(2) once"),
    ("swapped-2x-4x", "row", OPTIONS, "static const int battleSpeedValues[] = {0, 1, 2, 4};",
     "static const int battleSpeedValues[] = {0, 1, 4, 2};", "row: choosing 2x saves field_speed=2"),
    ("no-registration", "registry", OPTIONS, 'add("field_speed", N_("Field speed")',
     'add("field_speed_unused", N_("Field speed")', "registry: the Field speed row's reset restores Off"),
]


class Broken(Exception):
    """A fixture did not build or run to its end: never a behavioural result."""


def run(cmd, timeout, **kw) -> subprocess.CompletedProcess:
    try:
        return subprocess.run([str(c) for c in cmd], capture_output=True, text=True, timeout=timeout, **kw)
    except subprocess.TimeoutExpired as e:  # (run() has killed and reaped the child)
        raise Broken(f"timed out after {timeout} s: {' '.join(str(c) for c in cmd)[:200]}") from e


# ---- the build's own compile statements ------------------------------------------------------

def variables(block: str) -> dict[str, str]:
    return {k: v for k, v in re.findall(r"^  (\w+) = (.*)$", block, re.M)}


def statement(build_dir: Path, target: str, src: Path) -> tuple[list[str], str]:
    """The compiler and arguments build.ninja has for `src` in `target`, and a line describing them."""
    text = (build_dir / "build.ninja").read_text()
    m = re.search(rf"^build CMakeFiles/{re.escape(target)}\.dir/\S+\.o: (\S+) {re.escape(str(src))}(?: .*)?\n((?:  .*\n)+)",
                  text, re.M)
    if m is None:
        raise Broken(f"no statement for {src} in target {target} of {build_dir}/build.ninja")
    v = variables(m.group(2))
    rules = (build_dir / "CMakeFiles/rules.ninja").read_text()
    r = re.search(rf"^rule {re.escape(m.group(1))}\n(?:  .*\n)*?  command = .*?(\S+) \$DEFINES \$INCLUDES \$FLAGS", rules, re.M)
    if r is None:
        raise Broken(f"no compiler in rule {m.group(1)}")
    compiler = re.sub(r"\$\{\w+\}", "", r.group(1))
    args = shlex.split(" ".join(v.get(k, "") for k in ("DEFINES", "INCLUDES", "FLAGS")).replace("$$", "$"))
    return [compiler, *args], f"{src.name} [{target}]: {compiler} {v.get('DEFINES', '')} {v.get('FLAGS', '')}"


class Fixtures:
    def __init__(self, build_dir: Path, work: Path):
        self.build_dir, self.work = build_dir, work
        self.cmd = {}
        for kind, src in (("row", SECTIONS), ("registry", OPTIONS)):
            self.cmd[kind], line = statement(build_dir, "ui", src)
            print(f"      flags  {line}")
        self.objects = []
        for name in C_FILES:
            cmd, line = statement(build_dir, "platform", ROOT / "port/src/system" / name)
            print(f"      flags  {line}")
            obj = work / (name + ".o")
            self.compile(cmd, ROOT / "port/src/system" / name, obj)
            self.objects.append(obj)
        link = re.search(r"^build fieldspeedtest: .*\n((?:  .*\n)+)", (build_dir / "build.ninja").read_text(), re.M)
        if link is None:
            raise Broken("no fieldspeedtest link statement (its libraries)")
        self.libs = shlex.split(variables(link.group(1)).get("LINK_LIBRARIES", ""))
        print(f"      added to every compile: {' '.join(EXTRA_FLAGS)}")
        print(f"      link (the fixture's own): {' '.join(LINK_FLAGS)} ... {' '.join(self.libs)}")

    def compile(self, cmd: list[str], src: Path, obj: Path) -> None:
        p = run([*cmd, *EXTRA_FLAGS, "-c", src, "-o", obj], 900, cwd=self.build_dir)
        if p.returncode != 0:
            raise Broken(f"compile of {src.name} failed:\n{p.stderr[-3000:]}")

    def build(self, kind: str, name: str, changed: dict[Path, Path] | None = None,
              *, extra_objects: tuple[Path, ...] = ()) -> tuple[Path, int]:
        """The fixture over its production files (SOURCES), `changed` mapping one to a changed copy: its program and
        its generated stubs."""
        top = self.work / name
        top.mkdir(parents=True)
        fixture = top / "fixture.cpp"
        includes = "\n".join(f'#include "{(changed or {}).get(src, src)}"' for src in SOURCES[kind])
        fixture.write_text(TEMPLATES[kind].replace("@INCLUDES@", includes))
        cmd = self.cmd.get(kind, self.cmd["row"])  # (every fixture is compiled as the ui target's files are)
        self.compile(cmd, fixture, top / "fixture.o")
        exe, stubs = top / "fixture", []
        for _ in range(8):
            objs = [top / "fixture.o", *self.objects, *extra_objects]
            if stubs:
                asm = top / "stubs.s"
                asm.write_text("".join(
                    f"\t.text\n\t.globl\t{s}\n\t.type\t{s}, @function\n{s}:\n\tleaq\t.Lname{i}(%rip), %rdi\n"
                    f"\tjmp\tfixtureStub\n\t.section\t.rodata\n.Lname{i}:\n\t.asciz\t\"{s}\"\n"
                    for i, s in enumerate(stubs)) + '\t.section\t.note.GNU-stack,"",@progbits\n')
                p = run([cmd[0], "-c", asm, "-o", top / "stubs.o"], 300)
                if p.returncode != 0:
                    raise Broken(f"stubs did not assemble:\n{p.stderr[-2000:]}")
                objs.append(top / "stubs.o")
            p = run([cmd[0], *LINK_FLAGS, *objs, "-o", exe, *self.libs], 600, cwd=self.build_dir)
            if p.returncode == 0:
                return exe, len(stubs)
            new = sorted(set(re.findall(r"undefined (?:reference to|symbol:) [`']?([\w.$]+)", p.stderr)) - set(stubs))
            if not new:
                raise Broken(f"link of {name} failed:\n{p.stderr[-3000:]}")
            stubs += new
        raise Broken(f"link of {name}: still undefined symbols after 8 passes")


# ---- running a fixture -------------------------------------------------------------------------

reached: dict[str, set[str]] = {kind: set() for kind in TEMPLATES}


def play(exe: Path, ini: Path, args: list[str], kind: str | None = None, **env: str) -> list[dict[str, str]]:
    clean = {k: v for k, v in os.environ.items() if not k.startswith("XG_")}
    clean.update(XG_SETTINGS=str(ini), **env)
    p = run([exe, *args], 60, env=clean)
    lines = p.stdout.splitlines()
    records = [dict(f.partition("=")[::2] for f in line.split("\t")[1:]) for line in lines if line[:2] in ("fr", "op")]
    if p.returncode != 0 or len(records) != len(args):
        raise Broken(f"{exe.parent.name} {args}: exit {p.returncode}, {len(records)} records\n{p.stdout[-800:]}{p.stderr[-800:]}")
    if kind is not None:
        reached[kind].update(line.split("\t")[1] for line in lines if line.startswith("stub\t"))
    return records


def keys(ini: Path) -> dict[str, str]:
    out = {}
    if ini.is_file():
        for line in ini.read_text().splitlines():
            if "=" in line and not line.lstrip().startswith(("#", ";")):
                k, v = line.split("=", 1)
                out[k.strip()] = v.strip()
    return out


def num(record: dict[str, str], *names: str) -> tuple[int, ...]:
    return tuple(int(record[n]) for n in names)


def row_checks(exe: Path, work: Path, check, kind: str | None) -> str:
    ini = work / "row.ini"
    ini.unlink(missing_ok=True)
    f = play(exe, ini, ["-1"], kind)[0]
    check(f["rows"] == "1" and f["keys"] == "field_speed field_speed_key speed_key" and f["before"] == "Battle speed",
          "row: Field speed follows Battle speed and lists both key bindings", str(f))
    check(f["id"] == "##field_speed" and f["labels"] == "Off,1x,2x,4x", "row: the dropdown ##field_speed lists Off, 1x, 2x, 4x",
          f"{f['id']} {f['labels']}")
    check(f["preview"] == "Off" and num(f, "fieldSets", "battleSets", "field") == (0, 0, 0) and "field_speed" not in keys(ini),
          "row: with no settings it shows Off, calls no setter and writes no field_speed")
    check(f["notes"] == "field_speed,", "row: overrideNote(field_speed) under it", f["notes"])
    short = f["hint"].lower()
    text = f["help"].lower()
    check(len(short) < len(text) and all(w in short for w in ("tab", "select + r2", "scenes", "dialogue")),
          "row: the short hint keeps the shortcuts and scope", f["hint"])
    missing = [w for w in ("field", "world map", "scenes", "dialogue", "menus", "movies", "battles", "off and 1x",
                           "original speed") if w not in text]
    check(not missing, "row: the help names the field, the world map, scenes, dialogue, menus, movies, battles and Off/1x",
          f"missing {missing} from expanded help: {text}")
    # The control on the field and the world map (tools/test_field_speed.py tests it): the help names it and
    # what Select does there meanwhile; unlike Battle speed's, it promises nothing of the sound.
    control = [w for w in ("tab", "select + r2", "area map", "minimap") if w not in text]
    check(not control, "row: the help names the control (Tab, Select + R2) and Select's own job there",
          f"missing {control} from expanded help: {text}")
    promised = [w for w in ("pitch", "tempo", "sound", "music") if re.search(rf"\b{w}\b", text)]
    check(not promised, "row: the help promises nothing of the sound", f"has {promised}")

    body = "# a comment\nbattle_speed=4\nfield_speed=0\nother_key=kept\n"
    ini.write_text(body)
    a, b = play(exe, ini, ["-1", "0"], kind)
    check(num(a, "fieldSets", "battleSets") == (0, 0) and num(b, "fieldSets", "battleSets") == (0, 0)
          and ini.read_text() == body,
          "row: an untouched frame and a click on the entry shown call no setter; the file is byte-identical")
    for click, (label, value) in list(enumerate(LABELS))[1:] + [(0, LABELS[0])]:
        f, after = play(exe, ini, [str(click), "-1"], kind)
        check(num(f, "fieldSets", "fieldLast", "battleSets") == (1, value, 0),
              f"row: choosing {label} calls fieldSpeedSetChosen({value}) once and no battle setter",
              f"field setter {f['fieldSets']} time(s), last {f['fieldLast']}; battle setter {f['battleSets']}")
        k = keys(ini)
        check(k.get("field_speed") == str(value) and k.get("battle_speed") == "4" and k.get("other_key") == "kept"
              and num(f, "field", "battle") == (value, 4),
              f"row: choosing {label} saves field_speed={value}; battle_speed=4 and other_key kept", str(k))
        check(after["preview"] == label and num(after, "fieldSets", "battleSets") == (0, 0),
              f"row: the next frame shows {label} and calls no setter", after["preview"])
        saved = ini.read_text()
        again = play(exe, ini, ["-1"], kind)[0]
        check(again["preview"] == label and ini.read_text() == saved and num(again, "fieldSets", "battleSets") == (0, 0),
              f"row: a new process shows {label} from the file and writes nothing", again["preview"])
    saved = ini.read_text()
    f = play(exe, ini, ["-1"], kind, XG_FIELD_SPEED="4")[0]
    check(f["preview"] == "4x" and num(f, "fieldSets", "battleSets") == (0, 0) and ini.read_text() == saved,
          "row: XG_FIELD_SPEED=4 shows 4x for the run, calls no setter and leaves field_speed=0 in the file", f["preview"])
    return f["keys"]


def toggle_checks(exe: Path, work: Path, check) -> None:
    ini = work / "toggle.ini"
    enabled, = play(exe, ini, ["toggle"], "row")
    check((enabled["battlePreview"], enabled["preview"]) == ("2x", "2x"),
          "toggle: default Space immediately shows 2x in both F1 rows", str(enabled))
    ini.write_text("battle_speed=4\nfield_speed=2\nspeedup=1\n")
    disabled, = play(exe, ini, ["toggle"], "row")
    check((disabled["battlePreview"], disabled["preview"]) == ("Off", "Off")
          and keys(ini).get("speedup") == "1",
          "toggle: both F1 rows show Off and the separate Speedup setting stays on", str(disabled))
    reloaded, restored = play(exe, ini, ["-1", "toggle"], "row")
    check((reloaded["battlePreview"], reloaded["preview"]) == ("Off", "Off")
          and (restored["battlePreview"], restored["preview"]) == ("4x", "2x"),
          "toggle: a fresh process starts Off and restores the independent factors", str(restored))
    pinned, = play(exe, ini, ["toggle"], "row", XG_BATTLE_SPEED="2", XG_FIELD_SPEED="4")
    check((pinned["battlePreview"], pinned["preview"]) == ("2x", "4x")
          and (keys(ini).get("battle_speed"), keys(ini).get("field_speed")) == ("4", "2"),
          "toggle: session overrides stay in effect and the saved factors stay intact", str(pinned))


def registry_checks(exe: Path, work: Path, check, kind: str | None, row_keys: str) -> None:
    ini = work / "registry.ini"
    ini.unlink(missing_ok=True)
    s = play(exe, ini, ["state"], kind)[0]
    check(s["found"] == "1" and s["label"] == "Field speed" and s["names"] == "Off,1x,2x,4x" and s["default"] == "Off",
          "registry: field_speed is known: label Field speed, 0/1/2/4 shown as Off, 1x, 2x, 4x, default Off", str(s))
    check(num(s, "changedF", "field") == (0, 0) and "field_speed" not in keys(ini),
          "registry: unset, it is Off, not marked changed, and nothing is written")
    s = play(exe, ini, [f"preset={p}" for p in PRESETS], kind)
    check(all(num(r, "field", "battle", "fieldSets", "battleSets") == (0, 0, 0, 0) for r in s)
          and keys(ini).get("field_speed", "0") == "0" and keys(ini).get("battle_speed", "0") == "0",
          "registry: from the defaults, the four presets applied leave field speed and battle speed Off")

    body = "battle_speed=2\nfield_speed=4\nother_key=kept\n"
    ini.write_text(body)
    s, r = play(exe, ini, ["state", f"rowreset={row_keys}"], kind)
    check(num(s, "changedF", "field") == (1, 4), "registry: field_speed=4 is marked changed")
    k = keys(ini)
    check(num(r, "result", "field", "changedF", "fieldSets", "fieldLast") == (1, 0, 0, 1, 0) and k.get("field_speed") == "0",
          "registry: the Field speed row's reset restores Off through fieldSpeedSetChosen(0) and saves field_speed=0",
          f"reset done {r['result']}, field {r['field']}, setter {r['fieldSets']} time(s), file {k.get('field_speed')}")
    check(num(r, "battle", "battleSets") == (2, 0) and k.get("battle_speed") == "2" and k.get("other_key") == "kept",
          "registry: that reset leaves battle_speed=2 and other_key", str(k))
    ini.write_text(body)
    r = play(exe, ini, ["rowreset=battle_speed battle_speed_key"], kind)[0]
    check(num(r, "result", "battle", "field", "fieldSets") == (1, 0, 4, 0) and keys(ini).get("field_speed") == "4",
          "registry: the Battle speed row's reset leaves field_speed=4")
    # Faithful is the game as it shipped (options.cpp faithfulValues): both speeds Off, listed and set.
    ini.write_text(body)
    r = play(exe, ini, ["preset=Faithful"], kind)[0]
    k = keys(ini)
    check(int(r["result"]) >= 0 and num(r, "field", "battle", "fieldSets", "fieldLast", "battleSets") == (0, 0, 1, 0, 1)
          and "Field speed: 4x -> Off" in r["lines"] and "Battle speed: 2x -> Off" in r["lines"]
          and k.get("field_speed") == "0" and k.get("battle_speed") == "0" and k.get("other_key") == "kept",
          "registry: preset Faithful lists Field speed: 4x -> Off and Battle speed: 2x -> Off, sets each once "
          "through its setter and saves both 0", f"{r['lines'][:300]}; {k}")
    # The others name neither speed.
    ini.write_text(body)
    others = [p for p in PRESETS if p != "Faithful"]
    for name, r in zip(others, play(exe, ini, [f"preset={p}" for p in others], kind)):
        check(int(r["result"]) >= 0 and num(r, "field", "battle", "fieldSets", "battleSets") == (4, 2, 0, 0)
              and "Field speed" not in r["lines"] and "Battle speed" not in r["lines"],
              f"registry: preset {name} applied: field 4x and battle 2x kept, neither listed, no speed setter", r["lines"])
    k = keys(ini)
    check(k.get("field_speed") == "4" and k.get("battle_speed") == "2" and k.get("other_key") == "kept",
          f"registry: after {', '.join(others)} the file still has field_speed=4, battle_speed=2, other_key", str(k))

    ini.write_text("battle_speed=2\nfield_speed=2\nother_key=kept\n")
    play(exe, ini, ["savemine"], kind)
    mine = keys(ini).get("preset_mine", "").split(";")
    check("field_speed=2" in mine and "battle_speed=2" in mine, "registry: My setup saves field_speed=2 (and battle_speed=2)",
          f"preset_mine has {[m for m in mine if 'speed' in m]}")
    ini.write_text(ini.read_text().replace("\nfield_speed=2\n", "\nfield_speed=4\n"))
    r = play(exe, ini, ["preset=My setup"], kind)[0]
    check("Field speed: 4x -> 2x" in r["lines"] and num(r, "field", "fieldSets", "fieldLast", "battleSets") == (2, 1, 2, 0)
          and keys(ini).get("field_speed") == "2" and keys(ini).get("battle_speed") == "2",
          "registry: applying My setup lists Field speed: 4x -> 2x, sets it through fieldSpeedSetChosen(2) and saves it",
          f"field {r['field']}, setter {r['fieldSets']} time(s); {r['lines'][:300]}")
    s = play(exe, ini, ["state"], kind)[0]
    check(num(s, "field", "battle", "changedF") == (2, 2, 1), "registry: a new process reads field 2x, battle 2x, marked changed")

    ini.write_text(ini.read_text().replace("\nfield_speed=2\n", "\nfield_speed=4\n"))
    play(exe, ini, ["savemine"], kind)
    mine = keys(ini).get("preset_mine", "").split(";")
    field_pairs = [pair for pair in mine if pair.startswith("field_speed=")]
    check(field_pairs == ["field_speed=4"] and "battle_speed=2" in mine,
          "registry: resaving My setup stores exactly one field_speed=4 pair and keeps battle_speed=2",
          f"preset_mine has {[pair for pair in mine if 'speed' in pair]}")

    # Saved again: at once while nothing differs from the saved setup, else asked first.
    same, idle = play(exe, ini, ["saveframe=press", "saveframe=idle"], kind)
    check(num(same, "saveShown", "saveOpen", "iniUnchanged") == (0, 0, 1) and num(idle, "saveShown") == (0,)
          and "My setup saved: " in idle["lines"],
          "registry: saving My setup again with nothing changed asks nothing", f"{same}; {idle}")
    saved = ini.read_text()
    ini.write_text(saved.replace("\nfield_speed=4\n", "\nfield_speed=1\n"))
    frames = play(exe, ini, ["saveframe=" + frame for frame in
                             ("press", "idle", "cancel", "idle", "press", "escape", "press", "save", "idle")], kind)
    question = "Save over My setup? 1 setting changed since it was saved."
    check([num(f, "saveShown", "saveOpen") for f in frames]
          == [(1, 1), (1, 1), (1, 0), (0, 0), (1, 1), (1, 0), (1, 1), (1, 0), (0, 0)]
          and all((question in f["lines"].split(";")) == (f["saveShown"] == "1") for f in frames)
          and all(f["iniUnchanged"] == "1" for f in frames[:7]),
          "registry: saving over a My setup that differs asks first; Cancel and Escape write nothing", repr(frames))
    mine = keys(ini).get("preset_mine", "").split(";")
    check(frames[7]["iniUnchanged"] == "0" and "field_speed=1" in mine and "field_speed=4" not in mine,
          "registry: Save then replaces the saved setup", f"{frames[7]}; {[pair for pair in mine if 'speed' in pair]}")
    ini.write_text(saved)

    ini.write_text(ini.read_text().replace("\nfield_speed=4\n", "\nfield_speed=1\n"))
    r = play(exe, ini, ["preset=My setup"], kind)[0]
    k = keys(ini)
    check("Field speed: 1x -> 4x" in r["lines"]
          and num(r, "field", "fieldSets", "fieldLast", "battle", "battleSets") == (4, 1, 4, 2, 0)
          and k.get("field_speed") == "4" and k.get("battle_speed") == "2",
          "registry: applying resaved My setup lists Field speed: 1x -> 4x, sets field once to 4x and leaves battle at 2x",
          f"{r}; file field_speed={k.get('field_speed')}, battle_speed={k.get('battle_speed')}")

    omitted_ini = work / "preset-mine-omitted.ini"
    # Unlike the saved snapshots above, this one omits battle_speed entirely.
    omitted_ini.write_text("field_speed=4\nbattle_speed=2\npreset_mine=field_speed=2\n")
    r = play(exe, omitted_ini, ["preset=My setup"], kind)[0]
    change_lines = [line for line in r["lines"].split(";") if " -> " in line]
    check(r["presetShown"] == "1" and change_lines == ["Field speed: 4x -> 2x"],
          "registry: My setup confirmation lists only Field speed: 4x -> 2x when battle_speed is omitted",
          r["lines"])
    k = keys(omitted_ini)
    check(num(r, "field", "fieldSets", "fieldLast", "battle", "battleSets") == (2, 1, 2, 2, 0)
          and k.get("field_speed") == "2" and k.get("battle_speed") == "2",
          "registry: applying My setup sets field once to 2x and leaves the omitted battle speed at 2x",
          f"{r}; file field_speed={k.get('field_speed')}, battle_speed={k.get('battle_speed')}")

    # A text value holding ';' is saved (escaped) and restored, not left out (fixture paths, never created).
    semi_ini = work / "preset-mine-semicolon.ini"
    semi_ini.write_text("present_shader_dir=/tmp/xg;shaders\n")
    play(exe, semi_ini, ["savemine"], kind)
    check("present_shader_dir=/tmp/xg\\;shaders" in keys(semi_ini).get("preset_mine", ""),
          "registry: My setup saves present_shader_dir=/tmp/xg;shaders with its ';' escaped",
          keys(semi_ini).get("preset_mine", ""))
    semi_ini.write_text(semi_ini.read_text().replace("present_shader_dir=/tmp/xg;shaders\n", "present_shader_dir=/tmp/other\n"))
    r = play(exe, semi_ini, ["preset=My setup"], kind)[0]
    check("Shader folder: /tmp/other -> /tmp/xg;shaders" in r["lines"]
          and keys(semi_ini).get("present_shader_dir") == "/tmp/xg;shaders",
          "registry: applying My setup lists Shader folder: /tmp/other -> /tmp/xg;shaders and restores it",
          f"{r['lines'][:300]}; file present_shader_dir={keys(semi_ini).get('present_shader_dir')}")
    # The escape character itself round-trips, next to a ';' and at the value's end.
    slash = "/tmp/a\\b;c\\"
    semi_ini.write_text(f"present_shader_dir={slash}\n")
    play(exe, semi_ini, ["savemine"], kind)
    semi_ini.write_text(semi_ini.read_text().replace(f"present_shader_dir={slash}\n", "present_shader_dir=/tmp/other\n"))
    r = play(exe, semi_ini, ["preset=My setup"], kind)[0]
    check(f"Shader folder: /tmp/other -> {slash}" in r["lines"] and keys(semi_ini).get("present_shader_dir") == slash,
          "registry: My setup restores a folder holding '\\' and ';' and ending in '\\' exactly",
          f"{r['lines'][:300]}; file present_shader_dir={keys(semi_ini).get('present_shader_dir')}")
    # A snapshot saved before the escape is read as written: its backslashes kept, a trailing one too.
    legacy = "/tmp/legacy\\x\\"
    semi_ini.write_text(f"present_shader_dir=/tmp/other\nfield_speed=4\npreset_mine=present_shader_dir={legacy};field_speed=2\n")
    r = play(exe, semi_ini, ["preset=My setup"], kind)[0]
    k = keys(semi_ini)
    check(f"Shader folder: /tmp/other -> {legacy}" in r["lines"] and "Field speed: 4x -> 2x" in r["lines"]
          and k.get("present_shader_dir") == legacy and k.get("field_speed") == "2",
          "registry: a legacy My setup restores its raw backslashed folder unchanged, and field 2x after it",
          f"{r['lines'][:300]}; file {k}")

    ini = work / "preset-cancel.ini"
    ini.write_bytes(b"# preset cancel fixture\naudio_latency=80\naudio_latency_max=250\nother_key=kept\n")
    faithful, cancelled, idle, streaming, applied = play(
        exe, ini, ["presetframe=" + frame for frame in ("Faithful", "cancel", "idle", "Streaming", "apply")], kind)
    check(num(faithful, "presetShown", "presetOpen") == (1, 1)
          and "Latency: 80 ms -> 40 ms" in faithful["lines"].split(";"),
          "registry: Faithful opens and previews Latency: 80 ms -> 40 ms", str(faithful))
    # What the preset is, in a sentence, before what it changes: its short text, or the only one it has.
    check(faithful["lines"].split(";")[:2] == ["The PlayStation's picture, with a CRT television's colours. "
                                               "A texture pack no longer shows.",
                                               "Apply Faithful? It changes:"]
          and streaming["lines"].split(";")[:2] == [
              "More sound queued ahead (100 ms, growing up to 250 ms), so capture and streaming software and busy "
              "machines do not make it crackle.", "Apply Streaming? It changes:"],
          "registry: the question starts with the preset's short text", f"{faithful['lines'][:200]}; {streaming['lines']}")
    check(num(cancelled, "presetShown", "presetOpen") == (1, 0) and num(idle, "presetShown", "presetOpen") == (0, 0),
          "registry: Cancel closes the Faithful popup and it stays closed on the idle frame", f"{cancelled}; {idle}")
    check(num(streaming, "presetShown", "presetOpen") == (1, 1)
          and "Latency: 80 ms -> 100 ms" in streaming["lines"].split(";"),
          "registry: Streaming opens and previews Latency: 80 ms -> 100 ms after cancelling Faithful", str(streaming))
    for frame in (faithful, cancelled, idle, streaming):
        check(num(frame, "latency", "latencyMax", "revisionUnchanged", "iniUnchanged") == (80, 250, 1, 1),
              f"registry: {frame['op']} leaves live latency, the settings revision and the INI bytes unchanged", str(frame))
    k = keys(ini)
    check(num(applied, "presetShown", "presetOpen", "latency", "latencyMax") == (1, 0, 100, 250)
          and k.get("audio_latency") == "100" and k.get("audio_latency_max") == "250" and k.get("other_key") == "kept",
          "registry: Apply closes the Streaming popup and saves 100 ms, keeping the 250 ms ceiling and other_key",
          f"{applied}; INI {k}")

    # My setup naming only values already in force: nothing to change, so Apply is disabled and writes nothing.
    ini = work / "preset-mine-no-change.ini"
    ini.write_text("field_speed=2\nbattle_speed=2\npreset_mine=field_speed=2;battle_speed=2\n")
    asked, applied, cancelled = play(
        exe, ini, ["presetframe=" + frame for frame in ("My setup", "apply", "cancel")], kind)
    asked_lines = asked["lines"].split(";")
    check(num(asked, "presetShown", "presetOpen") == (1, 1)
          and "My setup: every setting it names is already so." in asked_lines
          and not [line for line in asked_lines if " -> " in line],
          "registry: My setup with nothing to change opens, says every setting it names is already so, lists no change",
          str(asked))
    check(num(applied, "presetOpen", "fieldSets", "battleSets", "revisionUnchanged", "iniUnchanged") == (1, 0, 0, 1, 1),
          "registry: Apply is disabled on the no-change My setup: the popup stays open, no setter runs, nothing is written",
          str(applied))
    check(num(cancelled, "presetShown", "presetOpen", "iniUnchanged") == (1, 0, 1),
          "registry: Cancel closes the no-change My setup popup and leaves the INI byte-identical", str(cancelled))
    k = keys(ini)
    check(k.get("field_speed") == "2" and k.get("battle_speed") == "2",
          "registry: after the no-change My setup the file still has field_speed=2 and battle_speed=2", str(k))

    ini = work / "preset-active.ini"
    ini.write_text("expanded_vertical=0\n")
    applied, crisp, reframed = play(
        exe, ini, ["preset=Crisp Widescreen", "presetrows", "originalframing"], kind)
    check(num(applied, "presetShown", "presetOpen") == (1, 0)
          and {"Vertical framing: Original -> Expanded", "Engine: Original -> Enhanced (at the next launch)"}
          <= set(applied["lines"].split(";")),
          "registry: applying Crisp Widescreen previews the framing and the engine's change and closes the confirmation",
          str(applied))
    for frame, active, inactive, count in (
        (crisp, "Crisp Widescreen", "Enhanced 60 Hz", "(0 changes)"),
        (reframed, "Enhanced 60 Hz", "Crisp Widescreen", "(1 change)"),
    ):
        rows = [row.split("|") for row in frame["presetRows"].split(";") if row]
        check([row for row in rows if row[1:2] == ["1"] or row[2:] == ["Active"]] == [[active, "1", "Active"]]
              and [row for row in rows if row[0] == inactive] == [[inactive, "0", count]],
              f"registry: {frame['op']} shows only {active} selected and Active, with {inactive} showing {count}",
              frame["presetRows"])

    ini = work / "bulk-reset.ini"
    ini.write_bytes(b"# bulk reset fixture\nfield_speed=4\ntext_dialogue=other\n")
    actions = (("cancel", "Cancel"), ("escape", "Escape"), ("confirm", "Reset all"))
    frames = ["bulkreset=" + frame for action, _ in actions for frame in ("open", "idle", action, "idle")]
    records = play(exe, ini, frames, kind)
    for i, (action, label) in enumerate(actions):
        opened, waiting, acted, closed = records[4 * i:4 * (i + 1)]
        check(all(num(r, "resetShown", "resetOpen", "changedF", "field", "changedDialogue",
                      "fieldSets", "battleSets", "dialogueSets", "iniUnchanged") == (1, 1, 1, 4, 1, 0, 0, 0, 1)
                  for r in (opened, waiting)),
              f"registry: before {label}, the bulk reset popup opens and stays open with field speed and dialogue changed",
              f"{opened}; {waiting}")
        check(all("Field speed: 4x -> Off" in r["lines"].split(";") and "Game text" not in r["lines"]
                  for r in (opened, waiting)),
              f"registry: before {label}, the question lists Field speed: 4x -> Off, and not the dialogue it leaves",
              opened["lines"])
        check(num(acted, "resetShown", "resetOpen") == (1, 0) and num(closed, "resetShown", "resetOpen") == (0, 0),
              f"registry: {label} closes the bulk reset popup and it stays closed on the next frame",
              f"{acted}; {closed}")
        if action != "confirm":
            check(all(num(r, "field", "fieldSets", "battleSets", "dialogueSets", "iniUnchanged") == (4, 0, 0, 0, 1)
                      for r in (acted, closed)),
                  f"registry: {label} calls no speed or dialogue setter, keeps field speed at 4 and leaves the INI byte-identical",
                  f"{acted}; {closed}")
        else:
            k = keys(ini)
            check(num(acted, "field", "fieldSets", "fieldLast", "battleSets", "dialogueSets", "changedDialogue")
                  == (0, 1, 0, 0, 0, 1)
                  and num(closed, "field", "fieldSets", "battleSets", "dialogueSets") == (0, 0, 0, 0)
                  and k.get("field_speed") == "0" and k.get("text_dialogue") == "other",
                  "registry: Reset all calls fieldSpeedSetChosen(0) once and saves field_speed=0, "
                  "leaving text_dialogue=other without calling its setter", f"{acted}; {closed}; INI {k}")
    ini.write_bytes(b"# bulk reset fixture\nfield_speed=4\ntext_dialogue=other\n")
    _, reset, undone, after = play(
        exe, ini, ["bulkreset=open", "bulkreset=confirm", "bulkreset=undo", "saveframe=idle"], kind)
    check(num(reset, "field", "undoCount", "iniUnchanged") == (0, 1, 0)
          and num(undone, "field", "fieldSets", "fieldLast", "dialogueSets", "undoCount", "iniUnchanged")
          == (4, 1, 4, 0, 0, 1)
          and "Reset all to defaults undone: 1 setting put back." in after["lines"].split(";"),
          "registry: Undo then sets field speed back to 4x through its setter and says so, and the INI is "
          "byte-identical to before", f"{reset}; {undone}; {after}; INI {ini.read_text()!r}")


def capture_checks(exe: Path, work: Path, check) -> None:
    speed_ini = work / "speed-key.ini"
    guarded, = play(exe, speed_ini, ["speed-key-guards"], "capture")
    check(num(guarded, "enabled", "open", "captured", "capture", "bound", "disabled", "rebound")
          == (2, 2, 1, 2, 2, 2, 0),
          "toggle: menu, capture, game-button binding and none suppress the toggle; rebinding works", str(guarded))
    ini = work / "capture.ini"
    original = b"# keyboard capture fixture\nkey_cross=X,V\nkey_circle=C\n"
    ini.write_bytes(original)
    opened, reserved, cancelled, reopened, bound = play(
        exe, ini, ["open", "F1", "Escape", "open", "B"], "capture")
    for frame, active, consumed, label in (
        (opened, 1, 0, "opening the second Cross slot"),
        (reserved, 1, 1, "F1"),
        (cancelled, 0, 1, "Escape"),
        (reopened, 1, 0, "reopening the second Cross slot"),
    ):
        check(num(frame, "active", "consumed", "othersUnchanged", "iniUnchanged") == (active, consumed, 1, 1)
              and (frame["crossFirst"], frame["crossSecond"], frame["circleFirst"]) == ("X", "V", "C"),
              f"capture: {label} leaves capture {'active' if active else 'closed'}"
              f"{' and consumes the event' if consumed else ''}, preserving the live bindings and INI", str(frame))
    saved = ini.read_bytes()
    check(num(bound, "active", "consumed", "othersUnchanged") == (0, 1, 1)
          and (bound["crossFirst"], bound["crossSecond"], bound["circleFirst"]) == ("X", "B", "C")
          and saved == original.replace(b"key_cross=X,V", b"key_cross=X,B"),
          "capture: B is consumed and closes capture, changing only Cross's second slot in memory and on disk",
          f"{bound}; INI {saved!r}")

    single = b"# single-key capture fixture\nkey_cross=X\nkey_circle=C\n"
    ini.write_bytes(single)
    opened, unknown, bound = play(exe, ini, ["open-first", "Unknown", "B"], "capture")
    check(num(opened, "active", "othersUnchanged", "iniUnchanged") == (1, 1, 1) and opened["crossFirst"] == "X",
          "capture: Cross's first slot opens with X bound", str(opened))
    check(num(unknown, "consumed", "active", "othersUnchanged", "iniUnchanged") == (1, 1, 1, 1)
          and unknown["crossFirst"] == "X",
          "capture: an unknown key is consumed and keeps capture open, preserving every binding and INI byte",
          str(unknown))
    saved = ini.read_bytes()
    check(num(bound, "consumed", "active", "othersUnchanged") == (1, 0, 1) and bound["crossFirst"] == "B"
          and saved == single.replace(b"key_cross=X", b"key_cross=B"),
          "capture: B after an unknown key closes capture and replaces only Cross's first key in memory and on disk",
          f"{bound}; INI {saved!r}")
    reopened, cleared = play(exe, ini, ["open-first", "Delete"], "capture")
    check(num(reopened, "active", "othersUnchanged", "iniUnchanged") == (1, 1, 1) and reopened["crossFirst"] == "B",
          "capture: reopening Cross's first slot loads the saved B", str(reopened))
    saved = ini.read_bytes()
    check(num(cleared, "consumed", "active", "crossEmpty", "othersUnchanged") == (1, 0, 1, 1)
          and saved == single.replace(b"key_cross=X", b"key_cross=none"),
          "capture: Delete closes capture, clears Cross's only key and saves key_cross=none",
          f"{cleared}; INI {saved!r}")

    # Compare every live slot and the file at each step, including before the next capture can save anything.
    def bindings(frame: dict[str, str]) -> dict[str, str]:
        return {k: v for k, v in frame.items() if k.startswith(("key_", "pad_"))}

    for op, consumed in (("B", 1), ("Delete", 1), ("window", 0)):
        ini.write_bytes(single)
        opened, late = play(exe, ini, ["open-expired", op], "capture")
        check(opened.get("target") == "key_cross_0" and opened["crossFirst"] == "X"
              and num(late, "consumed", "active") == (consumed, 0) and bindings(late) == bindings(opened)
              and ini.read_bytes() == bytes.fromhex(late["iniHex"]) == single,
              f"capture timeout: {op} is {'consumed' if consumed else 'passed through'} and closes keyboard capture "
              "with every binding and INI byte intact", str(late))

    transfer_ini = work / "capture-transfer.ini"
    initial = single + b"key_square=V\npad_cross=none\n"
    transfer_ini.write_bytes(initial)
    opened, transferred, reopened, cancelled = play(
        exe, transfer_ini, ["open-circle", "X", "open-first", "Escape"], "capture")
    before = bindings(opened)
    check(num(opened, "active", "consumed", "othersUnchanged") == (1, 0, 1)
          and opened.get("target") == "key_circle_0"
          and (before["key_cross_0"], before["key_cross_1"], before["key_circle_0"], before["key_circle_1"])
          == ("X", "none", "C", "none") and bytes.fromhex(opened["iniHex"]) == initial,
          "capture: Circle's first slot opens with X on Cross and C on Circle, leaving the INI intact", str(opened))
    expected = dict(before, key_cross_0="none", key_circle_0="X")
    expected_ini = initial.replace(b"key_cross=X", b"key_cross=none").replace(b"key_circle=C", b"key_circle=X")
    for frame, active, consumed, label in (
        (transferred, 0, 1, "X is consumed and closes capture, immediately transferring X from Cross to Circle"),
        (reopened, 1, 0, "opening Cross's first slot preserves the transfer"),
        (cancelled, 0, 1, "Escape is consumed and closes capture without undoing the transfer"),
    ):
        snapshot = bytes.fromhex(frame["iniHex"])
        check(num(frame, "active", "consumed") == (active, consumed)
              and (not active or frame.get("target") == "key_cross_0")
              and bindings(frame) == expected and snapshot == expected_ini,
              f"capture: {label} in memory and on disk", f"{frame}; INI {snapshot!r}")
    saved = transfer_ini.read_bytes()
    loaded, = play(exe, transfer_ini, ["inspect"], "capture")
    check(num(loaded, "active", "consumed") == (0, 0) and bindings(loaded) == expected
          and saved == bytes.fromhex(loaded["iniHex"]) == expected_ini,
          "capture: a fresh process loads Cross unbound and Circle on X with all other bindings and INI bytes intact",
          f"{loaded}; INI {saved!r}")

    ini.write_bytes(b"# Controls Default keys fixture\nkey_cross=B,V\npad_cross=none\n")
    reset, = play(exe, ini, ["default-keys"], "capture")
    check((reset["beforeFirst"], reset["beforeSecond"]) == ("B", "V")
          and num(reset, "beforePort", "beforePadUnbound") == (-1, 1),
          "Controls reset: live keyboard Cross starts at B,V and fallback gamepad Cross is unbound", str(reset))
    check(reset["afterFirst"] == "X" and num(reset, "afterSecondEmpty", "afterPort", "afterPadUnbound") == (1, -1, 1),
          "Controls reset: Default keys restores live keyboard Cross to X with an empty second slot "
          "and keeps fallback gamepad Cross unbound", str(reset))
    saved_keys = keys(ini)
    check((saved_keys.get("key_cross"), saved_keys.get("pad_cross")) == ("X", "none"),
          "Controls reset: Default keys saves key_cross=X and preserves pad_cross=none in the isolated INI",
          str(saved_keys))

    gamepad_ini = work / "capture-gamepad.ini"
    switched, = play(exe, gamepad_ini, ["gamepad-profile-switch"], "capture")
    check(num(switched, "distinctProfiles", "startedOn", "opened", "selectedForDelivery") == (1, 0, 1, 1),
          "capture: two connected virtual gamepads have distinct GUIDs and instance IDs; "
          "Cross capture opens on profile 0 before selecting profile 1", str(switched))
    check(num(switched, "consumed", "active", "crossWasSouth", "crossIsMisc1",
              "othersUnchanged", "secondUnchanged") == (1, 0, 1, 1, 1, 1),
          "capture: profile 0's Misc 1 press is consumed and closes the bind prompt, "
          "changing only profile 0's Cross from South to Misc 1", str(switched))

    other_ini = work / "capture-other.ini"
    other_ini.write_bytes(b"# other-device capture fixture\n")
    other_open, other_button, other_trigger, owner = play(
        exe, other_ini, ["gamepad-other-device", "other-button", "other-trigger", "owner-button"], "capture")
    check(num(other_open, "distinctProfiles", "opened", "crossWasSouth") == (1, 1, 1),
          "capture: two virtual gamepads have distinct profiles and Cross capture opens on profile 0",
          str(other_open))
    for frame, label in ((other_button, "Misc 1 press"), (other_trigger, "right trigger at 24000")):
        check(num(frame, "consumed", "active", "bindingsMatch", "iniUnchanged") == (1, 1, 1, 1),
              f"capture: the second pad's {label} is consumed but keeps profile 0's prompt open, "
              "leaving both profiles' bindings and the INI unchanged", str(frame))
    check(num(owner, "consumed", "active", "crossIsMisc1", "bindingsMatch") == (1, 0, 1, 1),
          "capture: the owning pad's Misc 1 press is consumed and closes the prompt, changing only "
          "profile 0's Cross to Misc 1", str(owner))

    timeout_ini = work / "capture-timeout.ini"
    timeout_ini.write_bytes(b"# capture timeout fixture\n")
    opened, late, fresh, trigger = play(
        exe, timeout_ini, ["gamepad-timeout", "late-button", "fresh-button", "late-trigger"], "capture")
    seeded = timeout_ini.with_name(timeout_ini.name + ".seeded").read_bytes()
    cross_key = f"pad_{opened['guid']}_cross="
    old = f"{cross_key}{opened['crossName']}\n".encode()
    new = f"{cross_key}{opened['misc1Name']}\n".encode()
    check(num(opened, "distinctProfiles", "savedUnchanged", "seededDistinct", "opened", "captureDevice0")
          == (1, 1, 1, 1, 1) and seeded.count(old) == 1 and old != new
          and f"pad_{opened['guid1']}_cross={opened['cross1Name']}\n".encode() in seeded,
          "capture timeout: profile 0 Cross opens with two distinct virtual pad profiles saved", str(opened))
    for frame, label in ((late, "Misc 1 from the owning pad"), (trigger, "right trigger at 24000")):
        check(num(frame, "consumed", "active", "selected", "bindingsMatch", "iniUnchanged") == (1, 0, 1, 1, 1),
              f"capture timeout: late {label} is consumed and closes Bind, preserving the selection, "
              "both profiles and every INI byte", str(frame))
    check(num(fresh, "consumed", "active", "bindingsMatch") == (1, 0, 1)
          and bytes.fromhex(fresh["iniHex"]) == seeded.replace(old, new),
          "capture timeout: fresh Misc 1 is consumed and closes Bind, changing only profile 0 Cross "
          "in memory and on disk", str(fresh))

    for gone, args in ((0, ["gamepad-owner-removed", "removed"]),
                       (1, ["gamepad-other-removed", "removed", "owner-button"])):
        removed_ini = work / f"capture-removed{gone}.ini"
        removed_ini.write_bytes(b"# unplugged-pad capture fixture\n")
        seeded_ini = removed_ini.with_name(removed_ini.name + ".seeded")
        seeded_ini.unlink(missing_ok=True)
        frames = play(exe, removed_ini, args, "capture")
        opened, removed = frames[0], frames[1]
        whose = "the capturing pad (profile 0)" if gone == 0 else "the other pad (profile 1)"
        check(num(opened, "gone", "distinctProfiles", "savedUnchanged", "seededDistinct", "opened",
                  "captureDevice0", "crossWasSouth")
              == (gone, 1, 1, 1, 1, 1, 1) and opened["crossName"] not in ("", "none"),
              f"capture: with two virtual gamepads and both profiles saved, Cross capture is open on profile 0 "
              f"before {whose} is unplugged", str(opened))
        # The saved mappings before the removal, read back from the INI the fixture wrote: one per virtual pad's
        # GUID, each with every key profile 0 has, holding the seeded bindings and differing from each other.
        baseline = keys(seeded_ini)
        prefix0, prefix1 = f"pad_{opened['guid']}_", f"pad_{opened['guid1']}_"
        saved0 = {k[len(prefix0):]: v for k, v in baseline.items() if k.startswith(prefix0)}
        saved1 = {k[len(prefix1):]: v for k, v in baseline.items() if k.startswith(prefix1)}
        check(prefix0 != prefix1 and len(saved0) > 2 and saved0.keys() == saved1.keys()
              and saved0.get("cross") == opened["crossName"] and saved1.get("cross") == opened["cross1Name"]
              and opened["cross1Name"] not in ("", "none", opened["crossName"]) and saved0 != saved1
              and opened["misc1Name"] not in ("", "none") and opened["misc1Name"] not in saved0.values(),
              f"capture: before {whose} is unplugged, the INI holds distinct saved mappings under both pads' "
              f"GUIDs (profile 0 Cross {opened['crossName']}, profile 1 Cross {opened['cross1Name']})",
              f"{opened}; INI {baseline}")
        expected_saved = dict(baseline)
        if gone == 1:
            expected_saved[prefix0 + "cross"] = opened["misc1Name"]
        final_saved = keys(removed_ini)
        if gone == 0:
            saved = final_saved
            check(num(removed, "detached", "device0Gone", "device1Kept") == (1, 1, 1),
                  "capture: unplugging the capturing pad empties profile 0's slot (padProfileDevice(0) is 0) "
                  "and keeps profile 1's pad", str(removed))
            check(num(removed, "consumed", "active") == (0, 0),
                  "capture: the capturing pad's removal is not consumed by captureEvent and closes the bind prompt",
                  str(removed))
            check(num(removed, "keptUnchanged", "iniUnchanged") == (1, 1)
                  and saved.get(f"pad_{opened['guid']}_cross") == opened["crossName"],
                  "capture: the capturing pad's removal leaves profile 1's bindings and profile 0's saved bindings "
                  "in the INI unchanged", f"{removed}; INI {saved}")
            check(final_saved == expected_saved,
                  "capture: after the capturing pad's removal, the saved INI equals the seeded one, both pads' "
                  "saved mappings keys and values unchanged", f"seeded {baseline}; final {final_saved}")
        else:
            owner = frames[2]
            check(num(removed, "detached", "device0Kept", "device1Gone") == (1, 1, 1),
                  "capture: unplugging the other pad empties profile 1's slot and keeps profile 0's pad", str(removed))
            check(num(removed, "consumed", "active", "keptUnchanged", "iniUnchanged") == (0, 1, 1, 1),
                  "capture: the other pad's removal is not consumed and keeps profile 0's bind prompt open, "
                  "leaving profile 0's bindings and the INI unchanged", str(removed))
            check(num(owner, "consumed", "active", "crossIsMisc1", "othersUnchanged", "device0Kept")
                  == (1, 0, 1, 1, 1),
                  "capture: after the other pad's removal, the capturing pad's Misc 1 press is consumed and closes "
                  "the prompt, changing only profile 0's Cross to Misc 1", str(owner))
            changed = {k for k in expected_saved.keys() | final_saved.keys()
                       if baseline.get(k) != final_saved.get(k)}
            check(final_saved == expected_saved and changed == {prefix0 + "cross"},
                  "capture: the press saves only profile 0's Cross as Misc 1; every other saved profile 0 binding "
                  "and profile 1's whole saved mapping keep their keys and values",
                  f"changed {sorted(changed)}; seeded {baseline}; final {final_saved}")

    trigger_ini = work / "capture-trigger.ini"
    trigger_ini.write_bytes(b"# right-trigger capture fixture\n")
    opened, below, at, above = play(exe, trigger_ini, ["gamepad-right-trigger", "4000", "16000", "24000"], "capture")
    check(num(opened, "distinctProfiles", "startedOn", "opened", "crossWasSouth", "r2WasTrigger")
          == (1, 0, 1, 1, 1),
          "capture: fresh profile 0 Cross capture starts with Cross=South and R2=right trigger", str(opened))
    for frame, value in ((below, 4000), (at, 16000)):
        check(num(frame, "value", "consumed", "active", "bindingsMatch", "iniUnchanged") == (value, 1, 1, 1, 1),
              f"capture: right trigger at {value} is consumed and keeps capture active, both profiles intact "
              "and the INI byte-identical", str(frame))
    saved = keys(trigger_ini)
    prefix = f"pad_{opened['guid']}_"
    check(num(above, "value", "consumed", "active", "bindingsMatch") == (24000, 1, 0, 1)
          and saved.get(prefix + "cross") == "righttrigger" and saved.get(prefix + "r2") == "none",
          "capture: right trigger at 24000 is consumed and closes capture, binding profile 0 Cross "
          "to right trigger and clearing R2 in memory and on disk while preserving other live bindings",
          f"{above}; INI {saved}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ver", choices=("us", "jp"), default="us")
    ap.add_argument("--build", help="a configured build of that version (default build/pc/gates[-jp])")
    args = ap.parse_args()
    build_dir = Path(args.build).resolve() if args.build else ROOT / "build/pc" / ("gates" if args.ver == "us" else "gates-jp")
    failed: list[str] = []

    def check(ok: bool, what: str, detail: str = "") -> None:
        print(f"ok    {what}" if ok else f"FAIL  {what}" + (f"\n      {detail.strip()}" if detail.strip() else ""))
        if not ok:
            failed.append(what)

    work = build_dir / "fieldspeed-ui"
    shutil.rmtree(work, ignore_errors=True)
    try:
        if platform.machine() not in ("x86_64", "AMD64"):
            raise Broken("the generated stubs are x86-64 assembly")
        cache = (build_dir / "CMakeCache.txt").read_text() if (build_dir / "CMakeCache.txt").is_file() else ""
        if re.search(rf"^XG_VERSION:\w+={args.ver.upper()}$", cache, re.M) is None:
            raise Broken(f"{build_dir} is not a configured {args.ver.upper()} build")
        work.mkdir(parents=True)
        # sections.cpp includes the header the ui target generates (port/CMakeLists.txt ui_buildinfo): a
        # build that has not built ui yet has none. Built under the folder's lock (tools/build_lock.py).
        with folder_lock(build_dir, "field speed ui"):
            p = run(["cmake", "--build", build_dir, "--target", "ui_buildinfo"], 900)
        if p.returncode != 0:
            raise Broken(f"building ui_buildinfo in {build_dir} failed:\n{(p.stdout + p.stderr)[-2000:]}")
        fixtures = Fixtures(build_dir, work)
        row, n = fixtures.build("row", "row")
        print(f"      row fixture: production options.cpp and sections.cpp, {n} generated stubs; by hand: "
              f"{HAND_STUBS['row']}")
        row_keys = row_checks(row, work, check, "row")
        toggle_checks(row, work, check)
        registry, n = fixtures.build("registry", "registry")
        print(f"      registry fixture: production options.cpp, {n} generated stubs; by hand: {HAND_STUBS['registry']}")
        registry_checks(registry, work, check, "registry", row_keys)
        pad = ROOT / "port/src/system/pad.c"
        cmd, line = statement(build_dir, "platform", pad)
        print(f"      flags  {line}")
        pad_obj = work / "pad.c.o"
        fixtures.compile(cmd, pad, pad_obj)
        capture, n = fixtures.build("capture", "capture", extra_objects=(pad_obj,))
        print(f"      capture fixture: production sections.cpp, pad.c and settings.c, {n} generated stubs; "
              f"by hand: {HAND_STUBS['capture']}")
        capture_checks(capture, work, check)
        for kind in ("row", "registry", "capture"):
            print(f"      generated stubs that ran in the {kind} fixture ({len(reached[kind])}, each returned 0): "
                  + " ".join(sorted(reached[kind])))

        for name, kind, path, old, new, must in MUTANTS:
            text = path.read_text()
            if text.count(old) != 1:
                check(False, f"control {name}: its line is in {path.relative_to(ROOT)} once")
                continue
            try:
                copy = work / f"{name}-{path.name}"
                copy.write_text(text.replace(old, new))
                exe, _ = fixtures.build(kind, name, {path: copy})
                missed: list[str] = []
                quiet = lambda ok, what, detail="": None if ok else missed.append(what)
                if kind == "row":
                    row_checks(exe, work, quiet, None)
                else:
                    registry_checks(exe, work, quiet, None, row_keys)
                hit = [m for m in missed if m.startswith(must)]
                check(bool(hit), f"control {name}: built, ran to the end and failed {len(missed)} behavioural check(s), "
                                 f"among them: {hit[0] if hit else must + ' (NOT failed)'}", "; ".join(missed))
                for m in missed:
                    print(f"        failed there: {m}")
            except Broken as e:
                check(False, f"control {name}: the changed copy builds and runs to the end (a break is not a catch)", str(e))
    except Broken as e:
        check(False, "the fixtures build and run", str(e))
    finally:
        shutil.rmtree(work, ignore_errors=True)

    print(f"field speed in the menu ({args.ver}): " + ("passed" if not failed else f"{len(failed)} FAILED"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
