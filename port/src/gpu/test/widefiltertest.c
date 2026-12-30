/* A surface keeps its texture filter wherever in VRAM its texture and palette lie, unless it draws over them itself
 * (gp0.c vramWrites).
 *
 * The wide frame is drawn in a target of its own: its right side has the columns there that lie beside the 4:3 frame in
 * VRAM, and its last rows can have those below it. A face drawn there lost the filter when its texture or palette lay at
 * the same place in VRAM. The 4:3 frame is drawn in VRAM's own copy, and what reaches over its edge draws nothing there,
 * but it lost the filter (a sprite its art too) when its texture or palette lay beside the frame.
 *
 * A grid of surfaces fills the picture and reaches over its edges, all with one texture that is far larger than they are
 * on the screen; then a grid of sprites. Drawn with that texture and its palette far from the frame, beside it, above it
 * and below it, the picture has the same words every time, and the middle of a wide one those of the 4:3 frame's copy.
 * What draws over its own texture is still drawn without the filter. The 4:3 picture with extra rows is drawn in the wide
 * target too, the plain one is not. */
#include <math.h>
#include <stdlib.h>

#include "common.h"
#include "psyq.h"
#include "gte_pc.h"
#include "pc_scene.h"
#include "pc_wide.h"
#include "gpu/vk_internal.h"
#include "test/env.h"
static int checks;
static const char* where = "";
#define CHECK_CONTEXT fprintf(stderr, "%s: ", where)
#include "test/check.h"

enum { N = 2, FRAME_W = 320, WIDE_MAX = 640, ROWS = 256, SIZE_X = 16, SIZE_Y = 5, STEP_X = 20, STEP_Y = 12, PANELS = 1024, TEXELS = 128 };

/* Where a texture (16 x TEXELS texels of 4 bits, x a multiple of 64) and its palette (x a multiple of 16) lie. */
typedef struct { const char* name; int x, y, paletteX, paletteY; } Place;
/* What is drawn: surfaces or sprites, with their filter or without: the anisotropic one of a surface, and of a sprite
 * the one for sharp edges, which needs the texture's decoded picture as an art pack does. */
typedef enum { SURFACES = 0, SPRITES = 1, FILTERED = 2 } What;
typedef struct { double x, y, w, h; } Face;
typedef uint32_t Copy[ROWS * N * WIDE_MAX * N];
static Copy want, got, plain, narrow, wantSprites;
static int compared[6];

/* The 4:3 frame in VRAM; its place in the wide target, if it is drawn there too; and the shown picture's place in its
 * target, the wide one or VRAM's copy. */
static struct { int x, y, h, drawWidth, isWide; WideDraw wide; struct { int x, y, w, h; } shown; } fb;

/* The corners lie between the pixels, the GTE's words below them: a face beside the frame reaches into it by a fraction
 * of a pixel, which only the copy at a higher resolution draws. */
static void panel(POLY_FT4* p, Face face, const Place* at) {
    SetPolyFT4(p);
    SetShadeTex(p, 1);
    setUVWH(p, 0, at->y & 255, SIZE_X - 1, TEXELS - 1);
    p->tpage = GetTPage(0, 0, at->x, at->y & 256);
    p->clut = GetClut(at->paletteX, at->paletteY);
    s16* corner[] = {&p->x0, &p->x1, &p->x2, &p->x3};
    for (int i = 0; i < 4; i++) {
        GtePrecise exact = {.valid = 1, .x = face.x + (i & 1) * face.w, .y = face.y + (i >> 1) * face.h, .z = 4096};
        corner[i][0] = (s16)floor(exact.x);
        corner[i][1] = (s16)floor(exact.y);
        memcpy(&exact.word, corner[i], sizeof(exact.word));
        gtePrecisionRecord(corner[i], &exact);
    }
}

static void sprite(SPRT* p, Face face, const Place* at) {
    SetSprt(p);
    SetShadeTex(p, 1);
    p->x0 = (s16)floor(face.x); p->y0 = (s16)floor(face.y);
    p->u0 = 0; p->v0 = (u8)at->y;
    p->w = (s16)face.w; p->h = (s16)face.h;
    p->clut = GetClut(at->paletteX, at->paletteY);
}

