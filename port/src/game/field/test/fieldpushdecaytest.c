#include <stdlib.h>

#include "field/field.h"
#include "main/sprite.h"
#include "pc_gameplay.h"
#include "pc_slide.h"
#include "../../../test/check.h"

void updateEntityEventCode3(s32 index, sFieldEntity* actor, sFieldScriptEntity* script);

s32 updateEntityEventCode3Var0;
s32 updateEntityEventCode3Var1;
s32 updateEntityEventCode3Var2 = 1;

/* Link dependencies for inactive movement and animation paths. */
sFieldEntity* D_800AFB10;
FieldBss_800AF880 fieldSceneState;
FieldBss_800B2184 op9DVar1;
s32 g_playerControlledActor;
s32 partyFieldActorIds[3];
s32 playerCanRun;
s32* walkMeshVar1;
sWalkMeshTriangle* walkMeshTriangle[4];
sLoadedMechas* loadedMechas[10];
u8 updateEntityEventCode4Table0[16];

int pcFieldRunHeld(void) {
    abort();
}

#if FIELD_PUSH_DECAY_ENHANCED
s32 pcFieldTimeScale(s32 base) {
    (void)base;
    abort();
}
#endif

s32 getAngleSin(s32 angle) {
    (void)angle;
    abort();
}

s32 getAngleCos(s32 angle) {
    (void)angle;
    abort();
}

void spriteActorSetDirection(SpriteActorCore* actor, s32 direction) {
    (void)actor;
    (void)direction;
    abort();
}

void spriteActorSetPlayingAnimation(SpriteActorCore* actor, s32 animation) {
    (void)actor;
    (void)animation;
    abort();
}

void mechaPlayAnimation(u16 index, u16 mask, s32 animation) {
    (void)index;
    (void)mask;
    (void)animation;
    abort();
}

void pcSlideEdgeAnimation(int animation, const void* array, const void* actor, int count, int stride) {
    (void)animation;
    (void)array;
    (void)actor;
    (void)count;
    (void)stride;
    abort();
}

void pcSlideEdgeLoad(SVECTOR* edge) {
    (void)edge;
    abort();
}

void pcSlideEdgeStore(SVECTOR* edge) {
    (void)edge;
    abort();
}

s32 updateEntityEventCode3Sub3(VECTOR* position, sFieldScriptEntity* script, SVECTOR* edge, s16 angle) {
    (void)position;
    (void)script;
    (void)edge;
    (void)angle;
    abort();
}

s32 updateEntityEventCode3Sub4(VECTOR* position, sFieldScriptEntity* script, SVECTOR* edge, s16 angle) {
    (void)position;
    (void)script;
    (void)edge;
    (void)angle;
    abort();
}

static int offTick;

/* No minigame match here: no second player's actor runs (pc_minigame.h). */
int pcMinigameSecondPlayerRuns(const void* actor) {
    (void)actor;
    return 0;
}

s32 pcFieldOffTick(void) {
    return offTick;
}

static int checks;
static int failures;

static void expectTick(sFieldEntity* actor, int isOffTick, u8 expected) {
    sFieldScriptEntity* script = actor->m4C_scriptEntity;
    unsigned previous = script->mE3_pushCounter;
    offTick = isOffTick;
    updateEntityEventCode3(0, actor, script);

    EXPECTF(script->mE3_pushCounter == expected, "%s tick from %#x: counter %#x, expected %#x",
            isOffTick ? "off" : "native", previous, (unsigned)script->mE3_pushCounter, (unsigned)expected);
    EXPECT(script->m30_stepVector.vx == 0 && script->m30_stepVector.vy == 0 && script->m30_stepVector.vz == 0);
    EXPECT(script->m40_externalStep.vx == 0 && script->m40_externalStep.vy == 0 && script->m40_externalStep.vz == 0);
}

int main(void) {
    SpriteActorCore sprite = {0};
    sFieldScriptEntity script = {
        .m4_flags = 1 << 3, /* Mesh 0 has no triangle flags. */
        .m10_walkmeshId = 0,
        .m74_touchedActor = 0xFF,
        .m104_rotation = 0x8000,
        .mE6_idleAnimationId = 1,
        .mE8_currentAnimationId = 1,
        .mEA_forcedAnimation = 1,
    };
    sFieldEntity actor = {
        .m4_pVramSpriteSheet = &sprite,
        .m4C_scriptEntity = &script,
    };

    script.mE3_pushCounter = 0x22;
    expectTick(&actor, 0, 0x21);
    script.mE3_pushCounter = 9;
    expectTick(&actor, 0, 8);
    expectTick(&actor, 0, 8);
    script.mE3_pushCounter = 7;
    expectTick(&actor, 0, 7);

#if FIELD_PUSH_DECAY_ENHANCED
    script.mE3_pushCounter = 9;
    expectTick(&actor, 1, 9);
    expectTick(&actor, 0, 8);
#endif

    if (failures) {
        return 1;
    }
    printf("fieldpushdecaytest (%s): %d checks passed\n", FIELD_PUSH_DECAY_ENHANCED ? "Enhanced" : "Original", checks);
    return 0;
}
