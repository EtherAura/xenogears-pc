// The words and numbers of the viewers' commands that a bookmark keeps, where a viewer's own
// command() and bookmark() and the collection's validation (bookmarks.cpp) must agree: each
// reads them from here, so a bookmark a viewer makes is one the collection accepts
// (xg-89ft.30).
#ifndef PORT_EXTRAS_BOOKMARK_WORDS_H
#define PORT_EXTRAS_BOOKMARK_WORDS_H
#include <cstddef>
namespace extras {

// The sprite viewer (sprites.cpp): "source <kind> <n> <slot>", <kind> one of these, in its Kind
// order; "zoom <k>", window pixels a sprite pixel, which a bookmark keeps within these.
inline constexpr const char* spriteKindIds[] = {"party",   "gear",  "npc",   "battle", "special",
                                                "effects", "enemy", "world", "field2d"};
inline constexpr size_t spriteKindCount = sizeof spriteKindIds / sizeof spriteKindIds[0];
inline constexpr float spriteZoomLeast = 0.01f, spriteZoomMost = 256.0f;

// The battle preview (battle.cpp): "setup <actor> <arena> <set> <form> <enemy>",
// "move <slot> <target> <kind> <id> <program> <full>", "presentation <slot> <target> <full>",
// "seek <frame>": each number from 0 to below these, a frame up to battleFrames.
inline constexpr int battleActors = 11;    // an actor, a slot, a target
inline constexpr int battleArenas = 75;
inline constexpr int battleEnemySets = 256;
inline constexpr int battleForms = 3;      // on foot, Gear, Omnigear
inline constexpr int battleEnemies = 8;    // an enemy set's entities
inline constexpr int battleMoveKinds = 7;  // poses, specials, abilities, Gear poses, enemy poses, commands, turns
inline constexpr int battleMoveIds = 256;  // a turn's id is its index among the enemy's turns
inline constexpr int battlePrograms = 64;
inline constexpr int battleFrames = 9000;  // the most frames a move plays: 5 minutes (Deus's turns run past 2)

} // namespace extras
#endif
