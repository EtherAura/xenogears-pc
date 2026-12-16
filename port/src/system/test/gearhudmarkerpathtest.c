#include "common.h"

void startGearHudMarkerPath(s32 x0, s32 y0, s32 x1, s32 y1);
void stepGearHudMarkerPath(void);

s32 gearHudMarkerStartX;
s32 gearHudMarkerStartY;
s32 gearHudMarkerEndX;
s32 gearHudMarkerEndY;
s32 gearHudMarkerStepX;
s32 gearHudMarkerStepY;
u8 gearHudMarkerReverseX;
u8 gearHudMarkerReverseY = 1;
s32 gearHudMarkerOffsetX = 64;
s32 gearHudMarkerOffsetY = -64;
s32 gearHudMarkerSpeed;
u8 gearHudMarkerPathDone = 1;

static struct {
    int calls;
    s32 min;
    s32 max;
} rng;

u8 randomInRange(s32 min, s32 max) {
    rng.calls++;
    rng.min = min;
    rng.max = max;
    return 1;
}

static int checks;
#include "test/check.h"

int main(void) {
    startGearHudMarkerPath(4, 8, 2, 9);
    CHECK(gearHudMarkerStartX == 4 && gearHudMarkerStartY == 8);
    CHECK(gearHudMarkerEndX == 2 && gearHudMarkerEndY == 9);
    CHECK(rng.calls == 1);
    CHECK(rng.min == 1 && rng.max == 8);
    CHECK(gearHudMarkerSpeed == 1);
    CHECK(gearHudMarkerStepX == 256 && gearHudMarkerStepY == 128);
    CHECK(gearHudMarkerReverseX == 1 && gearHudMarkerReverseY == 0);
    CHECK(gearHudMarkerOffsetX == 0 && gearHudMarkerOffsetY == 0);
    CHECK(gearHudMarkerPathDone == 0);

    stepGearHudMarkerPath();
    stepGearHudMarkerPath();
    CHECK(gearHudMarkerOffsetX == -512 && gearHudMarkerOffsetY == 256);
    CHECK(gearHudMarkerPathDone == 0);

    stepGearHudMarkerPath();
    CHECK(gearHudMarkerOffsetX == -768 && gearHudMarkerOffsetY == 384);
    CHECK(gearHudMarkerPathDone == 1);
    CHECK(rng.calls == 1);

    startGearHudMarkerPath(3, 4, 3, 9);
    CHECK(gearHudMarkerStartX == 3 && gearHudMarkerStartY == 4);
    CHECK(gearHudMarkerEndX == 3 && gearHudMarkerEndY == 9);
    CHECK(rng.calls == 1);
    CHECK(gearHudMarkerSpeed == 1);
    CHECK(gearHudMarkerStepX == 256 && gearHudMarkerStepY == 128);
    CHECK(gearHudMarkerReverseX == 1 && gearHudMarkerReverseY == 0);
    CHECK(gearHudMarkerOffsetX == -768 && gearHudMarkerOffsetY == 384);
    CHECK(gearHudMarkerPathDone == 1);

    printf("Gear HUD marker path: %d checks passed\n", checks);
    return 0;
}
