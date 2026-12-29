// The names of the game's places (ui/place_names.h) against the rooms' own
// table (extras/field_locations.h), and the words for where a state was made.
#include "extras/field_locations.h"
#include "system/uihooks.h"
#include "ui/l10n.h"
#include "ui/place_names.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>

// The menu's languages: none here, each string looked up comes back marked while `translating`.
static bool translating;
extern "C" const char* l10nText(const char* english) {
    static std::map<std::string, std::string> marked;
    if (!translating) return english;
    return marked.emplace(english, "~" + std::string(english)).first->second.c_str();
}

static int checks, failures;
static void check(bool okay, const std::string& what) {
    ++checks;
    if (!okay) {
        ++failures;
        std::fprintf(stderr, "place_namestest: %s\n", what.c_str());
    }
}

static bool same(const char* a, const char* b) {
    return a == nullptr || b == nullptr ? a == b : std::strcmp(a, b) == 0;
}

static void lists() {
    const std::set<std::string> unnamed = {"Development", "Title screen"};
    std::set<std::string> listed, table;
    for (int i = 0; placeAreaListed(i) != nullptr; ++i) {
        check(listed.insert(placeAreaListed(i)).second, std::string("listed twice: ") + placeAreaListed(i));
    }
    check(placeAreaListed(-1) == nullptr, "a name before the first");
    check(listed.size() == 62, "62 names are shown");
    for (int room = 0; room < 730; ++room) {
        const char* area = extras::fieldLocation(room).area;
        table.insert(area);
        const bool story = unnamed.count(area) == 0;
        check(story == (listed.count(area) == 1), std::string("neither listed nor left out: ") + area);
        check(same(placeAreaEnglish(room), story ? area : nullptr), "the area of room " + std::to_string(room));
        check(same(placeArea(room), placeAreaEnglish(room)), "room " + std::to_string(room) + " in English");
    }
    for (const std::string& name : listed) check(table.count(name) == 1, "no room is in " + name);
    for (const std::string& name : unnamed) check(table.count(name) == 1, "no room is in " + name);
}

static void rooms() {
    const struct { int room; const char* area; } known[] = {
        {1, "Lahan Village"}, {15, "Mountain Path"}, {100, "Nisan"}, {402, "Lighthouse"}, {638, "Anima Relic 1"},
        {-1, nullptr}, {730, nullptr}, {238, nullptr}, {490, nullptr},
    };
    for (const auto& k : known) {
        check(same(placeArea(k.room), k.area), "the area of room " + std::to_string(k.room));
        check(same(placeAreaEnglish(k.room), k.area), "the English area of room " + std::to_string(k.room));
    }
    translating = true;
    check(same(placeArea(1), "~Lahan Village"), "an area in the chosen language");
    check(same(placeAreaEnglish(1), "Lahan Village"), "an area in English whatever the language");
    check(placeArea(490) == nullptr, "no name for the title screen in any language");
    translating = false;
    check(placeIsTitleScreen(490), "room 490 is the title screen");
    check(!placeIsTitleScreen(1) && !placeIsTitleScreen(-1) && !placeIsTitleScreen(730),
          "other and out-of-range rooms are not the title screen");
}

static void states() {
    const struct { int mode, room; const char* label; const char* shown; } made[] = {
        {1, 1, "Field 1", "Lahan Village"},
        {1, 650, "Field 49802", "Anima Relic 2"}, // walked through in a Gear
        {2, -1, "Battle", "In a battle"},
        {3, -1, "World map", "World map"},
        {4, -1, "Battling", "Gear arena"},
        {5, -1, "Menu", "In the menu"},
        {6, -1, "Movie", "During a movie"},
        // Without a name: the label.
        {1, 238, "Field 238", "Field 238"},
        {1, 490, "Field 490", "Field 490"},
        {1, 800, "Field 800", "Field 800"},
        {1, -1, "Field", "Field"},
        {0, -1, "Kernel menu", "Kernel menu"},
        {7, -1, "Starting", "Starting"},
        {-1, -1, "Starting", "Starting"},
        {99, 1, "Starting", "Starting"}, // (the room counts in the field alone)
        {99, -1, nullptr, ""},
    };
    for (const auto& m : made) {
        const std::string what = "mode " + std::to_string(m.mode) + ", room " + std::to_string(m.room);
        check(placeOfState(m.mode, m.room, m.label) == m.shown, what);
        const bool named = m.label == nullptr || std::strcmp(m.label, m.shown) != 0 || m.mode == 3 ||
                           std::strncmp(m.shown, "Field ", 6) == 0;
        translating = true;
        const std::string marked = (named && m.shown[0] != '\0' ? "~" : "") + std::string(m.shown);
        check(placeOfState(m.mode, m.room, m.label) == marked, what + " in the chosen language");
        translating = false;
    }
}

static std::string words(int mode, int room, const char* label, const char* safePlace) {
    char out[128];
    uiPlaceOfState(mode, room, label, safePlace, out, sizeof out);
    return out;
}

