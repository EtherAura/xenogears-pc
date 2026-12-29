// The names of the game's places (place_names.h).

#include "place_names.h"

#include <stdio.h>
#include <string.h>

#include "extras/field_locations.h"
#include "l10n.h"
#include "system/uihooks.h"

namespace {

// Every area of extras/field_locations.cpp that is a place in the story, in
// the order the rooms first name it. "Development" and "Title screen" are left
// out (test/place_namestest.cpp compares the two lists).
const char* const areas[] = {
    N_("Lahan Village"),
    N_("Mountain Path"),
    N_("Citan's House"),
    N_("Blackmoon Forest"),
    N_("Elly's memories"),
    N_("Dazil"),
    N_("Duneman Isle"),
    N_("Aveh Desert"),
    N_("Aveh transport"),
    N_("Stalactite Cavern"),
    N_("Bart's Lair"),
    N_("Nisan"),
    N_("Bledavik"),
    N_("Bledavik sewers"),
    N_("Aveh Castle"),
    N_("Ramsus' memories"),
    N_("Gebler headquarters"),
    N_("Aveh mountains"),
    N_("Gebler flagship"),
    N_("Yggdrasil"),
    N_("Nortune"),
    N_("Nortune palace"),
    N_("Nortune sewers"),
    N_("Fei's memories"),
    N_("Nortune Gear dock"),
    N_("Goliath Factory"),
    N_("Goliath"),
    N_("Solaris"),
    N_("Shevat battleship"),
    N_("Open sea"),
    N_("Thames"),
    N_("Gebler destroyer"),
    N_("Orphanage"),
    N_("Ethos transport"),
    N_("Ethos headquarters"),
    N_("Ethos excavation"),
    N_("Zeboim ruins"),
    N_("Zeboim"),
    N_("Lighthouse"),
    N_("Babel Tower"),
    N_("Shevat"),
    N_("Shevat palace"),
    N_("Nisan mausoleum"),
    N_("Fort Jasper"),
    N_("Gate Generator 1"),
    N_("Sargasso Point"),
    N_("Gate Generator 3"),
    N_("Krelian's laboratory"),
    N_("Soylent System"),
    N_("Etrenank"),
    N_("Solaris third class"),
    N_("Taura's House"),
    N_("Mahanon"),
    N_("Ignas Soylent System"),
    N_("Anima Relic 1"),
    N_("Anima Relic 2"),
    N_("Golgoda"),
    N_("Lacan's memories"),
    N_("Point of Sephirot"),
    N_("Snowfield Hideout"),
    N_("Merkava"),
    N_("Ending"),
};
const int areaCount = (int)(sizeof areas / sizeof areas[0]);

// "Field 238", the label of a state made in a field (system/savestate.c stateFillHeader).
bool fieldLabel(const char* label) {
    if (label == nullptr || strncmp(label, "Field ", 6) != 0) return false;
    const char* number = label + 6;
    return number[0] != '\0' && number[strspn(number, "0123456789")] == '\0';
}

// The description is unsigned. Only a room number or an explicit world map
// flag can supply a place for a battle, menu or movie.
std::string stateActivity(int room, int world, const char* activity, const char* format) {
    std::string where;
    if (world == 1 && room == -1) {
        where = tr("World map");
    } else if (world == 0 && room >= 0 && room <= 1023 && !placeIsTitleScreen(room)) {
        const char* area = placeArea(room);
        where = area != nullptr ? area : formatStateText(tr("Field %s"), std::to_string(room).c_str());
    } else {
        return tr(activity);
    }
    return formatStateText(tr(format), where.c_str());
}

} // namespace

const char* placeAreaListed(int i) {
    return i >= 0 && i < areaCount ? areas[i] : nullptr;
}

bool placeIsTitleScreen(int room) {
    return strcmp(extras::fieldLocation(room).area, "Title screen") == 0;
}

const char* placeAreaEnglish(int room) {
    const char* area = extras::fieldLocation(room).area; // (a number that is no room has an area not listed here)
    for (const char* listed : areas) {
        if (strcmp(listed, area) == 0) return listed;
    }
    return nullptr;
}

const char* placeArea(int room) {
    const char* area = placeAreaEnglish(room);
    return area != nullptr ? tr(area) : nullptr;
}

std::string placeOfState(int mode, int room, const char* label, int aboutRoom, int aboutWorld) {
    const char* place = nullptr;
    switch (mode) { // the game's modes (system/system.h portGameMode)
    case 1:
        place = placeArea(room);
        // The label has the game's field id as it is, with flags above the room (0xC000 more in a Gear).
        if (place == nullptr && room >= 0 && fieldLabel(label))
            return placeSafeLabel(("Field " + std::to_string(room)).c_str()); // in the menu's language
        break;
    case 2: return stateActivity(aboutRoom, aboutWorld, N_("In a battle"), N_("%s, in a battle"));
    case 3: place = tr("World map"); break;
    case 4: place = tr("Gear arena"); break;
    case 5: return stateActivity(aboutRoom, aboutWorld, N_("In the menu"), N_("%s, in the menu"));
    case 6: return stateActivity(aboutRoom, aboutWorld, N_("During a movie"), N_("%s, during a movie"));
    default: break;
    }
    if (place == nullptr) place = label;
    return place != nullptr ? place : "";
}

std::string placeSafeLabel(const char* safePlace) {
    if (safePlace == nullptr || safePlace[0] == '\0') return tr("Unknown");
    if (strncmp(safePlace, "Field ", 6) == 0) return formatStateText(tr("Field %s"), safePlace + 6);
    return tr(safePlace);
}

extern "C" void uiPlaceOfState(int mode, int room, const char* label, const char* safePlace, char* out, int size) {
    const bool own = label != nullptr && label[0] != '\0';
    snprintf(out, (size_t)size, "%s", placeOfState(mode, room, own ? label : placeSafeLabel(safePlace).c_str()).c_str());
}
