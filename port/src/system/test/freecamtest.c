/* The free camera's test switches (system/freecam.c, xg-xil4q), disc-free: wrap() returns for any
 * angle (1e30 and inf no longer loop forever) and leaves a frame's turn as it was; XG_FREECAM fields
 * that are not finite take their defaults and the others are held to the camera's ranges, so the
 * free frames keep a finite turn, pitch and zoom and an eye at the zoomed distance; XG_FREECAM_SWEEP
 * with a negative first or gap, or a gap the period cannot hold, is refused, and a valid sweep keeps
 * its timing; XG_WORLDCAM=nan,0 gives a tilt and zoom inside the clamps on a first-person frame.
 * A camera nobody touched is the room's own at whatever pitch the room takes, and a player's tilt
 * stays on top of it (xg-pwnj).
 *
 * The public setters used by F1 also save to a scratch INI and clear launch overrides.
 * freecam.c is included whole (its statics are checked directly).
 * `freecamtest settings|wrap|field|pitch|sweep|world|first-person|hold|motion` runs one part. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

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
static float stickTurn, stickTilt, stickZoom;
static int stickRecenter;
static int wideMode = PC_WIDE_FIELD;
static int drawing;
int pcPhotoDrawing(void) { return drawing; }
uint32_t hwVSyncCount(void) { return vblank; }
void padCameraInput(float* turn, float* tilt, float* zoom, int* recenter) {
    *turn = stickTurn; *tilt = stickTilt; *zoom = stickZoom; *recenter = stickRecenter;
    stickRecenter = 0;
}
void padCameraMouse(float* dx, float* dy) { (void)dx; (void)dy; }
int pcWideGetMode(void) { return wideMode; }
void presentNoticeWhy(const char* why, const char* fmt, ...) { (void)why; (void)fmt; }

static const struct {
    const char* key;
    const char* env;
    void (*set)(int);
    int (*get)(void);
} cameraSettings[] = {
    {"free_camera", "XG_FREE_CAMERA", pcFreeCameraSet, pcFreeCameraEnabled},
    {"free_camera_wall_transparency", "XG_FREE_CAMERA_WALL_TRANSPARENCY",
     pcFreeCameraSetWallTransparency, pcFreeCameraWallTransparency},
    {"first_person_look", "XG_FIRST_PERSON_LOOK", pcFirstPersonSet, pcFirstPersonEnabled},
    {"first_person_navigation", "XG_FIRST_PERSON_NAVIGATION",
     pcFirstPersonNavigationSet, pcFirstPersonNavigation},
};

static void checkSavedEntry(const char* saved, const char* key, int value) {
    char entry[80];
    snprintf(entry, sizeof(entry), "%s=%d\n", key, value);
    size_t keyLength = strlen(key);
    int count = 0, matches = 0;
    for (const char* line = saved; line; ) {
        if (strncmp(line, key, keyLength) == 0 && line[keyLength] == '=') {
            count++;
            matches += strncmp(line, entry, strlen(entry)) == 0;
        }
        const char* end = strchr(line, '\n');
        line = end ? end + 1 : NULL;
    }
    if (count != 1 || matches != 1) printf("Expected one settings.ini entry: %s", entry);
    CHECK(count == 1 && matches == 1);
}

static void checkSettingsFile(const char* path, const int* expected) {
    char* saved = SDL_LoadFile(path, NULL);
    CHECK(saved != NULL);
    if (!saved) return;

    checkSavedEntry(saved, "window_width", 1024);
    checkSavedEntry(saved, "window_height", 768);
    for (size_t i = 0; i < SDL_arraysize(cameraSettings); i++) {
        checkSavedEntry(saved, cameraSettings[i].key, expected[i]);
    }
    SDL_free(saved);
}

static void testSettings(void) {
    const char* temp = envText("TMPDIR");
#ifdef _WIN32
    if (!temp) temp = envText("TEMP");
    if (!temp) temp = ".";
#else
    if (!temp) temp = "/tmp";
#endif
    SDL_Time now = 0;
    CHECK(SDL_GetCurrentTime(&now));
    char path[1024], dir[sizeof(path) - sizeof("/settings.ini") + 1];
    int length = snprintf(dir, sizeof(dir), "%s/xg-freecamtest-%lld", temp, (long long)now);
    CHECK(length > 0 && (size_t)length < sizeof(dir));
    if (length <= 0 || (size_t)length >= sizeof(dir)) return;
#ifdef _WIN32
    int created = _mkdir(dir) == 0;
#else
    int created = mkdir(dir, 0700) == 0;
#endif
    CHECK(created);
    if (!created) return;
    snprintf(path, sizeof(path), "%s/settings.ini", dir);

    static const char seeded[] =
        "window_width=1024\nwindow_height=768\n"
        "free_camera=1\nfree_camera_wall_transparency=1\n"
        "first_person_look=1\nfirst_person_navigation=1\n";
    int before = failures;
    int seededFile = SDL_SaveFile(path, seeded, sizeof(seeded) - 1);
    CHECK(seededFile);
    CHECK(testSetEnv("XG_FREECAM", "") == 0);
    CHECK(testSetEnv("XG_FREECAM_SWEEP", "") == 0);
    int expected[SDL_arraysize(cameraSettings)];
    for (size_t i = 0; i < SDL_arraysize(cameraSettings); i++) {
        CHECK(testSetEnv(cameraSettings[i].env, "0") == 0);
        expected[i] = 1;
    }
    if (failures == before) {
        CHECK(testSetEnv("XG_SETTINGS", path) == 0);
        if (failures == before) {
            for (size_t i = 0; i < SDL_arraysize(cameraSettings); i++) {
                /* The first 1 equals the saved value. The second changes it on disk. */
                CHECK(cameraSettings[i].get() == 0);
                for (int step = 0; step < 4; step++) {
                    int value = step % 2 == 0;
                    cameraSettings[i].set(value);
                    expected[i] = value;
                    checkSettingsFile(path, expected);
                    CHECK(cameraSettings[i].get() == value);
                }
            }
        }
    }
    settingsAbandon(); /* the remaining tests change settings after this directory is gone */
    if (seededFile) CHECK(SDL_RemovePath(path));
    char lock[sizeof path + sizeof ".lock"];
    snprintf(lock, sizeof lock, "%s.lock", path);
    if (SDL_GetPathInfo(lock, NULL)) CHECK(SDL_RemovePath(lock));
    CHECK(SDL_RemovePath(dir));
}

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

