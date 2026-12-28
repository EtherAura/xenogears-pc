/* What the polygons in a scene's picture span (scene_span.h): a painted view's
 * depths, corners and focus, whatever is drawn beside the picture. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "gpu/scene_span.h"
#include "test/check.h"

static int checks;

enum { ROWS = 224, FAR = 4000, NEAR = 900, MARGIN = 1 /* scene.c COVER_MARGIN */ };

/* Half a w:h screen's width, PS1 pixels of a 320-wide picture. */
static float screenHalf(int w, int h) { return 1920.0f * (float)w / (float)h / 8.0f / 2.0f; }

static void quad(SceneVertex v[4], float x0, float y0, float x1, float y1, float z) {
    v[0] = (SceneVertex){x0, y0, z};
    v[1] = (SceneVertex){x1, y0, z};
    v[2] = (SceneVertex){x0, y1, z};
    v[3] = (SceneVertex){x1, y1, z};
}

static void addQuad(SceneSpan* s, SceneArea picture, float x0, float y0, float x1, float y1, float z, int figure) {
    SceneVertex v[4];
    quad(v, x0, y0, x1, y1, z);
    sceneSpanAdd(s, picture, v, 4, figure);
}

static int corner(const SceneSpan* s, int k, float x, float y) { return s->corner[k][0] == x && s->corner[k][1] == y; }

/* The corners of an upright rectangle. */
static int corners(const SceneSpan* s, float x0, float y0, float x1, float y1) {
    return s->corners && corner(s, 0, x0, y0) && corner(s, 1, x1, y1) && corner(s, 2, x1, y0) && corner(s, 3, x0, y1);
}

static int screen(int w, int h) {
    /* The frame, a multiple of four pixels beside the 4:3 picture, at a place in the wide target. */
    float half = screenHalf(w, h), shown = screenHalf(16, 9);
    float width = 320.0f + 2.0f * (float)(((int)ceilf(half - 160.0f) + 3) & ~3);
    SceneArea frame = {8, 256, 8 + width, 256 + ROWS};
    SceneArea p = scenePicture(frame, shown + MARGIN);
    float middle = 8 + 0.5f * width;
    CHECK(p.x0 == middle - (shown + MARGIN) && p.x1 == middle + (shown + MARGIN) && p.y0 == frame.y0 && p.y1 == frame.y1);

    /* The painting: narrower than the picture, taller than the frame. */
    float x0 = middle - 170, x1 = middle + 175, y0 = frame.y0 - 20, y1 = frame.y1 + 30;
    SceneSpan alone = {0};
    addQuad(&alone, p, x0, y0, x1, y1, FAR, 0);
    CHECK(alone.nearest == FAR && alone.farthest == FAR && corners(&alone, x0, y0, x1, y1));

    /* A near polygon wholly outside the picture, on the frame or past it. */
    const float outside[5][4] = {{p.x1 + 1, p.y0 + 40, p.x1 + 90, p.y1 - 40}, {p.x0 - 90, p.y0 + 40, p.x0 - 1, p.y1 - 40},
                                 {middle - 50, p.y0 - 90, middle + 50, p.y0 - 1}, {middle - 50, p.y1 + 1, middle + 50, p.y1 + 90},
                                 {frame.x1 + 200, p.y0, frame.x1 + 300, p.y1}};
    for (int k = 0; k < 5; k++) {
        SceneSpan s = alone;
        addQuad(&s, p, outside[k][0], outside[k][1], outside[k][2], outside[k][3], NEAR, 0);
        CHECK(memcmp(&s, &alone, sizeof(s)) == 0);
        SceneSpan first = {0};
        addQuad(&first, p, outside[k][0], outside[k][1], outside[k][2], outside[k][3], NEAR, 0);
        CHECK(first.nearest == 0 && first.farthest == 0 && !first.corners);
        addQuad(&first, p, x0, y0, x1, y1, FAR, 0);
        CHECK(memcmp(&first, &alone, sizeof(first)) == 0);
    }

    /* The same polygon reaching into the picture, and only touching the side of
     * what is shown of it, right and left: counted. */
    const float reaching[4][2] = {{middle + shown - 5, middle + shown + 90}, {middle + shown, middle + shown + 90},
                                  {middle - shown - 90, middle - shown + 5}, {middle - shown - 90, middle - shown}};
    for (int k = 0; k < 4; k++) {
        SceneSpan s = alone;
        addQuad(&s, p, reaching[k][0], p.y0 + 40, reaching[k][1], p.y1 - 40, NEAR, 0);
        CHECK(s.nearest == NEAR && s.farthest == FAR);
        CHECK(memcmp(s.corner, alone.corner, sizeof(s.corner)) != 0);
    }
    /* Along the edge of the area itself it has no pixel in it: not counted. */
    const float along[4][4] = {{p.x1, p.y0, p.x1 + 9, p.y1}, {p.x0 - 9, p.y0, p.x0, p.y1},
                               {middle, p.y0 - 9, middle + 9, p.y0}, {middle, p.y1, middle + 9, p.y1 + 9}};
    for (int k = 0; k < 4; k++) {
        SceneSpan s = alone;
        addQuad(&s, p, along[k][0], along[k][1], along[k][2], along[k][3], NEAR, 0);
        CHECK(memcmp(&s, &alone, sizeof(s)) == 0);
    }

    /* A figure in the picture: its depths, not its corners. Beside it: neither. */
    SceneSpan s = alone;
    addQuad(&s, p, p.x0 - 400, p.y0 - 400, middle, p.y1, NEAR, 1);
    CHECK(s.nearest == NEAR && s.farthest == FAR && corners(&s, x0, y0, x1, y1));
    s = alone;
    addQuad(&s, p, p.x1 + 2, p.y0, p.x1 + 40, p.y1, NEAR, 1);
    CHECK(memcmp(&s, &alone, sizeof(s)) == 0);
    s = (SceneSpan){0};
    addQuad(&s, p, middle - 10, p.y0 + 10, middle + 10, p.y0 + 90, NEAR, 1);
    CHECK(s.nearest == NEAR && s.farthest == NEAR && !s.corners);
    return 0;
}