/* The frame with its faces: a grid over the whole picture and past its edges, or `one` in the 4:3 frame. */
static int draw(const Place* at, int what, const Face* one) {
    static POLY_FT4 panels[PANELS];
    static SPRT sprites[PANELS];
    static u16 texels[4 * TEXELS];
    u16 palette[16] = {0, 31, 31 << 5};
    RECT all = {(s16)fb.x, (s16)fb.y, FRAME_W, (s16)fb.h}, image = {(s16)at->x, (s16)at->y, 4, TEXELS};
    RECT colours = {(s16)at->paletteX, (s16)at->paletteY, 16, 1};
    static Face faces[PANELS];
    DRAWENV env;
    OTag table[2];
    DR_TPAGE page;
    int n = 0;
    hiresSetAnisotropy(what == FILTERED ? 8 : 0);
    textureSetFilter(PC_TEX_3D, what == (SPRITES | FILTERED) ? TEXTURE_FILTER_EDGE : TEXTURE_FILTER_NEAREST);
    SetDefDrawEnv(&env, fb.x, fb.y, fb.drawWidth, fb.h);
    PutDrawEnv(&env);
    ClearImage(&all, 0, 0, 96);
    for (int i = 0; i < 4 * TEXELS; i++) { /* level stripes for a surface; for a sprite's edges slanted ones */
        static const u16 level[4] = {0x2222, 0x1111, 0x2222, 0x1111}, slanted[4] = {0x2211, 0x1221, 0x1122, 0x2112};
        texels[i] = (what & SPRITES ? slanted : level)[i / 4 & 3];
    }
    LoadImage(&image, (u32*)texels);
    LoadImage(&colours, (u32*)palette);
    fb.isWide = wideActive() && wideDrawTarget(fb.x, fb.y, fb.x + fb.drawWidth - 1, fb.y + fb.h - 1, &fb.wide);
    fb.shown.x = fb.isWide ? 0 : fb.x;
    fb.shown.y = fb.isWide ? fb.wide.clipY0 : fb.y;
    fb.shown.w = fb.isWide ? fb.wide.clipX1 + 1 : FRAME_W;
    fb.shown.h = fb.isWide ? fb.wide.clipY1 - fb.wide.clipY0 + 1 : fb.h;
    CHECK(fb.shown.w >= FRAME_W && fb.shown.w <= WIDE_MAX && fb.shown.h <= ROWS);
    if (one) faces[n++] = *one;
    else {
        const int left = fb.isWide ? -(fb.x + fb.wide.shift) : 0, top = fb.isWide ? fb.wide.clipY0 - fb.wide.shiftY - fb.y : 0;
        const int right = FRAME_W - left, bottom = top + fb.shown.h;
        for (int y = top - SIZE_Y; y < bottom + STEP_Y; y += STEP_Y) for (int x = left - SIZE_X; x < right + STEP_X; x += STEP_X) {
            CHECK(n + 2 * (WIDE_MAX / STEP_X) < PANELS);
            faces[n++] = (Face){x + 0.6, y + 0.6, SIZE_X, SIZE_Y};
        }
        /* Over the 4:3 frame's last row and in it, and over its last column and in it. */
        for (int x = left; x < right; x += STEP_X) faces[n++] = (Face){x + 0.2, fb.h - (what & SPRITES ? 2 : 0.8), SIZE_X, what & SPRITES ? SIZE_Y : 0.6};
        for (int y = 0; y < fb.h; y += STEP_Y) faces[n++] = (Face){FRAME_W - (what & SPRITES ? 5 : 0.8), y + 0.2, what & SPRITES ? SIZE_X : 0.6, SIZE_Y};
    }
    ClearOTagR(table, 2);
    for (int i = 0; i < n; i++) {
        if (what & SPRITES) { sprite(&sprites[i], faces[i], at); pcTextureClass(&sprites[i], PC_TEX_3D); AddPrim(&table[1], &sprites[i]); }
        else { panel(&panels[i], faces[i], at); AddPrim(&table[1], &panels[i]); }
    }
    SetDrawTPage(&page, 1, 0, GetTPage(0, 0, at->x, at->y & 256));
    AddPrim(&table[1], &page); /* the last added is the first drawn */
    pcDrawSceneOTag(&table[1], &table[0]);
    return 0;
}

/* The shown picture, `w` columns a row. */
static int readShown(Copy to) {
    memset(to, 0, sizeof(Copy));
    CHECK(gvkHiRead(fb.isWide, to, fb.shown.x * N, fb.shown.y * N, fb.shown.w * N, fb.shown.h * N));
    return 0;
}

static int differ(const Copy a, const Copy b, const char* what) {
    int w = fb.shown.w * N, h = fb.shown.h * N, n = 0;
    for (int i = 0; i < w * h; i++) if (a[i] != b[i] && !n++ && what)
        fprintf(stderr, "%s: %s: pixel %d,%d of the picture is %08x, not %08x\n", where, what, i % w, i / w, a[i], b[i]);
    return n;
}

