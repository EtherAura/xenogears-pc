#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "main/debug_font.h"
#include "main/game_state.h"
#include "../../../test/check.h"
#include <string.h>

void OP_STOP(void);
void OP_JUMP_IF(void);
void OP_JUMP(void);
void OP_CALL(void);
void OP_RETURN(void);
void OP_WAIT(void);
void OP_8B(void);
void OP_8C(void);
void OP_8D(void);
void OP_IF_CHARACTER_IN_PARTY(void);
void OP_IF_CHARACTER_IN_AVAILABLE_PARTY(void);
void OP_ADD_TO_AVAILABLE_PARTY(void);
void OP_REMOVE_FROM_AVAILABLE_PARTY(void);
s32 addItem(s32 item);
void OP_34(void);
void OP_SET_VARBIT_TRUE(void);
void OP_SET_CURRENT_ACTOR_ROTATION(void);
s32 executeFieldScript(s32 maxCycles);
void exectueEntitiesUpdateFunction(void);

s16 fieldVars[0x400];
u16 actorDirectionTable[0x58] = {
    [2] = 0x025A,
    [4] = 0x049B, /* Decoy if index 12 is masked to eight directions. */
    [12] = 0x0C37,
};
sFieldScriptEntity* pCurrentFieldScriptActor;
u8* pCurrentFieldScriptFile;
FieldScriptData* rawFieldScriptData;
sFieldState D_800AFA54;
sFieldEntity* pCurrentFieldEntity;
s32 g_totalActors;
s32 onlyUpdateDirector;
s32 playerCanRun;
s32 numDialogWindowsCreatedThisFrame;
s32 fieldExecuteVar1;
s32 fieldExecuteVar2;
s32 fieldExecuteVar3;
s32 fieldChangePrevented;
s32 currentFieldActorId;
u8 noUpdatesToPartyMembers;
s32 partyFieldActorIds[3];
s32 currentScriptFinished;
s32 g_breakCurrentScript;
s32 fieldExectuteMaxCycles;
s32 fieldDebugDisable;
s32 fieldMapNumber;
GameState* pKernelGameState;
s32 currentParty[3];
u32 pcSlideEdgeStack[4];
void (*fieldScriptOpcodes[256])(void) = {
    [0x00] = OP_STOP,
    [0x01] = OP_JUMP,
    [0x05] = OP_CALL,
    [0x0D] = OP_RETURN,
    [0x26] = OP_WAIT,
    [0x34] = OP_34,
    [0x3A] = OP_SET_VARBIT_TRUE,
    [0x69] = OP_SET_CURRENT_ACTOR_ROTATION,
    [0x8B] = OP_8B,
    [0x8C] = OP_8C,
    [0x8D] = OP_8D,
    [0x91] = OP_IF_CHARACTER_IN_PARTY,
    [0xB9] = OP_IF_CHARACTER_IN_AVAILABLE_PARTY,
    [0xBA] = OP_ADD_TO_AVAILABLE_PARTY,
    [0xBB] = OP_REMOVE_FROM_AVAILABLE_PARTY,
};

static int checks;
static int failures;

/* No minigame match here: no actor's turn of the script pass is another player's (pc_minigame.h). */
void pcMinigameScriptRun(int actor, int runs) {
    (void)actor;
    (void)runs;
}

void sprintf_screen(const char* fmt, ...) {
    EXPECTF(0, "unexpected sprintf_screen call (%s)", fmt);
}

static void testCallReturnContinuation(void) {
    enum { startPC = 0x0004, returnPC = 0x0007, jumpPC = 0x0018, subroutinePC = 0x0120 };
    u8 script[] = {
        [startPC] = 0x05, 0x20, 0x01,
        [returnPC] = 0x01, 0x18, 0x00,
        [subroutinePC] = 0x0D,
    };
    static const struct {
        const char* opcode;
        u16 pc;
        unsigned depth;
    } expected[] = {
        { "CALL", subroutinePC, 1 },
        { "RETURN", returnPC, 0 },
        { "JUMP", jumpPC, 0 },
    };
    sFieldScriptEntity actor = { .mCC_scriptPC = startPC };
    FieldScriptData header = { 0 };

    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;
    fieldExecuteVar1 = 0;
    g_breakCurrentScript = 0;
    currentScriptFinished = 1; /* Keep the one-opcode cycle budget. */

    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        int priorFailures = failures;

        executeFieldScript(1);
        EXPECTF(actor.mCC_scriptPC == expected[i].pc && actor.m12C_x6_stackDepth == expected[i].depth,
                "%s: expected PC 0x%04X and depth %u, got PC 0x%04X and depth %u",
                expected[i].opcode, (unsigned)expected[i].pc, expected[i].depth,
                (unsigned)actor.mCC_scriptPC, (unsigned)actor.m12C_x6_stackDepth);
        EXPECTF(actor.m78_stack[0] == returnPC,
                "%s: expected stack word 0x%04X, got 0x%04X",
                expected[i].opcode, (unsigned)returnPC, (unsigned)actor.m78_stack[0]);
        EXPECTF(g_breakCurrentScript == 0 && currentScriptFinished == 1,
                "%s: expected break 0 and finished 1, got break %d and finished %d",
                expected[i].opcode, g_breakCurrentScript, currentScriptFinished);
        if (failures != priorFailures) {
            return;
        }
    }
}

static void testNestedCallReturnUnwind(void) {
    enum {
        startPC = 0x0004, outerReturnPC = 0x0007, outerPC = 0x0100,
        innerReturnPC = 0x0103, innerPC = 0x0140,
    };
    u8 script[innerPC + 1] = {
        [startPC] = 0x05, 0x00, 0x01,   /* CALL 0x0100 */
        [outerPC] = 0x05, 0x40, 0x01,   /* CALL 0x0140 */
        [innerReturnPC] = 0x0D,         /* RETURN */
        [innerPC] = 0x0D,               /* RETURN */
    };
    static const struct {
        const char* step;
        u16 pc;
        unsigned depth;
        int checkInner; /* stack[1] holds the inner return address from the inner CALL on */
    } expected[] = {
        { "outer CALL", outerPC, 1, 0 },
        { "inner CALL", innerPC, 2, 1 },
        { "inner RETURN", innerReturnPC, 1, 1 },
        { "outer RETURN", outerReturnPC, 0, 1 },
    };
    sFieldScriptEntity actor = { .mCC_scriptPC = startPC };
    FieldScriptData header = { 0 };

    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;
    fieldExecuteVar1 = 0;
    g_breakCurrentScript = 0;
    currentScriptFinished = 1; /* Keep the one-opcode cycle budget. */

    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        int priorFailures = failures;

        executeFieldScript(1);
        EXPECTF(actor.mCC_scriptPC == expected[i].pc && actor.m12C_x6_stackDepth == expected[i].depth,
                "nested %s: expected PC 0x%04X and depth %u, got PC 0x%04X and depth %u",
                expected[i].step, (unsigned)expected[i].pc, expected[i].depth,
                (unsigned)actor.mCC_scriptPC, (unsigned)actor.m12C_x6_stackDepth);
        EXPECTF(actor.m78_stack[0] == outerReturnPC,
                "nested %s: expected stack[0] 0x%04X, got 0x%04X",
                expected[i].step, (unsigned)outerReturnPC, (unsigned)actor.m78_stack[0]);
        if (expected[i].checkInner) {
            EXPECTF(actor.m78_stack[1] == innerReturnPC,
                    "nested %s: expected stack[1] 0x%04X, got 0x%04X",
                    expected[i].step, (unsigned)innerReturnPC, (unsigned)actor.m78_stack[1]);
        }
        EXPECTF(g_breakCurrentScript == 0,
                "nested %s: expected break 0, got %d", expected[i].step, g_breakCurrentScript);
        if (failures != priorFailures) {
            return;
        }
    }
}

