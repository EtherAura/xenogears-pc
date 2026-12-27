#include <stdlib.h>

#include "field/field.h"
#include "field_mecha/mecha.h"
#include "pc_game.h"
#include "pc_gameplay.h"
#include "pc_wide.h"
#include "test/check.h"

void addDialogWindowsToOT(OTag* ot, s32 odd);
void dialogWindowSetupForRendering(OTag* ot, s32 odd, s32 index);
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
static int textVisits[2];

void setVar(s32 index, s32 value) {
    writes++;
    writtenIndex = index;
    writtenValue = value;
}

/* The synthetic display actor never requests a script stop. */
void OP_STOP(void) { abort(); }

/* The prompt is already printed and timed advancement is disabled. With
 * autoEcho set (off by default), the stub records its waiting argument and
 * returns it, as an auto-advance whose timer has already run out would. */
static int autoEcho;
static int autoCalls;
static int autoWaiting;

int pcGameplayDialogueAuto(int context, int waiting, unsigned int now) {
    if (!autoEcho) {
        return 0;
    }
    autoCalls++;
    autoWaiting = waiting;
    return waiting;
}
s32 __wrap_addDialogWindowsToOTSub2(DialogWindow18* text, u8* page) { return 0; }
void __wrap_updateAndRenderTextForDialogWindow(DialogWindow18* text, void* ot, s32 odd) {
    for (int slot = 0; slot < 2; slot++) {
        if (text == &gDialogWindows[slot].m18_text) {
            textVisits[slot]++;
        }
    }
}

/* An Enhanced build runs this fixture on a native script tick. */
s32 pcFieldOffTick(void) { return 0; }
s32 pcFieldSubIndex(void) { return 0; }
s32 pcFieldSubFrames(void) { return 1; }
void pcGameplaySetDialogHideLines(int hide) {}
int pcMinigamePromptOn(void) { return 0; } /* no minigame match's prompt takes the presses */
int pcMinigameSecondConfirm(void) { return 0; } /* nor has a second player's confirm */

/* Draw packets have no renderer in this test. */
void pcPrimLinked(void) {}
static int waitIcons;
void pcTextureClass(void* prim, int kind) {
    if (prim == &gDialogWindows[0].m3C4_waitIcon.m1C_sprt[0]) waitIcons++;
}
void pcFieldPicAdd(int slot, int value) {}
s32 pcFieldDialogDx(s32 window) { return 0; }
uptr pcFieldOtHead(OTag* ot) { return getaddr(ot); }
void pcFieldOtShift(OTag* ot, uptr head, s32 dx) {}
u16 GetTPage(s32 tp, s32 abr, s32 x, s32 y) { return 0; }
void SetDrawMode(DR_MODE* p, s32 dfe, s32 dtd, s32 tpage, RECT* tw) {}

static int checkPriorityConfirmation(int frontSlot) {
    enum { displayId = 1, displaySentinel = 0x7E, stopBit = 0x8 };
    const int ownerIds[] = { 0, 2 };
    const int startRows[] = { 2, 4 };
    const int relativeRows[] = { 1, 0 };
    const int confirmedRows[] = { 3, 4 };
    sFieldScriptEntity scripts[] = {
        { .m81_selectedMultichoiceLine = 0xFF },
        { .m81_selectedMultichoiceLine = displaySentinel },
        { .m81_selectedMultichoiceLine = 0xFF },
    };
    sFieldEntity actors[] = {
        { .m4C_scriptEntity = &scripts[0] },
        { .m4C_scriptEntity = &scripts[1] },
        { .m4C_scriptEntity = &scripts[2] },
    };
    sFieldEntity* savedActors = fieldSceneState.m290_actorArray;
    OTag ot = 0;

    fieldSceneState.m290_actorArray = actors;
    dialogWindowsFrameCount = 0;
    dialogWindowsFrameCount2 = 0;
    g_frameOddOrEven = 0;
    gDialogDrModes[0][0] = (DR_MODE){ 0 };
    g_playTimeInVsync = 0;
    g_padButtonForField = 0;
    for (int slot = 0; slot < 4; slot++) {
        gDialogWindows[slot] = (DialogWindow){ .m40E_state = -1, .m410_priority = 0xFFFF };
    }
    for (int slot = 0; slot < 2; slot++) {
        DialogWindow* window = &gDialogWindows[slot];
        textVisits[slot] = 0;
        *window = (DialogWindow){
            .m410_priority = slot != frontSlot,
            .m414_keepOpen = 1,
            .m416_fieldActorId = ownerIds[slot],
            .m418_actorId = displayId,
            .m37C_cursor = {
                .m2_startOfMultiChoice = startRows[slot],
                .m4_numMaxMultiChoiceSelection = 2,
                .m6_currentMultiChoiceSelection = relativeRows[slot],
            },
            .m18_text = { .m10_flags = 0xC, .m6B_stopReason = 1 },
        };
        CHECK(window->m37C_cursor.m0_state == 0);
        CHECK(window->m18_text.m10_flags & stopBit);
        CHECK(window->m18_text.m6B_stopReason == 1);
    }

    padButtonForDialogs = 0x20;
    addDialogWindowsToOT(&ot, 0);
    padButtonForDialogs = 0;
    fieldSceneState.m290_actorArray = savedActors;

    const DialogWindow* front = &gDialogWindows[frontSlot];
    int backSlot = 1 - frontSlot;
    const DialogWindow* back = &gDialogWindows[backSlot];
    CHECK(textVisits[0] == 1);
    CHECK(textVisits[1] == 1);
    CHECK(front->m37C_cursor.m0_state == -1);
    CHECK((front->m18_text.m10_flags & stopBit) == 0);
    CHECK(scripts[ownerIds[frontSlot]].m81_selectedMultichoiceLine == confirmedRows[frontSlot]);
    CHECK(back->m37C_cursor.m0_state == 0);
    CHECK(back->m37C_cursor.m6_currentMultiChoiceSelection == relativeRows[backSlot]);
    CHECK(back->m18_text.m10_flags & stopBit);
    CHECK(scripts[ownerIds[backSlot]].m81_selectedMultichoiceLine == 0xFF);
    CHECK(front->m40E_state == 0);
    CHECK(back->m40E_state == 0);
    CHECK(scripts[displayId].m81_selectedMultichoiceLine == displaySentinel);
    return 0;
}

