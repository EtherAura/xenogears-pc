// The party pickers of the versus battles (arena_saves.h, xg-htn.35.143): the
// ready-made heroes (card/heroes.h) and the saves of this region on both
// memory cards (card/saves.h), a member picker for the one picked, and its
// party record made and checked (card/party.h), one browser for each player.
// Each save is copied when the cards are read, so what is packed is what was
// listed, whatever the game writes later.

#include "arena_saves.h"
#include "arena_members.h"
#include "arena_save_label.h"
#include "heropage.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h" // NavActivateId: a choice made with the keyboard or a gamepad
#include "l10n.h"
#include "member_names.h"
#include "menu.h"
#include "options.h"
#include "sfx.h"
#include "skin.h"

extern "C" {
#include "card/card.h"
#include "card/heroes.h"
#include "card/saves.h"
#include "system/settings.h"
}

extern "C" void pcArenaLog(const char* fmt, ...); // include/pc_arena.h: XG_ARENA_LOG=1

// The extras' story chapter names (none in a build without them).
extern "C" const char* xgStoryName(int progress) __attribute__((weak));

namespace menu {

namespace {

static_assert(std::size(memberNames) == CARD_SAVE_MEMBERS);

// What a refused party shows (party.h XG_PARTY_*), with the member's name for %s.
const char* const reasons[XG_PARTY_REASONS] = {
    "",
    N_("This save is not complete any more: read the memory cards again."),
    N_("The disc's text could not be read, and the members' names come from it."),
    N_("%s has not joined in this save."),
    N_("This party could not be made from the save."),
    N_("This save is of the other region's game."),
    N_("Choose one to three different members."),
    N_("%s's record is not one the game makes (its command loadout)."),
    N_("%s's Gear number is outside the game's range."),
    N_("Billy's loaded rounds are outside the game's range."),
    N_("%s's HP is outside the game's range (at most its maximum, a maximum of 1 to 999)."),
    N_("%s's EP is outside the game's range (at most its maximum, a maximum of up to 99)."),
    N_("%s's level is outside the game's range (1 to 99)."),
    N_("%s's AP per turn is outside the game's range (1 to 7)."),
    N_("%s's name has characters the game's names cannot have."),
    N_("The save's items are outside the game's ranges (1 to 99 of each)."),
    N_("The save's ammunition is outside the game's ranges (1 to 99 of each)."),
    N_("The rounds left in the save's ammunition are outside the game's range (0 to 100)."),
    N_("%s's experience to the next level is outside the game's range (1 or more)."),
};
static_assert(sizeof reasons / sizeof reasons[0] == XG_PARTY_REASONS, "a text for each reason");

struct Save {
    CardGameSave info;
    std::vector<uint8_t> block; // the 8 KB block as it was read
};

// Only an open header needs lists. Keep the ids and values, so names
// from the disc and translated labels can be shown in any language.
struct Equipment {
    int member = -1;
    int fitting[XG_HERO_PLACES];
    std::vector<XgHeroList> lists;
};

struct Browser {
    std::vector<Save> saves;
    int lastFrame = -10;              // the panel's last frame: shown again later, the cards are read again
    int selected = -1;                // in saves
    int picked[3] = {255, 255, 255};  // character ids in order, 255 after the last
    bool dirty = true;                // the record is to pack again
    int reason = XG_PARTY_BAD_MEMBERS;
    int reasonMember = -1;
    XgPartyRecord record;
    bool haveCodes = false;
    uint8_t codes[XG_PARTY_CODE_TABLE];
    // The ready-made heroes, beside the save's choices: neither changes the other's.
    unsigned heroesRead = 0;          // from the settings: once, and after the game's own menu (heroPageReturns() + 1)
    int heroesChosen = 0;             // the party is theirs, not a save's
    XgHeroLoadout heroes;             // as they were chosen
    XgHeroLoadout made;               // what the record is made of: the level they come to, and only what fits there
    XgHeroLevelFrom beside = XG_HERO_LEVEL_SET; // what the page offers beside a level set by hand (SET: nothing)
    const char* levelText = nullptr;  // where the level is known only when a battle starts: shown in the slider's place
    bool remote = false;              // online: the other side's party comes with the connection
    bool levelHeld = false;           // the slider of a level is being moved
    int menuPressed = -1;             // the button of the game's own menu (XG_HERO_MENU_*), else -1
    int firstStep = -1;               // the hero whose own level the last step took from the party's (ownLevelRow)
    const XgHeroTables* tables = nullptr;
    Equipment equipment[XG_PARTY_MEMBERS];
};
Browser browsers[7];      // local players 1 and 2, online, gauntlet, two roster item lists, host items
Browser* B = &browsers[0]; // the one being drawn

void readCards(Browser& b, bool partyRecord = true) {
    cardImagesInit();
    int card = -1, block = -1;
    std::vector<uint8_t> was;
    if (b.selected >= 0 && b.selected < (int)b.saves.size()) {
        card = b.saves[b.selected].info.card;
        block = b.saves[b.selected].info.block;
        was = b.saves[b.selected].block;
    }
    CardGameSave list[2 * CARD_BLOCKS];
    int n = cardGameSaves(list, 2 * CARD_BLOCKS, cardGameRegion());
    b.saves.clear();
    b.selected = -1;
    for (int i = 0; i < n; i++) {
        const uint8_t* data = cardGameSaveBlock(&list[i]);
        if (data == nullptr) continue;
        Save s;
        s.info = list[i];
        s.block.assign(data, data + CARD_BLOCK);
        if (s.info.card == card && s.info.block == block && s.block == was) b.selected = (int)b.saves.size();
        b.saves.push_back(std::move(s));
    }
    if (b.selected < 0) {
        for (int i = 0; i < 3; i++) b.picked[i] = 255; // that save is gone or changed
    }
    if (partyRecord && !b.haveCodes) b.haveCodes = xgPartyGameCodes(b.codes) != 0;
    b.dirty = true;
}

// Where each party picker's heroes are kept (system/arena.h).
struct HeroSetting {
    const char* key;
    const char* about;
};
const HeroSetting heroSettings[] = {
    {"arena_heroes_p1", "Versus battles: player 1's ready-made heroes: \"heroes\" while they are chosen, else \"save\"; "
                        "their level; their items (none, few, plenty); three characters (0-10, or - for nobody; 4:62 for one "
                        "with a level of their own); \"strong\" or \"best\" for other equipment than the story's; "
                        "\"other\" for the average level of the other side's party instead; \"hand\" and each hero's "
                        "equipment in menu order (- for fitting)"},
    {"arena_heroes_p2", "Versus battles: player 2's ready-made heroes, as arena_heroes_p1"},
    {"arena_heroes_online", "Versus battles: your ready-made heroes online, as arena_heroes_p1"},
    {"arena_heroes_gauntlet", "Boss gauntlet: your ready-made heroes, as arena_heroes_p1; \"boss\" for the level that "
                              "fits each boss"},
};

void readHeroes(Browser& b) {
    const int picker = int(&b - browsers);
    const unsigned now = heroPageReturns(picker) + 1;
    if (b.heroesRead == now) return;
    if (b.heroesRead) b.dirty = true;
    b.heroesRead = now;
    xgHeroTextRead(settingsGet(heroSettings[picker].key), &b.heroes, &b.heroesChosen);
}

// The setting follows every change; the file waits while the slider of a level is held (heroesPart).
// An empty party stays as an in-memory draft until a hero is picked, since xgHeroTextRead refuses it;
// switching between Ready-made heroes and a save still updates which one is chosen.
void keepHeroes(const Browser& b) {
    const HeroSetting& setting = heroSettings[&b - browsers];
    const XgHeroLoadout* toWrite = &b.heroes;
    XgHeroLoadout kept;
    if (arena_members::pickedCount(b.heroes.party.members) == 0) {
        int chosen = 0;
        xgHeroTextRead(settingsGet(setting.key), &kept, &chosen);
        if ((chosen != 0) == (b.heroesChosen != 0)) return;
        toWrite = &kept;
    }
    char text[XG_HERO_TEXT];
    xgHeroTextWrite(text, toWrite, b.heroesChosen);
    settingsDescribe(setting.key, setting.about);
    settingsSet(setting.key, text);
    if (!b.levelHeld) settingsSave();
}

// The level at which the story has the shops that equip a hero.
int shopLevel(const XgHeroLoadout& heroes, int at) {
    return xgHeroShopLevel(xgHeroLevelOf(&heroes, at), heroes.shops);
}

void settle(Browser& b);

// The heroes take the level of the party on the other side, or of each boss, where the page offers it.
bool follows(const Browser& b, XgHeroLevelFrom whom) {
    return b.heroesChosen && b.beside == whom && b.heroes.levelFrom == whom;
}

// Their level is known only when a battle starts: it is each boss's, or that of the player who joins.
bool levelLater(const Browser& b) {
    return follows(b, XG_HERO_LEVEL_BOSS) || (b.remote && follows(b, XG_HERO_LEVEL_OTHER_SIDE));
}

// The level of the heroes who have none of their own.
struct PartyLevel {
    int level;
    bool byHand;      // it is the number set by hand here
    const char* note; // why it counts, or player 1's does, though the heroes follow the other side
};

PartyLevel partyLevel(Browser& b) {
    const int set = b.heroes.party.level;
    if (levelLater(b)) return {set, false, nullptr}; // (until then the record has this one)
    if (!follows(b, XG_HERO_LEVEL_OTHER_SIDE)) return {set, true, nullptr};
    Browser& other = browsers[&b == &browsers[0] ? 1 : 0];
    if (follows(other, XG_HERO_LEVEL_OTHER_SIDE)) {
        return {browsers[0].heroes.party.level, &b == &browsers[0],
                N_("Each side follows the other: player 1's level counts for both.")};
    }
    settle(other);
    const int average = other.reason == XG_PARTY_OK ? xgHeroAverageLevel(&other.record) : 0;
    if (average) return {average, false, nullptr};
    return {set, true, N_("The other side has no party yet: the level set by hand counts.")};
}

// The party record of what is chosen.
void pack(Browser& b) {
    b.dirty = false;
    b.reasonMember = -1;
    if (b.heroesChosen) {
        b.made = b.heroes;
        b.made.party.level = partyLevel(b).level;
        if (b.made.levelFrom != b.beside) b.made.levelFrom = XG_HERO_LEVEL_SET;
    }
    const int(&picked)[XG_PARTY_MEMBERS] = b.heroesChosen ? b.heroes.party.members : b.picked;
    if ((!b.heroesChosen && (b.selected < 0 || b.selected >= (int)b.saves.size())) ||
        arena_members::pickedCount(picked) == 0) {
        b.reason = XG_PARTY_BAD_MEMBERS;
        return;
    }
    const uint8_t* codes = b.haveCodes ? b.codes : nullptr;
    XgPartyWhy why;
    if (b.heroesChosen) {
        b.tables = xgHeroGameTables();
        for (Equipment& lists : b.equipment) lists.member = -1;
        xgHeroRefitParty(b.tables, &b.made);
        b.reason = xgHeroMakeLoadout(&b.record, b.tables, &b.made, codes, &why);
    } else b.reason = xgPartyPack(&b.record, b.saves[b.selected].block.data(), picked, codes, &why);
    if (b.reason != XG_PARTY_OK) {
        b.reasonMember = arenaPartyReasonMember(picked, why.member);
        pcArenaLog("party vs party: the %s cannot be used: %s", b.heroesChosen ? "ready-made heroes" : "save's party",
                   why.text);
    }
}

// The record again when what is chosen changed, here or on the side that the heroes follow.
void settle(Browser& b) {
    if (b.dirty || (b.heroesChosen && partyLevel(b).level != b.made.party.level)) pack(b);
}

// "Into Solaris": the extras' chapter name, else the title's.
std::string placeOf(const CardGameSave& s) {
    const char* chapter = xgStoryName != nullptr ? xgStoryName(s.progress) : nullptr;
    return chapter != nullptr && chapter[0] != '\0' ? chapter : s.location;
}

} // namespace

std::string saveLabel(const CardGameSave& s, bool showTime) {
    char label[256];
    std::string place = placeOf(s);
    if (s.number > 0) {
        snprintf(label, sizeof label, tr("Slot %d, No.%02d: %s"), s.card + 1, s.number, place.c_str());
    } else {
        snprintf(label, sizeof label, tr("Slot %d: %s"), s.card + 1, place.c_str());
    }
    if (!showTime) return label;
    char time[32];
    unsigned minutes = s.playTime / 3600;
    snprintf(time, sizeof time, " (%u:%02u)", minutes / 60, minutes % 60);
    return std::string(label) + time;
}

namespace {

// The picker's list: the ready-made heroes, then the saves.
void partyList(bool* chosenByNav) {
    const char* heroes = tr("Ready-made heroes");
    std::string current = B->heroesChosen ? heroes
                          : B->selected < 0 ? tr("Choose a party") : saveLabel(B->saves[B->selected].info, true);
    if (!skin::beginCombo("##arenasavelist", current.c_str(), ImGuiComboFlags_HeightLarge)) return;
    auto choose = [](bool heroesChosen) {
        sfx::play(sfx::CHOOSE);
        if (heroesChosen != (B->heroesChosen != 0)) {
            B->heroesChosen = heroesChosen;
            keepHeroes(*B);
        }
        B->dirty = true;
    };
    if (skin::comboItem(heroes, B->heroesChosen != 0)) {
        if (!B->heroesChosen) choose(true);
        *chosenByNav = ImGui::GetCurrentContext()->NavActivateId != 0;
    }
    if (B->heroesChosen || B->selected < 0) ImGui::SetItemDefaultFocus();
    for (int i = 0; i < (int)B->saves.size(); i++) {
        const CardGameSave& s = B->saves[i].info;
        const bool chosen = !B->heroesChosen && B->selected == i;
        ImGui::PushID(i);
        if (skin::comboItem(saveLabel(s, true).c_str(), chosen)) {
            if (!chosen) {
                if (B->selected != i) arena_members::pickSaveParty(B->picked, s); // (else its members as they were left)
                B->selected = i;
                choose(false);
            }
            *chosenByNav = ImGui::GetCurrentContext()->NavActivateId != 0;
        }
        if (chosen) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
    }
    skin::endCombo();
}

// The list's description.
void partyListHint() {
    if (B->heroesChosen) {
        hint("Any characters at any level, with equipment and a Gear that fit. No memory card save is needed.");
    } else if (B->selected < 0) {
        if (B->saves.empty()) hint("No saves of this game on the memory cards (F1 > Saves > Memory cards).");
        else hint("Choose a save: the members come as it has them (levels, equipment, abilities), with its items.");
        hint("Ready-made heroes need no save.");
    } else {
        const CardGameSave& s = B->saves[B->selected].info;
        std::string place = placeOf(s);
        unsigned seconds = s.playTime / 60;
        hint("Story %d: %s. Disc %d, %u:%02u:%02u played.", s.progress, place.c_str(), s.disc, seconds / 3600,
             seconds / 60 % 60, seconds % 60);
    }
}

void orderHint(const int picked[3]) {
    std::string order;
    for (int i = 0; i < arena_members::pickedCount(picked); i++) {
        if (i > 0) order += " / ";
        order += tr(memberNames[picked[i]]);
    }
    hint("In this order: %s.", order.c_str());
}

void memberPicker(const CardGameSave& s, bool focus) {
    int count = arena_members::pickedCount(B->picked);
    for (int c = 0; c < CARD_SAVE_MEMBERS; c++) {
        bool joined = arena_members::memberJoined(s, c);
        int at = arena_members::pickedSlot(B->picked, c);
        bool on = at >= 0;
        const CardSaveMember& m = s.members[c];
        opt::row(memberNames[c]);
        ImGui::PushID(c);
        if (focus && joined) {
            ImGui::SetKeyboardFocusHere(); // the list's choice moves the cursor on to its members
            focus = false;
        }
        ImGui::BeginDisabled(!arena_members::checkboxEnabled(joined, on, count));
        if (skin::checkbox("##member", &on)) {
            sfx::play(sfx::CHOOSE);
            if (on) arena_members::appendPick(B->picked, c);
            else arena_members::removePick(B->picked, at);
            B->dirty = true;
        }
        ImGui::EndDisabled();
        ImGui::PopID();
        if (joined) hint("%s: level %d, HP %d/%d", tr(memberNames[c]), m.level, m.hp, m.maxHp);
        else hint("%s has not joined in this save.", tr(memberNames[c]));
    }
    count = arena_members::pickedCount(B->picked);
    if (count == 0) {
        hint("Choose one to three of its members; the first leads.");
        return;
    }
    orderHint(B->picked);
}

void refusal(const char* line) {
    opt::plain();
    ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
    ImGui::TextWrapped("%s", line);
    ImGui::PopStyleColor();
}

// What the cursor's help says of a hero's box. The numbers are the record's, made before the rows were drawn.
void heroHint(const Browser& b, int id) {
    const int* picked = b.heroes.party.members;
    const char* name = tr(memberNames[id]);
    const int at = arena_members::pickedSlot(picked, id), other = arena_members::otherForm(id);
    const bool full = arena_members::pickedCount(picked) == XG_PARTY_MEMBERS;
    XgPartyMember m;
    if (at >= 0) {
        const bool known = b.heroes.levels[at] || !levelLater(b);
        if (known && b.reason == XG_PARTY_OK && xgPartyMemberInfo(&b.record, at, &m) && m.id == id) {
            hint("%s: level %d, HP %d, EP %d", name, m.level, m.maxHp, m.maxEp);
        }
        orderHint(picked);
    } else if (other >= 0 && arena_members::pickedSlot(picked, other) >= 0) {
        hint("%s is already in the party.", tr(memberNames[other]));
        return;
    } else if (!full) {
        hint("Adds %s to the party.", name);
        if (picked[0] == XG_PARTY_NONE) hint("Choose one to three characters; the first leads.");
    }
    // (Beside the ticked ones too: the keyboard's and a gamepad's cursor skips the boxes that are off.)
    if (full) hint("The party is full. Take somebody out to choose another.");
}

const char* placeLabel(int member, int p) {
    static const char* const labels[XG_HERO_PLACES] = {
        N_("Weapon"), N_("Rounds"), N_("Ether rounds R"), N_("Ether rounds L"), N_("Shotgun rounds"),
        N_("Accessory 1"), N_("Accessory 2"), N_("Accessory 3"), N_("Gear"),
        NC_("Gear equipment", "Frame"), NC_("Gear equipment", "Engine"), N_("Armor"), N_("Gear weapon"),
        N_("Gear rounds"), N_("Gear shotgun rounds"), N_("Gear part 1"), N_("Gear part 2"), N_("Gear part 3"),
    };
    return member == 4 && p == XG_HERO_WEAPON ? N_("Hand gun") : labels[p];
}

std::string thingName(const XgHeroTables* t, const Equipment& e, int p, int id) {
    if (!id && p != XG_HERO_GEAR) return tr("None");
    const char* name = xgHeroName(t, p, id);
    if (!*name) return std::string(tr(placeLabel(e.member, p))) + " " + std::to_string(id);
    if (p == XG_HERO_GEAR) {
        // The US disc gives some pilots two Gears of the same name.
        int number = 1;
        const XgHeroList& gears = e.lists[p];
        for (int i = 0; i < gears.count && gears.things[i].id != id; i++) {
            if (!strcmp(name, xgHeroName(t, p, gears.things[i].id))) number++;
        }
        if (number > 1) return std::string(name) + " (" + std::to_string(number) + ")";
    }
    return name;
}

std::string thingLabel(const XgHeroTables* t, const Equipment& e, int p, XgHeroThing item) {
    std::string name = thingName(t, e, p, item.id);
    // (Billy's hand guns have no power of their own: the rounds have it.)
    if (!item.value || p == XG_HERO_GEAR || (e.member == 4 && (p == XG_HERO_WEAPON || p == XG_HERO_GEAR_WEAPON))) return name;
    const char* number = N_("Defence");
    if (p <= XG_HERO_SHOTGUN_ROUNDS || (p >= XG_HERO_GEAR_WEAPON && p <= XG_HERO_GEAR_SHOTGUN_ROUNDS)) {
        number = NC_("equipment", "Power");
    }
    if (p == XG_HERO_FRAME) number = N_("HP");
    if (p == XG_HERO_ENGINE) number = NC_("Gear equipment", "Output");
    if (p == XG_HERO_RING) number = N_("Bonus");
    name += std::string(" (") + tr(number) + " " + std::to_string(item.value);
    // The strongest engines have small tanks, so an engine shows both.
    if (p == XG_HERO_ENGINE) name += std::string(", ") + tr(NC_("Gear equipment", "Fuel")) + " " + std::to_string(xgHeroEngineFuel(t, item.id));
    return name + ")";
}

// What a place holds; the game's own menu changes it (heropage.h). levelKnown: else nobody knows yet what will fit
// (XG_HERO_LEVEL_BOSS).
void equipmentText(const XgHeroTables* t, const Equipment& e, int p, bool levelKnown, uint16_t choice) {
    const XgHeroList& list = e.lists[p];
    if (!list.count && !list.empty) return; // no weapon, fixed guns, Chu-Chu's Gear
    opt::row(placeLabel(e.member, p));
    const int id = choice ? choice - 1 : e.fitting[p];
    std::string text = thingName(t, e, p, id);
    auto number = [&](int kind) {
        for (int i = 0; i < e.lists[kind].count; i++) {
            if (e.lists[kind].things[i].id != id) continue;
            text = thingLabel(t, e, kind, e.lists[kind].things[i]);
            return true;
        }
        return false;
    };
    // (Any accessory goes in any of the three places.)
    if (!number(p) && p >= XG_HERO_CLOTHES && p <= XG_HERO_RING) {
        number(XG_HERO_CLOTHES) || number(XG_HERO_HAT) || number(XG_HERO_RING);
    }
    if (choice) {
        char changed[512];
        snprintf(changed, sizeof changed, tr("%s, changed"), text.c_str());
        text = changed;
    } else if (!levelKnown) {
        text = tr("Fitting");
    }
    opt::plainValue(text.c_str());
}

// As above.
bool equipmentChoice(const XgHeroTables* t, const Equipment& e, int p, bool levelKnown, uint16_t& choice) {
    const XgHeroList& list = e.lists[p];
    if (!list.count && !list.empty) return false; // no weapon, fixed guns, Chu-Chu's Gear
    opt::row(placeLabel(e.member, p));
    char fitting[512];
    if (levelKnown) snprintf(fitting, sizeof fitting, tr("Fitting (%s)"), thingName(t, e, p, e.fitting[p]).c_str());
    else snprintf(fitting, sizeof fitting, "%s", tr("Fitting"));
    std::string shown = fitting;
    if (choice) {
        // A kept choice may have lost its name and no longer be listed.
        shown = thingName(t, e, p, choice - 1);
        for (int i = 0; i < list.count; i++) {
            if (XG_HERO_THING(list.things[i].id) == choice) {
                shown = thingLabel(t, e, p, list.things[i]);
                break;
            }
        }
    }
    ImGui::PushID(p);
    if (!skin::beginCombo("##equipment", shown.c_str(), ImGuiComboFlags_HeightLarge)) {
        ImGui::PopID();
        return false;
    }
    int next = choice;
    auto offer = [&](int value, const char* label) {
        if (skin::comboItemName(label, value, value == choice)) next = value;
        if (value == choice) ImGui::SetItemDefaultFocus();
    };
    offer(XG_HERO_FITTING, fitting);
    if (list.empty) offer(XG_HERO_THING(0), tr("None"));
    for (int i = 0; i < list.count; i++) {
        const XgHeroThing item = list.things[i];
        offer(XG_HERO_THING(item.id), thingLabel(t, e, p, item).c_str());
    }
    skin::endCombo();
    ImGui::PopID();
    if (next == choice) return false;
    choice = next;
    sfx::play(sfx::CHOOSE);
    return true;
}

// A row of several lines starts at its column's left edge: each of its controls goes to the right by itself, as wide as
// this.
void toTheRight(float width) {
    const float room = ImGui::GetContentRegionAvail().x - width;
    if (room > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + floorf(room));
}

// A level's slider, from 1 or, where 0 has a meaning (`zero`), from 0 to 99.
bool levelSlider(Browser& b, const char* id, int& level, const char* zero = nullptr) {
    ImGui::SetNextItemWidth(skin::valueWidth());
    int next = level;
    const bool moved = skin::sliderInt(id, &next, zero ? 0 : 1, 99, zero && !level ? zero : "%d",
                                       ImGuiSliderFlags_AlwaysClamp, 1, false, zero) && next != level;
    b.levelHeld |= ImGui::IsItemActive(); // (not by a step of the keyboard or a gamepad)
    if (moved) level = next;
    return moved;
}

// Whether anybody has a level of their own: then the party's level has a button below it that takes them all back.
bool ownLevels(const Browser& b) {
    const int(&own)[XG_PARTY_MEMBERS] = b.heroes.levels;
    return own[0] || own[1] || own[2];
}

// Whether a step of the keyboard or a gamepad changed the slider just drawn, not a drag or a number typed in.
bool stepped() {
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    if (!ImGui::IsItemActive()) return !ImGui::IsItemDeactivated();
    return g.ActiveIdSource != ImGuiInputSource_Mouse && !ImGui::TempInputIsActive(g.ActiveId);
}

// One hero's own level; the slider's left end is the party's. True when it changed.
bool ownLevelRow(Browser& b, int at) {
    const int member = b.heroes.party.members[at], party = b.made.party.level;
    int& level = b.heroes.levels[at];
    char asParty[128];
    if (levelLater(b)) snprintf(asParty, sizeof asParty, "%s", tr("As the party"));
    else snprintf(asParty, sizeof asParty, tr("As the party (%d)"), party);
    opt::row(N_("Level"));
    const int was = level;
    const bool button = ownLevels(b), changed = levelSlider(b, "##hero-level", level, asParty);
    if (changed) {
        // The first step from the left end goes to the party's level instead of 1, and one straight back returns.
        const bool step = stepped(), first = step && !was && level == 1;
        if (first) level = party;
        else if (step && b.firstStep == member && was == party && level == was - 1) level = 0;
        b.firstStep = first ? member : -1;
        // The button comes or goes over this row: the page scrolls with it, so that the row stays where it is.
        if (const int lines = ownLevels(b) - button) {
            ImGui::SetScrollY(ImGui::GetScrollY() + lines * ImGui::GetFrameHeightWithSpacing());
        }
    }
    hint("A level for %s alone. At the left end of the slider it is the party's.", tr(memberNames[member]));
    return changed;
}

// One hero's folded rows: a level of their own, and the equipment by hand. True when something changed.
bool memberRows(Browser& b, int at) {
    int member = b.heroes.party.members[at];
    const int& level = b.heroes.levels[at];
    XgHeroHand& hand = b.heroes.hand[at];
    const char* name = tr(memberNames[member]);
    markBlock();
    char label[256];
    if (level) snprintf(label, sizeof label, tr("%s: level %d and equipment"), name, level);
    else snprintf(label, sizeof label, tr("%s: level and equipment"), name);
    const bool open = ImGui::CollapsingHeader((std::string(label) + "###hero").c_str()); // (one ID, whatever it says)
    hint("Everything fits the level until you change it. What you change stays when you set another level.");
    if (!open || !b.tables) return false;

    bool changed = ownLevelRow(b, at);
    Equipment& e = b.equipment[at];
    if (e.member != member) {
        e.member = member;
        e.lists.clear();
        if (!xgHeroFitting(b.tables, member, shopLevel(b.made, at), &hand, e.fitting)) return changed;
        e.lists.resize(XG_HERO_PLACES);
        for (int p = 0; p < XG_HERO_PLACES; p++) {
            int owner = p == XG_HERO_ROUNDS ? XG_HERO_WEAPON : XG_HERO_GEAR;
            int id = hand.place[owner] ? hand.place[owner] - 1 : e.fitting[owner];
            xgHeroList(b.tables, member, p, id, &e.lists[p]);
        }
    }
    if (e.lists.empty()) return changed;
    const bool levelKnown = level || !levelLater(b);
    bool byHand = false;
    for (int p = 0; p < XG_HERO_PLACES; p++) {
        if (p == XG_HERO_GEAR) changed |= equipmentChoice(b.tables, e, p, levelKnown, hand.place[p]);
        else equipmentText(b.tables, e, p, levelKnown, hand.place[p]);
        byHand |= hand.place[p] != XG_HERO_FITTING;
    }
    opt::plain();
    markBlock();
    ImGui::BeginDisabled(!byHand);
    if (opt::actionButton(tr("Back to fitting equipment"), ImGui::GetContentRegionAvail().x)) {
        sfx::play(sfx::CHOOSE);
        hand = {};
        changed = true;
    }
    ImGui::EndDisabled();
    hint("Everything %s wears fits the level again.", name);
    return changed;
}

// The party's level: set by hand or, where the page offers it, taken from the other side or each boss.
bool levelRows(Browser& b) {
    static const char* const from[] = {N_("Set by hand"), N_("As the other side"), N_("Fits the boss")}; // XgHeroLevelFrom
    bool changed = false;
    ImGuiID control = 0; // the last one
    opt::row(N_("Level"));
    if (b.beside != XG_HERO_LEVEL_SET) {
        const char* const names[] = {from[XG_HERO_LEVEL_SET], from[b.beside]};
        const int now = b.heroes.levelFrom == b.beside, next = opt::listChoice("##heroes-levelfrom", names, 2, now);
        control = ImGui::GetItemID();
        if (next != now) {
            sfx::play(sfx::CHOOSE);
            b.heroes.levelFrom = next ? b.beside : XG_HERO_LEVEL_SET;
            changed = true;
        }
    }
    const PartyLevel party = partyLevel(b);
    if (party.byHand) {
        toTheRight(skin::valueWidth());
        changed |= levelSlider(b, "##heroes-level", b.heroes.party.level);
        control = ImGui::GetItemID();
    } else if (levelLater(b)) {
        if (b.levelText[0] != '\0') opt::plainValue(b.levelText);
    } else {
        char level[64];
        snprintf(level, sizeof level, tr("level %d"), party.level);
        opt::plainValue(level);
    }
    if (ownLevels(b)) {
        const char* same = tr("Same level for all");
        const float need = ceilf(ImGui::CalcTextSize(same).x) + ImGui::GetStyle().FramePadding.x * 2.0f;
        const float width = std::min(std::max(ImGui::CalcItemWidth(), need), ImGui::GetContentRegionAvail().x);
        toTheRight(width);
        if (opt::actionButton(same, width)) {
            sfx::play(sfx::CHOOSE);
            std::fill(std::begin(b.heroes.levels), std::end(b.heroes.levels), 0);
            changed = true;
            // The button goes: the cursor of the keyboard or a gamepad moves on to the level.
            if (ImGui::GetCurrentContext()->NavActivateId != 0) ImGui::SetFocusID(control, ImGui::GetCurrentWindow());
        }
    }
    hint("The party's level; each hero can have their own. Their numbers are the average of the game's own growth, not "
         "evened out.");
    if (b.beside == XG_HERO_LEVEL_OTHER_SIDE) hint("As the other side: the other party's average level.");
    if (b.beside == XG_HERO_LEVEL_BOSS) hint("Fits the boss: a party's level at that point of the story.");
    if (party.note) {
        opt::plain();
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textHint);
        textLines(party.note);
        ImGui::PopStyleColor();
    }
    return changed;
}

// A picker's ready-made heroes: the characters, their level, how well they are equipped, what they carry and each one's
// own level and equipment. True when something changed.
bool heroRows(Browser& b, bool focus) {
    bool changed = false;
    b.levelHeld = false;
    int* picked = b.heroes.party.members;
    for (int c = 0; c < CARD_SAVE_MEMBERS; c++) {
        const bool enabled = arena_members::heroEnabled(picked, c);
        bool on = arena_members::pickedSlot(picked, c) >= 0;
        opt::row(memberNames[c]);
        ImGui::PushID(c);
        if (focus && enabled) {
            ImGui::SetKeyboardFocusHere(); // the list's choice moves the cursor on to its members
            focus = false;
        }
        ImGui::BeginDisabled(!enabled);
        const bool toggled = skin::checkbox("##member", &on);
        ImGui::EndDisabled();
        ImGui::PopID();
        heroHint(b, c);
        if (!toggled) continue;
        sfx::play(sfx::CHOOSE);
        if (on) arena_members::appendPick(picked, c);
        else arena_members::removeHero(b.heroes, arena_members::pickedSlot(picked, c));
        changed = true;
    }
    changed |= levelRows(b);
    static const char* const shops[] = {N_("As in the story"), N_("Stronger"), N_("The best there is")}; // XgHeroShops
    opt::row(N_("Equipment"));
    const int whose = opt::listChoice("##heroes-shops", shops, 3, b.heroes.shops);
    if (whose != b.heroes.shops) {
        sfx::play(sfx::CHOOSE);
        b.heroes.shops = (XgHeroShops)whose;
        changed = true;
    }
    hint("What the shops of the story sell by a hero's level, what they sell a few chapters later, or the best of "
         "everything, even what no shop sells. The Gears and the items follow it too.");
    static const char* const amounts[] = {NC_("hero items", "None"), N_("A few"), N_("Plenty")}; // XgHeroItems
    opt::row(N_("Items"));
    const int items = opt::listChoice("##heroes-items", amounts, 3, b.heroes.items);
    if (items != b.heroes.items) {
        sfx::play(sfx::CHOOSE);
        b.heroes.items = (XgHeroItems)items;
        changed = true;
    }
    hint("What the party carries: three or nine each of the best healing and battle items a party of its highest level "
         "could buy.");
    b.menuPressed = heroMenuButtons(int(&b - browsers), b.reason == XG_PARTY_OK, b.heroes);
    for (int at = 0; at < arena_members::pickedCount(picked); at++) {
        opt::plain();
        ImGui::PushID(picked[at]);
        changed |= memberRows(b, at);
        opt::plain();
        ImGui::PopID();
    }
    return changed;
}

// Their equipment in the game's own menu.
void openHeroMenu(Browser& b) {
    const int picker = int(&b - browsers);
    keepHeroes(b); // (what is changed there goes into the setting)
    heroMenuAsk(picker, b.menuPressed, picker == 3 ? "boss-gauntlet" : "versus-battle", b.made, heroSettings[picker].key);
}

// The ready-made heroes chosen in the browser being drawn: true while they make a party (B->record).
bool heroesPart(bool focus) {
    settle(*B); // (first: the rows tell its numbers)
    const bool levelHeld = B->levelHeld;
    // The rows show what fits now. The rest is dropped for good when the player changes something here, not by the
    // other side's level or a page where another level counts.
    const XgHeroLoadout chosen = B->heroes;
    memcpy(B->heroes.hand, B->made.hand, sizeof B->heroes.hand);
    if (heroRows(*B, focus)) {
        pack(*B);
        memcpy(B->heroes.hand, B->made.hand, sizeof B->heroes.hand);
        keepHeroes(*B);
    } else {
        B->heroes = chosen;
        if (levelHeld && !B->levelHeld && arena_members::pickedCount(B->heroes.party.members) > 0) settingsSave(); // the slider was let go
    }
    if (B->menuPressed >= 0 && B->reason == XG_PARTY_OK) openHeroMenu(*B);
    if (B->reason == XG_PARTY_OK) return true;
    if (arena_members::pickedCount(B->heroes.party.members) == 0) return false;
    char line[512];
    switch (B->reason) {
    case XG_PARTY_BAD_SAVE: // the disc's tables; the others' words name a save, and heroes have none
    case XG_PARTY_NOT_JOINED:
    case XG_PARTY_BAD_HEADER:
    case XG_PARTY_BAD_REGION:
    case XG_PARTY_BAD_ITEMS:
    case XG_PARTY_BAD_AMMO:
    case XG_PARTY_BAD_AMMO_TABLE:
        snprintf(line, sizeof line, "%s", tr("The heroes could not be read from the disc."));
        break;
    default: arenaPartyPanelReason(B->reason, B->reasonMember, line, sizeof line); break;
    }
    refusal(line);
    return false;
}

// Starts a party picker's frame: its heroes and, shown again, the cards, which may have changed meanwhile.
void openParty(Browser& b, XgHeroLevelFrom beside) {
    if (b.beside != beside) b.dirty = true;
    b.beside = beside;
    readHeroes(b);
    int frame = ImGui::GetFrameCount();
    if (frame > b.lastFrame + 1) readCards(b);
    b.lastFrame = frame;
}

} // namespace

