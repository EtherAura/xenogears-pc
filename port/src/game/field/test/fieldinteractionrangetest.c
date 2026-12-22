#include <stdlib.h>

#include "field/field.h"
#include "../../../test/check.h"

void startScriptsForCollisions(s32 index, sFieldEntity* playerEntity, sFieldScriptEntity* playerScript);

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

enum { player, target, actorCount, entryPC = 0x234, emptyScript = 0xFF, emptyPriority = 0xF };

typedef struct {
    int x;
    int y;
    int height;
    u16 actionEdge;
    int lookups;
    int script;
    int priority;
} RangeCase;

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

static int checkRange(const RangeCase* scenario) {
    sFieldEntity actors[actorCount] = {0};
    sFieldScriptEntity scripts[actorCount] = {0};

    for (int i = 0; i < actorCount; i++) {
        actors[i].m4C_scriptEntity = &scripts[i];
        scripts[i].m74_touchedActor = 0xFF;
        for (int j = 0; j < 8; j++) {
            sFieldScriptEntityScriptSlot* slot = &scripts[i].m8C_scriptSlots[j];
            slot->m0_scriptPC = 0xFFFF;
            slot->m3_scriptIndex = emptyScript;
            slot->m4_x12_priority = emptyPriority;
        }
    }
    /* Zero rotation faces +X. Zero radii and offsets isolate the radial thresholds. */
    scripts[target].m20_position.vx = scenario->x << 16;
    scripts[target].m20_position.vy = scenario->y << 16;
    scripts[target].m18_boundingVolume[1] = scenario->height;

    D_800AFB10 = actors;
    g_totalActors = actorCount;
    padButtonForDialogs = scenario->actionEdge;
    windowOpenBF = 0;
    startScriptsForCollisionsVar0 = 0;
    fieldDebugLinesVisible = 0;
    entryLookups = 0;
    lookupActor = lookupScript = -1;
    startScriptsForCollisions(player, &actors[player], &scripts[player]);

    CHECK(entryLookups == scenario->lookups);
    if (scenario->lookups) {
        CHECK(lookupActor == target);
        CHECK(lookupScript == scenario->script);
    }
    for (int i = 0; i < actorCount; i++) {
        for (int j = 0; j < 8; j++) {
            const sFieldScriptEntityScriptSlot* slot = &scripts[i].m8C_scriptSlots[j];
            int queued = scenario->lookups && i == target && j == 0;
            CHECK(slot->m0_scriptPC == (queued ? entryPC : 0xFFFF));
            CHECK(slot->m3_scriptIndex == (queued ? scenario->script : emptyScript));
            CHECK(slot->m4_x12_priority == (queued ? scenario->priority : emptyPriority));
        }
    }
    return 0;
}

int main(void) {
    static const RangeCase cases[] = {
        /* X, Y, height, action edge, lookups, script, priority */
        { 7, 0, 0,    0, 1, 3, 4 },
        { 8, 0, 0,    0, 0, emptyScript, emptyPriority },
        {31, 0, 0, 0x20, 1, 2, 3 },
        {32, 0, 0, 0x20, 0, emptyScript, emptyPriority },
        { 4, 4, 4,    0, 1, 3, 4 },
        { 4, 5, 4,    0, 0, emptyScript, emptyPriority },
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const RangeCase* scenario = &cases[i];
        if (checkRange(scenario) != 0) {
            fprintf(stderr, "X=%d Y=%d height=%d action edge=0x%x\n",
                    scenario->x, scenario->y, scenario->height, (unsigned)scenario->actionEdge);
            return 1;
        }
    }
    printf("fieldinteractionrangetest: %d checks passed\n", checks);
    return 0;
}
