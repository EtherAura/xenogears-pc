/* The order of who acts next in battle as it is shown (port/src/game/main/turnorder.c): the log's line, the
 * column as drawn, its finer pictures, and the settings. Where the order comes from: turnforecasttest.c. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "pc_geometry.h"
#include "pc_turnorder.h"
#include "pc_wide.h"
#include "system/gameplay.h"
#include "system/settings.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

static int online, versus, solo, practice;
int netplayActive(void) { return online; }
int pcVersusSession(void) { return versus; }
int pcArenaMatchSolo(void) { return solo; }
int pcArenaPractice(void) { return practice; }

#ifndef _WIN32
enum { SLOTS = PC_TURN_SLOTS };

/* ---- the platform's answers ---- */

s32 g_playTimeInVsync; /* turnforecast.c reads it to hold an order still */
static int inWorld;
int hwInWorld(void) { return inWorld; }

static char logged[128];
static int lines;
void pcArenaLog(const char* fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(logged, sizeof logged, fmt, ap);
    va_end(ap);
    lines++;
}

/* One line in a turn's first picture. */
static int logLine(void) {
    PcTurnClock clock;
    s32 i;

    memset(&clock, 0, sizeof clock);
    memset(clock.ready, 0xFF, sizeof clock.ready);
    memset(clock.speed, 1, sizeof clock.speed);
    for (i = 0; i < SLOTS; i++) clock.order[i] = i;
    clock.forced = -1;
    clock.ready[0] = 1;
    clock.after[0] = 20;
    clock.ready[1] = 0;
    clock.wait[1] = 5;
    clock.after[1] = 30;
    clock.ready[10] = 0;
    clock.wait[10] = 12;
    clock.after[10] = 40;
    for (i = 0; i < SLOTS; i++) {
        clock.low[i] = clock.after[i] - 3;
        clock.high[i] = clock.after[i] + 4;
    }

    lines = 0;
    clock.acting = -1;
    pcTurnOrderLog(&clock);
    CHECK(lines == 0);
    clock.acting = 0;
    pcTurnOrderLog(&clock);
    CHECK(lines == 1);
    /* by hand: 1 at step 5, 10 at 12, 0 at 20, 1 at 35, 0 at 40, 10 at 52, 0 at 60; 1 can be as late as 39, 0 as
     * early as 34 */
    CHECK(strcmp(logged, "turn order: slot 0 acts, then 1 10 0 (1) (0) (10) (0)") == 0);
    pcTurnOrderLog(&clock); /* the same turn's next pictures */
    clock.acting = 10;      /* an enemy's answer at its end */
    pcTurnOrderLog(&clock);
    CHECK(lines == 1);
    inWorld = 1; /* a preview over the paused battle, and back */
    clock.acting = -1;
    pcTurnOrderLog(&clock);
    inWorld = 0;
    clock.acting = 0;
    pcTurnOrderLog(&clock);
    CHECK(lines == 1);
    clock.acting = -1;
    pcTurnOrderLog(&clock);
    clock.acting = 0;
    clock.ready[1] = clock.ready[10] = 0xFF;
    clock.still[0] = 1;
    pcTurnOrderLog(&clock);
    CHECK(lines == 2 && strcmp(logged, "turn order: slot 0 acts, then nobody") == 0);
    return 0;
}

/* ---- the column ---- */

int pcWideView;
u32 pcPrimLinkCount;
enum { MAX_PRIMS = 3 + 8 * (16 * 16 + 3) }; /* restore, pulse and its mode, pictures, paper, squares and host quads */
static unsigned now;
unsigned hwVSyncCount(void) { return now; }
enum { MAX_FINER = 8 * (PC_TURN_BOXES + 1) }; /* and those of the finer pictures */
static u8 hostRgbaBuf[PC_TURN_FINE * PC_TURN_FINE * 4];
static struct { void* prim[MAX_PRIMS + MAX_FINER]; s32 count, widened, unwidened, classed, finer, skipped, hosts, hostScale, hostClass; const u8* hostRgba; } drawing;
static int prePortraitOn;
void pcSkipHiPrim(void* p) { (void)p; drawing.skipped++; }
void pcHostImagePrim(void* p, const void* rgba, int w, int h, int scale, int texClass, int dx, unsigned int flags,
                     unsigned long long rev) {
    size_t bytes = (size_t)w * (size_t)h * (size_t)scale * (size_t)scale * 4u;
    (void)p; (void)dx; (void)flags; (void)rev;
    drawing.hosts++; drawing.hostScale = scale; drawing.hostClass = texClass;
    if (rgba && bytes <= sizeof(hostRgbaBuf)) {
        memcpy(hostRgbaBuf, rgba, bytes);
        drawing.hostRgba = hostRgbaBuf;
    } else {
        drawing.hostRgba = NULL;
    }
}
int pcPreLookSampled(int kind) { return kind == PC_TEX_BATTLE_PORTRAIT ? prePortraitOn : 0; }
void AddPrim(void* ot, void* p) {
    (void)ot;
    pcPrimLinkCount++;
    if (drawing.count < MAX_PRIMS + MAX_FINER) drawing.prim[drawing.count] = p;
    drawing.count++;
}
/* The enhanced display copy: whether there is one, and what is drawn in it alone, with its exact corners. */
static int geometry, scale = 1;
int pcGeometryActive(void) { return geometry; }
int hiresScaleNow(void) { return scale; }
static unsigned fractions[MAX_PRIMS + MAX_FINER][4];
void pcTurnBoxPrim(void* p, unsigned left, unsigned top, unsigned right, unsigned bottom) {
    s32 i = drawing.count - 1;
    if (i < 0 || i >= MAX_PRIMS + MAX_FINER || p != drawing.prim[i]) return;
    fractions[i][0] = left;
    fractions[i][1] = top;
    fractions[i][2] = right;
    fractions[i][3] = bottom;
    drawing.finer++;
}
static struct { const void* at; GtePrecise exact; } corners[4 * MAX_FINER];
static s32 cornerCount;
void gtePrecisionRecord(void* at, const GtePrecise* exact) {
    corners[cornerCount % (4 * MAX_FINER)].at = at;
    corners[cornerCount++ % (4 * MAX_FINER)].exact = *exact;
}
void pcWidePrim(void* p, int dx, unsigned int flags) {
    void** last = &drawing.prim[drawing.count];

    drawing.widened += drawing.count > 1 && (p == last[-1] || p == last[-2]);
    drawing.unwidened += dx != pcWideView || flags;
}
void pcTextureClass(void* p, int cls) { (void)p; drawing.classed += cls == PC_TEX_BATTLE_PORTRAIT; }

