/* Turn a single sprite round. Observe its facing when the real draw sets up
 * the transform, submits its picture and (optionally) submits its shadow. */
#include <string.h>
#include "common.h"
#include "psyq.h"
#include "main/sprite.h"
#include "pc_camera.h"
#include "pc_gameplay.h"
#include "pc_interpolation.h"
#include "pc_scene.h"
#include "pc_wide.h"

static int checks, failures;
#include "test/check.h"

void renderSpriteActor(SpriteActorCore* actor, OTag* ot);
u8 isBattleOverlayLoaded, isWorldMapOverlayLoaded;
u8 *shapeTransfertTableCurrentEntry, *shapeTransfertTableEnd;
static int mirrored, facing, flip, transforms, pictures, shadows;

static void observe(const SpriteActorCore* actor) {
    EXPECT(actor->mAC_x2_facing == facing);
    EXPECT(actor->m3C_x3_flipX == flip);
}

int pcBattleCameraMirrored(void) { return mirrored; }
void spriteCallback_render2_updateMatrix(SpriteActorCore* actor) {
    observe(actor);
    transforms++;
}
void pcSpriteInterpolationPrim(void* actor, void* primitive, unsigned part) {
    observe(actor);
    pictures++;
}
void pcInterpolationKeyType(const void* owner, const void* resource, unsigned part, void* primitive, int kind) {
    observe(owner);
    shadows++;
}
void pcPrimLinked(void) {}
int pcGameplayFeiRunArmOffset(const struct SpriteActorCore* actor) { return 0; }
void createRotationMatrix(SVECTOR* rot, MATRIX* m) {}
void pcTextureClass(void* prim, int kind) {}
void pcSceneFigure(int x, int y, int z) {}
void pcSpritePosePart(const void* actor, void* prim, const void* v0, const void* v1, const void* v2,
                      unsigned tpage, unsigned clut, int u, int v, int w, int h) {}
void pcSpritePoseSpace(void* prim, int x0, int y0, int x1, int y1, int x2, int y2) {}

static void draw(int bits) {
    static POLY_FT4 prim[3];
    SpriteObject obj = {0};
    SpriteActorCore actor = {0};
    SubSprite sub = {0};
    OTag ot = {0};
    obj.m30_subSprites = &sub;
    obj.m3C_anchorX = 3;
    obj.mC_matrix.m[0][0] = obj.mC_matrix.m[1][1] = obj.mC_matrix.m[2][2] = 4096;
    sub.m6_width = sub.m7_height = 8;
    actor.m20_object = &obj;
    actor.m2C_scale = 4096;
    actor.m40_draw.bits.x2_subSpriteCount = 1;
    actor.m0_position.vz = 256 << 16;
    actor.m3C_x2 = (bits >> 2) & 1;
    actor.mAC_x2_facing = (bits >> 1) & 1;
    actor.m3C_x3_flipX = bits & 1;
    int change = isBattleOverlayLoaded && mirrored;
    facing = actor.mAC_x2_facing ^ change;
    flip = actor.m3C_x3_flipX ^ change;
    transforms = pictures = shadows = 0;
    shapeTransfertTableCurrentEntry = (u8*)prim;
    shapeTransfertTableEnd = (u8*)(prim + 3);
    SpriteActorCore before;
    memcpy(&before, &actor, sizeof actor);
    renderSpriteActor(&actor, &ot);
    EXPECT(transforms == (isBattleOverlayLoaded || isWorldMapOverlayLoaded));
    EXPECT(pictures == 1);
    EXPECT(shadows == before.m3C_x2);
    EXPECT(memcmp(&actor, &before, sizeof actor) == 0);
}

int main(void) {
    for (int scene = 0; scene < 3; scene++) {
        isBattleOverlayLoaded = scene == 1;
        isWorldMapOverlayLoaded = scene == 2;
        for (mirrored = 0; mirrored <= 1; mirrored++)
            for (int bits = 0; bits < 8; bits++) draw(bits);
    }
    printf("battle mirror: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
