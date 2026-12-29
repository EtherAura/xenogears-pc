/* Eight actors from a room, in a different order from the party slots,
 * the cameras that room allows in each engine, and who of a crowd shows in
 * the picture and stands as the player asked. */
#include <math.h>
#include <string.h>
#include "field/field.h"
#include "field_mecha/mecha.h"
#include "../chest.h"
#include "gte_pc.h"
#include "pc_camera.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "system/photo.h"
#include "test/check.h"

enum { LOCAL, LEADER, DOOR, THIRD, GEAR, SECOND, CHEST, VISITOR, ACTORS };
FieldBss_800AF880 fieldSceneState;
FieldBss_800B0080 OPX_80Params;
s32 fieldMapNumber, D_800ADB50;
u8 cameraDirectionToDollyBitmask[8] = { 8, 4, 2, 1, 128, 64, 32, 16 };
s32 g_totalActors = ACTORS;
s32 partyFieldActorIds[3] = { LEADER, SECOND, THIRD };
s32 partyGearActorIds[3] = { 0xFF, 0xFF, GEAR };

sLoadedMechas* loadedMechas[10];
FieldBss_800B2184 op9DVar1;
s32 disableMechaRendering;
int pcWideView, pcVerticalCull;
Vec2s16 tpageLocationTable[8];

static int checks, failures, spriteChest, chest = CHEST, drawing;

int pcPhotoDrawing(void) {
    return drawing;
}

/* The full list is checked in freecamtest. */
int pcFirstPersonFixedRoom(int field) {
    return field == 677;
}

/* The routine itself is checked in fieldchesttest. */
int pcFieldIsSpriteChest(int actor) {
    return spriteChest && actor == chest;
}

/* The projection: its middle in the picture, 512 away. */
u32 gteCfc2(int reg) {
    return reg == 24 ? 160 << 16 : reg == 25 ? 112 << 16 : 512;
}

s32 initMechaForBattleSub0(s32 index) {
    return 100 + index;
}

/* The routines themselves are checked in photoposetest. */
void setSpriteActorAngle(SpriteActorCore* actor, s16 angle) {
    actor->m80_angle = angle;
}
void setSpriteActorStaticFrame(SpriteActorCore* actor, s32 frame, s32 flipX, s32 x4) {
    actor->m34_currentSpriteFrame = (s16)frame;
    actor->m3C_x3_flipX = flipX;
    actor->m3C_x4 = x4;
}

static void room(int inPhoto, int who, unsigned expected) {
    sFieldEntity actors[ACTORS] = {0};
    const u16 flags[ACTORS] = { 0x1C0, 0x240, 0x80, 0x140, 0x440, 0x40, spriteChest ? 0x1C0 : 0x8000, 0x42 };
    for (int i = 0; i < ACTORS; i++) actors[i].m58_flags = flags[i];
    fieldSceneState.m290_actorArray = actors;
    drawing = inPhoto;
    photoSetHide(who);
    EXPECT(photoHide() == who);
    pcPhotoFieldHide();
    for (int i = 0; i < ACTORS; i++) {
        u16 want = flags[i] | ((expected & (1u << i)) ? 0x20 : 0);
        EXPECTF(actors[i].m58_flags == want, "drawing %d, hide %d, actor %d: got %x, expected %x",
                drawing, who, i, actors[i].m58_flags, want);
    }
}

static void view(int enhanced, PhotoView wish, int moved, int left, int right, int free) {
    VECTOR eye = { 1100, -200, 300 }, at = { 100, 0, 300 };
    photoSetView(&wish);
    EXPECT(pcPhotoFieldView(&eye, &at, enhanced) == moved);
    EXPECT(photoMoved() == moved);
    EXPECT(photoStepAllowed(-1) == left && photoStepAllowed(1) == right);
    EXPECT(photoFree() == free && photoCanTurn() == (left || right));
    if (!moved) {
        EXPECT(eye.vx == 1100 && eye.vy == -200 && eye.vz == 300);
        EXPECT(at.vx == 100 && at.vy == 0 && at.vz == 300);
    }
}