/* Auto-advance with an expired timer: one window, its choice armed
 * (cursorState 0) or a stopped page with no choice (cursorState -1). */
static int checkAutoAdvance(s16 cursorState) {
    enum { ownerId = 0, displayId = 1, displaySentinel = 0x7E, stopBit = 0x8 };
    sFieldScriptEntity scripts[] = {
        [ownerId] = { .m81_selectedMultichoiceLine = 0xFF },
        [displayId] = { .m81_selectedMultichoiceLine = displaySentinel },
    };
    sFieldEntity actors[] = {
        [ownerId] = { .m4C_scriptEntity = &scripts[ownerId] },
        [displayId] = { .m4C_scriptEntity = &scripts[displayId] },
    };
    sFieldEntity* savedActors = fieldSceneState.m290_actorArray;
    DialogWindow* window = &gDialogWindows[0];
    OTag ot = 0;

    fieldSceneState.m290_actorArray = actors;
    dialogWindowsFrameCount = 0;
    dialogWindowsFrameCount2 = 0;
    g_frameOddOrEven = 0;
    gDialogDrModes[0][0] = (DR_MODE){ 0 };
    g_playTimeInVsync = 0;
    g_padButtonForField = 0;
    padButtonForDialogs = 0;
    for (int slot = 0; slot < 4; slot++) {
        gDialogWindows[slot] = (DialogWindow){ .m40E_state = -1, .m410_priority = 0xFFFF };
    }
    textVisits[0] = 0;
    textVisits[1] = 0;
    *window = (DialogWindow){
        .m408_openAnimationCounter = 0,
        .m410_priority = 0,
        .m414_keepOpen = 1,
        .m416_fieldActorId = ownerId,
        .m418_actorId = displayId,
        .m37C_cursor = {
            .m0_state = cursorState,
            .m2_startOfMultiChoice = 2,
            .m4_numMaxMultiChoiceSelection = 2,
            .m6_currentMultiChoiceSelection = 1,
        },
        .m18_text = { .m10_flags = 0xC, .m6B_stopReason = 1 },
    };
    CHECK(window->m40E_state == 0);
    CHECK(window->m18_text.m10_flags & stopBit);

    autoEcho = 1;
    autoCalls = 0;
    autoWaiting = -1;
    addDialogWindowsToOT(&ot, 0);
    int calls = autoCalls;
    int waiting = autoWaiting;
    autoEcho = 0;
    autoCalls = 0;
    autoWaiting = -1;
    fieldSceneState.m290_actorArray = savedActors;

    CHECK(calls == 1);
    CHECK(textVisits[0] == 1);
    if (cursorState == 0) {
        /* An armed choice: the auto press must wait, so nothing answers it. */
        CHECK(waiting == 0);
        CHECK(window->m37C_cursor.m0_state == 0);
        CHECK(window->m37C_cursor.m6_currentMultiChoiceSelection == 1);
        CHECK(window->m18_text.m10_flags & stopBit);
        CHECK(scripts[ownerId].m81_selectedMultichoiceLine == 0xFF);
    } else {
        /* The control: the same press reaches a stopped page and advances it. */
        CHECK(waiting == 1);
        CHECK(window->m37C_cursor.m0_state == -1);
        CHECK((window->m18_text.m10_flags & stopBit) == 0);
    }
    CHECK(window->m40E_state == 0);
    CHECK(scripts[displayId].m81_selectedMultichoiceLine == displaySentinel);

    for (int slot = 0; slot < 4; slot++) {
        gDialogWindows[slot] = (DialogWindow){ .m40E_state = -1, .m410_priority = 0xFFFF };
    }
    textVisits[0] = 0;
    textVisits[1] = 0;
    return 0;
}

