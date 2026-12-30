/* A held world map frame. The camera tasks run as usual. Only the ground
 * task (or one of the flights' scene tasks) borrows a different view, after
 * the game's camera, the 60 Hz half step and first-person look are in. */
#include "worldmap/worldmap.h"
#include "pc_camera.h"
#include "pc_photo.h"
#include "../../system/engine.h"
#include "../photo_figure.h"

extern sWorldmapState* gWorldmapState;
extern sWorldmapModel* worldmapModels;
extern s16 worldmapNumModels;
extern s32 currentWorldmapMode, worldMapGearMode, initWorldMapVar0;
extern u16 worldmapWaypointShipModels[], worldmapFlyingShipModelBases[];
extern s32 worldmapTrackMarkIndex;
extern s32 worldmapMatrixMode, worldmapCameraVar0;
extern sWorldmapCameraState worldmapCameraVector;
extern SVECTOR worldmapRotation;
extern VECTOR worldmapRadarPosition3;
extern MATRIX worldmapMainMatrix2;

void computeWormapSpritePosition(VECTOR* delta);
void computeCameraVector(sWorldmapCameraState* cam, VECTOR* target, s32 distance, SVECTOR* angles);
void setupWorldmapMatrix1(SVECTOR* eye);
void setupWorldmapMatrix2(sWorldmapCameraState* cam);
void extractWorldmapEulerAngles(MATRIX* m, SVECTOR* angles);

/* Degrees above the horizon and multiples of the distance in play. Leave
 * room for fixed-point rounding in the two rotations and the shift. */
#define LOW 5.0
#define HIGH 85.0
#define NEAR_FACTOR 0.2
#define FAR_FACTOR 2.5
#define LAST_DEPTH (0xB00 - 8)
#define UNITS (4096.0 / 360)

static s32 nearest(double n) {
    return (s32)(n < 0 ? n - 0.5 : n + 0.5);
}

static s16 coordinate(double n) {
    return n < -32768 ? -32768 : n > 32767 ? 32767 : nearest(n);
}

static s32 span(s32 n) {
    return n < 0 ? -n : n;
}

/* Ry * Rx takes (0,0,-d) to (-sin(y) cos(x), sin(x), -cos(y) cos(x)) * d.
 * Increasing the eye's atan2(z,x) therefore decreases the map's Y angle. */
static s16 heading(s16 yaw) {
    return (yaw - nearest(photoView()->turn * UNITS)) & 0xFFF;
}

/* The map normally sets next frame's side just after drawing a figure.
 * On a redraw there is no next frame. Choose it now, while a change of
 * side can still put the picture on this frame's transfer list. */
void pcPhotoWorldSprites(void) {
    SVECTOR angles;
    s32 i;
    if (!pcPhotoDrawing()) return;
    /* The map's camera task has yet to set this frame's pitch and distance.
     * Only the turn is needed here. mapView narrows the range once it has
     * the actual camera and positions, including the 60 Hz half step. */
    if (worldmapMatrixMode == 0) photoRange(-180, 180, NEAR_FACTOR, FAR_FACTOR);
    if (engineThis() == ENGINE_ENHANCED) {
        photoAllow(1, 0, 0);
    } else {
        /* worldmapMode0_tasks[9] handles both shoulders in substate 0. */
        int step = currentWorldmapMode < 8 && !worldmapMatrixMode && !gWorldmapState->m0_entries[9].m20_subState;
        PhotoView v = {0};
        photoAllow(0, step, step);
        if (step) v.turn = 45 * nearest(photoView()->turn / 45);
        photoSetView(&v);
    }
    if (currentWorldmapMode >= 8) return;
    angles = worldmapRotation;
    if (pcFirstPersonActive()) pcFirstPersonWorldAngles(&angles);
    angles.vy = heading(angles.vy);
    for (i = 0; i < 64; i++) {
        sWorldmapStateEntry* e = &gWorldmapState->m0_entries[i];
        figureWait(e->m4C_sprite);
        if (!e->m4C_sprite || e->m24_hidden) continue;
        if (photoMoved()) setSpriteActorAngle(e->m4C_sprite, (e->m5C - angles.vy - 0x400) & 0xFFF);
        figureStand(e->m4C_sprite, i, 0);
    }
}

