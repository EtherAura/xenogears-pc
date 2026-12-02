/*
 * The battle start's shatter in the wide picture: the shards the battle
 * start effect (src/battle/b_800B6F0C.c) adds on the PC, moved out of that
 * matched file. Their state (wideShatter and the next capture's margin,
 * lines and seed) is defined there still (battle/battle.h), and the Enhanced
 * engine's 60 Hz shatter reads it through pcWideShatterOf and the column
 * helpers.
 */
#include "common.h"
#include "psyq.h"
#include "gte.h"
#include "battle/battle.h"
#include "gte_pc.h"
#include "battle/pc_wide_fx.h"
#include "pc_gameplay.h"
#include "pc_game.h"

/* main */
s32 addClamp255(s32 value, s32 delta);
void createRotationMatrix(SVECTOR* rot, MATRIX* m);
/* battle */
extern SVECTOR battleStartShardVertsTopLeft[3];
extern SVECTOR battleStartShardVertsBottomRight[3];
extern OTag* pBattleStartEffectOT;

/*
 * The wide picture (include/pc_wide.h): the screen shatters across the
 * margins too. The capture keeps the wide picture's margins
 * (pcWideCaptureMask at the battle start, pcWideCapture after opcode 0x18's
 * MoveImage), the 4:3 triangles sample it as before (PC_WIDE_HANDLED: their
 * wide copies read the capture's centre), and extra 16-pixel columns cut
 * from the margins break away the same way. With extra scene lines above
 * and below (expanded vertical framing) the game's 14 rows end short of the
 * picture too: a row of shards as tall as the lines above, and one as tall
 * as those below the capture's 224, across every column. Those are the PC's own: their
 * random numbers come from a local generator (the game's rand() sequence
 * stays the PS1's), they live outside the game heap, are drawn only into the
 * wide picture, and the GTE is driven directly (battle/pc_wide_fx.h) and put
 * back as the PS1 leaves it. A capture without margins (the screen before was
 * 4:3) leaves the frames 4:3.
 */
/* The capture of opcode 0x18 (b_800B3E04.c), or of the battle start. */
void pcWideShatterCapture(s32 margin) {
    s32 top = 0, bottom = 0;

    wideShatterMargin = margin;
    pcWideCaptureLines(0x2C0, 0x100, &top, &bottom);
    wideShatterLines[0] = top;
    wideShatterLines[1] = bottom;
}

static s32 wideShatterUsed(WideShatter* w) {
    return w->cols > 0 || w->lines[0] > 0 || w->lines[1] > 0;
}

static s32 wideShatterRand(void) {
    wideShatterSeed = wideShatterSeed * 1103515245u + 12345u;
    return (s32)((wideShatterSeed >> 16) & 0x7FFF);
}

WideShatter* pcWideShatterOf(void* owner) {
    s32 i;

    for (i = 0; i < 2; i++) {
        if (wideShatter[i].owner == owner && wideShatterUsed(&wideShatter[i])) {
            return &wideShatter[i];
        }
    }
    return NULL;
}

void pcWideShatterFree(void* owner) {
    WideShatter* w = pcWideShatterOf(owner);

    if (w != NULL) {
        w->owner = NULL;
        w->cols = 0;
        w->lines[0] = w->lines[1] = 0;
    }
}

/* The x of margin column c: left of the screen first, then right of it. */
s32 pcWideShatterX(WideShatter* w, s32 c) {
    return c < w->cols ? (c - w->cols) * 16 : 0x140 + (c - w->cols) * 16;
}

/* The x of column c of the rows above and below: every column of the wide
 * picture, the left margin's first. */
s32 pcWideShatterRowX(WideShatter* w, s32 c) {
    return (c - w->cols) * 16;
}

/* How tall a row's shards are, in half pixels (the game's: 32). */
s32 pcWideShatterRowHeight(WideShatter* w, s32 row) {
    return 2 * w->lines[row];
}

/* A shard that has not broken away yet is drawn on whole pixels, as the PS1
 * draws it. The display copy's projected positions put a polygon's edge half
 * a pixel short of its place: between two shards nothing shows that, but
 * where the picture ends or the margins' columns begin it left a hairline of
 * the background until the shards there moved. */
void pcWideShatterRest(void* shard, POLY_FT3* poly) {
    sBattleStartEffectSub* s = shard;

    /* Not moved yet: its wait may have just run out (the update that ends it moves nothing). */
    if (s->m64_delay != 0 || (s->m10_position.vz == 0x4000 && s->m0_rotation.vx == 0 && s->m0_rotation.vy == 0 &&
                              s->m0_rotation.vz == 0)) {
        gtePrecisionForget(&poly->x0);
        gtePrecisionForget(&poly->x1);
        gtePrecisionForget(&poly->x2);
    }
}

