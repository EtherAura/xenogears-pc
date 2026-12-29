/* A fighter's small picture from its 3D model (include/pc_modelportrait.h).
 * A small rasteriser of its own, so that the GTE, the ordering tables and
 * VRAM never hear of it: the bones' standing pose, every polygon in front of
 * a depth buffer FINE times as fine as the picture, then the average. */
#include "common.h"
#include "psyq.h"
#include "field_mecha/mecha.h"
#include "main/memory.h"
#include "pc_host.h"
#include "pc_modelportrait.h"
#include "pc_state.h"
#include "pc_turnorder.h"

MATRIX* createRotationMatrix(SVECTOR* r, MATRIX* m); /* trig.c: it only reads its table */
extern sMechaInitVar4 battleMechaInitVar4[20];       /* b_800A8B0C.c: every battle model's list of blocks */

#define SIZE PC_TURN_PICTURE
#define RIM 1
#define FINE 6              /* samples a pixel, each way */
#define FIELD (SIZE * FINE)
#define ROUGH (FIELD / 2)   /* the first pass, half as fine: it only finds the window */
#define FIRST (RIM * FINE)  /* the picture's outer pixel stays clear */
#define LAST (FIELD - FIRST - 1)
#define EDGE 4              /* the dark edge, in samples */
#define CELL (FIELD / PC_TURN_FINE) /* a cell of the finer picture */
#define FINE_EDGE 3         /* its dark edge */
#define FINE_RIM (FIRST + CELL + FINE_EDGE) /* what lies round the model there: a cell inside the line stays clear */
#define CREASE 2            /* the shade behind a nearer part, in samples */
#define CREASE_DEPTH 0.05f  /* how much nearer it is, of the picture's width */
#define CREASE_SHADE 60     /* what the shade leaves of a colour, in a hundred */
#define SHARP 75            /* how much farther a pixel stands from its surroundings, in a hundred */
#define SUB 16              /* a corner's place counts sixteenths of a sample */
#define REACH (4 * FIELD)   /* no corner lies farther out: the products below stay in 32 bits */
#define BONES 512           /* the largest model has 391 */
#define VERTICES 1024       /* the largest block has 452 */
#define GLOSS 16            /* the polygons whose texture follows the normals */
#define NOWHERE 1e9f        /* farther than any model reaches */

/* The framing. 0: the whole figure. 1: closer, its head and upper body. */
#define CLOSE 0
#define HOLD (CLOSE ? 60 : 92) /* how much of the drawn area the picture holds, in a hundred */

/* The view: turned to the left, a little from above. More from the side than from the front, as a battle shows it. */
#define VIEW_TURN 626       /* of 4096: 55 degrees */
#define VIEW_TILT 114       /* 10 degrees */

/* The light comes over the viewer's left shoulder: toward it, and how much of it is everywhere. */
#define LIGHT_X (-0.45f)
#define LIGHT_Y (-0.70f)
#define LIGHT_Z (-0.55f)
#define LIGHT_ALL 0.75f
#define LIGHT_ONE 1.00f

typedef struct {
    float m[3][3];
    float t[3];
} Place;

typedef struct {
    s16 turn[BONES][3];
    s16 at[BONES][3];
} Stance;

typedef struct {
    float x, y, z;
} Point;

typedef struct {
    s32 x, y;
    float z, u, v;
} Corner;

typedef struct {
    s32 kind;
    s32 corners;
    const Point* at[4];
    const u8* prim;         /* as the model's loader built it: where its texture lies */
    const u8* own;          /* its own colour, in the block's data */
    const SVECTOR* gloss[3]; /* the corners' normals, where they choose the texture's place (kind 16) */
} Polygon;

typedef struct {
    s32 textured;
    s32 tpage, clut;
    float r, g, b;          /* the light on it, times its own colour when it has no texture */
} Paint;

/* A fighter that can be drawn, every bone in its place. */
typedef struct {
    const sLoadedMechas* mecha;
    s32 bones, blocks;
    Place places[BONES];
} Fighter;

