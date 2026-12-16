#include "common.h"
#include "psyq.h"
#include "field/field.h"
#include "main/game_state.h"
#include "../../../test/check.h"

void OPX_AD(void);
void OPX_B4(void);
void OPX_B2(void);
void OPX_B3(void);
void OPX_DB(void);
void OP_RESTORE_HP(void);
void OP_RESTORE_MP(void);
void OPX_AE(void);

enum { startPC = 8, rosterSize = 11 };

s32 currentParty[3] = { 4, 0xFF, 1 };
s16 fieldVars[0x400];
FieldBss_800B2184 op9DVar1;

static GameState state;
static sFieldScriptEntity actor;
static FieldScriptData scriptHeader;
GameState* pKernelGameState = &state;
sFieldScriptEntity* pCurrentFieldScriptActor = &actor;
FieldScriptData* rawFieldScriptData = &scriptHeader;
u8* pCurrentFieldScriptFile;

static int checks;
static int failures;

static void testReads(void) {
    static const struct {
        void (*run)(void);
        u8 opcode;
        u8 slot;
        int expected;
    } cases[] = {
        { OPX_AD, 0xAD, 2, 73 },
        { OPX_AD, 0xAD, 1, -7 },
        { OPX_B4, 0xB4, 2, 12 },
        { OPX_B4, 0xB4, 1, -7 },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        u8 script[] = { [startPC] = cases[i].opcode, 0x04, 0x01, cases[i].slot };
        pCurrentFieldScriptFile = script;
        actor.mCC_scriptPC = startPC;
        state.m26C_party[1] = (GameStateCharacter){ .m4C_HP = 73, .m50_MP = 12 };
        fieldVars[0x82] = -7;

        cases[i].run();

        EXPECTF(fieldVars[0x82] == cases[i].expected,
                "OPX_%02X slot %u: fieldVars[0x82] is %d, expected %d",
                (unsigned)cases[i].opcode, (unsigned)cases[i].slot,
                fieldVars[0x82], cases[i].expected);
        EXPECTF(actor.mCC_scriptPC == 12, "OPX_%02X slot %u: PC %u, expected 12",
                (unsigned)cases[i].opcode, (unsigned)cases[i].slot, (unsigned)actor.mCC_scriptPC);
    }
}

static void testWrites(void) {
    static const struct {
        void (*run)(void);
        u8 opcode;
        u8 operandHighByte;
        int expectedHP;
        int expectedMP;
    } cases[] = {
        { OPX_B2, 0xB2, 0x02, 100,  9 },
        { OPX_B2, 0xB2, 0x01,  60,  9 },
        { OPX_B3, 0xB3, 0x02,  60, 20 },
        { OPX_B3, 0xB3, 0x01,  60,  9 },
    };
    const GameStateCharacter* character4 = &state.m26C_party[4];
    const GameStateCharacter* character1 = &state.m26C_party[1];

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        unsigned opcode = cases[i].opcode;
        unsigned guard = cases[i].operandHighByte;
        /* The slot at PC+1 receives the write. PC+3 is both the operand
         * high byte and the slot tested for presence. */
        u8 script[] = { [startPC] = cases[i].opcode, 0, 0x04, cases[i].operandHighByte };
        pCurrentFieldScriptFile = script;
        actor.mCC_scriptPC = startPC;
        state.m26C_party[4] = (GameStateCharacter){
            .m4C_HP = 60, .m4E_MaxHP = 100, .m50_MP = 9, .m52_MaxMP = 20,
        };
        state.m26C_party[1] = (GameStateCharacter){
            .m4C_HP = 73, .m4E_MaxHP = 90, .m50_MP = 12, .m52_MaxMP = 16,
        };
        fieldVars[0x82] = guard == 1 ? 300 : 0;
        fieldVars[0x102] = guard == 2 ? 300 : 0;

        cases[i].run();

        EXPECTF(character4->m4C_HP == cases[i].expectedHP && character4->m50_MP == cases[i].expectedMP,
                "OPX_%02X guard %u: character 4 HP/MP %d/%d, expected %d/%d",
                opcode, guard, character4->m4C_HP, character4->m50_MP,
                cases[i].expectedHP, cases[i].expectedMP);
        EXPECTF(character1->m4C_HP == 73 && character1->m50_MP == 12,
                "OPX_%02X guard %u: character 1 HP/MP %d/%d, expected 73/12",
                opcode, guard, character1->m4C_HP, character1->m50_MP);
        EXPECTF(actor.mCC_scriptPC == 12, "OPX_%02X guard %u: PC %u, expected 12",
                opcode, guard, (unsigned)actor.mCC_scriptPC);
    }
}

static void testRestores(void) {
    static const struct {
        void (*run)(void);
        const char* name;
        int expectedPC;
    } cases[] = {
        { OPX_DB, "OPX_DB", 11 },
        { OP_RESTORE_HP, "OP_RESTORE_HP", 9 },
        { OP_RESTORE_MP, "OP_RESTORE_MP", 9 },
    };
    u8 script[] = { [startPC + 1] = 0x0A, 0x80 };
    pCurrentFieldScriptFile = script;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        actor.mCC_scriptPC = startPC;
        for (int character = 0; character < rosterSize; character++) {
            state.m26C_party[character] = (GameStateCharacter){
                .m4C_HP = 3, .m4E_MaxHP = 100 + character,
                .m50_MP = 4, .m52_MaxMP = 20 + character,
            };
        }

        cases[i].run();

        for (int character = 0; character < rosterSize; character++) {
            const GameStateCharacter* stats = &state.m26C_party[character];
            int restoreOne = cases[i].run == OPX_DB && character == 10;
            int hp = restoreOne || cases[i].run == OP_RESTORE_HP ? 100 + character : 3;
            int mp = restoreOne || cases[i].run == OP_RESTORE_MP ? 20 + character : 4;
            EXPECTF(stats->m4C_HP == hp && stats->m50_MP == mp,
                    "%s: character %d HP/MP %d/%d, expected %d/%d",
                    cases[i].name, character, stats->m4C_HP, stats->m50_MP, hp, mp);
        }
        EXPECTF(actor.mCC_scriptPC == cases[i].expectedPC, "%s: PC %u, expected %d",
                cases[i].name, (unsigned)actor.mCC_scriptPC, cases[i].expectedPC);
    }
}

static void testJumpSettings(void) {
    u8 script[] = { [startPC] = 0xAE, 0x02, 0x80, 0x06, 0x00, 0x14, 0x80 };
    pCurrentFieldScriptFile = script;
    actor.mCC_scriptPC = startPC;
    fieldVars[3] = 9;
    op9DVar1.m1BE_jumpCooldown = 77;

    OPX_AE();

    EXPECT(op9DVar1.m1C0_customJumpMode == 2);
    EXPECT(op9DVar1.m1C2_jumpAnimationId == 9);
    EXPECT(op9DVar1.m1BC_jumpCooldownReset == 20);
    EXPECT(op9DVar1.m1BE_jumpCooldown == 0);
    EXPECT(actor.mCC_scriptPC == 15);
}

int main(void) {
    testReads();
    testWrites();
    testRestores();
    testJumpSettings();
    if (failures) {
        return 1;
    }
    printf("gameplay_fieldpartyscripttest: party stat scripts and jump settings passed (%d checks)\n", checks);
    return 0;
}
