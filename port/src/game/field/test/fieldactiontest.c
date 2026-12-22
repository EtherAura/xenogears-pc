#include <stdlib.h>
#include <string.h>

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

enum { player = 0, target = 1, later = 2, actorCount = 3, entryPC = 0x234 };
enum SlotCase { firstUsable, duplicate, allUnavailable };
enum ActionCase { heldOnly, bothEligible, earlierDisabled, earlierTouched };

/* Observe the lookup at the boundary to the field's script data. */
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

static void initActors(sFieldEntity actors[actorCount], sFieldScriptEntity scripts[actorCount]) {
    scripts[player].m74_touchedActor = 0xFF;
    for (int i = 0; i < actorCount; i++) {
        actors[i].m4C_scriptEntity = &scripts[i];
        for (int j = 0; j < 8; j++) {
            sFieldScriptEntityScriptSlot* slot = &scripts[i].m8C_scriptSlots[j];
            slot->m0_scriptPC = 0x100 + j;
            slot->m2_delay = j + 1;
            slot->m3_scriptIndex = 0xFF;
            slot->m4_x12_priority = 0xF;
        }
    }
}

static int checkDispatch(enum SlotCase scenario) {
    sFieldScriptEntity scripts[actorCount] = {0};
    sFieldEntity actors[actorCount] = {0};
    sFieldScriptEntityScriptSlot expected[actorCount][8];
    int shouldDispatch = scenario == firstUsable;

    initActors(actors, scripts);
    /* Both actors are ahead, between touch range (8) and talk range (32). */
    scripts[target].m20_position.vx = 16 << 16;
    scripts[later].m20_position.vx = 24 << 16;
    scripts[target].m12C_x9 = 7;
    scripts[later].m12C_x9 = 7;

    sFieldScriptEntityScriptSlot* slots = scripts[target].m8C_scriptSlots;
    slots[0].m4_x16 = 1;
    if (scenario == duplicate) {
        slots[7].m3_scriptIndex = 2;
        slots[7].m4_x12_priority = 3;
    }
    if (scenario == allUnavailable) {
        for (int j = 1; j < 8; j++) {
            slots[j].m4_x12_priority = 7;
            slots[j].m3_scriptIndex = 1;
        }
    }
    for (int i = 0; i < actorCount; i++) {
        memcpy(expected[i], scripts[i].m8C_scriptSlots, sizeof expected[i]);
    }
    if (shouldDispatch) {
        expected[target][1].m0_scriptPC = entryPC;
        expected[target][1].m3_scriptIndex = 2;
        expected[target][1].m4_x12_priority = 3;
    }

    D_800AFB10 = actors;
    g_totalActors = actorCount;
    padButtonForDialogs = 0x20; /* Fresh action edge supplied to dispatch. */
    windowOpenBF = 0;
    entryLookups = 0;
    lookupActor = lookupScript = -1;
    startScriptsForCollisions(player, &actors[player], &scripts[player]);

    /* Facing updates when the talk press is consumed, before slot selection. */
    CHECK(scripts[target].m12C_x9 == 0);
    CHECK(scripts[later].m12C_x9 == 7);
    CHECK(entryLookups == shouldDispatch);
    if (shouldDispatch) {
        CHECK(lookupActor == target);
        CHECK(lookupScript == 2);
    }
    for (int i = 0; i < actorCount; i++) {
        CHECK(memcmp(scripts[i].m8C_scriptSlots, expected[i], sizeof expected[i]) == 0);
    }
    return 0;
}

static int checkActionOrder(enum ActionCase scenario, int expectedActor) {
    sFieldScriptEntity scripts[actorCount] = {0};
    sFieldEntity actors[actorCount] = {0};

    initActors(actors, scripts);
    /* Both NPCs are ahead and within talk range, with the farther NPC first. */
    scripts[target].m20_position.vx = 36 << 16;
    scripts[later].m20_position.vx = 32 << 16;
    for (int i = 0; i < actorCount; i++) {
        scripts[i].m1E_collisionRadius = 8;
        scripts[i].m18_boundingVolume[1] = 8;
    }
    if (scenario == earlierDisabled) {
        scripts[target].m0_fieldScriptFlags = 1;
    }
    if (scenario == earlierTouched) {
        scripts[player].m74_touchedActor = target;
    }

    D_800AFB10 = actors;
    g_totalActors = actorCount;
    padButtonForScripts = 0x20; /* Held in all cases. */
    padButtonForDialogs = scenario == heldOnly ? 0 : 0x20;
    windowOpenBF = 0;
    entryLookups = 0;
    lookupActor = lookupScript = -1;
    startScriptsForCollisions(player, &actors[player], &scripts[player]);

    CHECK(entryLookups == (expectedActor >= 0));
    if (expectedActor >= 0) {
        CHECK(lookupActor == expectedActor);
        CHECK(lookupScript == 2);
    }
    for (int i = 0; i < actorCount; i++) {
        for (int j = 0; j < 8; j++) {
            const sFieldScriptEntityScriptSlot* slot = &scripts[i].m8C_scriptSlots[j];
            int dispatched = i == expectedActor && j == 0;
            CHECK(slot->m3_scriptIndex == (dispatched ? 2 : 0xFF));
            CHECK(slot->m4_x12_priority == (dispatched ? 3 : 0xF));
        }
    }
    return 0;
}

int main(void) {
    CHECK(checkDispatch(firstUsable) == 0);
    puts("first usable slot passed");
    CHECK(checkDispatch(duplicate) == 0);
    puts("duplicate talk script passed");
    CHECK(checkDispatch(allUnavailable) == 0);
    puts("all slots unavailable passed");
    CHECK(checkActionOrder(heldOnly, -1) == 0);
    puts("held action without press passed");
    CHECK(checkActionOrder(bothEligible, target) == 0);
    puts("fresh press selects earlier, farther actor passed");
    CHECK(checkActionOrder(earlierDisabled, later) == 0);
    puts("fresh press skips disabled earlier actor passed");
    CHECK(checkActionOrder(earlierTouched, later) == 0);
    puts("fresh press skips touched earlier actor passed");
    printf("fieldactiontest: %d checks passed\n", checks);
    return 0;
}
