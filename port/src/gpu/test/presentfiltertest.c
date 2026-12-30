/*
 * The present pass's filters (shaders/filters.glsl, present_filter=) on
 * pixel-art pictures of known shape: a 256 x 256 picture, square pixels
 * (aspect 1:1, scale fit), in square windows 4 x (1024), 3.52 x (900) and
 * 0.78 x (200) its size, read back from XG_DUMP_PRESENT's images.
 *
 *   - a flat colour stays that colour under every filter at every size;
 *   - nearest at a whole multiple gives each picture pixel its block, and
 *     sharp is exactly nearest there;
 *   - xbr: straight lines one pixel wide stay exactly as nearest has them
 *     (the corners of larger shapes are kept); a 45° and a 2:1 staircase
 *     become straight edges: the area wrong against the true half plane
 *     (each window pixel's covered share, 4 x 4 samples) is a small part of
 *     nearest's; turning the picture by 90° turns xbr's result the same way;
 *     a window smaller than the picture gets sharp's area average exactly;
 *   - the hi-res copy shown smaller than it is still honors nearest, with
 *     no new edge colors; Sharp explicitly selects coverage averaging;
 *   - a menu's copy of the picture (displayread.h) shows exactly as the
 *     game's own, at both sizes, under every filter and the TV's colours,
 *     and what is changed in it shows for one frame;
 *   - an overlay's own part of a saved picture is in it, and nowhere else;
 *   - one photo's own filter and TV colour (presentTry) show, pixel for
 *     pixel, what the same settings would;
 *   - pixels shaded on the CPU that still wait for their upload are in a held
 *     and in a saved picture.
 *
 *   presentfiltertest <scratch dir>
 */

#include <SDL3/SDL.h>
#include <vulkan/vulkan.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "gpu/displayread.h"
#include "gpu/gpu.h"
#include "gpu/gpu_internal.h"
#include "gpu/split.h"
#include "gpu/tvcolor.h"
#include "gpu/shaderchain.h"
#include "test/env.h"


static int checks, failures;
#include "test/check.h"

#define SIZE 256

static SDL_Window* window;
static char dir[600];
static uint32_t vblank = 1;
static uint16_t picture[SIZE][SIZE];

enum { SOLID, CROSS, DIAGONAL, SHALLOW, DISKS, DISKS_TURNED, SHAPES };

/* Fixture pixel (x, y): 1 white, 0 black (SOLID: one colour). */
static int on(int shape, int x, int y) {
    switch (shape) {
    case CROSS:
        return x % 32 == 16 || y % 32 == 16;
    case DIAGONAL:
        return x + y < 256;
    case SHALLOW:
        return x + 2 * y < 384;
    case DISKS: {
        int a = 2 * (x % 32) - 31, b = 2 * (y % 32) - 37; /* off centre: no symmetry of its own across x = y */
        return a * a + b * b < 300;
    }
    case DISKS_TURNED: /* DISKS turned 90° clockwise: (x, y) shows DISKS at (y, SIZE - 1 - x) */
        return on(DISKS, y, SIZE - 1 - x);
    default:
        return 1;
    }
}

static void load(int shape) {
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            picture[y][x] = shape == SOLID ? (uint16_t)(6 | 19 << 5 | 27 << 10) : on(shape, x, y) ? 0x7FFF : 0;
        }
    }
    RECT r = {0, 0, SIZE, SIZE};
    LoadImage(&r, picture);
}

/* The window's picture (RGB, side x side) with this filter, or NULL. The
 * dump writes only changed pictures: an unchanged one is the last read. */
static uint8_t* last;
static int lastSide;

static uint8_t* shot(int filter, int side) {
    presentSetFilter(filter);
    SDL_SetWindowSize(window, side, side);
    SDL_SyncWindow(window);
    GpuDisplay d = {0, 0, SIZE, SIZE, 0, 1, 0, 0, 0, 0, 0};
    gvkPresent(&d, vblank++); /* the swapchain at the new size */
    gvkPresent(&d, vblank++);
    for (uint32_t v = vblank - 1; v >= vblank - 2; v--) {
        char path[700];
        snprintf(path, sizeof(path), "%s/present_%06u.png", dir, (unsigned)v);
        SDL_Surface* s = SDL_LoadPNG(path);
        if (s == NULL) {
            continue;
        }
        SDL_Surface* rgb = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGB24);
        SDL_DestroySurface(s);
        if (rgb == NULL || rgb->w != side || rgb->h != side) {
            SDL_DestroySurface(rgb);
            return NULL;
        }
        free(last);
        last = malloc((size_t)side * side * 3);
        for (int y = 0; y < side; y++) {
            memcpy(last + (size_t)y * side * 3, (uint8_t*)rgb->pixels + (size_t)y * rgb->pitch, (size_t)side * 3);
        }
        lastSide = side;
        SDL_DestroySurface(rgb);
        break;
    }
    if (last == NULL || lastSide != side) {
        return NULL;
    }
    uint8_t* copy = malloc((size_t)side * side * 3);
    memcpy(copy, last, (size_t)side * side * 3);
    return copy;
}