static s32 odd; /* which of the two pictures the next one is */
static void drawAgain(PcTurnPicture* p) {
    memset(&drawing, 0, sizeof drawing);
    pcTurnOrderDraw(p, NULL, odd);
    odd ^= 1;
}

/* A picture is still being drawn while the game links the next one: none of its primitives may be used again. */
static int twoPictures(PcTurnPicture* p, DR_MODE* after) {
    void* prim[64];
    u8 kept[64][sizeof(TILE)]; /* no primitive here is smaller than its first part */
    s32 count;
    s32 i, k;

    drawAgain(p);
    count = drawing.count;
    CHECK(count > 10 && count <= 64 && ((DR_MODE*)drawing.prim[0])->code[0] == 0xE1000123);
    CHECK(((DR_MODE*)drawing.prim[0])->code[1] == 0xE2000456);
    for (i = 0; i < count; i++) {
        prim[i] = drawing.prim[i];
        memcpy(kept[i], prim[i], i && i != 2 ? sizeof kept[i] : sizeof(DR_MODE));
    }
    after->code[0] = 0xE1000789;
    p->clock.acting = 1; /* another order, so other places */
    drawAgain(p);
    CHECK(((DR_MODE*)drawing.prim[0])->code[0] == 0xE1000789);
    for (i = 0; i < count; i++) {
        for (k = 0; k < drawing.count; k++) CHECK(drawing.prim[k] != prim[i]);
        CHECK(memcmp(kept[i], prim[i], i && i != 2 ? sizeof kept[i] : sizeof(DR_MODE)) == 0);
    }
    after->code[0] = 0xE1000123;
    p->clock.acting = 0;
    return 0;
}

static DR_MODE pulseMode = {.code = {0xE1000045, 0xE2000789}};

static int checkPulse(s32 level) {
    POLY_F4* q = drawing.prim[1];
    DR_MODE* mode = drawing.prim[2];

    CHECK(q->code == 0x2A && q->r0 == level && q->g0 == level && q->b0 == level);
    CHECK(q->x0 == 0x122 && q->y0 == 0x2C && q->x3 == q->x0 + 16 && q->y3 == q->y0 + 16);
    CHECK(mode != &pulseMode && mode->code[0] == pulseMode.code[0] && mode->code[1] == pulseMode.code[1]);
    return 0;
}

