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

enum {
    MOTION_MAX = 144,
    MOTION_STEP = 4,
    MOTION_PAD = 2,
    MOTION_SCALE = 8,
    MOTION_RADIUS = 4,
    MOTION_REACH = 10,
    MOTION_GRID = (MOTION_MAX + 2 * MOTION_PAD) / MOTION_STEP + 1,
    MOTION_BORDER = 2 * MOTION_RADIUS + MOTION_REACH + 2,
    MOTION_PITCH = 2 * (MOTION_MAX + 2 * MOTION_PAD + MOTION_BORDER) + 1
};
typedef struct { float x, y; } PoseVector;
typedef PoseVector PoseGrid[MOTION_GRID][MOTION_GRID];

typedef struct {
    uint8_t cell[MOTION_PITCH * MOTION_PITCH];
} MotionSamples;

typedef struct {
    MotionSamples first, last;
    PoseGrid raw, smooth;
    float conf[MOTION_GRID][MOTION_GRID];
} MotionScratch;

typedef struct {
    int hasRgb;
    uint8_t rA[256], gA[256], bA[256], outA[256];
    uint8_t rB[256], gB[256], bB[256], outB[256];
} MotionPalette;

static void motionPaletteBuild(MotionPalette* pal, const SpritePose* a, const SpritePose* b) {
    memset(pal, 0, sizeof(*pal));
    if (!a->palette || a->paletteSize <= 0 || !b->palette || b->paletteSize <= 0) return;
    pal->hasRgb = 1;
    int na = a->paletteSize < 256 ? a->paletteSize : 256;
    int nb = b->paletteSize < 256 ? b->paletteSize : 256;
    for (int i = 1; i < na; ++i) {
        uint32_t c = a->palette[i];
        uint8_t r = (uint8_t)(c & 255u), g = (uint8_t)((c >> 8) & 255u), bl = (uint8_t)((c >> 16) & 255u);
        pal->rA[i] = r; pal->gA[i] = g; pal->bA[i] = bl;
        pal->outA[i] = ((77 * r + 150 * g + 29 * bl) >> 8) < 56;
    }
    for (int i = 1; i < nb; ++i) {
        uint32_t c = b->palette[i];
        uint8_t r = (uint8_t)(c & 255u), g = (uint8_t)((c >> 8) & 255u), bl = (uint8_t)((c >> 16) & 255u);
        pal->rB[i] = r; pal->gB[i] = g; pal->bB[i] = bl;
        pal->outB[i] = ((77 * r + 150 * g + 29 * bl) >> 8) < 56;
    }
}

/* Per-pixel mismatch cost: strong penalty for silhouette mismatch and
 * cel-ink-outline mismatch; perceptual RGB distance for 256-colour owned
 * palettes, exact index match for live PS1 CLUTs. */
static inline int motionPixelCost(const MotionPalette* pal, int l, int r) {
    if ((!l) != (!r)) return 48;
    if (!l) return 0;
    if (!pal->hasRgb) return l == r ? 0 : 16;
    int dr = (int)pal->rA[l] - (int)pal->rB[r]; if (dr < 0) dr = -dr;
    int dg = (int)pal->gA[l] - (int)pal->gB[r]; if (dg < 0) dg = -dg;
    int db = (int)pal->bA[l] - (int)pal->bB[r]; if (db < 0) db = -db;
    int d = (2 * dr + 4 * dg + db) >> 4;
    if (d > 24) d = 24;
    if (pal->outA[l] != pal->outB[r]) d += 12;
    return d;
}

static inline int motionSameMaterial(const MotionPalette* pal, int l, int r) {
    if (!l || !r) return 0;
    if (!pal->hasRgb) return l == r;
    int dr = (int)pal->rA[l] - (int)pal->rB[r]; if (dr < 0) dr = -dr;
    int dg = (int)pal->gA[l] - (int)pal->gB[r]; if (dg < 0) dg = -dg;
    int db = (int)pal->bA[l] - (int)pal->bB[r]; if (db < 0) db = -db;
    return (2 * dr + 4 * dg + db) <= 224 && pal->outA[l] == pal->outB[r];
}

static inline int motionBucket(const MotionPalette* pal, int isB, int idx) {
    if (!pal->hasRgb) return idx;
    int r = isB ? pal->rB[idx] : pal->rA[idx];
    int g = isB ? pal->gB[idx] : pal->gA[idx];
    int b = isB ? pal->bB[idx] : pal->bA[idx];
    int out = isB ? pal->outB[idx] : pal->outA[idx];
    return out ? 65 : (1 + ((r >> 6) << 4) + ((g >> 6) << 2) + (b >> 6));
}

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
        ? p->indices[(y * s + s / 2) * p->w * s + x * s / 2] : 0;
}

