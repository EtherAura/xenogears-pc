/* A person's drawings taken apart for the panel's small pictures
 * (photo_sheet.c), beside what the game's own code uploads and draws of the
 * same sheets. The sheets are made up, of both kinds. */
#include <math.h>
#include <string.h>
#include "common.h"
#include "psyq.h"
#include "main/sprite.h"
#include "extras/replace.h"
#include "system/photo_sheet.h"
#include "test/check.h"

enum { TILES = 24, DRAWINGS = 60, FULL = 63, DEPTH = 1024 };
static int checks, failures;

void uploadCharacterSprite(SpriteActorCore* actor, s32 frameId, SpriteVramData* vram);
void submitSpriteActorToRendering(SpriteActorCore* actor, OTag* ot);
void SetGeomScreen(s32 h);
void SetGeomOffset(s32 x, s32 y);

s16 rcossin_tbl[0x1000 * 2];
s32 fieldDrawEnvsInitialized;
u8 isBattleOverlayLoaded, isWorldMapOverlayLoaded;
u8 *shapeTransfertTableCurrentEntry, *shapeTransfertTableEnd;
extern Vec2s16 tpageLocationTable[8];

/* The game's list of uploads: the last one asked for goes first. */
static struct {
    void* data;
    int x, y, w, h;
} sends[FULL + 1];
static int sent;
void addToShapeTransfertTable(void* data, s16 x, s16 y, s16 w, s16 h) {
    sends[sent].data = data;
    sends[sent].x = x, sends[sent].y = y, sends[sent].w = w, sends[sent].h = h;
    sent++;
}
static void upload(u16* vram) {
    int x, y;
    while (sent > 0) {
        const u16* from = sends[--sent].data;
        for (y = 0; y < sends[sent].h; y++)
            for (x = 0; x < sends[sent].w; x++)
                vram[(sends[sent].y + y) * PHOTO_VRAM_W + sends[sent].x + x] = from ? from[y * sends[sent].w + x] : 0;
    }
}

void pcSpriteInterpolationBase(const double* offset) {}
void pcSpriteInterpolationPrim(void* actor, void* primitive, unsigned part) {}
int pcGameplayField60(void) { return 0; }
int pcGameplayFeiRunArmOffset(const struct SpriteActorCore* actor) { return 0; }
void pcTextureClass(void* prim, int kind) {}
void pcSpritePosePart(const void* actor, void* prim, const void* v0, const void* v1, const void* v2,
                      unsigned tpage, unsigned clut, int u, int v, int w, int h) {}
void pcSpritePoseSpace(void* prim, unsigned view, int x0, int y0, int x1, int y1, int x2, int y2) {}
void pcSpritePoseTiming(const void* actor, unsigned holdTables) {}
/* Nothing is allocated: the person below has all its parts. */
void* allocateHeap(s32 size, s32 mode) { return NULL; }
void freeHeap(void* data) {}
s32 getAllocationSize(void* data) { return 0; }
s32 pcHeapRequest(s32 nativeSize, s32 retailSize) { return nativeSize; }
void pcHeapUnsupported(void) {}
void resetPerSubgroupTransforms(SpriteActorCore* actor) {}

/* The port's copy of the video memory, and an art pack. */
uint16_t vramShadow[PHOTO_VRAM_H][PHOTO_VRAM_W];
static struct {
    unsigned libraries, version;
    int replacers, count, pending, gone;
    XgPrim quads[PHOTO_PARTS];
    XgReplace answers[PHOTO_PARTS];
    XgReplaceImage image;
} pack;
unsigned xgReplaceChosen(void) { return pack.libraries; }
XgReplacer* xgReplacerCreate(void) {
    pack.replacers++;
    return (XgReplacer*)&pack;
}
void xgReplacerDestroy(XgReplacer* r) { pack.replacers -= r == (XgReplacer*)&pack; }
const XgReplaceImage* xgReplaceImage(uint64_t id) { return pack.gone || !id ? NULL : &pack.image; }
int xgReplacePrims(XgReplacer* r, unsigned libraries, const XgVgpu* gpu, const uint16_t* vram, unsigned version,
                   uint64_t identity, const XgPrim* prims, int n, int poseParts, XgReplace* out, int* pending) {
    EXPECT(r == (XgReplacer*)&pack && libraries == pack.libraries && !gpu && vram != &vramShadow[0][0] && poseParts == n);
    memcpy(pack.quads, prims, (size_t)n * sizeof *prims);
    memcpy(out, pack.answers, (size_t)n * sizeof *out);
    pack.count = n;
    pack.version = version;
    *pending = pack.pending;
    return 0;
}

static unsigned seed = 1;
static int any(int count) {
    seed = seed * 1664525u + 1013904223u;
    return (int)((seed >> 8) % (unsigned)count);
}

static u32 sheet[0x10000];
static u16 mine[PHOTO_VRAM_W * PHOTO_VRAM_H], games[PHOTO_VRAM_W * PHOTO_VRAM_H];

