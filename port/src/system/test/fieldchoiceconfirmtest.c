#include <stdlib.h>

#include "field/field.h"
#include "field_mecha/mecha.h"
#include "pc_game.h"
#include "pc_gameplay.h"
#include "pc_wide.h"
#include "test/check.h"

void addDialogWindowsToOT(OTag* ot, s32 odd);
void OP_WAIT_DIALOG(void);

DialogWindow gDialogWindows[4];
FieldBss_800AF880 fieldSceneState;
sFieldScriptEntity* pCurrentFieldScriptActor;
s32 currentFieldActorId;
s32 fieldExectuteMaxCycles;
s32 g_breakCurrentScript;
u16 g_padButtonForField;
u16 padButtonForDialogs;
s32 g_playTimeInVsync;

DR_MODE gDialogDrModes[2][16];
s16 dialogWindowVramRects[19 * 4];
s16 dialogWindowOpenAnimationNumFrames;
s32 dialogWindowsFrameCount;
s32 dialogWindowsFrameCount2;
s32 g_frameOddOrEven;
u32 pcSlideEdgeStack[4];

static int checks;
static int writes;
static s32 writtenIndex;
static s32 writtenValue;

void setVar(s32 index, s32 value) {
    writes++;
    writtenIndex = index;
    writtenValue = value;
}

/* The synthetic display actor never requests a script stop. */
void OP_STOP(void) { abort(); }

/* The prompt is already printed and timed advancement is disabled. */
int pcGameplayDialogueAuto(int context, int waiting, unsigned int now) { return 0; }
s32 __wrap_addDialogWindowsToOTSub2(DialogWindow18* text, u8* page) { return 0; }
void __wrap_updateAndRenderTextForDialogWindow(DialogWindow18* text, void* ot, s32 odd) {}

/* An Enhanced build runs this fixture on a native script tick. */
s32 pcFieldOffTick(void) { return 0; }
s32 pcFieldSubIndex(void) { return 0; }
s32 pcFieldSubFrames(void) { return 1; }
void pcGameplaySetDialogHideLines(int hide) {}

/* Draw packets have no renderer in this test. */
void pcPrimLinked(void) {}
void pcTextureClass(void* prim, int kind) {}
void pcFieldPicAdd(int slot, int value) {}
s32 pcFieldDialogDx(s32 window) { return 0; }
uptr pcFieldOtHead(OTag* ot) { return getaddr(ot); }
void pcFieldOtShift(OTag* ot, uptr head, s32 dx) {}
u16 GetTPage(s32 tp, s32 abr, s32 x, s32 y) { return 0; }
void SetDrawMode(DR_MODE* p, s32 dfe, s32 dtd, s32 tpage, RECT* tw) {}

int main(void) {
    enum { ownerId = 0, displayId = 1, startPC = 4, displaySentinel = 0x7E };
    sFieldScriptEntity owner = {
        .m81_selectedMultichoiceLine = 0xFF,
        .mCC_scriptPC = startPC,
    };
    sFieldScriptEntity display = { .m81_selectedMultichoiceLine = displaySentinel };
    sFieldEntity actors[] = {
        [ownerId] = { .m4C_scriptEntity = &owner },
        [displayId] = { .m4C_scriptEntity = &display },
    };
    DialogWindow* window = &gDialogWindows[0];
    OTag ot = 0;

    fieldSceneState.m290_actorArray = actors;
    currentFieldActorId = ownerId;
    pCurrentFieldScriptActor = &owner;

    for (int i = 1; i < 4; i++) {
        gDialogWindows[i].m40E_state = -1;
        gDialogWindows[i].m410_priority = 0xFFFF;
    }
    window->m416_fieldActorId = ownerId;
    window->m418_actorId = displayId;
    window->m414_keepOpen = 1;
    window->m37C_cursor.m2_startOfMultiChoice = 2;
    window->m37C_cursor.m4_numMaxMultiChoiceSelection = 2;
    window->m37C_cursor.m6_currentMultiChoiceSelection = 1;
    window->m18_text.m10_flags = 0xC; /* Active text stopped at the choice. */
    window->m18_text.m6B_stopReason = 1;

    OP_WAIT_DIALOG();
    CHECK(g_breakCurrentScript == 1);
    CHECK(writes == 0);
    CHECK(owner.mCC_scriptPC == startPC);

    padButtonForDialogs = 0x20;
    addDialogWindowsToOT(&ot, 0);
    padButtonForDialogs = 0;
    CHECK(window->m37C_cursor.m0_state == -1);
    CHECK(owner.m81_selectedMultichoiceLine == 3);
    CHECK(display.m81_selectedMultichoiceLine == displaySentinel);
    CHECK(window->m40E_state == 0);

    g_breakCurrentScript = 0;
    OP_WAIT_DIALOG();
    CHECK(g_breakCurrentScript == 1);
    CHECK(writes == 0);
    CHECK(owner.mCC_scriptPC == startPC);

    window->m40E_state = -1;
    g_breakCurrentScript = 0;
    OP_WAIT_DIALOG();
    CHECK(writes == 1);
    CHECK(writtenIndex == 0x14);
    CHECK(writtenValue == 3);
    CHECK(owner.mCC_scriptPC == startPC + 1);

    printf("field choice confirm: %d checks passed\n", checks);
    return 0;
}
