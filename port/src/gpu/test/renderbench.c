/* Offscreen renderer latency, including CPU work and a fence wait per frame.
 * No game, swapchain, audio, trace or pacing. Run with --gpu-tests=bench on
 * Android (Test Lab --gpu-defaults) or headless on a host. Compare like
 * devices and output fingerprints. No timing threshold is a test failure. */
#include <SDL3/SDL.h>
#include "common.h"
#ifdef bzero
#undef bzero
#endif
#include "psyq.h"
#include "gpu/vk_internal.h"
#include "test/env.h"
static int checks;
#include "test/check.h"

enum { W = 320, H = 224, WARM = 48, SAMPLES = 240, MAX_SCALE = 4 };

static void render(int phase) {
    /* Cover the entire target before drawing the moving layers. The same
     * texture page and coordinates are used at every internal scale. */
    POLY_FT4 q = {0};
    SetPolyFT4(&q);
    q.tpage = GetTPage(2, 0, 704, 0);
    setRGB0(&q, 96, 96, 96);
    setUVWH(&q, 0, 0, 32, 32);
    for (int y = 0; y < H; y += 32) {
        for (int x = 0; x < W; x += 32) {
            setXYWH(&q, x, y, 32, 32);
            DrawPrim(&q);
        }
    }
    for (int i = 0; i < 160; ++i) {
        int x = (i * 71 + phase * (1 + i % 3)) % W - 16;
        int y = (i * 43 + phase) % H - 16;
        setXYWH(&q, x, y, 32, 32);
        q.x2 += i % 13;
        setRGB0(&q, 64 + i, 160, 192 - i / 2);
        SetSemiTrans(&q, i % 4 == 0);
        DrawPrim(&q);
    }
    gpuVBlank();
    /* DrawSync(0) alone does not wait for Vulkan. Include all submissions
     * for this frame, even if the driver split a batch. */
    for (int i = 0; i < FRAMES; ++i) waitFrame(&vk.frames[i]);
}

/* Read the actual render target outside the timed loop. */
static int fingerprint(int scale, uint32_t* raw, uint32_t* rgb) {
    static uint32_t pixels[W * H * MAX_SCALE * MAX_SCALE];
    int count = W * H * scale * scale;
    if (scale == 1) {
        RECT area = {0, 0, W, H};
        StoreImage(&area, pixels);
        count /= 2; /* packed pairs of 16-bit pixels */
    } else {
        CHECK(gvkHiRead(0, pixels, 0, 0, W * scale, H * scale));
    }
    /* Raw words include mask and coverage bits. Across revisions these
     * can differ even where every visible colour is identical. */
    uint32_t mask = scale == 1 ? 0x7fff7fffu : 0x00ffffffu;
    uint32_t sum = 2166136261u, color = sum;
    int varied = 0;
    for (int i = 0; i < count; ++i) {
        sum = (sum ^ pixels[i]) * 16777619u;
        color = (color ^ (pixels[i] & mask)) * 16777619u;
        varied += ((pixels[i] ^ pixels[0]) & mask) != 0;
    }
    CHECK(varied > count / 2);
    *raw = sum;
    *rgb = color;
    return 0;
}

static int compare(const void* a, const void* b) {
    double x = *(const double*)a, y = *(const double*)b;
    return (x > y) - (x < y);
}

static int measure(int scale, int pass, uint32_t* reference) {
    hiresSetUpscale(scale);
    int copy = scale == 1 ? 0 : scale;
    CHECK(gvkHiConfigure(copy, HIRES_COLOR_DITHER_1X) == copy);
    /* Check for a stale or blank image as well as repeatability. Read this
     * different phase before warmup to keep readback out of the samples. */
    uint32_t raw, before, after;
    render(0);
    CHECK(fingerprint(scale, &raw, &before) == 0);
    for (int i = 0; i < WARM; ++i) render(i);
    double wall[SAMPLES], total = 0, gpu = 0;
    int valid = 0, over = 0;
    for (int i = 0; i < SAMPLES; ++i) {
        uint64_t submits = vk.statSubmits;
        uint64_t start = SDL_GetTicksNS();
        render(WARM + i);
        wall[i] = (SDL_GetTicksNS() - start) / 1e6;
        CHECK(vk.statSubmits > submits && gvkHiScale() == copy);
        total += wall[i];
        over += wall[i] > 1000.0 / 60;
        /* Pass timestamps are harvested several frames later. Keep a
         * separate aggregate, never subtract them from a wall sample. */
        double ms;
        if (gvkGpuTimingLast(&ms, NULL, 0) && ms > 0) {
            gpu += ms;
            ++valid;
        }
    }
    CHECK(fingerprint(scale, &raw, &after) == 0 && after != before);
    if (pass == 1) *reference = raw;
    CHECK(raw == *reference);
    qsort(wall, SAMPLES, sizeof(*wall), compare);
    printf("renderbench pass=%d scale=%d frames=%d hash=%08x wall_ms_mean=%.3f p50=%.3f p95=%.3f "
           "p99=%.3f over_16ms67=%d gpu_samples=%d", pass, scale, SAMPLES, (unsigned)raw,
           total / SAMPLES, wall[(SAMPLES - 1) / 2], wall[(95 * SAMPLES - 1) / 100],
           wall[(99 * SAMPLES - 1) / 100], over, valid);
    if (valid) printf(" gpu_pass_ms_mean=%.3f", gpu / valid);
    printf(" rgb=%08x\n", (unsigned)after);
    fflush(stdout);
    return 0;
}

int main(void) {
    testSetEnv("XG_SETTINGS", "none");
    testSetEnv("XG_VK_PIPELINE_CACHE", "none");
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    CHECK(gpuInit(NULL));
    hiresSetGpuBudget(0);
    hiresSetPrecision(0);
    hiresSetColor(HIRES_COLOR_DITHER_1X);
    interpolationSetEnabled(0);
    DISPENV disp;
    SetDefDispEnv(&disp, 0, 0, W, H);
    PutDispEnv(&disp);
    SetDispMask(1);
    gpuVBlank();
    DRAWENV draw;
    SetDefDrawEnv(&draw, 0, 0, W, H);
    draw.dtd = 0;
    PutDrawEnv(&draw);
    RECT texture = {704, 0, 32, 32};
    u16 tex[32 * 32];
    for (int i = 0; i < 32 * 32; ++i) tex[i] = (u16)(0x8000 | i | ((i * 7 & 31) << 10));
    LoadImage(&texture, tex);
    printf("renderbench warmup=%d gpu_timestamps=%d\n", WARM, gvkGpuTimingCollect(1));
    uint32_t reference[MAX_SCALE + 1] = {0};
    for (int scale = 1; scale <= MAX_SCALE; scale *= 2) CHECK(!measure(scale, 1, &reference[scale]));
    for (int scale = MAX_SCALE; scale >= 1; scale /= 2) CHECK(!measure(scale, 2, &reference[scale]));
    gpuShutdown();
    SDL_Quit();
    return 0;
}
