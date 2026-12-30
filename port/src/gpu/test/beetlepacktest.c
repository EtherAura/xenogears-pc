/* Beetle PSX HW replacement packs without a GPU (texture_beetle.c, texture_pack.c): the
 * upload names and their ownership as measured on the core (docs/BEETLE_PACKS.md), palette
 * names, the folder's rules, samples (one image with its offset, composites with native
 * texels), precedence against the texture pack and the A/B comparison.
 *
 *   beetlepacktest <scratch dir> <settings.ini>
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test/env.h"
#include "pack_fixture.h"
#include "system/settings.h"
static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

/* gp0.c's texture cache hook (vram.c) and the device: none here. */
void gp0VramChanging(VRect r) { (void)r; }
void gvkUpload(VRect r, const uint16_t* src, int pitch) { (void)r; (void)src; (void)pitch; }
void gvkReadback(VRect r, uint16_t* dst, int pitch) {
    for (int y = r.y0; y <= r.y1; y++) memcpy(dst + (y - r.y0) * pitch, &vramShadow[y][r.x0], (size_t)(r.x1 - r.x0 + 1) * 2);
}
void gpuLog(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}
unsigned widePoseSerial(void) { return 0; }
static uint32_t vblank;
uint32_t hwVSyncCount(void) { return vblank; }
static int photo;
int pcPhotoDrawing(void) { return photo; }
/* Each redraw and the return to play put the same VRAM back (gpuStateLoaded). */
static void restorePicture(int taking) {
    photo = taking;
    textureCacheReset();
    beetleTrackStateLoaded();
    texturePackDrewLoading();
}
int gpuTextureField(void) { return -1; }

/* libgpu.c's gpuLoad / gpuFill / gpuMove, reduced to what the tracker and the texture cache see. */
static void load(int x, int y, int w, int h, const uint16_t* src) {
    for (int j = 0; j < h; ++j) memcpy(&vramShadow[y + j][x], src + (size_t)j * w, (size_t)w * 2);
    vramMarkUploaded((VRect){x, y, x + w - 1, y + h - 1}, 0);
    beetleTrackLoad(x, y, w, h, src);
}
static void fill(int x, int y, int w, int h) {
    for (int j = 0; j < h; ++j) memset(&vramShadow[y + j][x], 0, (size_t)w * 2);
    vramMarkCopied((VRect){x, y, x + w - 1, y + h - 1}, 1);
    beetleTrackFill(x, y, w, h);
}
static void move(int sx, int sy, int dx, int dy, int w, int h) {
    beetleTrackMove(sx, sy, dx, dy, w, h);
    for (int j = 0; j < h; ++j) memmove(&vramShadow[dy + j][dx], &vramShadow[sy + j][sx], (size_t)w * 2);
    vramMarkCopied((VRect){dx, dy, dx + w - 1, dy + h - 1}, 0);
}
static void store(int x, int y, int w, int h, uint16_t* dst) {
    for (int j = 0; j < h; ++j) memcpy(dst + (size_t)j * (size_t)w, &vramShadow[y + j][x], (size_t)w * 2);
    beetleTrackStore(x, y, w, h, dst);
}
static uint32_t seed = 12345;
static uint16_t rnd(void) {
    seed = seed * 1664525u + 1013904223u;
    return (uint16_t)(seed >> 16);
}
static void fillRandom(uint16_t* w, int n, int noZero) {
    for (int i = 0; i < n; ++i) {
        w[i] = rnd();
        if (noZero) w[i] = (uint16_t)((w[i] & 0x7FFF) | 1);
    }
}
static int owner(int x, int y, uint32_t* crc, int* ux, int* uy) {
    int w, h;
    return beetleOwner(x, y, crc, &w, &h, ux, uy);
}
/* An RGBA PNG at path (w x h, every pixel rgba, alpha per column band `alphas` when given). */
static int png(const char* path, int w, int h, const uint8_t rgba[4], const uint8_t* alphas, int bands) {
    uint8_t* px = malloc((size_t)w * h * 4);
    if (!px) return 0;
    for (int i = 0; i < w * h; ++i) {
        memcpy(px + i * 4, rgba, 4);
        if (alphas) px[i * 4 + 3] = alphas[(i % w) * bands / w];
    }
    SDL_Surface* s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4);
    int ok = s && SDL_SavePNG(s, path);
    SDL_DestroySurface(s);
    free(px);
    return ok;
}
static char dir[3000];
static int named(char* out, size_t n, const char* fmt, uint32_t a, uint32_t b) {
    char name[64];
    snprintf(name, sizeof(name), fmt, a, b);
    return snprintf(out, n, "%s/%s", dir, name) > 0;
}
static const uint8_t RED[4] = {255, 0, 0, 255}, GREEN[4] = {0, 255, 0, 255}, BLUE[4] = {0, 0, 255, 255};

static int emptyFile(const char* path) {
    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    return io && SDL_CloseIO(io);
}

static SDL_EnumerationResult SDLCALL countCaseNames(void* user, const char* dirname, const char* name) {
    (void)dirname;
    int* count = user;
    if (!strcmp(name, "a000-1.png") || !strcmp(name, "A000-1.PNG")) ++*count;
    return SDL_ENUM_CONTINUE;
}

static int testIndexGrowth(const char* scratch) {
    enum { BULK_NAMES = 600 };
    char pack[3000], path[3400];
    snprintf(pack, sizeof(pack), "%s/beetle-growth", scratch);
    CHECK(SDL_CreateDirectory(pack));
    for (unsigned i = 0; i < BULK_NAMES; ++i) {
        snprintf(path, sizeof(path), "%s/%x-1.png", pack, 0xa000u + i);
        CHECK(emptyFile(path));
    }

    /* Probe the alternate spelling before writing it, then verify both directory entries. */
    snprintf(path, sizeof(path), "%s/A000-1.PNG", pack);
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info)) {
        CHECK(emptyFile(path));
        int count = 0;
        CHECK(SDL_EnumerateDirectory(pack, countCaseNames, &count) && count == 2);
        puts("beetle packs: case pair present");
    } else {
        puts("beetle packs: case pair unavailable on case-insensitive filesystem");
    }

    snprintf(path, sizeof(path), "%s/100000001-1.png", pack);
    CHECK(emptyFile(path));
    snprintf(path, sizeof(path), "%s/a-b-c.png", pack);
    CHECK(emptyFile(path));
    snprintf(path, sizeof(path), "%s/b000-1.png", pack);
    CHECK(SDL_CreateDirectory(path));

    /* Distinct 15-bit uploads use palette 0, disjoint from the bulk keys. */
    static const uint16_t uploads[][32 * 16] = {{1}, {2}, {3}};
    const uint8_t* const colors[] = {RED, GREEN, BLUE};
    for (size_t i = 0; i < SDL_arraysize(uploads); ++i) {
        snprintf(path, sizeof(path), "%s/%x-0.png", pack, beetleCrc(uploads[i], 32 * 16));
        CHECK(png(path, 32, 16, colors[i], NULL, 0));
    }

    texturePackBeetleSetRoot(pack);
    BeetlePackStats stats;
    texturePackBeetleStats(&stats);
    /* The case pair shares one bulk key and the malformed names and directory contribute none. */
    CHECK(stats.files == BULK_NAMES + SDL_arraysize(uploads));

    TextureRequest request = {(uint16_t)(896 / 64 | 2 << 7), 0, 0, 0, 0, 32, 16, 0, 0};
    for (size_t i = 0; i < SDL_arraysize(uploads); ++i) {
        load(896, 0, 32, 16, uploads[i]);
        TextureSample sample;
        CHECK(texturePackSample(textureCacheGet(request), request, 0, &sample) &&
              sample.scale == 1 && sample.rgba && !memcmp(sample.rgba, colors[i], 4));
    }
    return 0;
}

