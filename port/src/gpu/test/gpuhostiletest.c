/* LIBGPU's (libgpu.c) and the TIM reader's (prim.c) saved numbers from a hostile state (system/test/statehostile.h):
 * the display area the present pass and the wide picture go by, the DrawSync callback, and the TIM reader's cursor in
 * the game's memory.
 *
 * Several display modes (before the first PutDispEnv, 4:3 NTSC, 16:9 wide, 640x480 PAL interlaced, 24-bit movie) and
 * a TIM in memory are set up, saved, loaded with other numbers and run through the present pass (every aspect and
 * scale mode), a vertical blank, a DrawSync callback and ReadTIM. */
#include "../libgpu.c"
#define clampInt primClampInt
#define texWindowWord primTexWindowWord
#define areaWord primAreaWord
#include "../prim.c"
#undef clampInt
#undef texWindowWord
#undef areaWord

#include "system/test/statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

#include "hostilegpu.h"

enum { BOOT, NTSC_43, NTSC_WIDE, PAL_INTERLACED, RGB24, SITUATIONS };

/* The game's memory: a 4-bit TIM with a CLUT at its start, and non-TIM words behind it. */
static u32 timMemory[256];
static int drawSyncCalls;

static void onDrawSync(void) { drawSyncCalls++; }

static void initTimMemory(void) {
    memset(timMemory, 0x55, sizeof timMemory);
    timMemory[0] = 0x10;             /* TIM id */
    timMemory[1] = 0x08;             /* 4-bit with CLUT */
    timMemory[2] = 12 + 16 * 2;      /* CLUT block bytes (11 words) */
    timMemory[3] = 480u << 16 | 0u;  /* CLUT x=0, y=480 */
    timMemory[4] = 1u << 16 | 16u;   /* CLUT 16x1 */
    timMemory[13] = 12 + 16 * 8 * 2; /* pixel block bytes */
    timMemory[14] = 0u << 16 | 640u; /* pixel x=640, y=0 */
    timMemory[15] = 8u << 16 | 16u;  /* pixel 16x8 */
    timMemory[254] = 0x10;           /* 8 bytes left at the end: ReadTIM would read word 2 past the buffer */
    timMemory[255] = 0;
}

static void play(void) {
    DISPENV disp;
    DRAWENV draw;
    initTimMemory();
    presentSetScale(0);
    presentSetFill(0);
    presentSetExpandedVertical(0);
    presentSetAspectText(situation == NTSC_WIDE ? "16:9" : "4:3");
    SetVideoMode(situation == PAL_INTERLACED ? 1 : 0);
    gpuStart();
    if (situation == BOOT) {
        OpenTIM(NULL);
        return;
    }
    DrawSyncCallback(onDrawSync);
    OpenTIM(timMemory);
    if (situation == PAL_INTERLACED) {
        SetDefDispEnv(&disp, 0, 0, 640, 480);
        disp.isinter = 1;
        disp.screen = (RECT){0, 16, 256, 256};
    } else if (situation == RGB24) {
        SetDefDispEnv(&disp, 0, 0, 320, 240);
        disp.isrgb24 = 1;
    } else {
        SetDefDispEnv(&disp, 0, 0, 320, 224);
        disp.screen = (RECT){0, 8, 256, 224};
    }
    PutDispEnv(&disp);
    SetDefDrawEnv(&draw, 0, 256, 320, 224);
    PutDrawEnv(&draw);
    SetDispMask(1);
    if (situation == NTSC_WIDE) {
        presentSetExpandedVertical(1);
        pcWideSetMode(PC_WIDE_FIELD);
        gpuFrame(0);
    } else {
        gpuVBlank();
    }
}

static void io(XgState* s) {
    gpuStateIo(s);
    primStateIo(s);
}

static void ranges(void) {
    const GpuDisplay* d = &g.display;
    EXPECT(d->x >= 0 && d->x < VRAM_W && d->y >= 0 && d->y < VRAM_H);
    EXPECT(d->w == 0 || (d->w >= 4 && d->w <= 696));
    EXPECT(d->h >= 0 && d->h <= (d->rows ? 296 * d->rows : 592));
    EXPECT(d->tvClock >= -108 && d->tvClock <= 2682 && d->tvLine >= -3 && d->tvLine <= 291);
    EXPECT(d->clocks == 0 || (d->clocks >= 4 && d->clocks <= 10));
    EXPECT(d->rows >= (d->clocks != 0) && d->rows <= 2);
    EXPECT(d->frameLines >= (d->clocks != 0 ? 240 : 0) && d->frameLines <= 288);
    EXPECT(timCursor == NULL || xgStateMemory(timCursor, 12));
}

