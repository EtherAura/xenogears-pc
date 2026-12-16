#include <stdlib.h>

#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "main/debug_font.h"
#include "../../../test/check.h"

s32 EntityMoveCheck1Sub1(sFieldScriptEntity* entity, s32 walkmeshId, s32* altitude,
                        VECTOR* normal, s16* triangleId, s32* altitude2);
s32 updateEntityEventCode3Sub3Sub1(VECTOR* delta, VECTOR* position, sFieldScriptEntity* entity,
                                  SVECTOR* edge, SVECTOR* hit, s32 mode, u32* flags);
s32 updateEntityEventCode3Sub4Sub1(VECTOR* delta, VECTOR* position, sFieldScriptEntity* entity,
                                  SVECTOR* edge, SVECTOR* hit, s32 mode);

FieldBss_800AF880 fieldSceneState;
FieldBss_800B2184 op9DVar1;
static s32 materialFlags[] = { 0, 0x100, 0x200 };
s32* walkMeshVar1 = materialFlags;

/* The standalone selector sanitizer harness links only f_80078B5C.c. */
#ifdef XG_FIELDWALKMESH_MOVE_CHECK
sWalkMeshTriangle* walkMeshTriangle[4];
sFieldEntity* D_800AFB10;
s32 updateEntityEventCode3Var1;
s32 updateEntityEventCode3Var2;
s32 fieldDebugDisable;
char strErrorId0Act[] = "ERROR ID0 ACT=%d\n";

/* The fixture uses a non-player actor, so party-follow history is inactive. */
s32 g_playerControlledActor = -1;
u8 g_PartyFollowDisabled;
u8 noUpdatesToPartyMembers;
u16 inputAllowedMask;
s32 entityUpdateVar0;
s32 partyToFollowStructMapping[3];
_Alignas(VECTOR) unsigned char followDataTable[32 * 0x48];

void sprintf_screen(const char* format, ...) {
    (void)format;
    abort();
}
#endif

static int checks;
enum { triangleSentinel = -5 };

static int checkStep(int targetX, int targetZ, s32 expectedStatus, s16 expectedTriangle) {
    sFieldScriptEntity actor = {
        .m8_currentWalkMeshTriangle = { 0 },
        .m10_walkmeshId = 0,
        .m20_position = { 2 << 16, 7 << 16, 2 << 16 },
        .m30_stepVector = { (targetX - 2) * 65536, 0, (targetZ - 2) * 65536 },
        .m72_elevation = 7,
    };
    s16 triangleId = triangleSentinel;
    s32 altitude = -101;
    s32 altitude2 = -102;
    VECTOR normal = { -103, -104, -105, -106 };
    s32 status = EntityMoveCheck1Sub1(&actor, 0, &altitude, &normal, &triangleId, &altitude2);

    CHECK(status == expectedStatus);
    CHECK(triangleId == expectedTriangle);
    if (expectedStatus == -1) {
        CHECK(altitude == -101);
        CHECK(altitude2 == -102);
        CHECK(normal.vx == -103);
        CHECK(normal.vy == -104);
        CHECK(normal.vz == -105);
        CHECK(normal.pad == -106);
    }
    return 0;
}

static int checkSlopeStep(int activeMeshId, s32 expectedAltitude, s32 expectedAltitude2) {
    sFieldScriptEntity actor = {
        .m8_currentWalkMeshTriangle = { 0 },
        .m10_walkmeshId = activeMeshId,
        .m20_position = { 2 << 16, 9 << 16, 2 << 16 },
        .m30_stepVector = { 2 << 16, 0, 0 },
        .m72_elevation = 9,
    };
    s16 triangleId = triangleSentinel;
    s32 altitude = -101;
    s32 altitude2 = -102;
    VECTOR normal = { -103, -104, -105, -106 };

    s32 status = EntityMoveCheck1Sub1(&actor, 0, &altitude, &normal, &triangleId, &altitude2);

    CHECK(status == 0);
    CHECK(triangleId == 0);
    CHECK(normal.vx < 0);
    CHECK(normal.vy > 0 && normal.vx == -normal.vy);
    CHECK(normal.vz == 0);
    CHECK(altitude == expectedAltitude);
    CHECK(altitude2 == expectedAltitude2);
    return 0;
}

