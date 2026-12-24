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

#include "gpu_internal.h" /* SCENE_FIGURES, SCENE_DUST */

#define DUST_HEIGHT 84.0f
#define DUST_LIFE 60u    /* a puff's life, vblanks */
#define DUST_STEP 0.6f   /* a puff each step */
#define DUST_SIDE 0.1f   /* how far beside the line walked the feet land */
#define DUST_STRAY 0.06f /* and how far from there at most, each way */
#define DUST_MATCH 0.6f  /* the farthest a foot moves from one scene to the next */
#define DUST_RUN 0.1f    /* a run's speed (Fei in the fields: running 0.11, walking 0.03) */
#define DUST_PAUSE 30u   /* vblanks without a scene after which the feet start again */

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
} SceneDust;

static inline float dustRandom(SceneDust* dust) {
    dust->rng = dust->rng * 1664525u + 1013904223u;
    return (float)(dust->rng >> 8) / 16777216.0f;
}

/* A scene at vblank `now`: its room, the feet in it (room units) and where
 * the room's origin lies on the map (x and z). A new room starts with no puff. */
static inline void dustStep(SceneDust* dust, uint32_t now, int room, const float (*feet)[3], int count, const float origin[2]) {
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
