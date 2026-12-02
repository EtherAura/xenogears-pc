/* Tiled sprite: pins an actor, accumulates its movement and draws it tiled
 * across the screen.
 * gcc-2.7.2-cdk, ASPSX 2.56. */
#include "common.h"
#include "pc_state.h"
#include "psyq.h"
#include "main/task.h"
#include "main/sprite.h"
#include "battle_fx_tiled_sprite/battle_fx_tiled_sprite.h"
#ifdef PLATFORM_PC
#include "gte_pc.h"
#include "battle/pc_wide_fx.h"
#include "pc_game.h"
#endif

/* main */
extern MATRIX currentRenderingMatrix;
extern s32 gDepthDivider;          /* OT depth shift */
extern OTag* characterRenderingOT;
extern u8* shapeTransfertTableEnd;
extern u8* shapeTransfertTableCurrentEntry;
TaskHeader* allocateTaskPair(s32 size, TaskHeader* owner, void (*update)(TaskHeader*), void (*draw)(TaskHeader*), void (*del)(TaskHeader*));
void spriteCallback_render2_updateMatrix(SpriteActorCore* actor);
void setupSpriteActorTransform(SpriteActorCore* actor);
void* memset(void* dst, s32 c, s32 n);
/* this overlay */
s32 getFxTiledSpriteBounds(SpriteActorCore* actor, s32* width, s32* height, Fx06Bounds* b);
void drawFxTiledSpriteCopy(SubSprite* sub, s32 count, s32 ox, s32 oy, s32 otIndex, SpriteActorCore* actor);
void fxTiledSprite_draw(TaskHeader* task);

s32 getFxTiledSpriteBounds(SpriteActorCore* actor, s32* width, s32* height, Fx06Bounds* b) {
    SubSprite* sub;
    s32 count;
    s32 i;
    s32 x, y;
    s32 ty;
    s32 x1, y1;
    s32 w, h;

    b->m0_minY = 0x400;
    b->m4_maxY = -0x400;
    b->m2_minX = 0x400;
    b->m6_maxX = -0x400;
    count = actor->m40_draw.bits.x2_subSpriteCount;
    sub = actor->m20_object->m30_subSprites;
    for (i = 0; i != count; i++, sub++) {
        w = sub->m6_width;
        h = sub->m7_height;
        ty = sub->m2_offsetY;
        y = ty;
        x = sub->m0_offsetX;
        y1 = y + h;
        x1 = x + w;
        if (x < b->m2_minX) {
            b->m2_minX = x;
        }
        if (y < b->m0_minY) {
            b->m0_minY = y;
        }
        if (b->m6_maxX < x1) {
            b->m6_maxX = x1;
        }
        if (b->m4_maxY < y1) {
            b->m4_maxY = y1;
        }
    }
    *width = b->m6_maxX - b->m2_minX;
    *height = b->m4_maxY - b->m0_minY;
    return count;
}

void fxTiledSprite_update(TaskHeader* task) {
    Fx06Effect* e = (Fx06Effect*)task->m4_data;
    SpriteActorCore* actor = e->m48_actor;

    e->m38_scroll.vx += actor->mC_step.vx;
    e->m38_scroll.vy += actor->mC_step.vy;
    e->m38_scroll.vz += actor->mC_step.vz;
    actor->m0_position.vx -= actor->mC_step.vx;
    actor->m0_position.vy -= actor->mC_step.vy;
    actor->m0_position.vz -= actor->mC_step.vz;
}

void drawFxTiledSpriteCopy(SubSprite* sub, s32 count, s32 ox, s32 oy, s32 otIndex, SpriteActorCore* actor) {
#if VERSION_JP
    SVECTOR v[4] = { 0 };
#else
    SVECTOR v[4];
#endif
    s32 p, flag;
    POLY_FT4* poly;
    s32 i;
    s16 tu, tv, uw, vh;
    s16 x, y;
    s32 w, h;

#if !VERSION_JP
    memset(v, 0, sizeof(v));
#endif
    if (shapeTransfertTableCurrentEntry + count * sizeof(POLY_FT4) < shapeTransfertTableEnd) {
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
            if (!sub->m14_attrs.bits.x4_tileFlipX) {
                v[0].vx = x;
                v[1].vx = x + w;
                v[2].vx = x + w;
                v[3].vx = x;
            } else {
                v[0].vx = x + w;
                v[1].vx = x;
                v[2].vx = x;
                v[3].vx = x + w;
            }
            if (!sub->m14_attrs.bits.x5_tileFlipY) {
                v[0].vy = y;
                v[1].vy = y;
                v[2].vy = y + h;
                v[3].vy = y + h;
            } else {
                v[0].vy = y + h;
                v[1].vy = y + h;
                v[2].vy = y;
                v[3].vy = y;
            }
            v[0].vx += ox;
            v[1].vx += ox;
            v[2].vx += ox;
            v[3].vx += ox;
            v[0].vy += oy;
            v[1].vy += oy;
            v[2].vy += oy;
            v[3].vy += oy;
            v[0].vx <<= actor->m40_draw.bits.x8;
            v[1].vx <<= actor->m40_draw.bits.x8;
            v[2].vx <<= actor->m40_draw.bits.x8;
            v[3].vx <<= actor->m40_draw.bits.x8;
            v[0].vy <<= actor->m40_draw.bits.x8;
            v[1].vy <<= actor->m40_draw.bits.x8;
            v[2].vy <<= actor->m40_draw.bits.x8;
            v[3].vy <<= actor->m40_draw.bits.x8;
            RotAverage4(&v[0], &v[1], &v[2], &v[3], (s32*)&poly->x0, (s32*)&poly->x1, (s32*)&poly->x3, (s32*)&poly->x2, &p, &flag);
            tu = sub->m4_texcoordX;
            tv = sub->m5_texcoordY;
            uw = sub->m6_width - 1;
            vh = sub->m7_height - 1;
            poly->u0 = tu;
            poly->v0 = tv;
            poly->u1 = tu + uw;
            poly->v1 = tv;
            poly->u2 = tu;
            poly->v2 = tv + vh;
            poly->u3 = tu + uw;
            poly->v3 = tv + vh;
            addPrim(&characterRenderingOT[otIndex], poly);
        }
    }
}

