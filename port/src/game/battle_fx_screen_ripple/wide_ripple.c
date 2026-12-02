/*
 * The screen ripple in the wide picture: the margins' columns of triangles
 * src/battle_fx_screen_ripple/fx_801FC000.c adds on the PC, moved out of
 * that matched file. Their state (wideRipple) is defined there still
 * (battle_fx_screen_ripple/battle_fx_screen_ripple.h).
 */
#include "common.h"
#include "psyq.h"
#include "battle/battle.h"
#include "battle_fx_screen_ripple/battle_fx_screen_ripple.h"
#include "gte_pc.h"
#include "battle/pc_wide_fx.h"
#include "pc_game.h"

/* main */
s32 getAngleSin(s32); /* sine */
s32 getAngleCos(s32); /* cosine */
void SetPolyGT3(void* p);
/* this overlay */
extern u8 fxScreenRippleAnimatePhase; /* 1: the "fly off" variant */
extern SVECTOR fxScreenRippleTriVertsTopLeft[3];
extern SVECTOR fxScreenRippleTriVertsBottomRight[3];
extern OTag* fxScreenRippleOT; /* ordering table */

/*
 * The wide picture (include/pc_wide.h): the ripple covers the margins too, as
 * the battle loader's wave transition does (bld_801E7F4C.c): the capture
 * keeps the wide picture's margins (pcWideCaptureMask), the 4:3 triangles
 * sample it as before (PC_WIDE_HANDLED), and extra columns of triangles cut
 * from the margins ripple with them (each vertex's phase follows its
 * distance from the centre). The frames are not cleared (isbg 0: the
 * triangles leave trails), so the margins are kept from frame to frame
 * (pcWideKeepMargins) as VRAM keeps the 4:3 part. The extras are the PC's
 * own (no game heap), drawn only into the wide picture, and the GTE is driven
 * directly (battle/pc_wide_fx.h) and put back as the PS1 leaves it. A capture without margins leaves the frames 4:3.
 */
/* The x of margin column c: left of the screen, then right. */
static s32 wideRippleX(s32 c) {
    return c < wideRipple.cols ? (c - wideRipple.cols) * 16 : 0x140 + (c - wideRipple.cols) * 16;
}

/* After the capture's LoadImage. */
void pcWideRippleInit(void) {
    RECT r = {0, 0, 0x140, 0xE0};
    s32 i, j, c, l, k, m;

    m = pcWideCaptureMask(&r, 0x2C0, 0x100);
    wideRipple.cols = m > 0 ? (m + 15) / 16 : 0;
    if (wideRipple.cols > WIDE_RIPPLE_COLS) {
        wideRipple.cols = WIDE_RIPPLE_COLS;
    }
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            s32 y = j << 4;

            for (c = 0; c < 2 * wideRipple.cols; c++) {
                Fx08Triangle* t = &wideRipple.t[i][j][c];
                SVECTOR* src = i == 0 ? fxScreenRippleTriVertsTopLeft : fxScreenRippleTriVertsBottomRight;

                k = wideRippleX(c) / 16;
                for (l = 0; l != 3; l++) {
                    SVECTOR* v = &t->m54_vertices[l];
                    s32 d;

                    v->vx = src[l].vx + (k * 16 - (i == 0 ? 155 : 149)) * 16;
                    v->vy = src[l].vy + (y - (i == 0 ? 107 : 101)) * 16;
                    v->vz = src[l].vz;
                    d = pcWideSqrt(v->vx * v->vx + v->vy * v->vy);
                    t->m6C_phase[l] = fxScreenRippleAnimatePhase ? d * 2 : d * 3 / 5;
                }
                for (l = 0; l != 2; l++) {
                    POLY_GT3* poly = &t->m4_poly[l];

                    SetPolyGT3(poly);
                    SetShadeTex(poly, 0);
                    setRGB0(poly, 0x80, 0x80, 0x80);
                    setRGB1(poly, 0x80, 0x80, 0x80);
                    setRGB2(poly, 0x80, 0x80, 0x80);
                    poly->code |= 2;
                    poly->tpage = GetTPage(2, 0, 0x2C0, 0x100);
                    poly->u0 = i == 0 ? 0 : 16;
                    poly->v0 = y;
                    poly->u1 = 16;
                    poly->v1 = i == 0 ? y : y + 16;
                    poly->u2 = 0;
                    poly->v2 = y + 16;
                }
            }
        }
    }
    pcWideKeepMargins(wideRipple.cols > 0);
}

/* Inside fxScreenRipple_draw, after its loop: its matrices still set. */
void pcWideRippleDraw(void* effect) {
    Fx08Effect* e = effect;
    GteState gte;
    s32 i, j, k, c, l;

    if (wideRipple.cols == 0 || pcWideView == 0) {
        return;
    }
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (k = 0; k != 20; k++) {
                pcWidePrim(&e->m64_triangles[i][j][k].m4_poly[battleBssBlock.m8C84_oddOrEven], 0, PC_WIDE_HANDLED);
            }
        }
    }
    gteSave(&gte);
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (c = 0; c < 2 * wideRipple.cols; c++) {
                Fx08Triangle* t = &wideRipple.t[i][j][c];
                SVECTOR* v = t->m54_vertices;
                POLY_GT3* poly = &t->m4_poly[battleBssBlock.m8C84_oddOrEven];
                s32 flag, z;

                for (l = 0; l != 3; l++) {
                    s32 q, r;

                    if (fxScreenRippleAnimatePhase) {
                        q = getAngleCos(e->m3C_phase + t->m6C_phase[l]);
                    } else {
                        q = getAngleSin(t->m6C_phase[l]);
                    }
                    r = q * e->m40_amplitude / 4096;
                    v[l].vz = r >> 2;
                    r = (r >> 7) + e->m38_brightness;
                    r = r < 0 ? 0 : r >= 0x100 ? 0xFF : r;
                    if (l == 0) {
                        setRGB0(poly, r, r, r);
                    } else if (l == 1) {
                        setRGB1(poly, r, r, r);
                    } else {
                        setRGB2(poly, r, r, r);
                    }
                }
                z = pcWideRotTransPers3(&v[0], &v[1], &v[2], &poly->x0, &poly->x1, &poly->x2, &flag);
                if (!(flag & 0x8000)) {
                    AddPrim(&fxScreenRippleOT[z >> 6], poly);
                    pcWidePrimTex(poly, 0, PC_WIDE_ONLY, wideRippleX(c));
                }
            }
        }
    }
    gteLoad(&gte);
}