/* The scenery's own depths. */
static int scenery(const SceneSpan* s, float nearest, float farthest) {
    return s->sceneryNearest == nearest && s->sceneryFarthest == farthest;
}

/* The picture of a 16:9 frame's second buffer, and the 4:3 one in it. */
static const SceneArea PICTURE = {0, 256, 432, 480}, NARROW = {56, 256, 376, 480};
enum { LOOK_AT = 1597, DESERT = 1590 };

/* Bart's desert as the log has it with the camera drawn back: four by four
 * quads at one depth, a hair nearer than the look-at point. */
static void desert(SceneSpan* s, float z) {
    static const float x[5] = {42, 129, 216, 302, 389}, y[5] = {229, 294, 359, 424, 490};
    for (int k = 0; k < 16; k++) addQuad(s, PICTURE, x[k % 4], y[k / 4], x[k % 4 + 1], y[k / 4 + 1], z, 0);
}

/* What is before and behind it: two Gears, blown sand, the hidden party and its shadow. */
static void desertFigures(SceneSpan* s) {
    static const float at[8][5] = {{107, 374, 268, 486, 1045}, {272, 315, 355, 537, 1443}, {42, 392, 74, 424, 2490},
                                   {169, 391, 187, 409, 4518}, {-29, 383, 26, 438, 1634}, {-20, 300, 80, 400, 891},
                                   {206, 423, 224, 455, 2340}, {209, 449, 222, 453, 2286}};
    for (int k = 0; k < 8; k++) addQuad(s, PICTURE, at[k][0], at[k][1], at[k][2], at[k][3], at[k][4], 1);
}

/* A painting with figures in front of it. */
static int figures(void) {
    /* The painting alone, as it is measured. */
    SceneSpan alone = {0};
    desert(&alone, DESERT);
    CHECK(alone.nearest == DESERT && alone.farthest == DESERT && scenery(&alone, DESERT, DESERT));
    CHECK(corners(&alone, 42, 229, 389, 490));

    /* The figures drawn before it, after it and on both sides of it: they
     * count for the depths over everything, and the scenery's depths and
     * corners are the painting's. */
    for (int order = 1; order < 4; order++) {
        SceneSpan s = {0};
        if (order & 1) desertFigures(&s);
        desert(&s, DESERT);
        if (order & 2) desertFigures(&s);
        CHECK(s.nearest == 891 && s.farthest == 4518 && scenery(&s, DESERT, DESERT));
        CHECK(memcmp(s.corner, alone.corner, sizeof(s.corner)) == 0);
        for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
            CHECK(scenePainted(&s, NARROW, LOOK_AT, before) == SCENE_PAINTED_BEHIND);
    }

    /* Figures without scenery: depths, and never a painted view. */
    SceneSpan s = {0};
    desertFigures(&s);
    CHECK(s.nearest == 891 && s.farthest == 4518 && scenery(&s, 0, 0) && !s.corners);
    for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
        CHECK(scenePainted(&s, NARROW, LOOK_AT, before) == SCENE_NOT_PAINTED);
    s = (SceneSpan){0};
    addQuad(&s, PICTURE, -100, 100, 600, 600, 5000, 1); /* one that covers the picture, far off */
    CHECK(scenePainted(&s, NARROW, LOOK_AT, SCENE_PAINTED) == SCENE_NOT_PAINTED);

    /* A Gear walks in from the left, across and out at the right, over both
     * of the painting's edges, and sand blows by: the answer and the corners,
     * so the scale, never change. */
    for (int x = -200; x < 640; x += 7) {
        s = (SceneSpan){0};
        desert(&s, DESERT);
        addQuad(&s, PICTURE, (float)x, 300, (float)x + 150, 520, 600, 1);
        addQuad(&s, PICTURE, (float)(400 - x), 270, (float)(430 - x), 300, 24, 1);
        CHECK(scenePainted(&s, NARROW, LOOK_AT, SCENE_PAINTED_BEHIND) == SCENE_PAINTED_BEHIND);
        CHECK(memcmp(s.corner, alone.corner, sizeof(s.corner)) == 0);
    }

    /* Scenery in front of it, small as it may be, spoils it still, drawn
     * before it or after; and so does scenery behind it that shows beside it. */
    static const float other[3][5] = {{200, 440, 230, 500, 1200}, {60, 256, 90, 480, 1500}, {395, 300, 425, 420, 2400}};
    for (int k = 0; k < 6; k++) {
        const float* o = other[k / 2];
        s = (SceneSpan){0};
        if (k & 1) addQuad(&s, PICTURE, o[0], o[1], o[2], o[3], o[4], 0);
        desert(&s, DESERT);
        if (!(k & 1)) addQuad(&s, PICTURE, o[0], o[1], o[2], o[3], o[4], 0);
        desertFigures(&s);
        CHECK(scenery(&s, o[4] < DESERT ? o[4] : DESERT, o[4] > DESERT ? o[4] : DESERT));
        for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
            CHECK(scenePainted(&s, NARROW, LOOK_AT, before) == SCENE_NOT_PAINTED);
    }

    /* A new scene starts empty: a room after the painting has nothing of it. */
    s = (SceneSpan){0};
    CHECK(s.nearest == 0 && scenery(&s, 0, 0) && !s.corners && !scenePainted(&s, NARROW, LOOK_AT, SCENE_PAINTED_BEHIND));
    addQuad(&s, PICTURE, -45, 240, 504, 520, 2334, 0);
    CHECK(scenery(&s, 2334, 2334));
    return 0;
}

