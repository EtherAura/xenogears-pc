#ifndef PORT_GPU_SCENE_DUST_H
#define PORT_GPU_SCENE_DUST_H

/*
 * Footstep dust (xg-rgcf.5.23): the characters' feet (their ground points)
 * matched from one scene to the next by nearness, how far each has gone, and
 * the puffs dropped along the way, left and right in turn: one a step when
 * running, now and then at a walk, fainter. scene.c gives the feet and draws
 * the puffs (light.comp dustOver).
 *
 * Feet and puffs are kept in the map's own coordinates (the room's with its
 * origin added), so a puff stays where it was dropped while the world map
 * moves under the player (pcSceneOrigin).
 *
 * Lengths are in characters' heights: DUST_HEIGHT room units, measured on Fei,
 * the same in the fields (whose matrix is times 3: 252 view units) and on the
 * world map. Speeds are heights a vblank.
 */

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "gear_contact.h"
#include "gpu_internal.h" /* SCENE_FIGURES, SCENE_DUST */

#define DUST_HEIGHT 84.0f
#define DUST_LIFE 60u    /* a puff's life, vblanks */
#define DUST_STEP 0.6f   /* a puff each step */
#define DUST_SIDE 0.1f   /* how far beside the line walked the feet land */
#define DUST_STRAY 0.06f /* and how far from there at most, each way */
#define DUST_MATCH 0.6f  /* the farthest a foot moves from one scene to the next */
#define DUST_RUN 0.1f    /* a run's speed (Fei in the fields: running 0.11, walking 0.03) */
#define DUST_PAUSE 30u   /* vblanks without a scene after which the feet start again */

/* The field's ten Gear slots. Keep the contacts separate from character
 * dust so neither the character step sequence nor its RNG changes. */
enum { DUST_GEARS = 10, DUST_PLANTS = 12 };
typedef struct {
    unsigned model;
    uint32_t seen;
    float x, z, height;
    int lifted[2];
} GearStride;

typedef struct {
    GearStride stride[DUST_GEARS];
    struct {
        float room[3], radius, seed;
        uint32_t born;
    } plant[DUST_PLANTS];
    int next;
} GearDust;

/* A lifted sole must return to within 2.5% of the Gear's height of the
 * shadow plane. The gap between that and the lift threshold absorbs the
 * uneven stance of a planted foot. Never infer a strike across a cut. */
static inline void gearDustStep(GearDust* dust, uint32_t now, unsigned slot, unsigned model,
                                const int root[3], int ground, float height, const GearSole soles[2]) {
    if (slot >= DUST_GEARS || height <= 0) return;
    GearStride* s = &dust->stride[slot];
    float dx = root[0] - s->x, dz = root[2] - s->z;
    if (s->height != height || s->model != model || now - s->seen > DUST_PAUSE ||
        dx * dx + dz * dz > 0.25f * height * height)
        s->lifted[0] = s->lifted[1] = 0;
    s->seen = now;
    s->model = model;
    s->height = height;
    s->x = (float)root[0];
    s->z = (float)root[2];
    for (int side = 0; side < 2; side++) {
        const GearSole* f = soles + side;
        if (!f->seen || f->gap > height * 0.35f) {
            s->lifted[side] = 0;
            continue;
        }
        if (f->gap > height * 0.065f) s->lifted[side] = 1;
        if (!s->lifted[side] || f->gap > height * 0.025f) continue;
        s->lifted[side] = 0;
        if (f->points < 3 || f->gap < -height * 0.08f) continue;
        int i = dust->next;
        dust->next = (i + 1) % DUST_PLANTS;
        dust->plant[i].room[0] = (f->left + f->right) * 0.5f;
        dust->plant[i].room[1] = (float)ground;
        dust->plant[i].room[2] = (f->back + f->front) * 0.5f;
        dust->plant[i].radius = 0.18f * height;
        dust->plant[i].born = now;
        dust->plant[i].seed = (float)((now + 37u * slot + 73u * (unsigned)side) & 255u);
    }
}