/* A CALL at full depth (4) must stop the script without touching the stack or PC. */
static void testCallAtFullStackDepth(void) {
    enum { startPC = 0x0004 };
    static const u16 savedStack[4] = { 0x1111, 0x2222, 0x3333, 0x4444 };
    u8 script[startPC + 3] = {
        [startPC] = 0x05, 0x20, 0x01,   /* CALL 0x0120 */
    };
    sFieldScriptEntity actor = { .mCC_scriptPC = startPC };
    FieldScriptData header = { 0 };

    actor.m12C_x6_stackDepth = 4;
    for (size_t i = 0; i < 4; i++) {
        actor.m78_stack[i] = savedStack[i];
    }
    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;
    fieldExecuteVar1 = 0;
    fieldDebugDisable = 1; /* Skip the STACKERR screen print. */
    g_breakCurrentScript = 0;
    currentScriptFinished = 1; /* Keep the one-opcode cycle budget. */

    executeFieldScript(1);
    EXPECTF(actor.mCC_scriptPC == startPC && actor.m12C_x6_stackDepth == 4,
            "full-depth CALL: expected PC 0x%04X and depth 4, got PC 0x%04X and depth %u",
            (unsigned)startPC, (unsigned)actor.mCC_scriptPC, (unsigned)actor.m12C_x6_stackDepth);
    for (size_t i = 0; i < 4; i++) {
        EXPECTF(actor.m78_stack[i] == savedStack[i],
                "full-depth CALL: expected stack[%zu] 0x%04X, got 0x%04X",
                i, (unsigned)savedStack[i], (unsigned)actor.m78_stack[i]);
    }
    EXPECTF(g_breakCurrentScript == 1,
            "full-depth CALL: expected break 1, got %d", g_breakCurrentScript);
    fieldDebugDisable = 0;
}

/* A RETURN with an empty stack must free only the current slot and end the script. */
static void testReturnOnEmptyStack(void) {
    enum { startPC = 0x0004, slotIndex = 2 };
    u8 script[startPC + 1] = {
        [startPC] = 0x0D,               /* RETURN */
    };
    sFieldScriptEntity actor = { .mCC_scriptPC = startPC };
    FieldScriptData header = { 0 };
    sFieldScriptEntityScriptSlot* slot = &actor.m8C_scriptSlots[slotIndex];
    sFieldScriptEntityScriptSlot initialSlots[8];

    for (size_t i = 0; i < sizeof(initialSlots) / sizeof(initialSlots[0]); i++) {
        actor.m8C_scriptSlots[i].m0_scriptPC = (u16)(0x0100 + i);
        actor.m8C_scriptSlots[i].m2_delay = (u8)(i + 1);
        actor.m8C_scriptSlots[i].m3_scriptIndex = (u8)(0x10 + i);
        actor.m8C_scriptSlots[i].m4_x12_priority = (u8)(i & 7);
    }
    slot->m4_x12_priority = 5;
    slot->m3_scriptIndex = 7;
    memcpy(initialSlots, actor.m8C_scriptSlots, sizeof(initialSlots));
    actor.m12C_x6_stackDepth = 0;
    actor.mCE_currentScriptSlot = slotIndex;

    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;
    fieldExecuteVar1 = 0;
    fieldDebugDisable = 1; /* Skip the STACKERR screen print. */
    g_breakCurrentScript = 0;
    currentScriptFinished = 0; /* RETURN itself must end the script. */

    executeFieldScript(1);
    EXPECTF(slot->m4_x12_priority == 0xF && slot->m3_scriptIndex == 0xFF,
            "empty-stack RETURN: expected slot %d priority 0xF and script 0xFF, got priority 0x%X and script 0x%02X",
            slotIndex, (unsigned)slot->m4_x12_priority, (unsigned)slot->m3_scriptIndex);
    for (size_t i = 0; i < sizeof(initialSlots) / sizeof(initialSlots[0]); i++) {
        if (i != slotIndex) {
            EXPECTF(memcmp(&actor.m8C_scriptSlots[i], &initialSlots[i], sizeof(initialSlots[i])) == 0,
                    "empty-stack RETURN: sibling slot %zu changed", i);
        }
    }
    EXPECTF(actor.mCC_scriptPC == startPC && actor.m12C_x6_stackDepth == 0,
            "empty-stack RETURN: expected PC 0x%04X and depth 0, got PC 0x%04X and depth %u",
            (unsigned)startPC, (unsigned)actor.mCC_scriptPC, (unsigned)actor.m12C_x6_stackDepth);
    EXPECTF(currentScriptFinished == 1 && g_breakCurrentScript == 1,
            "empty-stack RETURN: expected finished 1 and break 1, got finished %d and break %d",
            currentScriptFinished, g_breakCurrentScript);
    fieldDebugDisable = 0;
}

