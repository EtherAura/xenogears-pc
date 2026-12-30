#include <stdint.h>
#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "main/game_state.h"
#include "../../../test/check.h"

void OP_IF_GAMEPROGRESS_LESS(void);
void OP_IF_GAMEPROGRESS_GREATER(void);
void OP_IF_GAMEPROGRESS_EQUAL(void);
void OP_SET_GAMEPROGRESS(void);
void OP_88(void);
void OP_8E(void);
void OP_ADD_GOLD(void);
void OP_90(void);

enum { startPC = 8, startBudget = 7, operandOffset = 6, copyOffset = 0x0106 };

static sFieldScriptEntity actor;
static FieldScriptData scriptHeader;
static GameState fixtureState;

s16 fieldVars[0x400];
s32 fieldExectuteMaxCycles;
sFieldScriptEntity* pCurrentFieldScriptActor = &actor;
u8* pCurrentFieldScriptFile;
FieldScriptData* rawFieldScriptData = &scriptHeader;
GameState* pKernelGameState = &fixtureState;

static int checks;
static int failures;

static void runOpcode(void (*run)(void), u8* script) {
    actor.mCC_scriptPC = startPC;
    fieldExectuteMaxCycles = startBudget;
    pCurrentFieldScriptFile = script;
    run();
    pCurrentFieldScriptFile = NULL;
}

static void testProgressBranches(void) {
    static const struct {
        void (*run)(void);
        u8 opcode;
        u16 expectedPC[3];
    } branches[] = {
        { OP_IF_GAMEPROGRESS_LESS,    0x84, { 13, 0x1234, 0x1234 } },
        { OP_IF_GAMEPROGRESS_GREATER, 0x85, { 0x1234, 0x1234, 13 } },
        { OP_IF_GAMEPROGRESS_EQUAL,   0x86, { 0x1234, 13, 0x1234 } },
    };
    static const u16 operands[] = { 0x802A, operandOffset };
    u8 greater[] = { [startPC] = 0x85, 0x2A, 0x80, 0x34, 0x12 };

    fieldVars[operandOffset / 2] = 42;
    for (size_t i = 0; i < sizeof(branches) / sizeof(branches[0]); i++) {
        for (size_t j = 0; j < sizeof(operands) / sizeof(operands[0]); j++) {
            u16 operand = operands[j];
            u8 script[] = { [startPC] = branches[i].opcode, operand & 0xFF, operand >> 8, 0x34, 0x12 };

            for (int progress = 41; progress <= 43; progress++) {
                u16 expectedPC = branches[i].expectedPC[progress - 41];

                fieldVars[0] = progress;
                runOpcode(branches[i].run, script);
                EXPECTF(actor.mCC_scriptPC == expectedPC,
                        "OP_%02X operand %04X progress %d: PC %04X, expected %04X",
                        (unsigned)branches[i].opcode, (unsigned)operand, progress,
                        (unsigned)actor.mCC_scriptPC, (unsigned)expectedPC);
            }
        }
    }

    fieldVars[0] = -1; /* Halfword 0xFFFF under either sign mask. */
    runOpcode(OP_IF_GAMEPROGRESS_GREATER, greater);
    EXPECT(actor.mCC_scriptPC == 0x1234);

    scriptHeader.m0_unsignedVarMask[0] = 1;
    fieldVars[0] = -1;
    runOpcode(OP_IF_GAMEPROGRESS_GREATER, greater);
    EXPECT(actor.mCC_scriptPC == 13);
    scriptHeader.m0_unsignedVarMask[0] = 0;
}

