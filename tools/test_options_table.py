#!/usr/bin/env python3
"""The F1 menu's options table (port/src/ui/options.cpp) as an option's one definition (xg-89ft.46):
every key a row names and every key a preset sets is the table's, and a setting's row takes its
label and its value names from it. CPU only, no window.

    python tools/test_options_table.py --ver us|jp [--build DIR]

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

Negative controls: the fixture over a copy of a production file with one change must build, run to
the end, and fail the named check (a control that does not build or run is a failure):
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
static int modeClick = -1, modeItem;
static std::string modePreview;
static bool reportControls;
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
    modeCombo = menu::opt::mode == menu::opt::MODE_NORMAL && !strcmp(id, "##settings_mode");
    if (modeCombo) modePreview = preview;
    return modeCombo;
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
void endCombo() { holdCombo = waitCombo = false; }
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
bool BeginTable(const char*, int, ImGuiTableFlags, const ImVec2&, float) {
#ifdef MODE_PROBE
    return true;
#else
    return audioProbe || drawn();
#endif
}
bool IsItemDeactivatedAfterEdit() { return false; }
#ifdef MODE_PROBE
bool InputTextWithHint(const char* id, const char*, char*, size_t, ImGuiInputTextFlags,
                       ImGuiInputTextCallback, void*) { return pressEnter && !strcmp(id, "##query"); }
#endif
ImGuiStyle& GetStyle() { static ImGuiStyle* s = (ImGuiStyle*)calloc(1, sizeof(ImGuiStyle)); return *s; }
ImGuiIO& GetIO() { static ImGuiIO* io = (ImGuiIO*)calloc(1, sizeof(ImGuiIO)); return *io; }
}
namespace menu {
void hint(const char*, ...) {}
void overrideNote(const char*) {}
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
static void search(const char* words) {
    using namespace menu::opt;
    snprintf(query, sizeof query, "%s", words);
    pressEnter = true;
    menu::drawSection(menu::SEARCH);
    pressEnter = false;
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
    return 0;
}
#endif

int main(int argc, char** argv) {
    using namespace menu::opt;
#ifdef MODE_PROBE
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
        std::string section = e.section == menu::AUDIO ? "Audio" : std::to_string(e.section);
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
fx.TEMPLATES["mode"] = "#define MODE_PROBE\n" + fx.TEMPLATES["table"].replace(
    "@SECTION_DATA@", SECTION_DATA.group(0) if SECTION_DATA else "#error no sectionNames")
fx.SOURCES["mode"] = [OPTIONS, SECTIONS, UI / "gametext.cpp"]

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
    full_routes = None

    def probe(case, click, before, after, stored):
        nonlocal full_routes
        env = {"XG_SETTINGS": str(ini), "PATH": "/usr/bin:/bin"}
        with folder_lock(work.parent, "options table mode probe"):
            p = fx.run([exe, str(click)], 120, env=env)
        if p.returncode != 0:
            raise fx.Broken(f"{exe.parent.name}: exit {p.returncode}\n{p.stdout[-1600:]}{p.stderr[-800:]}")
        lines = [line.split("\t") for line in p.stdout.splitlines()]
        rows = {line[0]: line[1:] for line in lines}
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
                  and sections == {"Display", "Language & text", "System", "Search", "Presets"}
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
    ap.add_argument("--keep", action="store_true", help="keep <build>/options-table (the fixtures, for a debugger)")
    args = ap.parse_args()
    build_dir = Path(args.build).resolve() if args.build else ROOT / "build/pc" / ("gates" if args.ver == "us" else "gates-jp")
    failed: list[str] = []

    def check(ok: bool, what: str, detail: str = "") -> None:
        print(f"ok    {what}" if ok else f"FAIL  {what}" + (f"\n      {detail.strip()[:3000]}" if detail.strip() else ""))
        if not ok:
            failed.append(what)

    others, computed, calls = other_row_keys()
    print(f"      the other files' rows: {len(others)} literal keys; computed (not read here): "
          + ("; ".join(computed) if computed else "none"))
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
        mode_checks(mode_exe, work, check)
        old = '    return mode && !strcmp(mode, "simple");'
        source = SECTIONS.read_text(encoding="utf-8")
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

    print(f"options table ({args.ver}): " + ("passed" if not failed else f"{len(failed)} FAILED"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