/* Largest difference of two pictures, any channel. */
static int maxDiff(const uint8_t* a, const uint8_t* b, int side) {
    int worst = 0;
    for (size_t i = 0; i < (size_t)side * side * 3; i++) {
        int d = abs(a[i] - b[i]);
        worst = d > worst ? d : worst;
    }
    return worst;
}

/* One photo's own filter and TV colour: the window and the saved picture are
 * what the settings would give, and the settings stay as they are. */
static uint8_t* taken(size_t* size) {
    GpuDisplay d = {0, 0, SIZE, SIZE, 0, 1, 0, 0, 0, 0, 0};
    int w = 0, h = 0;
    uint8_t* rgb = gvkPictureTake(&d, vblank, 1, &w, &h);
    *size = (size_t)w * h * 3;
    return rgb;
}

static int ownLook(int filter, int tvColor) {
    size_t bytes[2];
    presentSetTvColorOn(tvColor);
    uint8_t* set = shot(filter, 900);
    uint8_t* setFile = taken(&bytes[0]);
    presentSetTvColorOn(!tvColor);
    uint8_t* before = shot(PRESENT_FILTER_SHARP, 900);
    CHECK(set && setFile && before && maxDiff(set, before, 900) > 8);
    presentTry(filter, tvColor, -1);
    EXPECT(presentFilter() == PRESENT_FILTER_SHARP && presentTvColorOn() == !tvColor);
    uint8_t* tried = shot(PRESENT_FILTER_SHARP, 900);
    uint8_t* triedFile = taken(&bytes[1]);
    CHECK(tried && triedFile && bytes[0] == bytes[1]);
    EXPECT(maxDiff(set, tried, 900) == 0 && !memcmp(setFile, triedFile, bytes[0]));
    presentTry(PRESENT_FILTER_COUNT, -1, -1); /* no such filter: as set */
    uint8_t* after = shot(PRESENT_FILTER_SHARP, 900);
    CHECK(after);
    EXPECT(maxDiff(before, after, 900) == 0);
    presentTry(-1, -1, -1);
    free(set);
    free(setFile);
    free(before);
    free(tried);
    free(triedFile);
    free(after);
    return 0;
}

/* The area (window pixels) where a picture differs from the half plane
 * the staircase stands for: DIAGONAL x + y < 256.5, SHALLOW x + 2y < 385
 * (picture pixels; the lines through the middles of the steps), each
 * window pixel's true share from 4 x 4 samples. */
static double edgeError(const uint8_t* img, int side, int shape) {
    double sum = 0.0, k = (double)SIZE / side;
    for (int y = 0; y < side; y++) {
        for (int x = 0; x < side; x++) {
            int inside = 0;
            for (int j = 0; j < 4; j++) {
                for (int i = 0; i < 4; i++) {
                    double sx = (x + (i + 0.5) / 4.0) * k, sy = (y + (j + 0.5) / 4.0) * k;
                    inside += shape == DIAGONAL ? sx + sy < 256.5 : sx + 2.0 * sy < 385.0;
                }
            }
            sum += fabs(img[((size_t)y * side + x) * 3] / 255.0 - inside / 16.0);
        }
    }
    return sum;
}

/* At twice the screen's size, a nearest enlargement has constant 2x2
 * blocks. A fresh draw cuts through them along the triangle's three edges. */
static int splitBlocks(const uint8_t* rgb, int side) {
    int split = 0;
    for (int y = 0; y < side; y += 2) {
        for (int x = 0; x < side; x += 2) {
            const uint8_t* p = rgb + (y * side + x) * 3;
            split += p[0] != p[3] || p[0] != p[3 * side] || p[0] != p[3 * side + 3];
        }
    }
    return split;
}

static int finerEdges(POLY_F3* triangle) {
    GpuDisplay d = {0, 0, SIZE, SIZE, 0, 1, 0, 0, 0, 0, 0};
    RECT area = {0, 0, SIZE, SIZE};
    hiresSetUpscale(2);
    CHECK(gvkHiConfigure(2, HIRES_COLOR_TRUE) == 2);
    LoadImage(&area, picture); /* black */
    DrawPrim(triangle);
    uint8_t* before = shot(PRESENT_FILTER_NEAREST, SIZE * 2);
    CHECK(before);
    int w, h;
    uint8_t* enlarged = gvkPictureTake(&d, vblank, 2, &w, &h);
    CHECK(enlarged && w == SIZE * 4 && h == w);
    CHECK(splitBlocks(enlarged, w) == 0);
    free(enlarged);
    CHECK(hiresPhoto(2) == 4);
    LoadImage(&area, picture);
    DrawPrim(triangle);
    uint8_t* finer = gvkPictureTake(&d, vblank, 2, &w, &h);
    CHECK(finer && w == SIZE * 4 && h == w);
    CHECK(splitBlocks(finer, w) > 200);
    free(finer);
    CHECK(hiresPhoto(0) == 2);
    LoadImage(&area, picture);
    DrawPrim(triangle);
    uint8_t* after = shot(PRESENT_FILTER_NEAREST, SIZE * 2);
    CHECK(after && !maxDiff(before, after, SIZE * 2));
    free(before);
    free(after);
    return 0;
}

