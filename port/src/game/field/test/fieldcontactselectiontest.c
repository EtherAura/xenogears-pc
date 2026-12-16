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

/* The fixture starts with an existing contact, so no base distance is cached. */
s32 length2d(s32 x, s32 z) {
    (void)x;
    (void)z;
    abort();
}

s32 pcFieldOffTick(void) {
    abort();
}

static int checks;
static int failures;
static int scratchInUse;

enum { player, firstPlatform, laterPlatform, actorCount, unit = 65536, scratchWords = 0x20 };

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

static void checkSelection(u32 laterScriptFlags, u32 expectedTouched, u32 expectedFirstFlags,
                           u32 expectedLaterFlags, s32 expectedStepZ) {
    sFieldEntity actors[actorCount] = {0};
    sFieldScriptEntity scripts[actorCount] = {0};
    SpriteActorExtra extra = {0};
    SpriteActorCore sprite = {0};
    sFieldScriptEntity* rider = &scripts[player];
    sFieldScriptEntity* first = &scripts[firstPlatform];
    sFieldScriptEntity* later = &scripts[laterPlatform];

    for (int i = 0; i < actorCount; i++) {
        actors[i].m4C_scriptEntity = &scripts[i];
        scripts[i].m1E_collisionRadius = 2;
    }
    actors[player].m4_pVramSpriteSheet = &sprite;
    sprite.m7C_extra = &extra;
    D_800AFB10 = actors;
    fieldSceneState.m290_actorArray = actors;
    g_totalActors = actorCount;
    rider->m0_fieldScriptFlags = 0x10000;
    rider->m74_touchedActor = firstPlatform;
    first->m20_position = (VECTOR){unit, 8 * unit, 0};
    first->m30_stepVector = (VECTOR){0, 0, unit};
    first->m18_boundingVolume[1] = 8;
    first->m4_flags = 0x8000;
    later->m20_position = (VECTOR){3 * unit, 8 * unit, 0};
    later->m30_stepVector = (VECTOR){0, 0, -unit};
    later->m18_boundingVolume[1] = 8;
    later->m0_fieldScriptFlags = laterScriptFlags;

    EntityMoveCheck0(player, &actors[player], rider);

    const VECTOR* step = &rider->m40_externalStep;
    const char* scenario = laterScriptFlags ? "later platform disabled" : "both platforms eligible";
    EXPECTF(rider->m74_touchedActor == expectedTouched, "%s: touched ID %#x",
            scenario, (unsigned)rider->m74_touchedActor);
    EXPECTF(first->m4_flags == expectedFirstFlags, "%s: actor 1 flags %#x",
            scenario, (unsigned)first->m4_flags);
    EXPECTF(later->m4_flags == expectedLaterFlags, "%s: actor 2 flags %#x",
            scenario, (unsigned)later->m4_flags);
    EXPECTF(step->vx == 0 && step->vy == 0 && step->vz == expectedStepZ, "%s: external step (%d, %d, %d)",
            scenario, step->vx, step->vy, step->vz);
    EXPECTF(!scratchInUse, "%s: scratch buffer still in use", scenario);
}

int main(void) {
    checkSelection(0, laterPlatform, 0xC00000, 0xC08000, -unit);
    checkSelection(1, firstPlatform, 0xC08000, 0, unit);

    if (failures) {
        return 1;
    }
    printf("fieldcontactselectiontest: %d checks passed\n", checks);
    return 0;
}
