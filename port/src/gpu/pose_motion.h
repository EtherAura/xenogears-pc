#ifndef XG_POSE_MOTION_H
#define XG_POSE_MOTION_H

/* Short steps between two whole cel drawings. A sheet can replace every
 * cell on a step, leaving the packer's shared-cell in-between identical to
 * the next key. Follow local features of the two indexed drawings instead.
 * Work in native texels about the bottom centre; the actor supplies the
 * travel of that point separately, including facing and scale. */
#include "texture.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { MOTION_MAX = 144, MOTION_STEP = 4, MOTION_PAD = 2, MOTION_SCALE = 8, MOTION_RADIUS = 4,
       MOTION_GRID = (MOTION_MAX + 2 * MOTION_PAD) / MOTION_STEP + 1 };
typedef struct { float x, y; } PoseVector;

static int motionCel(const SpritePose* p) {
    return p->w > 0 && p->h > 0 && p->w <= MOTION_MAX && p->h <= MOTION_MAX && p->scale == MOTION_SCALE &&
           fabsf(p->a[1] - p->a[0]) == p->w && p->b[1] == p->b[0] &&
           p->a[2] == p->a[0] && fabsf(p->b[2] - p->b[0]) == p->h;
}

/* Native rows above the feet, with x in half texels about the centre. */
static int motionInk(const SpritePose* p, int x, int y) {
    x += p->w;
    y += p->h;
    const int s = MOTION_SCALE;
    return (unsigned)x < 2u * p->w && (unsigned)y < (unsigned)p->h
        ? p->indices[(y*s + s/2)*p->w*s + x*s/2] : 0;
}

/* A wing or a distant walker can move off the exact sample. motionBlock
 * compares opposite offsets on a half-texel grid, so it can follow a
 * displacement of MOTION_RADIUS whole texels. Check that reach both ways
 * so a small prop can't match a person. */
static int motionNearby(const SpritePose* a, const SpritePose* b, int w, int ink) {
    int nearInk = 0, same = 0;
    for (int y = -a->h; y < 0; ++y) for (int x = 1-w; x < w; x += 2) {
        int l = motionInk(a, x, y);
        if (!l) continue;
        int found = 0, match = 0;
        for (int j = -MOTION_RADIUS; j <= MOTION_RADIUS && !match; ++j)
            for (int i = -MOTION_RADIUS; i <= MOTION_RADIUS; ++i) {
                int r = motionInk(b, x+2*i, y+j);
                found |= r != 0;
                if (r == l) { match = 1; break; }
            }
        nearInk += found;
        same += match;
    }
    return 3*nearInk >= 2*ink && 4*same >= ink;
}

/* For a pair without an authored link, reject cuts and very different
 * silhouettes. Count native texel centres, aligned at the feet like the
 * motion search. A brief hit flash can change the palette, not the ink. */
static int motionRelated(const SpritePose* a, const SpritePose* b) {
    int inkA = 0, inkB = 0, overlap = 0;
    int coloursA[256] = {0}, coloursB[256] = {0};
    int w = a->w > b->w ? a->w : b->w, h = a->h > b->h ? a->h : b->h;
    for (int y = -h; y < 0; ++y) for (int x = 1-w; x < w; x += 2) {
        int l = motionInk(a, x, y), r = motionInk(b, x, y);
        if ((l | r) >= 256) return 0;
        if (l) { ++inkA; ++coloursA[l]; }
        if (r) { ++inkB; ++coloursB[r]; }
        overlap += l && r;
    }
    /* Sixty percent of the mean ink area still covers the wide, crouched
     * and standing drawings of a large enemy's breathing cycle. */
    int common = 0;
    for (int i = 1; i < 256; ++i)
        common += coloursA[i] < coloursB[i] ? coloursA[i] : coloursB[i];
    if (!overlap || !common) return 0;
    if (10 * overlap >= 3 * (inkA + inkB)) return 1;
    /* With less exact overlap require similar amounts of ink, at least
     * half the mean area in shared materials, and local support. */
    return inkA <= 2*inkB && inkB <= 2*inkA && 4*common >= inkA + inkB &&
           motionNearby(a, b, w, inkA) && motionNearby(b, a, w, inkB);
}

/* Allow only a little seam filling in an otherwise repeated drawing.
 * An authored in-between, including one with just a changed anchor, wins. */
static int motionRepeated(const SpritePose* t, const SpritePose* b) {
    if (t->w != b->w || t->h != b->h || t->scale != b->scale ||
        t->paletteSize != b->paletteSize ||
        (t->paletteSize && t->palette != b->palette &&
         (!t->palette || !b->palette || memcmp(t->palette, b->palette, (size_t)t->paletteSize * sizeof(uint32_t)) != 0)) ||
        memcmp(t->a, b->a, sizeof t->a) || memcmp(t->b, b->b, sizeof t->b)) return 0;
    int different = 0, visible = 0;
    for (int i = 0; i < b->w * b->h * MOTION_SCALE * MOTION_SCALE; i++) {
        if (t->indices[i] != b->indices[i]) {
            if (t->indices[i] && b->indices[i]) return 0; /* even a single changed colour is intentional */
            ++different;
        }
        visible += b->indices[i] != 0;
    }
    return visible && 500 * different <= visible;
}

/* A half-texel sample grid. Each candidate displacement compares the
 * neighbourhood half a step behind in A to half a step ahead in B. Keep
 * enough transparent border for both the search and the neighbourhood. */