/* One frame of a room whose own camera looks down at the party by `room` degrees: how far (world units) the eye
 * ends from the game's own, and the pitch of the view drawn, in degrees. */
static double pitchFrame(double room, double* pitch) {
    vblank++;
    double dist = 1000.0 * 65536, down = room * M_PI / 180;
    VECTOR at = {100 * 65536, -50 * 65536, 200 * 65536, 0};
    VECTOR game = {at.vx + (int32_t)(dist * cos(down)), at.vy - (int32_t)(dist * sin(down)), at.vz, 0}, eye = game;
    pcFieldCamera(&eye, &at);
    double x = (double)eye.vx - at.vx, y = (double)at.vy - eye.vy, z = (double)eye.vz - at.vz;
    *pitch = atan2(y, sqrt(x * x + z * z)) * 180 / M_PI;
    double dx = (double)eye.vx - game.vx, dy = (double)eye.vy - game.vy, dz = (double)eye.vz - game.vz;
    return sqrt(dx * dx + dy * dy + dz * dz) / 65536;
}

/* The room's own camera from one pitch to another, half a degree a frame: the pitch drawn at the end. */
static double pitchWalk(double from, double to) {
    double pitch = 0;
    int steps = (int)(fabs(to - from) * 2);
    for (int i = 0; i <= steps; i++) pitchFrame(steps ? from + (to - from) * i / steps : to, &pitch);
    return pitch;
}