/* The game's display behind an open menu, or this copy of it. */
static uint8_t* menuShot(const DisplayPicture* copy, int side) {
    char path[700];
    snprintf(path, sizeof(path), "%s/menu.png", dir);
    SDL_RemovePath(path);
    displayPictureShow(copy);
    gvkPresentMenu(gpuDisplay(), vblank++, "menu");
    SDL_Surface* s = SDL_LoadPNG(path);
    SDL_Surface* rgb = s != NULL ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGB24) : NULL;
    SDL_DestroySurface(s);
    uint8_t* out = rgb != NULL && rgb->w == side && rgb->h == side ? malloc((size_t)side * side * 3) : NULL;
    for (int y = 0; out != NULL && y < side; y++) {
        memcpy(out + (size_t)y * side * 3, (uint8_t*)rgb->pixels + (size_t)y * rgb->pitch, (size_t)side * 3);
    }
    SDL_DestroySurface(rgb);
    return out;
}

static int menuCopies(int scale) {
    enum { SIDE = 900 };
    SDL_SetWindowSize(window, SIDE, SIDE);
    SDL_SyncWindow(window);
    DISPENV display;
    SetDefDispEnv(&display, 0, 0, SIZE, 240);
    PutDispEnv(&display);
    gpuVBlank();
    vblank += 10;
    DisplayPicture copy;
    CHECK(displayPictureRead(&copy));
    EXPECT(copy.n == scale && copy.w == SIZE * scale && copy.h == gpuDisplay()->h * scale && !copy.left && !copy.top);
    copy.id = (uint32_t)scale * 100;
    free(menuShot(NULL, SIDE)); /* the swapchain at the new size */
    for (int filter = PRESENT_FILTER_NEAREST; filter <= PRESENT_FILTER_XBR; filter++) {
        for (int tv = 0; tv <= 1; tv++) {
            presentSetFilter(filter);
            presentSetTvColorOn(tv);
            uint8_t* own = menuShot(NULL, SIDE);
            uint8_t* same = menuShot(&copy, SIDE);
            CHECK(own != NULL && same != NULL);
            EXPECTF(maxDiff(own, same, SIDE) == 0, "scale %d, filter %d, tv %d: the copy is off by %d", scale, filter, tv,
                    maxDiff(own, same, SIDE));
            free(own);
            free(same);
        }
    }
    presentSetTvColorOn(0);
    presentSetFilter(PRESENT_FILTER_NEAREST);
    uint8_t* own = menuShot(NULL, SIDE);
    for (int i = 0; i < copy.w * copy.h; i++) copy.px[i] = 0xFF0000FFu;
    copy.id++;
    uint8_t* red = menuShot(&copy, SIDE);
    uint8_t* after = menuShot(NULL, SIDE);
    CHECK(own != NULL && red != NULL && after != NULL);
    const size_t middle = ((size_t)SIDE / 2 * SIDE + SIDE / 2) * 3;
    EXPECT(red[middle] == 255 && red[middle + 1] == 0 && red[middle + 2] == 0);
    EXPECT(maxDiff(own, after, SIDE) == 0);
    EXPECT(!displayPictureMissed());
    copy.w -= copy.n; /* the game's picture has another size meanwhile: it is shown, and that is told once */
    copy.id++;
    free(red);
    red = menuShot(&copy, SIDE);
    CHECK(red != NULL);
    EXPECT(maxDiff(own, red, SIDE) == 0 && displayPictureMissed() && !displayPictureMissed());
    free(own);
    free(red);
    free(after);
    free(copy.px);
    return 0;
}

/* A tile that the CPU reads is shaded there, and waits in VRAM's copy until
 * something needs it (vram.c). The enlarged copy gets it by itself (gp0.c
 * cacheHiResolve). */
static int waitingPixels(void) {
    enum { SIDE = 900 };
    GpuDisplay d = {0, 0, SIZE, SIZE, 0, 1, 0, 0, 0, 0, 0};
    for (int saved = 0; saved <= 1; saved++) {
        load(SOLID);
        free(menuShot(NULL, SIDE));
        for (int y = 0; y < SIZE; y++)
            for (int x = 0; x < SIZE; x++) vramShadow[y][x] = saved ? 31 << 5 : 31;
        VRect box = {0, 0, SIZE - 1, SIZE - 1};
        vramDeferCpuDraw(box);
        gvkHiResolveCpu(box, &vramShadow[0][0], VRAM_W);
        int w = SIDE, h = SIDE;
        uint8_t* rgb = saved ? gvkPictureTake(&d, vblank, 1, &w, &h) : menuShot(NULL, SIDE);
        CHECK(rgb != NULL);
        const uint8_t* middle = rgb + ((size_t)h / 2 * w + w / 2) * 3;
        EXPECTF(middle[saved] == 255 && middle[!saved] == 0 && middle[2] == 0, "%s picture: %d %d %d",
                saved ? "saved" : "held", middle[0], middle[1], middle[2]);
        free(rgb);
    }
    return 0;
}

/* What an overlay draws on a saved picture: here its lowest eighth. */
static PFN_vkCmdClearAttachments fill;
static int footOn;

static void footReady(const GpuOverlayDevice* dev) {
    PFN_vkGetInstanceProcAddr get = (PFN_vkGetInstanceProcAddr)dev->getInstanceProcAddr;
    fill = (PFN_vkCmdClearAttachments)get(dev->instance, "vkCmdClearAttachments");
}

