/* A synthetic map, with the real world camera transforms and the real
 * drawing guard. photoholdtest exercises the parks on either side. */
#include <math.h>
#include <string.h>
#include "system/photo.c" /* put the frame in DRAWING, SHOWING or IDLE */
#include "system/engine.h"
#include "worldmap/worldmap.h"
#include "pc_camera.h"
#include "pc_wide.h"

static int checks, failures;
#include "test/check.h"

static sWorldmapState world;
static sWorldmapModel models[90];
static SpriteActorCore actors[8];
static int engine, first, tilt, zoom, sides;
sWorldmapState* gWorldmapState = &world;
sWorldmapModel* worldmapModels = models;
s16 worldmapNumModels = 90;
s32 worldmapSizeX = 16, worldmapSizeY = 16;
s32 currentWorldmapMode, worldMapGearMode, initWorldMapVar0;
u16 worldmapWaypointShipModels[10] = {[4] = 51}, worldmapFlyingShipModelBases[10] = {[4] = 52};
s32 worldmapTrackMarkIndex, worldmapCameraVar0, worldmapMatrixMode;
sWorldmapCameraState worldmapCameraVector;
SVECTOR worldmapRotation;
VECTOR worldmapRadarPosition3;
MATRIX worldmapMainMatrix2, worldMapIdentityMatrix = {{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}};
_Alignas(16) unsigned char pcScratchpad[1024];
int pcWideView, pcVerticalCull;
Vec2s16 tpageLocationTable[8];
void computeCameraVector(sWorldmapCameraState*, VECTOR*, s32, SVECTOR*);
void setupWorldmapMatrix1(SVECTOR*);
void setupWorldmapMatrix2(sWorldmapCameraState*);

int engineThis(void) { return engine; }
int pcFirstPersonActive(void) { return first; }
void pcFirstPersonWorldAngles(SVECTOR* a) { *a = worldmapRotation; }
s16 pcWorldCameraPitch(s16 pitch) { return pitch - tilt; }
s32 pcWorldCameraDistance(s32 distance) { return distance * zoom / 10; }
void setSpriteActorAngle(SpriteActorCore* actor, s16 angle) {
    actor->m80_angle = angle;
    sides++;
}

void setSpriteActorStaticFrame(SpriteActorCore* actor, s32 frame, s32 flipX, s32 x4) {
    actor->m34_currentSpriteFrame = (s16)frame;
    actor->m3C_x3_flipX = flipX;
}

static sWorldmapCameraState camera;
static SVECTOR rotation;
static MATRIX matrix;
static PcPhotoWorld saved;

static void remember(void) {
    camera = worldmapCameraVector;
    rotation = worldmapRotation;
    matrix = worldmapMainMatrix2;
}
static void unchanged(void) {
    EXPECT(!memcmp(&camera, &worldmapCameraVector, sizeof camera));
    EXPECT(!memcmp(&rotation, &worldmapRotation, sizeof rotation));
    EXPECT(!memcmp(&matrix, &worldmapMainMatrix2, sizeof matrix));
}
static void start(PhotoView v) {
    photoSetView(&v);
    sides = 0;
    pcPhotoWorldSprites();
    pcPhotoWorldBegin(&saved);
}
static void finish(void) {
    pcPhotoWorldEnd(&saved);
    unchanged();
}

