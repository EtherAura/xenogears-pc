#!/usr/bin/env python3
"""The F1 menu's options table (port/src/ui/options.cpp) as an option's one definition (xg-89ft.46):
every key a row names and every key a preset sets is the table's, and a setting's row takes its
label and its value names from it. CPU only, no window.

    python tools/test_options_table.py --ver us|jp [--build DIR] [--menu-size-only]

One fixture, built in <build>/options-table (removed when the run ends, passed or failed), by the
machinery of tools/test_field_speed_ui.py (the ui target's flags, settings.c, gameplay.c,
battlespeed.c and fieldspeed.c linked, every other symbol a generated stub that returns 0): it
#includes options.cpp and sections.cpp whole and builds the Search page's index (opt::searchPage,
as the menu does when a search needs it): every section's page drawn once, each row recording its
section, group, label and keys. Where a row's first key is a setting with value names the row's
table opens and its control is drawn, each drop-down entry recorded under the row; elsewhere no
table opens and the row stops at its label (so no other indexed control runs on generated stubs).
A separate probe draws the normal Audio page with scripted sliders and an isolated settings file.

What is not production code: by hand, the ImGui table and drop-down calls (scripted as above),
ImGui::GetStyle (zeroed), menu::hint and overrideNote (dropped), l10nText (English), skin.cpp's
menuPointerNames (its definition, read from skin.cpp, which is not linked), and a few
module answers the pages ask before any row: presentAspectText ("4:3tv"), the portrait sets
("original"), and touchMode, perfectWorksOnDisc and regionalCaptionsAvailable (1), so the touch
pad's, Perfect Works' and the captions' rows are drawn too.

Checks:
  keys     every key a row of sections.cpp or options.cpp names is in the table, and every key a row
           of the menu's other files names (opt::row, opt::specRow and opt::settingRow: their literal
           keys, read from those sources here);
  presets  every key a built-in preset sets, and each of Faithful's defaults, is a setting the table
           tracks, and a value a preset sets is one the setting names, when it has names;
  labels   every row that names a key carries the label the table gives its first key; in the other
           files (read here), an opt::row() names keys only as a row of several settings under a
           label of its own, none of theirs (a row of one setting, or with its first key's label,
           is an opt::specRow or opt::settingRow, which take the label from the table);
  names    every drop-down entry under a row is a value name of one of the row's settings; every
           key an opt::specRow() of the other files names is a tracked setting with value names
           (the drop-down it draws), update_check only in a build with the updater (updates.cpp
           is built only there); the movie shader's names are its values same, none and the
           built-in smoothing, in the order shaders.cpp's list takes them;
  table    every tracked setting has a label, and its default is one of its values when it has
           names and a fixed default;
  index    options.cpp begins the Search page's index window before it turns transparent (read
           here: a window begun at alpha 0 skips its items, so no row's table would open and no
           description reach the index; the fixture's tables are scripted and cannot see it).
  audio    the Search index puts Latency ceiling and Output on the Audio root page and keeps
           all four Japanese audio rows in their submenu. The ceiling slider reads and edits
           its own setting, and the output apply callback sees the new ceiling and unchanged base.
  VSync    Display > Advanced previews and selects the saved wait mode, calls the setter once
           when changed, and reloads the synthetic preference written by the setter stub.
  Subtitles  An unavailable saved video source previews Off and is selected again when eligible,
             without changing any settings on either draw.
  Menu sizes  Custom percentages preview verbatim. Each dropdown saves its own size, and the
              two settings reload and restore independently.
  Settings mode  The mode switch preserves saved settings and filters Search and stale routes.
                 Both modes draw the same retained panes in synthetic game and restricted contexts.
                 A narrowed Search heading focuses the surviving camera setting in its section.
  No-disc Hotkeys  Configured pad labels use the pad translation context and keep their action
                   pairings. English fallback, native glyphs and keyboard-only prompts still work.
  Setup wizard  Performance sets render scale to 2x. Editing it to Fit to display persists
                the choice while fullscreen stays On and its setter is never called.
                The production wizard offers and saves both modes, keeps disc validation,
                and preserves the long route for Advanced and direct entry for returning profiles.

Negative controls: the fixture over a copy of a production file with one change must build, run to
the end, and fail the named check (a control that does not build or run is a failure):
  old-simple-filter  Simple hides the Save states, Memory cards and Extras sections
  missing-key    the table has no dialogue_backlog
  literal-label  sections.cpp's Dialogue backlog row is row("Backlog", "dialogue_backlog")
  drifted-names  sections.cpp's Colour row lists names of its own
  preset-typo    Faithful sets engine 7, no engine (every key it sets others set too: a misspelt key would not build)
and, read from a changed copy's text (no build), one for the other files:
  literal-row    movies.cpp's Pack movies row is opt::row("Pack movies", "movie_replacements")

It proves the table's coverage and the rows' wiring to it; not the menu's look. x86-64 only (the
generated stubs are assembly). Exit 0 when everything held.
"""

from __future__ import annotations

import argparse
import platform
import re
import shutil
import sys
from pathlib import Path

import l10n
import test_field_speed_ui as fx
from build_lock import folder_lock

ROOT = fx.ROOT
UI = fx.UI
OPTIONS, SECTIONS = fx.OPTIONS, fx.SECTIONS

