/* Exercise the battle camera through the same hooks both engines call. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "battle_loader/battle_loader.h"
#include "pc_camera.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "system/engine.h"
#include "system/hw.h"
#include "system/pad.h"
#include "system/photo.h"
#include "system/settings.h"
#include "system/world.h"
#include "test/env.h"

static int checks;
#include "test/check.h"
#define PI 3.14159265358979323846
#define DEG (PI / 180)
#define NEAR(a, b) (fabs((a) - (b)) < 0.001)

SVECTOR battleCameraEye = {6000, -3000, 0}, battleCameraAt;
static struct HwWorld { int dummy; } world;
static uint32_t now;
sBattleConfig currentBattleConfig;
static int arena = 7; /* open desert */
static int held, extras, screen = PC_WIDE_BATTLE, recenter, engine;
static float turn, tilt, zoom;
int pcWideGetMode(void) { return screen; }
int photoActive(void) { return held; }
int pcPhotoDrawing(void) { return held; }
int engineThis(void) { return engine; }
HwWorld* hwWorldCurrent(void) { return extras ? &world : NULL; }
uint32_t hwVSyncCount(void) { return now; }
void padCameraInput(float* x, float* y, float* z, int* back) {
    *x = turn; *y = tilt; *z = zoom; *back = recenter;
    recenter = 0;
}

static void frames(int n, int mode, float x, float y, float z) {
    turn = x; tilt = y; zoom = z;
    while (n-- > 0) {
        now++;
        pcBattleCameraStep(mode, arena);
    }
}

/* The twelve vblanks after a release finish a gesture. */
static void settle(void) { frames(12, 1, 0, 0, 0); }

static void start(void) {
    pcBattleCameraReset();
    frames(24, 1, 0, 0, 0);
}

static int view(SVECTOR* out) {
    SVECTOR target;
    return pcBattleCameraView(&battleCameraEye, &battleCameraAt, out, &target);
}

static double heading(void) {
    SVECTOR eye = battleCameraEye;
    view(&eye);
    return atan2(eye.vz, eye.vx);
}

static double pitch(SVECTOR eye) { return atan2(-eye.vy, hypot(eye.vx, eye.vz)); }
static double distance(SVECTOR eye) { return hypot(hypot(eye.vx, eye.vz), eye.vy); }

static int draw(int mirrored) {
    MATRIX game = {.m = {{12}}, .t = {123, -10, 55}}, player = {.m = {{-34}}, .t = {-4, 5, 100}}, current = player;
    CHECK(!pcBattleCameraMirrored());
    pcBattleCameraKeep(&game);
    CHECK(pcBattleCameraMirrored() == mirrored);
    CHECK(pcBattleCameraEnd(&current));
    CHECK(!pcBattleCameraMirrored());
    CHECK(!memcmp(current.m, game.m, sizeof game.m) && !memcmp(current.t, game.t, sizeof game.t));
    const MATRIX* drawn = pcBattleCameraDrawn();
    CHECK(drawn && !memcmp(drawn->m, player.m, sizeof player.m) && !memcmp(drawn->t, player.t, sizeof player.t));
    CHECK(!pcBattleCameraEnd(&current));
    return 0;
}

static int gearSound(void) {
    MATRIX game = {.m = {{0}, {0}, {-2048, 0, 3547}}, .t = {0, 0, 3000}};
    MATRIX shadow = {.m = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, .t = {320, 0, 0}};
    MATRIX view = {0};
    CHECK(pcBattleCameraSoundDepth(&shadow, 4096, 80, 128, 1, 17) == 17);
    pcBattleCameraKeep(&game);
    /* 3000 - 160 - ceil(40 + 3547*128/4096), then SZ / 4 and the OT shift. */
    CHECK(pcBattleCameraSoundDepth(&shadow, 4096, 80, 128, 1, 17) == 336);
    CHECK(pcBattleCameraSoundDepth(&shadow, 2048, 80, 128, 0, 99) == 691);
    shadow.t[2] = -4096;
    CHECK(pcBattleCameraSoundDepth(&shadow, 2048, 80, 128, 0, 99) == 0);
    CHECK(pcBattleCameraEnd(&view));
    CHECK(pcBattleCameraSoundDepth(&shadow, 2048, 80, 128, 0, 99) == 99);
    return 0;
}

