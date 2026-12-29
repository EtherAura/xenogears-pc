/* Switch the real photo loop between drawing, showing and normal play.
 * The stack switches and the host's copy are exercised by photoholdtest. */
#include <math.h>
#include <string.h>
#include "system/photo.c"
#include "battle/battle.h"
#include "gte_pc.h"
#include "pc_arena.h"
#include "pc_camera.h"
#include "pc_game.h"
#include "pc_wide.h"

static int checks, failures;
#include "test/check.h"

BattleBss_800C3EB0 battleBssBlock;
BattleBss_800D2DCC isBattleSlotFilled;
sLoadedMechas* battleMechas[BATTLE_MECHA_COUNT];
s32 battleRenderCount;
BattleBlinkTask* characterBlinkTask;
u16 updateTargetSelectionMarkerSub0_var0;
BattleCamera_800D309C battleCameraBlock;
u8 battleMechaVar5 = 1, battleSpritesDisabled;
int pcWideView, pcVerticalCull;
Vec2s16 tpageLocationTable[8];

static SpriteActorCore sprites[11];
static int calls[11], extraAlly, mirroredCamera, previewed = -1, unseen = -1;

int pcArenaRosterSide(int slot) { return slot >= 3 && slot != extraAlly; }
int pcBattleCameraPhotoTurn(void) { return (int)(photoView()->turn * 4096 / 360); }
void spriteActorSetRawTexture(SpriteActorCore* actor) { actor->m2B_code |= 1; }
void setSpriteActorAngle(SpriteActorCore* actor, s16 angle) {
    calls[actor - sprites]++;
    actor->m80_angle = angle;
}

void setSpriteActorStaticFrame(SpriteActorCore* actor, s32 frame, s32 flipX, s32 x4) {
    actor->m34_currentSpriteFrame = (s16)frame;
    actor->m3C_x3_flipX = flipX;
}
s32 initMechaForBattleSub0_battle(s32 index) { return 100 + index; }
int pcBattleCameraMirrored(void) { return mirroredCamera; }
s32 battlePreviewHide(SpriteActorCore* core) { return previewed >= 0 && core != &sprites[previewed]; }
/* The projection: its middle in the picture, 512 away. */
u32 gteCfc2(int reg) { return reg == 24 ? 160 << 16 : reg == 25 ? 112 << 16 : 512; }

/* Three party members, two opponents (including the last possible slot).
 * Repeat on foot, in Gears and mixed, with an empty party slot. */
