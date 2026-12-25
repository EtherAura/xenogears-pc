/*
 * Backgrounds in the wide picture: the panorama past the 4:3 edges, the sky
 * above the PS1's top row, a captured backdrop's margins and the title's zoom, which
 * computeBackgroundPoly (src/main/background_render.c) adds on the PC, moved
 * out of that matched file.
 */
#include "common.h"
#include "psyq.h"
#include "gte.h"

/* libgpu.h macros (not yet in psyq.h), as background_render.c has them */
#define setXY4(p, _x0, _y0, _x1, _y1, _x2, _y2, _x3, _y3) \
    (p)->x0 = (_x0), (p)->y0 = (_y0), (p)->x1 = (_x1), (p)->y1 = (_y1), (p)->x2 = (_x2), (p)->y2 = (_y2), \
    (p)->x3 = (_x3), (p)->y3 = (_y3)
#define setUV4(p, _u0, _v0, _u1, _v1, _u2, _v2, _u3, _v3) \
    (p)->u0 = (_u0), (p)->v0 = (_v0), (p)->u1 = (_u1), (p)->v1 = (_v1), (p)->u2 = (_u2), (p)->v2 = (_v2), \
    (p)->u3 = (_u3), (p)->v3 = (_v3)

/* Noah: sBackgroundPoly (0x34C bytes), as background_render.c declares it */
typedef struct {
    /* 0x000 */ POLY_FT4 m0_ft4[16];
    /* 0x280 */ POLY_F4 m280_f4[4];
    /* 0x2E0 */ POLY_G4 m2E0_g4[2];
    /* 0x328 */ s32 m328_textureWidth;
    /* 0x32C */ s32 m32C_textureHeight;
    /* 0x330 */ s32 m330_scrollScale;
    /* 0x334 */ s16 m334_vramX;
    /* 0x336 */ s16 m336_vramY;
    /* 0x338 */ s16 m338_colorMode;
    /* 0x33A */ s16 m33A_texV;
    /* 0x33C */ s16 m33C;
    /* 0x33E */ s16 m33E_horizonY;
    /* 0x340 */ s16 m340_horizonDistance;
    /* 0x342 */ s16 m342;
    /* 0x344 */ s16 m344_hasFills;
    /* 0x346 */ s16 m346_gradientScale;
    /* 0x348 */ s16 m348_zoomDivisor;
    /* 0x34A */ s16 m34A_zoomStartDistance;
} BackgroundPoly;

#include "pc_game.h"
#include "../field/wide_room.h"

/* A full-screen backdrop can be a saved scene (the loss screen uses the
 * last battle), rather than authored artwork. Keep its captured side/extra
 * rows without wrapping the 320-pixel centre like a panorama. */
static void capturedBackdropPiece(POLY_FT4* source, OTag* ot, s32 x, s32 y, s32 w, s32 h, s32 tx, s32 ty) {
    POLY_FT4* p = pcWideAlloc(sizeof(POLY_FT4));
    if (p == NULL) return;
    *p = *source;
    setXY4(p, x, y, x+w, y, x, y+h, x+w, y+h);
    setUV4(p, source->u0, source->v0, source->u0+w, source->v0,
           source->u0, source->v0+h, source->u0+w, source->v0+h);
    addPrim(ot, p);
    pcWidePrimTex2D(p, 0, PC_WIDE_ONLY | PC_WIDE_HANDLED, tx, ty);
}

void pcWideBackdropMargins(void* panorama, POLY_FT4* source, OTag* ot) {
    BackgroundPoly* pano = panorama;
    s32 top, bottom, x, end, w;
    s32 margin = pcWideCaptureMargin(pano->m334_vramX, pano->m336_vramY);
    if (margin > pcWideView) margin = pcWideView;
    pcWideCaptureLines(pano->m334_vramX, pano->m336_vramY, &top, &bottom);
    if (pcVerticalCull == 0) top = bottom = 0;
    for (x = -margin; x < 320+margin; x = end) {
        end = x < 0 ? 0 : x < 320 ? 320 : 320+margin;
        if (end-x > 128) end = x+128;
        w = end-x;
        if (x < 0 || x >= 320)
            capturedBackdropPiece(source, ot, x, source->y0, w, pano->m32C_textureHeight, x, 0);
        if (top)
            capturedBackdropPiece(source, ot, x, source->y0-top, w, top, x, -top);
        if (bottom)
            capturedBackdropPiece(source, ot, x, source->y2, w, bottom, x, pano->m32C_textureHeight);
    }
}

/* Zoom the title's 320x220 artwork (four bottom texture rows are unused)
 * to the 240-line display, around its centre. Scale both axes by 12/11;
 * only the display copy changes, and no edge texels are repeated. */