static u8* byte(u8* p, int value) {
    *p = (u8)value;
    return p + 1;
}
static u8* half(u8* p, int value) { return byte(byte(p, value), value >> 8); }

/* ready: its texels are in video memory already. */
static void draw(int ready) {
    u8* const start = (u8*)sheet;
    u8* p = start + 2 * (DRAWINGS + 1);
    int tile[TILES], w[TILES], h[TILES], i, n, k;
    memset(sheet, 0, sizeof sheet);
    half(start, DRAWINGS | (ready ? 0x8000 : any(8) << 9));
    for (i = 0; i < TILES; i++) {
        const int deep = any(4) == 0;
        while ((p - start) & (ready ? 0 : 3)) p++;
        tile[i] = (int)(p - start);
        w[i] = 4 * (1 + any(ready ? 16 : 8));
        h[i] = 1 + any(ready ? 100 : 40);
        if (ready) {
            const int elsewhere = any(3) == 0;
            p = byte(p, deep | any(8) << 1 | elsewhere << 4 | any(8) << 5);
            if (elsewhere) p = byte(p, any(256));
            p = byte(byte(byte(byte(p, any(256)), any(256)), w[i]), h[i]);
        } else {
            p = half(byte(byte(p, w[i]), h[i]), deep | any(0x8000) << 1);
            for (k = 0; k < (w[i] >> (deep ? 0 : 1)) * h[i]; k++) p = byte(p, any(256));
        }
    }
    for (n = 1; n <= DRAWINGS; n++) {
        const int wide = any(2), parts = n == 1 ? 0 : n == 2 ? FULL : 1 + any(9);
        int uses[FULL];
        while ((p - start) & 1) p++;
        half(start + 2 * n, (int)(p - start));
        p = byte(byte(byte(byte(p, parts | wide << 7 | any(2) << 6), any(256)), any(256)), any(256));
        if (!ready) p = byte(byte(p, any(33)), any(65));
        for (i = 0; i < parts; i++) {
            uses[i] = any(TILES);
            if (ready) p = half(p, tile[uses[i]]);
            else p = half(half(p, tile[uses[i]] / 4), any(20) | any(24) << 5 | any(32) << 11);
        }
        for (i = 0; i < parts; i++) {
            while (any(3) == 0) {
                const int what = any(8);
                if (any(2)) {
                    p = byte(p, 0x80 | what | any(8) << 3);
                    if (what & 1) p = byte(p, any(17) - 8);
                    if (what & 2) p = byte(p, any(17) - 8);
                } else {
                    const int moves = any(2), turns = any(2);
                    p = byte(p, 0xC0 | what | moves << 5 | turns << 4 | any(2) << 3);
                    if (moves) p = byte(byte(p, any(41) - 20), any(41) - 20);
                    if (turns) p = byte(p, any(256));
                }
            }
            p = byte(p, any(128));
            if (wide) p = half(half(p, any(301) - 150), any(301) - 150);
            else p = byte(byte(p, any(256)), any(256));
        }
    }
}

static struct {
    SpriteActorCore actor;
    SpriteObject object;
    SubSprite parts[FULL];
    SubgroupTransform bends[8];
    SpriteActorExtra extra;
    SpriteVramData vram;
    s16 pages[16];
} is;

/* Straight before the camera, a texel a pixel. */
static void person(void) {
    int i;
    memset(&is, 0, sizeof is);
    is.actor.m3C_x0_type = 1;
    is.actor.m20_object = &is.object;
    is.actor.m24_vramData = &is.vram;
    is.actor.m7C_extra = &is.extra;
    is.actor.m2C_scale = 4096;
    is.actor.m3C_x5_blendMode = any(5);
    is.actor.m3C_x8 = any(2) ? 0 : any(256);
    is.actor.m3C_x1B = any(2);
    is.object.m30_subSprites = is.parts;
    is.object.m34_perSubgroupTransform = is.bends;
    for (i = 0; i < 3; i++) is.object.mC_matrix.m[i][i] = 4096;
    is.object.mC_matrix.t[2] = DEPTH;
    is.vram.m0_spriteData = (uptr)sheet;
    is.vram.m4_vramLocation.vx = 0x280 + any(4) * 0x20;
    is.vram.m4_vramLocation.vy = any(7) * 0x40;
    is.vram.m8_clut.vx = 0x100 + 16 * any(8);
    is.vram.m8_clut.vy = 0x1E0 + any(32);
    for (i = 0; i < 8; i++) {
        is.pages[2 * i] = 0x140 + any(9) * 0x20;
        is.pages[2 * i + 1] = any(8) * 0x40;
    }
    is.actor.mA8_x0 = any(2);
    if (any(3)) is.extra.m18_vramLocations = is.pages;
}

