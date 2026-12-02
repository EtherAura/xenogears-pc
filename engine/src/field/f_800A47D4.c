#include "common.h"
#include "pc_retail_heap.h"
#include "psyq.h"
#include "pc_gameplay.h"
#include "main/memory.h"
#include "field/field.h"
#include "field/screen_effects.h"

void SetPolyFT4(void* p);
#include "pc_interpolation.h"
#include "pc_game.h"

/* LIBGPU primitive macros (not in psyq.h yet) */
#define setRGB0(p, _r0, _g0, _b0) ((p)->r0 = (_r0), (p)->g0 = (_g0), (p)->b0 = (_b0))
#define setXYWH(p, _x0, _y0, _w, _h)                                          \
    ((p)->x0 = (_x0), (p)->y0 = (_y0), (p)->x1 = (_x0) + (_w), (p)->y1 = (_y0), \
     (p)->x2 = (_x0), (p)->y2 = (_y0) + (_h), (p)->x3 = (_x0) + (_w), (p)->y3 = (_y0) + (_h))
#define setUVWH(p, _u0, _v0, _w, _h)                                          \
    ((p)->u0 = (_u0), (p)->v0 = (_v0), (p)->u1 = (_u0) + (_w), (p)->v1 = (_v0), \
     (p)->u2 = (_u0), (p)->v2 = (_v0) + (_h), (p)->u3 = (_u0) + (_w), (p)->v3 = (_v0) + (_h))
void SetDrawMove(DR_MOVE* p, RECT* rect, s32 x, s32 y);

/* Noah: screenDistrotionAllocated (field .data) */
extern s32 screenDistrotionAllocated;

void setScreenDistortionParams(s32 a, s32 b, s32 c, s32 d, s32 e, s32 f, s32 frames);

void freeScreenDistortion(void) {
    fieldScreenEffects.m0_screenDistortionRunning = 0;
    if (screenDistrotionAllocated != 0) {
        freeHeap(fieldScreenEffects.m3C_drawMove[0]);
        freeHeap(fieldScreenEffects.m3C_drawMove[1]);
        freeHeap(fieldScreenEffects.m44_polys[0]);
        freeHeap(fieldScreenEffects.m44_polys[1]);
        screenDistrotionAllocated = 0;
    }
}

/* DR_MOVE source origins for the 15 64x16 strips copied to (0x3C0, i*16):
 * {x, y} pairs; only setupScreenDistortion reads it. Flat u16[30] indexed [i * 2]:
 * as u16[15][2] (or a struct array) GCC does not strength-reduce the x
 * column into its own pointer as retail does. */
extern u16 screenDistortionStripOrigins[30];

