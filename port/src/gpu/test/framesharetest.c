/* The 4:3 frame behind a wide picture (vk.c HiTwin): random frames are drawn twice, once with every triangle in
 * both copies and once with those left out of the 4:3 one that nothing needs there. What is read of either copy, at
 * any point and at the end, must be the same words: scenes with depth, effects and multisampling, sprites in one copy
 * alone or in another place, textures read from the frame itself, and every kind of transfer in and out of it. */
#include <math.h>
#include <stdlib.h>

#include "common.h"
#include "gpu/vk_internal.h"
#include "system/env.h"
#include "test/env.h"
static int checks;
#include "test/check.h"

enum { FW = 212, FH = 124, MARGIN = 12, WW = FW + 2 * MARGIN, MAX_N = 5, SPILL = 32, FRAMES_DRAWN = 5, COMMANDS = 120, BESIDE = 256 };

typedef struct { uint32_t* words; size_t used, size, at; int compare, bad; } Reads;

static uint32_t rngState;
static uint32_t rnd(uint32_t below) {
    rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5;
    return rngState % below;
}
static float place(int from, int to) { /* a corner: on a whole pixel, on a quarter or anywhere */
    int whole = from + (int)rnd((uint32_t)(to - from));
    uint32_t kind = rnd(4);
    return (float)whole + (kind == 0 ? 0 : kind == 1 ? (float)rnd(4) / 4 : (float)rnd(256) / 256);
}

static struct { VRect r, wide; int dx, dy, n; uint32_t odd, own, direct, plain; int spill, late; uint32_t read, drawn; } fb; /* odd, own: one triangle in so many is in one copy or moved, or reads the frame;
 * direct: one of the textured ones in so many reads the copy of VRAM; plain: 1 none does, 2 there are none (the wide
 * list can then stay open); late: the other frame is not read yet, 2: the next triangle reads it;
 * read, drawn: the frames the open batch reads and draws, a bit each */

/* As gp0.c (batchTrack): a batch reads nothing it draws and draws over nothing it reads. */
static void batchUses(uint32_t read, uint32_t drawn) {
    if ((read & fb.drawn) || (drawn & fb.read)) {
        endBatch();
        fb.read = fb.drawn = 0;
    }
    fb.read |= read;
    fb.drawn |= drawn;
}
static uint32_t frameBit(int other) { return 1u << ((fb.r.y0 != 0) ^ other); }

static int readBack(Reads* reads, int wide, VRect r) {
    static uint32_t got[WW * FH * MAX_N * MAX_N];
    int n = fb.n, w = (r.x1 - r.x0 + 1) * n, h = (r.y1 - r.y0 + 1) * n;
    size_t count = (size_t)w * (size_t)h;
    CHECK(count <= SDL_arraysize(got));
    CHECK(gvkHiRead(wide, got, r.x0 * n, r.y0 * n, w, h));
    if (!reads->compare) {
        if (reads->used + count > reads->size) {
            reads->size = (reads->used + count) * 2;
            CHECK((reads->words = realloc(reads->words, reads->size * sizeof(uint32_t))) != NULL);
        }
        memcpy(reads->words + reads->used, got, count * sizeof(uint32_t));
        reads->used += count;
        return 0;
    }
    CHECK(reads->at + count <= reads->used);
    const uint32_t* want = reads->words + reads->at;
    for (size_t i = 0; i < count; i++) if (got[i] != want[i]) {
        if (!reads->bad++) fprintf(stderr, "%s copy, pixel %d,%d of %dx: %08x, not %08x\n", wide ? "the wide" : "the 4:3",
                                   r.x0 * n + (int)(i % (size_t)w), r.y0 * n + (int)(i / (size_t)w), n, got[i], want[i]);
        break;
    }
    reads->at += count;
    return 0;
}

static uint32_t corner(int x, int y) { return ((uint32_t)x & 0xFFFFu) | (uint32_t)y << 16; }

/* The same triangles in both copies, or in one, or `moved` pixels to the side in the wide one, right of column `from`.
 * SPILL: the 4:3 ones are clipped that far beside their frame. */
