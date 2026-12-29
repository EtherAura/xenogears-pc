// The ready-made heroes of the party pickers (ui/arena_saves.cpp): the entry without a save, its boxes, levels,
// equipment and items, when a party is made, what is kept, the pickers apart, and one taking the other's level. The
// widgets, cards, settings and the maker are stand-ins; heroestest covers the maker, the average and the setting's text.
#include "ui/arena_saves.h"
#include "ui/heropage.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/options.h"
#include "ui/sfx.h"
#include "ui/skin.h"

#include "imgui_internal.h"

extern "C" {
#include "card/card.h"
#include "card/saves.h"
#include "system/heromenu.h"
#include "system/uihooks.h"
}

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int none = XG_PARTY_NONE;
constexpr uint8_t SavePattern = 0x11, CodePattern = 0x44;
constexpr uint8_t block[CARD_BLOCK] = {SavePattern};
const char* const heroesEntry = "Ready-made heroes";

// What the next draw does, by the row's label; left alone where empty or negative.
struct Action {
    int entry = -1; // of the party's list, which is open then
    std::string box;
    int level = -1;
    int from = -1;     // of the list beside the level
    int own = -1;      // the level of the hero whose header is open
    bool same = false; // "Same level for all"
    int shops = -1;
    int items = -1;
    enum { STEP, MOUSE, KEYS, TYPED } by = STEP; // what changes a level's slider; all but a step keep it held
    std::string equipment;
    int choice = -1;
    bool reset = false;
    int menu = -1; // a button of the game's own menu (XG_HERO_MENU_*)
};
Action action;

struct Box {
    bool on, enabled;
};
// What the last draw showed.
std::string rowLabel, preview, warning;
std::vector<std::string> entries, rowOrder;
std::map<std::string, Box> boxes;
std::map<std::string, std::string> hints;
std::map<std::string, std::string> shown;
std::map<std::string, std::vector<std::string>> offers;
int fittings, lists;
bool resetEnabled;
int shopsShown, itemsShown;

// What a picker shows of its levels.
struct Levels {
    int slider = -1; // the party's; -1: none there
    std::string value, note;
    std::vector<std::string> sources;
    int source = -1;
    int own = -1;
    std::string ownText; // what the hero's own slider shows
    bool same = false;   // "Same level for all" is there
};
Levels levels;

std::map<std::string, std::string> settings;
int saves, scans, makes, packs, settingWrites, fileWrites;
int tableDepth = -1; // the ID stack's size where the rows' table began; -1: none is open
bool tableCut;       // it ended in another ID than it began in, which the real one reports as an error
int refusal = XG_PARTY_OK;
XgHeroLoadout asked;
float scrolled; // how far the last draw asked the page to scroll

// The game's own menu (system/heromenu.h) and the Extras.
struct GameMenu {
    bool enabled[2] = {};            // the buttons, in the last draw
    int focused = -1;                // the one with the cursor
    const char* refused = nullptr;   // why it cannot open now
    int asked = 0, which = -1;
    XgHeroLoadout heroes;
    std::string setting, target;     // the settings key it got; the page to open again
    menu::opt::OpenSubmenu open;     // the submenu of the page
} gameMenu;
XgHeroHand worn[XG_PARTY_MEMBERS]; // what player two's heroes wear by hand in the setting's text...
bool wornNew;                      // ...the next time that somebody reads it (wear)

void expect(bool condition, const char* step) {
    if (!condition) {
        std::fprintf(stderr, "ui_arena_heroestest: %s\n", step);
        std::exit(1);
    }
}

template <typename Draw>
auto frame(Action next, Draw picker) {
    action = next;
    rowLabel = preview = warning = "";
    entries.clear();
    rowOrder.clear();
    boxes.clear();
    hints.clear();
    shown.clear();
    offers.clear();
    resetEnabled = gameMenu.enabled[0] = gameMenu.enabled[1] = false;
    gameMenu.focused = -1;
    shopsShown = itemsShown = -1;
    levels = {};
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(900, 700));
    ImGui::Begin("Versus");
    ImGui::LogToBuffer(); // the warning is ImGui's own text
    auto result = picker();
    menu::opt::plain(); // (as the page's end does)
    expect(!tableCut, "the rows' table ends in the ID it began in");
    warning = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
    const ImGuiWindow* page = ImGui::GetCurrentWindow();
    scrolled = page->ScrollTarget.y == FLT_MAX ? 0.0f : page->ScrollTarget.y - page->Scroll.y;
    ImGui::End();
    ImGui::EndFrame();
    expect(action.entry < 0 && action.box.empty() && action.level < 0 && action.shops < 0 && action.items < 0,
           "the draw took the action");
    expect(action.choice < 0 && !action.reset && action.menu < 0, "the equipment rows took the action");
    expect(action.from < 0 && action.own < 0 && !action.same, "the levels' rows took the action");
    return result;
}

bool draw(int player, XgPartyRecord& out, Action next = {}) {
    return frame(next, [&] { return menu::arenaSavesPanel(player, &out); });
}

// A frame without the pickers: shown again, they read the cards again.
void leavePage() {
    frame({}, [] { return 0; });
}

bool partyIs(const XgPartyRecord& r, int a, int b, int c, int level) {
    return r.m4_members[0] == a && r.m4_members[1] == b && r.m4_members[2] == c && r.m10_characters[0][0] == level;
}

bool warns(const char* text) { return warning.find(text) != std::string::npos; }
bool says(const char* row, const char* text) { return hints[row].find(text) != std::string::npos; }

} // namespace

void cardImagesInit() {}

int cardGameRegion() {
#ifdef VERSION_JP
    return 'J';
#else
    return 'U';
#endif
}

int cardGameSaves(CardGameSave* out, int, int region) {
    ++scans;
    for (int i = 0; i < saves; ++i) {
        out[i] = {};
        out[i].block = i + 1;
        out[i].region = region;
        out[i].number = i + 1;
        out[i].disc = 1;
        out[i].joined = 0x7;
        out[i].party[0] = 1;
        out[i].party[1] = out[i].party[2] = none;
    }
    return saves;
}

const uint8_t* cardGameSaveBlock(const CardGameSave*) { return block; }

int xgPartyGameCodes(uint8_t* codes) {
    std::memset(codes, CodePattern, XG_PARTY_CODE_TABLE);
    return 1;
}

int xgPartyPack(XgPartyRecord* out, const uint8_t* data, const int* members, const uint8_t*, XgPartyWhy*) {
    ++packs;
    std::memset(out, data[0], sizeof *out);
    out->m3_count = 0;
    for (int i = 0; i < XG_PARTY_MEMBERS; ++i) {
        out->m4_members[i] = members[i];
        out->m3_count += members[i] != none;
    }
    return XG_PARTY_OK;
}

const XgHeroTables* xgHeroGameTables() {
    static XgHeroTables tables;
    return &tables;
}

int xgHeroLevelOf(const XgHeroLoadout* l, int k) { return l->levels[k] ? l->levels[k] : l->party.level; }
int xgHeroShopLevel(int level, XgHeroShops shops) { return level + 100 * shops; }

int xgHeroAverageLevel(const XgPartyRecord* party) {
    XgPartyMember m;
    int count = 0, sum = 0;
    for (; xgPartyMemberInfo(party, count, &m); ++count) sum += m.level;
    return count ? (2 * sum + count) / (2 * count) : 0;
}

