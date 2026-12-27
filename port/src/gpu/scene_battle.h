/* A battle hit can be dozens of overlapping cells. Collect the energy of
 * the cells drawn in this scene only, choosing the brightest cluster when
 * an attack has several targets. No timer or history to carry across cuts. */
#ifndef PORT_GPU_SCENE_BATTLE_H
#define PORT_GPU_SCENE_BATTLE_H

#include <math.h>
#include <stddef.h>

#include "scene_span.h"

typedef struct {
    float x, y, z, energy, red, green, blue;
    int count;
} BattleBurst;

typedef struct {
    BattleBurst burst[4];
} BattleImpacts;

/* A modulated sprite, in PS1 pixels relative to the drawing offset. Only
 * additive ABR 1 and 3 emit light (3 adds one quarter). Cap each cell's
 * area so that one large transparent quad cannot light the entire stage. */
static inline void battleSpark(BattleImpacts* hits, const SceneVertex v[4], int blend, int r, int g, int b) {
    if (blend != 1 && blend != 3) return;
    int peak = r > g ? r : g;
    if (b > peak) peak = b;
    if (!peak) return;
    float area = fabsf((v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y));
    float weight = fminf(48, area) * (blend == 1 ? 1.0f / 128 : 1.0f / 512);
    if (weight <= 0) return;
    float x = 0.25f * (v[0].x + v[1].x + v[2].x + v[3].x);
    float y = 0.25f * (v[0].y + v[1].y + v[2].y + v[3].y);
    float z = 0.25f * (v[0].z + v[1].z + v[2].z + v[3].z);
    if (z <= 0) return;
    for (int i = 0; i < 4; i++) {
        BattleBurst* s = &hits->burst[i];
        float e = s->energy;
        if (e > 0 && (fabsf(x * e - s->x) > 32 * e || fabsf(y * e - s->y) > 32 * e ||
                      fabsf(z * e - s->z) > 0.2f * s->z)) continue;
        float strength = weight * peak;
        s->energy += strength;
        s->x += strength * x;
        s->y += strength * y;
        s->z += strength * z;
        s->red += weight * r;
        s->green += weight * g;
        s->blue += weight * b;
        s->count++;
        return;
    }
}

/* View-space centre and range, modulation and power. The glow layer gives
 * the actual colour after texturing. Require a burst rather than an isolated
 * cell and let the light die with the last few sparks. */
static inline void battleLight(float out[2][4], const BattleImpacts* hits, float cx, float cy, float h, float gain) {
    const BattleBurst* best = NULL;
    for (int i = 0; i < 4; i++) {
        const BattleBurst* s = &hits->burst[i];
        if (s->count >= 3 && s->energy > 12 && (!best || s->energy > best->energy)) best = s;
    }
    if (!best || gain <= 0 || h <= 0) return;
    float e = best->energy, z = best->z / e;
    out[0][0] = (best->x / e - cx) * z / h;
    out[0][1] = (best->y / e - cy) * z / h;
    out[0][2] = z;
    out[0][3] = 2380;
    out[1][0] = best->red / e;
    out[1][1] = best->green / e;
    out[1][2] = best->blue / e;
    float t = fminf(1, (e - 12) / 132);
    out[1][3] = 13 * gain * t * t * (3 - 2 * t);
}

#endif
