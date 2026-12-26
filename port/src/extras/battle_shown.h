#ifndef PORT_EXTRAS_BATTLE_SHOWN_H
#define PORT_EXTRAS_BATTLE_SHOWN_H

/*
 * The scene the Attack viewer shows (battle.cpp), apart from what its lists
 * have chosen for the next load: what a bookmark and an export's name describe.
 */

#include <string>

namespace extras {

struct BattleSetup {
    int character, arena, enemySet, gear, enemy;
    std::string enemyLabel{}; // keep the exact list or script label, even when filtered out
};

// After a failed load, Restart and the move list must use the scene still on
// screen. With no scene yet, leave the choice in place for a retry.
inline void battleLoadFailed(bool loaded, const BattleSetup& shown, BattleSetup& choice) {
    if (loaded)
        choice = shown;
}

/* The arguments of a bookmark's "setup" command (bookmark_words.h). */
inline std::string battleSetupValue(const BattleSetup& s) {
    return std::to_string(s.character) + " " + std::to_string(s.arena) + " " + std::to_string(s.enemySet) + " " +
           std::to_string(s.gear) + " " + std::to_string(s.enemy);
}

/* Loads the chosen scene: create(chosen) returns whether it could. A refused
 * one leaves shown as it was, with the scene still on screen. */
template <class Create> bool battleLoad(const BattleSetup& chosen, BattleSetup& shown, Create create) {
    if (!create(chosen)) {
        return false;
    }
    shown = chosen;
    return true;
}

/* A PNG names its frame. A GIF names its size and covers the whole move.
 * kind: -1 for the actors as they stand, without a move (id and program unused). */
inline std::string battlePictureName(const BattleSetup& s, int slot, int target, bool full, int kind, int id,
                                     int program, int frame, int gifScale = 0) {
    std::string name = "actor" + std::to_string(s.character) + "_form" + std::to_string(s.gear) + "_arena" +
                       std::to_string(s.arena) + "_enemy" + std::to_string(s.enemySet) + "-" +
                       std::to_string(s.enemy) + "_slot" + std::to_string(slot) + "-" + std::to_string(target);
    if (kind < 0) {
        name += "_scene";
    } else {
        name += "_move" + std::to_string(kind) + "-" + std::to_string(id) + "-" + std::to_string(program);
    }
    if (!gifScale) name += "_frame" + std::to_string(frame);
    if (full) {
        name += "_full";
    }
    if (gifScale) return name + (gifScale == 2 ? "_640x448.gif" : "_320x224.gif");
    return name + ".png";
}

} // namespace extras

#endif