static int column(void) {
    static PcTurnPicture p;
    static POLY_FT4 portraits[3];
    static DR_MODE after;
    POLY_FT4* quad;
    TILE* tile;
    s32 i;

    /* 0 acts, then 1 3 (0) (1) (0) (3) (0): as in logLine(), but 0's next wait can be long */
    for (i = 0; i < SLOTS; i++) {
        p.clock.speed[i] = 1;
        p.clock.order[i] = i;
        p.clock.ready[i] = 0xFF;
    }
    p.clock.ready[0] = 1;
    p.clock.ready[1] = p.clock.ready[3] = 0;
    p.clock.after[0] = 20;
    p.clock.wait[1] = 5, p.clock.after[1] = 30;
    p.clock.wait[3] = 12, p.clock.after[3] = 40;
    memcpy(p.clock.low, p.clock.after, sizeof p.clock.low);
    memcpy(p.clock.high, p.clock.after, sizeof p.clock.high);
    p.clock.high[0] = 60;
    p.clock.acting = 0;
    p.clock.forced = -1;
    p.limit = 8;
    p.shown = 0xB;
    for (i = 0; i < 3; i++) {
        portraits[i].tpage = 0x10 + i;
        p.portraits[i] = &portraits[i];
    }
    after.code[0] = 0xE1000123;
    after.code[1] = 0xE2000456;
    p.after = &after;
    p.highlightMode = &pulseMode;
    p.highlight = 1;
    p.level = 0x60;
    p.fadingOut = 1;

    pcWideView = 0;
    pcPrimLinkCount = 77;
    drawAgain(&p);
    CHECK(pcPrimLinkCount == 77); /* no work of the PS1's */
    CHECK(drawing.count == 9 && drawing.classed == 2 && !drawing.unwidened); /* 0, 1, 3 and stop */
    CHECK(((DR_MODE*)drawing.prim[0])->code[0] == 0xE1000123);
    if (checkPulse(0x60)) return 1;
    quad = drawing.prim[3];
    tile = drawing.prim[4];
    CHECK(quad->code == 0x2C && quad->tpage == 0x10 && quad->r0 == 0x80);
    CHECK(quad->x0 == 0x122 && quad->y0 == 0x2C && quad->x3 == quad->x0 + 16 && quad->y3 == quad->y0 + 16);
    CHECK(tile->x0 == quad->x0 && tile->w == 16 && tile->h == 16);
    quad = drawing.prim[5];
    CHECK(quad->tpage == 0x11 && quad->r0 == 0x80 && quad->y0 == 0x2C + 18);
    tile = drawing.prim[7]; /* no picture yet: white, with a dark line around it */
    CHECK(tile->x0 == 0x123 && tile->y0 == 0x2D + 2 * 18 && tile->w == 14 && tile->h == 14);
    CHECK(tile->r0 == 0xF8 && tile->g0 == 0xF8 && tile->b0 == 0xF8);
    tile = drawing.prim[8];
    CHECK(tile->w == 16 && tile->r0 == 0x10 && tile->b0 == 0x10);

    p.clock.acting = -1; /* between turns, even a ready first place has no pulse */
    drawAgain(&p);
    CHECK(drawing.count == 7 && ((POLY_FT4*)drawing.prim[1])->tpage == 0x10);
    p.clock.acting = 0;
    p.shown |= 1 << 4;
    p.clock.ready[4] = 0;
    p.clock.wait[4] = 25;
    p.clock.after[4] = 100;
    drawAgain(&p);
    CHECK(drawing.count == 13 && drawing.classed == 3); /* 0, 1, 3, (0), 4 */
    quad = drawing.prim[9];
    CHECK(quad->tpage == 0x10 && quad->r0 == 0x40 && quad->y0 == 0x2C + 3 * 18);

    /* 0, 1, 3, (0), (1), (0), 4. Keep the fifth, stop before the sixth,
     * even though 4 has not appeared yet. */
    p.clock.wait[4] = 42;
    drawAgain(&p);
    CHECK(drawing.count == 13 && drawing.classed == 4);
    quad = drawing.prim[11];
    CHECK(quad->tpage == 0x11 && quad->r0 == 0x40);

    /* 0, 1, 3, 2, 3, 4, 5, 6. Move the repeat to sixth, seventh and eighth, an estimate. */
    p.shown = 0x7F;
    p.clock.after[0] = 100;
    p.clock.ready[2] = 0;
    p.clock.wait[2] = 16;
    p.clock.after[2] = 100;
    for (i = 4; i <= 6; i++) {
        p.clock.ready[i] = 0;
        p.clock.wait[i] = 22 + 2 * (i - 4);
        p.clock.after[i] = 100;
    }
    memcpy(p.clock.low, p.clock.after, sizeof p.clock.low);
    memcpy(p.clock.high, p.clock.after, sizeof p.clock.high);
    for (i = 6; i <= 8; i++) {
        p.clock.after[3] = p.clock.low[3] = 11 + 2 * (i - 6);
        drawAgain(&p);
        CHECK(drawing.count == 3 + 2 * (i - 1));
    }
    p.clock.after[3] = p.clock.low[3] = p.clock.high[3] = 8;
    for (i = 0; i <= 9; i++) {
        p.limit = i;
        drawAgain(&p);
        CHECK(drawing.count == (i ? 3 + 2 * (i > 8 ? 8 : i) : 0));
    }
    p.limit = 8;
    if (twoPictures(&p, &after)) return 1;

    /* Both appearances of a single target dim together without growing a rim. */
    p.marked = 1 << 3;
    now = 100;
    drawAgain(&p);
    CHECK(drawing.count == 19 && drawing.classed == 3 && !drawing.unwidened);
    for (i = 0; i < 8; i++) {
        s32 at = 4 + i * 2;
        tile = drawing.prim[at];
        CHECK(tile->x0 == 0x122 && tile->y0 == 0x2C + i * 18 && tile->w == 16 && tile->y0 + tile->h <= 0xBC);
        if (i == 2 || i == 4 || i == 5) {
            TILE* white = drawing.prim[at - 1];
            CHECK(white->r0 == (i == 5 ? 0xF8 : 155) && white->r0 == white->g0 && white->r0 == white->b0);
        }
    }
    p.clock.high[3] = 40; /* an estimate keeps its own darker base level */
    drawAgain(&p);
    CHECK(drawing.count == 13);
    tile = drawing.prim[11];
    CHECK(tile->y0 == 0x2D + 4 * 18 && tile->r0 == 77 && tile->g0 == 77 && tile->b0 == 77);
    for (i = 1; i <= 20; ++i) {
        now++;
        drawAgain(&p);
        s32 expected = i >= 16 ? 0xF8 : 0xF8 * (160 + 6 * i) / 256;
        CHECK(((TILE*)drawing.prim[7])->r0 == expected && ((TILE*)drawing.prim[11])->r0 == expected / 2);
    }
    p.clock.high[3] = 8;
    p.marked = 1 << 4;
    drawAgain(&p);
    CHECK(((TILE*)drawing.prim[7])->r0 == 0xF8 && ((TILE*)drawing.prim[13])->r0 == 155);
    p.marked |= 1 << 3; /* a group is not a single target */
    drawAgain(&p);
    CHECK(drawing.count == 19 && ((TILE*)drawing.prim[13])->r0 == 0xF8);
    p.gearHud = 1;
    pcWideView = 48;
    drawAgain(&p);
    CHECK(drawing.count == 15 && !drawing.unwidened);
    for (i = 0; i < 6; i++) {
        tile = drawing.prim[4 + i * 2];
        CHECK(tile->x0 == 0x122 && tile->y0 == 0x70 + i * 17 && tile->y0 + tile->h < 0xD8);
    }
    p.limit = 3;
    drawAgain(&p);
    CHECK(drawing.count == 9);
    p.marked = 1;
    p.shown = 1 << 1; /* hidden turns pass without taking a place */
    drawAgain(&p);
    CHECK(((POLY_FT4*)drawing.prim[1])->tpage == 0x11 && drawing.classed == 1 && drawing.count == 3);
    p.shown = 0;
    drawAgain(&p);
    CHECK(!drawing.count);
    return 0;
}

