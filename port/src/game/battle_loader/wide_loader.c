/*
 * The battle loader's transitions in the wide picture: the tile and wave
 * pieces src/battle_loader/bld_801E7F4C.c adds on the PC, moved out of that
 * matched file. Their state (wideLoader) is defined there still
 * (battle_loader/battle_loader.h).
 */
#include "common.h"
#include "psyq.h"
#include "battle/battle.h"
#include "battle_loader/battle_loader.h"
#include "gte_pc.h"
#include "battle/pc_wide_fx.h"
#include "pc_game.h"

/* main */
s32 addClamp255(s32 value, s32 delta);
void createRotationMatrix(SVECTOR* rot, MATRIX* m);
s32 getAngleCos(s32 angle); /* cos */
s32 getAngleSin(s32 angle); /* sin */
/* this overlay */
extern OTag* battleTileEffectOT;              /* tile transition OT */
extern OTag* battleWaveEffectOT;              /* wave transition OT */
extern u8 isBattleWaveEffectMode3;
extern SVECTOR battleWaveTriVertsTopLeft[3];     /* wave triangle, first half */
extern SVECTOR battleWaveTriVertsBottomRight[3]; /* wave triangle, second half */
extern u8 isBattleTileEffectMode4;
extern SVECTOR battleTileShardVertsTopLeft[3];     /* tile triangle, first half */
extern SVECTOR battleTileShardVertsBottomRight[3]; /* tile triangle, second half */

/*
 * The wide picture (include/pc_wide.h): the tile (modes 1 and 4) and wave
 * (modes 2 and 3) transitions cover the margins too. The capture keeps the
 * wide picture's margins (pcWideCaptureMask: the CPU sets each pixel's mask
 * bit, so every texel blends), the 4:3 pieces sample it as before
 * (PC_WIDE_HANDLED), and extra columns of the same pieces cut from the
 * margins do what their neighbours do (the wave's phase follows each
 * vertex's distance from the centre, so it rolls on outwards). The extras
 * are the PC's own (no game heap), drawn only into the wide picture, and the
 * GTE is driven directly (battle/pc_wide_fx.h) and put back as the PS1 leaves
 * it. A capture without margins (the screen before was 4:3) leaves the frames
 * 4:3.
 */
/* After the transition's LoadImage of the capture (modes 1 to 4). */
void pcWideLoaderCapture(void) {
    RECT r = {0, 0, 0x140, 0xE0};

    wideLoader.margin = pcWideCaptureMask(&r, 0x2C0, 0x100);
    wideLoader.tileCols = wideLoader.waveCols = 0;
}

/* The x of margin column c of width w: left of the screen, then right. */
static s32 wideLoaderX(s32 cols, s32 c, s32 w) {
    return c < cols ? (c - cols) * w : 0x140 + (c - cols) * w;
}

void pcWideLoaderTileInit(void) {
    s32 i, j, c, l, k, cols;

    cols = wideLoader.margin > 0 ? (wideLoader.margin + 31) / 32 : 0;
    wideLoader.tileCols = cols < WIDE_TILE_COLS ? cols : WIDE_TILE_COLS;
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 7; j++) {
            for (c = 0; c < 2 * wideLoader.tileCols; c++) {
                sBattleStartEffectSub* p = &wideLoader.tiles[i][j][c];
                s32 v = j << 5;

                k = wideLoaderX(wideLoader.tileCols, c, 32) / 32;
                p->m0_rotation.vx = p->m0_rotation.vy = p->m0_rotation.vz = 0;
                p->m10_position.vx = (k * 0x10 - (i == 0 ? 0x4B : 0x45)) * 0x20;
                p->m10_position.vy = j * 0x200 - (i == 0 ? 0x660 : 0x5A0);
                p->m10_position.vz = 0x2000;
                /* Texels from the capture's left edge, moved to the column in
                 * the wide pass (pcWidePrimTex). */
                for (l = 0; l != 2; l++) {
                    POLY_FT3* poly = &p->m24_poly[l];

                    SetPolyFT3(poly);
                    SetShadeTex(poly, 0);
                    poly->r0 = poly->g0 = poly->b0 = 0x80;
                    poly->code |= 2;
                    poly->tpage = GetTPage(2, 1, 0x2C0, 0x100);
                    poly->u0 = i == 0 ? 0 : 0x20;
                    poly->v0 = v;
                    poly->u1 = 0x20;
                    poly->v1 = i == 0 ? v : v + 0x20;
                    poly->u2 = 0;
                    poly->v2 = v + 0x20;
                }
            }
        }
    }
}

