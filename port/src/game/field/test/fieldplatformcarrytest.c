#include <stdlib.h>

#include "field/field.h"
#include "main/debug_font.h"
#include "main/memory.h"
#include "pc_retail_heap.h"
#include "../../../test/check.h"

void EntityMoveCheck0(s32 index, sFieldEntity* actor, sFieldScriptEntity* script);

sFieldEntity* D_800AFB10;
FieldBss_800AF880 fieldSceneState;
s32 g_totalActors;
s32 fieldDebugDisable = 1;
u8 noUpdatesToPartyMembers;
s32 updateEntityEventCode3Var1;
s32 updateEntityEventCode3Var2;
s32 EntityMoveCheck0Var0;

/* Link dependencies of the inactive mesh, walkmesh and party-follow paths. */
s32 g_playerControlledActor;
u8 g_PartyFollowDisabled;
u16 inputAllowedMask;
s32 entityUpdateVar0;
s32 partyToFollowStructMapping[3];
_Alignas(VECTOR) unsigned char followDataTable[32 * 0x48];
MATRIX renderModelRotationMatrix;
s32* walkMeshVar1;
sWalkMeshTriangle* walkMeshTriangle[4];
char strErrorId0Act[] = "";

void setupFieldDebugBoundingBox(sFieldScriptEntity* entity) {
    (void)entity;
    abort();
}

void createRotationMatrix(SVECTOR* rotation, MATRIX* matrix) {
    (void)rotation;
    (void)matrix;
    abort();
}

void getTriangleNormalAndAdjustY(SVECTOR* a, SVECTOR* b, SVECTOR* c, SVECTOR* position, VECTOR* normal) {
    (void)a;
    (void)b;
    (void)c;
    (void)position;
    (void)normal;
    abort();
}

s32 EntityMoveCheck1Sub1(sFieldScriptEntity* entity, s32 walkmesh, s32* altitude, VECTOR* normal, s16* triangle,
                        s32* alternateAltitude) {
    (void)entity;
    (void)walkmesh;
    (void)altitude;
    (void)normal;
    (void)triangle;
    (void)alternateAltitude;
    abort();
}

void sprintf_screen(const char* format, ...) {
    (void)format;
    abort();
}

void resetInputs(void) {
    abort();
}

s32 pcHeapRequestBytes(s32 size) {
    (void)size;
    abort();
}

void* allocateHeap(s32 size, s32 flags) {
    (void)size;
    (void)flags;
    abort();
}

/* Initial contact caches the base distance through this overlay dependency. */
s32 length2d(s32 x, s32 z) {
    return SquareRoot0(x * x + z * z);
}

s32 pcFieldOffTick(void) {
    abort();
}

static int checks;
static int failures;
static int scratchInUse;

enum { player, platform, actorCount, unit = 65536, scratchWords = 0x20 };

_Alignas(VECTOR) unsigned char pcScratchpad[scratchWords * sizeof(s32)];

void* allocateScratchBufferLocationForMoveCheck(s32 words) {
    if (words != scratchWords || scratchInUse) {
        abort();
    }
    scratchInUse = 1;
    return (void*)PSX_SCRATCH(PSX_SCRATCH_BASE);
}

void freeScratchBuffer(s32 words) {
    if (words != scratchWords || !scratchInUse) {
        abort();
    }
    scratchInUse = 0;
}

static void expectContactState(const sFieldScriptEntity* rider, const sFieldScriptEntity* surface,
                               u32 touched, u32 flags, s32 x, s32 y, s32 z) {
    const VECTOR* step = &rider->m40_externalStep;
    EXPECTF(rider->m74_touchedActor == touched, "touched ID %#x", (unsigned)rider->m74_touchedActor);
    EXPECTF(surface->m4_flags == flags, "platform flags %#x", (unsigned)surface->m4_flags);
    EXPECTF(step->vx == x && step->vy == y && step->vz == z,
            "external step (%d, %d, %d)", step->vx, step->vy, step->vz);
}

int main(void) {
    sFieldEntity actors[actorCount] = {0};
    sFieldScriptEntity scripts[actorCount] = {0};
    SpriteActorExtra extras[actorCount] = {0};
    SpriteActorCore sprites[actorCount] = {0};
    s16 rotationCache[6] = {0};
    sFieldScriptEntity* rider = &scripts[player];
    sFieldScriptEntity* surface = &scripts[platform];

    for (int i = 0; i < actorCount; i++) {
        actors[i].m4C_scriptEntity = &scripts[i];
        actors[i].m4_pVramSpriteSheet = &sprites[i];
        sprites[i].m7C_extra = &extras[i];
    }
    D_800AFB10 = actors;
    fieldSceneState.m290_actorArray = actors;
    g_totalActors = actorCount;
    rider->m0_fieldScriptFlags = 0x10000;
    rider->m74_touchedActor = 0xFF;
    rider->m1E_collisionRadius = 2;
    rider->m30_stepVector = (VECTOR){4 * unit, 0, 2 * unit};
    rider->m110_modelRotation2 = rotationCache;
    rider->m134_x7 = 1;
    surface->m20_position = (VECTOR){12 * unit, 8 * unit, unit};
    surface->m30_stepVector = (VECTOR){-5 * unit, unit, unit};
    surface->m1E_collisionRadius = 2;
    surface->m18_boundingVolume[1] = 8;
    surface->m4_flags = 0x20;

    /* Both steps are needed to bring the X/Z separation to (3, 0). */
    EntityMoveCheck0(player, &actors[player], rider);
    expectContactState(rider, surface, platform, 0xC08020, -327680, 65536, 65536);
    EXPECT(!scratchInUse);
    EXPECT(inputAllowedMask == 0);

    /* Keep the contact latched and move to the exact combined radius. */
    rider->m40_externalStep = (VECTOR){0};
    surface->m20_position.vx = 13 * unit;
    EntityMoveCheck0(player, &actors[player], rider);
    expectContactState(rider, surface, 0xFF, 0x20, 0, 0, 0);
    EXPECT(!scratchInUse);
    EXPECT(inputAllowedMask == 0);

    if (failures) {
        return 1;
    }
    printf("fieldplatformcarrytest: %d checks passed\n", checks);
    return 0;
}
