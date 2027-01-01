/*
 * The free field camera (Enhanced engine; settings.ini free_camera, off by default): a
 * third-person camera the player turns and tilts with the right stick and zooms with L2 held
 * and the stick up/down (or J/L, I/K, U/O; R3 or Home returns to the game's view), in the
 * manner of Xenoblade.
 *
 * engine/src/field/f_80072140.c updateAllEntities hands pcFieldCamera the eye and target the
 * game chose this frame (after its interpolation and shake), just before the camera matrix is
 * built. The free camera keeps the game's target (the tracked actor) and places the eye around
 * it: the game's heading plus a turn of the player's (so L1/R1's 45-degree turns and any turn
 * the room makes itself still show), the game's pitch plus a tilt of the player's (xg-pwnj: a
 * room that raises its camera over a wall as the party walks up to it raises this one too), at
 * the game's eye distance times a zoom. Until the player moves it, it is the game's view.
 *
 * It is free while the game's own camera follows the tracked actor (interpolation mode 0 or 2),
 * also in rooms whose camera L1/R1 may not turn (playerCamera). Otherwise it blends back to the
 * game's camera (scripted shots) and, while fully the game's, follows it, so freeing it again
 * starts where the game is. The heading it ends with is written to m10E_cameraTan (every sprite's 8-way facing,
 * the compass) and m10C_camera2Tan (the pad's walking directions), so those follow the view.
 *
 * The player's camera settings (pad.c: camera_invert_x/y, camera_turn_speed, camera_tilt_speed,
 * camera_stick_deadzone) reach it through padCameraInput: TURN_SPEED and TILT_SPEED in pad.h are
 * their 100%.
 * XG_FREECAM_EASE_TURN=1 keeps the field turn filter running across a change
 * of direction. A full reversal then crosses zero after six vblanks. The
 * room's own camera, recentering, tilt and zoom keep their usual response.
 *
 * XG_FREECAM=pitch,zoom[,turn] (tests) turns it on regardless of the setting and starts it at
 * that pitch (degrees), zoom (times the game's distance) and turn (degrees from the game's
 * heading).
 *
 * The camera turns and tilts its whole range in every room (user): from some angles the
 * dark past the modelled room shows, as around the game's own interior views. A room whose own
 * view is lower or steeper than the range keeps it near its own heading. Per-room limits
 * (freecam_limits.h, from tools/freecam_sweep.py; XG_FREECAM_LIMITS=1, A/B): for each room, zoom
 * and world heading, the band of pitches that shows no more open void than the game's own view;
 * the camera does not turn into a heading the room refuses, tilting stays inside the band, and a
 * band that moves (turning, zooming) draws the pitch in, eased. Near the game's own heading the
 * band widens to the game's pitch, so the room's own view always passes.
 *
 * XG_FREECAM_TRACE=1 logs the camera every frame on stderr ("freecam trace: ..."): the turn, pitch,
 * zoom and wall lift asked for, the game's own heading, pitch and distance, and the eye and target;
 * "freecam raw: ..." has the eye and target at full precision (16.16).
 *
 * XG_FREECAM_SWEEP=first,gap,cycles (tools/freecam_sweep.py, the per-room limits): from vblank
 * `first`, `cycles` times with `gap` vblanks between (the pad script walks the party on), the
 * camera steps through every world heading, pitch and zoom of the grid below, each held for
 * SWEEP_HOLD vblanks: characters drawn for the first half, hidden for the second, so the frames'
 * difference is what of the party shows. The room's clear colour is magenta for the whole run,
 * so open void shows as magenta. Every vblank logs "freecam sweep: ..." on stderr.
 */
#include <math.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846 /* not in ISO C */
#endif
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <stdio.h>

#include "camera_motion.h"
#include "common.h"
#include "field/field.h"
#include "hw.h"
#include "pad.h"
#include "pc_camera.h"
#include "pc_photo.h"
#include "photo.h"
#include "settings.h"
#include "freecam_limits.h"
#include "pc_wide.h"
#include "gpu/gpu.h"
#include "env.h"
#include "l10n.h" /* N_: the notices (gpu.h presentNotice) */

extern FieldBss_800AF880 fieldSceneState;
extern FieldBss_800B2184 op9DVar1;
extern u8 renderCharsDisabled;
extern s32 fieldMapNumber;

#define PITCH_MIN_DEG 8.0
#define PITCH_MAX_DEG 75.0
#define PITCH_MIN (PITCH_MIN_DEG * M_PI / 180)
#define PITCH_MAX (PITCH_MAX_DEG * M_PI / 180)
#define ZOOM_MIN 0.3
#define ZOOM_MAX 1.4
#define BLEND_TIME 0.4      /* seconds between the game's camera and the free one */

static struct {
    int read, forced, enabled, easeTurn;
    CameraMotion motion;
    int motionField;
    double turn, pitch, zoom;      /* the free camera: turn from the game's heading, pitch (moving with the game's), zoom of the game's distance */
    double blend;                  /* 0 the game's camera .. 1 the free one */
    double gamePitch;              /* the game's own pitch this frame */
    double startPitch, startZoom, startTurn;
    uint32_t vblank;
    int recentring, waitNeutral;
    double clip;                   /* radians the walls lift the camera's pitch (wallClip) */
} fc, heldFc;

/* ---- walls: the camera kept inside the room (xg-ugy.3; off by default, XG_FREECAM_WALLS=1) ----
 *
 * Off by default (user xg-ugy.8): in interiors the camera's floor point leaves the
 * room's walkmesh at almost every low angle, so the lift held Fei's house's camera about 30
 * degrees above the tilt asked for and raised it in 2-degree jumps as the party walked (the
 * picture shook). Nothing needed clearing there: the near walls are back faces from outside the
 * room and are not drawn, the dollhouse view of the game's own interior shots. Outdoors, behind
 * a house, the house filled the view lifted or not. Wall transparency is a separate
 * setting (pcSceneryFade). XG_FREECAM_WALLS=1 lifts as before (A/B).
 *
 * The camera's offset from its target, laid on the floor, is followed through the tracked actor's
 * walkmesh from the actor (triangle to neighbouring triangle across the edge the line leaves by).
 * Only a camera inside something moves: above no floor of the walkmesh (in a building, past a
 * room's wall) and lower than a wall there (WALL_HEIGHT above the edge's floor, the first edge
 * with no neighbour the line leaves by). It keeps its distance and turns up, the least that
 * clears the wall, as the game's own cameras look over walls: up at once, back down eased.
 * Pulling it in instead put it in other buildings or in the party's face in Lahan's lanes. A
 * camera behind a building, above floor again, stays where it is (the scenery between fades:
 * pcSceneryFade). */
#define WALL_HEIGHT 192.0   /* world units: two characters */
#define WALL_MARGIN 24.0
#define LIFT_STEP 0.035     /* radians (2 degrees) */
#define LIFT_MAX 1.2        /* radians: the camera turns up at most this far (about 70 degrees) */

