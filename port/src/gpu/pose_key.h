#ifndef XG_POSE_KEY_H
#define XG_POSE_KEY_H

#include <stddef.h>
#include <stdint.h>

/* Same little-endian keys as field_sprite_pose.py and field_sprite_tween.py.
 * With M = tween(A,B), the quarters are tween(A,M) and tween(M,B).
 * All three drawings use the original B reference frame. */
static inline uint64_t fnvBytes(uint64_t h, const void* data, size_t n) {
    const uint8_t* p = data;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * UINT64_C(0x100000001b3);
    return h;
}
static inline uint64_t fnvLE(uint64_t h, uint64_t value, int bytes) {
    for (int i = 0; i < bytes; i++) h = (h ^ (uint8_t)(value >> (8 * i))) * UINT64_C(0x100000001b3);
    return h;
}

static inline uint64_t spritePoseTween(uint64_t a, uint64_t b) {
    uint64_t h = fnvBytes(UINT64_C(0xcbf29ce484222325), "xgtween1", 8);
    return fnvLE(fnvLE(h, a, 8), b, 8);
}

#endif
