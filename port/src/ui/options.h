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
// setter of each, and its default) make the row's label gold when one
// differs from its default, with a Reset beside it (the mouse) and the
// description saying how to reset it from the keys or a gamepad (menu.cpp:
// the PS1 Square button or Delete on the row the cursor is on). Badges under
// the label: RESTART (applies at the next launch), ENHANCED (the Enhanced
// engine only).
//
// The table is an option's one definition: its label, its badges, its values
// and their names, its default and its description. A plain setting's row is
// drawn from it whole (specRow: the label, a drop-down of its values, the
// description); a row whose control is its own (a slider, a path, a list made
// at run time) starts with settingRow, which takes the label and the badges
// from it. The table also names what a row shows that is no setting to reset
// (a file or folder chosen, a hotkey, the window's size): known, never marked.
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
// its label, its description (gathered from its hint() lines by an indexing
// pass over the sections, drawn into an invisible window) or one of its keys
// holds the words typed, and with "Only changed" when it differs from the
// default. Choosing a result's heading, or Enter in the search box, opens the
// row's section at it (takeJump). The index is drawn, not read from the
// table: a row's section, submenu and group, the rows of no setting, and the
// lines a row of its own control writes are known only where a page draws them.
//
// Presets (System > Presets): one-click sets of values for the settings the
// table knows, applied after a confirmation listing what changes; "Save my
// current setup" keeps every known setting's value in settings.ini
// (preset_mine) as one more preset.

#ifndef PORT_UI_OPTIONS_H
#define PORT_UI_OPTIONS_H

namespace menu {
namespace opt {

extern const char* const sceneScaleNames[13];
extern const char* const sceneMsaaNames[3];
extern const char* const anisotropyNames[4];
extern const int anisotropyLevels[4];

enum RowFlags {
    RESTART = 1,  // applies when the game starts again (badge "After restart")
    ENHANCED = 2, // the Enhanced engine only (badge "Enhanced only")
    SIMPLE = 4,   // shown in Simple settings too (a row of no setting, or a submenu; a setting's row
                  // takes it from the table's Spec::simple)
};
enum GroupFlags {
    COLLAPSED = 1, // closed until chosen (an "Advanced" group)
    STACKED = 2,   // one column: each label a line above its controls
    SIMPLE_GROUP = 4, // Simple settings show its plain() blocks too (Button bindings' table)
};

// A section's page (id: an ImGui id; section: menu.h's Section).
void beginPage(const char* id, int section, bool stacked = false);
void endPage();
// A group's heading: everything after it until the next group (or the page's
// end) belongs to it. A collapsed group's heading is a line the cursor can
// choose to open and close it.
void group(const char* heading, int flags = 0);
// A row of no setting, or of several under a label of its own (above): false when it is not shown
// (skip its controls).
bool row(const char* label, const char* keys = nullptr, int flags = 0);
// For row and settingRow, clippedHint is an N_() hint format without arguments
// for the search index when the row registers but its table cannot open.
bool row(const char* label, const char* keys, int flags, const char* clippedHint);
// A setting's row from the table (options.cpp): its label and badges, a drop-down of its values'
// names (Off and On for a yes/no one) set through the table's setter, then its description (and
// the one of the value it has); the environment's override note at the row's end. disabled: the
// drop-down greyed (a setting another one turns off). False when it is not shown; lines after it
// (a status) belong to the row.
// keyed false: the row names no setting (the setup wizard's: no changed marker, reset or override note).
bool specRow(const char* key, bool disabled = false, bool keyed = true);
// A row whose control is the caller's own, for a setting the table knows: the table's label and
// badges, the row naming the setting (and `more`, further keys it shows, separated by spaces).
bool settingRow(const char* key, const char* more = nullptr, bool keyed = true);
bool settingRow(const char* key, const char* more, bool keyed, const char* clippedHint);
// A setting's value names in the table (N_() text; *count of them), for a control of its own.
const char* const* namesOf(const char* key, int* count);
// A drop-down of a setting's value names, `value` chosen: the value chosen (`value` when none).
int valueChoice(const char* key, int value);
// A drop-down (every setting's the same width) of names (N_() text), the entry `value` shown (-1:
// "Custom"); a bit of `disabled` per entry greyed: the entry chosen, else `value`.
int listChoice(const char* id, const char* const* names, int count, int value, unsigned disabled = 0);
// The names' rows' labels and values (gametext.cpp nameRows): the spellings read off the discs (gametext.h
// gtNameLabel, gtNameSpelling), written again when those are read again.
void nameLabelsRefresh();
// Width to leave on the right of a single-line control for the inline Reset button
// when the current row differs from its default (0 when unchanged or stacked).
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
bool atRoot();                   // true when no submenu is active (or during search/indexing)
bool inSubmenu(int section);     // true when section currently has a submenu open
const char* submenuTitle(int section); // translated title of active submenu, or nullptr
bool popSubmenu(int section);    // leave active submenu back to section root; true if one was open
void clearSubmenu(int section);  // reset section back to root (e.g. on section switch)
// Open a category of a category page again by its id (its group's heading, N_() text), as choosing it
// does but with the caller placing the cursor (the Extras home, back from a viewer opened in it).
void openCategory(int section, const char* id);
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
// The page is being indexed for the Search page (invisibly): no popups, no
// side effects beyond drawing.
bool indexing();
// The Search page shows this page's rows (filtered).
bool filtering();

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
// A search result chosen (or Enter in the box): the section to open; the
// row is then scrolled to and its control given the cursor.
bool takeJump(int* section);

// The Search page (sections.cpp passes how to draw a section's page).
void searchPage(void (*drawPage)(int section), int sections);
// A row's keys changed. Rebuild the index when the next search needs it.
void invalidateSearchIndex();
// The Search page's box takes the keyboard when it is opened from a key
// (Ctrl+F, /): menu.cpp asks for it.
void focusSearch();
// The menu opened (the index is made again when a search needs it). keepSubmenus: each section's
// open submenu stays open (the menu opens where it was left).
void opened(bool keepSubmenus = false);
// Simple settings for the duration of a settings pane draw: only the rows the table marks simple
// (Spec::simple) or that say SIMPLE, under the headings of the groups they are in.
void filterSimple(bool simple);

// Settings the menu knows (options.cpp's table): changed from the default?
bool changed(const char* key);
void reset(const char* key);

// The wizard uses a single dropdown to choose a preset.
void presetRows(bool compact = false, const char* startingImage = nullptr);
// Reset all known changed settings back to their defaults (with confirmation).
void resetAllRow();

// What the presets' buttons do, for XG_UI_SCRIPT (menu.cpp "preset"): a preset by its English
// name ("My setup": the saved one) applied as its confirmation's Apply does (false: none so
// named, or it needs the Japanese discs and they are missing); "Save my current setup" (the
// settings kept); "Reset all to defaults" (the settings reset).
bool applyPresetNamed(const char* name);
int saveMySetup();
int resetAllToDefaults();

} // namespace opt
} // namespace menu

#endif