/* A span given by its numbers: everything's, the scenery's, corners in the 4:3 picture's rows and past them. */
static SceneSpan numbers(float nearest, float farthest, float sceneryNearest, float sceneryFarthest) {
    return (SceneSpan){nearest, farthest, sceneryNearest, sceneryFarthest, 0, 1, {{42, 229}, {389, 490}, {389, 229}, {42, 490}}, {0}};
}

/* Which scenes are a painted view. */
static int decision(void) {
    /* A sky drawn on the screen, alone (field 183 between two Gears) or with a
     * Gear or an airship in it (fields 28 and 271): one depth, all over a
     * frame of any width. No painting, whatever was before. */
    SceneSpan sky = {0};
    addQuad(&sky, PICTURE, 0, 256, 856, 559, 29176, SCENE_SKY);
    CHECK(sky.sky && scenery(&sky, 29176, 29176) && corners(&sky, 0, 256, 856, 559));
    for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
        CHECK(scenePainted(&sky, NARROW, 3080, before) == SCENE_NOT_PAINTED);
    addQuad(&sky, PICTURE, 150, 300, 280, 330, 13000, SCENE_FIGURE);
    for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
        CHECK(scenePainted(&sky, NARROW, 3080, before) == SCENE_NOT_PAINTED);
    /* Nor when what is before it is nearly as far away: field 271's airship
     * flies off until both lie at one depth, to PAINTING_FLAT. A figure or scenery. */
    for (int kind = SCENE_SCENERY; kind <= SCENE_FIGURE; kind++) {
        SceneSpan far = {0};
        addQuad(&far, PICTURE, 0, 256, 856, 559, 29176, SCENE_SKY);
        addQuad(&far, PICTURE, 200, 340, 230, 350, 25371, kind);
        CHECK(far.sky && far.nearest == 25371 && far.farthest == 29176 && far.farthest <= far.nearest * PAINTING_FLAT);
        for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
            CHECK(scenePainted(&far, NARROW, 3080, before) == SCENE_NOT_PAINTED);
        /* All of its way there, each scene's answer the next one's `before`. */
        int before = SCENE_NOT_PAINTED;
        for (int z = 13000; z <= 29000; z += 250) {
            SceneSpan s = {0};
            addQuad(&s, PICTURE, 0, 256, 856, 559, 29176, SCENE_SKY);
            addQuad(&s, PICTURE, 200, 340, 230, 350, (float)z, kind);
            before = scenePainted(&s, NARROW, 3080, before);
            CHECK(before == SCENE_NOT_PAINTED);
        }
    }

    /* The hangar field 73 cuts to, and another shot of it: at once, whatever was before. */
    SceneSpan hangar = numbers(2334, 6406, 2334, 6406), closer = numbers(755, 5087, 755, 5087);
    for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++) {
        CHECK(scenePainted(&hangar, NARROW, 3076, before) == SCENE_NOT_PAINTED);
        CHECK(scenePainted(&closer, NARROW, 3074, before) == SCENE_NOT_PAINTED);
    }
    /* A cut from it to a shallow room, within PAINTING_HELD: nothing is held. */
    SceneSpan shallow = numbers(3000, 4200, 3000, 4200);
    CHECK(scenePainted(&shallow, NARROW, 3500, SCENE_PAINTED_BEHIND) == SCENE_NOT_PAINTED);
    CHECK(scenePainted(&shallow, NARROW, 2000, SCENE_PAINTED_BEHIND) == SCENE_NOT_PAINTED);

    /* A room whose visible scenery is one far wall, figures in front of it:
     * seen the least bit from the side or from above it is no painting. */
    SceneSpan wall = numbers(900, 4060, 4000, 4060);
    CHECK(scenePainted(&wall, NARROW, 900, SCENE_NOT_PAINTED) == SCENE_NOT_PAINTED);
    CHECK(scenePainted(&wall, NARROW, 900, SCENE_PAINTED_BEHIND) == SCENE_NOT_PAINTED);
    /* Seen square: not when it ends above the picture's lower edge, or inside one of the others. */
    SceneSpan square = numbers(900, 4000, 4000, 4000);
    CHECK(scenePainted(&square, NARROW, 900, SCENE_NOT_PAINTED) == SCENE_PAINTED_BEHIND);
    for (int k = 0; k < 4; k++) {
        for (int axis = 0; axis < 2; axis++) {
            SceneSpan s = square;
            s.corner[k][axis] = 300;
            CHECK(!sceneSpanCovers(&s, NARROW) && scenePainted(&s, NARROW, 900, SCENE_PAINTED_BEHIND) == SCENE_NOT_PAINTED);
        }
    }
    /* Nor nearer than the look-at point by more than the desert is. */
    CHECK(scenePainted(&square, NARROW, 4018, SCENE_NOT_PAINTED) == SCENE_PAINTED_BEHIND);
    CHECK(scenePainted(&square, NARROW, 4100, SCENE_NOT_PAINTED) == SCENE_NOT_PAINTED);

    /* Paintings with nothing in front: Dazil's dig, first and last, and Lahan's overview. */
    SceneSpan dig = numbers(6390, 6778, 6390, 6778), digLast = numbers(9526, 10165, 9526, 10165);
    SceneSpan lahan = numbers(4547, 4923, 4547, 4923);
    CHECK(scenePainted(&dig, NARROW, 4609, SCENE_NOT_PAINTED) == SCENE_PAINTED);
    CHECK(scenePainted(&digLast, NARROW, 4609, SCENE_PAINTED) == SCENE_PAINTED);
    CHECK(scenePainted(&lahan, NARROW, 4406, SCENE_NOT_PAINTED) == SCENE_PAINTED);
    /* At the look-at point, and not square: none. */
    CHECK(scenePainted(&lahan, NARROW, 4547, SCENE_NOT_PAINTED) == SCENE_NOT_PAINTED);

    /* Held: Lahan's fires, a tenth nearer than the painting and before the
     * look-at point, as scenery or as figures; not from the start, and not
     * over the cut to the village. */
    SceneSpan fires = numbers(4092, 4923, 4092, 4923), sprites = numbers(4092, 4923, 4547, 4923);
    SceneSpan village = numbers(1500, 4600, 1500, 4600);
    CHECK(scenePainted(&fires, NARROW, 4406, SCENE_PAINTED) == SCENE_PAINTED);
    CHECK(scenePainted(&sprites, NARROW, 4406, SCENE_PAINTED) == SCENE_PAINTED);
    CHECK(scenePainted(&fires, NARROW, 4406, SCENE_NOT_PAINTED) == SCENE_NOT_PAINTED);
    CHECK(scenePainted(&fires, NARROW, 4406, SCENE_PAINTED_BEHIND) == SCENE_NOT_PAINTED);
    CHECK(scenePainted(&village, NARROW, 1600, SCENE_PAINTED) == SCENE_NOT_PAINTED);
    /* A figure walks in close by, and out again. */
    SceneSpan walker = numbers(900, 10165, 9526, 10165);
    CHECK(scenePainted(&walker, NARROW, 4609, SCENE_PAINTED) == SCENE_PAINTED);
    CHECK(scenePainted(&digLast, NARROW, 4609, scenePainted(&walker, NARROW, 4609, SCENE_PAINTED)) == SCENE_PAINTED);
    CHECK(scenePainted(&walker, NARROW, 4609, SCENE_NOT_PAINTED) == SCENE_NOT_PAINTED);
    return 0;
}