static void footRecord(void* cmd, int w, int h, int format) {
    (void)format;
    VkClearAttachment color = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .clearValue.color.float32 = {1, 0, 1, 1}};
    VkClearRect foot = {{{0, h - h / 8}, {(uint32_t)w, (uint32_t)(h / 8)}}, 0, 1};
    if (footOn) fill(cmd, 1, &color, 1, &foot);
}

/* It is in the file at every size, and not on the screen. */
static int savedOverlay(void) {
    static const GpuOverlay overlay = {.ready = footReady, .recordPicture = footRecord};
    GpuDisplay d = {0, 0, SIZE, SIZE, 0, 1, 0, 0, 0, 0, 0};
    uint8_t *plain[2], *taken;
    int w, h;
    load(DISKS);
    uint8_t* before = shot(PRESENT_FILTER_LINEAR, SIZE * 2);
    CHECK(before);
    for (int i = 0; i < 2; i++) {
        plain[i] = gvkPictureTake(&d, vblank, i + 1, &w, &h);
        CHECK(plain[i] && w == SIZE * 2 * (i + 1) && h == w);
    }
    gpuOverlayAdd(&overlay);
    CHECK(fill);
    for (footOn = 0; footOn < 2; footOn++) {
        for (int i = 0; i < 2; i++) {
            taken = gvkPictureTake(&d, vblank, i + 1, &w, &h);
            CHECK(taken && w == SIZE * 2 * (i + 1) && h == w);
            size_t end = (size_t)w * h * 3, foot = footOn ? end / 8 : 0;
            int other = 0;
            for (size_t b = end - foot; b < end; b++) other += taken[b] != (b % 3 == 1 ? 0 : 255);
            EXPECTF(!memcmp(taken, plain[i], end - foot) && !other, "Overlay %d on a picture %d times as large", footOn,
                    i + 1);
            free(taken);
        }
    }
    uint8_t* after = shot(PRESENT_FILTER_LINEAR, SIZE * 2);
    CHECK(after && !maxDiff(before, after, SIZE * 2));
    footOn = 0;
    free(plain[0]);
    free(plain[1]);
    free(before);
    free(after);
    return 0;
}