/* The capture hands over palette indices. No sprite (a Gear) costs no read. */
static u16 palette[256];
static u8 pixels[24 * 24];
static s32 reads, empty, size;
static u16 sprites;
static u16 cells[PC_TURN_FINE * PC_TURN_FINE]; /* and its finer picture's, for one slot a call */
static u16 finerAsked;
static u16 capture(u16 wanted, PcTurnPortrait* out) {
    u16 tried = wanted & sprites;
    s32 one = 0;
    s32 i;

    for (i = SLOTS - 1; i >= 3; i--) {
        if (out[i].cells) finerAsked |= 1 << i;
        if (out[i].cells && (sprites & (1 << i))) one = i;
    }
    if (one) tried |= 1 << one;
    if (tried) reads++;
    for (i = 3; i < SLOTS; i++) {
        u16* room = i == one ? out[i].cells : NULL;

        if (!(tried & (1 << i))) continue;
        out[i] = (PcTurnPortrait){0};
        if (empty) continue;
        out[i] = (PcTurnPortrait){palette, pixels, size, room};
        if (room) memcpy(room, cells, sizeof cells);
    }
    return tried;
}

static int pictures(void) {
    static DR_MODE after;
    PcTurnPicture p = {.limit = 8, .shown = 0x18, .after = &after, .capture = capture, .fresh = 8};
    TILE* t;
    s32 i;

    for (i = 0; i < SLOTS; i++) {
        p.clock.ready[i] = 0xFF;
        p.clock.order[i] = i;
    }
    p.clock.forced = -1;
    p.clock.acting = 3;
    p.highlightMode = &pulseMode;
    p.clock.speed[3] = 1;
    p.clock.ready[3] = 1;
    p.clock.after[3] = p.clock.low[3] = p.clock.high[3] = 4;
    p.clock.speed[4] = 1;
    p.clock.ready[4] = 0;
    p.clock.wait[4] = 1000;
    /* One who is not shown and can come up between its turns: from there on they are estimates. */
    p.clock.ready[5] = 0;
    p.clock.speed[5] = 1;
    p.clock.wait[5] = 1;
    p.clock.after[5] = 1000;
    p.clock.high[5] = 1000;
    pcWideView = 36;
    drawAgain(&p);
    CHECK(!reads && drawing.count == 13);
    /* Continue where the game left off, reverse at zero and 0x80. */
    for (i = 1; i <= 64; i++) {
        s32 level = 0x60 - 4 * i;
        if (level < 0) level = -level;
        if (level > 0x80) level = 0x100 - level;
        if (checkPulse(level)) return 1;
        if (i < 64) drawAgain(&p);
    }

    /* The upper left pixel covers red, green and blue in the ratio 4:2:2,
     * one ninth clear. The upper right has just four ninths, the lower
     * right six. At the far corner two opaque black pixels form one run.
     * The opposing side's picture mirrors these from left to right. */
    sprites = 8;
    palette[1] = 24;
    palette[2] = 24 << 5;
    palette[3] = 24 << 10;
    palette[4] = 0x8000;
    pixels[0] = 1;
    pixels[1] = 2;
    pixels[24] = 3;
    pixels[24 + 2] = 1;
    pixels[48 + 2] = 1;
    memset(pixels + 22 * 24 + 21, 4, 3);
    memset(pixels + 23 * 24 + 21, 4, 3);
    drawAgain(&p);
    CHECK(reads == 1 && !drawing.unwidened && drawing.count == 28);
    t = drawing.prim[3];
    CHECK(t->x0 == 0x122 + 15 && t->y0 == 0x2C && t->w == 1 && t->h == 1);
    CHECK(t->r0 == 96 && t->g0 == 48 && t->b0 == 48);
    t = drawing.prim[4];
    CHECK(t->x0 == 0x122 + 14 && t->y0 == 0x2D && t->r0 == 192 && !t->g0 && !t->b0);
    t = drawing.prim[5];
    CHECK(t->x0 == 0x122 && t->y0 == 0x2C + 15 && t->w == 2 && !t->r0 && !t->g0 && !t->b0);
    t = drawing.prim[8];
    CHECK(t->r0 == 48 && t->g0 == 24 && t->b0 == 24); /* estimate */

    p.fresh = 0;
    palette[1] = 8;
    drawAgain(&p); /* hidden: keep the portrait */
    CHECK(reads == 1 && ((TILE*)drawing.prim[3])->r0 == 96);
    p.clock.who[3]++;
    drawAgain(&p);
    CHECK(reads == 2 && ((TILE*)drawing.prim[3])->r0 == 32);
    p.fresh = 8;
    palette[1] = 16;
    drawAgain(&p); /* new battle, same name index */
    CHECK(reads == 3 && ((TILE*)drawing.prim[3])->r0 == 64);
    p.fresh = 0;
    for (i = 0; i < 4; i++) { /* however often an enemy changes form, each has its own picture */
        p.clock.who[3]++;
        drawAgain(&p);
        CHECK(reads == 4 + i && ((TILE*)drawing.prim[3])->r0 == 64);
    }
    reads = 3;
    p.fresh = 8;
    /* A picture of the column's own size: each pixel as it is. */
    size = PC_TURN_PICTURE;
    memset(pixels, 0, sizeof pixels);
    pixels[2 * PC_TURN_PICTURE + 1] = 1;
    drawAgain(&p);
    t = drawing.prim[3];
    CHECK(reads == 4 && drawing.count == 18); /* five places, a run each */
    CHECK(t->x0 == 0x122 + 14 && t->y0 == 0x2C + 2 && t->w == 1 && t->h == 1 && t->r0 == 128 && !t->g0 && !t->b0);
    size = 0;
    empty = 1;
    reads = 0;
    for (i = 0; i < 7; i++) {
        drawAgain(&p);
        CHECK(reads == (i < 3 ? i + 1 : 3) && drawing.count == 13);
        p.fresh = 0;
    }

    /* Eight distinct enemies take all 2048 runs. Dimming the last costs no further primitives. */
    empty = 0;
    p.marked = 1 << 10;
    p.fresh = p.shown = sprites = 0x7F8;
    for (i = 3; i < SLOTS; i++) {
        p.clock.ready[i] = p.clock.speed[i] = 1;
        p.clock.after[i] = p.clock.low[i] = p.clock.high[i] = 100;
    }
    for (i = 0; i < 24 * 24; i++) pixels[i] = 1 + i % 3;
    drawAgain(&p);
    CHECK(reads == 4 && drawing.count == 3 + 8 * 258 && !drawing.unwidened);
    for (i = 0; i < 8; i++) {
        s32 at = 3 + i * 258;
        t = drawing.prim[at + 255];
        CHECK(t->x0 == 0x122 && t->y0 == 0x2C + i * 18 + 15 && t->w == 1 && t->h == 1);
    }
    t = drawing.prim[drawing.count - 2];
    CHECK(t->r0 == 155 && t->g0 == 155 && t->b0 == 155 && t->y0 + t->h <= 0xBC);
    return 0;
}