// The clothes fit from level 20 on.
int xgHeroRefit(const XgHeroTables*, int, int level, XgHeroHand* hand) {
    if (level < 20 && hand->place[XG_HERO_CLOTHES]) {
        hand->place[XG_HERO_CLOTHES] = XG_HERO_FITTING;
        return 1;
    }
    if (hand->place[XG_HERO_GEAR] == XG_HERO_THING(10) && hand->place[XG_HERO_FRAME] == XG_HERO_THING(3)) {
        hand->place[XG_HERO_FRAME] = XG_HERO_FITTING;
        return 1;
    }
    return 0;
}

void xgHeroRefitParty(const XgHeroTables* t, XgHeroLoadout* l) {
    for (int k = 0; k < XG_PARTY_MEMBERS; ++k) {
        if (l->party.members[k] != none) {
            xgHeroRefit(t, l->party.members[k], xgHeroShopLevel(xgHeroLevelOf(l, k), l->shops), &l->hand[k]);
        }
    }
}

int xgHeroFitting(const XgHeroTables*, int member, int level, const XgHeroHand*, int* ids) {
    ++fittings;
    std::memset(ids, 0, sizeof(int) * XG_HERO_PLACES);
    ids[XG_HERO_WEAPON] = level >= 50 ? 12 : 1; // (the shops' level)
    ids[XG_HERO_GEAR] = member == 1 ? 2 : member == 4 ? 5 : 0;
    ids[XG_HERO_FRAME] = 2;
    ids[XG_HERO_ENGINE] = 5;
    return 1;
}

void xgHeroList(const XgHeroTables*, int member, int p, int owner, XgHeroList* list) {
    ++lists;
    *list = {};
    auto add = [&](int id, int value) { list->things[list->count++] = {id, value}; };
    if (p == XG_HERO_WEAPON) {
        if (member == 1 || member == 4) {
            add(1, 7);
            add(12, 80);
        }
    } else if (p == XG_HERO_ROUNDS || p == XG_HERO_SHOTGUN_ROUNDS) {
        if (member == 4) add(p == XG_HERO_ROUNDS ? owner + 50 : 60, 6);
    } else if (p == XG_HERO_GEAR) {
        add(member == 1 ? 2 : member == 4 ? 5 : 0, 0);
        if (member == 1) add(10, 0);
        if (member == 4) add(13, 0);
    } else if (p == XG_HERO_FRAME) {
        add(2, 400);
        if (owner != 10) add(3, 500);
    } else if (p != XG_HERO_GEAR_WEAPON || member != 4) {
        list->empty = p >= XG_HERO_PART_1 || (p >= XG_HERO_CLOTHES && p <= XG_HERO_RING);
        add(5, p == XG_HERO_RING ? 0 : 6);
        if (p == XG_HERO_HAT) add(8, 9);
    }
}

int xgHeroEngineFuel(const XgHeroTables*, int id) {
    return id * 1000;
}

const char* xgHeroName(const XgHeroTables*, int p, int id) {
    if (p == XG_HERO_WEAPON && id == 1) return "Starter";
    if (p == XG_HERO_GEAR && !id) return "First Gear";
    if (p == XG_HERO_GEAR && (id == 5 || id == 13)) return "Twin";
    if (p == XG_HERO_RING) return "Charm";
    if (p == XG_HERO_FRAME && id == 2) return "Light frame";
    return "";
}

// A record with the asked level in each character's first byte. Its level, HP and EP: 10 and 1 for each level.
int xgHeroMakeLoadout(XgPartyRecord* out, const XgHeroTables* t, const XgHeroLoadout* ask, const uint8_t* codes,
                      XgPartyWhy* why) {
    ++makes;
    expect(t == xgHeroGameTables() && codes != nullptr && codes[0] == CodePattern,
           "the maker gets the disc's tables and codes");
    asked = *ask;
    std::memset(out, 0, sizeof *out);
    *why = {refusal, 1, "synthetic refusal"};
    if (refusal != XG_PARTY_OK) return refusal;
    for (int k = 0; k < XG_PARTY_MEMBERS; ++k) {
        out->m4_members[k] = ask->party.members[k];
        if (ask->party.members[k] == none) continue;
        out->m3_count++;
        out->m10_characters[k][0] = xgHeroLevelOf(ask, k);
        out->m10_characters[k][1] = ask->hand[k].place[XG_HERO_WEAPON];
    }
    return XG_PARTY_OK;
}

int xgPartyMemberInfo(const XgPartyRecord* r, int k, XgPartyMember* out) {
    if (k >= r->m3_count || k >= XG_PARTY_MEMBERS) return 0;
    const int level = r->m10_characters[k][0];
    *out = {r->m4_members[k], level, 10 * level, 10 * level, level, level};
    return 1;
}

int xgHeroTextRead(const char* text, XgHeroLoadout* out, int* chosen) {
    *out = {};
    int items, shops, from = 0, *m = out->party.members, *own = out->levels;
    if (text != nullptr && std::sscanf(text, "%d %d %d %d %d %d %d from %d own %d %d %d", chosen, &out->party.level, &items,
                                       &m[0], &m[1], &m[2], &shops, &from, &own[0], &own[1], &own[2]) >= 7 &&
        (m[0] != none || m[1] != none || m[2] != none)) {
        out->items = (XgHeroItems)items;
        out->shops = (XgHeroShops)shops;
        out->levelFrom = (XgHeroLevelFrom)from;
        if (wornNew && settings["arena_heroes_p2"] == text) {
            wornNew = false;
            std::copy(worn, worn + XG_PARTY_MEMBERS, out->hand);
        }
        return 1;
    }
    out->party = {{0, 1, 2}, 50};
    out->items = XG_HERO_ITEMS_FEW;
    *chosen = 0;
    return 0;
}

void xgHeroTextWrite(char* out, const XgHeroLoadout* l, int chosen) {
    const int *m = l->party.members, *own = l->levels;
    int n = std::snprintf(out, XG_HERO_TEXT, "%d %d %d %d %d %d %d", chosen, l->party.level, l->items, m[0], m[1], m[2],
                          l->shops);
    if (l->levelFrom || own[0] || own[1] || own[2]) {
        std::snprintf(out + n, XG_HERO_TEXT - n, " from %d own %d %d %d", l->levelFrom, own[0], own[1], own[2]);
    }
}

extern "C" {
int pcHeroMenuAvailable(const char** why) {
    *why = gameMenu.refused;
    return gameMenu.refused == nullptr;
}
int pcHeroMenuGears(const XgHeroLoadout* heroes) { return heroes->party.members[0] != 7; } // (Chu-Chu alone)
int pcHeroMenuStart(const XgHeroLoadout* heroes, const char* setting, int which) {
    ++gameMenu.asked;
    gameMenu.which = which;
    gameMenu.heroes = *heroes;
    gameMenu.setting = setting;
    return 1;
}
void pcArenaLog(const char*, ...) {}

const char* settingsGet(const char* key) {
    auto it = settings.find(key);
    return it == settings.end() ? nullptr : it->second.c_str();
}
void settingsSet(const char* key, const char* value) {
    ++settingWrites;
    settings[key] = value;
}
void settingsDescribe(const char*, const char*) {}
int settingsSave() {
    ++fileWrites;
    return 1;
}
}

const char* l10nText(const char* english) {
    const char* context = std::strchr(english, '\004');
    return context != nullptr ? context + 1 : english;
}