/* The first-person eye has no target. The pad camera of modes 8 and 11
 * swaps eye and target, then looks out from the old target. Give these
 * views a point straight ahead so a small turn starts at the eye. */
static s32 eyeLevel(void) {
    return pcFirstPersonActive() || currentWorldmapMode == 8 || currentWorldmapMode == 11;
}

static SVECTOR ahead(s32 distance) {
    const s16* forward = worldmapMainMatrix2.m[2];
    SVECTOR at = worldmapCameraVector.m0_eye;
    at.vx += nearest(distance * forward[0] / 4096.0);
    at.vy += nearest(distance * forward[1] / 4096.0);
    at.vz += nearest(distance * forward[2] / 4096.0);
    return at;
}

/* Measure the party behind the target along this view's forward axis.
 * The camera follows with a delay, and the last follower can be farther
 * away still. Leave the parked ship out when travelling on land. */
static s32 partyBehind(const SVECTOR* at) {
    const s16* z = worldmapMainMatrix2.m[2];
    s32 i, behind = 0;
    for (i = 1; i <= 7; i++) {
        const sWorldmapStateEntry* e = &gWorldmapState->m0_entries[i];
        VECTOR delta;
        s32 depth;
        if (e->m24_hidden || (i == 7 ? worldMapGearMode < 4 : !e->m4C_sprite)) continue;
        delta.vx = e->m28_position.vx - worldmapRadarPosition3.vx;
        delta.vz = e->m28_position.vz - worldmapRadarPosition3.vz;
        computeWormapSpritePosition(&delta);
        depth = (z[0] * ((delta.vx >> 12) - at->vx) + z[1] * ((e->m28_position.vy >> 12) - at->vy)
                 + z[2] * ((-delta.vz >> 12) - at->vz)) >> 12;
        if (depth > behind) behind = depth;
    }
    return behind;
}

/* Right and up are the first row and the negative second row of this
 * view, including the ship's bank. */
static s32 shift(const PhotoView* v, s32 distance, s32 axis) {
    const MATRIX* m = &worldmapMainMatrix2;
    return nearest(distance * (v->right * m->m[0][axis] - v->up * m->m[1][axis]) / 4096.0);
}

static void mapView(void) {
    sWorldmapCameraState* cam = &worldmapCameraVector;
    s32 first = eyeLevel();
    s32 pitch = worldmapRotation.vx;
    s32 distance = worldmapCameraVar0;
    s32 length;
    double elevation, low, high, far;
    const PhotoView* v;
    SVECTOR at;

    if (currentWorldmapMode < 8 && !first) {
        pitch = pcWorldCameraPitch(pitch);
        distance = pcWorldCameraDistance(distance);
    }
    length = distance >> 12;
    if (length <= 0) return;
    pitch = ((pitch + 0x800) & 0xFFF) - 0x800;
    elevation = -pitch / UNITS;
    /* A flight or the eye-level view can start outside these limits. */
    low = elevation < LOW ? 0 : LOW - elevation;
    high = elevation > HIGH ? 0 : HIGH - elevation;
    far = (double)LAST_DEPTH / length;
    if (far > FAR_FACTOR) far = FAR_FACTOR;
    if (far < 1) far = 1;
    photoRange(low, high, NEAR_FACTOR, far);
    if (!photoMoved()) return;
    v = photoView();
    at = first ? ahead(length) : cam->m8_target;
    worldmapRotation.vy = heading(worldmapRotation.vy);
    worldmapRotation.vx = pitch - nearest(v->tilt * UNITS);

    /* The new forward axis gives the depth allowance for this side. */
    setupWorldmapMatrix1(&cam->m0_eye);
    if (photoFree() && currentWorldmapMode < 8) {
        double limit = (double)(LAST_DEPTH - partyBehind(&at)) / length;
        if (limit < far) photoRange(low, high, NEAR_FACTOR, limit < NEAR_FACTOR ? NEAR_FACTOR : limit);
    }
    length = (s32)(length * v->distance);
    at.vx += shift(v, length, 0);
    at.vy += shift(v, length, 1);
    at.vz += shift(v, length, 2);
    computeCameraVector(cam, &worldmapRadarPosition3, length << 12, &worldmapRotation);
    cam->m0_eye.vx += at.vx;
    cam->m0_eye.vy += at.vy - cam->m8_target.vy;
    cam->m0_eye.vz += at.vz;
    cam->m8_target = at;
    setupWorldmapMatrix1(&cam->m0_eye);
}

