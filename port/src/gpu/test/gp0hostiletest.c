/* The GPU command stream's saved numbers (gp0.c) from a hostile state (system/test/statehostile.h): the drawing
 * environment, a command, a line strip or an image cut short, the texture cache and the walks owed to it.
 *
 * A game's frames are drawn up to there, and after each load what was cut short comes to its end and the next frame is
 * drawn, on a renderer that looks at what it is given (hostilegpu.h). */
#include "../gp0.c"

#include "system/test/statehostile.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

#include "hostilegpu.h"

enum { OWED, STALE, LOADING, STRIP, PACKET, WIDE, SITUATIONS };

/* One actor and one part per table. The pack has just one in-between. */
static const SpritePose* poseTable(uint64_t key, const SpritePose* pose) {
    static int actor;
    OTag packet = 0;
    pcSpritePosePart(&actor, &packet, NULL, NULL, NULL, 0, 0, 0, 0, 4, 4);
    const SpritePose* drawing = spritePoseTimed(&actor, key, pose);
    widePacketsDone();
    return drawing;
}

static void heldPoses(void) {
    static const SpritePose a = {.revision = 1}, b = {.revision = 2}, tween = {.revision = 3};
    hostileChanged = "pose timing";
    gpuTweenKey = spritePoseTween(1, 2);
    gpuTween = &tween;
    for (int i = 0; i < 6; i++) EXPECT(poseTable(1, &a) == &a);
    EXPECT(poseTable(2, &b) == &tween);
    /* The first half of B's six tables uses the A-to-B drawing. */
    unsigned time = widePoseTime();
    wideHold(0);
    gp0Hold(0);
    const SpritePose* control[3];
    for (int i = 0; i < 3; i++) control[i] = poseTable(2, &b);
    EXPECT(control[0] == &tween && control[1] == &tween && control[2] == &b);
    unsigned serial = widePoseSerial();
    for (int i = 0; i <= 10; i++) {
        wideHold(1);
        gp0Hold(1);
        EXPECT(widePoseTime() == time && widePoseSerial() == serial + i);
        if (i < 10) EXPECT(poseTable(1, &a) == &a);
    }
    for (int i = 0; i < 3; i++) EXPECT(poseTable(2, &b) == control[i]);
    /* Give up with a group still referring to a borrowed drawing. */
    OTag packet = 0;
    pcSpritePosePart(&a, &packet, NULL, NULL, NULL, 0, 0, 0, 0, 4, 4);
    PoseGroup* group = widePoseGroup(1);
    EXPECT(group != NULL);
    if (group) group->pose = &a;
    wideHold(1);
    gp0Hold(1);
    EXPECT(widePoseGroup(1) == NULL);
    gpuTween = NULL;
}

/* What the game is at when the state is taken. */
static void play(void) {
    static const uint32_t image[] = {0xA0000000, 100 << 16 | 330, 9 << 16 | 21, 0x11112222, 0x33334444, 0x55556666};
    static const uint32_t strip[] = {0x5A0000FF, 60 << 16 | 30, 0x00FF00, 50 << 16 | 70, 0x4080C0};
    static const uint32_t packet[] = {0x3C808080, 60 << 16 | 30, GPU_CLUT4 << 16, 0x404040, 50 << 16 | 70, GPU_PAGE4 << 16 | 32};
    presentSetAspectText(situation == WIDE ? "16:9" : "4:3");
    gpuStart();
    pcWideSetMode(PC_WIDE_FIELD);
    for (int i = 0; i < 3; i++) gpuFrame(i);
    gpuEnvironments(3);
    gpuOrderingTable();
    gpuScene(40, 30);
    for (int i = 0; i < 4; i++) { /* the walks these owe wait until something is drawn into their page */
        GPU_PACKET(0x2C808080, gpuXy(20, 90 + i), GPU_CLUT4 << 16, gpuXy(60, 90), GPU_PAGE4 << 16 | 40, gpuXy(20, 130),
                   30 << 8, gpuXy(60, 131), 30 << 8 | 40);
    }
    DrawOTag((OTag*)gpuPackets);
    if (situation == STALE) ClearImage(&(RECT){644, 4, 20, 10}, 8, 8, 8);
    if (situation == LOADING) gp0Write(image, 6);
    if (situation == STRIP) gp0Write(strip, 5);
    if (situation == PACKET) gp0Write(packet, 6);
    gp0StateFlush();
}