static int orbit(void) {
    SVECTOR eye;
    start();
    CHECK(!view(&eye));
    double before = 0;
    for (int i = 1; i <= 171; i++) {
        frames(1, 1, 1, 0, 0);
        CHECK(view(&eye));
        CHECK(fabs(distance(eye) - distance(battleCameraEye)) < 1);
        double angle = heading();
        static const double ramp[] = {4, 16, 41, 83, 143, 217, 295, 369, 429, 471, 496, 508};
        double speed = i <= 12 ? ramp[i - 1] / 512 : 1;
        CHECK(NEAR(remainder(angle - before, 2 * PI), speed * 2.2 / 60));
        if (i == 60) CHECK(NEAR(angle, 2.2 * 54 / 60));
        before = angle;
    }
    frames(1, 1, 2 * PI * 60 / 2.2 - 171, 0, 0);
    settle();
    CHECK(!view(&eye));

    /* Hysteresis holds through 90 degrees in either direction. */
    for (int sign = -1; sign <= 1; sign += 2) {
        start();
        float degree = sign * DEG * 60 / 2.2;
        frames(94, 1, degree, 0, 0);
        settle();
        CHECK(!draw(0));
        frames(2, 1, degree, 0, 0);
        settle();
        CHECK(!draw(1));
        frames(10, 1, -degree, 0, 0);
        settle();
        CHECK(!draw(1));
        frames(2, 1, -degree, 0, 0);
        settle();
        CHECK(!draw(0));
        frames(86, 1, degree, 0, 0);
        settle();
        CHECK(!draw(1) && NEAR(heading(), sign * 170 * DEG));
        recenter = 1;
        frames(1, 1, 0, 0, 0);
        CHECK(NEAR(heading(), sign * 170 * DEG * exp(-8.0 / 60)));
        frames(60, 1, 0, 0, 0);
        CHECK(!view(&eye));
    }

    /* Hold a 170-degree turn through an attack, crossing the wrap as it returns. */
    start();
    frames(170, 1, DEG * 60 / 2.2, 0, 0);
    settle();
    frames(12, 0, 0, 0, 0);
    CHECK(NEAR(heading(), 85 * DEG));
    frames(12, 0, 0, 0, 0);
    CHECK(!view(&eye) && !pcBattleCameraMirrored());
    before = 0;
    for (int i = 0; i < 24; i++) {
        frames(1, 1, 1, 0, 0);
        double angle = heading();
        CHECK(fabs(remainder(angle - before, 2 * PI)) < 0.3);
        before = angle;
    }
    settle();
    CHECK(NEAR(heading(), remainder(170 * DEG + 2.2 * 0.4, 2 * PI)));
    return 0;
}

static int forest(void) {
    arena = 1;
    currentBattleConfig = (sBattleConfig){.m0_battleId = 1, .m2_arenaId = 1};
    for (int i = 0; i < 4; i++) {
        currentBattleConfig.m18_monsterPositions[i] = 1;
        currentBattleConfig.m4_entityIds[8 + i] = 0xFF;
    }
    start();
    frames(120, 1, 1, 0, 0);
    CHECK(NEAR(heading(), 20 * DEG));
    frames(150, 1, -1, 0, 0);
    CHECK(NEAR(heading(), -24 * DEG));
    recenter = 1;
    frames(100, 1, 0, 0, 0);
    SVECTOR eye;
    CHECK(!view(&eye));
    /* Other rows of Jackals, other monsters, a larger group and another
     * enemy bank must all retain the forest's ordinary stops. */
    sBattleConfig row = currentBattleConfig;
    for (int i = 0; i < 4; i++) {
        currentBattleConfig = row;
        if (i == 0) currentBattleConfig.m18_monsterPositions[2] = 0;
        if (i == 1) currentBattleConfig.m4_entityIds[5] = 1;
        if (i == 2) currentBattleConfig.m4_entityIds[9] = 0;
        if (i == 3) currentBattleConfig.m0_battleId = 2;
        start();
        frames(150, 1, 1, 0, 0);
        CHECK(NEAR(heading(), 78 * DEG));
        frames(180, 1, -1, 0, 0);
        CHECK(NEAR(heading(), -60 * DEG));
    }
    currentBattleConfig = (sBattleConfig){0};
    arena = 7;
    return 0;
}