enum { MOTION_BORDER = 3 * MOTION_RADIUS,
       MOTION_PITCH = 2 * (MOTION_MAX + 2 * MOTION_PAD + MOTION_BORDER) + 1 };
typedef struct { uint8_t cell[MOTION_PITCH * MOTION_PITCH]; } MotionSamples;
static void motionSamples(MotionSamples* s, const SpritePose* p, int w, int h) {
    int left = MOTION_BORDER + w - p->w, top = MOTION_BORDER + 2 * (h - MOTION_PAD - p->h);
    const int stride = p->w * MOTION_SCALE, step = MOTION_SCALE / 2;
    for (int y = 0; y < 2 * p->h; ++y)
        for (int x = 0; x < 2 * p->w; ++x)
            s->cell[(top + y) * MOTION_PITCH + left + x] = p->indices[(y * step + step / 2) * stride + x * step + step / 2];
}

static PoseVector motionBlock(const uint8_t* a, const uint8_t* b) {
    int best = 10000;
    PoseVector v = {0};
    for (int dy = -MOTION_RADIUS; dy <= MOTION_RADIUS; ++dy) {
        for (int dx = -MOTION_RADIUS; dx <= MOTION_RADIUS; ++dx) {
            int d = dx + dy * MOTION_PITCH, cost = dx * dx + dy * dy;
            for (int y = -MOTION_RADIUS; y <= MOTION_RADIUS && cost < best; ++y) {
                for (int x = -MOTION_RADIUS; x <= MOTION_RADIUS; ++x) {
                    int k = 2 * (y * MOTION_PITCH + x);
                    int l = a[k - d], r = b[k + d];
                    /* Keep the silhouette and internal ink lines. An index
                     * denotes a material, not an intensity to average. */
                    cost += (l != r) + 2 * ((!l) != (!r));
                }
            }
            if (cost < best) { best = cost; v = (PoseVector){(float)dx, (float)dy}; }
        }
    }
    return v;
}

typedef PoseVector PoseGrid[MOTION_GRID][MOTION_GRID];
/* The two search canvases can exceed a small platform thread's stack.
 * Reuse the scratch space on the drawing thread, never on the PNG loaders. */
static void motionTrack(PoseGrid grid, const SpritePose* a, const SpritePose* b, int w, int h) {
    static MotionSamples first, last;
    static PoseGrid raw;
    memset(&first, 0, sizeof first);
    memset(&last, 0, sizeof last);
    motionSamples(&first, a, w, h);
    motionSamples(&last, b, w, h);
    int cols = w / MOTION_STEP, rows = h / MOTION_STEP;
    for (int y = 0; y <= rows; ++y)
        for (int x = 0; x <= cols; ++x) {
            int k = (MOTION_BORDER + 2 * MOTION_STEP * y) * MOTION_PITCH + MOTION_BORDER + 2 * MOTION_STEP * x;
            raw[y][x] = motionBlock(first.cell + k, last.cell + k);
        }
    /* Adjacent patches share a joint. Smooth the motion there, never the
     * colours, so an uncertain feature cannot pull a hole in the figure. */
    for (int y = 0; y <= rows; ++y)
        for (int x = 0; x <= cols; ++x) {
            PoseVector sum = {0};
            int weight = 0;
            for (int j = y - 1; j <= y + 1; ++j)
                for (int i = x - 1; i <= x + 1; ++i) {
                    if (j < 0 || i < 0 || j > rows || i > cols) continue;
                    int n = (i == x ? 2 : 1) * (j == y ? 2 : 1);
                    sum.x += n * raw[j][i].x;
                    sum.y += n * raw[j][i].y;
                    weight += n;
                }
            grid[y][x] = (PoseVector){sum.x / weight, sum.y / weight};
        }
}

static PoseVector motionLerp(PoseVector a, PoseVector b, float t) {
    return (PoseVector){a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
}

/* Sample one side of the step at a time. No double outlines, intermediate
 * palette indices or baked colours. Inverse sampling visits every pixel. */
static void motionDraw(uint8_t* out, int w, int h, const PoseGrid grid, const SpritePose* p, float fraction) {
    const int s = MOTION_SCALE, block = MOTION_STEP * s, width = p->w * s, height = p->h * s;
    int left = (w * s - width) / 2, top = (h - MOTION_PAD) * s - height;
    float travel = (fraction < 0.5f ? -fraction : 1.0f - fraction) * s;
    for (int y = 0; y < h * s; ++y) {
        int j = y / block;
        float v = (y % block + 0.5f) / block;
        PoseVector l = motionLerp(grid[j][0], grid[j + 1][0], v);
        for (int x = 0; x < w * s; x += block) {
            int i = x / block + 1;
            PoseVector r = motionLerp(grid[j][i], grid[j + 1][i], v);
            for (int k = 0; k < block; ++k) {
                PoseVector d = motionLerp(l, r, (k + 0.5f) / block);
                /* Bias the bounded displacement above zero before rounding
                 * so a left or upward step rounds just like a right one. */
                int u = x + k - left + (int)(d.x * travel + block + 0.5f) - block;
                int t = y - top + (int)(d.y * travel + block + 0.5f) - block;
                *out++ = (unsigned)u < (unsigned)width && (unsigned)t < (unsigned)height ? p->indices[t * width + u] : 0;
            }
            l = r;
        }
    }
}
#endif