/* What is drawn, or only measured (vram NULL). */
typedef struct {
    const u16 (*vram)[1024];
    float left, right, top, bottom;     /* the front faces' extent */
    float x, y, scale;                  /* the window: its corner, samples a unit */
    float depth[FIELD][FIELD];
    u8 color[FIELD][FIELD][3];
    u8 ink[FIELD][FIELD];               /* 1 the model, 2 its edge */
} Canvas;

/* The picture's own, a mean of its samples. */
typedef struct {
    s32 ink;
    s32 rgb[3];
} Pixel;

/* A model's memory can be another battle's after a load: read nothing outside the heap. */
static s32 inHeap(const void* p, s32 size, u32 align) {
    const u8* start = portHeapStart();
    const u8* end = portHeapEnd();

    return size >= 0 && (const u8*)p >= start && (const u8*)p <= end && size <= end - (const u8*)p &&
           (uptr)p % align == 0;
}

/* n whole things lie at p. */
#define HELD(p, n) inHeap(p, (n) * (s32)sizeof(*(p)), __alignof__(*(p)))

/* The bytes of the live heap block that begins at p and holds a type; 0: there is none. */
static s32 blockSize(const void* p, u32 type) {
    const HeapBlock* head = (const HeapBlock*)((uptr)p - sizeof(HeapBlock));

    if (!HELD(head, 1) || head->m4_user < 2 || head->mC_pcType != type || (const u8*)head->m0_next <= (const u8*)p ||
        !HELD(head->m0_next, 0)) {
        return 0;
    }
    return (s32)((const u8*)head->m0_next - (const u8*)p) - (s32)sizeof(HeapBlock);
}

static void move(const Place* p, float x, float y, float z, Point* out) {
    out->x = p->m[0][0] * x + p->m[0][1] * y + p->m[0][2] * z + p->t[0];
    out->y = p->m[1][0] * x + p->m[1][1] * y + p->m[1][2] * z + p->t[1];
    out->z = p->m[2][0] * x + p->m[2][1] * y + p->m[2][2] * z + p->t[2];
}

/* A turn by three angles and a step, inside parent's place. */
static void inside(const Place* parent, s32 x, s32 y, s32 z, const s16* at, Place* out) {
    SVECTOR turn;
    MATRIX m;
    Point t;
    s32 i, j;

    turn.vx = x;
    turn.vy = y;
    turn.vz = z;
    createRotationMatrix(&turn, &m);
    for (i = 0; i < 3; i++) {
        const float* row = parent->m[i];

        for (j = 0; j < 3; j++) out->m[i][j] = (row[0] * m.m[0][j] + row[1] * m.m[1][j] + row[2] * m.m[2][j]) / 4096.0f;
    }
    move(parent, at[0], at[1], at[2], &t);
    out->t[0] = t.x;
    out->t[1] = t.y;
    out->t[2] = t.z;
}

/* A keyframe's first pose (mechaSetPoseFromKeyframe_battle). It can turn and move the first bones only: the others
 * stay as they are. */
static s32 takePose(const sMechaDataTable2_4_4_array* frames, s32 id, s32 bones, Stance* stance) {
    const sMechaDataTable2_4_4* frame;
    const s16* p;
    s32 turns, moves, skip;
    s32 i, k;

    if (!HELD(frames, 1) || id >= frames->m0_count || !HELD(frames->m4_keyframes, id + 1)) {
        return 0;
    }
    frame = frames->m4_keyframes[id];
    if (!HELD(frame, 1)) {
        return 0;
    }
    turns = frame->m4_flags & 1 ? 0 : frame->mC_numRotations;
    moves = frame->m4_flags & 2 ? 0 : frame->mE_numTranslations;
    if (turns > bones - 1) turns = bones - 1;
    if (moves > bones - 1) moves = bones - 1;
    skip = 12 + (frame->m6_isStaticPose == 0 ? (frame->mC_numRotations + 1) * 3 : 0); /* the tracks' heads */
    p = (const s16*)frame + skip;
    if (!HELD(p, (turns + moves) * 3)) {
        return 0;
    }
    for (i = 1; i < bones; i++) {
        for (k = 0; k < 3 && i <= turns; k++) stance->turn[i][k] = *p++;
        for (k = 0; k < 3 && i <= moves; k++) stance->at[i][k] = *p++;
    }
    return 1;
}