/* Finish the background work between two draws, without advancing the game clock. */
static int loaded(void) {
    for (int tries = 0; tries < 1000 && texturePackPreloadPending(); ++tries) SDL_Delay(5);
    return !texturePackPreloadPending();
}

/* The pack read again, its pictures decoded as their uploads come (1) or at their first draw (0). */
static void reload(int ahead) {
    settingsSet("beetle_pack_ahead", ahead ? "1" : "0");
    texturePackReload();
}

static int testPaletteHold(void) {
    static uint16_t sheet[64 * 144] = {42}, hud[64 * 144] = {43}, colors[4][256];
    const uint8_t* const inks[] = {RED, GREEN, BLUE, GREEN};
    char path[3400];
    for (int i = 0; i < 4; ++i) {
        colors[i][0] = (uint16_t)(i + 1);
        uint32_t id = beetleCrc(i == 3 ? hud : sheet, SDL_arraysize(sheet));
        CHECK(named(path, sizeof(path), "%x-%x.png", id, beetleCrc(colors[i], 256)));
        CHECK(png(path, 1024, 1152, inks[i], NULL, 0));
        load(0, 470 + i, 256, 1, colors[i]);
    }
    reload(0);
    load(768, 0, 64, 144, sheet);
    load(896, 0, 64, 144, hud);
    TextureRequest fixed = {896 / 64 | 1 << 7, 473 << 6, 0, 0, 0, 8, 8, 0, 0};
    TextureRequest step = {768 / 64 | 1 << 7, 0, 0, 0, 0, 8, 8, 0, 0};
    TextureSample sample;
    /* Each palette arrives after the first of three draws. The whole first turn
     * stays original. A static request must expire even with no more arrivals. */
    for (int frame = 0; frame < 18; ++frame) {
        int i = frame / 3 % 3;
        vblank = 100 + frame;
        step.clut = (uint16_t)((470 + i) << 6);
        CHECK(texturePackSample(textureCacheGet(step), step, 0, &sample) == (frame >= 9));
        if (frame >= 9) CHECK(!memcmp(sample.rgba, inks[i], 4));
        CHECK(texturePackSample(textureCacheGet(fixed), fixed, 0, &sample) == (frame >= 8));
        if (frame >= 8) CHECK(!memcmp(sample.rgba, inks[3], 4));
        CHECK(loaded());
    }
    TexturePackStats st;
    texturePackStats(&st);
    CHECK(st.pageLoader == 4 && !st.gameThreadLoads);
    texturePackReload();
    vblank = 200;
    CHECK(!texturePackSample(textureCacheGet(step), step, 0, &sample) && loaded());
    vblank = 202; /* a picture drawn every other vblank */
    CHECK(!texturePackSample(textureCacheGet(step), step, 0, &sample));
    vblank = 207; /* even consecutive draws can be five vblanks apart at real speed */
    CHECK(!texturePackSample(textureCacheGet(step), step, 0, &sample));
    vblank = 205; /* a backwards jump breaks the run */
    CHECK(texturePackSample(textureCacheGet(step), step, 0, &sample));
    texturePackReload();
    vblank = 300;
    CHECK(!texturePackSample(textureCacheGet(step), step, 0, &sample) && loaded());
    /* The photo can use the finished page at once. Play still finishes
     * its original step, with the same eight-vblank limit. */
    restorePicture(1);
    CHECK(texturePackSample(textureCacheGet(step), step, 0, &sample) && !memcmp(sample.rgba, BLUE, 4));
    CHECK(!texturePackDrewLoading());
    restorePicture(0);
    vblank = 306; /* the next draw can also take six vblanks */
    CHECK(!texturePackSample(textureCacheGet(step), step, 0, &sample));
    vblank = 308;
    CHECK(texturePackSample(textureCacheGet(step), step, 0, &sample));
    vblank = 309;
    CHECK(texturePackSample(textureCacheGet(step), step, 0, &sample));

    /* A turn of the camera first meets a page beside a smaller, ready
     * one. Even a partial replacement needs a redraw when the rest loads. */
    CHECK(named(path, sizeof(path), "%x-%x.png", beetleCrc(hud, SDL_arraysize(hud)), beetleCrc(colors[2], 256)));
    CHECK(png(path, 128, 144, GREEN, NULL, 0));
    texturePackReload();
    load(832, 0, 64, 144, hud);
    TextureRequest both = step;
    both.u = 124;
    vblank = 400;
    restorePicture(1);
    CHECK(texturePackSample(textureCacheGet(both), both, 0, &sample));
    CHECK(texturePackDrewLoading() && loaded());
    restorePicture(1);
    CHECK(texturePackSample(textureCacheGet(both), both, 0, &sample) && !texturePackDrewLoading());
    CHECK(!memcmp(sample.rgba, BLUE, 4) && !memcmp(sample.rgba + 4 * 4 * sample.scale, GREEN, 4));
    restorePicture(0);
    CHECK(texturePackSample(textureCacheGet(step), step, 0, &sample)); /* no live hold began in the photo */
    reload(1);
    return 0;
}

/* The pictures of an upload are decoded when it comes, not when they are first drawn: the first draw has them,
 * without a decode on the game thread. */