static void travel(int leader) {
    photoWishes(0);
    memset(&world, 0, sizeof world);
    memset(models, 0, sizeof models);
    engine = ENGINE_ENHANCED;
    first = tilt = worldmapMatrixMode = 0;
    zoom = 10;
    currentWorldmapMode = 1;
    initWorldMapVar0 = 4;
    worldMapGearMode = leader == 7 ? 7 : leader == 4 ? 2 : 1;
    worldmapCameraVar0 = 0x550000;
    worldmapRotation = (SVECTOR){-0x180, 0x120, leader == 7 ? 0x50 : 0};
    worldmapRadarPosition3 = (VECTOR){0x40000, -0x20000, 0x40000};
    for (int i = 1; i <= 7; i++) {
        sWorldmapStateEntry* e = &world.m0_entries[i];
        e->m24_hidden = i < leader || i >= leader + 3;
        e->m28_position = worldmapRadarPosition3;
        e->m5C = 0x100 * i;
        if (i != 7) e->m4C_sprite = &actors[i];
        actors[i].m80_angle = (e->m5C - worldmapRotation.vy - 0x400) & 0xFFF;
    }
    computeCameraVector(&worldmapCameraVector, &worldmapRadarPosition3, worldmapCameraVar0, &worldmapRotation);
    setupWorldmapMatrix1(&worldmapCameraVector.m0_eye);
    remember();
}

/* The camera turns around the origin, and the actor presents the opposite
 * side before a sprite is uploaded. The ship itself is a model. */
static void turns(int leader) {
    travel(leader);
    start((PhotoView){0});
    unchanged();
    EXPECT(photoFree() && !sides);
    finish();
    start((PhotoView){.turn = 180});
    EXPECT(sides == (leader == 7 ? 0 : 3));
    EXPECT(worldmapRotation.vy == (rotation.vy ^ 0x800));
    EXPECT(abs(worldmapCameraVector.m0_eye.vx + camera.m0_eye.vx) <= 2);
    EXPECT(abs(worldmapCameraVector.m0_eye.vz + camera.m0_eye.vz) <= 2);
    for (int i = leader; i < leader + 3 && i < 7; i++) {
        int old = (world.m0_entries[i].m5C - rotation.vy - 0x400) & 0xFFF;
        EXPECT(actors[i].m80_angle == (old ^ 0x800));
    }
    finish();
    start((PhotoView){.turn = 90});
    EXPECT(abs(worldmapCameraVector.m0_eye.vx + camera.m0_eye.vz) <= 2);
    EXPECT(abs(worldmapCameraVector.m0_eye.vz - camera.m0_eye.vx) <= 2);
    finish();
}

static int project(int row, int x, int y, int z) {
    const s16* r = worldmapMainMatrix2.m[row];
    return ((r[0] * x + r[1] * y + r[2] * z) >> 12) + worldmapMainMatrix2.t[row];
}

static void limits(int leader) {
    travel(leader);
    /* Last follower across the wrap, or the ship a little farther down. */
    sWorldmapStateEntry* last = &world.m0_entries[leader == 7 ? 7 : leader + 2];
    last->m28_position.vx += (32768 - 160) * 4096;
    last->m28_position.vy += 48 * 4096;
    last->m28_position.vz += 80 * 4096;
    for (int turn = -180; turn < 180; turn += 45) {
        for (int pitch = -45; pitch <= 75; pitch++) {
            photoWishes(0);
            start((PhotoView){turn, pitch, 10, .5, -.5});
            int focus = pcPhotoWorldFocus();
            EXPECT(focus > 2400 && focus < 0xB00);
            EXPECT(project(2, -160, 16, -80) < 0xB00);
            EXPECT(project(2, 0, -32, 0) < 0xB00);
            EXPECT(abs(project(0, 0, -32, 0) + focus / 2) <= 5);
            EXPECT(abs(project(1, 0, -32, 0) + focus / 2) <= 5);
            EXPECT(worldmapRotation.vx <= -56 && worldmapRotation.vx >= -968);
            finish();
        }
    }
    start((PhotoView){.distance = .01});
    EXPECT(photoView()->distance == .2 && abs(pcPhotoWorldFocus() - 272) <= 3);
    finish();

    /* Near the limit already, turning a trailing figure into the distance
     * can require coming closer than the free camera's current zoom. */
    zoom = 18;
    last->m28_position.vx = worldmapRadarPosition3.vx;
    last->m28_position.vz = worldmapRadarPosition3.vz - 600 * 4096;
    photoWishes(0);
    start((PhotoView){.turn = 0x120 * 360.0 / 4096, .tilt = -45, .distance = 2.5});
    EXPECT(photoView()->distance < 1 && project(2, 0, 16, 600) < 0xB00);
    finish();
}