/* Every bone's place in the picture's space. The model stands as it does between its turns: keyframe 0 holds all of
 * its bones, the one it waits in lies over that (mechaGetKeyframe_battle). */
static s32 stand(const sLoadedMechas* mecha, s32 bones, Place* places) {
    Place front = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {0, 0, 0}};
    Place tilted;
    s16 here[3] = {0, 0, 0};
    Stance stance;
    s32 i;

    __builtin_memset(&stance, 0, sizeof(stance));
    if (!takePose(mecha->m14_keyframes, 0, bones, &stance)) {
        return 0;
    }
    takePose(mecha->m14_keyframes, mecha->m4A_flags & 0x400 ? mecha->m2A_animQueue[0] & 0x7F : 1, bones, &stance);
    inside(&front, VIEW_TILT, 0, 0, here, &tilted);
    inside(&tilted, 0, VIEW_TURN, 0, here, &places[0]);
    for (i = 1; i < bones; i++) {
        const sMechaBone* parent = mecha->m4_bones[i].m0_parentBone;
        const s16* turn = stance.turn[i];
        uptr from = parent == NULL ? 0 : (uptr)parent - (uptr)mecha->m4_bones;

        if (from % sizeof(sMechaBone) || from / sizeof(sMechaBone) >= i) {
            return 0; /* a parent stands before its children */
        }
        inside(&places[from / sizeof(sMechaBone)], turn[0], turn[1], turn[2], stance.at[i], &places[i]);
    }
    return 1;
}

/* The texel at (u, v), as the PS1 finds it; 0 is clear. */
static u16 texel(const u16 (*vram)[1024], const Paint* paint, s32 u, s32 v) {
    s32 kind = (paint->tpage >> 7) & 3;
    s32 shift = kind == 0 ? 2 : kind == 1 ? 1 : 0;
    s32 y = (paint->tpage & 16) * 16 + (v & 255);
    u16 word = vram[y][((paint->tpage & 15) * 64 + ((u & 255) >> shift)) & 1023];

    if (shift == 0) {
        return word;
    }
    word = shift == 2 ? (word >> ((u & 3) * 4)) & 15 : (word >> ((u & 1) * 8)) & 255;
    return vram[(paint->clut >> 6) & 511][((paint->clut & 63) * 16 + word) & 1023];
}

static s32 cross(const Corner* a, const Corner* b, s32 x, s32 y) {
    return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x);
}

static s32 low(s32 a, s32 b) { return a < b ? a : b; }
static s32 high(s32 a, s32 b) { return a > b ? a : b; }

static void triangle(Canvas* c, const Corner* p, const Corner* q, const Corner* r, const Paint* paint) {
    s32 area = cross(p, q, r->x, r->y);
    s32 left = high(low(low(p->x, q->x), r->x) / SUB, FIRST);
    s32 top = high(low(low(p->y, q->y), r->y) / SUB, FIRST);
    s32 right = low(high(high(p->x, q->x), r->x) / SUB, LAST);
    s32 bottom = low(high(high(p->y, q->y), r->y) / SUB, LAST);
    float part;
    s32 x, y;

    if (area <= 0) {
        return;
    }
    part = 1.0f / area;
    for (y = top; y <= bottom; y++) {
        for (x = left; x <= right; x++) {
            s32 sx = x * SUB + SUB / 2;
            s32 sy = y * SUB + SUB / 2;
            s32 ofP = cross(q, r, sx, sy);
            s32 ofQ = cross(r, p, sx, sy);
            s32 ofR = area - ofP - ofQ;
            float rgb[3], z;
            s32 k;

            if (ofP < 0 || ofQ < 0 || ofR < 0) continue;
            z = (ofP * p->z + ofQ * q->z + ofR * r->z) * part;
            if (c->ink[y][x] && z >= c->depth[y][x]) continue;
            rgb[0] = paint->r;
            rgb[1] = paint->g;
            rgb[2] = paint->b;
            if (paint->textured) {
                u16 t = texel(c->vram, paint, (s32)((ofP * p->u + ofQ * q->u + ofR * r->u) * part),
                              (s32)((ofP * p->v + ofQ * q->v + ofR * r->v) * part));
                if (t == 0) continue;
                for (k = 0; k < 3; k++) rgb[k] *= (t >> (k * 5) & 31) * (255.0f / 31);
            }
            c->depth[y][x] = z;
            c->ink[y][x] = 1;
            for (k = 0; k < 3; k++) c->color[y][x][k] = rgb[k] < 255 ? (u8)rgb[k] : 255;
        }
    }
}