static void testPitch(void) {
    double pitch;
    fieldMapNumber = -1;   /* no row in the limits' table: the camera's whole range */
    pcFreeCameraSetWallTransparency(1);
    /* nobody touches the stick: the picture is the game's at every angle the room's camera takes, one lower or
     * steeper than the free camera's range too, and the scenery does not fade */
    static const double room[] = {30, 44, 58, 30, 80, 88, 12, 3, -12, 45};
    resetField("0,1");
    for (unsigned r = 1; r < sizeof(room) / sizeof(room[0]); r++)
        for (int i = 0; i <= 40; i++) {
            CHECK(pitchFrame(room[r - 1] + (room[r] - room[r - 1]) * i / 40, &pitch) < 0.01);
            CHECK(!pcFreeCameraActive());
        }
    CHECK(pitchFrame(70, &pitch) < 0.01);   /* the next room, at once */
    CHECK(pitchFrame(20, &pitch) < 0.01);

    /* tilted by the player: the tilt stays on top of the room's angle, there and back */
    resetField("0,1");
    pitchWalk(30, 45);
    pitchWalk(45, 30);
    stickTilt = 1;
    for (int i = 0; i < 10; i++) pitchFrame(30, &pitch);
    stickTilt = 0;
    for (int i = 0; i < CAMERA_MOTION_TAPS; i++) pitchFrame(30, &pitch); /* finish the eased release */
    double tilt = pitch - 30;
    CHECK(fabs(tilt - 10 / 60.0 * TILT_SPEED * 180 / M_PI) < 0.01);
    CHECK(pcFreeCameraActive());
    CHECK(fabs(pitchWalk(30, 44) - 44 - tilt) < 0.01);
    CHECK(fabs(pitchWalk(44, 20) - 20 - tilt) < 0.01);
    CHECK(fabs(pitchWalk(20, 72) - PITCH_MAX_DEG) < 0.01);   /* inside the range all the same */
    /* recentred while the room's camera moves: the room's angle */
    stickRecenter = 1;
    pitchFrame(72, &pitch);
    stickRecenter = 0;
    CHECK(fabs(pitchWalk(72, 40) - 40) < 0.12 && !fc.recentring);

    /* turned away from the room's heading, a view steeper than the range comes down to it */
    resetField("0,1,180");
    for (int i = 0; i < 90; i++) pitchFrame(80, &pitch);
    CHECK(fabs(pitch - PITCH_MAX_DEG) < 0.01);
    /* a scripted shot from high above takes over from a steep tilt: the view never goes over the top on the way */
    resetField("75,1");
    CHECK(fabs(pitchWalk(30, 10) - 55) < 0.01);
    fieldSceneState.mB4_cameraInterpolationMode = 1;
    for (int i = 0; i < 30; i++) {
        pitchFrame(85, &pitch);
        CHECK(fc.pitch < 85.01 * M_PI / 180);
    }
    CHECK(fc.blend == 0 && pitchFrame(85, &pitch) < 0.01);
    pcFreeCameraSetWallTransparency(0);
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

static void checkFirstPersonCleared(s16 gameHeading) {
    CHECK(pcFirstPersonWanted() == 0);
    CHECK(pcFirstPersonActive() == 0);
    CHECK(look.mouseX == 0);
    CHECK(look.mouseY == 0);
    CHECK(pcFirstPersonMovementHeading(gameHeading) == gameHeading);
}

static void bufferFirstPersonMouse(void) {
    pcFirstPersonMouse(12, -7);
    CHECK(look.mouseX == 12);
    CHECK(look.mouseY == -7);
}

static void requestFirstPerson(void) {
    CHECK(pcFirstPersonToggle() == 1);
    CHECK(pcFirstPersonWanted() == 1);
    CHECK(look.toggle == 1);
    CHECK(pcFirstPersonActive() == 0);
}

static void testFirstPerson(void) {
    const s16 gameHeading = -345;
    const s16 facing = 768;
    static const int painted[] = {4, 12, 14, 16, 23, 25, 26, 27, 28, 39, 81, 305, 306, 307, 514, 609, 677};
    for (size_t i = 0; i < sizeof painted / sizeof *painted; i++)
        CHECK(pcFirstPersonFixedRoom(painted[i]));
    CHECK(!pcFirstPersonFixedRoom(5));
    CHECK(!pcFirstPersonFixedRoom(678));
    int savedEnabled = pcFirstPersonEnabled();
    int savedNavigation = pcFirstPersonNavigation();
    int savedMode = wideMode;

    wideMode = PC_WIDE_FIELD;
    pcFirstPersonSet(0);
    CHECK(pcFirstPersonToggle() == 0);
    CHECK(pcFirstPersonWanted() == 0);

    pcFirstPersonSet(1);
    wideMode = PC_WIDE_BATTLE;
    CHECK(pcFirstPersonToggle() == 0);
    CHECK(pcFirstPersonWanted() == 0);

    wideMode = PC_WIDE_FIELD;
    requestFirstPerson();
    bufferFirstPersonMouse();
    pcFirstPersonSet(0);
    checkFirstPersonCleared(gameHeading);

    pcFirstPersonSet(1);
    pcFirstPersonNavigationSet(0);
    wideMode = PC_WIDE_WORLDMAP;
    requestFirstPerson();
    bufferFirstPersonMouse();
    pcFirstPersonNavigationSet(1);
    checkFirstPersonCleared(gameHeading);

    requestFirstPerson();
    pcFirstPersonWorldFrame(0, facing, 0, 0);
    CHECK(pcFirstPersonActive() == 1 && look.toggle == 0);
    CHECK(pcFirstPersonMovementHeading(gameHeading) == facing);
    bufferFirstPersonMouse();
    pcFirstPersonSet(0);
    checkFirstPersonCleared(gameHeading);

    pcFirstPersonSet(1);
    pcFirstPersonNavigationSet(0);
    requestFirstPerson();
    pcFirstPersonWorldFrame(0, facing, 0, 0);
    CHECK(pcFirstPersonActive() == 1 && look.toggle == 0);
    CHECK(pcFirstPersonMovementHeading(gameHeading) == gameHeading);
    bufferFirstPersonMouse();
    pcFirstPersonNavigationSet(1);
    checkFirstPersonCleared(gameHeading);

    pcFirstPersonNavigationSet(savedNavigation);
    pcFirstPersonSet(savedEnabled);
    wideMode = savedMode;
}

/* Run all three views at the same frozen vblank. A held stick gives
 * way to a reset, including during a photo. */
static void testHold(void) {
    resetField("30,1.2,45");
    fieldMapNumber = -1;
    testSetEnv("XG_WORLDCAM", "10,1.25");
    wc.start = 1;
    pcFirstPersonEnd();
    look.mode = PC_WIDE_WORLDMAP;
    look.toggle = 1;
    bufferFirstPersonMouse();
    stickTurn = 0.5f;
    stickRecenter = 1;
    vblank++;

    unsigned char field[sizeof fc], first[sizeof look], world[sizeof wc];
    memcpy(field, &fc, sizeof fc);
    memcpy(first, &look, sizeof look);
    memcpy(world, &wc, sizeof wc);
    int centre = stickRecenter;
    freecamHold(0);
    int view[8];
    for (int i = 0; i <= 10; i++) {
        pcFirstPersonEnd(); /* as on a pad load */
        freecamHold(1);
        stickRecenter = centre; /* stand in for padCameraHold */
        CHECK(!memcmp(&fc, field, sizeof fc));
        CHECK(!memcmp(&look, first, sizeof look));
        CHECK(!memcmp(&wc, world, sizeof wc));

        drawing = i < 10; /* last time through is the game going on */
        pcWorldCameraFrame();
        CHECK(!stickRecenter && wc.recentring && wc.turn == 0 && wc.zoom > 1 && wc.zoom < 1.25);
        VECTOR eye = {1000 * 65536, -500 * 65536, 0, 0}, at = {0};
        pcFieldCamera(&eye, &at);
        CHECK(fc.turn > M_PI / 4 && eye.vz != 0);
        pcFirstPersonWorldFrame(0, 768, 0, 0);
        SVECTOR aim;
        pcFirstPersonWorldAngles(&aim);
        CHECK(look.active && aim.vy != 768 && aim.vx != 0 && !look.mouseX && !look.mouseY);
        int now[] = {eye.vx, eye.vy, eye.vz, aim.vx, aim.vy,
                     pcWorldCameraTurn(), pcWorldCameraPitch(300), pcWorldCameraDistance(1000)};
        if (!i) memcpy(view, now, sizeof view);
        else CHECK(!memcmp(view, now, sizeof view));
    }
    stickTurn = 0;
    pcFirstPersonEnd();
}

/* Use one field and world frame per sample, with a stationary game eye.
 * The world camera hands the game a whole number of heading units. */
static int motionFrame(int ticks, float input, int consumeTurn) {
    vblank += ticks;
    stickTurn = stickTilt = stickZoom = input;
    VECTOR eye = {1000 * 65536, -500 * 65536, 0, 0}, at = {0};
    pcFieldCamera(&eye, &at);
    pcWorldCameraFrame();
    return consumeTurn ? pcWorldCameraTurn() : 0;
}

/* xg-jlq58: a held L1/R1 rotates 1/64 of a turn per native step. In
 * Lahan the view alternated between radii 748.76 and 747.86 at 60 Hz. */
static void testOrbit(void) {
    double radius = 748.76 * 65536;
    VECTOR at = {-117 * 65536, -32 * 65536, 155 * 65536, 0};
    fieldSceneState.mB4_cameraInterpolationMode = 0;
    for (int sign = -1; sign <= 1; sign += 2) {
        double dx = radius * (cos(M_PI / 32) - 1), dz = sign * radius * sin(M_PI / 32);
        for (int n = 1; n <= 6; n++) {
            for (int k = 1; k <= n; k++) {
                VECTOR eye = {at.vx + lround(radius + dx * k / n), -465 * 65536, at.vz + lround(dz * k / n), 0};
                fieldSceneState.m0_cameraEye = eye;
                fieldSceneState.m10_cameraAt = at;
                pcFieldDrawOrbit(&eye, &at, dx, dz, k, n);
                CHECK(fabs(hypot(eye.vx - at.vx, eye.vz - at.vz) - radius) < 2);
                CHECK(eye.vy == -465 * 65536);
                if (k == n) CHECK(!memcmp(&eye, &fieldSceneState.m0_cameraEye, sizeof eye));
            }
        }
    }
    VECTOR eye = {at.vx + 929 * 65536, -465 * 65536, at.vz, 0};
    fieldSceneState.m0_cameraEye = eye;
    pcFieldDrawOrbit(&eye, &at, 0, 0, 1, 2); /* stationary follow, stick only */
    CHECK(!memcmp(&eye, &fieldSceneState.m0_cameraEye, sizeof eye));
    pcFieldDrawOrbit(&eye, &at, 0, radius, 1, 2); /* cut */
    CHECK(!memcmp(&eye, &fieldSceneState.m0_cameraEye, sizeof eye));
    fieldSceneState.mB4_cameraInterpolationMode = 1;
    pcFieldDrawOrbit(&eye, &at, 0, radius / 10, 1, 2); /* scripted shot */
    CHECK(!memcmp(&eye, &fieldSceneState.m0_cameraEye, sizeof eye));
    fieldSceneState.mB4_cameraInterpolationMode = 0;
}

/* Holding the stick and rotating around a motionless target must keep
 * its projection still. The integer GTE translation stays eye-relative. */
static void testTurnCentre(void) {
    const VECTOR at = {-117 * 65536, -32 * 65536, 155 * 65536, 0}, up = {0, 4096 * 65536, 0, 0};
    const double turns[] = {0.12, 0.5, 1, -0.25, -1};
    for (size_t j = 0; j < SDL_arraysize(turns); j++) {
        double peak = 0;
        for (int k = 1; k <= 150; k++) {
            double a = turns[j] * TURN_SPEED * k / 60;
            VECTOR eye = {at.vx + lround(929 * 65536 * cos(a)), -465 * 65536, at.vz + lround(929 * 65536 * sin(a)), 0};
            MATRIX view = {0};
            double t[3] = {0};
            CHECK(pcFieldLookAtPrecise(&view, t, &eye, &at, &up));
            double depth = 3.0 / 65536 * hypot(hypot(at.vx - eye.vx, at.vz - eye.vz), at.vy - eye.vy);
            for (int r = 0; r < 3; r++) {
                const s16* m = view.m[r];
                double factor = 3.0 / (65536 * 4096);
                double origin = ((double)m[0] * eye.vx + (double)m[1] * eye.vy + (double)m[2] * eye.vz) * factor;
                CHECK(view.t[r] == lround(-origin));
                double point = ((double)m[0] * at.vx + (double)m[1] * at.vy + (double)m[2] * at.vz) * factor + t[r];
                peak = fmax(peak, fabs(point - (r == 2 ? depth : 0)));
            }
        }
        CHECK(peak < 1e-8);
    }
}

/* Two successive views of the same point in the scripted approach to
 * Citan's house. Projecting only the camera's fractional translation made
 * this point travel 1.560 pixels horizontally instead of 1.676. */
static void testScriptedSweep(void) {
    const VECTOR eye[] = {{-28378885, -21755538, 126478329, 0}, {-26905672, -21755538, 127065570, 0}};
    const VECTOR at = {-5314333, -22169069, -34624363, 0}, up = {0, 4096 * 65536, 0, 0};
    const MATRIX object = {{{0, 0, -4096}, {0, 4096, 0}, {4096, 0, 0}}, {72, 65387, 504}};
    const MATRIX proj[] = {
        {{{-1740, 0, 12165}, {-30, 12288, -3}, {-12165, -30, -1740}}, {-894, 559, 4447}},
        {{{-1626, 0, 12180}, {-30, 12288, -3}, {-12180, -30, -1626}}, {-866, 559, 4456}},
    };
    const double pt[] = {-561, 0, 288};
    /* Full-precision projections of world point (-216, -149, -57). */
    const double x[] = {185.669082824, 187.344668188}, y[] = {184.310246883, 184.079234402};
    for (int i = 0; i < 2; i++) {
        MATRIX world = {0};
        double t[3], view[3][4], delta[3][4], p[3];
        CHECK(pcFieldLookAtPrecise(&world, t, &eye[i], &at, &up));
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) world.m[r][c] *= 3;
        CHECK(pcFieldObjectView(view, &world, &eye[i], &at, &up));
        pcFieldObjectDelta(delta, view, &object, &proj[i]);
        for (int r = 0; r < 3; r++) {
            p[r] = proj[i].t[r] + delta[r][3];
            for (int c = 0; c < 3; c++) p[r] += pt[c] * (proj[i].m[r][c] / 4096.0 + delta[r][c]);
        }
        CHECK(fabs(160 + 768 * p[0] / p[2] - x[i]) < 1e-8);
        CHECK(fabs(112 + 768 * p[1] / p[2] - y[i]) < 1e-8);
        world.t[0]++;
        CHECK(!pcFieldObjectView(view, &world, &eye[i], &at, &up));
        world.t[0]--;
        world.m[1][1] /= 2;
        CHECK(!pcFieldObjectView(view, &world, &eye[i], &at, &up));
    }
}

