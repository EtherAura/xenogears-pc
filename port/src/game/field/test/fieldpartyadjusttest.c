#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "main/game_state.h"
#include "../../../test/check.h"

void addPartyHP(s32 slot, s32 amount);
void damagePartyHP(s32 slot, s32 amount);
void addPartyMP(s32 slot, s32 amount);
void drainPartyMP(s32 slot, s32 amount);
void OP_7B(void);
void OP_7C(void);
void OP_7D(void);
void OP_7E(void);

s32 currentParty[3] = { 4, 0xFF, 1 };
s16 partySlotSelectionMasks[4] = { 7, 1, 2, 4 };
s16 fieldVars[0x400];
sFieldScriptEntity* pCurrentFieldScriptActor;
u8* pCurrentFieldScriptFile;
FieldScriptData* rawFieldScriptData;

static GameState fixtureState;
GameState* pKernelGameState = &fixtureState;

static int checks;
static int failures;

static void testHelpers(void) {
    GameStateCharacter* character = &fixtureState.m26C_party[4];

    character->m4E_MaxHP = 100;
    character->m4C_HP = 90;
    addPartyHP(0, 30);
    EXPECT(character->m4C_HP == 100);

    character->m4C_HP = 10;
    damagePartyHP(0, 10);
    EXPECT(character->m4C_HP == 1);

    character->m52_MaxMP = 20;
    character->m50_MP = 18;
    addPartyMP(0, 5);
    EXPECT(character->m50_MP == 20);

    character->m50_MP = 4;
    drainPartyMP(0, 7);
    EXPECT(character->m50_MP == 1);
}

static void testOpcodes(void) {
    enum { startPC = 8, endPC = 12, drainVariableOffset = 6 };
    static const struct {
        void (*run)(void);
        u8 opcode;
        u8 flags;
        u8 operand;
        int startMP1;
        int hp4, hp1;
        int mp4, mp1;
    } cases[] = {
        { OP_7B, 0x7B, 0x80, 15, 11,  1, 25, 18, 11 },
        { OP_7C, 0x7C, 0x81, 10, 11, 10, 40, 20, 11 },
        { OP_7D, 0x7D, 0x03, drainVariableOffset, 5, 10, 40, 18, 1 },
        { OP_7E, 0x7E, 0x82, 10, 11, 10, 40, 18, 11 },
        { OP_7E, 0x7E, 0x83, 10, 11, 10, 40, 18, 20 },
    };
    sFieldScriptEntity actor = { 0 };
    FieldScriptData scriptHeader = { 0 };
    GameStateCharacter* character4 = &fixtureState.m26C_party[4];
    GameStateCharacter* character1 = &fixtureState.m26C_party[1];
    GameStateCharacter* nonparty = &fixtureState.m26C_party[2];

    pCurrentFieldScriptActor = &actor;
    rawFieldScriptData = &scriptHeader;
    fieldVars[drainVariableOffset / 2] = 8;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        u8 script[] = {
            [startPC] = cases[i].opcode, cases[i].operand, 0, cases[i].flags,
        };
        unsigned opcode = cases[i].opcode;
        unsigned flags = cases[i].flags;

        pCurrentFieldScriptFile = script;
        actor.mCC_scriptPC = startPC;
        *character4 = (GameStateCharacter){ .m4C_HP = 10, .m4E_MaxHP = 100, .m50_MP = 18, .m52_MaxMP = 20 };
        *character1 = (GameStateCharacter){ .m4C_HP = 40, .m4E_MaxHP = 100, .m50_MP = cases[i].startMP1, .m52_MaxMP = 20 };
        *nonparty = (GameStateCharacter){ .m4C_HP = 37, .m4E_MaxHP = 90, .m50_MP = 9, .m52_MaxMP = 16 };

        cases[i].run();

        EXPECTF(character4->m4C_HP == cases[i].hp4 && character4->m50_MP == cases[i].mp4,
                "OP_%02X flags %02X: character 4 HP/MP %d/%d, expected %d/%d",
                opcode, flags, character4->m4C_HP, character4->m50_MP, cases[i].hp4, cases[i].mp4);
        EXPECTF(character1->m4C_HP == cases[i].hp1 && character1->m50_MP == cases[i].mp1,
                "OP_%02X flags %02X: character 1 HP/MP %d/%d, expected %d/%d",
                opcode, flags, character1->m4C_HP, character1->m50_MP, cases[i].hp1, cases[i].mp1);
        EXPECTF(nonparty->m4C_HP == 37 && nonparty->m4E_MaxHP == 90 &&
                nonparty->m50_MP == 9 && nonparty->m52_MaxMP == 16,
                "OP_%02X flags %02X: nonparty HP %d/%d, MP %d/%d",
                opcode, flags, nonparty->m4C_HP, nonparty->m4E_MaxHP, nonparty->m50_MP, nonparty->m52_MaxMP);
        EXPECTF(actor.mCC_scriptPC == endPC, "OP_%02X flags %02X: PC %d, expected %d",
                opcode, flags, actor.mCC_scriptPC, endPC);
    }
}

int main(void) {
    testHelpers();
    testOpcodes();
    if (failures) {
        return 1;
    }
    printf("gameplay_fieldpartyadjusttest: party HP/MP adjustments passed (%d checks)\n", checks);
    return 0;
}
