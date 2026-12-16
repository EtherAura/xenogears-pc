#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "../../../test/check.h"

void OP_SET_VAR_SHIFTRIGHT(void);
void OP_SET_VAR_SHIFTLEFT(void);
void OP_SET_VAR_INC(void);
void OP_SET_VAR_DEC(void);
void OP_SET_VARBIT_FALSE(void);
void OP_SET_VAR_XOR(void);
void OP_SET_VAR_OR(void);
void OP_SET_VAR_AND(void);

enum { startPC = 8, destOffset = 0x10A, operandOffset = 6 };

static sFieldScriptEntity actor;
static FieldScriptData scriptHeader;
sFieldScriptEntity* pCurrentFieldScriptActor = &actor;
FieldScriptData* rawFieldScriptData = &scriptHeader;
u8* pCurrentFieldScriptFile;
s16 fieldVars[0x400];

static int checks;
static int failures;

static void setUnsignedDestination(int enabled) {
    scriptHeader.m0_unsignedVarMask[destOffset / 16] =
        enabled ? 1u << ((destOffset / 2) % 8) : 0;
}

static void testOpcodes(void) {
    static const struct {
        const char* name;
        void (*run)(void);
        u8 opcode;
        u8 endPC;
        u8 unsignedDest;
        u16 initial;
        u16 operand;
        u8 flags;
        u16 expected;
    } cases[] = {
        { "signed right shift", OP_SET_VAR_SHIFTRIGHT, 0x42, 13, 0, 0xFFFD, 0x8001, 0, 0xFFFE },
        { "unsigned right shift", OP_SET_VAR_SHIFTRIGHT, 0x42, 13, 1, 0xFFFD, 0x8001, 0, 0x7FFE },
        { "left shift by variable", OP_SET_VAR_SHIFTLEFT, 0x41, 13, 0, 0x4001, operandOffset, 0, 0x0004 },
        { "increment past signed max", OP_SET_VAR_INC, 0x3C, 11, 0, 0x7FFF, 0, 0, 0x8000 },
        { "increment past unsigned max", OP_SET_VAR_INC, 0x3C, 11, 1, 0xFFFF, 0, 0, 0x0000 },
        { "decrement zero", OP_SET_VAR_DEC, 0x3D, 11, 0, 0x0000, 0, 0, 0xFFFF },
        { "clear immediate bit", OP_SET_VARBIT_FALSE, 0x3B, 14, 0, 0xA525, 2, 0x40, 0xA521 },
        { "clear variable bit", OP_SET_VARBIT_FALSE, 0x3B, 14, 0, 0xA525, operandOffset, 0, 0xA521 },
        { "XOR", OP_SET_VAR_XOR, 0x40, 14, 0, 0x55AA, 0x00FF, 0x40, 0x5555 },
        { "OR", OP_SET_VAR_OR, 0x3F, 14, 0, 0x5500, 0x00A5, 0x40, 0x55A5 },
        { "AND", OP_SET_VAR_AND, 0x3E, 14, 0, 0xA55A, 0x0FF0, 0x40, 0x0550 },
    };

    fieldVars[operandOffset / 2] = 2;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        u8 script[] = {
            [startPC] = cases[i].opcode, destOffset & 0xFF, destOffset >> 8,
            cases[i].operand & 0xFF, cases[i].operand >> 8, cases[i].flags,
        };
        unsigned result;

        pCurrentFieldScriptFile = script;
        actor.mCC_scriptPC = startPC;
        setUnsignedDestination(cases[i].unsignedDest);
        fieldVars[destOffset / 2] = (s16)cases[i].initial;

        cases[i].run();

        result = (u16)fieldVars[destOffset / 2];
        EXPECTF(result == cases[i].expected, "%s: wrote %04X, expected %04X",
                cases[i].name, result, (unsigned)cases[i].expected);
        EXPECTF(actor.mCC_scriptPC == cases[i].endPC, "%s: PC %u, expected %u",
                cases[i].name, (unsigned)actor.mCC_scriptPC, (unsigned)cases[i].endPC);
    }
}

static void testDestinationReads(void) {
    setUnsignedDestination(0);
    fieldVars[destOffset / 2] = -32768;
    EXPECT(getVariable(destOffset) == -32768);
    setUnsignedDestination(1);
    EXPECT(getVariable(destOffset) == 32768);

    setUnsignedDestination(0);
    fieldVars[destOffset / 2] = -1;
    EXPECT(getVariable(destOffset) == -1);
    setUnsignedDestination(1);
    EXPECT(getVariable(destOffset) == 65535);
}

int main(void) {
    testOpcodes();
    testDestinationReads();
    if (failures) {
        return 1;
    }
    printf("gameplay_fieldvarbitopstest: field variable opcodes passed (%d checks)\n", checks);
    return 0;
}
