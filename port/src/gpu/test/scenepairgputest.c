/* Compare the two display copies with independent draws, lighting, depth
 * of field and particles. Read the complete words, including coverage,
 * mask and the pixels just outside the inset. */
#include "gpu/vk_internal.h"
#include "system/env.h"
#include "test/env.h"
static int checks;
#include "test/check.h"

/* An odd width leaves half a 24-column block at 12x. */
enum { GRID = 16, SIDE = GRID * 2, MARGIN = 8, WIDTH = SIDE + 2 * MARGIN + 1, MAX_SCALE = 12 };
typedef struct {
    uint32_t narrow[SIDE * SIDE * MAX_SCALE * MAX_SCALE];
    uint32_t wide[WIDTH * SIDE * MAX_SCALE * MAX_SCALE];
} Picture;

static void square(int x, int y, int offset, int index, int wide, int different) {
    static const int corners[6][2] = {{0, 0}, {2, 0}, {0, 2}, {2, 0}, {2, 2}, {0, 2}};
    HiVertex v[6];
    for (int i = 0; i < 6; i++) {
        v[i] = (HiVertex){
            .x = x + corners[i][0] + (wide ? offset : 0), .y = y + corners[i][1],
            .r = (index * 31) & 255, .g = (index * 91) & 255, .b = (index * 53) & 255,
            .mode = DRAW_SURFACE | DRAW_PRECISE | DRAW_DITHER,
            .clipMax = (wide ? WIDTH - 1 : SIDE - 1) | (SIDE - 1) << 16,
            .rasterShift = wide ? 0 : (uint32_t)offset, .w = 1.0f, .z = index % 3 ? 200.0f : 50.0f
        };
        /* Both puffs start on muted ground. Saturated tiles reject dust. */
        if (x >= 8 && x < 26 && y >= 20 && y < 28) v[i].r = v[i].g = v[i].b = 150;
        if (x == 12 && y < 12) v[i].z = -100; /* sprite next to a depth edge */
        if (different == 1) v[i].mode |= DRAW_SET_MASK;
        if (different == 2) v[i].r = 255.0f - v[i].r;
        if (different == 3) v[i].z = SCENE_Z_SHARP;
    }
    if (wide) gvkHiDrawWide(v, 6);
    else gvkHiDraw(v, 6);
}