/* The depth a scene is focused on. */
static int focus(void) {
    enum { AT = 4609, CRANE = 5708 };
    /* Dazil's dig on a wide frame: the painting, and a crane beside the
     * picture that is nearer. Sharp is the painting. */
    SceneSpan dig = {0};
    SceneVertex v[4];
    quad(v, -40, 230, 470, 500, 9526);
    v[2].z = v[3].z = 10165;
    sceneSpanAdd(&dig, PICTURE, v, 4, SCENE_SCENERY);
    addQuad(&dig, PICTURE, 440, 260, 600, 480, CRANE, SCENE_SCENERY);
    CHECK(dig.nearest == 9526 && dig.farthest == 10165);
    int painting = scenePainted(&dig, NARROW, AT, SCENE_NOT_PAINTED);
    CHECK(painting == SCENE_PAINTED);
    CHECK(sceneFocus(&dig, painting, CRANE, AT) == 9526);
    CHECK(sceneFocus(&dig, SCENE_PAINTED_BEHIND, CRANE, AT) == 9526);
    /* The crane nearer than the look-at point: the same. */
    CHECK(sceneFocus(&dig, painting, 3000, AT) == 9526);
    /* Nothing beside it. */
    CHECK(sceneFocus(&dig, painting, 9526, AT) == 9526);

    /* The same scene when it is no painted view: the nearest of everything. */
    CHECK(sceneFocus(&dig, SCENE_NOT_PAINTED, CRANE, AT) == CRANE);
    CHECK(sceneFocus(&dig, SCENE_NOT_PAINTED, 3000, AT) == AT);
    /* Nothing in the picture. */
    SceneSpan none = {0};
    CHECK(sceneFocus(&none, SCENE_NOT_PAINTED, CRANE, AT) == CRANE);

    /* A figure in the picture nearer than the look-at point: that point. */
    SceneSpan walker = numbers(900, 10165, 9526, 10165);
    CHECK(sceneFocus(&walker, scenePainted(&walker, NARROW, AT, SCENE_PAINTED), 900, AT) == AT);
    /* Bart's desert, a hair nearer than it, alone and behind its figures. */
    for (int k = 0; k < 2; k++) {
        SceneSpan s = {0};
        desert(&s, DESERT);
        if (k) desertFigures(&s);
        painting = scenePainted(&s, NARROW, LOOK_AT, SCENE_NOT_PAINTED);
        CHECK(painting == SCENE_PAINTED_BEHIND && sceneFocus(&s, painting, s.nearest, LOOK_AT) == LOOK_AT);
    }

    /* Everything nearer than the look-at point, or at it, and nothing drawn: that point. */
    SceneSpan near = numbers(900, 4000, 900, 4000), at = numbers(AT, AT, AT, AT);
    for (int kind = SCENE_NOT_PAINTED; kind <= SCENE_PAINTED_BEHIND; kind++) {
        CHECK(sceneFocus(&near, kind, 900, AT) == AT);
        CHECK(sceneFocus(&at, kind, AT, AT) == AT);
        CHECK(sceneFocus(&none, kind, 0, AT) == AT);
    }
    return 0;
}

/* A quad over the whole picture that the GTE never projected, as gp0.c tells it:
 * semi-transparent (a flash, a fade) or not. */
static void screenQuad(SceneSpan* s, float z, int blended) {
    addQuad(s, PICTURE, 0, 256, 432, 480, z, sceneKind(0, 0, blended));
}

/* Dazil's dig, not quite square to the camera. */
static void dazil(SceneSpan* s) {
    SceneVertex v[4];
    quad(v, -40, 230, 470, 500, 9526);
    v[2].z = v[3].z = 10165;
    sceneSpanAdd(s, PICTURE, v, 4, SCENE_SCENERY);
}