static int run(void) {
    static const int sides[] = {1024, 900, 200};
    static const char* const names[] = {"nearest", "linear", "sharp", "bicubic", "xbr"};

    /* A flat colour: the same everywhere, every filter, every size. */
    load(SOLID);
    uint8_t* flat = shot(PRESENT_FILTER_NEAREST, 1024);
    CHECK(flat != NULL);
    for (int f = 0; f < PRESENT_FILTER_COUNT; f++) {
        for (int s = 0; s < 3; s++) {
            uint8_t* img = shot(f, sides[s]);
            CHECK(img != NULL);
            int worst = 0;
            for (size_t i = 0; i < (size_t)sides[s] * sides[s]; i++) {
                for (int c = 0; c < 3; c++) {
                    int d = abs(img[i * 3 + c] - flat[c]);
                    worst = d > worst ? d : worst;
                }
            }
            EXPECTF(worst <= 1, "%s at %d: a flat colour off by %d", names[f], sides[s], worst);
            free(img);
        }
    }
    free(flat);

    /* Whole multiples: nearest's blocks, sharp the same; xbr keeps lines. */
    load(CROSS);
    uint8_t* nearest = shot(PRESENT_FILTER_NEAREST, 1024);
    uint8_t* sharp = shot(PRESENT_FILTER_SHARP, 1024);
    uint8_t* xbr = shot(PRESENT_FILTER_XBR, 1024);
    CHECK(nearest != NULL && sharp != NULL && xbr != NULL);
    int blocks = 1;
    for (int y = 0; y < 1024 && blocks; y++) {
        for (int x = 0; x < 1024; x++) {
            if ((nearest[((size_t)y * 1024 + x) * 3] > 127) != on(CROSS, x / 4, y / 4)) {
                blocks = 0;
                break;
            }
        }
    }
    EXPECTF(blocks, "nearest at 4x: not each picture pixel's 4 x 4 block");
    EXPECTF(maxDiff(nearest, sharp, 1024) == 0, "sharp at 4x differs from nearest by %d", maxDiff(nearest, sharp, 1024));
    EXPECTF(maxDiff(nearest, xbr, 1024) == 0, "xbr changed straight lines (by %d)", maxDiff(nearest, xbr, 1024));
    free(nearest);
    free(sharp);
    free(xbr);

    /* Staircases: xbr's edges against nearest's steps. */
    for (int shape = DIAGONAL; shape <= SHALLOW; shape++) {
        load(shape);
        for (int s = 0; s < 2; s++) {
            nearest = shot(PRESENT_FILTER_NEAREST, sides[s]);
            xbr = shot(PRESENT_FILTER_XBR, sides[s]);
            CHECK(nearest != NULL && xbr != NULL);
            double en = edgeError(nearest, sides[s], shape), ex = edgeError(xbr, sides[s], shape);
            printf("presentfiltertest: %s at %d: area off the true edge: nearest %.0f, xbr %.0f window pixels\n",
                   shape == DIAGONAL ? "45-degree staircase" : "2:1 staircase", sides[s], en, ex);
            EXPECTF(en > 100.0 && ex < 0.25 * en, "%s at %d: xbr %.0f against nearest %.0f",
                    shape == DIAGONAL ? "45 degrees" : "2:1", sides[s], ex, en);
            free(nearest);
            free(xbr);
        }
    }

    /* Turned by 90°: the result turns with it. */
    load(DISKS);
    uint8_t* a = shot(PRESENT_FILTER_XBR, 1024);
    load(DISKS_TURNED);
    uint8_t* b = shot(PRESENT_FILTER_XBR, 1024);
    CHECK(a != NULL && b != NULL);
    int worst = 0, cut = 0;
    for (int y = 0; y < 1024; y++) {
        for (int x = 0; x < 1024; x++) {
            /* b(x, y) shows a at (y, 1023 - x) */
            const uint8_t* pa = a + ((size_t)(1023 - x) * 1024 + y) * 3;
            const uint8_t* pb = b + ((size_t)y * 1024 + x) * 3;
            for (int c = 0; c < 3; c++) {
                int d = abs(pa[c] - pb[c]);
                worst = d > worst ? d : worst;
            }
            cut += (pa[0] > 127) != on(DISKS, (1023 - x) / 4, y / 4);
        }
    }
    EXPECTF(worst <= 1, "xbr turned by 90 degrees differs by %d", worst);
    EXPECTF(cut > 1000, "xbr left the disks' edges as they were (%d window pixels changed)", cut);
    free(a);
    free(b);

    /* Smaller than the picture: xbr is sharp's area average. */
    for (int shape = CROSS; shape <= DISKS; shape++) {
        load(shape);
        sharp = shot(PRESENT_FILTER_SHARP, 200);
        xbr = shot(PRESENT_FILTER_XBR, 200);
        CHECK(sharp != NULL && xbr != NULL);
        EXPECTF(maxDiff(sharp, xbr, 200) == 0, "xbr below 1x is not sharp (by %d)", maxDiff(sharp, xbr, 200));
        free(sharp);
        free(xbr);
    }

    /* An 8x copy downsampled by both integer and fractional ratios must
     * keep hard edges under Nearest. Sharp retains explicit averaging. */
    hiresSetUpscale(8);
    hiresSetPrecision(0);
    CHECK(gvkHiConfigure(8, HIRES_COLOR_TRUE) == 8);
    memset(picture, 0, sizeof(picture));
    RECT all = {0, 0, SIZE, SIZE};
    LoadImage(&all, picture);
    DRAWENV env;
    SetDefDrawEnv(&env, 0, 0, 1024, 512);
    env.dfe = 1;
    PutDrawEnv(&env);
    POLY_F3 t;
    SetPolyF3(&t);
    setRGB0(&t, 255, 255, 255);
    t.x0 = 0, t.y0 = 0, t.x1 = 251, t.y1 = 7, t.x2 = 9, t.y2 = 240; /* edges at slopes no grid has */
    DrawPrim(&t);
    for(int side=1024;side>=900;side-=124) {
        nearest = shot(PRESENT_FILTER_NEAREST, side);
        sharp = shot(PRESENT_FILTER_SHARP, side);
        CHECK(nearest != NULL && sharp != NULL);
        int blended=0,between=0;
        for(size_t i=0;i<(size_t)side*side;i++) {
            blended+=nearest[i*3]!=0 && nearest[i*3]!=255;
            between+=sharp[i*3]>40 && sharp[i*3]<215;
        }
        EXPECTF(blended==0,"Nearest downsampling at %d added %d blended edge pixels",side,blended);
        EXPECTF(between>200,"Sharp downsampling at %d lost averaging (%d pixels)",side,between);
        EXPECTF(maxDiff(nearest,sharp,side)>0,"Nearest at %d silently became Sharp",side);
        free(nearest);free(sharp);
    }
    CHECK(menuCopies(8) == 0);
    CHECK(waitingPixels() == 0);
    CHECK(!finerEdges(&t));
    gvkHiConfigure(0, HIRES_COLOR_TRUE);
    hiresSetUpscale(1);
    load(DISKS);
    CHECK(menuCopies(1) == 0);
    CHECK(waitingPixels() == 0);
    CHECK(!savedOverlay());

    /* A nearest picture without a note or prepass can put the TV matrices
     * first in an empty span buffer. Word zero must still mean off. */
    load(SOLID);
    uint8_t* original = shot(PRESENT_FILTER_NEAREST, SIZE);
    CHECK(original != NULL);
    presentSetTvColorOn(1);
    float block[TV_COLOR_WORDS], expected[3];
    CHECK(presentTvColor(block));
    float input[3] = {original[0] / 255.0f, original[1] / 255.0f, original[2] / 255.0f};
    tvColorApply(block, input, expected);
    uint8_t* tv = shot(PRESENT_FILTER_NEAREST, SIZE);
    CHECK(tv != NULL);
    for (int c = 0; c < 3; c++) {
        EXPECTF(abs(tv[c] - (int)lroundf(expected[c] * 255)) <= 1,
                "TV channel %d: got %d, expected %.1f", c, tv[c], expected[c] * 255);
    }
    presentSetTvColorOn(0);
    uint8_t* restored = shot(PRESENT_FILTER_NEAREST, SIZE);
    CHECK(restored != NULL);
    EXPECT(maxDiff(original, restored, SIZE) == 0);
    free(original);
    free(tv);
    free(restored);

    load(DISKS);
    CHECK(!ownLook(PRESENT_FILTER_XBR, 1) && !ownLook(PRESENT_FILTER_NEAREST, 0));
    presentSetTvColorOn(0);
    return 0;
}