/* What a polygon of a kind takes among the built primitives, and in its block's own colours and normals
 * (src/main/model.c polyRenderDefs and its init functions). */
static s32 primSize(s32 kind) {
    switch (kind) {
    case 0: case 4: return sizeof(POLY_F3);
    case 1: case 5: case GLOSS: return sizeof(POLY_FT3);
    case 2: case 6: return sizeof(POLY_G3);
    case 3: case 7: return sizeof(POLY_GT3);
    case 8: case 12: return sizeof(POLY_F4);
    case 9: case 13: return sizeof(POLY_FT4);
    case 10: case 14: return sizeof(POLY_G4);
    case 11: case 15: return sizeof(POLY_GT4);
    default: return 0;
    }
}

static s32 ownSize(s32 kind) {
    return kind == 0 || kind == 8 ? 12 : kind == 1 || kind == 9 ? 8 : kind == 2 ? 4 : 0;
}

#define TAKE_TEXTURE(T)                                           \
    {                                                             \
        const T* q = (const T*)prim;                              \
        p[0].u = q->u0; p[0].v = q->v0;                           \
        p[1].u = q->u1; p[1].v = q->v1;                           \
        p[2].u = q->u2; p[2].v = q->v2;                           \
        paint->tpage = q->tpage;                                  \
        paint->clut = q->clut;                                    \
    }

/* Where its corners lie in the textures. */
static void takeTexture(s32 kind, const u8* prim, Corner* p, Paint* paint) {
    switch (kind) {
    case 9: case 13:
        TAKE_TEXTURE(POLY_FT4)
        p[3].u = ((const POLY_FT4*)prim)->u3;
        p[3].v = ((const POLY_FT4*)prim)->v3;
        break;
    case 11: case 15:
        TAKE_TEXTURE(POLY_GT4)
        p[3].u = ((const POLY_GT4*)prim)->u3;
        p[3].v = ((const POLY_GT4*)prim)->v3;
        break;
    case 3: case 7:
        TAKE_TEXTURE(POLY_GT3)
        break;
    default:
        TAKE_TEXTURE(POLY_FT3)
        break;
    }
}

/* A square root for the light, since game code calls no libc: half the exponent, then three of Newton's steps. */
static float rootOf(float v) {
    union {
        float f;
        s32 bits;
    } r;
    s32 i;

    r.f = v > 1 ? v : 1;
    r.bits = (r.bits >> 1) + 0x1FC00000;
    for (i = 0; i < 3; i++) r.f = 0.5f * (r.f + v / r.f);
    return r.f;
}

