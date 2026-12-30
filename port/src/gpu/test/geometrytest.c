/* Display-copy coverage, whole-quad fallback, perspective and shared edges. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "common.h"
#include "psyq.h"
#include "gte_pc.h"
#include "pc_wide.h"
#include "pc_geometry.h"
#include "gpu/gpu_internal.h"
#include "gpu/gpu.h"
#include "test/env.h"

static int checks;
static void captured(void* user, const uint32_t* words, int count) {
    (void)words; *(int*)user += count;
}
#include "test/check.h"
static void tag(void* addr, double dx, double dy, double depth) {
    u32 word; memcpy(&word, addr, 4);
    GtePrecise v = {(s16)word + dx, (s16)(word >> 16) + dy, depth, word, 1};
    gtePrecisionRecord(addr, &v);
}
static uint32_t hiPixel(int x, int y) {
    uint32_t p = 0;
    if (!gvkHiRead(0, &p, x, y, 1, 1)) return 0;
    return p & 0xffffff;
}
static void clear(void) {
    RECT r = {0, 0, 128, 128};
    ClearImage(&r, 248, 0, 248);
}
static void quad(POLY_F4* p, int x0, int y0, int x1, int y1, double dx, double dy) {
    SetPolyF4(p); setRGB0(p, 248, 248, 248);
    p->x0 = p->x2 = x0; p->x1 = p->x3 = x1;
    p->y0 = p->y1 = y0; p->y2 = p->y3 = y1;
    tag(&p->x0, dx, dy, 1000); tag(&p->x1, dx, dy, 1000);
    tag(&p->x2, dx, dy, 1000); tag(&p->x3, dx, dy, 1000);
}

/* Bledavik's festival NPC has the head over the transparent top of the
 * torso cell. At this projection they touch between native sample rows. */
static int spriteCellJoin(int mirrored) {
    uint16_t texels[8 * 17] = {0};
    uint16_t palette[16] = {0, 31, 31 << 5};
    RECT tex = {704, 0, 8, 17}, clut = {800, 0, 16, 1};
    for (int y = 0; y < 17; y++) {
        for (int x = 0; x < 4; x++) {
            texels[y * 8 + x] = y < 13 ? 0x1111 : 0;
            texels[y * 8 + 4 + x] = y >= 5 ? 0x2222 : 0;
        }
    }
    LoadImage(&tex, (u32*)texels);
    LoadImage(&clut, (u32*)palette);
    POLY_FT4 cells[2];
    OTag table;
    ClearOTagR(&table, 1);
    for (int i = 1; i >= 0; i--) {
        POLY_FT4* p = &cells[i];
        int top = i ? 93 : 87, bottom = i ? 104 : 96, height = i ? 17 : 13;
        double topOffset = i ? .42578125 : 1.05078125;
        double bottomOffset = i ? .84765625 : .78515625;
        SetPolyFT4(p); SetShadeTex(p, 1);
        p->tpage = GetTPage(0, 0, 704, 0); p->clut = GetClut(800, 0);
        p->x0 = p->x2 = mirrored ? 56 : 45;
        p->x1 = p->x3 = mirrored ? 45 : 56;
        p->y0 = p->y1 = top; p->y2 = p->y3 = bottom;
        p->u0 = p->u2 = i * 16 - (i && mirrored);
        p->u1 = p->u3 = i * 16 + 15 - mirrored;
        p->v0 = p->v1 = 0; p->v2 = p->v3 = height - 1;
        tag(&p->x0, 0, topOffset, 1000); tag(&p->x1, 0, topOffset, 1000);
        tag(&p->x2, 0, bottomOffset, 1000); tag(&p->x3, 0, bottomOffset, 1000);
        pcTextureClass(p, PC_TEX_SPRITE);
        pcSpritePosePart(cells, p, &p->x0, &p->x1, &p->x2, p->tpage, p->clut, i * 16, 0, 16, height);
        AddPrim(&table, p);
    }
    clear(); DrawOTag(&table); DrawSync(0);
    uint16_t native[2];
    RECT join = {50, 96, 1, 2};
    StoreImage(&join, (u32*)native);
    CHECK(native[0] == (31 | 31 << 10)); /* the original rasterizer shows a gap */
    CHECK(hiPixel(200, 387) == 0x0000ff && hiPixel(200, 388) == 0x00ff00);
    CHECK(hiPixel(223, 388) == 0x00ff00);
    return 0;
}

/* Lahan's Fei: cells side by side whose last column is transparent
 * padding, each drawn a column narrower than its texels, so the 1x
 * rasterizer never reaches the padding. The copy must not either, or a
 * slit opens at the join (at a mirrored actor's, each cell's left edge). */
