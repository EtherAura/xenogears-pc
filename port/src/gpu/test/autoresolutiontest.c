/* Deterministic overload/recovery scenarios plus the real asynchronous Vulkan
 * query lifecycle. GPU performance itself is measured separately in replays. */
#include "common.h"
#include "psyq.h"
#include "gpu/shaderchain.h"
#include "gpu/vk_internal.h"
#include "system/photo.h"
#include "system/settings.h"
#include "test/env.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void SetTile(void* p);
static int checks;
#include "test/check.h"

static void samples(AutoResolution* a, int n, double ms, int frames) {
    for (int i = 0; i < frames; ++i) autoResolutionSample(a, n, 12, ms, 1);
}
static int policy(void) {
    AutoResolution a;
    autoResolutionReset(&a, 4);
    samples(&a, 4, 18, 60); CHECK(a.limit == 4); /* warm-up */
    samples(&a, 4, 18, 59); CHECK(a.limit == 4);
    samples(&a, 4, 18, 1); CHECK(a.limit == 3);
    samples(&a, 3, 18, 60); CHECK(a.limit == 3); /* new-scale warm-up */
    samples(&a, 3, 18, 30); CHECK(a.limit == 3);
    samples(&a, 3, 12, 30); CHECK(a.limit == 3); /* interrupted overload */
    samples(&a, 3, 6, 900); CHECK(a.limit == 3); /* too little next-step headroom */
    autoResolutionRestart(&a); CHECK(a.limit == 3 && a.constrained);
    samples(&a, 3, 1, 60); CHECK(a.limit == 3); /* resume discards old history */
    samples(&a, 3, 1, 299); CHECK(a.limit == 3);
    samples(&a, 3, 1, 1); CHECK(a.limit == 4);
    samples(&a, 4, 18, 60); CHECK(a.limit == 4);
    samples(&a, 4, 1, 29); samples(&a, 4, 1000, 1); CHECK(a.limit == 4);
    samples(&a, 4, 1, 30); CHECK(a.limit == 4); /* one spike never drops */

    AutoResolution before = a;
    autoResolutionSample(&a, 4, 12, NAN, 1);
    autoResolutionSample(&a, 4, 12, INFINITY, 1);
    autoResolutionSample(&a, 4, 12, -1, 1);
    autoResolutionSample(&a, 4, 12, 1, 0);
    autoResolutionSample(&a, 4, 12, 1, 121);
    autoResolutionSample(&a, 4, 0, 1, 1);
    autoResolutionSample(&a, 0, 12, 1, 1);
    CHECK(!memcmp(&a, &before, sizeof(a)));

    autoResolutionReset(&a, 4);
    for (int i = 0; i < 60; ++i) autoResolutionSample(&a, 4, 12, 36, 2);
    CHECK(a.limit == 3); /* GPU total divided by video frames, not submissions */
    autoResolutionCeiling(&a, 2); CHECK(a.limit == 2);
    autoResolutionCeiling(&a, 8); CHECK(a.limit == 2); /* resize retains GPU cap */
    autoResolutionReset(&a, 2);
    autoResolutionCeiling(&a, 8); CHECK(a.limit == 8); /* unrestricted resize */
    samples(&a, 2, 1, 1000); CHECK(a.limit == 8); /* resize pending: no recovery cap */
    autoResolutionReset(&a, 4);
    samples(&a, 4, 100, 120); CHECK(a.limit == 3);
    samples(&a, 3, 100, 120); CHECK(a.limit == 2);
    samples(&a, 2, 100, 120); CHECK(a.limit == 1);
    samples(&a, 1, 100, 1000); CHECK(a.limit == 1);
    autoResolutionCeiling(&a, 12);
    CHECK(a.limit == 1);
    samples(&a, 1, 1, 300); CHECK(a.limit == 2); /* recovers from minimum */
    samples(&a, 2, 1, 359); CHECK(a.limit == 2);
    samples(&a, 2, 1, 1); CHECK(a.limit == 3);
    return 0;
}

