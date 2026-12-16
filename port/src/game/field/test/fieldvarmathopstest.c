#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "../../../test/check.h"

s32 getVar80(s32 offset, s32 flags);
s32 getVar40(s32 offset, s32 flags);
s32 getVar20(s32 offset, s32 flags);
s32 getVar10(s32 offset, s32 flags);
s32 getVar08(s32 offset, s32 flags);
s32 getVar04(s32 offset, s32 flags);
s32 getVar02(s32 offset, s32 flags);
s32 getVar01(s32 offset, s32 flags);

void OP_SET_VAR_FROM_S16(void);
void OP_SET_VAR_TRUE(void);
void OP_SET_VAR_FALSE(void);
void OP_SET_VAR_ADD(void);
void OP_SET_VAR_SUBTRACT(void);
void OP_DE(void);
void OP_DF(void);
void OP_SET_VAR_RANDOM(void);
void OP_A8(void);

enum { startPC = 8, sourceOffset = 6, destOffset = 0x10A, prefill = 0x55AA };

static sFieldScriptEntity actor;
static FieldScriptData scriptHeader;
sFieldScriptEntity* pCurrentFieldScriptActor = &actor;
FieldScriptData* rawFieldScriptData = &scriptHeader;
u8* pCurrentFieldScriptFile;
s16 fieldVars[0x400];

static int checks;
static int failures;
static s32 scriptedDraw;
static unsigned drawCount;

s32 rand(void) {
    drawCount++;
    return scriptedDraw;
}

static void setUnsigned(int offset, int enabled) {
    unsigned bit = 1u << ((offset / 2) % 8);
    u8* mask = &scriptHeader.m0_unsignedVarMask[offset / 16];
    *mask = enabled ? *mask | bit : *mask & ~bit;
}

static void checkGetter(s32 (*get)(s32, s32), unsigned mask, unsigned flags, u16 word, s32 expected) {
    u8 script[] = { [startPC + 3] = word & 0xFF, word >> 8 };
    pCurrentFieldScriptFile = script;
    actor.mCC_scriptPC = startPC;

    s32 result = get(3, flags);

    pCurrentFieldScriptFile = NULL;
    EXPECTF(result == expected, "getVar%02X flags %02X word %04X: got %d, expected %d",
            mask, flags, (unsigned)word, result, expected);
    EXPECTF(actor.mCC_scriptPC == startPC, "getVar%02X flags %02X word %04X: PC %u, expected %u",
            mask, flags, (unsigned)word, (unsigned)actor.mCC_scriptPC, (unsigned)startPC);
}

static void testGetters(void) {
    static const struct {
        s32 (*get)(s32, s32);
        unsigned mask;
    } getters[] = {
        { getVar80, 0x80 }, { getVar40, 0x40 }, { getVar20, 0x20 }, { getVar10, 0x10 },
        { getVar08, 0x08 }, { getVar04, 0x04 }, { getVar02, 0x02 }, { getVar01, 0x01 },
    };

    fieldVars[sourceOffset / 2] = -2;
    setUnsigned(destOffset, 1);
    for (size_t i = 0; i < sizeof(getters) / sizeof(getters[0]); i++) {
        unsigned mask = getters[i].mask;
        unsigned otherFlag = mask == 0x80 ? 0x40 : 0x80;

        setUnsigned(sourceOffset, 1);
        checkGetter(getters[i].get, mask, mask, 0xFFFE, -2);
        checkGetter(getters[i].get, mask, otherFlag, sourceOffset, 65534);
        setUnsigned(sourceOffset, 0);
        checkGetter(getters[i].get, mask, otherFlag, sourceOffset, -2);
    }
    setUnsigned(destOffset, 0);
}