namespace menu {
void hint(const char* fmt, ...) {
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    hints[rowLabel] += std::string(text) + "\n";
}
void markBlock() { rowLabel = ""; }
void textLines(const char* text) { levels.note += text; }
void openExtrasNext(const char* target) { gameMenu.target = target; }
}

namespace menu::opt {
// The rows stand in a table, which pushes an ID of its own: it has to end where it began.
bool plain() {
    if (tableDepth >= 0 && tableDepth != ImGui::GetCurrentWindow()->IDStack.Size) tableCut = true;
    tableDepth = -1;
    return true;
}
bool row(const char* label, const char*, int) {
    if (tableDepth < 0) tableDepth = ImGui::GetCurrentWindow()->IDStack.Size;
    rowLabel = tr(label);
    rowOrder.push_back(rowLabel);
    return true;
}
void plainValue(const char* text, bool) {
    if (rowLabel == "Level") levels.value = text;
    else shown[rowLabel] = text;
}
bool actionButton(const char* label, float) {
    if (!std::strcmp(label, "Same level for all")) {
        expect(rowLabel == "Level", "that button is beside the party's level");
        levels.same = true;
        return std::exchange(action.same, false);
    }
    for (int which : {XG_HERO_MENU_EQUIP, XG_HERO_MENU_GEARS}) {
        if (std::strcmp(label, which ? "Change Gear frames, engines and armor" : "Change equipment")) continue;
        ImGui::Button(label);
        gameMenu.enabled[which] = !(GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled);
        if (ImGui::IsItemFocused()) gameMenu.focused = which;
        if (!gameMenu.enabled[which] || action.menu != which) return false;
        action.menu = -1;
        return true;
    }
    expect(!std::strcmp(label, "Back to fitting equipment"), "the button restores the level's choices");
    resetEnabled = !(GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled);
    return resetEnabled && std::exchange(action.reset, false);
}
bool rowsOnly() { return false; }
OpenSubmenu openedSubmenu(int section) {
    expect(section == EXTRAS, "the page is one of the Extras'");
    return gameMenu.open;
}
void openSubmenu(int, const OpenSubmenu& submenu) { gameMenu.open = submenu; }
int listChoice(const char*, const char* const* names, int count, int value, unsigned, float) {
    if (rowLabel == "Level") {
        levels.sources.assign(names, names + count);
        levels.source = value;
        return action.from < 0 ? value : std::exchange(action.from, -1);
    }
    const auto lists = [&](const char* a, const char* b, const char* c) {
        return count == 3 && value >= 0 && value < count && !std::strcmp(tr(names[0]), a) &&
               !std::strcmp(tr(names[1]), b) && !std::strcmp(tr(names[2]), c);
    };
    const bool equipment = rowLabel == "Equipment";
    if (equipment) expect(lists("As in the story", "Stronger", "The best there is"), "the equipment's list has its three states");
    else expect(rowLabel == "Items" && lists("None", "A few", "Plenty"), "the items' list has its three amounts");
    (equipment ? shopsShown : itemsShown) = value;
    int& next = equipment ? action.shops : action.items;
    if (next < 0) return value;
    return std::exchange(next, -1);
}
}

namespace sfx {
void play(Sound) {}
}

namespace skin {
const ImVec4 textWarning(1, 1, 0, 1), textHint(1, 1, 1, 1);

bool beginCombo(const char* id, const char* text, ImGuiComboFlags, float) {
    expect(!(GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled), "the party's list can always be opened");
    if (!std::strcmp(id, "##equipment")) shown[rowLabel] = text;
    else preview = text;
    return true;
}

bool comboItemName(const char* label, int value, bool) {
    ImGui::Selectable(label);
    offers[rowLabel].push_back(label);
    if (action.equipment != rowLabel || action.choice != value) return false;
    action.choice = -1;
    return true;
}

bool comboItem(const char* label, bool) {
    ImGui::Selectable(label);
    entries.push_back(label);
    if ((int)entries.size() - 1 != action.entry) return false;
    action.entry = -1;
    return true;
}

void endCombo() {}

bool checkbox(const char* label, bool* on) {
    ImGui::Checkbox(label, on);
    const bool enabled = !(GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled);
    boxes[rowLabel] = {*on, enabled};
    if (action.box != rowLabel) return false;
    expect(enabled, "the box can be ticked");
    action.box.clear();
    *on = !*on;
    return true;
}

float valueWidth() { return 200.0f; }

bool sliderInt(const char* label, int* value, int min, int max, const char* format, ImGuiSliderFlags, int, bool,
               const char*) {
    const bool own = !std::strcmp(label, "##hero-level");
    expect(rowLabel == "Level" && min == (own ? 0 : 1) && max == 99, "a level goes from 1 to 99, a hero's from the party's");
    int& next = own ? action.own : action.level;
    if (own) {
        char text[64];
        ImFormatString(text, sizeof text, format, *value);
        levels.own = *value;
        levels.ownText = text;
    } else {
        levels.slider = *value;
    }
    ImGui::InvisibleButton(label, ImVec2(100, 20)); // (something to hold)
    if (action.by && next >= 0) {
        ImGui::SetActiveID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        GImGui->ActiveIdSource = action.by == Action::MOUSE ? ImGuiInputSource_Mouse : ImGuiInputSource_Keyboard;
        GImGui->TempInputId = action.by == Action::TYPED ? ImGui::GetItemID() : 0;
    } else if (ImGui::IsItemActive()) ImGui::ClearActiveID();
    if (next < 0) return false;
    *value = std::exchange(next, -1);
    return true;
}
} // namespace skin

static Action entry(int i) {
    Action a;
    a.entry = i;
    return a;
}
static Action box(const char* name) {
    Action a;
    a.box = name;
    return a;
}
static Action level(int v) {
    Action a;
    a.level = v;
    return a;
}
static Action held(int v) {
    Action a;
    a.level = v;
    a.by = Action::MOUSE;
    return a;
}
static Action from(int v) {
    Action a;
    a.from = v;
    return a;
}
static Action own(int v) {
    Action a;
    a.own = v;
    return a;
}
static Action shops(int v) {
    Action a;
    a.shops = v;
    return a;
}
static Action items(int v) {
    Action a;
    a.items = v;
    return a;
}

// The stand-in for the rows' table notices a row whose ID is gone before its table ends.
static void testTable() {
    ImGui::NewFrame();
    ImGui::Begin("Versus");
    ImGui::PushID("picker");
    menu::opt::row("Party");
    ImGui::PopID();
    menu::opt::plain();
    ImGui::End();
    ImGui::EndFrame();
    expect(std::exchange(tableCut, false), "a table cut off by its ID is noticed");
}