static void flightView(void) {
    sWorldmapCameraState* cam = &worldmapCameraVector;
    SVECTOR* e = &cam->m0_eye;
    SVECTOR* a = &cam->m8_target;
    double eye[] = {e->vx, e->vy, e->vz}, at[] = {a->vx, a->vy, a->vz};
    double outEye[3], outAt[3];

    if (!photoLook(eye, at, outEye, outAt)) return;
    e->vx = coordinate(outEye[0]);
    e->vy = coordinate(outEye[1]);
    e->vz = coordinate(outEye[2]);
    a->vx = coordinate(outAt[0]);
    a->vy = coordinate(outAt[1]);
    a->vz = coordinate(outAt[2]);
    setupWorldmapMatrix2(cam);
    extractWorldmapEulerAngles(&worldmapMainMatrix2, &worldmapRotation);
}

/* Only remember things the game had actually shown. The model numbers
 * are placements in each map's own table, as used by its vehicle tasks. */
static void hideModels(PcPhotoWorld* saved, s32 start, s32 count) {
    s32 i;
    for (i = start; i < start + count && i < worldmapNumModels && i < 128; i++) {
        if (i >= 0 && !worldmapModels[i].m0_hidden) {
            saved->models[i / 64] |= 1ULL << (i % 64);
            worldmapModels[i].m0_hidden = 1;
        }
    }
}

static void hidePeople(PcPhotoWorld* saved) {
    s32 i, all = photoHide() == PHOTO_HIDE_ALL;
    if (!photoHide()) return;

    /* The walking map's sprite tasks are 1..3 on foot and 4..6 in Gears.
     * Markers and clouds are billboards and particles, never these actors.
     * The only track marks are the party's shadows, including the ship's. */
    for (i = 0; i < 64; i++) {
        sWorldmapStateEntry* e = &gWorldmapState->m0_entries[i];
        s32 party = currentWorldmapMode < 8 && i >= 1 && i <= 7;
        if (!all && !party) continue;
        if ((e->m4C_sprite || (party && i == 7)) && !e->m24_hidden) {
            saved->figures |= 1ULL << i;
            e->m24_hidden = 1;
        }
    }
    if (currentWorldmapMode < 8) {
        worldmapTrackMarkIndex = 0;
        hideModels(saved, 0, 4);
        if (all && initWorldMapVar0 >= 3 && initWorldMapVar0 <= 7) {
            hideModels(saved, worldmapWaypointShipModels[initWorldMapVar0] - 4, 5);
            hideModels(saved, worldmapFlyingShipModelBases[initWorldMapVar0], 14);
        }
    } else {
        switch (currentWorldmapMode) {
        case 8: case 11: case 14: case 17: case 18:
            hideModels(saved, 0, 4); /* Yggdrasil and its submodels */
            if (all && currentWorldmapMode == 17) hideModels(saved, 47, 5);
            break;
        case 9: case 10:
            hideModels(saved, 16, 1); /* Yggdrasil on the ground */
            if (all) hideModels(saved, 0, 14); /* airship, without the rings */
            break;
        case 12:
            if (all) hideModels(saved, 0, 17); /* six ships and the airship */
            break;
        }
    }
}