void setupScreenDistortion(s32 noParams) {
    s32 i;
    s32 j;
    RECT rect;

    fieldScreenEffects.m0_screenDistortionRunning = 1;
    if (screenDistrotionAllocated == 0) {
        fieldScreenEffects.m3C_drawMove[0] = allocateHeap(PC_HEAP_OF(DR_MOVE, PC_HEAP_SIZED(16 * sizeof(DR_MOVE), 16 * 0x18)), 0);
        fieldScreenEffects.m3C_drawMove[1] = allocateHeap(PC_HEAP_OF(DR_MOVE, PC_HEAP_SIZED(16 * sizeof(DR_MOVE), 16 * 0x18)), 0);
        fieldScreenEffects.m44_polys[0] = allocateHeap(PC_HEAP_OF(POLY_FT4, PC_HEAP_SIZED(360 * sizeof(POLY_FT4), 360 * 0x28)), 0);
        fieldScreenEffects.m44_polys[1] = allocateHeap(PC_HEAP_OF(POLY_FT4, PC_HEAP_SIZED(360 * sizeof(POLY_FT4), 360 * 0x28)), 0);
        screenDistrotionAllocated = 1;
        for (i = 0; i < 17; i++) {
            for (j = 0; j < 20; j++) {
                POLY_FT4* p = &fieldScreenEffects.m44_polys[0][j + i * 20];
                POLY_FT4* p2 = &fieldScreenEffects.m44_polys[1][j + i * 20];

                SetPolyFT4(p);
                SetSemiTrans(p, 0);
                setRGB0(p, 0x80, 0x80, 0x80);
                setXYWH(p, j << 4, i << 4, 0x10, 0x10);
                if (i >= 14) {
                    /* rows 14-16 sample the 64x16 strips DR_MOVEd to x 0x3C0;
                     * v2/v3 are written as a + (b + 16): (a + b) + 16 lets
                     * combine fold both shifts into one */
                    p->u0 = (j << 4) & 0x3F;
                    p->v0 = ((j >> 2) << 4) + (i - 14) * 0x50;
                    p->u1 = ((j << 4) & 0x3F) + 0x10;
                    p->v1 = ((j >> 2) << 4) + (i - 14) * 0x50;
                    p->u2 = (j << 4) & 0x3F;
                    p->v2 = ((j >> 2) << 4) + ((i - 14) * 0x50 + 0x10);
                    p->u3 = ((j << 4) & 0x3F) + 0x10;
                    p->v3 = ((j >> 2) << 4) + ((i - 14) * 0x50 + 0x10);
                    p->tpage = GetTPage(2, 0, 0x3C0, 0);
                    *p2 = *p;
                } else {
                    setUVWH(p, (j << 4) & 0x3F, i << 4, 0x10, 0x10);
                    p->tpage = GetTPage(2, 0, (j << 4) & 0xFFC0, 0);
                    *p2 = *p;
                    p2->tpage = GetTPage(2, 0, (j << 4) & 0xFFC0, 0x100);
                }
            }
        }
        rect.y = 0x20;
        rect.w = 0x140;
        rect.x = 0;
        rect.h = 0xC0;
        SetDrawMove(fieldScreenEffects.m3C_drawMove[0], &rect, 0, 0);
        rect.y = 0x120;
        SetDrawMove(fieldScreenEffects.m3C_drawMove[1], &rect, 0, 0x100);
        rect.w = 0x40;
        rect.h = 0x10;
        for (i = 0; i < 15; i++) {
            rect.x = screenDistortionStripOrigins[i * 2];
            rect.y = screenDistortionStripOrigins[i * 2 + 1];
            SetDrawMove(&fieldScreenEffects.m3C_drawMove[0][i + 1], &rect, 0x3C0, i << 4);
            rect.y = screenDistortionStripOrigins[i * 2 + 1] + 0x100;
            SetDrawMove(&fieldScreenEffects.m3C_drawMove[1][i + 1], &rect, 0x3C0, i << 4);
        }
    }
    if (noParams == 0) {
        s32 a = getImmediateOrVariableUnsigned(1);
        s32 b = getImmediateOrVariableUnsigned(3);
        s32 c = getImmediateOrVariableUnsigned(5);
        s32 d = getImmediateOrVariableUnsigned(7);
        s32 e = getImmediateOrVariableUnsigned(9);
        s32 f = getImmediateOrVariableUnsigned(0xB);
        s32 g = getImmediateOrVariableUnsigned(0xD);

        setScreenDistortionParams(a, b, c, d, e, f, g);
    }
    fieldScreenEffects.m2_screenDistortionFadeOut = 0;
}

/* Noah: setScreenDistortionParams: step each parameter from its current
 * value towards the target (16.16) over `frames` frames */