// Without a single save: the entry, its first party, and what the boxes, the level, the equipment and the items change.
static void testChoosing() {
    XgPartyRecord out, before;
    std::memset(&before, 0xa5, sizeof before);
    out = before;
    expect(!draw(1, out) && !std::memcmp(&out, &before, sizeof out), "nothing is chosen at first");
    expect(rowOrder == std::vector<std::string>{"Player 1's party"} && entries == std::vector<std::string>{heroesEntry},
           "the list has the heroes without a save");
    expect(preview == "Choose a party" && says("Player 1's party", "No saves of this game") &&
               says("Player 1's party", "Ready-made heroes need no save."),
           "and the row says that they need none");
    expect(makes == 0 && settings.empty(), "nothing is made or kept yet");

    expect(draw(1, out, entry(0)) && partyIs(out, 0, 1, 2, 50) && asked.items == XG_HERO_ITEMS_FEW &&
               asked.shops == XG_HERO_STORY && makes == 1,
           "choosing the entry gives the first party at once");
    expect(settings["arena_heroes_p1"] == "1 50 1 0 1 2 0", "and is kept");
    out = before;
    expect(draw(1, out) && partyIs(out, 0, 1, 2, 50) && makes == 1, "the next frame gives it again without making it");
    expect(preview == heroesEntry && !says("Player 1's party", "No saves") &&
               says("Player 1's party", "No memory card save is needed."),
           "the row tells about the heroes, no more about saves");
    expect(rowOrder.size() == 15 && rowOrder[1] == "Fei" && rowOrder[11] == "Emeralda (adult)" &&
               rowOrder[12] == "Level" && rowOrder[13] == "Equipment" && rowOrder[14] == "Items",
           "eleven characters, the level, the equipment, the items, in this order");
    for (const auto& [name, b] : boxes) {
        const bool in = name == "Fei" || name == "Elly" || name == "Citan";
        expect(b.on == in && b.enabled == in, "the fourth box is off, the three ticked ones are not");
    }
    expect(says("Fei", "Fei: level 50, HP 500, EP 50") && says("Elly", "In this order: Fei / Elly / Citan."),
           "a ticked box tells the hero's numbers and the order");
    const char* const full = "The party is full. Take somebody out to choose another.";
    expect(says("Bart", full) && says("Citan (sword)", "Citan is already in the party.") && !says("Citan (sword)", full),
           "a box that is off says why");
    expect(says("Fei", full) && says("Citan", full), "and the ticked ones say why the others are off");

    expect(draw(1, out, box("Elly")) && partyIs(out, 0, 2, none, 50) && makes == 2, "a hero leaves");
    draw(1, out);
    expect(boxes["Bart"].enabled && says("Bart", "Adds Bart to the party.") && !boxes["Citan (sword)"].enabled &&
               boxes["Emeralda"].enabled && boxes["Emeralda (adult)"].enabled,
           "with room again only the other Citan is off");
    expect(!says("Fei", full) && !says("Bart", full), "and nobody says that the party is full");
    expect(draw(1, out, box("Emeralda (adult)")) && partyIs(out, 0, 2, 10, 50) && makes == 3,
           "the order of ticking is the party's");
    expect(draw(1, out, box("Citan")) && partyIs(out, 0, 10, none, 50), "the ones after a gap move up");
    draw(1, out);
    expect(boxes["Citan (sword)"].enabled && !boxes["Emeralda"].enabled &&
               says("Emeralda", "Emeralda (adult) is already in the party."),
           "the forms exclude each other both ways");

    makes = settingWrites = 0;
    expect(draw(1, out, level(73)) && partyIs(out, 0, 10, none, 73) && makes == 1, "a new level makes the party once");
    for (int i = 0; i < 5; ++i) expect(draw(1, out) && makes == 1, "and not in every frame");
    expect(levels.slider == 73 && says("Fei", "level 73, HP 730, EP 73") && settings["arena_heroes_p1"] == "1 73 1 0 10 255 0",
           "it is shown and kept");
    expect(draw(1, out, items(2)) && makes == 2 && asked.items == XG_HERO_ITEMS_PLENTY, "so do other items");
    draw(1, out);
    expect(itemsShown == 2 && makes == 2 && settingWrites == 2, "written once for each change");
    expect(draw(1, out, shops(1)) && makes == 3 && asked.shops == XG_HERO_STRONGER, "and other equipment");
    draw(1, out);
    expect(shopsShown == 1 && makes == 3 && settings["arena_heroes_p1"] == "1 73 2 0 10 255 1", "shown and kept alike");
    expect(draw(1, out, shops(0)) && makes == 4 && asked.shops == XG_HERO_STORY, "and back");
    expect(!asked.levels[0] && !asked.levels[1] && !asked.levels[2] && asked.levelFrom == XG_HERO_LEVEL_SET,
           "nobody has a level of their own");

    out = before;
    draw(1, out, box("Fei"));
    out = before;
    expect(!draw(1, out, box("Emeralda (adult)")) && !std::memcmp(&out, &before, sizeof out) && makes == 5,
           "nobody is no party, and is not made");
    draw(1, out);
    expect(warning.find("Choose one to three different") == std::string::npos &&
               says("Fei", "Choose one to three characters; the first leads."),
           "the boxes ask for somebody, without a warning");
    draw(1, out, box("Rico"));
}

// A save's party and the heroes, side by side in one picker.
static void testBesideSaves() {
    XgPartyRecord out;
    saves = 2;
    leavePage();
    makes = 0;
    expect(draw(1, out) && partyIs(out, 5, none, none, 73) && makes == 1, "back on the page the heroes are still chosen");
    expect(entries.size() == 3 && entries[0] == heroesEntry && entries[1].find("No.01") != std::string::npos,
           "the saves follow the heroes");

    expect(draw(1, out, entry(1)) && out.m0_format == SavePattern && partyIs(out, 1, none, none, SavePattern),
           "a save gives its own party");
    expect(settings["arena_heroes_p1"] == "0 73 2 5 255 255 0", "that a save is chosen is kept, and the heroes with it");
    expect(draw(1, out, box("Fei")) && out.m4_members[1] == 0 && boxes["Bart"].enabled == false && levels.slider < 0,
           "its members are picked as before, without a level");
    expect(draw(1, out, entry(0)) && partyIs(out, 5, none, none, 73), "the heroes come back as they were");
    expect(draw(1, out, box("Maria")) && partyIs(out, 5, 8, none, 73), "and can be changed");
    expect(draw(1, out, entry(1)) && out.m0_format == SavePattern && out.m4_members[0] == 1 && out.m4_members[1] == 0,
           "the save's members too");
    expect(draw(1, out, entry(2)) && out.m4_members[0] == 1 && out.m4_members[1] == none,
           "another save starts with its own party");
    expect(draw(1, out, entry(0)) && partyIs(out, 5, 8, none, 73), "which leaves the heroes alone");
}

// Three pickers, three choices.
static void testApart() {
    XgPartyRecord out;
    const std::string first = settings["arena_heroes_p1"];
    expect(!draw(2, out) && preview == "Choose a party" && says("Player 2's party", "Choose a save") &&
               says("Player 2's party", "Ready-made heroes need no save."),
           "player 2 has chosen nothing");
    expect(draw(2, out, entry(0)) && partyIs(out, 0, 1, 2, 50) && draw(2, out, level(12)) && partyIs(out, 0, 1, 2, 12),
           "player 2 has heroes of their own");
    expect(settings["arena_heroes_p2"] == "1 12 1 0 1 2 0" && settings["arena_heroes_p1"] == first,
           "in a setting of their own");

    settings["arena_heroes_online"] = "1 99 2 9 8 255 0"; // from the last time
    expect(draw(0, out) && partyIs(out, 9, 8, none, 99) && preview == heroesEntry && rowOrder[0] == "Party",
           "the heroes of the last time are there again at the first look");
    expect(draw(1, out) && partyIs(out, 5, 8, none, 73) && draw(2, out) && partyIs(out, 0, 1, 2, 12),
           "the others keep theirs");
}

