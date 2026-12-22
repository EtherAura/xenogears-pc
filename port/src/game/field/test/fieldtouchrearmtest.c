#include <stdlib.h>

#include "field/field.h"
#include "main/debug_font.h"
#include "../../../test/check.h"

void startScriptsForCollisions(s32 index, sFieldEntity* playerEntity, sFieldScriptEntity* player);
s32 executeFieldScript(s32 maxCycles);
void OP_STOP(void);

sFieldEntity* D_800AFB10;
s32 g_totalActors;
u16 padButtonForDialogs;
s16 windowOpenBF;
s32 startScriptsForCollisionsVar0;
s32 fieldDebugDisable = 1;
s32 fieldDebugLinesVisible;

sFieldScriptEntity* pCurrentFieldScriptActor;
u8* pCurrentFieldScriptFile;
s32 currentFieldActorId;
s32 currentScriptFinished;
s32 g_breakCurrentScript;
s32 fieldExectuteMaxCycles;
s32 fieldExecuteVar1;
s32 fieldExecuteVar2;
s32 fieldExecuteVar3;
s32 fieldChangePrevented;
s32 fieldMapNumber;
void (*fieldScriptOpcodes[256])(void) = { [0x00] = OP_STOP };

static int checks;
static int entryLookups;
static s32 lookupActor;
static s32 lookupScript;

enum { player = 0, target = 1, actorCount = 2, entryPC = 0x234 };

/* Observe lookups from the collision scan at the script data boundary. */
u16 __wrap_getScriptEntryPoint(s32 actor, s32 script) {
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

void sprintf_screen(const char* fmt, ...) {
    (void)fmt;
    abort();
}

static void initActors(sFieldEntity actors[actorCount], sFieldScriptEntity scripts[actorCount]) {
    scripts[player].m74_touchedActor = 0xFF;
    for (int i = 0; i < actorCount; i++) {
        actors[i].m4C_scriptEntity = &scripts[i];
        for (int j = 0; j < 8; j++) {
            sFieldScriptEntityScriptSlot* slot = &scripts[i].m8C_scriptSlots[j];
            slot->m0_scriptPC = 0x100 + j;
            slot->m3_scriptIndex = 0xFF;
            slot->m4_x12_priority = 0xF;
        }
    }
}

static int checkQueued(const sFieldScriptEntityScriptSlot* slot) {
    CHECK(slot->m3_scriptIndex == 3);
    CHECK(slot->m4_x12_priority == 4);
    CHECK(slot->m0_scriptPC == entryPC);
    return 0;
}

static int checkFree(const sFieldScriptEntityScriptSlot* slot) {
    CHECK(slot->m3_scriptIndex == 0xFF);
    CHECK(slot->m4_x12_priority == 0xF);
    return 0;
}

static void runStop(sFieldScriptEntity* actor) {
    /* Supply the selected slot and PC as the scheduler would. */
    actor->mCE_currentScriptSlot = 0;
    actor->mCC_scriptPC = actor->m8C_scriptSlots[0].m0_scriptPC;
    currentScriptFinished = 0;
    executeFieldScript(1);
}

int main(void) {
    sFieldScriptEntity scripts[actorCount] = {0};
    sFieldEntity actors[actorCount] = {0};
    u8 script[] = { [entryPC] = 0x00 }; /* One-byte STOP entry. */
    sFieldScriptEntityScriptSlot* slot = &scripts[target].m8C_scriptSlots[0];

    initActors(actors, scripts);
    D_800AFB10 = actors;
    g_totalActors = actorCount;
    pCurrentFieldScriptActor = &scripts[target];
    currentFieldActorId = target;
    pCurrentFieldScriptFile = script;
    scripts[target].m20_position.vx = 4 << 16;
    scripts[target].m106_currentRotation = 0x0100;

    startScriptsForCollisions(player, &actors[player], &scripts[player]);
    CHECK(entryLookups == 1);
    CHECK(lookupActor == target && lookupScript == 3);
    CHECK(checkQueued(slot) == 0);
    CHECK((u16)scripts[target].m104_rotation == 0x8100);
    CHECK((u16)scripts[target].m106_currentRotation == 0x8100);

    startScriptsForCollisions(player, &actors[player], &scripts[player]);
    CHECK(entryLookups == 1);
    CHECK(checkQueued(slot) == 0);
    for (int j = 1; j < 8; j++) {
        CHECK(checkFree(&scripts[target].m8C_scriptSlots[j]) == 0);
    }

    runStop(&scripts[target]);
    CHECK(checkFree(slot) == 0);
    startScriptsForCollisions(player, &actors[player], &scripts[player]);
    CHECK(entryLookups == 2);
    CHECK(checkQueued(slot) == 0);

    scripts[target].m20_position.vx = 32 << 16;
    startScriptsForCollisions(player, &actors[player], &scripts[player]);
    CHECK(entryLookups == 2);
    CHECK(checkQueued(slot) == 0);

    runStop(&scripts[target]);
    CHECK(checkFree(slot) == 0);
    startScriptsForCollisions(player, &actors[player], &scripts[player]);
    CHECK(entryLookups == 2);
    CHECK(checkFree(slot) == 0);

    scripts[target].m20_position.vx = 4 << 16;
    startScriptsForCollisions(player, &actors[player], &scripts[player]);
    CHECK(entryLookups == 3);
    CHECK(lookupActor == target && lookupScript == 3);
    CHECK(checkQueued(slot) == 0);

    printf("fieldtouchrearmtest: %d checks passed\n", checks);
    return 0;
}
