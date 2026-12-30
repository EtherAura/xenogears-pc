#include "pc_gameplay.h"
#include "pc_pad.h"
#include "psyq.h"

s32 pcWorldWalkAngle(u16 held, s32 yaw, s32 direction) {
    float x, y;

    if (!pcGameplayStickWalk()) return direction;
    held &= 0xF000;
    if (!held || (held & 0x5000) == 0x5000 || (held & 0xA000) == 0xA000) return direction;
    if (!pcPadStick(0, held, &x, &y)) return direction;

    /* Undo the pad's axis scale. Up (-y) is zero, right (+x) a quarter turn. */
    return (yaw + ratan2((s32)(x * 32768), (s32)(-y * 32768))) & 0xFFF;
}
