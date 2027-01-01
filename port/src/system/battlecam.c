/* The player's view of a battle. The game keeps moving its own camera. Only
 * drawing sees this orbit; attacks and camera scripts still read the game's
 * matrix. Mode 1 frames the fighters, the other modes take the camera back. */
#include <math.h>
#include <stdint.h>

#include "battle_loader/battle_loader.h"
#include "battlecam_limits.h"
#include "camera_motion.h"
#include "engine.h"
#include "hw.h"
#include "pad.h"
#include "pc_camera.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "photo.h"
#include "settings.h"
#include "world.h"

#define PI 3.14159265358979323846
#define DEG (PI / 180)
#define BLEND_VBLANKS 24 /* 0.4 seconds */

extern SVECTOR battleCameraEye, battleCameraAt;

typedef struct {
    CameraMotion motion;
    BattleCameraLimits limits;
    double turn, tilt, zoom;
    double drawnTurn;
    int blend;
    uint32_t vblank;
    int recentring, waitNeutral, mirrored;
    int kept, drawn;
    MATRIX gameMatrix, drawnMatrix;
} BattleCamera;

static BattleCamera camera = {.zoom = 1};
static BattleCamera heldCamera;

void battlecamHold(int put) {
    if (put) camera = heldCamera;
    else heldCamera = camera;
}

static void describe(void) {
    static int described;
    if (!described) {
        described = 1;
        settingsDescribe("battle_camera", "battle_camera: 0: game's view (default), 1: right stick turns and tilts, "
                                          "L2 + stick up/down zooms (keys J/L, I/K, U/O). R3 or Home recentres");
    }
}

int pcBattleCameraMode(void) {
    describe();
    return settingsInt("battle_camera", 0) == 1;
}

void pcBattleCameraSetMode(int mode) {
    describe();
    settingsSetInt("battle_camera", mode == 1);
    settingsSave();
}

int pcBattleCameraShown(void) {
    return pcWideGetMode() == PC_WIDE_BATTLE && pcBattleCameraMode();
}

u16 pcBattleCameraButtons(u16 pressed) {
    return pcBattleCameraMode() ? pressed & ~1u : pressed; /* L2 zooms */
}

void pcBattleCameraReset(void) {
    if (hwWorldCurrent() || photoActive()) return;
    camera = (BattleCamera){.zoom = 1};
    if (pcBattleCameraMode()) {
        float turn, tilt, zoom;
        int recenter;
        padCameraInput(&turn, &tilt, &zoom, &recenter); /* drop a pending R3 */
    }
}