static int checkCandidateStep(s32 expectedAltitude, s32 expectedAltitude2) {
    sFieldScriptEntity actor = {
        .m8_currentWalkMeshTriangle = { 0 },
        .m10_walkmeshId = 1,
        .m20_position = { 2 << 16, 7 << 16, 2 << 16 },
        .m30_stepVector = { 4 << 16, 0, 3 << 16 },
        .m72_elevation = 7,
    };
    s16 triangleId = triangleSentinel;
    s32 altitude = -101;
    s32 altitude2 = -102;
    VECTOR normal = { -103, -104, -105, -106 };
    s32 status = EntityMoveCheck1Sub1(&actor, 0, &altitude, &normal, &triangleId, &altitude2);

    CHECK(status == 0);
    CHECK(triangleId == 1);
    CHECK(altitude == expectedAltitude);
    CHECK(altitude2 == expectedAltitude2);
    return 0;
}

/* Same-mesh step onto triangle 1 whose material carries 0x800000: the selector
 * still accepts it, but reports the sentinel altitude unless m4_flags exempts the mesh. */
static int checkAltitudeSentinel(u32 flags, s32 expectedAltitude) {
    sFieldScriptEntity actor = {
        .m4_flags = flags,
        .m8_currentWalkMeshTriangle = { 0 },
        .m10_walkmeshId = 0,
        .m20_position = { 2 << 16, 7 << 16, 2 << 16 },
        .m30_stepVector = { 4 << 16, 0, 3 << 16 },
        .m72_elevation = 7,
    };
    s16 triangleId = triangleSentinel;
    s32 altitude = -101;
    s32 altitude2 = -102;
    VECTOR normal = { -103, -104, -105, -106 };
    s32 status = EntityMoveCheck1Sub1(&actor, 0, &altitude, &normal, &triangleId, &altitude2);

    CHECK(status == 0);
    CHECK(triangleId == 1);
    CHECK(altitude == expectedAltitude);
    CHECK(altitude2 == expectedAltitude);
    return 0;
}

/* Same-mesh altitude on triangle 0 at (2,2), plain material, m72_elevation 9 against the
 * Y=7 plane: an all-zero step reports the sampled plane height, any non-zero component
 * (vy alone included) reports m72_elevation. Fresh actor and outputs for each call. */
static int checkSameMeshAltitude(s32 stepVx, s32 stepVy, s32 stepVz, s32 expectedAltitude) {
    sFieldScriptEntity actor = {
        .m4_flags = 0,
        .m8_currentWalkMeshTriangle = { 0 },
        .m10_walkmeshId = 0,
        .m20_position = { 2 << 16, 7 << 16, 2 << 16 },
        .m30_stepVector = { stepVx, stepVy, stepVz },
        .m72_elevation = 9,
    };
    s16 triangleId = triangleSentinel;
    s32 altitude = -101;
    s32 altitude2 = -102;
    VECTOR normal = { -103, -104, -105, -106 };
    s32 status = EntityMoveCheck1Sub1(&actor, 0, &altitude, &normal, &triangleId, &altitude2);

    CHECK(status == 0);
    CHECK(triangleId == 0);
    CHECK(altitude == expectedAltitude);
    CHECK(altitude2 == expectedAltitude);
    return 0;
}