static const uint8_t* saveBlockPicker(int browser) {
    B = &browsers[browser];
    int frame = ImGui::GetFrameCount();
    if (frame != B->lastFrame + 1) readCards(*B, false);
    B->lastFrame = frame;
    std::string current = B->selected < 0 ? tr("Choose a save") : saveLabel(B->saves[B->selected].info, true);
    ImGui::BeginDisabled(B->saves.empty());
    if (skin::beginCombo("##arena_save", current.c_str(), 0, ImGui::GetContentRegionAvail().x)) {
        for (int i = 0; i < (int)B->saves.size(); i++) {
            ImGui::PushID(i);
            bool selected = B->selected == i;
            if (skin::comboItem(saveLabel(B->saves[i].info, true).c_str(), selected)) {
                B->selected = i;
                sfx::play(sfx::CHOOSE);
            }
            if (selected || (B->selected < 0 && i == 0)) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        skin::endCombo();
    }
    ImGui::EndDisabled();
    if (B->saves.empty()) hint("No saves of this game on the memory cards (F1 > Saves > Memory cards).");
    return B->selected < 0 ? nullptr : B->saves[B->selected].block.data();
}

GauntletParty gauntletPartyPicker(const char* bossLevels) {
    B = &browsers[3];
    B->levelText = bossLevels;
    openParty(*B, bossLevels ? XG_HERO_LEVEL_BOSS : XG_HERO_LEVEL_SET);
    opt::plain(); // (the rows' table begins and ends within the ID)
    ImGui::PushID("gauntletparty");
    opt::row(arenaPartyLabel(0, false));
    bool chosenByNav = false;
    partyList(&chosenByNav);
    partyListHint();
    GauntletParty party;
    if (B->heroesChosen) {
        party.choosingHeroes = true;
        if (heroesPart(chosenByNav)) {
            party.heroes = &B->record;
            party.loadout = follows(*B, XG_HERO_LEVEL_BOSS) ? &B->heroes : &B->made;
        }
    } else if (B->selected >= 0) {
        party.save = B->saves[B->selected].block.data();
    }
    opt::plain();
    ImGui::PopID();
    return party;
}

const uint8_t* arenaItemSavePicker(int side) {
    opt::row(N_("Memory card save"));
    return saveBlockPicker(4 + side);
}

const uint8_t* arenaHostItemSavePicker(bool show) {
    constexpr int browser = 6;
    if (show) {
        opt::row(N_("Memory card save"));
        const uint8_t* selected = saveBlockPicker(browser);
        opt::plain();
        if (selected != nullptr && ImGui::Button(tr("Clear items"))) {
            browsers[browser].selected = -1;
            return nullptr;
        }
        return selected;
    }
    const Browser& b = browsers[browser];
    return b.selected < 0 ? nullptr : b.saves[b.selected].block.data();
}

const XgHeroLoadout* arenaHostHeroes() {
    const Browser& b = browsers[2];
    return levelLater(b) ? &b.heroes : nullptr;
}

int arenaPartyReasonMember(const int (&picked)[XG_PARTY_MEMBERS], int slot) {
    return slot >= 0 && slot < XG_PARTY_MEMBERS ? picked[slot] : -1;
}

void arenaPartyPanelReason(int reason, int characterId, char* out, size_t size) {
    const char* who = characterId >= 0 && characterId < CARD_SAVE_MEMBERS ? tr(memberNames[characterId]) : "";
    snprintf(out, size, tr(reasons[reason]), who);
}

void arenaPartyReason(int reason, int characterId, char* out, size_t size) {
    const char* who = characterId >= 0 && characterId < CARD_SAVE_MEMBERS ? tr(memberNames[characterId]) : tr("A member");
    if (reason <= 0 || reason >= XG_PARTY_REASONS) {
        snprintf(out, size, tr("That party could not be used (reason %d)."), reason);
        return;
    }
    snprintf(out, size, tr(reasons[reason]), who);
}

bool arenaSavesPanel(int player, XgPartyRecord* out, bool com, bool otherParty) {
    const XgHeroLevelFrom beside = otherParty ? XG_HERO_LEVEL_OTHER_SIDE : XG_HERO_LEVEL_SET;
    const bool remote = player == 0;
    if (otherParty && !remote) {
        openParty(browsers[player == 2 ? 0 : 1], beside); // (asked for its level, maybe before it is drawn)
    }
    B = &browsers[player == 2 ? 1 : remote ? 2 : 0];
    B->remote = remote;
    B->levelText = tr("when player 2 joins");
    openParty(*B, beside);
    opt::plain();
    ImGui::PushID("arenasaves");
    ImGui::PushID(player);
    opt::row(arenaPartyLabel(player, com));
    bool chosenByNav = false;
    partyList(&chosenByNav);
    partyListHint();
    bool ok = false;
    if (B->heroesChosen) {
        ok = heroesPart(chosenByNav);
    } else if (B->selected >= 0) {
        memberPicker(B->saves[B->selected].info, chosenByNav);
        settle(*B);
        ok = B->reason == XG_PARTY_OK;
        if (!ok && arena_members::pickedCount(B->picked) > 0) {
            char line[512];
            arenaPartyPanelReason(B->reason, B->reasonMember, line, sizeof line);
            refusal(line);
            hint("Edited saves are accepted: only values outside the game's own ranges are refused.");
        }
    }
    if (ok) *out = B->record;
    opt::plain();
    markBlock();
    if (ImGui::Button(tr("Read the memory cards again"))) {
        sfx::play(sfx::CHOOSE);
        readCards(*B);
    }
    hint("Refresh the save list from both memory cards.");
    ImGui::PopID();
    ImGui::PopID();
    return ok;
}

} // namespace menu