static PhotoSheet sheetOf(void) {
    return (PhotoSheet){.data = (const u8*)sheet, .x = is.vram.m4_vramLocation.vx, .y = is.vram.m4_vramLocation.vy,
                        .clutX = is.vram.m8_clut.vx, .clutY = is.vram.m8_clut.vy, .blend = is.actor.m3C_x5_blendMode,
                        .hidden = is.actor.m3C_x8, .layered = is.actor.m3C_x1B,
                        .pages = is.actor.mA8_x0 ? is.extra.m18_vramLocations : NULL, .shared = &tpageLocationTable[0].vx,
                        .flipY = is.actor.m3C_x4};
}

static int near(float a, int b, float most) { return fabsf(a - (float)b) <= most; }

/* An art pack is asked for exactly the quads that the game draws, in its order. */
static void asked(const PhotoSheet* s, int n, const POLY_FT4* const* order, int count) {
    static u8 out[8 * 8 * 4];
    PhotoBook* book;
    int i;
    memcpy(vramShadow, mine, sizeof vramShadow);
    pack.libraries = XG_REPLACE_CELS;
    pack.count = 0;
    book = photoBookOpen(s, DRAWINGS);
    EXPECT(photoBookPaint(book, n, out, 8, 8, 8) == 1 && pack.count == count);
    for (i = 0; i < count; i++) {
        const POLY_FT4* q = order[i];
        const XgPrim* p = &pack.quads[i];
        const int most = q->x0 == q->x2 && q->y0 == q->y1 ? 0 : 2;
        EXPECTF(near(p->x[0], q->x0, most) && near(p->y[0], q->y0, most) && near(p->x[1], q->x1, most) && near(p->y[1], q->y1, most) &&
                near(p->x[2], q->x2, most) && near(p->y[2], q->y2, most) && near(p->x[3], q->x3, most) && near(p->y[3], q->y3, most),
                "drawing %d, quad %d", n, i);
        EXPECT(p->tpage == q->tpage && p->clut == q->clut && p->count == 4 && !p->window);
        EXPECT(p->flags == (XG_PRIM_TEXTURED | (q->code & 2 ? XG_PRIM_SEMI : 0)));
        if (!most) EXPECT(p->u[0] == q->u0 && p->v[0] == q->v0 && (u8)p->u[1] == q->u1 && p->v[1] == q->v1 &&
                          p->u[2] == q->u2 && (u8)p->v[2] == q->v2 && (u8)p->u[3] == q->u3 && (u8)p->v[3] == q->v3);
    }
    photoBookClose(book);
    EXPECT(pack.replacers == 0);
    pack.libraries = 0;
}

static int submit(const POLY_FT4* order[FULL]) {
    static POLY_FT4 quads[FULL + 1];
    OTag ot[8] = {0};
    int i, count = 0;
    shapeTransfertTableCurrentEntry = (u8*)quads;
    shapeTransfertTableEnd = (u8*)(quads + FULL + 1);
    submitSpriteActorToRendering(&is.actor, &ot[7]);
    for (i = 7; i >= 0; i--) {
        const POLY_FT4* q = (const POLY_FT4*)getaddr(&ot[i]);
        for (; q; q = (const POLY_FT4*)getaddr(q)) order[count++] = q;
    }
    return count;
}