static void formation(unsigned filled, unsigned gears, int who, int degrees) {
    static sLoadedMechas models[BATTLE_MECHA_COUNT];
    SpriteActorCore effect = {0};
    BattleBlinkTask active = {.m1C_actor = &sprites[0]};
    unsigned selected = 1u << 10;
    u8 animation[8] = {0};
    int drawing = phase == DRAWING;
    unsigned hidden = !drawing || who == PHOTO_HIDE_NONE ? 0 :
                      who == PHOTO_HIDE_ALL ? filled : filled & (7u | (1u << extraAlly));
    photoWishes(0);
    photoSetHide(who);
    photoSetView(&(PhotoView){.turn = degrees});
    battleRenderCount = 1;
    characterBlinkTask = (filled & 1) ? &active : NULL;
    updateTargetSelectionMarkerSub0_var0 = selected;
    memset(battleMechas, 0, sizeof battleMechas);
    for (int i = 0; i < 11; i++) {
        int present = (filled >> i) & 1, gear = (gears >> i) & 1;
        isBattleSlotFilled.m0_isBattleSlotFilled[i] = present;
        calls[i] = 0;
        sprites[i] = (SpriteActorCore){.m80_angle = 73 + i};
        battleBssBlock.m8C8C_spriteActorCores[i] = present ? &sprites[i] : NULL;
        if (!present) continue;
        if (gear) {
            battleMechas[i] = &models[i];
            models[i] = (sLoadedMechas){.m34_visible = 1, .m5C_attachMecha = 0xFF};
        } else {
            sprites[i].m48_defaultAnimationBundle = animation;
            sprites[i].m58_startOfCurrentAnimation = animation;
        }
    }
    /* Party and Versus attachments, a two-part chain, a detached projectile,
     * the battlefield, and an already hidden part. */
    int extra[] = {13, 14, 19, 31, 32, 37};
    int owner[] = {0, 13, 0xFF, 0xFF, 10, 10};
    for (int i = 0; i < 6; i++) {
        int slot = extra[i];
        if ((slot < 19 && !(gears & 1)) || (slot > 31 && !(gears & (1u << 10)))) continue;
        battleMechas[slot] = &models[slot];
        models[slot] = (sLoadedMechas){.m34_visible = slot != 37, .m5C_attachMecha = owner[i], .m4A_flags = 0x10};
    }
    pcPhotoBattleFigures();
    battleRenderCount = 2;
    pcPhotoBattleFigures(); /* a nested draw must not turn the same figure again */
    for (int i = 0; i < 11; i++) {
        int turned = drawing && degrees && ((filled & ~gears) >> i & 1);
        EXPECT(calls[i] == turned);
        EXPECT(sprites[i].m2B_code == (drawing && (i == 0 || i == 10) && ((filled & ~gears) >> i & 1)));
        EXPECT(sprites[i].m80_angle == 73 + i + (turned ? degrees * 4096 / 360 : 0));
        EXPECT(pcPhotoBattleHide(&sprites[i]) == ((hidden >> i) & 1));
        if (battleMechas[i]) EXPECT(models[i].m34_visible == !(hidden & (1u << i)));
    }
    EXPECT(!pcPhotoBattleHide(NULL) && !pcPhotoBattleHide(&effect));
    EXPECT(updateTargetSelectionMarkerSub0_var0 == (drawing ? 0 : selected));
    characterBlinkTask = NULL;
    if (battleMechas[13]) EXPECT(models[13].m34_visible == !(hidden & 1) && models[14].m34_visible == !(hidden & 1));
    if (battleMechas[32]) EXPECT(models[32].m34_visible == !(hidden & (1u << 10)) && !models[37].m34_visible);
    EXPECT(models[19].m34_visible && models[31].m34_visible);
}

/* Two people, a Gear and an opponent of each kind. Then nobody's old actor,
 * somebody behind the camera, and one whose drawing is empty. */
enum { RIGHT, LEFT, GEAR, PERSON, GONE, BEHIND, EMPTY, LARGE = 10 };
static SpriteObject objects[11];
static sLoadedMechas gears[BATTLE_MECHA_COUNT];
static sMechaBone roots[BATTLE_MECHA_COUNT];

static void fight(int degrees, int who) {
    static u16 pictures[1] = {30};
    static SpriteVramData vram;
    static SubSprite part = {.m2_offsetY = -50, .m7_height = 50};
    static u8 animation[8];
    static const struct { int slot, owner, rotation; } extra[] = {{13, GEAR, 2}, {14, 13, 0}, {19, 0xFF, 0}, {31, 0xFF, 0}, {32, LARGE, 0}};
    static const s16 at[11] = {[RIGHT] = 200, [LEFT] = -150, [PERSON] = 100, [GONE] = 50, [BEHIND] = 60, [EMPTY] = 70, [LARGE] = -250};
    vram.m0_spriteData = (uptr)pictures;
    photoSetView(&(PhotoView){.turn = degrees});
    photoSetHide(who);
    memset(battleMechas, 0, sizeof battleMechas);
    memset(roots, 0, sizeof roots);
    battleCameraBlock.m20_renderingMatrix = (MATRIX){.m = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, .t = {0, 0, 1000}};
    for (int i = 0; i < 11; i++) {
        int gear = i == GEAR || i == LARGE, present = i <= EMPTY || gear;
        isBattleSlotFilled.m0_isBattleSlotFilled[i] = present && i != GONE;
        battleBssBlock.m8C8C_spriteActorCores[i] = present ? &sprites[i] : NULL;
        objects[i] = (SpriteObject){.m30_subSprites = &part, .m3C_anchorX = 10,
            .mC_matrix = {.m = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}, .t = {at[i], 0, 1000}}};
        sprites[i] = (SpriteActorCore){.m80_angle = 73 + i, .m3C_x0_type = 1, .m20_object = &objects[i], .m24_vramData = &vram, .m2E_otIndex = i == BEHIND ? 0 : 100};
        sprites[i].m40_draw.bits.x2_subSpriteCount = i != EMPTY;
        if (gear) {
            gears[i] = (sLoadedMechas){.m4_bones = &roots[i], .m34_visible = i != unseen, .m5C_attachMecha = 0xFF};
            roots[i].mC_localMatrix.t[0] = at[i];
            battleMechas[i] = &gears[i];
        } else {
            sprites[i].m48_defaultAnimationBundle = sprites[i].m58_startOfCurrentAnimation = animation;
        }
    }
    for (int i = 0; i < 5; i++) {
        int slot = extra[i].slot;
        gears[slot] = (sLoadedMechas){.m4_bones = &roots[slot], .m34_visible = 1, .m5C_attachMecha = extra[i].owner,
                                      .m5D_attachRotation = extra[i].rotation, .m4A_flags = slot == 19 ? 0x8010 : 0x10};
        battleMechas[slot] = &gears[slot];
    }
    pcPhotoBattleGears();
    pcPhotoBattleFigures();
    pcPhotoBattleShown();
}