static void step(double turn, int steps, int left, int right) {
    VECTOR eye = { 1100, -200, 300 }, at = { 100, 0, 300 };
    double angle = steps * (3.14159265358979323846 / 4);
    /* Only the turn counts, even when a script asks for everything. */
    photoSetView(&(PhotoView){turn, 10, 2, .5, -.5});
    EXPECT(pcPhotoFieldView(&eye, &at, 0) == (steps != 0));
    EXPECT(!photoFree() && photoCanTurn() == (left || right));
    EXPECT(photoStepAllowed(-1) == left && photoStepAllowed(1) == right);
    EXPECT(photoView()->turn == 45 * steps && !photoView()->tilt && photoView()->distance == 1);
    EXPECT(!photoView()->right && !photoView()->up);
    EXPECT(at.vx == 100 && at.vy == 0 && at.vz == 300);
    EXPECT(eye.vy == -200 && eye.vx == 100 + lround(1000 * cos(angle)) && eye.vz == 300 + lround(1000 * sin(angle)));
}

static void original(void) {
    fieldSceneState.m164_cameraRotationBetweenEyeAndAt.vy = 0x600;
    for (int i = 0; i <= 8; i++) step(i * 45, i > 4 ? i - 8 : i, 1, 1);
    step(-22.49, 0, 1, 1);
    step(-22.5, -1, 1, 1);
    step(22.5, 1, 1, 1);
    /* Heading 3. A negative turn goes to dolly 4. Stop the other
     * side two steps on. Neither path now reaches dolly 0. */
    fieldSceneState.m175_dollyStop = cameraDirectionToDollyBitmask[4] | cameraDirectionToDollyBitmask[1];
    step(0, 0, 0, 1);
    step(-45, 0, 0, 1);
    step(45, 1, 1, 0);
    step(135, 1, 1, 0);
    step(-135, 0, 0, 1);
    /* Going the long way round a single stop works. The stop itself
     * is still barred, and the starting view is always available. */
    fieldSceneState.m175_dollyStop = cameraDirectionToDollyBitmask[4];
    step(-135, -3, 1, 1);
    step(-90, -2, 1, 0);
    step(-45, 0, 0, 1);
    fieldSceneState.m175_dollyStop = cameraDirectionToDollyBitmask[3];
    step(45, 1, 1, 1);
    fieldSceneState.m175_dollyStop = 0xFF;
    step(90, 0, 0, 0);
    fieldSceneState.m175_dollyStop = 0;
    fieldSceneState.m174_dollySet = 0xFF;
    step(90, 0, 0, 0);
    fieldSceneState.m174_dollySet = 0;
    fieldSceneState.m158_op99Var7 = 0x8000;
    step(90, 0, 0, 0);
    fieldSceneState.m158_op99Var7 = 0;
    fieldSceneState.m176_cameraDollyVar0 = 3;
    step(90, 0, 0, 0);
    fieldSceneState.m176_cameraDollyVar0 = 0;
    fieldSceneState.mB4_cameraInterpolationMode = 2;
    step(90, 2, 1, 1);
    fieldSceneState.mB4_cameraInterpolationMode = 1;
    step(90, 0, 0, 0);
}

static void cameras(void) {
    VECTOR eye = { 1100, 0, 300 }, at = { 100, 0, 300 };
    PhotoView wish = {90, 0, 2, .25, .125};
    drawing = 1;
    original();
    /* Even in a scripted shot, Enhanced can start from the supplied
     * points and move both of them in the plane of the picture. */
    view(1, (PhotoView){0}, 0, 1, 1, 1);
    photoSetView(&wish);
    EXPECT(pcPhotoFieldView(&eye, &at, 1));
    EXPECT(at.vx == -400 && at.vy == -250 && at.vz == 300);
    EXPECT(eye.vx == -400 && eye.vy == -250 && eye.vz == 2300);
    fieldSceneState.mB4_cameraInterpolationMode = 0;
    for (int enhanced = 0; enhanced <= 1; enhanced++) {
        fieldMapNumber = 0x1000 | 677;
        view(enhanced, wish, 0, 0, 0, 0);
        fieldMapNumber = 5;
        view(enhanced, wish, 1, 1, 1, enhanced);
        OPX_80Params.m32_OPX_82Param4 = 1;
        OPX_80Params.m0_OPX_80Params[2] = 320;
        OPX_80Params.m0_OPX_80Params[3] = 224;
        view(enhanced, wish, 0, 0, 0, 0);
        OPX_80Params.m0_OPX_80Params[3] = 223;
        view(enhanced, wish, 1, 1, 1, enhanced);
        OPX_80Params.m0_OPX_80Params[3] = 224;
        D_800ADB50 = 1;
        view(enhanced, wish, 1, 1, 1, enhanced);
        D_800ADB50 = 0;
        OPX_80Params.m32_OPX_82Param4 = 0;
    }
}