static void polygon(Canvas* c, const Polygon* g, const Place* place, float shine) {
    const Point* const* at = g->at;
    float ax = at[1]->x - at[0]->x, ay = at[1]->y - at[0]->y, az = at[1]->z - at[0]->z;
    float bx = at[2]->x - at[0]->x, by = at[2]->y - at[0]->y, bz = at[2]->z - at[0]->z;
    float nx = by * az - bz * ay, ny = bz * ax - bx * az, nz = bx * ay - by * ax;
    float light;
    Corner p[4];
    Paint paint;
    s32 corners = g->corners;
    s32 i;

    if (nz >= 0) {
        return; /* its back */
    }
    if (c->vram == NULL) {
        for (i = 0; i < corners; i++) {
            if (at[i]->x < c->left) c->left = at[i]->x;
            if (at[i]->x > c->right) c->right = at[i]->x;
            if (at[i]->y < c->top) c->top = at[i]->y;
            if (at[i]->y > c->bottom) c->bottom = at[i]->y;
        }
        return;
    }
    for (i = 0; i < corners; i++) {
        float x = (at[i]->x - c->x) * c->scale;
        float y = (at[i]->y - c->y) * c->scale;

        if (x < -REACH || x > REACH || y < -REACH || y > REACH) {
            return;
        }
        p[i].x = (s32)((x + REACH) * SUB + 0.5f) - REACH * SUB;
        p[i].y = (s32)((y + REACH) * SUB + 0.5f) - REACH * SUB;
        p[i].z = at[i]->z;
    }
    light = (nx * LIGHT_X + ny * LIGHT_Y + nz * LIGHT_Z) / rootOf(nx * nx + ny * ny + nz * nz);
    light = LIGHT_ALL + (light > 0 ? light * LIGHT_ONE : 0);
    paint.textured = (g->kind & 1) || g->kind == GLOSS;
    if (paint.textured) {
        takeTexture(g->kind, g->prim, p, &paint);
        if (((const POLY_F3*)g->prim)->code & 1) light = 1; /* the texture as it is: lamps, eyes */
        paint.r = paint.g = paint.b = light;
        for (i = 0; g->kind == GLOSS && i < 3; i++) {
            const SVECTOR* n = g->gloss[i];

            p[i].u = 64 + (place->m[0][0] * n->vx + place->m[0][1] * n->vy + place->m[0][2] * n->vz) * shine;
            p[i].v = 64 + (place->m[1][0] * n->vx + place->m[1][1] * n->vy + place->m[1][2] * n->vz) * shine;
        }
    } else {
        const u8* rgb = ownSize(g->kind) ? g->own : &((const POLY_F3*)g->prim)->r0;

        if (rgb != g->own) light = 1; /* a fixed colour */
        paint.r = rgb[0] * light;
        paint.g = rgb[1] * light;
        paint.b = rgb[2] * light;
    }
    triangle(c, &p[0], &p[1], &p[2], &paint);
    if (corners == 4) triangle(c, &p[1], &p[3], &p[2], &paint);
}

static void mesh(Canvas* c, const sModelBlock* block, const u8* prim, s32 primBytes, const Place* place, float shine) {
    const u8* list = block->m10_meshBlocks;
    s32 vertices = block->m2_numVertices;
    Point at[VERTICES];
    Polygon g;
    s32 lists, n;

    g.prim = prim;
    g.own = block->m18_instanceData;
    if (vertices > VERTICES || !HELD(block->m8_vertices, vertices)) {
        return;
    }
    for (n = 0; n < vertices; n++) {
        const SVECTOR* v = &block->m8_vertices[n];

        move(place, v->vx, v->vy, v->vz, &at[n]);
    }
    for (lists = block->m6_numMeshBlocks; lists > 0; lists--) {
        s32 count, size, bytes;
        const u16* e;

        if (!HELD((const u16*)list, 2)) return;
        g.kind = list[0];
        g.corners = g.kind >= 8 && g.kind != GLOSS ? 4 : 3;
        count = *(const s16*)(list + 2);
        e = (const u16*)(list + 4);
        size = primSize(g.kind);
        bytes = ownSize(g.kind);
        if (size == 0 || count < 0 || count * size > primBytes || !HELD(e, count * 4) ||
            (bytes && !HELD(g.own, count * bytes)) ||
            (g.kind == GLOSS && !HELD(block->mC_normals, vertices))) {
            return;
        }
        primBytes -= count * size;
        for (; count > 0; count--, e += 4, g.prim += size, g.own += bytes) {
            s32 i;

            for (i = 0; i < g.corners; i++) {
                n = i == 1 ? e[i] & 0x1FFF : e[i];
                if (n >= vertices) break;
                g.at[i] = &at[n];
                if (g.kind == GLOSS) g.gloss[i] = &block->mC_normals[n];
            }
            if (i == g.corners) polygon(c, &g, place, shine);
        }
        list = (const u8*)e;
    }
}

