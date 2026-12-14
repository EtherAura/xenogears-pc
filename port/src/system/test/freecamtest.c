/* The free camera's test switches (system/freecam.c, xg-xil4q), disc-free: wrap() returns for any
 * angle (1e30 and inf no longer loop forever) and leaves a frame's turn as it was; XG_FREECAM fields
 * that are not finite take their defaults and the others are held to the camera's ranges, so the
 * free frames keep a finite turn, pitch and zoom and an eye at the zoomed distance; XG_FREECAM_SWEEP
 * with a negative first or gap, or a gap the period cannot hold, is refused, and a valid sweep keeps
 * its timing; XG_WORLDCAM=nan,0 gives a tilt and zoom inside the clamps on a first-person frame.
 *
 * freecam.c is included whole (its statics are checked directly); settings.c runs with
 * XG_SETTINGS=none. `freecamtest wrap|field|sweep|world` runs one part. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../../test/env.h"
#include "../freecam.c"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* the game's side */
FieldBss_800AF880 fieldSceneState;
FieldBss_800B2184 op9DVar1;
s32 fieldMapNumber;
s32 g_totalActors;
u16 padButtonForScripts;
u8 renderCharsDisabled;

static uint32_t vblank = 1;
static float stickTurn;
uint32_t hwVSyncCount(void) { return vblank; }
void padCameraInput(float* turn, float* tilt, float* zoom, int* recenter) {
    *turn = stickTurn; *tilt = 0; *zoom = 0; *recenter = 0;
}
void padCameraMouse(float* dx, float* dy) { (void)dx; (void)dy; }
int pcWideGetMode(void) { return PC_WIDE_FIELD; }
void presentNoticeWhy(const char* why, const char* fmt, ...) { (void)why; (void)fmt; }

static int inRange(double a) { return isnan(a) || (a >= -M_PI && a <= M_PI); }

static void testWrap(void) {
    CHECK(inRange(wrap(1e30)));
    CHECK(inRange(wrap(-1e30)));
    CHECK(inRange(wrap(INFINITY)));
    CHECK(inRange(wrap(-INFINITY)));
    CHECK(isnan(wrap(NAN)));
    CHECK(fabs(wrap(1e30)) <= M_PI);
    /* inside the range: as it is; one turn outside (a frame's step): exactly the old loop's result */
    for (int i = -1000; i <= 1000; i++) {
        double a = i * (M_PI / 1000);
        CHECK(wrap(a) == a);
    }
    for (int i = 1; i <= 1000; i++) {
        double a = M_PI + i * (2 * M_PI / 1000) * 0.999;
        CHECK(wrap(a) == a - 2 * M_PI);
        CHECK(wrap(-a) == -a + 2 * M_PI);
    }
    CHECK(wrap(M_PI) == M_PI);
    CHECK(wrap(-M_PI) == -M_PI);
}

/* fresh camera state, XG_FREECAM as given; the game's camera follows (mode 0) */
static void resetField(const char* freecam) {
    memset(&fc, 0, sizeof(fc));
    memset(&fieldSceneState, 0, sizeof(fieldSceneState));
    fieldSceneState.mB4_cameraInterpolationMode = 0;
    testSetEnv("XG_FREECAM", freecam);
}

static void runField(const char* freecam) {
    resetField(freecam);
    for (int frame = 0; frame < 40; frame++) {
        vblank++;
        VECTOR at = {100 << 16, -50 << 16, 200 << 16, 0};
        VECTOR eye = {at.vx + (1000 << 16), at.vy - (500 << 16), at.vz, 0};
        double gdist = sqrt(1000.0 * 1000 + 500.0 * 500) * 65536;
        stickTurn = frame % 3 == 0 ? 0.5f : 0;
        pcFieldCamera(&eye, &at);
        CHECK(isfinite(fc.turn) && isfinite(fc.pitch) && isfinite(fc.zoom) && isfinite(fc.blend));
        CHECK(fc.turn >= -M_PI && fc.turn <= M_PI);
        CHECK(fc.pitch >= PITCH_MIN && fc.pitch <= PITCH_MAX);
        CHECK(fc.zoom >= ZOOM_MIN && fc.zoom <= ZOOM_MAX);
        double dx = (double)eye.vx - at.vx, dy = (double)eye.vy - at.vy, dz = (double)eye.vz - at.vz;
        double d = sqrt(dx * dx + dy * dy + dz * dz);
        CHECK(d <= gdist * ZOOM_MAX + 4);   /* while blending the eye is between the game's and the free one */
        if (fc.blend >= 1) CHECK(fabs(d - gdist * fc.zoom) < 4);
    }
    stickTurn = 0;
}

