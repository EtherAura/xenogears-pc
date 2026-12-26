/* The fields that are outdoors, where cloud shadows fall (xg-rgcf.5.17).
 *
 * The game marks no field as indoors or outdoors, so this list was made by
 * looking: every field of the US release started once, standing still, its
 * picture judged by eye (and those that show nothing on disc 1 tried on disc
 * 2). A field whose scenery lies under the open sky by day is on it (a town's
 * streets, a forest, a desert, a ship's deck); a room, a cave, a cockpit, a
 * covered hall, a scene at night, a picture or a view of the sky alone is
 * not. Field numbers are the game's own (the field file's index; the Japanese
 * release's world map leads into the same fields). A picture alone can
 * mislead, so read what is said there too: the Stalactite Cavern (64 to 72),
 * green and dark, passed for a forest at first, and 23, Blackmoon Forest's
 * large tree, shows nothing but its ground when it is started alone. Correct a
 * field by adding or removing its number here; keep the list sorted.
 */
#ifndef OUTDOOR_FIELDS_H
#define OUTDOOR_FIELDS_H

static const unsigned short outdoorFields[] = {
    1, 15, 17, 22, 23, 24, 35, 39, 46, 47, 48, 49,
    50, 51, 52, 53, 59, 61, 62, 63, 73, 93, 94, 101,
    102, 103, 124, 125, 131, 132, 133, 134, 161, 175, 178, 180,
    181, 182, 183, 184, 185, 186, 187, 188, 189, 190, 191, 192,
    194, 195, 196, 198, 199, 234, 277, 278, 280, 281, 285, 297,
    308, 311, 316, 318, 319, 320, 326, 333, 335, 402, 411, 421,
    423, 424, 456, 473, 474, 483, 652, 664, 672, 681, 700, 720,
    729,
};

/* Whether field `field` is outdoors (a binary search of the list). */
static int fieldOutdoors(int field) {
    int lo = 0, hi = (int)(sizeof(outdoorFields) / sizeof(outdoorFields[0])) - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (outdoorFields[mid] == field) return 1;
        if (outdoorFields[mid] < field) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}

/* Of the outdoor fields, those whose fill below the horizon (where nothing is
 * drawn) is no sea: no sea glints there (xg-hya0). Found the same way: every
 * outdoor field started with water glints Strong and with them off, judged by
 * eye where they fell on the fill. Up in the sky: Shevat's 423, 424, 456 and
 * 473 sparkled, and 421 is its tower above the clouds. 681, the misty field
 * of Lacan's memories, is no water either. The seas they fell on (297, 308,
 * 311, 319, 333, 335) keep them. */
static const unsigned short noSeaFields[] = {
    421, 423, 424, 456, 473, 681,
};

/* Whether field `field`'s fill below the horizon is no sea (a search of the list). */
static int fieldNoSea(int field) {
    for (int i = 0; i < (int)(sizeof(noSeaFields) / sizeof(noSeaFields[0])); i++)
        if (noSeaFields[i] == field) return 1;
    return 0;
}

/* Of the outdoor fields, those that show one painted view of the place, all
 * of it at the focus: nothing in them is far, so their sky is told by its
 * colours alone (light.comp skyKept, xg-rgcf.5.34). Found by looking at every
 * outdoor field's depth. */
static const unsigned short paintedFields[] = {
    39, 73,
};

/* Whether field `field` is a painted view (a search of the list). */
static int fieldPainted(int field) {
    for (int i = 0; i < (int)(sizeof(paintedFields) / sizeof(paintedFields[0])); i++)
        if (paintedFields[i] == field) return 1;
    return 0;
}

/* Of the outdoor fields, those under the wide open sky: at sea, on a ship's
 * deck, up in the sky, in the desert, in the snow, a town's map seen from
 * high above. No light shafts there, nor on the world map (xg-rgcf.5.47):
 * with nothing overhead for the light to break through, they lay over the
 * sky, the sea and the sand like a light rain. Rooms, caves, woods and towns
 * keep them. Judged by eye, every outdoor field with the shafts and without. */
static const unsigned short openFields[] = {
    17, 39, 46, 47, 48, 49, 50, 51, 52, 53, 59, 61,
    62, 63, 73, 94, 101, 161, 178, 180, 181, 182, 183, 184,
    185, 186, 187, 188, 189, 190, 191, 192, 194, 198, 234, 277,
    278, 280, 281, 285, 297, 308, 311, 319, 333, 402, 411, 421,
    423, 424, 456, 473, 483, 652, 681, 700,
};

/* Whether field `field` is under the wide open sky (a search of the list). */
static int fieldOpenSky(int field) {
    for (int i = 0; i < (int)(sizeof(openFields) / sizeof(openFields[0])); i++)
        if (openFields[i] == field) return 1;
    return 0;
}

/* Of the outdoor fields, the forests, where the shadows of leaves lie in place
 * of the clouds' (xg-rgcf.5.36): the mountain path under the trees (15),
 * Citan's garden (17), Blackmoon Forest by day (22 to 24) and the clearing of
 * Fei's memories (664). */
static const unsigned short forestFields[] = {
    15, 17, 22, 23, 24, 664,
};

/* Whether field `field` is a forest (a search of the list). */
static int fieldForest(int field) {
    for (int i = 0; i < (int)(sizeof(forestFields) / sizeof(forestFields[0])); i++)
        if (forestFields[i] == field) return 1;
    return 0;
}

#endif