static int checkProbe(int withFlags, s32 expectedStatus) {
    sFieldScriptEntity actor = {
        .m8_currentWalkMeshTriangle = { 0 },
        .m10_walkmeshId = 0,
        .m20_position = { 2 << 16, 0, 2 << 16 },
        .m30_stepVector = { 4 << 16, 0, 3 << 16 },
    };
    SVECTOR edge[2] = { { -1, -2, -3, -4 }, { -5, -6, -7, -8 } };
    SVECTOR hit = { -9, -10, -11, -12 };
    u32 flags = 0xFFFFFFFF;
    s32 status;

    op9DVar1.m48_noUpdatesToPartyMembers = 0;
    if (withFlags) {
        status = updateEntityEventCode3Sub3Sub1(&actor.m30_stepVector, &actor.m20_position,
                                               &actor, edge, &hit, -1, &flags);
        CHECK(flags == (expectedStatus == 0 ? 0x100u : 0u));
    } else {
        status = updateEntityEventCode3Sub4Sub1(&actor.m30_stepVector, &actor.m20_position,
                                               &actor, edge, &hit, -1);
    }

    CHECK(status == expectedStatus);
    if (expectedStatus == 0) {
        CHECK(hit.vx == 6 && hit.vz == 5);
        CHECK(edge[0].vx == -1 && edge[0].vy == -2 && edge[0].vz == -3 && edge[0].pad == -4);
        CHECK(edge[1].vx == -5 && edge[1].vy == -6 && edge[1].vz == -7 && edge[1].pad == -8);
    } else {
        CHECK(edge[0].vx == 0 && edge[0].vy == 0 && edge[0].vz == 8);
        CHECK(edge[1].vx == 8 && edge[1].vy == 0 && edge[1].vz == 0);
    }
    return 0;
}

/* Step out of triangle 0 past its corner vertex 0, outside edges 0->1 and 2->0 at once
 * (collision case 5, both edges unlinked): NormalClip(vert0, end, start) picks which edge
 * the probe reports, in vertex order. */
static int checkCornerProbe(int stepX, int stepZ, const SVECTOR* expectedStart,
                            const SVECTOR* expectedEnd) {
    sFieldScriptEntity actor = {
        .m8_currentWalkMeshTriangle = { 0 },
        .m10_walkmeshId = 0,
        .m20_position = { 2 << 16, 0, 2 << 16 },
        .m30_stepVector = { stepX * 65536, 0, stepZ * 65536 },
    };
    SVECTOR edge[2] = { { -1, -2, -3, -4 }, { -5, -6, -7, -8 } };
    SVECTOR hit = { -9, -10, -11, -12 };
    u8 savedNoUpdates = op9DVar1.m48_noUpdatesToPartyMembers;
    s32 status;

    op9DVar1.m48_noUpdatesToPartyMembers = 0;
    status = updateEntityEventCode3Sub4Sub1(&actor.m30_stepVector, &actor.m20_position,
                                           &actor, edge, &hit, -1);
    op9DVar1.m48_noUpdatesToPartyMembers = savedNoUpdates;

    CHECK(status == -1);
    CHECK(hit.vx == 2 + stepX && hit.vy == 0 && hit.vz == 2 + stepZ && hit.pad == -12);
    CHECK(edge[0].vx == expectedStart->vx && edge[0].vy == expectedStart->vy &&
          edge[0].vz == expectedStart->vz && edge[0].pad == -4);
    CHECK(edge[1].vx == expectedEnd->vx && edge[1].vy == expectedEnd->vy &&
          edge[1].vz == expectedEnd->vz && edge[1].pad == -8);
    return 0;
}

/* Linked step from (2,2) to (6,5) in mode -1 with explicit actor flags: the destination
 * material is masked unless m4_flags bit walkmeshId+3 is set, then tested against
 * (m0_fieldScriptFlags>>9&3) & material>>3 and (m0_fieldScriptFlags>>8&7) & material>>5.
 * Fresh outputs and actor for each call. */