static void testRefused() {
    XgPartyRecord out, before;
    leavePage();
    std::memset(&before, 0xa5, sizeof before);
    out = before;
    refusal = XG_PARTY_BAD_SAVE;
    expect(!draw(1, out) && !std::memcmp(&out, &before, sizeof out) && warns("The heroes could not be read from the disc."),
           "heroes the disc does not give are no party, and the page says so");
    expect(entries[0] == heroesEntry && preview == heroesEntry && boxes["Rico"].enabled && !says("Rico", "HP") &&
               says("Rico", "In this order: Rico / Maria."),
           "the entry and its boxes stay");
    expect(draw(1, out, entry(1)) && out.m0_format == SavePattern && !warns("disc"), "a save works as before");
    refusal = XG_PARTY_BAD_HP;
    expect(!draw(1, out, entry(0)) && warns("Maria's HP is outside the game's range"),
           "another refusal has its own words, with the member's name");
    refusal = XG_PARTY_BAD_ITEMS;
    leavePage();
    expect(!draw(1, out) && !warns("save"), "none of them names a save");
    refusal = XG_PARTY_OK;
    leavePage();
    expect(draw(1, out) && partyIs(out, 5, 8, none, 73) && !warns("disc"), "read again, they are back");
}

// The party follows the level's slider; the settings' file is written when it is let go.
static void testLevelHeld() {
    XgPartyRecord out;
    makes = settingWrites = fileWrites = 0;
    expect(draw(1, out, held(60)) && partyIs(out, 5, 8, none, 60), "the party follows the slider");
    expect(draw(1, out, held(61)) && partyIs(out, 5, 8, none, 61), "with every step");
    expect(makes == 2 && settingWrites == 2 && fileWrites == 0 && settings["arena_heroes_p1"] == "1 61 2 5 8 255 0",
           "so does its setting, but not the file");
    expect(draw(1, out) && fileWrites == 1, "let go, the file is written");
    expect(draw(1, out) && fileWrites == 1 && makes == 2 && settingWrites == 2, "once");
    draw(1, out, held(70));
    expect(draw(1, out, level(71)) && fileWrites == 2 && settings["arena_heroes_p1"] == "1 71 2 5 8 255 0",
           "a number typed in goes with it");
    expect(draw(1, out, level(72)) && draw(1, out, level(73)) && fileWrites == 4,
           "a step without holding it is written at once");
    draw(1, out, box("Maria"));
    draw(1, out, box("Maria"));
    draw(1, out, items(1));
    draw(1, out, items(2));
    draw(1, out, shops(2));
    draw(1, out, shops(0));
    expect(fileWrites == 10 && partyIs(out, 5, 8, none, 73), "and so is everything else");
}

// The boss gauntlet's picker: a save's block or the heroes, a choice of its own.
static void testGauntlet() {
    const auto pick = [](Action next = {}) { return frame(next, [] { return menu::gauntletPartyPicker(); }); };
    menu::GauntletParty party = pick();
    expect(!party.choosingHeroes && !party.save && !party.heroes && !party.loadout && entries.size() == 3 &&
               rowOrder[0] == "Party",
           "the gauntlet starts with nothing chosen");
    makes = 0;
    party = pick(entry(0));
    expect(party.choosingHeroes && !party.save && party.heroes && partyIs(*party.heroes, 0, 1, 2, 50) &&
               party.loadout->party.level == 50 && party.loadout->items == XG_HERO_ITEMS_FEW && makes == 1,
           "the heroes come with what they were made of");
    party = pick(level(31));
    expect(partyIs(*party.heroes, 0, 1, 2, 31) && party.loadout->party.level == 31, "with their level");
    expect(settings["arena_heroes_gauntlet"] == "1 31 1 0 1 2 0" && settings["arena_heroes_p2"] == "1 12 1 0 1 2 0",
           "kept apart from the players'");
    const int packed = packs;
    party = pick(entry(2));
    expect(!party.choosingHeroes && party.save && party.save[0] == SavePattern && !party.heroes && !party.loadout &&
               boxes.empty() && packs == packed,
           "a save gives its block, whole");
    refusal = XG_PARTY_BAD_SAVE;
    party = pick(entry(0));
    expect(party.choosingHeroes && !party.save && !party.heroes && !party.loadout,
           "refused heroes keep the chapter choice but give no party to launch");
    refusal = XG_PARTY_OK;
}

// Set the open bit of a hero's real ImGui header in a player's picker, 0: the gauntlet's.
static void header(int id, bool open, int player = 2) {
    frame({}, [&] {
        ImGui::PushID(player ? "arenasaves" : "gauntletparty");
        if (player) ImGui::PushID(player);
        ImGui::PushID(id);
        ImGui::GetStateStorage()->SetInt(ImGui::GetID("###hero"), open);
        ImGui::PopID();
        if (player) ImGui::PopID();
        ImGui::PopID();
        return 0;
    });
}

static Action equip(const char* row, int choice) {
    Action a;
    a.equipment = row;
    a.choice = choice;
    return a;
}

// The game's own menu gave hero `at` of player two, whose party was made last, something else to wear.
static void wear(int at, int place, int thing) {
    std::copy(asked.hand, asked.hand + XG_PARTY_MEMBERS, worn);
    worn[at].place[place] = static_cast<uint16_t>(thing);
    wornNew = true;
    uiHeroMenuBack();
    menu::heroPageOpened();
    gameMenu.target.clear();
}

static void testEquipment() {
    XgPartyRecord out;
    expect(draw(2, out) && warns("Fei: level and equipment") && warns("Elly: level and equipment") &&
               warns("Citan: level and equipment") && !warns("Bart: level") && shown.empty() && !lists && !fittings,
           "only the three selected heroes, closed, no lists yet");
    header(1, true);
    expect(draw(2, out) && !resetEnabled && shown["Weapon"] == "Starter (Power 7)" &&
               shown["Frame"] == "Light frame (HP 400)" && shown["Engine"] == "Engine 5 (Output 6, Fuel 5000)" &&
               shown["Accessory 1"] == "None" && shown["Gear part 3"] == "None" && !shown.count("Rounds"),
           "the open header tells what they wear, with numbers and empty places");
    expect(offers.size() == 1 && offers.count("Gear"), "only the Gear is chosen on the page");
    const int oldLists = lists, oldFittings = fittings;
    makes = settingWrites = 0;
    for (int i = 0; i < 4; ++i) draw(2, out);
    expect(lists == oldLists && fittings == oldFittings && !makes, "an open header reuses its lists");
    wear(1, XG_HERO_WEAPON, XG_HERO_THING(12));
    expect(draw(2, out) && makes == 1 && !settingWrites && out.m10_characters[1][1] == XG_HERO_THING(12),
           "what the game's own menu changed is in the record once");
    expect(draw(2, out) && resetEnabled && makes == 1 && shown["Weapon"] == "Weapon 12 (Power 80), changed",
           "the kept weapon and the reset button");
    expect(draw(2, out, level(61)) && out.m10_characters[1][1] == XG_HERO_THING(12) && makes == 2,
           "a new level keeps the weapon");
    wear(1, XG_HERO_FRAME, XG_HERO_THING(3));
    expect(draw(2, out) && asked.hand[1].place[XG_HERO_FRAME] && shown["Frame"] == "Frame 3 (HP 500), changed",
           "the frame is kept beside it, by its number without a name");
    wear(1, XG_HERO_RING, XG_HERO_THING(8));
    expect(draw(2, out) && shown["Accessory 3"] == "Accessory 2 8 (Defence 9), changed",
           "an accessory in another one's place has its number too");
    expect(draw(2, out, equip("Gear", XG_HERO_THING(10))) && !asked.hand[1].place[XG_HERO_FRAME],
           "a new Gear clears the frame before making the record");
    expect(draw(2, out, box("Fei")) && out.m10_characters[0][1] == XG_HERO_THING(12) && !warns("Fei: level") &&
               shown["Weapon"] == "Weapon 12 (Power 80), changed" && shown["Frame"] == "Light frame (HP 400)",
           "the header and its rows follow their hero");
    Action reset;
    reset.reset = true;
    makes = settingWrites = 0;
    expect(draw(2, out, reset) && makes == 1 && settingWrites == 1 && !out.m10_characters[0][1] &&
               !asked.hand[0].place[XG_HERO_GEAR], "one reset restores every place at once");
    expect(draw(2, out) && !resetEnabled && shown["Weapon"] == "Weapon 12 (Power 80)" && makes == 1,
           "the new level's weapon");
    header(1, false);
    draw(2, out, box("Billy"));
    header(4, true);
    expect(draw(2, out) && shown["Hand gun"] == "Hand gun 12" && shown.count("Shotgun rounds") && !shown.count("Gear weapon"),
           "a hand gun has no power of its own, and what a Gear has no place for has no row");
    expect(offers["Gear"] == std::vector<std::string>{"Fitting (Twin)", "Twin", "Twin (2)"},
           "Gears of the same name are told apart in the list");
    draw(2, out, equip("Gear", XG_HERO_THING(13)));
    wear(2, XG_HERO_WEAPON, XG_HERO_THING(1));
    draw(2, out);
    wear(2, XG_HERO_ROUNDS, XG_HERO_THING(51));
    expect(draw(2, out) && shown["Hand gun"] == "Starter, changed" && shown["Rounds"] == "Rounds 51 (Power 6), changed",
           "the hand gun and its rounds");
}