static void testWaitTicks(void) {
    enum { slotIndex = 3, scriptIndex = 5 };
    static const struct {
        u8 delay;
        u16 pc;
    } expected[] = {
        { 2, 4 }, { 1, 4 }, { 0, 7 }, { 1, 16 },
    };
    u8 script[] = {
        [4] = 0x26, 2, 0x80, /* WAIT immediate 2 */
        [7] = 0x01, 16, 0,   /* JUMP to PC 16 */
        [16] = 0x26, 1, 0x80, /* WAIT immediate 1 */
    };
    sFieldScriptEntity actor = { 0 };
    sFieldEntity entity = { .m4C_scriptEntity = &actor, .m58_flags = 0x100 };
    sFieldScriptEntityScriptSlot* slot = &actor.m8C_scriptSlots[slotIndex];
    sFieldScriptEntityScriptSlot initialSlots[8];

    for (size_t i = 0; i < sizeof(initialSlots) / sizeof(initialSlots[0]); i++) {
        actor.m8C_scriptSlots[i].m4_x12_priority = 15;
        actor.m8C_scriptSlots[i].m3_scriptIndex = 0xFF;
    }
    actor.m8C_scriptSlots[0].m0_scriptPC = 12;
    actor.m8C_scriptSlots[0].m2_delay = 9;
    slot->m4_x12_priority = 7;
    slot->m3_scriptIndex = scriptIndex;
    slot->m0_scriptPC = 4;
    memcpy(initialSlots, actor.m8C_scriptSlots, sizeof(initialSlots));

    D_800AFA54.mBC_actorArray = &entity;
    g_totalActors = 1;
    fieldExecuteVar1 = 1;
    fieldExecuteVar2 = 1;
    fieldExecuteVar3 = 1;
    fieldChangePrevented = 1;
    pCurrentFieldScriptFile = script;

    for (size_t tick = 0; tick < sizeof(expected) / sizeof(expected[0]); tick++) {
        exectueEntitiesUpdateFunction();
        EXPECTF(actor.mCE_currentScriptSlot == slotIndex &&
                    slot->m3_scriptIndex == scriptIndex && slot->m4_x12_priority == 7 &&
                    slot->m2_delay == expected[tick].delay && slot->m0_scriptPC == expected[tick].pc,
                "tick %zu: expected slot %d, script %d, priority 7, delay %u, PC %u; "
                "got slot %u, script %u, priority %u, delay %u, PC %u",
                tick + 1, slotIndex, scriptIndex, (unsigned)expected[tick].delay,
                (unsigned)expected[tick].pc, (unsigned)actor.mCE_currentScriptSlot,
                (unsigned)slot->m3_scriptIndex, (unsigned)slot->m4_x12_priority,
                (unsigned)slot->m2_delay, (unsigned)slot->m0_scriptPC);
        for (size_t i = 0; i < sizeof(initialSlots) / sizeof(initialSlots[0]); i++) {
            if (i != slotIndex) {
                EXPECTF(memcmp(&actor.m8C_scriptSlots[i], &initialSlots[i], sizeof(initialSlots[i])) == 0,
                        "tick %zu: sibling slot %zu changed", tick + 1, i);
            }
        }
    }
}

static void testStopPriorityResume(void) {
    static const struct {
        u8 selected;
        u8 delay;
        u16 pc;
    } expected[] = {
        { 3, 2, 4 }, { 5, 2, 4 }, { 2, 2, 4 }, { 3, 1, 4 }, { 3, 0, 7 },
    };
    u8 script[] = {
        [4] = 0x26, 2, 0x80, /* WAIT immediate 2 */
        [16] = 0x00,         /* STOP */
        [24] = 0x00,         /* STOP */
    };
    sFieldScriptEntity actor = { 0 };
    sFieldEntity entity = { .m4C_scriptEntity = &actor, .m58_flags = 0x100 };
    sFieldScriptEntityScriptSlot* slot2 = &actor.m8C_scriptSlots[2];
    sFieldScriptEntityScriptSlot* waiting = &actor.m8C_scriptSlots[3];
    sFieldScriptEntityScriptSlot* slot5 = &actor.m8C_scriptSlots[5];
    sFieldEntity* savedActors = D_800AFA54.mBC_actorArray;
    sFieldEntity* savedEntity = pCurrentFieldEntity;
    sFieldScriptEntity* savedActor = pCurrentFieldScriptActor;
    u8* savedScript = pCurrentFieldScriptFile;
    s32 savedTotalActors = g_totalActors;
    s32 savedExecuteVar1 = fieldExecuteVar1;
    u8 savedPartyUpdate = noUpdatesToPartyMembers;
    s32 savedPlayerCanRun = playerCanRun;
    s32 savedDialogCount = numDialogWindowsCreatedThisFrame;
    s32 savedActorId = currentFieldActorId;
    s32 savedFinished = currentScriptFinished;
    s32 savedBreak = g_breakCurrentScript;
    s32 savedMaxCycles = fieldExectuteMaxCycles;
    u32 savedSlideEdgeStack[4];

    memcpy(savedSlideEdgeStack, pcSlideEdgeStack, sizeof(savedSlideEdgeStack));
    for (size_t i = 0; i < sizeof(actor.m8C_scriptSlots) / sizeof(actor.m8C_scriptSlots[0]); i++) {
        actor.m8C_scriptSlots[i].m4_x12_priority = 15;
        actor.m8C_scriptSlots[i].m3_scriptIndex = 0xFF;
    }
    waiting->m4_x12_priority = 7;
    waiting->m3_scriptIndex = 3;
    waiting->m0_scriptPC = 4;

    D_800AFA54.mBC_actorArray = &entity;
    g_totalActors = 1;
    fieldExecuteVar1 = 0;
    noUpdatesToPartyMembers = 0;
    pCurrentFieldScriptFile = script;

    for (size_t tick = 0; tick < sizeof(expected) / sizeof(expected[0]); tick++) {
        exectueEntitiesUpdateFunction();
        EXPECTF(actor.mCE_currentScriptSlot == expected[tick].selected &&
                    waiting->m2_delay == expected[tick].delay && waiting->m0_scriptPC == expected[tick].pc,
                "tick %zu: expected selected slot %u and slot 3 delay %u, PC %u; "
                "got selected slot %u and slot 3 delay %u, PC %u",
                tick + 1, (unsigned)expected[tick].selected, (unsigned)expected[tick].delay,
                (unsigned)expected[tick].pc, (unsigned)actor.mCE_currentScriptSlot,
                (unsigned)waiting->m2_delay, (unsigned)waiting->m0_scriptPC);
        if (tick == 0) {
            *slot2 = (sFieldScriptEntityScriptSlot){
                .m0_scriptPC = 16, .m3_scriptIndex = 2, .m4_x12_priority = 2,
            };
            *slot5 = (sFieldScriptEntityScriptSlot){
                .m0_scriptPC = 24, .m2_delay = 9, .m3_scriptIndex = 5,
                .m4_x10_status = 2, .m4_x12_priority = 2, .m4_x16 = 1,
            };
        }
        if (tick == 1) {
            EXPECTF(slot5->m4_x12_priority == 15 && slot5->m3_scriptIndex == 255 &&
                        slot5->m0_scriptPC == 24 && slot5->m2_delay == 9 &&
                        slot5->m4_x10_status == 2 && slot5->m4_x16 == 1,
                    "tick %zu: expected slot 5 priority 15, index 255, PC 24, delay 9, status 2, reservation 1; "
                    "got priority %u, index %u, PC %u, delay %u, status %u, reservation %u",
                    tick + 1, (unsigned)slot5->m4_x12_priority, (unsigned)slot5->m3_scriptIndex,
                    (unsigned)slot5->m0_scriptPC, (unsigned)slot5->m2_delay,
                    (unsigned)slot5->m4_x10_status, (unsigned)slot5->m4_x16);
        }
        if (tick == 1 || tick == 2) {
            unsigned priority = tick == 1 ? 2 : 15;
            unsigned index = tick == 1 ? 2 : 255;

            EXPECTF(slot2->m4_x12_priority == priority && slot2->m3_scriptIndex == index &&
                        slot2->m0_scriptPC == 16,
                    "tick %zu: expected slot 2 priority %u, index %u, PC 16; got priority %u, index %u, PC %u",
                    tick + 1, priority, index, (unsigned)slot2->m4_x12_priority,
                    (unsigned)slot2->m3_scriptIndex, (unsigned)slot2->m0_scriptPC);
            EXPECTF(currentScriptFinished == 1 && g_breakCurrentScript == 1,
                    "tick %zu: expected finished 1 and break 1, got finished %d and break %d",
                    tick + 1, currentScriptFinished, g_breakCurrentScript);
        }
    }

    D_800AFA54.mBC_actorArray = savedActors;
    pCurrentFieldEntity = savedEntity;
    pCurrentFieldScriptActor = savedActor;
    pCurrentFieldScriptFile = savedScript;
    g_totalActors = savedTotalActors;
    fieldExecuteVar1 = savedExecuteVar1;
    noUpdatesToPartyMembers = savedPartyUpdate;
    playerCanRun = savedPlayerCanRun;
    numDialogWindowsCreatedThisFrame = savedDialogCount;
    currentFieldActorId = savedActorId;
    currentScriptFinished = savedFinished;
    g_breakCurrentScript = savedBreak;
    fieldExectuteMaxCycles = savedMaxCycles;
    memcpy(pcSlideEdgeStack, savedSlideEdgeStack, sizeof(savedSlideEdgeStack));
}