static int checkProbeActorMaterial(u32 scriptFlags, u32 flags, s32 expectedStatus) {
    sFieldScriptEntity actor = {
        .m0_fieldScriptFlags = scriptFlags,
        .m4_flags = flags,
        .m8_currentWalkMeshTriangle = { 0 },
        .m10_walkmeshId = 0,
        .m20_position = { 2 << 16, 0, 2 << 16 },
        .m30_stepVector = { 4 << 16, 0, 3 << 16 },
    };
    SVECTOR edge[2] = { { -1, -2, -3, -4 }, { -5, -6, -7, -8 } };
    SVECTOR hit = { -9, -10, -11, -12 };
    u8 savedNoUpdates = op9DVar1.m48_noUpdatesToPartyMembers;
    s32 status;

    op9DVar1.m48_noUpdatesToPartyMembers = 0;
    status = updateEntityEventCode3Sub4Sub1(&actor.m30_stepVector, &actor.m20_position,
                                           &actor, edge, &hit, -1);
    op9DVar1.m48_noUpdatesToPartyMembers = savedNoUpdates;

    CHECK(status == expectedStatus);
    CHECK(hit.vx == 6 && hit.vy == 0 && hit.vz == 5 && hit.pad == -12);
    if (expectedStatus == 0) {
        CHECK(edge[0].vx == -1 && edge[0].vy == -2 && edge[0].vz == -3 && edge[0].pad == -4);
        CHECK(edge[1].vx == -5 && edge[1].vy == -6 && edge[1].vz == -7 && edge[1].pad == -8);
    } else {
        CHECK(edge[0].vx == 0 && edge[0].vy == 0 && edge[0].vz == 8 && edge[0].pad == -4);
        CHECK(edge[1].vx == 8 && edge[1].vy == 0 && edge[1].vz == 0 && edge[1].pad == -8);
    }
    return 0;
}

/* Linked step from (2,2) to (6,5) on triangle 1: only mode 0 samples the destination
 * plane into hit.vy; mode -1 leaves the 0 it wrote. Fresh outputs for each call. */
static int checkProbeSlope(s32 mode, s16 expectedY) {
    sFieldScriptEntity actor = {
        .m8_currentWalkMeshTriangle = { 0 },
        .m10_walkmeshId = 0,
        .m20_position = { 2 << 16, 0, 2 << 16 },
        .m30_stepVector = { 4 << 16, 0, 3 << 16 },
    };
    SVECTOR edge[2] = { { -1, -2, -3, -4 }, { -5, -6, -7, -8 } };
    SVECTOR hit = { -9, -10, -11, -12 };
    u8 savedNoUpdates = op9DVar1.m48_noUpdatesToPartyMembers;
    s32 status;

    op9DVar1.m48_noUpdatesToPartyMembers = 0;
    status = updateEntityEventCode3Sub4Sub1(&actor.m30_stepVector, &actor.m20_position,
                                           &actor, edge, &hit, mode);
    op9DVar1.m48_noUpdatesToPartyMembers = savedNoUpdates;

    CHECK(status == 0);
    CHECK(hit.vx == 6 && hit.vy == expectedY && hit.vz == 5);
    CHECK(edge[0].vx == -1 && edge[0].vy == -2 && edge[0].vz == -3 && edge[0].pad == -4);
    CHECK(edge[1].vx == -5 && edge[1].vy == -6 && edge[1].vz == -7 && edge[1].pad == -8);
    return 0;
}

