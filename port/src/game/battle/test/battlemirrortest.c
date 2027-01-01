/* Turn a single sprite round. Observe its facing when the real draw sets up
 * the transform, submits its picture and (optionally) submits its shadow. */
#include <string.h>
#include "common.h"
#include "psyq.h"
#include "gte_pc.h"
#include "main/sprite.h"
#include "pc_camera.h"
#include "pc_gameplay.h"
#include "pc_interpolation.h"
#include "pc_scene.h"
#include "pc_wide.h"

static int checks, failures;
#include "test/check.h"

void renderSpriteActor(SpriteActorCore* actor, OTag* ot);
s32 fieldDrawEnvsInitialized;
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
void pcSpriteInterpolationBase(const double* offset) {}
void pcSpriteInterpolationPrim(void* actor, void* primitive, unsigned part) {
    observe(actor);
    pictures++;
}
int pcGameplayField60(void) { return 0; }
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
void pcSpritePoseSpace(void* prim, unsigned view, int x0, int y0, int x1, int y1, int x2, int y2) {}
void pcSpritePoseTiming(const void* actor, unsigned holdTables) {}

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

#if XG_ENGINE_ENHANCED
/* The bottom edge of a wide cell meets a narrower cell at its left
 * corner. The game's levelled integer packet puts them on different rows. */
static void shadowJoin(void) {
    extern MATRIX currentRenderingMatrix;
    extern void renderSpriteSquishedShadow(SpriteActorCore*, OTag*);
    static POLY_FT4 prim[3];
    SpriteObject obj = {0};
    SpriteActorCore actor = {0};
    SubSprite sub[2] = {0};
    OTag ot = {0};
    obj.m30_subSprites = sub;
    sub[0].m6_width = 32;
    sub[1].m6_width = 12;
    sub[0].m7_height = sub[1].m7_height = 16;
    sub[1].m2_offsetY = 16;
    actor.m20_object = &obj;
    actor.m2C_scale = 4096;
    actor.m40_draw.bits.x2_subSpriteCount = 2;
    currentRenderingMatrix = (MATRIX){{{2896, 0, 2896}, {2048, 2896, -2048}, {-2048, 2896, 2048}}, {0, 0, 256}};
    InitGeom();
    SetGeomScreen(256);
    SetGeomOffset(160, 112);
    gtePrecisionEnable(1);
    shapeTransfertTableCurrentEntry = (u8*)prim;
    shapeTransfertTableEnd = (u8*)(prim + 3);
    facing = flip = 0;
    renderSpriteSquishedShadow(&actor, &ot);
    EXPECT(shapeTransfertTableCurrentEntry == (u8*)(prim + 2));
    EXPECT(prim[0].y2 == prim[0].y3 && prim[1].y0 == prim[1].y1 && prim[0].y2 != prim[1].y0);
    GtePrecise corner[2] = {0};
    s16* xy[] = {&prim[0].x2, &prim[1].x0};
    for (int i = 0; i < 2; i++) {
        u32 word;
        memcpy(&word, xy[i], sizeof word);
        EXPECT(gtePrecisionLookup(xy[i], word, &corner[i]));
        EXPECT(!gtePrecisionLookup(xy[i], word ^ 1, &corner[i]));
    }
    EXPECT(corner[0].x == corner[1].x && corner[0].y == corner[1].y && corner[0].z == corner[1].z);
    gtePrecisionEnable(0);
}
#endif

int main(void) {
    for (int scene = 0; scene < 3; scene++) {
        isBattleOverlayLoaded = scene == 1;
        isWorldMapOverlayLoaded = scene == 2;
        for (mirrored = 0; mirrored <= 1; mirrored++)
            for (int bits = 0; bits < 8; bits++) draw(bits);
    }
#if XG_ENGINE_ENHANCED
    shadowJoin();
#endif
    printf("battle mirror: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