static void drawings(int flipY) {
    const POLY_FT4* order[FULL];
    PhotoPart parts[PHOTO_PARTS];
    int n, i, count, shown, turned = 0;
    for (n = 0; n <= DRAWINGS + 1; n++) {
        PhotoSheet s;
        person();
        is.actor.m3C_x4 = flipY;
        s = sheetOf();
        shown = photoSheetParts(&s, n, mine, parts);
        if (n == 0 || n > DRAWINGS) {
            EXPECT(shown == 0);
            continue;
        }
        EXPECT(photoSheetEmpty(&s, n) == (n == 1));
        uploadCharacterSprite(&is.actor, n, &is.vram);
        upload(games);
        EXPECTF(memcmp(mine, games, sizeof mine) == 0, "drawing %d: other texels", n);
        count = submit(order);
        EXPECTF(shown == count, "drawing %d: %d parts, the game draws %d", n, shown, count);
        if (shown != count) continue;
        for (i = 0; i < count; i++) {
            const POLY_FT4* q = order[count - 1 - i];
            const PhotoPart* part = &parts[i];
            const SubgroupTransform* bend = &is.bends[part->group];
            const float most = bend->m6_rotateZ ? 1.1f : 0;
            int u = part->u, wide = part->w - 1;
            turned += bend->m6_rotateZ != 0;
            EXPECTF(near(part->x[0], q->x0, most) && near(part->y[0], q->y0, most) && near(part->x[1], q->x1, most) &&
                    near(part->y[1], q->y1, most) && near(part->x[2], q->x2, most) && near(part->y[2], q->y2, most),
                    "drawing %d, part %d: %g,%g %g,%g %g,%g, the game's %d,%d %d,%d %d,%d", n, i, part->x[0], part->y[0],
                    part->x[1], part->y[1], part->x[2], part->y[2], q->x0, q->y0, q->x1, q->y1, q->x2, q->y2);
            if (q->x3 < q->x0 && --u < 0) u = 0, wide--;
            EXPECTF(q->u0 == u && q->v0 == part->v && q->u3 == (u8)(u + wide) && q->v3 == (u8)(part->v + part->h - 1) &&
                    q->tpage == part->tpage && q->clut == part->clut,
                    "drawing %d, part %d: %d,%d %dx%d page %x colours %x, the game's %d,%d %d,%d %x %x", n, i, part->u, part->v,
                    part->w, part->h, part->tpage, part->clut, q->u0, q->v0, q->u3, q->v3, q->tpage, q->clut);
            EXPECT(((q->code & 2) != 0) == part->clear);
        }
        if (n % 8 == 3) asked(&s, n, order, count);
        /* The panel mirrors the finished picture about its middle. */
        is.actor.m3C_x3_flipX = 1;
        EXPECT(submit(order) == shown);
        for (i = 0; i < shown; i++) {
            const POLY_FT4* q = order[shown - 1 - i];
            const PhotoPart* part = &parts[i];
            const float most = is.bends[part->group].m6_rotateZ ? 1.1f : 0;
            EXPECTF(near(-part->x[0], q->x0, most) && near(part->y[0], q->y0, most) &&
                    near(-part->x[1], q->x1, most) && near(part->y[1], q->y1, most) &&
                    near(-part->x[2], q->x2, most) && near(part->y[2], q->y2, most),
                    "mirrored drawing %d, part %d, flipY %d", n, i, flipY);
        }
    }
    EXPECT(turned > 0);
}

/* ---- painting ------------------------------------------------------------- */

static u16 texel(const PhotoPart* part, int x, int y) {
    const int u = (part->u + x) & 255, v = (part->v + y) & 255, deep = part->tpage >> 7 & 1;
    const u16 word = mine[((part->tpage & 16) * 16 + v) * PHOTO_VRAM_W + (part->tpage & 15) * 64 + (u >> (2 - deep))];
    const int index = deep ? word >> 8 * (u & 1) & 255 : word >> 4 * (u & 3) & 15;
    return mine[(part->clut >> 6) * PHOTO_VRAM_W + (part->clut & 63) * 16 + index];
}

static int same(const u8* c, u16 colour, int alpha) {
    int k;
    for (k = 0; k < 3; k++) {
        const int five = colour >> 5 * k & 31;
        if (c[k] != (five << 3 | five >> 2)) return 0;
    }
    return c[3] == alpha;
}

static void painting(void) {
    static u8 out[96 * 96 * 4], indices[256 * 256];
    u16 colours[256];
    int deep, flips, k, x, y;
    for (k = 0; k < PHOTO_VRAM_W * PHOTO_VRAM_H; k++) mine[k] = (u16)(any(5) ? any(0x10000) : 0);
    for (deep = 0; deep < 2; deep++)
        for (flips = 0; flips < 4; flips++) {
            PhotoPart part = {.tpage = (u16)(5 | 16 | deep << 7), .clut = (u16)(480 << 6 | 20), .u = 250, .v = 245, .w = 12, .h = 20};
            const float left = flips & 1 ? 40 : 28, top = flips & 2 ? 60 : 40, right = 68 - left, bottom = 100 - top;
            const float xs[] = {left, right, left}, ys[] = {top, top, bottom};
            int clear;
            for (clear = 0; clear < 2; clear++) {
                PhotoTexels t;
                part.clear = (u8)clear;
                t = photoPartTexels(mine, &part, indices, colours);
                memset(out, 0, sizeof out);
                photoPaint(&t, xs, ys, (PhotoFit){0, 0, 1}, out, 96, 96);
                for (y = 0; y < 96; y++)
                    for (x = 0; x < 96; x++) {
                        const int in = x >= 28 && x < 40 && y >= 40 && y < 60;
                        const u16 c = in ? texel(&part, flips & 1 ? 39 - x : x - 28, flips & 2 ? 59 - y : y - 40) : 0;
                        const u8* at = &out[4 * (y * 96 + x)];
                        EXPECTF(c ? same(at, c, clear && c & 0x8000 ? 128 : 255) : at[3] == 0, "%d,%d flips %d", x, y, flips);
                    }
                /* Twice as large, and only as much of it as there is room for. */
                memset(out, 0, sizeof out);
                photoPaint(&t, xs, ys, (PhotoFit){34, 44, 2}, out, 10, 96);
                for (y = 0; y < 96; y++)
                    for (x = 0; x < 10; x++) {
                        const int px = x / 2 + 34, py = y / 2 + 44;
                        const u16 c = px < 40 && py < 60 ? texel(&part, flips & 1 ? 39 - px : px - 28, flips & 2 ? 59 - py : py - 40) : 0;
                        const u8* at = &out[4 * (y * 10 + x)];
                        EXPECT(c ? same(at, c, clear && c & 0x8000 ? 128 : 255) : at[3] == 0);
                    }
                EXPECT(out[4 * 96 * 10] == 0 && out[4 * 96 * 10 + 3] == 0);
            }
        }
}

