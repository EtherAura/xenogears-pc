#include "field/field.h"
#include "field_mecha/mecha.h"
#include "pc_game.h"
#include "pc_gameplay.h"
#include "pc_wide.h"
#include "test/check.h"

void addDialogWindowsToOT(OTag* ot, s32 odd);

DialogWindow gDialogWindows[4];
FieldBss_800AF880 fieldSceneState;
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

/* The prompt is already printed and auto-advance is disabled. */
int pcGameplayDialogueAuto(int context, int waiting, unsigned int now) { return 0; }
s32 __wrap_addDialogWindowsToOTSub2(DialogWindow18* text, u8* page) { return 0; }
void __wrap_updateAndRenderTextForDialogWindow(DialogWindow18* text, void* ot, s32 odd) {}

/* Enhanced uses the same native tick as the original engine. */
s32 pcFieldOffTick(void) { return 0; }
s32 pcFieldSubIndex(void) { return 0; }
s32 pcFieldSubFrames(void) { return 1; }
void pcGameplaySetDialogHideLines(int hide) {}
int pcMinigamePromptOn(void) { return 0; } /* no minigame match's prompt takes the presses */
int pcMinigameSecondConfirm(void) { return 0; } /* nor has a second player's confirm */

/* Draw packets have no renderer in this test. */
void pcPrimLinked(void) {}
void pcTextureClass(void* prim, int kind) {}
void pcFieldPicAdd(int slot, int value) {}
s32 pcFieldDialogDx(s32 window) { return 0; }
uptr pcFieldOtHead(OTag* ot) { return getaddr(ot); }
void pcFieldOtShift(OTag* ot, uptr head, s32 dx) {}
u16 GetTPage(s32 tp, s32 abr, s32 x, s32 y) { return 0; }
void SetDrawMode(DR_MODE* p, s32 dfe, s32 dtd, s32 tpage, RECT* tw) {}

static void pressDirection(u16 button) {
    OTag ot = 0;

    g_padButtonForField = button;
    addDialogWindowsToOT(&ot, 0);
    g_padButtonForField = 0;
}

int main(void) {
    enum { up = 0x1000, down = 0x4000 };
    DialogWindow* window = &gDialogWindows[0];

    for (int i = 1; i < 4; i++) {
        gDialogWindows[i].m40E_state = -1;
        gDialogWindows[i].m410_priority = 0xFFFF;
    }
    window->m414_keepOpen = 1;
    window->m18_text.m10_flags = 0xC; /* Active text stopped at the choice. */
    window->m18_text.m6B_stopReason = 1;
    window->m18_text.m6E_selectedLineForMultiChoice = 2;
    window->m37C_cursor.m2_startOfMultiChoice = 2;
    window->m37C_cursor.m4_numMaxMultiChoiceSelection = 3;
    window->m37C_cursor.m6_currentMultiChoiceSelection = 0;

    pressDirection(up);
    CHECK(window->m37C_cursor.m6_currentMultiChoiceSelection == 2);
    CHECK(window->m18_text.m6E_selectedLineForMultiChoice == 4);

    pressDirection(down);
    CHECK(window->m37C_cursor.m6_currentMultiChoiceSelection == 0);
    CHECK(window->m18_text.m6E_selectedLineForMultiChoice == 2);

    window->m37C_cursor.m2_startOfMultiChoice = 3;
    window->m37C_cursor.m4_numMaxMultiChoiceSelection = 1;

    /* Start each one-option tick with no highlight so it must be written. */
    window->m18_text.m6E_selectedLineForMultiChoice = 0xFF;
    pressDirection(up);
    CHECK(window->m37C_cursor.m6_currentMultiChoiceSelection == 0);
    CHECK(window->m18_text.m6E_selectedLineForMultiChoice == 3);

    window->m18_text.m6E_selectedLineForMultiChoice = 0xFF;
    pressDirection(down);
    CHECK(window->m37C_cursor.m6_currentMultiChoiceSelection == 0);
    CHECK(window->m18_text.m6E_selectedLineForMultiChoice == 3);

    printf("field choice wrap: %d checks passed\n", checks);
    return 0;
}