static int edges(void) {
    SVECTOR eye;
    arena = 13; /* Aveh Castle */
    for (int sign = -1; sign <= 1; sign += 2) {
        start();
        double last = 0;
        int slowing = 0;
        for (int i = 0; i < 100; i++) {
            frames(1, 1, sign, 0, 0);
            double angle = sign * heading();
            CHECK(angle >= last - 0.0005 && angle < 65 * DEG);
            if (angle > 35 * DEG && angle - last > 0.001 && angle - last < 0.02) slowing++;
            last = angle;
        }
        CHECK(slowing >= 3 && last > 40 * DEG);
        frames(40, 1, sign, 0, 1);
        CHECK(NEAR(sign * heading(), last));
        CHECK(view(&eye) && distance(eye) <= distance(battleCameraEye) * 1.101);
        frames(3, 1, -sign, 0, 0);
        CHECK(sign * heading() < last);
        recenter = 1;
        frames(100, 1, 0, 0, 0);
        CHECK(!view(&eye));
    }
    /* The gate is much closer on one side. Pushing past that side
     * must neither wrap the camera nor build up a hidden turn. */
    arena = 14;
    start();
    frames(150, 1, 1, 0, 1);
    CHECK(heading() > 0 && heading() < 8 * DEG);
    CHECK(view(&eye) && NEAR(distance(eye) / distance(battleCameraEye), 1));
    frames(150, 1, -1, 0, 0);
    CHECK(heading() < -20 * DEG && heading() > -32 * DEG);
    arena = 30;
    start();
    frames(150, 1, 0, 1, -1);
    CHECK(view(&eye) && NEAR(distance(eye) / distance(battleCameraEye), 0.40));
    CHECK(NEAR(pitch(eye), 55 * DEG));
    arena = 7;
    return 0;
}

static int scripts(void) {
    SVECTOR player, eye;
    start();
    frames(50, 1, 1, 0.2, -0.5);
    settle();
    CHECK(view(&player));
    frames(1, 1, NAN, NAN, NAN);
    CHECK(view(&eye) && !memcmp(&eye, &player, sizeof eye));
    const int modes[] = {0, 2, 3, 4};
    for (size_t i = 0; i < SDL_arraysize(modes); i++) {
        CHECK(!draw(1));
        frames(12, modes[i], -1, -1, 1);
        CHECK(!pcBattleCameraDrawn());
        CHECK(view(&eye) && !draw(0));
        CHECK(NEAR(heading(), 2.2 * 50 / 120));
        CHECK(NEAR(pitch(eye), pitch(battleCameraEye) + 1.1 * 0.2 * 50 / 120));
        CHECK(NEAR(distance(eye) / distance(battleCameraEye), (1 + exp(-0.45 * 50 / 60)) / 2));
        frames(12, modes[i], -1, -1, 1);
        CHECK(!view(&eye) && !pcBattleCameraDrawn());
        frames(24, 1, 0, 0, 0);
        CHECK(view(&eye) && !memcmp(&eye, &player, sizeof eye));
    }
    extras = 1;
    frames(30, 1, 1, 1, 1);
    pcBattleCameraReset();
    CHECK(!view(&eye));
    extras = 0;
    held = 1;
    frames(10, 1, 1, 1, 1);
    held = 0;
    CHECK(view(&eye) && !memcmp(&eye, &player, sizeof eye));
    frames(24, 0, 0, 0, 0);
    recenter = 1;
    frames(1, 0, 0, 0, 0);
    frames(1, 1, 0, 0, 0);
    CHECK(!view(&eye)); /* R3 during the shot: no swing back to the old view */
    frames(24, 1, 1, 1, 1);
    CHECK(view(&eye));
    recenter = 1;
    pcBattleCameraReset();
    CHECK(!recenter && !view(&eye) && !pcBattleCameraDrawn());
    start();
    now += 29;
    frames(1, 1, 1, 0, 0);
    CHECK(NEAR(heading(), 2.2 * 4 / (60 * 512)));
    now += 3;
    frames(1, 1, 1, 0, 0);
    CHECK(NEAR(heading(), 2.2 * 287 / (60 * 512)));
    settle();
    CHECK(NEAR(heading(), 2.2 * 5 / 60));
    return 0;
}

