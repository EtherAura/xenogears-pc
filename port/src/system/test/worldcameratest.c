/* The game's world camera owns the target heading. R3 undoes only the
 * right-stick turns it accepted, leaving scripted and shoulder turns alone. */
#include <math.h>
#include "worldmap/worldmap.h"
#include "pc_camera.h"
#include "system/settings.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

static sWorldmapState world;
sWorldmapState* gWorldmapState = &world;
s32 worldMapGearMode, worldmapSizeX = 1, worldmapSizeY = 1;
s16 worldmapPlayerDirection;
u16 worldmapInput1_0;
SVECTOR worldmapRotation;
VECTOR worldmapRadarPosition, worldmapRadarPosition3, worldmapGridInputPosition;
s32 worldmap_taskWorldCamera_init(s32 index);
s32 worldmap_taskWorldCamera_update(s32 index);
s32 changeWorldmapEntityState(s32 index, s32 state) { return 1; }
s32 pcWm60On(void) { return 0; }
s32 pcWm60OffTick(void) { return 0; }
void pcWm60CameraRun(void) {}

static uint32_t now;
static float stick;
static int back;
uint32_t hwVSyncCount(void) { return now; }
void padCameraInput(float* turn, float* tilt, float* zoom, int* recenter) {
    *turn = stick;
    *tilt = *zoom = 0;
    *recenter = back;
    back = 0;
}

static int step(int count, float input) {
    stick = input;
    while (count--) {
        now += 2;
        worldmap_taskWorldCamera_update(0);
    }
    return world.m0_entries[0].m50;
}

static int delta(int a, int b) {
    return ((a - b + 0x800) & 0xfff) - 0x800;
}

int main(void) {
    CHECK(!testSetEnv("XG_SETTINGS", "none"));
    settingsSetInt("free_camera", 1);
    sWorldmapStateEntry* p = &world.m0_entries[0];
    worldmapPlayerDirection = 0xF80;
    for (int sign = -1; sign <= 1; sign += 2) {
        worldmap_taskWorldCamera_init(0);
        CHECK(step(1, 0) == worldmapPlayerDirection);
        step(50, sign); /* more than half a turn */
        int last = step(2, 0);
        CHECK(sign * delta(last, worldmapPlayerDirection) < -1500);
        back = 1;
        for (int i = 0; i < 64; i++) {
            int target = step(1, sign); /* held through the reset */
            int amount = sign * delta(target, last);
            CHECK(amount >= 0 && amount < 0x200);
            last = target;
        }
        CHECK(last == worldmapPlayerDirection);
        CHECK(step(1, 0) == last);
        CHECK(step(8, sign) != last); /* a fresh gesture */
        step(2, 0);
        worldmapInput1_0 = 8;
        step(1, 0);
        worldmapInput1_0 = 0;
        back = 1; /* during the game's own 45-degree shoulder turn */
        CHECK(step(64, 0) == ((worldmapPlayerDirection + 0x200) & 0xfff));
    }

    /* Once a script or a new map has replaced the target, old turns have
     * nothing to undo. Resume steering to check that R3 has no stale yaw. */
    const int requests[] = {0, 9, 10, 15, 16, 17};
    for (size_t i = 0; i < SDL_arraysize(requests); i++) {
        step(12, 1);
        step(2, 0);
        if (requests[i]) {
            p->m4_request = requests[i];
            step(1, 0);
        } else {
            worldmap_taskWorldCamera_init(0);
        }
        p->m20_subState = 0;
        int target = p->m50;
        back = 1;
        CHECK(step(64, 0) == target);
    }

    int target = p->m50;
    settingsPin("free_camera", "0");
    CHECK(step(60, 1) == target);
    back = 1;
    CHECK(step(60, -1) == target);
    /* Slice 4: world-map subpixel Mode1 & Mode2 view offsets preserve fractions. */
    {
        double off[3];
        MATRIX id = {.m = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, .t = {0, 0, 500}};
        double eye1[3] = {0.25, -0.5, -500.75}, at1[3] = {0.25, -0.5, 0.0};
        CHECK(pcWorldViewOffsetMode1(off, &id, 0.0, 0.0, 0.0, 0.0, eye1, at1));
        CHECK(fabs(off[0] + 0.25) < 1e-4 && fabs(off[1] - 0.5) < 1e-4 && fabs(off[2] - 0.75) < 1e-4);
        /* Mode1 orbit eye reconstruction with fractional distance. */
        double atOrbit[3] = {0.0, 0.0, 0.0}, eyeInt[3] = {0.0, 0.0, -500.0};
        CHECK(pcWorldViewOffsetMode1(off, &id, 0.0, 0.0, 0.0, 500.375, eyeInt, atOrbit));
        CHECK(fabs(off[2] - 0.375) < 1e-4);
        /* Mode2 look-at (z x up = x): up = (0, -4096, 0), forward = (0, 0, +1) -> x = (+1, 0, 0). */
        SVECTOR up = {0, -4096, 0, 0};
        CHECK(pcWorldViewOffsetMode2(off, &id, eye1, at1, &up));
        CHECK(fabs(off[0] + 0.25) < 1e-4 && fabs(off[1] - 0.5) < 1e-4 && fabs(off[2] - 0.75) < 1e-4);
    }
    printf("world camera: %d checks passed\n", checks);
    return 0;
}