static int testAhead(const char* scratch) {
    enum { MANY = 24 }; /* 153 MB: more than the smallest budget (128 MB) */
    static uint16_t sheet[64 * 204], small[16 * 16], colors[MANY][256], few[16];
    char pack[3000], path[3400];
    snprintf(pack, sizeof(pack), "%s/beetle-ahead", scratch);
    CHECK(SDL_CreateDirectory(pack));
    fillRandom(sheet, 64 * 204, 1);
    fillRandom(small, 16 * 16, 1);
    fillRandom(few, 16, 1);
    uint32_t big = beetleCrc(sheet, 64 * 204);
    for (int i = 0; i < MANY; ++i) { /* one sheet in many colours: 6.4 MB each once decoded */
        fillRandom(colors[i], 256, 1);
        snprintf(path, sizeof(path), "%s/%x-%x.png", pack, big, beetleCrc(colors[i], 256));
        CHECK(png(path, 1024, 1632, i & 1 ? GREEN : RED, NULL, 0));
    }
    snprintf(path, sizeof(path), "%s/%x-%x.png", pack, beetleCrc(small, 256), beetleCrc(few, 16));
    CHECK(png(path, 256, 64, BLUE, NULL, 0));
    settingsSet("beetle_pack", pack);

    TextureRequest screen = {960 / 64 | 1 << 7, 490 << 6, 0, 16, 84, 32, 24, 0, 0};
    TextureRequest icon = {(uint16_t)(768 / 64), 489 << 6, 0, 0, 0, 64, 16, 0, 0};
    TextureSample sample;
    TexturePackStats st;
    BeetlePackStats bs;
    reload(1);
    vblank = 1000;
    load(960, 52, 64, 204, sheet);
    load(768, 0, 16, 16, small);
    load(0, 490, 256, 1, colors[0]);
    load(0, 489, 16, 1, few);
    CHECK(loaded());
    texturePackBeetleStats(&bs);
    CHECK(bs.ahead == MANY + 1 && bs.aheadReady == 0);
    for (int i = 0; i < MANY; ++i) { /* each colour's first draw */
        load(0, 490, 256, 1, colors[i]);
        ++vblank;
        CHECK(texturePackSample(textureCacheGet(screen), screen, 0, &sample));
        CHECK(!memcmp(sample.rgba, i & 1 ? GREEN : RED, 4));
    }
    CHECK(texturePackSample(textureCacheGet(icon), icon, 0, &sample) && !memcmp(sample.rgba, BLUE, 4));
    texturePackStats(&st);
    texturePackBeetleStats(&bs);
    CHECK(!st.gameThreadLoads && !st.pageNative && bs.aheadReady == MANY + 1 && !bs.aheadLate && !bs.aheadLeft);
    /* The upload again: nothing is decoded twice. */
    load(960, 52, 64, 204, sheet);
    CHECK(loaded());
    texturePackBeetleStats(&bs);
    CHECK(bs.loads == MANY + 1);

    /* Drawn at once, a small picture is decoded there as without the queue: never the original first. */
    for (int i = 0; i < 20; ++i) {
        reload(1);
        load(768, 0, 16, 16, small);
        CHECK(texturePackSample(textureCacheGet(icon), icon, 0, &sample) && !memcmp(sample.rgba, BLUE, 4));
        CHECK(loaded());
        texturePackBeetleStats(&bs);
        CHECK(bs.loads == 1);
    }
    /* A big one drawn at once is decoded once, whichever queue it was in. */
    for (int i = 0; i < 4; ++i) {
        reload(1);
        load(960, 52, 64, 204, sheet);
        vblank += 100;
        SDL_DelayNS((uint64_t)i * 1000000);
        (void)texturePackBeetleGeneration();
        (void)texturePackSample(textureCacheGet(screen), screen, 0, &sample);
        CHECK(loaded());
        vblank += 10;
        CHECK(texturePackSample(textureCacheGet(screen), screen, 0, &sample) && !memcmp(sample.rgba, GREEN, 4));
        texturePackBeetleStats(&bs);
        CHECK(bs.loads == MANY);
    }

    /* More than the cache's budget holds: some are left for their draw, but not the colours that have come. */
    int left = -1;
    settingsSet("beetle_pack_cache_mb", "64");
    for (int run = 0; run < 2; ++run) {
        reload(1);
        vblank += 10000;
        if (run) load(0, 490, 256, 1, colors[left]);
        load(960, 52, 64, 204, sheet);
        CHECK(loaded());
        texturePackBeetleStats(&bs);
        texturePackStats(&st);
        CHECK(bs.ahead + bs.aheadLeft == MANY && bs.aheadLeft > 0 && st.bytes <= 128u << 20 && !st.evictions);
        for (int i = 0; !run && i < MANY && left < 0; ++i) { /* one the first run left out */
            load(0, 490, 256, 1, colors[i]);
            (void)texturePackSample(textureCacheGet(screen), screen, 0, &sample);
            texturePackStats(&st);
            if (st.pageNative) left = i;
        }
        CHECK(left >= 0);
    }
    CHECK(texturePackSample(textureCacheGet(screen), screen, 0, &sample));
    texturePackStats(&st);
    CHECK(!st.gameThreadLoads && !st.pageNative);
    /* All of them drawn, twice over: those thrown out for the others are read again, and counted. */
    texturePackBeetleStats(&bs);
    CHECK(!bs.again);
    for (int i = 0; i < 2 * MANY; ++i) {
        load(0, 490, 256, 1, colors[i % MANY]);
        vblank += 10;
        (void)texturePackSample(textureCacheGet(screen), screen, 0, &sample);
        CHECK(loaded());
    }
    texturePackStats(&st);
    texturePackBeetleStats(&bs);
    CHECK(bs.again >= MANY && bs.loads == MANY + bs.again && st.evictions >= bs.again && st.bytes <= 128u << 20);
    settingsUnset("beetle_pack_cache_mb");
    return 0;
}

/* Most of a battle sheet is empty. Its empty rows take no memory, and a picture counts with all its pixels only
 * until it is decoded: many more pictures than the budget's pixels fit are all ready for their first draw. */
