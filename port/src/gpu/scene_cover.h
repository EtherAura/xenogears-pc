/*
 * A painted view's scale (scene.c coverPainting): where each pixel of the
 * frame takes its picture from when the scene is scaled up at its end
 * (vk_scene.c, shaders/scene_cover.comp), and where a point of it lands.
 * What is drawn after the scene (text boxes, portraits, narration) is not
 * scaled: it stays where it was drawn.
 *
 * Lengths are PS1 pixels in SceneCover and the copy's pixels (n to a PS1
 * pixel) in SceneCoverMap, both from the frame's top left corner.
 */
#ifndef PORT_GPU_SCENE_COVER_H
#define PORT_GPU_SCENE_COVER_H

#include <math.h>

typedef struct {
    float zoom; /* the scale, both ways alike (0: no painted view, 1: as drawn) */
    float half; /* half the width shown, about the frame's middle, black beside it (0: the whole frame) */
    int hidden; /* the frame's last rows, which the display does not show */
} SceneCover;

typedef struct {
    int left, right;     /* the columns shown, left up to right; black beside them */
    float startX, startY; /* the point of the frame that lands on its corner */
    float step;          /* how far apart two neighbouring pixels' points are */
    int x, y, w, h;      /* the part of the frame those points and their neighbours lie in */
} SceneCoverMap;

/* The point of the frame shown at pixel d (its middle), along one axis. */
static inline float sceneCoverSource(float start, float step, int d) {
    return start + ((float)d + 0.5f) * step;
}

/* The fixed point of the scale: the middle of what the display shows. */
static inline float sceneCoverMiddle(int size, int hidden) {
    return 0.5f * (float)(size - hidden);
}

/* Where the scale takes a point of the scene, along one axis. */
static inline float sceneCoverPlace(float middle, float zoom, float at) {
    return middle + (at - middle) * (zoom > 1.0f ? zoom : 1.0f);
}

/* The part of 0..size-1 that the points of pixels from..to-1 lie in, each with its neighbours. */
static inline void sceneCoverSpan(float start, float step, int from, int to, int size, int* at, int* length) {
    int a = (int)floorf(sceneCoverSource(start, step, from)) - 1;
    int b = (int)floorf(sceneCoverSource(start, step, to - 1)) + 1;
    a = a < 0 ? 0 : a;
    b = b > size - 1 ? size - 1 : b;
    *at = a;
    *length = b - a + 1;
}

/* The map of a frame of w x h PS1 pixels at n; 0 when the frame stays as drawn. */
static inline int sceneCoverMap(const SceneCover* c, int w, int h, int n, SceneCoverMap* m) {
    float zoom = c->zoom > 1.0f ? c->zoom : 1.0f;
    float middleX = sceneCoverMiddle(w, 0) * (float)n, middleY = sceneCoverMiddle(h, c->hidden) * (float)n;
    m->left = 0;
    if (c->half > 0) {
        /* Never narrower than asked for: a part of a pixel is shown whole. */
        float left = floorf(middleX - c->half * (float)n);
        m->left = left > 0 ? (int)left : 0;
    }
    m->right = w * n - m->left;
    m->step = 1.0f / zoom;
    m->startX = middleX - middleX * m->step;
    m->startY = middleY - middleY * m->step;
    if (c->zoom <= 0 || w <= 0 || h <= 0 || n <= 0 || m->right <= m->left) return 0;
    sceneCoverSpan(m->startX, m->step, m->left, m->right, w * n, &m->x, &m->w);
    sceneCoverSpan(m->startY, m->step, 0, h * n, h * n, &m->y, &m->h);
    return zoom > 1.0f || m->left > 0;
}

#endif /* PORT_GPU_SCENE_COVER_H */
