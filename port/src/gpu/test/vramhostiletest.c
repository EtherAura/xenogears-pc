/* The CPU copy of VRAM and what is remembered of its pixels (vram.c) from a hostile state (system/test/statehostile.h):
 * the uploads a texture may come from, the screens read back, who drew where.
 *
 * A game's frames are drawn up to there, and after each load textures are looked up all over VRAM and the next frames
 * are drawn, on a renderer that looks at what it is given (hostilegpu.h). */
#include "../vram.c"

#include "system/test/statehostile.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

#include "hostilegpu.h"

enum { DRAWN, READ_BACK, BY_THE_CPU, SITUATIONS };

static uint32_t screen[320 * 224 / 2]; /* the game's: a screen it read back */

static void vramAllStateIo(XgState* s) {
    vramStateIo(s);
    vramStampsStateIo(s);
}

static void play(void) {
    presentSetAspectText("4:3");
    vramOwnedDeviceDefault(situation == BY_THE_CPU, 0);
    gpuStart();
    for (int y = 0; y < 256; y += 16) {
        vramStampClock((uint32_t)(100 + y / 16));
        LoadImage(&(RECT){512, (s16)y, 64, 16}, gpuPixels);
    }
    vramStampClock(200);
    LoadImage(&(RECT){960, 256, 64, 256}, gpuPixels); /* a texture page in VRAM's last corner */
    for (int i = 0; i < 3; i++) {
        gpuFrame(i);
        if (situation == BY_THE_CPU) StoreImage(&(RECT){0, (s16)gpuBack(i), 320, 224}, screen);
    }
    if (situation == READ_BACK) {
        StoreImage(&(RECT){0, 0, 320, 224}, screen);
        StoreImage(&(RECT){0, 256, 320, 224}, screen);
        for (int i = 0; i < 70; i++) LoadImage(&(RECT){(s16)(640 + i), 0, 40, 200}, gpuPixels); /* once round the uploads */
    }
    gp0StateFlush();
}

static void ranges(void) {
    static const uint32_t zeroRow[1 << TILE_SHIFT];
    EXPECT(uploadNext < 64 && captureSize[0] <= VRAM_W * VRAM_H && captureSize[1] <= VRAM_W * VRAM_H);
    EXPECT(stampClock >= 1);
    for (int i = 0; i < 64; i++) {
        VRect r = uploads[i].r;
        EXPECT(uploads[i].generation == 0 || (r.x0 >= 0 && r.y0 >= 0 && r.x1 < VRAM_W && r.y1 < VRAM_H));
    }
    for (int ty = 0; ty < TILES_Y; ty++) {
        uint64_t bits = stampedTiles.rows[ty];
        int y0 = ty << TILE_SHIFT;
        for (int tx = 0; tx < TILES_X; tx++) {
            if (bits & (1ull << tx)) continue;
            int x0 = tx << TILE_SHIFT;
            for (int y = y0; y < y0 + (1 << TILE_SHIFT); y++)
                EXPECT(memcmp(&stamps[y][x0], zeroRow, sizeof(zeroRow)) == 0);
        }
    }
}

/* The game goes on. */
static void run(void) {
    for (int y = 0; y < VRAM_H; y += 73) {
        for (int x = 0; x < VRAM_W; x += 93) {
            VRect at = {x, y, x, y}, r;
            unsigned index;
            uint64_t made;
            if (vramUploadCoverAt(at, &r, &index, &made)) {
                EXPECT(r.x0 >= 0 && r.x0 <= x && r.x1 >= x && r.x1 < VRAM_W && r.y0 >= 0 && r.y0 <= y && r.y1 >= y && r.y1 < VRAM_H);
                EXPECT(vramUploadIntact(index, r, made));
            }
            VRect page = {x & ~63, y & ~255, (x & ~63) + 63, (y & ~255) + 255};
            uint32_t from, to;
            if (vramStableRegion(at, page, &r, &from, &to)) {
                EXPECT(r.x0 >= page.x0 && r.x0 <= x && r.x1 >= x && r.x1 <= page.x1 &&
                       r.y0 >= page.y0 && r.y0 <= y && r.y1 >= y && r.y1 <= page.y1);
                EXPECT(from >= 1 && from <= to);
            }
        }
    }
    LoadImage(&(RECT){0, 0, 320, 224}, screen);
    LoadImage(&(RECT){700, 300, 320, 212}, gpuPixels);
    gpuFrame(3);
    StoreImage(&(RECT){0, 256, 320, 224}, screen);
    gpuFrame(4);
}

int main(void) {
    for (situation = 0; situation < SITUATIONS; situation++) {
        play();
        hostileTake(vramAllStateIo);
        EXPECT(hostileLoad(vramAllStateIo, 0));
        ranges();
        EXPECT(uploads[0].generation != 0 && (captureSize[0] >= 320 * 224 || captureSize[1] >= 320 * 224) == (situation != DRAWN));
        /* Multi-strip page uploaded across 16 vblanks must survive save + load. */
        {
            VRect page = {512, 0, 575, 255}, sample = {520, 32, 535, 47}, reg = {0};
            uint32_t from = 0, to = 0;
            EXPECT(vramStableRegion(sample, page, &reg, &from, &to));
            EXPECT(reg.x0 == 512 && reg.y0 == 0 && reg.x1 == 575 && reg.y1 == 255);
        }
        /* Targeted hostile stamp mutations: oversized runCount refused, zero clock clamped. */
        for (int c = 0; c < hostileCount; c++) {
            if (strcmp(hostileSaved[c].tag, "runCount") == 0) {
                uint64_t was, tooMany = (uint64_t)VRAM_W * VRAM_H + 1;
                memcpy(&was, hostileSaved[c].data, sizeof(was));
                memcpy(hostileSaved[c].data, &tooMany, sizeof(tooMany));
                EXPECT(!hostileLoad(vramAllStateIo, 0));
                memcpy(hostileSaved[c].data, &was, sizeof(was));
            } else if (strcmp(hostileSaved[c].tag, "clock") == 0) {
                uint32_t was, zero = 0;
                memcpy(&was, hostileSaved[c].data, sizeof(was));
                memcpy(hostileSaved[c].data, &zero, sizeof(zero));
                EXPECT(hostileLoad(vramAllStateIo, 0));
                ranges();
                memcpy(hostileSaved[c].data, &was, sizeof(was));
            }
        }
        for (int i = 0; i < 700; i++) {
            seed = (uint64_t)situation * 100000 + (uint64_t)i + 1;
            if (!hostileLoad(vramAllStateIo, seed)) continue;
            ranges();
            run();
        }
        gpuShutdown();
    }
    printf("vramhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