TABLE_FX = fx.COMMON + r"""
#include <map>
#include <vector>
#ifdef MODE_PROBE
#include <fstream>
#include <iterator>
#endif
// The index's rows whose controls are drawn, and their drop-downs' entries.
static std::map<size_t, std::vector<std::string>> entriesOf;
static std::string holdPreview, holdSelected;
static bool holdCombo;
static int holdClick = -1, holdItem;
static std::string waitPreview;
static std::vector<std::string> waitSelected;
static std::vector<int> waitRequests;
static bool waitCombo;
static int waitClick = -1, waitItem;
static bool audioProbe, editCeiling;
#ifdef MODE_PROBE
static bool pressEnter, modeCombo;
static bool clickCameraHeading, recordRowFocus;
static int modeClick = -1, modeItem;
static std::string modePreview;
static bool reportControls;
static bool subtitleCombo;
static std::string subtitlePreview;
static std::vector<std::string> subtitleSelected;
static int savedPairComparison;
static int videoModeCalls, videoImageCalls, captionCalls;
static bool reportPanes, statesAvailable, cardInUse;
static int extrasFallbackCalls;
static std::vector<bool> paneDisabled;
static bool hotkeysTable, localizedPad, nativePad, havePad;
static std::vector<std::string> hotkeyCells;
#endif
static bool drawn() {
    using namespace menu::opt;
    if (mode != MODE_INDEX || entries.empty()) return false;
    std::vector<const Spec*> specs = specsOf(entries.back().keys.c_str());
    return !specs.empty() && specs[0]->tracked && specs[0]->names != nullptr && !specs[0]->text();
}
namespace skin {
@SKIN_DATA@
bool beginCombo(const char* id, const char* preview, ImGuiComboFlags, float) {
#ifdef MODE_PROBE
    if (reportControls) printf("control\t%s\t%s\n", id, preview);
    subtitleCombo = strcmp(id, "##subtitles") == 0;
    if (subtitleCombo) subtitlePreview = preview;
    modeCombo = menu::opt::mode == menu::opt::MODE_NORMAL && !strcmp(id, "##settings_mode");
    if (modeCombo) modePreview = preview;
    return modeCombo || subtitleCombo;
#else
    holdCombo = drawn() && strcmp(id, "##text_hold_fast") == 0;
    if (holdCombo) holdPreview = preview;
    waitCombo = drawn() && strcmp(id, "##vsync_wait") == 0;
    if (waitCombo) waitPreview = preview;
    return drawn();
#endif
}
bool comboItem(const char* label, bool selected) {
#ifdef MODE_PROBE
    if (subtitleCombo) {
        if (selected) subtitleSelected.push_back(label);
        return false;
    }
    return modeCombo && modeItem++ == modeClick;
#else
    if (drawn()) entriesOf[menu::opt::entries.size() - 1].push_back(label);
    if (holdCombo && selected) holdSelected = label;
    if (waitCombo) {
        if (selected) waitSelected.push_back(label);
        return waitItem++ == waitClick;
    }
    return holdCombo && holdItem++ == holdClick;
#endif
}
void endCombo() {
    holdCombo = waitCombo = false;
#ifdef MODE_PROBE
    subtitleCombo = false;
#endif
}
#ifdef MODE_PROBE
bool selectable(const char* label, bool, ImGuiSelectableFlags, ImVec2) {
    return clickCameraHeading &&
           label == std::string(menu::sectionNames[menu::CAMERA]) + " > Camera stick";
}
#endif
bool sliderInt(const char* id, int* value, int lo, int hi, const char* format, ImGuiSliderFlags, int) {
    if (!audioProbe || strcmp(id, "##latency_max") != 0) return false;
    printf("audio-slider\t%s\t%s\t%d\t%d\t%d\t%s\n",
           menu::opt::pg.rowLabel.c_str(), id, *value, lo, hi, format);
    if (!editCeiling) return false;
    *value = 233;
    return true;
}
}
namespace ImGui {
bool BeginTable([[maybe_unused]] const char* id, int, ImGuiTableFlags, const ImVec2&, float) {
#ifdef MODE_PROBE
    hotkeysTable = strcmp(id, "menu_hotkeys") == 0;
    return true;
#else
    return audioProbe || drawn();
#endif
}
bool IsItemDeactivatedAfterEdit() { return false; }
#ifdef MODE_PROBE
void SetKeyboardFocusHere(int offset) {
    if (!recordRowFocus) return;
    const auto& rows = menu::opt::rowsNow;
    // rowWithHint records the current row before requesting focus.
    printf("row_focus\t%d", offset);
    if (!rows.empty())
        for (const auto* spec : rows.back().specs) printf("\t%s", spec->key.c_str());
    printf("\n");
}
bool InputTextWithHint(const char* id, const char*, char*, size_t, ImGuiInputTextFlags,
                       ImGuiInputTextCallback, void*) { return pressEnter && !strcmp(id, "##query"); }
void TextUnformatted(const char* text, const char*) {
    if (reportPanes) printf("pane_text\t%s\n", text);
}
void BeginDisabled(bool disabled) {
    if (reportPanes) paneDisabled.push_back(disabled || (!paneDisabled.empty() && paneDisabled.back()));
}
void EndDisabled() {
    if (reportPanes) paneDisabled.pop_back();
}
bool Button(const char* label, const ImVec2&) {
    if (reportPanes && !strcmp(label, "Default image"))
        printf("pane_text\tDefault image disabled=%d\n", !paneDisabled.empty() && paneDisabled.back());
    return false;
}
ImGuiContext* GetCurrentContext() {
    static ImGuiContext* context = (ImGuiContext*)calloc(1, sizeof(ImGuiContext));
    return context;
}
ImDrawList* GetWindowDrawList() {
    static ImDrawList list(nullptr);
    return &list;
}
#endif
ImGuiStyle& GetStyle() { static ImGuiStyle* s = (ImGuiStyle*)calloc(1, sizeof(ImGuiStyle)); return *s; }
ImGuiIO& GetIO() { static ImGuiIO* io = (ImGuiIO*)calloc(1, sizeof(ImGuiIO)); return *io; }
}
#ifdef MODE_PROBE
void wrappedText(const char* fmt, ...) {
    if (!hotkeysTable) return;
    char text[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    hotkeyCells.emplace_back(text);
}
#endif
namespace menu {
void hint(const char*, ...) {}
void overrideNote(const char*) {}
#ifdef MODE_PROBE
void textLines(const char* text) {
    if (reportPanes) printf("pane_text\t%s\n", text);
}
void arenaFallback(void (*)()) { ++extrasFallbackCalls; }
#endif
}
extern "C" {
const char* presentAspectText(void) { return "4:3tv"; }
const char* portraitPackSelected(void) { return "original"; }
const char* portraitMenuPackSelected(void) { return "original"; }
const char* portraitBattlePackSelected(void) { return "original"; }
int touchMode(void) { return 2; }
int perfectWorksOnDisc(void) { return 1; }
int regionalCaptionsAvailable(void) { return 1; }
const char* regionalSourcePath(int) { return ""; }
const char* SDLCALL SDL_GetCurrentAudioDriver(void) { return nullptr; }
void spuOutputApplySettings(void) {
    printf("audio-apply\t%d\t%d\n", settingsInt("audio_latency_max", -1), settingsInt("audio_latency", -1));
}
int hwSpinWait(void) {
    const char* value = settingsGet("vsync_wait");
    return value && strcmp(value, "spin") == 0;
}
void hwSetSpinWait(int on) {
    waitRequests.push_back(on);
    settingsSet("vsync_wait", on ? "spin" : "sleep");
}
#ifdef MODE_PROBE
const char* padConfirmButton(void) { return "circle"; }
const char* padCancelButton(void) { return "cross"; }
const char* padActionLabel(const char* button) {
    if (!havePad) return nullptr;
    if (strcmp(button, "circle") == 0) return "Back";
    if (strcmp(button, "cross") == 0) return "Circle";
    if (strcmp(button, "start") == 0) return "Start";
    return nullptr;
}
const char* l10nTextIn(const char* context, const char* english) {
    if (localizedPad && english && strcmp(context, "pad") == 0) {
        if (strcmp(english, "Back") == 0) return "Bouton retour";
        if (strcmp(english, "Circle") == 0) return "Rond";
        if (strcmp(english, "Start") == 0) return "Bouton démarrer";
    }
    return english;
}
Card cards[2]{};
int stateAvailable(const char** why) {
    if (!statesAvailable) *why = "Synthetic unavailable state";
    return statesAvailable;
}
int stateSelectedSlot() { return 1; }
void rewindStats(RewindStats* stats) { *stats = {}; }
int cardBusy(int) { return cardInUse; }
const char* movieVideoSource(int disc) {
    if (disc == 1) return settingsGet("movie_image1");
    if (disc == 2) return settingsGet("movie_image2");
    return nullptr;
}
int movieVideoProbe(const char* path) {
    if (!strcmp(path, "saved-one") || !strcmp(path, "saved-two")) return savedPairComparison;
    return !strcmp(path, "other-one") || !strcmp(path, "other-two");
}
int regionalSubtitlesEnabled(void) { return settingsInt("cutscene_subtitles", 0); }
void movieVideoSetMode(int) { ++videoModeCalls; }
void movieVideoSetImages(const char*, const char*) { ++videoImageCalls; }
void regionalSetSubtitles(int) { ++captionCalls; }
const PortDataReport* portDataReport(void) { static PortDataReport report{}; return &report; }
const char* gameTextOtherRegion(void) {
#if defined(VERSION_US)
    return "JP";
#else
    return "US";
#endif
}
#endif
}
static std::string clean(std::string s) {
    for (char& c : s) if (c == '\t' || c == '\n') c = ' ';
    return s;
}
#ifdef MODE_PROBE
namespace menu { @SECTION_DATA@ }
namespace skin {
bool native() { return nativePad; }
const char* actionGlyph(const char* button) {
    if (strcmp(button, "circle") == 0) return "O";
    if (strcmp(button, "cross") == 0) return "X";
    if (strcmp(button, "start") == 0) return ">";
    return nullptr;
}
}

static int hotkeysProbe() {
    menu::setup.noDisc = true;
    for (int layout = 0; layout < 4; ++layout) {
        localizedPad = layout != 0;
        nativePad = layout == 2;
        havePad = layout < 2;
        hotkeyCells.clear();
        menu::hotkeysSection();
        for (size_t i = 1; i < hotkeyCells.size(); i += 2) {
            const auto& action = hotkeyCells[i];
            if (action == "choose" || action == "back; from the list, leave this menu")
                printf("%d\t%s\t%s\n", layout, action.c_str(), hotkeyCells[i - 1].c_str());
        }
    }
    return 0;
}

static std::string subtitleIniBytes() {
    std::ifstream in(getenv("XG_SETTINGS"), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

static int subtitleProbe() {
    menu::images = {
        {"Saved translation", {"saved-one", "saved-two"}, 3},
        {"Other translation", {"other-one", "other-two"}, 3},
    };
    menu::imagesRead = true;
    const std::string original = subtitleIniBytes();
    for (int comparison : {0, 1}) {
        savedPairComparison = comparison;
        subtitlePreview.clear();
        subtitleSelected.clear();
        menu::subtitleTrackRow();
        printf("subtitles\t%d\t%s", comparison, subtitlePreview.c_str());
        for (const auto& label : subtitleSelected) printf("\t%s", label.c_str());
        printf("\nsettings\t%s\t%s\t%s\t%s\n",
               menu::setting("cutscene_subtitles"), menu::setting("movie_video"),
               menu::setting("movie_image1"), menu::setting("movie_image2"));
        printf("writes\t%d\t%d\t%d\t%d\n",
               videoModeCalls, videoImageCalls, captionCalls, subtitleIniBytes() != original);
    }
    return 0;
}

static void search(const char* words) {
    using namespace menu::opt;
    snprintf(query, sizeof query, "%s", words);
    pressEnter = true;
    menu::drawSection(menu::SEARCH);
    pressEnter = false;
}

static void cameraHeadingProbe() {
    using namespace menu;
    using namespace menu::opt;
    opened(false);
    snprintf(query, sizeof query, "camera_invert");
    drawSection(SEARCH);
    const int broadMatches = matches;
    snprintf(query, sizeof query, "camera_invert_y");
    clickCameraHeading = true;
    drawSection(SEARCH);
    clickCameraHeading = false;

    int section = -1;
    const bool pending = takeJump(&section);
    rowsNow.clear();
    recordRowFocus = true;
    if (pending) drawSection(section);
    recordRowFocus = false;
    printf("camera_heading\t%d\t%d\t%d\n", broadMatches, matches, pending && section == CAMERA);
}

static void retainedPanes() {
    using namespace menu;
    for (const char* context : {"running", "restricted", "no disc"}) {
        setup.noDisc = strcmp(context, "no disc") == 0;
        statesAvailable = strcmp(context, "running") == 0;
        cardInUse = strcmp(context, "restricted") == 0;
        for (int section : {STATES, CARDS, EXTRAS}) {
            opt::rowsNow.clear();
            extrasFallbackCalls = 0;
            printf("pane\t%s\t%s\t%d\n", context, sectionNames[section], settingsSectionVisible(section));
            reportPanes = true;
            drawSection(section);
            reportPanes = false;
            printf("pane_end\t%d\n", extrasFallbackCalls);
        }
    }
}

static int modeProbe(int click) {
    using namespace menu;
    using namespace menu::opt;
    search("text_speed"); // Leave an Advanced jump pending before switching.
    printf("before\t%d\t%d\n", simpleSettings(), jump.pending);
    modeClick = click;
    drawSection(SYSTEM);
    modeClick = -1;
    int section = -1;
    bool pending = takeJump(&section);
    printf("switch\t%s\t%d\t%d\n", modePreview.c_str(), simpleSettings(), pending);

    search("text_speed");
    pending = takeJump(&section);
    printf("text_search\t%d\t%d\n", matches, pending && section == LANGUAGE);
    search("pause_minimized");
    pending = takeJump(&section);
    printf("system_search\t%d\t%d\n", matches, pending && section == SYSTEM && inSubmenu(SYSTEM));
    for (const Entry& e : entries)
        printf("route\t%d\t%s\t%s\t%s\n", e.section, e.submenu.c_str(), e.label.c_str(), e.keys.c_str());
    search("other disc2");
    pending = takeJump(&section);
    printf("disc_search\t%d\t%d\n", matches, pending && section == SYSTEM && inSubmenu(SYSTEM));
    if (simpleSettings()) {
        rowsNow.clear();
        drawSection(SYSTEM);
        printf("disc_pane\t%zu\n", rowsNow.size());
        reportControls = true;
        drawSection(DISPLAY);
        drawSection(LANGUAGE);
        drawSection(PRESETS);
        reportControls = false;
    }
    clearSubmenu(SYSTEM);

    // Simulate a remembered submenu and a direct request for a hidden section.
    sectionSubmenu[SYSTEM] = "advanced";
    sectionSubmenuLabel[SYSTEM] = "Advanced";
    modePreview.clear();
    rowsNow.clear();
    drawSection(SYSTEM);
    printf("stale_submenu\t%d\t%s\n", inSubmenu(SYSTEM), modePreview.c_str());
    rowsNow.clear();
    drawSection(AUDIO);
    printf("stale_section\t%d\t%d\n", settingsSectionVisible(AUDIO), !rowsNow.empty());
    for (int s = 0; s < SECTION_COUNT; s++)
        if (settingsSectionVisible(s)) printf("section\t%s\n", sectionNames[s]);
    retainedPanes();
    if (click == -1 && !settingsGet("menu_mode")) cameraHeadingProbe();
    return 0;
}
#endif

int main(int argc, char** argv) {
    using namespace menu::opt;
#ifdef MODE_PROBE
    if (argc == 2 && strcmp(argv[1], "--no-disc-hotkeys") == 0) return hotkeysProbe();
    if (argc == 1) return subtitleProbe();
    return modeProbe(argc == 2 ? atoi(argv[1]) : -1);
#endif
    if (argc == 2 && strcmp(argv[1], "--audio-ceiling") == 0) {
        audioProbe = true;
        for (bool edit : {false, true}) {
            editCeiling = edit;
            menu::drawSection(menu::AUDIO);
            printf("audio-after\t%d\t%d\n", settingsInt("audio_latency_max", -1), settingsInt("audio_latency", -1));
        }
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "--hold") == 0) holdClick = atoi(argv[2]);
    if (argc == 3 && strcmp(argv[1], "--vsync-wait") == 0) waitClick = atoi(argv[2]);
    // The index, as the Search page makes it (a query matching no row: the filtered pass draws none).
    snprintf(query, sizeof query, "%s", "\x01");
    menu::drawSection(menu::SEARCH);
    const char* storedHold = settingsGet("text_hold_fast");
    printf("hold\t%s\t%s\t%d\t%s\n", holdPreview.c_str(), holdSelected.c_str(), pcGameplayTextHold(),
           storedHold ? storedHold : "");
    printf("wait-preview\t%s\n", waitPreview.c_str());
    for (const auto& label : waitSelected) printf("wait-selected\t%s\n", label.c_str());
    for (int request : waitRequests) printf("wait-request\t%d\n", request);
    for (size_t i = 0; i < entries.size(); i++) {
        const Entry& e = entries[i];
        std::string items;
        for (const std::string& it : entriesOf[i]) items += (items.empty() ? "" : "|") + clean(it);
        std::string section = e.section == menu::AUDIO ? "Audio" :
                              e.section == menu::CONTROLS ? "Controls" : std::to_string(e.section);
        printf("row\t%s\t%s\t%s\t%s\t%s\t%s\n", section.c_str(), clean(e.submenu).c_str(), clean(e.group).c_str(),
               clean(e.label).c_str(), clean(e.keys).c_str(), items.c_str());
    }
    for (const Spec& s : table()) {
        std::string names, values;
        for (int i = 0; s.names != nullptr && i < s.count; i++) {
            names += (i ? "|" : "") + clean(s.names[i]);
            values += (i ? "|" : "") + (s.texts != nullptr ? std::string(s.texts[i]) : std::to_string(s.values ? s.values[i] : i));
        }
        printf("spec\t%s\t%d\t%s\t%d\t%d\t%s\t%s\t%d\t%s\n", s.key.c_str(), s.tracked ? 1 : 0, s.label ? s.label : "",
               s.text() ? 1 : 0, s.def != nullptr ? 1 : 0, names.c_str(), values.c_str(), s.defValue, s.defText);
    }
    for (const Preset& p : presets())
        for (const PresetValue& v : p.values) printf("preset\t%s\t%s\t%d\t%s\n", p.name, v.key, v.value, v.text ? v.text : "");
    for (const char* key : faithfulAtDefault) printf("default\t%s\n", key);
#ifdef XG_UPDATER
    printf("updater\t1\n");
#else
    printf("updater\t0\n");
#endif
    for (int a = 1; a < argc; a++) {
        const Spec* s = findSpec(argv[a]);
        printf("known\t%s\t%d\n", argv[a], s != nullptr ? 1 : 0);
    }
    fflush(stdout);
    return 0;
}
"""
# Data of skin.cpp's (not linked) a table names, as skin.cpp has it.
SKIN_DATA = re.search(r"^const char\* const menuPointerNames\[MENU_POINTER_COUNT\] = \{.*\};$",
                      (UI / "skin.cpp").read_text(encoding="utf-8"), re.M)
