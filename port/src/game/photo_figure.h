/* Photo mode's figures, for the three photo_*.c: how one stands as it was
 * asked to, and where it shows in the picture. A drawing changes before its
 * upload, a Gear before its matrices are made. The next picture starts from
 * the game's own figures again. */
#ifndef PORT_GAME_PHOTO_FIGURE_H
#define PORT_GAME_PHOTO_FIGURE_H

#include "main/sprite.h"
#include "field_mecha/mecha.h"
#include "gte_pc.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "../system/photo.h"

void setSpriteActorAngle(SpriteActorCore* actor, s16 angle);
void setSpriteActorStaticFrame(SpriteActorCore* actor, s32 frame, s32 flipX, s32 x4);
extern Vec2s16 tpageLocationTable[8];

/* The drawings of a person, none for effects and other things that use the
 * same actors. Counted from 1: drawing 0 is empty. */
static inline int figurePoses(const SpriteActorCore* actor) {
    if (!actor || actor->m3C_x0_type != 1 || !actor->m20_object || !actor->m48_defaultAnimationBundle ||
        !actor->m58_startOfCurrentAnimation || !actor->m24_vramData || !actor->m24_vramData->m0_spriteData) return 0;
    return *(const u16*)actor->m24_vramData->m0_spriteData & 0x1FF;
}

/* A drawing's two flips can change even when the parts stay the same. */
static inline void figureFrame(const SpriteActorCore* actor, int id, int flipped) {
    photoFigureFrame(id, actor->m34_currentSpriteFrame, actor->m3C_x3_flipX ^ !!flipped, actor->m3C_x4);
}

/* flipped: this place draws the actor's other side (pcBattleCameraMirrored). */
static inline void figureStand(SpriteActorCore* actor, int id, int flipped) {
    PhotoPose wish = photoPose(id);
    int count = figurePoses(actor);
    if (!count) return;
    if (wish.turn) {
        s16 angle = (s16)(actor->m80_angle + wish.turn * 0x200);
        /* Half a turn from straight ahead or straight away can end on the
         * same one of two sides. */
        if (wish.turn == 4 && actor->mA8_x14 == 0) angle = actor->mAC_x2_facing ? 0 : 0x800;
        setSpriteActorAngle(actor, angle);
    }
    if (wish.pose > 0 && wish.pose <= count) {
        int mirrored = !wish.mirrored != !flipped;
        photoFigureOwn(id, actor->m34_currentSpriteFrame, actor->m3C_x3_flipX ^ !!flipped);
        /* Neither the last drawing's own bends nor those of one that still
         * waits for its upload. */
        actor->m40_draw.raw |= 0x180000;
        setSpriteActorStaticFrame(actor, wish.pose, mirrored, actor->m3C_x4);
        actor->mAC_x2_facing = mirrored;
    }
    /* This is the request the upcoming upload will use. The field and
     * world map can already have stepped again by figureShown(). */
    figureFrame(actor, id, flipped);
}

/* A sprite's place in the view is made anew each time it is drawn. */
static inline void figureWait(SpriteActorCore* actor) {
    if (figurePoses(actor)) actor->m20_object->mC_matrix.t[2] = 0;
}

static inline int figureDrawn(const SpriteActorCore* actor) {
    return figurePoses(actor) && actor->m20_object->mC_matrix.t[2] > 0;
}

/* After the drawing, while its projection still stands. */
static inline void figuresBegin(int height) {
    int rows = pcVerticalCull ? (240 - height) / 2 : 0;
    PhotoLens lens = {(s32)gteCfc2(24) / 65536.0, (s32)gteCfc2(25) / 65536.0, gteCfc2(26) & 0xFFFF,
                      -pcWideView, -rows, 320 + pcWideView, height + rows};
    photoFiguresBegin(&lens);
}

/* For the panel's small pictures. */
static inline PhotoSheet figureSheet(const SpriteActorCore* actor) {
    const SpriteVramData* vram = actor->m24_vramData;
    PhotoSheet sheet = {(const u8*)vram->m0_spriteData, vram->m4_vramLocation.vx, vram->m4_vramLocation.vy,
                        vram->m8_clut.vx, vram->m8_clut.vy, actor->m3C_x5_blendMode, actor->m3C_x8, actor->m3C_x1B,
                        actor->mA8_x0 && actor->m7C_extra ? actor->m7C_extra->m18_vramLocations : NULL,
                        &tpageLocationTable[0].vx, actor->m3C_x4};
    /* A room draws some of its people in two halves, all but group 4 left
     * out and then all but group 3. */
    if (sheet.hidden == 0xF7) sheet.hidden = 0xE7;
    return sheet;
}

