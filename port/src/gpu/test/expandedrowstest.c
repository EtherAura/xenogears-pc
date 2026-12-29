/* The rows expanded vertical framing adds, on a display taller than its frame buffer: the battle selector's. Its
 * screens (the game's own initGraphicsForBattle) are 224 lines, one right below the other, and its display has all 240
 * lines, so 16 of them lie below the buffer on show: the other buffer's first rows below one, nothing below the other.
 * With the added rows on, an unchanged screen must show the same picture at every flip, its background down to the last
 * line; without them it shows VRAM's rows, as the PS1 does.
 *
 * The display, the command stream, the wide picture and the present pass's choice of what to show are the real code
 * (libgpu.c, gp0.c, wide.c, present.c). VRAM and the wide target are arrays, and the renderer's fills, rectangles and
 * copies do to them what the device does; the rest of the renderer is hostilegpu.h's. */
#include "system/test/statehostile.h"

static int checks, failures;
static const char* caseName = "";
#define CHECK_CONTEXT fprintf(stderr, "%s: ", caseName)
#include "test/check.h"

#include "gpu/gpu_internal.h"

/* The renderer's parts that this test has itself. */
#define gvkUpload hostileUpload
#define gvkUploadShadow hostileUploadShadow
#define gvkReadback hostileReadback
#define gvkUploadWide hostileUploadWide
#define gvkCopy hostileCopy
#define gvkDraw hostileDraw
#define gvkDrawWide hostileDrawWide
#include "hostilegpu.h"
#undef gvkUpload
#undef gvkUploadShadow
#undef gvkReadback
#undef gvkUploadWide
#undef gvkCopy
#undef gvkDraw
#undef gvkDrawWide

/* The battle's boot, for its screens; what its other functions name is not linked in. */
#include "../../../../src/main/battle_boot.c"
s32* pRunningOnDTL;
u8 battleInitVar0, battleInitVar1, D_800C48EA, battleEventMoviePending;
s16 D_8006F952;
GameState gameState;
BattleRenderStruct D_800C4A20[2];
s32 debugFontNop() { return 0; }
void InitGeom(void) {}
void SetGeomOffset(s32 x, s32 y) { (void)x, (void)y; }
void SetGeomScreen(s32 h) { (void)h; }

/* ---- VRAM and the wide target ------------------------------------------------------------------------------------- */

static uint16_t vram[VRAM_H * VRAM_W], target[WIDE_H * WIDE_W], moved[WIDE_H * WIDE_W];

static uint16_t* at(int wide, int x, int y) { return wide ? &target[y * WIDE_W + x] : &vram[y * VRAM_W + x]; }

static void put(int wide, VRect r, const uint16_t* src, int pitch) {
    if (!gpuInsideRect(wide, r)) return;
    for (int y = r.y0; y <= r.y1; y++) memcpy(at(wide, r.x0, y), src + (ptrdiff_t)(y - r.y0) * pitch, (size_t)(r.x1 - r.x0 + 1) * 2);
}
void gvkUpload(VRect r, const uint16_t* src, int pitch) { put(0, r, src, pitch); }
void gvkUploadShadow(VRect r, int replicate) { (void)replicate, put(0, r, &vramShadow[r.y0][r.x0], VRAM_W); }
void gvkUploadWide(VRect r, const uint16_t* src, int pitch) { put(1, r, src, pitch); }
void gvkReadback(VRect r, uint16_t* dst, int pitch) {
    if (!gpuInsideRect(0, r)) return;
    for (int y = r.y0; y <= r.y1; y++) memcpy(dst + (ptrdiff_t)(y - r.y0) * pitch, at(0, r.x0, y), (size_t)(r.x1 - r.x0 + 1) * 2);
}
void gvkCopy(int from, int sx, int sy, int to, int dx, int dy, int w, int h) {
    if (!gpuInside(from, sx, sy, w, h) || !gpuInside(to, dx, dy, w, h)) return;
    for (int y = 0; y < h; y++) memcpy(&moved[y * w], at(from, sx, sy + y), (size_t)w * 2);
    for (int y = 0; y < h; y++) memcpy(at(to, dx, dy + y), &moved[y * w], (size_t)w * 2);
}