/* Battle speed: a 12 ms budget per video frame is 12 / factor per game
 * vblank. 5 ms a vblank fits 1x and 2x but not 4x. */
static int speed(void) {
    AutoResolution a, b;
    autoResolutionReset(&a, 4); autoResolutionReset(&b, 4);
    CHECK(b.factor == 1);
    autoResolutionSpeed(&b, 0); autoResolutionSpeed(&b, 1); /* 1x: as before */
    samples(&a, 4, 18, 120); samples(&b, 4, 18, 120);
    samples(&a, 3, 6, 400); samples(&b, 3, 6, 400);
    CHECK(a.limit == 3 && !memcmp(&a, &b, sizeof(a)));

    static const int factors[] = {1, 2, 4}, fits[] = {4, 4, 3};
    for (int i = 0; i < 3; ++i) {
        autoResolutionReset(&a, 4); autoResolutionSpeed(&a, factors[i]);
        CHECK(a.factor == factors[i]);
        samples(&a, 4, 5, 180); CHECK(a.limit == fits[i]);
    }
    autoResolutionReset(&a, 4); autoResolutionSpeed(&a, 2);
    samples(&a, 4, 7, 120); CHECK(a.limit == 3); /* 7 > 12 / 2 */

    /* A change restarts: the old speed's late samples fall in the warm-up. */
    autoResolutionReset(&a, 4); autoResolutionSpeed(&a, 4);
    samples(&a, 4, 5, 89); CHECK(a.limit == 4);
    autoResolutionSpeed(&a, 1); CHECK(a.factor == 1 && a.count == 0 && a.over == 0);
    samples(&a, 4, 100, 59); samples(&a, 4, 5, 300); CHECK(a.limit == 4);
    autoResolutionSpeed(&a, 1); samples(&a, 4, 5, 1); CHECK(a.cooldown == 0); /* same factor: no restart */

    /* 4x lowers the limit; back at 1x (4x still chosen, the battle holding
     * 1x) the normal budget applies again and lets it recover. */
    autoResolutionReset(&a, 4); autoResolutionSpeed(&a, 4);
    samples(&a, 4, 4, 120); CHECK(a.limit == 3 && a.constrained);
    samples(&a, 3, 2, 1000); CHECK(a.limit == 3); /* 2 * (4/3)^2 > 12 / 4 * 0.7: no recovery */
    autoResolutionRestart(&a); CHECK(a.factor == 4); /* a restart keeps the speed */
    autoResolutionSpeed(&a, 1);
    samples(&a, 3, 2, 359); CHECK(a.limit == 3);
    samples(&a, 3, 2, 1); CHECK(a.limit == 4); /* 2 * (4/3)^2 < 12 * 0.7 */
    return 0;
}

/* system/battlespeed.c's, which hires.c reads (weakly) on its Auto path. */
static int factorNow = 1, factorReads;
int battleSpeedFactor(void) {
    factorReads++;
    return factorNow;
}

static void draw(void) {
    TILE t; SetTile(&t); setRGB0(&t, 248, 0, 0);
    t.x0 = t.y0 = 20; t.w = t.h = 32;
    DrawPrim(&t);
}

extern int testPhoto;

/* Exercise the policy even without a device. With one, leave the last
 * game recording open and the last photo time in flight. */