static int spriteCellSideJoin(int mirrored) {
    uint16_t texels[8 * 8] = {0};
    uint16_t palette[16] = {0, 31, 31 << 5};
    RECT tex = {704, 32, 8, 8}, clut = {800, 0, 16, 1};
    for (int y = 0; y < 8; y++) {
        for (int t = 4; t < 19; t++) {   /* cell 0: u 4-11, cell 1: u 12-19; 11 and 19 are padding */
            if (t == 11) continue;
            texels[y * 8 + t / 4] |= (uint16_t)((t < 11 ? 1 : 2) << (t % 4 * 4));
        }
    }
    LoadImage(&tex, (u32*)texels);
    LoadImage(&clut, (u32*)palette);
    POLY_FT4 cells[2];
    OTag table;
    ClearOTagR(&table, 1);
    for (int i = 0; i < 2; i++) {
        POLY_FT4* p = &cells[i];
        int u = 4 + i * 8, left = mirrored ? 47 - i * 7 : 40 + i * 7;
        SetPolyFT4(p); SetShadeTex(p, 1);
        p->tpage = GetTPage(0, 0, 704, 0); p->clut = GetClut(800, 0);
        /* sprite.c: a mirrored cell's corner 0 is on the right, its U one less */
        p->x0 = p->x2 = mirrored ? left + 7 : left;
        p->x1 = p->x3 = mirrored ? left : left + 7;
        p->y0 = p->y1 = 100; p->y2 = p->y3 = 108;
        p->u0 = p->u2 = u - mirrored;
        p->u1 = p->u3 = u + 7 - mirrored;
        p->v0 = p->v1 = 32; p->v2 = p->v3 = 39;
        tag(&p->x0, .3, .2, 1000); tag(&p->x1, .3, .2, 1000);
        tag(&p->x2, .3, .2, 1000); tag(&p->x3, .3, .2, 1000);
        pcTextureClass(p, PC_TEX_SPRITE);
        pcSpritePosePart(cells, p, &p->x0, &p->x1, &p->x2, p->tpage, p->clut, u, 32, 8, 8);
        AddPrim(&table, p);
    }
    clear(); DrawOTag(&table); DrawSync(0);
    uint16_t native[14];
    RECT row = {40, 104, 14, 1};
    StoreImage(&row, (u32*)native);
    for (int x = 0; x < 14; x++) CHECK(native[x] != (31 | 31 << 10));   /* 1x: no slit */
    for (int x = 162; x <= 216; x++) CHECK(hiPixel(x, 418) != 0xff00ff);
    uint32_t first = mirrored ? 0x00ff00 : 0x0000ff, second = mirrored ? 0x0000ff : 0x00ff00;
    CHECK(hiPixel(188, 418) == first && hiPixel(190, 418) == second);
    return 0;
}

/* Lahan's Fei at frame 1200, 99.9 pixels to the left: two mirrored cells
 * of one actor. Cell 1's first texels on screen (17 and 18) are transparent
 * art; on the PS1 cell 0's last pixel lies over them. At these subpixel
 * positions cell 0 ends at 49.4164 and cell 1's first opaque texel starts
 * at 49.5289: the copy pixel sampled at 49.5 (4x) shows the clear colour
 * unless the seam guard closes it. */
static int spriteCellSeam(int guard) {
    uint16_t texels[8 * 16] = {0};
    uint16_t palette[16] = {0, 31, 31 << 5};
    RECT tex = {704, 48, 8, 16}, clut = {800, 0, 16, 1};
    for (int y = 0; y < 16; y++) {
        for (int t = 4; t < (y < 8 ? 15 : 17); t++) {   /* cell 0: u 4-14 opaque; cell 1: u 4-16, then 17-19 clear */
            texels[y * 8 + t / 4] |= (uint16_t)((y < 8 ? 1 : 2) << (t % 4 * 4));
        }
    }
    LoadImage(&tex, (u32*)texels);
    LoadImage(&clut, (u32*)palette);
    static const struct { int left, right, width; double dLeft, dRight; } cell[2] = {
        {39, 49, 12, .1586, .4164}, {47, 61, 16, .7055, .3812}};
    POLY_FT4 cells[2];
    OTag table;
    ClearOTagR(&table, 1);
    for (int i = 1; i >= 0; i--) {
        POLY_FT4* p = &cells[i];
        SetPolyFT4(p); SetShadeTex(p, 1);
        p->tpage = GetTPage(0, 0, 704, 0); p->clut = GetClut(800, 0);
        p->x0 = p->x2 = cell[i].right; p->x1 = p->x3 = cell[i].left;   /* mirrored */
        p->y0 = p->y1 = 100; p->y2 = p->y3 = 108;
        p->u0 = p->u2 = 3; p->u1 = p->u3 = 3 + cell[i].width - 1;
        p->v0 = p->v1 = 48 + i * 8; p->v2 = p->v3 = 55 + i * 8;
        tag(&p->x0, cell[i].dRight, 0, 1000); tag(&p->x2, cell[i].dRight, 0, 1000);
        tag(&p->x1, cell[i].dLeft, 0, 1000); tag(&p->x3, cell[i].dLeft, 0, 1000);
        pcTextureClass(p, PC_TEX_SPRITE);
        pcSpritePosePart(cells, p, &p->x0, &p->x1, &p->x2, p->tpage, p->clut, 4, 48 + i * 8, cell[i].width, 8);
        AddPrim(&table, p);
    }
    hiresSetSeamGuard(guard);
    clear(); DrawOTag(&table); DrawSync(0);
    uint16_t native[22];
    RECT row = {39, 104, 22, 1};
    StoreImage(&row, (u32*)native);
    for (int x = 0; x < 22; x++) CHECK(native[x] != (31 | 31 << 10));   /* the PS1 shows no gap */
    if (!guard) {
        CHECK(hiPixel(198, 416) == 0xff00ff);   /* the copy without the guard: the clear colour at 49.5 */
    } else {
        for (int x = 157; x < 245; x++) CHECK(hiPixel(x, 416) != 0xff00ff);
        CHECK(hiPixel(198, 416) == 0x00ff00);   /* cell 1's texel 16 */
    }
    return 0;
}