/* A crowd. RIGHT and LEFT are people in the picture, a Gear stands in the
 * middle and another at the left edge. */
enum { RIGHT, AWAY, MIDDLE_GEAR, LEFT, BEHIND, MARGIN, HIDDEN_GEAR, EFFECT, BOX, DOORWAY, SECRET, EMPTY, LEFT_GEAR, BELOW, CROWD };
static struct {
    sFieldEntity actors[CROWD];
    sFieldScriptEntity scripts[CROWD];
    SpriteActorCore sprites[CROWD];
    SpriteObject objects[CROWD];
    SubSprite parts[2];
    sLoadedMechas gears[6];
    sMechaBone roots[6];
    sLoadedMechas_114 cape;
    sMechaClothVertex cloth[2];
    sMechaClothVertex* chain;
    SVECTOR pinned;
    sLoadedMechas_110 trail;
} crowd;
static u16 pictures[1] = {30};
static SpriteVramData vram;

static void gather(void) {
    static u8 animation[4];
    memset(&crowd, 0, sizeof crowd);
    vram.m0_spriteData = (uptr)pictures;
    crowd.parts[0] = (SubSprite){.m2_offsetY = -30, .m7_height = 30};
    crowd.parts[1] = (SubSprite){.m2_offsetY = -50, .m7_height = 20};
    for (int i = 0; i < CROWD; i++) {
        crowd.actors[i] = (sFieldEntity){.m58_flags = 0x40, .m4_pVramSpriteSheet = &crowd.sprites[i], .m4C_scriptEntity = &crowd.scripts[i]};
        crowd.objects[i] = (SpriteObject){.m30_subSprites = crowd.parts, .m3C_anchorX = 4, .m3D_anchorY = -20};
        /* From an earlier frame, in some other direction. */
        crowd.objects[i].mC_matrix = (MATRIX){.m = {[2] = {-4096}}, .t = {0, 0, 777}};
        crowd.sprites[i] = (SpriteActorCore){.m3C_x0_type = 1, .m20_object = &crowd.objects[i], .m24_vramData = &vram,
            .m48_defaultAnimationBundle = animation, .m58_startOfCurrentAnimation = animation, .mA8_x14 = i & 1 ? 1 : 2, .m80_angle = 100 + i};
        crowd.sprites[i].m40_draw.bits.x2_subSpriteCount = 2;
        crowd.sprites[i].m40_draw.bits.x8 = 1;
    }
    crowd.actors[AWAY].m58_flags = 0x60;
    crowd.actors[HIDDEN_GEAR].m58_flags = 0x60;
    crowd.actors[DOORWAY].m58_flags = 0x80;
    crowd.scripts[MIDDLE_GEAR].m4_flags = crowd.scripts[HIDDEN_GEAR].m4_flags = crowd.scripts[LEFT_GEAR].m4_flags = 0x2000;
    crowd.scripts[EFFECT].m4_flags = 0x1000000;
    crowd.scripts[SECRET].m4_flags = 0x2000000;
    crowd.sprites[EMPTY].m40_draw.bits.x2_subSpriteCount = 0;
    /* The three Gears in their actors' order. A part on the first, one on
     * that part which keeps its own direction, and one that flew off. */
    for (int i = 0; i < 6; i++) {
        crowd.roots[i].m54_rotationAngles.vy = 100 * i;
        crowd.gears[i] = (sLoadedMechas){.m4_bones = &crowd.roots[i], .m34_visible = i != 1, .m5C_attachMecha = 0xFF, .m4A_flags = 0x10};
        loadedMechas[i] = &crowd.gears[i];
    }
    crowd.gears[3].m5C_attachMecha = 0;
    crowd.gears[3].m5D_attachRotation = 2;
    crowd.gears[4].m5C_attachMecha = 3;
    crowd.gears[5].m4A_flags = 0x8010; /* from its file: means nothing */
    crowd.roots[2].mC_localMatrix.t[0] = -300;
    crowd.roots[0].m5C_translation[0] = 1000;
    crowd.roots[0].m5C_translation[2] = -2000;
    crowd.cloth[0].m4_position = (SVECTOR){1100, 5, -2000, 9};
    crowd.cloth[1].m4_position = (SVECTOR){1000, 6, -1950, 9};
    crowd.chain = crowd.cloth;
    crowd.cape = (sLoadedMechas_114){.m8_numVertices = 2, .m14_vertices = &crowd.pinned, .m1C_chains = &crowd.chain};
    crowd.gears[0].m10D_num114 = crowd.gears[0].m10C_num110 = 1;
    crowd.gears[0].m114_cloths = &crowd.cape;
    crowd.gears[0].m110_trails = &crowd.trail;
    op9DVar1.mE0_numMechas = 3;
    fieldSceneState.m290_actorArray = crowd.actors;
    fieldSceneState.m1E4_projectionMatrix = (MATRIX){.m = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, .t = {0, 0, 1000}};
    g_totalActors = CROWD;
}

