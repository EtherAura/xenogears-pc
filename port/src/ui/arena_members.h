#ifndef PORT_UI_ARENA_MEMBERS_H
#define PORT_UI_ARENA_MEMBERS_H

#include "card/saves.h"

namespace arena_members {

inline bool memberJoined(const CardGameSave& save, int id) {
    return id >= 0 && id < CARD_SAVE_MEMBERS && (save.joined & (1 << id)) != 0;
}

inline int pickedCount(const int picked[3]) {
    int count = 0;
    while (count < 3 && picked[count] != 255) count++;
    return count;
}

inline int pickedSlot(const int picked[3], int id) {
    int at = -1;
    for (int i = 0; i < 3; i++) {
        if (picked[i] == id) at = i;
    }
    return at;
}

inline void pickSaveParty(int picked[3], const CardGameSave& save) {
    int count = 0;
    for (int i = 0; i < 3; i++) picked[i] = 255;
    for (int id : save.party) {
        if (memberJoined(save, id) && pickedSlot(picked, id) < 0) {
            picked[count++] = id;
        }
    }
}

inline bool checkboxEnabled(bool joined, bool selected, int count) {
    return joined && (selected || count < 3);
}

inline void appendPick(int picked[3], int id) {
    int count = pickedCount(picked);
    if (count < 3) picked[count] = id;
}

inline void removePick(int picked[3], int at) {
    for (int i = at; i < 2; i++) picked[i] = picked[i + 1];
    picked[2] = 255;
}

} // namespace arena_members

#endif