static unsigned waitSentinelCalls;

static void recordWaitSentinel(void) {
    waitSentinelCalls++;
    g_breakCurrentScript = 1;
}

static void testStopIdleFallback(void) {
    enum { stopPC = 4, idlePC = 20, sentinelPC = 23, sentinelOpcode = 0xFE };
    static const struct {
        u8 priority;
        u8 delay;
        u16 pc;
    } expected[] = {
        { 15, 2, stopPC }, { 7, 1, idlePC }, { 7, 0, sentinelPC },
    };
    u8 script[] = {
        [stopPC] = 0x00,           /* STOP */
        [idlePC] = 0x26, 9, 0x80, /* WAIT immediate 9 */
        [sentinelPC] = sentinelOpcode,
    };
    FieldScriptData header = { .m80_numActors = 1 };
    const u16 idleEntry = idlePC;
    sFieldScriptEntity actor = { 0 };
    sFieldEntity entity = { .m4C_scriptEntity = &actor, .m58_flags = 0x100 };
    sFieldScriptEntityScriptSlot* slot = &actor.m8C_scriptSlots[0];
    sFieldScriptEntityScriptSlot initialSlots[8];
    sFieldEntity* savedActors = D_800AFA54.mBC_actorArray;
    sFieldEntity* savedEntity = pCurrentFieldEntity;
    sFieldScriptEntity* savedActor = pCurrentFieldScriptActor;
    u8* savedScript = pCurrentFieldScriptFile;
    FieldScriptData* savedHeader = rawFieldScriptData;
    s32 savedTotalActors = g_totalActors;
    s32 savedExecuteVar1 = fieldExecuteVar1;
    u8 savedPartyUpdate = noUpdatesToPartyMembers;
    s32 savedPlayerCanRun = playerCanRun;
    s32 savedDialogCount = numDialogWindowsCreatedThisFrame;
    s32 savedActorId = currentFieldActorId;
    s32 savedFinished = currentScriptFinished;
    s32 savedBreak = g_breakCurrentScript;
    s32 savedMaxCycles = fieldExectuteMaxCycles;
    u32 savedSlideEdgeStack[4];
    void (*savedOpcode)(void) = fieldScriptOpcodes[sentinelOpcode];

    memcpy(savedSlideEdgeStack, pcSlideEdgeStack, sizeof(savedSlideEdgeStack));
    /* Actor 0's entry 1 is the second u16 in its entry table. */
    memcpy(header.m84_actors[0].m0 + sizeof(idleEntry), &idleEntry, sizeof(idleEntry));
    for (size_t i = 1; i < sizeof(initialSlots) / sizeof(initialSlots[0]); i++) {
        actor.m8C_scriptSlots[i].m4_x12_priority = 15;
        actor.m8C_scriptSlots[i].m3_scriptIndex = 0xFF;
        actor.m8C_scriptSlots[i].m0_scriptPC = (u16)(0x0100 + i);
        actor.m8C_scriptSlots[i].m2_delay = (u8)(i + 1);
    }
    *slot = (sFieldScriptEntityScriptSlot){
        .m0_scriptPC = stopPC, .m2_delay = 2, .m3_scriptIndex = 5, .m4_x12_priority = 2,
    };
    memcpy(initialSlots, actor.m8C_scriptSlots, sizeof(initialSlots));

    D_800AFA54.mBC_actorArray = &entity;
    g_totalActors = 1;
    fieldExecuteVar1 = 0;
    noUpdatesToPartyMembers = 0;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;
    fieldScriptOpcodes[sentinelOpcode] = recordWaitSentinel;
    waitSentinelCalls = 0;

    for (size_t tick = 0; tick < sizeof(expected) / sizeof(expected[0]); tick++) {
        exectueEntitiesUpdateFunction();
        EXPECTF(actor.mCE_currentScriptSlot == 0 && slot->m3_scriptIndex == 255 &&
                    slot->m4_x12_priority == expected[tick].priority &&
                    slot->m2_delay == expected[tick].delay && slot->m0_scriptPC == expected[tick].pc,
                "idle fallback tick %zu: expected slot 0, priority %u, script 255, delay %u, PC %u; "
                "got slot %u, priority %u, script %u, delay %u, PC %u",
                tick + 1, (unsigned)expected[tick].priority, (unsigned)expected[tick].delay,
                (unsigned)expected[tick].pc, (unsigned)actor.mCE_currentScriptSlot,
                (unsigned)slot->m4_x12_priority, (unsigned)slot->m3_scriptIndex,
                (unsigned)slot->m2_delay, (unsigned)slot->m0_scriptPC);
        for (size_t i = 1; i < sizeof(initialSlots) / sizeof(initialSlots[0]); i++) {
            EXPECTF(memcmp(&actor.m8C_scriptSlots[i], &initialSlots[i], sizeof(initialSlots[i])) == 0,
                    "idle fallback tick %zu: sibling slot %zu changed", tick + 1, i);
        }
        EXPECTF(waitSentinelCalls == 0, "idle fallback tick %zu: sentinel ran %u times",
                tick + 1, waitSentinelCalls);
    }

    D_800AFA54.mBC_actorArray = savedActors;
    pCurrentFieldEntity = savedEntity;
    pCurrentFieldScriptActor = savedActor;
    pCurrentFieldScriptFile = savedScript;
    rawFieldScriptData = savedHeader;
    g_totalActors = savedTotalActors;
    fieldExecuteVar1 = savedExecuteVar1;
    noUpdatesToPartyMembers = savedPartyUpdate;
    playerCanRun = savedPlayerCanRun;
    numDialogWindowsCreatedThisFrame = savedDialogCount;
    currentFieldActorId = savedActorId;
    currentScriptFinished = savedFinished;
    g_breakCurrentScript = savedBreak;
    fieldExectuteMaxCycles = savedMaxCycles;
    memcpy(pcSlideEdgeStack, savedSlideEdgeStack, sizeof(savedSlideEdgeStack));
    fieldScriptOpcodes[sentinelOpcode] = savedOpcode;
}