static int render(int n, int offset, int paired, int particles, int dust, Picture* result) {
    VRect narrow = {0, 0, SIDE - 1, SIDE - 1}, wide = {0, 0, WIDTH - 1, SIDE - 1};
    uint16_t zero[WIDTH * SIDE] = {0};
    gvkUpload(narrow, zero, WIDTH);
    gvkUploadWide(wide, zero, WIDTH);
    gvkHiLoad(narrow, zero, WIDTH, HI_LOAD_REPLICATE, 0, NULL, 0);
    CHECK(gvkSceneBegin(narrow, &wide, offset, 0));
    CHECK(vk.scene.targets == 2);
    FrameCtx* ctx = frame();
    uint32_t start = ctx->queryUsed;
    for (int i = 0; i < GRID * GRID; ++i) {
        int x = (i % GRID) * 2, y = (i / GRID) * 2;
        if (paired) gvkHiPacketBegin();
        /* In the last three squares, only the mask, colour or depth differs. */
        square(x, y, offset, i, 0, i - (GRID * GRID - 4));
        square(x, y, offset, i, 1, 0);
        if (paired) gvkHiPacketEnd();
    }
    /* Cover the last column of the wide target, outside the inset. */
    square(WIDTH - 2, 0, 0, 7, 1, 0);
    VkPipeline blur = vk.scene.dofPair, particle = vk.scene.particlePair;
    VkPipeline light = vk.scene.lightPair, dusty = vk.scene.lightDustPair;
    if (!paired) {
        vk.scene.dofPair = vk.scene.particlePair = VK_NULL_HANDLE;
        vk.scene.lightPair = vk.scene.lightDustPair = VK_NULL_HANDLE;
    }
    SceneParams scene = {
        .dof = {.focus = 100, .gain = 2, .radius = 2, .tilt = 1, .bokeh = 0.5f},
        .light = {.on = 1, .up = {0, -1, 0}, .screenZ = 40, .centerX = SIDE / 2, .centerY = SIDE / 2,
                  .sun = {0.6f, -0.8f, 0}, .shadow = 0.4f, .top = 0.3f, .shade = 0.5f, .figureLight = 1,
                  .focus = 100, .particles = particles, .particleSize = 1, .particleTime = 1, .particleBox = 250,
                  /* Overlapping puffs from both words of the visibility mask. */
                  .dustCount = dust ? 33 : 0, .dustSize = 0.5f, .dustCover = 0.9f,
                  .dust = {{-12, 15, 90, 0.3f, 1, 0.2f}, [32] = {15, 20, 95, 0.4f, 1, 0.7f}},
                  .roomRot = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}
    };
    if (!particles && !dust) {
        /* Cast shadows also run alone, without the surface passes. */
        scene.light.top = scene.light.shade = 0;
        scene.light.figureLight = 0;
    }
    gvkSceneEnd(&scene);
    vk.scene.dofPair = blur;
    vk.scene.particlePair = particle;
    vk.scene.lightPair = light;
    vk.scene.lightDustPair = dusty;
    /* A shared triangle is submitted once for two targets. Check the
     * accounting on devices with timestamps, including the ordered path. */
    if (frame() == ctx && ctx->queryUsed > start) {
        uint32_t total = 0;
        for (uint32_t q = start; q < ctx->queryUsed; q += 2) {
            int kind = ctx->queryKind[q / 2];
            if (kind != GT_HIRES && kind != GT_HIWIDE) continue;
            const HiPassStats* stats = &ctx->passStats[q / 2];
            CHECK(stats->tris && stats->pairs <= stats->tris);
            CHECK(!stats->pairs || (paired && stats->interlock && !stats->ordered));
            CHECK(!stats->native || vk.hiColor == HIRES_COLOR_TRUE);
            total += stats->tris + stats->pairs;
        }
        CHECK(total == 4 * GRID * GRID + 2);
    }
    CHECK(gvkHiRead(0, result->narrow, 0, 0, SIDE * n, SIDE * n));
    CHECK(gvkHiRead(1, result->wide, 0, 0, WIDTH * n, SIDE * n));
    return 0;
}

/* The general and specialized shaders must agree with independent draws. */
static int compareLight(int n, int offset, int particles, int dust, const Picture* reference, Picture* paired) {
    VkPipeline clear = vk.scene.lightClearPair;
    for (int full = 0; full <= 1; ++full) {
        if (full) vk.scene.lightClearPair = VK_NULL_HANDLE;
        CHECK(render(n, offset, 1, particles, dust, paired) == 0);
        vk.scene.lightClearPair = clear;
        CHECK(!memcmp(reference->narrow, paired->narrow, SIDE * SIDE * n * n * sizeof(uint32_t)));
        CHECK(!memcmp(reference->wide, paired->wide, WIDTH * SIDE * n * n * sizeof(uint32_t)));
    }
    return 0;
}

static int compare(int n, int color, int offset) {
    static Picture reference, paired;
    hiresSetColor(color);
    hiresSetUpscale(n);
    CHECK(gvkHiConfigure(n, color) == n);
    CHECK(render(n, offset, 0, 1, 1, &reference) == 0);
    CHECK(compareLight(n, offset, 1, 1, &reference, &paired) == 0);
    CHECK(paired.narrow[(SIDE - 2) * n * SIDE * n + (SIDE - 6) * n] & 0x1000000u);
    if (color == HIRES_COLOR_TRUE) {
        CHECK(render(n, offset, 0, 0, 1, &reference) == 0);
        CHECK(memcmp(reference.narrow, paired.narrow, SIDE * SIDE * n * n * sizeof(uint32_t)));
        CHECK(render(n, offset, 0, 1, 0, &reference) == 0);
        CHECK(memcmp(reference.narrow, paired.narrow, SIDE * SIDE * n * n * sizeof(uint32_t)));
        CHECK(compareLight(n, offset, 1, 0, &reference, &paired) == 0);
        CHECK(render(n, offset, 0, 0, 0, &reference) == 0);
        CHECK(compareLight(n, offset, 0, 0, &reference, &paired) == 0);
    }
    return 0;
}