/* ---- the finer pictures ---- */

enum { FINE = PC_TURN_FINE };

static u32 seed = 0x2545F491;
static s32 roll(s32 n) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (s32)((seed >> 8) % (u32)n);
}

/* The rectangles painted in their order give the cells again. */
static void paint(const PcTurnFine* f, u16* out) {
    s32 i, x, y;

    memset(out, 0, FINE * FINE * sizeof *out);
    for (i = 0; i < f->count; i++) {
        u32 box = f->box[i];
        const u8* c = f->color[box >> 24];

        for (y = 0; y < (s32)(box >> 18 & 63); y++) {
            for (x = 0; x < (s32)(box >> 12 & 63); x++) {
                out[((box >> 6 & 63) + y) * FINE + (box & 63) + x] = 0x8000 | c[0] / 8 | c[1] / 8 << 5 | c[2] / 8 << 10;
            }
        }
    }
}

/* A dark ring, light inside, with a clear middle. */
static void ring(void) {
    s32 x, y;

    memset(cells, 0, sizeof cells);
    for (y = 10; y < 30; y++) {
        for (x = 8; x < 40; x++) {
            s32 rim = y < 13 || y >= 27 || x < 11 || x >= 37;

            if (y < 18 || y >= 22 || x < 20 || x >= 24) cells[y * FINE + x] = rim ? 0x8421 : 0x83FF;
        }
    }
    cells[12 * FINE + 9] = 0xFC00; /* one odd cell, on the side it looks to */
}

