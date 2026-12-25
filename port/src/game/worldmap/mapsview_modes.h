#ifndef PORT_GAME_WORLDMAP_MAPSVIEW_MODES_H
#define PORT_GAME_WORLDMAP_MAPSVIEW_MODES_H

/*
 * The world maps the map viewer lists and the mode each one starts in
 * (mapsview.c). Plain C without the game's headers: a test includes it alone.
 *
 * Story stages are story progress values, 0 and up. The special maps are
 * modes 8 to 18, each with a configuration of its own (initWorldMap takes row
 * mode + 1); an entry of the list holds one as its negative.
 */

#define MAPS_WORLD_MODE_FIRST 8
#define MAPS_WORLD_MODE_LAST 18

/* The world map mode a list entry starts in: 8 to 18 for -8 to -18, else 1
 * (walking, at a story stage). */
static inline int mapsWorldMode(int progress) {
    return progress <= -MAPS_WORLD_MODE_FIRST && progress >= -MAPS_WORLD_MODE_LAST ? -progress : 1;
}

/* The list, at most max entries (1 or more) into out: the progress each story
 * stage starts from, then the special maps. mapping is initWorldMap's table,
 * ended by 0xFFFF. Returns how many. */
static inline int mapsWorldStageList(const unsigned short* mapping, int* out, int max) {
    int n = 0;
    int mode;

    /* configuration k from mapping[k] (k = 0: from 0) to mapping[k + 1] */
    out[n++] = 0;
    while (n < max && n < 16 && mapping[n] != 0xFFFF) {
        out[n] = mapping[n];
        n++;
    }
    for (mode = MAPS_WORLD_MODE_FIRST; mode <= MAPS_WORLD_MODE_LAST && n < max; mode++) {
        out[n++] = -mode;
    }
    return n;
}

#endif /* PORT_GAME_WORLDMAP_MAPSVIEW_MODES_H */
