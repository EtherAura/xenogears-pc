#ifndef PORT_GPU_PRESENT_MAP_H
#define PORT_GPU_PRESENT_MAP_H

#include <stdint.h>

/* The present pass maps the source, including any extra columns and
 * lines, onto dest in window pixels. Display (0,0) stays at the 4:3 picture. */
typedef struct {
    int32_t dest[4]; /* x, y, width, height */
    int32_t srcW, srcH, margin, top;
} PresentMap;

static inline int presentMapReady(const PresentMap* m) {
    return m->dest[2] > 0 && m->dest[3] > 0 && m->srcW > 0 && m->srcH > 0;
}

static inline int presentMapToDisplay(const PresentMap* m, float x, float y, float* dx, float* dy) {
    if (!presentMapReady(m)) return 0;
    *dx = (x - (float)m->dest[0]) * (float)m->srcW / (float)m->dest[2] - (float)m->margin;
    *dy = (y - (float)m->dest[1]) * (float)m->srcH / (float)m->dest[3] - (float)m->top;
    return 1;
}

static inline int presentMapToWindow(const PresentMap* m, float dx, float dy, float* x, float* y) {
    if (!presentMapReady(m)) return 0;
    *x = (dx + (float)m->margin) * (float)m->dest[2] / (float)m->srcW + (float)m->dest[0];
    *y = (dy + (float)m->top) * (float)m->dest[3] / (float)m->srcH + (float)m->dest[1];
    return 1;
}

#endif /* PORT_GPU_PRESENT_MAP_H */