static int testEmptyRows(const char* scratch) {
    enum { MANY = 40, FIRST = 200, LAST = 400 }; /* 267 MB of pixels, 33 MB in the rows that show something */
    static uint16_t sheet[64 * 204], colors[MANY][256];
    static uint32_t px[1632][1024];
    char pack[3000], path[3400];
    snprintf(pack, sizeof(pack), "%s/beetle-empty", scratch);
    CHECK(SDL_CreateDirectory(pack));
    fillRandom(sheet, 64 * 204, 1);
    uint32_t big = beetleCrc(sheet, 64 * 204);
    for (int i = 0; i < MANY; ++i) {
        uint8_t shown[4] = {(uint8_t)(i * 5), 7, 9, 255};
        const uint8_t clear[4] = {255, 0, 255, 0};
        for (int y = 0; y < 1632; ++y)
            for (int x = 0; x < 1024; ++x) memcpy(&px[y][x], y >= FIRST && y < LAST && x >= y ? shown : clear, 4);
        fillRandom(colors[i], 256, 1);
        snprintf(path, sizeof(path), "%s/%x-%x.png", pack, big, beetleCrc(colors[i], 256));
        CHECK(packPngAt(path, 1024, 1632, (uint8_t*)px));
    }
    settingsSet("beetle_pack", pack);
    settingsSet("beetle_pack_cache_mb", "64"); /* the smallest: 128 MB */
    TextureRequest screen = {960 / 64 | 1 << 7, 490 << 6, 0, 0, 52, 128, 204, 0, 0};
    TextureSample sample;
    TexturePackStats st;
    BeetlePackStats bs;
    reload(1);
    vblank += 10000;
    load(960, 52, 64, 204, sheet);
    CHECK(loaded());
    texturePackBeetleStats(&bs);
    texturePackStats(&st);
    CHECK(bs.ahead == MANY && bs.aheadLeft > 0 && !st.evictions && st.bytes < 40u << 20);
    for (int round = 0; round < 2; ++round)
        for (int i = 0; i < MANY; ++i) {
            load(0, 490, 256, 1, colors[i]);
            ++vblank;
            CHECK(texturePackSample(textureCacheGet(screen), screen, 0, &sample) && sample.scale == 8);
            const uint8_t *in = sample.rgba + ((size_t)300 * 1024 + 300) * 4, *left = in - 4;
            CHECK(in[0] == i * 5 && in[1] == 7 && in[2] == 9 && in[3] == 255 && left[3] == 0);
            CHECK(!sample.rgba[3] && !sample.rgba[((size_t)FIRST * 1024 - 1) * 4 + 3] &&
                  !sample.rgba[((size_t)LAST * 1024 + 1023) * 4 + 3] && !sample.rgba[((size_t)1631 * 1024 + 1023) * 4 + 3]);
        }
    texturePackStats(&st);
    texturePackBeetleStats(&bs);
    CHECK(!st.gameThreadLoads && !st.pageNative && !st.evictions && bs.loads == MANY && !bs.again);

    /* An upload that VRAM no longer needs by the time there is room is not taken up again. */
    reload(1);
    load(960, 52, 64, 204, sheet);
    do {
        (void)texturePackPreloadPending();
        texturePackBeetleStats(&bs);
    } while (!bs.aheadLeft); /* (the first are on their way) */
    vblank += 10000;
    CHECK(loaded());
    texturePackBeetleStats(&bs);
    CHECK(bs.ahead > 0 && bs.ahead < MANY);
    settingsUnset("beetle_pack_cache_mb");
    return 0;
}

/* VRAM as a state load puts it back: nobody saw it arrive. */
static void put(int x, int y, int w, int h, const uint16_t* src) {
    for (int j = 0; j < h; ++j) memcpy(&vramShadow[y + j][x], src + (size_t)j * (size_t)w, (size_t)w * 2);
}
static void stateLoaded(void) {
    textureCacheReset();
    beetleTrackStateLoaded();
}

/* After a state load, and with a pack chosen in the middle of play, the pack's pictures that VRAM already
 * holds are found by their content. */
static int testFound(const char* scratch) {
    static uint16_t a[16 * 48], b[24 * 40], plain[8 * 8], palette[16], other[16], newer[16 * 48], keep[32 * 64];
    char pack[3000], path[3400];
    snprintf(pack, sizeof(pack), "%s/beetle-found", scratch);
    CHECK(SDL_CreateDirectory(pack));
    fillRandom(a, SDL_arraysize(a), 1);
    fillRandom(b, SDL_arraysize(b), 1);
    fillRandom(newer, SDL_arraysize(newer), 1);
    fillRandom(palette, 16, 1);
    fillRandom(other, 16, 1);
    uint32_t p = beetleCrc(palette, 16);
    snprintf(path, sizeof(path), "%s/%x-%x.png", pack, beetleCrc(a, SDL_arraysize(a)), p); /* 64x48 at 4x */
    CHECK(png(path, 256, 192, RED, NULL, 0));
    snprintf(path, sizeof(path), "%s/%x-%x.png", pack, beetleCrc(newer, SDL_arraysize(newer)), p);
    CHECK(png(path, 256, 192, GREEN, NULL, 0));
    snprintf(path, sizeof(path), "%s/%x-0.png", pack, beetleCrc(b, SDL_arraysize(b))); /* 24x40 at 15 bits, 2x */
    CHECK(png(path, 48, 80, BLUE, NULL, 0));
    /* (VRAM is full of it) */
    snprintf(path, sizeof(path), "%s/%x-%x.png", pack, beetleCrc(plain, SDL_arraysize(plain)), p);
    CHECK(png(path, 32, 8, GREEN, NULL, 0));

    /* the names a draw at (x, y) needs: CLUT row 400 */
    TextureRequest at = {(uint16_t)(704 / 64), 400 << 6, 0, 4, 0, 32, 32, 0, 0};       /* a at (705, 7) */
    TextureRequest copied = {(uint16_t)(832 / 64), 400 << 6, 0, 0, 0, 64, 48, 0, 0};   /* and copied */
    TextureRequest direct = {(uint16_t)(640 / 64 | 2 << 7), 0, 0, 3, 100, 24, 40, 0, 0}; /* b at (643, 100) */
    TextureRequest written = {(uint16_t)(768 / 64), 400 << 6, 0, 0, 0, 64, 48, 0, 0};
    TextureSample s;
    BeetleStats stats;
    uint32_t crc;
    int ux, uy;
    at.v = 7;

    texturePackBeetleSetRoot("");
    vramReset();
    texturePackBeetleSetRoot(pack);
    CHECK(!beetleFindPending()); /* VRAM was empty: nothing to look for */
    beetleStats(&stats);
    uint64_t found = stats.found, searches = stats.searches;
    put(705, 7, 16, 48, a);
    put(643, 100, 24, 40, b);
    put(768, 0, 16, 48, a);
    put(0, 400, 16, 1, palette);
    put(16, 400, 16, 1, other);
    stateLoaded();
    CHECK(!owner(710, 20, &crc, &ux, &uy)); /* nobody saw it arrive */
    /* the game goes on before the search is done: a copy, a new upload over one of them, an area put aside */
    move(705, 7, 832, 0, 16, 48);
    load(768, 0, 16, 48, newer);
    uint16_t* aside = malloc(16 * 48 * 2);
    CHECK(aside);
    store(705, 7, 16, 48, aside);
    /* (its palette is the state's) */
    CHECK(texturePackSample(textureCacheGet(written), written, 0, &s) && s.rgba[1] == 255);
    CHECK(loaded());
    CHECK(owner(710, 20, &crc, &ux, &uy) && crc == beetleCrc(a, SDL_arraysize(a)) && ux == 5 && uy == 13);
    CHECK(owner(833, 2, &crc, &ux, &uy) && crc == beetleCrc(a, SDL_arraysize(a)) && ux == 1 && uy == 2);
    CHECK(owner(769, 2, &crc, &ux, &uy) && crc == beetleCrc(newer, SDL_arraysize(newer)) && ux == 1 && uy == 2);
    CHECK(owner(643, 100, &crc, &ux, &uy) && crc == beetleCrc(b, SDL_arraysize(b)) && !ux && !uy);
    CHECK(!owner(300, 300, &crc, &ux, &uy)); /* a plain area is no picture */
    CHECK(texturePackSample(textureCacheGet(at), at, 0, &s) && s.scale == 4 && s.rgba[0] == 255 && s.v == 7);
    CHECK(texturePackSample(textureCacheGet(copied), copied, 0, &s) && s.rgba[0] == 255);
    CHECK(texturePackSample(textureCacheGet(direct), direct, 0, &s) && s.scale == 2 && s.rgba[2] == 255);
    CHECK(texturePackSample(textureCacheGet(written), written, 0, &s) && s.rgba[1] == 255);
    beetleStats(&stats);
    CHECK(stats.found == found + 2 && stats.searches == searches + 1);
    /* what the game had put aside comes back under its name */
    fill(705, 7, 16, 48);
    CHECK(!owner(710, 20, &crc, &ux, &uy));
    load(705, 7, 16, 48, aside);
    free(aside);
    CHECK(owner(710, 20, &crc, &ux, &uy) && crc == beetleCrc(a, SDL_arraysize(a)) && ux == 5 && uy == 13);

    /* Drawn over since it came: not that picture any more, unlike the one beside it. */
    put(576, 256, 16, 48, a);
    vramShadow[270][580] ^= 1;
    put(592, 256, 16, 48, a);
    stateLoaded();
    CHECK(loaded());
    CHECK(!owner(577, 257, &crc, &ux, &uy));
    CHECK(owner(593, 257, &crc, &ux, &uy) && crc == beetleCrc(a, SDL_arraysize(a)) && ux == 1 && uy == 1);

    /* Load after load (rewind): one search, for the last; nothing piles up. */
    beetleStats(&stats);
    searches = stats.searches;
    int slots = stats.slots;
    for (int i = 0; i < 200; ++i) {
        fillRandom(keep, SDL_arraysize(keep), 0);
        put(320, 0, 32, 64, keep);
        put(705, 7, 16, 48, i & 1 ? a : newer);
        stateLoaded();
        (void)texturePackSample(textureCacheGet(copied), copied, 0, &s);
    }
    beetleStats(&stats);
    CHECK(stats.slots <= slots + 2);
    CHECK(loaded());
    beetleStats(&stats);
    CHECK(stats.searches <= searches + 2);
    CHECK(owner(710, 20, &crc, &ux, &uy) && crc == beetleCrc(a, SDL_arraysize(a)));
    CHECK(texturePackSample(textureCacheGet(at), at, 0, &s) && s.rgba[0] == 255);

    /* The pack off, and chosen again in the middle of play: the same. */
    texturePackBeetleSetRoot("");
    CHECK(!beetleFindPending());
    vramReset();
    load(705, 7, 16, 48, a);
    load(0, 400, 16, 1, palette);
    texturePackBeetleSetRoot(pack);
    CHECK(loaded());
    CHECK(texturePackSample(textureCacheGet(at), at, 0, &s) && s.rgba[0] == 255);
    /* Closed while it looks. */
    put(643, 100, 24, 40, b);
    stateLoaded();
    (void)beetleFindPending();
    texturePackBeetleSetRoot("");
    CHECK(!beetleFindPending() && !beetleTrackEnabled());
    texturePackBeetleSetRoot(pack);
    return 0;
}