/* Whether (x, z) is above a triangle of the walkmesh. */
static int onFloor(const sWalkMeshTriangle* tris, const SVECTOR* v, int count, double x, double z) {
    for (int i = 0; i < count; i++) {
        const SVECTOR* a = &v[tris[i].m0_verticeIndex[0]];
        const SVECTOR* b = &v[tris[i].m0_verticeIndex[1]];
        const SVECTOR* c = &v[tris[i].m0_verticeIndex[2]];
        double d0 = (b->vx - a->vx) * (z - a->vz) - (b->vz - a->vz) * (x - a->vx);
        double d1 = (c->vx - b->vx) * (z - b->vz) - (c->vz - b->vz) * (x - b->vx);
        double d2 = (a->vx - c->vx) * (z - c->vz) - (a->vz - c->vz) * (x - c->vx);
        if ((d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0)) return 1;
    }
    return 0;
}

static double wallHit(double ax, double ay, double az, double dx, double dy, double dz) {
    sFieldEntity* a = &fieldSceneState.m290_actorArray[op9DVar1.m1BA_actorCameraTracked];
    sFieldScriptEntity* e = a->m4C_scriptEntity;
    if (e == NULL || e->m10_walkmeshId < 0 || e->m10_walkmeshId > 3) return 1;
    int mesh = e->m10_walkmeshId;
    const sWalkMeshTriangle* tris = (const sWalkMeshTriangle*)fieldSceneState.m2A4_walkMeshTriangle[mesh];
    const SVECTOR* v = (const SVECTOR*)fieldSceneState.m2B4_walkMeshVertices[mesh];
    int count = fieldSceneState.m2C4_walkMeshNumTrianglePerBlock[mesh];
    int t = e->m8_currentWalkMeshTriangle[mesh], from = -1;
    if (tris == NULL || v == NULL || t < 0 || t >= count) return 1;
    double len = sqrt(dx * dx + dz * dz);
    if (len < 1 || onFloor(tris, v, count, ax + dx, az + dz)) return 1;
    double s = 0;
    for (int step = 0; step < 512; step++) {
        const sWalkMeshTriangle* tri = &tris[t];
        double best = 2; int edge = -1; double bu = 0;
        for (int k = 0; k < 3; k++) {
            if (tri->m6_connectivity[k] == from && from >= 0) continue;
            const SVECTOR* p = &v[tri->m0_verticeIndex[k]];
            const SVECTOR* q = &v[tri->m0_verticeIndex[(k + 1) % 3]];
            double ex = q->vx - p->vx, ez = q->vz - p->vz;
            double den = dx * ez - dz * ex;
            if (fabs(den) < 1e-9) continue;
            double wx = p->vx - ax, wz = p->vz - az;
            double sk = (wx * ez - wz * ex) / den, u = (wx * dz - wz * dx) / den;
            if (u < -1e-6 || u > 1 + 1e-6 || sk < s - 1e-9 || sk >= best) continue;
            best = sk; edge = k; bu = u;
        }
        if (edge < 0 || best >= 1) return 1;            /* the camera is above this triangle: inside */
        int next = tri->m6_connectivity[edge];
        if (next < 0 || next >= count) {
            const SVECTOR* p = &v[tri->m0_verticeIndex[edge]];
            const SVECTOR* q = &v[tri->m0_verticeIndex[(edge + 1) % 3]];
            double floorY = p->vy + (q->vy - p->vy) * bu;
            double camY = ay + dy * best;
            if (floorY - camY > WALL_HEIGHT) return 1;  /* over the wall (up is -y) */
            return best - WALL_MARGIN / len;
        }
        from = t; t = next; s = best;
    }
    return 1;
}

static void wallClip(const VECTOR* at, VECTOR* eye, double dt) {
    sFieldScriptEntity* e = fieldSceneState.m290_actorArray[op9DVar1.m1BA_actorCameraTracked].m4C_scriptEntity;
    if (e == NULL) return;
    double ax = e->m20_position.vx / 65536.0, ay = at->vy / 65536.0, az = e->m20_position.vz / 65536.0;
    double dx = (double)(eye->vx - at->vx) / 65536, dy = (double)(eye->vy - at->vy) / 65536, dz = (double)(eye->vz - at->vz) / 65536;
    double horiz = sqrt(dx * dx + dz * dz), dist = sqrt(dx * dx + dy * dy + dz * dz);
    if (dist < 1 || horiz < 1) return;
    double pitch = atan2(-dy, horiz), want = 0;
    /* the least lift that clears: the camera keeps its distance and turns up over the wall */
    for (double lift = 0; pitch + lift <= LIFT_MAX; lift += LIFT_STEP) {
        double p = pitch + lift, h = dist * cos(p);
        if (wallHit(ax, ay, az, dx / horiz * h, -dist * sin(p), dz / horiz * h) >= 1) { want = lift; break; }
        want = lift + LIFT_STEP;
    }
    if (pitch + want > LIFT_MAX) want = fmax(0, LIFT_MAX - pitch);
    if (want > fc.clip) fc.clip = want;                                  /* up at once */
    else fc.clip += (want - fc.clip) * (1 - exp(-dt * 3));                /* down eased */
    if (fc.clip < 0.001) return;
    double p = pitch + fc.clip, h = dist * cos(p);
    eye->vx = at->vx + (int32_t)(dx / horiz * h * 65536);
    eye->vy = at->vy + (int32_t)(-dist * sin(p) * 65536);
    eye->vz = at->vz + (int32_t)(dz / horiz * h * 65536);
}

static int sweepRequested(void) { return envText("XG_FREECAM_SWEEP") != NULL; }

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
/* An angle into [-pi, pi]. One inside is returned as it is; one outside by remainder(), which is
 * exact and always returns (a loop of 2*pi steps never ends once a - 2*pi == a: 1e30, inf).
 * Inf and NaN give NaN. */
static double wrap(double a) { return a >= -M_PI && a <= M_PI ? a : remainder(a, 2 * M_PI); }

int pcFreeCameraEnabled(void) {
    if (settingsPinned("free_camera")) return 0; /* online, including test overrides */
    if (!fc.read) {
        fc.read = 1;
        fc.easeTurn = envFlag("XG_FREECAM_EASE_TURN");
        settingsDescribe("free_camera", "free_camera: 1: a third-person camera on the world map and in fields (there the Enhanced engine only), turned, tilted "
                                        "with the right stick, zoomed with L2 + stick up/down, or J/L, I/K, U/O; R3 or Home recentres");
        const char* s = envText("XG_FREECAM");
        if (s) {
            /* a field that is not finite takes its default; the others are held to the camera's
             * ranges (pitch 0 stays: it means the game's own pitch) */
            char* e;
            double v;
            fc.forced = 1; fc.startZoom = 1;
            v = strtod(s, &e);
            fc.startPitch = !isfinite(v) || v == 0 ? 0 : clampd(v, PITCH_MIN_DEG, PITCH_MAX_DEG);
            if (*e == ',') { v = strtod(e + 1, &e); fc.startZoom = isfinite(v) ? clampd(v, ZOOM_MIN, ZOOM_MAX) : 1; }
            if (*e == ',') { v = strtod(e + 1, &e); fc.startTurn = !isfinite(v) ? 0 : fabs(v) > 360 ? fmod(v, 360) : v; }
        }
    }
    return fc.forced || sweepRequested() || settingsBool("free_camera", 0);
}
static void stopMotion(void);
void pcFreeCameraSet(int on) {
    if (!on) stopMotion();
    settingsSetInt("free_camera", on ? 1 : 0);
    settingsSave();
}

