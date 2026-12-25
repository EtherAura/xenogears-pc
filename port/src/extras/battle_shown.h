#ifndef PORT_EXTRAS_BATTLE_SHOWN_H
#define PORT_EXTRAS_BATTLE_SHOWN_H

/*
 * The scene the battle preview shows (battle.cpp), apart from what its lists
 * have chosen for the next load: what a bookmark and a PNG's name describe.
 */

#include <string>

namespace extras {

struct BattleSetup {
    int character, arena, enemySet, gear, enemy;
};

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

/* A PNG's file name: all that tells one picture of the viewer from another.
 * kind: -1 for the actors as they stand, without a move (id and program unused). */
inline std::string battlePictureName(const BattleSetup& s, int slot, int target, bool full, int kind, int id,
                                     int program, int frame) {
    std::string name = "actor" + std::to_string(s.character) + "_form" + std::to_string(s.gear) + "_arena" +
                       std::to_string(s.arena) + "_enemy" + std::to_string(s.enemySet) + "-" +
                       std::to_string(s.enemy) + "_slot" + std::to_string(slot) + "-" + std::to_string(target);
    if (kind < 0) {
        name += "_scene";
    } else {
        name += "_move" + std::to_string(kind) + "-" + std::to_string(id) + "-" + std::to_string(program);
    }
    name += "_frame" + std::to_string(frame);
    if (full) {
        name += "_full";
    }
    return name + ".png";
}

} // namespace extras

#endif