void setScreenDistortionParams(s32 a, s32 b, s32 c, s32 d, s32 e, s32 f, s32 frames) {
    if (frames == 0) {
        frames = 1;
    }
    fieldScreenEffects.m4_distortionParamDivider = frames;
    fieldScreenEffects.m20_distortionParam[0] = ((a << 16) - fieldScreenEffects.m8_distortionParamDiff[0]) / frames;
    fieldScreenEffects.m20_distortionParam[1] = ((b << 16) - fieldScreenEffects.m8_distortionParamDiff[1]) / frames;
    fieldScreenEffects.m20_distortionParam[2] = ((c << 16) - fieldScreenEffects.m8_distortionParamDiff[2]) / frames;
    fieldScreenEffects.m20_distortionParam[3] = ((d << 16) - fieldScreenEffects.m8_distortionParamDiff[3]) / frames;
    fieldScreenEffects.m20_distortionParam[4] = ((e << 16) - fieldScreenEffects.m8_distortionParamDiff[4]) / frames;
    fieldScreenEffects.m20_distortionParam[5] = ((f << 16) - fieldScreenEffects.m8_distortionParamDiff[5]) / frames;
}

/* 0xC0-byte primitive block per frame buffer, linked after the strips: it
 * is gDialogDrModes[buffer][3] (rows of 16 DR_MODEs), which the PC aliases
 * (port/src/game/field/bss.c), so there it takes that row's stride. */
typedef struct {
    DR_MODE m0_modes[16];
} Unk800B1E18;

/* Noah: pCurrentFieldRenderingContext */
extern sFieldRenderContext* pCurrentFieldRenderingContext;
/* Noah: g_frameOddOrEven */
extern s32 g_frameOddOrEven;
extern Unk800B1E18 D_800B1E18[2] PORT_ALIAS;
/* main: cosine lookup (4096 = 360 degrees) */
s32 getAngleSin(s32 angle);

#define POLYS fieldScreenEffects.m44_polys[g_frameOddOrEven]

/* The wide picture's distortion (port/src/game/field/wide_distort.c): this
 * frame's layout, defined here as before (field/screen_effects.h). */
s32 wideReady;   /* this frame's distortion has its wide version */
s32 wideMargins; /* ... with margins (pcWideView) */
s32 wideTop;     /* expanded rows above the frame buffer */
s32 wideBottom;  /* ... and below it */
s32 wideOrigin;  /* the bands' copy: frame x of its first piece (a tile edge at or left of -M) */
s32 widePiece;   /* ... each piece's width (a whole number of tiles) */

/* Noah: updateAndRenderScreenDistortion: advance the parameters, then warp
 * the 20x17 grid of 16x16 FT4 tiles with two cosine waves and link it (plus
 * the DR_MOVEs that snapshot the frame into VRAM) into OT[1] */