static void testWaitVariableLatch(void) {
    enum { slotIndex = 3, scriptIndex = 5, varOffset = 6, sentinelOpcode = 0x00 };
    static const struct {
        u8 delay;
        u16 pc;
    } expected[] = {
        { 2, 4 }, { 1, 4 }, { 0, 7 }, { 0, 10 },
    };
    u8 script[] = {
        [4] = 0x26, varOffset, 0,
        [7] = 0x26, varOffset, 0,
        [10] = sentinelOpcode,
    };
    sFieldScriptEntity actor = { 0 };
    sFieldEntity entity = { .m4C_scriptEntity = &actor, .m58_flags = 0x100 };
    sFieldScriptEntityScriptSlot* slot = &actor.m8C_scriptSlots[slotIndex];
    sFieldScriptEntityScriptSlot initialSlots[8];
    void (*savedOpcode)(void) = fieldScriptOpcodes[sentinelOpcode];
    s16 savedVar = fieldVars[varOffset / 2];

    for (size_t i = 0; i < sizeof(initialSlots) / sizeof(initialSlots[0]); i++) {
        actor.m8C_scriptSlots[i].m4_x12_priority = 15;
        actor.m8C_scriptSlots[i].m3_scriptIndex = 0xFF;
    }
    actor.m8C_scriptSlots[0].m0_scriptPC = 12;
    actor.m8C_scriptSlots[0].m2_delay = 9;
    slot->m4_x12_priority = 7;
    slot->m3_scriptIndex = scriptIndex;
    slot->m0_scriptPC = 4;
    memcpy(initialSlots, actor.m8C_scriptSlots, sizeof(initialSlots));

    D_800AFA54.mBC_actorArray = &entity;
    g_totalActors = 1;
    fieldExecuteVar1 = 1;
    fieldExecuteVar2 = 1;
    fieldExecuteVar3 = 1;
    fieldChangePrevented = 1;
    pCurrentFieldScriptFile = script;
    fieldScriptOpcodes[sentinelOpcode] = recordWaitSentinel;
    waitSentinelCalls = 0;
    fieldVars[varOffset / 2] = 2;

    for (size_t tick = 0; tick < sizeof(expected) / sizeof(expected[0]); tick++) {
        exectueEntitiesUpdateFunction();
        EXPECTF(actor.mCE_currentScriptSlot == slotIndex &&
                    slot->m3_scriptIndex == scriptIndex && slot->m4_x12_priority == 7 &&
                    slot->m2_delay == expected[tick].delay && slot->m0_scriptPC == expected[tick].pc,
                "variable WAIT tick %zu: expected slot %d, script %d, priority 7, delay %u, PC %u; "
                "got slot %u, script %u, priority %u, delay %u, PC %u",
                tick + 1, slotIndex, scriptIndex, (unsigned)expected[tick].delay,
                (unsigned)expected[tick].pc, (unsigned)actor.mCE_currentScriptSlot,
                (unsigned)slot->m3_scriptIndex, (unsigned)slot->m4_x12_priority,
                (unsigned)slot->m2_delay, (unsigned)slot->m0_scriptPC);
        EXPECTF(g_breakCurrentScript == 1 && currentScriptFinished == 1,
                "variable WAIT tick %zu: expected break and finished to be 1, got %d and %d",
                tick + 1, g_breakCurrentScript, currentScriptFinished);
        EXPECTF(waitSentinelCalls == 0, "variable WAIT tick %zu: sentinel ran %u times",
                tick + 1, waitSentinelCalls);
        for (size_t i = 0; i < sizeof(initialSlots) / sizeof(initialSlots[0]); i++) {
            if (i != slotIndex) {
                EXPECTF(memcmp(&actor.m8C_scriptSlots[i], &initialSlots[i], sizeof(initialSlots[i])) == 0,
                        "variable WAIT tick %zu: sibling slot %zu changed", tick + 1, i);
            }
        }
        if (tick == 0) {
            fieldVars[varOffset / 2] = 0;
        }
    }

    fieldScriptOpcodes[sentinelOpcode] = savedOpcode;
    fieldVars[varOffset / 2] = savedVar;
}

static int pickups;
void pcRumblePickup(void) { pickups++; }

static void testItemAwardAtCapacity(int lastSlotFree) {
    enum { startPC = 4, countPC = startPC + 3, outputOffset = 6, item = 151 };
    u8 script[] = {
        [startPC] = 0x8C, item, 0x80,            /* Award immediate item */
        [countPC] = 0x34, item, 0x80, outputOffset, 0, /* Read count to field variable */
    };
    sFieldScriptEntity actor = { .mCC_scriptPC = startPC };
    FieldScriptData header = { 0 };
    GameState inventory = { 0 };
    GameState expectedInventory;
    s16 expectedVars[sizeof(fieldVars) / sizeof(fieldVars[0])];
    const size_t lastSlot = sizeof(inventory.m2026_inventory0Ids) - 1;
    const char* scenario = lastSlotFree ? "last slot free" : "inventory full";

    for (size_t i = 0; i <= lastSlot; i++) {
        inventory.m2026_inventory0Ids[i] = i + 1;
        inventory.m1F90_inventory0Counts[i] = i % 99 + 1;
    }
    if (lastSlotFree) {
        inventory.m2026_inventory0Ids[lastSlot] = 0xFF;
        inventory.m1F90_inventory0Counts[lastSlot] = 0;
    }
    memcpy(&expectedInventory, &inventory, sizeof(inventory));
    if (lastSlotFree) {
        expectedInventory.m2026_inventory0Ids[lastSlot] = item;
        expectedInventory.m1F90_inventory0Counts[lastSlot] = 1;
    }

    for (size_t i = 0; i < sizeof(fieldVars) / sizeof(fieldVars[0]); i++) {
        fieldVars[i] = i + 10;
    }
    memcpy(expectedVars, fieldVars, sizeof(fieldVars));
    pKernelGameState = &inventory;
    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;
    fieldExecuteVar1 = 0;
    currentScriptFinished = 1; /* Keep the one-opcode cycle budget. */

    pickups = 0;
    executeFieldScript(1);
    EXPECT(pickups == lastSlotFree);
    EXPECTF(memcmp(&inventory, &expectedInventory, sizeof(inventory)) == 0,
            "%s: unexpected inventory after OP_8C", scenario);
    EXPECTF(memcmp(fieldVars, expectedVars, sizeof(fieldVars)) == 0,
            "%s: OP_8C changed field variables", scenario);
    EXPECTF(actor.mCC_scriptPC == countPC,
            "%s: OP_8C expected PC %d, got %u", scenario, countPC, (unsigned)actor.mCC_scriptPC);
    if (actor.mCC_scriptPC == countPC) {
        executeFieldScript(1);
        expectedVars[outputOffset / 2] = lastSlotFree;
        EXPECTF(memcmp(fieldVars, expectedVars, sizeof(fieldVars)) == 0,
                "%s: OP_34 expected count %d and other variables unchanged, got count %d",
                scenario, lastSlotFree, fieldVars[outputOffset / 2]);
        EXPECTF(actor.mCC_scriptPC == countPC + 5,
                "%s: OP_34 expected PC %d, got %u", scenario, countPC + 5, (unsigned)actor.mCC_scriptPC);
    }
}