static void listed(int count, const int* ids) {
    EXPECTF(photoFigures() == count, "%d figures, expected %d", photoFigures(), count);
    for (int i = 0; i < count; i++)
        EXPECTF(photoFigure(i) && photoFigure(i)->id == ids[i], "place %d: %d, expected %d", i,
                photoFigure(i) ? photoFigure(i)->id : -1, ids[i]);
}

static void figures(void) {
    static const int all[] = {LARGE, LEFT, GEAR, PERSON, RIGHT}, opponents[] = {LARGE, PERSON}, people[] = {LEFT, PERSON, RIGHT},
                     models[] = {LARGE, GEAR}, one[] = {LARGE, LEFT, GEAR}, without[] = {LEFT, GEAR, PERSON, RIGHT};
    const PhotoFigure* f;
    phase = DRAWING;
    extraAlly = 0;
    battleRenderCount = 1;
    photoWishes(0);
    fight(0, PHOTO_HIDE_NONE);
    listed(5, all);
    f = photoFigure(2);
    EXPECT(f->gear && !f->poses && f->sides == 8);
    EXPECT(fabs(f->feet.x - 160) < .01 && fabs(f->feet.y - 112) < .01 && fabs(f->head.y - (112 - 102 * .512)) < .01);
    f = photoFigure(4);
    EXPECT(!f->gear && f->poses == 30 && f->sides == 2);
    EXPECT(fabs(f->feet.x - (160 + 190 * .512)) < .01 && fabs(f->head.y - (112 - 50 * .512)) < .01);
    /* From the other side of the fight everybody is drawn turned round. */
    mirroredCamera = 1;
    fight(180, PHOTO_HIDE_NONE);
    listed(5, all);
    EXPECT(fabs(photoFigure(4)->feet.x - (160 + 210 * .512)) < .01);
    mirroredCamera = 0;
    fight(0, PHOTO_HIDE_PARTY);
    listed(2, opponents);
    fight(0, PHOTO_HIDE_ALL);
    listed(0, NULL);
    battleSpritesDisabled = 1;
    fight(0, PHOTO_HIDE_NONE);
    listed(2, models);
    battleSpritesDisabled = 0;
    battleMechaVar5 = 0;
    fight(0, PHOTO_HIDE_NONE);
    listed(3, people);
    battleMechaVar5 = 1;
    unseen = LARGE;
    fight(0, PHOTO_HIDE_NONE);
    listed(4, without);
    unseen = -1;
    previewed = LEFT;
    fight(0, PHOTO_HIDE_NONE);
    listed(3, one);
    previewed = -1;
}

