/*
 * What the polygons in a scene's picture span: the nearest and farthest depth,
 * the scenery's own, and the scenery's corners, from which scenePainted tells
 * a painted view and scene.c coverPainting where its side edges are. The
 * picture is the 16:9 one in the middle of a frame wider than that, else the
 * whole frame. A polygon counts when a part of it lies in the picture, and
 * then with all of its vertices: the painting's own corners are outside the
 * picture.
 *
 * Lengths are PS1 pixels, of the wide target in a wide frame and of VRAM in
 * any other (sceneSpanPass).
 */
#ifndef PORT_GPU_SCENE_SPAN_H
#define PORT_GPU_SCENE_SPAN_H

/* From (x0, y0) up to (x1, y1); nothing is in one without a width or height. */
typedef struct {
    float x0, y0, x1, y1;
} SceneArea;

/* A polygon's vertex. z: its view depth, more than 0. */
typedef struct {
    float x, y, z;
} SceneVertex;

/* What a polygon is part of: the room; what stands or moves in it (a sprite,
 * a Gear, a shadow, a particle); a sky drawn on the screen, scenery whose
 * vertices the GTE never projected: its depth is its slot's in the ordering
 * table and says where it is drawn, not where it is; or an overlay, a flash or
 * a fade blended over the picture on the screen. */
enum { SCENE_SCENERY, SCENE_FIGURE, SCENE_SKY, SCENE_OVERLAY };

/* A polygon's kind. projected: it has a depth from the GTE; blended: the game
 * draws it semi-transparent. What is seen through is no sky: the sky, or the
 * painting, is what lies behind it. */
static inline int sceneKind(int figure, int projected, int blended) {
    if (figure) return SCENE_FIGURE;
    if (projected) return SCENE_SCENERY;
    return blended ? SCENE_OVERLAY : SCENE_SKY;
}

typedef struct {
    float nearest, farthest; /* figures too; 0: nothing in the picture yet */
    float sceneryNearest, sceneryFarthest; /* without the figures; 0: no scenery yet */
    int sky;                 /* some of the scenery was a SCENE_SKY */
    int corners;             /* scenery was in the picture: */
    float corner[4][2];      /* its vertices farthest out: top left, bottom right, top right, bottom left */
    float key[4];
} SceneSpan;

/* The picture in a frame: half its width about the frame's middle (0, or more than there is: all of it). */
static inline SceneArea scenePicture(SceneArea frame, float half) {
    float middle = 0.5f * (frame.x0 + frame.x1);
    if (half > 0 && middle - half > frame.x0) {
        frame.x0 = middle - half;
        frame.x1 = middle + half;
    }
    return frame;
}

/* The part of an area inside another. */
static inline SceneArea sceneAreaWithin(SceneArea a, SceneArea b) {
    return (SceneArea){a.x0 > b.x0 ? a.x0 : b.x0, a.y0 > b.y0 ? a.y0 : b.y0,
                       a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1};
}

/* Whether a part of the triangle lies in the area. Exact, not by its bounding
 * box: apart, two such shapes have a side of one of them with the whole other
 * shape beyond it. One that only runs along the area's edge, or has no
 * surface, has no pixel there: a scene of which nothing is in view yet would
 * else be a flat one. */
static inline int sceneTriangleIn(SceneArea r, const SceneVertex* a, const SceneVertex* b, const SceneVertex* c) {
    const SceneVertex* v[3] = {a, b, c};
    if ((a->x <= r.x0 && b->x <= r.x0 && c->x <= r.x0) || (a->x >= r.x1 && b->x >= r.x1 && c->x >= r.x1) ||
        (a->y <= r.y0 && b->y <= r.y0 && c->y <= r.y0) || (a->y >= r.y1 && b->y >= r.y1 && c->y >= r.y1)) return 0;
    float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (area == 0) return 0;
    float side = area > 0 ? 1.0f : -1.0f;
    for (int k = 0; k < 3; k++) {
        const SceneVertex *p = v[k], *q = v[(k + 1) % 3];
        /* More than 0 on the triangle's side of the edge: at the area's corner farthest that way. */
        float nx = (p->y - q->y) * side, ny = (q->x - p->x) * side;
        if (nx * ((nx > 0 ? r.x1 : r.x0) - p->x) + ny * ((ny > 0 ? r.y1 : r.y0) - p->y) <= 0) return 0;
    }
    return 1;
}