/* Turned by a quarter, and one clear thing over another. */
static void turning(void) {
    static const u8 red[] = {200, 0, 0, 255, 0, 200, 0, 255}, blue[] = {0, 0, 100, 128};
    PhotoTexels t = {.pixels = red, .stride = 2, .w = 2, .h = 1};
    const float xs[] = {3, 3, 2}, ys[] = {1, 3, 1}, all[] = {0, 4, 0}, high[] = {0, 0, 4};
    u8 out[4 * 4 * 4] = {0}, small[2 * 3 * 4];
    photoPaint(&t, xs, ys, (PhotoFit){0, 0, 1}, out, 4, 4);
    EXPECT(out[4 * 6] == 200 && out[4 * 6 + 3] == 255 && out[4 * 10 + 1] == 200 && out[4 * 5 + 3] == 0 && out[4 * 7 + 3] == 0);
    t = (PhotoTexels){.pixels = blue, .stride = 1, .w = 1, .h = 1, .clear = 1};
    photoPaint(&t, all, high, (PhotoFit){0, 0, 1}, out, 4, 4);
    EXPECT(out[0] == 0 && out[2] == 100 && out[3] == 128);
    EXPECT(out[4 * 6] == 100 && out[4 * 6 + 2] == 50 && out[4 * 6 + 3] == 255);
    t.clear = 0;
    photoPaint(&t, all, high, (PhotoFit){0, 0, 1}, out, 4, 4);
    EXPECT(out[4 * 6] == 0 && out[4 * 6 + 2] == 100 && out[4 * 6 + 3] == 255);
    /* Nothing of an empty pixel. */
    t.pixels = (const u8[]){9, 9, 9, 0};
    photoPaint(&t, all, high, (PhotoFit){0, 0, 1}, out, 4, 4);
    EXPECT(out[4 * 6] == 0 && out[4 * 6 + 2] == 100 && out[4 * 6 + 3] == 255);
    t.pixels = blue;
    /* No room, or no size at all. */
    photoPaint(&t, all, all, (PhotoFit){0, 0, 1}, out, 4, 4);
    photoPaint(&t, all, high, (PhotoFit){0, 0, 0}, out, 4, 4);
    memset(out, 0, sizeof out);
    memcpy(out, (u8[]){100, 0, 0, 255}, 4);
    memcpy(out + 4, (u8[]){0, 0, 200, 255}, 4);
    memcpy(out + 16, (u8[]){250, 250, 250, 0}, 4);
    memset(small, 9, sizeof small);
    photoShrink(out, 2, 2, 2, small, 3);
    /* Clear pixels don't darken what is beside them. */
    EXPECT(small[0] == 50 && small[1] == 0 && small[2] == 100 && small[3] == 128);
    EXPECT(small[4 + 3] == 0 && small[8] == 9 && small[12 + 3] == 0 && small[20] == 9);
}

/* ---- a figure's book ------------------------------------------------------ */

enum { COMMON = 12, W = 40, H = 50, WIDE = 160, HIGH = 200 };
typedef struct {
    int x, y, w, h, colour, clear, turn; /* turn: 256 are a full one */
} Box;

/* Each drawing is the boxes up to one without a width, the topmost first, in
 * one of the eight colours. */
static PhotoSheet plain(const Box* boxes, int drawings, int loose) {
    u8* const start = (u8*)sheet;
    u8* p = start + 2 * (drawings + 1);
    int n, i, k;
    memset(sheet, 0, sizeof sheet);
    half(start, drawings | (loose ? 0 : 0x8000));
    for (n = 1; n <= drawings; n++) {
        int count = 0, at[8];
        while (boxes[count].w) count++;
        for (i = 0; i < count; i++) {
            while ((p - start) & 3) p++;
            at[i] = (int)(p - start);
            if (loose) {
                p = half(byte(byte(p, boxes[i].w), boxes[i].h), 0);
                for (k = 0; k < boxes[i].w / 2 * boxes[i].h; k++) p = byte(p, boxes[i].colour * 17);
            } else p = byte(byte(byte(byte(byte(p, (boxes[i].colour - 1) << 1), 4), 0), boxes[i].w), boxes[i].h);
        }
        while ((p - start) & 1) p++;
        half(start + 2 * n, (int)(p - start));
        p = byte(byte(byte(byte(p, count | 0x80), 0), 0), 0);
        if (loose) p = byte(byte(p, 64), 64);
        for (i = 0; i < count; i++) {
            if (loose) p = half(half(p, at[i] / 4), 0);
            else p = half(p, at[i]);
        }
        for (i = 0; i < count; i++) {
            if (boxes[i].turn) p = byte(byte(p, 0xD0), boxes[i].turn);
            p = half(half(byte(p, boxes[i].clear << 4), boxes[i].x), boxes[i].y);
        }
        boxes += count + 1;
    }
    /* A texture page for each colour. */
    for (i = 0; i < 256; i++)
        for (k = 0; k < 8 * 64; k++) vramShadow[i][0x140 + k] = (u16)((k / 64 + 1) * 0x1111);
    for (k = 0; k < 16; k++) {
        vramShadow[481][0x100 + k] = (u16)(k ? 0x8000 | k | k << 5 | 2 * k << 10 : 0);
        vramShadow[481][0x110 + k] = 0x801F; /* red */
    }
    return (PhotoSheet){.data = (const u8*)sheet, .x = 0x140, .clutX = 0x100, .clutY = 481, .shared = &tpageLocationTable[0].vx};
}

