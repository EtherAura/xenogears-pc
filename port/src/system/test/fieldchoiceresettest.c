#include "field/field.h"
#include "test/check.h"

void OP_SETUP_MULTICHOICE(void);
void updateMultiChoice(s32 index, OTag* ot, s32 odd);

DialogWindow gDialogWindows[4];
sFieldScriptEntity* pCurrentFieldScriptActor;
u8* pCurrentFieldScriptFile;
s32 currentFieldActorId;
s32 fieldExectuteMaxCycles;
s32 g_breakCurrentScript;
u16 g_padButtonForField;

s32 pcFieldOffTick(void) { return 0; }

static int checks;

int main(void) {
    enum { actorId = 7, slot = 2, startPC = 4, firstLine = 3, lastLine = 4 };
    u8 script[startPC + 2] = {
        [startPC] = 0xA9, /* OP_SETUP_MULTICHOICE */
        [startPC + 1] = (firstLine << 4) | lastLine,
    };
    sFieldScriptEntity actor = {
        .m81_selectedMultichoiceLine = 1,
        .mCC_scriptPC = startPC,
    };
    DialogWindow18Line lines[lastLine + 1] = {0};
    DialogWindow* window = &gDialogWindows[slot];
    DialogWindow18* text = &window->m18_text;

    pCurrentFieldScriptActor = &actor;
    pCurrentFieldScriptFile = script;
    currentFieldActorId = actorId;

    /* Reuse the actor's open window with state left by a previous choice. */
    window->m416_fieldActorId = actorId;
    window->m37C_cursor.m0_state = -1;
    window->m37C_cursor.m6_currentMultiChoiceSelection = 1;
    text->mC_height = lastLine + 1;
    text->m28_perLineBuffer = lines;
    text->m10_flags = 8; /* The text printer has stopped at the end of text. */
    text->m6B_stopReason = 1;
    text->m6E_selectedLineForMultiChoice = lastLine;

    /* Text still printing (stop bit 8 clear, no delay): the opcode must wait
     * without arming the cursor or advancing, and Down must stay dead. */
    enum { seededStart = 1, seededCount = 5 };
    text->m10_flags = 4;
    text->m84_delay = 0;
    actor.m81_selectedMultichoiceLine = 1;
    window->m37C_cursor.m2_startOfMultiChoice = seededStart;
    window->m37C_cursor.m4_numMaxMultiChoiceSelection = seededCount;
    g_breakCurrentScript = 0;

    OP_SETUP_MULTICHOICE();

    CHECK(g_breakCurrentScript == 1);
    CHECK(actor.mCC_scriptPC == startPC);
    CHECK(window->m37C_cursor.m0_state == -1);
    CHECK(window->m37C_cursor.m6_currentMultiChoiceSelection == 1);
    CHECK(window->m37C_cursor.m2_startOfMultiChoice == seededStart);
    CHECK(window->m37C_cursor.m4_numMaxMultiChoiceSelection == seededCount);
    CHECK(actor.m81_selectedMultichoiceLine == 1);

    g_padButtonForField = 0x4000;
    updateMultiChoice(slot, NULL, 0);
    CHECK(text->m6E_selectedLineForMultiChoice == lastLine);
    CHECK(window->m37C_cursor.m6_currentMultiChoiceSelection == 1);
    g_padButtonForField = 0;

    /* The printer stops at the end of text: the retry arms the choice. */
    g_breakCurrentScript = 0;
    text->m10_flags = 8;
    text->m6B_stopReason = 1;

    OP_SETUP_MULTICHOICE();

    CHECK(actor.m81_selectedMultichoiceLine == 0xFF);
    CHECK(window->m37C_cursor.m0_state == 0);
    CHECK(window->m37C_cursor.m2_startOfMultiChoice == firstLine);
    CHECK(window->m37C_cursor.m6_currentMultiChoiceSelection == 0);
    CHECK(window->m37C_cursor.m4_numMaxMultiChoiceSelection == 2);
    CHECK(actor.mCC_scriptPC == startPC + 2);
    CHECK(g_breakCurrentScript == 1);

    CHECK(text->m6E_selectedLineForMultiChoice == lastLine);
    g_padButtonForField = 0;
    updateMultiChoice(slot, NULL, 0);

    CHECK(text->m6E_selectedLineForMultiChoice == firstLine);
    CHECK(actor.m81_selectedMultichoiceLine == 0xFF);
    printf("field choice reset: %d checks passed\n", checks);
    return 0;
}
