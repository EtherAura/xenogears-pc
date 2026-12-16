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

static s32 offTick;

s32 pcFieldOffTick(void) {
    return offTick;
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

typedef struct {
    sFieldEntity actors[actorCount];
    sFieldScriptEntity scripts[actorCount];
    SpriteActorExtra extra;
    SpriteActorCore sprite;
} RadialFixture;

static void initFixture(RadialFixture* fixture, u8 counter) {
    *fixture = (RadialFixture){0};
    fixture->actors[player].m4C_scriptEntity = &fixture->scripts[player];
    fixture->actors[target].m4C_scriptEntity = &fixture->scripts[target];
    fixture->actors[player].m4_pVramSpriteSheet = &fixture->sprite;
    fixture->sprite.m7C_extra = &fixture->extra;
    D_800AFB10 = fixture->actors;
    fieldSceneState.m290_actorArray = fixture->actors;
    g_totalActors = actorCount;

    sFieldScriptEntity* mover = &fixture->scripts[player];
    sFieldScriptEntity* pushed = &fixture->scripts[target];
    mover->m0_fieldScriptFlags = 0x10000;
    mover->m74_touchedActor = 0xFF;
    mover->m1E_collisionRadius = 2;

    /* Predicted X/Z separation is (3, 0) inside the combined radius of 4.
       Player Y is exactly 16 above the target's standing plane (8 - 24). */
    pushed->m20_position = (VECTOR){7 * unit, 8 * unit, -2 * unit};
    pushed->m1E_collisionRadius = 2;
    pushed->m18_boundingVolume[1] = 24;
    pushed->mE3_pushCounter = counter;
}

static void expectStep(const VECTOR* step, const char* phase, const char* label, VECTOR expected) {
    EXPECTF(step->vx == expected.vx && step->vy == expected.vy && step->vz == expected.vz,
            "%s: %s (%d, %d, %d), expected (%d, %d, %d)",
            phase, label, step->vx, step->vy, step->vz, expected.vx, expected.vy, expected.vz);
}

static void checkMove(RadialFixture* fixture, const char* phase, s32 betweenTicks,
                      unsigned expectedCounter, VECTOR expectedStep) {
    sFieldScriptEntity* mover = &fixture->scripts[player];
    sFieldScriptEntity* pushed = &fixture->scripts[target];
    mover->m30_stepVector = (VECTOR){4 * unit, 0, -2 * unit};
    mover->m40_externalStep = (VECTOR){1, 2, 3};
    pushed->m40_externalStep = (VECTOR){10, 7, -20};
    offTick = betweenTicks;

    EntityMoveCheck0(player, &fixture->actors[player], mover);

    EXPECTF(pushed->mE3_pushCounter == expectedCounter, "%s: counter %#x, expected %#x",
            phase, (unsigned)pushed->mE3_pushCounter, expectedCounter);
    expectStep(&pushed->m40_externalStep, phase, "target external step", expectedStep);
    expectStep(&mover->m30_stepVector, phase, "player requested step", (VECTOR){0});
    expectStep(&mover->m40_externalStep, phase, "player external step", (VECTOR){0});
    EXPECTF(!scratchInUse, "%s: scratch still in use", phase);
}

int main(void) {
    RadialFixture fixture;
    const VECTOR transferred = {65546, 7, -32788};

    initFixture(&fixture, 0x20);
    checkMove(&fixture, "off-tick at threshold", 1, 0x20, (VECTOR){0});
    checkMove(&fixture, "native tick after off-tick", 0, 0x22, transferred);

    initFixture(&fixture, 0x22);
    checkMove(&fixture, "off-tick above threshold", 1, 0x22, transferred);

    if (failures) {
        return 1;
    }
    printf("fieldpushoffticktest: %d checks passed\n", checks);
    return 0;
}