/* A wing or a wide-striding limb can move off the exact sample. The coarse-to-fine
 * tracker follows displacements up to MOTION_REACH whole texels. Check local
 * material support both ways so a small prop still cannot match a person. */
static int motionNearby(const SpritePose* a, const SpritePose* b, const MotionPalette* pal,
                        int swapped, int w, int ink) {
    int reach = pal->hasRgb ? MOTION_REACH : MOTION_RADIUS;
    int nearInk = 0, same = 0;
    for (int y = -a->h; y < 0; ++y) for (int x = 1 - w; x < w; x += 2) {
        int l = motionInk(a, x, y);
        if (!l) continue;
        int found = 0, match = 0;
        for (int j = -reach; j <= reach && !match; ++j)
            for (int i = -reach; i <= reach; ++i) {
                int r = motionInk(b, x + 2 * i, y + j);
                found |= r != 0;
                if (r && (swapped ? motionSameMaterial(pal, r, l) : motionSameMaterial(pal, l, r))) {
                    match = 1;
                    break;
                }
            }
        nearInk += found;
        same += match;
    }
    return 3 * nearInk >= 2 * ink && 4 * same >= ink;
}

/* For a pair without an authored link, reject cuts and very different
 * silhouettes. Count native texel centres, aligned at the feet like the
 * motion search. A brief hit flash can change the palette, not the ink. */
