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

static void play(void) {
    presentSetAspectText("4:3");
    vramOwnedDeviceDefault(situation == BY_THE_CPU, 0);
    gpuStart();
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
    EXPECT(uploadNext < 64 && captureSize[0] <= VRAM_W * VRAM_H && captureSize[1] <= VRAM_W * VRAM_H);
    for (int i = 0; i < 64; i++) {
        VRect r = uploads[i].r;
        EXPECT(uploads[i].generation == 0 || (r.x0 >= 0 && r.y0 >= 0 && r.x1 < VRAM_W && r.y1 < VRAM_H));
    }
}

/* The game goes on. */
static void run(void) {
    for (int y = 0; y < VRAM_H; y += 73) {
        for (int x = 0; x < VRAM_W; x += 93) {
            VRect at = {x, y, x, y}, r;
            unsigned index;
            uint64_t made;
            if (!vramUploadCoverAt(at, &r, &index, &made)) continue;
            EXPECT(r.x0 >= 0 && r.x0 <= x && r.x1 >= x && r.x1 < VRAM_W && r.y0 >= 0 && r.y0 <= y && r.y1 >= y && r.y1 < VRAM_H);
            EXPECT(vramUploadIntact(index, r, made));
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
        hostileTake(vramStateIo);
        EXPECT(hostileLoad(vramStateIo, 0));
        ranges();
        EXPECT(uploads[0].generation != 0 && (captureSize[0] >= 320 * 224 || captureSize[1] >= 320 * 224) == (situation != DRAWN));
        for (int i = 0; i < 700; i++) {
            seed = (uint64_t)situation * 100000 + (uint64_t)i + 1;
            if (!hostileLoad(vramStateIo, seed)) continue;
            ranges();
            run();
        }
        gpuShutdown();
    }
    printf("vramhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