/* A hard left/right sweep in Citan's house used to go from full speed to
 * -1/128 speed in one picture. Check the field orbit itself, including the
 * two-vblank path and the point where a script takes the camera back. */
static void testEasedTurn(void) {
    double samples[24];
    CHECK(testSetEnv("XG_FREECAM_EASE_TURN", "1") == 0);
    for (int ticks = 1; ticks <= 2; ticks++) {
        resetField("");
        memset(&wc, 0, sizeof wc);
        wc.zoom = 1;
        for (int i = 0; i < 30; i++) motionFrame(1, 0, 1);
        double previous = 0;
        for (int i = 0; i < 48; i += ticks) {
            double before = fc.turn;
            int world = motionFrame(ticks, i < 16 ? 1 : i < 32 ? -1 : 0, 1);
            double speed = (fc.turn - before) * 60 / (TURN_SPEED * ticks);
            if (i == 16) CHECK(world <= 0 && speed > 0.9);
            if (ticks == 1) {
                CHECK(fabs(speed - previous) < 0.31);
                if (i >= 16 && i <= 28) CHECK(speed < previous);
                if (i == 21) CHECK(speed > 0);
                if (i == 22) CHECK(speed < 0);
                if (i % 2) samples[i / 2] = fc.turn;
            } else {
                CHECK(fabs(fc.turn - samples[i / 2]) < 1e-9);
            }
            previous = speed;
        }
        CHECK(fabs(fc.turn) < 1e-9);
        for (int i = 0; i < 16; i += ticks) motionFrame(ticks, 1, 1);
        motionFrame(ticks, -1, 1);
        double heading = fc.turn;
        fieldSceneState.mB4_cameraInterpolationMode = 1;
        motionFrame(ticks, 0, 1);
        fieldSceneState.mB4_cameraInterpolationMode = 0;
        motionFrame(ticks, 0, 1);
        CHECK(fc.turn == heading);
    }
    CHECK(testSetEnv("XG_FREECAM_EASE_TURN", "0") == 0);
}

