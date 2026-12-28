/* Edge-length reuse and batched attribute equivalence: exact floats and fresh
 * per-draw metadata, thin/degenerate faces, winding and perspective depth. */
#include "../gp0.c"
#include <time.h>
static int checks;
#include "test/check.h"

static uint32_t randomWord(uint32_t* seed) {
    *seed = *seed * 1664525u + 1013904223u;
    return *seed;
}

static void randomFace(HiVertex v[3], uint32_t* seed, unsigned n) {
    for (int k = 0; k < 3; k++) {
        uint32_t* words = (uint32_t*)&v[k];
        for (size_t i = 0; i < sizeof(v[k]) / sizeof(*words); i++) words[i] = randomWord(seed);
        v[k].x = ((int)(randomWord(seed) % 131073) - 65536) / 16.0f;
        v[k].y = ((int)(randomWord(seed) % 65537) - 32768) / 32.0f;
        v[k].u = (float)((int)(randomWord(seed) % 65536) - 32768);
        v[k].v = (float)((int)(randomWord(seed) % 65536) - 32768);
        v[k].r = (float)(randomWord(seed) & 255);
        v[k].g = (float)(randomWord(seed) & 255);
        v[k].b = (float)(randomWord(seed) & 255);
        v[k].w = ldexpf(1 + (randomWord(seed) & 1023) / 1024.0f, (int)(n % 41) - 20);
    }
    if (n % 17 == 0) { v[2].x = v[0].x; v[2].y = v[0].y; }
    if (n % 19 == 0) v[2].y = v[0].y + 0.0001f;
    if (n % 23 == 0) v[n % 3].w = 0;
    if (n % 29 == 0) v[n % 3].w = -v[n % 3].w;
}

static void face(HiVertex v[3], unsigned n) {
    memset(v, 0, 3 * sizeof(*v));
    for (int i = 0; i < 3; i++) {
        v[i].x = (float)(n % 97) / 16 + (i == 1 ? 80.125f : i == 2 ? 17.5f : 0);
        v[i].y = (float)(n / 97) / 32 + (i == 2 ? (n % 13 ? 61.75f : .001f) : 0);
        v[i].u = i * 31; v[i].v = i == 2 ? 63 : 0;
        v[i].r = n % 255; v[i].g = i * 70; v[i].b = 248;
        v[i].w = 1 + (n % 11) / 8.0f + i / 4.0f;
        v[i].mode = DRAW_PRECISE | DRAW_SURFACE;
    }
    if (n % 29 == 0) v[2].y = v[0].y;
    if (n & 1) { HiVertex swap=v[1]; v[1]=v[2]; v[2]=swap; }
}

static int sealDepthReference(const HiVertex src[3], HiVertex out[21], unsigned perimeter) {
    int n = hiSeal(src, out, perimeter, 0);
    if (n <= 3 || !SCENE_Z_IS_DEPTH(src[0].z) || !(src[0].z > 0 && src[1].z > 0 && src[2].z > 0)) return n;
    double area = (double)(src[1].x - src[0].x) * (src[2].y - src[0].y) -
                  (double)(src[2].x - src[0].x) * (src[1].y - src[0].y);
    for (int k = 3; k < n; k++) {
        int corner = (k - 3) % 6;
        if (corner == 3 || corner == 5) {
            out[k].z = out[k - (corner == 3 ? 2 : 3)].z;
            continue;
        }
        double dx = out[k].x - src[0].x, dy = out[k].y - src[0].y;
        double l1 = (dx * (src[2].y - src[0].y) - dy * (src[2].x - src[0].x)) / area;
        double l2 = ((src[1].x - src[0].x) * dy - (src[1].y - src[0].y) * dx) / area;
        double inv = (1 - l1 - l2) / src[0].z + l1 / src[1].z + l2 / src[2].z;
        if (inv > 0 && isfinite(inv)) out[k].z = (float)(1 / inv);
    }
    return n;
}

static int clippedEdges(void) {
    HiVertex vertices[3] = {{.x = -10, .y = 10, .clipMax = 99 | (99u << 16)},
                            {.x = -12, .y = 70}, {.x = 80, .y = 10}};
    CHECK(visibleSeams(vertices, 7) == 6);
    CHECK(visibleSeams(vertices, 3) == 2);
    vertices[1].x = -1;
    CHECK(visibleSeams(vertices, 7) == 7);
    vertices[1].x = vertices[2].x = 110;
    CHECK(visibleSeams(vertices, 7) == 5);
    vertices[0].y = vertices[2].y = -4;
    CHECK(visibleSeams(vertices, 7) == 1);
    vertices[0].y = vertices[1].y = vertices[2].y = 110;
    CHECK(!visibleSeams(vertices, 7));
    vertices[0].mode = DRAW_FILL;
    CHECK(visibleSeams(vertices, 7) == 7);
    return 0;
}

