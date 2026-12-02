/*
 * The field's transition strips and fade grid in the wide picture: the
 * pieces the transitions of src/field/f_800A55B8.c add on the PC, moved out
 * of that matched file. The state they keep (wideGridColors, the effect's
 * flags, the strips' capture) is defined there still (field/screen_effects.h),
 * and the game's strips and grid come in as arguments (their types are that
 * file's).
 */
#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "field/screen_effects.h"
#include "gte_pc.h"
#include "pc_interpolation.h"
#include "battle/pc_wide_fx.h" /* GTE work without libgte's safe points */
#include "pc_game.h"

void fadeTransitionGridCorner(POLY_GT4* p, s32 corner, s32 radius, s16* color);
extern s32 transitionFadeGridRadius; /* fade grid radius */
/* Noah: pCurrentFieldRenderingContext */
extern sFieldRenderContext* pCurrentFieldRenderingContext;
/* Noah: g_frameOddOrEven */
extern s32 g_frameOddOrEven;

/*
 * The wide picture (include/pc_wide.h). The transition strips and the fade
 * grid draw a capture of the screen at (0x2C0, 0x100); when that capture was
 * made from a wide frame it has margins, and the wide picture gets the same
 * effect over them: extra pieces only it draws, laid out as the game lays
 * its own (strips: from vertices further out through the same GTE matrix;
 * grid: more rows/columns, faded by the same rule), textured from the
 * capture's margins (pcWidePrimTex2D). The game's own pieces are marked as
 * handled. A capture made from a picture with no wide version has black
 * margins, and the pieces show them. The extra pieces are projected with the
 * GTE macros (pcWideRotAverage4), not libgte: each libgte call is a safe point
 * that moves the stepped clock on, so the game's timing would change.
 */
#define WIDE_CAPTURE_X 0x2C0
#define WIDE_CAPTURE_Y 0x100

/* Whether the capture has margins for the wide picture's current width. */
s32 pcFieldWideCaptureReady(void) {
    s32 top, bottom;
    return (pcWideView != 0 || pcVerticalCull != 0) &&
           pcWideCaptureLines(WIDE_CAPTURE_X, WIDE_CAPTURE_Y, &top, &bottom) &&
           pcWideCaptureMargin(WIDE_CAPTURE_X, WIDE_CAPTURE_Y) >= pcWideView;
}

/* An effect frame: returns whether to draw its wide pieces. */
static s32 wideEffectFrame(void) {
    RECT capture;

    wideEffectDrawn = 1;
    if ((pcWideView != 0 || pcVerticalCull != 0) && !pcFieldWideCaptureReady()) {
        /* Captured while the picture was not wide (a movie's last frame), or
         * the strips' LoadImages replaced the wide copy: one from VRAM, with
         * black margins. */
        setRECT(&capture, WIDE_CAPTURE_X, WIDE_CAPTURE_Y, 0x140, 0xE0);
        pcWideCaptureVram(&capture);
    }
    pcWideCaptureZoom(WIDE_CAPTURE_X, WIDE_CAPTURE_Y);
    if (!wideEffectBlocked && (pcWideView != 0 || pcVerticalCull != 0) && !pcFieldWideCaptureReady()) {
        wideEffectBlocked = 1;
        pcWideBlock(PC_WIDE_BLOCK_EFFECT, 1);
    }
    return !wideEffectBlocked && (pcWideView != 0 || pcVerticalCull != 0);
}

/* The strips and the grid are gone. */
void pcFieldWideEffectDone(void) {
    if (wideEffectBlocked) {
        wideEffectBlocked = 0;
        pcWideBlock(PC_WIDE_BLOCK_EFFECT, 0);
    }
}

/* Each frame's start (clearFieldOrderingTable): a frame without the strips or
 * the grid ends the effect (every loop that shows them, here and in bootField,
 * draws them each frame). */
void pcFieldWideFrameStart(void) {
    if (!wideEffectDrawn) {
        pcFieldWideEffectDone();
    }
    wideEffectDrawn = 0;
}

/* The strips' margin pieces, linked before them (drawn after them, under the
 * same draw mode). transform: the strips are placed by the GTE (scale or
 * rotation set) rather than at their rest positions. strips: the game's
 * (fieldTransitionStrips.mC8_polys), owner: fieldTransitionStrips. */