static void testField(void) {
    testSetEnv("XG_FREECAM_LIMITS", "1");
    fieldMapNumber = freecamLimits[1].field;   /* a room with refused headings: roomBand's index runs */
    runField("30,1,inf");
    CHECK(fc.startTurn == 0 && fc.startPitch == 30 && fc.startZoom == 1);
    runField("nan,nan,nan");
    CHECK(fc.startTurn == 0 && fc.startPitch == 0 && fc.startZoom == 1);
    runField("30,1,1e30");
    CHECK(isfinite(fc.startTurn) && fabs(fc.startTurn) <= 360);
    runField("-inf,inf,-inf");
    CHECK(fc.startTurn == 0 && fc.startPitch == 0 && fc.startZoom == 1);
    runField("100,5,720");
    CHECK(fc.startPitch == PITCH_MAX_DEG && fc.startZoom == ZOOM_MAX && fc.startTurn == 0);
    runField("2,0.01,-400");
    CHECK(fc.startPitch == PITCH_MIN_DEG && fc.startZoom == ZOOM_MIN && fc.startTurn == -40);
    /* valid values: read as before */
    runField("30,1.2,45");
    CHECK(fc.startPitch == 30 && fc.startZoom == 1.2 && fc.startTurn == 45);
    runField("0,0.8");
    CHECK(fc.startPitch == 0 && fc.startZoom == 0.8 && fc.startTurn == 0);
    /* the first free frame starts exactly where it is asked to */
    resetField("30,1.2,45");
    fieldMapNumber = -1;
    {
        vblank++;
        VECTOR at = {0, 0, 0, 0};
        VECTOR eye = {1000 << 16, -500 << 16, 0, 0};
        pcFieldCamera(&eye, &at);
        CHECK(fc.turn == 45 * M_PI / 180 && fc.pitch == 30 * M_PI / 180 && fc.zoom == 1.2);
    }
}

static void resetSweep(const char* sweep) {
    memset(&sw, 0, sizeof(sw));
    testSetEnv("XG_FREECAM_SWEEP", sweep);
}

static void testSweep(void) {
    static const char* refused[] = {"0,-1728,1", "0,-5000,1", "0,-1,1", "-5,10,1", "0,2147483000,1", "0,0,0"};
    static const uint32_t at[] = {0, 1, 5, 6, 100, 1727, 1728, 5000, 100000, 0x7fffffffu};
    double h, p, z; int chars;
    for (unsigned i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        resetSweep(refused[i]);
        for (unsigned k = 0; k < sizeof(at) / sizeof(at[0]); k++) CHECK(sweepPose(at[k], &h, &p, &z, &chars) == 0);
        CHECK(sw.on == 0);
    }
    /* valid sweeps: their timing and first cell */
    resetSweep("10,100,2");
    CHECK(sweepPose(9, &h, &p, &z, &chars) == 0);
    CHECK(sweepPose(10, &h, &p, &z, &chars) == 1);
    CHECK(h == 0 && p == 8 * M_PI / 180 && z == 0.6 && chars == 1);
    CHECK(sweepPose(10 + SWEEP_HOLD / 2, &h, &p, &z, &chars) == 1 && chars == 0);
    CHECK(sweepPose(10 + SWEEP_HOLD, &h, &p, &z, &chars) == 1 && h == 2 * M_PI / SWEEP_HEADINGS);
    CHECK(sweepPose(10 + SWEEP_LENGTH - 1, &h, &p, &z, &chars) == 1 && z == 1.4);
    CHECK(sweepPose(10 + SWEEP_LENGTH, &h, &p, &z, &chars) == 0);
    CHECK(sweepPose(10 + SWEEP_LENGTH + 99, &h, &p, &z, &chars) == 0);
    CHECK(sweepPose(10 + SWEEP_LENGTH + 100, &h, &p, &z, &chars) == 1 && h == 0);
    CHECK(sweepPose(10 + 2 * (SWEEP_LENGTH + 100), &h, &p, &z, &chars) == 0);
    resetSweep("0,0,1");
    CHECK(sweepPose(0, &h, &p, &z, &chars) == 1);
    CHECK(sweepPose(SWEEP_LENGTH - 1, &h, &p, &z, &chars) == 1);
    CHECK(sweepPose(SWEEP_LENGTH, &h, &p, &z, &chars) == 0);
    resetSweep("");
    memset(&sw, 0, sizeof(sw));
    sw.read = 1;
}

static void testWorld(void) {
    testSetEnv("XG_WORLDCAM", "nan,0");
    look.active = 1;                    /* a first-person frame: it returns before the frame's clamps */
    pcWorldCameraFrame();
    look.active = 0;
    CHECK(wc.tilt == 0 && wc.zoom == WORLD_ZOOM_MIN);
    CHECK(isfinite(wc.tilt) && isfinite(wc.zoom));
    s32 d = pcWorldCameraDistance(1000 << 8);
    CHECK(d >= (s32)((1000 << 8) * WORLD_ZOOM_MIN) && d <= (s32)((1000 << 8) * WORLD_ZOOM_MAX));
    s16 p = pcWorldCameraPitch(300);
    CHECK(p >= 300 - lround(WORLD_TILT_MAX * 4096 / (2 * M_PI)) && p <= 300 - lround(WORLD_TILT_MIN * 4096 / (2 * M_PI)));
}

int main(int argc, char** argv) {
    testSetEnv("XG_SETTINGS", "none");
    const char* part = argc > 1 ? argv[1] : "";
    int all = !*part;
    if (all || !strcmp(part, "wrap")) testWrap();
    if (all || !strcmp(part, "sweep")) testSweep();
    if (all || !strcmp(part, "field")) testField();
    if (all || !strcmp(part, "world")) testWorld();
    if (failures) {
        printf("free camera: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("free camera: %d checks passed\n", checks);
    return 0;
}