static double clamp(double v, double lo, double hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

/* A shot already outside the pitch range can always return to its own pitch. */
static double limitTilt(double tilt, double pitch) {
    int low = camera.limits.low ? camera.limits.low : 8;
    int high = camera.limits.high ? camera.limits.high : 75;
    return clamp(tilt, fmin(0, low * DEG - pitch), fmax(0, high * DEG - pitch));
}

/* Travel at full speed until the last ten degrees, then ease into the
 * edge. Integrating the remaining distance makes 30 and 60 Hz agree.
 * A reverse input can leave the edge immediately, with no stored overshoot. */
static double turnView(double angle, double delta, BattleCameraLimits limits) {
    if (!limits.left && !limits.right) return remainder(angle + delta, 2 * PI);
    double lo = -limits.left * DEG, hi = limits.right * DEG;
    angle = clamp(angle, lo, hi);
    if (!delta) return angle;
    double edge = delta > 0 ? hi : lo;
    double gap = fabs(edge - angle), travel = fabs(delta);
    double band = fmin(10 * DEG, fabs(edge) / 2);
    if (gap > band + travel) return angle + delta;
    if (!band) return edge;
    travel -= fmax(0, gap - band);
    gap = fmin(gap, band) * exp(-travel / band);
    return gap < 0.03 * DEG ? edge : edge - copysign(gap, delta);
}

/* Only the four Jackals lined up in the far forest slot. The formation
 * is wider than the command view tolerates when turned to either side.
 * Match the initial placement, so defeating one does not move the stops. */
static int farJackals(const sBattleConfig* battle) {
    if (battle->m0_battleId != 1) return 0;
    for (int i = 0; i < 4; i++) {
        if (battle->m4_entityIds[4 + i] != 0 || battle->m18_monsterPositions[i] != 1) return 0;
        if ((battle->m4_entityIds[8 + i] & 0x7F) != 0x7F) return 0;
    }
    return 1;
}

void pcBattleCameraStep(int mode, int arena) {
    if (hwWorldCurrent()) return;
    if (photoActive()) {
        /* The last frame's matrix may have been the player's, even if this
         * one needs no replacement. Leave the stick and its motion alone. */
        camera.kept = camera.drawn = 0;
        return;
    }
    if (!pcBattleCameraMode()) {
        camera = (BattleCamera){.zoom = 1};
        return;
    }
    camera.kept = camera.drawn = 0;
    uint32_t now = hwVSyncCount();
    uint32_t elapsed = now - camera.vblank;
    int ticks = camera.vblank && elapsed < 30 ? (int)elapsed : 1;
    double dt = ticks / 60.0;
    camera.vblank = now;
    float turn, tilt, zoom;
    int recenter;
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    cameraResetInput(&camera.waitNeutral, recenter, &turn, &tilt, &zoom);
    if (mode != 1 || recenter || elapsed >= 30) camera.motion = (CameraMotion){0};
    if (recenter) camera.recentring = 1;

    int old = camera.blend;
    if (mode == 1) {
        cameraSmoothBraked(&camera.motion, ticks, &turn, &tilt, &zoom);
        camera.blend = old + ticks;
        if (camera.blend > BLEND_VBLANKS) camera.blend = BLEND_VBLANKS;
        if (turn || tilt || zoom) camera.recentring = 0;
        if (camera.recentring) {
            /* R3 during a scripted shot: return from the view on screen.
             * If the game already has the camera, stay there. */
            double k = old ? exp(-dt * 8) : 0;
            camera.turn = camera.drawnTurn * k;
            camera.drawnTurn = camera.turn;
            if (old) k *= (double)old / camera.blend;
            camera.tilt *= k;
            camera.zoom = 1 + (camera.zoom - 1) * k;
            if (fabs(camera.turn) < 0.002 && fabs(camera.tilt) < 0.002 && fabs(camera.zoom - 1) < 0.002) {
                camera.drawnTurn = camera.turn = camera.tilt = 0;
                camera.zoom = 1;
                camera.recentring = 0;
            }
        }
        BattleCameraLimits limits = battleCameraLimits(arena);
        if (arena == 1 && farJackals(&currentBattleConfig)) {
            limits.left = 24;
            limits.right = 20;
        }
        camera.limits = limits;
        {
            double prevTurn = camera.turn;
            double stepTurn = turn * 2.2 * dt;
            camera.turn = turnView(prevTurn, stepTurn, limits);
            if (stepTurn != 0.0 && camera.turn == prevTurn) {
                memset(camera.motion.turn, 0, sizeof camera.motion.turn);
            }
        }
        if (tilt) {
            double x = battleCameraEye.vx - battleCameraAt.vx;
            double y = battleCameraEye.vy - battleCameraAt.vy;
            double z = battleCameraEye.vz - battleCameraAt.vz;
            double want = camera.tilt + tilt * 1.1 * dt;
            camera.tilt = limitTilt(want, atan2(-y, hypot(x, z)));
            if (camera.tilt != want) memset(camera.motion.tilt, 0, sizeof camera.motion.tilt);
        }
        double far = limits.distance ? limits.distance / 100.0 : 1.4;
        /* The floor of arena 30 clips out at the closest zoom. */
        double closest = arena == 30 ? 0.4 : 0.3;
        {
            double want = camera.zoom * exp(zoom * 0.9 * dt);
            camera.zoom = clamp(want, closest, far);
            if (camera.zoom != want) memset(camera.motion.zoom, 0, sizeof camera.motion.zoom);
        }
        /* Interpolate the remaining arc from the last picture. Scaling the
         * wrapped turn directly jumps if the stick crosses 180 during a fade. */
        if (camera.blend == BLEND_VBLANKS) camera.drawnTurn = camera.turn;
        else {
            double arc = camera.turn - camera.drawnTurn;
            if (!limits.left && !limits.right) arc = remainder(arc, 2 * PI);
            camera.drawnTurn = remainder(camera.drawnTurn + arc * (camera.blend - old) / (BLEND_VBLANKS - old), 2 * PI);
        }
    } else {
        camera.blend = old > ticks ? old - ticks : 0;
        camera.drawnTurn = old ? camera.drawnTurn * camera.blend / old : 0;
    }
    if (fabs(camera.drawnTurn) > 95 * DEG) camera.mirrored = 1;
    if (fabs(camera.drawnTurn) < 85 * DEG) camera.mirrored = 0;
}

static s16 coordinate(double v) { return (s16)lround(clamp(v, INT16_MIN, INT16_MAX)); }

static int playerViewDouble(const double eye[3], const double at[3], double out[3]) {
    if (!camera.blend || (!camera.drawnTurn && !camera.tilt && camera.zoom == 1) ||
        hwWorldCurrent() || !pcBattleCameraMode()) return 0;
    double x = eye[0] - at[0], y = eye[1] - at[1], z = eye[2] - at[2];
    double horiz = hypot(x, z), dist = hypot(horiz, y);
    if (dist < 1e-6) return 0;
    double pitch = atan2(-y, horiz), heading = atan2(z, x) + camera.drawnTurn;
    double blend = (double)camera.blend / BLEND_VBLANKS;
    pitch += limitTilt(camera.tilt, pitch) * blend;
    dist *= 1 + (camera.zoom - 1) * blend;
    double view[3] = {
        at[0] + dist * cos(pitch) * cos(heading),
        at[1] - dist * sin(pitch),
        at[2] + dist * cos(pitch) * sin(heading)
    };
    if (fabs(view[0] - at[0]) < 1e-6 && fabs(view[1] - at[1]) < 1e-6 && fabs(view[2] - at[2]) < 1e-6) return 0;
    out[0] = view[0]; out[1] = view[1]; out[2] = view[2];
    return 1;
}

static int playerView(const SVECTOR* eye, const SVECTOR* at, SVECTOR* out) {
    double inEye[3] = {eye->vx, eye->vy, eye->vz}, inAt[3] = {at->vx, at->vy, at->vz}, vD[3];
    if (!playerViewDouble(inEye, inAt, vD)) return 0;
    SVECTOR view = {coordinate(vD[0]), coordinate(vD[1]), coordinate(vD[2]), eye->pad};
    if (view.vx == at->vx && view.vy == at->vy && view.vz == at->vz) return 0;
    if (view.vx == eye->vx && view.vy == eye->vy && view.vz == eye->vz) return 0;
    *out = view;
    return 1;
}

int pcBattleCameraViewPrecise(const double inEye[3], const double inAt[3], double outEye[3], double outAt[3]) {
    double view[3] = {inEye[0], inEye[1], inEye[2]};
    double target[3] = {inAt[0], inAt[1], inAt[2]};
    int changed = playerViewDouble(inEye, inAt, view);
    if (pcPhotoDrawing() && !hwWorldCurrent()) {
        photoAllow(engineThis() == ENGINE_ENHANCED, 0, 0);
        if (photoFree()) {
            double e[3] = {view[0], view[1], view[2]}, a[3] = {target[0], target[1], target[2]};
            if (photoLook(e, a, e, a)) {
                double d = hypot(hypot(e[0] - a[0], e[2] - a[2]), e[1] - a[1]);
                if (d > 1e-6) {
                    view[0] = e[0]; view[1] = e[1]; view[2] = e[2];
                    target[0] = a[0]; target[1] = a[1]; target[2] = a[2];
                    changed = 1;
                }
            }
        }
    }
    outEye[0] = view[0]; outEye[1] = view[1]; outEye[2] = view[2];
    outAt[0] = target[0]; outAt[1] = target[1]; outAt[2] = target[2];
    return changed;
}

static int battleUnit3(const double v[3], double out[3]) {
    double n = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (n < 1e-9) return 0;
    out[0] = v[0] / n; out[1] = v[1] / n; out[2] = v[2] / n;
    return 1;
}

static void battleCross3(const double a[3], const double b[3], double out[3]) {
    double r[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    out[0] = r[0]; out[1] = r[1]; out[2] = r[2];
}

/* Subpixel view-space translation offset for lookAtNoDivide: carries fractional
 * eye/target coordinates plus 4.12 rotation-rounding cancellation at the target
 * into gtePrecisionViewOffset without mutating the native integer matrix. */
int pcBattleViewOffset(double viewOff[3], const MATRIX* m, const double eye[3], const double at[3],
                       const SVECTOR* up, const SVECTOR* offset) {
    if (!viewOff || !m || !eye || !at || !up) return 0;
    double d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    double u[3] = {(double)up->vx, (double)up->vy, (double)up->vz};
    double rows[3][3];
    if (!battleUnit3(d, rows[2])) return 0;
    battleCross3(u, rows[2], rows[0]);
    if (!battleUnit3(rows[0], rows[0])) return 0;
    battleCross3(rows[2], rows[0], rows[1]);
    if (!battleUnit3(rows[1], rows[1])) return 0;
    double offVec[3] = {
        offset ? (double)offset->vx : 0.0,
        offset ? (double)offset->vy : 0.0,
        offset ? (double)offset->vz : 0.0
    };
    for (int r = 0; r < 3; r++) {
        double t = offVec[r], correction = 0.0;
        for (int c = 0; c < 3; c++) {
            double rot = m->m[r][c] / 4096.0;
            t -= rot * eye[c];
            correction += (rows[r][c] - rot) * d[c];
        }
        double delta = (t + correction) - (double)m->t[r];
        if (!isfinite(delta) || fabs(delta) > 64.0) return 0;
        viewOff[r] = delta;
    }
    return 1;
}

int pcBattleCameraView(const SVECTOR* eye, const SVECTOR* at, SVECTOR* outEye, SVECTOR* outAt) {
    SVECTOR view = *eye, target = *at;
    int changed = playerView(eye, at, &view);
    if (pcPhotoDrawing() && !hwWorldCurrent()) {
        photoAllow(engineThis() == ENGINE_ENHANCED, 0, 0);
        if (photoFree()) {
            /* Start at the actual (whole-unit) view, including a stick turn
             * partway through a blend or a halfway frame of a Gear attack. */
            double e[3] = {view.vx, view.vy, view.vz}, a[3] = {at->vx, at->vy, at->vz};
            if (photoLook(e, a, e, a)) {
                SVECTOR moved = {coordinate(e[0]), coordinate(e[1]), coordinate(e[2]), eye->pad};
                SVECTOR aim = {coordinate(a[0]), coordinate(a[1]), coordinate(a[2]), at->pad};
                if (moved.vx != aim.vx || moved.vy != aim.vy || moved.vz != aim.vz) {
                    view = moved;
                    target = aim;
                    changed = 1;
                }
            }
        }
    }
    if (!changed) return 0;
    *outEye = view;
    *outAt = target;
    return 1;
}

/* A photo turn selects the facing from the combined angle once. With no
 * turn, keep the player's normal draw-time flip, including its hysteresis. */
static int photoTurns(void) {
    return pcPhotoDrawing() && photoFree() && photoView()->turn != 0;
}

int pcBattleCameraPhotoTurn(void) {
    if (!photoTurns()) return 0;
    double stick = camera.blend && pcBattleCameraMode() ? camera.drawnTurn / DEG : 0;
    return (int)lround((stick + photoView()->turn) * (4096.0 / 360));
}

void pcBattleCameraKeep(const MATRIX* game) {
    camera.gameMatrix = *game;
    camera.kept = 1;
}

int pcBattleCameraEnd(MATRIX* view) {
    if (!camera.kept) return 0;
    camera.drawnMatrix = *view;
    camera.drawn = 1;
    *view = camera.gameMatrix;
    camera.kept = 0;
    return 1;
}

const MATRIX* pcBattleCameraDrawn(void) {
    return camera.drawn && !hwWorldCurrent() ? &camera.drawnMatrix : NULL;
}

int pcBattleCameraMirrored(void) { return camera.kept && camera.mirrored && !photoTurns(); }

/* Gear sound volume comes from the closest shadow corner. Project just the
 * depth with the game's camera, leaving the drawing matrix and GTE alone.
 * As in CompMatrix, the translation input is a short vector. Each of the
 * two rotation products (camera * shadow, then scale) saturates to s16. */
static int depthDot(const s16* row, s16 x, s16 y, s16 z) {
    return ((int64_t)row[0] * x + (int64_t)row[1] * y + (int64_t)row[2] * z) >> 12;
}

int pcBattleCameraSoundDepth(const MATRIX* shadow, s16 scale, s16 x, s16 z, int divider, int drawn) {
    if (!camera.kept) return drawn;
    const s16* row = camera.gameMatrix.m[2];
    int64_t depth = (int64_t)camera.gameMatrix.t[2] + depthDot(row, shadow->t[0], shadow->t[1], shadow->t[2]);
    int64_t extent = 0;
    for (int i = 0; i <= 2; i += 2) {
        int r = depthDot(row, shadow->m[0][i], shadow->m[1][i], shadow->m[2][i]);
        int scaled = coordinate((coordinate(r) * scale) >> 12);
        int d = scaled * (i ? z : x);
        extent += d < 0 ? -d : d;
    }
    /* Both signs of each axis occur, so the nearest corner subtracts
     * both absolute contributions before the projection rounds down. */
    depth += (-extent) >> 12;
    return (int)clamp(depth, 0, UINT16_MAX) >> 2 >> divider;
}