static int rectangles(void) {
    static PcTurnFine f;
    static u16 got[FINE * FINE];
    s32 i, n;

    memset(cells, 0, sizeof cells);
    f.count = 7;
    pcTurnFineMake(&f, cells);
    CHECK(f.count == 0);
    ring();
    pcTurnFineMake(&f, cells);
    paint(&f, got);
    CHECK(f.count > 0 && f.count < 12 && !memcmp(got, cells, sizeof got));
    /* Shades with noise in them: few enough, the ink as it was, the colours near. */
    for (n = 0; n < 40; n++) {
        s32 off = 0;

        for (i = 0; i < FINE * FINE; i++) {
            s32 x = i % FINE - 24, y = i / FINE - 24;
            s32 shade = 4 + (x + y + 48) / 5 + roll(3);

            cells[i] = x * x + y * y < 420 ? 0x8000 | shade | shade / 2 << 5 | roll(4) << 10 : 0;
        }
        pcTurnFineMake(&f, cells);
        paint(&f, got);
        CHECK(f.count > 40 && f.count <= PC_TURN_BOXES);
        for (i = 0; i < FINE * FINE; i++) {
            s32 step = (got[i] & 31) - (cells[i] & 31);

            CHECK(!got[i] == !cells[i]);
            off += step * step;
        }
        CHECK(off < 420 * 3 * 9);
    }
    for (i = 0; i < FINE * FINE; i++) cells[i] = roll(2) ? 0x8000 | roll(0x8000) : 0;
    pcTurnFineMake(&f, cells); /* no picture at all */
    CHECK(f.count == 0);
    return 0;
}

static const GtePrecise* cornerAt(const s16* at) {
    s32 i;

    for (i = 0; i < cornerCount; i++) {
        if (corners[i].at == at) return &corners[i].exact;
    }
    return NULL;
}

/* A finer picture's primitives from drawing.prim[at], the paper last, painted as they lie: the cells mirrored. */
static int checkFiner(s32 at, s32 count, s32 y, s32 sure) {
    static u16 got[FINE * FINE];
    s32 i, k, row, col;

    memset(got, 0, sizeof got);
    for (i = at + count - 1; i >= at; i--) {
        const POLY_F4* q = drawing.prim[i];
        const s16* xy[4] = {&q->x0, &q->x1, &q->x2, &q->x3};
        s32 cx[4], cy[4];

        CHECK(q->code == 0x28);
        for (k = 0; k < 4; k++) {
            const GtePrecise* c = cornerAt(xy[k]);
            double fx, fy;
            u32 word;

            memcpy(&word, xy[k], sizeof word);
            CHECK(c && c->valid && c->z == 4096 && c->word == word);
            CHECK(xy[k][0] <= c->x && xy[k][0] > c->x - 1 && xy[k][1] <= c->y && xy[k][1] > c->y - 1);
            fx = (c->x - 0x122) * 3, fy = (c->y - y) * 3;
            cx[k] = (s32)(fx + 0.5), cy[k] = (s32)(fy + 0.5);
            CHECK(fractions[i][(k & 1) * 2] == (unsigned)cx[k] % 3);
            CHECK(fractions[i][(k & 2) + 1] == (unsigned)cy[k] % 3);
            CHECK(fx - cx[k] < 1e-6 && cx[k] - fx < 1e-6 && fy - cy[k] < 1e-6 && cy[k] - fy < 1e-6);
        }
        CHECK(cx[0] == cx[2] && cx[1] == cx[3] && cx[0] < cx[1] && cy[0] == cy[1] && cy[2] == cy[3] && cy[0] < cy[2]);
        CHECK(cx[0] >= 3 && cx[1] <= 45 && cy[0] >= 3 && cy[2] <= 45);
        if (i == at + count - 1) { /* the paper hides the tiles below */
            CHECK(cx[0] == 3 && cx[1] == 45 && cy[0] == 3 && cy[2] == 45);
            CHECK(q->r0 == (sure ? 0xF8 : 0x7C) && q->g0 == q->r0 && q->b0 == q->r0);
            continue;
        }
        for (row = cy[0]; row < cy[2]; row++) {
            for (col = cx[0]; col < cx[1]; col++) {
                u16* cell = &got[row * FINE + FINE - 1 - col]; /* an estimate is half as bright */

                *cell = 0x8000 | q->r0 << !sure >> 3 | q->g0 << !sure >> 3 << 5 | q->b0 << !sure >> 3 << 10;
            }
        }
    }
    CHECK(!memcmp(got, cells, sizeof got));
    return 0;
}