int pcFreeCameraWallTransparency(void) { return settingsBool("free_camera_wall_transparency", 0); }

void pcFreeCameraSetWallTransparency(int on) {
    settingsDescribe("free_camera_wall_transparency", "free_camera_wall_transparency: 1: fade scenery that hides "
                                                      "the tracked character in free camera, 0: off (default)");
    settingsSetInt("free_camera_wall_transparency", on ? 1 : 0);
    settingsSave();
}

static int playerCamera(void) {
    /* Rooms where L1/R1 may not turn the game's camera (dolly set/stop 0xFF, op 0x99 flag
     * 0x8000) are free too (user): there the pad's directions follow the game's
     * fixed view, which the player turning nothing but the free camera found at odds with the
     * picture; turned freely, they follow the view as everywhere else. XG_FREECAM_FIXED=0 keeps
     * those rooms on the game's camera (A/B). */
    static int fixedRooms = -1;
    if (fixedRooms < 0) fixedRooms = envFlagOr("XG_FREECAM_FIXED", 1);
    int follows = fieldSceneState.mB4_cameraInterpolationMode == 0 || fieldSceneState.mB4_cameraInterpolationMode == 2;
    return follows && (fixedRooms || (fieldSceneState.m174_dollySet != 0xFF && fieldSceneState.m175_dollyStop != 0xFF &&
                                      !(fieldSceneState.m158_op99Var7 & 0x8000)));
}

/* XG_FREECAM_SWEEP: the grid every cycle steps through */
#define SWEEP_HEADINGS 16
static const double sweepPitch[] = {8, 15, 25, 35, 50, 65};
static const double sweepZoom[] = {0.6, 1.0, 1.4};
#define SWEEP_PITCHES ((int)(sizeof(sweepPitch) / sizeof(sweepPitch[0])))
#define SWEEP_ZOOMS ((int)(sizeof(sweepZoom) / sizeof(sweepZoom[0])))
#define SWEEP_HOLD 6
#define SWEEP_LENGTH (SWEEP_HEADINGS * SWEEP_PITCHES * SWEEP_ZOOMS * SWEEP_HOLD)
static struct { int read, on, first, gap, cycles, hid; } sw, heldSw;

/* The sweep's pose this vblank: 1 and the grid cell while a cycle runs, else 0. */
static int sweepPose(uint32_t now, double* heading, double* pitch, double* zoom, int* chars) {
    if (!sw.read) {
        sw.read = 1;
        const char* e = envText("XG_FREECAM_SWEEP");
        /* refused for a negative first or gap (a period of 0 or less divides by 0 or never
         * ends) and a gap the period's int cannot hold */
        if (e && sscanf(e, "%d,%d,%d", &sw.first, &sw.gap, &sw.cycles) == 3 && sw.cycles > 0 && sw.first >= 0 &&
            sw.gap >= 0 && sw.gap <= INT_MAX - SWEEP_LENGTH)
            sw.on = 1;
    }
    if (!sw.on || (int)now < sw.first) return 0;
    int t = (int)now - sw.first, period = SWEEP_LENGTH + sw.gap;
    if (t / period >= sw.cycles || t % period >= SWEEP_LENGTH) return 0;
    int cell = t % period / SWEEP_HOLD, phase = t % period % SWEEP_HOLD;
    *heading = (cell % SWEEP_HEADINGS) * (2 * M_PI / SWEEP_HEADINGS);
    *pitch = sweepPitch[cell / SWEEP_HEADINGS % SWEEP_PITCHES] * M_PI / 180;
    *zoom = sweepZoom[cell / (SWEEP_HEADINGS * SWEEP_PITCHES)];
    *chars = phase < SWEEP_HOLD / 2;
    return 1;
}

/* The room review found no free camera in the sampled shots of these fields;
 * the wide review also identified flat paintings, cockpits and map screens.
 * Keep the game's view here at eye level and in a photo. */
int pcFirstPersonFixedRoom(int field) {
    static const short rooms[] = {4, 12, 14, 16, 23, 25, 26, 27, 28, 39, 81, 305, 306, 307, 514, 609, 677};
    for (unsigned i = 0; i < sizeof(rooms) / sizeof(rooms[0]); i++)
        if (rooms[i] == field) return 1;
    return 0;
}

static struct {
    int toggle, active, mode, navigation, field, actor;
    CameraMotion motion;
    double yaw, pitch, mouseX, mouseY;
    uint32_t vblank;
    s16 lastBearing;
    VECTOR feet;
} look, heldLook;

void pcFirstPersonEnd(void) {
    look.active = look.toggle = 0;
    look.mouseX = look.mouseY = 0;
    look.motion = (CameraMotion){0};
}
int pcFirstPersonEnabled(void) { return settingsBool("first_person_look", 0); }

int pcFirstPersonNavigation(void) { return settingsBool("first_person_navigation", 0); }
void pcFirstPersonNavigationSet(int on) {
    settingsSetInt("first_person_navigation", on != 0);
    pcFirstPersonEnd();
    settingsSave();
}

void pcFirstPersonSet(int on) {
    settingsDescribe("first_person_look", "Allow first-person view in Enhanced fields and on the world map with V or L2 + L3");
    settingsSetInt("first_person_look", on != 0);
    if (!pcFirstPersonEnabled()) pcFirstPersonEnd();
    settingsSave();
}

int pcFirstPersonToggle(void) {
    int mode = pcWideGetMode();
    if ((mode != PC_WIDE_FIELD && mode != PC_WIDE_WORLDMAP) || !pcFirstPersonEnabled()) return 0;
    look.mode = mode;
    look.toggle = 1;
    return 1;
}
int pcFirstPersonWanted(void) { return look.toggle || look.active; }
int pcFirstPersonActive(void) { return look.active; }
void pcFirstPersonMouse(float dx, float dy) {
    look.mouseX += dx;
    look.mouseY += dy;
}

static void firstPersonBegin(int actor, s16 facing) {
    look.active = 1;
    look.actor = actor;
    look.navigation = pcFirstPersonNavigation();
    look.yaw = (facing & 0xfff) * (M_PI / 2048);
    look.pitch = 0;
    look.vblank = hwVSyncCount();
    look.motion = (CameraMotion){0};
}