static int heldAuto(int device) {
    GpuDisplay view = {.w = 320, .h = 224, .enabled = 1, .clocks = 8, .rows = 1, .frameLines = 240};
    if (!device) {
        hiresSetGpuBudget(12);
        hiresSetUpscale(HIRES_UPSCALE_AUTO);
        autoTime.available = 1;
        hiresVBlank(&view, 960, 720);
        autoTime.scale = 1;
        autoTime.readyFrames = 60;
        autoTime.readyMs = 180;
        hiresVBlank(&view, 960, 720);
        autoTime.readyFrames = 7;
        autoTime.readyMs = 21;
        hiresVBlank(&view, 960, 720);
        CHECK(hiresPolicy().automatic.count == 7);
        autoTime.readyFrames = 2;
        autoTime.readyMs = 9;
    } else {
        gvkSubmit();
        gvkGpuTimeReset();
        recording();
        gvkSubmit();
        autoTime.frame++;
        recording();
    }
    HiresPolicy before = hiresPolicy();
    int n = gvkHiScale(), fail = vk.hiFailN, reads = factorReads;
    CHECK(before.timingActive == autoTime.available);
    sceneHold(0);
    hiresHold(0);
    GvkAutoTime time = autoTime;
    if (time.on) {
        CHECK(time.readyFrames == (device ? 1u : 2u));
        if (device) CHECK(time.have && time.sumFrame == time.frame);
    }
    testPhoto = 1;
    for (int i = 0; i <= 10; ++i) {
        if (i) {
            hiresVBlank(&view, 320, 240);
            CHECK(factorReads == reads && autoTime.readyFrames == time.readyFrames);
            if (device) {
                gvkSubmit();
                autoTime.frame++;
                recording();
                CHECK(!time.on || frame()->autoRecorded);
                gvkSubmit();
                if (i == 1 && n) gvkHiConfigure(0, vk.hiColor);
            }
            vk.hiFailN = 1;
        }
        hiresStateLoaded();
        uint64_t epoch = autoTime.epoch;
        sceneHold(1);
        hiresHold(1);
        HiresPolicy after = hiresPolicy();
        CHECK(after.timingActive == before.timingActive);
        CHECK(!memcmp(&after.automatic, &before.automatic, sizeof(before.automatic)));
        CHECK(after.pending == before.pending && after.pendingFor == before.pendingFor);
        CHECK(after.failedAt == before.failedAt && after.bare == before.bare);
        CHECK(gvkHiScale() == n && vk.hiFailN == fail);
        CHECK(autoTime.epoch != epoch && autoTime.frame == time.frame && autoTime.on == time.on);
        CHECK(autoTime.readyFrames == time.readyFrames && autoTime.readyMs == time.readyMs);
    }
    testPhoto = 0;
    if (device) {
        gvkSubmit();
        for (int i = 0; i < FRAMES; i++) {
            recording();
            gvkSubmit();
        }
        CHECK(autoTime.sumFrame == time.sumFrame && autoTime.sum == time.sum);
        CHECK(autoTime.readyFrames == time.readyFrames && autoTime.readyMs == time.readyMs);
    }
    hiresStateLoaded(); /* a player's load */
    CHECK(!hiresPolicy().timingActive && !hiresPolicy().automatic.ceiling);
    CHECK(!autoTime.on && !autoTime.readyFrames && !autoTime.have);
    if (!device) {
        /* Back to the exact picture after a photo, with a failed scale. */
        vk.hiN = 0;
        vk.hiFailN = 4;
        gvkHiresHold(0);
        vk.hiN = 2;
        vk.hiFailN = 0;
        gvkHiresHold(1);
        CHECK(vk.hiFailN == 4);
        vk.hiN = n; /* without a device hiConfigure leaves the scale alone */
        vk.hiFailN = fail;
        autoTime = (GvkAutoTime){0};
        hiresSetGpuBudget(0);
        hiresSetUpscale(1);
        factorReads = 0;
    }
    return 0;
}