static void ranges(void) {
    EXPECT(gp.clipX0 >= 0 && gp.clipX0 < VRAM_W && gp.clipX1 >= 0 && gp.clipX1 < VRAM_W);
    EXPECT(gp.clipY0 >= 0 && gp.clipY0 < VRAM_H && gp.clipY1 >= 0 && gp.clipY1 < VRAM_H);
    EXPECT(gp.offX >= -1024 && gp.offX < 1024 && gp.offY >= -1024 && gp.offY < 1024);
    EXPECT(gp.count >= 0 && gp.count < 16 && gp.needed >= 0 && gp.needed <= 16);
    EXPECT(gp.polyPrev.x >= -1024 && gp.polyPrev.x < 1024 && gp.polyPrev.y >= -1024 && gp.polyPrev.y < 1024);
    EXPECT(gp.polyPrev.r == (gp.polyPrev.r & 255) && gp.polyPrev.g == (gp.polyPrev.g & 255) && gp.polyPrev.b == (gp.polyPrev.b & 255));
    EXPECT(gp.loadPos >= 0 && gp.loadPos <= VRAM_W * VRAM_H && gp.loadTotal >= 0 && gp.loadTotal <= VRAM_W * VRAM_H);
    if (gp.loading) {
        EXPECT(gp.loadX >= 0 && gp.loadX < VRAM_W && gp.loadY >= 0 && gp.loadY < VRAM_H);
        EXPECT(gp.loadW >= 1 && gp.loadW <= VRAM_W && gp.loadH >= 1 && gp.loadH <= VRAM_H);
    }
    EXPECT(cacheMaybeStaleCount >= 0 && cacheMaybeStaleCount <= 256);
    EXPECT(cachePendUsed >= 0 && cachePendUsed <= CACHE_PEND_INTS && cachePendSound(cachePendUsed));
}

/* The rest of what was cut short: an image's words, a strip's next corners and its end, a packet's last words (which may
 * make it an image or a strip). */
static void finish(void) {
    static const uint32_t corners[] = {0x20C040, 70 << 16 | 90, 0x4020C0, 20 << 16 | 130, 0x55555555};
    for (int turn = 0; turn < 3; turn++) {
        for (int i = 0; gp.loading && i < VRAM_W * VRAM_H / 2; i++) gp0Write(&(uint32_t){(uint32_t)i}, 1);
        if (gp.polyline) gp0Write(corners, 5);
        for (int i = 0; gp.count && !gp.loading && !gp.polyline && i < 16; i++) gp0Write(&(uint32_t){gpuXy(40 + i, 60 + i)}, 1);
    }
    EXPECT(!gp.loading && !gp.polyline && gp.count == 0);
}

/* The game goes on. */
static void run(void) {
    uint32_t cache[256 * 5];
    gp0InterpolationCache(cache);
    finish();
    gpuOrderingTable(); /* in the drawing environment that is set */
    gpuScene(50, 60);
    DrawOTag((OTag*)gpuPackets);
    gp0VramChanging((VRect){640, 0, 703, 63});
    gpuFrame(3);
}

int main(void) {
    heldPoses();
    hostileMemory(gpuPackets, sizeof gpuPackets);
    hostileMemory(gpuPixels, sizeof gpuPixels);
    hostilePointer("gp.cmdAddr", 0, 8);
    for (situation = 0; situation < SITUATIONS; situation++) {
        play();
        hostileTake(gp0StateIo);
        EXPECT(hostileLoad(gp0StateIo, 0));
        ranges();
        if (situation == OWED || situation == STALE) EXPECT(cachePendUsed > 0 || cacheMaybeStaleCount > 0);
        if (situation == LOADING) EXPECT(gp.loading && gp.loadPos == 6);
        if (situation == STRIP) EXPECT(gp.polyline && gp.polyPrev.x == 70);
        if (situation == PACKET) EXPECT(gp.count == 6 && gp.needed == 12);
        for (int i = 0; i < 1000; i++) {
            seed = (uint64_t)situation * 100000 + (uint64_t)i + 1;
            if (!hostileLoad(gp0StateIo, seed)) continue;
            ranges();
            run();
        }
        gpuShutdown();
    }
    printf("gp0hostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
