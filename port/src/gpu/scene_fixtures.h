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
        /* Aveh audience hall: two paired pools along the blue braziers. */
        {150, 4, 0.85f, 0.53f, {
            {-480, -231, -2388, 1390, 0.12f, 0.48f, 1, 1.65f},
            {480, -231, -2388, 1390, 0.12f, 0.48f, 1, 1.65f},
            {-480, -231, -354, 1420, 0.12f, 0.48f, 1, 1.65f},
            {480, -231, -354, 1420, 0.12f, 0.48f, 1, 1.65f}}},
        /* Zeboim ruins: two pools across the glass tubes, blue at the desk. */
        {373, 3, 0.92f, 0.80f, {
            {-498, -372, 38, 730, 0.13f, 1, 0.64f, 1.70f},
            {-54, -372, -410, 905, 0.13f, 1, 0.64f, 2.03f},
            {326, -305, 461, 956, 0.14f, 0.38f, 1, 2.45f}}},
        /* Taura's nanoreactor: the contents bob inside the fixed tanks.
         * Keep the two pools gentle where they meet on the bright glass. */
        {616, 2, 0.44f, 0.72f, {
            {-660, -330, 0, 1070, 0.68f, 1, 0.28f, 1.24f},
            {-132, -330, 0, 1070, 0.68f, 1, 0.28f, 1.24f}}},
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
