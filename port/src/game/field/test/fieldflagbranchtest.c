#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "../../../test/check.h"

void OP_JUMP_IF(void);

s16 fieldVars[0x400];
sFieldScriptEntity* pCurrentFieldScriptActor;
u8* pCurrentFieldScriptFile;
FieldScriptData* rawFieldScriptData;

static int checks;
static int failures;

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

    if (failures) {
        return 1;
    }
    printf("fieldflagbranchtest: set and clear predicates passed (%d checks)\n", checks);
    return 0;
}