#ifdef XG_FIELDWALKMESH_MOVE_CHECK
static int checkLayerSelection(u32 flags, s32 startY, s32 elevation,
                               s16 expectedLayer, s32 expectedY, u32 expectedMaterial) {
    sFieldScriptEntity script = {
        .m4_flags = flags,
        .m8_currentWalkMeshTriangle = { 0, 0, 0, -1 },
        .m10_walkmeshId = 0,
        .m20_position = { 2 << 16, startY << 16, 2 << 16 },
        .m30_stepVector = { 4 << 16, 0, 3 << 16 },
        .m72_elevation = elevation,
    };
    SpriteActorCore sprite = {
        .m0_position = { 2 << 16, startY << 16, 2 << 16 },
        .m84_maxY = elevation,
    };
    sFieldEntity actor = {
        .m4_pVramSpriteSheet = &sprite,
        .mC_matrix = { .t = { 2, startY, 2 } },
        .m4C_scriptEntity = &script,
    };
    D_800AFB10 = &actor;
    fieldSceneState.m290_actorArray = &actor;
    s32 status = EntityMoveCheck1(0, startY, &actor, &script, 0);
    D_800AFB10 = NULL;
    fieldSceneState.m290_actorArray = NULL;

    CHECK(status == 0);
    CHECK(script.m10_walkmeshId == expectedLayer);
    CHECK(sprite.m84_maxY == expectedY);
    CHECK(script.m14_currentTriangleFlag == expectedMaterial);
    CHECK(actor.mC_matrix.t[0] == 6 && actor.mC_matrix.t[1] == expectedY &&
          actor.mC_matrix.t[2] == 5);
    CHECK(script.m20_position.vx == (6 << 16) && script.m20_position.vy == (expectedY << 16) &&
          script.m20_position.vz == (5 << 16));
    CHECK(sprite.m0_position.vx == (6 << 16) && sprite.m0_position.vy == (expectedY << 16) &&
          sprite.m0_position.vz == (5 << 16));
    CHECK(script.m8_currentWalkMeshTriangle[0] == 1 && script.m8_currentWalkMeshTriangle[1] == 1 &&
          script.m8_currentWalkMeshTriangle[2] == 1);
    return 0;
}

static int checkLayerOverlap(s16 height, s32 expectedX, s32 expectedZ, s16 expectedTriangle) {
    sFieldScriptEntity script = {
        .m8_currentWalkMeshTriangle = { 0, 0, 0, -1 },
        .m10_walkmeshId = 0,
        .m18_boundingVolume = { 0, height, 0 },
        .m20_position = { 2 << 16, 20 << 16, 2 << 16 },
        .m30_stepVector = { 4 << 16, 0, 3 << 16 },
        .m72_elevation = 20,
    };
    SpriteActorCore sprite = {
        .m0_position = { 2 << 16, 20 << 16, 2 << 16 },
        .m84_maxY = 20,
    };
    sFieldEntity actor = {
        .m4_pVramSpriteSheet = &sprite,
        .mC_matrix = { .t = { 2, 20, 2 } },
        .m4C_scriptEntity = &script,
    };
    D_800AFB10 = &actor;
    fieldSceneState.m290_actorArray = &actor;
    s32 status = EntityMoveCheck1(0, 20, &actor, &script, 0);
    D_800AFB10 = NULL;
    fieldSceneState.m290_actorArray = NULL;

    CHECK(status == 0);
    CHECK(script.m10_walkmeshId == 0);
    CHECK(sprite.m84_maxY == 20);
    CHECK(actor.mC_matrix.t[0] == expectedX && actor.mC_matrix.t[1] == 20 &&
          actor.mC_matrix.t[2] == expectedZ);
    CHECK(script.m20_position.vx == (expectedX << 16) && script.m20_position.vy == (20 << 16) &&
          script.m20_position.vz == (expectedZ << 16));
    CHECK(sprite.m0_position.vx == (expectedX << 16) && sprite.m0_position.vy == (20 << 16) &&
          sprite.m0_position.vz == (expectedZ << 16));
    CHECK(script.m8_currentWalkMeshTriangle[0] == expectedTriangle &&
          script.m8_currentWalkMeshTriangle[1] == expectedTriangle &&
          script.m8_currentWalkMeshTriangle[2] == expectedTriangle);
    return 0;
}
#endif