/* What the room's own drawing leaves in the sprites that it draws. */
static void drawCrowd(void) {
    static const s16 at[CROWD][2] = {[RIGHT] = {200, 40}, [LEFT] = {-200, 40}, [MARGIN] = {700, 40}, [EFFECT] = {50, 40},
                                     [BOX] = {60, 40}, [SECRET] = {70, 40}, [EMPTY] = {80, 40}, [BELOW] = {100, 275}};
    for (int i = 0; i < CROWD; i++) {
        MATRIX* m = &crowd.objects[i].mC_matrix;
        if (!at[i][1]) continue;
        *m = (MATRIX){.m = {{0xC00, 0, 0}, {0, 0xC00, 0}, {0, 0, 0xC00}}, .t = {at[i][0], at[i][1], 1000}};
    }
}

static void photoCrowd(void) {
    pcPhotoFieldPose();
    drawCrowd();
    pcPhotoFieldGears();
    pcPhotoFieldShown();
}

static void listed(int count, const int* ids) {
    EXPECTF(photoFigures() == count, "%d figures, expected %d", photoFigures(), count);
    for (int i = 0; i < count; i++)
        EXPECTF(photoFigure(i) && photoFigure(i)->id == ids[i], "place %d: %d, expected %d", i,
                photoFigure(i) ? photoFigure(i)->id : -1, ids[i]);
}

static void placed(PhotoPoint p, double x, double y) {
    EXPECTF(fabs(p.x - x) < .01 && fabs(p.y - y) < .01, "%.3f,%.3f, expected %.3f,%.3f", p.x, p.y, x, y);
}

static void figures(void) {
    static const int all[] = {LEFT_GEAR, LEFT, MIDDLE_GEAR, RIGHT}, people[] = {LEFT, RIGHT},
                     wide[] = {LEFT_GEAR, LEFT, MIDDLE_GEAR, RIGHT, MARGIN}, tall[] = {LEFT_GEAR, LEFT, MIDDLE_GEAR, BELOW, RIGHT};
    const PhotoFigure* f;
    drawing = spriteChest = 1;
    chest = BOX;
    photoWishes(0);
    gather();
    photoCrowd();
    listed(4, all);
    /* The drawing's own middle, 4 to the side of its turning point and 20
     * under it, twice as large and then three quarters. The highest part
     * begins 50 above it. */
    f = photoFigure(3);
    EXPECT(f->poses == 30 && f->sides == 8 && !f->gear);
    placed(f->feet, 160 + (200 - 6) * .512, 112 + (40 + 30) * .512);
    placed(f->head, 160 + (200 - 6) * .512, 112 + (40 + 30 - 75) * .512);
    f = photoFigure(1);
    EXPECT(f->poses == 30 && f->sides == 4 && !f->gear);
    f = photoFigure(2);
    EXPECT(f->gear && f->sides == 8 && !f->poses);
    placed(f->feet, 160, 112);
    placed(f->head, 160, 112 - 100 * .512);
    /* With a wider or taller picture some more are in it. */
    pcWideView = 240;
    gather();
    photoCrowd();
    listed(5, wide);
    pcWideView = 0;
    pcVerticalCull = 32;
    gather();
    photoCrowd();
    listed(5, tall);
    pcVerticalCull = 0;
    /* The other way round and upside down. */
    gather();
    crowd.sprites[RIGHT].mAC_x2_facing = crowd.sprites[RIGHT].m3C_x4 = 1;
    crowd.parts[0].m2_offsetY = 40;
    photoCrowd();
    placed(photoFigure(3)->feet, 160 + (200 + 6) * .512, 112 + (40 + 30) * .512);
    placed(photoFigure(3)->head, 160 + (200 + 6) * .512, 112 + (40 + 30 - 105) * .512);
    /* No Gears drawn in this room. */
    gather();
    op9DVar1.mE0_numMechas = 0;
    photoCrowd();
    listed(2, people);
    op9DVar1.mE0_numMechas = 3;
    disableMechaRendering = 1;
    photoCrowd();
    listed(2, people);
    disableMechaRendering = 0;
    /* Without the people the room's hidden ones stay out, too. */
    gather();
    photoSetHide(PHOTO_HIDE_ALL);
    pcPhotoFieldHide();
    pcPhotoFieldPose();
    pcPhotoFieldShown();
    for (int i = 0; i < photoFigures(); i++) EXPECT(photoFigure(i)->gear);
    photoSetHide(PHOTO_HIDE_NONE);
}

