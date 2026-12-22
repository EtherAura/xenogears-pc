#include <stdlib.h>

#include "field/field.h"
#include "../../../test/check.h"

void startScriptsForCollisions(s32 index, sFieldEntity* playerEntity, sFieldScriptEntity* player);

sFieldEntity* D_800AFB10;
s32 g_totalActors;
u16 padButtonForScripts;
u16 padButtonForDialogs;
s16 windowOpenBF;
s32 startScriptsForCollisionsVar0;
s32 fieldDebugDisable = 1;
s32 fieldDebugLinesVisible;

static int checks;
static int entryLookups;
static s32 lookupActor;
static s32 lookupScript;

enum { player = 0, target = 1, actorCount = 2, entryPC = 0x234 };

u16 getScriptEntryPoint(s32 actor, s32 script) {
    entryLookups++;
    lookupActor = actor;
    lookupScript = script;
    return entryPC;
}

void setupFieldDebugBoundingBox(sFieldScriptEntity* entity) {
    (void)entity;
    abort();
}

/* No minigame match here: every touch starts its routine (pc_minigame.h). */
int pcMinigameTouched(int by, int actor, int routine) {
    (void)by;
    (void)actor;
    (void)routine;
    return 1;
}

static int checkBox(s32 targetX, u32 targetFlags, u16 actionEdge, int expectedScript, int expectedPriority) {
    sFieldEntity actors[actorCount] = {0};
    sFieldScriptEntity scripts[actorCount] = {0};

    for (int i = 0; i < actorCount; i++) {
        actors[i].m4C_scriptEntity = &scripts[i];
        for (int j = 0; j < 8; j++) {
            sFieldScriptEntityScriptSlot* slot = &scripts[i].m8C_scriptSlots[j];
            slot->m3_scriptIndex = 0xFF;
            slot->m4_x12_priority = 0xF;
        }
    }
    scripts[player].m74_touchedActor = 0xFF;
    scripts[player].m20_position.vx = 32 << 16;
    scripts[player].m20_position.vz = 32 << 16;
    scripts[player].m106_currentRotation = 0x800;
    scripts[target].m20_position.vx = targetX << 16;
    scripts[target].m20_position.vz = 32 << 16;
    scripts[target].m18_boundingVolume[0] = 12;
    scripts[target].m18_boundingVolume[2] = 12;
    scripts[target].m0_fieldScriptFlags = 0x2000;
    scripts[target].m4_flags = targetFlags;

    D_800AFB10 = actors;
    g_totalActors = actorCount;
    padButtonForScripts = 0x20;
    padButtonForDialogs = actionEdge;
    entryLookups = 0;
    lookupActor = lookupScript = -1;
    startScriptsForCollisions(player, &actors[player], &scripts[player]);

    int shouldDispatch = expectedScript != 0xFF;
    CHECK(entryLookups == shouldDispatch);
    if (shouldDispatch) {
        CHECK(lookupActor == target);
        CHECK(lookupScript == expectedScript);
    }
    for (int i = 0; i < actorCount; i++) {
        for (int j = 0; j < 8; j++) {
            const sFieldScriptEntityScriptSlot* slot = &scripts[i].m8C_scriptSlots[j];
            int dispatched = shouldDispatch && i == target && j == 0;
            CHECK(slot->m3_scriptIndex == (dispatched ? expectedScript : 0xFF));
            CHECK(slot->m4_x12_priority == (dispatched ? expectedPriority : 0xF));
            CHECK(slot->m0_scriptPC == (dispatched ? entryPC : 0));
        }
    }
    return 0;
}

int main(void) {
    /* The player faces away from the target. Only flagged talk checks facing. */
    CHECK(checkBox(56, 0x40000, 0x20, 0xFF, 0xF) == 0);
    CHECK(checkBox(56, 0, 0x20, 2, 3) == 0);

    /* Held action without a fresh edge allows touch inside the expanded box. */
    CHECK(checkBox(56, 0x40000, 0, 3, 4) == 0);
    CHECK(checkBox(61, 0x40000, 0, 0xFF, 0xF) == 0);

    printf("fieldinteractionboxtest: %d checks passed\n", checks);
    return 0;
}
