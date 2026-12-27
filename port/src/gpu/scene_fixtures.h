#ifndef SCENE_FIXTURES_H
#define SCENE_FIXTURES_H

#define SCENE_FIXTURES 4 /* MAX_FIXTURES in light.comp */

/* Fixed lights where the painted light has no position of its own. Locations
 * and reach are in field axes at the usual view scale of 3, measured from
 * the scene's own depth. Colour and power are in linear light. */
typedef struct {
    float x, y, z, radius;
    float red, green, blue, power;
} RoomLight;

typedef struct {
    int room, count;
    float sprites, scenery;
    RoomLight light[SCENE_FIXTURES];
} RoomFixtures;

static inline const RoomFixtures* roomFixtures(int room) {
    static const RoomFixtures places[] = {
        /* Lahan tavern: the tables, the bar and the window. */
        {9, 4, 0.92f, 0.93f, {
            {-854, -215, -129, 790, 1, 0.75f, 0.43f, 1.58f},
            {408, -232, -521, 570, 1, 0.59f, 0.21f, 1.72f},
            {855, -207, -689, 598, 1, 0.54f, 0.24f, 1.65f},
            {-217, -222, 912, 702, 0.55f, 0.73f, 1, 1.25f}}},
        /* The seated characters at the campfire have no shadow anchors. */
        {25, 1, 0.90f, 0, {{139, -120, -275, 1040, 1, 0.62f, 0.19f, 2.55f}}},
        /* The other view of the campsite mirrors the fire's room Z. */
        {26, 1, 0.90f, 0, {{139, -120, 275, 1040, 1, 0.62f, 0.19f, 2.55f}}},
        /* Dazil: gold at the display, cool light by the shelves. */
        {44, 2, 1, 1, {
            {-579, -185, -289, 728, 1, 0.65f, 0.19f, 2.5f},
            {401, -317, 3, 511, 0.4f, 0.68f, 1, 1.3f}}},
        /* Bart's briefing room: radar glass and the three amber indicators. */
        {78, 2, 0.84f, 0.70f, {
            {-561, -325, -66, 966, 0.21f, 1, 0.55f, 1.84f},
            {-927, -195, 768, 732, 1, 0.58f, 0.19f, 1.70f}}},
        /* The dock: ramp, rails and red marker. */
        {79, 4, 1, 1, {
            {25, -158, 2178, 488, 1, 0.86f, 0.42f, 2.6f},
            {-740, -114, 3480, 960, 0.15f, 0.58f, 1, 2.4f},
            {938, -186, 3433, 1121, 0.12f, 0.49f, 1, 2.3f},
            {1575, -106, 3202, 560, 1, 0.118f, 0.05f, 3.4f}}},
        /* Nisan cathedral: the side windows by the entrance, the foot of
         * the stained-glass beam in the aisle and the altar candles. */
        {95, 4, 0.80f, 0.60f, {
            {-1340, -465, -3410, 2040, 1, 0.75f, 0.49f, 1.55f},
            {1340, -465, -3410, 2040, 1, 0.75f, 0.49f, 1.55f},
            {0, -240, -348, 675, 1, 0.69f, 0.27f, 2.10f},
            {0, -1098, 3605, 1350, 1, 0.55f, 0.21f, 1.80f}}},
        /* Nisan's hidden dock has two red end caps and a narrow blue-lit
         * walkway. There is no amber boarding ramp in this view. */
        {96, 4, 0.95f, 0.90f, {
            {-330, -96, 1950, 565, 1, 0.118f, 0.05f, 3.10f},
            {330, -96, 1950, 565, 1, 0.118f, 0.05f, 3.10f},
            {-106, -145, 2820, 1010, 0.15f, 0.58f, 1, 2.40f},
            {110, -145, 3670, 1050, 0.12f, 0.49f, 1, 2.30f}}},
        /* Sophia's portrait in Nisan: the window beam over the carpet,
         * both pendants and the light reflected from the wall portrait. */
        {98, 4, 0.76f, 0.62f, {
            {0, -84, -174, 975, 1, 0.76f, 0.36f, 1.94f},
            {-315, -620, 327, 930, 1, 0.55f, 0.21f, 0.88f},
            {315, -620, 327, 930, 1, 0.55f, 0.21f, 0.88f},
            {0, -535, 680, 800, 1, 0.58f, 0.25f, 1.22f}}},
        /* Aveh audience hall: two paired pools along the blue braziers. */
        {150, 4, 0.85f, 0.53f, {
            {-480, -231, -2388, 1390, 0.12f, 0.48f, 1, 1.65f},
            {480, -231, -2388, 1390, 0.12f, 0.48f, 1, 1.65f},
            {-480, -231, -354, 1420, 0.12f, 0.48f, 1, 1.65f},
            {480, -231, -354, 1420, 0.12f, 0.48f, 1, 1.65f}}},
        /* Aveh banquet room: each pair of shades shares a pool. The
         * chandelier hangs above the table, well away from the doorway. */
        {151, 3, 0.78f, 0.69f, {
            {-925, -395, -1480, 1160, 1, 0.57f, 0.20f, 1.80f},
            {925, -395, -1480, 1160, 1, 0.57f, 0.20f, 1.80f},
            {0, -547, 0, 1400, 1, 0.80f, 0.50f, 1.70f}}},
        /* Sigmund's office: group the sixteen flames by quadrant. Keep
         * the pools tight so the gold pipes retain their dark edges. */
        {237, 4, 0.75f, 0.58f, {
            {-1208, -444, -234, 765, 1, 0.52f, 0.18f, 1.22f},
            {-1208, -444, 234, 765, 1, 0.52f, 0.18f, 1.22f},
            {-377, -444, -234, 765, 1, 0.52f, 0.18f, 1.22f},
            {-377, -444, 234, 765, 1, 0.52f, 0.18f, 1.22f}}},
        /* Maison's counter: the table lamp, the pendant above the bottles
         * and the cool light that falls beside the stool. */
        {282, 3, 0.86f, 0.72f, {
            {1353, -310, 1590, 720, 1, 0.66f, 0.29f, 2.05f},
            {903, -447, 1854, 840, 1, 0.82f, 0.51f, 1.42f},
            {1452, -414, 1092, 705, 0.26f, 0.66f, 1, 1.20f}}},
        /* Yggdrasil engine chamber: indicator lamps down either side,
         * the cool light on the catwalk and the engineers' console. */
        {295, 4, 0.80f, 0.70f, {
            {-1390, -172, -3430, 940, 1, 0.50f, 0.12f, 2.50f},
            {1390, -172, -3430, 940, 1, 0.50f, 0.12f, 2.50f},
            {0, -772, -3778, 1120, 0.86f, 0.89f, 1, 1.80f},
            {0, -296, -1920, 980, 1, 0.74f, 0.48f, 1.45f}}},
        /* Zeboim's first console room: two single tubes and a close pair.
         * The blue screen is on the back wall here. */
        {369, 4, 0.92f, 0.80f, {
            {-462, -372, -108, 730, 0.13f, 1, 0.64f, 1.50f},
            {-66, -372, -546, 660, 0.13f, 1, 0.64f, 1.30f},
            {330, -372, -438, 790, 0.13f, 1, 0.64f, 1.75f},
            {-96, -305, 557, 956, 0.14f, 0.38f, 1, 2.45f}}},
        /* Zeboim's second console room: two pools across the glass tubes, blue at the desk. */
        {373, 3, 0.92f, 0.80f, {
            {-498, -372, 38, 730, 0.13f, 1, 0.64f, 1.70f},
            {-54, -372, -410, 905, 0.13f, 1, 0.64f, 2.03f},
            {326, -305, 461, 956, 0.14f, 0.38f, 1, 2.45f}}},
        /* Zeboim at Christmas: the two uplights facing the crowd and the
         * fountain. The moving ornaments stay out of the light selection. */
        {400, 3, 0.91f, 0.78f, {
            {432, -206, -432, 1350, 1, 0.77f, 0.35f, 2.30f},
            {432, -206, 1728, 1350, 1, 0.77f, 0.35f, 2.30f},
            {-648, -348, 648, 1575, 0.09f, 0.67f, 1, 2.15f}}},
        /* Shevat tactical consoles: light the fixed ring evenly as the
         * individual translucent panels appear and disappear. */
        {460, 4, 0.75f, 0.48f, {
            {-520, -225, 0, 720, 0.10f, 1, 0.83f, 1.10f},
            {520, -225, 0, 720, 0.10f, 1, 0.83f, 1.10f},
            {0, -225, -520, 720, 0.10f, 1, 0.83f, 1.10f},
            {0, -225, 520, 720, 0.10f, 1, 0.83f, 1.10f}}},
        /* Taura's garden: two high lanterns and the amber light in the
         * door. The fireflies are free to move through the dark path. */
        {614, 3, 0.88f, 0.68f, {
            {-1270, -480, -123, 1080, 1, 0.77f, 0.43f, 1.85f},
            {-1270, -480, -1169, 1080, 1, 0.77f, 0.43f, 1.85f},
            {-1570, -230, -647, 1440, 1, 0.46f, 0.13f, 2.25f}}},
        /* Taura's nanoreactor: the contents bob inside the fixed tanks.
         * Keep the two pools gentle where they meet on the bright glass. */
        {616, 2, 0.44f, 0.72f, {
            {-660, -330, 0, 1070, 0.68f, 1, 0.28f, 1.24f},
            {-132, -330, 0, 1070, 0.68f, 1, 0.28f, 1.24f}}},
        /* Lacan's memory has the same window and pendants as field 98.
         * The canvas is on an easel and the scene is already golden. */
        {670, 4, 0.55f, 0.42f, {
            {0, -84, -174, 975, 1, 0.76f, 0.36f, 1.42f},
            {-315, -620, 327, 930, 1, 0.55f, 0.21f, 0.65f},
            {315, -620, 327, 930, 1, 0.55f, 0.21f, 0.65f},
            {226, -142, 320, 475, 1, 0.58f, 0.25f, 0.82f}}},
    };
    for (unsigned i = 0; i < sizeof(places) / sizeof(places[0]); ++i)
        if (places[i].room == room) return &places[i];
    return 0;
}

/* FIXTURE_SLOT, two vec4s per source. Apply the view of the frame being
 * drawn, including the interpolated camera of an intermediate frame. */
static inline void fixturesInView(float* dst, const RoomFixtures* lights, float scale,
                                  const float rotation[3][3], const float translation[3]) {
    for (int i = 0; i < lights->count; ++i, dst += 8) {
        const RoomLight* s = &lights->light[i];
        for (int j = 0; j < 3; ++j) {
            const float* r = rotation[j];
            dst[j] = translation[j] + scale * (r[0] * s->x + r[1] * s->y + r[2] * s->z);
        }
        dst[3] = scale * s->radius;
        dst[4] = s->red;
        dst[5] = s->green;
        dst[6] = s->blue;
        dst[7] = s->power;
    }
}

#endif /* SCENE_FIXTURES_H */