/* A flash or a fade over the picture. */
static int overlays(void) {
    enum { AT = 4609 };
    static const float slot[4] = {8, 5000, 9800, 29176}; /* nearer than the paintings, among them and farther */

    /* Over a painting, drawn after it or before: nothing of the view changes,
     * and the focus is the painting's, near as the flash's slot may be. */
    SceneSpan alone = {0};
    dazil(&alone);
    CHECK(scenePainted(&alone, NARROW, AT, SCENE_NOT_PAINTED) == SCENE_PAINTED);
    for (int k = 0; k < 8; k++) {
        float z = slot[k / 2];
        SceneSpan s = {0};
        if (k & 1) screenQuad(&s, z, 1);
        dazil(&s);
        if (!(k & 1)) screenQuad(&s, z, 1);
        int painting = scenePainted(&s, NARROW, AT, SCENE_PAINTED);
        CHECK(painting == SCENE_PAINTED && scenePainted(&s, NARROW, AT, SCENE_NOT_PAINTED) == SCENE_PAINTED);
        CHECK(memcmp(s.corner, alone.corner, sizeof(s.corner)) == 0 && scenery(&s, 9526, 10165));
        CHECK(sceneFocus(&s, painting, z < 9526 ? z : 9526, AT) == 9526);
        CHECK(memcmp(&s, &alone, sizeof(s)) == 0);
    }

    /* Over one with figures in front of it. */
    alone = (SceneSpan){0};
    desert(&alone, DESERT);
    desertFigures(&alone);
    for (int k = 0; k < 8; k++) {
        float z = slot[k / 2];
        SceneSpan s = {0};
        if (k & 1) screenQuad(&s, z, 1);
        desert(&s, DESERT);
        desertFigures(&s);
        if (!(k & 1)) screenQuad(&s, z, 1);
        int painting = scenePainted(&s, NARROW, LOOK_AT, SCENE_PAINTED_BEHIND);
        CHECK(painting == SCENE_PAINTED_BEHIND);
        CHECK(memcmp(s.corner, alone.corner, sizeof(s.corner)) == 0 && scenery(&s, DESERT, DESERT));
        CHECK(sceneFocus(&s, painting, z < 891 ? z : 891, LOOK_AT) == LOOK_AT);
        CHECK(memcmp(&s, &alone, sizeof(s)) == 0);
    }

    /* An opaque one is a sky and ends the view, with a flash over it (or
     * behind it) or without; so does a sky with nothing before it. */
    for (int k = 0; k < 12; k++) {
        int painted = k / 6, flash = k % 3;
        SceneSpan s = {0};
        if (flash == 1) screenQuad(&s, 29176, 1);
        screenQuad(&s, 29176, 0);
        if (painted) dazil(&s);
        if (k / 3 % 2) desertFigures(&s);
        if (flash == 2) screenQuad(&s, 8, 1);
        CHECK(s.sky && s.sceneryFarthest == 29176);
        for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
            CHECK(scenePainted(&s, NARROW, AT, before) == SCENE_NOT_PAINTED);
    }

    /* A flash alone, or over figures alone: no scenery, and no painted view. */
    for (int k = 0; k < 8; k++) {
        SceneSpan s = {0};
        if (k & 1) desertFigures(&s);
        screenQuad(&s, slot[k / 2], 1);
        CHECK(!s.sky && !s.corners && scenery(&s, 0, 0) && s.nearest == (k & 1 ? 891 : 0));
        for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
            CHECK(scenePainted(&s, NARROW, AT, before) == SCENE_NOT_PAINTED);
    }

    /* A semi-transparent polygon with a depth of its own is what it was: part
     * of the room, as a painting's fires, or a figure. */
    for (int blended = 0; blended < 2; blended++) {
        CHECK(sceneKind(0, 1, blended) == SCENE_SCENERY);
        CHECK(sceneKind(1, 1, blended) == SCENE_FIGURE && sceneKind(1, 0, blended) == SCENE_FIGURE);
    }
    CHECK(sceneKind(0, 0, 0) == SCENE_SKY && sceneKind(0, 0, 1) == SCENE_OVERLAY);
    return 0;
}

/* A quad as gp0.c tells it. z: the depth the GTE gave it (0: none; SCENE_PIECE:
 * a piece the port adds to one that has a depth); slot: its slot's; across: it
 * reaches from side to side of the 4:3 picture and is drawn without its depth. */
static void told(SceneSpan* s, const float at[4], float z, float slot, int figure, int across, int blended) {
    SceneVertex v[4];
    quad(v, at[0], at[1], at[2], at[3], z);
    sceneSpanPolygon(s, PICTURE, v, 4, slot, figure, across, blended);
}