/* A polygon of a triangle or a quad (0 1 2, then 1 2 3, as the GPU draws it).
 * The quad counts whole when either half is in the picture: a painting may be
 * one quad whose second half is all outside, and its corner is still the
 * painting's. A figure's polygon counts for the depths over everything alone:
 * neither the scenery's nor a corner. An overlay counts for nothing: a flash
 * over a painted view changes nothing about it. */
static inline void sceneSpanAdd(SceneSpan* s, SceneArea picture, const SceneVertex* v, int count, int kind) {
    if (kind == SCENE_OVERLAY) return;
    if (picture.x1 <= picture.x0 || picture.y1 <= picture.y0) return;
    if (!sceneTriangleIn(picture, &v[0], &v[1], &v[2]) &&
        (count != 4 || !sceneTriangleIn(picture, &v[1], &v[2], &v[3]))) return;
    if (kind == SCENE_SKY) s->sky = 1;
    for (int i = 0; i < count; i++) {
        if (s->nearest <= 0 || v[i].z < s->nearest) s->nearest = v[i].z;
        if (v[i].z > s->farthest) s->farthest = v[i].z;
        if (kind == SCENE_FIGURE) continue;
        if (s->sceneryNearest <= 0 || v[i].z < s->sceneryNearest) s->sceneryNearest = v[i].z;
        if (v[i].z > s->sceneryFarthest) s->sceneryFarthest = v[i].z;
        float key[4] = {v[i].x + v[i].y, -(v[i].x + v[i].y), v[i].y - v[i].x, v[i].x - v[i].y};
        for (int k = 0; k < 4; k++) {
            if (s->corners && key[k] >= s->key[k]) continue;
            s->key[k] = key[k];
            s->corner[k][0] = v[i].x;
            s->corner[k][1] = v[i].y;
        }
        s->corners = 1;
    }
}

/* Whether gp0.c's draw of a polygon is the one that counts. A wide frame's is
 * drawn twice, into the wide target and then into VRAM: the first counts, in
 * the wide target's pixels. In any other frame there is VRAM's draw alone, and
 * it counts, in VRAM's pixels. The scene's picture is given in the same ones. */
static inline int sceneSpanPass(int wideFrame, int widePass) { return !wideFrame == !widePass; }

/* The z of a piece the port adds beside, above or below a polygon that the GTE
 * projected (gp0.c widePolygonSides, verticalPolygonBands). It is none of the
 * scene's own polygons and counts for nothing. */
#define SCENE_PIECE (-1.0f)

/* Count a polygon as gp0.c has it. v: where it is drawn, and for z the depth
 * the GTE gave the vertex, 0 for none, or SCENE_PIECE. slot: its slot's depth
 * in the ordering table, for a vertex without one. across: it reaches from
 * side to side of the 4:3 picture; a wide frame draws it without the depth it
 * was given.
 *
 * For the span it keeps that depth: a room's opaque face is scenery where it
 * really is, and only what was never projected is a sky. One that is seen
 * through and reaches that far (a beam, a mist) is an overlay however near it
 * is, as a flash is: the painting still shows behind it. */
static inline void sceneSpanPolygon(SceneSpan* s, SceneArea picture, SceneVertex* v, int count, float slot, int figure,
                                    int across, int blended) {
    int projected = 0;
    for (int k = 0; k < count; k++) {
        if (v[k].z < 0) return;
        if (v[k].z > 0) projected = 1;
        else v[k].z = slot;
    }
    sceneSpanAdd(s, picture, v, count, sceneKind(figure, projected && !(across && blended), blended));
}