static void run(void) {
    static const char* const aspects[] = {"4:3tv", "4:3fill", "1:1", "16:9", "21:9"};
    TIM_IMAGE tim;

    for (int a = 0; a < 5; a++) {
        presentSetAspectText(aspects[a]);
        for (int scale = 0; scale < 3; scale++) {
            presentSetScale(scale);
            presentSetFill(a == 4 && scale == 1); /* widefill=zoom in integer scale */
            gvkPresent(&g.display, g.vblanks);
        }
    }
    presentSetScale(0);
    presentSetFill(0);
    presentSetAspectText("4:3");
    gpuVBlank();
    drawDone(NULL);
    selfVBlank(NULL);
    if (ReadTIM(&tim) != NULL) {
        EXPECT(tim.prect != NULL && tim.paddr != NULL);
    }
    /* The game goes on with a real display and TIM. */
    OpenTIM(timMemory);
    EXPECT(ReadTIM(&tim) != NULL && tim.crect != NULL && tim.prect != NULL);
    gpuFrame(1);
}

static void loaded(int in) {
    if (!in) return;
    ranges();
    run();
}

static void pictureScale(void) {
    PresentConstants pc;
    uint32_t note[256];
    const int filter = presentFilter();
    presentSetFilter(PRESENT_FILTER_LINEAR);
    presentSetScale(1);
    presentConstants(&g.display, 1280, 720, &pc, note, 256);
    EXPECT(presentPictureInteger() && pc.filterMode == PRESENT_FILTER_NEAREST);
    /* A size query alone leaves the picture in the window unchanged. */
    presentConstants(&g.display, 160, 120, &pc, NULL, 0);
    EXPECT(presentPictureInteger() && pc.filterMode == PRESENT_FILTER_LINEAR);
    presentConstants(&g.display, 160, 120, &pc, note, 256);
    EXPECT(presentScaleMode() == 1 && !presentPictureInteger() && pc.filterMode == PRESENT_FILTER_LINEAR);
    presentSetScale(0);
    presentConstants(&g.display, 1280, 720, &pc, note, 256);
    EXPECT(!presentPictureInteger() && pc.filterMode == PRESENT_FILTER_LINEAR);
    presentSetFilter(filter);
}

int main(void) {
    static const int values[] = {INT32_MIN, -1000, -109, -4, -1, 0, 1, 3, 4, 11, 239, 289, 292, 297, 593, 697, 1024, 2683, INT32_MAX};
    static const size_t fields[] = {
        offsetof(GpuDisplay, x),       offsetof(GpuDisplay, y),      offsetof(GpuDisplay, w),
        offsetof(GpuDisplay, h),       offsetof(GpuDisplay, tvClock), offsetof(GpuDisplay, tvLine),
        offsetof(GpuDisplay, clocks),  offsetof(GpuDisplay, rows),   offsetof(GpuDisplay, frameLines),
        offsetof(GpuDisplay, enabled), offsetof(GpuDisplay, rgb24),
    };

    hostileMemory(timMemory, sizeof timMemory);
    hostilePointer("timCursor", 0, 0);
    hostileFunction("g.drawSyncCallback", 0, 0);

    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        if (situation == NTSC_43) pictureScale();
        EXPECT(stateSame(io));
        ranges();
        hostileTake(io);
        EXPECT(hostileLoad(io, 0));
        loaded(1);
        for (int i = 0; i < 400; i++) {
            seed = (uint64_t)situation * 100000 + (uint64_t)i + 1;
            loaded(hostileLoad(io, seed));
        }
        /* Each field of g.display on its own. */
        for (size_t f = 0; f < sizeof fields / sizeof fields[0]; f++) {
            for (size_t k = 0; k < sizeof values / sizeof values[0]; k++) {
                seed = 500000 + (uint64_t)situation * 10000 + f * 100 + k;
                loaded(stateWith(io, "g.display", fields[f], &values[k], sizeof values[0]));
            }
        }
        /* timCursor near and past the end of game memory. */
        for (int off = -16; off <= 4; off += 4) {
            seed = 900000 + (uint64_t)situation * 100 + (uint64_t)(off + 16);
            u32* p = (u32*)((uint8_t*)timMemory + sizeof timMemory + off);
            loaded(stateWith(io, "timCursor", 0, &p, sizeof p));
        }
        gpuShutdown();
    }
    EXPECT(drawSyncCalls > 0);
    printf("gpuhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