// One hero at a level of their own: player two's Elly, Citan and Billy at 61, Billy's rows open.
static void testOwnLevel() {
    XgPartyRecord out;
    const auto at = [&](int k) { return static_cast<int>(out.m10_characters[k][0]); };
    Action reset, same;
    reset.reset = same.same = true;
    draw(2, out, reset);
    makes = settingWrites = 0;
    expect(draw(2, out) && levels.slider == 61 && levels.own == 0 && levels.ownText == "As the party (61)" &&
               shown["Hand gun"] == "Hand gun 12" && !levels.same && levels.sources.empty(),
           "the hero's slider stands at the party's level, and without another party there is no list");
    expect(draw(2, out, own(30)) && at(0) == 61 && at(1) == 61 && at(2) == 30 && makes == 1 && settingWrites == 1,
           "a level for one hero leaves the others at the party's");
    expect(draw(2, out) && makes == 1 && levels.slider == 61 && levels.ownText == "30" && levels.same &&
               warns("Billy: level 30 and equipment") && warns("Elly: level and equipment") &&
               says("Billy", "Billy: level 30, HP 300, EP 30") && says("Elly", "Elly: level 61, HP 610, EP 61"),
           "its header and the boxes tell it, and there is a way back");
    expect(shown["Hand gun"] == "Starter" && settings["arena_heroes_p2"] == "1 61 1 1 2 4 0 from 0 own 0 0 30",
           "the equipment fits that level, and it is kept");
    expect(draw(2, out, level(70)) && at(0) == 70 && at(1) == 70 && at(2) == 30, "the party's level passes it by");
    expect(draw(2, out, box("Elly")) && out.m4_members[1] == 4 && at(0) == 70 && at(1) == 30 && !asked.levels[2],
           "it moves with its hero");
    const auto heldOwn = [](int level, decltype(Action::by) by) {
        Action a = own(level);
        a.by = by;
        return a;
    };
    fileWrites = 0;
    expect(draw(2, out, heldOwn(40, Action::MOUSE)) && at(1) == 40 && !fileWrites && draw(2, out) && fileWrites == 1,
           "the file waits for this slider too");
    expect(draw(2, out, own(0)) && at(1) == 70 && draw(2, out) && !levels.same, "at the left end it is the party's again");

    const auto shows = [&](Action next, const char* text) {
        return draw(2, out, next) && draw(2, out) && levels.ownText == text;
    };
    draw(2, out, own(1));
    const float line = scrolled;
    expect(line > 0 && draw(2, out) && levels.same && !scrolled,
           "the page scrolls with the button that comes above, so that the slider stays where it is");
    expect(levels.ownText == "70", "a step to the right from there goes to the party's level, not to 1");
    expect(draw(2, out, own(69)) && scrolled == -line && draw(2, out) && !levels.same &&
               levels.ownText == "As the party (70)",
           "and one straight back returns");
    expect(shows(own(1), "70") && shows(own(71), "71") && shows(own(70), "70") && shows(own(69), "69"),
           "after another step it goes on to the levels below");
    draw(2, out, own(0));
    expect(shows(heldOwn(1, Action::KEYS), "70") && shows(heldOwn(69, Action::KEYS), "As the party (70)"),
           "with the slider held by the keyboard too");
    expect(shows(heldOwn(1, Action::MOUSE), "1") && draw(2, out, own(0)) && shows(heldOwn(1, Action::TYPED), "1"),
           "a drag or a number typed in can be 1");
    draw(2, out, own(0));
    draw(2, out, own(1));
    draw(2, out, level(72));
    expect(shows(own(69), "69") && at(0) == 72, "when the party has moved on, 70 was the hero's own");
    draw(2, out, own(0));
    draw(2, out, level(70));
    draw(2, out, own(99));
    makes = settingWrites = 0;
    expect(draw(2, out, same) && at(0) == 70 && at(1) == 70 && makes == 1 && settingWrites == 1,
           "one button gives everybody the party's level");
    expect(draw(2, out) && !levels.same && settings["arena_heroes_p2"] == "1 70 1 2 4 255 0", "and goes");
}

// Both players' pickers on one page; player `who` takes the action.
static bool pair(XgPartyRecord (&r)[2], Levels (&seen)[2], int who = 1, Action next = {}) {
    return frame({}, [&] {
        bool ok = true;
        for (int p = 0; p < 2; ++p) {
            levels = {};
            if (p + 1 == who) action = next;
            ok = menu::arenaSavesPanel(p + 1, &r[p], false, true) && ok;
            seen[p] = levels;
        }
        return ok;
    });
}