static int photoLimits(void) {
    /* Device limits can be tighter than the one running this test. */
    const uint64_t plenty = 16ull << 30;
    CHECK(hiresLimit(36, 32768, plenty, 0, 0, 1, 0, 0) == 12);
    CHECK(hiresLimit(12, 32768, plenty, 0, 0, 0, 0, 0) == 4);
    CHECK(hiresLimit(12, 32768, plenty, 0, 0, 0, 7, 0) == 7);
    CHECK(hiresLimit(12, 8191, plenty, 0, 0, 1, 0, 0) == 7);
    CHECK(hiresLimit(12, 8191, plenty, 2048, 0, 1, 0, 0) == 3);
    CHECK(hiresLimit(12, 32768, 250000000, 0, 0, 1, 0, 0) == 6);
    CHECK(hiresLimit(12, 32768, 250000000, 0, 512, 1, 0, 0) == 3);
    CHECK(hiresLimit(12, 32768, plenty, 0, 0, 1, 0, 5) == 4);
    return 0;
}

/* Refuse both shader variants, first for the capture target, then for
 * the preset's input. A later picture still works on the same device. */
static int refusedPhoto(const GpuDisplay* view) {
    unsigned saved = vk.failTest;
    for (int preset = 0; preset <= shaderChainAvailable(); ++preset) {
        if (preset) CHECK(shaderChainSetPath("builtin:movie-smooth.slangp"));
        CHECK(!(preset ? vk.chainPicturePipeline : vk.dumpPipeline));
        int w = 1, h = 1;
        vk.failTest |= VK_FAIL_PRESENT;
        CHECK(!gvkPictureTake(view, 0, 2, &w, &h) && !w && !h);
        vk.failTest = saved;
        CHECK(!vk.dumpImage && !vk.dumpMemory && !vk.dumpView && !vk.dumpBuffer.buffer);
        uint8_t* rgb = gvkPictureTake(view, 0, 1, &w, &h);
        CHECK(rgb && w && h && (!preset || vk.chainPicturePipeline));
        free(rgb);
        if (preset) shaderChainSetPath("");
    }
    return 0;
}

static int largePhotos(const GpuDisplay* view) {
    static const int heights[] = {720, 1080, 1440, 2160};
    hiresSetUpscale(1);
    hiresSetPrecision(0);
    hiresVBlank(view, 960, 720);
    CHECK(!gvkHiScale() && hiresPhoto(4) == 1 && !gvkHiScale());
    CHECK(hiresPhoto(0) == 1 && !gvkHiScale());
    hiresSetPrecision(1);
    hiresVBlank(view, 960, 720);
    CHECK(gvkHiScale() == 1 && hiresPhoto(2) == 1 && gvkHiScale() == 1);
    CHECK(hiresPhoto(0) == 1 && gvkHiScale() == 1);
    hiresSetPrecision(0);
    hiresSetGpuBudget(12);
    hiresSetUpscale(HIRES_UPSCALE_AUTO);
    int side;
    uint64_t heap;
    gvkHiLimits(&side, &heap);
    for (int i = 0; i < 4; i++) {
        int h = heights[i];
        gvkHiConfigure(0, hiresColor());
        hiresVBlank(view, 4 * h / 3, h);
        int screen = gvkHiScale();
        CHECK(screen >= 2);
        sceneHold(0);
        hiresHold(0);
        HiresPolicy before = hiresPolicy();
        int fail = vk.hiFailN;
        for (int times = 2; times <= 4; times *= 2) {
            int n = hiresPhoto(times);
            CHECK(n >= screen && n <= screen * times && n <= 12);
            CHECK(n * VRAM_W <= side && n <= hiresLimit(n, side, heap, 0, gvkHiWideWidth(), 1, 0, 0));
#ifndef __ANDROID__
            /* Without interlock too, only the device's room keeps a photo from being finer than the screen. */
            CHECK(n > screen || hiresLimit(times * screen, side, heap, 0, gvkHiWideWidth(), 1, 0, 0) == screen);
#endif
            int reads = factorReads;
            hiresVBlank(view, 320, 240);
            CHECK(hiresPhotoActive() && gvkHiScale() == n && reads == factorReads);
            hiresStateLoaded();
            hiresHold(1);
            CHECK(gvkHiScale() == n);
            if (n > screen) CHECK(hiresPhotoSmaller() == n - 1);
            vk.hiFailN = 1; /* only the photo's wide copy failed */
            hiresPhoto(0);
            hiresStateLoaded();
            hiresHold(1);
            HiresPolicy after = hiresPolicy();
            CHECK(!hiresPhotoActive() && gvkHiScale() == screen && vk.hiFailN == fail);
            CHECK(!memcmp(&after.automatic, &before.automatic, sizeof(before.automatic)));
            CHECK(after.failedAt == before.failedAt && after.timingActive == before.timingActive);
            CHECK(after.pending == before.pending && after.pendingFor == before.pendingFor && after.bare == before.bare);
        }
    }
    return 0;
}