fx.TEMPLATES["table"] = TABLE_FX.replace("@SKIN_DATA@", SKIN_DATA.group(0) if SKIN_DATA else "#error no menuPointerNames")
fx.SOURCES["table"] = [OPTIONS, SECTIONS]
SECTION_DATA = re.search(r"^const char\* const sectionNames\[SECTION_COUNT\] = \{[^}]*\};",
                         (UI / "menu.cpp").read_text(encoding="utf-8"), re.M)
# This private helper has the same name in sections.cpp and states.cpp.
fx.TEMPLATES["mode"] = (
    "#define MODE_PROBE\n#define beginModal statesBeginModal\n"
    f'#include "{UI / "states.cpp"}"\n'
    "#undef beginModal\n"
) + fx.TEMPLATES["table"].replace(
    "@SECTION_DATA@", SECTION_DATA.group(0) if SECTION_DATA else "#error no sectionNames")
fx.SOURCES["mode"] = [OPTIONS, SECTIONS, UI / "gametext.cpp"]

WIZARD_FX = fx.COMMON + r"""
static const char* clickCombo;
static const char* clickItem;
static const char* activeCombo;
static bool applyPreset, presetPopup, reportChoices;
static const char* clickButton;
static bool reportWizard, validDisc;
static const char* fixtureRegion = "US";
static int disabledDepth, nextSection, configureCalls, closeCalls;
static std::string wizardDraw;
static int fullscreenCalls;
static char windowToken;
static SDL_Window* const fakeWindow = reinterpret_cast<SDL_Window*>(&windowToken);

namespace skin {
@SKIN_DATA@
const ImVec4 textHint{}, textError{}, textGood{};
bool beginCombo(const char* id, const char* preview, ImGuiComboFlags, float) {
    if (reportWizard) wizardDraw += std::string(id) + "|";
    bool observe = reportChoices && (!strcmp(id, "##upscale") || !strcmp(id, "##fullscreen"));
    if (observe) printf("preview\t%s\t%s\n", id, preview);
    if (!observe && (!clickCombo || strcmp(clickCombo, id))) return false;
    activeCombo = id;
    return true;
}
bool comboItem(const char* label, bool selected) {
    if (reportChoices && selected) printf("selected\t%s\t%s\n", activeCombo, label);
    return clickCombo && !strcmp(clickCombo, activeCombo) && !strcmp(clickItem, label);
}
void endCombo() { activeCombo = nullptr; }
}

ImGuiContext* GImGui;
namespace ImGui {
bool BeginTable(const char*, int, ImGuiTableFlags, const ImVec2&, float) { return true; }
ImGuiStyle& GetStyle() { return GImGui->Style; }
ImGuiIO& GetIO() { return GImGui->IO; }
ImVec2 GetContentRegionAvail() { return ImVec2(400, 300); }
ImVec2 GetCursorScreenPos() { return ImVec2(); }
ImVec2 CalcTextSize(const char*, const char*, bool, float) { return ImVec2(); }
bool OpenPopup(const char* id, ImGuiPopupFlags) {
    return presetPopup = !strcmp(id, "##presetask");
}
bool BeginPopupModal(const char* id, bool*, ImGuiWindowFlags) {
    return presetPopup && !strcmp(id, "##presetask");
}
void CloseCurrentPopup() { presetPopup = false; }
bool Button(const char* label, const ImVec2&) {
    if (const char* context = strchr(label, '\004')) label = context + 1;
    if (reportWizard) wizardDraw += std::string(label) + "|";
    if (clickButton && !disabledDepth && !strcmp(label, clickButton)) return true;
    return presetPopup && applyPreset && !strcmp(label, "Apply");
}
void BeginDisabled(bool disabled) {
    disabledDepth = (disabledDepth << 1) | disabled;
}
void EndDisabled() { disabledDepth >>= 1; }
void TextUnformatted(const char* text, const char*) {
    if (reportWizard) wizardDraw += std::string(text) + "|";
}
}
namespace menu {
SDL_Window* window() { return fakeWindow; }
void hint(const char*, ...) {}
void overrideNote(const char*) {}
void textLines(const char*) {}
void gameTextLanguageRow(const char*, const std::vector<FoundTranslation>&, bool*) {
    if (reportWizard) wizardDraw += "Game text language|";
}
void showSetupSection(int section) { nextSection = section; }
void openPreGameSettings() { ++configureCalls; }
void closeMenu() { ++closeCalls; }
}
extern "C" {
const char* gameTextOtherRegion() { return !strcmp(fixtureRegion, "US") ? "JP" : "US"; }
int cdSetupPath(const char* path, char* out, size_t size) {
    snprintf(out, size, "%s", path);
    return 1;
}
int cdVerifyPair(const char* first, const char*, const char* region, CdImageInfo* info,
                 char* why, size_t size) {
    if (!validDisc || strcmp(first, "test-disc.cue")) {
        snprintf(why, size, "Fixture disc rejected");
        return 0;
    }
    info[0].disc = 1;
    snprintf(info[0].region, sizeof info[0].region, "%s", region);
    return 1;
}
int cdSetupIsBios(const char* path) { return !strcmp(path, "test-bios.bin"); }
int kromSetBios(const char* path) {
    if (strcmp(path, "none") && !cdSetupIsBios(path)) return 0;
    settingsSet("bios", path);
    return 1;
}
const char* cdSwapPath(int disc) { return disc == 0 ? "test-disc.cue" : nullptr; }
SDL_Window* presentWindow(void) { return fakeWindow; }
SDL_WindowFlags SDLCALL SDL_GetWindowFlags(SDL_Window* window) {
    return window == fakeWindow ? SDL_WINDOW_FULLSCREEN : 0;
}
int presentSetFullscreen(int) { ++fullscreenCalls; return 1; }
}

static void reportSettings() {
    const char* upscale = settingsGet("upscale");
    printf("settings\t%s\t%d\t%d\n", upscale ? upscale : "(unset)",
           settingsInt("fullscreen", -1), fullscreenCalls);
}

static void wizardFrame(int step, const char* button) {
    clickButton = button;
    wizardDraw.clear();
    nextSection = -1;
    if (step == 0) menu::setupWizardStep1();
    else menu::setupWizardStep2();
    printf("frame\t%d\t%d\t%d\t%d\t%s\n", nextSection, configureCalls, closeCalls,
           menu::discSetupAccepted(), wizardDraw.c_str());
    clickButton = nullptr;
}

int main(int argc, char** argv) {
    GImGui = (ImGuiContext*)calloc(1, sizeof(ImGuiContext));
    GImGui->CurrentWindow = (ImGuiWindow*)calloc(1, sizeof(ImGuiWindow));
    if (argc > 1) {
        if (!strcmp(argv[1], "readback")) {
            printf("mode\t%d\n", menu::simpleSettings());
            return 0;
        }
        reportWizard = true;
        fixtureRegion = argv[2];
        bool returning = !strcmp(argv[1], "returning");
        validDisc = returning;
        menu::discSetupOpened(fixtureRegion, !returning, false);
        if (!returning) {
            // Save unrelated choices after opening a genuinely fresh profile.
            settingsSetInt("text_hold_fast", 4);
            settingsSetInt("pause_minimized", 1);
            settingsSetInt("upscale", 1);
            settingsSave();
        }
        wizardFrame(0, returning ? nullptr : argv[1]);
        if (!returning) {
            printf("mode\t%d\n", menu::simpleSettings());
            wizardFrame(0, "Next");
            validDisc = true;
            menu::discSetupCommand("setup-first", "test-disc.cue");
            wizardFrame(0, "Next");
            wizardFrame(1, "Configure");
            validDisc = false;
            wizardFrame(1, "Start Game");
            validDisc = true;
            wizardFrame(1, "Start Game");
        }
        return 0;
    }
    clickCombo = "##preset";
    clickItem = "Performance";
    menu::setupWizardStep2();

    clickCombo = clickItem = nullptr;
    applyPreset = true;
    reportChoices = true;
    printf("Performance\n");
    menu::setupWizardStep2();
    reportSettings();

    applyPreset = reportChoices = false;
    clickCombo = "##upscale";
    clickItem = "Fit to display";
    menu::setupWizardStep2();

    clickCombo = clickItem = nullptr;
    reportChoices = true;
    printf("Fit to display\n");
    menu::setupWizardStep2();
    reportSettings();
    return 0;
}
"""
fx.TEMPLATES["wizard"] = WIZARD_FX.replace("@SKIN_DATA@", SKIN_DATA.group(0) if SKIN_DATA else "#error no menuPointerNames")
fx.SOURCES["wizard"] = [OPTIONS, SECTIONS]