void pcPhotoWorldBegin(PcPhotoWorld* saved) {
    if (!pcPhotoDrawing()) return;
    saved->rotation = worldmapRotation;
    saved->eye = worldmapCameraVector.m0_eye;
    saved->target = worldmapCameraVector.m8_target;
    saved->up = worldmapCameraVector.m10_up;
    saved->matrix = worldmapMainMatrix2;
    saved->figures = saved->models[0] = saved->models[1] = 0;
    /* Between upload and the ground task a party task can show a hidden
     * walker or change its facing. Keep the uploaded drawing if another
     * one is already waiting. The map turns and steps again after drawing. */
    if (currentWorldmapMode < 8) {
        s32 i;
        for (i = 0; i < 64; i++) {
            const sWorldmapStateEntry* e = &gWorldmapState->m0_entries[i];
            const SpriteActorCore* sprite = e->m4C_sprite;
            if (!e->m24_hidden && figurePoses(sprite) && !sprite->m40_draw.bits.x11) figureFrame(sprite, i, 0);
        }
    }
    figuresBegin(216);
    if (worldmapMatrixMode == 0) mapView();
    else flightView();
    hidePeople(saved);
}

int pcPhotoWorldFocus(void) {
    const MATRIX* m = &worldmapMainMatrix2;
    SVECTOR at = worldmapCameraVector.m8_target;
    s32 depth;
    if (eyeLevel() && !photoMoved()) at = ahead(worldmapCameraVar0 >> 12);
    depth = ((m->m[2][0] * at.vx + m->m[2][1] * at.vy + m->m[2][2] * at.vz) >> 12) + m->t[2];
    return depth > 0 ? depth : 1;
}

/* First person hides the figure or ship the eye sits inside. In a photo,
 * show it once the camera moves outside it (and hide any party figure the
 * photo eye moves inside). */
int pcPhotoWorldFirstPersonHide(s32 index) {
    if (!pcFirstPersonActive() || !pcPhotoDrawing()) return 0;
    if (index == 7 ? worldMapGearMode < 4 : worldMapGearMode >= 4 || index < 1 || index > 6) return 0;
    const VECTOR* pos = &gWorldmapState->m0_entries[index].m28_position;
    VECTOR delta = {pos->vx - worldmapRadarPosition3.vx, 0, pos->vz - worldmapRadarPosition3.vz};
    computeWormapSpritePosition(&delta);
    s32 radius = index == 7 ? 80 : 32;
    s32 height = index < 4 ? 48 : 112;
    s32 dx = worldmapCameraVector.m0_eye.vx - (delta.vx >> 12);
    s32 dy = (pos->vy >> 12) - worldmapCameraVector.m0_eye.vy;
    s32 dz = worldmapCameraVector.m0_eye.vz + (delta.vz >> 12);
    if (span(dx) > radius || span(dz) > radius) return 0;
    return !photoMoved() || (dy >= -32 && dy <= height + 32);
}

void pcPhotoWorldEnd(const PcPhotoWorld* saved) {
    s32 i;
    if (!pcPhotoDrawing()) return;
    for (i = 0; i < 64 && currentWorldmapMode < 8; i++) {
        const SpriteActorCore* sprite = gWorldmapState->m0_entries[i].m4C_sprite;
        if (figureDrawn(sprite)) figureShown(sprite, i, 0);
    }
    worldmapRotation = saved->rotation;
    worldmapCameraVector.m0_eye = saved->eye;
    worldmapCameraVector.m8_target = saved->target;
    worldmapCameraVector.m10_up = saved->up;
    worldmapMainMatrix2 = saved->matrix;
    for (i = 0; i < 64; i++)
        if (saved->figures & (1ULL << i)) gWorldmapState->m0_entries[i].m24_hidden = 0;
    for (i = 0; i < worldmapNumModels && i < 128; i++)
        if (saved->models[i / 64] & (1ULL << (i % 64))) worldmapModels[i].m0_hidden = 0;
}
