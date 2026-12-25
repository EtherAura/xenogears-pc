#ifndef SCENE_ROOM_H
#define SCENE_ROOM_H

/* Which room a drawn scene is, for everything the scene effects keep or
 * choose per room: the sun, the sky's own colour, 'Keep contrast', the
 * clouds' and the particles' size (scene.c).
 *
 * The field's number turns to the next room's as soon as the game asks for
 * the change, while the old room is still drawn: until the disc has the next
 * one, and through some of the ways a battle or a room opens. Taken as it
 * comes, the old room would end with the next one's sky, haze and contrast,
 * and the next would start with a sun set from the old one's camera. So a
 * field's scene stays the last field scene's room until a field was loaded. */
#include "pc_scene.h"

/* given: the number pcSceneView got; last: the last scene's room, if there
 * was one; loaded: a field was loaded since (pcSceneLoaded), used up here. */
static inline int sceneRoom(int given, int last, int haveLast, int* loaded) {
    if (given >= PC_SCENE_FIELD_ROOMS) return given; /* a battle, the world map, Battling */
    int keep = !*loaded && haveLast && last < PC_SCENE_FIELD_ROOMS;
    *loaded = 0;
    return keep ? last : given;
}

#endif /* SCENE_ROOM_H */