static int motion(void) {
    SVECTOR eye, samples[20];
    for (int ticks = 1; ticks <= 2; ticks++) {
        start();
        double before = heading();
        for (int i = ticks; i <= 40; i += ticks) {
            float input = i <= 12 ? 1 : i <= 22 ? -0.5 : 0;
            now += ticks - 1;
            frames(1, 1, input, input, input);
            CHECK(view(&eye));
            if (!(i & 1)) {
                if (ticks == 1) samples[i / 2 - 1] = eye;
                else CHECK(!memcmp(&samples[i / 2 - 1], &eye, sizeof eye));
            }
            double angle = heading();
            if (i <= 12) CHECK(angle > before);
            else if (i <= 15 || (i == 16 && ticks == 2)) CHECK(angle > before); /* C1 braking through zero */
            else if (i <= 34) CHECK(angle < before);
            else CHECK(angle == before);
            before = angle;
        }
        frames(10, 1, 1, 1, 1);
        before = heading();
        frames(24, 2, 1, 1, 1);
        frames(24, 1, 0, 0, 0);
        CHECK(heading() == before);
        frames(6, 1, 1, 1, 1);
        before = heading();
        recenter = 1;
        frames(1, 1, 0, 0, 0);
        CHECK(heading() < before);
        frames(10, 1, 1, 1, 1);
        recenter = 1;
        frames(80, 1, 1, 1, 1);
        CHECK(!view(&eye)); /* R3 takes priority even while the stick is held */
        frames(1, 1, 0, 0, 0);
        frames(6, 1, 1, 1, 1);
        CHECK(view(&eye));
        recenter = 1;
        frames(6, 2, 1, 1, 1);
        frames(80, 1, 1, 1, 1);
        CHECK(!view(&eye));
        frames(1, 1, 0, 0, 0);
        frames(6, 1, 1, 1, 1);
        pcBattleCameraSetMode(0);
        frames(1, 1, 1, 1, 1);
        pcBattleCameraSetMode(1);
        frames(24, 1, 0, 0, 0);
        CHECK(!view(&eye));
    }
    return 0;
}