static void testItemRemovalAndStackCap(void) {
    enum { startPC = 8, jumpPC = 0x0120, item = 151 };
    u8 script[jumpPC + 1] = { [startPC] = 0x8B, item, 0x80, jumpPC & 0xFF, jumpPC >> 8 };
    sFieldScriptEntity actor = { .mCC_scriptPC = startPC };
    FieldScriptData header = { 0 };
    GameState inventory = { 0 };
    u8* id = &inventory.m2026_inventory0Ids[0];
    u8* count = &inventory.m1F90_inventory0Counts[0];
    static const s32 addReturns[] = { 99, 0 };
    static const struct {
        u8 count;
        u8 id;
    } afterRemoval[] = { { 1, item }, { 0, 0xFF }, { 0, 0xFF } };

    memset(inventory.m2026_inventory0Ids, 0xFF, sizeof(inventory.m2026_inventory0Ids));
    *id = item;
    *count = 98;
    pKernelGameState = &inventory;
    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;
    fieldExecuteVar1 = 0;
    currentScriptFinished = 1; /* Keep the one-opcode cycle budget. */

    for (size_t i = 0; i < sizeof(addReturns) / sizeof(addReturns[0]); i++) {
        s32 result = addItem(item);
        EXPECTF(result == addReturns[i] && *count == 99 && *id == item,
                "addItem call %zu: expected return %d, count 99, ID %d; got %d, %u, %u",
                i + 1, addReturns[i], item, result, (unsigned)*count, (unsigned)*id);
    }

    pickups = 0;
    script[startPC] = 0x8C;
    *count = 98;
    executeFieldScript(1);
    EXPECT(pickups == 1 && *count == 99);
    actor.mCC_scriptPC = startPC;
    executeFieldScript(1);
    EXPECT(pickups == 1 && *count == 99);
    actor.mCC_scriptPC = startPC;
    script[startPC] = 0x8B;
    *count = 2;
    executeFieldScript(1);
    EXPECTF(actor.mCC_scriptPC == 13,
            "OP_8B with item: expected PC 13, got %u", (unsigned)actor.mCC_scriptPC);

    script[startPC] = 0x8D;
    for (size_t i = 0; i < sizeof(afterRemoval) / sizeof(afterRemoval[0]); i++) {
        actor.mCC_scriptPC = startPC;
        executeFieldScript(1);
        EXPECTF(*count == afterRemoval[i].count && *id == afterRemoval[i].id && actor.mCC_scriptPC == 11,
                "OP_8D call %zu: expected count %u, ID 0x%02X, PC 11; got %u, 0x%02X, %u",
                i + 1, (unsigned)afterRemoval[i].count, (unsigned)afterRemoval[i].id,
                (unsigned)*count, (unsigned)*id, (unsigned)actor.mCC_scriptPC);
    }

    script[startPC] = 0x8B;
    actor.mCC_scriptPC = startPC;
    executeFieldScript(1);
    EXPECT(pickups == 1);
    EXPECTF(actor.mCC_scriptPC == jumpPC,
            "OP_8B after removal: expected PC 0x%04X, got 0x%04X",
            (unsigned)jumpPC, (unsigned)actor.mCC_scriptPC);
}

static void testPartyMembership(void) {
    enum { startPC = 8, jumpPC = 0x0120 };
    static const s32 activeSlots[] = { 4, 0xFF, 1 };
    static const struct {
        u8 opcode;
        u8 id;
        u16 expectedPC;
        u16 expectedMask;
    } cases[] = {
        { 0x91, 1,    12,     0x4010 },
        { 0x91, 0xFF, 12,     0x4010 }, /* The literal operand matches the raw empty slot. */
        { 0x91, 8,    jumpPC, 0x4010 },
        { 0xB9, 4,    12,     0x4010 },
        { 0xB9, 8,    jumpPC, 0x4010 },
        { 0xBA, 8,    10,     0x4110 },
        { 0xBB, 4,    10,     0x4100 },
        { 0xB9, 8,    12,     0x4100 },
        { 0xB9, 4,    jumpPC, 0x4100 },
    };
    u8 script[jumpPC + 1] = { [startPC + 2] = jumpPC & 0xFF, jumpPC >> 8 };
    sFieldScriptEntity actor = { 0 };
    FieldScriptData header = { 0 };
    GameState game = { .m1D30_partyMemberBitField = 0x4010 };

    memcpy(currentParty, activeSlots, sizeof(currentParty));
    pKernelGameState = &game;
    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;
    fieldExecuteVar1 = 0;
    currentScriptFinished = 1; /* Keep the one-opcode cycle budget. */

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        script[startPC] = cases[i].opcode;
        script[startPC + 1] = cases[i].id;
        actor.mCC_scriptPC = startPC;
        executeFieldScript(1);
        EXPECTF(actor.mCC_scriptPC == cases[i].expectedPC &&
                    game.m1D30_partyMemberBitField == cases[i].expectedMask,
                "OP_%02X ID %u: expected PC 0x%04X and mask 0x%04X, got PC 0x%04X and mask 0x%04X",
                (unsigned)cases[i].opcode, (unsigned)cases[i].id,
                (unsigned)cases[i].expectedPC, (unsigned)cases[i].expectedMask,
                (unsigned)actor.mCC_scriptPC, (unsigned)game.m1D30_partyMemberBitField);
        EXPECTF(memcmp(currentParty, activeSlots, sizeof(currentParty)) == 0,
                "OP_%02X ID %u: active slots changed", (unsigned)cases[i].opcode, (unsigned)cases[i].id);
    }
}