/* A painted view is a scripted field shot (the caller's to know) that shows
 * one flat picture. A sky is none, alone or with something in it, whatever was
 * before: it fills a frame of any width and has no side edge. Its depth says
 * nothing: what flies off in it (field 271's airship) comes within
 * PAINTING_FLAT of that. There are two:
 *
 * SCENE_PAINTED: everything in the picture lies beyond the look-at point and
 * within PAINTING_FLAT of one depth. It stays one while everything lies within
 * PAINTING_HELD: the fires that light up on Lahan's painting are drawn a tenth
 * of the way toward the camera, nearer than the look-at point, and the shot
 * cut to (the village itself) spans more than three times its nearest depth.
 * It also stays one while its scenery alone is still such a picture: a figure
 * that walks in front of it changes nothing about it.
 *
 * SCENE_PAINTED_BEHIND: figures are in front of it from the start (the Gears
 * before Bart's desert), so their depths say nothing and the scenery has to
 * say more. A painting is hung square to the camera: all of the scenery is at
 * one depth, to PAINTING_SQUARE, and it covers the whole 4:3 picture. A room
 * is not like that: its floor and side walls run away from the camera, and a
 * wall seen from any angle does too. It may stand at the look-at point itself
 * (the desert is up to a two-hundredth nearer than it), to PAINTING_AT. This
 * is asked of each scene anew and nothing is held, so a cut ends it at once;
 * nothing a figure does can end it. */
#define PAINTING_FLAT 1.15f
#define PAINTING_HELD 1.5f
#define PAINTING_SQUARE 1.002f
#define PAINTING_AT 1.01f

enum { SCENE_NOT_PAINTED, SCENE_PAINTED, SCENE_PAINTED_BEHIND };

/* The scenery's corners are all outside the area, each past its own. */
static inline int sceneSpanCovers(const SceneSpan* s, SceneArea a) {
    const float (*c)[2] = s->corner;
    return s->corners && c[0][0] <= a.x0 && c[0][1] <= a.y0 && c[1][0] >= a.x1 && c[1][1] >= a.y1 &&
           c[2][0] >= a.x1 && c[2][1] <= a.y0 && c[3][0] <= a.x0 && c[3][1] >= a.y1;
}

/* What a scripted shot's scene is. narrow: the 4:3 picture in the frame;
 * lookAt: the look-at point's depth, more than 0; before: what the scene
 * before this one was. */
static inline int scenePainted(const SceneSpan* s, SceneArea narrow, float lookAt, int before) {
    if (!s->corners || s->sky) return SCENE_NOT_PAINTED;
    if (s->nearest > lookAt && s->farthest <= s->nearest * PAINTING_FLAT) return SCENE_PAINTED;
    if (before == SCENE_PAINTED && s->farthest <= s->nearest * PAINTING_HELD) return SCENE_PAINTED;
    float nearest = s->sceneryNearest, farthest = s->sceneryFarthest;
    if (before == SCENE_PAINTED && nearest > lookAt && farthest <= nearest * PAINTING_FLAT) return SCENE_PAINTED;
    if (farthest > nearest * PAINTING_SQUARE || nearest * PAINTING_AT < lookAt) return SCENE_NOT_PAINTED;
    return sceneSpanCovers(s, narrow) ? SCENE_PAINTED_BEHIND : SCENE_NOT_PAINTED;
}

/* The depth a field's scene is focused on: the nearest thing drawn when all
 * of it lies beyond the look-at point, else the look-at point (scene.c
 * focusOnNearest). In a painted view only what is in the picture counts: with
 * the focus on the crane beside Dazil's dig, which is nearer, the painting
 * would be blurred. painting: what scenePainted said of this scene; all: the
 * nearest depth of everything drawn, in the picture or not (0: nothing). */
static inline float sceneFocus(const SceneSpan* s, int painting, float all, float lookAt) {
    float nearest = painting ? s->nearest : all;
    return nearest > lookAt ? nearest : lookAt;
}

#endif /* PORT_GPU_SCENE_SPAN_H */