void pcWideLoaderTileUpdate(void) {
    s32 i, j, c;

    for (i = 0; i != 2; i++) {
        for (j = 0; j != 7; j++) {
            for (c = 0; c < 2 * wideLoader.tileCols; c++) {
                sBattleStartEffectSub* p = &wideLoader.tiles[i][j][c];
                POLY_FT3* poly = &p->m24_poly[battleBssBlock.m8C84_oddOrEven];

                poly->r0 = addClamp255(poly->r0, -3);
                poly->g0 = addClamp255(poly->g0, -3);
                poly->b0 = addClamp255(poly->b0, -3);
                if (!isBattleTileEffectMode4) {
                    p->m10_position.vz -= 0x40;
                }
            }
        }
    }
}

/* After renderBattleTileEffect's loop, its geometry offset and screen set. */
void pcWideLoaderTileRender(void* effect) {
    sBattleTileEffect* e = effect;
    GteState gte;
    s32 i, j, k, c;

    if (wideLoader.tileCols == 0 || pcWideView == 0) {
        return;
    }
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 7; j++) {
            for (k = 0; k != 10; k++) {
                if (e->m3C_tiles[i][j][k].m10_position.vz > 0x3F) {
                    pcWidePrim(&e->m3C_tiles[i][j][k].m24_poly[battleBssBlock.m8C84_oddOrEven], 0, PC_WIDE_HANDLED);
                }
            }
        }
    }
    gteSave(&gte);
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 7; j++) {
            for (c = 0; c < 2 * wideLoader.tileCols; c++) {
                sBattleStartEffectSub* s = &wideLoader.tiles[i][j][c];
                POLY_FT3* poly = &s->m24_poly[battleBssBlock.m8C84_oddOrEven];

                if (s->m10_position.vz > 0x3F) {
                    MATRIX m;
                    SVECTOR* v = i == 0 ? battleTileShardVertsTopLeft : battleTileShardVertsBottomRight;
                    s32 flag, depth;

                    createRotationMatrix(&s->m0_rotation, &m);
                    pcWideSetMatrix(&m, &s->m10_position);
                    depth = pcWideRotTransPers3(&v[0], &v[1], &v[2], &poly->x0, &poly->x1, &poly->x2, &flag) >> 6;
                    AddPrim(&battleTileEffectOT[depth], poly);
                    pcWidePrimTex(poly, 0, PC_WIDE_ONLY, wideLoaderX(wideLoader.tileCols, c, 32));
                }
            }
        }
    }
    gteLoad(&gte);
}

void pcWideLoaderWaveInit(void) {
    s32 i, j, c, l, k, cols;

    cols = wideLoader.margin > 0 ? (wideLoader.margin + 15) / 16 : 0;
    wideLoader.waveCols = cols < WIDE_WAVE_COLS ? cols : WIDE_WAVE_COLS;
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            s32 y = j << 4;

            for (c = 0; c < 2 * wideLoader.waveCols; c++) {
                sBattleWaveTriangle* t = &wideLoader.wave[i][j][c];
                SVECTOR* src = i == 0 ? battleWaveTriVertsTopLeft : battleWaveTriVertsBottomRight;

                k = wideLoaderX(wideLoader.waveCols, c, 16) / 16;
                for (l = 0; l != 3; l++) {
                    SVECTOR* v = &t->m54_vertices[l];
                    s32 d;

                    v->vx = src[l].vx + (k * 16 - (i == 0 ? 155 : 149)) * 16;
                    v->vy = src[l].vy + (y - (i == 0 ? 107 : 101)) * 16;
                    v->vz = src[l].vz;
                    d = pcWideSqrt(v->vx * v->vx + v->vy * v->vy);
                    t->m6C_distance[l] = isBattleWaveEffectMode3 ? d * 2 : d * 3 / 5;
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
}

/* Inside renderBattleWaveEffect, after its loop: its matrices still set. */
void pcWideLoaderWaveRender(void* effect) {
    sBattleWaveEffect* e = effect;
    GteState gte;
    s32 i, j, k, c, l;

    if (wideLoader.waveCols == 0 || pcWideView == 0) {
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
            for (c = 0; c < 2 * wideLoader.waveCols; c++) {
                sBattleWaveTriangle* t = &wideLoader.wave[i][j][c];
                SVECTOR* v = t->m54_vertices;
                POLY_GT3* poly = &t->m4_poly[battleBssBlock.m8C84_oddOrEven];
                s32 flag, z;

                for (l = 0; l != 3; l++) {
                    s32 q, r;

                    if (isBattleWaveEffectMode3) {
                        q = getAngleCos(e->m3C_phase + t->m6C_distance[l]);
                    } else {
                        q = getAngleSin(t->m6C_distance[l]);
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
                    AddPrim(&battleWaveEffectOT[z >> 6], poly);
                    pcWidePrimTex(poly, 0, PC_WIDE_ONLY, wideLoaderX(wideLoader.waveCols, c, 16));
                }
            }
        }
    }
    gteLoad(&gte);
}
