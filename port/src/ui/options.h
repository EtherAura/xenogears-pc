// Writing rules for menu texts (checked by tools/l10n.py check and ui_searchtest):
// - Every row has a description of its own.
// - The first sentence says what the player sees or hears; details and status lines come after.
// - Name places by their row or category, never "above" or "below" (rows move; only non-place
//   uses such as "above 1x" or those in PLACE_WORD_ALLOW pass).
// - When a row can be greyed out, its text says why.
// - One name for one thing across F1, the setup, presets, Search and status lines.
//
// The settings menu's rows (options.cpp): every section's settings as
// groups of rows, and what the menu knows about each setting beside them.
//
// A section's page is beginPage() ... endPage(); in it each group() starts
// a heading with its own two-column table, and each row() a label with its
// controls after it. row() returns false when the row is not shown (its
// group is collapsed, or the Search page's filter leaves it out): its
// controls are then skipped:
//
//     opt::beginPage("display", DISPLAY);
//     opt::group("Picture");
//     if (opt::row("Scale", "scale")) { ...controls...; hint("..."); }
//     opt::group("Advanced", opt::COLLAPSED);
//     if (opt::row("VSync wait", "vsync_wait", opt::RESTART)) { ... }
//     if (opt::plain()) { ...anything that is not a setting's row... }
//     opt::endPage();
//
// A row names the settings it shows (settings.ini keys, separated by
// spaces): those the menu knows (the table in options.cpp: the getter and
// setter of each, and its default) make the row's value purple when one
// differs from its default, the description saying how to reset it (menu.cpp:
// the PS1 Start button or Delete on the row the cursor is on). The flags
// RESTART (applies at the next launch) and ENHANCED (the Enhanced engine
// only, said in the Original) put that first in the description.
//
// The table is an option's one definition: its label, its flags (RESTART,
// ENHANCED), its values and their names, its default and its description. A
// plain setting's row is drawn from it whole (specRow: the label, a drop-down
// of its values, the description); a row whose control is its own (a slider,
// a path, a list made at run time) starts with settingRow, which takes the
// label and flags from it. The table also names what a row shows that is no
// setting to reset (a file or folder chosen, a hotkey, the window's size):
// known, never marked.
//
//     opt::specRow("widefill");                       // the whole row
//     if (opt::specRow("depth_of_field_focus", sceneDof() == 0)) hint(...);  // greyed, a status after
//     if (opt::settingRow("volume")) { ...a slider...; hint("..."); }
//
// Every file's rows do so (sections.cpp, gametext.cpp, shaders.cpp, ...; tools/test_options_table.py
// holds them to it). row() itself is for a row of no setting (a status, a button), and for a row
// showing several settings under a label of its own, none of theirs (Game text language: the four
// text sources at once; Diagnostics' Audio target): its keys give it the changed marker and the
// reset.
//
// The Search page draws every section's page with a filter: a row shows when
// its label, one of its keys, one of its values' names or of its hidden words
// (Spec::searched, "vsync" for Display lock), or its description (gathered from
// its hint() lines by an indexing pass over the sections, drawn into an
// invisible window) has the words typed, and with "Only changed" when it
// differs from the default. The rows with a word in their description alone
// come last, under a heading: their pages are drawn a second time (rowsOnly).
// Choosing a result's heading, or Enter in the search box, opens the
// row's section at it (takeJump). The index is drawn, not read from the
// table: a row's section, submenu and group, the rows of no setting, and the
// lines a row of its own control writes are known only where a page draws them.
// It is made as the page opens, a few sections a frame. While nothing is typed
// the page lists common wishes ("Faster text"), each a setting's key: choosing
// one opens that setting's row.
//
// Presets (F1's last section, the same page in Simple settings): one-click
// sets of values for the settings the table knows, applied after a
// confirmation listing what changes; "Save my current setup" keeps every known
// setting's value in settings.ini (preset_mine) as one more preset, and the
// last preset or reset of the run can be undone (undoLast).

#ifndef PORT_UI_OPTIONS_H
#define PORT_UI_OPTIONS_H

#include <initializer_list>
#include <string>
#include <vector>

#include "imgui.h"