void fxTiledSprite_draw(TaskHeader* task) {
    Fx06Effect* e = (Fx06Effect*)task->m4_data;
    SpriteActorCore* actor = e->m48_actor;
    SpriteActorCore* parent;
    SVECTOR pos;
    VECTOR trans;
    Vec2s16 sxy;
    Fx06Bounds b;
    s32 p, flag;
    s32 w, h;
    s32 otIndex;
    s32 count;
    SubSprite* sub;
    s32 x, y;

    pos.vx = actor->m0_position.vx >> 16;
    pos.vy = actor->m0_position.vy >> 16;
    pos.vz = actor->m0_position.vz >> 16;
    SetRotMatrix(&currentRenderingMatrix);
    SetTransMatrix(&currentRenderingMatrix);
    otIndex = (RotTransPers(&pos, &p, &p, &flag) >> gDepthDivider) + actor->m30_otOffset;
    if (flag & 0x8000) {
        otIndex = 0;
    }
    actor->m2E_otIndex = otIndex;
    if (actor->m3C_x18) {
        spriteCallback_render2_updateMatrix(actor);
        trans.vx = actor->m0_position.vx >> 16;
        trans.vy = actor->m0_position.vy >> 16;
        trans.vz = actor->m0_position.vz >> 16;
        TransMatrix(&actor->m20_object->mC_matrix, &trans);
        SetRotMatrix(&actor->m20_object->mC_matrix);
        SetTransMatrix(&actor->m20_object->mC_matrix);
        if (actor->m3C_x19) {
            otIndex = 0xFFF;
        } else {
            otIndex = actor->m30_otOffset;
        }
        if ((u32)(otIndex - 1) >= 0xFFF) {
            return;
        }
    } else {
        if (actor->m3C_x1D) {
            /* reads through an uninitialised pointer in retail */
            parent = parent->m70_parent;
            otIndex = parent->m2E_otIndex;
        }
        if ((u32)(otIndex - 1) >= 0xFFF) {
            return;
        }
        setupSpriteActorTransform(actor);
    }
    count = getFxTiledSpriteBounds(actor, &w, &h, &b);
    sub = actor->m20_object->m30_subSprites;
    pos.vz = 0;
    pos.vy = b.m0_minY;
    y = e->m38_scroll.vy >> 16;
    x = e->m38_scroll.vx >> 16;
    while (pos.vx = b.m2_minX + x, RotTransPers(&pos, (s32*)&sxy, &p, &p), sxy.vx < 0x141) {
        drawFxTiledSpriteCopy(sub, count, x, y, otIndex, actor);
        x += w;
    }
    pos.vy = b.m0_minY;
    y = e->m38_scroll.vy >> 16;
    x = e->m38_scroll.vx >> 16;
    while (pos.vx = b.m6_maxX + x, RotTransPers(&pos, (s32*)&sxy, &p, &p), sxy.vx >= 0) {
        drawFxTiledSpriteCopy(sub, count, x, y, otIndex, actor);
        x -= w;
    }
#ifdef PLATFORM_PC
    if (pcWideCull != 0 && w > 0) {
        pcWideFxTiledSprite(sub, count, w, &b, e, otIndex, actor);
    }
#endif
}

void createFxTiledSprite(SpriteActorCore* actor) {
    Fx06Effect* e = (Fx06Effect*)allocateTaskPair(PC_HEAP_OF(Fx06Effect, sizeof(Fx06Effect)), actor->m6C_owner, fxTiledSprite_update, fxTiledSprite_draw, NULL);

    e->m48_actor = actor;
    actor->mAC_x5 = 1;
    e->m38_scroll.vx = 0;
    e->m38_scroll.vy = 0;
    e->m38_scroll.vz = 0;
}