s32 pcFieldSplit(s32 d); /* f_80072140.c */
void updateAndRenderScreenDistortion(void) {
    s32 row;
    s32 j;
    s32 angleX;
    s32 angleY;
    s32 dx;
    s32 dy;
    s32 ampX;
    s32 ampY;
    s32 stepX;
    s32 stepY;
    POLY_FT4* p;

    if (fieldScreenEffects.m0_screenDistortionRunning == 0) {
        return;
    }
    if (fieldScreenEffects.m2_screenDistortionFadeOut == 0) {
        if (fieldScreenEffects.m4_distortionParamDivider <= 0) {
            goto render;
        }
    update:
        if (!pcFieldOffTick()) { /* Enhanced phase 3: the wave parameters step at the native cadence */
            fieldScreenEffects.m8_distortionParamDiff[0] += fieldScreenEffects.m20_distortionParam[0];
            fieldScreenEffects.m8_distortionParamDiff[1] += fieldScreenEffects.m20_distortionParam[1];
            fieldScreenEffects.m8_distortionParamDiff[2] += fieldScreenEffects.m20_distortionParam[2];
            fieldScreenEffects.m8_distortionParamDiff[3] += fieldScreenEffects.m20_distortionParam[3];
            fieldScreenEffects.m8_distortionParamDiff[4] += fieldScreenEffects.m20_distortionParam[4];
            fieldScreenEffects.m8_distortionParamDiff[5] += fieldScreenEffects.m20_distortionParam[5];
            fieldScreenEffects.m4_distortionParamDivider--;
        }
    } else {
        if (fieldScreenEffects.m4_distortionParamDivider > 0) {
            goto update;
        }
        fieldScreenEffects.m8_distortionParamDiff[5] = 0;
        fieldScreenEffects.m8_distortionParamDiff[4] = 0;
        fieldScreenEffects.m8_distortionParamDiff[3] = 0;
        fieldScreenEffects.m8_distortionParamDiff[2] = 0;
        fieldScreenEffects.m8_distortionParamDiff[1] = 0;
        fieldScreenEffects.m8_distortionParamDiff[0] = 0;
        fieldScreenEffects.m0_screenDistortionRunning = 0;
    }
render:
    /* m38 must be touched first: CSE bases the block's other addresses on
     * it, and retail keeps exactly that one in a register */
    /* (Enhanced, xg-hbc.19.3: at 60 Hz each frame takes its part of the native frame's phase step,
     * pcFieldSplit; the wave ran twice as fast) */
    fieldScreenEffects.m38_phaseX += (s16)pcFieldSplit((s16)(fieldScreenEffects.m8_distortionParamDiff[4] >> 16));
    fieldScreenEffects.m3A_phaseY += (s16)pcFieldSplit((s16)(fieldScreenEffects.m8_distortionParamDiff[5] >> 16));
    ampX = (s16)(fieldScreenEffects.m8_distortionParamDiff[0] >> 16);
    ampY = (s16)(fieldScreenEffects.m8_distortionParamDiff[1] >> 16);
    stepX = (s16)(fieldScreenEffects.m8_distortionParamDiff[2] >> 16);
    stepY = (s16)(fieldScreenEffects.m8_distortionParamDiff[3] >> 16);
    angleY = fieldScreenEffects.m3A_phaseY + stepY * 11;
    pcFieldPicAdd(PC_FIELD_PIC_DISTORT, fieldScreenEffects.m38_phaseX); /* Enhanced oracle: the wave as drawn */
    pcFieldPicAdd(PC_FIELD_PIC_DISTORT, fieldScreenEffects.m3A_phaseY);
    pcFieldPicAdd(PC_FIELD_PIC_DISTORT, ampX | ampY << 16);
    pcFieldPicAdd(PC_FIELD_PIC_DISTORT, stepX | stepY << 16);

    for (row = 14; row < 17; row++) {
        dy = (getAngleSin(angleY) * ampY) >> 12;
        angleY += stepY;
        angleX = fieldScreenEffects.m38_phaseX;
        for (j = 0; j < 20; j++) {
            dx = (getAngleSin(angleX) * ampX) >> 12;
            angleX += stepX;
            p = &POLYS[row * 20 + j];
            /* the special cases re-index with row * 20 + j: CSE substitutes
             * the tested constant (j == 19, row == 16, ...), as retail does */
            if (j != 0) {
                p->x0 = p->x2 = p[-1].x1 = p[-1].x3 = (j << 4) + dx;
                if (j == 19) {
                    POLYS[row * 20 + j].x1 = POLYS[row * 20 + j].x3 = dx + 0x140;
                }
            } else {
                POLYS[row * 20 + j].x0 = POLYS[row * 20 + j].x2 = 0;
            }
            POLYS[row * 20 + j].y0 = POLYS[row * 20 + j].y1 = POLYS[row * 20 + j - 20].y2 =
                POLYS[row * 20 + j - 20].y3 = (row << 4) + dy - 0x30;
            if (row == 16) {
                POLYS[row * 20 + j].y2 = POLYS[row * 20 + j].y3 = 0xE0;
            }
            {
                pcInterpolationKeyType(&fieldScreenEffects, fieldScreenEffects.m44_polys[0], row*20+j, p, PC_INTERP_WAVE);
                s32 strip = (row - 14) * 5 + (j >> 2);
                pcInterpolationCapturePrim(p, PC_INTERP_CAPTURE_SAMPLE | (row == 14 && j == 0 ? PC_INTERP_CAPTURE_END : 0),
                    screenDistortionStripOrigins[strip * 2] + ((j & 3) << 4) - p->u0,
                    screenDistortionStripOrigins[strip * 2 + 1] - p->v0);
            }
            addPrim(&pCurrentFieldRenderingContext->mCC_OT[1], p);
        }
    }

    /* drawn after the DR_MOVE (include/pc_wide.h) */
    if (pcFieldWideDistortBegin()) {
        pcFieldWideDistortBottom();
    }
    PC_ONLY(pcInterpolationCapturePrim(fieldScreenEffects.m3C_drawMove[g_frameOddOrEven], PC_INTERP_CAPTURE_MOVE, 0, 0));
    addPrim(&pCurrentFieldRenderingContext->mCC_OT[1], fieldScreenEffects.m3C_drawMove[g_frameOddOrEven]);

    angleY = fieldScreenEffects.m3A_phaseY;
    for (row = 0; row < 14; row++) {
        dy = (getAngleSin(angleY) * ampY) >> 12;
        angleY += stepY;
        angleX = fieldScreenEffects.m38_phaseX;
        for (j = 0; j < 20; j++) {
            dx = (getAngleSin(angleX) * ampX) >> 12;
            angleX += stepX;
            p = &POLYS[row * 20 + j];
            if (row != 0) {
                if (row == 13) {
                    POLYS[row * 20 + j - 20].y2 = POLYS[row * 20 + j - 20].y3 = POLYS[row * 20 + j].y0 =
                        POLYS[row * 20 + j].y1 = dy + 0xF0;
                    dy = (getAngleSin(angleY) * ampY) >> 12;
                    POLYS[row * 20 + j].y2 = POLYS[row * 20 + j].y3 = dy + 0xF0;
                } else {
                    p->y0 = p->y1 = p[-20].y2 = p[-20].y3 = (row << 4) + 0x20 + dy;
                }
            } else {
                POLYS[row * 20 + j].y0 = POLYS[row * 20 + j].y1 = 0x20;
            }
            if (j != 0) {
                POLYS[row * 20 + j].x0 = POLYS[row * 20 + j].x2 = POLYS[row * 20 + j - 1].x1 =
                    POLYS[row * 20 + j - 1].x3 = (j << 4) + dx;
                if (j == 19) {
                    POLYS[row * 20 + j].x1 = POLYS[row * 20 + j].x3 = 0x140;
                }
            } else {
                POLYS[row * 20 + j].x0 = POLYS[row * 20 + j].x2 = 0;
            }
            pcInterpolationKeyType(&fieldScreenEffects, fieldScreenEffects.m44_polys[0], row*20+j, p, PC_INTERP_WAVE);
            pcInterpolationCapturePrim(p, PC_INTERP_CAPTURE_BODY, ((j << 4) & ~63), 0);
            addPrim(&pCurrentFieldRenderingContext->mCC_OT[1], p);
        }
    }

    if (wideReady) {
        pcFieldWideDistortTop(); /* drawn before the DR_MOVE, after the stash */
    }
    for (row = 0; row < 15; row++) {
        PC_ONLY(pcInterpolationCapturePrim(&fieldScreenEffects.m3C_drawMove[g_frameOddOrEven][row + 1], row == 14 ? PC_INTERP_CAPTURE_FREEZE : PC_INTERP_CAPTURE_SKIP, 0, 0));
        addPrim(&pCurrentFieldRenderingContext->mCC_OT[1], &fieldScreenEffects.m3C_drawMove[g_frameOddOrEven][row + 1]);
    }
    if (wideReady) {
        pcFieldWideDistortStash(); /* drawn first */
    }
    PC_ONLY(pcInterpolationCapturePrim(&D_800B1E18[g_frameOddOrEven], PC_INTERP_CAPTURE_BEGIN, 0, 0));
    addPrim(&pCurrentFieldRenderingContext->mCC_OT[1], &D_800B1E18[g_frameOddOrEven]);
}