MENU_SIZE_FX = fx.COMMON + r"""
static const char* comboId;
static std::string clickId, clickLabel;

namespace skin {
@SIZE_DEFINITIONS@

bool beginCombo(const char* id, const char* preview, ImGuiComboFlags, float) {
    if (strcmp(id, "##menuscale") && strcmp(id, "##menufontscale")) return false;
    comboId = id;
    printf("preview\t%s\t%s\n", id, preview);
    return true;
}
bool comboItem(const char* label, bool selected) {
    if (selected) printf("selected\t%s\t%s\n", comboId, label);
    if (clickId != comboId || clickLabel != label) return false;
    printf("click\t%s\t%s\n", comboId, label);
    return true;
}
void endCombo() { comboId = nullptr; }
float valueWidth() { return 120.0f; }
int unitFor(int, int) { return 2; }
float menuUnitFor(int, int) { return 2.0f; }
}
namespace ImGui {
ImVec2 CalcTextSize(const char*, const char*, bool, float) { return ImVec2(0, 0); }
void SetNextItemWidth(float) {}
void SetItemDefaultFocus() {}
void SetScrollHereY(float) {}
}
namespace menu {
SDL_Window* window() { return nullptr; }
void hint(const char*, ...) {}
void overrideNote(const char*) {}
}
extern "C" bool SDLCALL SDL_GetWindowSizeInPixels(SDL_Window*, int* w, int* h) {
    *w = 960;
    *h = 600;
    return true;
}

static void changed(const char* stage) {
    printf("%s\t%d\t%d\n", stage, menu::opt::changed("menu_scale"), menu::opt::changed("menu_font_scale"));
}

int main(int argc, char** argv) {
    if (argc == 2) {
        changed("before");
        menu::opt::reset(argv[1]);
        changed("after");
    } else if (argc == 1 || argc == 3) {
        if (argc == 3) {
            clickId = argv[1];
            clickLabel = argv[2];
        }
        menu::menuLookRows();
    } else {
        return 2;
    }
    return 0;
}
"""
fx.SOURCES["menu-size"] = [OPTIONS, SECTIONS]