static void firstPersonAim(void) {
    float turn, tilt, zoom;
    int recenter;
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    uint32_t now = hwVSyncCount();
    uint32_t elapsed = now - look.vblank;
    if (elapsed >= 30) look.motion = (CameraMotion){0};
    int ticks = elapsed > 4 ? 4 : (int)elapsed;
    double dt = ticks / 60.0;
    look.vblank = now;
    if (ticks > 0) cameraSmoothBraked(&look.motion, ticks, &turn, &tilt, &zoom);
    float mouseX = look.mouseX, mouseY = look.mouseY;
    padCameraMouse(&mouseX, &mouseY);   /* camera_invert_x/y, camera_turn_speed/tilt_speed */
    look.yaw = wrap(look.yaw + turn * TURN_SPEED * dt + mouseX * 0.004);
    /* The world's sky gradient is a band above the horizon. Keep it covering
     * the view even with the ship's pitch added as the player climbs. */
    double up = look.mode == PC_WIDE_WORLDMAP ? M_PI / 9 : M_PI / 3;
    double wantPitch = look.pitch + tilt * TILT_SPEED * dt - mouseY * 0.004;
    look.pitch = clampd(wantPitch, -M_PI / 3, up);
    if (look.pitch != wantPitch) memset(look.motion.tilt, 0, sizeof look.motion.tilt);
    look.mouseX = look.mouseY = 0;
}

static s16 firstPersonYaw(void) { return (s16)lround(look.yaw * (2048 / M_PI)); }

s16 pcFirstPersonMovementHeading(s16 game) {
    if (!look.active || !look.navigation) return game;
    return look.mode == PC_WIDE_FIELD ? -firstPersonYaw() - 0x400 : firstPersonYaw() & 0xfff;
}

/* The world uses Y rotation for its compass bearing. Positive pitch raises the view. */
void pcFirstPersonWorldFrame(int leader, s16 facing, int moving, int followBearing) {
    if (!pcFirstPersonWanted()) return;
    int toggle = look.toggle;
    look.toggle = 0;
    if (look.mode != PC_WIDE_WORLDMAP || (look.active && (toggle || look.actor != leader))) {
        pcFirstPersonEnd();
        return;
    }
    if (leader < 0 || (moving && !(look.active ? look.navigation : pcFirstPersonNavigation()))) {
        if (toggle && !pcPhotoDrawing())
            presentNoticeWhy(leader < 0 ? N_("Needs player control on the world map")
                                        : N_("Stand still, with the player in control"),
                             N_("No first-person view now"));
        pcFirstPersonEnd();
        return;
    }
    if (toggle) firstPersonBegin(leader, facing);
    else if (followBearing) {
        int delta = ((facing - look.lastBearing + 0x800) & 0xfff) - 0x800;
        look.yaw = wrap(look.yaw + delta * (M_PI / 2048));
    }
    look.lastBearing = facing;
    firstPersonAim();
}

void pcFirstPersonWorldAngles(SVECTOR* view) {
    view->vx = (s16)lround(look.pitch * (2048 / M_PI));
    view->vy = firstPersonYaw() & 0xfff;
    view->vz = 0;
}

int pcFirstPersonView(VECTOR* eye, VECTOR* at, s16* spriteHeading, int playerControl) {
    int field = fieldMapNumber & 0xfff, actor = op9DVar1.mE8_playerControlledActor;
    int toggle = look.toggle;
    look.toggle = 0;
    if (toggle && look.active) { pcFirstPersonEnd(); return 0; }
    if (toggle && pcFirstPersonFixedRoom(field)) {
        if (!pcPhotoDrawing()) presentNoticeWhy(N_("Not in this room"), N_("No first-person view now"));
        return 0;
    }
    sFieldScriptEntity* e = fieldSceneState.m290_actorArray && actor >= 0 && actor < g_totalActors
                            ? fieldSceneState.m290_actorArray[actor].m4C_scriptEntity : NULL;
    if (!playerControl || !playerCamera() || fieldSceneState.mBC_cameraInterpolationFlags ||
        op9DVar1.m1BA_actorCameraTracked != actor || !e || !(e->m0_fieldScriptFlags & 0x4000) ||
        (e->m0_fieldScriptFlags & 0x1800) || (look.active && (look.field != field || look.actor != actor)) ||
        (!(look.active ? look.navigation : pcFirstPersonNavigation()) &&
         ((padButtonForScripts & 0xf000) || e->m30_stepVector.vx || e->m30_stepVector.vz ||
          (look.active && (e->m20_position.vx != look.feet.vx || e->m20_position.vy != look.feet.vy ||
                           e->m20_position.vz != look.feet.vz))))) {
        if (toggle && !pcPhotoDrawing())
            presentNoticeWhy(pcFirstPersonNavigation() ? N_("Needs player control of the field camera")
                                                       : N_("Stand still, with the player in control"),
                             N_("No first-person view now"));
        pcFirstPersonEnd();
        return 0;
    }
    if (toggle) {
        firstPersonBegin(actor, e->m108_rotation3);
        look.field = field;
        look.feet = e->m20_position;
    }
    firstPersonAim();
    /* Field movement uses (cos(rotation), -sin(rotation)) in X/Z.
     * The eye stays over the leader's walkmesh point,
     * at eye height within their collision volume, even beside a wall. */
    int height = e->m18_boundingVolume[1];
    *eye = e->m20_position;
    eye->vy -= (int32_t)(clampd(height > 0 ? height : 96, 1, 512) * 0.875 * 65536);
    double distance = 256 * 65536.0;
    at->vx = eye->vx + (int32_t)(cos(look.yaw) * cos(look.pitch) * distance);
    at->vy = eye->vy - (int32_t)(sin(look.pitch) * distance);
    at->vz = eye->vz - (int32_t)(sin(look.yaw) * cos(look.pitch) * distance);
    *spriteHeading = (s16)(-firstPersonYaw() - 0x400);
    return 1;
}

/* The room's usable pitch band (radians) for an eye heading (world, from the target) and zoom,
 * interpolated over the table's headings and zooms. A heading the room refuses counts as the
 * empty band (90, 0) degrees, so near one the band closes and the camera stops turning. A room
 * without limits, or limits off (the default: user Fei's house held the camera to a
 * 20-42 degree tilt and half a turn), gives the camera's whole range. */
static void roomBand(double heading, double zoom, double* lo, double* hi) {
    static int field = -2, row = -1, limits = -1;
    if (limits < 0) limits = envFlag("XG_FREECAM_LIMITS");
    if (!limits) { *lo = PITCH_MIN; *hi = PITCH_MAX; return; }
    if (field != (int)fieldMapNumber) {
        field = (int)fieldMapNumber; row = -1;
        for (int i = 0; i < (int)(sizeof(freecamLimits) / sizeof(freecamLimits[0])); i++)
            if (freecamLimits[i].field == field) row = i;
    }
    if (row < 0) { *lo = PITCH_MIN; *hi = PITCH_MAX; return; }
    double hp = heading / (2 * M_PI) * FREECAM_LIMIT_HEADINGS;
    hp -= floor(hp / FREECAM_LIMIT_HEADINGS) * FREECAM_LIMIT_HEADINGS;
    int h0 = (int)hp % FREECAM_LIMIT_HEADINGS, h1 = (h0 + 1) % FREECAM_LIMIT_HEADINGS;
    double fh = hp - floor(hp);
    int z0 = 0;
    while (z0 < FREECAM_LIMIT_ZOOMS - 2 && zoom > freecamLimitZoom[z0 + 1]) z0++;
    double fz = clampd((zoom - freecamLimitZoom[z0]) / (freecamLimitZoom[z0 + 1] - freecamLimitZoom[z0]), 0, 1);
    for (int e = 0; e < 2; e++) {
        double v[2][2];
        for (int a = 0; a < 2; a++)
            for (int b = 0; b < 2; b++) {
                unsigned char d = freecamLimits[row].pitch[z0 + a][b ? h1 : h0][e];
                v[a][b] = d == FREECAM_LIMIT_FORBIDDEN ? (e ? 0 : 90) : d;
            }
        double deg = (v[0][0] * (1 - fh) + v[0][1] * fh) * (1 - fz) + (v[1][0] * (1 - fh) + v[1][1] * fh) * fz;
        *(e ? hi : lo) = deg * M_PI / 180;
    }
}