/* The menu stand-in marks a square in the middle of the window. */
extern int testPanel;
static int menuDraws;
static PFN_vkCmdClearAttachments mark;

static void menuReady(const GpuOverlayDevice* dev) {
    PFN_vkGetInstanceProcAddr get = (PFN_vkGetInstanceProcAddr)dev->getInstanceProcAddr;
    mark = (PFN_vkCmdClearAttachments)get(dev->instance, "vkCmdClearAttachments");
}

static int menuOpen(void) { return testPanel; }

static void drawMenu(void* cmd, int w, int h, int format, const int* movie) {
    (void)format;
    (void)movie;
    if (testPanel) {
        VkClearAttachment color = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .clearValue.color.float32 = {1, 0, 1, 1}};
        VkClearRect box = {{{w / 2, h / 2}, {12, 12}}, 0, 1};
        mark(cmd, 1, &color, 1, &box);
        ++menuDraws;
    }
}

static SDL_Surface* shown(const char* name) {
    char path[700];
    snprintf(path, sizeof(path), "%s/%s.png", dir, name);
    SDL_Surface* s = SDL_LoadPNG(path);
    if (!s) return NULL;
    SDL_Surface* rgb = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGB24);
    SDL_DestroySurface(s);
    SDL_RemovePath(path);
    return rgb;
}

static int matches(const uint8_t* rgb, const int rect[4], SDL_Surface* windowImage) {
    for (int y = 0; y < rect[3]; ++y) {
        const uint8_t* row = (uint8_t*)windowImage->pixels + (rect[1] + y) * windowImage->pitch + rect[0] * 3;
        if (memcmp(rgb + y * rect[2] * 3, row, rect[2] * 3)) return 0;
    }
    return 1;
}

/* In every row the top and bottom edge pixels have colour too, so any
 * complete black row or column at the edges is a bar left in the file. */
static int edges(const uint8_t* rgb, int w, int h) {
    int left = 0, right = 0, top = 0, bottom = 0;
    for (int i = 0; i < w * 3; ++i) {
        top |= rgb[i];
        bottom |= rgb[(h - 1) * w * 3 + i];
    }
    for (int i = 0; i < h; ++i) for (int c = 0; c < 3; ++c) {
        left |= rgb[i * w * 3 + c];
        right |= rgb[(i * w + w - 1) * 3 + c];
    }
    return left && right && top && bottom;
}

static int takePicture(DISPENV* env, int wide, int filter) {
    presentSetFilter(filter);
    gpuPresentDrawn(env, "clean");
    SDL_Surface* clean = shown("clean");
    CHECK(clean && clean->w == 800 && clean->h == 480);
    int rect[4], after[4];
    CHECK(presentPictureRect(rect));
    CHECK(rect[2] < clean->w || rect[3] < clean->h);
    CHECK(!!wideCurrentView()->wide == wide);
    testPanel = 1;
    unsigned note = presentNoticeInTurn(5, NULL, "Test note");
    gpuPresentDrawn(env, "before");
    SDL_Surface* before = shown("before");
    CHECK(before && note);
    CHECK(memcmp(clean->pixels, before->pixels, clean->pitch * clean->h));
    float x, y, u, v;
    CHECK(presentWindowToDisplay(321, 147, &x, &y));
    int w, h, draws = menuDraws;
    uint8_t* rgb = gpuPictureTake(1, &w, &h);
    CHECK(rgb && w == rect[2] && h == rect[3]);
    CHECK(matches(rgb, rect, clean) && !matches(rgb, rect, before));
    CHECK(edges(rgb, w, h));
    free(rgb);
    rgb = gpuPictureTake(2, &w, &h);
    CHECK(rgb && w == 2 * rect[2] && h == 2 * rect[3]);
    CHECK(edges(rgb, w, h));
    free(rgb);
    CHECK(menuDraws == draws);
    CHECK(presentPictureRect(after) && !memcmp(rect, after, sizeof(rect)));
    CHECK(presentWindowToDisplay(321, 147, &u, &v) && u == x && v == y);
    gpuPresentMenu("after");
    SDL_Surface* again = shown("after");
    CHECK(again && menuDraws > draws && again->pitch == before->pitch && again->h == before->h);
    CHECK(!memcmp(before->pixels, again->pixels, before->pitch * before->h));
    SDL_DestroySurface(clean);
    SDL_DestroySurface(before);
    SDL_DestroySurface(again);
    testPanel = 0;
    presentNoticeEnd(note);
    for (int i = 0; i < 60; ++i) presentVBlank();
    return 0;
}