def menu_size_checks(fixtures: fx.Fixtures, work: Path, check) -> None:
    skin_source = (UI / "skin.cpp").read_text(encoding="utf-8")
    definitions = re.findall(
        r"^(?:int (?:scalePercent|fontScalePercent)\(\)|"
        r"void (?:setScalePercent|setFontScalePercent)\(int \w+\)) \{\n.*?^\}",
        skin_source, re.M | re.S,
    )
    if len(definitions) != 4:
        raise fx.Broken("expected four size getter/setter definitions in skin.cpp")
    fx.TEMPLATES["menu-size"] = MENU_SIZE_FX.replace("@SIZE_DEFINITIONS@", "\n\n".join(definitions))
    exe, _ = fixtures.build("menu-size", "menu-size")
    ini = work / "menu-size.ini"
    env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
    menu_id, font_id = "##menuscale", "##menufontscale"

    def probe(*args: str) -> list[str]:
        p = fx.run([exe, *args], 120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"menu size {args}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        return p.stdout.splitlines()

    def stored() -> tuple[str | None, str | None]:
        keys = fx.keys(ini)
        return keys.get("menu_scale"), keys.get("menu_font_scale")

    original = b"# Custom menu sizes\nmenu_scale=137\nmenu_font_scale=113\n"
    ini.write_bytes(original)
    lines = probe()
    check(lines == [f"preview\t{menu_id}\t137%", f"preview\t{font_id}\t113%"],
          "Menu sizes idle: exact custom previews and no selected items", repr(lines))
    check(ini.is_file() and ini.read_bytes() == original, "Menu sizes idle: original INI bytes")

    for combo, label, expected in ((menu_id, "140%", ("140", "113")), (font_id, "120%", ("140", "120"))):
        lines = probe(combo, label)
        clicks = [line for line in lines if line.startswith("click\t")]
        actual = (clicks, stored())
        check(actual == ([f"click\t{combo}\t{label}"], expected),
              f"Menu sizes: {combo} selects {label} and saves its own setting", repr(actual))

    lines = probe()
    check(lines == [
        f"preview\t{menu_id}\t140%", f"selected\t{menu_id}\t140%",
        f"preview\t{font_id}\t120%", f"selected\t{font_id}\t120%",
    ], "Menu sizes reload: saved previews and selected items in a fresh process", repr(lines))

    for key, expected, changed in (("menu_scale", ("100", "120"), "0\t1"),
                                   ("menu_font_scale", ("140", "100"), "1\t0")):
        ini.write_bytes(b"menu_scale=140\nmenu_font_scale=120\n")
        actual = (probe(key), stored())
        check(actual == (["before\t1\t1", f"after\t{changed}"], expected),
              f"Menu sizes restore: {key} resets its value and clears its changed status", repr(actual))


OWN = {OPTIONS.name, SECTIONS.name}
MOVIES = UI / "movies.cpp"
LITERAL_ROW = ('opt::specRow("movie_replacements")', 'opt::row("Pack movies", "movie_replacements")')

MUTANTS = [
    ("missing-key", OPTIONS, 'add("dialogue_backlog", N_("Dialogue backlog")',
     'add("dialogue_backlog_gone", N_("Dialogue backlog")', "keys: every key a row of sections.cpp or options.cpp names"),
    ("literal-label", SECTIONS, '    opt::specRow("dialogue_backlog");\n',
     '    if (row("Backlog", "dialogue_backlog")) {}\n', "labels: every row that names a key"),
    ("drifted-names", SECTIONS, '        int nc = opt::valueChoice("upscale_color", c);\n',
     '        static const char* const own[] = {"True colour", "15-bit", "15-bit fine", "Raw eight-bit"};\n'
     '        int nc = choice("##upcolor", own, 4, c);\n', "names: every drop-down entry"),
    ("preset-typo", OPTIONS, '    {"engine", ENGINE_ORIGINAL, nullptr},', '    {"engine", 7, nullptr},',
     "presets: every key a built-in preset sets"),
]


# ---- the other files' rows: their literal keys ---------------------------------------------------

# Each row function of options.h: the arguments (from 1) that name keys.
ROW_KEYS = {"row": (2,), "specRow": (1,), "settingRow": (1, 2)}


class Call:
    """An opt::row(), opt::specRow() or opt::settingRow() call of a file other than options.cpp and sections.cpp:
    its literal label (row's first argument; None when it has no literal) and its keys, in order."""

    def __init__(self, file: str, kind: str, label: str | None, keys: list[str], updater: bool):
        self.file, self.kind, self.label, self.keys, self.updater = file, kind, label, keys, updater


def other_row_keys(texts: dict[str, str] | None = None) -> tuple[dict[str, list[str]], list[str], list[Call]]:
    """key -> where, for every literal key an opt::row(), opt::specRow() or opt::settingRow() call of port/src/ui
    names outside options.cpp and sections.cpp (an argument naming a string constant or a table of strings of its
    file counts as its strings); the calls whose keys are computed (not read here); and every call with its label
    and keys. texts: a file's text instead of the one on disk (by its name), for the controls."""
    keys: dict[str, list[str]] = {}
    computed: list[str] = []
    calls: list[Call] = []
    for path in sorted(UI.glob("*.cpp")):
        if path.name in OWN:
            continue
        text = (texts or {}).get(path.name) or path.read_text(encoding="utf-8")
        # A file built only with the updater (updates.cpp): its whole text under #ifdef XG_UPDATER.
        updater = re.search(r"^#ifdef XG_UPDATER\b", text.split("#include", 1)[0], re.M) is not None
        toks = list(l10n.tokens(text))
        tables = l10n.arrays(toks)
        consts = dict(re.findall(r'const char (\w+)\[\] = "([^"]*)";', text))
        for k in range(len(toks) - 4):
            if (toks[k] != ("id", "opt") or toks[k + 3][0] != "id" or toks[k + 3][1] not in ROW_KEYS
                    or toks[k + 4] != ("p", "(")):
                continue
            fn = toks[k + 3][1]
            depth, arg, j, begin, spans = 0, 1, k + 5, k + 5, []
            while j < len(toks):
                kind, v = toks[j]
                if kind == "p" and v in "([{":
                    depth += 1
                elif kind == "p" and v in ")]}":
                    if depth == 0:
                        break
                    depth -= 1
                elif kind == "p" and v == "," and depth == 0:
                    spans.append((arg, begin, j))
                    arg, begin = arg + 1, j + 1
                j += 1
            spans.append((arg, begin, j))
            label, named = None, []
            for n, a, b in spans:
                if fn == "row" and n == 1:
                    label = next((t[1] for t in toks[a:b] if t[0] == "str"), None)
                if n not in ROW_KEYS[fn] or a >= b:
                    continue
                found = []
                for t in toks[a:b]:
                    if t[0] == "str":
                        found += t[1].split()
                    elif t[0] == "id" and t[1] in consts:
                        found += consts[t[1]].split()
                    elif t[0] == "id" and t[1] in tables:
                        for s in l10n.array_at(tables, t[1], a):
                            found += s.split()
                if found:
                    named += found
                    for key in found:
                        keys.setdefault(key, []).append(path.name)
                elif not (b == a + 1 and toks[a] == ("id", "nullptr")):
                    computed.append(f"{path.name}: {' '.join(str(t[1]) for t in toks[a:b])}")
            calls.append(Call(path.name, fn, label, named, updater))
    return keys, computed, calls


# ---- the fixture's records -----------------------------------------------------------------------

class Records:
    def __init__(self, out: str):
        self.rows, self.specs, self.presets, self.defaults, self.known = [], {}, [], [], {}
        self.updater = False
        self.hold = []
        self.wait_preview, self.wait_selected, self.wait_requests = [], [], []
        self.audio_draw = []
        for line in out.splitlines():
            f = line.split("\t")
            if f[0] in ("audio-slider", "audio-apply", "audio-after"):
                self.audio_draw.append(f)
            if f[0] == "row" and len(f) == 7:
                self.rows.append({"section": f[1], "submenu": f[2], "group": f[3], "label": f[4], "keys": f[5].split(),
                                  "items": [i for i in f[6].split("|") if i]})
            elif f[0] == "spec" and len(f) == 10:
                names = f[6].split("|") if f[6] else []
                self.specs[f[1]] = {"tracked": f[2] == "1", "label": f[3], "text": f[4] == "1", "def": f[5] == "1",
                                    "names": names, "values": f[7].split("|") if names else [], "default": f[8],
                                    "defText": f[9]}
            elif f[0] == "preset" and len(f) == 5:
                self.presets.append({"preset": f[1], "key": f[2], "value": f[3], "text": f[4]})
            elif f[0] == "default" and len(f) == 2:
                self.defaults.append(f[1])
            elif f[0] == "known" and len(f) == 3:
                self.known[f[1]] = f[2] == "1"
            elif f[0] == "updater" and len(f) == 2:
                self.updater = f[1] == "1"
            elif f[0] == "hold" and len(f) == 5:
                self.hold = f[1:]
            elif f[0] == "wait-preview" and len(f) == 2:
                self.wait_preview.append(f[1])
            elif f[0] == "wait-selected" and len(f) == 2:
                self.wait_selected.append(f[1])
            elif f[0] == "wait-request" and len(f) == 2:
                self.wait_requests.append(int(f[1]))


def other_label_check(rec: Records, calls: list[Call], check) -> None:
    """labels, in the other files: an opt::row() naming keys is a row of several settings under a label none of
    theirs."""
    rows = [c for c in calls if c.kind == "row" and c.keys]
    bad = [f"{c.file}: row({c.label!r}, {' '.join(c.keys)!r})" for c in rows
           if len(c.keys) == 1 or c.label is None or rec.specs.get(c.keys[0], {}).get("label") == c.label]
    check(not bad and len(calls) >= 30,
          f"labels: in the other files every opt::row() that names keys names several settings under a label of "
          f"its own ({len(rows)} such rows among {len(calls)} row calls); a row of one setting takes its label from "
          f"the table (opt::specRow, opt::settingRow)", "; ".join(bad))


HOLD_CHOICES = [("Off", "0"), *((f"{rate}x", str(rate)) for rate in range(2, 9)), ("Instant", "1")]


def checks(rec: Records, others: dict[str, list[str]], calls: list[Call], check) -> None:
    keyed = [r for r in rec.rows if r["keys"]]
    missing = sorted({k for r in keyed for k in r["keys"] if k not in rec.specs})
    check(len(keyed) >= 150 and not missing,
          f"keys: every key a row of sections.cpp or options.cpp names is in the table ({len(keyed)} rows with keys "
          f"among {len(rec.rows)} indexed)", f"missing: {missing}")
    missing = sorted(k for k in others if not rec.known.get(k))
    check(len(others) >= 20 and not missing,
          f"keys: every literal key a row of the menu's other files names is in the table ({len(others)} keys)",
          "; ".join(f"{k} ({', '.join(sorted(set(others[k])))})" for k in missing))

    bad = []
    for p in rec.presets:
        s = rec.specs.get(p["key"])
        if s is None or not s["tracked"]:
            bad.append(f"{p['preset']}: {p['key']} (not a tracked setting)")
        elif s["names"] and not s["text"] and p["value"] not in s["values"]:
            bad.append(f"{p['preset']}: {p['key']}={p['value']} (names {s['values']})")
    for key in rec.defaults:
        s = rec.specs.get(key)
        if s is None or not s["tracked"] or s["def"]:
            bad.append(f"Faithful's default: {key} (not a tracked setting with a fixed default)")
    check(len(rec.presets) >= 300 and not bad,
          f"presets: every key a built-in preset sets is a tracked setting of the table, and its value one the "
          f"setting names ({len(rec.presets)} values, {len(rec.defaults)} defaults)", "; ".join(bad))

    wrong = [f"{r['label']!r} names {r['keys'][0]}, labelled {rec.specs[r['keys'][0]]['label']!r} in the table"
             for r in keyed if r["keys"][0] in rec.specs and rec.specs[r["keys"][0]]["label"] != r["label"]]
    check(not wrong, f"labels: every row that names a key carries its first key's label in the table "
                     f"({len(keyed)} rows)", "; ".join(wrong))
    other_label_check(rec, calls, check)

    listed = [r for r in keyed if r["items"]]
    drift = []
    for r in listed:
        allowed = {n for k in r["keys"] if k in rec.specs for n in rec.specs[k]["names"]}
        drift += [f"{r['label']}: {i!r}" for i in r["items"] if i not in allowed]
    check(len(listed) >= 60 and not drift,
          f"names: every drop-down entry under a setting's row is a value name of the row's settings "
          f"({len(listed)} rows, {sum(len(r['items']) for r in listed)} entries)", "; ".join(drift))
    drawn = [c for c in calls if c.kind == "specRow" and (rec.updater or not c.updater)]
    bad = []
    for c in drawn:  # (each key a ?: may name)
        for key in c.keys or ["(computed)"]:
            s = rec.specs.get(key)
            if s is None or not s["tracked"] or s["text"] or not s["names"]:
                bad.append(f"{c.file}: specRow({key})")
    check(len(drawn) >= 10 and not bad,
          f"names: every key an opt::specRow() of the other files names is a tracked setting with value names "
          f"({len(drawn)} rows{'' if rec.updater else '; not updates.cpp, which a build without the updater lacks'})",
          "; ".join(bad))
    movie = rec.specs.get("present_movie_shader", {})
    check(movie.get("values") == ["same", "none", "builtin:movie-smooth.slangp"] and len(movie.get("names", [])) == 3,
          "names: the movie shader's names are of same, none and builtin:movie-smooth.slangp, in that order "
          "(shaders.cpp's list)", str(movie))

    hold = rec.specs.get("text_hold_fast", {})
    hold_rows = [r for r in keyed if r["keys"] == ["text_hold_fast"]]
    hold_names, hold_values = map(list, zip(*HOLD_CHOICES))
    check(hold.get("tracked") and not hold.get("text") and not hold.get("def") and hold.get("default") == "0"
          and hold.get("names") == hold_names and hold.get("values") == hold_values
          and len(hold_rows) == 1 and hold_rows[0]["group"] == "Text" and hold_rows[0]["items"] == hold_names
          and rec.hold == ["Off", "Off", "0", ""],
          "hold dropdown: ordered F1 choices, stored values and Off default", str((hold, hold_rows, rec.hold)))
    hold_presets = {p["preset"]: p["value"] for p in rec.presets if p["key"] == "text_hold_fast"}
    check(hold_presets == {"Faithful": "0", "Enhanced (Normal Mode)": "0", "Enhanced (Hard Mode)": "0",
                           "Enhanced (Normal Mode, Undub)": "0", "Enhanced (Hard Mode, Undub)": "0"},
          "hold dropdown: Faithful and Enhanced presets keep Off", str(hold_presets))

    bad = []
    for key, s in rec.specs.items():
        if s["tracked"] and not s["label"]:
            bad.append(f"{key}: no label")
        if s["tracked"] and s["names"] and not s["text"] and not s["def"] and s["default"] not in s["values"]:
            bad.append(f"{key}: default {s['default']} not among {s['values']}")
    check(len(rec.specs) >= 150 and not bad,
          f"table: every tracked setting has a label, and a named one's default is one of its values "
          f"({len(rec.specs)} entries, {sum(1 for s in rec.specs.values() if not s['tracked'])} named only)",
          "; ".join(bad))


def audio_checks(rec: Records, check) -> None:
    rows = [r for r in rec.rows if r["section"] == "Audio"]
    for r in rows:
        route = "/".join(part for part in ("Audio", r["submenu"]) if part)
        print(f"      {route} > {r['label']} ({', '.join(r['keys']) or 'no setting key'})")

    ceiling = [r["submenu"] for r in rows if "audio_latency_max" in r["keys"]]
    check(ceiling == [""], "Audio index: Latency ceiling appears exactly once at the root", repr(ceiling))
    output = [r["submenu"] for r in rows if r["label"] == "Output"]
    check(output == [""], "Audio index: Output appears exactly once at the root", repr(output))
    japanese_keys = {"japanese_battle_voices", "japanese_cutscene_audio", "japanese_disc1", "japanese_disc2"}
    japanese = sorted((key, r["submenu"]) for r in rows for key in r["keys"] if key in japanese_keys)
    check(japanese == sorted((key, "japanese") for key in japanese_keys),
          "Audio index: all four Japanese audio rows appear once under Japanese audio", repr(japanese))


def controls_checks(rec: Records, check) -> None:
    rows = [r for r in rec.rows if r["section"] == "Controls"]
    mouse = [
        ("menu_mouse", "Mouse in F1 menu"),
        ("menu_pointer", "Mouse pointer"),
        ("mouse_game", "Mouse in the game"),
        ("mouse_point", "Click menu entries"),
        ("mouse_target", "Click battle targets"),
        ("mouse_camera", "Drag to turn camera"),
    ]
    moved = [r for r in rows if r["group"] == "Mouse" or any(
        key in r["keys"] or label == r["label"] for key, label in mouse)]
    identities = [(tuple(r["keys"]), r["label"]) for r in rows]
    check(len(identities) == len(set(identities)), "Controls index: no duplicate rows", repr(identities))
    check([(r["keys"], r["label"]) for r in moved] == [([key], label) for key, label in mouse],
          "Controls index: same six Mouse rows and keys in order", repr(moved))
    routes = [(r["submenu"], r["group"]) for r in moved]
    check(routes == [("", "Mouse")] * len(mouse),
          "Controls index: all six Mouse rows are directly under Controls > Mouse", repr(routes))
    neighbors = [(r["submenu"], r["group"], r["label"], " ".join(r["keys"]))
                 for r in rows if r not in moved]
    check(neighbors == [
        ("", "Controller", "JP controls (US)", "jp_controls_us"),
        ("", "Controller", "US controls (JP)", "us_controls_jp"),
        ("", "Controller", "Auto-run", "auto_run"),
        ("", "Controller", "Controller profile", ""),
        ("", "Controller", "Background input", "pad_background"),
        ("", "Controller", "Left stick as D-pad", "pad_stick_dpad"),
        ("", "Controller", "Stick dead zone", "pad_stick_deadzone"),
        ("", "Vibration", "Vibration", "vibration"),
        ("", "Vibration", "Vibration strength", "vibration_strength"),
        ("touch", "Touch pad", "Touch pad", "touch_pad"),
        ("touch", "Touch pad", "Layout", "touch_pad_layout"),
        ("touch", "Touch pad", "Touch opacity", "touch_pad_opacity"),
        ("touch", "Touch pad", "Touch size", "touch_pad_size"),
    ], "Controls index: neighboring rows keep their membership and routes", repr(neighbors))


def no_disc_hotkeys_checks(exe: Path, work: Path, check) -> None:
    env = {"XG_SETTINGS": str(work / "no-disc-hotkeys.ini"), "PATH": "/usr/bin:/bin"}
    p = fx.run([exe, "--no-disc-hotkeys"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"no-disc Hotkeys probe: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = p.stdout.splitlines()
    for layout, (case, choose, back) in enumerate((
        ("English fallback", "Back/Enter", "Circle/Esc/Start"),
        ("localized pad labels", "Bouton retour/Enter", "Rond/Esc/Bouton démarrer"),
        ("native glyphs", "O/Enter", "X/Esc/>"),
        ("no controller", "Enter", "Esc"),
    )):
        observed = [line for line in lines if line.startswith(f"{layout}\t")]
        check(observed == [
            f"{layout}\tback; from the list, leave this menu\t{back}",
            f"{layout}\tchoose\t{choose}",
        ], f"No-disc Hotkeys {case}: choose and back bindings", repr(observed))


def subtitle_checks(exe: Path, work: Path, check) -> None:
    ini = work / "subtitle-source.ini"
    original = (
        b"# Saved subtitle video source\n"
        b"cutscene_subtitles=0\nmovie_video=image\nmovie_image1=saved-one\nmovie_image2=saved-two\n"
    )
    ini.write_bytes(original)
    env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
    p = fx.run([exe], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"subtitle source probe: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = p.stdout.splitlines()
    for comparison, case, label in (
        (0, "unavailable saved source", "Off"),
        (1, "eligible saved source", "Saved translation (in the picture)"),
    ):
        observed = lines[3 * comparison:3 * comparison + 3]
        check(observed == [
            f"subtitles\t{comparison}\t{label}\t{label}",
            "settings\t0\timage\tsaved-one\tsaved-two",
            "writes\t0\t0\t0\t0",
        ], f"Subtitles {case}: preview and selection, unchanged settings and INI, no setter calls",
            repr(observed))
    check(ini.is_file() and ini.read_bytes() == original, "Subtitles: original INI bytes after both draws")


def wizard_render_scale_checks(fixtures: fx.Fixtures, work: Path, ver: str, check) -> None:
    hires = ROOT / "port/src/gpu/hires.c"
    cmd, _ = fx.statement(fixtures.build_dir, "platform", hires)
    obj = work / "hires.c.o"
    fixtures.compile(cmd, hires, obj)
    exe, _ = fixtures.build("wizard", "wizard", extra_objects=(obj,))
    ini = work / "wizard.ini"
    ini.write_text("upscale=1\nfullscreen=1\n", encoding="utf-8")
    env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
    p = fx.run([exe], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"setup wizard probe: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = p.stdout.splitlines()
    for offset, phase, label, value in (
        (0, "Performance", "2x", "2"),
        (6, "Fit to display", "Fit to display", "fit"),
    ):
        observed = lines[offset:offset + 6]
        check(observed == [
            phase,
            "preview\t##fullscreen\tOn",
            "selected\t##fullscreen\tOn",
            f"preview\t##upscale\t{label}",
            f"selected\t##upscale\t{label}",
            f"settings\t{value}\t1\t0",
        ], f"Setup wizard {phase}: {label} preview and selection, fullscreen On, zero fullscreen calls",
              repr(observed))
    stored = fx.keys(ini)
    check((stored.get("upscale"), stored.get("fullscreen")) == ("fit", "1"),
          "Setup wizard: INI persists upscale=fit and fullscreen=1", repr(stored))
    wizard_mode_checks(exe, work, ver, check)


def wizard_mode_checks(exe: Path, work: Path, ver: str, check) -> None:
    def run(ini, action):
        p = fx.run([exe, action, ver.upper()], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard {action}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        frames = [(fields[1:5], set(fields[5].split("|"))) for fields in lines if fields[0] == "frame"]
        modes = [fields[1] for fields in lines if fields[0] == "mode"]
        return frames, modes

    common = {"Disc folder", "Starting disc", "BIOS folder", "BIOS", "##ui_language", "Game text language", "Next"}
    advanced_rows = {"##movie-language", "##control_scheme", "##setup_wizard_menu_on_startup"}
    for choice in ("Simple", "Advanced"):
        simple = choice == "Simple"
        ini = work / f"wizard-{choice}.ini"
        frames, modes = run(ini, choice)
        intro, invalid, valid, options, rejected, accepted = frames
        check(intro[0][0] == "0" and {"Simple", "Advanced"} <= intro[1] and not common & intro[1],
              f"Wizard {choice}: offers both modes before disc and language options", repr(intro))
        check(invalid[0][0] == "-1" and valid[0][0] == "1" and common <= valid[1] and
              (not advanced_rows & valid[1] if simple else advanced_rows <= valid[1]),
              f"Wizard {choice}: disc validation gates Next and the language and BIOS rows remain", repr(frames[1:3]))
        check({"##preset", "##fullscreen", "##upscale", "Start Game"} <= options[1] and
              ("Configure" in options[1], "Save preset" in options[1], options[0][1]) ==
              (not simple, not simple, "0" if simple else "1"),
              f"Wizard {choice}: preset, fullscreen and scale with mode-specific shortcuts", repr(options))
        check(rejected[0][2:] == ["0", "0"] and accepted[0][2:] == ["1", "1"],
              f"Wizard {choice}: rejected disc blocks Start and verified disc completes", repr(frames[-2:]))
        stored = fx.keys(ini)
        expected = ["1" if simple else "0"]
        check(modes == expected and run(ini, "readback")[1] == expected and
              {key: stored.get(key) for key in ("menu_mode", "text_hold_fast", "pause_minimized", "upscale")} ==
              {"menu_mode": choice.lower(), "text_hold_fast": "4", "pause_minimized": "1", "upscale": "1"},
              f"Wizard {choice}: F1 preference survives reload with other settings intact", repr(stored))
    for case, saved in (
        ("legacy disc and BIOS", "disc=test-disc.cue\nbios=test-bios.bin\n"),
        ("legacy settings only", "pause_minimized=1\n"),
        ("Advanced", "menu_mode=advanced\n"),
        ("Simple", "menu_mode=simple\n"),
    ):
        ini = work / "wizard-returning.ini"
        ini.write_text(saved, encoding="utf-8")
        frames, _ = run(ini, "returning")
        check(common <= frames[0][1] and not {"Simple", "Advanced"} & frames[0][1],
              f"Wizard returning player ({case}): opens directly to setup", repr(frames))


def mode_checks(exe: Path, work: Path, check) -> None:
    ini = work / "mode.ini"
    advanced_setting = {"text_hold_fast": "4", "pause_minimized": "1"}
    ini.write_text("text_hold_fast=4\npause_minimized=1\n", encoding="utf-8")
    simple_routes = {
        ("", "Fullscreen", "fullscreen"), ("", "Resolution", "upscale"),
        ("", "Game text language", "text_dialogue text_battle text_menus text_names"),
        ("", "Preset", ""), ("", "Settings mode", ""),
        ("discs", "Current disc", ""), ("discs", "Other disc", "disc2"),
    }
    retained_sections = {"Save states", "Memory cards", "Extras"}
    full_routes = None
    advanced_panes = None

    def probe(case, click, before, after, stored):
        nonlocal full_routes, advanced_panes
        env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
        with folder_lock(work.parent, "options table mode probe"):
            p = fx.run([exe, str(click)], 120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"{exe.parent.name}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        rows = {line[0]: line[1:] for line in lines}
        if case == "default":
            focus = [line[1:] for line in lines if line[0] == "row_focus"]
            heading = rows.get("camera_heading")
            check(heading == ["2", "1", "1"] and focus == [["0", "camera_invert_y"]],
                  "Search heading activation requests focus once for camera_invert_y only",
                  repr((heading, focus)))
        routes = [tuple(line[2:]) for line in lines if line[0] == "route"]
        sections = {line[1] for line in lines if line[0] == "section"}
        controls = {line[1] for line in lines if line[0] == "control"}
        old, new = str(int(before)), str(int(after))
        check(rows.get("before") == [old, str(int(not before))] and
              rows.get("switch") == ["Simple" if before else "Advanced", new, str(int(click == -1 and not before))]
              and fx.keys(ini) == (advanced_setting | ({} if stored is None else {"menu_mode": stored})),
              f"mode {case}: dropdown, saved preference, pending jump and preserved settings",
              str((rows.get("before"), rows.get("switch"), fx.keys(ini))))
        if after:
            check(len(routes) == len(simple_routes) and set(routes) == simple_routes
                  and sections - retained_sections == {"Display", "Language & text", "System", "Search", "Presets"}
                  and rows.get("disc_pane") == ["2"]
                  and controls == {"##fullscreen", "##upscale", "##game-language", "##preset"},
                  f"mode {case}: Simple index, pane controls and section navigation", str((routes, sections, controls,
                                                                                          rows.get("disc_pane"))))
        else:
            if full_routes is None:
                full_routes = routes
            check(routes == full_routes and len(routes) > 190 and len(sections) == 16
                  and ("advanced", "Pause when minimised", "pause_minimized") in routes
                  and ("", "Settings mode", "") in routes,
                  f"mode {case}: Advanced registration and section navigation", str((len(routes), sections)))
        panes = {}
        for line in lines:
            if line[0] == "pane":
                context, name, visible_pane = line[1:]
                pane = panes[context, name] = [visible_pane]
            elif line[0] in ("pane_text", "pane_end"):
                pane.append(line[1])
        if advanced_panes is None:
            advanced_panes = panes
        check(sections >= retained_sections and panes == advanced_panes
              and "New save" in panes.get(("running", "Save states"), [])
              and "Card in" in panes.get(("running", "Memory cards"), [])
              and panes.get(("running", "Extras")) == ["1", "1"],
              f"mode {case}: retained gameplay panes and section navigation", repr(panes))
        check("Save states" in panes.get(("restricted", "Save states"), [])
              and "New save" not in panes.get(("restricted", "Save states"), [])
              and "Default image disabled=0" in panes.get(("running", "Memory cards"), [])
              and "Default image disabled=1" in panes.get(("restricted", "Memory cards"), [])
              and all(panes.get(("no disc", name)) == ["1", message, "0"] for name, message in (
                  ("Save states", "Save states become available once the game is running."),
                  ("Memory cards", "Memory cards become available once a disc image is selected."),
                  ("Extras", "Extras become available once a disc image is selected."))),
              f"mode {case}: retained pane availability guards", repr(panes))
        visible = "0" if after else "1"
        check(rows.get("text_search") == [visible, visible] and rows.get("system_search") == [visible, visible]
              and rows.get("disc_search") == ["1", "1"]
              and rows.get("stale_submenu") == (["0", "Simple"] if after else ["1", ""])
              and rows.get("stale_section") == [visible, visible],
              f"mode {case}: Search destinations and stale routes",
              str({k: v for k, v in rows.items() if k.endswith("_search") or k.startswith("stale_")}))

    probe("default", -1, False, False, None)
    probe("select Simple", 0, False, True, "simple")
    probe("reload Simple", -1, True, True, "simple")
    probe("select Advanced", 1, True, False, "advanced")
    probe("reload Advanced", -1, False, False, "advanced")
    ini.write_text("text_hold_fast=4\npause_minimized=1\nmenu_mode=future\n", encoding="utf-8")
    probe("unrecognized preference", -1, False, False, "future")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ver", choices=("us", "jp"), default="us")
    ap.add_argument("--build", help="a configured build of that version (default build/pc/gates[-jp])")
    ap.add_argument("--menu-size-only", action="store_true", help="run only the menu and font size probe")
    ap.add_argument("--keep", action="store_true", help="keep <build>/options-table (the fixtures, for a debugger)")
    args = ap.parse_args()
    build_dir = Path(args.build).resolve() if args.build else ROOT / "build/pc" / ("gates" if args.ver == "us" else "gates-jp")
    failed: list[str] = []

    def check(ok: bool, what: str, detail: str = "") -> None:
        print(f"ok    {what}" if ok else f"FAIL  {what}" + (f"\n      {detail.strip()[:3000]}" if detail.strip() else ""))
        if not ok:
            failed.append(what)

    def result() -> int:
        print(f"options table ({args.ver}): " + ("passed" if not failed else f"{len(failed)} FAILED"))
        return 1 if failed else 0

    work = build_dir / "options-table"
    shutil.rmtree(work, ignore_errors=True)
    try:
        if platform.machine() not in ("x86_64", "AMD64"):
            raise fx.Broken("the generated stubs are x86-64 assembly")
        cache = (build_dir / "CMakeCache.txt").read_text() if (build_dir / "CMakeCache.txt").is_file() else ""
        if re.search(rf"^XG_VERSION:\w+={args.ver.upper()}$", cache, re.M) is None:
            raise fx.Broken(f"{build_dir} is not a configured {args.ver.upper()} build")
        work.mkdir(parents=True)
        with folder_lock(build_dir, "options table"):
            p = fx.run(["cmake", "--build", build_dir, "--target", "ui_buildinfo"], 900)
        if p.returncode != 0:
            raise fx.Broken(f"building ui_buildinfo in {build_dir} failed:\n{(p.stdout + p.stderr)[-2000:]}")
        fixtures = fx.Fixtures(build_dir, work)
        menu_size_checks(fixtures, work, check)
        if args.menu_size_only:
            return result()

        others, computed, calls = other_row_keys()
        print(f"      the other files' rows: {len(others)} literal keys; computed (not read here): "
              + ("; ".join(computed) if computed else "none"))

        def records(exe: Path, ini: str = "table.ini", *probe: str) -> Records:
            env = {"XG_SETTINGS": str(work / ini), "PATH": "/usr/bin:/bin"}
            args = probe or sorted(others)
            p = fx.run([exe, *args], 120, env=env)
            if p.returncode != 0:
                raise fx.Broken(f"{exe.parent.name}: exit {p.returncode}\n{p.stdout[-800:]}{p.stderr[-800:]}")
            return Records(p.stdout)

        exe, n = fixtures.build("table", "table")
        print(f"      table fixture: production options.cpp and sections.cpp, {n} generated stubs")
        rec = records(exe)
        checks(rec, others, calls, check)
        audio_checks(rec, check)
        controls_checks(rec, check)
        ini = "audio-ceiling.ini"
        (work / ini).write_text("audio_latency=63\naudio_latency_max=187\n", encoding="utf-8")
        audio_draw = records(exe, ini, "--audio-ceiling").audio_draw
        slider = ["audio-slider", "Latency ceiling", "##latency_max", "187", "40", "500", "%d ms"]
        check(audio_draw[:2] == [slider, ["audio-after", "187", "63"]],
              "Audio ceiling idle: slider value, bounds and format, unchanged settings and no apply",
              repr(audio_draw))
        check(audio_draw[2:] == [slider, ["audio-apply", "233", "63"], ["audio-after", "233", "63"]],
              "Audio ceiling edit: apply once with ceiling 233 and base 63, retained after drawing",
              repr(audio_draw))
        mode_exe, _ = fixtures.build("mode", "mode")
        no_disc_hotkeys_checks(mode_exe, work, check)
        mode_checks(mode_exe, work, check)
        subtitle_checks(mode_exe, work, check)
        wizard_render_scale_checks(fixtures, work, args.ver, check)
        source = SECTIONS.read_text(encoding="utf-8")
        retained = "section == SEARCH || section == PRESETS || simpleGameplayPane(section);"
        if source.count(retained) != 1:
            check(False, "control old-simple-filter: its line is present once")
        else:
            copy = work / "old-simple-filter-sections.cpp"
            copy.write_text(source.replace(retained, "section == SEARCH || section == PRESETS;"), encoding="utf-8")
            old_exe, _ = fixtures.build("mode", "old-simple-filter", {SECTIONS: copy})
            missed = []
            mode_checks(old_exe, work, lambda ok, what, detail="": None if ok else missed.append(what))
            check(set(missed) == {
                f"mode {case}: {assertion}"
                for case in ("select Simple", "reload Simple")
                for assertion in ("retained gameplay panes and section navigation", "retained pane availability guards")
            }, "control old-simple-filter: only retained Simple panes and availability checks fail", "; ".join(missed))
        old = '    return mode && !strcmp(mode, "simple");'
        if source.count(old) != 1:
            check(False, "control always-advanced: its line is present once")
        else:
            copy = work / "always-advanced-sections.cpp"
            copy.write_text(source.replace(old, "    return false;"), encoding="utf-8")
            old_exe, _ = fixtures.build("mode", "always-advanced", {SECTIONS: copy})
            missed = []
            mode_checks(old_exe, work, lambda ok, what, detail="": None if ok else missed.append(what))
            check(all(any(m.startswith(prefix) for m in missed) for prefix in (
                "mode select Simple: dropdown", "mode reload Simple: Simple index",
                "mode reload Simple: Search destinations")), "control always-advanced: old behavior fails mode checks",
                "; ".join(missed))
        ini = "hold.ini"
        (work / ini).write_text("text_hold_fast=1\n", encoding="utf-8")
        previous = ("Instant", "1")
        for index, (label, value) in enumerate(HOLD_CHOICES):
            written = records(exe, ini, "--hold", str(index)).hold
            reloaded = records(exe, ini).hold
            check(written == [previous[0], previous[0], value, value] and reloaded == [label, label, value, value],
                  f"hold dropdown: {previous[0]} selects {label}, writes {value} and reloads",
                  f"write: {written}; reload: {reloaded}")
            previous = (label, value)
        waits = [("sleep", "Sleep between frames"), ("spin", "Spin (steady clock)")]
        for index, (value, label) in enumerate(waits):
            target = 1 - index
            new_value, new_label = waits[target]
            for case, click, requests, stored in (("idle", -1, [], value),
                                                  ("change", target, [target], new_value)):
                ini = f"vsync-{value}-{case}.ini"
                (work / ini).write_text(f"vsync_wait={value}\n", encoding="utf-8")
                observed = records(exe, ini, "--vsync-wait", str(click))
                actual = (observed.wait_preview, observed.wait_selected, observed.wait_requests, fx.keys(work / ini))
                check(actual == ([label], [label], requests, {"vsync_wait": stored}),
                      f"VSync wait {value} {case}: preview, selected item, setter requests and saved value",
                      repr(actual))
            reloaded = records(exe, ini, "--vsync-wait", "-1")
            actual = (reloaded.wait_preview, reloaded.wait_selected, reloaded.wait_requests, fx.keys(work / ini))
            check(actual == ([new_label], [new_label], [], {"vsync_wait": new_value}),
                  f"VSync wait {value} to {new_value}: fresh process reloads the saved choice", repr(actual))
        text = OPTIONS.read_text(encoding="utf-8")
        begin, clear = text.find('ImGui::Begin("##settings index"'), text.find("PushStyleVar(ImGuiStyleVar_Alpha, 0.0f)")
        check(0 <= begin < clear, "index: the Search page's index window is begun before it turns transparent "
                                  "(its rows' tables open, their descriptions reach the index)",
              f"Begin at {begin}, the transparency at {clear}")

        # The other files' control: read from a changed copy's text, checked against this build's table.
        text = MOVIES.read_text(encoding="utf-8")
        if text.count(LITERAL_ROW[0]) != 1:
            check(False, f"control literal-row: its line is in {MOVIES.relative_to(ROOT)} once")
        else:
            _, _, changed = other_row_keys({MOVIES.name: text.replace(*LITERAL_ROW)})
            missed: list[str] = []
            other_label_check(rec, changed, lambda ok, what, detail="": None if ok else missed.append(what))
            check(bool(missed), "control literal-row: movies.cpp's Pack movies row as opt::row(\"Pack movies\", "
                                "\"movie_replacements\") fails labels in the other files", "")

        for name, path, old, new, must in MUTANTS:
            text = path.read_text()
            if text.count(old) != 1:
                check(False, f"control {name}: its line is in {path.relative_to(ROOT)} once")
                continue
            try:
                copy = work / f"{name}-{path.name}"
                copy.write_text(text.replace(old, new))
                exe, _ = fixtures.build("table", name, {path: copy})
                missed: list[str] = []
                checks(records(exe), others, calls, lambda ok, what, detail="": None if ok else missed.append(what))
                hit = [m for m in missed if m.startswith(must)]
                check(bool(hit), f"control {name}: built, ran to the end and failed {len(missed)} check(s), among "
                                 f"them: {hit[0] if hit else must + ' (NOT failed)'}", "; ".join(missed))
            except fx.Broken as e:
                check(False, f"control {name}: the changed copy builds and runs to the end (a break is not a catch)",
                      str(e))
    except fx.Broken as e:
        check(False, "the fixture builds and runs", str(e))
    finally:
        if not args.keep:
            shutil.rmtree(work, ignore_errors=True)

    return result()


if __name__ == "__main__":
    sys.exit(main())