/* One of the PC's shards as initBattleStartEffect starts the game's:
 * triangle i (0 upper left, 1 lower right) of the cell whose corner is at
 * screen (x, y), 16 wide and h2 half pixels tall (the game's are 32; its
 * vertices pivot 5/16 and 11/16 into the cell). Texels: the capture's first
 * 16 columns and h rows from row v on, moved to the cell in the wide pass
 * (pcWidePrimTex). */
static void wideShatterShard(sBattleStartEffectSub* p, s32 i, s32 x, s32 y, s32 h2, s32 h, s32 v, s32 base, u8 shade) {
    s32 l, gz, dist, len, angle;
    SVECTOR rot;
    MATRIX m;

    p->m0_rotation.vx = p->m0_rotation.vy = p->m0_rotation.vz = 0;
    p->m10_position.vx = (x - (i == 0 ? 0x9B : 0x95)) * 32;
    p->m10_position.vy = (y - 0x70) * 32 + h2 * (i == 0 ? 5 : 11);
    p->m10_position.vz = 0x4000;
    gz = -0x1F40000 - ((wideShatterRand() % 1000) << 16);
    dist = pcWideSqrt(p->m10_position.vx * p->m10_position.vx + p->m10_position.vy * p->m10_position.vy);
    p->m64_delay = dist / 1024;
    angle = pcWideAtan2(p->m10_position.vy, p->m10_position.vx) + 0x600;
    len = (dist << 11) / base - 0x20 + wideShatterRand() % 64;
    rot.vx = 0;
    rot.vy = len;
    rot.vz = angle + wideShatterRand() % 1024;
    /* The PS1's gravity (0, 0, gz) turned by rot: the matrix's third
     * column times gz. */
    createRotationMatrix(&rot, &m);
    p->m68_velocity.vx = (s32)(((s64)m.m[0][2] * gz) >> 12);
    p->m68_velocity.vy = (s32)(((s64)m.m[1][2] * gz) >> 12);
    p->m68_velocity.vz = (s32)(((s64)m.m[2][2] * gz) >> 12);
    p->m78_gravity = 0x70800 - (wideShatterRand() % 1600) * 256;
    p->m8_rotationStep.vx = (wideShatterRand() & 0xFF) - 0x7F;
    p->m8_rotationStep.vy = (wideShatterRand() & 0xFF) - 0x7F;
    p->m8_rotationStep.vz = (wideShatterRand() & 0x1FF) - 0xFF;
    for (l = 0; l != 2; l++) {
        POLY_FT3* poly = &p->m24_poly[l];

        SetPolyFT3(poly);
        SetShadeTex(poly, 0);
        poly->r0 = poly->g0 = poly->b0 = shade;
        poly->code &= ~2;
        poly->tpage = GetTPage(2, 1, 0x2C0, 0x100);
        poly->u0 = i == 0 ? 0 : 16;
        poly->v0 = v;
        poly->u1 = 16;
        poly->v1 = i == 0 ? v : v + h;
        poly->u2 = 0;
        poly->v2 = v + h;
    }
}

/* initBattleStartEffect for the margin columns and the rows above and below. */
void pcWideShatterInit(void* effect) {
    sBattleStartEffect* e = effect;
    WideShatter* w;
    s32 base, i, j, c, row;
    u8 shade;

    pcWideShatterFree(e);
    if (wideShatterMargin <= 0 && wideShatterLines[0] <= 0 && wideShatterLines[1] <= 0) {
        return;
    }
    shade = pcGameplayDisableBattleFlashes() ? 0x80 : 0xFF;
    w = !wideShatterUsed(&wideShatter[0]) ? &wideShatter[0] : &wideShatter[1];
    w->owner = e;
    w->cols = wideShatterMargin > 0 ? (wideShatterMargin + 15) / 16 : 0;
    if (w->cols > WIDE_SHATTER_COLS) {
        w->cols = WIDE_SHATTER_COLS;
    }
    for (row = 0; row != 2; row++) {
        w->lines[row] = wideShatterLines[row] > 0 ? (wideShatterLines[row] < 16 ? wideShatterLines[row] : 16) : 0;
        wideShatterLines[row] = 0;
    }
    wideShatterMargin = 0;
    wideShatterSeed = 0x5EED;
    base = pcWideSqrt(0x9500) << 10;
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (c = 0; c < 2 * w->cols; c++) {
                wideShatterShard(&w->t[i][j][c], i, pcWideShatterX(w, c), j << 4, 32, 16, j << 4, base, shade);
            }
        }
    }
    for (i = 0; i != 2; i++) {
        for (row = 0; row != 2; row++) {
            for (c = 0; w->lines[row] > 0 && c < 20 + 2 * w->cols; c++) {
                wideShatterShard(&w->rows[i][row][c], i, pcWideShatterRowX(w, c), row == 0 ? -w->lines[0] : 0xE0,
                                 pcWideShatterRowHeight(w, row), w->lines[row], 0, base, shade);
            }
        }
    }
}