/* Force two adjacent overloads without depending on the GPU clock.
 * The replacement must not become visible during the 30-frame settle. */
static int settledResize(const GpuDisplay* view) {
    factorNow = 1;
    hiresSetGpuBudget(12);
    hiresSetUpscale(HIRES_UPSCALE_AUTO);
    hiresSetPrecision(1);
    CHECK(gvkHiConfigure(4, hiresColor()) == 4);
    hiresVBlank(view, 1280, 960);
    CHECK(gvkHiScale() == 4);
    for (int scale = 4; scale >= 3; --scale) {
        for (int i = 1; i <= 149; ++i) {
            autoTime.scale = scale;
            autoTime.readyFrames = 1;
            autoTime.readyMs = 18.0;
            hiresVBlank(view, 1280, 960);
            CHECK(gvkHiScale() == (i == 149 ? scale - 1 : scale));
            if (i == 120) CHECK(hiresPolicy().pendingFor == 1);
        }
    }
    CHECK(hiresGpuBudget() == 12);
    /* A change of mind and shutdown both discard unpublished images. */
    gvkHiPrepareScale(3);
    gvkHiPrepareScale(0);
    CHECK(gvkHiScale() == 2);
    gvkHiPrepareScale(3);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3) {
        testSetEnv("XG_SETTINGS", argv[2]);
        int mode = strstr(argv[1], "-fit") ? HIRES_UPSCALE_FIT : HIRES_UPSCALE_AUTO;
        if (!strcmp(argv[1], "write") || !strcmp(argv[1], "write-fit")) {
            hiresSetGpuBudget(9); hiresSetUpscale(mode);
            CHECK(settingsSave());
        } else {
            CHECK(hiresGpuBudget() == 9); CHECK(hiresUpscale() == mode);
        }
        return 0;
    }
    CHECK(!photoLimits());
    CHECK(!policy());
    CHECK(!speed());
    testSetEnv("XG_SETTINGS", "none");
    CHECK(hiresUpscale() == 1); CHECK(hiresGpuBudget() == 0);
    hiresSetGpuBudget(-1); hiresSetGpuBudget(51); CHECK(hiresGpuBudget() == 0);
    CHECK(!heldAuto(0));
    puts("Auto photo policy and player load passed");
    if (argc == 2 && !strcmp(argv[1], "--policy")) return 0;
    CHECK(SDL_Init(SDL_INIT_VIDEO)); CHECK(gpuInit(NULL));
    hiresSetPrecision(0);
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); PutDrawEnv(&env);
    DISPENV disp; SetDefDispEnv(&disp, 0, 0, 320, 224); PutDispEnv(&disp); SetDispMask(1);
    hiresSetGpuBudget(1); hiresSetUpscale(3);
    factorNow = 4;
    for (int i = 0; i < 150; ++i) { draw(); gpuVBlank(); }
    CHECK(gvkHiScale() == 3); /* fixed N ignores the budget */
    CHECK(factorReads == 0); /* ... and the game speed */
    double ms; unsigned frames; int scale;
    CHECK(!gvkGpuTimeTake(&ms, &frames, &scale));
    CHECK(hiresHasCopy());
    hiresSetUpscale(1); gpuVBlank(); CHECK(gvkHiScale() == 0);
    CHECK(!hiresHasCopy()); /* art packs have nothing to draw into, and the menu says so */
    CHECK(!gvkGpuTimeTake(&ms, &frames, &scale));

    hiresSetUpscale(HIRES_UPSCALE_FIT);
    CHECK(hiresGpuBudget() == 1); /* The budget is retained for switching back to Auto. */
    CHECK(strcmp(settingsGet("upscale"), "fit") == 0);
    const GpuDisplay* view = gpuDisplay();
    CHECK(view->enabled);
    CHECK(!refusedPhoto(view));
    hiresVBlank(view, 960, 720); CHECK(gvkHiScale() == 3);
    hiresVBlank(view, 640, 480); CHECK(gvkHiScale() == 3); /* The new size settles first. */
    for (int i = 0; i < 40; ++i) hiresVBlank(view, 640, 480);
    CHECK(gvkHiScale() == 2);
    /* A window less than twice the picture's size: Fit is 1x there, with no copy (subpixel geometry is off). */
    CHECK(hiresHasCopy());
    hiresVBlank(view, 320, 240); CHECK(gvkHiScale() == 0 && !hiresHasCopy());
    hiresVBlank(view, 640, 480); CHECK(gvkHiScale() == 2 && hiresHasCopy());
    CHECK(factorReads == 0 && !gvkGpuTimeTake(&ms, &frames, &scale));
    factorNow = 1;

    hiresSetGpuBudget(50); hiresSetUpscale(0); gpuVBlank();
    int available = gvkGpuTimeEnable(1), measured = 0;
    double total = 0; unsigned elapsed = 0;
    uint32_t pixel;
    RECT r = {20, 20, 1, 1};
    for (int i = 0; i < 90; ++i) {
        /* Multiple submissions in one vblank, including a readback. */
        draw(); StoreImage(&r, &pixel);
        draw(); StoreImage(&r, &pixel);
        CHECK((pixel & 0xffff) == 31); /* measurement never changes native VRAM */
        if (gvkGpuTimeTake(&ms, &frames, &scale)) {
            CHECK(isfinite(ms) && ms > 0 && frames > 0 && frames <= 120);
            CHECK(scale == (gvkHiScale() > 0 ? gvkHiScale() : 1));
            total += ms; elapsed += frames; measured++;
        }
        gpuVBlank();
    }
    CHECK(!available || measured > 10);
    CHECK(!available || factorReads >= 90); /* Auto with a budget: every vblank */
    printf("Auto GPU timing: %d samples, %.3f ms over %u video frames\n", measured, total, elapsed);
    gvkGpuTimeReset(); CHECK(!gvkGpuTimeTake(&ms, &frames, &scale));
    hiresGpuTimePause(); CHECK(!gvkGpuTimeTake(&ms, &frames, &scale));
    SetDispMask(0); gpuVBlank(); CHECK(!gvkGpuTimeTake(&ms, &frames, &scale));
    SetDispMask(1); disp.isrgb24 = 1; PutDispEnv(&disp); gpuVBlank();
    CHECK(!gvkGpuTimeTake(&ms, &frames, &scale));
    disp.isrgb24 = 0; PutDispEnv(&disp); gpuVBlank();
    hiresStateLoaded(); CHECK(!gvkGpuTimeTake(&ms, &frames, &scale));
    int reads = factorReads;
    factorNow = 4;
    hiresSetGpuBudget(0); gpuVBlank(); CHECK(!gvkGpuTimeTake(&ms, &frames, &scale));
    gpuVBlank(); CHECK(factorReads == reads); /* no budget: no timing, no speed */
    CHECK(hiresGpuBudget() == 0 && hiresUpscale() == 0);
    hiresSetGpuBudget(50); gpuVBlank();
    CHECK(!heldAuto(1));
    CHECK(!largePhotos(view));
    if (available) CHECK(!settledResize(view));
    gpuShutdown(); SDL_Quit();
    printf("Auto resolution: %d checks passed\n", checks);
    return 0;
}