/* The folder of a pack's files, also when the one it was unpacked into is given. */
static int testFolder(const char* scratch) {
    char outer[3000], path[3400], inner[3400], got[3400];
    snprintf(outer, sizeof(outer), "%s/unpacked", scratch);
    snprintf(path, sizeof(path), "%s/notes", outer);
    CHECK(SDL_CreateDirectory(path) && !texturePackBeetleIn(outer, got, sizeof(got)));
    snprintf(path, sizeof(path), "%s/notes/read-me.png", outer);
    CHECK(png(path, 8, 8, RED, NULL, 0) && !texturePackBeetleIn(outer, got, sizeof(got))); /* (no upload's name) */
    for (int i = 0; i < 2; ++i) { /* the first by name, whichever was there first */
        snprintf(inner, sizeof(inner), "%s/[%s] game-texture-replacements", outer, i ? "a" : "b");
        snprintf(path, sizeof(path), "%s/1a2b3c-4d5e6f.png", inner);
        CHECK(SDL_CreateDirectory(inner) && png(path, 8, 8, RED, NULL, 0));
        CHECK(texturePackBeetleIn(outer, got, sizeof(got)) && !strcmp(got, inner));
        CHECK(texturePackBeetleIn(inner, got, sizeof(got)) && !strcmp(got, inner));
    }
    CHECK(!texturePackBeetleIn(outer, got, strlen(inner)) && !texturePackBeetleIn("", got, sizeof(got)));
    snprintf(path, sizeof(path), "%s/1a2b3c-4d5e6f.png", outer);
    CHECK(png(path, 8, 8, RED, NULL, 0));
    CHECK(texturePackBeetleIn(outer, got, sizeof(got)) && !strcmp(got, outer)); /* its own files come first */
    return 0;
}