/* The strips' depth reuses the attribute weights where a corner's offset is
 * the same in float and double, and the attributes' 1/w where the face's
 * depth is its w times a power of two (the game's perspective faces). Every
 * case and its near misses, against the original order; the counts show that
 * the faces reached each of them. */
static int stripDepths(void) {
    static const float ratios[7] = {4096, 4096 * SCENE_Z_LIT, 4096 * SCENE_Z_WET, 0.25f, 1, 3000, 4097};
    HiVertex v[3], actual[21], expected[21];
    uint32_t seed = 0x5EA1D;
    int exact = 0, rounded = 0, tied = 0, untied = 0, skipped = 0, winding[2] = {0};
    for (unsigned n = 0; n < 100000; n++) {
        randomFace(v, &seed, n);
        for (int k = 0; k < 3; k++) {
            float a = (int)(randomWord(&seed) >> 8) - 8388608, b = (int)(randomWord(&seed) >> 8) - 8388608;
            switch (n % 5) {
            case 1: v[k].x = a / 16384; v[k].y = b / 32768; break; /* off the snapping grid */
            case 2: v[k].x = a / 256; v[k].y = b / 256; break;     /* on it, as wide as it is exact */
            case 3: v[k].x = ldexpf(a, (int)(n / 5 % 80) - 20); v[k].y = ldexpf(b, (int)(n / 5 % 80) - 20); break;
            case 4: v[k].x = ldexpf(a, -10 - 8 * k); v[k].y = ldexpf(b, -26 + 8 * k); break;
            }
            v[k].z = v[k].w > 0 ? v[k].w * ratios[n % 7] : 1.0f + k;
        }
        if (n % 3 == 1) v[n / 3 % 3].z = nextafterf(v[n / 3 % 3].z, INFINITY);
        unsigned perimeter = n & 7;
        int count = gp0SealTriangle(v, actual, perimeter, 1);
        int reference = sealDepthReference(v, expected, perimeter);
        CHECK(count == reference);
        CHECK(!memcmp(actual, expected, (size_t)count * sizeof(*actual)));
        double area = (double)(v[1].x - v[0].x) * (v[2].y - v[0].y) - (double)(v[2].x - v[0].x) * (v[1].y - v[0].y);
        int edges = (perimeter & 1) + (perimeter >> 1 & 1) + (perimeter >> 2);
        if (fabs(area) >= 1e-6 && count < 3 + 6 * edges) skipped++;
        if (count > 3) {
            int same = 1;
            for (int k = 3; k < count; k++) {
                same &= (double)(actual[k].x - v[0].x) == (double)actual[k].x - v[0].x &&
                        (double)(actual[k].y - v[0].y) == (double)actual[k].y - v[0].y;
            }
            if (same) exact++; else rounded++;
            if (n % 3 != 1 && n % 7 < 5) tied++; else untied++;
            winding[area > 0]++;
        }
        count = gp0SealTriangle(v, actual, perimeter, 0);
        reference = hiSeal(v, expected, perimeter, 0);
        CHECK(count == reference);
        CHECK(!memcmp(actual, expected, (size_t)count * sizeof(*actual)));
    }
    CHECK(exact > 1000 && rounded > 1000 && tied > 1000 && untied > 1000);
    CHECK(skipped > 1000 && winding[0] > 1000 && winding[1] > 1000);
    return 0;
}

/* A face moved by whole pixels gets its strips moved as far, to the bit, wherever gp0SealMoves says so of the first
 * (gvkHiFace then takes the one in VRAM from the wide target's): on the snapping grid, off it, and with corners halfway
 * between two of its places, where it must not say so. */