/* One frame on an armed two-row choice (start 2, relative row 0, text
 * highlight on row 2), its buffered input given by the two pad latches.
 * Confirm with Down (combined): the priority pass latches the answer before
 * updateMultiChoice, whose armed-state gate then skips the move, so the
 * answer is the row highlighted before this frame's Down. Down alone (the
 * control): the same window moves to relative row 1, highlight 3. */
static int checkConfirmWithDown(int combined) {
    enum { ownerId = 0, displayId = 1, displaySentinel = 0x7E, confirm = 0x20, down = 0x4000 };
    sFieldScriptEntity scripts[] = {
        [ownerId] = { .m81_selectedMultichoiceLine = 0xFF },
        [displayId] = { .m81_selectedMultichoiceLine = displaySentinel },
    };
    sFieldEntity actors[] = {
        [ownerId] = { .m4C_scriptEntity = &scripts[ownerId] },
        [displayId] = { .m4C_scriptEntity = &scripts[displayId] },
    };
    sFieldEntity* savedActors = fieldSceneState.m290_actorArray;
    DialogWindow* window = &gDialogWindows[0];
    OTag ot = 0;

    fieldSceneState.m290_actorArray = actors;
    dialogWindowsFrameCount = 0;
    dialogWindowsFrameCount2 = 0;
    g_frameOddOrEven = 0;
    gDialogDrModes[0][0] = (DR_MODE){ 0 };
    g_playTimeInVsync = 0;
    g_padButtonForField = 0;
    padButtonForDialogs = 0;
    for (int slot = 0; slot < 4; slot++) {
        gDialogWindows[slot] = (DialogWindow){ .m40E_state = -1, .m410_priority = 0xFFFF };
    }
    textVisits[0] = 0;
    textVisits[1] = 0;
    *window = (DialogWindow){
        .m408_openAnimationCounter = 0,
        .m410_priority = 0,
        .m414_keepOpen = 1,
        .m416_fieldActorId = ownerId,
        .m418_actorId = displayId,
        .m37C_cursor = {
            .m0_state = 0,
            .m2_startOfMultiChoice = 2,
            .m4_numMaxMultiChoiceSelection = 2,
            .m6_currentMultiChoiceSelection = 0,
        },
        .m18_text = { .m10_flags = 0xC, .m6B_stopReason = 1, .m6E_selectedLineForMultiChoice = 2 },
    };
    CHECK(window->m40E_state == 0);
    CHECK(window->m37C_cursor.m0_state == 0);
    CHECK(window->m18_text.m6E_selectedLineForMultiChoice == 2);

    padButtonForDialogs = combined ? confirm : 0;
    g_padButtonForField = down;
    addDialogWindowsToOT(&ot, 0);
    padButtonForDialogs = 0;
    g_padButtonForField = 0;
    fieldSceneState.m290_actorArray = savedActors;

    CHECK(textVisits[0] == 1);
    if (combined) {
        /* Latched before the move: the pre-Down row answers, not row 3. */
        CHECK(window->m37C_cursor.m0_state == -1);
        CHECK(window->m37C_cursor.m6_currentMultiChoiceSelection == 0);
        CHECK(window->m18_text.m6E_selectedLineForMultiChoice == 2);
        CHECK(scripts[ownerId].m81_selectedMultichoiceLine == 2);
    } else {
        /* The control: Down alone moves the cursor and its highlight. */
        CHECK(window->m37C_cursor.m0_state == 0);
        CHECK(window->m37C_cursor.m6_currentMultiChoiceSelection == 1);
        CHECK(window->m18_text.m6E_selectedLineForMultiChoice == 3);
        CHECK(scripts[ownerId].m81_selectedMultichoiceLine == 0xFF);
    }
    CHECK(window->m40E_state == 0);
    CHECK(scripts[displayId].m81_selectedMultichoiceLine == displaySentinel);

    for (int slot = 0; slot < 4; slot++) {
        gDialogWindows[slot] = (DialogWindow){ .m40E_state = -1, .m410_priority = 0xFFFF };
    }
    textVisits[0] = 0;
    textVisits[1] = 0;
    return 0;
}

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

    for (int frontSlot = 0; frontSlot < 2; frontSlot++) {
        if (checkPriorityConfirmation(frontSlot) != 0) {
            return 1;
        }
    }
    if (checkAutoAdvance(0) != 0 || checkAutoAdvance(-1) != 0) {
        return 1;
    }
    if (checkConfirmWithDown(1) != 0 || checkConfirmWithDown(0) != 0) {
        return 1;
    }

    /* A chest hides the wait icon. A normal message in the same slot still draws it. */
    for (int chest = 1; chest >= 0; chest--) {
        ot = 0;
        waitIcons = 0;
        *window = (DialogWindow){
            .m40C_flags = 1 | (chest ? PC_DIALOG_CHEST : 0),
            .m37C_cursor.m0_state = -1,
            .mAC_frame = { .m4_width = 160, .m6_height = 42 },
        };
        dialogWindowSetupForRendering(&ot, 0, 0);
        CHECK(window->mAC_frame.m30_backgroundTile[0].w == 160);
        CHECK(waitIcons == !chest);
    }

    printf("field choice confirm: %d checks passed\n", checks);
    return 0;
}
