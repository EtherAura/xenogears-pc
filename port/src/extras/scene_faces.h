#ifndef PORT_EXTRAS_SCENE_FACES_H
#define PORT_EXTRAS_SCENE_FACES_H

/*
 * The winding of the map viewer's scene exports (mapscene.c).
 */

/* The zone corner of exported vertex k (0 to 5, two triangles). In the game's
 * own order: a zone the player can enter already runs counter-clockwise from
 * above in glTF's axes. (A walkmesh triangle runs the other way: the game tests
 * it with x and z swapped.) */
static inline int xgZoneCorner(int k) {
    static const int corner[6] = {0, 1, 2, 0, 2, 3};
    return corner[k];
}

#endif