static int movedFaces(void) {
    HiVertex v[3], w[3], first[21], second[21];
    uint32_t seed = 0x30BED;
    int same = 0, halfway = 0, far = 0;
    for (unsigned n = 0; n < 200000; n++) {
        randomFace(w, &seed, n);
        const float dx = (float)((int)(randomWord(&seed) % 1025) - 512), dy = (float)((int)(randomWord(&seed) % 1025) - 512);
        const unsigned perimeter = 1 + n % 7, kind = n % 5;
        int exact = 1;
        for (int k = 0; k < 3; k++) {
            float x = (float)((int)(randomWord(&seed) % 262144) - 131072), y = (float)((int)(randomWord(&seed) % 262144) - 131072);
            if (kind == 1) { w[k].x = x / 256; w[k].y = y / 256; }
            if (kind == 2) { w[k].x = x / 8192; w[k].y = y / 4096; }
            if (kind == 3) { w[k].x = (x + 0.5f) / 256; w[k].y = k < 2 ? 40 + 0.5f / 256 : (y + 0.5f) / 256; } /* the first edge is level */
            if (kind == 4) { w[k].x = x / 256 + (k ? 34000.0f : 0); w[k].y = y / 256; } /* too far for the grid */
            w[k].z = 200.0f + 90 * k;
            v[k] = w[k];
            v[k].x -= dx;
            v[k].y -= dy;
            exact &= v[k].x + dx == w[k].x && v[k].y + dy == w[k].y;
        }
        int count = gp0SealTriangle(w, first, perimeter, n & 1);
        if (!gp0SealMoves()) {
            if (kind == 3) halfway++;
            if (kind == 4) far++;
            continue;
        }
        CHECK(kind != 4 || count == 3);
        if (!exact) continue;
        CHECK(gp0SealTriangle(v, second, perimeter, n & 1) == count);
        for (int i = 0; i < count; i++) { second[i].x += dx; second[i].y += dy; }
        CHECK(!memcmp(first, second, (size_t)count * sizeof(*first)));
        same += count > 3;
    }
    CHECK(same > 80000 && halfway > 10000 && far > 10000);
    return 0;
}

/* Milliseconds for the production path over ready faces, scene depth on:
 * depth tied to w as the game's perspective faces have it, or of its own. */
static double depthTime(int tied) {
    static HiVertex faces[128][3];
    HiVertex out[21];
    for (unsigned n = 0; n < 128; n++) {
        face(faces[n], n);
        for (int i = 0; i < 3; i++) faces[n][i].z = tied ? faces[n][i].w * 4096.0f : 3000.0f + 700.0f * i;
    }
    volatile float sink = 0;
    clock_t start = clock();
    for (unsigned n = 0; n < 400000; n++) sink = out[gp0SealTriangle(faces[n % 128], out, 7, 1) - 1].z;
    (void)sink;
    return (double)(clock() - start) / CLOCKS_PER_SEC * 1000;
}

int main(void) {
    if (clippedEdges() || stripDepths() || movedFaces()) return 1;
    HiVertex v[3], actual[21], expected[21];
    for (unsigned n = 0; n < 12000; n++) {
        face(v, n);
        for (unsigned pass = 0; pass < 2; pass++) {
            for (int i = 0; i < 3; i++) {
                v[i].tex = n + pass * 17;
                v[i].clipMin = pass * 300; v[i].clipMax = n * 9;
                v[i].mode |= pass ? DRAW_DITHER : 0;
                v[i].sample[0] = n + pass * 10000;
            }
            int count = hiSeal(v, actual, n & 7, 1);
            int reference = hiSeal(v, expected, n & 7, 0);
            CHECK(count == reference);
            CHECK(!memcmp(actual, expected, (size_t)count * sizeof(*actual)));
            count = hiSeal(v, actual, n & 7, 2);
            CHECK(count == reference);
            CHECK(!memcmp(actual, expected, (size_t)count * sizeof(*actual)));
        }
    }
    uint32_t seed = 0x35A114, depthSeed = 0x147E20;
    for (unsigned n = 0; n < 100000; n++) {
        randomFace(v, &seed, n);
        int count = hiSeal(v, actual, n & 7, 2);
        int reference = hiSeal(v, expected, n & 7, 1);
        CHECK(count == reference);
        CHECK(!memcmp(actual, expected, (size_t)count * sizeof(*actual)));

        for (int i = 0; i < 3; i++) {
            v[i].z = ldexpf(1 + (randomWord(&depthSeed) & 1023) / 1024.0f, (int)(n % 29) + i - 14);
        }
        if (n % 31 == 0) v[0].z = SCENE_Z_NONE;
        if (n % 37 == 0) v[2].z = 0.0f;
        count = gp0SealTriangle(v, actual, n & 7, 1);
        reference = sealDepthReference(v, expected, n & 7);
        CHECK(count == reference);
        CHECK(!memcmp(actual, expected, (size_t)count * sizeof(*actual)));
    }
    clock_t start = clock();
    for (unsigned n = 0; n < 100000; n++) { face(v, n % 128); hiSeal(v, expected, 7, 1); }
    double direct = (double)(clock() - start) / CLOCKS_PER_SEC;
    start = clock();
    for (unsigned n = 0; n < 100000; n++) { face(v, n % 128); hiSeal(v, actual, 7, 2); }
    double cached = (double)(clock() - start) / CLOCKS_PER_SEC;
    printf("Seam reuse: %d checks; repeated faces scalar %.3f ms, batched %.3f ms\n", checks, direct * 1000, cached * 1000);
    double tied = depthTime(1), own = depthTime(0);
    printf("Seam strips with scene depth, 400000 faces: depth tied to w %.3f ms, its own %.3f ms\n", tied, own);
    return 0;
}