/* The band at a turn from the game's heading: within 22.5 degrees of it the band widens to take
 * in the game's own pitch, past the camera's range too, so the room's own view always passes. 0
 * when the room refuses it (the band is narrower than BAND_MIN). */
#define BAND_MIN (10.0 * M_PI / 180)
static int turnBand(double gHeading, double gPitch, double turn, double zoom, double* lo, double* hi) {
    roomBand(gHeading + turn, zoom, lo, hi);
    double relax = clampd(fabs(turn) / (M_PI / 8), 0, 1);
    double elo = *lo < gPitch ? *lo : gPitch, ehi = *hi > gPitch ? *hi : gPitch;
    *lo = clampd(elo + (*lo - elo) * relax, fmin(PITCH_MIN, gPitch), PITCH_MAX);
    *hi = clampd(ehi + (*hi - ehi) * relax, PITCH_MIN, fmax(PITCH_MAX, gPitch));
    return *hi - *lo >= BAND_MIN;
}

/* The scenery fade (phase 2b) runs while the free camera shows a view of its own (turned,
 * tilted or zoomed away from the game's: the game's own framing stays as it drew it); never in
 * a sweep (it would change what the sweep measures); XG_FREECAM_FADE=0 turns it off (A/B). */
int pcFreeCameraActive(void) {
    static int fade = -1;
    if (fade < 0) fade = envFlagOr("XG_FREECAM_FADE", 1);
    return !look.active && fade && !sw.on && fc.blend > 0 &&
           (fabs(fc.turn) > 0.03 || fabs(fc.pitch - fc.gamePitch) > 0.03 || fabs(fc.zoom - 1) > 0.02) &&
           pcFreeCameraWallTransparency();
}

void pcFieldCamera(VECTOR* eye, VECTOR* at) {
    if (!pcFreeCameraEnabled()) {
        fc.blend = 0;
        fc.recentring = fc.waitNeutral = fc.vblank = 0;
        fc.motion = (CameraMotion){0};
        return;
    }
    uint32_t now = hwVSyncCount();
    uint32_t elapsed = now - fc.vblank;
    int ticks = fc.vblank && elapsed < 30 ? (int)elapsed : 1;
    double dt = ticks / 60.0;
    if (elapsed >= 30 || fc.motionField != fieldMapNumber) fc.motion = (CameraMotion){0};
    fc.motionField = fieldMapNumber;
    fc.vblank = now;

    /* the game's own view of this frame */
    double gx = (double)eye->vx - at->vx, gy = (double)eye->vy - at->vy, gz = (double)eye->vz - at->vz;
    double gdist = sqrt(gx * gx + gy * gy + gz * gz);
    if (gdist <= 0) { fc.motion = (CameraMotion){0}; return; }
    double gHeading = atan2(gz, gx), gPitch = atan2(-gy, sqrt(gx * gx + gz * gz));
    fc.pitch += gPitch - fc.gamePitch;   /* the room tilted its own camera: the player's tilt stays on top of it */
    fc.gamePitch = gPitch;

    double sh, sp, sz; int chars;
    int posed = sweepPose(now, &sh, &sp, &sz, &chars);
    if (sw.on) {
        fc.motion = (CameraMotion){0};
        op9DVar1.m18_backgroundClearColor[0] = 255; op9DVar1.m18_backgroundClearColor[1] = 0;
        op9DVar1.m18_backgroundClearColor[2] = 255;
        if (posed || sw.hid) { renderCharsDisabled = posed && !chars; sw.hid = renderCharsDisabled; }
        if (!pcPhotoDrawing())
            fprintf(stderr, "freecam sweep: vb %u field %d posed %d heading %.1f pitch %.0f zoom %.2f chars %d free %d "
                            "at %d %d %d game %.1f %.1f dist %.0f\n", now, (int)fieldMapNumber, posed,
                    posed ? sh * 180 / M_PI : 0, posed ? sp * 180 / M_PI : 0, posed ? sz : 0, posed ? chars : 1,
                    playerCamera(), (int)(at->vx >> 16), (int)(at->vy >> 16), (int)(at->vz >> 16),
                    gHeading * 180 / M_PI, gPitch * 180 / M_PI, gdist / 65536);
        if (posed) {
            double dist = gdist * sz;
            eye->vx = at->vx + (int32_t)(dist * cos(sp) * cos(sh));
            eye->vy = at->vy + (int32_t)(-dist * sin(sp));
            eye->vz = at->vz + (int32_t)(dist * cos(sp) * sin(sh));
            fieldSceneState.m10E_cameraTan = (s16)(lround((sh + M_PI) * 2048 / M_PI) - 0x400);
            fieldSceneState.m10C_camera2Tan = fieldSceneState.m10E_cameraTan;
            return;
        }
    }

    float turn, tilt, zoom; int recenter;
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    if (look.active) { turn = tilt = zoom = 0; recenter = 0; }
    cameraResetInput(&fc.waitNeutral, recenter, &turn, &tilt, &zoom);
    if (recenter) fc.recentring = 1;
    int free = playerCamera();
    if (look.active || !free || recenter || fc.blend <= 0) fc.motion = (CameraMotion){0};
    if (fc.blend <= 0) {   /* the game's camera: the free one waits where it is */
        fc.turn = fc.forced ? fc.startTurn * M_PI / 180 : 0;
        fc.pitch = fc.forced && fc.startPitch ? fc.startPitch * M_PI / 180 : gPitch;
        fc.zoom = fc.forced ? fc.startZoom : 1;
    }
    if (free) {
        cameraSmoothAxes(&fc.motion, ticks, &turn, &tilt, &zoom, fc.easeTurn);
        if (turn || tilt || zoom) fc.recentring = 0;
        if (fc.recentring) {   /* back to the game's view, eased */
            double k = 1 - exp(-dt * 8);
            fc.turn -= fc.turn * k; fc.pitch += (gPitch - fc.pitch) * k; fc.zoom += (1 - fc.zoom) * k;
            if (fabs(fc.turn) < 0.002 && fabs(gPitch - fc.pitch) < 0.002 && fabs(1 - fc.zoom) < 0.002) {
                fc.turn = 0; fc.pitch = gPitch; fc.zoom = 1;
                fc.recentring = 0;
            }
        }
        double was = fc.turn, lo, hi;
        int wasOpen = turnBand(gHeading, gPitch, was, fc.zoom, &lo, &hi);
        double wasWidth = hi - lo;
        fc.turn = wrap(fc.turn + turn * TURN_SPEED * dt);
        if (!turnBand(gHeading, gPitch, fc.turn, fc.zoom, &lo, &hi)) {
            if (!wasOpen && hi - lo > wasWidth) ;                               /* turning back out of a refused heading */
            else if (wasOpen || turn) {                                         /* the room refuses that heading */
                fc.turn = was;
                memset(fc.motion.turn, 0, sizeof fc.motion.turn);
            } else fc.turn -= fc.turn * (1 - exp(-dt * 8));                     /* L1/R1 turned the game into one */
        }
        fc.zoom = clampd(fc.zoom * exp(zoom * ZOOM_SPEED * dt), ZOOM_MIN, ZOOM_MAX);
        turnBand(gHeading, gPitch, fc.turn, fc.zoom, &lo, &hi);
        /* tilting stays inside the band; a band that moved (a turn, a zoom) draws the pitch in, eased */
        double tilted = fc.pitch + tilt * TILT_SPEED * dt;
        if ((tilt > 0 && tilted <= hi) || (tilt < 0 && tilted >= lo)) fc.pitch = tilted;
        else if (tilt > 0 && fc.pitch < hi) fc.pitch = hi;
        else if (tilt < 0 && fc.pitch > lo) fc.pitch = lo;
        double k = 1 - exp(-dt * 10);
        if (fc.pitch < lo) fc.pitch += (lo - fc.pitch) * k;
        if (fc.pitch > hi) fc.pitch += (hi - fc.pitch) * k;
    }
    fc.pitch = clampd(fc.pitch, fmin(PITCH_MIN, gPitch), fmax(PITCH_MAX, gPitch));
    fc.blend = clampd(fc.blend + (free ? dt : -dt) / BLEND_TIME, 0, 1);
    if (fc.blend <= 0) return;

    double dist = gdist * fc.zoom;
    double heading = gHeading + fc.turn;
    double fx = dist * cos(fc.pitch) * cos(heading), fz = dist * cos(fc.pitch) * sin(heading), fy = -dist * sin(fc.pitch);
    double b = fc.blend * fc.blend * (3 - 2 * fc.blend);   /* smoothstep */
    eye->vx = at->vx + (int32_t)(gx + (fx - gx) * b);
    eye->vy = at->vy + (int32_t)(gy + (fy - gy) * b);
    eye->vz = at->vz + (int32_t)(gz + (fz - gz) * b);
    static int walls = -1;
    if (walls < 0) walls = envFlag("XG_FREECAM_WALLS");
    if (walls) wallClip(at, eye, dt);
    static int trace = -1;
    if (trace < 0) trace = envFlag("XG_FREECAM_TRACE");
    if (trace && !pcPhotoDrawing()) {
        fprintf(stderr, "freecam trace: vb %u free %d blend %.3f turn %.2f pitch %.2f zoom %.3f clip %.2f game %.2f %.2f %.1f "
                        "eye %d %d %d at %d %d %d\n", now, free, fc.blend, fc.turn * 180 / M_PI, fc.pitch * 180 / M_PI, fc.zoom,
                fc.clip * 180 / M_PI, gHeading * 180 / M_PI, gPitch * 180 / M_PI, gdist / 65536, (int)(eye->vx >> 16),
                (int)(eye->vy >> 16), (int)(eye->vz >> 16), (int)(at->vx >> 16), (int)(at->vy >> 16), (int)(at->vz >> 16));
        fprintf(stderr, "freecam raw: vb %u eye %d %d %d at %d %d %d\n", now, (int)eye->vx, (int)eye->vy, (int)eye->vz,
                (int)at->vx, (int)at->vy, (int)at->vz);
    }
    /* the view's heading, as the game derives it from eye and target (ratan2 - 0x400). The
     * sprites' facing and the compass read m10E; walking (OP_UPDATE_CHARACTER) reads m10C, the
     * heading of the camera's target pair, which the game recomputes after movement each frame,
     * so both are written here and the pad's directions follow the view on screen */
    double h = atan2((double)at->vz - eye->vz, (double)at->vx - eye->vx);
    fieldSceneState.m10E_cameraTan = (s16)(lround(h * 2048 / M_PI) - 0x400);
    fieldSceneState.m10C_camera2Tan = fieldSceneState.m10E_cameraTan;
}