void pcFieldWideTransitionStrips(s32 transform, POLY_FT4 (*strips)[2], const void* owner) {
    GteState gte;
    POLY_FT4* src;
    POLY_FT4* q;
    SVECTOR v[4];
    s32 m = pcWideView;
    s32 side;
    s32 k;
    s32 x0;
    s32 x1;
    s32 flag;
    s32 i;

    if (!wideEffectFrame()) {
        return;
    }
    for (i = 0; i < 5; i++) {
        pcWidePrim(&strips[i][g_frameOddOrEven], 0, PC_WIDE_HANDLED);
    }
    src = &strips[0][g_frameOddOrEven];
    gteSave(&gte);
    for (side = 0; side < 2; side++) {
        for (k = 0;; k++) {
            /* 64 pixels at most, the width of the game's own strips. */
            x0 = side == 0 ? -m + k * 64 : 0x140 + k * 64;
            x1 = x0 + 64;
            if (side == 0 ? x0 >= 0 : x0 >= 0x140 + m) {
                break;
            }
            if (side == 0 ? x1 > 0 : x1 > 0x140 + m) {
                x1 = side == 0 ? 0 : 0x140 + m;
            }
            q = pcWideAlloc(sizeof(POLY_FT4));
            if (q == NULL) {
                break;
            }
            *q = *src;
            if (transform) {
                /* Screen x = 160 + 2 * vertex x at rest (setupScreenTransitionPoly). */
                setVector(&v[0], (x0 - 0xA0) / 2, -0x38, 0);
                setVector(&v[1], (x1 - 0xA0) / 2, -0x38, 0);
                setVector(&v[2], (x0 - 0xA0) / 2, 0x38, 0);
                setVector(&v[3], (x1 - 0xA0) / 2, 0x38, 0);
                pcWideRotAverage4(&v[0], &v[1], &v[2], &v[3], &q->x0, &q->x1, &q->x2, &q->x3, &flag);
            } else {
                setXYWH(q, x0, 0, x1 - x0, 0xDF);
            }
            setUVWH(q, 0, 0, x1 - x0, 0xDF);
            addPrim(pCurrentFieldRenderingContext->m80D4_uiOT, q);
            pcWidePrimTex(q, 0, PC_WIDE_ONLY | PC_WIDE_HANDLED, x0);
            pcInterpolationTransitionPrim(owner, 16 + side * 32 + k, q);
        }
    }
    /* Keep the original strips untouched; separate pieces carry the extra
     * captured rows through the same scale/rotation and colour. */
    {
        s32 top, bottom, y0, y1, x;
        pcWideCaptureLines(WIDE_CAPTURE_X, WIDE_CAPTURE_Y, &top, &bottom);
        for (side = 0; side < 2; side++) {
            y0 = side == 0 ? -top : (transform ? 224 : 223);
            y1 = side == 0 ? 0 : 224 + bottom;
            if (y1 <= y0) continue;
            for (x = -m; x < 320 + m; x += 64) {
                x1 = x + 64;
                if (x1 > 320 + m) x1 = 320 + m;
                q = pcWideAlloc(sizeof(POLY_FT4));
                if (q == NULL) break;
                *q = *src;
                if (transform) {
                    /* The piece below reaches one vertex step (two lines)
                     * further down with the same texels: the zoom's first
                     * step puts the strips' lower edge at 223, a line above
                     * its place at rest, and a piece ending with the lines
                     * left the picture's last line black for that step. */
                    s32 vy1 = (y1 - 112) / 2 + side;
                    setVector(&v[0], (x - 160) / 2, (y0 - 112) / 2, 0);
                    setVector(&v[1], (x1 - 160) / 2, (y0 - 112) / 2, 0);
                    setVector(&v[2], (x - 160) / 2, vy1, 0);
                    setVector(&v[3], (x1 - 160) / 2, vy1, 0);
                    pcWideRotAverage4(&v[0], &v[1], &v[2], &v[3], &q->x0, &q->x1, &q->x2, &q->x3, &flag);
                } else {
                    setXYWH(q, x, y0, x1 - x, y1 - y0);
                }
                setUVWH(q, 0, 0, x1 - x, y1 - y0);
                addPrim(pCurrentFieldRenderingContext->m80D4_uiOT, q);
                pcWidePrimTex2D(q, 0, PC_WIDE_ONLY | PC_WIDE_HANDLED, x, y0);
                pcInterpolationTransitionPrim(owner, 128 + side * 64 + (x+m)/64, q);
            }
        }
    }
    gteLoad(&gte);
}