static int motionRelated(const SpritePose* a, const SpritePose* b) {
    MotionPalette pal;
    motionPaletteBuild(&pal, a, b);
    int inkA = 0, inkB = 0, overlap = 0;
    int coloursA[256] = {0}, coloursB[256] = {0};
    int w = a->w > b->w ? a->w : b->w, h = a->h > b->h ? a->h : b->h;
    for (int y = -h; y < 0; ++y) for (int x = 1 - w; x < w; x += 2) {
        int l = motionInk(a, x, y), r = motionInk(b, x, y);
        if ((l | r) >= 256) return 0;
        if (l) { ++inkA; ++coloursA[motionBucket(&pal, 0, l)]; }
        if (r) { ++inkB; ++coloursB[motionBucket(&pal, 1, r)]; }
        overlap += l && r;
    }
    int common = 0;
    int buckets = pal.hasRgb ? 66 : 256;
    for (int i = 1; i < buckets; ++i)
        common += coloursA[i] < coloursB[i] ? coloursA[i] : coloursB[i];
    if (!overlap || !common) return 0;
    if (10 * overlap >= 3 * (inkA + inkB) && (!pal.hasRgb || 4 * common >= inkA + inkB)) return 1;
    /* With less exact overlap require similar amounts of ink, at least
     * half the mean area in shared materials, and local support. */
    return inkA <= 2 * inkB && inkB <= 2 * inkA && 4 * common >= inkA + inkB &&
           motionNearby(a, b, &pal, 0, w, inkA) && motionNearby(b, a, &pal, 1, w, inkB);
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
static void motionSamples(MotionSamples* s, const SpritePose* p, int w, int h) {
    int left = MOTION_BORDER + w - p->w, top = MOTION_BORDER + 2 * (h - MOTION_PAD - p->h);
    const int stride = p->w * MOTION_SCALE, step = MOTION_SCALE / 2;
    for (int y = 0; y < 2 * p->h; ++y)
        for (int x = 0; x < 2 * p->w; ++x)
            s->cell[(top + y) * MOTION_PITCH + left + x] = p->indices[(y * step + step / 2) * stride + x * step + step / 2];
}

/* Two-stage coarse-to-fine block search:
 * 1. Coarse search over [-MOTION_REACH..+MOTION_REACH] at stride 2 native texels
 *    using a 5x5 sparse patch (fast, wide reach for swinging limbs/cloaks).
 * 2. Fine search over +-2 native texels around the coarse winner using the full
 *    9x9 patch, returning both the displacement and a match confidence weight. */
static PoseVector motionBlock(const uint8_t* a, const uint8_t* b, const MotionPalette* pal, float* outConf) {
    int bestCoarse = 1 << 29;
    int cx = 0, cy = 0;
    for (int dy = -MOTION_REACH; dy <= MOTION_REACH; dy += 2) {
        for (int dx = -MOTION_REACH; dx <= MOTION_REACH; dx += 2) {
            int d = dx + dy * MOTION_PITCH;
            int cost = (dx * dx + dy * dy) * 2;
            for (int y = -MOTION_RADIUS; y <= MOTION_RADIUS && cost < bestCoarse; y += 2) {
                for (int x = -MOTION_RADIUS; x <= MOTION_RADIUS; x += 2) {
                    int k = 2 * (y * MOTION_PITCH + x);
                    cost += motionPixelCost(pal, a[k - d], b[k + d]);
                }
            }
            if (cost < bestCoarse) { bestCoarse = cost; cx = dx; cy = dy; }
        }
    }
    int best = 1 << 29;
    int bestDx = cx, bestDy = cy;
    int y0 = cy - 2 < -MOTION_REACH ? -MOTION_REACH : cy - 2;
    int y1 = cy + 2 > MOTION_REACH ? MOTION_REACH : cy + 2;
    int x0 = cx - 2 < -MOTION_REACH ? -MOTION_REACH : cx - 2;
    int x1 = cx + 2 > MOTION_REACH ? MOTION_REACH : cx + 2;
    for (int dy = y0; dy <= y1; ++dy) {
        for (int dx = x0; dx <= x1; ++dx) {
            int d = dx + dy * MOTION_PITCH;
            int cost = (dx * dx + dy * dy) * 4;
            for (int y = -MOTION_RADIUS; y <= MOTION_RADIUS && cost < best; ++y) {
                for (int x = -MOTION_RADIUS; x <= MOTION_RADIUS; ++x) {
                    int k = 2 * (y * MOTION_PITCH + x);
                    cost += motionPixelCost(pal, a[k - d], b[k + d]);
                }
            }
            if (cost < best) { best = cost; bestDx = dx; bestDy = dy; }
        }
    }
    if (outConf) {
        int d = bestDx + bestDy * MOTION_PITCH;
        int ink = 0;
        for (int y = -MOTION_RADIUS; y <= MOTION_RADIUS; ++y) {
            for (int x = -MOTION_RADIUS; x <= MOTION_RADIUS; ++x) {
                int k = 2 * (y * MOTION_PITCH + x);
                ink += (a[k - d] != 0) + (b[k + d] != 0);
            }
        }
        *outConf = ink == 0 ? 0.05f : 0.25f + (float)ink / (float)(162 + best / 16);
    }
    return (PoseVector){(float)bestDx, (float)bestDy};
}

/* Re-entrant motion tracker. Pass a caller-owned/worker-owned MotionScratch
 * to avoid per-call allocation, or NULL for a temporary heap scratch. */
static void motionTrack(PoseGrid grid, const SpritePose* a, const SpritePose* b, int w, int h,
                        MotionScratch* scratch) {
    MotionScratch* sc = scratch ? scratch : (MotionScratch*)malloc(sizeof(MotionScratch));
    if (!sc) {
        memset(grid, 0, sizeof(PoseGrid));
        return;
    }
    MotionPalette pal;
    motionPaletteBuild(&pal, a, b);
    memset(&sc->first, 0, sizeof sc->first);
    memset(&sc->last, 0, sizeof sc->last);
    motionSamples(&sc->first, a, w, h);
    motionSamples(&sc->last, b, w, h);
    int cols = w / MOTION_STEP, rows = h / MOTION_STEP;
    for (int y = 0; y <= rows; ++y)
        for (int x = 0; x <= cols; ++x) {
            int k = (MOTION_BORDER + 2 * MOTION_STEP * y) * MOTION_PITCH + MOTION_BORDER + 2 * MOTION_STEP * x;
            sc->raw[y][x] = motionBlock(sc->first.cell + k, sc->last.cell + k, &pal, &sc->conf[y][x]);
        }
    /* Two-pass bilateral edge-preserving smoothing: smooths noise inside a limb
     * while preserving discontinuities between crossing limbs and letting empty
     * border blocks smoothly inherit adjacent limb velocity without tearing. */
    for (int pass = 0; pass < 2; ++pass) {
        const PoseGrid* src = pass == 0 ? (const PoseGrid*)&sc->raw : (const PoseGrid*)&sc->smooth;
        PoseVector (*dst)[MOTION_GRID] = pass == 0 ? sc->smooth : grid;
        for (int y = 0; y <= rows; ++y) {
            for (int x = 0; x <= cols; ++x) {
                PoseVector c = (*src)[y][x];
                int emptyCenter = sc->conf[y][x] < 0.1f;
                float sx = 0.0f, sy = 0.0f, wsum = 0.0f;
                for (int j = y - 1; j <= y + 1; ++j) {
                    for (int i = x - 1; i <= x + 1; ++i) {
                        if (j < 0 || i < 0 || j > rows || i > cols) continue;
                        PoseVector nb = (*src)[j][i];
                        float ws = (float)((i == x ? 2 : 1) * (j == y ? 2 : 1));
                        float wr = 1.0f;
                        if (!emptyCenter) {
                            float dx = nb.x - c.x, dy = nb.y - c.y;
                            wr = 1.0f / (1.0f + (dx * dx + dy * dy) * 0.25f);
                        }
                        float wt = ws * wr * sc->conf[j][i];
                        sx += wt * nb.x;
                        sy += wt * nb.y;
                        wsum += wt;
                    }
                }
                dst[y][x] = wsum > 0.0f ? (PoseVector){sx / wsum, sy / wsum} : c;
            }
        }
    }
    if (!scratch) free(sc);
}

static PoseVector motionLerp(PoseVector a, PoseVector b, float t) {
    return (PoseVector){a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
}

/* Bidirectional divergence-guided indexed warping:
 * - Rigid/consistent pixels sample cleanly from both endpoints with no double
 *   outlines, invented palette indices, or baked colours.
 * - Diverging regions (disocclusions, e.g. swinging arm uncovering torso) pull
 *   from B immediately instead of rubber-stretching A until t=0.5.
 * - Converging regions (occlusions) hold A until covered.
 * - When A and B carry distinct owned palettes, restrict sampling to the
 *   endpoint whose palette the output SpritePose declares. */
static void motionDraw(uint8_t* out, int w, int h, const PoseGrid grid,
                       const SpritePose* a, const SpritePose* b, float fraction) {
    const int s = MOTION_SCALE, block = MOTION_STEP * s;
    int canBidirectional = (a->palette == b->palette && a->paletteSize == b->paletteSize);
    if (!canBidirectional) {
        const SpritePose* p = fraction < 0.5f ? a : b;
        const int width = p->w * s, height = p->h * s;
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
                    int u = x + k - left + (int)(d.x * travel + block + 0.5f) - block;
                    int t = y - top + (int)(d.y * travel + block + 0.5f) - block;
                    *out++ = (unsigned)u < (unsigned)width && (unsigned)t < (unsigned)height
                                 ? p->indices[t * width + u] : 0;
                }
                l = r;
            }
        }
        return;
    }
    const int wA = a->w * s, hA = a->h * s;
    const int wB = b->w * s, hB = b->h * s;
    const int leftA = (w * s - wA) / 2, topA = (h - MOTION_PAD) * s - hA;
    const int leftB = (w * s - wB) / 2, topB = (h - MOTION_PAD) * s - hB;
    const float travelA = -fraction * s;
    const float travelB = (1.0f - fraction) * s;
    const int bias = (MOTION_REACH + 2) * s;
    const int preferB = fraction >= 0.5f;
    for (int y = 0; y < h * s; ++y) {
        int j = y / block;
        float v = (y % block + 0.5f) / block;
        PoseVector l = motionLerp(grid[j][0], grid[j + 1][0], v);
        for (int x = 0; x < w * s; x += block) {
            int i0 = x / block, i = i0 + 1;
            PoseVector r = motionLerp(grid[j][i], grid[j + 1][i], v);
            /* Cell flow divergence in native texels per native texel. */
            float div = ((grid[j][i].x - grid[j][i0].x + grid[j + 1][i].x - grid[j + 1][i0].x) +
                         (grid[j + 1][i0].y - grid[j][i0].y + grid[j + 1][i].y - grid[j][i].y)) *
                        (0.5f / (float)MOTION_STEP);
            int disocclude = div > 0.35f;
            int occlude = div < -0.35f;
            for (int k = 0; k < block; ++k) {
                PoseVector d = motionLerp(l, r, (k + 0.5f) / block);
                int ua = x + k - leftA + (int)(d.x * travelA + bias + 0.5f) - bias;
                int ta = y - topA + (int)(d.y * travelA + bias + 0.5f) - bias;
                int ub = x + k - leftB + (int)(d.x * travelB + bias + 0.5f) - bias;
                int tb = y - topB + (int)(d.y * travelB + bias + 0.5f) - bias;
                uint8_t ia = (unsigned)ua < (unsigned)wA && (unsigned)ta < (unsigned)hA
                                 ? a->indices[ta * wA + ua] : 0;
                uint8_t ib = (unsigned)ub < (unsigned)wB && (unsigned)tb < (unsigned)hB
                                 ? b->indices[tb * wB + ub] : 0;
                uint8_t chosen;
                if (ia == ib) chosen = ia;
                else if (disocclude) chosen = ib ? ib : (!preferB ? ia : 0);
                else if (occlude) chosen = ia ? ia : (preferB ? ib : 0);
                else chosen = preferB ? ib : ia;
                *out++ = chosen;
            }
            l = r;
        }
    }
}
#endif
