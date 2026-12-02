/*
 * The tiled sprite in the wide picture: the copies past the 4:3 edges that
 * fxTiledSprite_draw (src/battle_fx_tiled_sprite/fx_801FC000.c) adds on the
 * PC, moved out of that matched file.
 */
#include "common.h"
#include "psyq.h"
#include "main/sprite.h"
#include "battle_fx_tiled_sprite/battle_fx_tiled_sprite.h"
#include "gte_pc.h"
#include "battle/pc_wide_fx.h"
#include "pc_game.h"

/* main */
extern OTag* characterRenderingOT;
extern u8* shapeTransfertTableEnd;
extern u8* shapeTransfertTableCurrentEntry;

/*
 * The wide picture (include/pc_wide.h): the copies past the 4:3 edges, as far
 * as the cull margin reaches. The PS1's loops stop at the first copy off its
 * screen; these continue from there. The extra copies come from a PC pool
 * (the shape transfer table they would use is shared by everything this
 * frame), are drawn only into the wide picture, and the GTE is driven
 * directly (battle/pc_wide_fx.h: no safe points) and put back as the PS1
 * leaves it. dir 0: rightwards from minX, 1: leftwards from maxX.
 */
/* drawFxTiledSpriteCopy for a copy only the wide picture has. */
static void wideFxTiledSpriteCopy(SubSprite* sub, s32 count, s32 ox, s32 oy, s32 otIndex, SpriteActorCore* actor) {
    SVECTOR v[4];
    s32 flag, i, k, x, y, w, h;
    POLY_FT4* poly;

    __builtin_memset(v, 0, sizeof(v)); /* (no declaration: the PS1 file's has the PS1 types) */
    if (shapeTransfertTableCurrentEntry + count * sizeof(POLY_FT4) >= shapeTransfertTableEnd) {
        return;
    }
    for (i = 0; i != count; i++, sub++) {
        poly = (POLY_FT4*)shapeTransfertTableCurrentEntry;
        shapeTransfertTableCurrentEntry += sizeof(POLY_FT4);
        setlen(poly, 9);
        *(u32*)&poly->r0 = sub->m10_colorAndCode;
        poly->tpage = sub->mA_tpage;
        poly->clut = sub->mC_clut;
        w = sub->m6_width;
        h = sub->m7_height;
        x = sub->m0_offsetX;
        y = sub->m2_offsetY;
        v[0].vx = v[3].vx = sub->m14_attrs.bits.x4_tileFlipX ? x + w : x;
        v[1].vx = v[2].vx = sub->m14_attrs.bits.x4_tileFlipX ? x : x + w;
        v[0].vy = v[1].vy = sub->m14_attrs.bits.x5_tileFlipY ? y + h : y;
        v[2].vy = v[3].vy = sub->m14_attrs.bits.x5_tileFlipY ? y : y + h;
        for (k = 0; k < 4; k++) {
            v[k].vx = (s16)(v[k].vx + ox) << actor->m40_draw.bits.x8;
            v[k].vy = (s16)(v[k].vy + oy) << actor->m40_draw.bits.x8;
        }
        pcWideRotAverage4(&v[0], &v[1], &v[2], &v[3], &poly->x0, &poly->x1, &poly->x3, &poly->x2, &flag);
        poly->u0 = poly->u2 = sub->m4_texcoordX;
        poly->u1 = poly->u3 = sub->m4_texcoordX + sub->m6_width - 1;
        poly->v0 = poly->v1 = sub->m5_texcoordY;
        poly->v2 = poly->v3 = sub->m5_texcoordY + sub->m7_height - 1;
        addPrim(&characterRenderingOT[otIndex], poly);
    }
}

void pcWideFxTiledSprite(void* subSprites, s32 count, s32 w, void* bounds, void* effect, s32 otIndex,
                         SpriteActorCore* actor) {
    SubSprite* sub = subSprites;
    Fx06Bounds* b = bounds;
    Fx06Effect* e = effect;
    GteState gte;
    SVECTOR pos;
    Vec2s16 sxy;
    s32 p, x, y, dir, i, size, n;
    s32 past;
    u8* entry = shapeTransfertTableCurrentEntry;
    u8* end = shapeTransfertTableEnd;
    u8* pool;

    gteSave(&gte);
    size = count * sizeof(POLY_FT4);
    for (dir = 0; dir < 2; dir++) {
        pos.vz = 0;
        pos.vy = b->m0_minY;
        y = e->m38_scroll.vy >> 16;
        x = e->m38_scroll.vx >> 16;
        past = 0;
        for (n = 0; n < 64; n++) {
            pos.vx = (dir == 0 ? b->m2_minX : b->m6_maxX) + x;
            pcWideRotTransPers(&pos, &sxy, &p);
            if (!past) {
                past = dir == 0 ? sxy.vx >= 0x141 : sxy.vx < 0;
            }
            if (dir == 0 ? sxy.vx >= PC_WIDE_X1(0x141) : sxy.vx < PC_WIDE_X0(0)) {
                break;
            }
            if (past) {
                pool = pcWideAlloc(size + 16);
                if (pool == NULL) {
                    break;
                }
                shapeTransfertTableCurrentEntry = pool;
                shapeTransfertTableEnd = pool + size + 16;
                wideFxTiledSpriteCopy(sub, count, x, y, otIndex, actor);
                for (i = 0; i < count; i++) {
                    pcWideOnly(pool + i * sizeof(POLY_FT4));
                }
            }
            x += dir == 0 ? w : -w;
        }
    }
    shapeTransfertTableCurrentEntry = entry;
    shapeTransfertTableEnd = end;
    gteLoad(&gte);
}