static int pitchAndZoom(void) {
    SVECTOR eye, target;
    start();
    frames(10, 1, 0, 1, 0);
    settle();
    CHECK(view(&eye) && NEAR(pitch(eye), pitch(battleCameraEye) + 1.1 / 6));
    frames(120, 1, 0, 1, 0);
    CHECK(view(&eye) && NEAR(pitch(eye), 75 * DEG));
    frames(1, 1, 0, -1, 0);
    CHECK(view(&eye) && NEAR(pitch(eye), 75 * DEG - 1.1 * 4 / (60 * 512)));
    frames(120, 1, 0, -1, 0);
    CHECK(view(&eye) && NEAR(pitch(eye), 8 * DEG));
    SVECTOR flat = {1000, 0, 0};
    CHECK(!pcBattleCameraView(&flat, &battleCameraAt, &eye, &target));

    start();
    frames(10, 1, 0, 0, 1);
    settle();
    CHECK(view(&eye) && NEAR(distance(eye) / distance(battleCameraEye), exp(0.9 / 6)));
    frames(60, 1, 0, 0, 1);
    CHECK(view(&eye) && NEAR(distance(eye) / distance(battleCameraEye), 1.4));
    SVECTOR far = {32000, -32000, 32000};
    CHECK(pcBattleCameraView(&far, &battleCameraAt, &eye, &target));
    CHECK(eye.vx == 32767 && eye.vy == -32768 && eye.vz == 32767);
    CHECK(!pcBattleCameraView(&far, &far, &eye, &target));
    frames(120, 1, 0, 0, -1);
    CHECK(view(&eye) && NEAR(distance(eye) / distance(battleCameraEye), 0.3));
    SVECTOR close = {1, 0, 0};
    CHECK(!pcBattleCameraView(&close, &battleCameraAt, &eye, &target));
    recenter = 1;
    frames(60, 1, 0, 0, 0);
    CHECK(!view(&eye));
    return 0;
}

