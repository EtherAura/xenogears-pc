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

int main(void) {
    static const char* const aspects[] = {"4:3", "4:3tv", "16:9", "21:9"};
    gpuStart();
    for (int a = 0; a < 4; a++) {
        selector(aspects[a], 0);
        selector(aspects[a], 1);
        selector(aspects[a], 0); /* and off again */
    }
    tall();
    printf("expanded rows: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