/* What is filled of a picture. */
typedef struct {
    int left, top, right, bottom;
} Filled;
static Filled filled(const u8* out, int w, int h, int stride) {
    Filled f = {w, h, 0, 0};
    int x, y;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            if (out[4 * (y * stride + x) + 3] < 128) continue;
            f.left = x < f.left ? x : f.left, f.right = x + 1 > f.right ? x + 1 : f.right;
            f.top = y < f.top ? y : f.top, f.bottom = y + 1;
        }
    return f;
}
static int fills(Filled f, double left, double top, double right, double bottom) {
    return near((float)left, f.left, 1) && near((float)top, f.top, 1) && near((float)right, f.right, 1) && near((float)bottom, f.bottom, 1);
}
static int looks(const u8* at, int r, int g, int b, int a) { return at[0] == r && at[1] == g && at[2] == b && at[3] == a; }
/* The colour of a palette's entry, as plain() has them. */
static int bright(int five) { return five << 3 | five >> 2; }

static void book(int loose) {
    static u8 out[(WIDE + 8) * HIGH * 4];
    static u16 before[PHOTO_VRAM_W * PHOTO_VRAM_H], none[PHOTO_VRAM_W * PHOTO_VRAM_H];
    static u32 sheetBefore[0x10000];
    static const Box boxes[] = {{-10, -40, 20, 40, 3}, {0}, {-30, -40, 60, 40, 4}, {0}, {-10, -100, 20, 100, 5}, {0},
                                {0}, {100, 50, 8, 8, 6}, {0}, {-10, -40, 20, 20, 1}, {-10, -40, 20, 40, 2}, {0},
                                {-10, -20, 20, 20, 7, 1}, {-10, -40, 20, 40, 2}, {0},
                                {0, -40, 20, 40, 3, 0, 32}, {0}, {0, -40, 20, 40, 3, 0, 224}, {0}};
    enum { DRAWN = 9 + COMMON };
    Box all[sizeof boxes / sizeof *boxes + 2 * COMMON];
    PhotoSheet s;
    PhotoBook* b;
    int i, k;
    memcpy(all, boxes, sizeof boxes);
    for (i = 0; i < COMMON; i++) {
        all[sizeof boxes / sizeof *boxes + 2 * i] = (Box){-10, -40, 20, 40, 8};
        all[sizeof boxes / sizeof *boxes + 2 * i + 1] = (Box){0};
    }
    s = plain(all, DRAWN, loose);
    memcpy(before, vramShadow, sizeof before);
    memcpy(sheetBefore, sheet, sizeof sheet);
    b = photoBookOpen(&s, DRAWN);
    /* It keeps the texels of the moment it was opened in. */
    memset(vramShadow, 0, sizeof vramShadow);
    memset(out, 77, sizeof out);
    EXPECT(photoBookPaint(b, 1, out, W, H, W + 8) == 1);
    /* 40 high: 92 % of the picture, the feet at 96 %, in the middle. */
    EXPECT(fills(filled(out, W, H, W + 8), 8.5, 2, 31.5, 48));
    EXPECT(looks(&out[4 * (25 * (W + 8) + 20)], bright(3), bright(3), bright(6), 255));
    for (i = 0; i < H; i++)
        for (k = 0; k < 4 * 8; k++) EXPECT(out[4 * (i * (W + 8) + W) + k] == 77);
    EXPECT(out[4 * H * (W + 8)] == 77);
    /* Too wide and too high for that: smaller, but with the feet where all have them. */
    photoBookPaint(b, 2, out, W, H, W);
    EXPECT(fills(filled(out, W, H, W), 1.4, 48 - 40 * .62, 38.6, 48));
    photoBookPaint(b, 3, out, W, H, W);
    EXPECT(fills(filled(out, W, H, W), 20 - 4.6, 2, 20 + 4.6, 48));
    /* A small one isn't made larger than the rest, wherever it is drawn. */
    photoBookPaint(b, 5, out, W, H, W);
    EXPECT(fills(filled(out, W, H, W), 20 - 4.6, 48 - 9.2, 20 + 4.6, 48));
    /* The first part is on top, and shines through where it is to. */
    photoBookPaint(b, 6, out, W, H, W);
    EXPECT(looks(&out[4 * (10 * W + 20)], bright(1), bright(1), bright(2), 255));
    EXPECT(looks(&out[4 * (40 * W + 20)], bright(2), bright(2), bright(4), 255));
    photoBookPaint(b, 7, out, W, H, W);
    EXPECT(looks(&out[4 * (40 * W + 20)], (bright(7) + bright(2)) / 2, (bright(7) + bright(2)) / 2, (bright(14) + bright(4)) / 2, 255));
    /* An eighth turned, to either side: all four corners count, 42.4 across and as much high. */
    for (i = 8; i <= 9; i++) {
        photoBookPaint(b, i, out, W, H, W);
        EXPECT(fills(filled(out, W, H, W), 1.4, 48 - 37.2, 38.6, 48));
    }
    /* Nothing was drawn for these. */
    for (i = 0; i < 4; i++) {
        memset(out, 77, sizeof out);
        EXPECT(photoBookPaint(b, (int[]){4, 0, -1, DRAWN + 1}[i], out, W, H, W) == 1);
        EXPECT(filled(out, W, H, W).bottom == 0 && looks(&out[4 * (W * H - 1)], 0, 0, 0, 0) && out[4 * W * H] == 77);
    }
    /* Larger pictures, and the smaller ones again. */
    photoBookPaint(b, 1, out, WIDE, HIGH, WIDE);
    EXPECT(fills(filled(out, WIDE, HIGH, WIDE), 34, 8, 126, 192));
    photoBookPaint(b, 1, out, W, H, W);
    EXPECT(fills(filled(out, W, H, W), 8.5, 2, 31.5, 48));
    photoBookClose(b);
    photoBookClose(NULL);
    /* The game's memory stayed as it was. */
    EXPECT(memcmp(sheet, sheetBefore, sizeof sheet) == 0);
    EXPECT(memcmp(vramShadow, none, sizeof none) == 0);
    memcpy(vramShadow, before, sizeof before);
    b = photoBookOpen(&s, DRAWN);
    photoBookPaint(b, 1, out, W, H, W);
    EXPECT(memcmp(vramShadow, before, sizeof before) == 0);
    photoBookClose(b);
}