static void describedStates() {
    const struct { int mode; const char* alone; const char* suffix; } activities[] = {
        {2, "In a battle", ", in a battle"},
        {5, "In the menu", ", in the menu"},
        {6, "During a movie", ", during a movie"},
    };
    for (const auto& a : activities) {
        auto place = [&](int room, int world) { return placeOfState(a.mode, -1, "Label", room, world); };
        const std::string what = a.alone;
        check(place(194, 0) == std::string("Nortune") + a.suffix, what + " in a named room");
        check(place(238, 0) == std::string("Field 238") + a.suffix, what + " in an unnamed room");
        check(place(1023, 0) == std::string("Field 1023") + a.suffix, what + " in the last possible room");
        check(place(-1, 1) == std::string("World map") + a.suffix, what + " on the world map");
        check(place(490, 0) == what, what + " at the title screen");
        check(place(-1, 0) == what, what + " without a description");
        check(place(1024, 0) == what && place(-2, 0) == what, what + " with an invalid room");
        check(place(-1, 2) == what && place(194, 2) == what, what + " with an invalid world flag");
        check(place(194, 1) == what, what + " with both a room and the world flag");
        check(words(a.mode, 194, "Label", "Field 194") == what, what + " in the short corner note");
        translating = true;
        check(place(194, 0) == std::string("~~Nortune") + a.suffix, what + " and its area translated");
        check(place(238, 0) == std::string("~~Field 238") + a.suffix, what + " and its room number translated");
        check(place(-1, 1) == std::string("~~World map") + a.suffix, what + " and the world map translated");
        check(place(490, 0) == std::string("~") + what, what + " at the title screen translated");
        translating = false;
    }
    check(placeOfState(1, 1, "Field 1", 194, 0) == "Lahan Village", "a field uses its header's room");
    check(placeOfState(0, -1, "Kernel menu", 194, 0) == "Kernel menu", "the title ignores the description");
    check(placeOfState(3, -1, "World map", 194, 0) == "World map", "the world map ignores the description");
    check(placeOfState(4, -1, "Battling", -1, 1) == "Gear arena", "the arena ignores the description");
}

// A room without a name: a state's label has the game's field id as it is, with flags above the room for one walked
// through in a Gear (0xC000 + 238). What is shown has the room, as for a state whose label has no flags, in the chosen
// language; a label that stays is as the state has it.
static void unnamed() {
    const struct { int mode, room; const char* label; const char* shown; } made[] = {
        {1, 238, "Field 49390", "Field 238"},
        {1, 238, "Field 238", "Field 238"},
        {1, 490, "Field 33258", "Field 490"}, // (one flag alone)
        {1, 800, "Field 49952", "Field 800"},
        // No room is known, or the label has no number: the label.
        {1, -1, "Field 66186", "Field 66186"},
        {1, 238, "Field", "Field"},
        {1, 238, "Field ", "Field "},
        {1, 238, "Field 12 b", "Field 12 b"},
        {1, 238, "Made up 49390", "Made up 49390"},
        {1, 238, nullptr, ""},
        {0, -1, "Field 49390", "Field 49390"},
        {99, 238, "Field 49390", "Field 49390"},
    };
    for (const auto& m : made) {
        for (const bool translate : {false, true}) {
            const std::string what = std::string("mode ") + std::to_string(m.mode) + ", room " + std::to_string(m.room) +
                                     ", label " + (m.label != nullptr ? m.label : "none") +
                                     (translate ? " in the chosen language" : "");
            const bool numbered = m.room >= 0 && std::strcmp(m.shown, ("Field " + std::to_string(m.room)).c_str()) == 0;
            const std::string shown = (translate && numbered ? "~" : "") + std::string(m.shown);
            translating = translate;
            check(placeOfState(m.mode, m.room, m.label) == shown, what);
            if (m.label != nullptr) check(words(m.mode, m.room, m.label, "Field 1") == shown, "the note of " + what);
            translating = false;
        }
    }
    // An untrusted state: safePlace has the room without the flags (stateslotstest.c), in the chosen language.
    check(words(1, 238, nullptr, "Field 238") == "Field 238", "the note of an untrusted state in a room without a name");
    translating = true;
    check(words(1, 238, nullptr, "Field 238") == "~Field 238", "the same in the chosen language");
    translating = false;
}

// The corner note's words (system/uihooks.h): the label of a trusted state, for any other safePlace's.
static void note() {
    check(words(1, 1, "Field 1", "Field 1") == "Lahan Village", "the note of a named room");
    check(words(1, 1, nullptr, "Field 1") == "Lahan Village", "the note of an untrusted state in a named room");
    check(words(1, 238, "Field 238", "Field 238") == "Field 238", "the note of a room without a name");
    check(words(1, 238, "", "Field 238") == "Field 238", "the note of a state without a label");
    check(words(99, -1, nullptr, "Unknown") == "Unknown", "the note of an untrusted state of an unknown mode");
    check(words(99, -1, nullptr, nullptr) == "Unknown", "the note of a state that says nothing");
    translating = true;
    check(words(2, -1, "Battle", "Battle") == "~In a battle", "the note in the chosen language");
    check(words(0, -1, nullptr, "Title") == "~Title", "safePlace's words in the chosen language");
    check(placeSafeLabel("Field 14") == "~Field 14", "safePlace's room in the chosen language");
    translating = false;
    char small[6];
    uiPlaceOfState(1, 1, nullptr, "Field 1", small, sizeof small);
    check(std::string(small) == "Lahan", "a small buffer is filled no further than its end");
}

int main() {
    lists();
    rooms();
    states();
    describedStates();
    unnamed();
    note();
    std::printf("place names: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
