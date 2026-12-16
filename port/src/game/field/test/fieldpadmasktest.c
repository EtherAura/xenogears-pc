#include "common.h"
#include "field/field.h"
#include "../../../test/check.h"

void OP_JUMP_IF_PAD_MASK(void);
void OP_JUMP_IF_ACCUMULATED_INPUT_MASK(void);
void OP_RESET_ACCUMULATED_INPUT_MASK(void);
void OP_E2(void);
void OP_E3(void);

sFieldScriptEntity* pCurrentFieldScriptActor;
u8* pCurrentFieldScriptFile;
u16 padButtonForScripts;
u16 padButtonForScripts2;

static int checks;
static int failures;

int main(void) {
    enum {
        startPC = 8,
        nextPC = 13,
        jumpPC = 0x1234,
        current = 0x0120,
        accumulated = 0x0240,
        resetOpcode = 0x33,
    };
    static const struct {
        void (*handler)(void);
        u8 opcode;
        u16 operand;
        u16 currentLatch;
        u16 accumulatedLatch;
        u16 expectedPC;
    } cases[] = {
        { OP_JUMP_IF_PAD_MASK,               0x31, 0x0121, current, accumulated, nextPC },
        { OP_JUMP_IF_ACCUMULATED_INPUT_MASK, 0x32, 0x0121, current, accumulated, jumpPC },
        { OP_JUMP_IF_PAD_MASK,               0x31, 0x0241, current, accumulated, jumpPC },
        { OP_JUMP_IF_ACCUMULATED_INPUT_MASK, 0x32, 0x0241, current, accumulated, nextPC },
        { OP_JUMP_IF_PAD_MASK,               0x31, 0,      current, accumulated, jumpPC },
        { OP_JUMP_IF_ACCUMULATED_INPUT_MASK, 0x32, 0,      current, accumulated, jumpPC },
        { OP_JUMP_IF_PAD_MASK,               0x31, 0x0121, 0,       0,           jumpPC },
        { OP_JUMP_IF_ACCUMULATED_INPUT_MASK, 0x32, 0x0241, 0,       0,           jumpPC },
        { OP_E2,                            0xE2, 0x0120, current, accumulated, nextPC },
        { OP_E3,                            0xE3, 0x0120, current, accumulated, jumpPC },
        { OP_E2,                            0xE2, 0x0240, current, accumulated, jumpPC },
        { OP_E3,                            0xE3, 0x0240, current, accumulated, nextPC },
        { OP_E2,                            0xE2, 0x0100, current, accumulated, jumpPC },
        { OP_E3,                            0xE3, 0x0200, current, accumulated, jumpPC },
        { OP_E2,                            0xE2, 0,      0,       0,           nextPC },
        { OP_E3,                            0xE3, 0,      0,       0,           nextPC },
        { OP_RESET_ACCUMULATED_INPUT_MASK, resetOpcode, 0, current, accumulated, 9 },
    };
    sFieldScriptEntity actor = { 0 };
    u8 script[jumpPC + 1] = { 0 };
    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        unsigned opcode = cases[i].opcode;
        unsigned operand = cases[i].operand;
        unsigned expectedAccumulated = opcode == resetOpcode ? 0 : cases[i].accumulatedLatch;
        actor.mCC_scriptPC = startPC;
        script[startPC] = (u8)opcode;
        script[startPC + 1] = (u8)operand;
        script[startPC + 2] = (u8)(operand >> 8);
        script[startPC + 3] = 0x34;
        script[startPC + 4] = 0x12;
        padButtonForScripts = cases[i].currentLatch;
        padButtonForScripts2 = cases[i].accumulatedLatch;

        cases[i].handler();

        EXPECTF(actor.mCC_scriptPC == cases[i].expectedPC,
                "case %zu, opcode 0x%02X, operand 0x%04X: expected PC 0x%04X, got 0x%04X",
                i + 1, opcode, operand, (unsigned)cases[i].expectedPC, (unsigned)actor.mCC_scriptPC);
        EXPECTF(padButtonForScripts == cases[i].currentLatch,
                "case %zu, opcode 0x%02X: expected current latch 0x%04X, got 0x%04X",
                i + 1, opcode, (unsigned)cases[i].currentLatch, (unsigned)padButtonForScripts);
        EXPECTF(padButtonForScripts2 == expectedAccumulated,
                "case %zu, opcode 0x%02X: expected accumulated latch 0x%04X, got 0x%04X",
                i + 1, opcode, expectedAccumulated, (unsigned)padButtonForScripts2);
    }

    if (failures) {
        return 1;
    }
    printf("gameplay_fieldpadmasktest: pad mask, equality and reset passed (%d checks)\n", checks);
    return 0;
}