/* An off-centre drawing exactly 92% of a cell high. Check every pixel,
 * including the air above and below, as both parts cross the origin. */
static void upsideDown(void) {
    static const Box boxes[] = {{-10, -90, 8, 9, 1}, {-10, -81, 20, 37, 2}, {0}};
    PhotoSheet s = plain(boxes, 1, 0);
    u8 out[W * H * 4];
    int x, y;
    for (s.flipY = 0; s.flipY <= 1; s.flipY++) {
        PhotoBook* b = photoBookOpen(&s, 1);
        EXPECT(photoBookPaint(b, 1, out, W, H, W) == 1);
        for (y = 0; y < H; y++) {
            const int row = s.flipY ? H - 1 - y : y;
            for (x = 0; x < W; x++) {
                const int top = row >= 2 && row < 11 && x >= 10 && x < 18;
                const int bottom = row >= 11 && row < 48 && x >= 10 && x < 30;
                const int c = top ? 1 : bottom ? 2 : 0;
                EXPECTF(looks(&out[4 * (y * W + x)], bright(c), bright(c), bright(2 * c), c ? 255 : 0),
                        "pixel %d,%d, flipY %d", x, y, s.flipY);
            }
        }
        photoBookClose(b);
    }
}

static void artPack(void) {
    static u8 out[W * H * 4], image[64 * 128 * 4];
    static const Box boxes[] = {{-10, -40, 20, 20, 1}, {-10, -20, 20, 20, 2}, {0}};
    PhotoSheet s = plain(boxes, 1, 0);
    PhotoBook* b;
    int i, version;
    const u8 *const upper = &out[4 * (13 * W + 20)], *const lower = &out[4 * (37 * W + 20)];
    memset(&pack, 0, sizeof pack);
    b = photoBookOpen(&s, 1);
    EXPECT(photoBookPaint(b, 1, out, W, H, W) == 1 && !pack.count && !pack.replacers); /* none is on */
    photoBookClose(b);
    pack.libraries = XG_REPLACE_CELS | XG_REPLACE_POSES;
    b = photoBookOpen(&s, 1);
    EXPECT(pack.replacers == 1);
    /* It has nothing for these. */
    EXPECT(photoBookPaint(b, 1, out, W, H, W) == 1 && pack.count == 2 && pack.quads[0].y[0] == -20 && pack.quads[1].y[0] == -40);
    EXPECT(looks(upper, bright(1), bright(1), bright(2), 255) && looks(lower, bright(2), bright(2), bright(4), 255));
    version = pack.version;
    /* One part's picture, three pixels a texel, in the part's own colours. */
    memset(image, 9, sizeof image);
    pack.image = (XgReplaceImage){image, 60, 60, 1};
    pack.answers[1] = (XgReplace){.kind = XG_REPLACE_INDEXED, .scale = 3, .u = 4, .w = 20, .h = 20, .id = 1};
    EXPECT(photoBookPaint(b, 1, out, W, H, W) == 1 && pack.version == version);
    EXPECT(looks(upper, bright(9), bright(9), bright(18), 255) && looks(lower, bright(2), bright(2), bright(4), 255));
    /* A true colour picture of more than the part: only the part's share. */
    for (i = 0; i < 64 * 128; i++) memcpy(image + 4 * i, (u8[]){(u8)(i % 64 * 4), (u8)(i / 64 * 2), 5, 255}, 4);
    pack.image = (XgReplaceImage){image, 64, 128, 0};
    pack.answers[1] = (XgReplace){.kind = XG_REPLACE_RGBA, .scale = 2, .u = -2, .v = -30, .w = 32, .h = 64, .id = 1};
    EXPECT(photoBookPaint(b, 1, out, W, H, W) == 1);
    /* The part's middle is at 4 + 10 to the right and 10 down: 32, 80 in the picture. */
    EXPECTF(abs(upper[0] - 32 * 4) <= 4 && abs(upper[1] - 80 * 2) <= 4 && upper[2] == 5 && upper[3] == 255, "%d,%d,%d", upper[0], upper[1], upper[2]);
    /* Not all of the part is in it: the game's own. */
    for (i = 0; i < 4; i++) {
        pack.answers[1].u = (int16_t[]){5, 4, -9, 4}[i];
        pack.answers[1].v = (int16_t[]){0, 1, 0, -45}[i];
        EXPECT(photoBookPaint(b, 1, out, W, H, W) == 1 && looks(upper, bright(1), bright(1), bright(2), 255));
    }
    /* A whole figure's picture, with colours of its own, stands for all its parts. */
    memset(image, 9, sizeof image);
    pack.image = (XgReplaceImage){image, 32, 60, 1};
    pack.answers[0] = (XgReplace){.kind = XG_REPLACE_INDEXED, .pose = 1, .scale = 2, .w = 16, .h = 30, .id = 2, .clut = 481 << 6 | 17,
                                  .x = {-5, 5, -5, 5}, .y = {-30, -30, 0, 0}};
    pack.answers[1] = (XgReplace){.kind = XG_REPLACE_SKIP};
    EXPECT(photoBookPaint(b, 1, out, W, H, W) == 1);
    EXPECT(fills(filled(out, W, H, W), 20 - 5.75, 48 - 34.5, 20 + 5.75, 48) && looks(lower, 255, 0, 0, 255));
    pack.gone = 1;
    EXPECT(photoBookPaint(b, 1, out, W, H, W) == 0 && !filled(out, W, H, W).bottom);
    pack.gone = 0;
    /* Still to be read: the game's own until then. */
    memset(pack.answers, 0, sizeof pack.answers);
    pack.pending = 1;
    EXPECT(photoBookPaint(b, 1, out, W, H, W) == 0 && looks(upper, bright(1), bright(1), bright(2), 255));
    pack.pending = 0;
    pack.answers[1] = (XgReplace){.kind = XG_REPLACE_INDEXED, .scale = 3, .u = 4, .w = 20, .h = 20, .id = 1};
    pack.gone = 1;
    EXPECT(photoBookPaint(b, 1, out, W, H, W) == 0 && looks(upper, bright(1), bright(1), bright(2), 255));
    photoBookClose(b);
    EXPECT(pack.replacers == 0);
    /* Loose texels are laid out anew for each drawing: no answer stays right. */
    s = plain(boxes, 1, 1);
    memset(pack.answers, 0, sizeof pack.answers);
    b = photoBookOpen(&s, 1);
    photoBookPaint(b, 1, out, W, H, W);
    version = pack.version;
    photoBookPaint(b, 1, out, W, H, W);
    EXPECT(pack.version != version);
    photoBookClose(b);
}

int main(void) {
    int i;
    for (i = 0; i < 0x1000; i++) {
        rcossin_tbl[2 * i] = (s16)lround(4096 * sin(i * 6.283185307179586 / 4096));
        rcossin_tbl[2 * i + 1] = (s16)lround(4096 * cos(i * 6.283185307179586 / 4096));
    }
    SetGeomScreen(DEPTH);
    SetGeomOffset(0, 0);
    for (i = 0; i < 40; i++) {
        draw(i & 1);
        unsigned before = seed;
        drawings(0);
        seed = before; /* same actors, same sheets, upside down */
        drawings(1);
    }
    painting();
    turning();
    book(0);
    book(1);
    upsideDown();
    artPack();
    printf("photo sheets: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