static void triangles(const HiVertex* at, int count, int copies, int moved, int from) {
    HiVertex v[6];
    if (!from) batchUses(0, frameBit(0));
    for (int wide = 1; wide >= 0; wide--) {
        if (!(copies >> wide & 1)) continue;
        VRect clip = wide ? fb.wide : fb.r;
        int spill = fb.spill;
        for (int i = 0; i < count; i++) {
            v[i] = at[i];
            v[i].x += (float)(fb.r.x0 + (wide ? fb.dx + moved : 0));
            v[i].y += (float)(fb.r.y0 + (wide ? fb.dy : 0));
            v[i].clipMin = corner(clip.x0 + (from ? from + (wide ? fb.dx : 0) : 0), clip.y0);
            v[i].clipMax = corner(clip.x1 + (wide ? 0 : spill), clip.y1);
            v[i].rasterShift = wide || moved ? 0 : corner(fb.dx, fb.dy & 0xFFFF);
        }
        if (wide) gvkHiDrawWide(v, count);
        else gvkHiDraw(v, count);
    }
}

static HiVertex look(uint32_t kind) {
    static const uint32_t extras[] = {0, 0, 0, DRAW_DITHER, DRAW_DITHER, DRAW_SET_MASK, DRAW_CHECK_MASK};
    HiVertex v = {.r = (float)rnd(256), .g = (float)rnd(256), .b = (float)rnd(256), .w = 1, .mode = extras[rnd(SDL_arraysize(extras))]};
    v.z = rnd(5) ? (float)(40 + rnd(400)) : SCENE_Z_NONE;
    if (kind == 1) v.mode |= DRAW_SURFACE | DRAW_PRECISE | (rnd(8) ? DRAW_SCENE_RASTER : 0);
    if (!rnd(3)) v.mode |= DRAW_SEMI | rnd(4) << DRAW_SEMI_SHIFT;
    return v;
}

static void triangle(void) {
    HiVertex v[3], base = look(rnd(4) != 0);
    int cx = (int)rnd(WW) - MARGIN, cy = (int)rnd(FH), far = 4 + (int)rnd(rnd(20) ? 24 : 160);
    uint32_t odd = rnd(fb.odd);
    int own = 0;
    fb.spill = rnd(60) ? 0 : SPILL;
    if (fb.plain < 2 && fb.late < 2 && !rnd(3) && rnd(fb.direct)) { /* 8-bit texels: beside the frames, from the 1x VRAM */
        base.mode |= DRAW_TEXTURED | (rnd(2) ? DRAW_RAW : 0);
        base.tex = 0x080u | BESIDE / 64 | (BESIDE / 16 | rnd(100) << 6) << 16;
        base.uvMax = corner(39, 39);
    } else if (fb.late == 2 || (!rnd(4) && !fb.plain)) { /* 15-bit texels of the copy of VRAM: beside the frame, or of a frame itself */
        own = fb.late < 2 && !rnd(fb.own);
        int other = fb.late == 2 || (!own && !fb.late && !rnd(6)), y = own ? fb.r.y0 : other ? 256 - fb.r.y0 : fb.r.y0 + (int)rnd(8);
        if (other) batchUses(frameBit(1), 0);
        base.mode |= DRAW_TEXTURED | (rnd(2) ? DRAW_RAW : 0);
        base.tex = 0x100u | (uint32_t)(own || other ? 0 : BESIDE / 64) | (uint32_t)(y / 256) << 4;
        base.uvMin = corner(0, y & 255);
        base.uvMax = corner(39, (y & 255) + 39);
    }
    for (int i = 0; i < 3; i++) {
        v[i] = base;
        v[i].x = place(cx - far, cx + far);
        v[i].y = place(cy - far, cy + far);
        if (rnd(2)) { v[i].r = (float)rnd(256); v[i].g = (float)rnd(256); }
        v[i].u = (float)(base.uvMin & 0xFFFF) + (float)rnd(40);
        v[i].v = (float)(base.uvMin >> 16) + (float)rnd(40);
        if ((base.mode & DRAW_PRECISE) && base.z != SCENE_Z_NONE && rnd(2)) v[i].z = (float)(40 + rnd(400));
        if (base.mode & DRAW_PRECISE) v[i].w = (float)(1 + rnd(3)) / 4;
    }
    if (own) endBatch(); /* it reads the frame's left side and draws right of that */
    triangles(v, 3, odd == 0 ? 1 : odd < 3 ? 2 : 3, odd == 3 && !own ? MARGIN : 0, own ? 40 : 0);
    if (own) {
        endBatch();
        fb.read = fb.drawn = 0;
    }
}