static void original(void) {
    travel(1);
    engine = ENGINE_ORIGINAL;
    start((PhotoView){48, 20, .2, .3, .1});
    EXPECT(!photoFree() && photoStepAllowed(-1) && photoStepAllowed(1));
    EXPECT(photoView()->turn == 45 && !photoView()->tilt && photoView()->distance == 1);
    EXPECT(!photoView()->right && !photoView()->up);
    EXPECT(worldmapRotation.vy == ((rotation.vy - 0x200) & 0xFFF));
    finish();
    for (int state = 1; state <= 16; state++) {
        world.m0_entries[9].m20_subState = state;
        start((PhotoView){.turn = -45});
        EXPECT(!photoCanTurn() && !photoMoved() && !sides);
        unchanged();
        finish();
    }
    world.m0_entries[9].m20_subState = 0;
    for (currentWorldmapMode = 8; currentWorldmapMode <= 18; currentWorldmapMode++) {
        start((PhotoView){.turn = 45});
        EXPECT(!photoCanTurn() && !photoMoved());
        unchanged();
        finish();
    }
}

static void flights(void) {
    travel(7);
    currentWorldmapMode = 9;
    worldmapMatrixMode = 1;
    worldmapCameraVector = (sWorldmapCameraState){{700, -80, 30}, {100, -80, 30}, {0, -4096, 0}};
    setupWorldmapMatrix2(&worldmapCameraVector);
    remember();
    for (engine = ENGINE_ORIGINAL; engine <= ENGINE_ENHANCED; engine++) {
        start((PhotoView){0});
        unchanged();
        finish();
        start((PhotoView){90, 0, 2, .25, .1});
        if (engine == ENGINE_ORIGINAL) {
            EXPECT(!photoCanTurn() && !photoMoved());
            unchanged();
        } else {
            EXPECT(photoFree());
            EXPECT(worldmapCameraVector.m0_eye.vz == 1230);
            EXPECT(worldmapCameraVector.m8_target.vx == -200 && worldmapCameraVector.m8_target.vy == -200);
            EXPECT(abs(pcPhotoWorldFocus() - 1200) <= 8);
        }
        finish();
    }
}

static void otherViews(void) {
    travel(1);
    tilt = 80;
    zoom = 15;
    worldmapRotation.vx -= tilt;
    computeCameraVector(&worldmapCameraVector, &worldmapRadarPosition3, pcWorldCameraDistance(worldmapCameraVar0), &worldmapRotation);
    setupWorldmapMatrix1(&worldmapCameraVector.m0_eye);
    worldmapRotation.vx += tilt;
    remember();
    start((PhotoView){0});
    unchanged();
    finish();
    start((PhotoView){.turn = -30});
    EXPECT(worldmapRotation.vx == rotation.vx - tilt);
    EXPECT(abs(pcPhotoWorldFocus() - 2040) <= 4);
    finish();

    first = 1;
    worldmapRotation = (SVECTOR){0, 0x400, 0};
    worldmapCameraVector.m0_eye = (SVECTOR){32, -80, 12};
    setupWorldmapMatrix1(&worldmapCameraVector.m0_eye);
    remember();
    start((PhotoView){0});
    unchanged();
    EXPECT(pcPhotoWorldFocus() == 1360);
    finish();
    start((PhotoView){.turn = 90});
    EXPECT(worldmapCameraVector.m8_target.vx == 1392 && worldmapCameraVector.m8_target.vy == -80);
    EXPECT(worldmapCameraVector.m0_eye.vz == 12 - 1360 && worldmapRotation.vx == 0);
    finish();

    first = 0;
    currentWorldmapMode = 8;
    worldmapRotation.vx = -0x80;
    setupWorldmapMatrix1(&worldmapCameraVector.m0_eye);
    remember();
    start((PhotoView){.turn = 360.0 / 4096});
    EXPECT(abs(worldmapCameraVector.m0_eye.vx - camera.m0_eye.vx) < 4);
    EXPECT(abs(worldmapCameraVector.m0_eye.vy - camera.m0_eye.vy) < 4);
    EXPECT(abs(worldmapCameraVector.m0_eye.vz - camera.m0_eye.vz) < 4);
    finish();
}