/* A wide picture's middle is the 4:3 frame's copy. */
static int differNarrow(const Copy wide) {
    int w = fb.shown.w * N, row = (fb.wide.edgeY0 - fb.wide.clipY0) * N, column = fb.wide.edgeX0 * N, n = 0;
    if (!fb.isWide) return 0;
    CHECK(gvkHiRead(0, narrow, fb.x * N, fb.y * N, FRAME_W * N, fb.h * N));
    for (int v = 0; v < fb.h * N; v++) for (int u = 0; u < FRAME_W * N; u++) {
        uint32_t a = narrow[v * FRAME_W * N + u], b = wide[(v + row) * w + u + column];
        if ((a ^ b) & 0x1ffffff && !n++) fprintf(stderr, "%s: pixel %d,%d of the 4:3 copy is %08x, not %08x\n", where, u, v, a, b);
    }
    return n;
}

/* A rain layer discarded by the PS1 size rule cannot appear just in the
 * margins (field 684). A normal-sized layer still reaches across the edge,
 * and the recovery for oversized, solid scenery still fills the margins. */
static int wideRain(const Place* at) {
    static POLY_FT4 quad;
    OTag table[2];
    const Face small = {4, 4, 16, 16};
    CHECK(!draw(at, SURFACES, &small) && !readShown(plain));
    for (int pass = 0; pass < 4; ++pass) {
        int blend = pass == 0 ? 1 : 3;
        Face face = {-200, -50, pass == 2 ? 800 : 1100, 380};
        CHECK(!draw(at, SURFACES, &small));
        panel(&quad, face, at);
        SetSemiTrans(&quad, pass != 3);
        quad.tpage = GetTPage(0, blend, at->x, at->y & 256);
        ClearOTagR(table, 2);
        AddPrim(&table[1], &quad);
        pcDrawSceneOTag(&table[1], &table[0]);
        CHECK(!readShown(got));
        int changed = differ(got, plain, NULL);
        if (pass < 2) CHECK(!changed);
        else CHECK(changed > 1000);
        CHECK(!differNarrow(got));
    }
    return 0;
}