// Heroes at the level of the other side: player one's Rico and Maria at 73, player two's Citan and Billy at 70.
static void testOtherSide() {
    XgPartyRecord r[2], out;
    Levels seen[2];
    const auto at = [&](int player, int k) { return static_cast<int>(r[player - 1].m10_characters[k][0]); };
    const std::vector<std::string> sources = {"Set by hand", "As the other side"};
    expect(pair(r, seen) && at(1, 0) == 73 && at(2, 0) == 70, "each party at its own level at first");
    for (const Levels& l : seen) {
        expect(l.sources == sources && l.source == 0 && l.slider > 0 && l.value.empty() && l.note.empty(),
               "set by hand, with the other side to choose");
    }
    makes = settingWrites = 0;
    expect(pair(r, seen, 2, from(1)) && at(1, 0) == 73 && at(2, 0) == 73 && at(2, 1) == 73 && makes == 1 &&
               settings["arena_heroes_p2"] == "1 70 1 2 4 255 0 from 1 own 0 0 0" && settingWrites == 1,
           "player 2 takes player 1's level, and keeps the number set by hand");
    expect(pair(r, seen) && seen[1].source == 1 && seen[1].slider < 0 && seen[1].value == "level 73" &&
               seen[1].note.empty() && seen[0].slider == 73 && makes == 1,
           "the page tells the level in the slider's place, and nothing is made again");
    expect(pair(r, seen, 1, level(31)) && at(1, 0) == 31 && at(2, 0) == 31 && seen[1].value == "level 31" && makes == 3 &&
               settingWrites == 2,
           "another level over there is this side's in the same frame, and no change to its setting");

    header(8, true, 1);
    header(2, true);
    expect(pair(r, seen, 1, own(32)) && at(1, 1) == 32 && at(2, 0) == 32 && at(2, 1) == 32,
           "a hero's own level counts in the average, a half rounded up");
    expect(pair(r, seen) && seen[1].ownText == "As the party (32)", "which each hero's slider shows");
    expect(pair(r, seen, 2, own(90)) && at(2, 0) == 90 && at(2, 1) == 32, "a hero with a level of their own keeps it");
    pair(r, seen, 2, own(0));

    wear(0, XG_HERO_CLOTHES, XG_HERO_THING(5));
    pair(r, seen);
    expect(asked.hand[0].place[XG_HERO_CLOTHES] == XG_HERO_THING(5), "clothes by hand");
    settingWrites = 0;
    expect(pair(r, seen, 1, entry(1)) && r[0].m0_format == SavePattern && at(2, 0) == SavePattern && settingWrites == 1 &&
               !asked.hand[0].place[XG_HERO_CLOTHES],
           "a save's party counts as well; what does not fit its level stays out");
    expect(pair(r, seen, 1, entry(0)) && at(2, 0) == 32 && asked.hand[0].place[XG_HERO_CLOTHES] == XG_HERO_THING(5),
           "and comes back with the other level");
    pair(r, seen, 1, entry(1));
    pair(r, seen, 2, items(0));
    expect(pair(r, seen, 1, entry(0)) && at(2, 0) == 32 && !asked.hand[0].place[XG_HERO_CLOTHES],
           "until something is changed on this side: then what it shows is what it keeps");

    pair(r, seen, 1, box("Rico"));
    expect(!pair(r, seen, 1, box("Maria")) && at(2, 0) == 70 && seen[1].slider == 70 && seen[1].value.empty() &&
               seen[1].note.find("The other side has no party yet") == 0,
           "with nobody over there the number set by hand counts, and the page says so");
    expect(!pair(r, seen, 2, level(44)) && at(2, 0) == 44, "and can be set");
    expect(pair(r, seen, 1, box("Rico")) && at(1, 0) == 31 && at(2, 0) == 31 && seen[1].note.empty(),
           "until there is somebody");
    refusal = XG_PARTY_BAD_HP;
    leavePage();
    expect(!pair(r, seen) && seen[1].note.find("The other side has no party yet") == 0, "a refused party is none");
    refusal = XG_PARTY_OK;
    leavePage();

    expect(pair(r, seen, 1, from(1)) && at(1, 0) == 31 && at(2, 0) == 31 && seen[0].slider == 31 && seen[1].slider < 0 &&
               seen[1].value == "level 31",
           "each follows the other: player 1's number counts for both, and only they can set it");
    for (const Levels& l : seen) expect(l.note.find("Each side follows the other") == 0, "the page says why");
    expect(pair(r, seen, 1, level(55)) && at(1, 0) == 55 && at(2, 0) == 55, "it is the level of both");
    pair(r, seen, 2, from(0));
    expect(pair(r, seen) && at(2, 0) == 44 && at(1, 0) == 44 && seen[0].value == "level 44" && seen[0].note.empty(),
           "player 2's by hand again, player 1 takes it");
    pair(r, seen, 2, own(91));
    leavePage();
    expect(pair(r, seen) && at(1, 0) == 68, "back on the page player 1 has the level at once, before player 2's rows");

    expect(draw(1, out) && partyIs(out, 5, none, none, 55) && levels.sources.empty() && levels.slider == 55 &&
               levels.note.empty(),
           "on a page without another party it is the number set by hand");
    expect(settings["arena_heroes_p1"] == "1 55 2 5 255 255 0 from 1 own 0 0 0" && pair(r, seen) && at(1, 0) == 68,
           "and the choice stays for the others");
}