/* ---- the drawn view at full precision (xg-ugy.9) ------------------------------------------
 *
 * lookAtDivided (engine/src/field/f_80072140.c) builds the field's view from the eye and target
 * in whole world units (>> 16): a camera following the party about 2.3 units a frame is drawn
 * 2, 3, 2, 2, 3 units on, and the direction between the two whole points turns up to a
 * milliradian back and forth. At 60 Hz in an upscaled picture the room shook (user 
 * the free camera in Fei's house; the game's own camera does it too, zoomed in twice as much).
 * The same view from the 16.16 points: the direction exact to the matrix's 4.12 and the
 * translation in the view's own unit (a third of a world unit: lookAtDivided's eye * 3), and
 * the exact translation for the GTE's shadow positions (gtePrecisionViewOffset), so the
 * upscaled picture moves by the fraction too. The engine draws with it and decides with
 * lookAtDivided's (the off-screen verdicts, the dialogue's place), as the first-person look
 * does. */
static int unit3(const double v[3], double out[3]) {
    double n = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (n < 1e-9) return 0;
    for (int k = 0; k < 3; k++) out[k] = v[k] / n;
    return 1;
}
static void cross3(const double a[3], const double b[3], double out[3]) {
    double r[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    for (int k = 0; k < 3; k++) out[k] = r[k];
}
/* xg-jlq58: pcFieldCamAxis splits a native turn along a chord. Halfway
 * in a steady L1/R1 turn the camera therefore pulls in by 1-cos(pi/64)
 * and tilts down, then back out on the very next frame. Interpolate the
 * two radii instead. Compute the correction from the follow step alone
 * and apply it along the drawn heading, which may include a stick turn. */
void pcFieldDrawOrbit(VECTOR* eye, const VECTOR* at, double dx, double dz, int k, int n) {
    if (k <= 0 || k >= n || (dx == 0 && dz == 0)) return;
    int mode = fieldSceneState.mB4_cameraInterpolationMode;
    if (mode != 0 && mode != 2) return; /* scripted move */
    double x = (double)fieldSceneState.m0_cameraEye.vx - fieldSceneState.m10_cameraAt.vx;
    double z = (double)fieldSceneState.m0_cameraEye.vz - fieldSceneState.m10_cameraAt.vz;
    double radius = hypot(x, z);
    if (hypot(dx, dz) > radius / 4) return; /* a cut or a near-vertical view */
    double f = (double)k / n;
    double r0 = hypot(x - f * dx, z - f * dz);
    double r1 = hypot(x + (1 - f) * dx, z + (1 - f) * dz);
    double scale = ((1 - f) * r0 + f * r1) / radius;
    double ex = at->vx + ((double)eye->vx - at->vx) * scale;
    double ez = at->vz + ((double)eye->vz - at->vz) * scale;
    if (ex < INT32_MIN || ex > INT32_MAX || ez < INT32_MIN || ez > INT32_MAX) return;
    eye->vx = (s32)lround(ex);
    eye->vz = (s32)lround(ez);
}
static int fieldBasis(double rows[3][3], double d[3], double e[3], const VECTOR* eye, const VECTOR* at, const VECTOR* up) {
    const s32* pe = &eye->vx;
    const s32* pa = &at->vx;
    const s32* pu = &up->vx;
    double u[3], *x = rows[0], *y = rows[1], *z = rows[2];
    for (int k = 0; k < 3; k++) {
        d[k] = ((double)pa[k] - pe[k]) / 65536.0;
        u[k] = pu[k] >> 16;                    /* lookAtDivided's up, as it takes it */
        e[k] = pe[k] / 65536.0 * 3;
        if (fabs(e[k]) > 32767) return 0;      /* past lookAtDivided's 16-bit eye: the game's own */
    }
    /* rows right, up, forward: z the direction, x = up x z, y = z x x (lookAtDivided's order) */
    if (!unit3(d, z)) return 0;
    cross3(u, z, x);
    if (!unit3(x, x)) return 0;
    cross3(z, x, y);
    if (!unit3(y, y)) return 0;
    return 1;
}
int pcFieldLookAtPrecise(MATRIX* m, double exactT[3], const VECTOR* eye, const VECTOR* at, const VECTOR* up) {
    static int on = -1;
    if (on < 0) on = envFlagOr("XG_PRECISE_CAMERA", 1);
    double rows[3][3], d[3], e[3];
    if (!on || !fieldBasis(rows, d, e, eye, at, up)) return 0;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) m->m[r][c] = (s16)lround(rows[r][c] * 4096);
    for (int r = 0; r < 3; r++) {
        /* The 4.12 rotation's rounding error at the target moves the
         * centre by a pixel at 4K during a steady turn (xg-jlq58).
         * Cancel it in the precision offset alone. The integer matrix
         * stays as before, including the translation from the eye. */
        double t = 0, correction = 0;
        for (int c = 0; c < 3; c++) {
            double rotation = m->m[r][c] / 4096.0;
            t -= rotation * e[c];
            correction += (rows[r][c] - rotation) * d[c] * 3;
        }
        m->t[r] = (s32)lround(t);
        exactT[r] = t + correction;
    }
    return 1;
}