static void testVariableBackedBitWrite(void) {
    enum { startPC = 4, bitIndexSlot = 4, destinationSlot = 131, neighborSlot = 132 };
    u8 script[] = {
        [startPC] = 0x3A, 0x06, 0x01, 0x08, 0x00, 0x00,
    };
    sFieldScriptEntity actor = { .mCC_scriptPC = startPC };
    FieldScriptData header = { 0 };

    fieldVars[bitIndexSlot] = 3;
    fieldVars[destinationSlot] = 0x0021;
    fieldVars[neighborSlot] = 0x0055;
    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;
    fieldExecuteVar1 = 0;
    currentScriptFinished = 1; /* Keep the one-opcode cycle budget. */

    executeFieldScript(1);
    EXPECTF(fieldVars[destinationSlot] == 0x0029,
            "OP_3A: expected destination value 0x0029, got 0x%04X",
            (unsigned)(u16)fieldVars[destinationSlot]);
    EXPECTF(fieldVars[bitIndexSlot] == 3,
            "OP_3A: expected bit index 3, got %d", fieldVars[bitIndexSlot]);
    EXPECTF(fieldVars[neighborSlot] == 0x0055,
            "OP_3A: expected neighboring value 0x0055, got 0x%04X",
            (unsigned)(u16)fieldVars[neighborSlot]);
    EXPECTF(actor.mCC_scriptPC == 10,
            "OP_3A: expected PC 10, got %u", (unsigned)actor.mCC_scriptPC);
}

static void testCurrentActorRotation(int variableBacked, int executeMode, u16 expectedRotation) {
    enum { startPC = 4, operandOffset = 6, operandValue = 12, initialRotation3 = 0x0733 };
    u8 script[] = {
        [startPC] = 0x69,
        variableBacked ? operandOffset : 2,
        variableBacked ? 0 : 0x80,
    };
    sFieldScriptEntity actor = {
        .mCC_scriptPC = startPC,
        .m104_rotation = 0x0111,
        .m106_currentRotation = 0x0422,
        .m108_rotation3 = initialRotation3,
    };
    FieldScriptData header = { 0 };
    const char* operand = variableBacked ? "variable index 12" : "immediate index 2";
    u16 expectedRotation3 = executeMode == 0 ? expectedRotation : initialRotation3;

    fieldVars[operandOffset / 2] = operandValue;
    fieldVars[1] = 4; /* Decoy if immediate index 2 is read as a variable offset. */
    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;
    fieldExecuteVar1 = executeMode;
    fieldExecuteVar2 = 1;
    fieldExecuteVar3 = 1;
    fieldChangePrevented = 1;
    currentScriptFinished = 1; /* Keep the one-opcode cycle budget. */

    executeFieldScript(1);
    EXPECTF((u16)actor.m104_rotation == expectedRotation,
            "OP_69 %s mode %d: m104 expected 0x%04X, got 0x%04X",
            operand, executeMode, (unsigned)expectedRotation, (unsigned)(u16)actor.m104_rotation);
    EXPECTF((u16)actor.m106_currentRotation == expectedRotation,
            "OP_69 %s mode %d: m106 expected 0x%04X, got 0x%04X",
            operand, executeMode, (unsigned)expectedRotation, (unsigned)(u16)actor.m106_currentRotation);
    EXPECTF((u16)actor.m108_rotation3 == expectedRotation3,
            "OP_69 %s mode %d: m108 expected 0x%04X, got 0x%04X",
            operand, executeMode, (unsigned)expectedRotation3, (unsigned)(u16)actor.m108_rotation3);
    EXPECTF(fieldVars[operandOffset / 2] == operandValue,
            "OP_69 %s mode %d: operand variable expected %d, got %d",
            operand, executeMode, operandValue, fieldVars[operandOffset / 2]);
    EXPECTF(actor.mCC_scriptPC == startPC + 3,
            "OP_69 %s mode %d: expected PC %d, got %u",
            operand, executeMode, startPC + 3, (unsigned)actor.mCC_scriptPC);
}