/* A room's own face from side to side of the 4:3 picture. */
static int faces(void) {
    enum { DIG_AT = 4609 };
    static const float slot[4] = {8, 5000, 9800, 29176};
    static const float band[4] = {50, 300, 380, 400}; /* within both paintings */
    static const float beside[4][4] = {{0, 300, 50, 400}, {380, 300, 432, 400}, {50, 256, 380, 300}, {50, 400, 380, 480}};

    for (int behind = 0; behind < 2; behind++) {
        float lookAt = behind ? LOOK_AT : DIG_AT, depth = behind ? DESERT : 9800;
        int kind = behind ? SCENE_PAINTED_BEHIND : SCENE_PAINTED;
        SceneSpan alone = {0};
        if (behind) desert(&alone, DESERT), desertFigures(&alone);
        else dazil(&alone);
        CHECK(scenePainted(&alone, NARROW, lookAt, SCENE_NOT_PAINTED) == kind);
        float focused = sceneFocus(&alone, kind, alone.nearest, lookAt);

        /* a) Opaque and at the painting's depth, drawn after it or before,
         * with the pieces beside it, above and below: the same view, the same
         * focus. Its slot says nothing. */
        for (int k = 0; k < 16; k++) {
            float z = slot[k / 4];
            SceneSpan s = {0};
            if (k & 1) told(&s, band, depth, z, 0, 1, 0);
            if (behind) desert(&s, DESERT), desertFigures(&s);
            else dazil(&s);
            if (!(k & 1)) told(&s, band, depth, z, 0, 1, 0);
            if (k & 2)
                for (int p = 0; p < 4; p++) told(&s, beside[p], SCENE_PIECE, z, 0, 0, 0);
            for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
                CHECK(scenePainted(&s, NARROW, lookAt, before) == kind);
            CHECK(sceneFocus(&s, kind, alone.nearest, lookAt) == focused);
            CHECK(memcmp(&s, &alone, sizeof(s)) == 0);
        }

        /* b) Never projected, and opaque: a sky still, and so are its pieces. It ends the view. */
        for (int k = 0; k < 8; k++) {
            SceneSpan s = alone;
            told(&s, k & 1 ? beside[0] : band, 0, slot[k / 2], 0, 0, 0);
            CHECK(s.sky);
            for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
                CHECK(scenePainted(&s, NARROW, lookAt, before) == SCENE_NOT_PAINTED);
        }

        /* c) Well in front of the painting: what any scenery there is, by its
         * real depth. A figure's is a figure at its own. */
        for (int k = 0; k < 4; k++) {
            SceneSpan s = alone, same = alone;
            told(&s, band, 700, slot[k], 0, 1, 0);
            addQuad(&same, PICTURE, band[0], band[1], band[2], band[3], 700, SCENE_SCENERY);
            CHECK(memcmp(&s, &same, sizeof(s)) == 0 && !s.sky && s.sceneryNearest == 700);
            for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++)
                CHECK(scenePainted(&s, NARROW, lookAt, before) == SCENE_NOT_PAINTED);
            s = same = alone;
            told(&s, band, 700, slot[k], 1, 1, k & 1);
            addQuad(&same, PICTURE, band[0], band[1], band[2], band[3], 700, SCENE_FIGURE);
            CHECK(memcmp(&s, &same, sizeof(s)) == 0 && scenePainted(&s, NARROW, lookAt, kind) == kind);
        }

        /* d) Seen through, it is an overlay wherever it is, as is a piece of
         * it: it changes nothing. */
        static const float near[5] = {24, 700, DESERT, 9800, 29000};
        for (int k = 0; k < 20; k++) {
            SceneSpan s = alone;
            told(&s, band, near[k / 4], slot[k % 4], 0, 1, 1);
            told(&s, beside[k % 4], SCENE_PIECE, slot[k % 4], 0, 0, 1);
            CHECK(memcmp(&s, &alone, sizeof(s)) == 0);
        }
        /* One that is drawn with its depth is part of the room, as before. */
        SceneSpan s = alone, same = alone;
        told(&s, band, 700, 8, 0, 0, 1);
        addQuad(&same, PICTURE, band[0], band[1], band[2], band[3], 700, SCENE_SCENERY);
        CHECK(memcmp(&s, &same, sizeof(s)) == 0);
    }

    /* In front of the dig and within PAINTING_HELD of it, as its scenery may be: held, and no more. */
    SceneSpan s = {0};
    dazil(&s);
    told(&s, band, 7000, 8, 0, 1, 0);
    CHECK(scenePainted(&s, NARROW, DIG_AT, SCENE_PAINTED) == SCENE_PAINTED);
    CHECK(scenePainted(&s, NARROW, DIG_AT, SCENE_NOT_PAINTED) == SCENE_NOT_PAINTED);

    /* A vertex the GTE gave no depth beside others it did: at its slot. */
    SceneVertex v[4];
    quad(v, 50, 300, 380, 400, 9800);
    v[2].z = 0;
    s = (SceneSpan){0};
    sceneSpanPolygon(&s, PICTURE, v, 4, 9000, 0, 0, 0);
    CHECK(!s.sky && scenery(&s, 9000, 9800));
    return 0;
}

/* A scene's frame, and its draws as gp0.c makes them: a wide one goes into the
 * wide target and then into VRAM, any other into VRAM alone. */
typedef struct {
    SceneArea vram;    /* the draw area: a display buffer */
    int wide;
    float dx, dy;      /* from VRAM to the wide target */
    SceneArea picture; /* what is measured, and the 4:3 picture, both where the counted draws are */
    SceneArea narrow;
} Frame;

/* The frame of a buffer at (x, y) that is not wide. */
static Frame narrowFrame(float x, float y) {
    SceneArea area = {x, y, x + 320, y + ROWS};
    return (Frame){area, 0, 0, 0, scenePicture(area, 0), area};
}

/* A quad at a place in the 4:3 picture, near at its top edge and far at its
 * lower one, counted in the passes that count. */
static void draw(SceneSpan* s, const Frame* f, const float at[4], float top, float low) {
    for (int pass = f->wide; pass >= 0; pass--) { /* the wide pass comes first */
        if (!sceneSpanPass(f->wide, pass)) continue;
        float x = f->vram.x0 + (pass ? f->dx : 0), y = f->vram.y0 + (pass ? f->dy : 0);
        SceneVertex v[4];
        quad(v, x + at[0], y + at[1], x + at[2], y + at[3], top);
        v[2].z = v[3].z = low;
        sceneSpanPolygon(s, f->picture, v, 4, 29176, 0, 0, 0);
    }
}