static void wishes(void) {
    static const int phases[] = {IDLE, SHOWING, DRAWING, DRAWING};
    for (int i = 0; i < 4; i++) {
        int drawn = i == 3;
        phase = phases[i];
        battleRenderCount = i == 2 ? 2 : 1; /* a battle frame inside another one */
        for (mirroredCamera = 0; mirroredCamera < 2; mirroredCamera++) {
            photoWishes(0);
            photoSetPose(LEFT, (PhotoPose){.turn = 3});
            photoSetPose(PERSON, (PhotoPose){.pose = 17, .mirrored = 1});
            photoSetPose(GEAR, (PhotoPose){.turn = 2});
            photoSetPose(GONE, (PhotoPose){.turn = 1});
            fight(90, PHOTO_HIDE_NONE);
            EXPECT(photoFigures() == (drawn ? 5 : 0));
            /* The camera's turn comes first, then the figure's own. */
            EXPECTF(sprites[LEFT].m80_angle == 73 + LEFT + (drawn ? 0x400 + 0x600 : 0), "angle %d", sprites[LEFT].m80_angle);
            EXPECT(sprites[RIGHT].m80_angle == 73 + RIGHT + (drawn ? 0x400 : 0) && sprites[GONE].m80_angle == 73 + GONE);
            EXPECT(sprites[PERSON].m34_currentSpriteFrame == (drawn ? 17 : 0) && !sprites[LEFT].m34_currentSpriteFrame);
            EXPECT(sprites[PERSON].m3C_x3_flipX == (drawn && !mirroredCamera) && sprites[PERSON].mAC_x2_facing == (drawn && !mirroredCamera));
            for (int g = 0; g < BATTLE_MECHA_COUNT; g++) {
                int turned = drawn && (g == GEAR || g == 14), carried = drawn && (g == GEAR || g == 13 || g == 14);
                if (!battleMechas[g]) continue;
                EXPECTF(roots[g].m54_rotationAngles.vy == (turned ? 0x400 : 0), "Gear %d: %d", g, roots[g].m54_rotationAngles.vy);
                EXPECTF(!(gears[g].m4A_flags & 0x8000) == !(carried || (g == 19 && !drawn)), "Gear %d: %x", g, gears[g].m4A_flags);
            }
        }
    }
    mirroredCamera = 0;
}

static void table(int buffer) {
    BattleRenderStruct* frame = &battleBssBlock.mB70_renderStructs[buffer];
    battleBssBlock.m8C50_currentRenderStruct = frame;
    OTag* ot = frame->m70_ot;
    OTag item[4] = {0};
    for (int i = 0; i < 4; i++) {
        ot[i] = i ? OT_LINK(&ot[i - 1]) : OT_LINK_MASK;
        AddPrim(&ot[i], &item[i]);
    }
    pcPhotoBattleTrim();
    /* Follow the actual links in drawing order, including the flash in 2. */
    for (int i = 3; i >= 0; i--) {
        if (i == 1 && phase == DRAWING) {
            EXPECT(OT_NEXT(ot[i]) == OT_LINK_MASK);
            break;
        }
        EXPECT(OT_NEXT(ot[i]) == OT_LINK(&item[i]));
        EXPECT(OT_NEXT(item[i]) == (i ? OT_LINK(&ot[i - 1]) : OT_LINK_MASK));
    }
}

int main(void) {
    const unsigned party = 7, enemies = (1u << 3) | (1u << 10), all = party | enemies;
    int phases[] = {IDLE, DRAWING, SHOWING};
    for (int i = 0; i < 3; i++) {
        phase = phases[i];
        for (int who = PHOTO_HIDE_NONE; who <= PHOTO_HIDE_ALL; who++) {
            extraAlly = 0;
            formation(all, 0, who, 90);
            formation(all, all, who, -90);
            formation(all & ~2u, 1u | (1u << 10), who, 0);
            extraAlly = 3; /* both teams have fighters in enemy slots */
            formation(enemies, 1u << 3, who, 180);
        }
        table(0);
        table(1);
    }
    figures();
    wishes();
    printf("photo battle: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
