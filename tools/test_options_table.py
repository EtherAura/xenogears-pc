#!/usr/bin/env python3
"""The F1 menu's options table (port/src/ui/options.cpp) as an option's one definition (xg-89ft.46):
every key a row names and every key a preset sets is the table's, and a setting's row takes its
label and its value names from it. CPU only, no window.

    python tools/test_options_table.py --ver us|jp [--build DIR] [--menu-size-only]

One fixture, built in <build>/options-table (removed when the run ends, passed or failed), by the
machinery of tools/test_field_speed_ui.py (the ui target's flags, settings.c, gameplay.c,
battlespeed.c, fieldspeed.c and rumble.c linked, other unresolved symbols stubbed to return 0): it
#includes options.cpp and sections.cpp whole and builds the Search page's index (opt::searchPage,
as the menu does when a search needs it): every section's page drawn once, each row recording its
section, group, label and keys. Where a row's first key is a setting with value names the row's
table opens and its control is drawn, each drop-down entry recorded under the row; elsewhere no
table opens and the row stops at its label (so no other indexed control runs on generated stubs).
A separate probe draws the normal Audio page with scripted sliders and an isolated settings file.

What is not production code: by hand, the ImGui table and drop-down calls (scripted as above),
ImGui::GetStyle (zeroed), menu::hint (dropped, but for Text sources) and overrideNote (dropped),
l10nText (English), skin.cpp's
menuPointerNames (its definition, read from skin.cpp, which is not linked), packs.cpp's folders
(none: it is not linked either) and packFor (every choice has its pack), and a few
module answers the pages ask before any row: presentAspectText ("4:3tv"), the portrait sets
("original"), and touchMode, gameplayModOnDisc and regionalCaptionsAvailable (1), so the touch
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
           (the drop-down it draws), including update_check even in a build without the updater;
           the movie shader's names are its values same, none and the
           built-in smoothing, in the order shaders.cpp's list takes them;
  table    every tracked setting has a label, and its default is one of its values when it has
           names and a fixed default;
  index    options.cpp begins the Search page's index window before it turns transparent (read
           here: a window begun at alpha 0 skips its items, so no row's table would open and no
           description reach the index; the fixture's tables are scripted and cannot see it).
  audio    the Search index puts Latency ceiling and Output on the Audio root page and keeps
           all four Japanese audio rows in their group. The base slider reads its saved
           value and applies an edit without changing the ceiling. The ceiling slider reads and edits
           its own setting, the output apply callback sees the new ceiling and unchanged base,
           and the isolated INI is saved when the ceiling slider deactivates after the edit.
  CPU wait  Frame timing previews and selects the saved wait mode, calls the setter once
            when changed, and reloads the synthetic preference written by the setter stub.
  Fullscreen  With no saved choice, Simple Display reads the live window. It dispatches
              each toggle once and shows the saved choice before SDL updates the window.
  Lock tolerance  Frame timing previews and selects the saved tolerance and saves an
                  edit during the draw while preserving the neighboring settings.
  Vibration  Controls previews and selects The game's, saves Enhanced during the draw, and
             previews and selects Enhanced in a fresh process.
  Controller  Auto-run, Page through equipment, Comfort buttons and Party change start Off and
              save each combo selection. Faithful and Reset all turn them off again; the Enhanced
              presets turn Comfort buttons on and the others off.
  TV colour  Display indexes the nine rows under a root heading in Advanced; Simple shows TV colour
             and Television only. Search jumps to and focuses each row. The prior layout fails the new route
             checks while neighboring rows keep their membership and routes.
  Gameplay  The enemy stats and the rewards appear directly in Difficulty and in Encounters and
           rewards in Advanced. Search focuses all twelve rows, including the resets. Simple shows
           Random EXP and gold only.
           A compiled prior layout checks membership, order and sensitivity to the extra submenu.
           Deathblow hints follows Deathblow learning and keeps its saved choice while disabled at 0%.
  Subtitles  An unavailable saved video source previews Off and is selected again when eligible,
             without changing any settings on either draw.
  Translation sources  Use (the button and Enter) saves a short path whole once it reads as its disc's image.
             An unreadable path or the other disc's image saves nothing and says so until the next good Use.
             An empty path clears the setting. Remember saves whole paths under the name without the spaces
             at its ends (one entry across restarts, the setup's too), none under a name of spaces, and an
             update leaves the other entries as they were. Images are synthetic: no file is read.
  Text sources  Individual text settings, each of the four categories: a pack that is not in the list shows its id and
             its status, and Disc replaces it, set once. A listed pack shows its name. On the disc the row shows
             Disc, and picking Disc sets nothing. The sources, the status and the list of packs are synthetic.
  Japanese discs  Audio > Japanese audio over synthetic discs: a path typed for either one and taken has the game's
             text look for its discs once, a refused one not. Each row says how its own disc went, listed alone
             by Search too, until the menu opens again. Its field shows another path in use at the next draw and
             keeps a typed one that was refused or waits for the next launch, up to 4095 bytes.
  Menu sizes  Custom percentages preview verbatim. Each dropdown saves its own size, and the
              two settings reload and restore independently.
  Settings mode  The mode switch preserves saved settings and filters Search and stale routes.
                 Simple indexes exactly the rows the table marks simple (Spec::simple) and the
                 SIMPLE rows without a key, none stranded in a submenu Simple does not open, the
                 user's (camera sensitivity, battle and field speed, cheats) among them; every
                 settings section has Simple rows.
                 Controls lists Button bindings once in both modes. Opening it draws both keyboard
                 slots and the gamepad's box for each button and one Default keys button without
                 starting capture, resetting or binding anything, or changing the INI.
                 Pause when minimised reads back as On across both switches and is hidden in Simple.
                 Both modes draw the same retained panes in synthetic game and restricted contexts.
                 Memory cards exercises cancel and confirm for an older backup in Slot 2.
                 Restore shows its result once on the full pane and in a Backups-only Search.
                 A backup picked on Slot 2 does not carry over a switch to Slot 1 and back.
                 Single save rolls back Slot 2 on a failed write and keeps the import on retry.
                 Search finds and focuses Image only by the current slot's key across both switches.
                 A narrowed Search heading focuses the surviving camera setting in its section.
                 In both modes, Discs and BIOS has five Search rows. Only changed finds both
                 manual swap rows until resetting Other disc, which keeps the two saved paths.
                 Its last, Setup, asks before it restarts the game on the setup screen; it is left out
                 before a game, in an online session and where the game cannot start itself again.
                 Other disc and BIOS keep separate picker answers while Search hides a row,
                 rebuilds the index and opens another file or folder picker.
                 Both pickers reject 1024-byte paths from either dialog, then take 1023 bytes
                 intact once. A smaller destination also refuses the answer without a partial copy.
                 The BIOS row reports blank glyphs for typed none and the None button, names a
                 valid pick, keeps the prior BIOS on failure and ignores empty Use and Cancel.
                 A short path typed for a card, the BIOS or the other disc reaches its setter whole;
                 none, a refused path and one too long for the field reach it as typed.
  No-disc Hotkeys  Configured pad labels use the pad translation context and keep their action
                   pairings. English fallback, native glyphs and keyboard-only prompts still work.
  Movie status  A separate fixture over production movies.cpp draws moviePackRows() with synthetic
                stats: no movie seen (no row), pictures shown, first picture not decoded (with and
                without a format), no pictures in the pack. English prints the previous rows; ja and
                de print their built-in catalogs' entries (msgctxt "movie pack status"); without
                those entries the English shows.
  Setup wizard  Performance sets Resolution to 2x. Editing it to Fit to display persists
                the choice while fullscreen stays On and its setter is never called.
                Selecting Fullscreen Off dispatches once and reads back from the fake window
                while Resolution stays at 1x.
                The production wizard offers and saves both modes, keeps disc validation,
                and preserves the long route for Advanced and direct entry for returning profiles.
                While no disc is valid a line beside Next says why: no folder yet, or the search's error.
                The last page says how to open the settings later: by F1, a controller or the touch pad.
                Battle voices (step 1, returning Advanced profile, synthetic Japanese-disc discovery,
                settings-backed regional stubs that log each call): US hides the row with no discs
                and the setting off, shows it when the setting is on (English dispatches only
                regionalSetBattle(0)) or the discs are found (Japanese dispatches only
                regionalSetBattle(1)), each edit keeping cutscene_subtitles and text_dialogue in the
                INI; JP hides it even with discs found.
                BIOS (synthetic paths): one beside the disc, or in the folder above it, is named and
                saved when the setup opens or a disc folder is given. A saved file that is gone says
                where it was looked for. A saved none and a valid BIOS stay. After Next and Back, or a
                refused Start Game, a disc folder given is still searched for one; none is saved
                without a question when there is none.
                Without a BIOS, on the pre-game menu's BIOS page (synthetic paths): after Yes, or the command
                setup-nobios, Status names no image and Start saves none. After No the BIOS folder is searched,
                then the starting disc's: the image found is named and saved without a question, also when none
                was saved before. With none anywhere Status says where it was looked for and Start asks. An image
                typed before No is kept.
                Other disc (synthetic paths): a saved disc2 stays when no other disc is found. One found
                replaces it; another edition's, or Other image emptied, saves it empty.
                Chosen disc (synthetic paths): after a search picked another edition, a disc chosen in
                Starting disc, clicked in Found or verified in Starting image has the BIOS beside it saved
                without a question; a saved none stays. One chosen in Starting disc with no other disc
                in the folder keeps its saved disc2; another edition's is saved empty.
                Disc names (synthetic paths): images that would read alike in Starting disc or in Found have
                as much of their folders as tells them apart in that list, or the whole path; any other
                keeps its name, whole with a ## in it. A copy of an edition is in Starting disc once, and the
                other release's discs come last there, with its executable only.
                The other release chosen (synthetic paths): its disc chosen in Starting disc closes the
                setup and saves its discs, the BIOS found, and the discs left behind as that release's other
                ones: the unpatched one found for a mod's, else none, in place of a saved path that is gone or
                another disc's. One that still is that disc stays. Text from the other release becomes the
                disc's, a text pack stays, and a control layout chosen is carried over.
                With both releases, a search that finds just the other release, a click in Found or a
                verified Starting image opens its setup. Opening on a folder alone does not switch.
                With one release, its hints, disabled choices and messages stay.
                Disc folder (synthetic paths): the folder of the disc the setup opened on is searched
                once; a path being typed is not searched and saves nothing until Enter or Browse.
                The other release's discs (synthetic paths): US draws Battle voices once Japanese discs put in
                the folder are searched for, and looks for none on a draw without a search. A saved path that
                is gone or another disc's is replaced by the disc found (JP: text_other_disc1), beside the
                starting disc or further down; one that still is that disc, a translation's too, stays.
                Typed paths (synthetic): a short BIOS path at Start and a translation's short paths,
                none used or verified first, are saved whole.
                Translations found (synthetic paths): the closest two images are a pair, one left over is
                offered alone. Pairs of one name, or named as a saved one with other paths, get as much of
                their folder as tells them apart; any other keeps its file's name.

Negative controls: the fixture over a copy of a production file with one change must build, run to
the end, and fail the named check (a control that does not build or run is a failure):
  stranded-simple  Camera stick's rows in a submenu that does not say SIMPLE (its Simple rows unreachable)
  hidden-bindings  Button bindings loses SIMPLE_GROUP (only the two Simple editor checks fail)
  missing-key    the table has no dialogue_backlog
  literal-label  sections.cpp's Dialogue backlog row is row("Backlog", "dialogue_backlog")
  drifted-names  sections.cpp's Colour row lists names of its own
  preset-typo    Faithful sets engine 7, no engine (every key it sets others set too: a misspelt key would not build)
and, read from a changed copy's text (no build), one for the other files:
  literal-row    movies.cpp's Pack movies row is opt::row("Pack movies", "movie_replacements")
and, built from a changed movies.cpp:
  raw-english-row  the last-movie row is the previous "Last movie: %s" of moviepack.c's English
                   message: every translated ja row fails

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

# In an extern "C" block of two fixtures: cdSetupPath copies the text, or puts startFolder, when a case sets one,
# before a short path. A path in "C:" is refused then, as Windows' own rule is, with the output written all the same.
# cdSetupRefusalText gives the verifier's own words (cd/setup.c translates them and names the image).
SETUP_PATH_FX = r"""static const char* startFolder;
int cdSetupPath(const char* path, char* out, size_t size) {
    const bool isShort = startFolder && path[0] && path[0] != '/';
    const int n = snprintf(out, size, "%s%s", isShort ? startFolder : "", path);
    return n < (int)size && !(isShort && !strncmp(path, "C:", 2));
}
void cdSetupRefusalText(const char*, const char*, const CdImageInfo*, const char* why, const char* (*)(const char*),
                        char* out, size_t size) {
    snprintf(out, size, "%s", why);
}"""

TABLE_FX = fx.COMMON + r"""
#include <map>
#include <vector>
#include <fstream>
#include <iterator>
#include <sstream>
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
static bool lockToleranceProbe, lockToleranceCombo;
static const char* lockToleranceClick;
static bool compassCombo;
static int compassClick = -1, compassItem;
static std::string compassPreview;
static std::vector<std::string> compassSelected;
static bool vibrationCombo;
static int vibrationClick = -1, vibrationItem;
static std::string vibrationPreview;
static std::vector<std::string> vibrationSelected;
static bool toggleCombo;
static int toggleClick = -1, toggleItem;
static std::string toggleId, togglePreview;
static std::vector<std::string> toggleSelected;
static std::vector<bool> paneDisabled;
static bool audioProbe, editCeiling;
static bool baseLatencyProbe, editBaseLatency;
static bool releaseCeiling, ceilingDeactivated;
static bool volumeProbe, editVolume, releaseVolume;
static const char* deactivatedId;
#ifdef MODE_PROBE
static bool pressEnter, modeCombo;
static const char* searchShowClick;
static const char* searchInput;
static bool searchShowCombo;
static float searchRowY;
struct DiscSearch {
    const char* phase;
    float otherY;
    const char* drive = nullptr;
};
static DiscSearch* discSearch;
static const char* browserClick;
static const char* typedInput; // what the player types into the next path field drawn, with Enter or without
static bool typedEnter;
static SDL_DialogFileCallback fileCallback;
static void* fileUser;
static bool clickCameraHeading, recordRowFocus;
static int cameraHeadingOffers;
static int modeClick = -1, modeItem;
static bool reportModeHelp, modeHelp; // modeHelp: the drop-down is drawn, the row's help follows
static std::string modePreview;
static const char* pauseReadbackPhase;
static bool pauseCombo;
static bool displayFullscreenProbe, displayFullscreenCombo;
static const char* displayFullscreenClick;
static int displayWindowToken;
static SDL_Window* const displayWindow = reinterpret_cast<SDL_Window*>(&displayWindowToken);
static SDL_WindowFlags displayWindowFlags;
static std::vector<int> displayFullscreenCalls;
static bool reportControls;
static bool reportControlsList;
struct BindingDraw {
    bool keysTable = false;
    int defaults = 0, changes = 0;
};
static BindingDraw* bindingDraw;
static bool subtitleCombo;
static std::string subtitlePreview;
static std::vector<std::string> subtitleSelected;
static int savedPairComparison;
static int videoModeCalls, videoImageCalls, captionCalls;
// Translation sources: what the player types into the two path fields and the name, and then presses.
struct TextImages {
    const char* typed[2]{};
    const char* name = nullptr;
    std::string press; // "use1", "enter2" or "remember"
    int disc = 0;      // the path field drawn last
};
static TextImages* textImages;
// The Japanese discs' rows: the path in use for each disc and whether the game reads its image already (then a new
// one waits for the next launch); what the page asked for since the last step, and what its last frame drew.
struct JapaneseDiscs {
    std::string path[2];
    bool open[2]{};
    std::vector<std::string> sets, looks;   // regionalSetSource's paths; the paths in use at each gameTextOtherDiscs
    std::vector<std::string> fields, texts; // each path field and text, after its row's key
};
static JapaneseDiscs* japaneseDiscs;
static std::string rowText(const char* text) {
    const auto& specs = menu::opt::pg.rowSpecs;
    return (specs.empty() ? std::string() : specs[0]->key) + "\t" + text;
}
// Individual text settings: the source of one category (the others are on the disc's), whether the player picks Disc in
// its drop-down, and what the last frame drew and asked for, each line after its kind.
struct TextSources {
    int category = 0, source = 0;
    std::string pack{};
    bool pickDisc = false, combo = false; // combo: a category's drop-down is open
    std::vector<std::string> drawn{};
};
static TextSources* textSources;
static const char *secondDialogue, *secondPick;
static bool secondCombo;
static bool reportPanes, statesAvailable, cardInUse;
static int extrasFallbackCalls;
static const char* cardClick;
static bool cardSlotCombo, restorePopup, cardProbe;
// System > Discs and BIOS > Setup: a game runs behind the menu, in an online session or not, and its executable can
// start again; the question about it open, and the page's rows and the question's texts printed.
static bool gameRuns, online, executableFound = true;
static bool setupQuestion, reportSetup;
static bool recordCardText;
static std::vector<std::string> cardText;
struct RestoreCall {
    int slot;
    std::string basename;
};
static std::vector<RestoreCall> restoreCalls;
// What the synthetic cardRestoreBackup answers, and how many times the menu listed backups.
static bool restoreSucceeds = true;
static int backupListCalls;
struct ImportStub {
    int importResult, writeResult;
    bool failNextWrite;
};
static ImportStub* importStub;
// The Default image probe: cardSetSlot succeeds and the card lists two synthetic saves,
// named OLD-... before a successful insert and NEW-... after it.
static bool cardDefaultProbe;
static std::vector<std::string> cardSetCalls, cardExportCalls, cardSaveRows;
static bool clickCardControl(const char* label) {
    if (!cardClick || strcmp(label, cardClick) != 0 ||
        (!paneDisabled.empty() && paneDisabled.back())) return false;
    cardClick = nullptr;
    return true;
}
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
    displayFullscreenCombo = displayFullscreenProbe && strcmp(id, "##fullscreen") == 0;
    if (displayFullscreenCombo) printf("preview\t%s\n", preview);
    searchShowCombo = searchShowClick && strcmp(id, "##search_show") == 0;
    subtitleCombo = strcmp(id, "##subtitles") == 0;
    if (subtitleCombo) subtitlePreview = preview;
    modeCombo = menu::opt::mode == menu::opt::MODE_NORMAL && !strcmp(id, "##settings_mode");
    if (modeCombo) modePreview = preview;
    modeHelp = modeCombo && reportModeHelp;
    pauseCombo = pauseReadbackPhase && strcmp(id, "##pause_minimized") == 0;
    if (pauseCombo) printf("pause_preview\t%s\t%s\n", pauseReadbackPhase, preview);
    cardSlotCombo = cardClick && strcmp(id, "##slot") == 0 &&
        (strcmp(cardClick, "Slot 1") == 0 || strcmp(cardClick, "Slot 2") == 0);
    if (secondDialogue) {
        secondCombo = !strcmp(id, "##text_second");
        if (secondCombo) printf("preview\t%s\n", preview);
        return secondCombo;
    }
    if (textSources) {
        textSources->combo = strcmp(id, "##source") == 0;
        if (textSources->combo) textSources->drawn.push_back("preview\t" + rowText(preview));
        return textSources->combo;
    }
    return modeCombo || pauseCombo || subtitleCombo || cardSlotCombo || searchShowCombo ||
        displayFullscreenCombo;
#else
    holdCombo = drawn() && strcmp(id, "##text_hold_fast") == 0;
    if (holdCombo) holdPreview = preview;
    const bool frameTiming = drawn() && menu::opt::entries.back().section == menu::DISPLAY
        && menu::opt::entries.back().group == "Performance" && menu::opt::entries.back().submenu == "frame-timing";
    waitCombo = frameTiming && strcmp(id, "##vsync_wait") == 0;
    if (waitCombo) waitPreview = preview;
    lockToleranceCombo = lockToleranceProbe && frameTiming && strcmp(id, "##display_lock_tolerance") == 0;
    if (lockToleranceCombo) printf("lock-tolerance\tpreview\t%s\t%s\n", id, preview);
    compassCombo = drawn() && strcmp(id, "##field_compass") == 0;
    if (compassCombo) compassPreview = preview;
    vibrationCombo = drawn() && strcmp(id, "##vibration") == 0;
    if (vibrationCombo) vibrationPreview = preview;
    toggleCombo = !toggleId.empty() && toggleId == id && drawn();
    if (toggleCombo) togglePreview = preview;
    return drawn();
#endif
}
bool comboItem(const char* label, bool selected) {
#ifdef MODE_PROBE
    if (displayFullscreenCombo) {
        if (selected) printf("selected\t%s\n", label);
        if (!displayFullscreenClick || strcmp(label, displayFullscreenClick) != 0) return false;
        displayFullscreenClick = nullptr;
        return true;
    }
    if (searchShowCombo) {
        if (!searchShowClick || strcmp(label, searchShowClick) != 0) return false;
        searchShowClick = nullptr;
        return true;
    }
    if (cardSlotCombo) return clickCardControl(label);
    if (pauseCombo) {
        if (selected) printf("pause_selected\t%s\t%s\n", pauseReadbackPhase, label);
        return false;
    }
    if (subtitleCombo) {
        if (selected) subtitleSelected.push_back(label);
        return false;
    }
    if (secondCombo) {
        printf("option\t%s\t%d\n", label, (int)selected);
        return !strcmp(label, secondPick);
    }
    if (textSources && textSources->combo) {
        static const char* const keys[GT_CATEGORIES] = {"text_dialogue", "text_battle", "text_menus", "text_names"};
        if (selected) textSources->drawn.push_back("selected\t" + rowText(label));
        return textSources->pickDisc && rowText(label) == std::string(keys[textSources->category]) + "\tDisc";
    }
    return modeCombo && modeItem++ == modeClick;
#else
    if (drawn()) entriesOf[menu::opt::entries.size() - 1].push_back(label);
    if (holdCombo && selected) holdSelected = label;
    if (waitCombo) {
        if (selected) waitSelected.push_back(label);
        return waitItem++ == waitClick;
    }
    if (lockToleranceCombo) {
        if (selected) printf("lock-tolerance\tselected\t%s\n", label);
        if (!lockToleranceClick || strcmp(label, lockToleranceClick) != 0) return false;
        printf("lock-tolerance\tclick\t%s\n", label);
        return true;
    }
    if (compassCombo) {
        if (selected) compassSelected.push_back(label);
        return compassItem++ == compassClick;
    }
    if (vibrationCombo) {
        if (selected) vibrationSelected.push_back(label);
        return vibrationItem++ == vibrationClick;
    }
    if (toggleCombo) {
        if (selected) toggleSelected.push_back(label);
        return toggleItem++ == toggleClick && (paneDisabled.empty() || !paneDisabled.back());
    }
    return holdCombo && holdItem++ == holdClick;
#endif
}
void endCombo() {
    holdCombo = waitCombo = compassCombo = vibrationCombo = toggleCombo = false;
    lockToleranceCombo = false;
#ifdef MODE_PROBE
    searchShowCombo = false;
    subtitleCombo = false;
    cardSlotCombo = false;
    pauseCombo = false;
    displayFullscreenCombo = false;
    if (textSources) textSources->combo = false;
#endif
}
#ifdef MODE_PROBE
bool selectable(const char* label, bool selected, ImGuiSelectableFlags, ImVec2) {
    if (cardDefaultProbe && strstr(label, "-SAVE-"))
        cardSaveRows.push_back(std::string(label) + ":" + (selected ? "1" : "0"));
    if (clickCardControl(label)) return true;
    if (label != std::string(menu::sectionNames[menu::CONTROLS]) + " > Camera stick") return false;
    ++cameraHeadingOffers;
    return clickCameraHeading;
}
#endif
bool sliderInt(const char* id, int* value, int lo, int hi, const char* format, ImGuiSliderFlags, int, bool,
               const char*) {
    const bool isCeiling = audioProbe && !baseLatencyProbe && !volumeProbe && strcmp(id, "##latency_max") == 0;
    const bool isBase = baseLatencyProbe && strcmp(id, "##latency") == 0;
    const bool isVolume = volumeProbe && strcmp(id, "##volume") == 0;
    // Only the slider this call drew can be the item a following IsItemDeactivatedAfterEdit asks about.
    ceilingDeactivated = (isCeiling && releaseCeiling) || (isVolume && releaseVolume);
    deactivatedId = ceilingDeactivated ? id : nullptr;
    if (!isCeiling && !isBase && !isVolume) return false;
    printf("audio-slider\t%s\t%s\t%d\t%d\t%d\t%s\n",
           menu::opt::pg.rowLabel.c_str(), id, *value, lo, hi, format);
    if (isVolume) {
        if (!editVolume) return false;
        *value = 82;
        return true;
    }
    if (!(isBase ? editBaseLatency : editCeiling)) return false;
    *value = isBase ? 91 : 233;
    return true;
}
}
namespace ImGui {
bool BeginTable([[maybe_unused]] const char* id, int, ImGuiTableFlags, const ImVec2&, float) {
#ifdef MODE_PROBE
    if (bindingDraw) bindingDraw->keysTable = !strcmp(id, "keys");
    hotkeysTable = strcmp(id, "menu_hotkeys") == 0;
    return true;
#else
    return audioProbe || drawn();
#endif
}
bool IsItemDeactivatedAfterEdit() {
    const bool deactivated = ceilingDeactivated;
    ceilingDeactivated = false;
    if (deactivated && volumeProbe) printf("audio-release\t%s\n", deactivatedId);
    deactivatedId = nullptr;
    return deactivated;
}
void BeginDisabled(bool disabled) {
    paneDisabled.push_back(disabled || (!paneDisabled.empty() && paneDisabled.back()));
}
void EndDisabled() { paneDisabled.pop_back(); }
#ifdef MODE_PROBE
// Room for the bindings' one grid.
ImVec2 GetContentRegionAvail() { return bindingDraw ? ImVec2(300, 300) : ImVec2(); }
void EndTable() {
    if (bindingDraw) bindingDraw->keysTable = false;
}
bool Selectable(const char* label, bool, ImGuiSelectableFlags, const ImVec2&) {
    if (reportControlsList) {
        const char* end = strstr(label, "###category");
        if (end) printf("controls_category\t%.*s\n", (int)(end - label), label);
    }
    return false;
}
void TableNextRow(ImGuiTableRowFlags, float) {
    if (searchInput) searchRowY += 24.0f;
}
ImVec2 GetCursorScreenPos() { return ImVec2(0, searchRowY); }
void SetKeyboardFocusHere(int offset) {
    if (!recordRowFocus) return;
    const auto& rows = menu::opt::rowsNow;
    // rowWithHint records the current row before requesting focus.
    printf("row_focus\t%d", offset);
    if (!rows.empty())
        for (const auto* spec : rows.back().specs) printf("\t%s", spec->key.c_str());
    printf("\n");
}
void NavMoveRequestSubmit(ImGuiDir, ImGuiDir, ImGuiNavMoveFlags move_flags, ImGuiScrollFlags) {
    if (!recordRowFocus || (move_flags & ImGuiNavMoveFlags_Activate) != 0) return;
    const auto& rows = menu::opt::rowsNow;
    printf("row_focus\t0");
    if (!rows.empty())
        for (const auto* spec : rows.back().specs) printf("\t%s", spec->key.c_str());
    printf("\n");
}
bool InputTextWithHint(const char* id, const char*, char* buffer, size_t size, ImGuiInputTextFlags,
                       ImGuiInputTextCallback, void*) {
    if (textImages && textImages->name && !strcmp(id, "##translation-name"))
        snprintf(buffer, size, "%s", textImages->name);
    if (strcmp(id, "##query") != 0) return false;
    if (searchInput) snprintf(buffer, size, "%s", searchInput);
    return pressEnter;
}
bool InputText(const char* id, char* buffer, size_t size, ImGuiInputTextFlags, ImGuiInputTextCallback, void*) {
    if (textImages && !strcmp(id, "##textimage")) {
        const char* typed = textImages->typed[textImages->disc++];
        if (typed) snprintf(buffer, size, "%s", typed);
        return textImages->press == "enter" + std::to_string(textImages->disc);
    }
    if (japaneseDiscs && !strcmp(id, "##path")) japaneseDiscs->fields.push_back(rowText(buffer));
    if (!typedInput || strcmp(id, "##path") != 0) return false;
    snprintf(buffer, size, "%s", typedInput);
    typedInput = nullptr;
    return typedEnter;
}
void TextUnformatted(const char* text, const char*) {
    if (reportPanes) printf("pane_text\t%s\n", text);
    // rowWithHint registers the row just before drawing its label. Keep even keyless results.
    using namespace menu::opt;
    if (reportSetup && entryFor(pg.section, pg.submenu, pg.group, text))
        printf("setup_row\t%s\t%s\n", pg.group.c_str(), text);
    if (discSearch && filtering() && !rowsNow.empty() && entryFor(pg.section, pg.submenu, pg.group, text)) {
        const auto& row = rowsNow.back();
        printf("disc_row\t%s\t%s\t%s\t%s", discSearch->phase, menu::sectionNames[pg.section], pg.group.c_str(), text);
        for (const auto* spec : row.specs) printf("\t%s", spec->key.c_str());
        printf("\n");
        if (pg.section == menu::SYSTEM && pg.group == searchInput && !strcmp(text, "Other disc"))
            discSearch->otherY = row.y;
    }
}
bool IsItemVisible() { return bindingDraw != nullptr; }
void RenderTextClipped(const ImVec2&, const ImVec2&, const char* label, const char*, const ImVec2*, const ImVec2&,
                       const ImRect*) {
    if (bindingDraw && bindingDraw->keysTable) printf("binding_box\t%s\n", label);
}
bool Button(const char* label, const ImVec2&) {
    if (bindingDraw) {
        if (label && !strcmp(label, "Default keys")) ++bindingDraw->defaults;
        return false;
    }
    if (textImages) {
        if (!paneDisabled.empty() && paneDisabled.back()) return false;
        if (!strcmp(label, "Use")) return textImages->press == "use" + std::to_string(textImages->disc);
        return !strcmp(label, "Remember these images") && textImages->press == "remember";
    }
    if (browserClick && menu::opt::filtering() && !strcmp(label, "Browse...")) return true;
    if (browserClick && !strcmp(label, browserClick)) {
        browserClick = nullptr;
        return true;
    }
    if (reportPanes && !strcmp(label, "Default image"))
        printf("pane_text\tDefault image disabled=%d\n", !paneDisabled.empty() && paneDisabled.back());
    return clickCardControl(label);
}
bool OpenPopup(const char* id, ImGuiPopupFlags) {
    if (!strcmp(id, "##setup-question")) return setupQuestion = true;
    if (strcmp(id, "Restore card") != 0) return false;
    restorePopup = true;
    return true;
}
bool BeginPopupModal(const char* id, bool*, ImGuiWindowFlags) {
    if (browserClick && !strcmp(id, "Browse")) return true;
    if (!strcmp(id, "##setup-question")) return setupQuestion;
    return restorePopup && strcmp(id, "Restore card") == 0;
}
void CloseCurrentPopup() {
    restorePopup = setupQuestion = false;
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
    const bool discText = discSearch && menu::opt::filtering();
    if (!hotkeysTable && !recordCardText && !discText && !japaneseDiscs) return;
    char text[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    if (hotkeysTable) hotkeyCells.emplace_back(text);
    if (recordCardText) cardText.emplace_back(text);
    if (discText) printf("disc_text\t%s\t%s\n", discSearch->phase, text);
    if (japaneseDiscs) japaneseDiscs->texts.push_back(rowText(text));
}
void wrappedPath(const char* path) { wrappedText("%s", path); }
#endif
namespace menu {
#ifdef MODE_PROBE
void hint(const char* fmt, ...) {
    const bool mode = modeHelp;
    modeHelp = false;
    if (!textSources && !mode && !secondDialogue) return;
    char text[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    if (mode) printf("mode_help\t%s\n", text);
    else if (secondDialogue) printf("hint\t%s\n", rowText(text).c_str());
    else textSources->drawn.push_back("hint\t" + rowText(text));
}
#else
void hint(const char*, ...) {}
#endif
void overrideNote(const char*) {}
// (Of packs.cpp, which is not linked: a generated stub returns 0, not a string, and "(no pack)" after every name.)
bool packFor(int, int) { return true; }
std::string packFolder(const char*) { return {}; }
std::string packFieldFolder(const char*) { return {}; }
// (Of menu.cpp, not linked either: its own text, for a stub returns 0 here too, and Second language names its keys.)
@CONTROL_KEYS@
@SECTION_DATA@
#ifdef MODE_PROBE
void textLines(const char* text) {
    if (reportPanes) printf("pane_text\t%s\n", text);
    if (setupQuestion) printf("setup_text\t%s\n", text);
}
bool lookAvailable() { return gameRuns; }
void arenaFallback(void (*)()) { ++extrasFallbackCalls; }
#endif
}
extern "C" {
const char* presentAspectText(void) { return "4:3tv"; }
const char* portraitPackSelected(void) { return "original"; }
const char* portraitMenuPackSelected(void) { return "original"; }
const char* portraitBattlePackSelected(void) { return "original"; }
int touchMode(void) { return 2; }
int gameplayModOnDisc(void) { return 1; }
int regionalCaptionsAvailable(void) { return 1; }
const char* regionalSourcePath([[maybe_unused]] int disc) {
#ifdef MODE_PROBE
    if (japaneseDiscs) return japaneseDiscs->path[disc - 1].c_str();
#endif
    return "";
}
const char* SDLCALL SDL_GetCurrentAudioDriver(void) { return nullptr; }
void spuOutputApplySettings(void) {
    if (volumeProbe)
        printf("audio-apply\t%d\t%d\t%d\n", settingsInt("volume", -1), settingsInt("audio_latency_max", -1),
               settingsInt("audio_latency", -1));
    else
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
void SDLCALL SDL_ShowOpenFileDialog(SDL_DialogFileCallback callback, void* user, SDL_Window*,
                                    const SDL_DialogFileFilter*, int, const char*, bool) {
    fileCallback = callback;
    fileUser = user;
}
""" + SETUP_PATH_FX + r"""
const char* kromPath(void) { return discSearch ? settingsGet("bios") : nullptr; }
const char* cdSwapPath(int which) {
    if (!discSearch) return nullptr;
    return which == 1 ? settingsGet("disc2") : discSearch->drive;
}
int kromSetBios(const char* path) {
    if (!discSearch) return 0;
    printf("picker_set\t%s\tbios\t%s\n", discSearch->phase, path);
    settingsSet("bios", path);
    return 1;
}
int cdSwapSetOther(const char* path) {
    if (!discSearch) return 0;
    printf("picker_set\t%s\tdisc2\t%s\n", discSearch->phase, path);
    if (!strcmp(path, "missing.cue")) return 0;
    settingsSet("disc2", path);
    return 1;
}
int cdVerifyPair(const char* first, const char* other, const char*, CdImageInfo*, char* why, size_t size) {
    if (discSearch) snprintf(why, size, "Synthetic pair error for %s and %s", first, other);
    return 0;
}
int cdSwapAutomatic(void) { return discSearch && !strcmp(menu::setting("disc_swap"), "auto"); }
void cdSwapSetAutomatic(int on) {
    if (!discSearch) return;
    printf("disc_set\t%s\t%d\n", discSearch->phase, on);
    settingsSet("disc_swap", on ? "auto" : "manual");
}
SDL_Window* presentWindow(void) { return displayFullscreenProbe ? displayWindow : nullptr; }
SDL_WindowFlags SDLCALL SDL_GetWindowFlags(SDL_Window* window) {
    return window == displayWindow ? displayWindowFlags : 0;
}
int presentSetFullscreen(int fullscreen) {
    displayFullscreenCalls.push_back(fullscreen);
    // The real setter saves the accepted request before SDL updates the window.
    // Leave the flags unchanged to exercise the frame before the event arrives.
    settingsSet("fullscreen", fullscreen ? "1" : "0");
    settingsSave();
    return 1;
}
int netplayActive(void) { return online; }
const char* engineExecutable(int) { return executableFound ? "fixture" : nullptr; }
int engineRestartSetup(void) {
    printf("setup_restart\n");
    return 1;
}
const char* padConfirmButton(void) { return "circle"; }
const char* padCancelButton(void) { return "cross"; }
SDL_Scancode padKey(int, int slot) {
    if (!bindingDraw) return SDL_SCANCODE_UNKNOWN;
    return slot == 0 ? SDL_SCANCODE_A : SDL_SCANCODE_B;
}
const char* padInputLabel(int) { return bindingDraw ? "Cross" : nullptr; }
void padSetKey(int, int, SDL_Scancode) { if (bindingDraw) ++bindingDraw->changes; }
void padResetKey(int, int) { if (bindingDraw) ++bindingDraw->changes; }
void padSetGamepadInput(int, int) { if (bindingDraw) ++bindingDraw->changes; }
void padResetKeys(void) { if (bindingDraw) ++bindingDraw->changes; }
void padResetGamepad(void) { if (bindingDraw) ++bindingDraw->changes; }
const char* padActionLabel(const char* button) {
    if (!havePad) return nullptr;
    if (strcmp(button, "circle") == 0) return "Back";
    if (strcmp(button, "cross") == 0) return "Circle";
    if (strcmp(button, "start") == 0) return "Start";
    if (strcmp(button, "select") == 0) return "Share";
    return nullptr;
}
const char* l10nTextIn(const char* context, const char* english) {
    if (localizedPad && english && strcmp(context, "pad") == 0) {
        if (strcmp(english, "Back") == 0) return "Bouton retour";
        if (strcmp(english, "Circle") == 0) return "Rond";
        if (strcmp(english, "Start") == 0) return "Bouton démarrer";
        if (strcmp(english, "Share") == 0) return "Bouton partage";
    }
    return english;
}
Card cards[2]{};
int stateAvailable(const char** why) {
    if (!statesAvailable && why) *why = "Synthetic unavailable state";
    return statesAvailable;
}
int stateLoadAvailable(const char** why) { return stateAvailable(why); }
int stateSelectedSlot() { return 1; }
void rewindStats(RewindStats* stats) { *stats = {}; }
int cardBusy(int) { return cardInUse; }
void cardImagesInit() {}
int cardListBackups(int slot, CardBackup* out, int max) {
    static const char* const names[2][2] = {
        {"slot1-latest.mcd", "slot1-older.mcd"},
        {"slot2-latest.mcd", "slot2-older.mcd"},
    };
    ++backupListCalls;
    if (!cards[slot].present) return 0;
    const int count = max < 2 ? max : 2;
    for (int i = 0; i < count; ++i) {
        out[i] = {};
        snprintf(out[i].name, sizeof(out[i].name), "%s", names[slot][i]);
    }
    return count;
}
int cardRestoreBackup(int slot, const char* name, char* err, size_t errSize) {
    restoreCalls.push_back({slot, name});
    snprintf(err, errSize, "%s", restoreSucceeds ? "Synthetic restore" : "Synthetic restore failed");
    return restoreSucceeds ? 1 : 0;
}
int cardSetSlot(int slot, const char* path, char* msg, size_t msgSize) {
    if (!cardDefaultProbe) return 0;
    cardSetCalls.push_back(std::to_string(slot) + ":" + path);
    snprintf(msg, msgSize, "Synthetic insert");
    return 1;
}
int cardListSaves(const uint8_t*, CardSave* out, int max) {
    if (!cardDefaultProbe) return 0;
    const char* prefix = cardSetCalls.empty() ? "OLD" : "NEW";
    const int count = max < 2 ? max : 2;
    for (int i = 0; i < count; ++i) {
        out[i] = {};
        out[i].block = 1 + i;
        out[i].blocks = 1;
        snprintf(out[i].name, sizeof(out[i].name), "%s-SAVE-%d", prefix, i + 1);
        snprintf(out[i].title, sizeof(out[i].title), "Synthetic %s save %d", prefix, i + 1);
    }
    return count;
}
int cardFreeBlocks(const uint8_t*) { return 15; }
// The fixture's file holds its path so the import must get the bytes read for that path.
uint8_t* cardReadSaveFile(const char* path, size_t* size) {
    *size = strlen(path) + 1;
    auto* buf = static_cast<uint8_t*>(malloc(*size));
    if (buf) memcpy(buf, path, *size);
    return buf;
}
int cardImportSaveBytes(uint8_t* data, const char* path, const uint8_t* buf, size_t length, int replace,
                        char* msg, size_t size) {
    if (!importStub || !buf || length != strlen(path) + 1 || memcmp(buf, path, length) != 0) return 0;
    const int slot = data == cards[0].data ? 0 : data == cards[1].data ? 1 : -1;
    printf("card_import\tsave\t%d\t%s\t%d\n", slot, path, replace);
    if (importStub->importResult > 0) {
        data[CARD_FRAME] = 41;
        data[CARD_BLOCK] = 73;
    }
    snprintf(msg, size, "%s", importStub->importResult > 0 ? "Synthetic import" : "Synthetic import failed");
    return importStub->importResult;
}
int cardChangedByMenu(int slot) {
    if (!importStub) return 0;
    Card& card = cards[slot];
    const int result = importStub->failNextWrite ? 0 : importStub->writeResult;
    importStub->failNextWrite = false;
    // A failed flush leaves both flags set. Record the bytes before the menu can roll back.
    card.flagNew = 1;
    card.dirty = !result;
    printf("card_import\twrite\t%d\t%d\t%d\t%d\n", slot, card.data[CARD_FRAME], card.data[CARD_BLOCK], result);
    return result;
}
int cardExportSave(const uint8_t*, const char* name, const char* path, char* msg, size_t msgSize) {
    if (!cardDefaultProbe) return 0;
    const char* base = strrchr(path, '/');
    cardExportCalls.push_back(std::string(name) + ":" + (base ? base + 1 : path));
    snprintf(msg, msgSize, "Synthetic export");
    return 1;
}
const char* movieVideoSource(int disc) {
    if (disc == 1) return settingsGet("movie_image1");
    if (disc == 2) return settingsGet("movie_image2");
    return nullptr;
}
int movieVideoProbe(const char* path) {
    if (!strcmp(path, "saved-one") || !strcmp(path, "saved-two")) return savedPairComparison;
    return !strcmp(path, "other-one") || !strcmp(path, "other-two");
}
// The translation images: a path ending in "1.cue" or "2.cue", short or whole, reads as that disc's.
struct GtImage { int disc; };
GtImage* gtImageOpen(const char* path, char* why, size_t size) {
    static GtImage images[2] = {{1}, {2}};
    const size_t length = strlen(path);
    for (auto& image : images) {
        const std::string end = std::to_string(image.disc) + ".cue";
        if (textImages && length >= end.size() && end == path + length - end.size()) return &image;
    }
    if (textImages) snprintf(why, size, "Synthetic unreadable image");
    return nullptr;
}
int gtImageDisc(const GtImage* image) { return image ? image->disc : 0; }
void gtImageClose(GtImage*) {}
// As cd/regional.c answers, a path ending in "1.cue" or "2.cue" being that disc's image: a path cdSetupPath refuses
// leaves `why` as it was, and a disc already read keeps its path.
int regionalSetSource(int disc, const char* path, char* why, size_t size) {
    if (!japaneseDiscs) return 0;
    japaneseDiscs->sets.push_back(std::to_string(disc) + "\t" + path);
    char whole[4096];
    if (!cdSetupPath(path, whole, sizeof whole)) return 0;
    const std::string end = std::to_string(disc) + ".cue", given = whole;
    if (given.size() < end.size() || given.compare(given.size() - end.size(), end.size(), end) != 0) {
        snprintf(why, size, "Synthetic refusal of Disc %d", disc);
        return 0;
    }
    if (japaneseDiscs->open[disc - 1]) {
        snprintf(why, size, "Synthetic restart for Disc %d", disc);
        return 1;
    }
    japaneseDiscs->path[disc - 1] = given;
    snprintf(why, size, "Synthetic Disc %d saved", disc);
    return 1;
}
int gameTextOtherDiscs(void) {
    if (japaneseDiscs) japaneseDiscs->looks.push_back(japaneseDiscs->path[0] + "\t" + japaneseDiscs->path[1]);
    return 0;
}
// The categories' sources, all the disc's without a probe, and a pack folder with one pack in it.
int gameTextSource(int category) {
    return textSources && category == textSources->category ? textSources->source : GT_SOURCE_DISC;
}
const char* gameTextPack(int category) {
    if (!textSources) return nullptr;
    return category == textSources->category ? textSources->pack.c_str() : "";
}
const char* gameTextStatus(int category) {
    static std::string status;
    if (!textSources) return nullptr;
    status = std::string("Synthetic status: ") + gameTextPack(category);
    return status.c_str();
}
void gameTextSetSource(int category, int source, const char* pack) {
    if (!textSources) return;
    textSources->drawn.push_back("set\t" + std::to_string(category) + "\t" +
                                 (source == GT_SOURCE_DISC ? "disc" : std::to_string(source)));
    if (category != textSources->category) return;
    textSources->source = source;
    textSources->pack = pack ? pack : "";
}
void gtVisitPacks(GtPackVisitor visit, void* user) {
    if (textSources || secondDialogue) visit(user, "listed", "Listed pack");
}
int gameTextSourceIs(int category, const char* source) {
    return !strcmp(category == GT_DIALOGUE && secondDialogue ? secondDialogue : "disc", source);
}
int secondTextImageFree(void) {
    return !gameTextSourceIs(GT_DIALOGUE, "image");
}
int regionalSubtitlesEnabled(void) { return settingsInt("cutscene_subtitles", 0); }
void movieVideoSetMode(int) { ++videoModeCalls; }
void movieVideoSetImages(const char*, const char*) { ++videoImageCalls; }
void regionalSetSubtitles(int) { ++captionCalls; }
#endif
// (The release that runs, which says whose Control scheme the Controls page draws.)
const char* gameTextOtherRegion(void) {
#if defined(VERSION_US)
    return "JP";
#else
    return "US";
#endif
}
// (System's Current disc row reads it: a generated stub's null would crash there.)
const PortDataReport* portDataReport(void) { static PortDataReport report{}; return &report; }
}
static std::string clean(std::string s) {
    for (char& c : s) if (c == '\t' || c == '\n') c = ' ';
    return s;
}

// The settings sections are category pages (opt::categories): a probe opens the category its rows are
// in, as a player would (drawCategory), or each in turn (drawEveryCategory: every row the page has;
// the rows its categories counted).
static void drawCategory(int section, const char* category) {
    menu::opt::sectionSubmenu[section] = category;
    menu::opt::sectionSubmenuLabel[section] = category;
    menu::drawSection(section);
}
ImGuiContext* GImGui;
#ifdef MODE_PROBE
static std::string iniBytes() {
    std::ifstream in(getenv("XG_SETTINGS"), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

static int drawEveryCategory(int section) {
    using namespace menu::opt;
    clearSubmenu(section);
    reportControlsList = section == menu::CONTROLS;
    menu::drawSection(section); // the list: its categories
    reportControlsList = false;
    const auto cats = lastCategories[section];
    int rows = 0;
    for (const auto& c : cats) {
        if (c.rows == 0) continue;
        rows += c.rows;
        if (section == menu::CONTROLS && c.id == "Button bindings") {
            const std::string before = iniBytes();
            BindingDraw draw;
            bindingDraw = &draw;
            drawCategory(section, c.id.c_str());
            bindingDraw = nullptr;
            printf("binding_draw\t%d\t%d\t%d\t%d\n", draw.defaults, draw.changes, menu::capturing(),
                   before == iniBytes());
        } else {
            drawCategory(section, c.id.c_str());
        }
    }
    clearSubmenu(section);
    return rows;
}
namespace menu {
SDL_Window* window() { return presentWindow(); }
}

static int displayFullscreenReadbackProbe(bool startsFullscreen) {
    displayFullscreenProbe = true;
    displayWindowFlags = SDL_WINDOW_RESIZABLE;
    if (startsFullscreen) displayWindowFlags |= SDL_WINDOW_FULLSCREEN;
    for (int frame = 0; frame < 3; ++frame) {
        displayFullscreenClick = frame == 1 ? (startsFullscreen ? "Off" : "On") : nullptr;
        drawCategory(menu::DISPLAY, "display\004Picture"); // (NC_("display", "Picture"))
        printf("calls");
        for (int arg : displayFullscreenCalls) printf("\t%d", arg);
        printf("\nsaved\t%d\n", settingsInt("fullscreen", -1));
    }
    return 0;
}
namespace skin {
bool native() { return nativePad; }
const char* actionGlyph(const char* button) {
    if (strcmp(button, "circle") == 0) return "O";
    if (strcmp(button, "cross") == 0) return "X";
    if (strcmp(button, "start") == 0) return ">";
    if (strcmp(button, "select") == 0) return "<";
    return nullptr;
}
}

static int hotkeysProbe() {
    // The rows that name a button of the pad's or its key.
    static const char* const actions[] = {
        "back one level; from the list of sections, close this menu (Start does that too, only there)",
        "choose",
        "put the setting the cursor is on back to its default (purple: changed)",
        "the whole description of what the cursor is on, as a page"};
    menu::setup.noDisc = true;
    for (int layout = 0; layout < 4; ++layout) {
        localizedPad = layout != 0;
        nativePad = layout == 2;
        havePad = layout < 2;
        hotkeyCells.clear();
        menu::opt::sectionSubmenu[menu::CONTROLS] = "Hotkeys"; // (the category)
        menu::controlsSection();
        for (size_t i = 1; i < hotkeyCells.size(); i += 2) {
            const auto& action = hotkeyCells[i];
            if (!std::count(std::begin(actions), std::end(actions), action)) continue;
            std::string keys = hotkeyCells[i - 1];
            const size_t sense = keys.find("key\004"); // (this l10nText leaves NC_("key", "Delete") whole)
            if (sense != std::string::npos) keys.erase(sense, 4);
            printf("%d\t%s\t%s\n", layout, action.c_str(), keys.c_str());
        }
    }
    return 0;
}

static int subtitleProbe() {
    menu::images = {
        {"Saved translation", {"saved-one", "saved-two"}, 3},
        {"Other translation", {"other-one", "other-two"}, 3},
    };
    menu::imagesRead = true;
    const std::string original = iniBytes();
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
               videoModeCalls, videoImageCalls, captionCalls, iniBytes() != original);
    }
    return 0;
}

// Translation sources: "1=PATH", "2=PATH" and "name=NAME" are typed in the frame of the next press, then an idle
// frame gives what the player is left with. "setup" gives the same three to the setup wizard's function instead.
static int textImagesProbe(int argc, char** steps) {
    TextImages probe;
    textImages = &probe;
    startFolder = "/start/";
    recordCardText = true;
    auto draw = [&] {
        probe.disc = 0;
        cardText.clear();
        menu::opt::rowsNow.clear();
        drawCategory(menu::LANGUAGE, "Translation sources");
    };
    draw(); // The fields take the saved paths.
    for (int i = 0; i < argc; ++i) {
        const char* step = steps[i];
        if (!strncmp(step, "name=", 5)) {
            probe.name = step + 5;
            continue;
        }
        if (step[1] == '=') {
            probe.typed[step[0] - '1'] = step + 2;
            continue;
        }
        if (!strcmp(step, "setup")) {
            char why[256];
            menu::gameTextUseTranslation(probe.name, probe.typed[0], probe.typed[1], why, sizeof why);
        } else {
            probe.press = step;
            draw();
        }
        probe = {};
        draw();
        printf("text_step\t%s\t%s\t%s", step, menu::imagePaths[0], menu::imagePaths[1]);
        for (const auto& text : cardText) printf("\t%s", text.c_str());
        printf("\n");
        // Before another step or process exit can save anything.
        std::ifstream ini(getenv("XG_SETTINGS"));
        for (std::string line; std::getline(ini, line);) printf("text_ini\t%s\n", line.c_str());
    }
    textImages = nullptr;
    recordCardText = false;
    return 0;
}

// Individual text settings, `category` (GT_*) on the pack `pack`, or on the disc when it is empty: an idle frame, one
// in which the player picks Disc in its drop-down, and the frame after.
static int textSourcesProbe(int category, const char* pack) {
    TextSources probe;
    probe.category = category;
    probe.source = pack[0] ? GT_SOURCE_PACK : GT_SOURCE_DISC;
    probe.pack = pack;
    textSources = &probe;
    for (const char* frame : {"idle", "pick", "after"}) {
        probe.pickDisc = !strcmp(frame, "pick");
        probe.drawn.clear();
        menu::opt::rowsNow.clear();
        drawCategory(menu::LANGUAGE, "Individual text settings");
        for (const auto& line : probe.drawn) printf("text_source\t%s\t%s\n", frame, line.c_str());
    }
    textSources = nullptr;
    return 0;
}

static void search(const char* words) {
    using namespace menu::opt;
    snprintf(query, sizeof query, "%s", words);
    pressEnter = true;
    menu::drawSection(menu::SEARCH);
    pressEnter = false;
}

// finishPage's inline GetCurrentWindow needs a context for the row pointer.
struct SearchWindow {
    ImGuiContext* previous = GImGui;
    SearchWindow() {
        GImGui = (ImGuiContext*)calloc(1, sizeof(ImGuiContext));
        GImGui->CurrentWindow = (ImGuiWindow*)calloc(1, sizeof(ImGuiWindow));
    }
    ~SearchWindow() {
        free(GImGui->CurrentWindow);
        free(GImGui);
        GImGui = previous;
    }
};

static int searchResetProbe() {
    using namespace menu::opt;
    SearchWindow window;
    auto draw = [](int section) {
        beginPage("search reset fixture", section, true);
        specRow("text_hold_fast");
        specRow("pause_minimized");
        endPage();
    };
    auto frame = [&](const char* phase, const char* show, const char* words, bool resetRow) {
        searchRowY = 0;
        searchShowClick = show;
        searchInput = words;
        searchPage(draw, 1);
        float resetY = -FLT_MAX;
        printf("search_rows\t%s", phase);
        for (const auto& row : rowsNow) {
            for (const auto* spec : row.specs) {
                printf("\t%s", spec->key.c_str());
                if (spec->key == "text_hold_fast") resetY = row.y;
            }
        }
        printf("\n");
        bool resetDone = finishPage(resetRow ? resetY : -FLT_MAX, resetRow);
        printf("search_finish\t%s\t%d\t%d\t%d\n", phase, resetDone, rowsNow.empty(), searchShowClick == nullptr);
    };

    opened(false);
    frame("before reset", "Only changed", "", true);
    // Check the save before another frame or process exit can write settings.
    std::ifstream ini(getenv("XG_SETTINGS"));
    for (std::string line; std::getline(ini, line);) {
        if (line.find("text_hold_fast=") == 0 || line.find("pause_minimized=") == 0)
            printf("search_ini\t%s\n", line.c_str());
    }
    frame("after reset", nullptr, "", false);
    frame("targeted query", "Every setting", "Text speed while holding confirm", false);
    return 0;
}

static int discSearchProbe() {
    using namespace menu;
    using namespace menu::opt;
    SearchWindow window;
    DiscSearch probe{};
    discSearch = &probe;
    gameRuns = true;
    searchInput = "Discs and BIOS";
    auto frame = [&](const char* phase, const char* show, bool reset) {
        probe = {phase, -FLT_MAX};
        searchRowY = 0;
        searchShowClick = show;
        drawSection(SEARCH);
        const size_t drawn = rowsNow.size();
        const bool done = finishPage(reset ? probe.otherY : -FLT_MAX, reset);
        printf("disc_frame\t%s\t%d\t%zu\t%d\t%d\t%d\t%s\n", phase, matches, drawn, changedOnly,
               done, rowsNow.empty() && !searchShowClick, setting("disc_swap"));
    };
    auto snapshot = [](const char* phase) {
        std::ifstream ini(getenv("XG_SETTINGS"));
        for (std::string line; std::getline(ini, line);)
            printf("disc_ini\t%s\t%s\n", phase, line.c_str());
    };
    opened(false);
    printf("disc_mode\t%d\n", simpleSettings());
    frame("all", "Every setting", false);
    frame("auto", "Only changed", false);
    settingsSet("disc_swap", "manual");
    settingsSave();
    snapshot("manual");
    frame("manual", nullptr, true);
    snapshot("reset"); // Before the next draw can save anything.
    frame("after", nullptr, false);
    discSearch = nullptr;
    searchInput = searchShowClick = nullptr;
    searchRowY = 0;
    return 0;
}

// Discs and BIOS over a running game ("game"), before one ("setup"), in an online session or without an executable to
// start: its rows and whether Search has Setup. Over a game the question is then opened and answered twice.
static int setupAgainProbe(const char* where) {
    using namespace menu::opt;
    gameRuns = strcmp(where, "setup") != 0;
    online = !strcmp(where, "online");
    executableFound = strcmp(where, "lost") != 0;
    SearchWindow window;
    search("Setup");
    int indexed = 0;
    for (const Entry& e : entries) indexed += e.label == "Setup" && e.section == menu::SYSTEM;
    printf("setup_index\t%d\n", indexed);
    auto draw = [](const char* click, bool rows = false) {
        cardClick = click;
        reportSetup = rows;
        drawCategory(menu::SYSTEM, "Discs and BIOS");
        reportSetup = false;
        if (click) printf("setup_click\t%s\t%d\t%d\n", click, cardClick == nullptr, setupQuestion);
        cardClick = nullptr;
    };
    draw(nullptr, true);
    if (strcmp(where, "game")) return 0;
    for (const char* answer : {"Cancel", "Restart now"}) {
        draw("Run the setup again...");
        draw(answer);
    }
    draw(nullptr);
    return 0;
}

static int pickerProbe(int first, const char* outcome) {
    using namespace menu;
    using namespace menu::opt;
    DiscSearch probe{"start", -FLT_MAX, "drive.cue"};
    discSearch = &probe;
    // Keep the real browser in the fixture directory, even on the first click.
    const std::string dir = parentDir(getenv("XG_SETTINGS"));
    snprintf(biosPath, sizeof biosPath, "%s", dir.c_str());
    snprintf(disc2Path, sizeof disc2Path, "%s", dir.c_str());
    auto frame = [&](const char* phase, const char* words, const char* click = nullptr) {
        probe.phase = phase;
        searchInput = words;
        browserClick = click;
        drawSection(SEARCH);
        printf("picker_frame\t%s\t%d\t%d\t%d\t%d\t%d\n", phase, indexReady, matches,
               browserClick == nullptr, dialogOpen(), browser.tag);
        finishPage(-FLT_MAX, false);
    };
    auto answer = [](const char* path) {
        if (!fileCallback) return false;
        const char* const paths[] = {path, nullptr}; // a null first entry is Cancel
        fileCallback(fileUser, paths, 0);
        fileCallback = nullptr;
        return true;
    };
    const int other = first == 30 ? 31 : 30;
    auto words = [](int tag) { return tag == 30 ? "kanji" : "disc2 disc_swap"; };
    auto path = [](int tag) { return tag == 30 ? "chosen.bin" : "chosen.cue"; };
    opened(false);
    frame("open", words(first), "System dialog...");
    // Bypass the disabled buttons to challenge both start functions while SDL owns the picker.
    browse(other, false, other == 30 ? biosFilters : discFilters, 2, dir.c_str());
    browseFolder(DISC_ASK_FOLDER, dir.c_str());
    frame("pending", words(other));
    if (!answer(!strcmp(outcome, "refused") ? "missing.cue" : path(first))) return 2;

    invalidateSearchIndex();
    frame("index", "\x01");
    const bool back = !strcmp(outcome, "back");
    const bool pick = !strcmp(outcome, "pick");
    frame("open other", words(other), back ? "Cancel" : "System dialog...");
    if (!back && !answer(pick ? path(other) : nullptr)) return 2;
    if (pick) {
        // Both files are waiting. Take a folder through the in-menu browser as well.
        browseFolder(DISC_ASK_FOLDER, dir.c_str());
        browserClick = "Use this folder";
        drawBrowser();
        char folder[4096];
        bool taken = browsed(DISC_ASK_FOLDER, folder, sizeof folder) && dir == folder;
        printf("picker_folder\t%d\t%d\n", taken, browsed(DISC_ASK_FOLDER, folder, sizeof folder));
    }
    frame("other", words(other));
    frame("other again", words(other));
    frame("return", words(first));
    frame("again", words(first));
    printf("picker_state\t%s\t%s\t%d\n", kromPath(), cdSwapPath(1), discMsg.error);
    discSearch = nullptr;
    return 0;
}

static int pickerLengthProbe(int tag, bool systemDialog, const char* fitting) {
    using namespace menu;
    using namespace menu::opt;
    DiscSearch probe{"start", -FLT_MAX, "drive.cue"};
    discSearch = &probe;
    opened(false);
    searchInput = tag == 30 ? "kanji" : "disc2 disc_swap";
    // Unsaved edits differ from the active settings. Keep both on refusal.
    strcpy(biosPath, "edit.bin");
    strcpy(disc2Path, "edit.cue");
    auto pick = [&](const std::string& path) {
        if (!beginDialog(tag)) return false;
        if (systemDialog) {
            const char* const paths[] = {path.c_str(), nullptr};
            dialogDone(nullptr, paths, 0);
        } else {
            browser.tag = tag;
            browserDone(path.c_str());
        }
        return true;
    };
    auto draw = [&](const char* phase) {
        probe.phase = phase;
        drawSection(SEARCH);
        finishPage(-FLT_MAX, false);
        printf("picker_state\t%s\t%s\t%s\t%s\t%s\n", phase, biosPath, disc2Path, kromPath(), cdSwapPath(1));
    };
    // Truncating the first answer would select the very file we pick on retry.
    if (!pick(std::string(fitting) + "x")) return 2;
    printf("picker_rejected\t%d\t%d\n", dialogOpen(), dialog.ready.empty());
    draw("long");
    if (!pick(fitting)) return 2;
    draw("fit");
    draw("again");

    char small[8] = "old";
    if (!pick("file.bin")) return 2;
    bool got = browsed(tag, small, sizeof small);
    printf("picker_small\t%d\t%s\t%d\t%d\n", got, small, dialogOpen(), dialog.ready.empty());
    discSearch = nullptr;
    return 0;
}

static int searchRecoveryProbe() {
    using namespace menu;
    using namespace menu::opt;
    auto frame = [](const char* phase, const char* words) {
        searchInput = words;
        cameraHeadingOffers = 0;
        drawSection(SEARCH);
        printf("search_recovery\t%s\t%d\t%zu\t%d", phase, matches, rowsNow.size(), cameraHeadingOffers);
        for (const auto& row : rowsNow)
            for (const auto* spec : row.specs) printf("\t%s", spec->key.c_str());
        finishPage(-FLT_MAX, false);
        int section = -1;
        const bool pending = takeJump(&section);
        printf("\t%d\t%d\n", pending, section == CONTROLS);
    };

    opened(false);
    pressEnter = true;
    frame("populated", "camera_invert_y");
    frame("empty", "\x01");
    frame("recovered", "camera_invert_y");
    return 0;
}

static int sectionSearchProbe(int target, const char* previousSubmenu, const char* tag,
                              int argc, char** words) {
    using namespace menu;
    using namespace menu::opt;
    SearchWindow window;
    for (int i = 0; i < argc; ++i) {
        // Search from a different submenu so a root jump must clear it.
        sectionSubmenu[target] = previousSubmenu;
        search(words[i]);
        int section = -1;
        const bool pending = takeJump(&section);
        rowsNow.clear();
        recordRowFocus = true;
        if (pending && section == target) drawSection(section);
        recordRowFocus = false;
        printf("%s-search\t%s\t%d\t%d\t%d\t%d\t%s\t%s\t%s\n", tag, words[i], matches, pending,
               section == target, inSubmenu(target), jump.submenu.c_str(), jump.group.c_str(), jump.label.c_str());
    }
    for (const Entry& e : entries)
        if (e.section == target)
            printf("%s-index\t%s\t%s\t%s\t%s\n", tag, e.submenu.c_str(), e.group.c_str(), e.label.c_str(),
                   e.keys.c_str());
    return 0;
}

static void cameraHeadingProbe() {
    using namespace menu;
    using namespace menu::opt;
    SearchWindow window;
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
    printf("camera_heading\t%d\t%d\t%d\n", broadMatches, matches, pending && section == CONTROLS);
}

static void retainedPanes() {
    using namespace menu;
    for (const char* context : {"running", "restricted", "no disc"}) {
        setup.noDisc = strcmp(context, "no disc") == 0;
        statesAvailable = strcmp(context, "running") == 0;
        cardInUse = strcmp(context, "restricted") == 0;
        for (int section : {SAVES, EXTRAS}) {
            opt::rowsNow.clear();
            extrasFallbackCalls = 0;
            printf("pane\t%s\t%s\n", context, sectionNames[section]);
            reportPanes = true;
            drawSection(section);
            reportPanes = false;
            printf("pane_end\t%d\n", extrasFallbackCalls);
        }
    }
}

static void seedCardProbe() {
    using namespace menu;
    setup.noDisc = false;
    for (int slot = 0; slot < 2; ++slot) {
        cards[slot].present = 1;
        snprintf(cards[slot].path, sizeof(cards[slot].path), "fixture-slot%d.mcd", slot + 1);
    }
    cardProbe = true;
}

static int cardImagePathProbe() {
    using namespace menu;
    seedCardProbe();
    recordCardText = true;
    auto frame = [](const char* phase, const char* click) {
        cardClick = click;
        cardText.clear();
        opt::rowsNow.clear();
        drawSection(SAVES);
        printf("card_image_frame\t%s\t%d", phase, cardClick == nullptr);
        for (const auto& value : cardText) printf("\t%s", value.c_str());
        printf("\n");
    };
    frame("idle", nullptr);
    frame("select Slot 2", "Slot 2");
    frame("select Slot 1", "Slot 1");
    return 0;
}

static int cardImageSearchProbe(char** words) {
    using namespace menu;
    SearchWindow window; // (a page opened by Search looks at it for a few frames more)
    seedCardProbe();
    // Build the index on Slot 1, then change slots through Card in with the menu still open.
    sectionSearchProbe(SAVES, "", "initial", 2, words);
    for (const char* slot : {"Slot 2", "Slot 1"}) {
        cardClick = slot;
        opt::rowsNow.clear();
        drawSection(SAVES);
        printf("card_switch\t%s\t%d\t%d\n", slot, cardClick == nullptr, cardSlot);
        sectionSearchProbe(SAVES, "", slot, 2, words);
    }
    return 0;
}

enum CardRestoreCase { RESTORE_PLAIN, RESTORE_BUSY, RESTORE_IMAGE };

static void cardRestoreProbe(CardRestoreCase kind) {
    using namespace menu;
    seedCardProbe();
    auto frame = [](const char* phase, const char* click) {
        cardClick = click;
        opt::rowsNow.clear();
        drawSection(SAVES);
        printf("card_frame\t%s\t%d\t%d\t%zu\n", phase, cardClick == nullptr,
               restorePopup, restoreCalls.size());
        cardClick = nullptr;
    };
    frame("slot", "Slot 2");
    frame("backup", "1 earlier");
    if (kind == RESTORE_IMAGE) {
        // The opener captures Slot 2's image; the confirmation then checks it against the card.
        char original[sizeof(cards[1].path)];
        snprintf(original, sizeof(original), "%s", cards[1].path);
        frame("opener", "Restore selected backup");
        snprintf(cards[1].path, sizeof(cards[1].path), "%s", "fixture-slot2-other.mcd");
        frame("changed confirm", "Restore whole card");
        snprintf(cards[1].path, sizeof(cards[1].path), "%s", original);
        cards[1].present = 0;
        frame("absent confirm", "Restore whole card");
        cards[1].present = 1;
        frame("present confirm", "Restore whole card");
    } else if (kind == RESTORE_BUSY) {
        cardInUse = true;
        frame("busy opener", "Restore selected backup");
        cardInUse = false;
        frame("idle opener", "Restore selected backup");
        cardInUse = true;
        frame("busy confirm", "Restore whole card");
        cardInUse = false;
        frame("idle confirm", "Restore whole card");
    } else {
        frame("pending", "Restore selected backup");
        frame("cancel", "Cancel");
        frame("after cancel", nullptr);
        frame("reopened", "Restore selected backup");
        frame("confirm", "Restore whole card");
    }
    cardProbe = false;
    for (const auto& call : restoreCalls)
        printf("card_restore\t%d\t%s\n", call.slot, call.basename.c_str());
}

// A backup picked on Slot 2, then a switch to Slot 1 and back: each switch lists that slot's backups
// again and drops the pick, so the opener stays disabled until a backup is picked on the slot shown.
static void cardRestoreSwitchProbe() {
    using namespace menu;
    seedCardProbe();
    auto frame = [](const char* phase, const char* click) {
        cardClick = click;
        opt::rowsNow.clear();
        drawSection(SAVES);
        printf("card_switch_frame\t%s\t%d\t%d\t%zu\t%d\t%d\n", phase, cardClick == nullptr,
               restorePopup, restoreCalls.size(), cardSlot, restoreSlot);
        cardClick = nullptr;
    };
    frame("slot 2", "Slot 2");
    frame("pick on slot 2", "1 earlier");
    frame("slot 1", "Slot 1");
    frame("slot 1 opener", "Restore selected backup");
    frame("back to slot 2", "Slot 2");
    frame("slot 2 opener", "Restore selected backup");
    frame("repick on slot 2", "1 earlier");
    frame("repicked opener", "Restore selected backup");
    cardProbe = false;
    for (const auto& call : restoreCalls)
        printf("card_switch_restore\t%d\t%s\n", call.slot, call.basename.c_str());
}

// A confirmed restore that succeeds or fails, then the frames after it. The list count is taken
// after the pick, so the first listing of Slot 2's backups cannot count as a refresh.
static void cardRestoreOutcomeProbe(bool succeeds, bool inSearch = false) {
    using namespace menu;
    seedCardProbe();
    restoreSucceeds = succeeds;
    recordCardText = true;
    static int listsAtPick;
    auto frame = [](const char* phase, const char* click) {
        cardClick = click;
        cardText.clear();
        opt::rowsNow.clear();
        drawSection(searchInput ? SEARCH : SAVES);
        int okShown = 0, failShown = 0;
        for (const auto& text : cardText) {
            okShown += text == "Synthetic restore";
            failShown += text == "Synthetic restore failed";
        }
        printf("card_outcome_frame\t%s\t%d\t%d\t%zu\t%d\t%d\t%d\t%d", phase, cardClick == nullptr,
               restorePopup, restoreCalls.size(), backupListCalls - listsAtPick, okShown, failShown,
               cardMsg.error);
        if (searchInput) printf("\t%d\t%s", opt::matches, opt::firstMatch.label.c_str());
        printf("\n");
        cardClick = nullptr;
    };
    frame("slot", "Slot 2");
    if (inSearch) {
        searchInput = "Backups";
        frame("search", nullptr); // Build the index before clicking a filtered result.
    }
    frame("backup", "1 earlier");
    listsAtPick = backupListCalls;
    frame("opener", "Restore selected backup");
    frame("confirm", "Restore whole card");
    frame("after confirm", nullptr);
    if (inSearch) {
        searchInput = "Single save";
        frame("single save", nullptr);
        searchInput = "card2";
        frame("image", nullptr);
        opt::invalidateSearchIndex();
        frame("reindex", nullptr);
    } else {
        frame("next opener", "Restore selected backup");
        if (!succeeds) {
            // The retained pick restores the same backup again.
            frame("retry confirm", "Restore whole card");
            frame("after retry", nullptr);
        }
    }
    cardProbe = false;
    recordCardText = false;
    for (const auto& call : restoreCalls)
        printf("card_outcome_restore\t%d\t%s\n", call.slot, call.basename.c_str());
}

static int cardImportProbe() {
    using namespace menu;
    seedCardProbe();
    memset(cards[0].data, 11, CARD_SIZE);
    memset(cards[1].data, 22, CARD_SIZE);
    const Card before[] = {cards[0], cards[1]};
    auto unchanged = [&](int slot) {
        const Card& a = before[slot];
        const Card& b = cards[slot];
        return memcmp(a.data, b.data, CARD_SIZE) == 0 && a.present == b.present &&
               a.flagNew == b.flagNew && a.dirty == b.dirty && strcmp(a.path, b.path) == 0;
    };
    ImportStub stub{1, 1, true};
    importStub = &stub;
    recordCardText = true;
    auto click = [](const char* label) {
        cardClick = label;
        cardText.clear();
        opt::rowsNow.clear();
        drawSection(SAVES);
        printf("card_import\tclick\t%s\t%d\t%d\n", label, cardClick == nullptr, cardSlot);
        cardClick = nullptr;
    };
    click("Slot 2");
    snprintf(savePaths[1], sizeof(savePaths[1]), "fixture-import.mcs");
    for (const char* phase : {"failure", "retry"}) {
        click("Import");
        printf("card_import_state\t%s\t%d\t%d\t%d\t%d\n", phase, unchanged(0), unchanged(1),
               cards[1].data[CARD_FRAME], cards[1].data[CARD_BLOCK]);
        for (const auto& text : cardText)
            if (text == cardMsg.text)
                printf("card_import_message\t%s\t%d\t%s\n", phase, cardMsg.error, text.c_str());
    }
    importStub = nullptr;
    recordCardText = cardProbe = false;
    cardText.clear();
    return 0;
}

static int cardDefaultPickProbe() {
    using namespace menu;
    seedCardProbe();
    cardDefaultProbe = true;
    auto frame = [](const char* phase, const char* click) {
        cardClick = click;
        cardSaveRows.clear();
        opt::rowsNow.clear();
        drawSection(SAVES);
        printf("card_default_frame\t%s\t%d\t%zu\t%zu", phase, cardClick == nullptr,
               cardSetCalls.size(), cardExportCalls.size());
        for (const auto& row : cardSaveRows) printf("\t%s", row.c_str());
        printf("\n");
        cardClick = nullptr;
    };
    frame("slot", "Slot 2");
    frame("save", "OLD-SAVE-2");
    frame("selected", nullptr);
    frame("default", "Default image");
    frame("export", "Export to this file");
    cardDefaultProbe = false;
    cardProbe = false;
    for (const auto& call : cardSetCalls) printf("card_default_set\t%s\n", call.c_str());
    for (const auto& call : cardExportCalls) printf("card_default_export\t%s\n", call.c_str());
    return 0;
}

static int cardSlotExportProbe() {
    using namespace menu;
    seedCardProbe();
    cardDefaultProbe = true;
    auto frame = [](const char* phase, const char* click) {
        cardClick = click;
        opt::rowsNow.clear();
        drawSection(SAVES);
        printf("card_slot_export_frame\t%s\t%d\t%d\t%zu\n", phase, cardClick == nullptr,
               cardSlot, cardExportCalls.size());
        cardClick = nullptr;
    };
    frame("slot 1", "Slot 1");
    frame("pick 1", "OLD-SAVE-1");
    frame("slot 2", "Slot 2");
    frame("pick 2", "OLD-SAVE-2");
    frame("back to slot 1", "Slot 1");
    frame("export 1", "Export to this file");
    frame("back to slot 2", "Slot 2");
    frame("export 2", "Export to this file");
    cardDefaultProbe = false;
    cardProbe = false;
    for (const auto& call : cardExportCalls) printf("card_slot_export\t%s\n", call.c_str());
    return 0;
}

// A path typed into a field, then its button clicked or Enter pressed: what the setter gets and the field then holds.
static int typedPathProbe(const char* field, const char* text, const char* action) {
    using namespace menu;
    const bool card = !strcmp(field, "card1"), bios = !strcmp(field, "bios");
    DiscSearch probe{"typed", -FLT_MAX, "drive.cue"};
    if (card) {
        seedCardProbe();
        cardDefaultProbe = true;
    } else {
        discSearch = &probe;
        searchInput = bios ? "kanji" : "disc2 disc_swap";
    }
    auto draw = [&] {
        opt::rowsNow.clear();
        drawSection(card ? SAVES : SEARCH);
    };
    startFolder = "/start/";
    opt::opened(false);
    draw(); // Search builds its index, which draws other Use buttons, before the row's own is clicked.
    typedInput = text;
    typedEnter = !strcmp(action, "Enter");
    if (!typedEnter) cardClick = action;
    draw();
    for (const auto& call : cardSetCalls) printf("typed_set\tcard%c\t%s\n", call[0] + 1, call.c_str() + 2);
    printf("typed_field\t%s\n", card ? imagePath[0] : bios ? biosPath : disc2Path);
    discSearch = nullptr;
    return typedInput || cardClick ? 2 : 0;
}

// F1 > Audio's Japanese discs. "use1=PATH" lists Disc 1's row by Search, types PATH in its field and presses Use, then
// draws the row again. The other steps draw both rows once: "path1=PATH" with another path in use for Disc 1, "open1"
// with its image read by the game, "opened" with the menu opened again, "page" as they are. Each step gives what was
// asked of the discs in it and what its last frame drew.
static int japaneseDiscsProbe(int argc, char** steps) {
    using namespace menu;
    SearchWindow window;
    JapaneseDiscs probe;
    japaneseDiscs = &probe;
    startFolder = "/start/";
    auto draw = [&](const char* words) {
        searchInput = words;
        opt::rowsNow.clear();
        probe.fields.clear();
        probe.texts.clear();
        if (words) drawSection(SEARCH);
        else drawCategory(AUDIO, "Japanese audio");
    };
    sectionsOpened(false);
    draw("japanese disc 1"); // Search builds its index, which draws other Use buttons, before a row's own is clicked.
    for (int i = 0; i < argc; ++i) {
        const std::string step = steps[i];
        const size_t equals = step.find('=');
        const std::string what = step.substr(0, equals);
        const char* value = equals == std::string::npos ? "" : steps[i] + equals + 1;
        const int disc = what.back() - '0';
        probe.sets.clear();
        probe.looks.clear();
        if (what == "use1" || what == "use2") {
            const std::string words = "japanese disc " + std::to_string(disc);
            typedInput = value;
            typedEnter = false;
            cardClick = "Use";
            draw(words.c_str());
            if (typedInput || cardClick) return 2;
            draw(words.c_str());
        } else {
            if (what == "path1" || what == "path2") probe.path[disc - 1] = value;
            else if (what == "open1" || what == "open2") probe.open[disc - 1] = true;
            else if (what == "opened") sectionsOpened(false);
            else if (what != "page") return 2;
            draw(nullptr);
        }
        printf("japanese_step\t%s\n", what.c_str());
        for (const auto& set : probe.sets) printf("japanese_set\t%s\n", set.c_str());
        for (const auto& look : probe.looks) printf("japanese_look\t%s\n", look.c_str());
        for (const auto& field : probe.fields) printf("japanese_field\t%s\n", field.c_str());
        for (const auto& text : probe.texts) printf("japanese_text\t%s\n", text.c_str());
    }
    japaneseDiscs = nullptr;
    searchInput = nullptr;
    return 0;
}

static int pauseModeReadbackProbe() {
    using namespace menu;
    using namespace menu::opt;
    auto readback = [](const char* phase) {
        search("pause_minimized");
        int section = DISPLAY;
        const bool pending = takeJump(&section);
        printf("pause_search\t%s\t%d\t%d\t%d\n", phase, matches, pending, section == DISPLAY);
        // With no jump, draw the category the last one opened (Picture) to check what Simple actually shows.
        pauseReadbackPhase = phase;
        drawSection(section);
        pauseReadbackPhase = nullptr;
    };
    auto selectMode = [](int choice, const char* phase) {
        clearSubmenu(SYSTEM);
        modeItem = 0;
        modeClick = choice;
        drawCategory(SYSTEM, "This menu");
        modeClick = -1;
        // Snapshot the save before the next draw or process exit.
        std::ifstream ini(getenv("XG_SETTINGS"));
        for (std::string line; std::getline(ini, line);)
            printf("pause_ini\t%s\t%s\n", phase, line.c_str());
    };

    readback("initial Advanced");
    selectMode(0, "Simple");
    readback("Simple");
    selectMode(1, "restored Advanced");
    readback("restored Advanced");
    return 0;
}

static int modeProbe(int click) {
    using namespace menu;
    using namespace menu::opt;
    gameRuns = true;
    search("audio_latency"); // Leave a jump to an Advanced-only row pending before switching.
    printf("before\t%d\t%d\n", simpleSettings(), jump.pending);
    modeClick = click;
    reportModeHelp = true;
    drawCategory(SYSTEM, "This menu");
    reportModeHelp = false;
    modeClick = -1;
    int section = -1;
    bool pending = takeJump(&section);
    printf("switch\t%s\t%d\t%d\n", modePreview.c_str(), simpleSettings(), pending);

    search("text_speed");
    pending = takeJump(&section);
    printf("text_search\t%d\t%d\n", matches, pending && section == LANGUAGE);
    search("pause_minimized");
    pending = takeJump(&section);
    printf("picture_search\t%d\t%d\n", matches,
           pending && section == DISPLAY && sectionSubmenu[DISPLAY] == "display\004Picture");
    for (const Entry& e : entries)
        printf("route\t%s\t%s\t%s\t%s\n", sectionNames[e.section], e.submenu.c_str(), e.label.c_str(), e.keys.c_str());
    search("other disc2");
    pending = takeJump(&section);
    printf("disc_search\t%d\t%d\n", matches, pending && section == SYSTEM && sectionSubmenu[SYSTEM] == "Discs and BIOS");
    if (simpleSettings()) {
        // The disc's category, opened by the jump: its index rows, every one.
        rowsNow.clear();
        const std::string open = sectionSubmenu[SYSTEM];
        drawSection(SYSTEM);
        int indexed = 0;
        for (const Entry& e : entries) indexed += e.section == SYSTEM && e.group == open;
        printf("disc_pane\t%zu\t%d\t%s\n", rowsNow.size(), indexed, open.c_str());
        reportControls = true;
        drawEveryCategory(DISPLAY);
        drawEveryCategory(LANGUAGE);
        drawSection(PRESETS);
        reportControls = false;
    }
    clearSubmenu(SYSTEM);

    // Simulate a remembered submenu and a direct request for a hidden section.
    // (A submenu of an earlier layout: System has none of its own now but About & licences.)
    sectionSubmenu[SYSTEM] = "gone";
    sectionSubmenuLabel[SYSTEM] = "Gone";
    modePreview.clear();
    rowsNow.clear();
    drawSection(SYSTEM);
    printf("stale_submenu\t%d\t%s\n", inSubmenu(SYSTEM), modePreview.c_str());
    clearSubmenu(SYSTEM);
    // Every settings section has rows in both modes (Simple: its Simple ones; the retained panes: below).
    for (int s = 0; s < SECTION_COUNT; s++) {
        if (s == SEARCH || s == SAVES || s == EXTRAS) continue;
        rowsNow.clear();
        if (s == PRESETS) drawSection(s); // (a page of its own, no categories)
        const size_t rows = s == PRESETS ? rowsNow.size() : (size_t)drawEveryCategory(s);
        printf("section\t%s\t%zu\n", sectionNames[s], rows);
    }
    retainedPanes();
    if (click == -1 && !settingsGet("menu_mode")) cameraHeadingProbe();
    return 0;
}
#endif

int main(int argc, char** argv) {
    using namespace menu::opt;
#ifdef MODE_PROBE
    if (argc == 3 && strcmp(argv[1], "--display-fullscreen") == 0)
        return displayFullscreenReadbackProbe(strcmp(argv[2], "On") == 0);
    if (argc == 2 && strcmp(argv[1], "--pause-mode-readback") == 0) return pauseModeReadbackProbe();
    if (argc == 2 && strcmp(argv[1], "--search-reset") == 0) return searchResetProbe();
    if (argc == 2 && strcmp(argv[1], "--disc-search") == 0) return discSearchProbe();
    if (argc == 3 && strcmp(argv[1], "--setup-again") == 0) return setupAgainProbe(argv[2]);
    if (argc == 4 && strcmp(argv[1], "--picker") == 0) return pickerProbe(atoi(argv[2]), argv[3]);
    if (argc == 5 && strcmp(argv[1], "--picker-length") == 0)
        return pickerLengthProbe(atoi(argv[2]), !strcmp(argv[3], "dialogDone"), argv[4]);
    if (argc == 5 && strcmp(argv[1], "--typed-path") == 0) return typedPathProbe(argv[2], argv[3], argv[4]);
    if (argc > 2 && strcmp(argv[1], "--text-images") == 0) return textImagesProbe(argc - 2, argv + 2);
    if (argc == 4 && strcmp(argv[1], "--second-language") == 0) {
        secondDialogue = argv[2];
        secondPick = argv[3];
        TextImages images;
        textImages = &images;
        drawCategory(menu::LANGUAGE, "Language");
        return 0;
    }
    if (argc == 4 && strcmp(argv[1], "--text-sources") == 0) return textSourcesProbe(atoi(argv[2]), argv[3]);
    if (argc > 2 && strcmp(argv[1], "--japanese-discs") == 0) return japaneseDiscsProbe(argc - 2, argv + 2);
    if (argc == 2 && strcmp(argv[1], "--search-recovery") == 0) return searchRecoveryProbe();
    if (argc > 2 && strcmp(argv[1], "--tv-colour") == 0)
        return sectionSearchProbe(menu::DISPLAY, "performance", "tv", argc - 2, argv + 2);
    if (argc > 2 && strcmp(argv[1], "--battle-rewards") == 0)
        return sectionSearchProbe(menu::GAMEPLAY, "multipliers", "battle", argc - 2, argv + 2);
    if (argc == 2 && strcmp(argv[1], "--no-disc-hotkeys") == 0) return hotkeysProbe();
    if (argc == 2 && strcmp(argv[1], "--card-image-path") == 0) return cardImagePathProbe();
    if (argc == 4 && strcmp(argv[1], "--card-image-search") == 0) return cardImageSearchProbe(argv + 2);
    if (argc == 2 && strcmp(argv[1], "--card-import") == 0) return cardImportProbe();
    if (argc == 2 && strcmp(argv[1], "--card-default-pick") == 0) return cardDefaultPickProbe();
    if (argc == 2 && strcmp(argv[1], "--card-slot-export") == 0) return cardSlotExportProbe();
    if (argc == 2 && strcmp(argv[1], "--card-restore") == 0) {
        cardRestoreProbe(RESTORE_PLAIN);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--card-restore-busy") == 0) {
        cardRestoreProbe(RESTORE_BUSY);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--card-restore-image") == 0) {
        cardRestoreProbe(RESTORE_IMAGE);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--card-restore-switch") == 0) {
        cardRestoreSwitchProbe();
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--card-restore-ok") == 0) {
        cardRestoreOutcomeProbe(true);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--card-restore-fail") == 0) {
        cardRestoreOutcomeProbe(false);
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "--card-restore-search") == 0) {
        cardRestoreOutcomeProbe(strcmp(argv[2], "ok") == 0, true);
        return 0;
    }
    if (argc == 1) return subtitleProbe();
    return modeProbe(argc == 2 ? atoi(argv[1]) : -1);
#endif
    if (argc == 3 && strcmp(argv[1], "--audio-base") == 0) {
        audioProbe = baseLatencyProbe = true;
        editBaseLatency = strcmp(argv[2], "edit") == 0;
        drawCategory(menu::AUDIO, "Sound");
        printf("audio-after\t%d\t%d\n", settingsInt("audio_latency_max", -1), settingsInt("audio_latency", -1));
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--audio-ceiling") == 0) {
        audioProbe = true;
        for (int frame = 0; frame < 3; ++frame) {
            editCeiling = frame == 1;
            releaseCeiling = frame == 2;
            drawCategory(menu::AUDIO, "Sound");
            printf("audio-after\t%d\t%d\n", settingsInt("audio_latency_max", -1), settingsInt("audio_latency", -1));
            // Read the actual fixture before process exit can flush pending settings.
            std::ifstream ini(getenv("XG_SETTINGS"));
            std::string ceiling, base;
            for (std::string line; std::getline(ini, line);) {
                if (line.compare(0, 18, "audio_latency_max=") == 0) ceiling = line.substr(18);
                if (line.compare(0, 14, "audio_latency=") == 0) base = line.substr(14);
            }
            printf("audio-ini\t%s\t%s\n", ceiling.c_str(), base.c_str());
        }
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--audio-volume") == 0) {
        audioProbe = volumeProbe = true;
        for (int frame = 0; frame < 3; ++frame) {
            editVolume = frame == 1;
            releaseVolume = frame == 2;
            drawCategory(menu::AUDIO, "Sound");
            // The whole INI on disk, read right after this frame is drawn: before the next frame's edit and
            // before process exit can flush pending settings. Hex of every byte, one record, nothing parsed.
            std::ifstream file(getenv("XG_SETTINGS"), std::ios::binary);
            std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            if (!file.is_open() || file.bad()) {
                printf("audio-file\tunreadable\n");
            } else {
                printf("audio-file\thex:");
                for (unsigned char c : bytes) printf("%02x", c);
                printf("\n");
            }
            printf("audio-after\t%d\t%d\t%d\n", settingsInt("volume", -1), settingsInt("audio_latency_max", -1),
                   settingsInt("audio_latency", -1));
            std::istringstream ini(bytes);
            std::string volume, ceiling, base;
            for (std::string line; std::getline(ini, line);) {
                if (line.compare(0, 7, "volume=") == 0) volume = line.substr(7);
                if (line.compare(0, 18, "audio_latency_max=") == 0) ceiling = line.substr(18);
                if (line.compare(0, 14, "audio_latency=") == 0) base = line.substr(14);
            }
            printf("audio-ini\t%s\t%s\t%s\n", volume.c_str(), ceiling.c_str(), base.c_str());
        }
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "--hold") == 0) holdClick = atoi(argv[2]);
    if (argc == 3 && strcmp(argv[1], "--vsync-wait") == 0) waitClick = atoi(argv[2]);
    lockToleranceProbe = argc >= 2 && strcmp(argv[1], "--lock-tolerance") == 0;
    if (lockToleranceProbe && argc == 3) lockToleranceClick = argv[2];
    if (argc == 3 && strcmp(argv[1], "--field-compass") == 0) compassClick = atoi(argv[2]);
    const bool vibrationProbe = argc >= 2 && strcmp(argv[1], "--vibration") == 0;
    if (vibrationProbe && argc == 3) vibrationClick = atoi(argv[2]);
    if (argc == 3 && strcmp(argv[1], "--apply-preset") == 0) return applyPresetNamed(argv[2]) ? 0 : 1;
    if (argc == 2 && strcmp(argv[1], "--reset-all") == 0) return resetAllToDefaults() > 0 ? 0 : 1;
    const struct Toggle {
        const char* flag;
        const char* key;
        int (*setting)();
    } toggles[] = {
        {"--auto-run", "auto_run", pcGameplayAutoRunSetting},
        {"--treasure-shortcut", "treasure_shortcut", [] { return settingsBool("treasure_shortcut", 0); }},
        {"--battle-music", "battle_music", pcGameplayBattleMusicSetting},
        {"--deathblow-hints", "deathblow_hints", pcGameplayDeathblowCoachSetting},
        {"--equip-pages", "equip_pages", pcGameplayEquipPagesSetting},
        {"--menu-comfort", "menu_comfort", pcGameplayMenuComfort},
        {"--party-change", "party_change_anywhere", pcGameplayPartyChangeAnywhereSetting},
    };
    const Toggle* toggle = nullptr;
    for (const auto& t : toggles)
        if (argc >= 2 && strcmp(argv[1], t.flag) == 0) toggle = &t;
    if (toggle) {
        toggleId = std::string("##") + toggle->key;
        if (argc == 3) toggleClick = atoi(argv[2]);
    }
    // The index, as the Search page makes it (a query matching no row: the filtered pass draws none).
    snprintf(query, sizeof query, "%s", "\x01");
    menu::drawSection(menu::SEARCH);
    if (lockToleranceProbe) {
        const char* stored = settingsGet("display_lock_tolerance");
        printf("lock-tolerance\tstored\t%s\n", stored ? stored : "");
        // Check the immediate save before settings' exit handler can flush it.
        std::ifstream ini(getenv("XG_SETTINGS"));
        for (std::string line; std::getline(ini, line);) {
            if (line.find("display_lock_tolerance=") == 0)
                printf("lock-tolerance\tini\t%s\n", line.c_str());
        }
        return 0;
    }
    if (vibrationProbe) {
        // Read the actual INI before an exit handler can save pending settings.
        std::ifstream ini(getenv("XG_SETTINGS"));
        std::string saved;
        for (std::string line; std::getline(ini, line);) {
            if (line.compare(0, 10, "vibration=") == 0) saved = line.substr(10);
        }
        const char* stored = settingsGet("vibration");
        printf("vibration\t%s\t%d\t%s\t%s", vibrationPreview.c_str(), rumbleMode(),
               stored ? stored : "", saved.c_str());
        for (const auto& label : vibrationSelected) printf("\t%s", label.c_str());
        printf("\n");
    }
    if (toggle) {
        // Read every line for this key before an exit handler can save pending settings.
        std::ifstream ini(getenv("XG_SETTINGS"));
        const std::string prefix = std::string(toggle->key) + "=";
        std::string saved;
        for (std::string line; std::getline(ini, line);) {
            if (line.compare(0, prefix.size(), prefix) == 0) saved += (saved.empty() ? "" : "|") + line;
        }
        const char* stored = settingsGet(toggle->key);
        printf("toggle\t%s\t%d\t%s\t%s", togglePreview.c_str(), toggle->setting(), stored ? stored : "", saved.c_str());
        for (const auto& label : toggleSelected) printf("\t%s", label.c_str());
        printf("\n");
    }
    const char* storedHold = settingsGet("text_hold_fast");
    printf("hold\t%s\t%s\t%d\t%s\n", holdPreview.c_str(), holdSelected.c_str(), pcGameplayTextHold(),
           storedHold ? storedHold : "");
    printf("wait-preview\t%s\n", waitPreview.c_str());
    for (const auto& label : waitSelected) printf("wait-selected\t%s\n", label.c_str());
    for (int request : waitRequests) printf("wait-request\t%d\n", request);
    printf("compass\t%s\t%d", compassPreview.c_str(), pcFieldCompassAnchor());
    for (const auto& label : compassSelected) printf("\t%s", label.c_str());
    printf("\n");
    for (size_t i = 0; i < entries.size(); i++) {
        const Entry& e = entries[i];
        std::string items;
        for (const std::string& it : entriesOf[i]) items += (items.empty() ? "" : "|") + clean(it);
        printf("row\t%s\t%s\t%s\t%s\t%s\t%s\n", menu::sectionNames[e.section], clean(e.submenu).c_str(),
               clean(e.group).c_str(), clean(e.label).c_str(), clean(e.keys).c_str(), items.c_str());
    }
    for (const Spec& s : table()) {
        std::string names, values;
        for (int i = 0; s.names != nullptr && i < s.count; i++) {
            names += (i ? "|" : "") + clean(s.names[i]);
            values += (i ? "|" : "") + (s.texts != nullptr ? std::string(s.texts[i]) : std::to_string(s.values ? s.values[i] : i));
        }
        printf("spec\t%s\t%d\t%s\t%d\t%d\t%s\t%s\t%d\t%s\t%d\n", s.key.c_str(), s.tracked ? 1 : 0, s.label ? s.label : "",
               s.text() ? 1 : 0, s.def != nullptr ? 1 : 0, names.c_str(), values.c_str(), s.defValue, s.defText,
               s.simple ? 1 : 0);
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
# Data of skin.cpp's (not linked) a table names, as skin.cpp has it, and menu.cpp's function that names a control.
SKIN_DATA = re.search(r"^const char\* const menuPointerNames\[MENU_POINTER_COUNT\] = \{.*\};$",
                      (UI / "skin.cpp").read_text(encoding="utf-8"), re.M)
CONTROL_KEYS = re.search(r"^std::string controlKeysText\(.*?^\}$",
                         (UI / "menu.cpp").read_text(encoding="utf-8"), re.M | re.S)
SECTION_DATA = re.search(r"^const char\* const sectionNames\[SECTION_COUNT\] = \{[^}]*\};",
                         (UI / "menu.cpp").read_text(encoding="utf-8"), re.M)
fx.TEMPLATES["table"] = TABLE_FX.replace(
    "@SKIN_DATA@", SKIN_DATA.group(0) if SKIN_DATA else "#error no menuPointerNames").replace(
    "@CONTROL_KEYS@", CONTROL_KEYS.group(0) if CONTROL_KEYS else "#error no controlKeysText").replace(
    "@SECTION_DATA@", SECTION_DATA.group(0) if SECTION_DATA else "#error no sectionNames")
fx.SOURCES["table"] = [OPTIONS, SECTIONS]
# This private helper has the same name in sections.cpp and states.cpp.
fx.TEMPLATES["mode"] = (
    "#define MODE_PROBE\n#define beginModal statesBeginModal\n"
    f'#include "{UI / "states.cpp"}"\n'
    "#undef beginModal\n"
) + fx.TEMPLATES["table"]
fx.SOURCES["mode"] = [OPTIONS, SECTIONS, UI / "gametext.cpp"]

# discFormat, when a case sets it, is a catalog's translation of the disc lists' label.
WIZARD_FX = fx.COMMON.replace("const char* l10nText(const char* english) { return english; }",
                              r"""static const char* discFormat;
const char* l10nText(const char* english) {
    return discFormat && !strcmp(english, "%s Disc %d: %s") ? discFormat : english;
}""") + r"""
static const char* clickCombo;
static const char* clickItem;
static const char* activeCombo;
static bool applyPreset, presetPopup, reportChoices;
static const char* clickButton;
static const char* biosAction;
static const char* biosInput;
static bool reportWizard, validDisc;
static int fixtureJapaneseDiscs;
static const char* fixtureRegion = "US";
static const char* fixtureDisc = "test-disc.cue";
// The BIOS search cases ("beside"): the BIOS images there are, and what the BIOS folder and BIOS rows show.
static bool besideCase;
static std::vector<std::string> biosFiles;
static std::string biosHint, biosShown;
static std::vector<std::string> biosStatus; // the lines under Status, for the pre-game menu's BIOS page ("without")
// The other disc cases ("other", with the above): the other disc the drive has and the one in the folder, what the
// player types in Other image, and the Found list's disc chosen. A path with "gone" in it is no image, one with "mod"
// a mod's edition, its name a text of its own for each disc.
static bool otherCase, chooseFound;
static const char* driveOther;
static const char* folderOther;
static const char* otherInput;
static char fixtureMods[2][12] = {"Fixture mod", "Fixture mod"};
// The Disc folder cases ("folder", with the BIOS search's): the other release's disc there is, and what the player
// types in Disc folder, with Enter or without. Every folder searched is logged.
static bool folderCase, folderEnter;
static const char* otherRelease;
static const char* folderInput;
// The other release's disc cases ("found", with the BIOS search's): the images there are besides the starting disc,
// each read from its path ("jp-" the Japanese release's, else the US one's; "disc2" Disc 2, else Disc 1; "mod" a
// translation's), and how often one was looked for or verified since the last draw.
static bool foundCase;
static std::vector<std::string> foundImages;
static int discLooks;
// The translation cases ("pairs"): the images in the disc folder, in the search's order, each this build's release and
// read from its path ("Disc 2" Disc 2, else Disc 1; "mod" a known translation's).
static bool pairsCase;
static std::vector<std::string> pairImages;
// The chosen disc cases ("chosen", with the BIOS search's): the images there are, in the search's order, each this
// build's release and read from its path ("Disc 2" Disc 2, else Disc 1; "mod" a mod's edition); the place in the
// Starting disc list of the disc clicked (-1: none, and again after the click), the one in the Found list, and what the
// player types in Starting image. A button is then pressed once (Other image has a Verify too). "JP" or "US" in a path
// makes it that release's; with one of the other release (chosenOther) its executable is there too unless --single.
// The translation cases include a mod in the text search too, or there alone for "text-only".
static bool chosenCase, chosenOther, clickOnce;
static std::vector<std::string> chosenImages;
static const char* chosenText;
static int choosePlace = -1, foundPlace;
static const char* firstInput;
// Their "list" step logs the entries of Starting disc and of Found as the player reads them. "copy" in a path makes it
// an image of one edition, by whatever path; the others have none the fixture could tell a copy by.
static bool listImages;
// The Preset row's cases ("presets"): the entry of the open list the cursor is on, the Preset row's help and the lines
// of the question are logged.
static bool presetsCase;
static const char* focusItem;
static std::string lastItem;
static int disabledDepth, nextSection, configureCalls, closeCalls;
static std::string wizardDraw, wizardHelp; // each control and text of a frame, in order, and the help box's texts
static bool errorColour;
static bool legendPad, touchPad, gamepad; // the last page's cases ("later"): what the player uses, and a controller there
static std::vector<int> fullscreenCalls;
static SDL_WindowFlags fakeWindowFlags = SDL_WINDOW_FULLSCREEN;
static char windowToken;
static SDL_Window* const fakeWindow = reinterpret_cast<SDL_Window*>(&windowToken);

namespace skin {
@SKIN_DATA@
const ImVec4 textHint{}, textError{}, textGood{}, textWarning{}, textDimmed{};
bool beginCombo(const char* id, const char* preview, ImGuiComboFlags, float) {
    if (reportWizard) wizardDraw += std::string(id) + "|";
    bool observe = reportChoices && (!strcmp(id, "##upscale") || !strcmp(id, "##fullscreen"));
    if (observe) printf("preview\t%s\t%s\n", id, preview);
    if (listImages && !strcmp(id, "##starting-disc")) printf("starting_value\t%s\n", preview);
    if (!observe && (!clickCombo || strcmp(clickCombo, id))) return false;
    activeCombo = id;
    return true;
}
bool comboItem(const char* label, bool selected) {
    lastItem = label;
    if (listImages && !strcmp(activeCombo, "##starting-disc")) printf("starting_item\t%d\t%s\n", selected, label);
    if (reportChoices && selected) printf("selected\t%s\t%s\n", activeCombo, label);
    if (choosePlace >= 0 && !strcmp(activeCombo, "##starting-disc")) return choosePlace-- == 0;
    return clickCombo && !strcmp(clickCombo, activeCombo) && !strcmp(clickItem, label);
}
void endCombo() { activeCombo = nullptr; }
static bool foundItem(const std::string& shown, int index, bool selected) {
    if (listImages) printf("found_item\t%d\t%d\t%d\t%s\n", index, !disabledDepth, selected, shown.c_str());
    if (!chooseFound || index != foundPlace) return false;
    chooseFound = false;
    if (chosenCase) printf("chosen_enabled\t%d\n", !disabledDepth);
    return !disabledDepth;
}
bool selectableName(const char* name, int index, bool selected) {
    return menu::opt::pg.rowLabel == "Found" && foundItem(name, index, selected);
}
// Found drawn by labels instead: ImGui shows one as far as its first "##".
bool selectable(const char* label, bool selected, ImGuiSelectableFlags, ImVec2) {
    const char* const item = strstr(label, "##found");
    return item && foundItem(std::string(label, strstr(label, "##")), atoi(item + strlen("##found")), selected);
}
}

// A BIOS search case's text in the row `row`, without its translation context.
static bool inTable;
static void keepBiosText(const char* row, std::string& shown, const char* fmt, va_list args) {
    if (!besideCase || !inTable || menu::opt::pg.rowLabel != row) return;
    char text[4096];
    vsnprintf(text, sizeof text, fmt, args);
    const char* context = strchr(text, '\004');
    shown = context ? context + 1 : text;
}

ImGuiContext* GImGui;
namespace ImGui {
void TextDisabled(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    keepBiosText("BIOS", biosShown, fmt, args);
    va_end(args);
}
bool BeginTable(const char*, int, ImGuiTableFlags, const ImVec2&, float) { return inTable = true; }
void EndTable() { inTable = false; }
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
bool IsItemFocused() { return focusItem && lastItem == focusItem; }
bool InputText(const char* id, char* buf, size_t size, ImGuiInputTextFlags flags, ImGuiInputTextCallback, void*) {
    if (otherInput && buf == menu::setup.other) {
        snprintf(buf, size, "%s", otherInput); // typed, neither Enter nor Verify pressed
        otherInput = nullptr;
        return false;
    }
    if (firstInput && buf == menu::setup.first) {
        snprintf(buf, size, "%s", firstInput); // typed, Enter not pressed
        firstInput = nullptr;
        return false;
    }
    if (folderInput && buf == menu::setup.imageDir) {
        snprintf(buf, size, "%s", folderInput); // in the field at once, as each character typed is
        folderInput = nullptr;
        return folderEnter && (flags & ImGuiInputTextFlags_EnterReturnsTrue);
    }
    if (!biosInput || buf != menu::biosPath || strcmp(id, "##path")) return false;
    snprintf(buf, size, "%s", biosInput);
    biosInput = nullptr;
    return !strcmp(biosAction, "Enter") && (flags & ImGuiInputTextFlags_EnterReturnsTrue);
}
bool Button(const char* label, const ImVec2&) {
    if (const char* context = strchr(label, '\004')) label = context + 1;
    if (reportWizard) wizardDraw += std::string(label) + "|";
    const bool thisRow = !biosAction || menu::opt::pg.rowLabel == "BIOS (kanji)"; // Other disc has a Use button too.
    if (clickButton && thisRow && !disabledDepth && !strcmp(label, clickButton)) {
        if (biosAction || clickOnce) clickButton = nullptr;
        return true;
    }
    return presetPopup && applyPreset && !strcmp(label, "Apply");
}
void BeginDisabled(bool disabled) {
    disabledDepth = (disabledDepth << 1) | disabled;
}
void EndDisabled() { disabledDepth >>= 1; }
void TextUnformatted(const char* text, const char*) {
    if (reportWizard) wizardDraw += std::string(text) + "|";
    if (besideCase && inTable && menu::opt::pg.tail && menu::opt::pg.rowLabel == "BIOS" && text != nullptr) {
        const char* context = strchr(text, '\004');
        biosShown = context ? context + 1 : text;
    }
}
void PushStyleColor(ImGuiCol, const ImVec4& colour) { errorColour = &colour == &skin::textError; }
void PopStyleColor(int) { errorColour = false; }
}
void wrappedText(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    keepBiosText("BIOS", biosShown, fmt, args);
    va_end(args);
    std::string status;
    va_start(args, fmt);
    keepBiosText("Status", status, fmt, args);
    va_end(args);
    if (!status.empty()) biosStatus.push_back(status);
    if (reportWizard) {
        char text[4096];
        va_start(args, fmt);
        vsnprintf(text, sizeof text, fmt, args);
        va_end(args);
        wizardDraw += std::string(errorColour ? "error: " : "") + text + "|";
    }
    if (!biosAction || menu::opt::pg.rowLabel != "BIOS (kanji)") return;
    printf("bios_message\t%d\t", menu::biosMsg.error);
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    printf("\n");
}
namespace menu {
@SECTION_DATA@
SDL_Window* window() { return fakeWindow; }
void hint(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    if (chosenCase && (opt::pg.rowLabel == "Disc folder" || opt::pg.rowLabel == "Found")) {
        printf("chosen_hint\t%s\t", opt::pg.rowLabel.c_str());
        vprintf(fmt, args);
        printf("\n");
    } else {
        keepBiosText("BIOS folder", biosHint, fmt, args);
    }
    va_end(args);
    if (reportWizard) {
        char text[4096];
        va_start(args, fmt);
        vsnprintf(text, sizeof text, fmt, args);
        va_end(args);
        wizardHelp += std::string(text) + "|";
    }
    if (!presetsCase || opt::pg.rowLabel != "Preset") return;
    printf("preset_help\t");
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    printf("\n");
}
void overrideNote(const char*) {}
void textLines(const char* text) {
    if (reportWizard) wizardDraw += std::string(text) + "|";
    if (besideCase && opt::pg.rowLabel == "Status") biosStatus.push_back(text);
    if (presetsCase) printf("preset_line\t%s\n", text);
}
void gameTextLanguageRow(const char*, const std::vector<FoundTranslation>& found, bool*) {
    if (reportWizard) wizardDraw += "Game text language|";
    if (!pairsCase) return;
    for (const FoundTranslation& pair : found)
        printf("pair\t%s\t%s\t%s\n", pair.name.c_str(), pair.paths[0].c_str(), pair.paths[1].c_str());
}
void showSetupSection(int section) { nextSection = section; }
void openPreGameSettings() { ++configureCalls; }
void closeMenu() { ++closeCalls; }
bool menuUsesPad() { return legendPad; }
bool gameTextUseTranslation(const char* name, const char* disc1, const char* disc2, char*, size_t) {
    printf("translation\t%s\t%s\t%s\n", name, disc1, disc2);
    return true;
}
}
extern "C" {
const char* gameTextOtherRegion() { return !strcmp(fixtureRegion, "US") ? "JP" : "US"; }
int touchShown(void) { return touchPad; }
bool SDLCALL SDL_HasGamepad(void) { return gamepad; }
""" + SETUP_PATH_FX + r"""
static CdImageInfo chosenInfo(const std::string& path) {
    CdImageInfo info{};
    snprintf(info.region, sizeof info.region, "%s", path.find("JP") != std::string::npos ? "JP"
             : path.find("US") != std::string::npos ? "US" : fixtureRegion);
    info.disc = path.find("Disc 2") != std::string::npos ? 2 : 1;
    info.mod = path.find("mod") != std::string::npos ? fixtureMods[info.disc - 1] : nullptr;
    return info;
}
GtImage* gtImageOpen(const char* path, char*, size_t) {
    return chosenCase && strstr(path, "copy") ? reinterpret_cast<GtImage*>(&windowToken) : nullptr;
}
uint64_t gtImageIdentity(GtImage* image) { return image != nullptr ? 1 : 0; }
// The switch to the other release, answered in its cases alone (0, and nothing set, in the others): the executable, the
// text categories' names, and each release's layout setting as pad.c reads and saves it.
const char* engineOtherRelease(void) { return chosenOther ? "fixture" : nullptr; }
const char* gameTextCategoryKey(int category) {
    static const char* const keys[GT_CATEGORIES] = {"dialogue", "battle", "menus", "names"};
    return chosenOther ? keys[category] : nullptr;
}
int padRegionalControls(int japaneseGame) {
    return chosenOther ? settingsBool(japaneseGame ? "us_controls_jp" : "jp_controls_us", 0) : 0;
}
void padSetRegionalControls(int japaneseGame, int on) {
    if (!chosenOther) return;
    settingsSetInt(japaneseGame ? "us_controls_jp" : "jp_controls_us", on ? 1 : 0);
    settingsSave();
}
int cdVerifyPair(const char* first, const char* other, const char* region, CdImageInfo* info,
                 char* why, size_t size) {
    if (chosenCase) { // both infos, as the real one fills them; two editions are a pair to it
        const char* const images[] = {first, other};
        memset(info, 0, 2 * sizeof *info);
        for (int i = 0; i < 2 && (i == 0 || (images[i] && images[i][0])); i++) {
            if (!cdVerifyImage(images[i], &info[i], why, size)) return 0;
            if (i == 0 && region && strcmp(info[0].region, region)) {
                snprintf(why, size, "This is a %s disc; this game build requires %s images.", info[0].region, region);
                return 0;
            }
            if (i == 1 && (info[1].disc == info[0].disc || strcmp(info[1].region, info[0].region))) {
                snprintf(why, size, "Fixture pair rejected");
                return 0;
            }
        }
        return 1;
    }
    if (!validDisc || strcmp(first, fixtureDisc)) {
        snprintf(why, size, "Fixture disc rejected");
        return 0;
    }
    if (otherCase) { // both infos, as the real one fills them
        const char* const images[] = {first, other};
        memset(info, 0, 2 * sizeof *info);
        for (int i = 0; i < 2 && images[i] && images[i][0]; i++) {
            info[i].disc = strstr(images[i], "disc2") ? 2 : 1;
            info[i].mod = strstr(images[i], "mod") ? fixtureMods[i] : nullptr;
            snprintf(info[i].region, sizeof info[i].region, "%s", fixtureRegion);
            if (strstr(images[i], "gone") || (i == 1 && info[1].disc == info[0].disc)) {
                snprintf(why, size, "Fixture pair rejected");
                return 0;
            }
        }
        return 1;
    }
    info[0].disc = 1;
    snprintf(info[0].region, sizeof info[0].region, "%s", region);
    return 1;
}
int cdSetupIsBios(const char* path) {
    return !strcmp(path, "test-bios.bin") || std::find(biosFiles.begin(), biosFiles.end(), path) != biosFiles.end();
}
// The BIOS search cases' disc and BIOS images, found by their paths alone (nothing is read); none in the others.
int cdSetupFindImages(const char* dir, CdSetupImage* out, int max) {
    if (chosenCase) {
        int count = 0;
        const std::string under = std::string(dir) + "/";
        for (const std::string& path : chosenImages) {
            if (count == max || path.compare(0, under.size(), under)) continue;
            snprintf(out[count].path, sizeof out[count].path, "%s", path.c_str());
            out[count++].info = chosenInfo(path);
        }
        return count;
    }
    if (folderCase) printf("folder_search\timages\t%s\n", dir);
    if (!besideCase || !dir[0] || strncmp(fixtureDisc, dir, strlen(dir))) return 0;
    snprintf(out->path, sizeof out->path, "%s", fixtureDisc);
    snprintf(out->info.region, sizeof out->info.region, "%s", fixtureRegion);
    out->info.disc = 1;
    if (!folderOther) return 1;
    snprintf(out[1].path, sizeof out[1].path, "%s", folderOther);
    out[1].info = out->info;
    out[1].info.disc = 2;
    return 2;
}
// The "found" and "chosen" cases' images, by their paths alone (nothing is read); none in the others.
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    if (chosenCase) {
        const bool there = std::find(chosenImages.begin(), chosenImages.end(), path) != chosenImages.end();
        *info = there ? chosenInfo(path) : CdImageInfo{};
        if (!there) snprintf(why, size, "Fixture image missing");
        return there;
    }
    if (!foundCase) return 0;
    discLooks++;
    *info = {};
    if (std::find(foundImages.begin(), foundImages.end(), path) == foundImages.end()) {
        snprintf(why, size, "Fixture image missing");
        return 0;
    }
    snprintf(info->region, sizeof info->region, "%s", strstr(path, "jp-") ? "JP" : "US");
    info->disc = strstr(path, "disc2") ? 2 : 1;
    info->mod = strstr(path, "mod") ? fixtureMods[0] : nullptr;
    return 1;
}
static std::string folderAbove(const std::string& path) { return path.substr(0, path.find_last_of('/')); }
// Where cd/verify.c looks: the image's folder, the one above and the folders in both.
int cdFindImageBeside(const char* image, const char* region, int disc, char* out, size_t size) {
    if (!foundCase) return 0;
    discLooks++;
    const std::string dir = folderAbove(image), above = folderAbove(dir);
    for (const std::string& path : foundImages) {
        const std::string in = folderAbove(path), over = folderAbove(in);
        CdImageInfo info;
        char why[64];
        if ((in != dir && in != above && over != dir && over != above) ||
            !cdVerifyImage(path.c_str(), &info, why, sizeof why) || strcmp(info.region, region) || info.disc != disc)
            continue;
        snprintf(out, size, "%s", path.c_str());
        return 1;
    }
    return 0;
}
// The Disc folder cases' disc of the other release, found from any folder above it, the "found" cases' images
// under the folder, and the "pairs" cases' images; none in the others.
int cdSetupFindTextImages(const char* dir, CdSetupImage* out, int max) {
    if (chosenText && max && !strncmp(chosenText, dir, strlen(dir))) {
        snprintf(out->path, sizeof out->path, "%s", chosenText);
        out->info = chosenInfo(chosenText);
        return 1;
    }
    if (pairsCase) {
        int count = 0;
        for (const std::string& path : pairImages) {
            if (count == max) break;
            CdSetupImage& image = out[count++];
            image = {};
            snprintf(image.path, sizeof image.path, "%s", path.c_str());
            snprintf(image.info.region, sizeof image.info.region, "%s", fixtureRegion);
            image.info.disc = path.find("Disc 2") != std::string::npos ? 2 : 1;
            image.info.mod = path.find("mod") != std::string::npos ? fixtureMods[0] : nullptr;
        }
        return count;
    }
    if (foundCase) {
        discLooks++;
        int count = 0;
        const std::string under = std::string(dir) + "/";
        for (const std::string& path : foundImages) {
            char why[64];
            if (count == max || path.compare(0, under.size(), under)) continue;
            snprintf(out[count].path, sizeof out[count].path, "%s", path.c_str());
            count += cdVerifyImage(path.c_str(), &out[count].info, why, sizeof why);
        }
        return count;
    }
    if (!folderCase) return 0;
    printf("folder_search\ttexts\t%s\n", dir);
    const size_t n = strlen(dir);
    if (!n || strncmp(otherRelease, dir, n) || (dir[n - 1] != '/' && otherRelease[n] != '/')) return 0;
    *out = {};
    snprintf(out->path, sizeof out->path, "%s", otherRelease);
    snprintf(out->info.region, sizeof out->info.region, "%s", gameTextOtherRegion());
    out->info.disc = 1;
    return 1;
}
int cdSetupPartner(const CdSetupImage* found, int count, int i) {
    if (chosenCase) { // the other disc of its edition
        for (int j = 0; j < count; j++)
            if (found[j].info.disc != found[i].info.disc && !found[j].info.mod == !found[i].info.mod &&
                !strcmp(found[j].info.region, found[i].info.region)) return j;
        return -1;
    }
    return !otherCase ? 0 : count > 1 ? 1 - i : -1;
}
int cdSetupPick(const CdSetupImage* found, int count, const char* region, int* first, int* other) {
    if (!besideCase || count == 0) return 0;
    *first = 0;
    while (chosenCase && region && strcmp(found[*first].info.region, region))
        if (++*first == count) return 0;
    *other = chosenCase ? cdSetupPartner(found, count, *first) : count > 1 ? 1 : -1;
    return 1;
}
int cdSetupFindBios(const char* dir, char* out, size_t size) {
    if (!besideCase) return 0;
    printf("bios_search\t%s\n", dir);
    for (const std::string& file : biosFiles) {
        const size_t cut = file.find_last_of("/\\");
        if (file.substr(0, cut ? cut : 1) != dir) continue;
        snprintf(out, size, "%s", file.c_str());
        return 1;
    }
    return 0;
}
int cdInsertDisc(const char*) { return besideCase; }
int cdSwapSetOther(const char* path) {
    if (otherCase) { // saved, as the real one does
        settingsSet("disc2", path);
        settingsSave();
    }
    return besideCase;
}
int kromSetBios(const char* path) {
    if (biosAction) printf("bios_call\t%s\n", path);
    if (strcmp(path, "none") && !cdSetupIsBios(path)) return 0;
    settingsSet("bios", path);
    return 1;
}
const char* cdSwapPath(int disc) { return disc == 0 ? fixtureDisc : driveOther; }
const PortDataReport* portDataReport(void) { static PortDataReport report{}; return &report; }
// Battle voices: synthetic Japanese-disc discovery and settings-backed regional setters that log each call.
// In the "found" cases it answers as cd/regional.c: a path set is verified alone, else a disc beside the starting one.
int regionalSourceFoundBeside(int disc, const char* startingImage) {
    if (presetsCase) return fixtureJapaneseDiscs >> (disc - 1) & 1; // (a bit for each disc)
    if (!foundCase) return fixtureJapaneseDiscs;
    discLooks++;
    const char* configured = settingsGet(disc == 1 ? "japanese_disc1" : "japanese_disc2");
    CdImageInfo info;
    char path[4096], why[64];
    if (configured && *configured)
        return cdVerifyImage(configured, &info, why, sizeof why) && !strcmp(info.region, "JP") && info.disc == disc;
    return cdFindImageBeside(startingImage, "JP", disc, path, sizeof path);
}
int regionalBattleEnabled(void) { return settingsInt("japanese_battle_voices", 0); }
int regionalMovieEnabled(void) { return presetsCase && settingsInt("japanese_cutscene_audio", 0); }
int regionalSubtitlesEnabled(void) { return presetsCase ? settingsInt("cutscene_subtitles", 0) : 0; }
void regionalSetBattle(int on) {
    printf("call\tregionalSetBattle(%d)\n", on);
    settingsSetInt("japanese_battle_voices", on ? 1 : 0);
    settingsSave();
}
void regionalSetMovie(int on) { printf("call\tregionalSetMovie(%d)\n", on); }
void regionalSetSubtitles(int track) { printf("call\tregionalSetSubtitles(%d)\n", track); }
void regionalSetCaptionLanguage(const char* code) { printf("call\tregionalSetCaptionLanguage(%s)\n", code); }
SDL_Window* presentWindow(void) { return fakeWindow; }
SDL_WindowFlags SDLCALL SDL_GetWindowFlags(SDL_Window* window) {
    return window == fakeWindow ? fakeWindowFlags : 0;
}
int presentSetFullscreen(int fullscreen) {
    fullscreenCalls.push_back(fullscreen);
    if (fullscreen) fakeWindowFlags |= SDL_WINDOW_FULLSCREEN;
    else fakeWindowFlags &= ~SDL_WINDOW_FULLSCREEN;
    return 1;
}
}

static void reportSettings() {
    const char* upscale = settingsGet("upscale");
    printf("settings\t%s\t%d\t%zu\n", upscale ? upscale : "(unset)",
           settingsInt("fullscreen", -1), fullscreenCalls.size());
}

static void fullscreenFrame(const char* phase) {
    printf("%s\n", phase);
    menu::setupWizardStep2();
    const char* upscale = settingsGet("upscale");
    printf("upscale\t%s\n", upscale ? upscale : "(unset)");
    printf("window\t%d\t%d\n", (fakeWindowFlags & SDL_WINDOW_FULLSCREEN) != 0,
           (fakeWindowFlags & ~SDL_WINDOW_FULLSCREEN) == SDL_WINDOW_RESIZABLE);
    printf("fullscreen calls");
    for (int fullscreen : fullscreenCalls) printf("\t%d", fullscreen);
    printf("\n");
}

static void wizardFrame(int step, const char* button) {
    clickButton = button;
    wizardDraw.clear();
    wizardHelp.clear();
    nextSection = -1;
    if (step == 0) menu::setupWizardStep1();
    else if (step == 1) menu::setupWizardStep2();
    else menu::wizardSubmenu(step);
    printf("frame\t%d\t%d\t%d\t%d\t%s\n", nextSection, configureCalls, closeCalls,
           menu::discSetupAccepted(), wizardDraw.c_str());
    printf("help\t%s\n", wizardHelp.c_str());
    clickButton = nullptr;
}

// Step 1 as it is drawn, and what its two BIOS rows show.
static void biosFrame(const char* phase) {
    biosHint.clear();
    biosShown.clear();
    wizardFrame(0, nullptr);
    printf("bios_rows\t%s\t%s\t%s\t%s\n", phase, menu::setup.biosDir, biosHint.c_str(), biosShown.c_str());
}

// Draw F1's real row with the wizard's settings-backed BIOS validation.
static int biosProbe(const char* action, const char* path) {
    using namespace menu;
    opt::openCategory(SYSTEM, "Discs and BIOS");
    biosAction = action;
    biosInput = path;
    if (!strcmp(action, "pick") || !strcmp(action, "cancel")) {
        biosInput = "edit.bin"; // An unsubmitted edit must not be applied on Cancel.
        if (!beginDialog(30)) return 2;
        const char* const paths[] = {!strcmp(action, "pick") ? path : nullptr, nullptr};
        dialogDone(nullptr, paths, 0);
    } else if (strcmp(action, "Enter")) {
        clickButton = action;
    }
    systemSection();
    return biosInput || clickButton || dialogOpen() || !dialog.ready.empty() ? 2 : 0;
}

int main(int argc, char** argv) {
    GImGui = (ImGuiContext*)calloc(1, sizeof(ImGuiContext));
    GImGui->CurrentWindow = (ImGuiWindow*)calloc(1, sizeof(ImGuiWindow));
    if (argc == 4 && !strcmp(argv[1], "bios")) return biosProbe(argv[2], argv[3]);
    if (argc > 1) {
        if (!strcmp(argv[1], "fullscreen")) {
            fakeWindowFlags |= SDL_WINDOW_RESIZABLE;
            reportChoices = true;
            printf("saved fullscreen\t%d\n", settingsInt("fullscreen", -1));
            fullscreenFrame("Initial draw");
            clickCombo = "##fullscreen";
            clickItem = "Off";
            fullscreenFrame("Select Off");
            clickCombo = clickItem = nullptr;
            fullscreenFrame("Idle after Off");
            return 0;
        }
        if (!strcmp(argv[1], "readback")) {
            printf("mode\t%d\n", menu::simpleSettings());
            return 0;
        }
        reportWizard = true;
        fixtureRegion = argv[2];
        if (!strcmp(argv[1], "battle") && argc == 5) {
            // A returning Advanced profile's step 1, Japanese discs reported found or not, one optional pick.
            fixtureJapaneseDiscs = !strcmp(argv[3], "1");
            validDisc = true;
            menu::discSetupOpened(fixtureRegion, false, false);
            if (strcmp(argv[4], "-")) {
                clickCombo = "##wizard_battle_voices";
                clickItem = argv[4];
            }
            wizardFrame(menu::WIZARD_LANGUAGE, nullptr);
            clickCombo = clickItem = nullptr;
            return 0;
        }
        if (!strcmp(argv[1], "later") && argc == 4) {
            // The last page as it is drawn for the keyboard, a "controller", the "touch" pad, or "both" of these.
            validDisc = true;
            menu::discSetupOpened(fixtureRegion, false, false);
            legendPad = strcmp(argv[3], "keyboard") != 0;
            touchPad = !strcmp(argv[3], "touch") || !strcmp(argv[3], "both");
            gamepad = !strcmp(argv[3], "controller") || !strcmp(argv[3], "both");
            wizardFrame(1, nullptr);
            return 0;
        }
        if (!strcmp(argv[1], "beside") && argc >= 6) {
            // The setup opened with the disc in the drive ("drive") or without one, a disc folder given ("-": none),
            // then Next and Start Game. The arguments after the folder are the BIOS images there are.
            besideCase = validDisc = true;
            fixtureDisc = argv[4];
            biosFiles.assign(argv + 6, argv + argc);
            menu::discSetupOpened(fixtureRegion, strcmp(argv[3], "drive") != 0, false);
            biosFrame("opened");
            if (strcmp(argv[5], "-")) {
                menu::discSetupCommand("setup-folder", argv[5]);
                biosFrame("folder");
            }
            wizardFrame(0, "Next");
            wizardFrame(1, "Start Game");
            return 0;
        }
        if (!strcmp(argv[1], "again") && argc >= 4) {
            // The setup opened without a disc in the drive, then steps of two arguments, and Next and Start Game: "put" a
            // BIOS image where none was, "disc" the one disc there is from then on, "enter" a path in Disc folder (with
            // Enter), "next" (Next on step 1; Back is step 1 drawn by a later "enter") or "refused" (Start Game while
            // the disc is rejected). Then whether the question about the BIOS was asked.
            using namespace menu;
            besideCase = validDisc = true;
            fixtureDisc = argv[3];
            discSetupOpened(fixtureRegion, true, false);
            for (int i = 4; i + 1 < argc; i += 2) {
                if (!strcmp(argv[i], "put")) {
                    biosFiles.push_back(argv[i + 1]);
                } else if (!strcmp(argv[i], "disc")) {
                    fixtureDisc = argv[i + 1];
                } else if (!strcmp(argv[i], "enter")) {
                    folderEnter = true;
                    folderInput = argv[i + 1];
                    wizardFrame(0, nullptr);
                    if (folderInput) return 2; // the page has no such row
                } else if (!strcmp(argv[i], "next")) {
                    wizardFrame(0, "Next");
                } else if (!strcmp(argv[i], "refused")) {
                    validDisc = false;
                    wizardFrame(1, "Start Game");
                    validDisc = true;
                } else {
                    return 2;
                }
            }
            wizardFrame(0, "Next");
            wizardFrame(1, "Start Game");
            printf("bios_asked\t%d\n", setup.askBios);
            return 0;
        }
        if (!strcmp(argv[1], "without") && argc >= 5) {
            // The setup opened with the disc in the drive ("drive") or without one, the BIOS images there are up to "--",
            // then steps of two arguments: on the pre-game menu's BIOS page "choose" (Without a BIOS: No or Yes) or
            // "type" (BIOS image's text, not used), else a setup command and its argument. Then the image and Status as
            // the page shows them, and the menu's Start: whether it was taken and the question about the BIOS asked.
            using namespace menu;
            besideCase = validDisc = true;
            fixtureDisc = argv[4];
            int i = 5;
            for (; i < argc && strcmp(argv[i], "--"); i++) biosFiles.push_back(argv[i]);
            discSetupOpened(fixtureRegion, strcmp(argv[3], "drive") != 0, false);
            for (i++; i + 1 < argc; i += 2) {
                if (!strcmp(argv[i], "choose")) {
                    clickCombo = "##setup-without";
                    clickItem = argv[i + 1];
                    const bool before = setup.withoutBios;
                    setupBios();
                    clickCombo = clickItem = nullptr;
                    if (setup.withoutBios == before) return 2; // the page has no such row or choice
                } else if (!strcmp(argv[i], "type")) {
                    copyPath(setup.bios, argv[i + 1]);
                } else {
                    discSetupCommand(argv[i], argv[i + 1]);
                }
            }
            biosStatus.clear();
            setupBios();
            printf("without_page\t%s", setup.bios);
            for (const std::string& line : biosStatus) printf("\t%s", line.c_str());
            printf("\n");
            setupStart();
            printf("without_start\t%d\t%d\n", discSetupAccepted(), setup.askBios);
            return 0;
        }
        if (!strcmp(argv[1], "other") && argc >= 7) {
            // The setup opened with the disc in the drive ("drive") or without one, the other disc the drive has and
            // the one in the folder ("-": none), then steps of two arguments, and Next and Start Game. A step is a
            // setup command and its argument, or on the Discs page "type" (Other image's text) or "found" (a click).
            besideCase = otherCase = validDisc = true;
            fixtureDisc = argv[4];
            driveOther = strcmp(argv[5], "-") ? argv[5] : nullptr;
            folderOther = strcmp(argv[6], "-") ? argv[6] : nullptr;
            menu::discSetupOpened(fixtureRegion, strcmp(argv[3], "drive") != 0, false);
            for (int i = 7; i + 1 < argc; i += 2) {
                const bool type = !strcmp(argv[i], "type");
                chooseFound = !strcmp(argv[i], "found");
                if (type) otherInput = argv[i + 1];
                if (type || chooseFound) menu::setupDiscs();
                else menu::discSetupCommand(argv[i], argv[i + 1]);
                if (otherInput || chooseFound) return 2; // the page has no such row
                printf("other_step\t%s\t%s\t%s\n", argv[i], argv[i + 1], menu::setup.other);
            }
            wizardFrame(0, "Next");
            wizardFrame(1, "Start Game");
            return 0;
        }
        if (!strcmp(argv[1], "chosen") && argc >= 6) {
            // The setup opened without a disc in the drive, its pages the wizard's ("wizard") or the pre-game menu's
            // ("menu"), the one BIOS image there is, optionally "--single", the disc images up to "--", then steps
            // of two arguments. Each draws the page once, except the setup-folder command, and "list", which draws both
            // pages for their lists, its argument the label's translation ("": none). A final "status" reports
            // the open setup without pressing Start. A switch ends the steps with the folder handed to the other
            // release's setup and how often the menu was closed.
            using namespace menu;
            besideCase = chosenCase = clickOnce = true;
            const bool wizard = !strcmp(argv[3], "wizard");
            biosFiles = {argv[4]};
            int i = 5;
            const bool single = !strcmp(argv[i], "--single");
            if (single) i++;
            for (; i < argc && strcmp(argv[i], "--"); i++) {
                if (strstr(argv[i], "mod")) chosenText = argv[i];
                if (!strstr(argv[i], "text-only")) chosenImages.push_back(argv[i]);
                if (!single && strcmp(chosenInfo(argv[i]).region, fixtureRegion)) chosenOther = true;
            }
            discSetupOpened(fixtureRegion, true, false);
            for (i++; i + 1 < argc && !setup.releaseSwitch; i += 2) {
                if (!strcmp(argv[i], "list")) {
                    listImages = true;
                    discFormat = argv[i + 1][0] ? argv[i + 1] : nullptr;
                    clickCombo = "##starting-disc";
                    clickItem = ""; // open, nothing clicked
                    wizardFrame(0, nullptr);
                    clickCombo = clickItem = nullptr;
                    setupDiscs();
                    listImages = false;
                    continue;
                }
                const bool command = !strcmp(argv[i], "setup-folder");
                const bool verify = !strcmp(argv[i], "verify");
                const bool search = !strcmp(argv[i], "search");
                folderEnter = !strcmp(argv[i], "enter");
                chooseFound = !strcmp(argv[i], "found");
                if (command) {
                    discSetupCommand(argv[i], argv[i + 1]);
                } else if (folderEnter || search) {
                    folderInput = argv[i + 1];
                } else if (chooseFound) {
                    foundPlace = atoi(argv[i + 1]);
                } else if (verify) {
                    firstInput = argv[i + 1];
                } else if (!strcmp(argv[i], "other")) {
                    otherInput = argv[i + 1];
                } else if (!strcmp(argv[i], "browse")) {
                    if (!beginDialog(40)) return 2;
                    const char* const paths[] = {argv[i + 1], nullptr};
                    dialogDone(nullptr, paths, 0);
                } else if (!strcmp(argv[i], "choose")) {
                    clickCombo = "##starting-disc";
                    clickItem = ""; // by its place, no label
                    choosePlace = atoi(argv[i + 1]);
                } else return 2;
                if (!command && wizard) {
                    wizardFrame(0, nullptr);
                } else if (!command) {
                    clickButton = verify ? "Verify" : search ? "Search" : nullptr;
                    setupDiscs();
                }
                // The page has no such row, list, place or button.
                if (folderInput || chooseFound || firstInput || otherInput || clickButton || choosePlace >= 0 ||
                    !dialog.ready.empty()) return 2;
                clickCombo = clickItem = nullptr;
                printf("chosen_step\t%s\t%s\n", setup.first, setup.other);
            }
            char handed[4096];
            if (discSetupReleaseSwitch(handed, sizeof handed)) {
                printf("chosen_switch\t%s\t%d\n", handed, closeCalls);
                return 0;
            }
            if (i < argc && !strcmp(argv[i], "status")) {
                printf("chosen_open\t%d\t%s\t%s\t%s\n", closeCalls, setup.first, setup.other, setup.message.text);
                return 0;
            }
            if (wizard) {
                wizardFrame(0, "Next");
                wizardFrame(1, "Start Game");
            } else {
                setupStart();
            }
            printf("chosen_start\t%d\t%d\n", discSetupAccepted(), setup.askBios);
            return 0;
        }
        if (!strcmp(argv[1], "folder") && argc >= 6) {
            // The setup opened with the disc in the drive ("drive") or without one, and the other release's disc there
            // is, then step 1 drawn once for each step of two arguments: "type" a path in Disc folder, "enter" one (with
            // Enter), "browse" to one, or "draw" alone. The folders searched are logged after their step.
            using namespace menu;
            besideCase = folderCase = validDisc = true;
            fixtureDisc = argv[4];
            otherRelease = argv[5];
            discSetupOpened(fixtureRegion, strcmp(argv[3], "drive") != 0, false);
            for (int i = 6; i + 1 < argc; i += 2) {
                printf("folder_step\t%s\t%s\n", argv[i], argv[i + 1]);
                folderEnter = !strcmp(argv[i], "enter");
                if (folderEnter || !strcmp(argv[i], "type")) folderInput = argv[i + 1];
                if (!strcmp(argv[i], "browse")) {
                    if (!beginDialog(42)) return 2;
                    const char* const paths[] = {argv[i + 1], nullptr};
                    dialogDone(nullptr, paths, 0);
                }
                wizardFrame(0, nullptr);
                if (folderInput || dialogOpen() || !dialog.ready.empty()) return 2; // the page has no such row
            }
            return 0;
        }
        if (!strcmp(argv[1], "found") && argc >= 4) {
            // The setup opened with the disc in the drive, then steps of two arguments: "put" an image where none was,
            // "enter" a path in Disc folder (with Enter), or "draw" alone. The last two draw step 1 once.
            using namespace menu;
            besideCase = foundCase = validDisc = true;
            fixtureDisc = argv[3];
            discSetupOpened(fixtureRegion, false, false);
            for (int i = 4; i + 1 < argc; i += 2) {
                if (!strcmp(argv[i], "put")) {
                    foundImages.push_back(argv[i + 1]);
                    continue;
                }
                folderEnter = !strcmp(argv[i], "enter");
                if (folderEnter) folderInput = argv[i + 1];
                discLooks = 0;
                menu::setupWizardStep1();
                wizardFrame(menu::WIZARD_LANGUAGE, nullptr);
                printf("disc_looks\t%d\n", discLooks);
                if (folderInput) return 2; // the page has no such row
            }
            return 0;
        }
        if (!strcmp(argv[1], "pairs") && argc >= 4) {
            // The setup opened without a disc, a disc folder with the images of the arguments given, and step 1 drawn.
            pairsCase = true;
            pairImages.assign(argv + 3, argv + argc);
            menu::discSetupOpened(fixtureRegion, true, false);
            menu::discSetupCommand("setup-folder", "/games");
            menu::setupWizardStep1();
            wizardFrame(menu::WIZARD_LANGUAGE, nullptr);
            return 0;
        }
        if (!strcmp(argv[1], "typed") && argc == 6) {
            // A BIOS image and a translation's two discs typed, neither used nor verified: then Use this translation,
            // and Start. The BIOS is there by the text typed and by its whole path.
            using namespace menu;
            startFolder = "/start/";
            validDisc = true;
            fixtureDisc = "/games/xeno/disc1.cue";
            biosFiles = {argv[3], std::string(startFolder) + argv[3]};
            discSetupOpened(fixtureRegion, true, false);
            discSetupCommand("setup-first", fixtureDisc);
            copyPath(setup.bios, argv[3]);
            copyPath(setup.translation[0], argv[4]);
            copyPath(setup.translation[1], argv[5]);
            snprintf(setup.translationName, sizeof setup.translationName, "Typed");
            setup.enteringTranslation = true;
            wizardFrame(menu::WIZARD_LANGUAGE, "Use this translation");
            return discSetupCommand("setup-start", "") ? 0 : 2;
        }
        if (!strcmp(argv[1], "presets") && argc == 4) {
            // The last page: the Preset row's help with its list closed, then with the cursor on each entry, and each
            // entry's question. None is applied. Then F1's page, which the setup's Settings show too: the questions of
            // its own, in the setup and in the game, and those of the pre-game menu's page.
            using namespace menu;
            presetsCase = validDisc = true;
            fixtureJapaneseDiscs = atoi(argv[3]);
            discSetupOpened(fixtureRegion, false, false);
            printf("preset_closed\n");
            wizardFrame(1, nullptr);
            clickCombo = "##preset";
            for (const opt::Preset& preset : opt::presets()) {
                clickItem = "";
                focusItem = preset.name;
                printf("preset_open\t%s\n", preset.name);
                wizardFrame(1, nullptr);
                clickItem = preset.name;
                printf("preset_ask\t%s\n", preset.name);
                wizardFrame(1, nullptr);
                presetPopup = false;
            }
            clickCombo = nullptr;
            for (const char* when : {"before", "pregame", "running"}) {
                setup.startupMenu = !strcmp(when, "pregame");
                setup.accepted = !strcmp(when, "running");
                for (int i = 0; i < (int)opt::presets().size(); ++i) {
                    printf("preset_f1\t%s\t%s\n", when, opt::presets()[i].name);
                    opt::askPreset(i);
                    if (setup.startupMenu) setupPresets();
                    else presetsSection();
                    presetPopup = false;
                }
            }
            return 0;
        }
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
            wizardFrame(menu::WIZARD_LANGUAGE, nullptr);
            wizardFrame(menu::WIZARD_ACCESSIBILITY, nullptr);
            wizardFrame(menu::WIZARD_CONTROLS, nullptr);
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
fx.TEMPLATES["wizard"] = WIZARD_FX.replace(
    "@SKIN_DATA@", SKIN_DATA.group(0) if SKIN_DATA else "#error no menuPointerNames").replace(
    "@SECTION_DATA@", SECTION_DATA.group(0) if SECTION_DATA else "#error no sectionNames")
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
                                   ("menu_font_scale", ("140", "85"), "1\t0")):
        ini.write_bytes(b"menu_scale=140\nmenu_font_scale=120\n")
        actual = (probe(key), stored())
        check(actual == (["before\t1\t1", f"after\t{changed}"], expected),
              f"Menu sizes restore: {key} resets its value and clears its changed status", repr(actual))


OWN = {OPTIONS.name, SECTIONS.name}
MOVIES = UI / "movies.cpp"
LITERAL_ROW = ('opt::specRow("movie_replacements")', 'opt::row("Pack movies", "movie_replacements")')

# The movie pack's status rows: production movies.cpp (moviePackRows) over synthetic MoviePackStats, its
# hint() formatting as menu.cpp's does (tr() of the format), l10nText a catalog the test writes from a
# built-in .po (one entry a line: context, msgid, msgstr), with a context's fallback to the word alone.
MOVIES_FX = r"""
@INCLUDES@
#include <fstream>
#include <map>
#include <stdarg.h>
#include <string>
#include <vector>
static MoviePackStats probeStats;
static std::map<std::string, std::string> catalog;
static std::vector<std::string> hints;
static const char* lookup(const std::string& context, const char* english) {
    auto hit = catalog.find(context + '\t' + english);
    if (hit == catalog.end() && !context.empty()) hit = catalog.find(std::string("\t") + english);
    return hit != catalog.end() ? hit->second.c_str() : english;
}
extern "C" {
long fixtureStub(const char*) { return 0; }
const char* l10nText(const char* key) {
    const char* end = strchr(key, '\x04');
    return end ? lookup(std::string(key, end), end + 1) : lookup("", key);
}
const char* l10nTextIn(const char* context, const char* english) { return lookup(context, english); }
void moviePackStats(MoviePackStats* out) { *out = probeStats; }
}
namespace menu {
namespace opt {
bool specRow(const char* key, bool, bool) { return strcmp(key, "movie_replacements") == 0; }
}
void hint(const char* fmt, ...) {
    char text[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, tr(fmt), ap);
    va_end(ap);
    hints.emplace_back(text);
}
}
static void draw(const char* name, int active, int disc, int stream, int w, const char* format) {
    probeStats = MoviePackStats{};
    probeStats.active = active;
    probeStats.disc = disc;
    probeStats.stream = stream;
    probeStats.w = w;
    probeStats.h = w ? 240 : 0;
    snprintf(probeStats.format, sizeof probeStats.format, "%s", format);
    if (disc > 0)  // as moviepack.c writes it
        snprintf(probeStats.message, sizeof probeStats.message, "disc %d stream %d: %s", disc, stream,
                 active ? "pictures from the pack" : "no pictures in the pack");
    hints.clear();
    menu::moviePackRows();
    printf("case\t%s\t%zu", name, hints.size());
    for (const std::string& h : hints) printf("\t%s", h.c_str());
    printf("\n");
}
int main(int argc, char** argv) {
    if (argc == 2) {
        std::ifstream in(argv[1]);
        std::string line;
        while (std::getline(in, line)) {
            size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
            if (b != std::string::npos) catalog[line.substr(0, b)] = line.substr(b + 1);
        }
    }
    draw("none", 0, 0, 0, 0, "");
    draw("frame", 1, 1, 7, 320, "PNG");
    draw("first", 1, 2, 12, 0, "PNG");
    draw("first-noformat", 1, 2, 12, 0, "");
    draw("missing", 0, 1, 3, 0, "");
    draw("fmt-av1-stats", 1, 1, 7, 320, "AV1 video");
    draw("fmt-av1-first", 1, 2, 12, 0, "AV1 video");
    draw("fmt-nodec-first", 1, 2, 12, 0, "AV1 video (no decoder in this build)");
    draw("fmt-nodec-stats", 1, 1, 7, 320, "AV1 video (no decoder in this build)");
    draw("fmt-none-stats", 1, 1, 7, 320, "");
    draw("fmt-unknown-first", 1, 2, 12, 0, "WEBP");
    return 0;
}
"""
fx.TEMPLATES["movies"] = MOVIES_FX
fx.SOURCES["movies"] = [MOVIES]
MOVIE_CONTEXT = "movie pack status"
# case -> its last-movie row's msgid, disc and stream (the probe's draws); "none" has no row
MOVIE_ROWS = {
    "frame": ("Last movie: disc %d stream %d: pictures from the pack", 1, 7),
    "first": ("Last movie: disc %d stream %d: pictures from the pack.", 2, 12),
    "first-noformat": ("Last movie: disc %d stream %d: pictures from the pack.", 2, 12),
    "missing": ("Last movie: disc %d stream %d: no pictures in the pack.", 1, 3),
}
# The rows as the previous code showed them in English ("Last movie: %s" of moviepack.c's message).
MOVIE_ENGLISH = {
    "frame": "Last movie: disc 1 stream 7: pictures from the pack",
    "first": "Last movie: disc 2 stream 12: pictures from the pack.",
    "first-noformat": "Last movie: disc 2 stream 12: pictures from the pack.",
    "missing": "Last movie: disc 1 stream 3: no pictures in the pack.",
}
# The other hints each case draws after the row: none (the pack's folder), frame (stats, folder),
# first (format, folder), first-noformat (folder), missing (folder).
MOVIE_COUNTS = {"none": 1, "frame": 3, "first": 3, "first-noformat": 2, "missing": 2}
# The format name each case draws: case -> (english name as moviepack.c writes it, "stats" row "<name>, 320x240: "
# or "first" row "<name>."); the hint after the last-movie row is at index 1.
MOVIE_FORMAT_CASES = {
    "frame": ("PNG", "stats"),
    "first": ("PNG", "first"),
    "fmt-av1-stats": ("AV1 video", "stats"),
    "fmt-av1-first": ("AV1 video", "first"),
    "fmt-nodec-first": ("AV1 video (no decoder in this build)", "first"),
    "fmt-nodec-stats": ("AV1 video (no decoder in this build)", "stats"),
    "fmt-none-stats": ("pictures", "stats"),
    "fmt-unknown-first": ("WEBP", "first"),
}
MOVIE_FORMAT_CONTEXT = "movie pack format"
MOVIE_OLD_ROW ='            hint(s.active && s.w > 0 ? "Last movie: %s" : "Last movie: %s.", s.message);\n'


def movie_catalog(work: Path, lang: str, drop_new: bool = False) -> Path:
    """A built-in catalog's usable entries as the probe reads them; drop_new leaves out the movie rows'."""
    out = work / f"movies-{lang}{'-without-rows' if drop_new else ''}.tsv"
    lines = []
    for e in l10n.read_po(l10n.LANG_DIR / f"{lang}.po"):
        if not e.msgid or l10n.usable(e) is not None or (drop_new and e.msgctxt in (MOVIE_CONTEXT, MOVIE_FORMAT_CONTEXT)):
            continue
        if any(c in s for s in (e.msgctxt or "", e.msgid, e.msgstr) for c in "\t\n"):
            continue
        lines.append(f"{e.msgctxt or ''}\t{e.msgid}\t{e.msgstr}\n")
    out.write_text("".join(lines), encoding="utf-8")
    return out


def movie_rows(exe: Path, catalog: Path | None) -> dict[str, list[str]]:
    p = fx.run([exe, *([catalog] if catalog else [])], 120, env={"PATH": "/usr/bin:/bin"})
    if p.returncode != 0:
        raise fx.Broken(f"movie rows probe: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    rows = {}
    for f in (line.split("\t") for line in p.stdout.splitlines()):
        if f[0] == "case" and len(f) >= 3 and f[2].isdigit() and int(f[2]) == len(f) - 3:
            rows[f[1]] = f[3:]
    return rows


def movie_case_checks(rows: dict[str, list[str]], expected: dict[str, str], name: str, check) -> None:
    none = rows.get("none")
    check(none is not None and len(none) == MOVIE_COUNTS["none"],
          f"Movie status {name}: no last-movie row before a movie was seen", repr(none))
    for case, want in expected.items():
        got = rows.get(case)
        check(got is not None and len(got) == MOVIE_COUNTS[case] and got[0] == want,
              f"Movie status {name} {case}: the last-movie row and the rows after it", f"{got!r} vs {want!r}")


def movie_format_checks(rows: dict[str, list[str]], names: dict[str, str], name: str, check) -> None:
    """The format name in the statistics row and the "%s." row, each shown as names maps it (English: itself)."""
    for case, (english, kind) in MOVIE_FORMAT_CASES.items():
        shown = names.get(english, english)
        got = rows.get(case)
        # The statistics row's own sentence is a catalog entry too ("PNG、320x240: ..." in ja): the name opens it
        # and the size follows; the "%s." row is the name and a full stop.
        want = f"{shown}" if kind == "stats" else f"{shown}."
        ok = got is not None and len(got) >= 2 and (
            got[1].startswith(shown) and "320x240" in got[1][len(shown):len(shown) + 10]
            if kind == "stats" else got[1] == want)
        check(ok, f"Movie format {name} {case}: the {kind} row shows {shown!r}", f"{got!r} vs {want!r}")


def movie_row_checks(fixtures: fx.Fixtures, exe: Path, work: Path, check) -> None:
    english = {case: fmt % (disc, stream) for case, (fmt, disc, stream) in MOVIE_ROWS.items()}
    check(english == MOVIE_ENGLISH, "Movie status: the English formats print the previous English rows",
          repr(english))
    movie_case_checks(movie_rows(exe, None), MOVIE_ENGLISH, "English", check)
    movie_format_checks(movie_rows(exe, None), {}, "English", check)
    translated: dict[str, dict[str, str]] = {}
    for lang in ("ja", "de", "es"):
        names = {e.msgid: e.msgstr for e in l10n.read_po(l10n.LANG_DIR / f"{lang}.po")
                 if e.msgctxt == MOVIE_FORMAT_CONTEXT and l10n.usable(e) is None}
        check(sorted(names) == ["AV1 video", "AV1 video (no decoder in this build)", "pictures"],
              f"Movie format {lang}: the catalog names the three AV1/fallback names under {MOVIE_FORMAT_CONTEXT!r}",
              repr(names))
        check(all(names[n] != n for n in names), f"Movie format {lang}: every name differs from the English",
              repr(names))
        movie_format_checks(movie_rows(exe, movie_catalog(work, lang)), names, lang, check)
        movie_format_checks(movie_rows(exe, movie_catalog(work, lang, drop_new=True)), {},
                            f"{lang} without the entries (English)", check)
    for lang in ("ja", "de"):
        table = {e.msgid: e.msgstr for e in l10n.read_po(l10n.LANG_DIR / f"{lang}.po")
                 if e.msgctxt == MOVIE_CONTEXT and l10n.usable(e) is None}
        check(sorted(table) == sorted({fmt for fmt, _, _ in MOVIE_ROWS.values()}),
              f"Movie status {lang}: the catalog translates every row under msgctxt {MOVIE_CONTEXT!r}", repr(table))
        want = {case: table.get(fmt, fmt) % (disc, stream) for case, (fmt, disc, stream) in MOVIE_ROWS.items()}
        check(all(want[case] != MOVIE_ENGLISH[case] for case in want),
              f"Movie status {lang}: every expected row differs from the English", repr(want))
        translated[lang] = want
        movie_case_checks(movie_rows(exe, movie_catalog(work, lang)), want, lang, check)
        movie_case_checks(movie_rows(exe, movie_catalog(work, lang, drop_new=True)), MOVIE_ENGLISH,
                          f"{lang} without the rows' entries (English)", check)
    # Control: the previous row (moviepack.c's English sentence through %s) fails the translated case.
    text = MOVIES.read_text(encoding="utf-8")
    start = text.find("            // The last movie's stream")
    end = text.find("            if (s.active && s.w > 0) {", start)
    if start < 0 or end < 0:
        check(False, "control raw-english-row: the row's block is in movies.cpp")
        return
    copy = work / "raw-english-row-movies.cpp"
    copy.write_text(text[:start] + MOVIE_OLD_ROW + text[end:], encoding="utf-8")
    try:
        old_exe, _ = fixtures.build("movies", "raw-english-row", {MOVIES: copy})
        missed: list[str] = []
        movie_case_checks(movie_rows(old_exe, movie_catalog(work, "ja")), translated["ja"], "ja",
                          lambda ok, what, detail="": None if ok else missed.append(what))
        check(len(missed) == len(MOVIE_ROWS) and all(m.startswith("Movie status ja ") for m in missed),
              "control raw-english-row: the previous row fails every translated ja row (and only those)",
              "; ".join(missed))
    except fx.Broken as e:
        check(False, "control raw-english-row: the changed copy builds and runs to the end", str(e))
    # Control: showing s.format raw fails the translated format rows (and only those whose name has an entry).
    raw = text.replace('trc("movie pack format", s.format[0] != \'\\0\' ? s.format : "pictures")',
                       's.format[0] != \'\\0\' ? s.format : "pictures"')
    raw = raw.replace('trc("movie pack format", s.format)', "s.format")
    if raw.count('trc("movie pack format", s.format') or raw == text:
        check(False, "control raw-format: the format names' trc() calls are in movies.cpp")
        return
    copy = work / "raw-format-movies.cpp"
    copy.write_text(raw, encoding="utf-8")
    try:
        old_exe, _ = fixtures.build("movies", "raw-format", {MOVIES: copy})
        ja = {e.msgid: e.msgstr for e in l10n.read_po(l10n.LANG_DIR / "ja.po")
              if e.msgctxt == MOVIE_FORMAT_CONTEXT and l10n.usable(e) is None}
        missed = []
        movie_format_checks(movie_rows(old_exe, movie_catalog(work, "ja")), ja, "ja",
                            lambda ok, what, detail="": None if ok else missed.append(what))
        check(len(missed) == 5 and all(m.startswith("Movie format ja ") for m in missed),
              "control raw-format: the raw s.format fails every translated name (five rows) and no other",
              "; ".join(missed))
    except fx.Broken as e:
        check(False, "control raw-format: the changed copy builds and runs to the end", str(e))


# The key bindings' key names and the key-capture note (sections.cpp keyLabel and captureEvent): production
# sections.cpp over the real SDL's names (every scancode SDL names), l10nText a catalog written from a built-in .po as
# the movie rows' (movie_catalog), with a context's fallback to the word alone; padKeyReserved true for three keys.
KEYS_FX = r"""
@INCLUDES@
#include <fstream>
#include <map>
#include <string>
static std::map<std::string, std::string> catalog;
static const char* lookup(const std::string& context, const char* english) {
    auto hit = catalog.find(context + '\t' + english);
    if (hit == catalog.end() && !context.empty()) hit = catalog.find(std::string("\t") + english);
    return hit != catalog.end() ? hit->second.c_str() : english;
}
static const SDL_Scancode reserved[] = {SDL_SCANCODE_RETURN, SDL_SCANCODE_A, SDL_SCANCODE_F1};
extern "C" {
long fixtureStub(const char*) { return 0; }
const char* l10nText(const char* key) {
    const char* end = strchr(key, '\x04');
    return end ? lookup(std::string(key, end), end + 1) : lookup("", key);
}
const char* l10nTextIn(const char* context, const char* english) { return lookup(context, english); }
int padKeyReserved(SDL_Scancode key) {
    for (SDL_Scancode k : reserved)
        if (k == key) return 1;
    return 0;
}
}
int main(int argc, char** argv) {
    if (argc == 2) {
        std::ifstream in(argv[1]);
        std::string line;
        while (std::getline(in, line)) {
            size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
            if (b != std::string::npos) catalog[line.substr(0, b)] = line.substr(b + 1);
        }
    }
    for (int k = 1; k < SDL_SCANCODE_COUNT; ++k) {
        const char* name = SDL_GetScancodeName((SDL_Scancode)k);
        if (name != nullptr && name[0] != '\0') printf("name\t%s\t%s\n", name, menu::keyLabel((SDL_Scancode)k));
    }
    for (SDL_Scancode k : reserved) {
        menu::cap.active = true;
        menu::cap.gamepad = false;
        menu::cap.note[0] = '\0';
        SDL_Event e{};
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.scancode = k;
        menu::captureEvent(&e);
        printf("note\t%s\t%s\n", SDL_GetScancodeName(k), menu::cap.note);
    }
    return 0;
}
"""
fx.TEMPLATES["keys"] = KEYS_FX
fx.SOURCES["keys"] = [SECTIONS]
KEY_CONTEXT = "key"
KEY_NOTE = "%s is a hotkey: choose another key."
# sections.cpp's translated key name and note, and the previous code (SDL's English name, the English note).
KEY_OLD = (('? trc("key", name) : "?";', '? name : "?";'),
           ('tr("%s is a hotkey: choose another key."), keyLabel(k));',
            '"%s is a hotkey: choose another key.", SDL_GetScancodeName(k));'))


def key_rows(exe: Path, catalog: Path | None) -> tuple[dict[str, str], dict[str, str]]:
    p = fx.run([exe, *([catalog] if catalog else [])], 120, env={"PATH": "/usr/bin:/bin"})
    if p.returncode != 0:
        raise fx.Broken(f"key names probe: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    names: dict[str, str] = {}
    notes: dict[str, str] = {}
    for f in (line.split("\t") for line in p.stdout.splitlines()):
        if len(f) == 3 and f[0] in ("name", "note"):
            (names if f[0] == "name" else notes)[f[1]] = f[2]
    return names, notes


def key_case_checks(names: dict[str, str], notes: dict[str, str], entries: dict[str, str], note: str, name: str,
                    check) -> None:
    """Every SDL name shown as its msgctxt "key" entry (none: unchanged, never another sense's word), Return and Escape
    among them, a one-character name and F1 unchanged, and the capture note's sentence around the shown name."""
    check(len(names) > 100 and all(n in names for n in ("Return", "Escape", "A", "F1")),
          f"Key names {name}: the probe lists SDL's names", repr(sorted(names)[:12]))
    wrong = {n: s for n, s in names.items() if s != entries.get(n, n)}
    check(not wrong, f"Key names {name}: every key name shows its \"key\" entry, any other unchanged",
          repr(sorted(wrong.items())[:12]))
    for n in ("Return", "Escape"):
        check(names.get(n) == entries.get(n, n), f"Key names {name} {n}: shown as {entries.get(n, n)!r}",
              repr(names.get(n)))
    for n in ("A", "F1"):
        check(names.get(n) == n, f"Key names {name} {n}: unchanged", repr(names.get(n)))
    for n in ("Return", "A", "F1"):
        want = note % entries.get(n, n)
        check(notes.get(n) == want, f"Key capture note {name} {n}: {want!r}", repr(notes.get(n)))


def key_name_checks(fixtures: fx.Fixtures, exe: Path, work: Path, check) -> None:
    prefix = KEY_CONTEXT + l10n.CONTEXT_END
    table = sorted(k[len(prefix):] for k in l10n.extract([SECTIONS]) if k.startswith(prefix))
    check("Return" in table and "Escape" in table
          and not any(len(n) == 1 or (n[0] == "F" and n[1:].isdigit()) for n in table),
          "Key names: sections.cpp's table names the word keys, no one-character name or F key", repr(table))
    names, notes = key_rows(exe, None)
    key_case_checks(names, notes, {}, KEY_NOTE, "English", check)
    translated: dict[str, tuple[dict[str, str], str]] = {}
    for lang in ("ja", "de"):
        po = [e for e in l10n.read_po(l10n.LANG_DIR / f"{lang}.po") if not e.obsolete and l10n.usable(e) is None]
        entries = {e.msgid: e.msgstr for e in po if e.msgctxt == KEY_CONTEXT}
        note = next((e.msgstr for e in po if not e.msgctxt and e.msgid == KEY_NOTE), KEY_NOTE)
        missing = [n for n in table if n not in entries]
        check(not missing and note != KEY_NOTE and entries.get("Return") not in (None, "Return")
              and entries.get("Escape") not in (None, "Escape"),
              f"Key names {lang}: the catalog translates the table's names and the capture note", repr(missing))
        translated[lang] = (entries, note)
        names, notes = key_rows(exe, movie_catalog(work, lang))
        key_case_checks(names, notes, entries, note, lang, check)
    # Control: the previous code (SDL's English name, the English note) fails the translated cases, and only those.
    text = SECTIONS.read_text(encoding="utf-8")
    if any(text.count(new) != 1 for new, _ in KEY_OLD):
        check(False, "control raw-key-names: keyLabel's trc() and the note's tr() are in sections.cpp once")
        return
    raw = text
    for new, old in KEY_OLD:
        raw = raw.replace(new, old)
    copy = work / "raw-key-names-sections.cpp"
    copy.write_text(raw, encoding="utf-8")
    try:
        old_exe, _ = fixtures.build("keys", "raw-key-names", {SECTIONS: copy})
        for lang, (entries, note) in translated.items():
            missed: list[str] = []
            names, notes = key_rows(old_exe, movie_catalog(work, lang))
            key_case_checks(names, notes, entries, note, lang,
                            lambda ok, what, detail="": None if ok else missed.append(what))
            check(len(missed) == 6 and not any(m.endswith(": unchanged") or "probe lists" in m for m in missed),
                  f"control raw-key-names: the previous code fails the translated {lang} names and notes (only those)",
                  "; ".join(missed))
        missed = []
        names, notes = key_rows(old_exe, None)
        key_case_checks(names, notes, {}, KEY_NOTE, "English",
                        lambda ok, what, detail="": None if ok else missed.append(what))
        check(not missed, "control raw-key-names: the previous code shows the same English", "; ".join(missed))
    except fx.Broken as e:
        check(False, "control raw-key-names: the changed copy builds and runs to the end", str(e))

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
        self.lock_tolerance = []
        self.compass = []
        self.vibration = []
        self.toggle = []
        self.audio_draw = []
        for line in out.splitlines():
            f = line.split("\t")
            if f[0] in ("audio-slider", "audio-apply", "audio-after", "audio-ini", "audio-release", "audio-file"):
                self.audio_draw.append(f)
            if f[0] == "row" and len(f) == 7:
                self.rows.append({"section": f[1], "submenu": f[2], "group": f[3], "label": f[4], "keys": f[5].split(),
                                  "items": [i for i in f[6].split("|") if i]})
            elif f[0] == "spec" and len(f) == 11:
                names = f[6].split("|") if f[6] else []
                self.specs[f[1]] = {"tracked": f[2] == "1", "label": f[3], "text": f[4] == "1", "def": f[5] == "1",
                                    "names": names, "values": f[7].split("|") if names else [], "default": f[8],
                                    "defText": f[9], "simple": f[10] == "1"}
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
            elif f[0] == "lock-tolerance":
                self.lock_tolerance.append(f[1:])
            elif f[0] == "compass":
                self.compass = f[1:]
            elif f[0] == "vibration":
                preview, mode, stored, saved, *selected = f[1:]
                # The shared English stub leaves NC_ context prefixes on labels.
                self.vibration = [preview.partition("\x04")[2] or preview, mode, stored, saved,
                                  *(label.partition("\x04")[2] or label for label in selected)]
            elif f[0] == "toggle":
                preview, value, stored, saved, *selected = f[1:]
                self.toggle.extend([preview.partition("\x04")[2] or preview, value, stored, saved,
                                    *(label.partition("\x04")[2] or label for label in selected)])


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

    marker = rec.specs.get("minigame_marker", {})
    check(marker.get("simple") and marker.get("default") == "1" and marker.get("names") == ["Off", "On"]
          and marker.get("values") == ["0", "1"]
          and any(c.file == "arena.cpp" and c.keys == ["minigame_marker"] for c in drawn)
          and not any(p["key"] == "minigame_marker" for p in rec.presets),
          "minigames: Simple on/off row, on by default and left alone by built-in presets", str(marker))

    hold = rec.specs.get("text_hold_fast", {})
    hold_rows = [r for r in keyed if r["keys"] == ["text_hold_fast"]]
    hold_names, hold_values = map(list, zip(*HOLD_CHOICES))
    check(hold.get("tracked") and not hold.get("text") and not hold.get("def") and hold.get("default") == "0"
          and hold.get("names") == hold_names and hold.get("values") == hold_values
          and len(hold_rows) == 1 and hold_rows[0]["group"] == "Text speed and backlog" and hold_rows[0]["items"] == hold_names
          and rec.hold == ["Off", "Off", "0", ""],
          "hold dropdown: ordered F1 choices, stored values and Off default", str((hold, hold_rows, rec.hold)))
    hold_presets = {p["preset"]: p["value"] for p in rec.presets if p["key"] == "text_hold_fast"}
    check(hold_presets == {"Faithful": "0", "Enhanced (Normal Mode)": "2", "Enhanced (Hard Mode)": "2",
                           "Enhanced (Normal Mode, Undub)": "2", "Enhanced (Hard Mode, Undub)": "2"},
          "hold dropdown: Faithful leaves hold speed off and the full Enhanced presets select 2x", str(hold_presets))

    camera = rec.specs.get("battle_camera", {})
    camera_presets = {p["preset"]: p["value"] for p in rec.presets if p["key"] == "battle_camera"}
    check(camera.get("simple") and camera.get("default") == "0" and camera.get("values") == ["0", "1"]
          and camera.get("names") == ["camera\x04The game's", "Right stick"],
          "battle camera: Simple dropdown defaults to the game's view", str(camera))
    check(camera_presets == {"Faithful": "0", "Enhanced (Normal Mode)": "1", "Enhanced (Hard Mode)": "1",
                             "Enhanced (Normal Mode, Undub)": "1", "Enhanced (Hard Mode, Undub)": "1",
                             "Phone performance": "1"},
          "battle camera: Faithful keeps the game's view, the four Enhanced presets and Phone select Right stick",
          str(camera_presets))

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


VOLUME_INI = b"volume=37\naudio_latency=63\naudio_latency_max=187\n"
# audioSection's Volume row with its live apply, then its save on release, taken out (sections.cpp copies only).
VOLUME_MUTANTS = (
    ("volume-no-apply",
     "settingsSetInt(\"volume\", volume);\n            spuOutputApplySettings();\n",
     "settingsSetInt(\"volume\", volume);\n",
     "Audio volume edit: apply once with volume 82 and latency 63/187, memory 82, INI still the seeded file"),
    ("volume-no-save",
     "spuOutputApplySettings();\n        }\n        if (ImGui::IsItemDeactivatedAfterEdit()) {\n"
     "            settingsSave();\n        }\n        hint(\"The game's sound is paused",
     "spuOutputApplySettings();\n        }\n        if (ImGui::IsItemDeactivatedAfterEdit()) {\n"
     "        }\n        hint(\"The game's sound is paused",
     "Audio volume release: the ##volume slider's release saves volume=82, keeps latency 63/187, no further apply"),
)


def audio_volume_checks(draw: list, seeded: bytes, check) -> None:
    """F1 > Audio > Volume over three frames of one process and one INI (seeded, the bytes written before the
    run): idle, edit to 82, release. After each frame the child records the whole INI on disk as one hex record
    (audio-file), read before the next frame is drawn and before exit, then memory and the INI's three keys."""
    slider = ["audio-slider", "Volume", "##volume", "37", "0", "100", "%d%%"]
    unchanged = ["audio-file", "hex:" + seeded.hex()]
    check(draw[:4] == [slider, unchanged, ["audio-after", "37", "187", "63"], ["audio-ini", "37", "187", "63"]],
          "Audio volume idle: slider reads 37 with bounds 0..100 and format %d%%, no apply, memory unchanged, "
          "INI on disk byte-for-byte the seeded file",
          repr(draw))
    check(draw[4:9] == [slider, ["audio-apply", "82", "187", "63"], unchanged, ["audio-after", "82", "187", "63"],
                        ["audio-ini", "37", "187", "63"]],
          "Audio volume edit: apply once with volume 82 and latency 63/187, memory 82, INI still the seeded file",
          repr(draw))
    released = ["audio-slider", "Volume", "##volume", "82", "0", "100", "%d%%"]
    saved = draw[11] if len(draw) > 11 else []
    check(draw[9:11] == [released, ["audio-release", "##volume"]] and len(saved) == 2 and saved[0] == "audio-file"
          and saved[1].startswith("hex:") and saved != unchanged
          and draw[12:] == [["audio-after", "82", "187", "63"], ["audio-ini", "82", "187", "63"]],
          "Audio volume release: the ##volume slider's release saves volume=82, keeps latency 63/187, no further apply",
          repr(draw))


def audio_checks(rec: Records, ver: str, check) -> None:
    rows = [r for r in rec.rows if r["section"] == "Audio"]
    for r in rows:
        route = "/".join(part for part in ("Audio", r["submenu"]) if part)
        print(f"      {route} > {r['label']} ({', '.join(r['keys']) or 'no setting key'})")

    ceiling = [r["submenu"] for r in rows if "audio_latency_max" in r["keys"]]
    check(ceiling == [""], "Audio index: Latency ceiling appears exactly once at the root", repr(ceiling))
    sound = [r["label"] for r in rows if r["group"] == "Sound"]
    at = sound.index("Binaural audio") if "Binaural audio" in sound else len(sound)
    check(sound[at + 1:at + 2] == ["Random battle music"],
          "Audio index: Random battle music is directly below Binaural", repr(sound))
    output = [r["submenu"] for r in rows if r["label"] == "Output"]
    check(output == [""], "Audio index: Output appears exactly once at the root", repr(output))
    japanese_keys = {"japanese_battle_voices", "japanese_cutscene_audio", "japanese_disc1", "japanese_disc2"}
    japanese = sorted((key, r["submenu"], r["group"]) for r in rows for key in r["keys"] if key in japanese_keys)
    if ver == "us":
        check(japanese == sorted((key, "", "Japanese audio") for key in japanese_keys),
              "Audio index: all four Japanese audio rows appear once, directly under Audio > Japanese audio",
              repr(japanese))
        voices = {r["keys"][0]: r["items"] for r in rows
                  if r["keys"] and r["keys"][0] in ("japanese_battle_voices", "japanese_cutscene_audio")}
        check(voices == {"japanese_battle_voices": ["English", "Japanese"],
                         "japanese_cutscene_audio": ["English", "Japanese"]},
              "Audio index: Battle voices and Cutscene audio offer English and Japanese", repr(voices))
    else:
        # On the Japanese release the four Japanese audio rows do nothing, so the category is hidden.
        check(japanese == [] and not [r for r in rows if r["group"] == "Japanese audio"],
              "Audio index (JP): Japanese audio category is hidden on the Japanese release", repr(rows))


def controls_checks(rec: Records, ver: str, check) -> None:
    rows = [r for r in rec.rows if r["section"] == "Controls"]
    shortcuts = ["Guide or both sticks", "Guide button", "Both stick clicks", "Button combo"]
    menu = rec.specs.get("menu_shortcut", {})
    items = [r["items"] for r in rows if "menu_shortcut" in r["keys"]]
    check(menu.get("names") == shortcuts and menu.get("values") == ["0", "1", "2", "3"]
          and items == [shortcuts], "Controls: all four menu shortcuts are selectable in order",
          repr((menu.get("names"), menu.get("values"), items)))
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
        # One row, the running release's: the other release's setting does nothing in it (xg-zyrq1.1).
        ("", "Controller", "Control scheme", "jp_controls_us" if ver == "us" else "us_controls_jp"),
        ("", "Controller", "Auto-run", "auto_run"),
        ("", "Controller", "Page through equipment", "equip_pages"),
        ("", "Controller", "Comfort buttons", "menu_comfort"),
        ("", "Controller", "Party change (experimental)", "party_change_anywhere"),
        ("", "Controller", "Controller profile", ""),
        ("", "Controller", "Button symbols", "button_symbols"),
        ("", "Controller", "Menu shortcut", "menu_shortcut"),
        ("", "Controller", "Treasure shortcut", "treasure_shortcut"),
        ("", "Controller", "Background input", "pad_background"),
        ("", "Controller", "Left stick as D-pad", "pad_stick_dpad"),
        ("", "Controller", "Stick dead zone", "pad_stick_deadzone"),
        ("", "Hotkeys", "Menu controls", ""),
        ("", "Hotkeys", "Shortcuts", ""),
        ("", "Vibration", "Vibration", "vibration"),
        ("", "Vibration", "Vibration strength", "vibration_strength"),
        ("", "Touch pad", "Touch pad", "touch_pad"),
        ("", "Touch pad", "Layout", "touch_pad_layout"),
        ("", "Touch pad", "Touch opacity", "touch_pad_opacity"),
        ("", "Touch pad", "Touch size", "touch_pad_size"),
        ("touch-buttons", "Touch pad", "Button position", ""),
        ("touch-buttons", "Touch pad", "Button action", ""),
        ("touch-buttons", "Touch pad", "Shortcut position", ""),
        ("touch-buttons", "Touch pad", "Shortcut action", ""),
        ("touch-buttons", "Touch pad", "Reset touch buttons", ""),
        ("", "camera\x04View", "Free camera", "free_camera"),
        ("", "camera\x04View", "Battle camera", "battle_camera"),
        ("", "camera\x04View", "Wall transparency", "free_camera_wall_transparency"),
        ("", "camera\x04View", "First-person look", "first_person_look"),
        ("", "camera\x04View", "First-person move", "first_person_navigation"),
        ("", "camera\x04View", "Photo mode", "photo_mode"),
        ("", "camera\x04View", "Photo size", "photo_size"),
        ("", "Camera stick", "Invert horizontal", "camera_invert_x"),
        ("", "Camera stick", "Invert vertical", "camera_invert_y"),
        ("", "Camera stick", "Horizontal speed", "camera_turn_speed"),
        ("", "Camera stick", "Vertical speed", "camera_tilt_speed"),
        ("", "Camera stick", "Right stick dead zone", "camera_stick_deadzone"),
    ], "Controls index: neighboring rows keep their membership and routes", repr(neighbors))
    # Off (0) is the release's own buttons, a disc's own disc_controls 1: the names say which, and no Off or On.
    schemes = ["US: Cross confirms", "Japanese: Circle confirms"]
    named = {key: (spec["label"], spec["names"], spec["values"], spec["default"]) for key, spec in rec.specs.items()
             if key in ("jp_controls_us", "disc_controls", "us_controls_jp")}
    check(named == {"jp_controls_us": ("Control scheme", schemes, ["0", "1"], "0"),
                    "disc_controls": ("Control scheme", schemes, ["0", "1"], "1"),
                    "us_controls_jp": ("Control scheme", schemes[::-1], ["0", "1"], "0")},
          "Controls table: the three control settings share one name and the schemes' names, each from its own default",
          repr(named))


TV_COLOUR_ROWS = [
    ("TV colour", "tv_color", "0"),
    ("Television", "", ""),
    ("White point", "tv_white", "9300"),
    ("Phosphors", "tv_phosphors", "0"),
    ("Tint", "tv_tint", "0"),
    ("Saturation", "tv_saturation", "100"),
    ("Red drive", "tv_red", "100"),
    ("Green drive", "tv_green", "100"),
    ("Blue drive", "tv_blue", "100"),
]


def tv_colour_checks(fixtures: fx.Fixtures, exe: Path, rec: Records, work: Path, check) -> None:
    def probe(exe, simple):
        ini = work / "tv-colour.ini"
        ini.write_text("menu_mode=simple\n" if simple else "menu_mode=advanced\n", encoding="utf-8")
        env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
        queries = [key or "tv colour television" for _, key, _ in TV_COLOUR_ROWS]
        with folder_lock(work.parent, "options table TV colour probe"):
            p = fx.run([exe, "--tv-colour", *queries], 120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"{exe.parent.name}: TV colour probe exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        return [line.split("\t") for line in p.stdout.splitlines()]

    def split_index(lines):
        rows = [line[1:] for line in lines if line[0] == "tv-index"]
        labels = {label for label, _, _ in TV_COLOUR_ROWS}
        keys = {key for _, key, _ in TV_COLOUR_ROWS if key}
        moved, neighbors = [], []
        for row in rows:
            _, group, label, key = row
            (moved if group == "TV colour" or label in labels or key in keys else neighbors).append(row)
        return moved, neighbors

    def route_checks(lines, check):
        moved, _ = split_index(lines)
        check(moved == [["", "TV colour", label, key] for label, key, _ in TV_COLOUR_ROWS],
              "TV colour index: same nine rows once, in order, directly under Display > TV colour", repr(moved))
        jumps = [line[1:] for line in lines if line[0] == "tv-search"]
        focus = [line[1:] for line in lines if line[0] == "row_focus"]
        # (Television's query finds TV colour too, whose description names a television; Enter goes to the name.)
        check(jumps == [[key or "tv colour television", "2" if not key else "1", "1", "1", "1", "", "TV colour", label]
                        for label, key, _ in TV_COLOUR_ROWS]
              and focus == [["0", key] if key else ["0"] for _, key, _ in TV_COLOUR_ROWS],
              "TV colour Search: each query focuses its row on the Display root", repr((jumps, focus)))

    advanced = probe(exe, False)
    route_checks(advanced, check)
    simple = probe(exe, True)
    shown = {"TV colour", "Television"}  # Simple rows; the drives and the rest are fine-tuning
    simple_rows, _ = split_index(simple)
    simple_jumps = [line[2:5] for line in simple if line[0] == "tv-search"]
    check(simple_rows == [["", "TV colour", label, key] for label, key, _ in TV_COLOUR_ROWS if label in shown]
          and simple_jumps == [["2" if not key else "1", "1", "1"] if label in shown else ["0", "0", "0"]
                               for label, key, _ in TV_COLOUR_ROWS],
          "TV colour Simple: only TV colour and Television are indexed, and only they can be jumped to",
          repr((simple_rows, simple_jumps)))
    specs = [(rec.specs[key]["label"], key, rec.specs[key]["default"])
             for _, key, _ in TV_COLOUR_ROWS if key and key in rec.specs and rec.specs[key]["tracked"]]
    check(specs == [row for row in TV_COLOUR_ROWS if row[1]],
          "TV colour settings: same tracked keys, labels and defaults", repr(specs))

    # Restore the submenu in a compiled copy and run the same route assertions.
    source = SECTIONS.read_text(encoding="utf-8")
    heading = ('    opt::group(N_("TV colour"));\n'
               '    tvColorRows();\n\n')
    next_submenu = "    // ---- what most players never change"  # Display's Performance group
    toggle = ('    if (opt::specRow("tv_color"))\n'
              '        hint("The picture\'s colours as a CRT television showed them, with or without a shader.");')
    if any(source.count(anchor) != 1 for anchor in (heading, next_submenu, toggle)):
        check(False, "control old-tv-colour: layout anchors occur once")
        return
    submenu = ('    if (opt::beginSubmenu("tvcolor", N_("TV colour"), nullptr,\n'
               '                          N_("The picture\'s colours as a CRT television showed them, with or without a shader."))) {\n'
               '        opt::group(N_("TV colour"));\n'
               '        tvColorRows();\n'
               '        opt::endSubmenu();\n'
               '    }\n\n')
    copy = work / "old-tv-colour-sections.cpp"
    copy.write_text(source.replace(heading, "").replace(next_submenu, submenu + next_submenu)
                    .replace(toggle, '    opt::specRow("tv_color");'), encoding="utf-8")
    old_exe, _ = fixtures.build("mode", "old-tv-colour", {SECTIONS: copy})
    old = probe(old_exe, False)
    missed = []
    route_checks(old, lambda ok, what, detail: None if ok else missed.append(what.split(":")[0]))
    old_moved, old_neighbors = split_index(old)
    check(old_moved == [["tvcolor", "TV colour", label, key] for label, key, _ in TV_COLOUR_ROWS]
          and missed == ["TV colour index", "TV colour Search"],
          "control old-tv-colour: prior submenu builds, runs and fails both new route checks", repr(missed))
    check(split_index(advanced)[1] == old_neighbors and bool(old_neighbors),
          "Display index: neighboring rows retain their order, membership and routes")


def no_disc_hotkeys_checks(exe: Path, work: Path, check) -> None:
    env = {"XG_SETTINGS": str(work / "no-disc-hotkeys.ini"), "PATH": "/usr/bin:/bin"}
    p = fx.run([exe, "--no-disc-hotkeys"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"no-disc Hotkeys probe: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = p.stdout.splitlines()
    for layout, (case, choose, back, reset, whole) in enumerate((
        ("English fallback", "Back/Enter", "Circle/Esc", "Start/Delete", "Share/H"),
        ("localized pad labels", "Bouton retour/Enter", "Rond/Esc", "Bouton démarrer/Delete", "Bouton partage/H"),
        ("native glyphs", "O/Enter", "X/Esc", ">/Delete", "</H"),
        ("no controller", "Enter", "Esc", "Delete", "H"),
    )):
        observed = [line for line in lines if line.startswith(f"{layout}\t")]
        check(observed == [
            f"{layout}\tback one level; from the list of sections, close this menu (Start does that too, only there)\t{back}",
            f"{layout}\tchoose\t{choose}",
            f"{layout}\tput the setting the cursor is on back to its default (purple: changed)\t{reset}",
            f"{layout}\tthe whole description of what the cursor is on, as a page\t{whole}",
        ], f"No-disc Hotkeys {case}: the menu's buttons and keys", repr(observed))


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
    wizard_fullscreen_checks(exe, work, check)
    wizard_mode_checks(exe, work, ver, check)
    wizard_next_checks(exe, work, ver, check)
    wizard_later_checks(exe, work, ver, check)
    wizard_preset_checks(exe, work, ver, check)
    wizard_battle_voices_checks(exe, work, ver, check)
    bios_row_checks(exe, work, check)
    wizard_bios_search_checks(exe, work, ver, check)
    wizard_bios_again_checks(exe, work, ver, check)
    setup_without_bios_checks(exe, work, ver, check)
    wizard_other_disc_checks(exe, work, ver, check)
    wizard_chosen_disc_checks(exe, work, ver, check)
    setup_disc_name_checks(exe, work, ver, check)
    wizard_release_switch_checks(exe, work, ver, check)
    setup_release_checks(exe, work, ver, check)
    wizard_typed_folder_checks(exe, work, ver, check)
    wizard_found_disc_checks(exe, work, ver, check)
    wizard_typed_path_checks(exe, work, ver, check)
    wizard_translation_pair_checks(exe, work, ver, check)


def wizard_translation_pair_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup wizard: the translations found in the disc folder, as Game text language is given them. The closest two
    images are a pair, and no two pairs, nor a pair and a saved one with other paths, have one name. The paths are
    synthetic (nothing is read) and no image has an edition the fixture could tell a copy by."""
    a1, b1, b2 = "/games/Alpha/Disc 1.cue", "/games/Beta/Disc 1.cue", "/games/Beta/Disc 2.cue"
    x1, y1 = "/games/x/Alpha/Disc 1.cue", "/games/y/Alpha/Disc 1.cue"
    x2, y2 = "/games/x/Alpha/Disc 2.cue", "/games/y/Alpha/Disc 2.cue"
    chd, own = "/games/Alpha/Disc 1.chd", "/games/Own/Disc 1 (Alpha).cue"
    mod_a, mod_b = "/games/mod/A/Disc 1.cue", "/games/mod/B/Disc 1.cue"
    win_x, win_y = "D:\\x\\Alpha\\Disc 1.cue", "D:\\y\\Alpha\\Disc 1.cue"
    old = ("/old/Disc 1.cue", "")
    # The saved translations, each its name and two paths; the images there are, in the search's order (Disc 1 first,
    # then by path); the pairs given to the row, in its order.
    for name, saved, images, expected in (
        ("1: a Disc 1 alone before another's two discs", [], [a1, b1, b2],
         [("Disc 1 (Alpha)", a1, ""), ("Disc 1 (Beta)", b1, b2)]),
        ("1: the same, each file with a name of its own", [],
         ["/games/Alpha/Alpha Disc 1.cue", "/games/Beta/Beta Disc 1.cue", "/games/Beta/Beta Disc 2.cue"],
         [("Alpha Disc 1", "/games/Alpha/Alpha Disc 1.cue", ""),
          ("Beta Disc 1", "/games/Beta/Beta Disc 1.cue", "/games/Beta/Beta Disc 2.cue")]),
        ("1: two whole translations and a Disc 2 alone", [], [x1, y1, "/games/Other/Disc 2.cue", x2, y2],
         [("Disc 1 (x/Alpha)", x1, x2), ("Disc 1 (y/Alpha)", y1, y2), ("Disc 2", "", "/games/Other/Disc 2.cue")]),
        ("1: a tie goes to the first", [], ["/games/A/Disc 1.cue", "/games/B/Disc 1.cue", "/games/C/Disc 2.cue"],
         [("Disc 1 (A)", "/games/A/Disc 1.cue", "/games/C/Disc 2.cue"), ("Disc 1 (B)", "/games/B/Disc 1.cue", "")]),
        ("2: two folders", [], [a1, b1], [("Disc 1 (Alpha)", a1, ""), ("Disc 1 (Beta)", b1, "")]),
        ("2: two folders of one name", [], [x1, y1], [("Disc 1 (x/Alpha)", x1, ""), ("Disc 1 (y/Alpha)", y1, "")]),
        ("2: two folders of one name and another", [], [b1, x1, y1],
         [("Disc 1 (Beta)", b1, ""), ("Disc 1 (x/Alpha)", x1, ""), ("Disc 1 (y/Alpha)", y1, "")]),
        ("2: two folders of one name, backslashes", [], [win_x, win_y],
         [("Disc 1 (x\\Alpha)", win_x, ""), ("Disc 1 (y\\Alpha)", win_y, "")]),
        ("2: one folder, two kinds of image", [], [chd, a1],
         [(f"Disc 1 ({chd})", chd, ""), (f"Disc 1 ({a1})", a1, "")]),
        ("2: a file named as another pair with its folder", [], [a1, b1, own],
         [("Disc 1 (games/Alpha)", a1, ""), ("Disc 1 (Beta)", b1, ""), ("Disc 1 (Alpha)", own, "")]),
        ("2: a known translation twice", [], [mod_a, mod_b],
         [("Fixture mod (A)", mod_a, ""), ("Fixture mod (B)", mod_b, "")]),
        ("2: one of two chosen and saved", [("Disc 1 (Alpha)", a1, "")], [a1, b1],
         [("Disc 1 (Alpha)", a1, ""), ("Disc 1 (Beta)", b1, "")]),
        ("2: one of two folders of one name chosen and saved", [("Disc 1 (y/Alpha)", y1, "")], [x1, y1],
         [("Disc 1 (x/Alpha)", x1, ""), ("Disc 1 (y/Alpha)", y1, "")]),
        ("3: a saved name with another path", [("Disc 1", *old)], [a1], [("Disc 1 (Alpha)", a1, "")]),
        ("3: the second saved name, with another Disc 2", [("Mine", *old), ("Disc 1", b1, "/old/Disc 2.cue")], [b1, b2],
         [("Disc 1 (Beta)", b1, b2)]),
        ("3: the name with its folder saved with another path too", [("Disc 1", *old), ("Disc 1 (Alpha)", *old)], [a1],
         [("Disc 1 (games/Alpha)", a1, "")]),
        ("3: chosen and saved beside the other's name", [("Disc 1", *old), ("Disc 1 (Alpha)", a1, "")], [a1],
         [("Disc 1 (Alpha)", a1, "")]),
        ("3: every name saved with another path", [("Disc 1", *old), ("Disc 1 (Alpha)", *old),
         ("Disc 1 (games/Alpha)", *old), ("Disc 1 (/games/Alpha)", *old), (f"Disc 1 ({a1})", *old)], [a1],
         [(f"Disc 1 ({a1}) 2", a1, "")]),
        ("3: a file name that is saved without its space", [("Disc 1", *old)], ["/games/Alpha/Disc 1 .cue"],
         [("Disc 1 (Alpha)", "/games/Alpha/Disc 1 .cue", "")]),
        ("4: a saved name with the same path", [("Disc 1", a1, "")], [a1], [("Disc 1", a1, "")]),
        ("4: no saved name", [], [a1], [("Disc 1", a1, "")]),
        ("4: both discs, no saved name", [], [b1, b2], [("Disc 1", b1, b2)]),
        ("4: a name after the end of the saved list", [("", *old), ("Disc 1", *old)], [a1], [("Disc 1", a1, "")]),
    ):
        ini = work / "wizard-pairs.ini"
        library = {f"text_library_{slot}_{field}": value for slot, entry in enumerate(saved)
                   for field, value in zip(("name", "disc1", "disc2"), entry)}
        ini.write_text("".join(f"{k}={value}\n" for k, value in {"menu_mode": "simple", "bios": "none", **library}.items()),
                       encoding="utf-8")
        p = fx.run([exe, "pairs", ver.upper(), *images], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard translations ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        pairs = [tuple(line.split("\t")[1:]) for line in p.stdout.splitlines() if line.startswith("pair\t")]
        check(pairs == expected, f"Setup wizard translations ({name}): {', '.join(pair[0] for pair in expected)}",
              repr(pairs))


def wizard_typed_path_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup: a short path typed and not used or verified first is whole when it is saved (the start folder is
    /start/, nothing is read). One in "C:" cdSetupPath refuses; the translation's fields hold 4095 bytes."""
    fits = "t" * (4095 - len("/start/") - 4) + ".cue"
    for name, bios, discs, saved, used in (
        ("short paths", "my.bin", ("t1.cue", "t2.cue"), "/start/my.bin", ("/start/t1.cue", "/start/t2.cue")),
        ("one short disc", "sub/my.bin", ("", "t2.cue"), "/start/sub/my.bin", ("", "/start/t2.cue")),
        ("whole paths", "/bios/my.bin", ("/t/t1.cue", "/t/t2.cue"), "/bios/my.bin", ("/t/t1.cue", "/t/t2.cue")),
        ("refused paths", "C:my.bin", ("C:t1.cue", "C:t2.cue"), "C:my.bin", ("C:t1.cue", "C:t2.cue")),
        ("a disc that just fits and one too long", "/bios/my.bin", (fits, "t" + fits), "/bios/my.bin",
         ("/start/" + fits, "t" + fits)),
    ):
        ini = work / "wizard-typed.ini"
        ini.write_text("menu_mode=simple\n", encoding="utf-8")
        p = fx.run([exe, "typed", ver.upper(), bios, *discs], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard typed paths ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        calls = [line.split("\t")[1:] for line in p.stdout.splitlines() if line.startswith("translation\t")]
        stored = fx.keys(ini).get("bios")
        check(stored == saved, f"Setup typed ({name}): Start saves the BIOS as {saved}", repr(stored))
        check(calls == [["Typed", *used]], f"Setup typed ({name}): Use this translation gets the discs "
              + ("whole" if used != discs else "as typed"), repr(calls)[:300])


def wizard_bios_search_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup wizard: a BIOS beside the disc, found when the setup opens and when a disc folder is given. The disc and
    BIOS paths are synthetic (nothing is read); each case ends with Next and Start Game and reads the saved INI."""
    disc, beside, above = "/games/xeno/disc1.cue", "/games/xeno/scph5501.bin", "/games/scph5501.bin"
    gone, kept = "/old/bios/scph5501.bin", "/kept/scph1001.bin"
    optional = "Optional PS1 BIOS for save titles and scrolling scene text."
    refused = "No PS1 BIOS image (scph5501.bin, scph1001.bin... 512 KB) in /old/bios."
    blank, lost = ("", optional, "None"), ("/old/bios", refused, "Not found")
    # The settings before; the disc in the drive or not, its path and the disc folder given; the BIOS images there
    # are; the BIOS folder, its hint and the BIOS row when opened and after the folder; the bios saved; the folders
    # looked in, where the case is about them.
    for name, saved, start, image, folder, files, opened, given, bios, searched in (
        ("no bios set, one beside the disc", {}, "empty", disc, "/games/xeno", [beside],
         blank, ("/games/xeno", optional, "scph5501.bin"), beside, None),
        ("no bios set, one in the folder above", {}, "empty", disc, "/games/xeno", [above],
         blank, ("/games", optional, "scph5501.bin"), above, None),
        ("a missing bios, one beside the disc", {"disc": "/old/disc1.cue", "bios": gone}, "empty", disc, "/games",
         [beside], lost, ("/games/xeno", optional, "scph5501.bin"), beside, None),
        ("a missing bios, one in the folder above", {"disc": "/old/disc1.cue", "bios": gone}, "empty", disc, "/games",
         [above], lost, ("/games", optional, "scph5501.bin"), above, None),
        ("disc in the drive, a missing bios, one beside the disc", {"disc": disc, "bios": gone}, "drive", disc, "-",
         [beside], ("/games/xeno", optional, "scph5501.bin"), None, beside, None),
        ("disc in the drive, no bios set, one in the folder above", {"disc": disc}, "drive", disc, "-", [above],
         ("/games", optional, "scph5501.bin"), None, above, None),
        ("disc in the drive, a missing bios, none anywhere", {"disc": disc, "bios": gone}, "drive", disc, "-", [],
         lost, None, "none", None),
        ("a missing bios, none beside the disc given", {"bios": gone}, "empty", disc, "/games/xeno", [],
         lost, lost, "none", None),
        ("disc in the drive, no bios set, none anywhere", {"disc": disc}, "drive", disc, "-", [],
         ("/games/xeno", optional, "None"), None, "none", None),
        ("no bios set, none anywhere", {}, "empty", disc, "/games/xeno", [], blank, blank, "none", None),
        ("bios=none saved, one beside the disc", {"disc": disc, "bios": "none"}, "drive", disc, "/games/xeno",
         [beside], ("/games/xeno", optional, "None"), ("/games/xeno", optional, "None"), "none", []),
        ("a valid bios, another beside the disc", {"bios": kept}, "empty", disc, "/games/xeno", [beside, kept],
         ("/kept", optional, "scph1001.bin"), ("/kept", optional, "scph1001.bin"), kept, []),
        ("a disc in the root folder, no BIOS", {}, "empty", "/disc1.cue", "/", [], blank, blank, "none", ["/"]),
        ("a disc path without a folder, no BIOS", {"disc": "disc1.cue"}, "drive", "disc1.cue", "-", [],
         ("disc1.cue", optional, "None"), None, "none", ["disc1.cue"]),
        ("a disc path with backslashes", {}, "empty", "C:\\games\\xeno\\disc1.cue", "C:\\games", ["C:\\games\\bios.bin"],
         blank, ("C:\\games", optional, "bios.bin"), "C:\\games\\bios.bin", None),
    ):
        ini = work / "wizard-bios.ini"
        ini.write_text("".join(f"{key}={value}\n" for key, value in {"menu_mode": "simple", **saved}.items()),
                       encoding="utf-8")
        p = fx.run([exe, "beside", ver.upper(), start, image, folder, *files], 120,
                   env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard BIOS ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        rows = {line[1]: tuple(line[2:]) for line in lines if line[0] == "bios_rows"}
        check(rows.get("opened") == opened, f"Setup wizard BIOS ({name}): opens with {opened[2]!r} and {opened[1]!r}",
              repr(rows.get("opened")))
        if given is not None:
            check(rows.get("folder") == given, f"Setup wizard BIOS ({name}): the disc folder given, the row shows "
                  f"{given[2]!r} and the BIOS folder {given[0]!r}", repr(rows.get("folder")))
        frames = [line[1:5] for line in lines if line[0] == "frame"]
        stored = fx.keys(ini)
        check(frames[-2][0] == "1" and frames[-1][2:] == ["1", "1"]
              and (stored.get("disc"), stored.get("bios")) == (image, bios),
              f"Setup wizard BIOS ({name}): Next and Start Game save bios={bios}", repr((frames[-2:], stored)))
        if searched is not None:
            looked = [line[1] for line in lines if line[0] == "bios_search"]
            check(looked == searched, f"Setup wizard BIOS ({name}): the folders looked in are {searched}", repr(looked))


def wizard_bios_again_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup wizard: Next, or a Start Game that is refused, does not choose to play without a BIOS: a disc folder
    given after it is searched for one. The paths are synthetic (nothing is read); each case starts with a search that
    finds no BIOS (or bios=none saved), ends with Next and Start Game and reads the saved INI."""
    disc, beside = "/games/xeno/disc1.cue", "/games/xeno/scph5501.bin"
    moved, moved_bios = "/usb/xeno/disc1.cue", "/usb/xeno/scph1001.bin"
    search, after_next, refused = ("enter", "/games/xeno"), ("next", ""), ("refused", "")
    other_folder = [("disc", moved), ("enter", "/usb/xeno")]
    # The settings before; the steps; the disc and the bios saved; the frame of each Next and Start Game before the last
    # two: the page shown next, and whether the setup was accepted.
    passed, back = ("1", "0"), ("0", "0")
    for name, saved, steps, image, bios, pressed in (
        ("1: Next, Back, one put beside the disc", {}, [search, after_next, ("put", beside), search],
         disc, beside, [passed]),
        ("2: Next, Back, another folder with one beside its disc", {},
         [("put", moved_bios), search, after_next, *other_folder], moved, moved_bios, [passed]),
        ("3: Start Game refused, one put beside the disc", {},
         [search, after_next, refused, ("put", beside), search], disc, beside, [passed, back]),
        ("3: Start Game refused, another folder with one beside its disc", {},
         [("put", moved_bios), search, after_next, refused, *other_folder], moved, moved_bios, [passed, back]),
        ("4: Next, Back, none anywhere", {}, [search, after_next, search], disc, "none", [passed]),
        ("5: bios=none saved, Start Game refused, one beside the disc", {"bios": "none"},
         [("put", beside), search, after_next, refused, search], disc, "none", [passed, back]),
    ):
        ini = work / "wizard-again.ini"
        ini.write_text("".join(f"{key}={value}\n" for key, value in {"menu_mode": "simple", **saved}.items()),
                       encoding="utf-8")
        p = fx.run([exe, "again", ver.upper(), disc, *(part for step in steps for part in step)], 120,
                   env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard BIOS again ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        frames = [line[1:5] for line in lines if line[0] == "frame"]
        # (The frame of an "enter" shows no other page: -1.)
        shown = [(frame[0], frame[3]) for frame in frames[:-2] if frame[0] != "-1"]
        check(shown == pressed, f"Setup wizard BIOS ({name}): Next shows the second page"
              + (", the refused Start Game the first again" if back in pressed else ""), repr(frames))
        stored = fx.keys(ini)
        check(frames[-2][0] == "1" and frames[-1][2:] == ["1", "1"]
              and (stored.get("disc"), stored.get("bios")) == (image, bios),
              f"Setup wizard BIOS ({name}): Next and Start Game save bios={bios}", repr((frames[-2:], stored)))
        check(["bios_asked", "0"] in lines, f"Setup wizard BIOS ({name}): no question is asked", repr(lines[-1:]))


def setup_without_bios_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup, the pre-game menu's BIOS page: Yes in Without a BIOS leaves no image named under Status, and No has the
    BIOS folder and the starting disc's searched again. The paths are synthetic (nothing is read); each case ends with
    the menu's Start and reads the saved INI."""
    folder = "/games/xeno/A"
    disc, beside, above, typed = f"{folder}/Disc 1.cue", f"{folder}/scph5501.bin", "/games/xeno/scph5501.bin", "/my/own.bin"
    none, yes, no = {"bios": "none"}, ("choose", "Yes"), ("choose", "No")
    blank = ["- Save titles on the memory card screens (blank)", "- Text that scrolls over some scenes (blank)"]
    playing = ["", "Playing without a BIOS. Not available:", *blank]
    refused = f"No PS1 BIOS image (scph5501.bin, scph1001.bin... 512 KB) in {folder}."
    missing = ["", refused, "No BIOS image. Without one, not available:", *blank]

    def found(path: str) -> list[str]:
        return [path, f"BIOS image: {path}", "Everything is available."]

    # The settings before; the disc in the drive or not; the BIOS images there are; the steps; the image and Status
    # shown after them; the bios saved by Start (None: it asks about the BIOS, and saves nothing).
    for name, saved, start, files, steps, page, bios in (
        ("1: a BIOS found, Yes", {}, "drive", [beside], [yes], playing, "none"),
        ("2: a BIOS found, Yes, then No", {}, "drive", [beside], [yes, no], found(beside), beside),
        ("3: bios=none saved, one beside the disc, No", none, "drive", [beside], [no], found(beside), beside),
        ("3: bios=none saved, one in the folder above, No", none, "drive", [above], [no], found(above), above),
        ("3: bios=none saved, one beside the disc of a folder given later, No", none, "empty", [beside],
         [("setup-folder", folder), no], found(beside), beside),
        ("4: none anywhere, No", none, "drive", [], [no], missing, None),
        ("4: none anywhere, Yes, then No", {}, "drive", [], [yes, no], missing, None),
        ("the command setup-nobios, a BIOS found", {}, "drive", [beside], [("setup-nobios", "")], playing, "none"),
        ("bios=none saved, an image typed, No", none, "drive", [beside, typed], [("type", typed), no],
         [typed, "Everything is available."], typed),
    ):
        ini = work / "setup-without.ini"
        before = {"menu_mode": "simple", **saved}
        ini.write_text("".join(f"{key}={value}\n" for key, value in before.items()), encoding="utf-8")
        p = fx.run([exe, "without", ver.upper(), start, disc, *files, "--", *(part for step in steps for part in step)], 120,
                   env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"setup without a BIOS ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        shown = [line[1:] for line in lines if line[0] == "without_page"]
        check(shown == [page], f"Setup without a BIOS ({name}): the image is {page[0]!r}, Status {' / '.join(page[1:3])!r}",
              repr(shown))
        stored, expected = fx.keys(ini), {**before, **({"disc": disc, "bios": bios} if bios else {})}
        check(lines[-1] == ["without_start", *(("1", "0") if bios else ("0", "1"))]
              and {key: stored.get(key) for key in ("disc", "bios")} == {key: expected.get(key) for key in ("disc", "bios")},
              f"Setup without a BIOS ({name}): Start " + (f"saves bios={bios}, no question is asked" if bios
                                                          else "asks about the BIOS and saves nothing"),
              repr((lines[-1], stored)))


def wizard_other_disc_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup wizard: a saved disc2 stays when no other disc is found, unless it is another edition's or the player
    emptied Other image. The paths are synthetic (nothing is read); each case ends with Next and Start Game and reads
    the saved INI."""
    disc, beside, usb = "/games/xeno/disc1.cue", "/games/xeno/disc2.cue", "/usb/disc2.cue"
    modded, usb_modded, gone = "/games/xeno/disc1-mod.cue", "/usb/disc2-mod.cue", "/gone/disc2.cue"
    search, nowhere = ("setup-folder", "/games/xeno"), ("setup-folder", "/empty")
    fill, clear = ("setup-other", usb), ("setup-other", "")
    old = "/old/disc1.cue"
    # The disc and disc2 saved before; the disc in the drive or not, its path, the other disc the drive has and the
    # one in the folder; the steps; the disc2 saved after (None: not in the INI).
    for name, saved, disc2, start, image, drive, folder, steps, kept in (
        ("1: no disc in the drive, Disc 1 only in the folder", old, usb, "empty", disc, "-", "-", [search], usb),
        ("2: disc in the drive, Disc 1 only in the folder", disc, usb, "drive", disc, usb, "-", [search], usb),
        ("3: both discs in the folder", old, usb, "empty", disc, "-", beside, [search], beside),
        ("3: disc in the drive, both discs in the folder", disc, usb, "drive", disc, usb, beside, [search], beside),
        ("4: another edition's disc2", old, usb_modded, "empty", disc, "-", "-", [search], ""),
        ("4: disc in the drive, another edition's disc2", disc, usb_modded, "drive", disc, usb_modded, "-", [search], ""),
        ("4: a mod's Disc 1, an unmodified disc2", old, usb, "empty", modded, "-", "-", [search], ""),
        ("5: disc in the drive, Other image emptied", disc, usb, "drive", disc, usb, "-", [clear], ""),
        ("Other image filled and emptied after a search", old, usb, "empty", disc, "-", "-", [search, fill, clear], ""),
        ("Other image typed and emptied after a search", old, usb, "empty", disc, "-", "-",
         [search, ("type", usb), ("type", "")], ""),
        ("disc in the drive, Other image emptied after a search that found nothing", disc, usb, "drive", disc, usb, "-",
         [nowhere, clear], ""),
        ("disc in the drive, Other image emptied before a search that found nothing", disc, usb, "drive", disc, usb, "-",
         [clear, nowhere], ""),
        ("a disc chosen in the Found list", old, usb, "empty", disc, "-", "-", [search, ("found", "0")], ""),
        ("a mod's Disc 1 and disc2", old, usb_modded, "empty", modded, "-", "-", [search], usb_modded),
        ("disc2 gone", old, gone, "empty", disc, "-", "-", [search], gone),
        ("disc2 no pair", old, "/usb/disc1.cue", "empty", disc, "-", "-", [search], "/usb/disc1.cue"),
        ("no disc2", old, None, "empty", disc, "-", "-", [search], None),
        ("no disc in the drive, no search", disc, usb, "empty", disc, "-", "-", [], usb),
        ("disc in the drive, disc2 gone, a search that found nothing", disc, gone, "drive", disc, "-", "-", [nowhere],
         gone),
    ):
        ini = work / "wizard-other.ini"
        ini.write_text(f"menu_mode=simple\nbios=none\ndisc={saved}\n" + (f"disc2={disc2}\n" if disc2 else ""),
                       encoding="utf-8")
        p = fx.run([exe, "other", ver.upper(), start, image, drive, folder, *(part for step in steps for part in step)],
                   120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard other disc ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        frames = [line[1:5] for line in lines if line[0] == "frame"]
        shown = [line[3] for line in lines if line[0] == "other_step"]
        stored = fx.keys(ini)
        check(frames[-2][0] == "1" and frames[-1][2:] == ["1", "1"]
              and (stored.get("disc"), stored.get("disc2")) == (image, kept),
              f"Setup wizard other disc ({name}): Next and Start Game save disc2={kept}", repr((frames[-2:], shown, stored)))


def wizard_chosen_disc_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup: a starting disc of another edition than the one the search picked, chosen in Starting disc, clicked in
    Found or typed in Starting image and verified, has the BIOS beside it found; one chosen in Starting disc that has no
    other disc in the folder keeps its saved disc2. The paths are synthetic (nothing is read); each case ends with Start
    (the wizard's Next and Start Game, or the pre-game menu's) and reads the saved INI."""
    folder = "/games/xeno"
    first, second, modded = f"{folder}/A/Disc 1.cue", f"{folder}/A/Disc 2.cue", f"{folder}/B-mod/Disc 1.cue"
    beside, usb, usb_modded = f"{folder}/B-mod/scph5501.bin", "/usb/Disc 2.cue", "/usb/mod/Disc 2.cue"
    choose, found, verify = ("wizard", ("choose", "1")), ("menu", ("found", "1")), ("menu", ("verify", modded))
    # The settings before; the images there are, in the search's order; the pages, and how the second edition's disc is
    # chosen on them after the folder is searched; what is saved with it.
    for name, saved, images, (pages, step), after in (
        ("1: a BIOS beside the disc chosen in Starting disc", {}, [first, modded], choose, {"bios": beside}),
        ("2: a BIOS beside the disc clicked in Found", {}, [first, modded], found, {"bios": beside}),
        ("3: a BIOS beside the disc verified in Starting image", {}, [first, modded], verify, {"bios": beside}),
        ("4: the saved disc2 of the disc chosen in Starting disc", {"bios": "none", "disc": modded, "disc2": usb_modded},
         [first, modded, second, usb_modded], choose, {"disc2": usb_modded}),
        ("5: a saved disc2 of another edition than the disc chosen in Starting disc",
         {"bios": "none", "disc": first, "disc2": usb}, [first, modded, second, usb], choose, {"disc2": ""}),
        ("6: bios=none saved, a BIOS beside the disc chosen in Starting disc", {"bios": "none"}, [first, modded], choose,
         {"bios": "none"}),
    ):
        ini = work / "wizard-chosen.ini"
        ini.write_text("".join(f"{key}={value}\n" for key, value in {"menu_mode": "simple", **saved}.items()),
                       encoding="utf-8")
        p = fx.run([exe, "chosen", ver.upper(), pages, beside, *images, "--", "enter", folder, *step], 120,
                   env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"setup chosen disc ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        picked = [line[1:] for line in lines if line[0] == "chosen_step"]
        check(picked == [[first, second if second in images else ""], [modded, ""]],
              f"Setup chosen disc ({name}): the search picks the first edition, the choice is the second", repr(picked))
        check(lines[-1] == ["chosen_start", "1", "0"],
              f"Setup chosen disc ({name}): Start is taken, no question about the BIOS is asked", repr(lines[-1]))
        stored, expected = fx.keys(ini), {"disc": modded, **after}
        check({key: stored.get(key) for key in expected} == expected,
              f"Setup chosen disc ({name}): Start saves " + ", ".join(f"{key}={value}" for key, value in after.items()),
              repr(stored))


def setup_disc_name_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup: the entries of Starting disc and of Found as the player reads them. Two images of a release's disc that
    would read alike in a list have as much of their folders as tells them apart there; any other keeps its name. The
    paths are synthetic (nothing is read)."""
    own, other = ("US", "JP") if ver == "us" else ("JP", "US")
    folder = "/games/xeno"
    first, second, patched = f"{folder}/A/Disc 1.cue", f"{folder}/B/Disc 1.cue", f"{folder}/C/Patched.cue"
    copy_a, copy_b = f"{folder}/A-copy/Disc 1.cue", f"{folder}/B-copy/Disc 1.cue"
    own1, new1 = f"{folder}/{own}/Disc 1.cue", f"{folder}/{other}/Disc 1.cue"
    new_a, new_b = f"{folder}/{other}/A/Disc 1.cue", f"{folder}/{other}/B/Disc 1.cue"
    one, two = f"{folder}/mod/One.cue", f"{folder}/mod/Two.cue"
    deep = "/".join([folder, *["x" * 200] * 19, "mod"])
    alone, alone_other = f"{own} Disc 1", f"{other} Disc 1"

    def named(*names: str, disc: str = alone) -> list[str]:
        return [f"{disc}: {name}" for name in names]

    # The images there are, in the search's order; the entries of Starting disc and of Found; whether this is a build
    # with one release; the label's translation.
    for name, images, starting, found, single, words in (
        ("1: one file name in two folders", [first, second], named("Disc 1.cue (A)", "Disc 1.cue (B)"),
         named("Disc 1.cue (A)", "Disc 1.cue (B)"), False, ""),
        ("1: one file name in two folders of one name", [f"{folder}/x/A/Disc 1.cue", f"{folder}/y/A/Disc 1.cue"],
         named("Disc 1.cue (x/A)", "Disc 1.cue (y/A)"), named("Disc 1.cue (x/A)", "Disc 1.cue (y/A)"), False, ""),
        ("1: one file name in two folders, and another name", [first, second, patched],
         named("Disc 1.cue (A)", "Disc 1.cue (B)", "Patched.cue"),
         named("Disc 1.cue (A)", "Disc 1.cue (B)", "Patched.cue"), False, ""),
        ("1: one file name, one of them a mod's", [first, f"{folder}/B-mod/Disc 1.cue"],
         named("Disc 1.cue", "Fixture mod"), named("Disc 1.cue (A)", "Disc 1.cue (B-mod)"), False, ""),
        ("1: one file name, the images copies of one edition", [copy_a, copy_b, patched],
         named("Disc 1.cue", "Patched.cue"), named("Disc 1.cue (A-copy)", "Disc 1.cue (B-copy)", "Patched.cue"), False, ""),
        ("1: one file name, two of the other release's discs", [new_a, new_b, own1],
         [alone, *named("Disc 1.cue (A)", "Disc 1.cue (B)", disc=alone_other)],
         [*named("Disc 1.cue (A)", "Disc 1.cue (B)", disc=alone_other), *named("Disc 1.cue")], False, ""),
        ("2: one mod in two folders", [f"{folder}/mod/A/One.cue", f"{folder}/mod/B/Two.cue"],
         named("Fixture mod (A)", "Fixture mod (B)"), named("One.cue", "Two.cue"), False, ""),
        ("2: one mod twice in one folder", [one, two], named("Fixture mod (One)", "Fixture mod (Two)"),
         named("One.cue", "Two.cue"), False, ""),
        ("2: one mod twice in one folder far down", [f"{deep}/One.cue", f"{deep}/Two.cue"],
         named("Fixture mod (One)", "Fixture mod (Two)"), named("One.cue", "Two.cue"), False, ""),
        ("3: ## in a file name", [f"{folder}/Xeno ##1.cue"], [alone], named("Xeno ##1.cue"), False, ""),
        ("3: the label translated", [first, patched], [f"Disque 1 {own} - Disc 1.cue", f"Disque 1 {own} - Patched.cue"],
         [f"Disque 1 {own} - Disc 1.cue", f"Disque 1 {own} - Patched.cue"], False, "Disque %2$d %1$s - %3$s"),
        ("4: one image", [first], [alone], named("Disc 1.cue"), False, ""),
        ("4: two file names", [first, patched], named("Disc 1.cue", "Patched.cue"), named("Disc 1.cue", "Patched.cue"),
         False, ""),
        ("4: a mod's file and another", [patched, one], named("Patched.cue", "Fixture mod"),
         named("Patched.cue", "One.cue"), False, ""),
        ("4: one file name, Disc 1 and Disc 2", [f"{folder}/Disc 1/Xeno.cue", f"{folder}/Disc 2/Xeno.cue"],
         [alone, f"{own} Disc 2"], [*named("Xeno.cue"), *named("Xeno.cue", disc=f"{own} Disc 2")], False, ""),
        ("4: one path twice", [first, first], named("Disc 1.cue", "Disc 1.cue"), named("Disc 1.cue", "Disc 1.cue"),
         False, ""),
        ("5: a copy of an edition", [f"{folder}/copy/One.cue", f"{folder}/copy/Two.cue"], [alone],
         named("One.cue", "Two.cue"), False, ""),
        ("5: a copy of an edition, and another", [f"{folder}/copy/One.cue", f"{folder}/copy/Two.cue", patched],
         named("One.cue", "Patched.cue"), named("One.cue", "Two.cue", "Patched.cue"), False, ""),
        ("6: the other release's disc, both releases", [new1, own1], [alone, alone_other],
         [*named("Disc 1.cue", disc=alone_other), *named("Disc 1.cue")], False, ""),
        ("6: the other release's disc, single release", [new1, own1], [alone],
         [*named("Disc 1.cue", disc=alone_other), *named("Disc 1.cue")], True, ""),
    ):
        ini = work / "setup-names.ini"
        ini.write_text("menu_mode=simple\nbios=none\n", encoding="utf-8")
        p = fx.run([exe, "chosen", own, "wizard", "-", *(["--single"] if single else []), *images, "--", "enter", folder,
                    "list", words, "status"], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"setup disc names ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        items = [line[1:] for line in lines if line[0] == "starting_item"]
        rows = [line[1:] for line in lines if line[0] == "found_item"]
        check([item[1] for item in items] == starting and [row[3] for row in rows] == found,
              f"Setup disc names ({name}): Starting disc and Found read as expected", repr((items, rows)))
        # The closed list shows its chosen entry. Found marks the starting pair, and greys the other release's images
        # where only its own can start.
        shown = [line[1:] for line in lines if line[0] == "starting_value"]
        check(shown == [[item[1]] for item in items if item[0] == "1"],
              f"Setup disc names ({name}): the closed Starting disc reads as its entry", repr((shown, items)))
        pair = next(line[1:] for line in lines if line[0] == "chosen_step")
        flags = [[str(i), str(int(not single or f"/{other}/" not in path)), str(int(path in pair))]
                 for i, path in enumerate(images)]
        check([row[:3] for row in rows] == flags, f"Setup disc names ({name}): Found's chosen and disabled entries",
              repr((rows, pair)))


def wizard_release_switch_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup wizard: a disc of the other release chosen in Starting disc closes the setup for that release's, with the
    BIOS found, the discs left behind, the text and the control layout saved for it. The paths are synthetic (nothing is
    read), "JP" or "US" in one its release; each case reads the whole saved INI."""
    own, other = ("US", "JP") if ver == "us" else ("JP", "US")
    # Where the other release's setup reads the discs left behind; the layout setting of each release.
    left1, left2 = (f"text_other_disc{n}" if ver == "us" else f"japanese_disc{n}" for n in (1, 2))
    layout, other_layout = ("jp_controls_us", "us_controls_jp") if ver == "us" else ("us_controls_jp", "jp_controls_us")
    folder, usb = "/games/xeno", "/usb"
    own1, own2 = f"{folder}/{own}/Disc 1.cue", f"{folder}/{own}/Disc 2.cue"
    mod1, mod2 = f"{folder}/{own}-mod/Disc 1.cue", f"{folder}/{own}-mod/Disc 2.cue"
    new1, new2, usb1 = f"{folder}/{other}/Disc 1.cue", f"{folder}/{other}/Disc 2.cue", f"{usb}/{other}/Disc 1.cue"
    kept, kept_mod, gone = f"/kept/{own}/Disc 1.cue", f"/kept/{own}-mod/Disc 1.cue", f"/old/{own}/Disc 1.cue"
    beside, elsewhere, gone_bios = f"{folder}/scph5501.bin", "/elsewhere/scph5501.bin", "/old/scph5501.bin"
    none = {"bios": "none"}
    # The settings before; the images there are, in the search's order; the BIOS image there is; the folder searched; the
    # discs then chosen in Starting disc, the last the other release's; what is saved besides that disc and an empty
    # disc2 (the settings before stay, but for these).
    for name, saved, images, bios, searched, chosen, after in (
        ("1: a BIOS found", {}, [new1, own1], beside, folder, [new1], {"bios": beside, left1: own1}),
        ("1: a BIOS found, the saved one gone", {"bios": gone_bios}, [new1, own1], beside, folder, [new1],
         {"bios": beside, left1: own1}),
        ("no BIOS found, the saved one gone", {"bios": gone_bios}, [new1, own1], elsewhere, folder, [new1],
         {left1: own1}),
        ("bios=none saved, a BIOS beside the disc", none, [new1, own1], beside, folder, [new1], {left1: own1}),
        ("2: a mod's disc left behind, an unpatched one found", none, [new1, own1, mod1], beside, folder, [mod1, new1],
         {left1: own1}),
        ("2: a mod's two discs left behind, the unpatched ones found", none, [new1, own1, mod1, own2, mod2], beside,
         folder, [mod1, new1], {left1: own1, left2: own2}),
        ("3: a mod's disc left behind, no unpatched one found", none, [new1, mod1, own2], beside, folder, [new1], {}),
        ("4: a saved path gone, another folder searched", {**none, "disc": own1, left1: gone}, [own1, usb1], beside, usb,
         [usb1], {"disc": usb1, left1: own1}),
        ("4: a saved path of the other disc number", {**none, left1: own2}, [new1, own1, own2], beside, folder, [new1],
         {left1: own1, left2: own2}),
        ("4: a saved path of the release chosen", {**none, left1: new1}, [new1, own1], beside, folder, [new1],
         {left1: own1}),
        ("5: a saved disc that is there", {**none, left1: kept}, [new1, own1, kept], beside, folder, [new1], {}),
        ("5: a translation's saved disc that is there", {**none, left1: kept_mod}, [new1, own1, kept_mod], beside, folder,
         [new1], {}),
        ("6: both unpatched discs left behind", none, [new1, new2, own1, own2], beside, folder, [new1],
         {"disc2": new2, left1: own1, left2: own2}),
        ("7: the other release's text, and a text pack",
         {**none, "text_dialogue": "other", "text_battle": "pack:fixture", "text_names": "disc"}, [new1, own1], beside,
         folder, [new1], {"text_dialogue": "disc", left1: own1}),
        ("8: the control layout off", {**none, layout: "0"}, [new1, own1], beside, folder, [new1],
         {other_layout: "1", left1: own1}),
        ("8: the control layout on", {**none, layout: "1"}, [new1, own1], beside, folder, [new1],
         {other_layout: "0", left1: own1}),
        ("8: no control layout chosen", none, [new1, own1], beside, folder, [new1], {left1: own1}),
    ):
        ini = work / "wizard-switch.ini"
        before = {"menu_mode": "simple", **saved}
        ini.write_text("".join(f"{key}={value}\n" for key, value in before.items()), encoding="utf-8")
        # Starting disc lists this release's discs, then the other's.
        listed = [path for release in (own, other) for path in images if path.startswith(f"{searched}/{release}")]
        steps = [("enter", searched), *(("choose", str(listed.index(path))) for path in chosen)]
        p = fx.run([exe, "chosen", ver.upper(), "wizard", bios, *images, "--", *(part for step in steps for part in step)],
                   120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"setup release switch ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        check(lines[-1] == ["chosen_switch", searched, "1"],
              f"Setup release switch ({name}): the setup closes once and hands over the folder searched", repr(lines[-1]))
        stored, changed = fx.keys(ini), {"disc": chosen[-1], "disc2": "", **after}
        check(stored == {**before, **changed}, f"Setup release switch ({name}): the INI gets "
              + ", ".join(f"{key}={value}" for key, value in changed.items()) + " and nothing else", repr(stored))


def setup_release_checks(exe: Path, work: Path, ver: str, check) -> None:
    """A folder search, Found and Starting image with the other release's discs, with and without its executable.
    Observe the setup before Start, the menu closes, the folder handed over and the whole saved INI."""
    own, other = ("US", "JP") if ver == "us" else ("JP", "US")
    folder = "/games/xeno"
    own1, own2 = (f"{folder}/{own}/Disc {n}.cue" for n in (1, 2))
    new1, new2 = (f"{folder}/{other}/Disc {n}.cue" for n in (1, 2))
    mixed = [new1, own1, new2, own2]
    left = "text_other_disc" if ver == "us" else "japanese_disc"
    missing = f"No {own} Xenogears image in {folder} or the folders in it (only another release's)."
    verified = "Image identity and file-table checks passed for both discs"
    wrong = f"This is a {other} disc; this game build requires {own} images."
    ini = work / "setup-release.ini"

    def probe(name, images, *steps, single=False, opened=False, save=None, picked=("", ""), message=""):
        page = "wizard" if steps[:1] == ("enter",) else "menu"
        initial = "menu_mode=simple\nbios=none\n"
        ini.write_text(initial, encoding="utf-8")
        env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
        if opened:
            env["XG_SETUP_FOLDER"] = folder
        p = fx.run([exe, "chosen", own, page, "-", *(["--single"] if single else []), *images, "--", *steps, "status"],
                   120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"setup release ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        stored = fx.keys(ini)
        if save is not None:
            handed = folder if steps[0] in ("enter", "search", "setup-folder") else ""
            check(lines[-1] == ["chosen_switch", handed, "1"],
                  f"Setup release ({name}): switches once and hands over the folder", repr(lines[-1]))
            check(stored == {"menu_mode": "simple", "bios": "none", **save},
                  f"Setup release ({name}): saves {save} and nothing else", repr(stored))
        else:
            check(lines[-1] == ["chosen_open", "0", *picked, message] and ini.read_text(encoding="utf-8") == initial,
                  f"Setup release ({name}): stays open with the expected images and message, saves nothing",
                  repr((lines[-1], stored)))
        return lines

    for action in ("enter", "search", "setup-folder"):
        for images in ([new1], [new2], [new1, new2]):
            name = f"{action}, {other} " + " and ".join(Path(path).stem for path in images)
            probe(name, images, action, folder, save={"disc": images[0], "disc2": new2 if len(images) == 2 else ""})
            probe(f"{name}, single release", images, action, folder, single=True, message=missing)
        probe(f"{action}, both releases found", mixed, action, folder, picked=(own1, own2), message=verified)

    probe("opened on the folder", [new1, new2], opened=True, message=missing)
    lines = probe("search after opening", [new1, new2], "enter", folder, opened=True,
                  save={"disc": new1, "disc2": new2})
    check(["chosen_hint", "Disc folder", missing] not in lines,
          "Setup release: the error from opening is gone on the closing frame", repr(lines))
    mod = f"{folder}/{other}-mod/Disc 1.cue"
    probe("playable translation", [mod], "enter", folder, save={"disc": mod, "disc2": ""})
    release = "US" if ver == "us" else "Japanese"
    translation = (f"Only a translation's discs are in {folder} (Fixture mod). Put your unpatched {release} discs in "
                   "this folder too: the game starts from them, and the translation is chosen under Game text language.")
    probe("text only", [f"{folder}/{other}-mod/text-only.cue"], "enter", folder, message=translation)
    probe("translation, single release", [mod], "enter", folder, single=True, message=translation)

    both_hint = ("Your unpatched US or Japanese discs, or both: the US release can then play the Japanese voices. "
                 "A translation's discs can go here as well.")
    own_hint = ("Your unpatched US discs. For Japanese voices, put your unpatched Japanese discs here too. "
                "A translation's discs can go here as well." if ver == "us" else
                "Your unpatched Japanese discs. A translation's discs can go here as well.")
    found_hint = "Choose the disc to start on; the other disc of the same release goes with it."
    for single in (False, True):
        build = "single release" if single else "both releases"
        lines = probe(f"wizard, {build}", mixed, "enter", folder, single=single, picked=(own1, own2), message=verified)
        hints = [line[2] for line in lines if line[:2] == ["chosen_hint", "Disc folder"] and line[2].startswith("Your ")]
        check(hints == [own_hint if single else both_hint], f"Setup release ({build}): Disc folder hint", repr(hints))
        save = {"disc": new1, "disc2": new2, left + "1": own1, left + "2": own2}
        lines = probe(f"Found, {build}", mixed, "search", folder, "found", "0", single=single,
                      save=None if single else save, picked=(own1, own2), message=verified)
        picked = [line[1:] for line in lines if line[0] == "chosen_step"]
        check(["chosen_enabled", "0" if single else "1"] in lines and picked == [[own1, own2], [own1, own2]],
              f"Setup release ({build}): Found availability and the discs left behind", repr(lines))
        hints = [line[2] for line in lines if line[:2] == ["chosen_hint", "Found"]]
        ending = " This build plays its own release's images only." if single else ""
        check(hints and all(hint == found_hint + ending for hint in hints),
              f"Setup release ({build}): Found hint", repr(hints))

    for partner, saved in (("", ""), (own2, ""), (new1, ""), ("/gone.cue", ""), (new2, new2)):
        probe(f"Starting image, Other image {partner or 'empty'}", mixed, "other", partner, "verify", new1,
              save={"disc": new1, "disc2": saved})
    probe("Starting image over the selected pair", mixed, "search", folder, "verify", new1,
          save={"disc": new1, "disc2": ""})
    probe("Starting image browsed", mixed, "browse", new2, save={"disc": new2, "disc2": ""})
    probe("Starting image, single release", mixed, "verify", new1, single=True, picked=(new1, ""), message=wrong)
    probe("unreadable Starting image", mixed, "verify", "/bad.cue", picked=("/bad.cue", ""),
          message="Fixture image missing")
    probe("own Starting image, invalid pair", mixed, "other", new2, "verify", own1, picked=(own1, new2),
          message="Fixture pair rejected")
    probe("empty folder after valid disc clears stale selection", mixed, "enter", folder, "enter", "/empty",
          picked=("", ""), message="No Xenogears image in /empty or the folders in it.")


def wizard_typed_folder_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup wizard: a path being typed in Disc folder is not searched and saves nothing until Enter or Browse; the
    folder of the disc the setup opened on is searched once. The paths are synthetic (nothing is read); each case
    reads the saved INI."""
    disc, new, old = "/games/xeno/disc1.cue", "/home/new/disc1.cue", "/home/old/other/disc1.cue"
    below, deeper = "/home/new/other/disc1.cue", "/games/xeno/a/other/disc1.cue"
    key = "japanese_disc1" if ver == "us" else "text_other_disc1"
    idle = ("draw", "", None)
    opened, typing = ("draw", "", "/games/xeno"), [("type", "/", None), ("type", "/home", None)]
    # The disc saved before; the folder the other release's setup hands over (None: opened by itself); the disc in the
    # drive or not, its path and the other release's disc; the steps, each with its path and the folder searched then,
    # for the game's images and the text's (None: no search); the other release's disc saved after (None: nothing new
    # in the INI).
    for name, saved, handed, start, image, other, steps, kept in (
        ("1: a saved disc, a path half typed", disc, None, "drive", disc, old, [opened, *typing, idle], None),
        ("2: no folder yet, a path half typed", None, None, "empty", new, old, [idle, *typing, idle], None),
        ("3: a saved disc, a path typed and Enter", disc, None, "empty", new, below,
         [opened, *typing, ("enter", "/home/new", "/home/new"), idle], below),
        ("3: no folder yet, a path typed and Enter", None, None, "empty", new, below,
         [idle, *typing, ("enter", "/home/new", "/home/new"), idle], below),
        ("3: a saved disc, a path half typed, then Browse", disc, None, "empty", new, below,
         [opened, *typing, ("browse", "/home/new", "/home/new"), idle], below),
        ("4: a saved disc, the other release's further down", disc, None, "drive", disc, deeper, [opened, idle, idle],
         deeper),
        ("4: a saved disc not in the drive, the other release's further down", disc, None, "empty", disc, deeper,
         [opened, idle, idle], deeper),
        ("4: a saved disc, a folder handed over", disc, "/games", "drive", disc, deeper,
         [("draw", "", "/games"), idle, idle], deeper),
    ):
        ini = work / "wizard-folder.ini"
        before = {"menu_mode": "simple", "bios": "none", **({"disc": saved} if saved else {})}
        ini.write_text("".join(f"{k}={value}\n" for k, value in before.items()), encoding="utf-8")
        p = fx.run([exe, "folder", ver.upper(), start, image, other, *(part for step in steps for part in step[:2])], 120,
                   env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin",
                        **({"XG_SETUP_FOLDER": handed} if handed else {})})
        if p.returncode != 0:
            raise fx.Broken(f"wizard disc folder ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        searches = [[]]  # when the setup opened, then at each step
        for line in (line.split("\t") for line in p.stdout.splitlines()):
            if line[0] == "folder_step":
                searches.append([])
            elif line[0] == "folder_search":
                searches[-1].append(tuple(line[1:]))
        expected = [[]] + [[("images", folder), ("texts", folder)] if folder else [] for _, _, folder in steps]
        folders = [folder for _, _, folder in steps if folder]
        check(searches == expected, f"Setup wizard disc folder ({name}): the folders searched are {folders}, once each",
              repr(searches))
        stored = fx.keys(ini)
        check(stored == {**before, **({key: kept} if kept else {})},
              f"Setup wizard disc folder ({name}): the INI " + (f"gets {key}={kept}" if kept else "stays as it was"),
              repr(stored))


def wizard_found_disc_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup wizard: the other release's discs in the disc folder are used after a search of it: Battle voices is drawn
    (US), and a saved path that is not that disc any more is replaced (JP: text_other_disc1). The setup is Advanced and
    opens on a disc in the drive; the paths are synthetic (nothing is read) and each case reads the saved INI."""
    own, other = ("us", "jp") if ver == "us" else ("jp", "us")
    key = "japanese_disc1" if ver == "us" else "text_other_disc1"
    folder = "/games/xeno"
    disc, gone = f"{folder}/{own}-disc1.cue", f"/old/{other}/{other}-disc1.cue"
    beside, beside2 = f"{folder}/{other}/{other}-disc1.cue", f"{folder}/{other}/{other}-disc2.cue"
    deeper = f"{folder}/a/{other}/{other}-disc1.cue"
    kept, translated = f"/kept/{other}-disc1.cue", f"/kept/{other}-disc1-mod.cue"
    second, wrong = f"/kept/{other}-disc2.cue", f"/kept/{own}-disc1.cue"
    # The path saved before; the images there are when the setup opens and those put there later; the path saved after;
    # the draws with the US build's Battle voices row. The four draws: the one that searches the folder the setup opened
    # on, one after the later images, one with Enter in Disc folder (the same folder), and one more.
    always, later, never = [True] * 4, [False, False, True, True], [False] * 4
    for name, saved, there, put, after, rows in (
        ("1: discs put in the folder between two searches", None, [], [beside, beside2], None, later),
        ("2: a saved path gone, a disc beside the starting one", gone, [beside], [], beside, always),
        ("2: a saved path gone, a disc further down", gone, [deeper], [], deeper, always),
        ("2: a saved path gone, a disc put in the folder between two searches", gone, [], [beside], beside, later),
        ("2: a saved path of the other disc number", second, [second, beside], [], beside, always),
        ("2: a saved path of this release's disc", wrong, [wrong, beside], [], beside, always),
        ("3: a saved disc, another beside the starting one", kept, [kept, beside], [], kept, always),
        ("3: a saved disc, another further down", kept, [kept, deeper], [], kept, always),
        ("3: a translation's saved disc, another beside the starting one", translated, [translated, beside], [],
         translated, always),
        ("3: a saved path gone, no disc found", gone, [], [], gone, never),
        ("3: a saved path gone, only Disc 2 found beside the starting one", gone, [beside2], [], gone, always),
    ):
        ini = work / "wizard-found.ini"
        before = {"menu_mode": "advanced", "bios": "none", "disc": disc, **({key: saved} if saved else {})}
        ini.write_text("".join(f"{k}={value}\n" for k, value in before.items()), encoding="utf-8")
        steps = [*(("put", path) for path in there), ("draw", ""), *(("put", path) for path in put), ("draw", ""),
                 ("enter", folder), ("draw", "")]
        p = fx.run([exe, "found", ver.upper(), disc, *(part for step in steps for part in step)], 120,
                   env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard found discs ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        drawn = [set(line[5].split("|")) for line in lines if line[0] == "frame"]
        shown = ["##wizard_battle_voices" in ids for ids in drawn]
        if ver == "us":
            check(shown == rows and all("##movie-language" in ids for ids in drawn),
                  f"Setup wizard found discs ({name}): Battle voices is drawn {rows}", repr(shown))
        stored = fx.keys(ini)
        check(stored == {**before, **({key: after} if after else {})},
              f"Setup wizard found discs ({name}): the INI " + (f"has {key}={after}" if after else "stays as it was"),
              repr(stored))
        looks = [int(line[1]) for line in lines if line[0] == "disc_looks"]
        check(len(looks) == 4 and looks[0] > 0 and looks[2] > 0 and looks[1] == looks[3] == 0,
              f"Setup wizard found discs ({name}): images are looked for at a search only, not on the draws between",
              repr(looks))


def bios_row_checks(exe: Path, work: Path, check) -> None:
    valid = "test-bios.bin"
    blank = "No BIOS: the kanji glyphs are blank"
    # The row's own line comes first, wrapped as the messages are (kromPath names no image in this fixture).
    none = ["0", "None read: the save titles on the memory card screens and the text that scrolls over some scenes are "
                 "blank"]
    ini = work / "bios-row.ini"
    for action, path, prior, calls, saved, messages in (
        ("Enter", "none", valid, ["none"], "none", [["0", blank]]),
        ("Use", "none", valid, ["none"], "none", [["0", blank]]),
        ("None##bios", "", valid, ["none"], "none", [["0", blank]]),
        ("pick", valid, "none", [valid], valid, [["0", f"Kanji glyphs from {valid}"]]),
        ("Use", "missing.bin", valid, ["missing.bin"], valid, [["1", "missing.bin is not a 512 KB PS1 BIOS image"]]),
        ("Use", "", valid, [], valid, []),
        ("cancel", "", valid, [], valid, []),
    ):
        name = f"BIOS {action} {path!r}"
        ini.write_text(f"bios={prior}\n", encoding="utf-8")
        p = fx.run([exe, "bios", action, path], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"{name}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        actual = [line[1] for line in lines if line[0] == "bios_call"]
        stored = [line for line in ini.read_text(encoding="utf-8").splitlines() if line.startswith("bios=")]
        shown = [line[1:] for line in lines if line[0] == "bios_message"]
        check(actual == calls and stored == [f"bios={saved}"],
              f"{name} calls kromSetBios with {calls} and leaves bios={saved}", repr((actual, stored)))
        check(shown == [none, *messages], f"{name} shows {messages}", repr(shown))


def wizard_battle_voices_checks(exe: Path, work: Path, ver: str, check) -> None:
    """Setup wizard step 1 on a returning Advanced profile: the Battle voices row's visibility and dispatch,
    with synthetic Japanese-disc discovery and a scratch INI (no disc read)."""
    row_id = "##wizard_battle_voices"
    others = {"cutscene_subtitles": "1", "text_dialogue": "1"}

    def run(name, discs, pick, battle):
        ini = work / f"wizard-battle-{name}.ini"
        ini.write_text("menu_mode=advanced\ndisc=test-disc.cue\n" +
                       "".join(f"{key}={value}\n" for key, value in others.items()) +
                       ("japanese_battle_voices=1\n" if battle else ""), encoding="utf-8")
        p = fx.run([exe, "battle", ver.upper(), discs, pick], 120,
                   env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard battle voices ({name}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        drawn = [set(fields[5].split("|")) for fields in lines if fields[0] == "frame" and len(fields) > 5]
        calls = [fields[1] for fields in lines if fields[0] == "call"]
        return drawn, calls, fx.keys(ini)

    if ver == "us":
        drawn, calls, _ = run("off", "0", "-", False)
        check(len(drawn) == 1 and "##movie-language" in drawn[0] and row_id not in drawn[0] and calls == [],
              "Setup wizard Battle voices: no Japanese discs and setting off hides the row", repr((drawn, calls)))
        for name, discs, pick, battle, value in (
            ("on-without-discs", "0", "English", True, 0),
            ("discs-found", "1", "Japanese", False, 1),
        ):
            drawn, calls, stored = run(name, discs, pick, battle)
            check(len(drawn) == 1 and row_id in drawn[0],
                  f"Setup wizard Battle voices ({name}): the row is drawn", repr(drawn))
            check(calls == [f"regionalSetBattle({value})"],
                  f"Setup wizard Battle voices ({name}): choosing {pick} dispatches exactly "
                  f"regionalSetBattle({value}), no movie, subtitle or caption setter", repr(calls))
            check(stored.get("japanese_battle_voices") == str(value) and
                  {key: stored.get(key) for key in others} == others,
                  f"Setup wizard Battle voices ({name}): INI saves japanese_battle_voices={value} and keeps "
                  "cutscene_subtitles and text_dialogue", repr(stored))
    else:
        drawn, calls, _ = run("jp", "1", "-", False)
        check(len(drawn) == 1 and "##movie-language" in drawn[0] and row_id not in drawn[0] and calls == [],
              "Setup wizard Battle voices: the JP build hides the row with Japanese discs found",
              repr((drawn, calls)))


def wizard_fullscreen_checks(exe: Path, work: Path, check) -> None:
    ini = work / "wizard-fullscreen.ini"
    ini.write_text("fullscreen=0\nupscale=1\n", encoding="utf-8")
    env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
    p = fx.run([exe, "fullscreen"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"wizard fullscreen probe: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = p.stdout.splitlines()
    check(lines[:1] == ["saved fullscreen\t0"], "Setup wizard Fullscreen starts with saved fullscreen=0",
          repr(lines[:1]))
    for offset, phase, preview, selection, fullscreen, calls in (
        (1, "Initial draw", "On", "On", 1, ""),
        (9, "Select Off", "On", "On", 0, "\t0"),
        (17, "Idle after Off", "Off", "Off", 0, "\t0"),
    ):
        observed = lines[offset:offset + 8]
        check(observed == [
            phase,
            f"preview\t##fullscreen\t{preview}",
            f"selected\t##fullscreen\t{selection}",
            "preview\t##upscale\t1x",
            "selected\t##upscale\t1x (PS1 resolution)",
            "upscale\t1",
            f"window\t{fullscreen}\t1",
            f"fullscreen calls{calls}",
        ], f"Setup wizard Fullscreen {phase}: window readback, setter arguments and unchanged 1x scale",
            repr(observed))


def wizard_mode_checks(exe: Path, work: Path, ver: str, check) -> None:
    def run(ini, action):
        p = fx.run([exe, action, ver.upper()], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard {action}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        frames = [(fields[1:5], set(fields[5].split("|"))) for fields in lines if fields[0] == "frame"]
        modes = [fields[1] for fields in lines if fields[0] == "mode"]
        first = [fields[-1].split("|")[:-1] for fields in lines if fields[0] in ("frame", "help")][:2]
        return frames, modes, first

    common = {"Disc folder", "Starting disc", "BIOS folder", "BIOS", "##ui_language", "Language", "Accessibility", "Controls", "Next"}
    advanced_rows = {"##movie-language", "##control_scheme", "##button_symbols", "##setup_wizard_menu_on_startup"}
    for choice in ("Simple", "Advanced"):
        simple = choice == "Simple"
        ini = work / f"wizard-{choice}.ini"
        if not simple:  # a new player who started with a disc before: only the start's own keys are saved (startnotes.h)
            ini.write_text("menu_note=2\nversion_seen=2026.12.24.0\n", encoding="utf-8")
        frames, modes, first = run(ini, choice)
        check(first == [["Simple", "Advanced",
                         "Simple: the settings most players change, and a short setup.",
                         "Advanced: every setting. The setup also asks about voices, subtitles and controls."],
                        ["You can switch at any time in System > This menu."]],
              f"Wizard {choice}: the first screen says what the two modes are, and where to switch", repr(first))
        intro, invalid, valid, language, access, controls, options, rejected, accepted = frames
        nested = language[1] | controls[1] | options[1]
        check(intro[0][0] == "0" and {"Simple", "Advanced"} <= intro[1] and not common & intro[1],
              f"Wizard {choice}: offers both modes before disc and language options", repr(intro))
        check(invalid[0][0] == "-1" and valid[0][0] == "1" and common <= valid[1] and
              "Game text language" in language[1] and "Interface messages" in access[1] and
              "Menu shortcut" in controls[1] and (not advanced_rows & nested if simple else advanced_rows <= nested),
              f"Wizard {choice}: disc validation gates Next and the language and BIOS rows remain", repr(frames[1:3]))
        check({"##preset", "Fullscreen", "##fullscreen", "Resolution", "##upscale", "Start Game"} <= options[1] and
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
        frames, _, _ = run(ini, "returning")
        check(common <= frames[0][1] and not {"Simple", "Advanced"} & frames[0][1],
              f"Wizard returning player ({case}): opens directly to setup", repr(frames))


def wizard_next_checks(exe: Path, work: Path, ver: str, check) -> None:
    # Page 1 with Next pressed and no disc folder yet, one given without a disc in it (then Next again), and one with
    # the disc: what is drawn last, and the page Next went to (-1: none).
    choose = "Choose the folder your disc images are in."
    none = "error: No Xenogears image in /empty or the folders in it."
    for mode in ("simple", "advanced"):
        ini = work / "wizard-next.ini"
        ini.write_text(f"menu_mode={mode}\n", encoding="utf-8")
        p = fx.run([exe, "again", ver.upper(), "/games/xeno/disc1.cue", "next", "-", "enter", "/empty", "next", "-",
                    "enter", "/games/xeno"], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard Next: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        frames = [line.split("\t") for line in p.stdout.splitlines() if line.startswith("frame\t")][:5]
        drawn = [frame[5].split("|")[:-1] for frame in frames]
        before = [(frame[1], texts[-2:]) for frame, texts in zip(frames, drawn)]
        check(before[:3] == [("-1", [choose, "Next"]), ("-1", [none, "Next"]), ("-1", [none, "Next"])]
              and [page for page, _ in before[3:]] == ["-1", "1"]
              and all(texts[-1] == "Next" and not {choose, none} & set(texts) for texts in drawn[3:]),
              f"Wizard Next ({mode}): one line says why it cannot be chosen, and goes with a valid disc", repr(before))


def wizard_later_checks(exe: Path, work: Path, ver: str, check) -> None:
    # The last page's line on opening the settings later, for what the player uses, just before Start Game.
    keys = "Choose how to open settings on the controller. F1 always works."
    for used, line in (
        ("keyboard", keys),
        ("controller", keys),
        ("touch", "The touch pad's menu button (three bars) opens the settings while you play: picture, speed, save "
                  "states and more."),
        ("both", keys),
    ):
        for mode in ("simple", "advanced"):
            ini = work / "wizard-later.ini"
            ini.write_text(f"menu_mode={mode}\n", encoding="utf-8")
            p = fx.run([exe, "later", ver.upper(), used], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
            if p.returncode != 0:
                raise fx.Broken(f"wizard later: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
            drawn = [line.split("\t")[5].split("|")[:-1] for line in p.stdout.splitlines() if line.startswith("frame\t")]
            check(len(drawn) == 1 and drawn[0][-2:] == [line, "Start Game"],
                  f"Wizard Start Game ({used}, {mode}): how to open the settings later", repr(drawn))


# The setup's Preset row: each preset in a sentence (options.cpp presetText), the entry's under the cursor alone while
# the list is open, as the help box does not scroll then: three lines of its narrowest size, 960x720.
PRESET_TEXTS = {
    "Faithful": "The PlayStation's picture, with a CRT television's colours. A texture pack no longer shows.",
    "Enhanced (Normal Mode)": "Normal difficulty, widescreen, 60 Hz and HD-2D. Fewer random battles (25%) with 4x EXP and gold.",
    "Enhanced (Hard Mode)": "Hard difficulty, widescreen, 60 Hz and HD-2D. Fewer random battles (25%) with 4x EXP and gold.",
    "Enhanced (Normal Mode, Undub)": "Enhanced (Normal Mode) with Japanese battle voices, Japanese cutscene audio and "
                                     "Japanese-translation subtitles.",
    "Enhanced (Hard Mode, Undub)": "Enhanced (Hard Mode) with Japanese battle voices, Japanese cutscene audio and "
                                   "Japanese-translation subtitles.",
    "Crisp Widescreen": "Widescreen, high resolution and 60 Hz, without the light and depth effects.",
    "Enhanced 60 Hz": "The Enhanced engine with every 60 Hz mode on: fields (with their 20 and 15 fps rooms), the world "
                      "map and battles.",
    "Phone performance": "Enhanced at 1x with widescreen, 60 Hz and free cameras. No HD art packs, HD-2D effects or shaders.",
    # Performance now also turns Smooth edges (MSAA) off.
    "Performance": "For handhelds and integrated graphics: 2x resolution, Smooth edges (MSAA) and light and depth "
                   "effects off.",
    "Streaming": "More sound queued ahead (100 ms, growing up to 250 ms), so capture and streaming software and busy "
                 "machines do not make it crackle.",
}


def wizard_preset_checks(exe: Path, work: Path, ver: str, check) -> None:
    found = "Your Japanese discs were found: the Undub presets play their voices."
    for mode, discs, voices in (("simple", 3, 0), ("advanced", 3, 0), ("simple", 0, 0), ("advanced", 1, 0),
                                ("simple", 1, 0), ("simple", 3, 1), ("advanced", 3, 1)):
        ini = work / f"wizard-presets-{mode}-{discs}-{voices}.ini"
        ini.write_text(f"menu_mode={mode}\n" + voices * "japanese_battle_voices=1\njapanese_cutscene_audio=1\n"
                       "cutscene_subtitles=2\n", encoding="utf-8")
        p = fx.run([exe, "presets", ver.upper(), str(discs)], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"wizard presets ({mode}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        shown: dict[tuple[str, ...], dict[str, list[str]]] = {}
        for line in (line.split("\t") for line in p.stdout.splitlines()):
            if line[0] in ("preset_closed", "preset_open", "preset_ask", "preset_f1"):
                now = shown[tuple(line)] = {"preset_help": [], "preset_line": []}
            elif line[0] in ("preset_help", "preset_line"):
                now[line[0]].append(line[1])
        # The engine changes when the game starts, so only a running game says "at the next launch"; and a page names
        # what it has itself to add the Japanese discs with.
        questions = {("setup", key[1]): value["preset_line"] for key, value in shown.items() if key[0] == "preset_ask"}
        questions |= {key[1:]: value["preset_line"] for key, value in shown.items() if key[0] == "preset_f1"}
        changes = " -> Enhanced"
        engine = {key: [line for line in lines if line.endswith((changes, changes + " (at the next launch)"))]
                  for key, lines in questions.items()}
        wrong = {key: lines for key, lines in engine.items()
                 if lines != (["Engine: Original -> Enhanced" + " (at the next launch)" * (key[0] == "running")]
                              if key[1].startswith(("Enhanced", "Crisp", "Phone performance")) else [])}
        check(len(questions) == 4 * len(PRESET_TEXTS) and not wrong,
              f"Presets ({mode}, Japanese discs {discs}): only a running game's question says that the engine waits for "
              "the next launch", repr(wrong))
        asks = {"setup": "Put your Japanese discs in the disc folder on the page before.",
                "f1": "Add the disc images in Audio > Japanese audio to apply this preset."}
        wrong = {key: lines for key, lines in questions.items()
                 if [line for line in lines if line in asks.values()]
                 != ([asks["setup" if key[0] == "setup" else "f1"]] if "Undub" in key[1] and discs != 3 else [])}
        check(not wrong, f"Presets ({mode}, Japanese discs {discs}): a missing disc's question says where to add it",
              repr(wrong))
        # The voices and subtitles that are on: in the setup, which asks for them, no preset switches them off; in the
        # pre-game menu and in the game most do.
        listed = {key: [line for line in lines if line.startswith(("Battle voices: ", "Cutscene audio: ", "Subtitles: "))]
                  for key, lines in questions.items()}
        # Battle voices and Cutscene audio now use English / Japanese everywhere (presets, F1, setup).
        on = ["Battle voices: English -> Japanese", "Cutscene audio: English -> Japanese",
              "Subtitles: Off -> Japanese translation"]
        off = ["Battle voices: Japanese -> English", "Cutscene audio: Japanese -> English",
               "Subtitles: Japanese translation -> Off"]
        plain = ("Faithful", "Enhanced (Normal Mode)", "Enhanced (Hard Mode)")
        wrong = {key: lines for key, lines in listed.items()
                 if lines != (on if "Undub" in key[1] and not voices else
                              off if key[0] in ("pregame", "running") and key[1] in plain and voices else [])}
        check(not wrong, f"Presets ({mode}, Japanese voices {('off', 'on')[voices]}): the setup's questions do not switch "
              "them off, the pre-game menu's and the game's do, and the Undub ones switch them on", repr(wrong))
        settings_note = "Choose how to open settings on the controller. F1 always works."
        lines = shown.get(("preset_closed",), {}).get("preset_line", [])
        expected = [found] if mode == "simple" and discs == 3 and ver == "us" else []
        check(lines == [*expected, settings_note],
              f"Setup wizard presets ({mode}, Japanese discs {discs}): F1 reminder and, only in Simple with both "
              "Japanese discs, the Undub note",
              repr(lines))
        if discs != 3 or voices:
            continue
        closed = shown.get(("preset_closed",), {}).get("preset_help", [])
        check(closed[-1:] == ["Choose a preset to review its changes."],
              f"Setup wizard presets ({mode}): the closed list says that choosing one shows its changes", repr(closed))
        opened = {key[1]: value["preset_help"] for key, value in shown.items() if key[0] == "preset_open"}
        check(opened == {name: [text] for name, text in PRESET_TEXTS.items()} and
              all(len(text) <= 170 for text in PRESET_TEXTS.values()),
              f"Setup wizard presets ({mode}): the open list describes the entry under the cursor in one short text",
              repr(opened))
        asked = {key[1]: value["preset_line"] for key, value in shown.items() if key[0] == "preset_ask"}
        check({name: lines[:1] for name, lines in asked.items()} == {name: [text] for name, text in PRESET_TEXTS.items()}
              and all(name in lines[1] for name, lines in asked.items()),
              f"Setup wizard presets ({mode}): each question starts with that text, then names the preset", repr(asked))


def card_image_path_checks(exe: Path, work: Path, check) -> None:
    env = {"XG_SETTINGS": str(work / "card-image-path.ini"), "PATH": "/usr/bin:/bin"}
    p = fx.run([exe, "--card-image-path"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"{exe.parent.name} (card-image-path): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = [line.split("\t") for line in p.stdout.splitlines()]
    frames = [line[1:] for line in lines if line[0] == "card_image_frame"]
    slot1, slot2 = "fixture-slot1.mcd", "fixture-slot2.mcd"
    paths = [frame[:2] + [value for value in frame[2:] if value in (slot1, slot2)] for frame in frames]
    check(paths == [
        ["idle", "1", slot1],
        ["select Slot 2", "1", slot2],
        ["select Slot 1", "1", slot1],
    ], "Memory cards: each slot switch is consumed and shows only the selected image path",
          repr(frames))


def card_image_search_checks(exe: Path, work: Path, check) -> None:
    ini = work / "card-image-search.ini"
    ini.write_text("menu_mode=advanced\n", encoding="utf-8")
    env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
    p = fx.run([exe, "--card-image-search", "card1", "card2"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"{exe.parent.name} (card-image-search): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = [line.split("\t") for line in p.stdout.splitlines()]
    switches = [line[1:] for line in lines if line[0] == "card_switch"]
    check(switches == [["Slot 2", "1", "1"], ["Slot 1", "1", "0"]],
          "Image Search: Card in switches to Slot 2 and back", repr(switches))
    for phase, active, idle in (
        ("initial", "card1", "card2"),
        ("Slot 2", "card2", "card1"),
        ("Slot 1", "card1", "card2"),
    ):
        images = [line[1:] for line in lines if line[0] == f"{phase}-index" and line[3] == "Image"]
        jumps = [line[1:] for line in lines if line[0] == f"{phase}-search"]
        check(images == [["", "Memory cards", "Image", active]],
              f"Image Search {phase}: only {active} is indexed", repr(images))
        check([row for row in jumps if row[0] == active] == [[active, "1", "1", "1", "0", "", "Memory cards", "Image"]],
              f"Image Search {phase}: {active} finds one row and Enter opens Saves > Memory cards > Image", repr(jumps))
        check([row[:3] for row in jumps if row[0] == idle] == [[idle, "0", "0"]],
              f"Image Search {phase}: {idle} gives no match or jump", repr(jumps))
    focus = [line[1:] for line in lines if line[0] == "row_focus"]
    check(focus == [["0", "card1"], ["0", "card2"], ["0", "card1"]],
          "Image Search: Enter focuses the active slot's control after each switch", repr(focus))


def card_import_checks(exe: Path, work: Path, check) -> None:
    env = {"XG_SETTINGS": str(work / "card-import.ini"), "PATH": "/usr/bin:/bin"}
    p = fx.run([exe, "--card-import"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"{exe.parent.name} (card-import): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = [line.split("\t") for line in p.stdout.splitlines()]
    events = [line[1:] for line in lines if line[0] == "card_import"]
    states = [line[1:] for line in lines if line[0] == "card_import_state"]
    messages = [line[1:] for line in lines if line[0] == "card_import_message"]
    # Each click reports consumption and the selected slot after any calls it made.
    save = ["save", "1", "fixture-import.mcs", "0"]
    click = ["click", "Import", "1", "1"]
    check(events == [
        ["click", "Slot 2", "1", "1"],
        save, ["write", "1", "41", "73", "0"], click,
        save, ["write", "1", "41", "73", "1"], click,
    ], "Single save: each Import sends Slot 2's changed bytes to the writer once", repr(events))
    # Each state reports whole-card equality for slots 1 and 2, then the two imported bytes.
    check(states[:1] == [["failure", "1", "1", "22", "22"]],
          "Single save: a failed write restores Slot 2 data and metadata and leaves Slot 1 untouched", repr(states))
    check(states[1:] == [["retry", "1", "0", "41", "73"]],
          "Single save: a successful retry keeps the imported bytes in Slot 2 only", repr(states))
    check(len(messages) == 2 and messages[0][:2] == ["failure", "1"] and "write" in messages[0][2]
          and messages[0][2].endswith("nothing imported.") and messages[1] == ["retry", "0", "Slot 2: Synthetic import"],
          "Single save: the pane shows the write error, then the successful retry", repr(messages))


def card_default_pick_checks(exe: Path, work: Path, check) -> None:
    env = {"XG_SETTINGS": str(work / "card-default-pick.ini"), "XDG_DATA_HOME": str(work / "card-default-data"),
           "PATH": "/usr/bin:/bin"}
    p = fx.run([exe, "--card-default-pick"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"{exe.parent.name} (card-default-pick): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = [line.split("\t") for line in p.stdout.splitlines()]
    frames = [line[1:] for line in lines if line[0] == "card_default_frame"]
    sets = [line[1:] for line in lines if line[0] == "card_default_set"]
    exports = [line[1:] for line in lines if line[0] == "card_default_export"]
    old = ["OLD-SAVE-1:0", "OLD-SAVE-2:0"]
    new = ["NEW-SAVE-1:0", "NEW-SAVE-2:0"]
    # Each frame: click consumed, cardSetSlot calls, cardExportSave calls, then each save row drawn
    # with its selected state.
    check(frames[:3] == [
        ["slot", "1", "0", "0"] + old,
        ["save", "1", "0", "0"] + old,
        ["selected", "1", "0", "0", "OLD-SAVE-1:0", "OLD-SAVE-2:1"],
    ], "Memory cards: the fixture really selects Slot 2's second synthetic save", repr(frames))
    check(frames[3:] == [
        ["default", "1", "1", "0"] + new,
        ["export", "0", "1", "0"] + new,
    ] and sets == [["1:"]] and exports == [],
          "Memory cards: a successful Default image clears the selected save, so Export to this file "
          "cannot write the new card's save under the old save's name", repr((frames, sets, exports)))


def card_slot_export_checks(exe: Path, work: Path, check) -> None:
    env = {"XG_SETTINGS": str(work / "card-slot-export.ini"), "XDG_DATA_HOME": str(work / "card-slot-data"),
           "PATH": "/usr/bin:/bin"}
    p = fx.run([exe, "--card-slot-export"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"{exe.parent.name} (card-slot-export): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = [line.split("\t") for line in p.stdout.splitlines()]
    frames = [line[1:] for line in lines if line[0] == "card_slot_export_frame"]
    exports = [line[1:] for line in lines if line[0] == "card_slot_export"]
    # Each frame: click consumed, active slot (zero-based), cumulative export calls.
    check(frames == [
        ["slot 1", "1", "0", "0"],
        ["pick 1", "1", "0", "0"],
        ["slot 2", "1", "1", "0"],
        ["pick 2", "1", "1", "0"],
        ["back to slot 1", "1", "0", "0"],
        ["export 1", "1", "0", "1"],
        ["back to slot 2", "1", "1", "1"],
        ["export 2", "1", "1", "2"],
    ], "Memory cards: returning to each slot and clicking Export to this file exports once", repr(frames))
    check(exports == [["OLD-SAVE-1:OLD-SAVE-1.mcs"], ["OLD-SAVE-2:OLD-SAVE-2.mcs"]],
          "Memory cards: each slot keeps its selected save's suggested export filename", repr(exports))


def card_restore_checks(exe: Path, work: Path, check) -> None:
    def run(probe: str):
        env = {"XG_SETTINGS": str(work / f"{probe}.ini"), "PATH": "/usr/bin:/bin"}
        p = fx.run([exe, f"--{probe}"], 120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"{exe.parent.name} ({probe}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        frames = [line[1:] for line in lines if line[0] == "card_frame"]
        calls = [line[1:] for line in lines if line[0] == "card_restore"]
        return frames, calls

    frames, calls = run("card-restore")
    # Each frame reports click consumed, popup open, and cumulative restore calls.
    check(frames == [
        ["slot", "1", "0", "0"],
        ["backup", "1", "0", "0"],
        ["pending", "1", "1", "0"],
        ["cancel", "1", "0", "0"],
        ["after cancel", "1", "0", "0"],
        ["reopened", "1", "1", "0"],
        ["confirm", "1", "0", "1"],
    ] and calls == [["1", "slot2-older.mcd"]],
          "Memory cards: restore waits, cancels and confirms the selected Slot 2 backup once",
          repr((frames, calls)))

    frames, calls = run("card-restore-busy")
    check(frames == [
        ["slot", "1", "0", "0"],
        ["backup", "1", "0", "0"],
        ["busy opener", "0", "0", "0"],
        ["idle opener", "1", "1", "0"],
        ["busy confirm", "0", "1", "0"],
        ["idle confirm", "1", "0", "1"],
    ] and calls == [["1", "slot2-older.mcd"]],
          "Memory cards: busy Slot 2 blocks opening and confirmation until it is idle",
          repr((frames, calls)))

    frames, calls = run("card-restore-image")
    check(frames == [
        ["slot", "1", "0", "0"],
        ["backup", "1", "0", "0"],
        ["opener", "1", "1", "0"],
        ["changed confirm", "0", "1", "0"],
        ["absent confirm", "0", "1", "0"],
        ["present confirm", "1", "0", "1"],
    ] and calls == [["1", "slot2-older.mcd"]],
          "Memory cards: restore stays blocked while Slot 2's image differs from the one it opened "
          "with or the card is out, then confirms once",
          repr((frames, calls)))

    p = fx.run([exe, "--card-restore-switch"], 120,
               env={"XG_SETTINGS": str(work / "card-restore-switch.ini"), "PATH": "/usr/bin:/bin"})
    if p.returncode != 0:
        raise fx.Broken(f"{exe.parent.name} (card-restore-switch): exit {p.returncode}\n"
                        f"{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = [line.split("\t") for line in p.stdout.splitlines()]
    frames = [line[1:] for line in lines if line[0] == "card_switch_frame"]
    calls = [line[1:] for line in lines if line[0] == "card_switch_restore"]
    # Each frame: phase, click consumed, popup open, cumulative restore calls, shown slot; the
    # opener's restoreSlot only means something once the popup is open.
    shown = [f[:5] for f in frames]
    check(shown == [
        ["slot 2", "1", "0", "0", "1"],
        ["pick on slot 2", "1", "0", "0", "1"],
        ["slot 1", "1", "0", "0", "0"],
        ["slot 1 opener", "0", "0", "0", "0"],
        ["back to slot 2", "1", "0", "0", "1"],
        ["slot 2 opener", "0", "0", "0", "1"],
        ["repick on slot 2", "1", "0", "0", "1"],
        ["repicked opener", "1", "1", "0", "1"],
    ] and frames[-1][5:] == ["1"] and calls == [],
          "Memory cards: a backup picked on Slot 2 does not carry over a switch to Slot 1 or back, so "
          "Restore selected backup opens nothing until one is picked again, then asks for Slot 2",
          repr((frames, calls)))

    def outcome(probe: str, *args: str):
        ini = work / f"{probe}.ini"
        if probe == "card-restore-search":
            ini.write_text("menu_mode=advanced\n", encoding="utf-8")
        env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
        p = fx.run([exe, f"--{probe}", *args], 120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"{exe.parent.name} ({probe}): exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        return ([line[1:] for line in lines if line[0] == "card_outcome_frame"],
                [line[1:] for line in lines if line[0] == "card_outcome_restore"])

    # Each frame: phase, click consumed, popup open, cumulative restore calls, backup lists since the
    # pick, counts of success and failure lines, the error flag. Search adds match count and first label.
    frames, calls = outcome("card-restore-ok")
    check([f[:4] for f in frames[:2]] == [["slot", "1", "0", "0"], ["backup", "1", "0", "0"]]
          and frames[2:] == [
              ["opener", "1", "1", "0", "0", "0", "0", "0"],
              ["confirm", "1", "0", "1", "0", "0", "0", "0"],
              ["after confirm", "1", "0", "1", "1", "1", "0", "0"],
              ["next opener", "0", "0", "1", "1", "1", "0", "0"],
          ] and calls == [["1", "slot2-older.mcd"]],
          "Memory cards: a successful Restore whole card lists Slot 2's backups again and clears the pick, "
          "so Restore selected backup is disabled and opens nothing",
          repr((frames, calls)))

    frames, calls = outcome("card-restore-fail")
    check([f[:4] for f in frames[:2]] == [["slot", "1", "0", "0"], ["backup", "1", "0", "0"]]
          and frames[2:] == [
              ["opener", "1", "1", "0", "0", "0", "0", "0"],
              ["confirm", "1", "0", "1", "0", "0", "0", "1"],
              ["after confirm", "1", "0", "1", "0", "0", "1", "1"],
              ["next opener", "1", "1", "1", "0", "0", "1", "1"],
              ["retry confirm", "1", "0", "2", "0", "0", "1", "1"],
              ["after retry", "1", "0", "2", "0", "0", "1", "1"],
          ] and calls == [["1", "slot2-older.mcd"], ["1", "slot2-older.mcd"]],
          "Memory cards: a failed Restore whole card shows an error, lists no backups again and keeps the "
          "pick, so Restore selected backup reopens the confirmation for the same backup",
          repr((frames, calls)))

    for result, success, failure in (("ok", "1", "0"), ("fail", "0", "1")):
        frames, calls = outcome("card-restore-search", result)
        check([f[:4] for f in frames[:6]] == [
            ["slot", "1", "0", "0"],
            ["search", "1", "0", "0"],
            ["backup", "1", "0", "0"],
            ["opener", "1", "1", "0"],
            ["confirm", "1", "0", "1"],
            ["after confirm", "1", "0", "1"],
        ] and all(f[8:] == ["1", "Backups"] for f in frames[1:6]) and calls == [["1", "slot2-older.mcd"]],
              f"Memory cards Search ({result}): Backups alone stays visible through restore and the next frame",
              repr((frames, calls)))
        check([f[5:8] for f in frames if f[0] == "after confirm"] == [[success, failure, failure]],
              f"Memory cards Search ({result}): Backups shows exactly one restore result with the right error flag",
              repr(frames))
        check([f[:1] + f[5:] for f in frames[6:]] == [
            ["single save", success, failure, failure, "1", "Single save"],
            ["image", "0", "0", failure, "1", "Image"],
            ["reindex", "0", "0", failure, "1", "Image"],
        ], f"Memory cards Search ({result}): Single save shows the result once, Image and indexing show none",
              repr(frames))


def search_reset_checks(exe: Path, work: Path, check) -> None:
    ini = work / "search-reset.ini"
    ini.write_text("text_hold_fast=4\npause_minimized=1\n", encoding="utf-8")
    env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
    p = fx.run([exe, "--search-reset"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"{exe.parent.name}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    lines = [line.split("\t") for line in p.stdout.splitlines()]
    rows = [line[1:] for line in lines if line[0] == "search_rows"]
    finishes = [line[1:] for line in lines if line[0] == "search_finish"]
    saved = [line[1] for line in lines if line[0] == "search_ini"]
    check(rows == [["before reset", "text_hold_fast", "pause_minimized"],
                   ["after reset", "pause_minimized"], ["targeted query", "text_hold_fast"]],
          "Search: Only changed loses the reset row and Every setting finds it again", repr(rows))
    check(finishes == [["before reset", "1", "1", "1"],
                       ["after reset", "0", "1", "1"], ["targeted query", "0", "1", "1"]],
          "Search: picker selections are consumed, the row reset succeeds and each frame clears its rows",
          repr(finishes))
    check(sorted(saved) == ["pause_minimized=1", "text_hold_fast=0"],
          "Search: the row reset immediately saves text_hold_fast=0 and preserves pause_minimized=1", repr(saved))


def disc_search_checks(exe: Path, work: Path, check) -> None:
    swap_rows = [["Other disc", "disc2", "disc_swap"], ["Automatic disc swap", "disc_swap"]]
    all_rows = [["Current disc"], *swap_rows, ["BIOS (kanji)", "bios"], ["Setup"]]
    for mode in ("advanced", "simple"):
        ini = work / f"disc-search-{mode}.ini"
        # Only the path strings exist. Each mode has a fresh process and its own scratch INI.
        paths = [f"bios={work / 'missing-bios.bin'}", f"disc2={work / 'missing-other.cue'}"]
        seed = [f"menu_mode={mode}", *paths, "disc_swap=auto"]
        ini.write_text("\n".join(seed) + "\n", encoding="utf-8")
        env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
        p = fx.run([exe, "--disc-search"], 120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"{exe.parent.name}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        frames = [line[1:] for line in lines if line[0] == "disc_frame"]
        calls = [line[1:] for line in lines if line[0] == "disc_set"]
        name = f"Discs and BIOS Search ({mode})"
        modes = [line[1:] for line in lines if line[0] == "disc_mode"]
        check(modes == [["1" if mode == "simple" else "0"]], f"{name} loads the requested mode", repr(modes))
        # Search also matches descriptions outside this group, including Startup menu in Advanced.
        group = ["System", "Discs and BIOS"]
        outside = [line[2:] for line in lines if line[:2] == ["disc_row", "all"] and line[2:4] != group]
        if outside:
            print(f"      {name} also matched outside the group: {outside}")
        total = str(len(all_rows) + len(outside))
        check(frames == [
            # Matches, drawn rows, Only changed, reset, frame cleared, swap setting after finishPage.
            ["all", total, total, "0", "0", "1", "auto"],
            ["auto", "0", "0", "1", "0", "1", "auto"],
            ["manual", "2", "2", "1", "1", "1", "auto"],
            ["after", "0", "0", "1", "0", "1", "auto"],
        ], f"{name} filters both swap rows and clears them on the next frame", repr(frames))
        for phase, expected in (("all", all_rows), ("auto", []), ("manual", swap_rows), ("after", [])):
            rows = [line[4:] for line in lines if line[:4] == ["disc_row", phase, *group]]
            check(sorted(rows) == sorted(expected), f"{name} {phase} shows the exact labels and keys", repr(rows))
        check(calls == [["manual", "1"]], f"{name} resetting Other disc enables automatic swap once", repr(calls))
        for phase, swap in (("manual", "manual"), ("reset", "auto")):
            saved = [line[2] for line in lines if line[:2] == ["disc_ini", phase]]
            check(sorted(saved) == sorted([f"menu_mode={mode}", *paths, f"disc_swap={swap}"]),
                  f"{name} {phase} saves {swap} with both paths intact", repr(saved))


def setup_again_checks(exe: Path, work: Path, check) -> None:
    for mode in ("advanced", "simple"):
        for where, shown in (("game", True), ("setup", False), ("online", False), ("lost", False)):
            ini = work / "setup-again.ini"
            ini.write_text(f"menu_mode={mode}\n", encoding="utf-8")
            p = fx.run([exe, "--setup-again", where], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
            if p.returncode != 0:
                raise fx.Broken(f"{exe.parent.name}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
            lines = [line.split("\t") for line in p.stdout.splitlines()]
            rows = [line[2] for line in lines if line[0] == "setup_row" and line[1] == "Discs and BIOS"]
            indexed = [line[1:] for line in lines if line[0] == "setup_index"]
            check(len(rows) == 4 + shown and (rows[-1] == "Setup") == shown and "Setup" not in rows[:-1]
                  and indexed == [["1" if shown else "0"]],
                  f"Setup again ({where}, {mode}): " + ("the last row of Discs and BIOS" if shown else "no such row"),
                  repr((rows, indexed)))
            if not shown:
                continue
            steps = [line for line in lines if line[0] in ("setup_click", "setup_text", "setup_restart")]
            question = ["setup_text", "Start the game again with the setup? Progress since your last save is lost. Your "
                                      "settings, memory cards and save states stay."]
            opened = [question, ["setup_click", "Run the setup again...", "1", "1"], question]
            check(steps == [*opened, ["setup_click", "Cancel", "1", "0"],
                            *opened, ["setup_restart"], ["setup_click", "Restart now", "1", "0"]],
                  f"Setup again ({mode}): the question first, Cancel starts nothing, Restart now starts it once",
                  repr(steps))


def picker_checks(exe: Path, work: Path, check) -> None:
    keys = {30: "bios", 31: "disc2"}
    paths = {30: "chosen.bin", 31: "chosen.cue"}
    cases = [(tag, result) for tag in (30, 31) for result in ("cancel", "back", "pick")]
    for first, outcome in [*cases, (31, "refused")]:
        other = 31 if first == 30 else 30
        name = f"Picker {keys[first]} then {keys[other]} ({outcome})"
        ini = work / f"picker-{first}-{outcome}.ini"
        ini.write_text("bios=prior.bin\ndisc2=prior.cue\n", encoding="utf-8")
        env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
        p = fx.run([exe, "--picker", str(first), outcome], 120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"{name}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        frames = [line[1:] for line in lines if line[0] == "picker_frame"]
        # Index ready, matches, requested click taken, pending, browser tag.
        check(frames[:4] == [
            ["open", "1", "1", "1", "1", str(first)],
            ["pending", "1", "1", "1", "1", str(first)],
            ["index", "1", "0", "1", "0", str(first)],
            ["open other", "1", "1", "1", "0" if outcome == "back" else "1", str(other)],
        ], f"{name} keeps one pending picker, reindexes with no matches and opens the other row", repr(frames))
        rows = [(line[1], line[5]) for line in lines if line[0] == "disc_row"]
        check(rows == [(phase, keys[tag]) for phase, tag in (
            ("open", first), ("pending", other), ("open other", other), ("other", other),
            ("other again", other), ("return", first), ("again", first),
        )], f"{name} draws only the queried row on each Search frame", repr(rows))
        calls = [line[1:] for line in lines if line[0] == "picker_set"]
        expected = []
        saved = {30: "prior.bin", 31: "prior.cue"}
        if outcome == "pick":
            folder = [line[1:] for line in lines if line[0] == "picker_folder"]
            check(folder == [["1", "0"]], f"{name} delivers the intervening folder once", repr(folder))
            expected.append(["other", keys[other], paths[other]])
            saved[other] = paths[other]
        expected.append(["return", keys[first], "missing.cue" if outcome == "refused" else paths[first]])
        if outcome != "refused":
            saved[first] = paths[first]
        check(calls == expected, f"{name} calls only the matching setter once per answer across two draws", repr(calls))
        state = [line[1:] for line in lines if line[0] == "picker_state"]
        check(state == [[saved[30], saved[31], "1" if outcome == "refused" else "0"]],
              f"{name} keeps the active paths on cancellation or refusal", repr(state))
        if outcome == "refused":
            shown = [line[2] for line in lines if line[:2] == ["disc_text", "return"]]
            check("Synthetic pair error for drive.cue and missing.cue" in shown,
                  f"{name} shows the pair verification error in the row", repr(shown))


def picker_length_checks(exe: Path, work: Path, check) -> None:
    for tag, key, filename in ((30, "bios", "file.bin"), (31, "disc2", "file.cue")):
        fitting = "path/" * 203 + filename  # 1023 ASCII bytes
        for source in ("dialogDone", "browserDone"):
            name = f"Picker {key} via {source}"
            ini = work / f"picker-length-{tag}-{source}.ini"
            ini.write_text("bios=prior.bin\ndisc2=prior.cue\n", encoding="utf-8")
            env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
            p = fx.run([exe, "--picker-length", str(tag), source, fitting], 120, env=env)
            if p.returncode != 0:
                raise fx.Broken(f"{name}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
            lines = [line.split("\t") for line in p.stdout.splitlines() if line.startswith("picker_")]
            calls = [line[1:] for line in lines if line[0] == "picker_set"]
            states = [line[1:] for line in lines if line[0] == "picker_state"]
            prior = ["edit.bin", "edit.cue", "prior.bin", "prior.cue"]
            after = prior.copy()
            after[tag - 30] = after[tag - 30 + 2] = fitting
            check(["picker_rejected", "0", "1"] in lines and states[:1] == [["long", *prior]]
                  and not any(call[0] == "long" for call in calls),
                  f"{name} rejects 1024 bytes without queuing a prefix, changing either field or calling a setter",
                  repr(lines)[:300])
            check(calls == [["fit", key, fitting]] and states[1:] == [["fit", *after], ["again", *after]],
                  f"{name} accepts a 1023-byte retry intact exactly once", repr(calls))
            check(["picker_small", "0", "old", "0", "1"] in lines,
                  f"{name} discards an answer too large for the caller and leaves its buffer intact", repr(lines[-1:]))
            warnings = [line for line in p.stderr.splitlines() if "path" in line and "too long" in line]
            check(len(warnings) == 2, f"{name} logs one warning per rejected path", repr(warnings))


def typed_path_checks(exe: Path, work: Path, check) -> None:
    """A path typed for a card, the BIOS or the other disc: the setter gets it whole (the start folder is /start/),
    but "none", one cdSetupPath refuses (in "C:") and one too long whole for the field (1023 bytes) as typed."""
    for field, button, name in (("card1", "Insert", "my.mcd"), ("bios", "Use", "my.bin"), ("disc2", "Use", "my.cue")):
        fits = "m" * (1023 - len("/start/") - len(name)) + name
        for case, action, typed, want in (
            ("a short path", button, name, f"/start/{name}"),
            ("a short path", "Enter", name, f"/start/{name}"),
            ("a short path that just fits whole", button, fits, f"/start/{fits}"),
            ("none", button, "none", "none"),
            ("a whole path", button, f"/kept/{name}", f"/kept/{name}"),
            ("a refused path", button, f"C:{name}", f"C:{name}"),
            ("a short path too long whole", button, f"m{fits}", f"m{fits}"),
        ):
            what = f"Typed path {field} {action} ({case})"
            env = {"XG_SETTINGS": str(work / "typed-path.ini"), "PATH": "/usr/bin:/bin"}
            (work / "typed-path.ini").write_text("bios=prior.bin\ndisc2=prior.cue\n", encoding="utf-8")
            p = fx.run([exe, "--typed-path", field, typed, action], 120, env=env)
            if p.returncode != 0:
                raise fx.Broken(f"{what}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
            lines = [line.split("\t") for line in p.stdout.splitlines()]
            calls = [line[-2:] for line in lines if line[0] in ("typed_set", "picker_set")]
            held = [line[1] for line in lines if line[0] == "typed_field"]
            check(calls == [[field, want]] and held == [want],
                  f"{what}: the setter gets it once {'as typed' if want == typed else 'whole'}, as the field then holds it",
                  repr((calls, held))[:300])


def text_image_checks(exe: Path, work: Path, check) -> None:
    """F1 > Language > Translation sources, the real gameTextRows. The start folder is /start/; a path ending in
    "1.cue" or "2.cue" reads as that disc's image, short or whole (no file is read)."""
    ini = work / "text-images.ini"
    kept = {"text_image1": "/kept/german1.cue", "text_image2": "/kept/german2.cue"}

    def play(saved: dict[str, str], *runs: list[str]) -> list[tuple[list[str], list[str], dict[str, str]]]:
        """Each press of every run (a process of its own: a restart): the two fields, the texts drawn after it, and
        the INI then on disk, the spaces at its values' ends kept."""
        ini.write_text("".join(f"{key}={value}\n" for key, value in saved.items()), encoding="utf-8")
        presses: list[tuple[list[str], list[str], dict[str, str]]] = []
        for steps in runs:
            p = fx.run([exe, "--text-images", *steps], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
            if p.returncode != 0:
                raise fx.Broken(f"translation sources {steps}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
            for line in p.stdout.split("\n"):
                kind, _, rest = line.partition("\t")
                if kind == "text_step":
                    _, disc1, disc2, *texts = rest.split("\t")
                    presses.append(([disc1, disc2], texts, {}))
                elif kind == "text_ini":
                    key, _, value = rest.partition("=")
                    presses[-1][2][key] = value
        return presses

    def unchanged(saved: dict[str, str]) -> bool:
        """The file after the process ended, which saves what is pending."""
        return ini.read_text(encoding="utf-8") == "".join(f"{key}={value}\n" for key, value in saved.items())

    for disc in (1, 2):
        refusal = f"Check the path for Disc {disc}."
        for press, how in ((f"use{disc}", "Use"), (f"enter{disc}", "Enter")):
            want = {**kept, f"text_image{disc}": f"/start/german{disc}.cue"}
            got = play(kept, [f"{disc}=german{disc}.cue", press])
            check(got == [(list(want.values()), [], want)],
                  f"Translation sources {how}, Disc {disc}: a short good path is saved whole", repr(got))
            for case, path in (("an unreadable path", "missing.cue"),
                               ("the other disc's image", f"german{3 - disc}.cue")):
                fields = list({**kept, f"text_image{disc}": f"/start/{path}"}.values())
                got = play(kept, [f"{disc}={path}", press])
                check(got == [(fields, [refusal], kept)] and unchanged(kept),
                      f"Translation sources {how}, Disc {disc}: {case} saves nothing, stays in its field and draws "
                      f"'{refusal}'", repr(got))
    for press, how in (("use1", "Use"), ("remember", "Remember")):
        got = play(kept, ["name=German", "1=missing.cue", press, "1=german1.cue", "use1"])
        check([texts for _, texts, _ in got] == [["Check the path for Disc 1."], []],
              f"Translation sources: a good Use clears what {how} said of the path before", repr(got))
    want = {**kept, "text_image1": ""}
    got = play(kept, ["1=", "use1"])
    check(got == [(list(want.values()), [], want)], "Translation sources: Use of an empty path clears the setting",
          repr(got))

    def entry(slot: int, name: str, *discs: str) -> dict[str, str]:
        return {f"text_library_{slot}_{field}": value for field, value in zip(("name", "disc1", "disc2"), (name, *discs))}

    got = play({}, ["name=German", "1=german1.cue", "2=german2.cue", "remember"])
    whole = ["/start/german1.cue", "/start/german2.cue"]
    check(got == [(whole, ["Saved to Language."], entry(0, "German", *whole))],
          "Translation sources: Remember saves short paths whole", repr(got))
    german = entry(0, "German", "/kept/german1.cue", "/kept/german2.cue")
    for press, how in (("remember", "Remember"), ("setup", "the setup's Use this translation")):
        got = play({}, *([f"name={name}", "1=/kept/german1.cue", "2=/kept/german2.cue", press]
                         for name in ("German ", "German ", " \tGerman")))
        library = [{key: value for key, value in saved.items() if key.startswith("text_library_")} for *_, saved in got]
        check(library == [german] * 3, f"Translation sources: 'German ' saved again after a restart ({how}) is one "
              "entry, German", repr(library))
    two = {**german, **entry(1, "French", "/kept/french1.cue", "/kept/french2.cue")}
    got = play(two, ["name=German", "1=missing.cue", "remember", "name=   ", "1=german1.cue", "remember"])
    check([(texts, saved) for _, texts, saved in got] == [(["Check the path for Disc 1."], two), ([], two)]
          and unchanged(two), "Translation sources: a name of spaces saves nothing, and what was said before goes",
          repr(got))
    for slot, name in enumerate(("German", "French")):
        got = play(two, [f"name={name}", "1=/new/disc1.cue", "remember"])
        check([(texts, saved) for _, texts, saved in got]
              == [(["Saved to Language."], {**two, **entry(slot, name, "/new/disc1.cue", "")})],
              f"Translation sources: {name} updated by name with Disc 1 alone leaves the other entry as it was", repr(got))


def text_source_checks(exe: Path, work: Path, check) -> None:
    """F1 > Language > Individual text settings, the real gameTextRows: one category on a pack or on the disc, the
    others on the disc. The pack list has one pack, "listed", named Listed pack."""
    ini = work / "text-sources.ini"
    keys = ("text_dialogue", "text_battle", "text_menus", "text_names")  # in GT_* order

    def play(category: int, pack: str) -> dict[str, dict[str, list[list[str]]]]:
        """The records of each frame (idle, Disc picked in the category's drop-down, after) by kind; of the hints
        only the status texts."""
        ini.write_text("", encoding="utf-8")
        p = fx.run([exe, "--text-sources", str(category), pack], 120,
                   env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"text sources {category} {pack}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        frames: dict[str, dict[str, list[list[str]]]] = {
            frame: {kind: [] for kind in ("preview", "selected", "hint", "set")} for frame in ("idle", "pick", "after")}
        for line in p.stdout.splitlines():
            record = line.split("\t")
            if record[0] == "text_source" and (record[2] != "hint" or record[-1].startswith("Synthetic status")):
                frames[record[1]][record[2]].append(record[3:])
        return frames

    def rows(key: str, shown: str) -> list[list[str]]:
        return [[other, shown if other == key else "Disc"] for other in keys]

    on_disc = [[key, "Disc"] for key in keys]
    for category, key in enumerate(keys):
        name = f"Individual text settings, {key}"
        picked = [[str(category), "disc"]]
        got = play(category, "gone")
        idle, pick, after = got.values()
        check(idle["preview"] == rows(key, "gone") and idle["selected"] == [row for row in on_disc if row[0] != key],
              f"{name}: a pack that is not listed previews its id, with no entry chosen", repr(idle))
        check(idle["hint"] == [[key, "Synthetic status: gone"]],
              f"{name}: a pack that is not listed has its status drawn", repr(idle))
        check([frame["set"] for frame in got.values()] == [[], picked, []] and after["preview"] == on_disc,
              f"{name}: Disc picked over a pack that is not listed sets the category to the disc's text once",
              repr((pick, after)))
        got = play(category, "listed")
        idle = got["idle"]
        check(idle["preview"] == idle["selected"] == rows(key, "Listed pack")
              and idle["hint"] == [[key, "Synthetic status: listed"]]
              and [frame["set"] for frame in got.values()] == [[], picked, []],
              f"{name}: a listed pack shows its name and status, and Disc replaces it", repr(got))
        got = play(category, "")
        check(all(frame == {"preview": on_disc, "selected": on_disc, "hint": [], "set": []} for frame in got.values()),
              f"{name}: on the disc it shows Disc and no status, and picking Disc sets nothing", repr(got))


def second_language_checks(exe: Path, work: Path, check, region: str) -> None:
    """Simple mode, with one pack and one text image. Choosing either leaves the game's text alone."""
    ini = work / "second-language.ini"
    native = "English" if region == "us" else "Japanese"
    library = {"text_library_0_name": "Saved", "text_library_0_disc1": "saved1.cue", "text_library_0_disc2": "saved2.cue"}

    def play(dialogue: str, second: str, pick: str = ""):
        seed = {"menu_mode": "simple", "text_second": second, **library}
        ini.write_text("".join(f"{key}={value}\n" for key, value in seed.items()), encoding="utf-8")
        result = fx.run([exe, "--second-language", dialogue, pick], 120,
                        env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if result.returncode:
            raise fx.Broken(f"second language: exit {result.returncode}\n{result.stdout[-800:]}{result.stderr[-800:]}")
        lines = [line.split("\t") for line in result.stdout.splitlines()]
        return ([row[1] for row in lines if row[0] == "preview"],
                [row[1] for row in lines if row[0] == "option"],
                [row[1] for row in lines if row[0] == "option" and row[2] == "1"],
                [row[-1] for row in lines if row[:2] == ["hint", "text_second"]], fx.keys(ini))

    preview, choices, picked, hints, saved = play("disc", "pack:gone")
    check(any("Select+Triangle" in h and "Ctrl+T" in h for h in hints),
          "Second language explains the two swap shortcuts", repr(hints))
    check(preview == picked == ["Off"] and choices == ["Off", "Saved", "Listed pack"]
          and any("gone" in h for h in hints) and saved.get("text_second") == "pack:gone",
          "Second language keeps a missing pack by id while showing Off", repr((preview, choices, picked, hints, saved)))
    preview, choices, picked, hints, saved = play("pack:listed", "pack:listed")
    check(preview == picked == ["Off"] and choices == ["Off", native, "Saved"]
          and any("already shows" in h for h in hints) and saved.get("text_second") == "pack:listed",
          "Second language leaves out the pack already used for dialogue", repr((preview, choices, picked, hints, saved)))
    preview, choices, picked, _, saved = play("image", "pack:listed", "Off")
    check(preview == picked == ["Listed pack"] and choices == ["Off", native, "Listed pack"]
          and not saved.get("text_second"), "Second language leaves out images in use and can be turned off",
          repr((preview, choices, picked, saved)))
    saved = play("disc", "pack:listed", "Saved")[-1]
    check(saved == {**library, "menu_mode": "simple", "text_second": "image",
                    "text_image1": "saved1.cue", "text_image2": "saved2.cue"},
          "Second language picks a saved image pair without changing Game text language", repr(saved))


def japanese_disc_checks(exe: Path, work: Path, check) -> None:
    """F1 > Audio > Japanese audio, the two discs' rows of the real audioSection. The start folder is /start/; a path
    ending in "1.cue" or "2.cue" is taken as that disc's image (no file is read)."""
    ini = work / "japanese-discs.ini"
    kinds = ("set", "look", "field", "text")

    def play(*steps: str) -> list[dict[str, list[list[str]]]]:
        """Each step's records by kind (the fixture's japaneseDiscsProbe says what they are)."""
        ini.write_text("menu_mode=advanced\n", encoding="utf-8")
        p = fx.run([exe, "--japanese-discs", *steps], 120, env={"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"})
        if p.returncode != 0:
            raise fx.Broken(f"Japanese discs {steps}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        played: list[dict[str, list[list[str]]]] = []
        for line in p.stdout.splitlines():
            kind, *values = line.split("\t")
            if kind == "japanese_step":
                played.append({kind: [] for kind in kinds})
            elif kind.startswith("japanese_"):
                played[-1][kind.removeprefix("japanese_")].append(values)
        return played

    keys = ("japanese_disc1", "japanese_disc2")
    for disc, key in enumerate(keys, 1):
        name = f"Japanese Disc {disc}"
        old, new, wrong = f"/kept/old{disc}.cue", f"/start/new{disc}.cue", f"/start/new{3 - disc}.cue"
        refusal = [key, f"Synthetic refusal of Disc {disc}"]
        in_use = ["", ""]
        in_use[disc - 1] = new
        taken, after = play(f"use{disc}=new{disc}.cue", "page")
        check(taken["set"] == [[str(disc), new]] and taken["look"] == [in_use] and after["look"] == [],
              f"{name}: a disc that is taken is looked for once, when its path is in use", repr((taken, after)))
        check(taken["field"] == [[key, new]] and taken["text"] == [[key, f"Synthetic Disc {disc} saved"]],
              f"{name}: its row, listed alone by Search, says that the disc is saved", repr(taken))
        _, refused, after = play(f"path{disc}={old}", f"use{disc}=new{3 - disc}.cue", "page")
        check(refused["set"] == [[str(disc), wrong]] and refused["look"] == after["look"] == [],
              f"{name}: a refused disc is not looked for", repr((refused, after)))
        check([field[0] for field in refused["field"]] == [key] and refused["text"] == [refusal],
              f"{name}: its row, listed alone by Search, says why the disc is refused", repr(refused))
        check(refused["field"] == [[key, wrong]] and [key, wrong] in after["field"],
              f"{name}: a refused typed path stays in the field", repr((refused, after)))
        _, silent, after = play(f"use{disc}=new{3 - disc}.cue", f"use{disc}=C:new{disc}.cue", "page")
        check(silent["set"] == [[str(disc), f"C:new{disc}.cue"]] and silent["look"] == []
              and silent["text"] == after["text"] == [],
              f"{name}: a refusal that gives no reason draws none", repr((silent, after)))
        _, _, waiting, after = play(f"path{disc}={old}", f"open{disc}", f"use{disc}=new{disc}.cue", "page")
        check(waiting["field"] == [[key, new]] and [key, new] in after["field"],
              f"{name}: a path saved for the next launch stays in the field", repr((waiting, after)))
        check(len(waiting["look"]) == 1 and waiting["text"] == [[key, f"Synthetic restart for Disc {disc}"]],
              f"{name}: its row says that a saved path waits for the next launch", repr(waiting))
        # As long as the field holds: 4095 bytes.
        longest = f"/{'m' * (4095 - len('/1.cue'))}{disc}.cue"
        shown = play(f"path{disc}={old}", f"path{disc}=/found/other{disc}.cue", f"path{disc}={longest}", f"path{disc}=",
                     f"use{disc}=new{3 - disc}.cue", f"path{disc}={old}")
        got = [[value for row, value in step["field"] if row == key] for step in shown]
        check(got == [[old], [f"/found/other{disc}.cue"], [longest], [""], [wrong], [old]],
              f"{name}: another path in use is in the field at the next draw", repr(got)[:300])
        refused, after = play(f"use{disc}={longest[:-5]}x.cue", "page")
        kept = [key, f"{longest[:-5]}x.cue"]
        check(refused["field"] == [kept] and kept in after["field"] and refused["look"] == [],
              f"{name}: a refused path of 4095 bytes stays in the field whole", repr((refused, after))[:300])
    said = [[keys[0], "Synthetic refusal of Disc 1"], [keys[1], "Synthetic Disc 2 saved"]]
    *_, both, reopened, after = play("use1=new2.cue", "use2=new2.cue", "page", "opened", "page")
    check([field[0] for field in both["field"]] == list(keys) and both["text"] == said,
          "Japanese discs: with both rows drawn, each disc's answer is in its own row", repr(both))
    check([field[0] for field in reopened["field"]] == list(keys) and reopened["text"] == after["text"] == [],
          "Japanese discs: no answer is left when the menu opens again", repr((reopened, after)))


def search_recovery_checks(exe: Path, work: Path, check) -> None:
    ini = work / "search-recovery.ini"
    ini.write_text("menu_mode=advanced\n", encoding="utf-8")
    env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
    p = fx.run([exe, "--search-recovery"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"{exe.parent.name}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
    frames = [line.split("\t")[1:] for line in p.stdout.splitlines() if line.startswith("search_recovery\t")]
    check([frame[0] for frame in frames] == ["populated", "empty", "recovered"],
          "Search recovery: three frames in order", repr(frames))
    for phase, expected in (
        ("populated", ["1", "1", "1", "camera_invert_y", "1", "1"]),
        ("empty", ["0", "0", "0", "0", "0"]),
        ("recovered", ["1", "1", "1", "camera_invert_y", "1", "1"]),
    ):
        observed = [frame[1:] for frame in frames if frame[0] == phase]
        check(observed == [expected], f"Search recovery {phase}: matches, rows, Controls > Camera stick heading and Enter jump",
              repr(observed))


BATTLE_MULTIPLIER_ROWS = [
    ("Difficulty", "Enemy HP", "enemy_hp", "enemy_hp", 1),
    ("Difficulty", "Enemy attack", "enemy_attack", "enemy_attack", 1),
    ("Difficulty", "Enemy ether", "enemy_ether", "enemy_ether", 2),
    ("Difficulty", "Enemy defence", "enemy_defence", "enemy_defence", 1),
    ("Difficulty", "Enemy ether defence", "enemy_ether_defence", "enemy_ether_defence", 1),
    ("Difficulty", "Enemy agility", "enemy_agility", "enemy_agility", 1),
    ("Difficulty", "Reset difficulty", "", "reset difficulty", 1),
    ("Encounters and rewards", "EXP from random battles", "exp_multiplier", "random exp", 1),
    ("Encounters and rewards", "Gold from random battles", "gold_multiplier", "random gold", 1),
    ("Encounters and rewards", "EXP from story battles", "scripted_exp_multiplier", "scripted_exp_multiplier", 1),
    ("Encounters and rewards", "Gold from story battles", "scripted_gold_multiplier", "scripted_gold_multiplier", 1),
    ("Encounters and rewards", "Reset rewards", "", "reset rewards", 1),
]
# The rows that share the two categories with them, and never were in the submenu.
BATTLE_NEIGHBOURS = {"Difficulty", "Retry lost battles", "Random encounters"}


def battle_rewards_checks(fixtures: fx.Fixtures, exe: Path, rec: Records, work: Path, check) -> None:
    queries = [query for _, _, _, query, _ in BATTLE_MULTIPLIER_ROWS]
    labels = {label for _, label, _, _, _ in BATTLE_MULTIPLIER_ROWS}
    keys = {key for _, _, key, _, _ in BATTLE_MULTIPLIER_ROWS if key}

    def probe(exe, simple):
        ini = work / "battle-rewards.ini"
        profile = {"menu_mode": "simple" if simple else "advanced", "difficulty": "hard",
                   **{key: "125" for key in sorted(keys)}}
        ini.write_text("".join(f"{key}={value}\n" for key, value in profile.items()), encoding="utf-8")
        env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
        with folder_lock(work.parent, "options table battle rewards probe"):
            p = fx.run([exe, "--battle-rewards", *queries], 120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"{exe.parent.name}: battle rewards probe exit {p.returncode}\n"
                            f"{p.stdout[-1600:]}{p.stderr[-800:]}")
        check(fx.keys(ini) == profile,
              f"Gameplay {'Simple' if simple else 'Advanced'} ({exe.parent.name}): browsing preserves saved settings")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        return ([line[1:] for line in lines if line[0] == "battle-index"],
                [line[1:] for line in lines if line[0] == "battle-search"],
                [line[1:] for line in lines if line[0] == "row_focus"])

    def moved(row):
        submenu, group, label, key = row
        return (submenu == "multipliers" or label in labels or key in keys
                or group in ("Difficulty", "Encounters and rewards") and label not in BATTLE_NEIGHBOURS)

    def index_rows(submenu):
        return [[submenu, group, label, key] for group, label, key, _, _ in BATTLE_MULTIPLIER_ROWS]

    def search_rows(submenu):
        return [[query, str(count), "1", "1", "1", submenu, group, label]  # (in its category or submenu)
                for group, label, _, query, count in BATTLE_MULTIPLIER_ROWS]

    expected_focus = [["0", key] if key else ["0"] for _, _, key, _, _ in BATTLE_MULTIPLIER_ROWS]

    def route_checks(result, check):
        rows, jumps, focus = result
        check([row for row in rows if moved(row)] == index_rows(""),
              "Gameplay index: both groups' rows and their resets appear once in order on the root page", repr(rows))
        check(jumps == search_rows("") and focus == expected_focus,
              "Gameplay Search: every moved row receives focus on the root page", repr((jumps, focus)))

    advanced = probe(exe, False)
    route_checks(advanced, check)
    simple = probe(exe, True)
    shown = {"EXP from random battles", "Gold from random battles"}  # Simple rows; the story ones, enemy stats and resets: fine-tuning
    check([row for row in simple[0] if moved(row)] == [row for row in index_rows("") if row[2] in shown]
          and [jump[:4] for jump in simple[1]] == [[query, *(["1", "1", "1"] if label in shown else ["0", "0", "0"])]
                                                   for _, label, _, query, _ in BATTLE_MULTIPLIER_ROWS]
          and simple[2] == [focus for focus, row in zip(expected_focus, BATTLE_MULTIPLIER_ROWS) if row[1] in shown],
          "Gameplay Simple: only EXP and gold from random battles show, and Search jumps only to them", repr(simple))
    specs = [(rec.specs[key]["label"], key, rec.specs[key]["default"])
             for key in sorted(keys) if key in rec.specs and rec.specs[key]["tracked"]]
    check(specs == sorted(((label, key, "100") for _, label, key, _, _ in BATTLE_MULTIPLIER_ROWS if key),
                          key=lambda spec: spec[1]),
          "Gameplay settings: same tracked keys, labels and defaults", repr(specs))

    # Restore the old wrapper around the two groups' rows in a compiled copy.
    source = SECTIONS.read_text(encoding="utf-8")
    wrapper = ('    if (opt::beginSubmenu("multipliers", N_("Enemy stats & rewards"), nullptr,\n'
               '                          N_("Per-stat enemy multipliers (HP, attack, ether, defence, agility) '
               'and EXP/gold multipliers."))) {\n')
    for first, following in (  # a group's rows from the first multiplier to its reset, up to the next group
            ('    for (int stat = 0; stat < GAMEPLAY_ENEMY_STAT_COUNT; stat++) {\n',
             '\n    opt::group(N_("Encounters and rewards"), opt::NO_MAIN);'),
            ('    for (int reward = 0; reward < GAMEPLAY_REWARD_COUNT; reward++) {\n',
             '\n    opt::group(N_("In battle"), opt::NO_MAIN);')):
        if source.count(first) != 1 or source.count(following) != 1:
            check(False, "control old-battle-rewards: the multipliers' loops and the groups after them occur once")
            return
        before, after = source.split(first)
        rows, rest = after.split(following, 1)
        indented = "".join("    " + line if line.strip() else line
                           for line in (first + rows).splitlines(keepends=True))
        source = (before + wrapper + indented.rstrip("\n") + "\n        opt::endSubmenu();\n    }\n"
                  + following + rest)
    copy = work / "old-battle-rewards-sections.cpp"
    copy.write_text(source, encoding="utf-8")
    old_exe, _ = fixtures.build("mode", "old-battle-rewards", {SECTIONS: copy})
    old = probe(old_exe, False)
    missed = []
    route_checks(old, lambda ok, what, detail: None if ok else missed.append(what.split(":")[0]))
    check([row for row in old[0] if moved(row)] == index_rows("multipliers")
          and missed == ["Gameplay index", "Gameplay Search"],
          "control old-battle-rewards: prior submenu builds, runs and fails both new route checks", repr(missed))
    neighbors = [row for row in old[0] if not moved(row)]
    check(bool(neighbors) and advanced[0] == [["" if moved(row) else row[0], *row[1:]] for row in old[0]],
          "Gameplay index: neighboring rows retain their position, membership and paths", repr(neighbors))


def pause_mode_readback_checks(exe: Path, work: Path, check) -> None:
    ini = work / "pause-mode-readback.ini"
    seed = {"menu_mode": "advanced", "pause_minimized": "1"}
    ini.write_text("".join(f"{key}={value}\n" for key, value in seed.items()), encoding="utf-8")
    env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
    with folder_lock(work.parent, "options table pause mode readback"):
        p = fx.run([exe, "--pause-mode-readback"], 120, env=env)
    if p.returncode != 0:
        raise fx.Broken(f"pause mode readback: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")

    lines = [line.split("\t", 2) for line in p.stdout.splitlines()]
    for phase in ("initial Advanced", "Simple", "restored Advanced"):
        simple = phase == "Simple"
        observed = [line for line in lines
                    if line[0] in ("pause_preview", "pause_selected") and line[1] == phase]
        expected = [] if simple else [["pause_preview", phase, "On"], ["pause_selected", phase, "On"]]
        search = [line[2] for line in lines if line[0] == "pause_search" and line[1] == phase]
        check(search == (["0\t0\t1"] if simple else ["1\t1\t1"]) and observed == expected,
              f"Pause when minimised {phase}: Search and Display > Picture dropdown readback", repr((search, observed)))

    for phase, mode in (("Simple", "simple"), ("restored Advanced", "advanced")):
        stored = {}
        for tag, snapshot, line in (row for row in lines if row[0] == "pause_ini"):
            if snapshot == phase and "=" in line and not line.lstrip().startswith(("#", ";")):
                key, value = line.split("=", 1)
                stored[key.strip()] = value.strip()
        check(stored == (seed | {"menu_mode": mode}),
              f"Pause when minimised {phase}: immediate INI save changes only menu_mode", repr(stored))


def display_fullscreen_checks(exe: Path, work: Path, check) -> None:
    for before, after, arg in (("Off", "On", 1), ("On", "Off", 0)):
        ini = work / f"display-fullscreen-{before.lower()}.ini"
        ini.write_text("menu_mode=simple\n", encoding="utf-8")
        env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
        with folder_lock(work.parent, "options table Display fullscreen probe"):
            p = fx.run([exe, "--display-fullscreen", before], 120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"Display fullscreen probe: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")

        lines = p.stdout.splitlines()
        check(lines == [
            f"preview\t{before}", f"selected\t{before}", "calls", "saved\t-1",
            f"preview\t{before}", f"selected\t{before}", f"calls\t{arg}", f"saved\t{arg}",
            f"preview\t{after}", f"selected\t{after}", f"calls\t{arg}", f"saved\t{arg}",
        ] and fx.keys(ini) == {"menu_mode": "simple", "fullscreen": str(arg)},
              f"Display fullscreen {before} to {after}: live preview and sole selection, "
              f"one dispatch ({arg}), idle readback before the SDL event, saved fullscreen={arg}",
              repr((lines, fx.keys(ini))))


# Simple rows the user asked for by name (camera sensitivity, fast-forward, cheats), and the
# ones Simple has always had; and rows that are fine-tuning, which Simple leaves out.
SIMPLE_REQUIRED = {
    ("", "Fullscreen", "fullscreen"), ("", "Resolution", "upscale"), ("", "Interface language", "ui_language"),
    ("", "Game text language", "text_dialogue text_battle text_menus text_names"),
    ("", "Second language", "text_second text_second_key text_second_button text_swap_key text_swap_button"),
    ("", "Settings mode", ""), ("", "Current disc", ""), ("", "Other disc", "disc2 disc_swap"), ("", "Setup", ""),
    ("", "Horizontal speed", "camera_turn_speed"), ("", "Vertical speed", "camera_tilt_speed"),
    ("", "Battle camera", "battle_camera"),
    ("", "Battle speed", "battle_speed battle_speed_key speed_key"),
    ("", "Field speed", "field_speed field_speed_key speed_key"),
    ("", "Invincible party", "cheat_invincible"), ("", "Infinite EP", "cheat_infinite_ep"),
    ("", "Infinite Gear fuel", "cheat_infinite_fuel"), ("", "Items not used up", "cheat_keep_items"),
    ("", "One-hit kills", "cheat_one_hit_kills"), ("", "Turn cheats off", ""), ("", "Save folder", ""),
    ("", "Image", "card1"),  # Memory cards stays whole in Simple, so Simple Search indexes its Image row too
    ("", "Mouse in F1 menu", "menu_mouse"),
}
# Presets is the same page in both (the drop-down is the setup's alone): its rows, all of them.
PRESETS_ROUTES = {("", name, "") for name in (*PRESET_TEXTS, "Save my current setup", "Reset all to defaults")}
SIMPLE_LEFT_OUT = {
    ("", "Pause when minimised", "pause_minimized"), ("frame-timing", "CPU wait", "vsync_wait"),
    ("geometry", "Straight textures (perspective)", "perspective_textures"),
    ("", "Latency", "audio_latency"), ("", "Enemy HP", "enemy_hp"), ("", "EXP from story battles", "scripted_exp_multiplier"),
    ("", "Right stick dead zone", "camera_stick_deadzone"), ("", "Dark mode", "menu_dark"),
    ("", "Menu translation files", ""), ("", "Settings file", ""),
}
SETTINGS_SECTIONS = {"Display", "Audio", "Controls", "Gameplay", "Language & text", "Packs", "System", "Presets"}
BINDINGS_CHECK = "Controls > Button bindings once, both keys, the gamepad's box and one Default keys, no capture, reset, bind or INI change"


def mode_checks(exe: Path, work: Path, check, simple_keys: set[str]) -> None:
    ini = work / "mode.ini"
    advanced_setting = {"text_hold_fast": "4", "pause_minimized": "1"}
    ini.write_text("text_hold_fast=4\npause_minimized=1\n", encoding="utf-8")
    full_routes = None
    full_sections = None
    advanced_panes = None

    def probe(case, click, before, after, stored):
        nonlocal full_routes, full_sections, advanced_panes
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
        presets = [tuple(line[2:]) for line in lines if line[0] == "route" and line[1] == "Presets"]
        check(sorted(presets) == sorted(PRESETS_ROUTES),
              f"mode {case}: Presets lists every preset, the save button and Reset all", repr(presets))
        sections = {line[1]: int(line[2]) for line in lines if line[0] == "section"}
        controls = {line[1] for line in lines if line[0] == "control"}
        old, new = str(int(before)), str(int(after))
        check(rows.get("before") == [old, str(int(not before))] and
              rows.get("switch") == ["Simple" if before else "Advanced", new, str(int(click == -1 and not before))]
              and fx.keys(ini) == (advanced_setting | ({} if stored is None else {"menu_mode": stored})),
              f"mode {case}: dropdown, saved preference, pending jump and preserved settings",
              str((rows.get("before"), rows.get("switch"), fx.keys(ini))))
        help_text = [line[1:] for line in lines if line[0] == "mode_help"]
        check(help_text == [["Simple shows the settings most players change, Advanced shows every one. What you have "
                             "set stays either way."]],
              f"mode {case}: the row says what the two modes are", repr(help_text))
        categories = [line[1] for line in lines if line[0] == "controls_category"]
        cells = [line[1] for line in lines if line[0] == "binding_box"]
        draws = [line[1:] for line in lines if line[0] == "binding_draw"]
        # The two synthetic padKey slots and the gamepad input, as drawn inside each of the 16 rows.
        check(categories.count("Button bindings") == 1 and cells == ["A", "B", "Cross"] * 16
              and draws == [["1", "0", "0", "1"]], f"mode {case}: {BINDINGS_CHECK}",
              repr({"categories": categories, "boxes": cells, "defaults/changes/capture/unchanged INI": draws}))
        if after:
            # A keyed row shows when its first key is a Simple setting; one of those that an Advanced
            # route has and Simple's lacks sits in a submenu that does not say SIMPLE.
            full = set(full_routes or [])
            # (Game text language says SIMPLE over its four text sources' keys, fine-tuning on their own rows.)
            wrong = sorted(r for r in routes if r[2] and r[2].split()[0] not in simple_keys and r not in SIMPLE_REQUIRED)
            stranded = sorted(r for r in full - set(routes) if r[2] and r[2].split()[0] in simple_keys)
            # The disc's category (Search opened it): its index rows, every one.
            disc_pane = rows.get("disc_pane") or ["", "", ""]
            check(set(routes) <= full and not wrong and not stranded
                  and SIMPLE_REQUIRED <= set(routes) and not SIMPLE_LEFT_OUT & set(routes)
                  and set(sections) == SETTINGS_SECTIONS and all(sections.values())
                  and all(n <= full_sections[name] for name, n in sections.items())
                  and sum(sections.values()) < sum(full_sections.values())
                  and disc_pane[0] == disc_pane[1] != "0" and disc_pane[2] == "Discs and BIOS"
                  and {"##fullscreen", "##upscale", "##ui_language", "##game-language", "##text_second"} <= controls
                  and not {"##field_compass", "##upscale_color", "##scene_render_scale", "##preset"} & controls,
                  f"mode {case}: Simple index, pane controls and section navigation",
                  str({"not in Advanced": sorted(set(routes) - full), "not Simple settings": wrong,
                       "stranded": stranded, "missing": sorted(SIMPLE_REQUIRED - set(routes)),
                       "fine-tuning shown": sorted(SIMPLE_LEFT_OUT & set(routes)), "sections": sections,
                       "disc category": disc_pane, "controls": sorted(controls)}))
        else:
            if full_routes is None:
                full_routes = routes
                full_sections = sections
            check(routes == full_routes and len(routes) > 190
                  and set(sections) == SETTINGS_SECTIONS and all(sections.values())
                  and ("", "Pause when minimised", "pause_minimized") in routes
                  and ("frame-timing", "CPU wait", "vsync_wait") in routes
                  and ("geometry", "Straight textures (perspective)", "perspective_textures") in routes
                  and ("", "Interface language", "ui_language") in routes
                  and ("", "Settings mode", "") in routes,
                  f"mode {case}: Advanced registration and section navigation", str((len(routes), sections)))
        panes = {}
        for line in lines:
            if line[0] == "pane":
                context, name = line[1:]
                pane = panes[context, name] = []
            elif line[0] in ("pane_text", "pane_end"):
                pane.append(line[1])
        if advanced_panes is None:
            advanced_panes = panes
        running = panes.get(("running", "Saves"), [])
        restricted = panes.get(("restricted", "Saves"), [])
        check(panes == advanced_panes
              and [row for row in running if row in ("New save", "Card in", "Save folder")]
                  == ["New save", "Card in", "Save folder"]
              and panes.get(("running", "Extras")) == ["1"],
              f"mode {case}: Saves shows states, cards and folder in order, Extras opens", repr(panes))
        check("Save states" in restricted and "New save" not in restricted
              and "Default image disabled=0" in running and "Default image disabled=1" in restricted
              and panes.get(("no disc", "Saves")) == [
                  "Memory cards become available once a disc image is selected.", "Save folder", "0"]
              and panes.get(("no disc", "Extras")) == ["Extras become available once a disc image is selected.", "0"],
              f"mode {case}: retained pane availability guards", repr(panes))
        visible = "0" if after else "1"  # Pause when minimised: fine-tuning (Text speed shows in both)
        check(rows.get("text_search") == ["1", "1"] and rows.get("picture_search") == [visible, visible]
              and rows.get("disc_search") == ["1", "1"]
              and rows.get("stale_submenu") == ["0", ""],  # (a category no page has: the list again)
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

        rumble = ROOT / "port/src/system/rumble.c"
        cmd, line = fx.statement(build_dir, "platform", rumble)
        print(f"      flags  {line}")
        rumble_obj = work / "rumble.c.o"
        fixtures.compile(cmd, rumble, rumble_obj)
        exe, n = fixtures.build("table", "table", extra_objects=(rumble_obj,))
        print(f"      table fixture: production options.cpp, sections.cpp and rumble.c, {n} generated stubs")
        rec = records(exe)
        checks(rec, others, calls, check)
        audio_checks(rec, args.ver, check)
        controls_checks(rec, args.ver, check)
        ini = "vibration.ini"
        (work / ini).write_text("vibration=game\n", encoding="utf-8")
        written = records(exe, ini, "--vibration", "2").vibration
        check(written == ["The game's", "2", "enhanced", "enhanced", "The game's"],
              "Vibration: previews The game's as the sole selection and saves Enhanced during the draw",
              repr(written))
        reloaded = records(exe, ini, "--vibration").vibration
        check(reloaded == ["Enhanced", "2", "enhanced", "enhanced", "Enhanced"],
              "Vibration: fresh process previews Enhanced as the sole selection without a click",
              repr(reloaded))
        controller = ("Controls", "Controller", ("Off", "On"))
        for key, label, probe, (section, group, names) in (
                ("auto_run", "Auto-run", "--auto-run", controller),
                ("treasure_shortcut", "Treasure shortcut", "--treasure-shortcut", controller),
                ("equip_pages", "Page through equipment", "--equip-pages", controller),
                ("menu_comfort", "Comfort buttons", "--menu-comfort", controller),
                ("party_change_anywhere", "Party change (experimental)", "--party-change", controller),
                ("deathblow_hints", "Deathblow hints", "--deathblow-hints", ("Gameplay", "In battle", ("Off", "On"))),
                ("battle_music", "Random battle music", "--battle-music",
                 ("Audio", "Sound", ("The game's", "Keep the area's song")))):
            off, on = names
            spec = rec.specs.get(key, {})
            rows = [row for row in rec.rows if row["keys"] == [key]]
            check(len(rows) == 1 and rows[0]["section"] == section and rows[0]["group"] == group
                  and rows[0]["label"] == label
                  and [item.partition("\x04")[2] or item for item in rows[0]["items"]] == [off, on],
                  f"{label}: one {section} > {group} row offers {off}|{on}", repr(rows))
            check(spec.get("simple") and spec.get("default") == "0" and spec.get("values") == ["0", "1"],
                  f"{label}: Simple dropdown defaults to {off}", repr(spec))
            ini = f"{key}.ini"
            (work / ini).write_bytes(b"")
            actual = (records(exe, ini, probe).toggle, fx.keys(work / ini), (work / ini).read_bytes())
            check(actual == ([off, "0", "", "", off], {}, b""),
                  f"{label}: an empty INI previews and selects {off} with getter 0 and stays empty", repr(actual))
            others_saved = {"field_compass": "2", "vsync_wait": "spin"}
            if key != "auto_run":
                others_saved["auto_run"] = "1"
            (work / ini).write_text("".join(f"{k}={v}\n" for k, v in others_saved.items()), encoding="utf-8")
            for value, before, after in (("1", off, on), ("0", on, off)):
                written = records(exe, ini, probe, value).toggle
                lines = [line for line in (work / ini).read_text(encoding="utf-8").splitlines()
                         if line.split("=", 1)[0].strip() == key]
                saved = fx.keys(work / ini)
                reloaded = records(exe, ini, probe).toggle
                check(written == [before, value, value, f"{key}={value}", before]
                      and lines == [f"{key}={value}"] and saved == {**others_saved, key: value}
                      and reloaded == [after, value, value, f"{key}={value}", after],
                      f"{label}: select {after} through the combo, save exactly {key}={value} with other keys "
                      f"unchanged, and a fresh process previews and selects {after}",
                      f"write: {written}; lines: {lines}; saved: {saved}; reload: {reloaded}")
            presets = [(p["preset"], p["value"]) for p in rec.presets if p["key"] == key]
            enhanced = {"menu_comfort": "1", "treasure_shortcut": "1",
                        "battle_music": None, "deathblow_hints": None}.get(key, "0") # (None: the choice stays)
            enhanced_names = ("Enhanced (Normal Mode)", "Enhanced (Hard Mode)",
                              "Enhanced (Normal Mode, Undub)", "Enhanced (Hard Mode, Undub)")
            check(presets == [("Faithful", "0"), *((name, enhanced) for name in enhanced_names if enhanced)],
                  f"{label}: Faithful sets {off}, the four Enhanced presets "
                  f"{names[int(enhanced)] if enhanced else 'leave it alone'}, no other preset sets it", repr(presets))
            # (the Undub presets apply only with the Japanese discs, which this fixture has not)
            for name, want in (("Faithful", "0"), ("Reset all", "0"),
                               *((name, enhanced) for name in enhanced_names[:2] if enhanced)):
                before, shown = "10"[int(want)], names[int(want)]
                (work / ini).write_text(f"{key}={before}\n", encoding="utf-8")
                action = ("--reset-all",) if name == "Reset all" else ("--apply-preset", name)
                records(exe, ini, *action)
                saved = fx.keys(work / ini).get(key)
                reloaded = records(exe, ini, probe).toggle
                check(saved == want and reloaded == [shown, want, want, f"{key}={want}", shown],
                      f"{label}: {name} saves {want} starting from {before} and a fresh process shows {shown}",
                      f"saved: {saved}; reload: {reloaded}")
        battle_rows = [r["keys"] for r in rec.rows if r["section"] == "Gameplay" and r["group"] == "In battle"]
        check(any(a == ["deathblow_learning"] and b == ["deathblow_hints"]
                  for a, b in zip(battle_rows, battle_rows[1:])),
              "Deathblow hints sits directly below Deathblow learning", repr(battle_rows))
        ini = "hints-paused.ini"
        (work / ini).write_text("deathblow_learning=0\ndeathblow_hints=1\n", encoding="utf-8")
        paused = records(exe, ini, "--deathblow-hints", "0").toggle
        check(paused == ["On", "1", "1", "deathblow_hints=1", "On"],
              "At 0% learning Deathblow hints stays On and the disabled combo ignores a click", repr(paused))
        ini = "audio-ceiling.ini"
        (work / ini).write_text("audio_latency=63\naudio_latency_max=187\n", encoding="utf-8")
        audio_draw = records(exe, ini, "--audio-ceiling").audio_draw
        slider = ["audio-slider", "Latency ceiling", "##latency_max", "187", "40", "500", "%d ms"]
        check(audio_draw[:3] == [slider, ["audio-after", "187", "63"], ["audio-ini", "187", "63"]],
              "Audio ceiling idle: slider value, bounds and format, unchanged memory and INI, no apply",
              repr(audio_draw))
        check(audio_draw[3:7] == [slider, ["audio-apply", "233", "63"], ["audio-after", "233", "63"],
                                 ["audio-ini", "187", "63"]],
              "Audio ceiling edit: apply once with ceiling 233 and base 63, unchanged INI",
              repr(audio_draw))
        released_slider = ["audio-slider", "Latency ceiling", "##latency_max", "233", "40", "500", "%d ms"]
        check(audio_draw[7:] == [released_slider, ["audio-after", "233", "63"], ["audio-ini", "233", "63"]],
              "Audio ceiling deactivation: saved ceiling 233 and base 63, unchanged memory, no further apply",
              repr(audio_draw))
        base_slider = ["audio-slider", "Latency", "##latency", "63", "10", "250", "%d ms"]
        ini = "audio-base-idle.ini"
        (work / ini).write_text("audio_latency=63\naudio_latency_max=187\n", encoding="utf-8")
        audio_draw = records(exe, ini, "--audio-base", "idle").audio_draw
        check(audio_draw == [base_slider, ["audio-after", "187", "63"]],
              "Audio base idle: slider value, bounds and format, unchanged memory, no apply",
              repr(audio_draw))
        ini = "audio-base-edit.ini"
        (work / ini).write_text("audio_latency=63\naudio_latency_max=187\n", encoding="utf-8")
        audio_draw = records(exe, ini, "--audio-base", "edit").audio_draw
        check(audio_draw == [base_slider, ["audio-apply", "187", "91"], ["audio-after", "187", "91"]],
              "Audio base edit: slider starts at 63 with expected bounds and format, apply once with base 91 and ceiling 187, unchanged after apply",
              repr(audio_draw))
        ini = "audio-volume.ini"
        (work / ini).write_bytes(VOLUME_INI)
        audio_volume_checks(records(exe, ini, "--audio-volume").audio_draw, VOLUME_INI, check)
        ini = "audio-volume-default.ini"
        (work / ini).write_text("audio_latency=63\naudio_latency_max=187\n", encoding="utf-8")
        audio_draw = records(exe, ini, "--audio-volume").audio_draw
        check(audio_draw[:1] == [["audio-slider", "Volume", "##volume", "100", "0", "100", "%d%%"]],
              "Audio volume default: with no volume key the slider reads 100", repr(audio_draw))
        source = SECTIONS.read_text(encoding="utf-8")
        for name, old, new, must in VOLUME_MUTANTS:
            if source.count(old) != 1:
                check(False, f"control {name}: its line is in sections.cpp once")
                continue
            try:
                copy = work / f"{name}-sections.cpp"
                copy.write_text(source.replace(old, new), encoding="utf-8")
                old_exe, _ = fixtures.build("table", name, {SECTIONS: copy}, extra_objects=(rumble_obj,))
                ini = f"{name}.ini"
                (work / ini).write_bytes(VOLUME_INI)
                missed: list[str] = []
                audio_volume_checks(records(old_exe, ini, "--audio-volume").audio_draw, VOLUME_INI,
                                    lambda ok, what, detail="": None if ok else missed.append(what))
                check(must in missed, f"control {name}: fails '{must}' ({len(missed)} check(s) failed)",
                      "; ".join(missed))
            except fx.Broken as e:
                check(False, f"control {name}: the changed copy builds and runs to the end (a break is not a catch)",
                      str(e))
        mode_exe, _ = fixtures.build("mode", "mode")
        tv_colour_checks(fixtures, mode_exe, rec, work, check)
        battle_rewards_checks(fixtures, mode_exe, rec, work, check)
        no_disc_hotkeys_checks(mode_exe, work, check)
        simple_keys = {key for key, spec in rec.specs.items() if spec["simple"]}
        mode_checks(mode_exe, work, check, simple_keys)
        pause_mode_readback_checks(mode_exe, work, check)
        display_fullscreen_checks(mode_exe, work, check)
        search_reset_checks(mode_exe, work, check)
        disc_search_checks(mode_exe, work, check)
        setup_again_checks(mode_exe, work, check)
        picker_checks(mode_exe, work, check)
        picker_length_checks(mode_exe, work, check)
        typed_path_checks(mode_exe, work, check)
        text_image_checks(mode_exe, work, check)
        text_source_checks(mode_exe, work, check)
        second_language_checks(mode_exe, work, check, args.ver)
        if args.ver == "us":
            japanese_disc_checks(mode_exe, work, check)
        search_recovery_checks(mode_exe, work, check)
        card_image_path_checks(mode_exe, work, check)
        card_image_search_checks(mode_exe, work, check)
        card_restore_checks(mode_exe, work, check)
        card_import_checks(mode_exe, work, check)
        card_default_pick_checks(mode_exe, work, check)
        card_slot_export_checks(mode_exe, work, check)
        subtitle_checks(mode_exe, work, check)
        movies_exe, n = fixtures.build("movies", "movies")
        print(f"      movies fixture: production movies.cpp, {n} generated stubs")
        movie_row_checks(fixtures, movies_exe, work, check)
        keys_exe, n = fixtures.build("keys", "keys")
        print(f"      keys fixture: production sections.cpp, {n} generated stubs")
        key_name_checks(fixtures, keys_exe, work, check)
        wizard_render_scale_checks(fixtures, work, args.ver, check)
        source = SECTIONS.read_text(encoding="utf-8")
        stick = '    opt::group(N_("Camera stick"));\n'
        if source.count(stick) != 1:
            check(False, "control stranded-simple: Camera stick's group is present once")
        else:
            # Camera stick's rows (Simple ones among them) in a submenu that does not say SIMPLE.
            i = source.index(stick)
            j = source.index("\n}", i) + 1  # end of cameraRows()
            copy = work / "stranded-simple-sections.cpp"
            copy.write_text(source[:i] + '    if (opt::beginSubmenu("stick", N_("Camera stick"))) {\n' + source[i:j]
                            + "        opt::endSubmenu();\n    }\n" + source[j:], encoding="utf-8")
            old_exe, _ = fixtures.build("mode", "stranded-simple", {SECTIONS: copy})
            missed = []
            mode_checks(old_exe, work, lambda ok, what, detail="": None if ok else missed.append(what), simple_keys)
            # (A submenu inside a category page is reached neither by Simple nor by a Search jump: the
            # camera heading's focus fails with it.)
            check(set(missed) == {f"mode {case}: Simple index, pane controls and section navigation"
                                  for case in ("select Simple", "reload Simple")}
                  | {"Search heading activation requests focus once for camera_invert_y only"},
                  "control stranded-simple: only the Simple index and Camera stick's Search focus fail",
                  "; ".join(missed))
        bindings = '    opt::group(N_("Button bindings"), opt::STACKED | opt::SIMPLE_GROUP); // the editor: Simple too\n'
        if source.count(bindings) != 1:
            check(False, "control hidden-bindings: Button bindings' group is present once")
        else:
            copy = work / "hidden-bindings-sections.cpp"
            copy.write_text(source.replace(bindings, bindings.replace(" | opt::SIMPLE_GROUP", "")), encoding="utf-8")
            old_exe, _ = fixtures.build("mode", "hidden-bindings", {SECTIONS: copy})
            passed, missed = [], []
            mode_checks(old_exe, work, lambda ok, what, detail="": (passed if ok else missed).append(what), simple_keys)
            check(f"mode default: {BINDINGS_CHECK}" in passed
                  and set(missed) == {f"mode {case}: {BINDINGS_CHECK}" for case in ("select Simple", "reload Simple")},
                  "control hidden-bindings: without SIMPLE_GROUP only select Simple and reload Simple fail Button bindings",
                  "; ".join(missed))
        old = '    return mode && !strcmp(mode, "simple");'
        if source.count(old) != 1:
            check(False, "control always-advanced: its line is present once")
        else:
            copy = work / "always-advanced-sections.cpp"
            copy.write_text(source.replace(old, "    return false;"), encoding="utf-8")
            old_exe, _ = fixtures.build("mode", "always-advanced", {SECTIONS: copy})
            missed = []
            mode_checks(old_exe, work, lambda ok, what, detail="": None if ok else missed.append(what), simple_keys)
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
                      f"CPU wait {value} {case}: preview, selected item, setter requests and saved value",
                      repr(actual))
            reloaded = records(exe, ini, "--vsync-wait", "-1")
            actual = (reloaded.wait_preview, reloaded.wait_selected, reloaded.wait_requests, fx.keys(work / ini))
            check(actual == ([new_label], [new_label], [], {"vsync_wait": new_value}),
                  f"CPU wait {value} to {new_value}: fresh process reloads the saved choice", repr(actual))
        ini = "lock-tolerance.ini"
        saved = {
            "display_lock_tolerance": "0.15",
            "display_lock": "1",
            "vsync_wait": "spin",
            "upscale_cpu_effects": "1",
        }
        (work / ini).write_text("".join(f"{key}={value}\n" for key, value in saved.items()), encoding="utf-8")
        selection = [["preview", "##display_lock_tolerance", "0.15 Hz"], ["selected", "0.15 Hz"]]
        for click, value in (((), "0.15"), (("0.20 Hz",), "0.20")):
            observed = records(exe, ini, "--lock-tolerance", *click).lock_tolerance
            expected = selection + ([["click", *click]] if click else []) + [
                ["stored", value], ["ini", f"display_lock_tolerance={value}"],
            ]
            saved["display_lock_tolerance"] = value
            actual = (observed, fx.keys(work / ini))
            check(actual == (expected, saved),
                  f"Lock tolerance {'edit' if click else 'idle'}: Frame timing selection and exact saved settings",
                  repr(actual))
        text = OPTIONS.read_text(encoding="utf-8")
        labels = ["Screen edge", "4:3 frame", "16:9 frame", "21:9 frame", "Off"]
        compass_rows = [row for row in rec.rows if row["keys"] == ["field_compass"]]
        check(len(compass_rows) == 1 and compass_rows[0]["label"] == "Field compass"
              and compass_rows[0]["items"] == labels
              and rec.specs.get("field_compass", {}).get("values") == ["0", "1", "2", "3", "4"],
              "Field compass: the dropdown exposes the four visible placements and Off", repr(compass_rows))
        ini = "field-compass.ini"
        for value in (None, "5", "-1", "2junk", "4294967297", "off"):
            saved = {} if value is None else {"field_compass": value}
            (work / ini).write_text("" if value is None else f"field_compass={value}\n", encoding="utf-8")
            actual = (records(exe, ini).compass, fx.keys(work / ini))
            check(actual == ([labels[0], "0", labels[0]], saved),
                  f"Field compass {value!r}: screen-edge preview and anchor with profile preserved", repr(actual))
        previous = 0
        for index in (1, 2, 3, 4, 2, 0):
            written = records(exe, ini, "--field-compass", str(index)).compass
            saved = fx.keys(work / ini)
            reloaded = records(exe, ini).compass
            check(written == [labels[previous], str(index), labels[previous]]
                  and saved == {"field_compass": str(index)}
                  and reloaded == [labels[index], str(index), labels[index]],
                  f"Field compass: select, save and reload {labels[index]} with its production anchor",
                  f"write: {written}; saved: {saved}; reload: {reloaded}")
            previous = index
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
                exe, _ = fixtures.build("table", name, {path: copy}, extra_objects=(rumble_obj,))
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