/* From where and how the actor was drawn: its feet are the drawing's own
 * middle, its head is the highest part's upper edge. */
static inline void figureShown(const SpriteActorCore* actor, int id, int flipped) {
    PhotoFigure figure = {.id = id, .poses = figurePoses(actor), .own = actor->m34_currentSpriteFrame,
                          .ownMirrored = actor->m3C_x3_flipX ^ !!flipped};
    const SpriteObject* object;
    double feet[3], head[3];
    int i, x, y, parts, top = 0, scale;
    if (!figure.poses) return;
    object = actor->m20_object;
    parts = actor->m40_draw.bits.x2_subSpriteCount;
    if (!parts && !photoPose(id).pose) return; /* the game shows nothing of it */
    if (actor->mA8_x14 < 3) figure.sides = 2 << actor->mA8_x14;
    figure.sheet = figureSheet(actor);
    for (i = 0; i < parts; i++) {
        const SubSprite* part = &object->m30_subSprites[i];
        int edge = actor->m3C_x4 ? -(part->m2_offsetY + part->m7_height + part->m9_heightAdjust) : part->m2_offsetY;
        if (edge < top) top = edge;
    }
    scale = 1 << actor->m40_draw.bits.x8;
    x = (actor->mAC_x2_facing ^ !!flipped ? object->m3C_anchorX : -object->m3C_anchorX) * scale;
    y = -object->m3D_anchorY * scale;
    for (i = 0; i < 3; i++) {
        const s16* row = object->mC_matrix.m[i];
        feet[i] = object->mC_matrix.t[i] + ((double)row[0] * x + (double)row[1] * y) / 4096;
        head[i] = feet[i] + (double)row[1] * top * scale / 4096;
    }
    photoFigureAdd(figure, feet, head);
}

static inline void gearShown(const sLoadedMechas* gear, int id, const MATRIX* view, int height) {
    PhotoFigure figure = {.id = id, .gear = 1, .sides = 8};
    const s32* at = gear->m4_bones->mC_localMatrix.t;
    double feet[3], head[3];
    int i;
    for (i = 0; i < 3; i++) {
        const s16* row = view->m[i];
        feet[i] = view->t[i] + ((double)row[0] * at[0] + (double)row[1] * at[1] + (double)row[2] * at[2]) / 4096;
        head[i] = feet[i] - (double)row[1] * height / 4096;
    }
    photoFigureAdd(figure, feet, head);
}

/* An eighth of a turn at a time, as adding to a bone's vy turns it. */
static inline void gearTurnPoint(SVECTOR* point, const s32* centre, int turn) {
    double x = point->vx - centre[0], z = point->vz - centre[2];
    while (turn-- > 0) {
        double was = x;
        x = (x + z) * 0.70710678118654752;
        z = (z - was) * 0.70710678118654752;
    }
    point->vx = (s16)(centre[0] + (s32)(x < 0 ? x - 0.5 : x + 0.5));
    point->vz = (s16)(centre[2] + (s32)(z < 0 ? z - 0.5 : z + 0.5));
}

/* A Gear, or a part it carries. Such a part follows the Gear's place, but
 * only some follow its direction. A cape hangs in the room, not on the Gear. */
static inline void gearTurn(sLoadedMechas* part, const sLoadedMechas* gear, int turn) {
    int i, k;
    part->m4A_flags &= ~PC_PHOTO_GEAR_TURNED;
    if (!turn || !part->m4_bones) return;
    part->m4A_flags |= PC_PHOTO_GEAR_TURNED;
    if (part == gear || part->m5D_attachRotation == 0) part->m4_bones->m54_rotationAngles.vy += turn * 0x200;
    for (i = 0; part->m114_cloths && i < part->m10D_num114; i++) {
        const sLoadedMechas_114* cape = &part->m114_cloths[i];
        if (cape->m0_boneIndex < 0 || !cape->m14_vertices) continue;
        for (k = 0; k < cape->m8_numVertices; k++)
            gearTurnPoint(&cape->m1C_chains[0][k].m4_position, gear->m4_bones->m5C_translation, turn);
    }
    /* A weapon's trail would reach from the old side to the new one. */
    for (i = 0; part->m110_trails && i < part->m10C_num110; i++) part->m110_trails[i].m0_boneIndex = -1;
}

#endif