static void figure(Canvas* c, const Fighter* f) {
    const sLoadedMechas* mecha = f->mecha;
    u32 prims = pcStateTypeId("PC_PRIMS");
    float shine = mecha->m1C_scale / (mecha->m4A_flags & 0x200 ? 4 : 64) / 4096.0f; /* patchSelfModifyingCode */
    s32 i;

    __builtin_memset(c->ink, 0, sizeof(c->ink));
    for (i = 1; i < f->bones; i++) {
        const sMechaBone* bone = &mecha->m4_bones[i];
        const sModelBlock* block;

        if (!bone->m7_isEnabled || bone->m8_geometryId >= f->blocks) continue;
        block = mecha->m0_model->m0_blocks[bone->m8_geometryId];
        if (!HELD(block, 1)) continue;
        mesh(c, block, bone->m68_prims[0], blockSize(bone->m68_prims[0], prims), &f->places[i], shine);
    }
}

/* A shade behind every part that stands before another: an arm keeps its shape on the body. */
static void crease(Canvas* c) {
    float across[FIELD][FIELD]; /* the nearest depth within CREASE to each side */
    float step = CREASE_DEPTH * FIELD / c->scale;
    s32 x, y, i, k;

    for (y = 0; y < FIELD; y++) {
        for (x = 0; x < FIELD; x++) {
            if (!c->ink[y][x]) c->depth[y][x] = NOWHERE;
        }
        for (x = FIRST; x <= LAST; x++) {
            float nearest = NOWHERE;

            for (i = -CREASE; i <= CREASE; i++) {
                if (c->depth[y][x + i] < nearest) nearest = c->depth[y][x + i];
            }
            across[y][x] = nearest;
        }
    }
    for (y = FIRST; y <= LAST; y++) {
        for (x = FIRST; x <= LAST; x++) {
            float nearest = NOWHERE;

            if (!c->ink[y][x]) continue;
            for (i = -CREASE; i <= CREASE; i++) {
                if (across[y + i][x] < nearest) nearest = across[y + i][x];
            }
            if (c->depth[y][x] - nearest <= step) continue;
            for (k = 0; k < 3; k++) c->color[y][x][k] = c->color[y][x][k] * CREASE_SHADE / 100;
        }
    }
}

/* A dark edge round the model, of the colour beside it: a pale one has no other end on a white ground. */
static void edge(Canvas* c, s32 width) {
    u8 nearest[FIELD][FIELD];
    s32 x, y, row, col, k;

    __builtin_memset(nearest, 0xFF, sizeof(nearest));
    for (y = FIRST; y <= LAST; y++) {
        for (x = FIRST; x <= LAST; x++) {
            if (c->ink[y][x] != 1 || (c->ink[y][x - 1] == 1 && c->ink[y][x + 1] == 1 && c->ink[y - 1][x] == 1 &&
                                      c->ink[y + 1][x] == 1)) {
                continue;
            }
            for (row = high(y - width, FIRST); row <= low(y + width, LAST); row++) {
                for (col = high(x - width, FIRST); col <= low(x + width, LAST); col++) {
                    s32 gap = (col - x) * (col - x) + (row - y) * (row - y);

                    if (c->ink[row][col] == 1 || gap > width * width + 1 || gap >= nearest[row][col]) continue;
                    nearest[row][col] = gap;
                    c->ink[row][col] = 2;
                    for (k = 0; k < 3; k++) c->color[row][col][k] = c->color[y][x][k] / 5;
                }
            }
        }
    }
}

/* The square of a side that holds the most ink; sums holds the ink above and left of every place. */
static s32 fullest(s32 (*sums)[ROUGH + 1], s32 side, s32* left, s32* top) {
    s32 most = -1;
    s32 x, y;

    for (y = 0; y + side <= ROUGH; y++) {
        for (x = 0; x + side <= ROUGH; x++) {
            s32 ink = sums[y + side][x + side] - sums[y][x + side] - sums[y + side][x] + sums[y][x];

            if (ink <= most) continue;
            most = ink;
            *left = x;
            *top = y;
        }
    }
    return most;
}