/* Menu borders join interface-only quads with exclusive UV endpoints.
 * The 1x rasterizer stops before those endpoints in the transparent gutter. */
static int interfaceTileJoin(void) {
    uint16_t texels[16 * 4];
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 16; x++) {
            texels[y * 16 + x] = x == 7 || x == 15 ? 0 : x < 7 ? 31 : 31 << 5;
        }
    }
    RECT tex = {768, 0, 16, 4};
    LoadImage(&tex, (u32*)texels);
    OTag table;
    POLY_FT4 tiles[2];
    ClearOTagR(&table, 1);
    for (int i = 0; i < 2; i++) {
        POLY_FT4* p = &tiles[i];
        SetPolyFT4(p); SetShadeTex(p, 1); SetSemiTrans(p, 1);
        p->tpage = GetTPage(2, 0, tex.x, tex.y); p->clut = 0;
        p->x0 = p->x2 = 30 + 7 * i; p->x1 = p->x3 = p->x0 + 7;
        p->y0 = p->y1 = 30; p->y2 = p->y3 = 34;
        p->u0 = p->u2 = 8 * i; p->u1 = p->u3 = p->u0 + 7;
        p->v0 = p->v1 = 0; p->v2 = p->v3 = 4;
        tag(&p->x0, .25, .25, 1000); tag(&p->x1, .25, .25, 1000);
        tag(&p->x2, .25, .25, 1000); tag(&p->x3, .25, .25, 1000);
        pcTextureInterface(p);
        AddPrim(&table, p);
    }
    clear(); DrawOTag(&table); DrawSync(0);
    uint16_t native[2];
    RECT join = {36, 31, 2, 1};
    StoreImage(&join, (u32*)native);
    CHECK(native[0] == 31 && native[1] == (31 << 5));
    CHECK(hiPixel(148, 125) == 0x0000ff && hiPixel(149, 125) == 0x00ff00);
    return 0;
}

/* Close-up armor. The long face has the nearer average Z, but throughout
 * the small patch where the two meet it is actually farther away. */
static int gearOrderTest(void) {
    HiVertex v[9] = {0};
    v[0].x = v[1].x = v[2].x = 10;
    v[1].x = 12;
    v[2].y = 2;
    v[4].x = 12;
    v[5].x = 12;
    v[5].y = 12;
    for (int i = 0; i < 6; i++) {
        v[i].texWindow = 1u << 20;
        v[i].w = (i < 3 ? 440 : i == 3 ? 300 : 490) / 4096.0f;
    }
    HiVertex copy[9];
    memcpy(copy, v, sizeof v);
    gearOrder(copy, 6, 6, NULL);
    CHECK(copy[0].x == 0 && copy[3].x == 10);
    gearOrder(copy, 6, 6, NULL);
    CHECK(copy[0].x == 0 && copy[3].x == 10);
    uint8_t cuts[2] = {0, 1};
    memcpy(copy, v, sizeof v);
    gearOrder(copy, 6, 6, cuts);
    CHECK(memcmp(copy, v, sizeof v) == 0);
    copy[3].texWindow = 2u << 20;
    gearOrder(copy, 6, 6, NULL);
    CHECK(copy[0].x == 10); /* a different Gear */
    copy[3].texWindow = 0;
    gearOrder(copy, 6, 6, NULL);
    CHECK(copy[0].x == 10); /* a blend or an untagged draw */
    memcpy(copy, v, sizeof v);
    copy[5].w = 350 / 4096.0f;
    gearOrder(copy, 6, 6, NULL);
    CHECK(copy[0].x == 10); /* crossing planes with no room for a split */
    HiVertex split[48] = {0};
    memcpy(split, copy, sizeof copy);
    split[4].u = 12;
    split[4].r = 12;
    for (int i = 3; i < 6; i++) split[i].z = split[i].w * 4096;
    for (int i = 6; i < 36; i++) split[i].x = i;
    CHECK(gearOrder(split, 36, 48, cuts) == 36);
    CHECK(gearOrder(split, 36, 48, NULL) == 42);
    CHECK(split[3].x == 10 || split[6].x == 10);
    int joins = 0;
    for (int i = 0; i < 12; i++) {
        if (split[i].z && fabs(split[i].z - 440) < 0.01) {
            CHECK(fabs(split[i].w * 4096 - 440) < 0.01);
            CHECK(fabs(split[i].u - split[i].r * 440 / 490) < 0.001);
            joins++;
        }
    }
    CHECK(joins >= 4);
    for (int i = 6; i < 36; i++) CHECK(split[i+6].x == i);
    memcpy(copy, v, sizeof v);
    for (int i = 3; i < 6; i++) copy[i].w = copy[0].w;
    gearOrder(copy, 6, 6, NULL);
    CHECK(copy[0].x == 10); /* coplanar detail */
    memcpy(copy, v, sizeof v);
    memcpy(copy + 6, copy + 3, 3 * sizeof *copy);
    copy[6].mode = DRAW_FRINGE;
    gearOrder(copy, 9, 9, NULL);
    CHECK(copy[0].x == 0 && copy[3].mode == DRAW_FRINGE && copy[6].x == 10);
    return 0;
}