/* Move the layer grid one PS1 pixel under a fixed highlight. It lands
 * first at the start of a tile, then at the end of the preceding tile.
 * Both frames have partial edge tiles. Compare their common interior. */
enum { LENS_N = 4, LENS_SIDE = 64, CROP = 40 * LENS_N };
static void lensSquare(int start, int size, float z, int grey) {
    static const int corners[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
    HiVertex v[6];
    for (int i = 0; i < 6; i++) {
        v[i] = (HiVertex){
            .x = start + size * corners[i][0], .y = start + size * corners[i][1],
            .r = grey, .g = grey, .b = grey, .w = 1, .z = z,
            .mode = DRAW_SURFACE | DRAW_PRECISE,
            .clipMax = (LENS_SIDE - 1) | (LENS_SIDE - 1) << 16
        };
    }
    gvkHiDraw(v, 6);
}

static int highlight(int shift, int near, float radius, float bokeh, uint32_t* pixels) {
    VRect rect = {shift, shift, LENS_SIDE - 2 + shift, LENS_SIDE - 2 + shift};
    CHECK(gvkSceneBegin(rect, NULL, 0, 0));
    lensSquare(0, LENS_SIDE, near ? 100 : 200, 0);
    lensSquare(LENS_SIDE / 2, 1, near ? 50 : 200, 255);
    SceneParams p = {.dof = {.focus = 100, .gain = 2, .radius = radius, .bokeh = bokeh}};
    gvkSceneEnd(&p);
    int start = (LENS_SIDE * LENS_N - CROP) / 2;
    CHECK(gvkHiRead(0, pixels, start, start, CROP, CROP));
    return 0;
}

static int blurTiles(void) {
    static uint32_t plain[CROP * CROP], lit[CROP * CROP], shifted[CROP * CROP];
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetUpscale(LENS_N);
    CHECK(gvkHiConfigure(LENS_N, HIRES_COLOR_TRUE) == LENS_N);
    CHECK(highlight(0, 0, 2, 0, plain) == 0);
    CHECK(highlight(0, 0, 2, 1, lit) == 0);
    CHECK(memcmp(plain, lit, sizeof(lit))); /* the disc really lit the background */
    CHECK(highlight(1, 0, 2, 1, shifted) == 0);
    CHECK(!memcmp(lit, shifted, sizeof(lit)));
    /* At two layer pixels per PS1 pixel the disc reaches 13 pixels.
     * A pair of diagonal steps can each round up. Probe beyond the
     * ordinary blur on both diagonals and where they meet below. */
    CHECK(highlight(0, 0, 3.25f, 0, plain) == 0);
    CHECK(highlight(0, 0, 3.25f, 1, lit) == 0);
    CHECK(highlight(1, 0, 3.25f, 1, shifted) == 0);
    CHECK(!memcmp(lit, shifted, sizeof(lit)));
    int middle = CROP / 2 + LENS_N / 2;
    for (int side = -1; side <= 1; ++side) {
        int at = (middle + (side ? 10 : 20)) * CROP + middle + side * 18;
        CHECK(!(plain[at] & 0xFFFFFFu));
        CHECK(lit[at] & 0xFFFFFFu);
    }
    /* Near over sharp ground, reusing scratch last filled by the discs. */
    CHECK(highlight(0, 1, 2, 0, plain) == 0);
    CHECK(plain[(CROP / 2 - 1) * CROP + CROP / 2 - 1] & 0xFFFFFFu);
    CHECK(highlight(1, 1, 2, 0, shifted) == 0);
    CHECK(!memcmp(plain, shifted, sizeof(plain)));
    return 0;
}

/* Independent reference for the true-colour mean of the PS1 dither
 * pattern. Each offset occurs twice in the 4x4 matrix. */
static uint32_t meanChannel(int v) {
    int sum = 0;
    for (int d = -4; d <= 3; ++d) {
        int c = v + d;
        int level = (c < 0 ? 0 : c > 255 ? 255 : c) >> 3;
        sum += (level << 3) + (level >> 2);
    }
    return (sum + 4) >> 3;
}

static int ditherRamp(void) {
    enum { N = 2, STRIDE = N * SIDE };
    uint32_t pixels[STRIDE * STRIDE];
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetUpscale(N);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    for (int i = 0; i < 256; ++i) {
        HiVertex v[3];
        for (int j = 0; j < 3; ++j) {
            v[j] = (HiVertex){
                .x = 2 * (i % GRID + (j == 1)), .y = 2 * (i / GRID + (j == 2)), .w = 1,
                .r = i, .g = 255 - i, .b = (73 * i) & 255,
                .mode = DRAW_SURFACE | DRAW_PRECISE | DRAW_DITHER,
                .clipMax = (SIDE - 1) | (SIDE - 1) << 16
            };
        }
        gvkHiDraw(v, 3);
        gvkHiDrawWide(v, 3);
        /* Small disjoint runs, one row at a time. */
        if (i % GRID == GRID - 1) gvkBarrier();
    }
    for (int wide = 0; wide < 2; ++wide) {
        CHECK(gvkHiRead(wide, pixels, 0, 0, STRIDE, STRIDE));
        for (int i = 0; i < 256; ++i) {
            uint32_t rgb = meanChannel(i) | meanChannel(255 - i) << 8 | meanChannel((73 * i) & 255) << 16;
            CHECK(pixels[(i / GRID * STRIDE + i % GRID) * 2 * N] == (rgb | 0x02000000u));
        }
    }
    return 0;
}

/* Submit one triangle at a time for the reference. The batched draws
 * include a fill, overlapping fades, a clipped rectangle and a mask.
 * Read outside the rectangle too, to catch a shifted edge or overdraw. */
static int flatLayers(void) {
    enum { N = 4, SIZE = 72, STRIDE = N * SIZE };
    static uint32_t pixels[2][STRIDE * STRIDE];
    const uint32_t fade = DRAW_SEMI | (2u << DRAW_SEMI_SHIFT);
    hiresSetUpscale(N);
    hiresSetColor(HIRES_COLOR_TRUE);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    for (int wide = 0; wide <= 1; ++wide) {
        for (int batched = 0; batched <= 1; ++batched) {
            for (int i = 0; i < 7; ++i) {
                int x0 = i == 0 ? 0 : i == 3 ? 6 : 2;
                int y0 = i == 0 ? 0 : 3;
                int side = i == 0 ? SIZE : 64;
                HiVertex v[6];
                for (int k = 0; k < 6; ++k) v[k] = (HiVertex){
                    .x = x0 + (k & 1) * side, .y = y0 + (k == 2 || k >= 4) * side,
                    .w = 1, .r = i < 2 ? 235 : 97, .g = i < 2 ? 210 : 26, .b = 17,
                    .mode = i == 0 ? DRAW_FILL : i == 1 ? DRAW_SURFACE | DRAW_SET_MASK :
                            i == 6 ? DRAW_CHECK_MASK | DRAW_SET_MASK : fade,
                    .rasterShift = wide ? 0 : MARGIN,
                    .clipMin = i == 5 ? 31 : i == 6 ? 48 : 0, .clipMax = (SIZE - 1) | (SIZE - 1) << 16
                };
                for (int j = 0; j < 6; j += batched ? 6 : 3) {
                    if (wide) gvkHiDrawWide(v + j, batched ? 6 : 3);
                    else gvkHiDraw(v + j, batched ? 6 : 3);
                    if (!batched || i == 1) gvkBarrier();
                }
            }
            CHECK(gvkHiRead(wide, pixels[batched], 0, 0, STRIDE, STRIDE));
        }
        CHECK(!memcmp(pixels[0], pixels[1], sizeof(pixels[0])));
        /* Five-bit green expands to 214. Three layers each remove 24. */
        CHECK(pixels[1][12 * N * STRIDE + 12 * N] == (0x02000000u | (142u << 8)));
    }
    return 0;
}

/* Copy a band upward with a partial last step. Compare the entire
 * enhanced image, including the borders and the source left at the end. */
static int moveUp(void) {
    enum { N = 3, SIZE = 64, STRIDE = N * SIZE };
    static uint16_t words[SIZE * SIZE];
    static uint32_t before[STRIDE * STRIDE], after[STRIDE * STRIDE];
    VRect r = {0, 0, SIZE - 1, SIZE - 1};
    int saved = vk.moveUp;
    hiresSetUpscale(N);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    for (int i = 0; i < SIZE * SIZE; ++i) words[i] = (uint16_t)(i * 49157u);
    vk.moveUp = 1;
    for (int wide = 0; wide <= 1; ++wide) {
        if (wide) gvkUploadWide(r, words, SIZE);
        else gvkHiLoad(r, words, SIZE, HI_LOAD_REPLICATE, 0, NULL, 0);
        CHECK(gvkHiRead(wide, before, 0, 0, STRIDE, STRIDE));
        CHECK(before[4 * N * STRIDE + 3 * N] != before[11 * N * STRIDE + 3 * N]);
        if (wide) gvkCopy(1, 3, 11, 1, 3, 4, 53, 47);
        else {
            VPiece src = {.r = {3, 11, 55, 57}}, dst = {.r = {3, 4, 55, 50}};
            gvkHiMove(&src, 1, &dst, 1, 53, 47, 0, 0);
        }
        CHECK(gvkHiRead(wide, after, 0, 0, STRIDE, STRIDE));
        for (int y = 4 * N; y < 51 * N; ++y)
            memcpy(before + y * STRIDE + 3 * N, before + (y + 7 * N) * STRIDE + 3 * N, 53 * N * sizeof(*before));
        CHECK(!memcmp(before, after, sizeof(before)));
    }
    vk.moveUp = saved;
    return 0;
}

/* At 2x the lighting and blur share an extent. Take the smaller layers
 * first and check that neither can borrow the integer depth images. */
static int preparedSceneLayers(void) {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    uint64_t end = SDL_GetTicks() + 10000;
    do {
        hiRecoverImages();
        if (takeSceneLayer(108, 56, &image, &memory, &view)) break;
        SDL_Delay(1);
    } while (SDL_GetTicks() < end);
    CHECK(image && memory && view);
    destroyImage(&image, &memory, &view);
    CHECK(!takeSceneLayer(640, 448, &image, &memory, &view));
    for (int i = 1; i < SCENE_LIGHT_IMAGES - SCENE_LIGHT_GRID; ++i) {
        CHECK(takeSceneLayer(108, 56, &image, &memory, &view));
        destroyImage(&image, &memory, &view);
    }
    CHECK(!takeSceneLayer(108, 56, &image, &memory, &view));
    for (int i = 0; i < SCENE_LIGHT_GRID + 5; ++i) {
        CHECK(takeSceneLayer(432, 224, &image, &memory, &view));
        destroyImage(&image, &memory, &view);
    }
    /* The last unused layer is disposable under memory pressure. */
    testSetEnv("XG_TEST_HI_HEAP_PERCENT", "95");
    for (int i = 0; i < 60; ++i) hiRecoverImages();
    CHECK(!takeSceneLayer(432, 224, &image, &memory, &view));
    return 0;
}

/* A capture retires a canvas referenced by all three frame contexts.
 * The depth and scratch images can be replaced before the strips. */
static int captureImages(int n, int split, int rows) {
    int columns = split ? 512 : 640;
    const int sizes[][2] = {{320, 224}, {432, 224}, {320, 256}};
    const int order[] = {1, 0, 2};
    VkImage images[3];
    VkDeviceMemory memories[3];
    VkImageView views[3];
    const char* env = getenv("XG_TEST_HI_HEAP_PERCENT");
    char* saved = SDL_strdup(env ? env : "-1");
    testSetEnv("XG_TEST_HI_HEAP_PERCENT", split ? "72" : "10");
    char aspect[64];
    snprintf(aspect, sizeof(aspect), "%s", presentAspectText());
    if (vk.earlyCapture) {
        CHECK(presentSetAspectText("16:9"));
        gvkHiConfigure(0, HIRES_COLOR_TRUE);
        gvkRestoreWideWidth(0);
    }
    CHECK(gvkHiConfigure(n, HIRES_COLOR_TRUE) == n);
    VkImage capture = VK_NULL_HANDLE;
    if (vk.earlyCapture) {
        uint64_t end = SDL_GetTicks() + 10000;
        do {
            hiRecoverImages();
            capture = hiPreparedCapture(columns);
            if (!capture) SDL_Delay(1);
        } while (!capture && SDL_GetTicks() < end);
        CHECK(capture != VK_NULL_HANDLE && !vk.hiWide);
        /* Longer than one prediction window in total, with a confirmed
         * display between the two waits. No second allocation is needed. */
        for (int i = 0; i < 180; ++i) hiRecoverImages();
        int w = wideStartupWidth();
        CHECK(w > 320 && gvkWidePictureBegin(w, 240));
        gvkWidePictureEnd(0, 0, 320, 240, (w - 320) / 2);
        gvkWideTouch(split ? 431 : 639);
        CHECK(gvkHiWideWidth() == columns && gvkHiWideHeight() == VRAM_H);
        for (int i = 0; i < 240; ++i) hiRecoverImages();
        CHECK(hiPreparedCapture(columns) == capture);
        if (!vk.recycleWide) {
            /* The guessed field is still private before capture. */
            CHECK(!takeSceneLayer(108, 56, &images[0], &memories[0], &views[0]));
        }
        CHECK(presentSetAspectText(aspect));
    }
    VkDeviceMemory previous = vk.hiWideMemory;
    CHECK(previous != VK_NULL_HANDLE);
    gvkPrepareWideCapture(432, WIDE_SLOT_Y + WIDE_SLOT_H, 320, rows);
    if (capture) CHECK(vk.hiWide == capture && !hiPreparedCapture(columns));
    if (!vk.recycleWide) {
        /* Long enough to expire an unconfirmed startup prediction. */
        for (int i = 0; i < 120; ++i) hiRecoverImages();
        if (rows == 224) {
            CHECK(preparedSceneLayers() == 0);
        } else {
            /* An unfinished worker can still own the old field. In that
             * case the real capture allocates on demand. Either way, the
             * predicted layers must never escape to the wrong scene. */
            CHECK(!takeSceneLayer(108, 56, &images[0], &memories[0], &views[0]));
            CHECK(acquireImage32(&images[0], &memories[0], &views[0], 320 * n, rows * n));
            destroyImage(&images[0], &memories[0], &views[0]);
            CHECK(takeSceneLayer(108, rows / 4, &images[0], &memories[0], &views[0]) ||
                  makeSceneLayer(108, rows / 4, 1, 0, &images[0], &memories[0], &views[0]));
            destroyImage(&images[0], &memories[0], &views[0]);
        }
        gvkHiConfigure(0, HIRES_COLOR_TRUE);
        testSetEnv("XG_TEST_HI_HEAP_PERCENT", saved);
        SDL_free(saved);
        return 0;
    }
    /* Loading can go several vblanks without a new submission. */
    for (int i = 0; i < FRAMES + 2; i++) hiRecoverImages();
    CHECK(!vk.sceneBlock);
    for (int i = 0; i < FRAMES; i++) {
        recording();
        submitFrame(NULL, NULL);
    }
    CHECK(vk.sceneBlock == previous);
    if (split) {
        CHECK(vk.sceneBlockUsers == 4 && vk.hiWideH == WIDE_SLOT_Y + 2 * WIDE_SLOT_H);
        /* The wave follows the whole captures by nearly four seconds. */
        for (int i = 0; i < 230; i++) hiRecoverImages();
        gvkWideTouch(487);
        gvkPrepareWideCapture(WIDE_STRIP_W, vk.hiWideH + WIDE_SLOT_H, 0, WIDE_STRIP_H);
        CHECK(vk.hiWide == capture && vk.hiWideTailMemory == previous);
        CHECK(vk.hiWideTailW == WIDE_STRIP_W && gvkHiWideHeight() == WIDE_VIEW_Y);
    }
    for (int i = 0; i < 3; i++) {
        CHECK(acquireImage32(&images[i], &memories[i], &views[i], sizes[i][0] * n, sizes[i][1] * n));
        CHECK(memories[i] == previous);
    }
    for (int i = 0; i < 3; i++) {
        int k = order[i];
        CHECK(vk.sceneBlock == previous && vk.sceneBlockUsers == 3u + split - i);
        destroyImage(&images[k], &memories[k], &views[k]);
    }
    if (split) {
        CHECK(vk.sceneBlock == previous && vk.sceneBlockUsers == 1);
        gvkHiConfigure(0, HIRES_COLOR_TRUE);
    }
    CHECK(!vk.sceneBlock && !vk.sceneBlockUsers);
    testSetEnv("XG_TEST_HI_HEAP_PERCENT", saved);
    SDL_free(saved);
    return 0;
}

int main(void) {
    testSetEnv("XG_SETTINGS", "none");
    testSetEnv("XG_GPU_TIMING", "1");
    testSetEnv("XG_HIRES_STATS", "1");
#ifndef __ANDROID__
    CHECK(SDL_Init(SDL_INIT_VIDEO));
#endif
    CHECK(gpuInit(NULL));
    gvkWideTouch(639);
    CHECK(sceneMakeNow(1));
    if (dofScale(2) == 1) {
        int recycle = vk.recycleWide, early = vk.earlyCapture, prepare = vk.prepareScene;
        int light = sceneLighting(), dof = sceneDof();
        vk.recycleWide = 0;
        vk.earlyCapture = vk.prepareScene = 1;
        sceneSetLighting(2);
        sceneSetDof(2);
        CHECK(sceneLighting() == 2 && sceneDof() == 2);
        CHECK(captureImages(2, 0, 224) == 0);
        /* A 216-row world map replaces the predicted field. */
        CHECK(captureImages(2, 0, 216) == 0);
        sceneSetDof(dof);
        sceneSetLighting(light);
        vk.prepareScene = prepare;
        vk.earlyCapture = early;
        vk.recycleWide = recycle;
    }
    if (envTestFlag("XG_TEST_SCENE_12X") && vk.recycleWide) {
        CHECK(captureImages(10, 0, 224) == 0);
        if (vk.earlyCapture && vk.splitCapture) CHECK(captureImages(10, 1, 224) == 0);
    }
    CHECK(vk.scene.lightPair != VK_NULL_HANDLE);
    CHECK(vk.scene.lightClearPair != VK_NULL_HANDLE);
    CHECK(vk.scene.lightDustPair != VK_NULL_HANDLE);
    CHECK(compare(4, HIRES_COLOR_TRUE, MARGIN) == 0);
    /* Six source pixels are three whole dust groups at 4x, but shift
     * the 1x dither pattern by half its period. */
    CHECK(compare(4, HIRES_COLOR_DITHER_1X, MARGIN - 2) == 0);
    CHECK(compare(2, HIRES_COLOR_DITHER_HI, MARGIN) == 0);
    CHECK(compare(2, HIRES_COLOR_DITHER_HI, MARGIN - 1) == 0); /* separate dust groups */
    CHECK(compare(3, HIRES_COLOR_TRUE, MARGIN) == 0);
    CHECK(compare(3, HIRES_COLOR_DITHER_1X, MARGIN) == 0);
    CHECK(compare(3, HIRES_COLOR_DITHER_HI, MARGIN - 1) == 0); /* phases differ */
    CHECK(blurTiles() == 0);
    CHECK(ditherRamp() == 0);
    CHECK(flatLayers() == 0);
    CHECK(moveUp() == 0);
    /* The 12x VRAM images need a device with enough memory and extent. */
    if (envTestFlag("XG_TEST_SCENE_12X")) CHECK(compare(12, HIRES_COLOR_TRUE, MARGIN) == 0);
    gpuShutdown();
    SDL_Quit();
    printf("scenepairgputest: %d checks passed\n", checks);
    return 0;
}