namespace menu {
struct SectionPreview; // menu.h
struct HelpRow;
struct HelpPage;
namespace opt {

extern const char* const sceneScaleNames[13];
extern const char* const sceneMsaaNames[3];
extern const char* const anisotropyNames[4];
extern const int anisotropyLevels[4];
extern const char* const aspectShapes[7]; // aspect's values, their names and what each is
extern const char* const aspectNames[7];
extern const char* const aspectHints[7];

enum RowFlags {
    RESTART = 1,  // applies when the game starts again
    ENHANCED = 2, // the Enhanced engine only
    SIMPLE = 4,   // shown in Simple settings too (a row of no setting, or a submenu; a setting's row
                  // takes it from the table's Spec::simple)
    PAGE_ONLY = 8, // only where the page is read: not in Search or its index, nor among the settings its
                   // category names (a category with nothing else in Simple settings stays off the list)
};
enum GroupFlags {
    COLLAPSED = 1, // closed until chosen (an "Advanced" group)
    STACKED = 2,   // one column: each label a line above its controls
    SIMPLE_GROUP = 4, // Simple settings show its plain() blocks too (Button bindings' table, Presets)
    NO_MAIN = 8,      // no setting of it speaks for the others on the section list (mainRow below)
    COUNT_FILES = 16, // the files and folders chosen in it count as changed there (the packs' folders)
};

// A section's page (id: an ImGui id; section: menu.h's Section).
void beginPage(const char* id, int section, bool stacked = false);
void endPage();
// A group's heading: everything after it until the next group (or the page's
// end) belongs to it. A collapsed group's heading is a line the cursor can
// choose to open and close it.
void group(const char* heading, int flags = 0);
// A part of the group: its name on a heading line above its first shown row, the rows after it its own
// until the next part or group. For parts whose rows have the same names (Packs' libraries: each a
// Folder, a Pack...): the Search page finds a row by its part's name too, and says which part it is in.
void part(const char* heading);
// A row of no setting, or of several under a label of its own (above): false when it is not shown
// (skip its controls).
bool row(const char* label, const char* keys = nullptr, int flags = 0);
// For row and settingRow, clippedHint is an N_() hint format without arguments
// for the search index when the row registers but its table cannot open.
bool row(const char* label, const char* keys, int flags, const char* clippedHint);
// A setting's row from the table (options.cpp): its label and flags, a drop-down of its values'
// names (Off and On for a yes/no one) set through the table's setter, then its description (and
// the one of the value it has); the environment's override note at the row's end. disabled: the
// drop-down greyed (a setting another one turns off). False when it is not shown; lines after it
// (a status) belong to the row.
// keyed false: the row names no setting (the setup wizard's: no changed marker, reset or override note).
bool specRow(const char* key, bool disabled = false, bool keyed = true);
// Dependent settings stay searchable while their parent is off.
bool showDependent(const char* key, bool enabled);
bool dependentRow(const char* key, bool disabled);
// In place of a row's control: why there is nothing to choose (N_() text). Grey like a control that is off, but
// the cursor can stand on it, so that the row's description can be read. noChoiceRow: a setting's row with it.
void noChoice(const char* key, const char* why);
bool noChoiceRow(const char* key, const char* why);
// A plain read-only value (0.2 ms, 40 ms, SDL audio driver, saves summary): ends where drop-downs'
// values end (not under their arrows), wrapping cleanly inside the column when wider than that.
void plainValue(const char* text, bool disabled = false);
// Keep this row's value column starting at its left edge on every line, even when single-line.
void leftAlign();
// Page-wide column widths for path lines (field, Browse..., Use/Insert/Import/Start, and an
// optional third button such as Shaders' Off or Movies' Clear), so every field on a page ends
// at one place and the buttons stand in aligned columns.
struct PathCols {
    float browse = 0.0f;
    float use = 0.0f;
    float extra = 0.0f;
};
PathCols pathCols(const char* browseLabel, std::initializer_list<const char*> useLabels,
                  const char* extraLabel = nullptr);
void setPathCols(PathCols cols);
PathCols currentPathCols();
struct PathLineResult {
    bool enter = false, browse = false, use = false, extra = false;
};
PathLineResult pathLine(const char* inputId, char* buf, size_t size, ImGuiInputTextFlags inputFlags,
                        const char* browseLabel, bool browseDisabled, const char* useLabel,
                        const char* extraLabel = nullptr, bool wide = false, bool fieldStyle = false,
                        const char* prefix = nullptr, float prefixW = 0.0f,
                        bool (*customInput)(char*, size_t, void*) = nullptr, void* customCtx = nullptr);
// A line of action buttons in a row's value column (labels already translated): the boxes share
// the column equally, stack one under another where one name does not fit its share, and stack
// the row under its label (fullWidth()) where one name alone exceeds the column width.
struct Action {
    const char* label;
    bool disabled = false;
};
void stackIfTooWide(std::initializer_list<const char*> labels);
bool actionButton(const char* label, float width);
int actionRow(std::initializer_list<Action> actions);
// A row whose control is the caller's own, for a setting the table knows: the table's label and
// flags, the row naming the setting (and `more`, further keys it shows, separated by spaces).
bool settingRow(const char* key, const char* more = nullptr, bool keyed = true);
bool settingRow(const char* key, const char* more, bool keyed, const char* clippedHint);
// A setting's value names in the table (N_() text; *count of them), for a control of its own.
const char* const* namesOf(const char* key, int* count);
// A drop-down of a setting's value names, `value` chosen: the value chosen (`value` when none).
int valueChoice(const char* key, int value);
// A drop-down (every setting's the same width) of names (N_() text), the entry `value` shown (-1:
// "Custom"); a bit of `disabled` per entry greyed: the entry chosen, else `value`. width: its own (0: every
// setting's), for one beside another control.
int listChoice(const char* id, const char* const* names, int count, int value, unsigned disabled = 0,
               float width = 0.0f);
// The names' rows' labels and values (gametext.cpp nameRows): the spellings read off the discs (gametext.h
// gtNameLabel, gtNameSpelling), written again when those are read again.
void nameLabelsRefresh();
// Always 0: rows have no inline Reset button (Start or Delete resets the cursor's row).
float resetReserve();
// Nested submenu inside a section: at the section's root, renders a single clickable
// row (returning false); once entered (or during search/indexing), returns true so
// its rows are drawn. Close with endSubmenu() only when beginSubmenu() returned true.
// flags: SIMPLE when Simple settings show it (it holds a Simple row); its rows still say for themselves.
bool beginSubmenu(const char* id, const char* label, const char* summary = nullptr, const char* about = nullptr,
                  int flags = 0);
void endSubmenu();
// After beginPage: a category page. Its root lists its groups (two columns, as the game's Items
// window); the one chosen opens as the section's submenu and shows its rows alone (its name the
// pane's title). Search's jump opens the category of the row it finds.
void categories();
bool categoryPage(int section);          // the section is a category page (as last drawn)
bool inCategory(int section);            // a category of this category page is open
bool stepCategory(int section, int step); // the category open: the next (1) or previous (-1) shown one
bool categoryPosition(int section, int* index, int* count); // 1-based position and total of shown categories
bool atRoot();                   // true when no submenu is active (or during search/indexing)
bool inSubmenu(int section);     // true when section currently has a submenu open
const char* submenuTitle(int section); // translated title of active submenu, or nullptr
bool popSubmenu(int section);    // leave active submenu back to section root; true if one was open
void clearSubmenu(int section);  // reset section back to root (e.g. on section switch)
// Open a category of a category page again by its id (its group's heading, N_() text), as choosing it
// does but with the caller placing the cursor (the Extras home, back from a viewer opened in it).
void openCategory(int section, const char* id);
// The submenu open in a section now, and the section with it open again, as openCategory does (heropage.cpp).
struct OpenSubmenu {
    std::string id, label; // "": the section's root
};
OpenSubmenu openedSubmenu(int section);
void openSubmenu(int section, const OpenSubmenu& submenu);
bool takeSubmenuEnter();         // true once after entering a submenu (menu.cpp scrolls & focuses)
// Content of a page that is not a setting's row: its table closed; true when
// it is to be drawn (never in the Search page's results, nor while indexing,
// nor in a collapsed group).
bool plain();
// After a row (row, settingRow) was shown: the rest of its controls span the page's width, below
// its label (its table closed; the next row opens another). For a row of many controls of its own,
// each too long for the value column (a shader preset's parameters).
void fullWidth();
// hint() lines (menu.cpp): while indexing, the words of the row they describe.
void noteHint(const char* text);
// While indexing, for a row with a list of its own (not specRow, valueChoice or listChoice, whose names are
// known): a value it offers, by its name (N_() text), and what the help box says of that value.
void offers(const char* name, const char* about = nullptr);
// While indexing, attach hidden English search terms to the row just registered, even if clipped.
void searchWords(const char* words);
// Destination for the following Extras rows on this page (a viewer and its settings).
void extrasDestination(const char* target);
// Older scripts can open the card controls inside Saves through the same route as Search.
void jumpToCards();
// Request opening Extras directly at `target` (e.g. "jukebox", "gallery").
void jumpToExtras(const char* target);
// The page is being indexed for the Search page, or read for the section
// list or for the full page of the help (invisibly): no popups, no side
// effects beyond drawing.
bool indexing();
// The Search page shows this page's rows (filtered).
bool filtering();
// The page is drawn for its rows alone: indexed, or a second time in one frame for the results that match in
// their descriptions. What a page does after its rows (its popups, a preview) is for the first time only.
bool rowsOnly();

// Full help shows what is in the section under the cursor (menu.h SectionPreview): a line
// for each category its page lists, with the value of its main setting, in purple when a setting of
// the category differs from its default. The page's own code says it, in a pass like the index's:
// every row returns false, so nothing is drawn, read from the disk or asked.
// The main setting is the category's first shown row with a tracked setting. A page says otherwise
// right after its group():
//     opt::group(N_("Rewards"), opt::NO_MAIN);                  // "Defaults", or "2 changed"
//     opt::mainRow("mouse_game");                               // another row's
//     if (opt::previewing()) opt::mainValue(words, "aspect");   // words the page makes itself
void previewPage(void (*drawPage)(int section), int section, SectionPreview& out);
// The page is run for that (indexing() is true then too).
bool previewing();
void mainRow(const char* key);
// keys: the settings the words show (none: words of no setting, which "2 changed" replaces).
void mainValue(const std::string& words, const char* keys = nullptr);

// The full page of the help (menu.h HelpPage) for a row of a page, or for a category: what it says is
// gathered as the page's own code says it, in a pass like the index's, of that row (or the category's rows)
// alone. `reset`: first put back to its default, as finishPage does. The page's lines stay as they are when
// the row is gone.
void readHelp(void (*drawPage)(int section), const HelpRow& row, bool reset, HelpPage& page);
// The page is run for that (indexing() is true then too).
bool reading();

// The page's rows this frame, for menu.cpp: the row the cursor is on (by its
// screen y) reset to its defaults when `reset` (its key or button pressed).
// True when something was reset.
bool finishPage(float cursorY, bool reset);
// Whether the row the cursor was on last frame differs from its default: the footer then names the reset keys.
bool cursorRowChanged();
// The same for a box that a page draws by itself, several to a line (Controls > Button bindings); called right after it.
// changed: it differs from its default, whose name is `standard` (empty: none): the help box says so while the cursor is on
// it. True once after the reset key was pressed on it: the caller puts it back.
bool ownBox(bool changed, const char* standard);
// A search result chosen (or Enter in the box): the section to open (and optional
// Extras target when section == EXTRAS); the row is then scrolled to and its control given the cursor.
bool takeJump(int* section, std::string* extrasTarget = nullptr);

// The Search page (sections.cpp passes how to draw a section's page).
void searchPage(void (*drawPage)(int section), int sections);
// A row's keys changed. Rebuild the index when the next search needs it.
void invalidateSearchIndex();
// The Search page's box takes the keyboard when it is opened from a key
// (Ctrl+F, /): menu.cpp asks for it.
void focusSearch();
// The menu opened (the index is made again when Search opens). keepSubmenus: each section's
// open submenu stays open (the menu opens where it was left).
void opened(bool keepSubmenus = false);
// Simple settings for the duration of a settings pane draw: only the rows the table marks simple
// (Spec::simple) or that say SIMPLE, under the headings of the groups they are in.
void filterSimple(bool simple);

// Settings the menu knows (options.cpp's table): changed from the default?
bool changed(const char* key);
void reset(const char* key);

// The presets, My setup and the button that saves it. compact: the first setup's single drop-down.
// startingImage: before the game starts, the image chosen to start it (empty: none yet), whose folder is
// searched for the Japanese discs too; an engine a preset changes then starts with the game.
// keepVoices: in the first setup, which asks for the voices and subtitles itself: a preset leaves those that are on.
void presetRows(bool compact = false, const char* startingImage = nullptr, bool keepVoices = false);
// Undo of the last preset or reset, and all known changed settings back to their defaults (with confirmation).
void resetAllRow();
// For the section list: how many settings "Reset all" would reset, and the name (N_()) of the preset
// the settings are as (nullptr: none).
int resetAllCount();
const char* activePreset();

// What the presets' buttons do, for XG_UI_SCRIPT (menu.cpp "preset"): a preset by its English
// name ("My setup": the saved one) applied as its confirmation's Apply does in the game (false: none
// so named, or it needs the Japanese discs and they are missing); "Save my current setup" (the
// settings kept); "Reset all to defaults" (the settings reset); "Undo" of the last preset or
// reset (the settings put back: not those changed since; a key that was not set is not set again).
bool applyPresetNamed(const char* name);
int saveMySetup();
int resetAllToDefaults();
int undoLast();

// What a bug report says of the settings: the built-in preset in use, by its English name ("" for none), and in `out`
// the changed settings it does not set, "key=value" each. My setup is no preset here: a reader cannot know what it
// holds. A path, a file, a key or a name the player typed is never among them ("(custom)" stands for one).
const char* changedList(std::vector<std::string>& out);

} // namespace opt
} // namespace menu

#endif