static void testMotion(void) {
    testOrbit();
    testScriptedSweep();
    testTurnCentre();
    struct Sample { double turn, tilt, zoom; int world; } sample[20];
    CHECK(TURN_SPEED == 2.2 && TILT_SPEED == 1.1 && ZOOM_SPEED == 0.9);
    const double units = TURN_SPEED * 4096 / (60 * 2 * M_PI);
    fieldMapNumber = -1;
    settingsSetInt("free_camera", 1);
    testEasedTurn();
    for (int ticks = 1; ticks <= 2; ticks++) {
        resetField("");
        memset(&wc, 0, sizeof wc);
        wc.zoom = 1;
        for (int i = 0; i < 30; i++) motionFrame(1, 0, 1);
        int total = 0;
        for (int i = ticks; i <= 40; i += ticks) {
            double before = fc.turn;
            int delta = motionFrame(ticks, i <= 12 ? 1 : i <= 22 ? -0.5f : 0, 1);
            total += delta;
            if (i == ticks) CHECK(fc.turn > 0 && fc.turn < TURN_SPEED * ticks / 60);
            if (i <= 12) CHECK(fc.turn > before && delta >= 0);
            else if (i <= 22 + CAMERA_MOTION_TAPS) CHECK(fc.turn < before && delta <= 0);
            else CHECK(fc.turn == before && delta == 0);
            CHECK(fabs(fc.pitch - fc.gamePitch - wc.tilt) < 1e-9);
            CHECK(fabs(fc.zoom - wc.zoom) < 1e-9);
            if (i & 1) continue;
            struct Sample* at = &sample[i / 2 - 1];
            if (ticks == 1) *at = (struct Sample){fc.turn, wc.tilt, wc.zoom, total};
            else {
                CHECK(fabs(at->turn - fc.turn) < 1e-9 && at->world == total);
                CHECK(fabs(at->tilt - wc.tilt) < 1e-9 && fabs(at->zoom - wc.zoom) < 1e-9);
            }
        }

        /* A one-frame tap at 3% would disappear if each step were rounded. */
        total = motionFrame(ticks, 0.03f, 1);
        for (int i = 0; i < CAMERA_MOTION_TAPS; i += ticks) total += motionFrame(ticks, 0, 1);
        CHECK(total == lround(units * ticks * 0.03) && total > 0);
        CHECK(motionFrame(ticks, 0, 1) == 0);
        total = 0;
        for (int i = 0; i < 60; i += ticks) total += motionFrame(ticks, 0.01f, 1);
        for (int i = 0; i < CAMERA_MOTION_TAPS; i += ticks) total += motionFrame(ticks, 0, 1);
        CHECK(total == lround(units * 60 * 0.01));

        /* A field script owns a shot and the world stops taking turns. */
        for (int i = 0; i < 6; i++) motionFrame(ticks, 1, 1);
        double before = fc.turn;
        fieldSceneState.mB4_cameraInterpolationMode = 1;
        motionFrame(ticks, 1, 0);
        fieldSceneState.mB4_cameraInterpolationMode = 0;
        double pitch = wc.tilt;
        CHECK(motionFrame(ticks, 0, 1) == 0 && fc.turn == before);
        CHECK(wc.tilt > pitch); /* world tilt still belongs to the player */

        motionFrame(ticks, 1, 1);
        before = fc.turn;
        freecamHold(0);
        motionFrame(ticks, -1, 1);
        freecamHold(1);
        CHECK(motionFrame(ticks, 0, 1) == 0 && fc.turn == before);

        motionFrame(ticks, 1, 1);
        before = fc.turn;
        stickRecenter = 1;
        motionFrame(ticks, 0, 1);
        CHECK(fc.turn < before && fc.recentring);
        stickRecenter = 1;
        pitch = wc.tilt;
        vblank += ticks;
        pcWorldCameraFrame();
        CHECK(pcWorldCameraTurn() < 0 && wc.tilt < pitch && wc.recentring);

        motionFrame(ticks, 1, 1);
        stickRecenter = 1;
        fieldSceneState.mB4_cameraInterpolationMode = 1;
        motionFrame(ticks, 1, 1);
        fieldSceneState.mB4_cameraInterpolationMode = 0;
        for (int i = 0; i < 80; i++) motionFrame(ticks, 1, 1);
        CHECK(!fc.recentring && !fc.turn && fc.zoom == 1 && fc.pitch == fc.gamePitch);
        motionFrame(ticks, 0, 1);
        motionFrame(ticks, 1, 1);
        CHECK(fc.turn > 0);
        settingsSetInt("free_camera", 0);
        CHECK(motionFrame(ticks, 1, 1) == 0 && fc.blend == 0 && !pcWorldCameraActive());
        settingsSetInt("free_camera", 1);
        CHECK(motionFrame(ticks, 0, 1) == 0 && fc.turn == 0 && wc.tilt == 0 && wc.zoom == 1);
    }
    /* First-person stick aiming eases via CameraMotion while mouse stays crisp. */
    {
        int savedMode = wideMode, savedEnabled = pcFirstPersonEnabled();
        wideMode = PC_WIDE_WORLDMAP;
        pcFirstPersonSet(1);
        pcFirstPersonEnd();
        CHECK(pcFirstPersonToggle() == 1);
        stickTurn = stickTilt = stickZoom = 0;
        stickRecenter = 0;
        pcFirstPersonWorldFrame(0, 768, 0, 0);
        double yaw0 = look.yaw;
        stickTurn = 1.0f;
        vblank += 1;
        pcFirstPersonWorldFrame(0, 768, 0, 0);
        double d1 = look.yaw - yaw0;
        CHECK(d1 > 0 && d1 < TURN_SPEED / 60.0 * 0.1);
        double yaw1 = look.yaw;
        vblank += 1;
        pcFirstPersonWorldFrame(0, 768, 0, 0);
        CHECK(look.yaw - yaw1 > d1);
        stickTurn = 0;
        pcFirstPersonMouse(10, 0);
        double yaw2 = look.yaw;
        pcFirstPersonWorldFrame(0, 768, 0, 0); /* 0 vblanks elapsed: mouse still immediate */
        CHECK(look.yaw > yaw2 + 0.01);
        pcFirstPersonEnd();
        pcFirstPersonSet(savedEnabled);
        wideMode = savedMode;
    }
}

int main(int argc, char** argv) {
    CHECK(testSetEnv("XG_SETTINGS", "none") == 0);
    if (failures) return 1;
    const char* part = argc > 1 ? argv[1] : "";
    int all = !*part;
    if (all || !strcmp(part, "settings")) testSettings();
    if (all || !strcmp(part, "wrap")) testWrap();
    if (all || !strcmp(part, "sweep")) testSweep();
    if (all || !strcmp(part, "field")) testField();
    if (all || !strcmp(part, "pitch")) testPitch();
    if (all || !strcmp(part, "world")) testWorld();
    if (all || !strcmp(part, "first-person")) testFirstPerson();
    if (all || !strcmp(part, "hold")) testHold();
    if (all || !strcmp(part, "motion")) testMotion();
    if (failures) {
        printf("free camera: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("free camera: %d checks passed\n", checks);
    return 0;
}