static int finerPictures(void) {
    static DR_MODE after;
    static PcTurnPicture p;
    void* before[PC_TURN_BOXES];
    s32 plain, boxes, i, k;

    for (i = 0; i < SLOTS; i++) {
        p.clock.ready[i] = 0xFF;
        p.clock.order[i] = i;
        p.clock.speed[i] = 1;
    }
    p.limit = 8;
    p.shown = 0x18;
    p.after = &after;
    p.capture = capture;
    p.fresh = 0x18;
    p.highlightMode = &pulseMode;
    p.clock.forced = -1;
    p.clock.acting = 3;
    p.clock.ready[3] = 1, p.clock.after[3] = p.clock.low[3] = p.clock.high[3] = 100;
    p.clock.ready[4] = 0, p.clock.wait[4] = 10, p.clock.after[4] = 200; /* 3 4 and stop */
    sprites = 0x18;
    size = PC_TURN_PICTURE;
    memset(pixels, 0, sizeof pixels);
    pixels[2 * PC_TURN_PICTURE + 1] = 1;
    ring();
    pcWideView = 36;

    /* No enhanced copy, or one at the PlayStation's own size: as ever. */
    reads = finerAsked = 0;
    drawAgain(&p);
    plain = drawing.count;
    geometry = 1;
    drawAgain(&p);
    geometry = 0, scale = 4;
    drawAgain(&p);
    CHECK(!finerAsked && !drawing.finer && !cornerCount && drawing.count == plain && reads == 3);

    /* The first call brings both small pictures and one finer one, the next call the other. */
    geometry = 1;
    drawAgain(&p);
    CHECK(finerAsked == 0x18 && reads == 4 && drawing.finer > 5 && drawing.count == plain + drawing.finer);
    boxes = drawing.finer;
    CHECK(cornerCount == 4 * boxes && !drawing.unwidened && drawing.widened + boxes == drawing.count - 2); /* two modes */
    if (checkFiner(3, boxes, 0x2C, 1)) return 1;
    CHECK(((TILE*)drawing.prim[3 + boxes])->code == 0x60); /* on top of the tiles, below the pulse */
    p.fresh = cornerCount = 0;
    drawAgain(&p);
    CHECK(reads == 5 && drawing.finer == 2 * boxes);
    if (checkFiner(3, boxes, 0x2C, 1) || checkFiner(3 + boxes + 3, boxes, 0x2C + 18, 1)) return 1;
    memcpy(before, &drawing.prim[3], boxes * sizeof before[0]);
    drawAgain(&p);
    CHECK(reads == 5 && drawing.finer == 2 * boxes); /* once a battle */
    for (i = 0; i < 2 * boxes + 9; i++) { /* the picture still being drawn keeps its own */
        for (k = 0; k < boxes; k++) CHECK(i >= drawing.count || drawing.prim[i] != before[k]);
    }
    p.clock.wait[4] = 120, cornerCount = 0; /* now the first one's second turn, an estimate, comes before 4 */
    p.clock.high[3] = 130;
    drawAgain(&p);
    CHECK(drawing.finer == 3 * boxes);
    if (checkFiner(3 + boxes + 3, boxes, 0x2C + 18, 0)) return 1;

    /* Another enemy in the place: not the old one's picture. */
    p.clock.who[3]++;
    sprites = 0x10;
    drawAgain(&p);
    CHECK(reads == 5 && drawing.finer == boxes);
    sprites = 0x18;
    empty = 1;
    for (i = 0; i < 7; i++) drawAgain(&p);
    CHECK(reads == 5 + 4 && drawing.finer == boxes);
    empty = 0;
    p.clock.who[3]++;
    drawAgain(&p);
    CHECK(reads == 10 && drawing.finer == 3 * boxes);

    /* Too fine for its rectangles: the tiles stay. */
    for (i = 0; i < FINE * FINE; i++) cells[i] = roll(2) ? 0x8000 | roll(0x8000) : 0;
    p.clock.who[3]++;
    drawAgain(&p);
    CHECK(reads == 11 && drawing.finer == boxes);
    drawAgain(&p);
    CHECK(reads == 11 && drawing.finer == boxes);

    /* Before Select nothing is drawn, but the first picture after it has all of them. */
    ring();
    p.fresh = 0x18, p.hidden = 1;
    drawAgain(&p);
    p.fresh = 0;
    drawAgain(&p);
    CHECK(reads == 13 && !drawing.count);
    p.hidden = 0;
    drawAgain(&p);
    CHECK(reads == 13 && drawing.finer == 3 * boxes);

    scale = 1; /* back to the PlayStation's size */
    drawAgain(&p);
    CHECK(!drawing.finer && drawing.count == plain + 3);
    geometry = 0;
    return 0;
}

#endif

static int setting(const char* action, const char* file) {
    testSetEnv("XG_SETTINGS", file);
    testSetEnv("XG_TURN_ORDER", "");
    testSetEnv("XG_TURN_ORDER_COUNT", "");
    if (strcmp(action, "read") == 0) {
        CHECK(pcGameplayTurnOrderMode() == 2 && pcGameplayTurnOrderAlways());
        CHECK(pcGameplayTurnOrderCount() == 4 && pcGameplayTurnOrder() == 4);
        testSetEnv("XG_TURN_ORDER", "0");
        CHECK(!pcGameplayTurnOrder() && !pcGameplayTurnOrderAlways());
        testSetEnv("XG_TURN_ORDER", "1");
        CHECK(pcGameplayTurnOrder() == 4 && !pcGameplayTurnOrderAlways());
        testSetEnv("XG_TURN_ORDER_COUNT", "2");
        CHECK(pcGameplayTurnOrder() == 2);
        pcGameplaySetTurnOrderCount(7);
        CHECK(pcGameplayTurnOrder() == 7);
        pcGameplaySetTurnOrder(2);
        CHECK(pcGameplayTurnOrder() == 7 && pcGameplayTurnOrderAlways());
        return 0;
    }
    CHECK(strcmp(action, "write") == 0);
    CHECK(!pcGameplayTurnOrderMode() && !pcGameplayTurnOrder() && !pcGameplayTurnOrderAlways());
    CHECK(pcGameplayTurnOrderCount() == 8);
    testSetEnv("XG_TURN_ORDER", "3");
    CHECK(!pcGameplayTurnOrder() && !pcGameplayTurnOrderAlways());
    testSetEnv("XG_TURN_ORDER", "2");
    CHECK(pcGameplayTurnOrder() == 8 && pcGameplayTurnOrderAlways());
    for (int n = 0; n <= 9; n++) {
        char value[] = {(char)('0' + n), 0};
        testSetEnv("XG_TURN_ORDER_COUNT", value);
        CHECK(pcGameplayTurnOrder() == (n >= 1 && n <= 8 ? n : 8));
    }
    pcGameplaySetTurnOrder(1);
    CHECK(pcGameplayTurnOrder() == 8 && !pcGameplayTurnOrderAlways());
    for (int n = 3; n <= 8; n++) {
        pcGameplaySetTurnOrderCount(n);
        CHECK(settingsInt("turn_order_count", -1) == n && pcGameplayTurnOrder() == n);
    }
    pcGameplaySetTurnOrderCount(2);
    CHECK(settingsInt("turn_order_count", -1) == 8);
    settingsSetInt("turn_order_count", 1);
    CHECK(pcGameplayTurnOrder() == 8);
    settingsSetInt("turn_order_count", 9);
    CHECK(pcGameplayTurnOrder() == 8);
    pcGameplaySetTurnOrderCount(4);
    pcGameplaySetTurnOrder(0);
    CHECK(!pcGameplayTurnOrder() && pcGameplayTurnOrderCount() == 4);
    pcGameplaySetTurnOrder(3);
    CHECK(settingsInt("turn_order", -1) == 0 && !pcGameplayTurnOrder());
    settingsSetInt("turn_order", -1);
    CHECK(!pcGameplayTurnOrderMode() && !pcGameplayTurnOrder());
    pcGameplaySetTurnOrder(2);
    online = 1;
    CHECK(pcGameplayTurnOrderAlways() && !pcGameplayTurnOrder());
    online = 0;
    versus = PC_VERSUS_IN;
    CHECK(pcGameplayTurnOrderMode() == 2 && !pcGameplayTurnOrder());
    practice = 1;
    CHECK(pcGameplayTurnOrder() == 4);
    online = 1;
    CHECK(!pcGameplayTurnOrder());
    practice = online = 0;
    solo = 1;
    CHECK(pcGameplayTurnOrder() == 4);
    return 0;
}