/* A sprite beside the 4:3 frame, in the wide one alone: multisampled, it parts a run of the scene's triangles there. */
static void sideSprite(void) {
    HiVertex base = look(0), v[3];
    fb.spill = 0;
    int x = rnd(2) ? -MARGIN : FW, y = (int)rnd(FH - MARGIN);
    for (int i = 0; i < 3; i++) {
        v[i] = base;
        v[i].x = (float)(x + (i == 1 ? MARGIN : 0));
        v[i].y = (float)(y + (i == 2 ? MARGIN : 0));
    }
    triangles(v, 3, 2, 0, 0);
}

/* A rectangle in one colour: a window, a fade. Its wide one can be the larger, or in another colour, and its 4:3 one
 * can reach beside the frame. */
static void rectangleFlat(void) {
    static const int at[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {0, 1}, {1, 1}};
    int whole = !rnd(3), x0 = whole ? 0 : (int)rnd(FW), y0 = whole ? 0 : (int)rnd(FH), x1 = whole ? FW : x0 + 1 + (int)rnd(40), y1 = whole ? FH : y0 + 1 + (int)rnd(30);
    int different = !rnd(8), beyond = !rnd(8) ? SPILL : 0;
    HiVertex base = look(0), v[6];
    base.mode &= ~DRAW_SCENE_RASTER;
    fb.spill = beyond;
    for (int copy = 1; copy >= 0; copy--) {
        int more = copy && whole ? MARGIN : 0;
        for (int i = 0; i < 6; i++) {
            v[i] = base;
            v[i].x = (float)(at[i][0] ? x1 + more + (copy ? 0 : beyond) : x0 - more);
            v[i].y = (float)(at[i][1] ? y1 : y0);
            if (copy && different) v[i].g = 255 - v[i].g;
        }
        triangles(v, 6, 1 << copy, 0, 0);
    }
}

static void clearFrame(void) {
    HiVertex v[6];
    static const int at[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {0, 1}, {1, 1}};
    float r = (float)rnd(256), g = (float)rnd(256), b = (float)rnd(256);
    gvkHiFrameClearing(fb.r);
    batchUses(0, frameBit(0));
    for (int wide = 0; wide < 2; wide++) {
        VRect to = wide ? fb.wide : fb.r;
        for (int i = 0; i < 6; i++) v[i] = (HiVertex){.x = (float)(at[i][0] ? to.x1 + 1 : to.x0), .y = (float)(at[i][1] ? to.y1 + 1 : to.y0),
                                                      .r = r, .g = g, .b = b, .w = 1, .mode = DRAW_FILL, .clipMax = corner(VRAM_W - 1, VRAM_H - 1)};
        if (wide) gvkHiDrawWide(v, 6);
        else gvkHiDraw(v, 6);
    }
    gvkHiFrameCleared(fb.r, fb.dx, fb.dy);
}

static VRect part(int w, int h) { /* of the frame */
    int x = (int)rnd((uint32_t)(FW - w + 1)), y = (int)rnd((uint32_t)(FH - h + 1));
    return (VRect){fb.r.x0 + x, fb.r.y0 + y, fb.r.x0 + x + w - 1, fb.r.y0 + y + h - 1};
}