static void wishes(void) {
    drawing = 1;
    photoWishes(0);
    gather();
    photoSetPose(LEFT, (PhotoPose){.turn = 3});
    photoSetPose(RIGHT, (PhotoPose){.pose = 17, .mirrored = 1});
    photoSetPose(MIDDLE_GEAR, (PhotoPose){.turn = 2});
    /* None of these is a person the game shows. */
    photoSetPose(AWAY, (PhotoPose){.turn = 3});
    photoSetPose(EFFECT, (PhotoPose){.turn = 3});
    photoSetPose(BOX, (PhotoPose){.turn = 3});
    photoSetPose(SECRET, (PhotoPose){.turn = 3});
    for (int inPhoto = 0; inPhoto < 2; inPhoto++) {
        drawing = inPhoto;
        gather();
        photoCrowd();
        EXPECT(photoFigures() == (inPhoto ? 4 : 0));
        for (int i = 0; i < CROWD; i++) {
            const SpriteActorCore* a = &crowd.sprites[i];
            EXPECTF(a->m80_angle == 100 + i + (inPhoto && i == LEFT ? 0x600 : 0), "actor %d: angle %d", i, a->m80_angle);
            EXPECTF(a->m34_currentSpriteFrame == (inPhoto && i == RIGHT ? 17 : 0), "actor %d: drawing %d", i, a->m34_currentSpriteFrame);
            EXPECT(a->m3C_x3_flipX == (inPhoto && i == RIGHT) && a->mAC_x2_facing == (inPhoto && i == RIGHT));
        }
        /* The Gear, the part on it that follows it anyway, the one on that
         * part that doesn't, and nobody else. */
        for (int i = 0; i < 6; i++) {
            int turned = inPhoto && (i == 0 || i == 4), carried = inPhoto && (i == 0 || i == 3 || i == 4);
            EXPECTF(crowd.roots[i].m54_rotationAngles.vy == 100 * i + (turned ? 0x400 : 0), "Gear %d: %d", i, crowd.roots[i].m54_rotationAngles.vy);
            EXPECTF(crowd.gears[i].m4A_flags == (carried ? 0x8010 : i == 5 && !inPhoto ? 0x8010 : 0x10), "Gear %d: %x", i, crowd.gears[i].m4A_flags);
        }
        EXPECT(crowd.trail.m0_boneIndex == (inPhoto ? -1 : 0));
        /* A quarter turn round the Gear's place takes z to x, as its bones do. */
        SVECTOR a = crowd.cloth[0].m4_position, b = crowd.cloth[1].m4_position;
        if (inPhoto) EXPECT(a.vx == 1000 && a.vz == -2100 && b.vx == 1050 && b.vz == -2000);
        else EXPECT(a.vx == 1100 && a.vz == -2000 && b.vx == 1000 && b.vz == -1950);
        EXPECT(a.vy == 5 && b.vy == 6 && a.pad == 9);
    }
}

int main(void) {
    unsigned party = (1u << LEADER) | (1u << SECOND) | (1u << THIRD) | (1u << GEAR);
    unsigned all = party | (1u << LOCAL) | (1u << VISITOR);
    room(1, PHOTO_HIDE_NONE, 0);
    room(1, PHOTO_HIDE_PARTY, party);
    room(1, PHOTO_HIDE_ALL, all);
    room(0, PHOTO_HIDE_PARTY, 0);
    room(0, PHOTO_HIDE_ALL, 0);
    spriteChest = 1; /* same flags as the local */
    partyFieldActorIds[1] = 0xFF;
    room(1, PHOTO_HIDE_PARTY, party & ~(1u << SECOND));
    room(1, PHOTO_HIDE_ALL, all);
    cameras();
    figures();
    wishes();
    printf("photofieldtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
