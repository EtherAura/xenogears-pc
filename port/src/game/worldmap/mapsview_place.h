#ifndef PORT_GAME_WORLDMAP_MAPSVIEW_PLACE_H
#define PORT_GAME_WORLDMAP_MAPSVIEW_PLACE_H

/*
 * A landmark's place on the world map, for the map viewer (mapsview.c). Plain
 * C without the game's headers: a test includes it alone.
 */

/* v brought into 0 to chunks * 0x800 - 1 (a terrain chunk is 0x800 across and
 * the map wraps); as it is when the map has no size. */
static inline int mapsLandmarkWrap(int v, int chunks) {
    int size = chunks * 0x800;

    if (chunks <= 0) {
        return v;
    }
    v %= size;
    return v < 0 ? v + size : v;
}

/* The place in world units of a landmark stored at (vx, vz) on a map of
 * chunksX x chunksZ chunks. The stored z is the world's: worldmapInitAllModels
 * has already negated the archive's, and renderWorldmapModels draws at the
 * stored z less the position's. */
static inline void mapsLandmarkPlace(int vx, int vz, int chunksX, int chunksZ, int* x, int* z) {
    *x = mapsLandmarkWrap(vx, chunksX);
    *z = mapsLandmarkWrap(vz, chunksZ);
}

#endif /* PORT_GAME_WORLDMAP_MAPSVIEW_PLACE_H */