static void hide(int leader) {
    travel(leader);
    models[2].m0_hidden = 1;
    world.m0_entries[63].m4C_sprite = &actors[0];
    for (int who = PHOTO_HIDE_PARTY; who <= PHOTO_HIDE_ALL; who++) {
        worldmapTrackMarkIndex = 3;
        photoSetHide(who);
        start((PhotoView){0});
        for (int i = 1; i <= 7; i++) EXPECT(world.m0_entries[i].m24_hidden);
        EXPECT(!world.m0_entries[9].m24_hidden && !worldmapTrackMarkIndex);
        EXPECT(world.m0_entries[63].m24_hidden == (who == PHOTO_HIDE_ALL));
        for (int i = 0; i < worldmapNumModels; i++)
            EXPECT(models[i].m0_hidden == (i < 4 || (who == PHOTO_HIDE_ALL && i >= 47 && i <= 65)));
        finish();
        EXPECT(!world.m0_entries[leader].m24_hidden && !world.m0_entries[63].m24_hidden);
        for (int i = 0; i < worldmapNumModels; i++) EXPECT(models[i].m0_hidden == (i == 2));
    }
}

static void hideFlights(void) {
    travel(7);
    for (int who = PHOTO_HIDE_PARTY; who <= PHOTO_HIDE_ALL; who++) {
        photoSetHide(who);
        int all = who == PHOTO_HIDE_ALL;
        currentWorldmapMode = 10;
        start((PhotoView){0});
        EXPECT(models[16].m0_hidden && models[0].m0_hidden == all && models[13].m0_hidden == all);
        EXPECT(!models[14].m0_hidden && !models[15].m0_hidden); /* rings */
        finish();
        currentWorldmapMode = 12;
        start((PhotoView){0});
        EXPECT(models[0].m0_hidden == all && models[16].m0_hidden == all);
        finish();
        currentWorldmapMode = 17;
        start((PhotoView){0});
        EXPECT(models[0].m0_hidden && models[3].m0_hidden && !models[4].m0_hidden);
        EXPECT(models[47].m0_hidden == all && models[51].m0_hidden == all);
        EXPECT(!models[46].m0_hidden && !models[52].m0_hidden);
        finish();
        for (int i = 0; i < worldmapNumModels; i++) EXPECT(!models[i].m0_hidden);
    }
}

/* The party's own drawings, in a row from right to left. */
static SpriteObject objects[8];
static int absent; /* the first person's eye is where this one stands */
static void dress(int leader) {
    static u16 pictures[1] = {30};
    static SpriteVramData vram;
    static SubSprite part = {.m2_offsetY = -40, .m7_height = 40};
    static u8 animation[8];
    vram.m0_spriteData = (uptr)pictures;
    travel(leader);
    for (int i = 1; i <= 6; i++) {
        objects[i] = (SpriteObject){.m30_subSprites = &part, .m3C_anchorX = 4,
            .mC_matrix = {.m = {[2] = {-4096}}, .t = {0, 0, 777}}}; /* from an earlier frame, in some other direction */
        actors[i] = (SpriteActorCore){.m80_angle = 100 * i, .m3C_x0_type = 1, .m20_object = &objects[i], .m24_vramData = &vram,
            .m48_defaultAnimationBundle = animation, .m58_startOfCurrentAnimation = animation, .mA8_x14 = 1};
        actors[i].m40_draw.bits.x2_subSpriteCount = 1;
    }
}

/* What the map's own task does between the two hooks. */
static void drawParty(void) {
    for (int i = 1; i <= 6; i++)
        if (!world.m0_entries[i].m24_hidden && i != absent && !pcPhotoWorldFirstPersonHide(i))
            objects[i].mC_matrix = (MATRIX){.m = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, .t = {304 - 100 * i, 350, 1000}};
}