int main(void) {
    enum {
        startPC = 4,
        jumpPC = 24,
        varOffset = 6,
        testedBit = 0x04,
        unrelatedBit = 0x20,
    };
    static const struct {
        u8 condition;
        s16 flagBits;
        u16 expectedPC;
    } cases[] = {
        { 0x46, testedBit, 12 },
        { 0x46, 0, jumpPC },
        { 0x4A, testedBit, jumpPC },
        { 0x4A, 0, 12 },
    };
    sFieldScriptEntity actor = { 0 };
    FieldScriptData header = { 0 };
    u8 script[jumpPC + 1] = {
        [startPC] = 0x02,            /* OP_JUMP_IF */
        [startPC + 1] = varOffset,   /* A: field variable byte offset */
        [startPC + 3] = testedBit,   /* B: immediate bit mask */
        [startPC + 6] = jumpPC,      /* Target when the predicate is false */
    };
    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    rawFieldScriptData = &header;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        actor.mCC_scriptPC = startPC;
        script[startPC + 5] = cases[i].condition;
        fieldVars[varOffset / 2] = unrelatedBit | cases[i].flagBits;
        fieldVars[varOffset / 2 + 1] = testedBit;
        OP_JUMP_IF();
        EXPECTF(actor.mCC_scriptPC == cases[i].expectedPC,
                "condition 0x%02X, tested bit %s: expected PC %u, got %u",
                (unsigned)cases[i].condition, cases[i].flagBits ? "set" : "clear",
                (unsigned)cases[i].expectedPC, (unsigned)actor.mCC_scriptPC);
    }

    script[startPC + 3] = 0;    /* B: immediate zero */
    script[startPC + 5] = 0x43; /* Field variable < immediate */

    actor.mCC_scriptPC = startPC;
    fieldVars[3] = -1;
    u32 unsignedVarMask = 0;
    memcpy(header.m0_unsignedVarMask, &unsignedVarMask, sizeof(unsignedVarMask));
    OP_JUMP_IF();
    EXPECTF(actor.mCC_scriptPC == 12,
            "signed -1 < 0: expected PC 12, got %u", (unsigned)actor.mCC_scriptPC);

    actor.mCC_scriptPC = startPC;
    fieldVars[3] = -1;
    unsignedVarMask = 0x00000008;
    memcpy(header.m0_unsignedVarMask, &unsignedVarMask, sizeof(unsignedVarMask));
    OP_JUMP_IF();
    EXPECTF(actor.mCC_scriptPC == jumpPC,
            "unsigned 65535 < 0: expected PC %u, got %u",
            (unsigned)jumpPC, (unsigned)actor.mCC_scriptPC);

    /* Mode 0x00 (variable vs variable): B's width follows A's slot, not B's. */
    static const u8 varVarBytes[] = { 0x02, 0x06, 0x00, 0x08, 0x00, 0x00, jumpPC, 0x00 };
    static const struct {
        u32 mask;
        const char* what;
    } varVarCases[] = {
        { 0x00000008, "A unsigned, B signed: 65535 == (-1 & 0xFFFF)" },
        { 0x00000010, "A signed, B unsigned: -1 == (s16)65535" },
    };
    for (size_t i = 0; i < sizeof(varVarCases) / sizeof(varVarCases[0]); i++) {
        actor.mCC_scriptPC = startPC;
        memcpy(&script[startPC], varVarBytes, sizeof(varVarBytes));
        fieldVars[3] = -1;
        fieldVars[4] = -1;
        unsignedVarMask = varVarCases[i].mask;
        memcpy(header.m0_unsignedVarMask, &unsignedVarMask, sizeof(unsignedVarMask));
        OP_JUMP_IF();
        EXPECTF(actor.mCC_scriptPC == 12,
                "var-var mode 0x00, mask 0x%08X (%s): expected PC 12, got %u",
                (unsigned)varVarCases[i].mask, varVarCases[i].what, (unsigned)actor.mCC_scriptPC);
    }

    /* Mode 0x80 (immediate vs variable): A is an s16 immediate, B the variable
     * at byte offset 8 (slot 4, bit 4 of mask word 0); A is widened to 16 bits
     * when B's slot is unsigned. */
    static const u8 immVarMinusOne[] = { 0x02, 0xFF, 0xFF, 0x08, 0x00, 0x82, jumpPC, 0x00 };
    static const u8 immVarFive[] = { 0x02, 0x05, 0x00, 0x08, 0x00, 0x82, jumpPC, 0x00 };
    static const struct {
        const u8* bytes;
        u32 mask;
        s16 varB;
        u16 expectedPC;
        const char* what;
    } immVarCases[] = {
        { immVarMinusOne, 0x00000010, 1, 12, "B unsigned: A 65535 > 1" },
        { immVarMinusOne, 0x00000000, 1, jumpPC, "B signed: A -1 > 1 is false" },
        { immVarFive, 0x00000000, 3, 12, "A immediate 5 > B variable 3" },
    };
    for (size_t i = 0; i < sizeof(immVarCases) / sizeof(immVarCases[0]); i++) {
        actor.mCC_scriptPC = startPC;
        memcpy(&script[startPC], immVarCases[i].bytes, sizeof(immVarMinusOne));
        fieldVars[2] = 0; /* Decoy if immediate 5 is read as a variable offset. */
        fieldVars[4] = immVarCases[i].varB;
        unsignedVarMask = immVarCases[i].mask;
        memcpy(header.m0_unsignedVarMask, &unsignedVarMask, sizeof(unsignedVarMask));
        OP_JUMP_IF();
        EXPECTF(actor.mCC_scriptPC == immVarCases[i].expectedPC,
                "imm-var mode 0x80, mask 0x%08X (%s): expected PC %u, got %u",
                (unsigned)immVarCases[i].mask, immVarCases[i].what,
                (unsigned)immVarCases[i].expectedPC, (unsigned)actor.mCC_scriptPC);
    }

    /* Mode 0xC0 (immediate vs immediate): both operands are s16 immediates with
     * no slot width rule, and a false result loads the 16-bit target at +6.
     * Decoys: slots 3 and 4 (byte offsets 6 and 8) hold values that flip each
     * predicate if an operand is read as a variable, and every slot of mask
     * word 0 is unsigned. The false target 0x0118 has a high byte, so the
     * buffer spans 0x119 bytes. */
    enum { immImmFalsePC = 0x0118 };
    static u8 immImmScript[immImmFalsePC + 1];
    static const u8 immImmLess[] = { 0x02, 0x06, 0x00, 0x08, 0x00, 0xC3, 0x18, 0x01 };
    static const u8 immImmSigned[] = { 0x02, 0xFF, 0xFF, 0x00, 0x00, 0xC3, 0x18, 0x01 };
    static const u8 immImmGreater[] = { 0x02, 0x06, 0x00, 0x08, 0x00, 0xC2, 0x18, 0x01 };
    static const struct {
        const u8* bytes;
        u16 expectedPC;
        const char* what;
    } immImmCases[] = {
        { immImmLess, 12, "6 < 8" },
        { immImmSigned, 12, "-1 < 0 signed despite an all-unsigned mask" },
        { immImmGreater, immImmFalsePC, "6 > 8 is false, two-byte target" },
    };
    pCurrentFieldScriptFile = immImmScript;
    for (size_t i = 0; i < sizeof(immImmCases) / sizeof(immImmCases[0]); i++) {
        actor.mCC_scriptPC = startPC;
        memcpy(&immImmScript[startPC], immImmCases[i].bytes, sizeof(immImmLess));
        fieldVars[3] = 9;
        fieldVars[4] = 1;
        unsignedVarMask = 0xFFFFFFFF;
        memcpy(header.m0_unsignedVarMask, &unsignedVarMask, sizeof(unsignedVarMask));
        OP_JUMP_IF();
        EXPECTF(actor.mCC_scriptPC == immImmCases[i].expectedPC,
                "imm-imm mode 0xC0 (%s): expected PC 0x%04X, got 0x%04X",
                immImmCases[i].what, (unsigned)immImmCases[i].expectedPC,
                (unsigned)actor.mCC_scriptPC);
    }
    pCurrentFieldScriptFile = script;

    testWaitTicks();
    testStopPriorityResume();
    testStopIdleFallback();
    testWaitVariableLatch();
    testItemAwardAtCapacity(0);
    testItemAwardAtCapacity(1);
    testItemRemovalAndStackCap();
    testPartyMembership();
    testVariableBackedBitWrite();
    testCurrentActorRotation(0, 0, 0x825A);
    testCurrentActorRotation(0, 1, 0x825A);
    testCurrentActorRotation(1, 0, 0x8C37);
    testCurrentActorRotation(1, 1, 0x8C37);
    testCallReturnContinuation();
    testNestedCallReturnUnwind();
    testCallAtFullStackDepth();
    testReturnOnEmptyStack();

    if (failures) {
        return 1;
    }
    printf("fieldflagbranchtest: predicates, variable-vs-variable and immediate-vs-variable sign width, immediate-vs-immediate, WAIT ticks, variable WAIT latching, inventory and party membership, variable-backed bit write, "
           "STOP idle fallback, actor rotation, call/return continuation, nested call/return unwind, full-depth call "
           "refusal, and empty-stack return passed (%d checks)\n",
           checks);
    return 0;
}