static int transfer(Reads* reads) {
    static uint16_t words[WW * FH];
    int w = 4 + (int)rnd(40), h = 4 + (int)rnd(30);
    VRect in = part(w, h), out = {BESIDE + (int)rnd(20), fb.r.y0 + (int)rnd(20), 0, 0};
    out.x1 = out.x0 + w - 1; out.y1 = out.y0 + h - 1;
    VPiece a = {in, 0, 0}, b = {out, 0, 0}, c = {part(w, h), 0, 0};
    switch (rnd(10)) {
    case 0: gvkHiMove(&a, 1, &b, 1, w, h, rnd(4) == 0, 0); break;
    case 1: gvkHiMove(&b, 1, &a, 1, w, h, rnd(4) == 0, rnd(4) == 0); break;
    case 2: gvkHiMove(&a, 1, &c, 1, w, h, 0, 0); break;
    case 3:
        for (int i = 0; i < w * h; i++) words[i] = (uint16_t)rnd(65536);
        gvkHiLoad(in, words, w, rnd(2) ? HI_LOAD_REPLICATE : HI_LOAD_KEEP, 0, NULL, 0);
        gvkUpload(in, words, w);
        break;
    case 4: gvkCopy(0, in.x0, in.y0, 1, c.r.x0 + fb.dx, c.r.y0 + fb.dy, w, h); break; /* into the wide frame's middle */
    case 5: gvkCopy(1, in.x0 + fb.dx, in.y0 + fb.dy, 0, out.x0, out.y0, w, h); break;
    case 6: gvkCopy(1, (int)rnd(MARGIN), fb.wide.y0, 0, in.x0, in.y0, w, h); break;
    case 7: endBatch(); break;
    case 8: return readBack(reads, 0, rnd(2) ? fb.r : in);
    default: return readBack(reads, 1, fb.wide);
    }
    return 0;
}

static int program(uint32_t seed, int n, Reads* reads) {
    static uint16_t words[VRAM_W * (FH + 40)];
    fb.n = n;
    fb.read = fb.drawn = 0;
    const size_t vertexBytes = frameVertexBytes;
    rngState = seed * 2654435761u | 1;
    if (seed & 1) frameVertexBytes = 16000 + rnd(40000); /* batches end where the vertex buffer is full: in the same places both times */
    for (int i = 0; i < VRAM_W * (FH + 40); i++) words[i] = i % VRAM_W < BESIDE ? 0 : (uint16_t)rnd(65536);
    for (int slot = 0; slot < 2; slot++) {
        VRect rows = {0, slot * 256, BESIDE + 127, slot * 256 + FH + 39};
        gvkUpload(rows, words, VRAM_W);
        gvkHiLoad(rows, words, VRAM_W, HI_LOAD_REPLICATE, 0, NULL, 0);
        gvkUploadWide(rows, words, VRAM_W);
    }
    for (int f = 0; f < FRAMES_DRAWN; f++) {
        int y = (f & 1) * 256, inScene = 0;
        fb.r = (VRect){0, y, FW - 1, y + FH - 1};
        fb.dx = MARGIN; fb.dy = (int)(seed % 3) * 4;
        fb.wide = (VRect){0, y + fb.dy, WW - 1, y + fb.dy + FH - 1};
        const int calm = !rnd(3); /* the two copies' triangles are the same: the frame stays shared */
        fb.odd = calm ? 1u << 30 : rnd(3) ? 400 : 40;
        fb.own = rnd(3) ? 60 : 3;
        fb.plain = rnd(4) % 3;
        fb.direct = rnd(3) ? 30 : 3;
        if (rnd(8)) clearFrame();
        int begin = rnd(4) ? (int)rnd(COMMANDS / 3) : COMMANDS, end = begin + 5 + (int)rnd(COMMANDS), quiet = rnd(3) != 0, breaks = rnd(3) ? fb.plain == 2 ? 8 : 0 : 20, late = rnd(2) ? COMMANDS - 25 : 0;
        for (int i = 0; i < COMMANDS; i++) {
            if (i == begin) {
                VRect in = fb.r;
                if (rnd(2)) { in.y0 += 4; in.y1 -= 8; }
                CHECK(gvkSceneBegin(in, &fb.wide, fb.dx, in.y0 - fb.r.y0));
                inScene = 1;
            }
            if (i == end && inScene) {
                SceneParams p = {.dof = {.focus = 100, .gain = 2, .radius = 2}, .light = {.on = 1, .up = {0, -1, 0}, .screenZ = 40,
                                 .centerX = FW / 2, .centerY = FH / 2, .sun = {0.6f, -0.8f, 0}, .top = 0.3f, .shade = 0.5f, .focus = 100}};
                gvkSceneEnd(rnd(2) ? &p : NULL);
                inScene = 0;
            }
            gvkHiPacketBegin();
            fb.late = i < late;
            uint32_t kind = rnd(30);
            if (kind == 0 && !calm) sideSprite();
            else if (kind < 3 && !calm) rectangleFlat();
            else triangle();
            gvkHiPacketEnd();
            /* In a scene the game reads its frame seldom. */
            if (!quiet && !rnd(inScene ? 40 : 14)) CHECK(transfer(reads) == 0);
            if (breaks && !rnd((uint32_t)breaks)) gvkNativeBarrier(); /* as gp0.c: the wide list can stay open */
        }
        if (inScene) gvkSceneEnd(NULL);
        if (!rnd(3)) CHECK(readBack(reads, 0, fb.r) == 0);
        if (rnd(2)) CHECK(readBack(reads, 1, fb.wide) == 0);
        if (!rnd(4)) { /* the frame that is cleared next is still to be read */
            fb.late = 2;
            triangle();
        }
    }
    for (int slot = 0; slot < 2; slot++) {
        CHECK(readBack(reads, 0, (VRect){0, slot * 256, FW - 1, slot * 256 + FH - 1}) == 0);
        CHECK(readBack(reads, 0, (VRect){FW, slot * 256, BESIDE + 59, slot * 256 + FH - 1}) == 0);
        CHECK(readBack(reads, 1, (VRect){0, slot * 256 + fb.dy, WW - 1, slot * 256 + fb.dy + FH - 1}) == 0);
    }
    frameVertexBytes = vertexBytes;
    return 0;
}