int main(void) {
    _Alignas(s32) SVECTOR vertices[] = {
        { 0, 7, 0, 0 }, { 0, 7, 8, 0 }, { 8, 7, 0, 0 }, { 8, 7, 8, 0 },
    };
    _Alignas(s32) sWalkMeshTriangle triangles[] = {
        { { 0, 1, 2 }, { -1, 1, -1 }, 0, 0 },
        { { 2, 1, 3 }, { 0, -1, -1 }, 0, 0 },
    };
    fieldSceneState.m2A0_walkMeshVar1 = materialFlags;
    fieldSceneState.m2A4_walkMeshTriangle[0] = (s32*)triangles;
    fieldSceneState.m2B4_walkMeshVertices[0] = (s32*)vertices;
    fieldSceneState.m2C4_walkMeshNumTrianglePerBlock[0] = 2;
    fieldSceneState.m2D4_numWalkMesh = 1;

    /* Step from (2,2) to (4,2) inside triangle 0. The active mesh keeps the
     * actor's elevation, while another mesh samples the slope at the target. */
    vertices[2].vy = 15;
    triangles[0].mD_thicknessDiv4 = 2;
    CHECK(checkSlopeStep(0, 9, 17) == 0);
    CHECK(checkSlopeStep(1, 11, 19) == 0);
    triangles[0].mD_thicknessDiv4 = 0;
    vertices[2].vy = 7;

    CHECK(checkStep(2, 6, 0, 0) == 0); /* On the shared edge. */
    CHECK(checkStep(6, 5, 0, 1) == 0); /* Across the shared edge. */
    CHECK(checkCandidateStep(7, 7) == 0);
    triangles[1].mD_thicknessDiv4 = 2;
    CHECK(checkCandidateStep(7, 15) == 0);
    triangles[1].mD_thicknessDiv4 = 0;
    vertices[3].vy = 15; /* Only the destination triangle references this vertex. */
    CHECK(checkCandidateStep(10, 10) == 0);
    vertices[3].vy = 7;

    /* The destination material's 0x800000 bit yields the 0x7FFFFFFF sentinel the caller
     * sorts last, unless m4_flags bit walkmeshId+3 exempts the actor; never a rejection. */
    {
        u8 savedNoUpdates = op9DVar1.m48_noUpdatesToPartyMembers;
        s32 material = triangles[1].mC_indexInWalkmeshData1;
        op9DVar1.m48_noUpdatesToPartyMembers = 0;
        materialFlags[material] |= 0x800000;
        int sentinel = checkAltitudeSentinel(0, 0x7FFFFFFF);
        int exempt = checkAltitudeSentinel(1u << 3, 7);
        materialFlags[material] &= ~0x800000;
        op9DVar1.m48_noUpdatesToPartyMembers = savedNoUpdates;
        CHECK(sentinel == 0);
        CHECK(exempt == 0);
    }

    /* Same-mesh altitude source (xg-ob5b): plane height for a zero step, m72_elevation
     * for a vertical-only step. Material 0 is plain and the plane is flat at Y=7. */
    {
        CHECK(triangles[0].mC_indexInWalkmeshData1 == 0 && materialFlags[0] == 0);
        CHECK(triangles[0].mD_thicknessDiv4 == 0);
        CHECK(vertices[0].vy == 7 && vertices[1].vy == 7 && vertices[2].vy == 7);
        CHECK(checkSameMeshAltitude(0, 0, 0, 7) == 0);
        CHECK(checkSameMeshAltitude(0, 1 << 16, 0, 9) == 0);
    }

    triangles[0].m6_connectivity[1] = -1;
    CHECK(checkStep(6, 5, -1, triangleSentinel) == 0); /* Across the disconnected edge. */

    for (int i = 0; i < 4; i++) {
        vertices[i].vy = 0;
    }
    triangles[1].mC_indexInWalkmeshData1 = 1;
    CHECK(checkProbe(1, -1) == 0);
    CHECK(checkProbe(0, -1) == 0);
    triangles[0].m6_connectivity[1] = 1;
    CHECK(checkProbe(1, 0) == 0);
    CHECK(checkProbe(0, 0) == 0);

    /* Keep the edge linked and block the step only through the destination material. */
    materialFlags[1] |= 0x800000;
    int materialProbe = checkProbe(0, -1);
    materialFlags[1] &= ~0x800000;
    CHECK(materialProbe == 0);

    /* Actor-class material bits (xg-rv31): with the edge still linked, the step is
     * rejected only when the actor's flags overlap the destination material, and
     * m4_flags bit 3 (walkmesh 0) masks the material off entirely. */
    {
        s32 material = triangles[1].mC_indexInWalkmeshData1;
        s32 savedMaterial = materialFlags[material];
        CHECK(triangles[0].m6_connectivity[1] == 1 && material == 1);
        materialFlags[material] = 0x108;
        int classA = checkProbeActorMaterial(1u << 9, 0, -1);
        int classNone = checkProbeActorMaterial(0, 0, 0);
        materialFlags[material] = 0x120;
        int classB = checkProbeActorMaterial(1u << 8, 0, -1);
        int classBypass = checkProbeActorMaterial(1u << 8, 1u << 3, 0);
        /* Isolate each mask bit and shift. First check, (flags>>9&3) & material>>3:
         * 1<<10 gives 2, 0x110>>3 = 0x22 overlaps it (an &1 mask or a >>8 shift, 0x110>>8
         * = 1, would accept); the second check sees 4 & 8 = 0. 1<<11 gives 4, outside &3,
         * against 0x120>>3 = 0x24 (a wider mask would reject). */
        materialFlags[material] = 0x110;
        int classA2 = checkProbeActorMaterial(1u << 10, 0, -1);
        materialFlags[material] = 0x120;
        int classAOut = checkProbeActorMaterial(1u << 11, 0, 0);
        /* Second check, (flags>>8&7) & material>>5: 1<<9 gives 2 against 0x140>>5 = 0xA,
         * 1<<10 gives 4 against 0x180>>5 = 0xC (an &5 or &3 mask, or a >>8 shift giving 1,
         * would accept); the first check sees 1 & 0x28 and 2 & 0x30, both 0. 1<<11 gives
         * 8, outside &7, against 0x100>>5 = 8 (a wider mask would reject). */
        materialFlags[material] = 0x140;
        int classB2 = checkProbeActorMaterial(1u << 9, 0, -1);
        materialFlags[material] = 0x180;
        int classB4 = checkProbeActorMaterial(1u << 10, 0, -1);
        materialFlags[material] = 0x100;
        int classBOut = checkProbeActorMaterial(1u << 11, 0, 0);
        materialFlags[material] = savedMaterial;
        CHECK(classA == 0);
        CHECK(classNone == 0);
        CHECK(classB == 0);
        CHECK(classBypass == 0);
        CHECK(classA2 == 0);
        CHECK(classAOut == 0);
        CHECK(classB2 == 0);
        CHECK(classB4 == 0);
        CHECK(classBOut == 0);
        CHECK(materialFlags[material] == 0x100);
    }

    /* Mode 0 writes the destination slope height (the selector's 10 at (6,5), xg-li44). */
    {
        SVECTOR savedVertices[4];
        for (int i = 0; i < 4; i++) {
            savedVertices[i] = vertices[i];
            vertices[i].vy = 7;
        }
        vertices[3].vy = 15;
        int slopeMode0 = checkProbeSlope(0, 10);
        int slopeModeNone = checkProbeSlope(-1, 0);
        for (int i = 0; i < 4; i++) {
            vertices[i] = savedVertices[i];
        }
        CHECK(slopeMode0 == 0);
        CHECK(slopeModeNone == 0);
    }

    /* Corner tie-break: triangle 0 is linked {-1, 1, -1} here, so both edges at vertex 0
     * are unlinked and the probe stops on whichever edge the tie-break picks. */
    {
        static const SVECTOR v0 = { 0, 0, 0, 0 }, v1 = { 0, 0, 8, 0 }, v2 = { 8, 0, 0, 0 };
        CHECK(triangles[0].m6_connectivity[0] == -1 && triangles[0].m6_connectivity[1] == 1 &&
              triangles[0].m6_connectivity[2] == -1);
        /* To (-1,-3): NormalClip(vert0, end, start) < 0, edge 2->0. */
        CHECK(checkCornerProbe(-3, -5, &v2, &v0) == 0);
        /* To (-3,-1): NormalClip(vert0, end, start) >= 0, edge 0->1. */
        CHECK(checkCornerProbe(-5, -3, &v0, &v1) == 0);
    }

#ifdef XG_FIELDWALKMESH_MOVE_CHECK
    {
        _Alignas(s32) SVECTOR layerVertices[3][4] = {
            { { 0, 6, 0, 0 }, { 0, 6, 8, 0 }, { 8, 6, 0, 0 }, { 8, 6, 8, 0 } },
            { { 0, 12, 0, 0 }, { 0, 12, 8, 0 }, { 8, 12, 0, 0 }, { 8, 12, 8, 0 } },
            { { 0, 20, 0, 0 }, { 0, 20, 8, 0 }, { 8, 20, 0, 0 }, { 8, 20, 8, 0 } },
        };
        _Alignas(s32) sWalkMeshTriangle layerTriangles[3][2];
        /* The three floors share topology. The final count slot is for the camera mesh. */
        triangles[1].mC_indexInWalkmeshData1 = 0;
        fieldSceneState.m2D4_numWalkMesh = 4;
        for (int layer = 0; layer < 3; layer++) {
            layerTriangles[layer][0] = triangles[0];
            layerTriangles[layer][1] = triangles[1];
            walkMeshTriangle[layer] = layerTriangles[layer];
            fieldSceneState.m2A4_walkMeshTriangle[layer] = (s32*)layerTriangles[layer];
            fieldSceneState.m2B4_walkMeshVertices[layer] = (s32*)layerVertices[layer];
            fieldSceneState.m2C4_walkMeshNumTrianglePerBlock[layer] = 2;
        }

        /* Masking layer 0 leaves layer 1 eligible at exactly the actor's Y. */
        CHECK(checkLayerSelection(0, 12, 6, 0, 6, 0) == 0);
        CHECK(checkLayerSelection(1, 12, 6, 1, 12, 0) == 0);

        /* Equal candidate heights keep layer 1 ahead of layer 2. Their destination
         * materials identify the winner even though both land at Y=8. */
        const s16 floorY[] = { 20, 8, 8 };
        for (int layer = 0; layer < 3; layer++) {
            for (int vertex = 0; vertex < 4; vertex++) {
                layerVertices[layer][vertex].vy = floorY[layer];
            }
            layerTriangles[layer][1].mC_indexInWalkmeshData1 = layer;
        }
        CHECK(checkLayerSelection(0, 8, 20, 1, 8, 0x100) == 0);

        /* Sorting puts layer 2's (12,16) pair between (4,4) and (20,20).
         * At Y=20, height 4 clears its upper bound exactly, while height 5 overlaps. */
        const s16 overlapFloorY[] = { 20, 4, 12 };
        for (int layer = 0; layer < 3; layer++) {
            for (int vertex = 0; vertex < 4; vertex++) {
                layerVertices[layer][vertex].vy = overlapFloorY[layer];
            }
            layerTriangles[layer][1].mC_indexInWalkmeshData1 = 0;
            layerTriangles[layer][1].mD_thicknessDiv4 = (layer == 2);
        }
        CHECK(checkLayerOverlap(4, 6, 5, 1) == 0);
        CHECK(checkLayerOverlap(5, 2, 2, 0) == 0);
    }
#endif

    printf("fieldwalkmeshtest: walkmesh movement checks passed (%d checks)\n", checks);
    return 0;
}
