/* Display-only actor anchors, independent of the current animation's tile
 * offsets and dimensions. Read native matrices/registers without executing
 * additional GTE commands or changing the actor. */
#include "common.h"
#include "psyq.h"
#include "gte_pc.h"
#include "main/sprite.h"
#include "pc_interpolation.h"

extern MATRIX currentRenderingMatrix;

/* Enhanced sprite draws replace gtePrecisionViewOffset with the sprite's own
 * offset (including frame-dependent anchor shifts) around submitSpriteActor*.
 * Keep the camera's fractional view offset aside so interpolation anchors keep
 * full camera+16.16 precision without inheriting per-frame anchor offsets. */
static int spriteBaseOn;
static double spriteBase[3];

void pcSpriteInterpolationBase(const double* offset) {
    if (offset) {
        spriteBase[0] = offset[0];
        spriteBase[1] = offset[1];
        spriteBase[2] = offset[2];
        spriteBaseOn = 1;
    } else {
        spriteBaseOn = 0;
    }
}

void pcSpriteInterpolationPrim(void* owner, void* primitive, unsigned part) {
    SpriteActorCore* actor = owner;
    double position[3];
    double base[3] = {0.0, 0.0, 0.0};
    double camera[3];
    double h;
    s16 ix, iy, iz;
    s32 i;
    if (!pcInterpolationBuilding() || !actor || !actor->m20_object) return;
    ix = (s16)(actor->m0_position.vx >> 16);
    iy = (s16)(actor->m0_position.vy >> 16);
    iz = (s16)(actor->m0_position.vz >> 16);
    position[0] = (double)actor->m0_position.vx / 65536.0;
    position[1] = (double)actor->m0_position.vy / 65536.0;
    position[2] = (double)actor->m0_position.vz / 65536.0;
    if (position[0] - (double)ix < -2.0 || position[0] - (double)ix > 2.0) position[0] = (double)ix;
    if (position[1] - (double)iy < -2.0 || position[1] - (double)iy > 2.0) position[1] = (double)iy;
    if (position[2] - (double)iz < -2.0 || position[2] - (double)iz > 2.0) position[2] = (double)iz;
    if (spriteBaseOn) {
        base[0] = spriteBase[0];
        base[1] = spriteBase[1];
        base[2] = spriteBase[2];
    } else if (gtePrecisionEnabled()) {
        gtePrecisionViewOffsetGet(base);
    }
    for (i = 0; i < 3; i++)
        camera[i] = currentRenderingMatrix.t[i] + base[i] +
            (currentRenderingMatrix.m[i][0] * position[0] + currentRenderingMatrix.m[i][1] * position[1] +
             currentRenderingMatrix.m[i][2] * position[2]) / 4096.0;
    h = (u16)gteCfc2(26);
    if (camera[2] <= h / 2.0) {
        pcInterpolationKey(actor, actor->m20_object, part, primitive);
        return;
    }
    pcInterpolationPlacement(actor, actor->m20_object, part, primitive,
        (float)((s32)gteCfc2(24) / 65536.0 + h * camera[0] / camera[2]),
        (float)((s32)gteCfc2(25) / 65536.0 + h * camera[1] / camera[2]), (float)camera[2]);
}
