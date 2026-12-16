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

enum { player, target, actorCount, unit = 65536, scratchWords = 0x20 };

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

static void expectStep(const VECTOR* step, const char* label, unsigned counter, unsigned flags,
                       s32 x, s32 y, s32 z) {
    EXPECTF(step->vx == x && step->vy == y && step->vz == z,
            "counter %#x flags %#x: %s (%d, %d, %d), expected (%d, %d, %d)",
            counter, flags, label, step->vx, step->vy, step->vz, x, y, z);
}

int main(void) {
    static const struct {
        u8 counter;
        u8 expectedCounter;
        u32 scriptFlags;
        VECTOR expectedStep;
    } cases[] = {
        {0x00, 0x02, 0, {0}},
        {0x1E, 0x20, 0, {0}},
        {0x20, 0x22, 0, {65546, 7, -32788}},
        {0x2E, 0x30, 0, {65546, 7, -32788}},
        {0x30, 0x30, 0, {65546, 7, -32788}},
        {0x2F, 0x31, 0, {65546, 7, -32788}},
        {0x22, 0x22, 0x10, {0}},
    };
    sFieldEntity actors[actorCount] = {0};
    sFieldScriptEntity scripts[actorCount] = {0};
    SpriteActorExtra extra = {0};
    SpriteActorCore sprite = {0};
    sFieldScriptEntity* mover = &scripts[player];
    sFieldScriptEntity* pushed = &scripts[target];

    for (int i = 0; i < actorCount; i++) {
        actors[i].m4C_scriptEntity = &scripts[i];
    }
    actors[player].m4_pVramSpriteSheet = &sprite;
    sprite.m7C_extra = &extra;
    D_800AFB10 = actors;
    fieldSceneState.m290_actorArray = actors;
    g_totalActors = actorCount;
    mover->m0_fieldScriptFlags = 0x10000;
    mover->m74_touchedActor = 0xFF;
    mover->m1E_collisionRadius = 2;

    /* Predicted X/Z separation is (3, 0) inside the combined radius of 4.
       Player Y is exactly 16 above the target's standing plane (8 - 24). */
    pushed->m20_position = (VECTOR){7 * unit, 8 * unit, -2 * unit};
    pushed->m1E_collisionRadius = 2;
    pushed->m18_boundingVolume[1] = 24;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        unsigned counter = cases[i].counter;
        unsigned flags = cases[i].scriptFlags;
        const VECTOR* expected = &cases[i].expectedStep;

        mover->m30_stepVector = (VECTOR){4 * unit, 0, -2 * unit};
        mover->m40_externalStep = (VECTOR){1, 2, 3};
        pushed->m0_fieldScriptFlags = flags;
        pushed->mE3_pushCounter = counter;
        pushed->m40_externalStep = (VECTOR){10, 7, -20};

        EntityMoveCheck0(player, &actors[player], mover);

        EXPECTF(pushed->mE3_pushCounter == cases[i].expectedCounter,
                "counter %#x flags %#x: got %#x, expected %#x",
                counter, flags, (unsigned)pushed->mE3_pushCounter, (unsigned)cases[i].expectedCounter);
        expectStep(&pushed->m40_externalStep, "target external step", counter, flags,
                   expected->vx, expected->vy, expected->vz);
        expectStep(&mover->m30_stepVector, "player requested step", counter, flags, 0, 0, 0);
        expectStep(&mover->m40_externalStep, "player external step", counter, flags, 0, 0, 0);
        EXPECTF(mover->m74_touchedActor == 0xFF, "counter %#x flags %#x: touched ID %#x",
                counter, flags, (unsigned)mover->m74_touchedActor);
        EXPECTF(!scratchInUse, "counter %#x flags %#x: scratch still in use", counter, flags);
    }

    if (failures) {
        return 1;
    }
    printf("fieldsidepushtest: %d checks passed\n", checks);
    return 0;
}