int main(int argc, char** argv) {
    CHECK(argc >= 3);
    CHECK(testSetEnv("XG_SETTINGS", argv[2]) == 0);
    CHECK(testSetEnv("XG_TEXTURE_PACK", "none") == 0);
    CHECK(SDL_Init(0));
    vramReset();
    textureCacheReset();

    /* The names are zlib's CRC-32 of the halfwords, little-endian (the core's dumps: xg-mrj.1). */
    {
        const uint16_t w[4] = {0x1234, 0xABCD, 0x0000, 0xFFFF};
        CHECK(beetleCrc(w, 4) == 0x8043be1bu);
    }

    /* The pack folder (written before the tracking starts: it needs one file to be on). */
    snprintf(dir, sizeof(dir), "%s/beetle", argv[1]);
    CHECK(SDL_CreateDirectory(dir));
    char path[3400], sub[3400];
    static uint16_t T1[16 * 16], T2[16 * 16], T3[16 * 16], T4[16 * 16], T5[16 * 16], T6[32 * 16], T7[32 * 16],
        T8[16 * 16], T9[16 * 16], T10[16 * 16], A[64 * 64], P1[16], P2[16], Pw[512];
    fillRandom(T1, 256, 0); fillRandom(T2, 256, 0); fillRandom(T3, 256, 0); fillRandom(T4, 256, 0); fillRandom(T5, 256, 0);
    fillRandom(T6, 512, 1); fillRandom(T7, 512, 1); fillRandom(T8, 256, 0); fillRandom(T9, 256, 0); fillRandom(T10, 256, 0);
    fillRandom(A, 64 * 64, 0); fillRandom(P1, 16, 1); fillRandom(P2, 16, 1); fillRandom(Pw, 512, 1);
    P1[0] = 0; /* index 0 clear, as the game's palettes */
    uint32_t p1 = beetleCrc(P1, 16), p2 = beetleCrc(P2, 16);
    /* T1: 2x, alpha bands 0, 1, 127, 128, 254, 255 */
    const uint8_t alphas[6] = {0, 1, 127, 128, 254, 255};
    CHECK(named(path, sizeof(path), "%x-%x.png", beetleCrc(T1, 256), p1) && png(path, 128, 32, RED, alphas, 6));
    /* T2: upper case hex (the core's Windows builds open it; the port reads either case) */
    {
        char name[64];
        snprintf(name, sizeof(name), "%X-%X.PNG", beetleCrc(T2, 256), p1);
        snprintf(path, sizeof(path), "%s/%s", dir, name);
        CHECK(png(path, 64, 16, GREEN, NULL, 0));
    }
    /* T3: a leading zero (the core asks without one: never applied); T4: in a subfolder (top level only) */
    CHECK(named(path, sizeof(path), "0%x-%x.png", beetleCrc(T3, 256), p1) && png(path, 64, 16, GREEN, NULL, 0));
    snprintf(sub, sizeof(sub), "%s/sub", dir);
    CHECK(SDL_CreateDirectory(sub));
    snprintf(path, sizeof(path), "%s/%x-%x.png", sub, beetleCrc(T4, 256), p1);
    CHECK(png(path, 64, 16, GREEN, NULL, 0));
    /* T5: 3x (refused), T8: 16x (taken at 8x), T9: 1x, T10: 1x */
    CHECK(named(path, sizeof(path), "%x-%x.png", beetleCrc(T5, 256), p1) && png(path, 192, 48, GREEN, NULL, 0));
    CHECK(named(path, sizeof(path), "%x-%x.png", beetleCrc(T8, 256), p1) && png(path, 1024, 256, GREEN, NULL, 0));
    CHECK(named(path, sizeof(path), "%x-%x.png", beetleCrc(T9, 256), p1) && png(path, 64, 16, BLUE, NULL, 0));
    CHECK(named(path, sizeof(path), "%x-%x.png", beetleCrc(T10, 256), p1) && png(path, 64, 16, BLUE, NULL, 0));
    /* 15-bit: '<upload>-0.png' is applied, the dump's '<upload>.png' is not */
    CHECK(named(path, sizeof(path), "%x-%x.png", beetleCrc(T6, 512), 0) && png(path, 64, 32, GREEN, NULL, 0));
    CHECK(named(path, sizeof(path), "%x.png", beetleCrc(T7, 512), 0) && png(path, 32, 16, GREEN, NULL, 0));

    settingsSet("beetle_pack", dir);
    texturePackReload();
    CHECK(texturePackBeetleEnabled() && beetleTrackEnabled() && texturePackActive());
    BeetlePackStats bs;
    texturePackBeetleStats(&bs);
    CHECK(bs.files == 7); /* the leading zero, the subfolder and '<upload>.png' are not names */

    /* Uploads beyond capacity stay native until a tracked texel releases a slot. */
    {
        enum { capacity = 8191 };
        BeetleStats stats;
        uint32_t crc;
        int ux, uy;
        uint16_t replacement = capacity + 1;
        int extraX = capacity % VRAM_W;
        int extraY = capacity / VRAM_W;

        beetleTrackReset();
        for (int i = 0; i < capacity; ++i) {
            uint16_t texel = (uint16_t)(i + 1);
            load(i % VRAM_W, i / VRAM_W, 1, 1, &texel);
        }
        beetleStats(&stats);
        CHECK(stats.slots == capacity);

        load(extraX, extraY, 1, 1, &replacement);
        CHECK(!owner(extraX, extraY, &crc, &ux, &uy));
        beetleStats(&stats);
        CHECK(stats.slots == capacity);

        /* Allocation happens before the overwritten owner is released. */
        CHECK(owner(0, 0, &crc, &ux, &uy));
        load(0, 0, 1, 1, &replacement);
        CHECK(!owner(0, 0, &crc, &ux, &uy));
        beetleStats(&stats);
        CHECK(stats.slots == capacity - 1);

        /* Consume the overwrite's freed slot before testing fill. */
        load(extraX, extraY, 1, 1, &replacement);
        CHECK(owner(extraX, extraY, &crc, &ux, &uy) &&
              crc == beetleCrc(&replacement, 1) && ux == 0 && uy == 0);
        beetleStats(&stats);
        CHECK(stats.slots == capacity);

        CHECK(owner(1, 0, &crc, &ux, &uy));
        fill(1, 0, 1, 1);
        CHECK(!owner(1, 0, &crc, &ux, &uy));
        beetleStats(&stats);
        CHECK(stats.slots == capacity - 1);

        uint16_t reused = capacity + 2;
        load(0, extraY + 1, 1, 1, &reused);
        CHECK(owner(0, extraY + 1, &crc, &ux, &uy) &&
              crc == beetleCrc(&reused, 1) && ux == 0 && uy == 0);
        beetleStats(&stats);
        CHECK(stats.slots == capacity);
        beetleTrackReset();
    }

    /* Ownership: per halfword, the last upload wins; a fill lets go; a copy takes the source's places. */
    {
        uint16_t B = 0x5555;
        load(512, 256, 64, 64, A);
        load(533, 269, 1, 1, &B);
        uint32_t crc;
        int ux, uy;
        CHECK(owner(533, 269, &crc, &ux, &uy) && crc == beetleCrc(&B, 1) && ux == 0 && uy == 0);
        CHECK(owner(532, 269, &crc, &ux, &uy) && crc == beetleCrc(A, 64 * 64) && ux == 20 && uy == 13);
        CHECK(owner(534, 269, &crc, &ux, &uy) && crc == beetleCrc(A, 64 * 64) && ux == 22 && uy == 13);
        CHECK(owner(533, 268, &crc, &ux, &uy) && crc == beetleCrc(A, 64 * 64) && ux == 21 && uy == 12);
        fill(520, 276, 4, 2);
        CHECK(!owner(521, 277, &crc, &ux, &uy));
        CHECK(owner(524, 276, &crc, &ux, &uy) && ux == 12 && uy == 20);
        move(512, 256, 640, 256, 16, 16);
        CHECK(owner(645, 259, &crc, &ux, &uy) && crc == beetleCrc(A, 64 * 64) && ux == 5 && uy == 3);
        move(520, 276, 700, 300, 4, 2);
        CHECK(!owner(701, 300, &crc, &ux, &uy));
        /* a state load keeps the owners whose texels VRAM still holds */
        vramShadow[257][514] ^= 1;
        beetleTrackStateLoaded();
        CHECK(!owner(514, 257, &crc, &ux, &uy));
        CHECK(owner(515, 257, &crc, &ux, &uy) && ux == 3 && uy == 1);
        beetleTrackReset(); /* (and no more what the state's VRAM held) */
    }

    /* Palettes: named by the entries their owning uploads sent; 'missing' when any entry is unowned. */
    {
        uint32_t crc = 0;
        load(0, 480, 16, 1, P1);
        CHECK(beetlePaletteName((uint16_t)(480 << 6 | 0), 16, &crc) && crc == p1);
        load(16, 480, 16, 1, P2);
        uint16_t one = 0x1234;
        load(19, 480, 1, 1, &one);
        uint16_t p2mod[16];
        memcpy(p2mod, P2, sizeof(p2mod));
        p2mod[3] = one;
        CHECK(beetlePaletteName((uint16_t)(480 << 6 | 1), 16, &crc) && crc == beetleCrc(p2mod, 16));
        load(32, 480, 8, 1, P2);
        load(40, 480, 8, 1, P2 + 8);
        CHECK(beetlePaletteName((uint16_t)(480 << 6 | 2), 16, &crc) && crc == p2);
        load(48, 480, 16, 1, P2);
        vramShadow[480][51] ^= 0x7FFF; /* a drawing over an entry: the name stands */
        CHECK(beetlePaletteName((uint16_t)(480 << 6 | 3), 16, &crc) && crc == p2);
        load(0, 481, 512, 1, Pw);
        CHECK(beetlePaletteName((uint16_t)(481 << 6 | 16), 256, &crc) && crc == beetleCrc(Pw + 256, 256));
        load(0, 482, 128, 1, Pw); /* 8-bit: 128 entries owned, 128 not */
        CHECK(!beetlePaletteName((uint16_t)(482 << 6), 256, &crc));
        /* 8-bit partial overwrites (field compass 128+128 and Gear reticle 1+198+57). */
        uint16_t combined[256];
        load(0, 483, 256, 1, Pw);
        load(0, 483, 128, 1, Pw + 256);
        memcpy(combined, Pw + 256, 128 * 2);
        memcpy(combined + 128, Pw + 128, 128 * 2);
        CHECK(beetlePaletteName((uint16_t)(483 << 6), 256, &crc) && crc == beetleCrc(combined, 256));
        load(0, 484, 256, 1, Pw);
        load(1, 484, 198, 1, Pw + 200);
        memcpy(combined, Pw, 256 * 2);
        memcpy(combined + 1, Pw + 200, 198 * 2);
        CHECK(beetlePaletteName((uint16_t)(484 << 6), 256, &crc) && crc == beetleCrc(combined, 256));
    }

    const uint16_t clut1 = (uint16_t)(480 << 6 | 0), clut3 = (uint16_t)(480 << 6 | 3);
    TextureSample s;
    /* One image covers the request: the image itself, its origin at the upload's. 2x, alpha classes. */
    {
        load(768, 0, 16, 16, T1);
        TextureRequest r = {(uint16_t)(768 / 64), clut1, 0, 0, 0, 64, 16, 0, 0};
        const DecodedTexture* d = textureCacheGet(r);
        CHECK(d);
        TextureRequest patch = {r.tpage, r.clut, 0, 8, 4, 16, 8, 0, 0};
        CHECK(texturePackSample(d, patch, 0, &s));
        CHECK(s.scale == 2 && s.u == 0 && s.v == 0 && s.w == 64 && s.h == 16 && !s.indices);
        const uint8_t want[6] = {0, 128, 128, 128, 128, 255};
        for (int b = 0; b < 6; ++b) CHECK(s.rgba[(b * 128 / 6 + 2) * 4 + 3] == want[b] && (!b || s.rgba[(b * 128 / 6 + 2) * 4] == 255));
        /* the A/B withholds it; another palette has none */
        textureReplacementsShow(0);
        CHECK(!texturePackSample(d, patch, 0, &s));
        textureReplacementsShow(1);
        CHECK(texturePackSample(d, patch, 0, &s));
        TextureRequest other = r;
        other.clut = clut3;
        const DecodedTexture* d2 = textureCacheGet(other);
        CHECK(d2 && !texturePackSample(d2, other, 0, &s));
        /* the same data elsewhere: the same name */
        load(768, 64, 16, 16, T1);
        TextureRequest moved = {(uint16_t)(768 / 64), clut1, 0, 0, 64, 64, 16, 0, 0};
        CHECK(texturePackSample(textureCacheGet(moved), moved, 0, &s) && s.scale == 2 && s.v == 64);
        /* StoreImage -> overwrite -> LoadImage preserves original upload ownership (same place or moved). */
        uint16_t* saved = malloc(64 * 64 * 2);
        CHECK(saved != NULL);
        store(768, 64, 64, 64, saved);
        fill(768, 64, 64, 64);
        uint32_t ocrc = 0;
        int oux = 0, ouy = 0;
        CHECK(!owner(769, 65, &ocrc, &oux, &ouy));
        load(768, 64, 64, 64, saved);
        CHECK(owner(769, 65, &ocrc, &oux, &ouy) && ocrc == beetleCrc(T1, 256) && oux == 1 && ouy == 1);
        CHECK(texturePackSample(textureCacheGet(moved), moved, 0, &s) && s.scale == 2 && s.v == 64);
        /* Restored to another rectangle (as the field menu backup does): ownership moves with it. */
        load(704, 128, 64, 64, saved);
        CHECK(owner(705, 129, &ocrc, &oux, &ouy) && ocrc == beetleCrc(T1, 256) && oux == 1 && ouy == 1);
        /* Modified pixels do not reuse the stashed ownership. */
        saved[0] ^= 1;
        load(704, 128, 64, 64, saved);
        CHECK(owner(705, 129, &ocrc, &oux, &ouy) && ocrc != beetleCrc(T1, 256));
        free(saved);
    }
    /* Large Beetle sheet (>1M decoded pixels, small compressed file): loads asynchronously on the
     * loader threads instead of blocking the game thread, and crops small patches for the GPU. */
    {
        static uint16_t Big[64 * 204];
        fillRandom(Big, 64 * 204, 1);
        uint32_t bigCrc = beetleCrc(Big, 64 * 204);
        uint32_t p256 = beetleCrc(Pw + 256, 256);
        CHECK(named(path, sizeof(path), "%x-%x.png", bigCrc, p256));
        /* 1024x1632 (128x204 8-bit at 8x = 1.67M pixels, < 20 KB compressed PNG on disk). */
        CHECK(png(path, 1024, 1632, GREEN, NULL, 0));
        reload(0);
        load(0, 481, 512, 1, Pw);
        load(960, 52, 64, 204, Big);
        uint16_t clut256 = (uint16_t)(481 << 6 | 16);
        TextureRequest fullReq = {(uint16_t)(960 / 64 | 1 << 7), clut256, 0, 0, 52, 128, 204, 0, 0};
        TextureRequest smallPatch = {(uint16_t)(960 / 64 | 1 << 7), clut256, 0, 16, 84, 32, 24, 0, 0};
        const DecodedTexture* bd = textureCacheGet(fullReq);
        CHECK(bd != NULL);
        /* First draw queues background decode and stays native until ready. */
        CHECK(!texturePackSample(bd, smallPatch, 0, &s));
        CHECK(loaded());
        vblank += 10; /* a new appearance */
        /* Once decoded, a small unwindowed patch returns a cropped sample with stable revision. */
        CHECK(texturePackSample(bd, smallPatch, 0, &s));
        CHECK(s.scale == 8 && s.u == 16 && s.v == 84 && s.w == 32 && s.h == 24 && s.rgba && s.rgba[1] == 255);
        uint64_t cropRev = s.revision;
        CHECK(texturePackSample(bd, smallPatch, 0, &s) && s.revision == cropRev);
        /* Windowed draws keep the full uncropped sheet. */
        TextureRequest winPatch = smallPatch;
        winPatch.window = 1;
        CHECK(texturePackSample(bd, winPatch, 0, &s) && s.scale == 8 && s.w == 128 && s.h == 204);
    }
    /* File rules: upper case taken; leading zero, subfolder, 3x and '<upload>.png' not; 16x taken at 8x. */
    {
        struct { uint16_t* t; int ok, scale; } cases[] = {{T2, 1, 1}, {T3, 0, 0}, {T4, 0, 0}, {T5, 0, 0}, {T8, 1, 8}};
        for (int i = 0; i < 5; ++i) {
            load(832, 0, 16, 16, cases[i].t);
            TextureRequest r = {(uint16_t)(832 / 64), clut1, 0, 0, 0, 64, 16, 0, 0};
            int got = texturePackSample(textureCacheGet(r), r, 0, &s);
            CHECK(got == cases[i].ok && (!got || s.scale == cases[i].scale));
        }
        load(896, 0, 32, 16, T6);
        TextureRequest r15 = {(uint16_t)(896 / 64 | 2 << 7), 0, 0, 0, 0, 32, 16, 0, 0};
        CHECK(texturePackSample(textureCacheGet(r15), r15, 0, &s) && s.scale == 2);
        load(896, 0, 32, 16, T7);
        CHECK(!texturePackSample(textureCacheGet(r15), r15, 0, &s));
        texturePackBeetleStats(&bs);
        CHECK(bs.invalid == 1); /* the 3x file */
    }
    /* A request over two uploads: a composite, each texel from its own upload's image (1x and 8x: the
     * composite at 8x); a 1x1 upload inside one keeps its native texels. */
    {
        load(768, 128, 16, 16, T9);
        load(784, 128, 16, 16, T8);
        TextureRequest r = {(uint16_t)(768 / 64), clut1, 0, 32, 128, 64, 16, 0, 0};
        CHECK(texturePackSample(textureCacheGet(r), r, 0, &s));
        CHECK(s.scale == 8 && s.u == 32 && s.v == 128 && s.w == 64 && s.h == 16);
        CHECK(s.rgba[2] == 255 && s.rgba[1] == 0);                       /* T9: blue */
        CHECK(s.rgba[(63 * 8 + 7) * 4 + 1] == 255);                     /* T8: green */
        uint16_t one = 0x1111;                                          /* index 1 in each texel */
        load(768, 192, 16, 16, T10);
        load(770, 193, 1, 1, &one);
        TextureRequest r2 = {(uint16_t)(768 / 64), clut1, 0, 0, 192, 64, 16, 0, 0};
        CHECK(texturePackSample(textureCacheGet(r2), r2, 0, &s) && s.scale == 1);
        const uint8_t* px = s.rgba + (1 * 64 + 8) * 4;                        /* texel (8,1): the 1x1 upload's */
        int r5 = P1[1] & 31;
        CHECK(px[0] == (uint8_t)(r5 << 3 | r5 >> 2) && px[3] == (P1[1] & 0x8000 ? 128 : 255));
        CHECK(s.rgba[(1 * 64 + 12) * 4 + 2] == 255);                   /* beside it: T10's image */
    }
    if (testPaletteHold()) return 1;
    if (testAhead(argv[1]) || testEmptyRows(argv[1]) || testFound(argv[1]) || testFolder(argv[1])) return 1;
    settingsSet("beetle_pack", dir);
    reload(1);
    load(0, 480, 16, 1, P1);
    /* Precedence: the user's texture pack first (beetle_pack_order=ours), or the Beetle pack. */
    {
        char root[3200];
        snprintf(root, sizeof(root), "%s/ours", argv[1]);
        CHECK(SDL_CreateDirectory(root) && packDir(root));
        TextureRequest r = {(uint16_t)(768 / 64), clut1, 0, 0, 0, 64, 16, 0, 0};
        load(768, 0, 16, 16, T1);
        const DecodedTexture* d = textureCacheGet(r);
        CHECK(d);
        uint8_t* mine = malloc(64 * 16 * 4);
        CHECK(mine);
        for (int i = 0; i < 64 * 16; ++i) memcpy(mine + i * 4, BLUE, 4);
        CHECK(packPng(root, d, 0, 64, 16, mine));
        free(mine);
        texturePackSetRoot(root);
        d = textureCacheGet(r);
        CHECK(texturePackSample(d, r, 0, &s) && s.scale == 1 && s.rgba[2] == 255); /* ours */
        texturePackBeetleSetFirst(1);
        CHECK(texturePackSample(d, r, 0, &s) && s.scale == 2 && s.rgba[30 * 4] == 255); /* the Beetle pack's red */
        texturePackBeetleSetFirst(0);
        CHECK(texturePackSample(d, r, 0, &s) && s.scale == 1);
    }
    if (testIndexGrowth(argv[1])) return 1;
    /* Off: no tracking, no samples. */
    texturePackBeetleSetRoot("");
    CHECK(!texturePackBeetleEnabled() && !beetleTrackEnabled());
    texturePackShutdown();
    SDL_Quit();
    printf("beetle packs: %d checks passed\n", checks);
    return 0;
}