static void figures(void) {
    SetGeomOffset(160, 108);
    SetGeomScreen(256);
    for (int leader = 1; leader <= 4; leader += 3) {
        dress(leader);
        start((PhotoView){0});
        drawParty();
        finish();
        EXPECT(photoFigures() == 3);
        for (int i = 0; i < 3 && i < photoFigures(); i++) {
            const PhotoFigure* f = photoFigure(i);
            EXPECT(f->id == leader + 2 - i && f->sides == 4 && f->poses == 30 && !f->gear);
            EXPECT(fabsf(f->feet.x - (160 + (300 - 100 * f->id) * .256f)) < .01f);
            EXPECT(fabsf(f->feet.y - (108 + 350 * .256f)) < .01f && fabsf(f->head.y - (108 + 310 * .256f)) < .01f);
        }
        dress(leader);
        photoSetHide(PHOTO_HIDE_PARTY);
        start((PhotoView){0});
        drawParty();
        finish();
        EXPECT(!photoFigures());
        dress(leader);
        absent = leader;
        start((PhotoView){0});
        drawParty();
        finish();
        EXPECT(photoFigures() == 2 && photoFigure(0)->id == leader + 2 && photoFigure(1)->id == leader + 1);
        absent = 0;
    }
    /* Nobody stands beside a ship, nor in a flight's scenes. */
    dress(1);
    start((PhotoView){0});
    drawParty();
    finish();
    EXPECT(photoFigures() == 3);
    dress(7);
    start((PhotoView){0});
    drawParty();
    finish();
    EXPECT(!photoFigures());
    dress(1);
    currentWorldmapMode = 9;
    start((PhotoView){0});
    drawParty();
    finish();
    EXPECT(!photoFigures());
}

static void wishes(void) {
    static const int phases[] = {IDLE, SHOWING, DRAWING};
    for (int p = 0; p < 3; p++) {
        int drawn = phases[p] == DRAWING;
        for (int turn = 0; turn <= 90; turn += 90) {
            phase = phases[p];
            dress(1);
            photoSetPose(1, (PhotoPose){.turn = 3});
            photoSetPose(2, (PhotoPose){.pose = 17, .mirrored = 1});
            photoSetPose(4, (PhotoPose){.turn = 1}); /* on foot nobody sees a Gear */
            start((PhotoView){.turn = turn});
            drawParty();
            finish();
            EXPECT(photoFigures() == (drawn ? 3 : 0));
            for (int i = 1; i <= 4; i++) {
                /* The camera's turn comes first, then the figure's own. */
                int angle = drawn && turn && i < 4 ? (0x100 * i - (rotation.vy - 0x400) - 0x400) & 0xFFF : 100 * i;
                EXPECTF(actors[i].m80_angle == angle + (drawn && i == 1 ? 0x600 : 0), "%d: angle %x", i, actors[i].m80_angle);
                EXPECT(actors[i].m34_currentSpriteFrame == (drawn && i == 2 ? 17 : 0) && actors[i].m3C_x3_flipX == (drawn && i == 2));
            }
        }
    }
    phase = DRAWING;
}