/* A fill or a rectangle of one colour, the only draws here: two triangles over its corners. */
static void tile(int wide, const GpuVertex* v, int n) {
    EXPECTF(n == 6 && !(v->mode & DRAW_TEXTURED), "a draw of %d corners, mode %x", n, (unsigned)v->mode);
    VRect r = {(int)v[0].x, (int)v[0].y, (int)v[5].x - 1, (int)v[5].y - 1};
    if (!(v->mode & DRAW_FILL)) {
        int x0 = (int)(v->clipMin & 0xFFFF), y0 = (int)(v->clipMin >> 16);
        int x1 = (int)(v->clipMax & 0xFFFF), y1 = (int)(v->clipMax >> 16);
        r = (VRect){r.x0 > x0 ? r.x0 : x0, r.y0 > y0 ? r.y0 : y0, r.x1 < x1 ? r.x1 : x1, r.y1 < y1 ? r.y1 : y1};
        if (r.x0 > r.x1 || r.y0 > r.y1) return;
    }
    if (!gpuInsideRect(wide, r)) return;
    uint16_t c = (uint16_t)((int)v->r >> 3 | (int)v->g >> 3 << 5 | (int)v->b >> 3 << 10);
    for (int y = r.y0; y <= r.y1; y++) {
        for (int x = r.x0; x <= r.x1; x++) *at(wide, x, y) = c;
    }
}
void gvkDraw(const GpuVertex* v, int n) { tile(0, v, n); }
void gvkDrawWide(const GpuVertex* v, int n) { tile(1, v, n); }

/* ---- the screens -------------------------------------------------------------------------------------------------- */

enum { LINES = 240, BACKGROUND = 0x3C >> 3 | 0x78 >> 3 << 5 | 0x78 >> 3 << 10, TEXT = 0x7FFF };

typedef struct {
    int wide, w, h;
    uint16_t px[LINES * WIDE_W];
} Picture;

/* What the present pass shows now. */
static void look(Picture* p) {
    PresentConstants pc;
    uint32_t note[256];
    DrawSync(0);
    presentConstants(gpuDisplay(), 960, 720, &pc, note, 256);
    memset(p, 0, sizeof *p);
    p->wide = pc.src != 0;
    p->w = pc.disp[2];
    p->h = pc.disp[3];
    EXPECTF(p->h == LINES, "%d lines", p->h);
    if (p->h != LINES || !gpuInside(p->wide, pc.disp[0], pc.disp[1], p->w, p->h)) exit(1);
    for (int y = 0; y < p->h; y++) memcpy(&p->px[y * p->w], at(p->wide, pc.disp[0], pc.disp[1] + y), (size_t)p->w * 2);
}

static int same(const Picture* a, const Picture* b) {
    return a->wide == b->wide && a->w == b->w && a->h == b->h && memcmp(a->px, b->px, (size_t)a->w * (size_t)a->h * 2) == 0;
}

/* The first line from y on that is not all of one colour; LINES: none. */
static int otherLine(const Picture* p, int y, uint16_t colour) {
    for (; y < p->h; y++) {
        for (int x = 0; x < p->w; x++) {
            if (p->px[y * p->w + x] != colour) return y;
        }
    }
    return LINES;
}

/* The selector's loop (battleDebugSelectorMainLoop) once: a line of text over the background, always the same. seen:
 * what its vertical blank shows, the frame before this one. */
static void frame(int n, Picture* seen) {
    BattleRenderStruct* p = &D_800C4A20[n & 1];
    gpuOrderingTable();
    GPU_PACKET(0x60FFFFFF, gpuXy(100, 48), gpuXy(120, 8));
    DrawSync(0);
    gpuVBlank();
    look(seen);
    PutDrawEnv(&p->m0_drawEnv);
    PutDispEnv(&p->m5C_dispEnv);
    DrawOTag((OTag*)gpuPackets);
}