void pcWideTitleZoom(void* panorama, POLY_FT4* source, s32 zoom, OTag* ot) {
    BackgroundPoly* pano = panorama;
    POLY_FT4* p;

    if (pcVerticalCull == 0 || pcWideGetMode() != PC_WIDE_FIELD || pcFieldWideRoom() != 490 ||
        zoom != 0 || pano->m328_textureWidth != 320 || pano->m32C_textureHeight != 224 ||
        source->y0 != 0 || source->y2 != 224) {
        return;
    }
    p = pcWideAlloc(sizeof(POLY_FT4));
    if (p == NULL) {
        return;
    }
    *p = *source;
    p->x0 = p->x2 = 160 + (source->x0 - 160) * 12 / 11;
    p->x1 = p->x3 = 160 + (source->x1 - 160) * 12 / 11;
    p->y0 = p->y1 = -10;
    p->y2 = p->y3 = -10 + 224 * 12 / 11;
    addPrim(ot, p);
    pcWideOnly(p);
    pcWidePrim(source, 0, PC_WIDE_NATIVE_ONLY);
    /* The zoomed artwork already reaches past the 240-line display's top and
     * bottom edges; keep the native above/below-horizon fill quads out of the
     * expanded display copy so they do not write depth behind the extra rows. */
    if (source->x0 == 0 && pano->m344_hasFills > 0) {
        s32 i;
        for (i = 0; i < 4; i++) {
            pcWidePrim(&pano->m280_f4[i], 0, PC_WIDE_NATIVE_ONLY);
        }
        for (i = 0; i < 2; i++) {
            pcWidePrim(&pano->m2E0_g4[i], 0, PC_WIDE_NATIVE_ONLY);
        }
    }
}

/*
 * The wide picture (include/pc_wide.h): the panorama past the 4:3 edges.
 * Strips from screen x sx0 to sxEnd starting at texel x, laid as the PS1's
 * loop lays them (the texture wraps), in primitives from the PC pool drawn
 * only into the wide picture; the first of this buffer's strips gives their
 * code, colour and CLUT.
 */
void pcWideBackgroundStrips(void* panorama, s32 x, s32 sx0, s32 sxEnd, s32 horizonY, s32 h, s32 zoom, OTag* ot,
                            s32 buf) {
    BackgroundPoly* pano = panorama;
    POLY_FT4* p;
    s32 i, t, tpx;
    s16 uoff, u, texW, scrW, nextx;

    t = pano->m334_vramX;
    uoff = (t % 64) << (2 - pano->m338_colorMode);
    for (i = 0; i < 32 && sx0 < sxEnd; i++) {
        p = pcWideAlloc(sizeof(POLY_FT4));
        if (p == NULL) {
            return;
        }
        *p = pano->m0_ft4[(buf & 1) * 8];
        tpx = pano->m334_vramX + (x >> (2 - pano->m338_colorMode));
        u = (x + uoff) & ((0x100 >> pano->m338_colorMode) - 1);
        texW = 0x100 - u;
        if (pano->m328_textureWidth < x + texW) {
            texW = pano->m328_textureWidth - x;
        }
        scrW = (texW << 8) / (zoom + 256);
        if (sx0 + scrW > sxEnd) {
            scrW = sxEnd - sx0;
            texW = scrW * (zoom + 256) / 256;
        }
        if (scrW <= 0 || texW <= 0) {
            return;
        }
        nextx = (s16)(x + texW) % pano->m328_textureWidth;
        setXY4(p, sx0, horizonY - h, sx0 + scrW, horizonY - h, sx0, horizonY, sx0 + scrW, horizonY);
        setUV4(p, u, pano->m33A_texV, u + texW - 1, pano->m33A_texV, u, pano->m33A_texV + pano->m32C_textureHeight,
               u + texW - 1, pano->m33A_texV + pano->m32C_textureHeight);
        p->tpage = GetTPage(pano->m338_colorMode, 0, tpx / 64 * 64, pano->m336_vramY / 256 * 256);
        addPrim(ot, p);
        pcWideOnly(p);
        x = nextx;
        sx0 += scrW;
    }
}

/*
 * The sky in the rows above the PS1's picture (expanded vertical framing). The
 * game lays the flat fill above the panorama from its own top row, so the sky
 * ended there in a black strip across the whole frame, and it leaves the
 * panorama out once the horizon is above that row. The display copy gets the
 * rest: the fill from its own top down to the panorama, and the panorama while
 * the horizon is within its extra rows. Nothing of it reaches the PS1's rows.
 * x: the panorama's texel at the picture's left edge. A background as big as
 * the screen (the title, the map screens) is a picture, not a sky.
 */
void pcWideBackgroundAbove(void* panorama, s32 x, s32 horizonY, s32 zoom, OTag* ot, s32 buf) {
    BackgroundPoly* pano = panorama;
    s32 rows = pcVerticalCull; /* 0: the picture has no extra rows */
    s32 top = horizonY - pano->m32C_textureHeight;
    POLY_F4* p;

    if (rows == 0 || (pano->m328_textureWidth <= 320 && pano->m32C_textureHeight >= 224)) {
        return;
    }
    if (horizonY < 0 && horizonY > -rows) {
        s32 span = pcWideView * (zoom + 256) / 256;
        s32 left = (x - span) % pano->m328_textureWidth;
        if (left < 0) {
            left += pano->m328_textureWidth;
        }
        pcWideBackgroundStrips(pano, left, -(span * 256 / (zoom + 256)), 320 + pcWideView, horizonY,
                               (pano->m32C_textureHeight << 8) / (zoom + 256), zoom, ot, buf);
    }
    if (pano->m344_hasFills > 0 && top > -rows) {
        p = pcWideAlloc(sizeof(POLY_F4));
        if (p == NULL) {
            return;
        }
        *p = pano->m280_f4[buf & 1];
        p->y0 = p->y1 = -rows;
        p->y2 = p->y3 = top < 0 ? top : 0;
        addPrim(ot, p); /* after the panorama: drawn before it, behind it */
        pcWideOnly(p);
    }
}