/* The strips' capture kept across setVramStripSemiTransBit's LoadImages,
 * which replace its wide copy (wideStripsBuf): read before them, loaded back
 * after with the mask bit set on every texel as they set it on the 4:3 part. */
void pcFieldWideStripsSave(void) {
    RECT r;

    setRECT(&r, WIDE_CAPTURE_X, WIDE_CAPTURE_Y, 0x140, 0xE0);
    wideStripsSaved = pcWideCaptureReadFrame(&r, wideStripsBuf, sizeof(wideStripsBuf) / sizeof(u16),
                                               &wideStripsMargin, &wideStripsTop, &wideStripsBottom);
}

void pcFieldWideStripsRestore(void) {
    RECT r;
    s32 n = (0x140 + 2 * wideStripsMargin) * (0xE0 + wideStripsTop + wideStripsBottom);
    s32 i;

    if (!wideStripsSaved || wideStripsMargin != pcWideView) {
        return;
    }
    for (i = 0; i < n; i++) {
        wideStripsBuf[i] |= 0x8000;
    }
    setRECT(&r, WIDE_CAPTURE_X, WIDE_CAPTURE_Y, 0x140, 0xE0);
    pcWideCaptureLoadFrame(&r, wideStripsBuf, wideStripsMargin, wideStripsTop, wideStripsBottom, pcWideView != 0 && pcWideShifts());
}

/* The fade grid's extra rows/columns, linked before its quads. grid: the
 * game's quads (transitionFadeGrid->m0_polys), owner: transitionFadeGrid. */
void pcFieldWideFadeGrid(POLY_GT4 (*grid)[14 * 20], const void* owner) {
    GteState gte;
    POLY_GT4* q;
    s32 n = (pcWideView + 15) / 16;
    s32 i;
    s32 c;
    s32 j;

    if (!wideEffectFrame()) {
        return;
    }
    for (i = 0; i < 14 * 20; i++) {
        pcWidePrim(&grid[g_frameOddOrEven][i], 0, PC_WIDE_HANDLED);
    }
    if (n > WIDE_GRID_COLS) {
        n = WIDE_GRID_COLS;
    }
    gteSave(&gte);
    for (i = pcVerticalCull ? -1 : 0; i < (pcVerticalCull ? 15 : 14); i++) {
        for (j = -n; j < 20 + n; j++) {
            if (i >= 0 && i < 14 && j >= 0 && j < 20) continue;
            c = j + WIDE_GRID_COLS;
            q = pcWideAlloc(sizeof(POLY_GT4));
            if (q == NULL) break;
            *q = grid[g_frameOddOrEven][0];
            setXYWH(q, j * 16, i * 16, 16, 16);
            setUVWH(q, 0, 0, 16, 16);
            setRGB0(q, wideGridColors[0][i+1][c], wideGridColors[0][i+1][c], wideGridColors[0][i+1][c]);
            setRGB1(q, wideGridColors[1][i+1][c], wideGridColors[1][i+1][c], wideGridColors[1][i+1][c]);
            setRGB2(q, wideGridColors[2][i+1][c], wideGridColors[2][i+1][c], wideGridColors[2][i+1][c]);
            setRGB3(q, wideGridColors[3][i+1][c], wideGridColors[3][i+1][c], wideGridColors[3][i+1][c]);
            fadeTransitionGridCorner(q, 0, transitionFadeGridRadius, &wideGridColors[0][i+1][c]);
            fadeTransitionGridCorner(q, 1, transitionFadeGridRadius, &wideGridColors[1][i+1][c]);
            fadeTransitionGridCorner(q, 2, transitionFadeGridRadius, &wideGridColors[2][i+1][c]);
            fadeTransitionGridCorner(q, 3, transitionFadeGridRadius, &wideGridColors[3][i+1][c]);
            addPrim(pCurrentFieldRenderingContext->m80D4_uiOT, q);
            pcWidePrimTex2D(q, 0, PC_WIDE_ONLY | PC_WIDE_HANDLED, j * 16, i * 16);
            pcInterpolationTransitionPrim(owner, 512 + (i+1)*(20+2*WIDE_GRID_COLS)+c, q);
        }
    }
    gteLoad(&gte);
}