static void testProgressWrites(void) {
    u8 setImmediate[] = { [startPC] = 0x87, 0x2A, 0x80 };
    u8 setVariable[] = { [startPC] = 0x87, operandOffset, 0 };
    u8 copyProgress[] = { [startPC] = 0x88, 0x06, 0x01 };

    fieldVars[0] = 0;
    runOpcode(OP_SET_GAMEPROGRESS, setImmediate);
    EXPECT(fieldVars[0] == 42);
    EXPECT(fieldExectuteMaxCycles == 39);
    EXPECT(actor.mCC_scriptPC == 11);

    fieldVars[0] = 0;
    fieldVars[operandOffset / 2] = 43;
    runOpcode(OP_SET_GAMEPROGRESS, setVariable);
    EXPECT(fieldVars[0] == 43);
    EXPECT(fieldExectuteMaxCycles == 39);
    EXPECT(actor.mCC_scriptPC == 11);

    fieldVars[0] = 43;
    fieldVars[copyOffset / 2] = 0;
    runOpcode(OP_88, copyProgress);
    EXPECT(fieldVars[copyOffset / 2] == 43);
    EXPECT(fieldExectuteMaxCycles == startBudget);
    EXPECT(actor.mCC_scriptPC == 11);
}

static void testGoldBranch(void) {
    static const struct {
        s32 gold;
        u16 expectedPC;
    } cases[] = {
        { 0x01020304, 15 },
        { 0x01020303, 0x5678 },
        { -1, 15 },
    };
    u8 script[] = { [startPC] = 0x8E, 0x04, 0x03, 0x02, 0x01, 0x78, 0x56 };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        fixtureState.m1924_gold = cases[i].gold;
        runOpcode(OP_8E, script);
        EXPECTF(actor.mCC_scriptPC == cases[i].expectedPC,
                "OP_8E gold %d: PC %04X, expected %04X",
                cases[i].gold, (unsigned)actor.mCC_scriptPC, (unsigned)cases[i].expectedPC);
        EXPECT(fixtureState.m1924_gold == cases[i].gold);
    }
}

static int pickups;
void pcRumblePickup(void) { pickups++; }

static void testGoldWrites(void) {
    static const struct {
        void (*run)(void);
        u8 opcode;
        u16 operand;
        s32 gold;
        s32 expectedGold;
    } cases[] = {
        { OP_ADD_GOLD, 0x8F, 0x8000, 123, 123 },
        { OP_ADD_GOLD, 0x8F, 0x8001, 9999999, 9999999 },
        { OP_ADD_GOLD, 0x8F, 0x8001, 9999998, 9999999 },
        { OP_ADD_GOLD, 0x8F, 0x8002, 9999998, 9999999 },
        { OP_ADD_GOLD, 0x8F, 0xFFFF, 9999998, 9999999 },
        /* The game's -fwrapv makes the signed sum wrap before the cap. */
        { OP_ADD_GOLD, 0x8F, 0xFFFF, INT32_MAX, -2147450882 },
        { OP_90, 0x90, operandOffset, 3, 0 },
        { OP_90, 0x90, 0x8005, 7, 2 },
    };

    fieldVars[operandOffset / 2] = 5;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        u16 operand = cases[i].operand;
        u8 script[] = { [startPC] = cases[i].opcode, operand & 0xFF, operand >> 8 };

        fixtureState.m1924_gold = cases[i].gold;
        pickups = 0;
        runOpcode(cases[i].run, script);
        EXPECT(pickups == (cases[i].expectedGold > cases[i].gold));
        EXPECTF(fixtureState.m1924_gold == cases[i].expectedGold,
                "OP_%02X operand %04X starting gold %d: gold %d, expected %d",
                (unsigned)cases[i].opcode, (unsigned)operand, cases[i].gold,
                fixtureState.m1924_gold, cases[i].expectedGold);
        EXPECTF(actor.mCC_scriptPC == 11, "OP_%02X operand %04X starting gold %d: PC %04X, expected 000B",
                (unsigned)cases[i].opcode, (unsigned)operand, cases[i].gold, (unsigned)actor.mCC_scriptPC);
    }
}

int main(void) {
    testProgressBranches();
    testProgressWrites();
    testGoldBranch();
    testGoldWrites();
    if (failures) {
        return 1;
    }
    printf("gameplay_fieldprogressgoldtest: progress and gold opcodes passed (%d checks)\n", checks);
    return 0;
}