static int splitCaptures(void) {
    static uint16_t menu[160 * 120], capture[160 * 120];
    int w, h;
    testPanel = 1;
    CHECK(gpuCaptureMenu15(menu, 160, 120));
    uint8_t* plain = gpuPictureTake(1, &w, &h);
    CHECK(plain && w > 0 && h > 0);
    const SplitView views[] = {SPLIT_LINE, SPLIT_OLD, SPLIT_OFF};
    for (int i = 0; i < 3; ++i) {
        splitSetView(views[i]);
        CHECK(gpuCaptureMenu15(capture, 160, 120));
        EXPECT(!memcmp(capture, menu, sizeof(menu)));
        int width, height;
        uint8_t* file = gpuPictureTake(1, &width, &height);
        CHECK(file && w == width && h == height);
        EXPECT(!memcmp(file, plain, (size_t)w * h * 3));
        free(file);
    }
    free(plain);
    testPanel = 0;
    return 0;
}

/* Draw once. After dropping the larger copy, the very same VRAM supplies
 * an independent Sharp reference for both comparison modes. */
static int splitPictures(void) {
    static const struct { int side, column, width, filter, tv; } cases[] = {
        {1024, 512, 3, PRESENT_FILTER_NEAREST, 0},
        {900, 450, 3, PRESENT_FILTER_XBR, 1},
        {200, 100, 2, PRESENT_FILTER_LINEAR, 0},
    };
    int filter = presentFilter(), tv = presentTvColorOn();
    CHECK(splitView() == SPLIT_OFF && splitPlace() == 0.5 && !gvkHiScale());
    hiresSetUpscale(2);
    CHECK(gvkHiConfigure(2, HIRES_COLOR_TRUE) == 2);
    load(SOLID);
    POLY_F3 t;
    SetPolyF3(&t);
    setRGB0(&t, 203, 89, 35);
    t.x0 = 3, t.y0 = 9, t.x1 = 252, t.y1 = 19, t.x2 = 121, t.y2 = 244;
    DrawPrim(&t);

    uint8_t *now[3], *line[3], *old[3];
    for (int i = 0; i < 3; ++i) {
        int side = cases[i].side, f = cases[i].filter;
        presentSetTvColorOn(cases[i].tv);
        now[i] = shot(f, side);
        splitSetView(SPLIT_LINE);
        line[i] = shot(f, side);
        splitSetView(SPLIT_OLD);
        old[i] = shot(f, side);
        splitSetView(SPLIT_OFF);
        EXPECT(presentFilter() == f && presentTvColorOn() == cases[i].tv && gvkHiScale() == 2);
        uint8_t* after = shot(f, side);
        CHECK(now[i] && line[i] && old[i] && after);
        EXPECTF(!memcmp(now[i], after, (size_t)side * side * 3), "view off at %d", side);
        free(after);
    }
    CHECK(!splitCaptures());
    hiresSetUpscale(1);
    CHECK(gvkHiConfigure(0, HIRES_COLOR_TRUE) == 0);
    for (int i = 0; i < 3; ++i) {
        int side = cases[i].side, left = cases[i].column, right = left + cases[i].width;
        presentSetTvColorOn(cases[i].tv);
        uint8_t* exact = shot(PRESENT_FILTER_SHARP, side);
        CHECK(exact && maxDiff(exact, now[i], side) > 0);
        EXPECTF(!memcmp(old[i], exact, (size_t)side * side * 3), "whole PS1 picture at %d", side);
        int wrong = 0;
        for (int y = 0; y < side; ++y) {
            int row = y * side * 3;
            wrong += memcmp(line[i] + row, exact + row, left * 3) != 0;
            for (int x = left * 3; x < right * 3; ++x) wrong += line[i][row + x] != 255;
            int at = row + right * 3;
            wrong += memcmp(line[i] + at, now[i] + at, (side - right) * 3) != 0;
        }
        EXPECTF(!wrong, "split at %d", side);
        free(exact);
        free(now[i]);
        free(line[i]);
        free(old[i]);
    }
    presentSetFilter(filter);
    presentSetTvColorOn(tv);
    return 0;
}