int main(void) {
    if (gearOrderTest()) return 1;
    /* Projected triangles in Lahan extend into the capture rows,
     * but the frame's scissor stops every write before the first one. */
    HiVertex fieldFace[3] = {{0}};
    for (int i = 0; i < 3; i++) {
        fieldFace[i].clipMax = ((VRAM_H - 1u) << 16) | 447u;
        fieldFace[i].y = i == 2 ? 1003.0f : 470.0f;
    }
    CHECK(!gvkHiMayWriteCaptures(fieldFace, 3));
    fieldFace[2].clipMax += 1u << 16;
    CHECK(gvkHiMayWriteCaptures(fieldFace, 3));
    fieldFace[2].clipMax = fieldFace[0].clipMax;
    fieldFace[0].mode = DRAW_FILL;
    CHECK(gvkHiMayWriteCaptures(fieldFace, 3));
    fieldFace[0].mode = DRAW_RESOLVED;
    CHECK(gvkHiMayWriteCaptures(fieldFace, 3));

    testSetEnv("XG_SETTINGS", "none");
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    CHECK(gpuInit(NULL));
    /* The test drives the vblanks itself. The GPU layer's own would come
     * from the wall clock (testclock.c), wherever a slow or busy host puts
     * them, and each ages the precision tags: three retire a tag
     * (port/src/gte/precision.c MAX_AGE), and a quad drawn again long after
     * its tagging then falls back to its integer vertices (xg-htn.34.2.5:
     * the perspective redraw below failed so on a loaded Intel GPU). After
     * one external vblank the layer schedules none of its own. */
    gpuVBlank();
    DRAWENV env;
    SetDefDrawEnv(&env, 0, 0, 128, 128); PutDrawEnv(&env);

    CHECK(!hiresPrecision() && hiresSeamGuard() && hiresPerspective() && !hiresSlivers());
    hiresSetUpscale(4); CHECK(hiresPrecision());
    hiresSetUpscale(1); CHECK(!hiresPrecision());
    hiresSetPrecision(0); hiresSetUpscale(4); CHECK(!hiresPrecision());
    hiresSetUpscale(4); hiresSetPrecision(1); hiresSetPerspective(0); hiresSetSeamGuard(0);
    hiresSetColor(HIRES_COLOR_DITHER_1X);
    CHECK(gvkHiConfigure(4, HIRES_COLOR_DITHER_1X) == 4);
    POLY_F4 p; quad(&p, 20, 20, 100, 100, .25, .25);
    RECT r = {0, 0, 128, 128};
    static uint16_t exact[128 * 128], again[128 * 128];
    clear(); DrawPrim(&p); DrawSync(0); StoreImage(&r, (u32*)exact);
    CHECK(hiPixel(80, 120) == 0xff00ff && hiPixel(81, 120) == 0xffffff);
    CHECK(exact[30 * 128 + 20] == 0x7fff); /* game still sees the integer edge */
    gtePrecisionForget(&p.x3);
    clear(); DrawPrim(&p); DrawSync(0); StoreImage(&r, (u32*)again);
    CHECK(hiPixel(80, 120) == 0xffffff); /* entire quad falls back */
    CHECK(memcmp(exact, again, sizeof(exact)) == 0);

    uint16_t pixels[32 * 32];
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) pixels[y * 32 + x] = (uint16_t)(x | 1 << 10);
    RECT tex = {640, 0, 32, 32}; LoadImage(&tex, (u32*)pixels);
    POLY_FT4 t; SetPolyFT4(&t); SetShadeTex(&t, 1);
    t.x0 = t.x2 = 20; t.x1 = t.x3 = 100;
    t.y0 = t.y1 = 20; t.y2 = t.y3 = 100;
    t.u0 = t.u2 = 0; t.u1 = t.u3 = 31;
    t.v0 = t.v1 = 0; t.v2 = t.v3 = 31;
    t.tpage = GetTPage(2, 0, 640, 0); t.clut = 0;
    tag(&t.x0, 0, 0, 1000); tag(&t.x1, 0, 0, 4000);
    tag(&t.x2, 0, 0, 1000); tag(&t.x3, 0, 0, 4000);
    clear(); DrawPrim(&t); DrawSync(0); StoreImage(&r, (u32*)exact);
    int affine = hiPixel(241, 200) & 255;
    hiresSetPerspective(1);
    clear(); DrawPrim(&t); DrawSync(0); StoreImage(&r, (u32*)again);
    int perspective = hiPixel(241, 200) & 255;
    /* At x=60.25: affine u=15.596875 rounds to16; projective u=6.26 to6. */
    CHECK(affine == 132 && perspective == 49);
    CHECK(memcmp(exact, again, sizeof(exact)) == 0);

    /* Sprites, HUD and text keep their native texel block alignment.
     * An incomplete projection also retains the integer sampling path. */
    hiresSetPerspective(0);
    for (int kind = PC_TEX_SPRITE; kind <= PC_TEX_TEXT; kind++) {
        pcTextureClass(&t, kind);
        clear(); DrawPrim(&t); DrawSync(0); StoreImage(&r, (u32*)again);
        CHECK((int)(hiPixel(241, 200) & 255) == 123);
        CHECK(memcmp(exact, again, sizeof(exact)) == 0);
    }
    pcTextureClass(&t, PC_TEX_3D); gtePrecisionForget(&t.x3);
    clear(); DrawPrim(&t); DrawSync(0); StoreImage(&r, (u32*)again);
    CHECK((int)(hiPixel(241, 200) & 255) == 123);
    CHECK(memcmp(exact, again, sizeof(exact)) == 0);
    hiresSetPerspective(1);
    if (spriteCellJoin(0) || spriteCellJoin(1) || spriteCellSideJoin(0) || spriteCellSideJoin(1) ||
        spriteCellSeam(0) || spriteCellSeam(1) || interfaceTileJoin()) return 1;
    hiresSetSeamGuard(0);

    /* A clipped affine walker starts at u=15 here. Projective sampling at
     * that same edge needs u=6, inside the vertex patch but outside the
     * clipped walker's range. It must not be clamped to the affine edge. */
    SetDefDrawEnv(&env, 60, 20, 40, 80); env.ofs[0] = env.ofs[1] = 0; PutDrawEnv(&env);
    tag(&t.x0, 0, 0, 1000); tag(&t.x1, 0, 0, 4000);
    tag(&t.x2, 0, 0, 1000); tag(&t.x3, 0, 0, 4000);
    clear(); DrawPrim(&t); DrawSync(0);
    int clipped = hiPixel(245, 200) & 255;
    /* At x=61.25 the projective coordinate rounds to texel7. */
    CHECK(clipped == 57);
    CHECK(hiPixel(239, 200) == 0xff00ff);
    SetDefDrawEnv(&env, 0, 0, 128, 128); PutDrawEnv(&env);

    /* Retail quads can collapse two corners to the same integer word.
     * Their fractional wedge must still meet the neighbouring surface. */
    quad(&p, 20, 20, 100, 100, 0, 0);
    p.x3 = p.x2; p.y3 = p.y2;
    tag(&p.x3, .75, 0, 1000);
    clear(); DrawPrim(&p); DrawSync(0); StoreImage(&r, (u32*)exact);
    CHECK(hiPixel(83, 398) == 0xffffff);
    CHECK(exact[99 * 128 + 21] == (31 | 31 << 10));

    /* Separately emitted neighbours must meet through fractional motion. */
    for (int seal = 0; seal < 2; seal++) {
        hiresSetSeamGuard(seal);
        for (int frame = 0; frame < 8; frame++) {
            clear();
            POLY_F4 mesh[16];
            for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
                POLY_F4* q = &mesh[y * 4 + x];
                quad(q, 20 + 20 * x, 20 + 20 * y, 40 + 20 * x, 40 + 20 * y, frame / 8.0, frame / 8.0);
                double delta = frame / 8.0;
                tag(&q->x0, delta, delta, 1000 + 600 * x + 200 * y);
                tag(&q->x1, delta, delta, 1600 + 600 * x + 200 * y);
                tag(&q->x2, delta, delta, 1200 + 600 * x + 200 * y);
                tag(&q->x3, delta, delta, 1800 + 600 * x + 200 * y);
                DrawPrim(q);
            }
            uint32_t area[312 * 312];
            CHECK(gvkHiRead(0, area, 84, 84, 312, 312));
            int holes = 0;
            for (int i = 0; i < 312 * 312; i++) holes += (area[i] & 0xffffff) != 0xffffff;
            CHECK(holes == 0);
        }
    }
    hiresSetSeamGuard(0);
    /* A retail-style T-junction: both surfaces round to x=60, but their
     * actual edges are .65 native pixels apart at different depths. */
    POLY_F4 neighbours[2];
    quad(&neighbours[0], 20, 20, 60, 100, .25, .25);
    quad(&neighbours[1], 60, 40, 100, 80, .9, .25);
    tag(&neighbours[1].x0, .9, .25, 1100); tag(&neighbours[1].x1, .9, .25, 1100);
    tag(&neighbours[1].x2, .9, .25, 1100); tag(&neighbours[1].x3, .9, .25, 1100);
    clear(); DrawPrim(&neighbours[0]); DrawPrim(&neighbours[1]); DrawSync(0);
    StoreImage(&r, (u32*)exact);
    CHECK(hiPixel(242, 200) == 0xff00ff);
    hiresSetSeamGuard(1);
    clear(); DrawPrim(&neighbours[0]); DrawPrim(&neighbours[1]); DrawSync(0);
    StoreImage(&r, (u32*)again);
    CHECK(hiPixel(242, 200) == 0xffffff);
    CHECK(memcmp(exact, again, sizeof(exact)) == 0);
    /* The overlap still moves through fractional positions. */
    CHECK(hiPixel(76, 200) == 0xff00ff && hiPixel(78, 200) == 0xffffff);
    quad(&p, 20, 20, 100, 100, .75, .25);
    clear(); DrawPrim(&p); DrawSync(0);
    CHECK(hiPixel(78, 200) == 0xff00ff && hiPixel(80, 200) == 0xffffff);
    /* Projective planes stay fixed in the interior when edges expand. */
    clear(); DrawPrim(&t); DrawSync(0);
    CHECK((int)(hiPixel(241, 200) & 255) == perspective);
    /* Untracked screen-space packets keep their exact integer silhouette. */
    quad(&p, 20, 20, 100, 100, .25, .25); gtePrecisionForget(&p.x3);
    clear(); DrawPrim(&p); DrawSync(0);
    CHECK(hiPixel(79, 200) == 0xff00ff && hiPixel(80, 200) == 0xffffff);
    /* Semi-transparent polygons cannot acquire an extra blended fringe. */
    quad(&p, 20, 20, 100, 100, .25, .25); SetSemiTrans(&p, 1);
    clear(); DrawPrim(&p); DrawSync(0);
    uint32_t semiEdge = hiPixel(81, 200), semiCentre = hiPixel(240, 200);
    CHECK(hiPixel(80, 200) == 0xff00ff);
    /* A vblank reapplies the configured colour mode: the repeated blend
     * must come out the same after one. */
    gpuVBlank();
    hiresSetSeamGuard(0);
    clear(); DrawPrim(&p); DrawSync(0);
    uint32_t repeatedEdge = hiPixel(81, 200), repeatedCentre = hiPixel(240, 200);
    if (repeatedEdge != semiEdge || repeatedCentre != semiCentre) {
        fprintf(stderr, "semi repeat: edge %08x -> %08x, centre %08x -> %08x\n",
                semiEdge, repeatedEdge, semiCentre, repeatedCentre);
    }
    CHECK(repeatedEdge == semiEdge && repeatedCentre == semiCentre);

    /* A grazing face is thinner than a native pixel. A full-pixel fringe
     * would dominate it, then jump to the other side when winding changes.
     * Both triangle orientations must keep the overlap close to the face. */
    hiresSetSeamGuard(1);
    for (int winding = 0; winding < 2; winding++) {
        for (int frame = 0; frame < 16; frame++) {
            double thickness = .125 + frame / 32.0;
            quad(&p, 20, 30, 100, 30, .25, .25);
            double top = winding ? .25 + thickness : .25;
            double bottom = winding ? .25 : .25 + thickness;
            tag(&p.x0, .25, top, 1000); tag(&p.x1, .25, top, 1000);
            tag(&p.x2, .25, bottom, 1000); tag(&p.x3, .25, bottom, 1000);
            clear(); DrawPrim(&p); DrawSync(0);
            CHECK(hiPixel(240, 120) == 0xff00ff);
            CHECK(hiPixel(240, 125) == 0xff00ff);
            if (frame >= 8) CHECK(hiPixel(240, 122) == 0xffffff);
        }
    }

    /* The same centre texel must remain on a rotating projected face.
     * Recentring its samples by half a native pixel moves them outside a
     * narrow face and selects its border colours as the angle changes. */
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++)
        pixels[y * 32 + x] = y >= 12 && y <= 20 ? 31 : 31 << 10;
    tex.w = tex.h = 32; LoadImage(&tex, (u32*)pixels);
    t.u0 = t.u2 = 0; t.u1 = t.u3 = 31;
    t.v0 = t.v1 = 0; t.v2 = t.v3 = 31;
    hiresSetSeamGuard(0);
    for (int frame = 0; frame < 32; frame++) {
        double angle = frame * 6.283185307179586 / 32;
        double cs = cos(angle), sn = sin(angle);
        short* xy[4] = {&t.x0, &t.x1, &t.x2, &t.x3};
        for (int i = 0; i < 4; i++) {
            double along = (i & 1) ? 30 : -30;
            double across = (i & 2) ? .5 : -.5;
            double x = 60 + along * cs - across * sn;
            double y = 60 + along * sn + across * cs;
            xy[i][0] = (short)floor(x); xy[i][1] = (short)floor(y);
            tag(xy[i], x - xy[i][0], y - xy[i][1], 1000);
        }
        clear(); DrawPrim(&t); DrawSync(0);
        CHECK(hiPixel(240, 240) == 255);
    }

    /* Neighbouring faces own their original interiors even as native
     * depth sorting changes their draw order. A seam fringe must only
     * fill the gap, not flash the other face's colour over covered pixels. */
    hiresSetSeamGuard(1);
    for (int order = 0; order < 2; order++) {
        for (int frame = 0; frame < 8; frame++) {
            double delta = .25 + frame / 8.0;
            quad(&neighbours[0], 20, 20, 60, 100, delta, .25);
            quad(&neighbours[1], 60, 20, 100, 100, delta, .25);
            setRGB0(&neighbours[0], 248, 0, 0);
            setRGB0(&neighbours[1], 0, 0, 248);
            clear(); DrawPrim(&neighbours[order]); DrawPrim(&neighbours[1 - order]); DrawSync(0);
            int edge = (int)floor((60 + delta) * 4);
            CHECK(hiPixel(edge - 1, 200) == 255);
            CHECK(hiPixel(edge + 2, 200) == 0xff0000);
        }
    }

    /* Mask-only CPU round trips keep the projected surface covered. */
    quad(&neighbours[0], 20, 20, 60, 100, .25, .25);
    quad(&neighbours[1], 60, 20, 100, 100, .25, .25);
    setRGB0(&neighbours[0], 248, 0, 0); setRGB0(&neighbours[1], 0, 0, 248);
    clear(); DrawPrim(&neighbours[0]); DrawSync(0); StoreImage(&r, (u32*)exact);
    for (int i = 0; i < 128 * 128; i++) exact[i] |= 0x8000;
    LoadImage(&r, (u32*)exact); DrawPrim(&neighbours[1]); DrawSync(0);
    CHECK(hiPixel(240, 200) == 255);
    CHECK(hiPixel(243, 200) == 0xff0000);

    /* Unprojected 2D backdrops (e.g. sky panoramas) do not mark 3D surface
     * coverage: a foreground mesh crossing the backdrop's top edge must keep
     * uniform seam sealing instead of splitting its fringe along that row. */
    POLY_F4 backdrop;
    SetPolyF4(&backdrop); setRGB0(&backdrop, 0, 128, 0);
    backdrop.x0 = backdrop.x2 = 0; backdrop.x1 = backdrop.x3 = 128;
    backdrop.y0 = backdrop.y1 = 50; backdrop.y2 = backdrop.y3 = 128;
    quad(&neighbours[0], 20, 20, 60, 100, .25, .25);
    quad(&neighbours[1], 60, 40, 100, 80, .9, .25);
    tag(&neighbours[1].x0, .9, .25, 1100); tag(&neighbours[1].x1, .9, .25, 1100);
    tag(&neighbours[1].x2, .9, .25, 1100); tag(&neighbours[1].x3, .9, .25, 1100);
    clear(); DrawPrim(&backdrop); DrawPrim(&neighbours[0]); DrawPrim(&neighbours[1]); DrawSync(0);
    CHECK(hiPixel(242, 240) == 0xffffff); /* T-junction sealed over backdrop */
    CHECK(hiPixel(78, 180) == 0xffffff && hiPixel(78, 220) == 0xffffff); /* uniform above & below y=50 */

    /* Projected menu text has adjacent packed lines in its atlas. An
     * opaque surface fringe must not reach that next line or widen glyphs. */
    uint16_t lines[16 * 16];
    for (int i = 0; i < 16 * 16; ++i) lines[i] = 0x7fff;
    for (int x = 0; x < 16; ++x) lines[13 * 16 + x] = 31;
    tex.w = tex.h = 16; LoadImage(&tex, (u32*)lines);
    t.x0 = t.x2 = 20; t.x1 = t.x3 = 32;
    t.y0 = t.y1 = 20; t.y2 = t.y3 = 33;
    t.u0 = t.u2 = 0; t.u1 = t.u3 = 12;
    t.v0 = t.v1 = 0; t.v2 = t.v3 = 13;
    tag(&t.x0, .25, .25, 512); tag(&t.x1, .25, .25, 512);
    tag(&t.x2, .25, .25, 512); tag(&t.x3, .25, .25, 512);
    pcTextureClass(&t, PC_TEX_TEXT); hiresSetSeamGuard(1);
    clear(); DrawPrim(&t); DrawSync(0);
    CHECK(hiPixel(100, 132) == 0xffffff); /* the glyph's last row survives */
    CHECK(hiPixel(100, 134) == 0xff00ff); /* no row from the next line */
    CHECK(hiPixel(130, 100) == 0xff00ff); /* no enlarged right edge */
    /* Projected sprite and HUD quads are flat pixel art as well: the memory
     * card screen draws each save icon's outline (LINE_F3s, which mark no
     * surface coverage) before the icon's GTE-projected quad. A fringe
     * would repeat the icon's border texels a native pixel outward, over
     * that outline and the background. */
    for (int i = 0; i < 16 * 16; ++i) lines[i] = 0x7fff;
    LoadImage(&tex, (u32*)lines);
    for (int kind = PC_TEX_SPRITE; kind <= PC_TEX_HUD; kind++) {
        LINE_F2 outline; setlen(&outline, 3); setcode(&outline, 0x40); setRGB0(&outline, 248, 0, 0);
        outline.x0 = outline.x1 = 32; outline.y0 = 20; outline.y1 = 32;
        tag(&t.x0, 0, 0, 512); tag(&t.x1, 0, 0, 512);
        tag(&t.x2, 0, 0, 512); tag(&t.x3, 0, 0, 512);
        pcTextureClass(&t, kind);
        clear(); DrawPrim(&outline); DrawPrim(&t); DrawSync(0);
        CHECK(hiPixel(100, 100) == 0xffffff); /* the quad itself */
        CHECK(hiPixel(129, 100) == 255);      /* the outline beside its right edge survives */
        CHECK(hiPixel(78, 100) == 0xff00ff);  /* nothing left of its left edge */
        CHECK(hiPixel(100, 78) == 0xff00ff);  /* nothing above its top edge */
        CHECK(hiPixel(100, 133) == 0xff00ff); /* nothing below its bottom edge */
    }
    /* A fractional-only face never writes native VRAM or changes GP0's
     * texture page. An integer-only back face keeps native VRAM intact. */
    widePacketsDone(); hiresSetSeamGuard(0);
    quad(&p, 20, 20, 100, 100, .25, .25);
    pcGeometryPrim(&p, PC_GEOMETRY_ONLY);
    clear(); DrawPrim(&p); DrawSync(0); StoreImage(&r, (u32*)exact);
    CHECK(hiPixel(240, 200) == 0xffffff);
    CHECK(exact[50 * 128 + 60] == 0x7c1f);
    pcGeometryPrim(&p, PC_GEOMETRY_HIDE);
    clear(); DrawPrim(&p); DrawSync(0); StoreImage(&r, (u32*)again);
    CHECK(hiPixel(240, 200) == 0xff00ff);
    CHECK(again[50 * 128 + 60] == 0x7fff);
    hiresSetPrecision(0);
    clear(); DrawPrim(&p); DrawSync(0);
    CHECK(hiPixel(240, 200) == 0xffffff); /* precision off keeps the integer face */
    hiresSetPrecision(1);
    pcGeometryPrim(&p, PC_GEOMETRY_ONLY); gtePrecisionForget(&p.x3);
    clear(); DrawPrim(&p); DrawSync(0); StoreImage(&r, (u32*)again);
    CHECK(hiPixel(240, 200) == 0xff00ff && again[50 * 128 + 60] == 0x7c1f);
    widePacketsDone(); pcGeometryPrim(&t, PC_GEOMETRY_ONLY);
    uint16_t red[16 * 16];
    for (int i = 0; i < 16 * 16; i++) red[i] = 31;
    RECT pageTex = {704, 0, 16, 16}; LoadImage(&pageTex, (u32*)red);
    DR_TPAGE page; SetDrawTPage(&page, 0, 0, GetTPage(2, 0, 704, 0)); DrawPrim(&page);
    clear(); DrawPrim(&t); DrawSync(0);
    widePacketsDone(); CHECK(widePacket(&t) == NULL);
    SPRT sprite; SetSprt(&sprite); SetShadeTex(&sprite, 1); sprite.w = sprite.h = 8;
    sprite.x0 = sprite.y0 = 108; sprite.u0 = sprite.v0 = 0; sprite.clut = 0;
    DrawPrim(&sprite); DrawSync(0); StoreImage(&r, (u32*)again);
    CHECK(again[110 * 128 + 110] == 31 && hiPixel(440, 440) == 255);
    int capturedWords = 0;
    GpuCapture capture = {.user = &capturedWords, .gp0 = captured};
    CHECK(pcGeometryActive()); gpuSetCapture(&capture); CHECK(!pcGeometryActive());
    pcGeometryPrim(&p, PC_GEOMETRY_ONLY); DrawPrim(&p); CHECK(capturedWords == 0);
    OTag table; ClearOTagR(&table, 1); AddPrim(&table, &p); DrawOTag(&table);
    CHECK(capturedWords == 0);
    pcGeometryPrim(&p, PC_GEOMETRY_HIDE); DrawPrim(&p); CHECK(capturedWords == 5);
    gpuSetCapture(NULL); CHECK(pcGeometryActive()); widePacketsDone();
    /* Original aspect also needs bounded, display-only packet storage. */
    CHECK(pcGeometryAlloc(&p, sizeof(p)) == NULL);
    hiresSetSlivers(1);
    hiresSetPrecision(0); CHECK(pcGeometryAlloc(&p, sizeof(p)) == NULL);
    hiresSetPrecision(1);
    gpuSetCapture(&capture); CHECK(pcGeometryAlloc(&p, sizeof(p)) == NULL);
    gpuSetCapture(NULL);
    CHECK(pcGeometryAlloc(&p, 0) == NULL && pcGeometryAlloc(&p, -1) == NULL);
    CHECK(pcGeometryAlloc(&p, 2*1024*1024+1) == NULL);
    for (int abr=0;abr<4;abr++) {
        widePacketsDone();
        /* A normal reference establishes the exact blending at this scale.
         * The private face must use that mode while the next native packet
         * still inherits mode zero. */
        quad(&p,20,20,100,100,0,0); setRGB0(&p,0,248,0); SetSemiTrans(&p,1);
        SetDrawTPage(&page,0,0,abr<<5); DrawPrim(&page);
        clear(); DrawPrim(&p); DrawSync(0);
        uint32_t expected=hiPixel(240,200);
        SetDrawTPage(&page,0,0,0); DrawPrim(&page);
        clear(); DrawPrim(&p); DrawSync(0);
        uint32_t inherited=hiPixel(240,200);
        StoreImage(&r,(u32*)exact);
        POLY_F4* thin=pcGeometryAlloc(&p,sizeof(p)); CHECK(thin && thin!=&p);
        pcGeometryBlend(thin,abr);
        thin->x0=thin->x1=thin->x2=thin->x3=40;
        tag(&thin->x0,.1,.2,1000); tag(&thin->x1,.8,.2,1000);
        tag(&thin->x2,.1,.2,1000); tag(&thin->x3,.8,.2,1000);
        clear(); DrawPrim(thin); DrawSync(0); StoreImage(&r,(u32*)again);
        CHECK(hiPixel(161,200)==expected);
        for(int k=0;k<128*128;k++) CHECK(again[k]==0x7c1f);
        DrawPrim(&p); DrawSync(0); StoreImage(&r,(u32*)again);
        CHECK(hiPixel(240,200)==inherited && !memcmp(exact,again,sizeof(exact)));
    }
    widePacketsDone(); pcTextureClass(&p,PC_TEX_HUD);
    POLY_F4* classified=pcGeometryAlloc(&p,sizeof(p));
    CHECK(classified && widePacket(classified)->classified && widePacket(classified)->texClass==PC_TEX_HUD);
    /* No game buffer is read past its template on exhaustion or bad sizes. */
    widePacketsDone(); int capacity=0;
    while(pcGeometryAlloc(&p,sizeof(p))) { capacity++; CHECK(capacity<60000); }
    CHECK(capacity>0 && pcGeometryAlloc(&p,sizeof(p))==NULL);
    widePacketsDone(); CHECK(pcGeometryAlloc(&p,sizeof(p))!=NULL);
    printf("GPU geometry: %d checks passed (affine %d, perspective %d)\n", checks, affine, perspective);
    gpuShutdown(); SDL_Quit();
    return 0;
}