static int hostPictures(void) {
    static DR_MODE after;
    static PcTurnPicture p;
    memset(&p, 0, sizeof p);
    for (s32 i = 0; i < SLOTS; i++) {
        p.clock.ready[i] = 0xFF;
        p.clock.order[i] = i;
        p.clock.speed[i] = 1;
    }
    p.clock.forced = -1;
    p.clock.acting = 3;
    p.clock.ready[3] = 1;
    p.clock.after[3] = p.clock.low[3] = p.clock.high[3] = 100;
    p.clock.who[3] = 5;
    memset(pixels, 0, sizeof pixels);
    memset(cells, 0, sizeof cells);
    palette[1] = 0x001F; /* bright red */
    pixels[8 * 16 + 8] = 1;
    for (s32 y = 12; y < 36; y++)
        for (s32 x = 12; x < 36; x++)
            cells[y * PC_TURN_FINE + x] = 0x8000 | 0x001F;
    sprites = 1 << 3;
    empty = 0;
    size = PC_TURN_PICTURE;
    p.shown = 1 << 3;
    p.fresh = 1 << 3;
    p.limit = 8;
    p.after = &after;
    p.highlightMode = &pulseMode;
    p.capture = capture;
    geometry = 1;
    scale = 4;
    prePortraitOn = 1;
    drawAgain(&p);
    CHECK(drawing.hosts == 1 && drawing.finer == 0 && drawing.hostClass == PC_TEX_BATTLE_PORTRAIT &&
          drawing.hostScale == 3 && drawing.skipped > 0 && drawing.hostRgba != NULL);
    /* Outer 1px dark rim (0x10) and interior white paper (0xF8) present. */
    CHECK(drawing.hostRgba[0] == 0x10 && drawing.hostRgba[3] == 0xFF);
    /* Targeting dims the enemy artwork as well as its paper. The portrait
     * returns to its original level even while the target stays selected. */
    p.fresh = 0;
    p.marked = 1 << 3;
    now = 0xfffffff8u;
    drawAgain(&p);
    CHECK(drawing.hosts == 1 && drawing.hostRgba[(24 * 48 + 24) * 4] == 155);
    CHECK(drawing.hostRgba[(24 * 48 + 24) * 4 + 1] == 0 && drawing.hostRgba[0] == 0x10);
    now += 16;
    drawAgain(&p);
    CHECK(drawing.hostRgba[(24 * 48 + 24) * 4] == 0xF8);
    p.marked = 0;
    /* Without finer geometry, falls back cleanly to scale 1 host portrait. */
    p.fresh = 0;
    geometry = 0;
    drawAgain(&p);
    CHECK(drawing.hosts == 1 && drawing.hostScale == 1 && drawing.hostClass == PC_TEX_BATTLE_PORTRAIT &&
          drawing.skipped > 0);
    p.marked = 1 << 3;
    drawAgain(&p);
    CHECK(drawing.hostRgba[(8 * 16 + 7) * 4] == 155 && drawing.hostRgba[(8 * 16 + 7) * 4 + 1] == 0);
    now += 16;
    drawAgain(&p);
    CHECK(drawing.hostRgba[(8 * 16 + 7) * 4] == 0xF8);
    prePortraitOn = 0;
    geometry = 0;
    scale = 1;
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3) {
        if (setting(argv[1], argv[2])) return 1;
    }
#ifndef _WIN32
    else if (logLine() || column() || pictures() || rectangles() || finerPictures() || hostPictures()) return 1;
#endif
    printf("turnordertest: %d checks passed\n", checks);
    return 0;
}