/* On the first approach to Citan's house the camera turns smoothly, but
 * distant points still move by uneven amounts. A point away from the view
 * centre sees the 4.12 rounding of the rotation, and composing each model
 * drops another fraction from its translation. Retain both for ordinary
 * field geometry. A rotated, scaled or otherwise special projection keeps
 * the camera's translation correction alone. */
int pcFieldObjectView(double view[3][4], const MATRIX* world, const VECTOR* eye, const VECTOR* at, const VECTOR* up) {
    double rows[3][3], d[3], e[3];
    if (!fieldBasis(rows, d, e, eye, at, up)) return 0;
    for (int r = 0; r < 3; r++) {
        double t = 0;
        view[r][3] = 0;
        for (int c = 0; c < 3; c++) {
            long q = lround(rows[r][c] * 4096);
            if (world->m[r][c] != 3 * q) return 0;
            t -= q * e[c] / 4096;
            view[r][c] = rows[r][c] * 3;
            view[r][3] -= rows[r][c] * e[c];
        }
        if (world->t[r] != lround(t)) return 0;
    }
    return 1;
}
void pcFieldObjectDelta(double delta[3][4], const double view[3][4], const MATRIX* object, const MATRIX* projected) {
    for (int r = 0; r < 3; r++) {
        /* gte_CompMatrix reads the low half of each translation as signed. */
        delta[r][3] = view[r][3] - projected->t[r];
        for (int k = 0; k < 3; k++) delta[r][3] += view[r][k] * (s16)object->t[k];
        for (int c = 0; c < 3; c++) {
            double m = -projected->m[r][c];
            for (int k = 0; k < 3; k++) m += view[r][k] * object->m[k][c];
            delta[r][c] = m / 4096;
        }
    }
}

/* ---- the world map (xg-ugy.5) -------------------------------------------------------------
 *
 * The same controls on the world map: the right stick turns (the world camera's own target
 * heading, which L1/R1 step and the game eases toward: walking follows it as it follows L1/R1),
 * tilts (pitch) and, with L2, zooms (distance). Recentre undoes just the turns the game took
 * from the stick. A scripted heading replaces those turns, L1/R1 add to them. Tilt and zoom
 * only change what is drawn: the camera task's eye and target and the ground's view matrix are
 * built from copies (pcWorldCameraPitch, pcWorldCameraDistance), the game's own angles and
 * distance stay as they are. */
#define WORLD_TILT_MIN (-0.30)   /* radians from the game's pitch: toward the horizon */
#define WORLD_TILT_MAX (0.45)    /* steeper */
#define WORLD_ZOOM_MIN 0.5
#define WORLD_ZOOM_MAX 1.8
static struct {
    CameraMotion motion;
    double tilt, zoom, turnRemainder;
    uint32_t vblank;
    int turn, yaw, recentring, waitNeutral, start, turnUsed;
} wc = {.zoom = 1, .start = 1}, heldWc;

static void stopMotion(void) {
    fc.motion = wc.motion = look.motion = (CameraMotion){0};
    wc.turnRemainder = 0;
}

void freecamHold(int put) {
    if (put) {
        fc = heldFc;
        look = heldLook;
        wc = heldWc;
        sw = heldSw;
    } else {
        stopMotion();
        heldFc = fc;
        heldLook = look;
        heldWc = wc;
        heldSw = sw;
    }
}

void pcWorldCameraResetHeading(void) {
    wc.yaw = wc.turn = wc.turnUsed = 0;
    wc.turnRemainder = 0;
    memset(wc.motion.turn, 0, sizeof wc.motion.turn);
}