/* A frame that is not wide, in either display buffer. */
static int narrowFrames(void) {
    enum { AT = 4609, CRANE = 5708, TOP = 9526, LOW = 10165 };
    static const float dig[4] = {-20, -26, 345, 244};
    static const float place[3][2] = {{0, 0}, {0, 256}, {320, 0}};
    /* The crane wholly beside the picture (the first where Dazil's dig has it), and partly in it. */
    static const float beside[5][4] = {{328, 4, 488, 224}, {-160, 4, -8, 224}, {40, -90, 280, -1}, {40, 225, 280, 300}, {320, 0, 420, 224}};
    static const float inside[4][4] = {{300, 4, 488, 224}, {-160, 4, 20, 224}, {40, -90, 280, 10}, {40, 214, 280, 300}};

    for (int b = 0; b < 3; b++) {
        Frame f = narrowFrame(place[b][0], place[b][1]);
        SceneSpan alone = {0};
        draw(&alone, &f, dig, TOP, LOW);
        CHECK(alone.nearest == TOP && alone.farthest == LOW && scenery(&alone, TOP, LOW));
        CHECK(corners(&alone, f.vram.x0 - 20, f.vram.y0 - 26, f.vram.x0 + 345, f.vram.y0 + 244));

        /* a) Beside the picture, drawn before the painting or after it: a painted view from its first
         * scene, and sharp is the painting, though the crane is nearer, by a little or by a lot. */
        for (int k = 0; k < 10; k++) {
            for (int near = 3000; near <= CRANE; near += CRANE - 3000) {
                SceneSpan s = {0};
                if (k & 1) draw(&s, &f, beside[k / 2], (float)near, (float)near + 400);
                draw(&s, &f, dig, TOP, LOW);
                if (!(k & 1)) draw(&s, &f, beside[k / 2], (float)near, (float)near + 400);
                CHECK(memcmp(&s, &alone, sizeof(s)) == 0);
                int painting = scenePainted(&s, f.narrow, AT, SCENE_NOT_PAINTED);
                CHECK(painting == SCENE_PAINTED && sceneFocus(&s, painting, (float)near, AT) == TOP);
                CHECK(scenePainted(&s, f.narrow, AT, painting) == SCENE_PAINTED);
            }
        }

        /* b) Partly in it: scenery as any other. No painted view, whatever was before, and the focus
         * the scene has without one. */
        for (int k = 0; k < 8; k++) {
            SceneSpan s = {0};
            if (k & 1) draw(&s, &f, inside[k / 2], CRANE, CRANE + 400);
            draw(&s, &f, dig, TOP, LOW);
            if (!(k & 1)) draw(&s, &f, inside[k / 2], CRANE, CRANE + 400);
            CHECK(scenery(&s, CRANE, LOW));
            for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++) {
                int painting = scenePainted(&s, f.narrow, AT, before);
                CHECK(painting == SCENE_NOT_PAINTED && sceneFocus(&s, painting, CRANE, AT) == CRANE);
            }
        }

        /* c) A room: its floor from before the look-at point to well past it, and a far wall. That
         * point is the focus. From a ledge, all of it beyond the point: the nearest of everything,
         * in the picture or not. The same as when nothing of the picture is known. */
        static const float floor[4] = {-200, 90, 520, 300}, wall[4] = {-60, -40, 380, 90}, pillar[4] = {340, 0, 400, 224};
        SceneSpan none = {0};
        for (int ledge = 0; ledge < 2; ledge++) {
            float lookAt = ledge ? 1500 : 3000, all = ledge ? 1700 : 1200;
            SceneSpan s = {0};
            draw(&s, &f, wall, 6000, 6000);
            draw(&s, &f, floor, 6000, ledge ? 2000 : 1200);
            draw(&s, &f, pillar, all, all);
            CHECK(scenery(&s, ledge ? 2000 : 1200, 6000));
            for (int before = SCENE_NOT_PAINTED; before <= SCENE_PAINTED_BEHIND; before++) {
                int painting = scenePainted(&s, f.narrow, lookAt, before);
                CHECK(painting == SCENE_NOT_PAINTED);
                CHECK(sceneFocus(&s, painting, all, lookAt) == (ledge ? 1700 : 3000));
                CHECK(sceneFocus(&s, painting, all, lookAt) == sceneFocus(&none, SCENE_NOT_PAINTED, all, lookAt));
            }
        }

        /* A wide frame of the same buffer: the wide target's draws count and VRAM's do not, so each
         * polygon counts once and lies where the picture is. */
        Frame w = {f.vram, 1, 56 - f.vram.x0, 256 - f.vram.y0, PICTURE, NARROW};
        SceneSpan wide = {0}, once = {0};
        SceneVertex v[4];
        draw(&wide, &w, dig, TOP, LOW);
        quad(v, 36, 230, 401, 500, TOP);
        v[2].z = v[3].z = LOW;
        sceneSpanAdd(&once, PICTURE, v, 4, SCENE_SCENERY);
        CHECK(memcmp(&wide, &once, sizeof(wide)) == 0 && corners(&wide, 36, 230, 401, 500));
        draw(&wide, &w, beside[1], CRANE, CRANE + 400); /* in the wide picture, at its left */
        quad(v, -104, 260, 48, 480, CRANE);
        v[2].z = v[3].z = CRANE + 400;
        sceneSpanAdd(&once, PICTURE, v, 4, SCENE_SCENERY);
        CHECK(memcmp(&wide, &once, sizeof(wide)) == 0 && wide.nearest == CRANE);

        /* The player changes the picture's shape in a shot: it goes on as what it was. Lahan's fires
         * end no view that was one in the other shape, and begin none. */
        static const float fire[4] = {100, 60, 130, 90};
        for (int to = 0; to < 2; to++) {
            const Frame *from = to ? &f : &w, *now = to ? &w : &f;
            SceneSpan was = {0}, is = {0};
            draw(&was, from, dig, 4547, 4923);
            draw(&is, now, dig, 4547, 4923);
            draw(&is, now, fire, 4092, 4092);
            int before = scenePainted(&was, from->narrow, 4406, SCENE_NOT_PAINTED);
            CHECK(before == SCENE_PAINTED && scenePainted(&is, now->narrow, 4406, before) == SCENE_PAINTED);
            CHECK(scenePainted(&is, now->narrow, 4406, SCENE_NOT_PAINTED) == SCENE_NOT_PAINTED);
        }
    }
    return 0;
}