static void selector(const char* aspect, int expanded) {
    static Picture first, now, before;
    static char name[64];
    snprintf(name, sizeof name, "the battle selector at %s, added rows %s", aspect, expanded ? "on" : "off");
    caseName = name;
    EXPECT(presentSetAspectText(aspect));
    presentSetExpandedVertical(expanded);
    presentSetFill(1); /* zoom */
    pcWideSetMode(PC_WIDE_BATTLE);
    initGraphicsForBattle();
    for (int i = 0; i < 2; i++) PutDrawEnv(&D_800C4A20[i].m0_drawEnv); /* as battleDebugSelectorInit */
    for (int i = 0; i < 2; i++) PutDispEnv(&D_800C4A20[i].m5C_dispEnv);
    SetDispMask(1);
    for (int n = 0; n < 6; n++) frame(n, &first); /* the screens and settings before are gone from both buffers */
    EXPECT(first.px[52 * first.w + first.w / 2] == TEXT);
    EXPECTF(otherLine(&first, 60, BACKGROUND) >= 224, "line %d", otherLine(&first, 60, BACKGROUND));
    for (int n = 6; n < 12; n++) {
        int below = gpuDisplay()->y + 224; /* the display this vertical blank shows, before the frame sets the next */
        before = n > 6 ? now : first;
        frame(n, &now);
        if (expanded) {
            EXPECTF(now.wide, "vblank %d shows VRAM", n);
            EXPECTF(same(&now, &first), "vblank %d shows another picture", n);
            EXPECTF(otherLine(&now, 224, BACKGROUND) == LINES, "vblank %d: line %d", n, otherLine(&now, 224, BACKGROUND));
        } else { /* the PS1's rows: the other buffer's first below one, nothing below the other */
            uint16_t colour = below == 224 ? BACKGROUND : 0;
            int m = (now.w - 320) / 2;
            EXPECTF(!same(&now, &before), "vblank %d shows the same picture", n);
            for (int i = 0; i < 16 * 320; i++) {
                if (now.px[(224 + i / 320) * now.w + m + i % 320] == colour) continue;
                EXPECTF(0, "vblank %d: line %d is not %04x", n, 224 + i / 320, colour);
                break;
            }
        }
    }
    /* The battle's opening keeps the screen as a texture (pcWideLoaderCapture): its margins, and no added row. Its pieces
     * at 4:3 are drawn for VRAM's picture, so there is no capture there. */
    int top, bottom, margin = pcWideCaptureMask(&(RECT){0, 0, 320, 224}, 704, 256);
    int held = pcWideCaptureLines(704, 256, &top, &bottom);
    EXPECTF(margin == (now.w - 320) / 2 && held == (margin > 0) && top == 0 && bottom == 0,
            "a capture with margins %d, lines %d/%d", margin, top, bottom);
    if (!expanded) return;
    /* A flip without a new frame: the picture of neither buffer was touched while the other one was on show. */
    for (int n = 0; n < 4; n++) {
        PutDispEnv(&D_800C4A20[n & 1].m5C_dispEnv);
        gpuVBlank();
        look(&now);
        EXPECTF(same(&now, &first), "flip %d without a new frame shows another picture", n);
    }
}

/* Buffers as tall as the display have no rows to add: at 4:3 they are shown from VRAM, as ever. */
static void tall(void) {
    static Picture now;
    caseName = "buffers of 240 lines";
    EXPECT(presentSetAspectText("4:3"));
    presentSetExpandedVertical(1);
    pcWideSetMode(PC_WIDE_BATTLE);
    for (int n = 0; n < 6; n++) {
        DISPENV disp;
        DRAWENV draw;
        SetDefDispEnv(&disp, 0, n & 1 ? 0 : 240, 320, 240);
        SetDefDrawEnv(&draw, 0, n & 1 ? 240 : 0, 320, 240);
        draw.isbg = 1;
        draw.r0 = 80;
        PutDispEnv(&disp);
        PutDrawEnv(&draw);
        gpuVBlank();
        look(&now);
        EXPECT(!now.wide && now.w == 320);
        if (n > 2) EXPECT(otherLine(&now, 0, 80 >> 3) == LINES);
    }
}