/* The window for the second pass, from what the first one has drawn: the smallest square that holds HOLD parts in a
 * hundred of it. A long gun or a wing's tip runs over the picture's edge, and the body is large enough to read. */
static void window(Canvas* c) {
    s32 sums[ROUGH + 1][ROUGH + 1];
    s32 small = 1, large = ROUGH;
    s32 left = 0, top = 0;
    s32 x0 = ROUGH, x1 = 0, y0 = ROUGH, y1 = 0;
    s32 x, y;
    float scale;

    __builtin_memset(sums, 0, sizeof(sums));
    for (y = 0; y < ROUGH; y++) {
        for (x = 0; x < ROUGH; x++) {
            /* closer: what lies high and in front counts more, so the square finds the head */
            s32 ink = c->ink[y][x] ? 1 + CLOSE * (4 * (ROUGH - y) + (ROUGH - x)) / (ROUGH / 4) : 0;

            sums[y + 1][x + 1] = ink + sums[y][x + 1] + sums[y + 1][x] - sums[y][x];
        }
    }
    if (sums[ROUGH][ROUGH] == 0) return;
    while (small < large) {
        s32 side = (small + large) / 2;

        if (fullest(sums, side, &left, &top) * 100 >= sums[ROUGH][ROUGH] * HOLD) large = side;
        else small = side + 1;
    }
    fullest(sums, large, &left, &top);
    for (y = top; y < top + large; y++) {
        for (x = left; x < left + large; x++) {
            if (!c->ink[y][x]) continue;
            x0 = low(x0, x);
            x1 = high(x1, x + 1);
            y0 = low(y0, y);
            y1 = high(y1, y + 1);
        }
    }
    scale = c->scale * (FIELD - 2 * (FIRST + EDGE)) / large;
    c->x += (x0 + x1) / 2.0f / c->scale - FIELD / 2 / scale;
    c->y += (y0 + y1) / 2.0f / c->scale - FIELD / 2 / scale;
    c->scale = scale;
}

/* Follows the model in memory. Returns 0 unless it is whole. */
static s32 take(Fighter* f, const sLoadedMechas* mecha) {
    uptr list;
    s32 bones, blocks;

    if (blockSize(mecha, pcStateTypeId("sLoadedMechas")) < (s32)offsetof(sLoadedMechas, m11C_previousTranslation)) {
        return 0;
    }
    list = (uptr)mecha->m0_model - (uptr)battleMechaInitVar4;
    if (list >= sizeof(battleMechaInitVar4) || list % sizeof(sMechaInitVar4)) {
        return 0; /* a freed one has none */
    }
    bones = blockSize(mecha->m4_bones, pcStateTypeId("sMechaBone")) / (s32)sizeof(sMechaBone);
    if (bones == 0 || mecha->m4_bones->mA_numBones > low(bones, BONES)) {
        return 0;
    }
    blocks = blockSize(mecha->m0_model->m0_blocks, pcStateTypeId("sModelBlock*")) / (s32)sizeof(sModelBlock*);
    f->mecha = mecha;
    f->bones = mecha->m4_bones->mA_numBones;
    f->blocks = low(mecha->m0_model->m4_count, blocks);
    return stand(mecha, f->bones, f->places);
}

/* The window that holds the whole extent in its middle, rim samples clear round it in a field of so many. */
static s32 fit(Canvas* c, s32 field, s32 rim) {
    float side = c->right - c->left > c->bottom - c->top ? c->right - c->left : c->bottom - c->top;

    if (side <= 0) {
        return 0;
    }
    c->scale = (field - 2 * rim) / side;
    c->x = (c->left + c->right) / 2 - field / 2 / c->scale;
    c->y = (c->top + c->bottom) / 2 - field / 2 / c->scale;
    return 1;
}

/* The model as large as the window takes, in its middle. */
static s32 draw(Canvas* c, const Fighter* f, const u16 (*vram)[1024]) {
    c->vram = NULL;
    c->left = c->top = NOWHERE;
    c->right = c->bottom = -NOWHERE;
    figure(c, f);
    if (!fit(c, ROUGH, FIRST)) {
        return 0;
    }
    c->vram = vram;
    figure(c, f);
    window(c);
    figure(c, f);
    crease(c);
    return 1;
}