int main(void) {
    CHECK(narrowFrames() == 0);
    CHECK(faces() == 0);
    CHECK(screen(16, 9) == 0);
    CHECK(screen(21, 9) == 0);
    CHECK(screen(32, 9) == 0);
    CHECK(figures() == 0);
    CHECK(decision() == 0);
    CHECK(focus() == 0);
    CHECK(overlays() == 0);

    /* A frame no wider than the picture asked for, or no size asked for: all of it. */
    SceneArea frame = {0, 0, 432, ROWS}, p = scenePicture(frame, 216);
    CHECK(memcmp(&p, &frame, sizeof(p)) == 0);
    p = scenePicture(frame, 300);
    CHECK(memcmp(&p, &frame, sizeof(p)) == 0);
    p = scenePicture(frame, 0);
    CHECK(memcmp(&p, &frame, sizeof(p)) == 0);

    p = (SceneArea){100, 0, 300, 200};
    /* Polygons that cover the picture, no vertex in it: a quad and a triangle. */
    SceneSpan s = {0};
    addQuad(&s, p, -500, -500, 900, 900, FAR, 0);
    CHECK(s.nearest == FAR && corners(&s, -500, -500, 900, 900));
    s = (SceneSpan){0};
    SceneVertex v[4] = {{200, -900, 10}, {-900, 700, 20}, {1300, 700, 30}};
    sceneSpanAdd(&s, p, v, 3, 0);
    CHECK(s.nearest == 10 && s.farthest == 30 && s.corners);
    /* One across it, its ends outside on both sides. */
    s = (SceneSpan){0};
    v[0] = (SceneVertex){0, 90, FAR}, v[1] = (SceneVertex){0, 110, FAR}, v[2] = (SceneVertex){400, 100, FAR};
    sceneSpanAdd(&s, p, v, 3, 0);
    CHECK(s.nearest == FAR);

    /* A quad whose second half is all outside counts whole, and so for the first. */
    s = (SceneSpan){0};
    addQuad(&s, p, 50, -50, 1050, 950, FAR, 0);
    quad(v, 50, -50, 1050, 950, FAR);
    CHECK(sceneTriangleIn(p, &v[0], &v[1], &v[2]) && !sceneTriangleIn(p, &v[1], &v[2], &v[3]));
    CHECK(corners(&s, 50, -50, 1050, 950));
    s = (SceneSpan){0};
    addQuad(&s, p, -650, -750, 350, 250, FAR, 0);
    quad(v, -650, -750, 350, 250, FAR);
    CHECK(!sceneTriangleIn(p, &v[0], &v[1], &v[2]) && sceneTriangleIn(p, &v[1], &v[2], &v[3]));
    CHECK(corners(&s, -650, -750, 350, 250));

    /* A triangle past the picture's corner: its bounding box overlaps the
     * picture and it does not. It is not counted, whichever way it winds. */
    static const float by[4] = {0, 50, 55, 60}; /* moved in over that corner, past 55, it is */
    for (int k = 0; k < 8; k++) {
        float d = by[k / 2];
        v[0] = (SceneVertex){290 - d, -120 + d, NEAR};
        v[1] = (SceneVertex){420 - d, -120 + d, NEAR};
        v[2] = (SceneVertex){420 - d, 10 + d, NEAR};
        if (k & 1) {
            SceneVertex t = v[0];
            v[0] = v[1], v[1] = t;
        }
        CHECK(v[0].x < p.x1 || v[1].x < p.x1);
        CHECK(v[2].y > p.y0);
        s = (SceneSpan){0};
        sceneSpanAdd(&s, p, v, 3, 0);
        CHECK(s.nearest == (d > 55 ? NEAR : 0) && s.corners == (d > 55));
    }

    /* A polygon without a surface draws nothing. */
    s = (SceneSpan){0};
    v[0] = (SceneVertex){120, 50, NEAR}, v[1] = (SceneVertex){180, 50, NEAR}, v[2] = (SceneVertex){240, 50, NEAR};
    sceneSpanAdd(&s, p, v, 3, 0);
    CHECK(s.nearest == 0 && !s.corners);

    /* The part of the picture the draw area leaves: the polygon is cut there too. */
    SceneArea part = sceneAreaWithin(p, (SceneArea){0, 0, 150, 100});
    CHECK(part.x0 == 100 && part.y0 == 0 && part.x1 == 150 && part.y1 == 100);
    s = (SceneSpan){0};
    addQuad(&s, part, 200, 20, 260, 80, NEAR, 0);
    CHECK(s.nearest == 0);
    addQuad(&s, p, 200, 20, 260, 80, NEAR, 0);
    CHECK(s.nearest == NEAR);

    /* No picture, or a draw area outside it: nothing is measured. */
    s = (SceneSpan){0};
    addQuad(&s, (SceneArea){0}, -10, -10, 10, 10, NEAR, 0);
    addQuad(&s, sceneAreaWithin(p, (SceneArea){400, 0, 500, 200}), -500, -500, 900, 900, NEAR, 0);
    CHECK(s.nearest == 0 && s.farthest == 0 && !s.corners);

    /* A new scene starts empty: a nearer, larger one before it leaves nothing. */
    addQuad(&s, p, -900, -900, 1200, 1200, NEAR, 0);
    s = (SceneSpan){0};
    addQuad(&s, p, 110, 10, 290, 190, FAR, 0);
    CHECK(s.nearest == FAR && s.farthest == FAR && corners(&s, 110, 10, 290, 190));
    printf("scenespantest: %d checks passed\n", checks);
    return 0;
}