/* The same window point, and the visible part of the last target. */
static void checkLayout(int left, int w, int h, float dx, float dy) {
    float x = 0, y = 0;
    int rect[4] = {0};
    EXPECTF(presentWindowToDisplay(960, 540, &x, &y) && x == dx && y == dy, "click mapped to (%g,%g)", x, y);
    EXPECT(presentDisplayToWindow(dx, dy, &x, &y) && x == 960 && y == 540);
    EXPECTF(presentPictureRect(rect) && rect[0] == left && rect[1] == 0 && rect[2] == w && rect[3] == h,
            "picture at (%d,%d) %dx%d", rect[0], rect[1], rect[2], rect[3]);
}

static void skippedAcquire(void) {
    const GpuDisplay d = {.w = 320, .h = 240, .enabled = 1, .clocks = 8, .rows = 1, .frameLines = 240};
    PresentConstants pc;
    uint32_t note[256];
    caseName = "4:3 TV fit at 1920x1080";
    EXPECT(presentSetAspectText("4:3tv"));
    presentSetScale(0); /* fit */
    presentConstants(&d, 1920, 1080, &pc, note, 256);
    checkLayout(240, 1440, 1080, 160, 120);

    /* Interpolation asks before acquire. A timeout leaves the previous picture on screen. */
    caseName = "skipped acquire";
    EXPECT(presentConstants(&d, 960, 720, &pc, NULL, 0) == 0);
    EXPECT(pc.enabled && pc.src == 0 && pc.disp[2] == 320 && pc.disp[3] == 240);
    EXPECT(pc.dest[0] == 0 && pc.dest[1] == 0 && pc.dest[2] == 960 && pc.dest[3] == 720);
    EXPECT(!memcmp(pc.clip, pc.dest, sizeof pc.dest));
    checkLayout(240, 1440, 1080, 160, 120);

    caseName = "new target at 960x720";
    presentConstants(&d, 960, 720, &pc, note, 256);
    checkLayout(0, 960, 720, 320, 180);
}

