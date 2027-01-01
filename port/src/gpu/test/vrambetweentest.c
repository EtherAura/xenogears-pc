/* Battling can skip a picture between after a rewind. Compare the saved
 * CPU tile hints across the same wait with and without that picture. */
#include "../vram.c"
#include "system/test/statehostile.h"

static int checks, failures;
#include "test/check.h"
#include "hostilegpu.h"

void SetTile(void* p);
int pcVramKeepDevice(RECT* rect);
void pcVramPutBack(RECT* rect, void* data);
void pcVramKeepDevicePutBack(RECT* rect);

typedef __typeof__(owned) Hints;
static const VRect native = {16, 16, 23, 23};
static const VRect between = {64, 32, 71, 39};

static void draw(VRect r) {
    TILE tile = {0};
    SetTile(&tile);
    setRGB0(&tile, 80, 120, 160);
    tile.x0 = r.x0;
    tile.y0 = r.y0;
    tile.w = r.x1 - r.x0 + 1;
    tile.h = r.y1 - r.y0 + 1;
    DrawPrim(&tile);
}

static void sameHints(const Hints* skipped) {
    EXPECTF(owned.now == skipped->now, "drawn %u, skipped %u", owned.now, skipped->now);
    EXPECT(memcmp(&owned.written, &skipped->written, sizeof owned.written) == 0);
    EXPECT(memcmp(owned.read, skipped->read, sizeof owned.read) == 0);
}

static void waitForBlanks(int picture, int pending, int blanks, int read) {
    RECT clip = {between.x0, between.y0, 16, 16};
    EXPECT(hostileLoad(vramStateIo, 0));
    if (pending) draw(native);
    uint32_t start = owned.now;
    if (picture) {
        vramBookkeepingKeep();
        EXPECT(vramKeepBegin());
        EXPECT(pcVramKeepDevice(&clip));
        draw(between);
        EXPECT(vramIsDrawn(between));
        if (read) {
            vramSyncRect(native);
            vramSyncRect(between);
            EXPECT(!vramIsDrawn(between)); /* the readback still happens */
            EXPECT(!vramCpuOwned(native) && !vramCpuOwned(between));
        }
    }
    for (int i = 0; i < blanks; i++) {
        vramOwnedVBlank();
        EXPECT(owned.now == start + pending);
        EXPECT(!tilesHit(&owned.written, (VRect){0, 0, VRAM_W - 1, VRAM_H - 1}));
    }
    if (picture) {
        vramKeepEnd();
        EXPECT(vramKeepDeviceChanged());
        if (read) {
            /* A masked put back can read even after vramKeepEnd. */
            vramSyncRect(native);
            /* Reading the device-kept tile saved its CPU copy too. */
            uint16_t pixels[VRAM_W * 16];
            int index = 0, x, y, w, h;
            int changed = vramKeepChanged(&index, &x, &y, &w, &h, pixels);
            EXPECT(changed);
            if (changed) pcVramPutBack(&(RECT){x, y, w, h}, pixels);
        }
        pcVramKeepDevicePutBack(&clip);
        vramBookkeepingPutBack();
    }
    EXPECT(!vramBookkeepingHeld());
    EXPECT(tilesHit(&owned.written, native) == (pending && !blanks));
}

static void compare(int pending, int blanks, int read) {
    waitForBlanks(0, pending, blanks, read);
    Hints skipped = owned;
    waitForBlanks(1, pending, blanks, read);
    sameHints(&skipped);
}

static void afterPutBack(int picture) {
    waitForBlanks(picture, 1, 1, 0);
    uint32_t start = owned.now;
    draw(between);
    EXPECT(tilesHit(&owned.written, between));
    vramSyncRect(between);
    EXPECT(owned.read[between.y0 >> TILE_SHIFT][between.x0 >> TILE_SHIFT] == start + 1);
    EXPECT(vramCpuOwned(between));
    for (int i = 1; i <= 9; i++) {
        if (i > 1) draw(native);
        vramOwnedVBlank();
        EXPECT(owned.now == start + i);
        EXPECT(vramCpuOwned(between) == (i <= 8));
        vramOwnedVBlank(); /* an idle blank does not age the hint */
        EXPECT(owned.now == start + i);
    }
}

int main(void) {
    DRAWENV env;
    gpuStart();
    gpuKeeps = 1;
    PutDrawEnv(SetDefDrawEnv(&env, 0, 0, 320, 224));
    /* Start with a live hint elsewhere so clearing all reads would fail. */
    VRect previous = {96, 48, 103, 55};
    draw(previous);
    vramSyncRect(previous);
    vramOwnedVBlank();
    EXPECT(vramCpuOwned(previous));
    hostileTake(vramStateIo);

    for (int pending = 0; pending <= 1; pending++) {
        compare(pending, 1, 0);
        compare(pending, 3, 0);
        compare(pending, 0, 1);
        compare(pending, 1, 1);
    }
    afterPutBack(0);
    Hints skipped = owned;
    afterPutBack(1);
    sameHints(&skipped);

    draw(native);
    Hints before = owned;
    vramBookkeepingKeep();
    vramBookkeepingPutBack(); /* vramKeepBegin failed */
    EXPECT(!vramBookkeepingHeld());
    sameHints(&before);

    /* Upload stamps and stampClock must also be restored across a picture between. */
    vramStampClock(42);
    vramMarkUploaded(between, 0);
    EXPECT(vramStamp(between.x0, between.y0) == 43);
    vramBookkeepingKeep();
    vramStampClock(99);
    vramMarkDrawn(between);
    EXPECT(vramStamp(between.x0, between.y0) == 0);
    vramMarkUploaded(native, 0);
    EXPECT(vramStamp(native.x0, native.y0) == 100);
    vramBookkeepingPutBack();
    EXPECT(vramStamp(between.x0, between.y0) == 43);
    EXPECT(vramStamp(native.x0, native.y0) == 0);
    EXPECT(stampClock == 43);

    gpuShutdown();
    printf("vrambetweentest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