int main(int argc, char** argv) {
    static const struct { int n, samples, color, seeds; } configs[] = {
        {2, 0, HIRES_COLOR_TRUE, 60}, {2, 4, HIRES_COLOR_TRUE, 60}, {3, 4, HIRES_COLOR_TRUE, 40}, {3, 0, HIRES_COLOR_DITHER_1X, 30},
        {4, 2, HIRES_COLOR_DITHER_HI, 30}, {5, 4, HIRES_COLOR_TRUE, 20}};
    int only = argc > 1 ? atoi(argv[1]) : 0, bad = 0;
    uint64_t left = 0;
    testSetEnv("XG_SETTINGS", "none");
    CHECK(gpuInit(NULL));
    gvkWideTouch(639);
    for (int k = 0; k < (int)SDL_arraysize(configs); k++) {
        int n = configs[k].n, samples = configs[k].samples;
        if (samples && !gvkMsaaSupported(samples)) samples = 0;
        hiresSetColor(configs[k].color);
        hiresSetUpscale(n);
        hiresSetSceneMsaaExact(1);
        hiresSetSceneMsaa(samples);
        CHECK(gvkHiConfigure(n, configs[k].color) == n);
        CHECK(hiresSceneMsaaNow() == samples);
        CHECK(sceneMakeNow(1));
        const int seeds = gvkHiFramesShared() ? configs[k].seeds : 2;
        for (uint32_t seed = 1; seed <= (uint32_t)seeds; seed++) {
            if (only && seed != (uint32_t)only) continue;
            Reads reads = {0};
            gvkHiFrameSharing(0);
            CHECK(program(seed, n, &reads) == 0); /* once more than is compared: what is made at its first use is there */
            reads.used = 0;
            CHECK(program(seed, n, &reads) == 0);
            uint64_t before = gvkHiFrameSharing(1);
            reads.compare = 1;
            CHECK(program(seed, n, &reads) == 0);
            left += gvkHiFrameSharing(1) - before;
            CHECK(reads.at == reads.used);
            if (reads.bad && ++bad <= 12) fprintf(stderr, "seed %u at %dx, %d samples, colours %d: %d reads differ\n", seed, n, samples, configs[k].color, reads.bad);
            free(reads.words);
        }
    }
    printf("framesharetest: %llu triangles left out, %d programs differ\n", (unsigned long long)left, bad);
    CHECK(!bad);
    CHECK(!gvkHiFramesShared() || only || left > 10000);
    gpuShutdown();
    SDL_Quit();
    printf("framesharetest: %d checks passed\n", checks);
    return 0;
}