/* The picture's size pixels each way, from the samples. */
static void average(const Canvas* c, Pixel* p, s32 size) {
    s32 step = FIELD / size;
    s32 at, i, k;

    __builtin_memset(p, 0, size * size * sizeof(*p));
    for (at = 0; at < size * size; at++, p++) {
        for (i = 0; i < step * step; i++) {
            s32 row = at / size * step + i / step, col = at % size * step + i % step;

            if (!c->ink[row][col]) continue;
            p->ink++;
            for (k = 0; k < 3; k++) p->rgb[k] += c->color[row][col][k];
        }
        if (p->ink * 2 < step * step) p->ink = 0; /* a hard outer edge */
        for (k = 0; k < 3 && p->ink; k++) p->rgb[k] /= p->ink;
    }
}

/* The palette's entry for a colour, a new one while there is room. */
static s32 entryFor(u16* palette, s32* count, u16 color) {
    s32 best = 1, gap = 0x7FFF;
    s32 i, k;

    for (i = 1; i < *count; i++) {
        s32 d = 0;

        if (palette[i] == color) return i;
        for (k = 0; k < 15; k += 5) {
            s32 step = (palette[i] >> k & 31) - (color >> k & 31);
            d += step * step;
        }
        if (d < gap) {
            gap = d;
            best = i;
        }
    }
    if (*count == 256) return best;
    palette[*count] = color;
    return (*count)++;
}

/* A pixel's colour, farther from the mean around it: the averages are dull, and at this size the parts have to come
 * apart. */
static u16 sharpened(const Pixel (*from)[SIZE], s32 x, s32 y) {
    s32 sum[3] = {0, 0, 0};
    s32 count = 0;
    u16 color = 0x8000;
    s32 i, j, k;

    for (j = high(y - 2, 0); j <= y + 2 && j < SIZE; j++) {
        for (i = high(x - 2, 0); i <= x + 2 && i < SIZE; i++) {
            if (!from[j][i].ink) continue;
            count++;
            for (k = 0; k < 3; k++) sum[k] += from[j][i].rgb[k];
        }
    }
    for (k = 0; k < 3; k++) {
        s32 v = from[y][x].rgb[k];

        v += (v - sum[k] / count) * SHARP / 100;
        color |= low(high(v, 0), 255) / 8 << (k * 5);
    }
    return color;
}

/* The finer picture has room for the whole outline, a long gun and a wing's tip too. */
static void finer(Canvas* c, const Fighter* f, u16* cells) {
    Pixel mean[PC_TURN_FINE * PC_TURN_FINE];
    s32 i, k;

    fit(c, FIELD, FINE_RIM);
    figure(c, f);
    crease(c);
    edge(c, FINE_EDGE);
    average(c, mean, PC_TURN_FINE);
    for (i = 0; i < PC_TURN_FINE * PC_TURN_FINE; i++) {
        cells[i] = mean[i].ink ? 0x8000 : 0;
        for (k = 0; k < 3 && mean[i].ink; k++) cells[i] |= mean[i].rgb[k] / 8 << (k * 5);
    }
}

s32 pcModelPortrait(const sLoadedMechas* mecha, const u16 (*vram)[1024], u16* palette, u8* pixels, u16* cells) {
    Fighter fighter;
    Canvas c;
    Pixel mean[SIZE][SIZE];
    s32 count = 1;
    s32 x, y;

    if (!take(&fighter, mecha) || !draw(&c, &fighter, vram)) {
        return 0;
    }
    edge(&c, EDGE);
    average(&c, mean[0], SIZE);
    __builtin_memset(palette, 0, 256 * sizeof(palette[0]));
    for (y = 0; y < SIZE; y++) {
        for (x = 0; x < SIZE; x++) {
            pixels[y * SIZE + x] = mean[y][x].ink ? entryFor(palette, &count, sharpened(mean, x, y)) : 0;
        }
    }
    if (cells != NULL) finer(&c, &fighter, cells);
    return count > 1;
}
