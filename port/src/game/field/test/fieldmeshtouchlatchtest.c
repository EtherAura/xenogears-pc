#include <stdlib.h>

#include "field/field.h"
#include "../../../test/check.h"

void startScriptsForCollisions(s32 index, sFieldEntity* playerEntity, sFieldScriptEntity* player);

sFieldEntity* D_800AFB10;
s32 g_totalActors;
u16 padButtonForDialogs;
s16 windowOpenBF;
s32 startScriptsForCollisionsVar0;
s32 fieldDebugDisable = 1;
s32 fieldDebugLinesVisible;

static int checks;
static int entryLookups;
static s32 lookupActor;
static s32 lookupScript;

enum { player, target, actorCount, entryPC = 0x234, meshContact = 0x100 };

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

static int checkQueued(const sFieldScriptEntityScriptSlot* slot) {
    CHECK(slot->m3_scriptIndex == 3);
    CHECK(slot->m4_x12_priority == 4);
    CHECK(slot->m0_scriptPC == entryPC);
    return 0;
}

int main(void) {
    sFieldEntity actors[actorCount] = {0};
    sFieldScriptEntity scripts[actorCount] = {0};
    SpriteActorCore playerSprite = {0};
    sFieldScriptEntity* mesh = &scripts[target];
    const sFieldScriptEntityScriptSlot* slot = &mesh->m8C_scriptSlots[0];

    for (int i = 0; i < actorCount; i++) {
        actors[i].m4C_scriptEntity = &scripts[i];
        for (int j = 0; j < 8; j++) {
            scripts[i].m8C_scriptSlots[j].m3_scriptIndex = 0xFF;
            scripts[i].m8C_scriptSlots[j].m4_x12_priority = 0xF;
        }
    }
    D_800AFB10 = actors;
    g_totalActors = actorCount;
    scripts[player].m74_touchedActor = 0xFF;
    actors[player].m4_pVramSpriteSheet = &playerSprite;
    playerSprite.mC_step.vy = 1234;
    /* Keep the target outside radial touch range and supply mesh contact directly. */
    mesh->m20_position.vx = 64 << 16;
    mesh->m4_flags = 0x80 | meshContact;
    mesh->m0_fieldScriptFlags = 0x8000000;

    startScriptsForCollisions(player, &actors[player], &scripts[player]);
    CHECK(startScriptsForCollisionsVar0 == 1);
    CHECK(playerSprite.mC_step.vy == 0);
    CHECK(entryLookups == 1);
    CHECK(lookupActor == target && lookupScript == 3);
    CHECK(checkQueued(slot) == 0);

    playerSprite.mC_step.vy = 5678;
    startScriptsForCollisions(player, &actors[player], &scripts[player]);
    CHECK(startScriptsForCollisionsVar0 == 1);
    CHECK(playerSprite.mC_step.vy == 5678);
    CHECK(entryLookups == 1);
    CHECK(checkQueued(slot) == 0);

    mesh->m4_flags &= ~meshContact;
    startScriptsForCollisions(player, &actors[player], &scripts[player]);
    CHECK(startScriptsForCollisionsVar0 == 0);
    CHECK(playerSprite.mC_step.vy == 5678);
    CHECK(entryLookups == 1);
    CHECK(checkQueued(slot) == 0);

    mesh->m4_flags |= meshContact;
    startScriptsForCollisions(player, &actors[player], &scripts[player]);
    CHECK(startScriptsForCollisionsVar0 == 1);
    CHECK(playerSprite.mC_step.vy == 0);
    CHECK(entryLookups == 1);
    CHECK(checkQueued(slot) == 0);

    printf("fieldmeshtouchlatchtest: %d checks passed\n", checks);
    return 0;
}
