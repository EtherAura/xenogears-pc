#ifndef PORT_UI_PLACE_NAMES_H
#define PORT_UI_PLACE_NAMES_H

// The names of the game's places in the chosen language (l10n.h): the area of
// a room, never the room's own name (extras/field_locations.h has both), and
// where a save state was made. Standard library only: the build without the
// extras has them too.

#include <cstdio>
#include <string>

// Keep translated place names and slot details whole, even in a long translation.
template <typename... Args>
std::string formatStateText(const char* format, Args... args) {
    const int length = std::snprintf(nullptr, 0, format, args...);
    if (length < 0) return format;
    std::string text((size_t)length + 1, '\0');
    std::snprintf(text.data(), text.size(), format, args...);
    text.pop_back();
    return text;
}

// The area of a room (a field's number, 0 to 729), "Lahan Village" in the
// chosen language. NULL for any other number, and for the rooms of the two
// areas that are no place in the story: the developers' test rooms and the
// title screen. The text stays valid for the rest of the run.
const char* placeArea(int room);
// The same in English.
const char* placeAreaEnglish(int room);
// The areas' English names, one by one from 0; NULL after the last.
const char* placeAreaListed(int i);
// Whether a room is the title screen (extras/field_locations.cpp "Title screen").
bool placeIsTitleScreen(int room);

// Where a save state was made, from its header's numbers (system/savestate.h
// XgStateInfo mode, room): the room's area, or "World map", "In a battle"...
// For a room without a name and for an unknown mode it is `label` as given, but
// the number in a room's "Field 49390" is the room's, without the flags: "Field 238".
// In the details of a battle, menu or movie, the optional description can add
// the area or world map. A missing room alone does not mean the world map.
std::string placeOfState(int mode, int room, const char* label, int aboutRoom = -1, int aboutWorld = 0);

// safePlace (system/savestate.h stateFormatSafePlace) in the chosen language:
// the label to give placeOfState for a state whose own label must not be shown.
std::string placeSafeLabel(const char* safePlace);

#endif // PORT_UI_PLACE_NAMES_H