static void firstPersonHide(void) {
    /* On foot: leader and overlapping follower are hidden at the eye, shown
     * once the photo camera moves outside, and a follower moved inside is hidden. */
    dress(1);
    first = 1;
    world.m0_entries[2].m28_position.vx += 16 << 12;
    world.m0_entries[3].m28_position.vx += 100 << 12;
    worldmapRotation = (SVECTOR){0, 0x400, 0};
    worldmapCameraVector.m0_eye = (SVECTOR){0, (worldmapRadarPosition3.vy >> 12) - 48, 0};
    setupWorldmapMatrix1(&worldmapCameraVector.m0_eye);
    remember();
    start((PhotoView){0});
    EXPECT(pcPhotoWorldFirstPersonHide(1) && pcPhotoWorldFirstPersonHide(2) && !pcPhotoWorldFirstPersonHide(3));
    drawParty();
    finish();
    EXPECT(photoFigures() == 1 && photoFigure(0)->id == 3);

    start((PhotoView){.distance = 2});
    EXPECT(!pcPhotoWorldFirstPersonHide(1) && !pcPhotoWorldFirstPersonHide(2) && !pcPhotoWorldFirstPersonHide(3));
    drawParty();
    finish();
    EXPECT(photoFigures() == 3);

    start((PhotoView){.distance = 1.01});
    EXPECT(pcPhotoWorldFirstPersonHide(1) && pcPhotoWorldFirstPersonHide(2) && !pcPhotoWorldFirstPersonHide(3));
    finish();

    start((PhotoView){.up = 0.1});
    EXPECT(!pcPhotoWorldFirstPersonHide(1));
    finish();

    start((PhotoView){.distance = 1260.0 / 1360.0});
    EXPECT(!pcPhotoWorldFirstPersonHide(1) && !pcPhotoWorldFirstPersonHide(2) && pcPhotoWorldFirstPersonHide(3));
    finish();

    /* In a Gear: hidden at the eye, visible when pulled back. */
    dress(4);
    first = 1;
    worldmapRotation = (SVECTOR){0, 0x400, 0};
    worldmapCameraVector.m0_eye = (SVECTOR){0, (worldmapRadarPosition3.vy >> 12) - 112, 0};
    setupWorldmapMatrix1(&worldmapCameraVector.m0_eye);
    remember();
    start((PhotoView){0});
    EXPECT(pcPhotoWorldFirstPersonHide(4) && !pcPhotoWorldFirstPersonHide(7));
    finish();
    start((PhotoView){.distance = 2});
    EXPECT(!pcPhotoWorldFirstPersonHide(4));
    finish();

    /* On Yggdrasil: hull hidden at the bridge, visible when pulled back. */
    travel(7);
    first = 1;
    worldmapRotation = (SVECTOR){0, 0x400, 0};
    worldmapCameraVector.m0_eye = (SVECTOR){0, (worldmapRadarPosition3.vy >> 12) - 112, 0};
    setupWorldmapMatrix1(&worldmapCameraVector.m0_eye);
    remember();
    start((PhotoView){0});
    EXPECT(pcPhotoWorldFirstPersonHide(7) && !pcPhotoWorldFirstPersonHide(1));
    finish();
    start((PhotoView){.distance = 1.02});
    EXPECT(pcPhotoWorldFirstPersonHide(7));
    finish();
    start((PhotoView){.distance = 1.1});
    EXPECT(!pcPhotoWorldFirstPersonHide(7));
    finish();
    start((PhotoView){.distance = 2});
    EXPECT(!pcPhotoWorldFirstPersonHide(7));
    finish();

    /* Outside photo drawing or outside first person: never hides. */
    phase = IDLE;
    EXPECT(!pcPhotoWorldFirstPersonHide(7));
    phase = DRAWING;
    first = 0;
    EXPECT(!pcPhotoWorldFirstPersonHide(7));
}

static void outside(void) {
    travel(1);
    photoSetHide(PHOTO_HIDE_ALL);
    photoSetView(&(PhotoView){.turn = 180});
    for (int p = IDLE; p <= SHOWING; p++) {
        if (p == DRAWING) continue;
        phase = p;
        start(*photoView());
        EXPECT(!sides && !world.m0_entries[1].m24_hidden && !models[0].m0_hidden && !photoCanTurn());
        unchanged();
        finish();
    }
}

int main(void) {
    phase = DRAWING;
    for (int leader = 1; leader <= 7; leader += 3) {
        turns(leader);
        limits(leader);
        hide(leader);
    }
    original();
    flights();
    hideFlights();
    otherViews();
    figures();
    firstPersonHide();
    wishes();
    outside();
    printf("photoworldtest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