// "Change equipment" opens the game's own menu with the heroes; afterwards the page is as it was left, with what was
// changed there.
static void testGameMenu() {
    XgPartyRecord out;
    Action press;
    press.menu = XG_HERO_MENU_EQUIP;
    leavePage();
    draw(1, out, level(55));
    settings.erase("arena_heroes_p1"); // (never changed by anybody: only the default)
    gameMenu.open = {"local-party", "Party vs party"};
    expect(draw(1, out) && gameMenu.enabled[0] && gameMenu.enabled[1] && gameMenu.focused < 0 && !menu::heroPageLeft() &&
               !gameMenu.asked && says("", "What you change on its Equip and Gear pages stays with them."),
           "the heroes' part has the buttons and names the pages whose changes stay");
    expect(draw(1, out, press) && gameMenu.asked == 1 && gameMenu.which == XG_HERO_MENU_EQUIP &&
               gameMenu.setting == "arena_heroes_p1" && gameMenu.heroes.party.level == 55 &&
               gameMenu.heroes.party.members[0] == out.m4_members[0],
           "the first asks for the menu with the picker's heroes");
    expect(settings["arena_heroes_p1"].find("1 55") == 0, "the setting has them before that");
    expect(menu::heroPageLeft() && !menu::heroPageLeft(), "the page closes once");

    settings["arena_heroes_p1"].replace(0, 4, "1 56"); // (the stand-in's text has no equipment)
    gameMenu.open = {};
    expect(gameMenu.target.empty(), "nothing opens while the menu is open");
    gameMenu.refused = "Return to your game first.";
    expect(draw(1, out) && !gameMenu.enabled[0] && gameMenu.focused < 0, "the page can be looked at from there");
    gameMenu.refused = nullptr;
    leavePage();
    uiHeroMenuBack();
    expect(gameMenu.target == "versus-battle", "back in the player's game the page is asked for again");
    menu::heroPageOpened();
    expect(gameMenu.open.id == "local-party" && gameMenu.open.label == "Party vs party", "with its own list open");
    expect(draw(1, out) && out.m10_characters[0][0] == 56 && levels.slider == 56, "the heroes are read again");
    draw(1, out);
    expect(draw(1, out) && gameMenu.focused == XG_HERO_MENU_EQUIP, "the cursor is on the button");
    gameMenu.open = {"formation", "Enemy battle"};
    menu::heroPageOpened();
    expect(gameMenu.open.id == "formation", "opened by the player, the Extras are left alone");
    press.menu = XG_HERO_MENU_GEARS;
    expect(draw(1, out, press) && gameMenu.asked == 2 && gameMenu.which == XG_HERO_MENU_GEARS && menu::heroPageLeft(),
           "the second asks for the Gear shop");
    uiHeroMenuBack();
    menu::heroPageOpened();
    draw(1, out);
    draw(1, out);
    expect(draw(1, out) && gameMenu.focused == XG_HERO_MENU_GEARS, "and has the cursor afterwards");

    gameMenu.refused = "A match is on.";
    expect(draw(1, out) && !gameMenu.enabled[0] && !gameMenu.enabled[1] && levels.note.find("A match is on.") != std::string::npos,
           "off while a match is on, with the reason");
    gameMenu.refused = nullptr;
    refusal = XG_PARTY_BAD_HP;
    leavePage();
    expect(!draw(1, out) && !gameMenu.enabled[0] && !gameMenu.enabled[1], "off without a party");
    refusal = XG_PARTY_OK;
    leavePage();

    gameMenu.open = {};
    press.menu = XG_HERO_MENU_EQUIP;
    frame(press, [] { return menu::gauntletPartyPicker(nullptr); });
    expect(gameMenu.asked == 3 && gameMenu.setting == "arena_heroes_gauntlet" && menu::heroPageLeft(), "the gauntlet's too");
    uiHeroMenuBack();
    menu::heroPageOpened();
    expect(gameMenu.target == "boss-gauntlet" && gameMenu.open.id.empty(), "with its own page");

    // Party vs party: removing player 2's last member leaves an empty draft that survives player 1's equipment menu.
    XgPartyRecord r[2];
    Levels seen[2];
    expect(draw(2, out, level(99)) && draw(2, out, items(2)) && draw(2, out, box("Citan")),
           "player 2 sets level 99, Plenty and keeps one hero");
    expect(!draw(2, out, box("Billy")), "removing player 2's last member leaves no party");
    expect(settings["arena_heroes_p2"].find("255 255 255") == std::string::npos,
           "the empty draft does not overwrite player 2's setting");
    expect(!draw(2, out, level(98)) && settings["arena_heroes_p2"].find("1 99 2") == 0,
           "changing level while empty stays a draft");
    expect(draw(2, out, entry(1)) && out.m0_format == SavePattern &&
               settings["arena_heroes_p2"] == "0 99 2 4 255 255 0",
           "choosing a save while empty records not-chosen and keeps the last party");
    expect(!draw(2, out, entry(0)) && settings["arena_heroes_p2"] == "1 99 2 4 255 255 0" && !draw(2, out) &&
               preview == heroesEntry && levels.slider == 98 && itemsShown == 2 &&
               !boxes["Fei"].on && !boxes["Elly"].on && !boxes["Citan"].on,
           "choosing Ready-made heroes again records chosen, keeps the last party and keeps the empty draft");
    press.menu = XG_HERO_MENU_EQUIP;
    expect(draw(1, out, press) && gameMenu.setting == "arena_heroes_p1" && menu::heroPageLeft(),
           "player 1 opens Change equipment while player 2 has an empty draft");
    settings["arena_heroes_p1"].replace(0, 4, "1 57");
    leavePage();
    uiHeroMenuBack();
    menu::heroPageOpened();
    expect(!pair(r, seen) && r[0].m10_characters[0][0] == 57 && seen[0].slider == 57,
           "player 1 reloads its setting on return");
    expect(!draw(2, out) && preview == heroesEntry && levels.slider == 98 && itemsShown == 2 &&
               !boxes["Fei"].on && !boxes["Elly"].on && !boxes["Citan"].on,
           "player 2 keeps its empty draft without reloading or reverting");
    expect(draw(2, out, box("Bart")) && partyIs(out, 3, none, none, 98) && asked.items == XG_HERO_ITEMS_PLENTY &&
               settings["arena_heroes_p2"] == "1 98 2 3 255 255 0",
           "picking a replacement keeps the draft's level and items and saves it");
}

// The boss gauntlet's page says what stands in the slider's place while the bosses give the level.
static void testBoss() {
    const auto pick = [](const char* bossLevels, Action next = {}) {
        return frame(next, [&] { return menu::gauntletPartyPicker(bossLevels); });
    };
    const char* const all = "level 7 to 75";
    menu::GauntletParty party = pick(all);
    expect(levels.sources == std::vector<std::string>{"Set by hand", "Fits the boss"} && levels.source == 0 &&
               levels.slider == 31 && party.loadout->levelFrom == XG_HERO_LEVEL_SET,
           "the page with bosses offers their level");
    party = pick(all, from(1));
    expect(party.heroes && party.loadout->levelFrom == XG_HERO_LEVEL_BOSS && party.loadout->party.level == 31 &&
               settings["arena_heroes_gauntlet"] == "1 31 1 0 1 2 0 from 2 own 0 0 0",
           "chosen, the loadout says so");
    header(1, true, 0);
    party = pick(all);
    expect(levels.slider < 0 && levels.value == all && levels.note.empty() && !says("Fei", "HP") &&
               says("Fei", "In this order") && levels.ownText == "As the party" && shown["Weapon"] == "Fitting",
           "nothing on the page tells a level that nobody knows yet");
    party = pick(all, own(62));
    party = pick(all);
    expect(says("Elly", "Elly: level 62, HP 620, EP 62") && !says("Fei", "HP") && shown["Weapon"] == "Weapon 12 (Power 80)" &&
               party.loadout->levels[1] == 62,
           "but the level of a hero's own");
    pick("");
    expect(levels.value.empty() && levels.slider < 0 && levels.source == 1, "the text may be missing");
    party = pick(nullptr);
    expect(levels.sources.empty() && levels.slider == 31 && party.loadout->levelFrom == XG_HERO_LEVEL_SET &&
               says("Fei", "level 31"),
           "where the page doesn't offer it, the number set by hand counts");
}

// The host of an online party vs party: the other side's party comes with the connection.
static void testOnline() {
    XgPartyRecord out;
    const auto online = [&](bool host, Action next = {}) {
        return frame(next, [&] { return menu::arenaSavesPanel(0, &out, false, host); });
    };
    leavePage();
    online(true, entry(0));
    online(true, level(40));
    const int cards = scans;
    expect(online(true) && levels.sources == std::vector<std::string>{"Set by hand", "As the other side"} &&
               levels.source == 0 && levels.slider == 40 && out.m10_characters[0][0] == 40 && !menu::arenaHostHeroes(),
           "the host's page offers the other side's level");
    expect(online(true, from(1)) && out.m10_characters[0][0] == 40 && scans == cards,
           "until somebody joins the record has the level set by hand, whatever the players of this machine have");
    const XgHeroLoadout* heroes = menu::arenaHostHeroes();
    expect(heroes && heroes->levelFrom == XG_HERO_LEVEL_OTHER_SIDE && heroes->party.level == 40 &&
               heroes->party.members[0] == out.m4_members[0],
           "the session gets what the heroes are made of");
    online(true);
    expect(levels.slider < 0 && levels.value == "when player 2 joins" && levels.note.empty() &&
               says("Citan (sword)", "In this order") && !says("Citan (sword)", "level"),
           "the page tells when their level is known, not a level");
    expect(online(false) && levels.sources.empty() && levels.slider == 40 && says("Citan (sword)", "level 40, HP 400") &&
               !menu::arenaHostHeroes(),
           "the player who joins sets it by hand");
    online(true, entry(1));
    expect(!menu::arenaHostHeroes(), "a save's party has its own levels");
}

int main() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1024, 768);
    expect(io.Fonts->Build(), "the headless font atlas builds");
    testTable();
    testChoosing();
    testBesideSaves();
    testApart();
    testRefused();
    testLevelHeld();
    testGauntlet();
    testEquipment();
    testOwnLevel();
    testOtherSide();
    testBoss();
    testOnline();
    testGameMenu();
    ImGui::DestroyContext();
    std::puts("ui_arena_heroestest: ok");
}