void pcWorldCameraFrame(void) {
    float turn, tilt, zoom; int recenter;
    uint32_t now = hwVSyncCount();
    uint32_t elapsed = now - wc.vblank;
    int ticks = wc.vblank && elapsed < 30 ? (int)elapsed : 2;
    double dt = ticks / 60.0;
    wc.vblank = now;
    wc.turn = 0;
    /* The game takes turns only in the free-steering state. Discard a
     * turn it ignored, while tilt and zoom still belong to the view. */
    if (!wc.turnUsed) {
        memset(wc.motion.turn, 0, sizeof wc.motion.turn);
        wc.turnRemainder = 0;
    }
    wc.turnUsed = 0;
    if (wc.start) {   /* XG_WORLDCAM=tilt,zoom (tests): degrees from the game's pitch, distance factor */
        const char* e = envText("XG_WORLDCAM");
        double t = 0, z = 1;
        if (e && sscanf(e, "%lf,%lf", &t, &z) >= 1) {
            /* a field that is not finite takes its default; both held to the ranges here, as the
             * frames that return early (the first-person look) never reach the clamps below */
            if (!isfinite(t)) t = 0;
            if (!isfinite(z)) z = 1;
            wc.tilt = fmax(WORLD_TILT_MIN, fmin(WORLD_TILT_MAX, t * M_PI / 180));
            wc.zoom = fmax(WORLD_ZOOM_MIN, fmin(WORLD_ZOOM_MAX, z));
        }
        wc.start = 0;
    }
    if (look.active || elapsed >= 30) stopMotion();
    if (look.active) return;
    if (!pcFreeCameraEnabled()) {
        stopMotion();
        pcWorldCameraResetHeading();
        wc.tilt = 0; wc.zoom = 1; wc.recentring = wc.waitNeutral = 0; wc.vblank = 0;
        return;
    }
    padCameraInput(&turn, &tilt, &zoom, &recenter);
    cameraResetInput(&wc.waitNeutral, recenter, &turn, &tilt, &zoom);
    if (recenter) { stopMotion(); wc.recentring = 1; }
    cameraSmooth(&wc.motion, ticks, &turn, &tilt, &zoom);
    if (turn || tilt || zoom) wc.recentring = 0;
    if (wc.recentring) {
        double k = 1 - exp(-dt * 8);
        wc.tilt -= wc.tilt * k; wc.zoom += (1 - wc.zoom) * k;
        /* Take the shorter arc. The game accepts this step only in its
         * steering state, and eases its actual heading toward the target. */
        if (wc.yaw && ticks) {
            wc.turn = -(int)lround(wc.yaw * k);
            if (!wc.turn) wc.turn = wc.yaw > 0 ? -1 : 1;
        }
        if (fabs(wc.tilt) < 0.002 && fabs(1 - wc.zoom) < 0.002) {
            wc.tilt = 0; wc.zoom = 1;
            if (!wc.yaw) wc.recentring = 0;
        }
    }
    /* Carry fractions of a heading unit through a gesture. Rounding each
     * eased step separately can lose a slow stick or a quick tap. */
    if (turn) {
        double delta = turn * TURN_SPEED * dt * 4096 / (2 * M_PI) + wc.turnRemainder;
        wc.turn = (int)lround(delta);
        wc.turnRemainder = delta - wc.turn;
    } else if (ticks) wc.turnRemainder = 0;
    {
        double wantTilt = wc.tilt + tilt * TILT_SPEED * dt;
        wc.tilt = fmax(WORLD_TILT_MIN, fmin(WORLD_TILT_MAX, wantTilt));
        if (wc.tilt != wantTilt) memset(wc.motion.tilt, 0, sizeof wc.motion.tilt);
        double wantZoom = wc.zoom * exp(zoom * ZOOM_SPEED * dt);
        wc.zoom = fmax(WORLD_ZOOM_MIN, fmin(WORLD_ZOOM_MAX, wantZoom));
        if (wc.zoom != wantZoom) memset(wc.motion.zoom, 0, sizeof wc.motion.zoom);
    }
}

int pcWorldCameraTurn(void) {
    if (!wc.turnUsed) {
        wc.turnUsed = 1;
        wc.yaw += wc.turn;
        if (wc.yaw > 0x800) wc.yaw -= 0x1000;
        if (wc.yaw < -0x800) wc.yaw += 0x1000;
    }
    return wc.turn;
}

int pcWorldCameraActive(void) { return fabs(wc.tilt) > 1e-4 || fabs(wc.zoom - 1) > 1e-4; }

/* the world map's pitch grows toward the horizon: tilting up (steeper, as in fields) lowers it */
s16 pcWorldCameraPitch(s16 game) { return (s16)(game - lround(wc.tilt * 4096 / (2 * M_PI))); }

s32 pcWorldCameraDistance(s32 game) { return (s32)(game * wc.zoom); }

double pcWorldCameraPitchPrecise(double game) { return game - wc.tilt * (4096.0 / (2.0 * M_PI)); }

double pcWorldCameraDistancePrecise(double game) { return game * wc.zoom; }

/* Subpixel view-space translation offset for setupWorldmapMatrix1
 * (R = Rz(-roll) * Rx(-pitch) * Ry(-yaw), eye/at in world units).
 * When distUnits > 0 and the reconstructed orbit eye agrees with `eye` within
 * rounding tolerance, uses the exact double-precision orbit position. */
int pcWorldViewOffsetMode1(double viewOff[3], const MATRIX* m, double pitch, double yaw, double roll,
                           double distUnits, const double eye[3], const double at[3]) {
    if (!viewOff || !m || !eye || !at) return 0;
    const double k = 2.0 * M_PI / 4096.0;
    double e[3] = {eye[0], eye[1], eye[2]};
    if (distUnits > 0.0) {
        double px = pitch * k, py = yaw * k;
        double orbit[3] = {
            at[0] - distUnits * cos(px) * sin(py),
            at[1] + distUnits * sin(px),
            at[2] - distUnits * cos(px) * cos(py)
        };
        if (fabs(orbit[0] - e[0]) <= 2.5 && fabs(orbit[1] - e[1]) <= 2.5 && fabs(orbit[2] - e[2]) <= 2.5) {
            e[0] = orbit[0]; e[1] = orbit[1]; e[2] = orbit[2];
        }
    }
    double sx = sin(-pitch * k), cx = cos(-pitch * k);
    double sy = sin(-yaw * k), cy = cos(-yaw * k);
    double sz = sin(-roll * k), cz = cos(-roll * k);
    /* Rx(-pitch) * Ry(-yaw) */
    double rxry[3][3] = {
        { cy,          0.0,  sy },
        { sx * sy,      cx, -sx * cy },
        { -cx * sy,     sx,  cx * cy }
    };
    /* Rz(-roll) * (Rx * Ry) */
    double rows[3][3];
    for (int c = 0; c < 3; c++) {
        rows[0][c] = cz * rxry[0][c] - sz * rxry[1][c];
        rows[1][c] = sz * rxry[0][c] + cz * rxry[1][c];
        rows[2][c] = rxry[2][c];
    }
    double d[3] = {at[0] - e[0], at[1] - e[1], at[2] - e[2]};
    for (int r = 0; r < 3; r++) {
        double t = 0.0, correction = 0.0;
        for (int c = 0; c < 3; c++) {
            double rot = m->m[r][c] / 4096.0;
            t -= rot * e[c];
            correction += (rows[r][c] - rot) * d[c];
        }
        double delta = (t + correction) - (double)m->t[r];
        if (!isfinite(delta) || fabs(delta) > 64.0) return 0;
        viewOff[r] = delta;
    }
    return 1;
}

/* Subpixel view-space translation offset for setupWorldmapMatrix2
 * (z = norm(at - eye), x = norm(z x up), y = norm(z x x)). */
int pcWorldViewOffsetMode2(double viewOff[3], const MATRIX* m, const double eye[3], const double at[3],
                           const SVECTOR* up) {
    if (!viewOff || !m || !eye || !at || !up) return 0;
    double d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    double u[3] = {(double)up->vx, (double)up->vy, (double)up->vz};
    double rows[3][3];
    if (!unit3(d, rows[2])) return 0;
    cross3(rows[2], u, rows[0]);
    if (!unit3(rows[0], rows[0])) return 0;
    cross3(rows[2], rows[0], rows[1]);
    if (!unit3(rows[1], rows[1])) return 0;
    for (int r = 0; r < 3; r++) {
        double t = 0.0, correction = 0.0;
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