typedef struct {
    int room, count; /* the feet of the last scene, and the room they were in */
    uint32_t vblank, rng;
    float foot[SCENE_FIGURES][3], travel[SCENE_FIGURES];
    struct {
        float map[3];
        uint32_t born;
        float strength, seed; /* strength 0: none dropped yet */
    } puff[SCENE_DUST];
    int next;
    float fastest; /* the fastest foot of the last scene (the log) */
    GearDust gear;
} SceneDust;

static inline float dustRandom(SceneDust* dust) {
    dust->rng = dust->rng * 1664525u + 1013904223u;
    return (float)(dust->rng >> 8) / 16777216.0f;
}

/* A scene at vblank `now`: its room, the feet in it (room units) and where
 * the room's origin lies on the map (x and z). A new room starts with no puff. */
static inline void dustStep(SceneDust* dust, uint32_t now, int room, const float (*feet)[3], int count, const float origin[2]) {
    if (dust->room != room || now - dust->vblank > DUST_PAUSE) memset(&dust->gear, 0, sizeof(dust->gear));
    if (dust->room != room) {
        memset(dust->puff, 0, sizeof(dust->puff));
        dust->count = 0;
        dust->room = room;
    }
    if (now - dust->vblank > DUST_PAUSE) dust->count = 0;
    if (count > SCENE_FIGURES) count = SCENE_FIGURES;
    float dt = dust->count > 0 && now > dust->vblank ? (float)(now - dust->vblank) : 1.0f;
    const float height = DUST_HEIGHT, step = DUST_STEP * height, match = DUST_MATCH * height;
    float foot[SCENE_FIGURES][3], travel[SCENE_FIGURES];
    dust->fastest = 0;
    for (int k = 0; k < count; k++) {
        float* f = foot[k];
        f[0] = feet[k][0] + origin[0];
        f[1] = feet[k][1];
        f[2] = feet[k][2] + origin[1];
        int best = -1;
        float bestD2 = match * match;
        for (int j = 0; j < dust->count; j++) {
            float dx = f[0] - dust->foot[j][0], dz = f[2] - dust->foot[j][2];
            float d2 = dx * dx + dz * dz;
            if (d2 < bestD2) { bestD2 = d2; best = j; }
        }
        float moved = best >= 0 ? sqrtf(bestD2) : 0, before = best >= 0 ? dust->travel[best] : 0;
        travel[k] = before + moved;
        float speed = moved / height / dt;
        if (speed > dust->fastest) dust->fastest = speed;
        if (moved < 0.01f * height || floorf(travel[k] / step) == floorf(before / step)) continue;
        float run = (speed - 0.25f * DUST_RUN) / (0.75f * DUST_RUN);
        run = run < 0 ? 0 : run > 1 ? 1 : run;
        if (run < 0.5f && dustRandom(dust) > 0.5f) continue; /* at a walk, now and then */
        int i = dust->next;
        dust->next = (dust->next + 1) % SCENE_DUST;
        /* Beside the line walked, not on it: puffs on it run into one straight stripe. */
        float side = ((int)floorf(travel[k] / step) & 1 ? DUST_SIDE : -DUST_SIDE) * height / moved;
        dust->puff[i].map[0] = f[0] + (f[2] - dust->foot[best][2]) * side + (dustRandom(dust) * 2.0f - 1.0f) * DUST_STRAY * height;
        dust->puff[i].map[1] = f[1];
        dust->puff[i].map[2] = f[2] - (f[0] - dust->foot[best][0]) * side + (dustRandom(dust) * 2.0f - 1.0f) * DUST_STRAY * height;
        dust->puff[i].born = now;
        dust->puff[i].strength = 0.3f + 0.7f * run;
        dust->puff[i].seed = dustRandom(dust);
    }
    dust->count = count;
    memcpy(dust->foot, foot, (size_t)count * sizeof(foot[0]));
    memcpy(dust->travel, travel, (size_t)count * sizeof(travel[0]));
    dust->vblank = now;
}

#endif