static void integerPicture(void) {
    const GpuDisplay d320 = {.w = 320, .h = 216, .enabled = 1, .clocks = 8, .rows = 1, .frameLines = 240};
    const GpuDisplay d512 = {.w = 512, .h = 216, .enabled = 1, .clocks = 5, .rows = 1, .frameLines = 240};
    PresentConstants pc1, pc2, pc4;
    int s1[2], s2[2], s4[2];

    presentSetScale(1); /* integer */
    presentSetFill(0);

    caseName = "integer 4:3fill 320x216 at 1920x1080";
    EXPECT(presentSetAspectText("4:3fill"));
    EXPECT(presentPictureLayout(&d320, 1920, 1080, 1, 16384, 16384, 64000000, &pc1, s1));
    EXPECT(presentPictureLayout(&d320, 1920, 1080, 2, 16384, 16384, 64000000, &pc2, s2));
    EXPECT(presentPictureLayout(&d320, 1920, 1080, 4, 16384, 16384, 64000000, &pc4, s4));
    EXPECTF(s1[0] == 1600 && s1[1] == 1080, "1x %dx%d", s1[0], s1[1]);
    EXPECTF(s2[0] == 3200 && s2[1] == 2160, "2x %dx%d", s2[0], s2[1]);
    EXPECTF(s4[0] == 6400 && s4[1] == 4320, "4x %dx%d", s4[0], s4[1]);
    EXPECT(pc2.dest[0] == 0 && pc2.dest[1] == 0 && pc2.dest[2] == 3200 && pc2.dest[3] == 2160);
    EXPECT(pc4.dest[0] == 0 && pc4.dest[1] == 0 && pc4.dest[2] == 6400 && pc4.dest[3] == 4320);

    caseName = "integer 4:3tv 512x216 at 1920x1080";
    EXPECT(presentSetAspectText("4:3tv"));
    EXPECT(presentPictureLayout(&d512, 1920, 1080, 1, 16384, 16384, 64000000, &pc1, s1));
    EXPECT(presentPictureLayout(&d512, 1920, 1080, 2, 16384, 16384, 64000000, &pc2, s2));
    EXPECT(presentPictureLayout(&d512, 1920, 1080, 4, 16384, 16384, 64000000, &pc4, s4));
    EXPECTF(s1[0] == 1536 && s1[1] == 1080, "1x %dx%d", s1[0], s1[1]);
    EXPECTF(s2[0] == 3072 && s2[1] == 2160, "2x %dx%d", s2[0], s2[1]);
    EXPECTF(s4[0] == 6144 && s4[1] == 4320, "4x %dx%d", s4[0], s4[1]);

    caseName = "integer 1:1 320x216 at 800x600";
    EXPECT(presentSetAspectText("1:1"));
    EXPECT(presentPictureLayout(&d320, 800, 600, 1, 16384, 16384, 64000000, &pc1, s1));
    EXPECT(presentPictureLayout(&d320, 800, 600, 2, 16384, 16384, 64000000, &pc2, s2));
    EXPECT(presentPictureLayout(&d320, 800, 600, 4, 16384, 16384, 64000000, &pc4, s4));
    EXPECTF(s1[0] == 640 && s1[1] == 432, "1x %dx%d", s1[0], s1[1]);
    EXPECTF(s2[0] == 1280 && s2[1] == 864, "2x %dx%d", s2[0], s2[1]);
    EXPECTF(s4[0] == 2560 && s4[1] == 1728, "4x %dx%d", s4[0], s4[1]);

    caseName = "integer 16:9 zoom cropped";
    EXPECT(presentSetAspectText("16:9"));
    presentSetFill(1); /* zoom */
    EXPECT(presentPictureLayout(&d320, 1920, 1080, 1, 16384, 16384, 64000000, &pc1, s1));
    EXPECT(presentPictureLayout(&d320, 1920, 1080, 2, 16384, 16384, 64000000, &pc2, s2));
    EXPECT(presentPictureLayout(&d320, 1920, 1080, 4, 16384, 16384, 64000000, &pc4, s4));
    EXPECTF(s2[0] == 2 * s1[0] && s2[1] == 2 * s1[1], "2x %dx%d vs 1x %dx%d", s2[0], s2[1], s1[0], s1[1]);
    EXPECTF(s4[0] == 4 * s1[0] && s4[1] == 4 * s1[1], "4x %dx%d vs 1x %dx%d", s4[0], s4[1], s1[0], s1[1]);
    for (int i = 0; i < 4; i++) {
        EXPECT(pc2.dest[i] == 2 * pc1.dest[i] && pc2.clip[i] == 2 * pc1.clip[i]);
        EXPECT(pc4.dest[i] == 4 * pc1.dest[i] && pc4.clip[i] == 4 * pc1.clip[i]);
    }
    presentSetFill(0);

    caseName = "integer capped at pixel and dimension limits";
    EXPECT(presentSetAspectText("4:3fill"));
    EXPECT(presentPictureLayout(&d320, 3840, 2160, 4, 16384, 16384, 64000000, &pc4, s4));
    EXPECTF(s4[0] == 8640 && s4[1] == 6480 && (int64_t)s4[0] * s4[1] <= 64000000, "4K 4x %dx%d", s4[0], s4[1]);
    EXPECT(presentPictureLayout(&d320, 1920, 1080, 1, 800, 800, 64000000, &pc1, s1));
    EXPECTF(s1[0] == 800 && s1[1] == 540 && pc1.dest[2] == 800 && pc1.dest[3] == 540, "capped %dx%d", s1[0], s1[1]);

    caseName = "integer below 1x fallback";
    EXPECT(presentPictureLayout(&d320, 300, 200, 1, 16384, 16384, 64000000, &pc1, s1));
    EXPECT(presentPictureLayout(&d320, 300, 200, 2, 16384, 16384, 64000000, &pc2, s2));
    EXPECTF(s2[0] == 2 * s1[0] && s2[1] == 2 * s1[1], "small 2x %dx%d vs 1x %dx%d", s2[0], s2[1], s1[0], s1[1]);

    presentSetScale(0);
    EXPECT(presentSetAspectText("4:3tv"));
}

int main(void) {
    static const char* const aspects[] = {"4:3", "4:3tv", "16:9", "21:9"};
    gpuStart();
    for (int a = 0; a < 4; a++) {
        selector(aspects[a], 0);
        selector(aspects[a], 1);
        selector(aspects[a], 0); /* and off again */
    }
    tall();
    skippedAcquire();
    integerPicture();
    printf("expanded rows: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