/* One of the PC's shards a frame on, as updateBattleStartEffect moves the game's. */
static void wideShatterMove(sBattleStartEffectSub* p, s32 fade) {
    if (p->m64_delay != 0) {
        p->m64_delay--;
    } else {
        POLY_FT3* poly = &p->m24_poly[battleBssBlock.m8C84_oddOrEven];
        poly->r0 = addClamp255(poly->r0, fade);
        poly->g0 = addClamp255(poly->g0, fade);
        poly->b0 = addClamp255(poly->b0, fade);
        p->m10_position.vx += p->m68_velocity.vx >> 16;
        p->m10_position.vy += p->m68_velocity.vy >> 16;
        p->m10_position.vz += p->m68_velocity.vz >> 16;
        p->m0_rotation.vx += p->m8_rotationStep.vx;
        p->m0_rotation.vy += p->m8_rotationStep.vy;
        p->m0_rotation.vz += p->m8_rotationStep.vz;
        p->m68_velocity.vy -= p->m68_velocity.vy / 16;
        p->m68_velocity.vx -= p->m68_velocity.vx / 16;
        p->m68_velocity.vz -= p->m68_velocity.vz / 16;
        p->m68_velocity.vy += p->m78_gravity;
    }
}

void pcWideShatterUpdate(void* effect) {
    sBattleStartEffect* e = effect;
    WideShatter* w = pcWideShatterOf(e);
    s32 i, j, c, row;
    s32 fade = pcGameplayDisableBattleFlashes() ? -3 : -6;

    for (i = 0; w != NULL && i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (c = 0; c < 2 * w->cols; c++) {
                wideShatterMove(&w->t[i][j][c], fade);
            }
        }
        for (row = 0; row != 2; row++) {
            for (c = 0; w->lines[row] > 0 && c < 20 + 2 * w->cols; c++) {
                wideShatterMove(&w->rows[i][row][c], fade);
            }
        }
    }
}

/* One of the PC's shards into the wide picture: v its triangle's vertices,
 * its texels moved by (texDx, texDy) from the capture's corner. */
static void wideShatterDraw(sBattleStartEffectSub* s, SVECTOR* v, s32 texDx, s32 texDy) {
    POLY_FT3* poly = &s->m24_poly[battleBssBlock.m8C84_oddOrEven];

    if (s->m10_position.vz > 0x3F) {
        MATRIX m;
        s32 flag, depth;

        createRotationMatrix(&s->m0_rotation, &m);
        pcWideSetMatrix(&m, &s->m10_position);
        depth = pcWideRotTransPers3(&v[0], &v[1], &v[2], &poly->x0, &poly->x1, &poly->x2, &flag) >> 6;
        pcWideShatterRest(s, poly);
        AddPrim(&pBattleStartEffectOT[depth], poly);
        pcWidePrimTex2D(poly, 0, PC_WIDE_ONLY, texDx, texDy);
    }
}

/* After renderBattleStartEffect's loop, its geometry offset and screen set. */
void pcWideShatterRender(void* effect) {
    sBattleStartEffect* e = effect;
    WideShatter* w = pcWideShatterOf(e);
    GteState gte;
    s32 i, j, k, c, row;

    if (w == NULL || (pcWideView == 0 && pcVerticalCull == 0)) {
        return;
    }
    for (i = 0; i != 2; i++) {
        for (j = 0; j != 14; j++) {
            for (k = 0; k != 20; k++) {
                sBattleStartEffectSub* s = &e->m3C_triangleData[i][j][k];
                if (s->m10_position.vz > 0x3F) {
                    pcWidePrim(&s->m24_poly[battleBssBlock.m8C84_oddOrEven], 0, PC_WIDE_HANDLED);
                }
            }
        }
    }
    gteSave(&gte);
    for (i = 0; i != 2; i++) {
        SVECTOR* v = i == 0 ? battleStartShardVertsTopLeft : battleStartShardVertsBottomRight;

        for (j = 0; j != 14; j++) {
            for (c = 0; c < 2 * w->cols; c++) {
                wideShatterDraw(&w->t[i][j][c], v, pcWideShatterX(w, c), 0);
            }
        }
        for (row = 0; row != 2; row++) {
            /* The game's triangle, as tall as the row. */
            SVECTOR rv[3];

            for (k = 0; k != 3; k++) {
                rv[k] = v[k];
                rv[k].vy = v[k].vy * pcWideShatterRowHeight(w, row) / 32;
            }
            for (c = 0; w->lines[row] > 0 && c < 20 + 2 * w->cols; c++) {
                wideShatterDraw(&w->rows[i][row][c], rv, pcWideShatterRowX(w, c), row == 0 ? -w->lines[0] : 0xE0);
            }
        }
    }
    gteLoad(&gte);
}