static int photo(void) {
    const SVECTOR at = {321, -31, -422, 9}, from = {3120, -2400, -212, 17};
    SVECTOR eye, target, player, expected, resumed;
    PhotoView move = {.turn = 78, .tilt = 10, .distance = 0.6, .right = 0.3, .up = -0.1};
    MATRIX other = {.t = {200, 400, 600}};
    for (int stick = 0; stick <= 1; stick++) {
        pcBattleCameraSetMode(stick);
        start();
        frames(64, 1, 1, 0.2, -0.4);
        frames(1, 1, 0, 0, 0);
        expected = battleCameraEye;
        CHECK(view(&expected) == stick);

        start();
        frames(64, 1, 1, 0.2, -0.4);
        player = from;
        target = at;
        CHECK(pcBattleCameraView(&from, &at, &player, &target) == stick);
        CHECK(!memcmp(&target, &at, sizeof at));
        CHECK(!draw(stick));
        MATRIX saved = *pcBattleCameraDrawn();
        battlecamHold(0);
        held = 1;
        for (int which = ENGINE_ORIGINAL; which <= ENGINE_ENHANCED; which++) {
            engine = which;
            photoWishes(0);
            for (int request = 0; request <= 2; request++) {
                battlecamHold(1);
                recenter = 1;
                turn = tilt = zoom = -1;
                pcBattleCameraStep(0, 1);
                CHECK(recenter && !pcBattleCameraDrawn());
                recenter = 0;
                if (request) {
                    move.right = request == 2 ? 0.3 : 0;
                    move.up = request == 2 ? -0.1 : 0;
                    photoSetView(&move);
                }
                eye = from;
                target = at;
                int moved = request && engine == ENGINE_ENHANCED;
                CHECK(pcBattleCameraView(&from, &at, &eye, &target) == (moved || stick));
                CHECK(photoFree() == (engine == ENGINE_ENHANCED) && photoCanTurn() == photoFree());
                if (moved) {
                    double e[3] = {player.vx, player.vy, player.vz}, a[3] = {at.vx, at.vy, at.vz};
                    double drawn[3], aim[3];
                    photoOrbit(&move, e, a, drawn, aim);
                    CHECK(eye.vx == lround(drawn[0]) && eye.vy == lround(drawn[1]) && eye.vz == lround(drawn[2]));
                    CHECK(target.vx == lround(aim[0]) && target.vy == lround(aim[1]) && target.vz == lround(aim[2]));
                    CHECK((!memcmp(&target, &at, sizeof at)) == (request == 1));
                    CHECK(eye.pad == from.pad && target.pad == at.pad);
                    CHECK(pcBattleCameraPhotoTurn() == lround((move.turn + stick * 58 * 2.2 / (60 * DEG)) * 4096 / 360));
                } else {
                    CHECK(!memcmp(&eye, &player, sizeof eye) && !memcmp(&target, &at, sizeof at));
                    CHECK(!pcBattleCameraPhotoTurn());
                }
                CHECK(!draw(stick && !moved));
                pcBattleCameraKeep(&other); /* abandon a shot before End */
            }
        }
        battlecamHold(1);
        held = 0;
        CHECK(!pcBattleCameraPhotoTurn() && !pcBattleCameraEnd(&other));
        const MATRIX* restored = pcBattleCameraDrawn();
        CHECK(restored && !memcmp(restored->m, saved.m, sizeof saved.m) && !memcmp(restored->t, saved.t, sizeof saved.t));
        frames(1, 1, 0, 0, 0);
        resumed = battleCameraEye;
        CHECK(view(&resumed) == stick && !memcmp(&resumed, &expected, sizeof expected));
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3) {
        char path[1200];
        snprintf(path, sizeof path, "%s/camera.ini", argv[1]);
        CHECK(!testSetEnv("XG_SETTINGS", path));
        if (!strcmp(argv[2], "write")) {
            CHECK(!pcBattleCameraMode());
            pcBattleCameraSetMode(1);
        }
        CHECK(pcBattleCameraMode() == 1);
        return 0;
    }
    CHECK(!testSetEnv("XG_SETTINGS", "none"));
    SVECTOR eye;
    CHECK(!pcBattleCameraMode() && !pcBattleCameraShown());
    CHECK(pcBattleCameraButtons(0xFFFF) == 0xFFFF);
    frames(60, 1, 1, 1, 1);
    CHECK(!view(&eye) && !pcBattleCameraMirrored());
    pcBattleCameraSetMode(2);
    CHECK(!pcBattleCameraMode());
    settingsSetInt("battle_camera", -1);
    CHECK(!pcBattleCameraMode());
    pcBattleCameraSetMode(1);
    CHECK(pcBattleCameraMode() && pcBattleCameraShown());
    CHECK(pcBattleCameraButtons(0xFFFF) == 0xFFFE);
    screen = PC_WIDE_FIELD;
    CHECK(!pcBattleCameraShown());
    screen = PC_WIDE_BATTLE;
    CHECK(!gearSound() && !orbit() && !forest() && !edges() && !scripts() && !pitchAndZoom() && !motion());
    CHECK(!photo());
    /* Slice 4: double-precision battle orbit + subpixel view offset. */
    {
        pcBattleCameraReset();
        frames(2, 1, 0.05f, 0.0f, 0.0f);
        double inEye[3] = {0.0, -300.0, -1000.0}, inAt[3] = {0.0, 0.0, 0.0};
        double outEye[3], outAt[3], off[3];
        CHECK(pcBattleCameraViewPrecise(inEye, inAt, outEye, outAt));
        CHECK(fabs(outEye[0] - inEye[0]) > 1e-4 && fabs(outEye[0] - inEye[0]) < 1.0);
        SVECTOR up = {0, -4096, 0, 0}, zeroOff = {0, 0, 0, 0};
        MATRIX m = {.m = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, .t = {0, 300, 1000}};
        double fracEye[3] = {0.35, -300.25, -1000.5}, fracAt[3] = {0.35, -300.25, 0.0};
        CHECK(pcBattleViewOffset(off, &m, fracEye, fracAt, &up, &zeroOff));
        CHECK(fabs(off[0] + 0.35) < 1e-4 && fabs(off[1] - 0.25) < 1e-4 && fabs(off[2] - 0.5) < 1e-4);
    }
    frames(60, 1, 1, 0, 0);
    CHECK(view(&eye));
    settingsPin("battle_camera", "0");
    CHECK(!view(&eye) && !pcBattleCameraShown() && pcBattleCameraButtons(1) == 1);
    settingsUnpinAll();
    CHECK(view(&eye));
    pcBattleCameraSetMode(0);
    CHECK(!view(&eye) && !pcBattleCameraShown());
    printf("battle camera: %d checks passed\n", checks);
    return 0;
}