static int pictures(void) {
    static const GpuOverlay menu = {.ready = menuReady, .record = drawMenu, .isOpen = menuOpen};
    gpuOverlayAdd(&menu);
    CHECK(mark);
    CHECK(!splitPictures());
    CHECK(SDL_SetWindowSize(window, 800, 480) && SDL_SyncWindow(window));
    DISPENV env;
    SetDefDispEnv(&env, 0, 0, 320, 224);
    env.screen = (RECT){0, 10, 256, 216};
    static uint16_t pixels[216][480];
    for (int y = 0; y < 216; ++y) for (int x = 0; x < 480; ++x)
        pixels[y][x] = (uint16_t)(0x2846 + (y % 13) * 32 + (y % 5 && x % 11 < 6 ? 12 : 0));
    RECT area = {0, 0, 480, 216};
    LoadImage(&area, pixels);
    presentSetTvColorOn(1);
    const char* aspects[] = {"4:3fill", "4:3tv", "16:9"};
    for (int a = 0; a < 3; ++a) {
        CHECK(presentSetAspectText(aspects[a]));
        for (int filter = 0; filter < PRESENT_FILTER_COUNT; ++filter)
            CHECK(!takePicture(&env, a == 2, filter));
    }
    env.isrgb24 = 1;
    CHECK(!takePicture(&env, 0, PRESENT_FILTER_LINEAR));
    env.isrgb24 = 0;
    CHECK(presentSetAspectText("4:3fill"));
    gpuPresentDrawn(&env, "base");
    SDL_Surface* base = shown("base");
    CHECK(base);
    SDL_DestroySurface(base);
    int size[2], w, h;
    PresentConstants pc;
    GpuDisplay d = *gpuDisplay();
    CHECK(presentPictureLayout(&d, 1200, 900, 4, 1600, 2000, 64000000, &pc, size));
    CHECK(size[0] == 1600 && size[1] == 1200);
    CHECK(presentPictureLayout(&d, 1200, 900, 4, 8000, 900, 64000000, &pc, size));
    CHECK(size[0] == 1200 && size[1] == 900);
    CHECK(presentPictureLayout(&d, 3200, 2400, 4, 16384, 16384, 64000000, &pc, size));
    /* The fitted target is a fraction taller than 4:3. The ordinary
     * layout drops its last row when fitting the game into it. */
    CHECK(pc.clip[2] == 9237 && pc.clip[3] == 6928 && pc.clip[2] * pc.clip[3] <= 64000000);
    CHECK(size[0] == 9237 && size[1] == 6927);
    d.enabled = 0;
    CHECK(!presentPictureLayout(&d, 640, 480, 1, 1024, 1024, 64000000, &pc, size));
    d.enabled = 1;
    d.tvLine = d.frameLines;
    CHECK(presentSetAspectText("4:3tv"));
    CHECK(!presentPictureLayout(&d, 640, 480, 1, 1024, 1024, 64000000, &pc, size));
    CHECK(presentSetAspectText("4:3fill"));
    gpuHoldDrawn();
    for (int i = 0; i < 20; ++i) {
        CHECK(!gpuPictureTake(1, &w, &h) && !w && !h);
        gpuVBlank();
    }
    uint8_t* resumed = gpuPictureTake(1, &w, &h);
    CHECK(resumed && w == 640 && h == 480);
    free(resumed);
    /* A frame of the game after a photo: the change that shows the picture
     * from before it, the draw, a vblank, and the change to what was drawn. */
    OTag table;
    ClearOTagR(&table, 1);
    gpuHoldDrawn();
    PutDispEnv(&env);
    CHECK(!gpuPictureTake(1, &w, &h));
    DrawOTag(&table);
    gpuVBlank();
    CHECK(!gpuPictureTake(1, &w, &h));
    PutDispEnv(&env);
    resumed = gpuPictureTake(1, &w, &h);
    CHECK(resumed);
    free(resumed);
    /* What was drawn before a photo doesn't count for the next one. */
    gpuHoldDrawn();
    PutDispEnv(&env);
    CHECK(!gpuPictureTake(1, &w, &h));
    gpuHoldDrawn();
    gpuPresentDrawn(&env, NULL);
    uint8_t* large = gpuPictureTake(4, &w, &h);
    CHECK(large && w == 2560 && h == 1920);
    free(large);
    if (shaderChainAvailable()) {
        /* Feedback changes every frame. Two captures and the next present
         * must all use the same history, regardless of the size requested. */
        CHECK(shaderChainSetPath(XG_ROOT "/port/src/gpu/test/slang/feedback.slangp"));
        gpuPresentMenu("initial");
        int rect[4];
        CHECK(presentPictureRect(rect));
        uint8_t* one = gpuPictureTake(4, &w, &h);
        CHECK(one && w == rect[2] && h == rect[3]);
        uint8_t* two = gpuPictureTake(2, &w, &h);
        CHECK(two && w == rect[2] && h == rect[3] && !memcmp(one, two, w * h * 3));
        gpuPresentMenu("next");
        SDL_Surface *initial = shown("initial"), *next = shown("next");
        CHECK(initial && next && !matches(one, rect, initial) && matches(one, rect, next));
        SDL_DestroySurface(initial);
        SDL_DestroySurface(next);
        free(one);
        free(two);
        shaderChainSetPath("");
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "presentfiltertest <scratch dir>\n");
        return 2;
    }
    snprintf(dir, sizeof(dir), "%s", argv[1]);
    /* The C library's environment, which dump.c and the settings read. */
    static char dump[700], range[] = "XG_DUMP_RANGE=0-1000000000", aspect[] = "XG_ASPECT=1:1",
                       scale[] = "XG_SCALE=fit";
    snprintf(dump, sizeof(dump), "XG_DUMP_PRESENT=%s", dir);
    putenv(dump);
    putenv(range);
    putenv(aspect);
    putenv(scale);
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    window = SDL_CreateWindow("presentfiltertest", 1024, 1024, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (window == NULL || !gpuInit(window)) {
        return 1;
    }
    ResetGraph(0);
    SetDispMask(1);
    gpuVBlank();
    vblank = 10;
    int failed = run() || pictures();
    free(last);
    gpuShutdown();
    SDL_DestroyWindow(window);
    SDL_Quit();
    printf("presentfiltertest: %d checks, %d failed\n", checks, failures + failed);
    return failures != 0 || failed;
}