static int places(void) {
    const int x = fb.x, y = fb.y, right = x + FRAME_W, below = y + fb.h;
    const Place far = {"far away", 832, y ? 0 : 256, 960, 500};
    const Place near[] = {
        {"texture beside the frame", right, (y + 20) & ~127, 960, 500},
        {"texture further beside it", right + 64, (y + 60) & ~127, 960, 500},
        {"palette beside the frame", 832, far.y, right, y + 100},
        {"palette further beside it", 832, far.y, right + 80, y + 50},
        {"palette below the frame", 832, far.y, x + 48, below + 3},
        {"palette in the row below it", 832, far.y, x + 48, below},
        {"palette below its right side", 832, far.y, right - 16, below + 9},
        {"palette above the frame", 832, far.y, x + 48, y - 10}, /* in the first row of the extra ones' surfaces */
        {"palette in the row above it", 832, far.y, x + 48, y - 1},
        {"palette left of the frame", 832, far.y, x - 16, y + 100},
    };
    static char name[160];
    where = far.name;
    CHECK(!draw(&far, SURFACES, NULL) && !readShown(plain));
    if (fb.isWide && fb.wide.edgeX0 && x == 0 && y == 0 && fb.h == 224) {
        CHECK(!wideRain(&far));
        CHECK(!draw(&far, SURFACES, NULL) && !readShown(plain));
    }
    CHECK(!draw(&far, FILTERED, NULL) && !readShown(want));
    CHECK(differ(want, plain, NULL) > 10000);
    CHECK(!draw(&far, SPRITES, NULL) && !readShown(plain));
    CHECK(!draw(&far, SPRITES | FILTERED, NULL) && !readShown(wantSprites));
    CHECK(differ(wantSprites, plain, NULL) > 10000);
    for (size_t i = 0; i < SDL_arraysize(near); i++) {
        if (near[i].paletteX < 0 || near[i].paletteY < 0) continue;
        CHECK(near[i].paletteY < VRAM_H);
        for (int sprites = 0; sprites <= SPRITES; sprites++) {
            snprintf(name, sizeof(name), "frame at %d,%d, %d rows, %s at %d,%d, %s, %s", x, y, fb.h,
                     fb.isWide ? "in the wide target" : "shown", fb.shown.x, fb.shown.y, sprites ? "sprites" : "surfaces", near[i].name);
            where = name;
            CHECK(!draw(&near[i], sprites | FILTERED, NULL) && !readShown(got));
            CHECK(!differ(got, sprites ? wantSprites : want, "with the filter"));
            CHECK(!differNarrow(got));
        }
    }
    /* Only the drawing area's last pixel touches this palette. No native pixel lies on the sliver,
     * so the high-resolution copy has to catch the overlap itself. */
    if (!fb.isWide) {
        const Place edge = {"palette at the last pixel", 832, far.y, right - 16, below - 1};
        const Face sliver = {edge.paletteX - x - SIZE_X + 0.6, fb.h - 0.8, SIZE_X, 0.6};
        where = edge.name;
        fb.drawWidth = edge.paletteX - x + 1;
        CHECK(!draw(&edge, SURFACES, &sliver) && !readShown(plain));
        CHECK(!draw(&edge, FILTERED, &sliver) && !readShown(got));
        CHECK(!differ(got, plain, "without the filter"));
        fb.drawWidth = FRAME_W;
    }
    /* Faces that draw over their own texture, in the frame: at its left edge and at its last rows. One beside it, and one in
     * the wide picture's rows below the frame, have the filter. Of a sprite the wide pass never took it. */
    const Place own = {"its own texture", x + 64, (y + 63) & ~63, 960, 500};
    const Place across = {"a texture across the last row", x + 64, below - 60, 960, 500};
    const int top = own.y - y + 2, last = own.y - y + TEXELS - 3; /* a sprite reads its texture's first rows only */
    const struct { const Place* at; int sprites, x, y, filtered; } faces[] = {
        {&own, 0, 60, last - 40, 0}, {&own, 0, 60, last, 0}, {&own, 0, 100, last, 1}, {&across, 0, 60, fb.h + 2, 1},
        {&own, SPRITES, 60, top, 0}, {&own, SPRITES, 100, top, 1}};
    for (size_t i = 0; i < SDL_arraysize(faces); i++) {
        const Place* at = faces[i].at;
        const Face face = {faces[i].x, faces[i].y, SIZE_X, SIZE_Y};
        snprintf(name, sizeof(name), "frame at %d,%d, %s, %s, %s at %d,%d", x, y, fb.isWide ? "wide" : "4:3", at->name,
                 faces[i].sprites ? "sprite" : "face", faces[i].x, faces[i].y);
        where = name;
        if (at == &own ? own.y + TEXELS > below : !fb.isWide || fb.wide.clipY1 == fb.wide.edgeY1 || (at->y & 255) + TEXELS > 256) continue;
        if (faces[i].sprites && fb.isWide) continue;
        CHECK(!draw(at, faces[i].sprites, &face) && !readShown(plain));
        CHECK(!draw(at, faces[i].sprites | FILTERED, &face) && !readShown(got));
        if (faces[i].filtered) {
            const int changed = differ(got, plain, NULL);
            if (changed <= 20) fprintf(stderr, "%s: the filter changes %d pixels\n", where, changed);
            CHECK(changed > 20);
        }
        else CHECK(!differ(got, plain, "without the filter"));
        compared[i]++;
    }
    return 0;
}

int main(void) {
    static const int frames[][3] = {{0, 0, 224}, {0, 256, 224}, {0, 0, 216}, {0, 216, 216}, {320, 0, 224}};
    static const struct { const char* aspect; int rows, wide; } views[] = { /* extra rows; drawn in the wide target */
        {"16:9", 0, 1}, {"16:9", 1, 1}, {"4:3", 1, 1}, {"4:3", 0, 0}};
    testSetEnv("XG_SETTINGS", "none");
    CHECK(gpuInit(NULL));
    hiresSetUpscale(N);
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetPrecision(1);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    if (!gvkAnisotropySupported()) {
        printf("widefiltertest: this device has no such filter\n");
        return 0;
    }
    for (size_t v = 0; v < SDL_arraysize(views); v++) for (size_t i = 0; i < SDL_arraysize(frames); i++) {
        CHECK(presentSetAspectText(views[v].aspect));
        fb.x = frames[i][0];
        fb.y = frames[i][1];
        fb.h = frames[i][2];
        fb.drawWidth = FRAME_W;
        GpuDisplay display = {fb.x, fb.y, FRAME_W, fb.h, 0, 1, 0, 10, 8, 1, 240};
        presentSetExpandedVertical(views[v].rows);
        wideReset();
        pcWideSetMode(PC_WIDE_FIELD);
        wideVBlank(&display);
        CHECK(!places());
        CHECK(fb.isWide == views[v].wide);
        if (fb.isWide) CHECK((fb.wide.shift + fb.x > 0) == (v < 2) && (fb.wide.shiftY > 0) == views[v].rows); /* the 4:3 frame's place in it */
    }
    for (size_t i = 0; i < SDL_arraysize(compared); i++) CHECK(compared[i] > 0);
    gpuShutdown();
    SDL_Quit();
    printf("widefiltertest: %d checks passed\n", checks);
    return 0;
}