static void checkOpcode(const char* name, void (*run)(void), u16 initial, u16 operand,
                        u8 flags, u16 expected, unsigned endPC, unsigned expectedDraws) {
    /* The handler is called directly. Its operands start one byte after the PC. */
    u8 script[] = {
        [startPC + 1] = destOffset & 0xFF, destOffset >> 8,
        operand & 0xFF, operand >> 8, flags,
    };
    pCurrentFieldScriptFile = script;
    actor.mCC_scriptPC = startPC;
    fieldVars[destOffset / 2] = (s16)initial;
    drawCount = 0;

    run();

    pCurrentFieldScriptFile = NULL;
    unsigned result = (u16)fieldVars[destOffset / 2];
    EXPECTF(result == expected, "%s: wrote %04X, expected %04X", name, result, (unsigned)expected);
    EXPECTF(actor.mCC_scriptPC == endPC, "%s: PC %u, expected %u", name, (unsigned)actor.mCC_scriptPC, endPC);
    EXPECTF(drawCount == expectedDraws, "%s: consumed %u draws, expected %u", name, drawCount, expectedDraws);
}

static void checkDestinationWidening(void) {
    setUnsigned(destOffset, 0);
    EXPECT(getVariable(destOffset) == -2);
    setUnsigned(destOffset, 1);
    EXPECT(getVariable(destOffset) == 65534);
    setUnsigned(destOffset, 0);
}

static void testAssignmentsAndArithmetic(void) {
    fieldVars[sourceOffset / 2] = -2;
    checkOpcode("FROM_S16 immediate 6", OP_SET_VAR_FROM_S16, prefill, 0x0006, 0x40, 0x0006, 14, 0);
    checkOpcode("FROM_S16 variable", OP_SET_VAR_FROM_S16, prefill, 0x0006, 0x80, 0xFFFE, 14, 0);
    checkDestinationWidening();
    checkOpcode("FROM_S16 immediate -2", OP_SET_VAR_FROM_S16, prefill, 0xFFFE, 0x40, 0xFFFE, 14, 0);
    checkDestinationWidening();

    checkOpcode("ADD 32767 + 2", OP_SET_VAR_ADD, 0x7FFF, 2, 0x40, 0x8001, 14, 0);
    checkOpcode("SUBTRACT 0 - 1", OP_SET_VAR_SUBTRACT, 0, 1, 0x40, 0xFFFF, 14, 0);
    checkOpcode("DE 16385 * 4", OP_DE, 0x4001, 4, 0x40, 0x0004, 14, 0);
    checkOpcode("DF -7 / 0", OP_DF, 0xFFF9, 0, 0x40, 0xFFF9, 14, 0);
    checkOpcode("DF -7 / 3", OP_DF, 0xFFF9, 3, 0x40, 0xFFFE, 14, 0);
    checkOpcode("DF -7 / -3", OP_DF, 0xFFF9, 0xFFFD, 0x40, 2, 14, 0);

    checkOpcode("TRUE", OP_SET_VAR_TRUE, prefill, 0, 0, 1, 11, 0);
    checkOpcode("FALSE", OP_SET_VAR_FALSE, prefill, 0, 0, 0, 11, 0);
}

static void testRandom(void) {
    scriptedDraw = 0x1234;
    checkOpcode("RANDOM", OP_SET_VAR_RANDOM, prefill, 0, 0, 0x1234, 11, 1);

    scriptedDraw = 0x7FFF;
    checkOpcode("A8 immediate 0x8000", OP_A8, prefill, 0x8000, 0, 0, 13, 1);
    checkOpcode("A8 immediate 0xFFFF", OP_A8, prefill, 0xFFFF, 0, 32767, 13, 1);
    fieldVars[sourceOffset / 2] = -1;
    setUnsigned(sourceOffset, 1);
    checkOpcode("A8 unsigned variable 0xFFFF", OP_A8, prefill, sourceOffset, 0, 65534, 13, 1);
    checkDestinationWidening();
}

int main(void) {
    testGetters();
    testAssignmentsAndArithmetic();
    testRandom();
    if (failures) {
        return 1;
    }
    printf("gameplay_fieldvarmathopstest: field variable decoding, arithmetic and random opcodes passed (%d checks)\n",
           checks);
    return 0;
}
