// The verbs a bookmark keeps, viewer by viewer (verbs.h), and the words and numbers they take:
// each viewer's verb table (its command handling), its bookmark() and the collection's
// validation (bookmarks.cpp) read them from here, so a bookmark a viewer makes is one the
// collection accepts and the viewer restores (xg-89ft.30, xg-89ft.50). A verb's spec is the
// argument it takes in a script too; keptAs gives the narrower form a bookmark keeps, where a
// script may say more.
#ifndef PORT_EXTRAS_BOOKMARK_WORDS_H
#define PORT_EXTRAS_BOOKMARK_WORDS_H
#include <cstddef>
#include <cstring>
#include "verbs.h"
namespace extras {

// The sprite viewer (sprites.cpp): "source <kind> <n> <slot>", <kind> one of these, in its Kind
// order; "zoom <k>", window pixels a sprite pixel, which a bookmark keeps within these.
inline constexpr const char* spriteKindIds[] = {"party",   "gear",  "npc",   "battle", "special",
                                                "effects", "enemy", "world", "field2d"};
inline constexpr size_t spriteKindCount = sizeof spriteKindIds / sizeof spriteKindIds[0];
inline constexpr float spriteZoomLeast = 0.01f, spriteZoomMost = 256.0f;
inline constexpr const char* spriteTabIds[] = {"anims", "frames"};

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

// The asset browser's tabs (browser.cpp, in its Tab order).
inline constexpr const char* browserTabIds[] = {"info", "hex", "bundle", "picture", "model", "sound"};
// The map viewer's tabs (maps.cpp, in its Tab order) and cameras.
inline constexpr const char* mapTabIds[] = {"view", "actors", "walkmesh", "exits", "start", "assets", "export"};
inline constexpr const char* mapCameraIds[] = {"free", "game"};
// The model viewer's sources (models.cpp, in its Source order), tabs and lights.
inline constexpr const char* modelSourceIds[] = {"gears", "battle", "enemies", "arenas", "fields", "world", "battling"};
inline constexpr const char* modelTabIds[] = {"model", "textures"};
inline constexpr const char* modelLightIds[] = {"fixed", "view"};
// The battle effects' sources (battlefx.cpp, in its Source order).
inline constexpr const char* effectSourceIds[] = {"abilities", "common", "gears"};

namespace kept {

// The asset browser: "select <dir> <file>" (hex), then down the opened file's stack.
namespace browser {
inline constexpr VerbSpec select = verbSpec("select", args(hex(0, 0xFFFF), hex(0, 0xFFFF)));
inline constexpr VerbSpec section = verbSpec("section", args(integer(0, 8)));
inline constexpr VerbSpec member = verbSpec("member", args(integer(0, 65535)));
inline constexpr VerbSpec clut = verbSpec("clut", args(integer(0, 65535)));
inline constexpr VerbSpec lzss = verbSpec("lzss", noArgs);
inline constexpr VerbSpec tab = verb::tab(browserTabIds);
inline constexpr VerbSpec model = verbSpec("model", repeat(integer(-4096, 4096), 2));
inline constexpr const VerbSpec* all[] = {&select, &section, &member, &clut, &lzss, &tab, &model};
} // namespace browser

// The gallery: a movie where a field script plays it, a clip, a held frame, a picture.
namespace gallery {
inline constexpr VerbSpec media = verbSpec("media", args(integer(0, 729), integer(0, 8 * 1024 * 1024)));
inline constexpr VerbSpec clip = verbSpec("clip", args(integer(0, 65535), integer(0, 2147483647), integer(1, 65535)));
inline constexpr VerbSpec hold = verbSpec("hold", args(integer(1, 65535)));
inline constexpr VerbSpec picture = verbSpec("picture", args(integer(0, 179)));
inline constexpr VerbSpec clut = verbSpec("clut", args(integer(0, 65535)));
inline constexpr VerbSpec zero = verbSpec("zero", args(boolean()));
inline constexpr const VerbSpec* all[] = {&media, &clip, &hold, &picture, &clut, &zero};
} // namespace gallery

// The map viewer: a field from a story point and entrance, or a world map stage, and its camera.
namespace maps {
inline constexpr const char* progressWords[] = {"initial", "game"}; // game: the paused game's (never kept)
inline constexpr const char* keptProgressWords[] = {"initial"};
inline constexpr VerbSpec field = verbSpec("field", args(integer(0, 729)));
inline constexpr VerbSpec world = verbSpec("world", args(integer(0, 65535)));
inline constexpr VerbSpec progress = keptAs(verbSpec("progress", args(orWord(integer(0, 65535), progressWords))),
                                            args(orWord(integer(0, 65535), keptProgressWords)));
inline constexpr VerbSpec entry = verbSpec("entry", args(integer(-1, 65535)));
inline constexpr VerbSpec select = verbSpec("select", args(integer(-1, 65535)));
inline constexpr VerbSpec camera = verbSpec("camera", args(word(mapCameraIds)));
inline constexpr VerbSpec orbit = verbSpec("orbit", repeat(real(-1e7, 1e7), 3));
inline constexpr VerbSpec target = verbSpec("target", repeat(real(-1e7, 1e7), 3));
inline constexpr VerbSpec worldcam = verbSpec("worldcam", repeat(real(-1e7, 1e7), 3));
inline constexpr VerbSpec worldtarget = keptAs(verbSpec("worldtarget", atLeast(repeat(real(-1e7, 1e7), 3), 2)),
                                               repeat(real(-1e7, 1e7), 3)); // x z [y]
inline constexpr VerbSpec layers = verbSpec("layers", args(hex(0, 0xFFFF)));
inline constexpr VerbSpec worldlayers = verbSpec("worldlayers", args(hex(0, 0xFFFF)));
inline constexpr VerbSpec animate = verbSpec("animate", args(boolean()));
inline constexpr VerbSpec worldanimate = verbSpec("worldanimate", args(boolean()));
inline constexpr VerbSpec overview = verbSpec("overview", noArgs);
inline constexpr VerbSpec tab = verb::tab(mapTabIds);
inline constexpr const VerbSpec* all[] = {&field,  &world,       &progress,    &entry,    &select,
                                          &camera, &orbit,       &target,      &worldcam, &worldtarget,
                                          &layers, &worldlayers, &animate,     &worldanimate,
                                          &overview, &tab};
} // namespace maps

// The model viewer (and its alias, the animation viewer): a model, its program and frame, the view.
namespace models {
inline constexpr VerbSpec source = verbSpec("source", args(word(modelSourceIds)));
inline constexpr VerbSpec field = verbSpec("field", repeat(integer(0, 65535), 2));
inline constexpr VerbSpec world = verbSpec("world", repeat(integer(0, 65535), 2));
inline constexpr VerbSpec item = verbSpec("item", args(integer(0, 65535)));
inline constexpr VerbSpec anim = verbSpec("anim", args(integer(0, 4095)));
inline constexpr VerbSpec seek = verbSpec("seek", args(integer(0, 10000)));
inline constexpr VerbSpec view = keptAs(verbSpec("view", atLeast(repeat(real(-1e6, 1e6), 3), 1)),
                                        repeat(real(-1e6, 1e6), 3)); // yaw [pitch [zoom]]
inline constexpr VerbSpec tab = verb::tab(modelTabIds);
inline constexpr VerbSpec page = verbSpec("page", args(integer(0, 63))); // a texture page
inline constexpr VerbSpec textures = verbSpec("textures", args(boolean()));
inline constexpr VerbSpec edges = verbSpec("edges", args(boolean()));
inline constexpr VerbSpec shadow = verbSpec("shadow", args(boolean()));
inline constexpr VerbSpec light = verbSpec("light", args(word(modelLightIds)));
inline constexpr const VerbSpec* all[] = {&source, &field, &world, &item, &anim, &seek, &view, &tab,
                                          &page, &textures, &edges, &shadow, &light, &verb::pause};
} // namespace models

// The battle preview: the scene, then a move played to a frame or the actors as they stand.
namespace battle {
inline constexpr VerbSpec presentation = verbSpec(
    "presentation", args(integer(0, battleActors - 1), integer(0, battleActors - 1), integer(0, 1)));
inline constexpr VerbSpec setup = keptAs(
    verbSpec("setup", atLeast(args(integer(0, battleActors - 1), integer(0, battleArenas - 1),
                                   integer(0, battleEnemySets - 1), integer(0, battleForms - 1),
                                   integer(0, battleEnemies - 1)), 3)),
    args(integer(0, battleActors - 1), integer(0, battleArenas - 1), integer(0, battleEnemySets - 1),
         integer(0, battleForms - 1), integer(0, battleEnemies - 1)));
inline constexpr VerbSpec move = verbSpec(
    "move", args(integer(0, battleActors - 1), integer(0, battleActors - 1), integer(0, battleMoveKinds - 1),
                 integer(0, battleMoveIds - 1), integer(0, battlePrograms - 1), integer(0, 1)));
inline constexpr VerbSpec seek = verbSpec("seek", args(integer(0, battleFrames)));
inline constexpr const VerbSpec* all[] = {&presentation, &setup, &move, &seek, &verb::pause};
} // namespace battle

// The battle effects: an effect, its animation and frame, the view.
namespace battlefx {
inline constexpr VerbSpec source = keptAs(verbSpec("source", anyText), // an unknown one said by battlefx.cpp
                                          args(word(effectSourceIds)));
inline constexpr VerbSpec item = verbSpec("item", args(integer(0, 65535)));
inline constexpr VerbSpec anim = verbSpec("anim", args(integer(0, 65535)));
inline constexpr VerbSpec seek = verbSpec("seek", args(integer(0, 10000)));
inline constexpr VerbSpec view = keptAs(verbSpec("view", atLeast(repeat(real(-4096, 4096), 3), 2)),
                                        repeat(real(-4096, 4096), 3)); // yaw pitch [zoom]
inline constexpr VerbSpec followbounds = verbSpec("followbounds", args(boolean()));
inline constexpr const VerbSpec* all[] = {&source, &item, &anim, &seek, &view, &followbounds, &verb::pause};
} // namespace battlefx

// The sprite viewer: a source (a script may also say "ability <n>", or leave numbers out), an
// animation or frame as drawn, the zoom.
namespace sprites {
inline constexpr VerbSpec source = keptAs(verbSpec("source", anyText), // read by sprites.cpp
                                          args(word(spriteKindIds), integer(0, 65535), integer(0, 65535)));
inline constexpr VerbSpec tab = verb::tab(spriteTabIds);
inline constexpr VerbSpec anim = verbSpec("anim", args(integer(0, 4095)));
inline constexpr VerbSpec frame = verbSpec("frame", args(integer(0, 4095)));
inline constexpr VerbSpec palette = verbSpec("palette", args(integer(0, 4095)));
inline constexpr VerbSpec dir = verbSpec("dir", args(integer(0, 15)));
inline constexpr VerbSpec step = verbSpec("step", atLeast(args(otherwise(integer(0, 10000), 1)), 0));
inline constexpr VerbSpec flip = verbSpec("flip", args(boolean()));
inline constexpr VerbSpec loop = verbSpec("loop", args(boolean()));
inline constexpr VerbSpec zoom = verbSpec("zoom", args(real(spriteZoomLeast, spriteZoomMost)));
inline constexpr const VerbSpec* all[] = {&source, &tab,  &anim, &frame, &palette, &dir,
                                          &step,   &flip, &loop, &zoom,  &verb::pause};
} // namespace sprites

// The jukebox: a score by its number ("#12"; a script may also name it).
namespace jukebox {
inline constexpr VerbSpec play = keptAs(verbSpec("play", anyText), args(prefixed('#', integer(0, 127))));
inline constexpr VerbSpec stop = verbSpec("stop", noArgs);
inline constexpr const VerbSpec* all[] = {&play, &stop};
} // namespace jukebox

// The viewers whose assets a bookmark keeps, and the verbs it keeps for each.
struct Family {
    const char* viewer;
    const VerbSpec* const* verbs;
    size_t count;
};
template <size_t N> constexpr Family family(const char* viewer, const VerbSpec* const (&verbs)[N]) {
    return {viewer, verbs, N};
}
inline constexpr Family families[] = {
    family("browser", browser::all), family("maps", maps::all),         family("models", models::all),
    family("animations", models::all), family("sprites", sprites::all), family("jukebox", jukebox::all),
    family("gallery", gallery::all), family("battlefx", battlefx::all), family("battle", battle::all),
};
// The verbs a bookmark of `viewer`'s keeps; nullptr: none (no bookmarks of its assets).
inline const Family* familyOf(const char* viewer) {
    for (const Family& f : families)
        if (strcmp(f.viewer, viewer) == 0) return &f;
    return nullptr;
}

} // namespace kept
} // namespace extras
#endif
