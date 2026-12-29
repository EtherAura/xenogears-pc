#include <stdlib.h>

#include "field/field.h"
#include "main/filesystem.h"
#include "main/memory.h"
#include "main/sound.h"
#include "pc_gametext.h"
#include "pc_glyph.h"
#include "pc_retail_heap.h"
#include "pc_state.h"
#include "test/check.h"

void OP_CLOSE_CURRENT_ACTOR_DIALOG(void);
void stepDialogWindows(void);
s32 allocateDialogWindow(void);
void flagWindowOpenBF(s32 bit);
s32 findDialogWindowForCurrentActor(s32* slot);
void SetDrawMode(DR_MODE* mode, s32 dfe, s32 dtd, s32 tpage, RECT* rect);
void traceNextAlloc(s32 tag);

enum {
    oldOwner = 0, oldDisplay = 1, newOwner = 2, newDisplay = 3,
    width = 10, height = 1, imageBytes = (width + 4) * 14 * sizeof(u16),
};

DialogWindow gDialogWindows[4];
FieldBss_800AF880 fieldSceneState;
FieldBss_800B2184 op9DVar1;
sFieldScriptEntity* pCurrentFieldScriptActor;
u8* pCurrentFieldScriptFile;
s32 currentFieldActorId;
s32 g_breakCurrentScript;
s32 fieldMapNumber;
s32 dialogWindowVar1[4] = { 0, 0, -1, -1 };
s32 createDialogWindowCounter;
s16 dialogWindowOpenAnimationNumFrames = 8;
u16 windowOpenBF[] = { 3 };
u16 windowsDefaultPositions[8] = { 0x140, 0x100 };
u8* rawFieldDialogBundle;
MATRIX g_currentProjectionMatrix;
s16 dialogWindowPortraitPolySetups[16];
u16 textSpriteMode0;
u16 textSpriteMode1;
int pcGameTextOn;

static int checks;
static DialogWindow18Line newLines[height];
static u16 newImage[imageBytes / sizeof(u16)];

typedef enum {
    HEAP_FREE, HEAP_TAG, HEAP_ALLOC, CLEAR_IMAGE, SEMI_TRANS, TPAGE, DRAW_MODE,
    READ_VAR, SOUND, CD_DIRECTORY, CD_LOAD,
} CallKind;

typedef struct {
    CallKind kind;
    const void* ptr;
    s32 a, b, c, d;
} Call;

static Call calls[32];
static size_t callCount;

static void record(Call call) {
    if (callCount == sizeof(calls) / sizeof(calls[0])) {
        fprintf(stderr, "Too many dialog calls\n");
        abort();
    }
    calls[callCount++] = call;
}

static int checkCalls(const Call* expected, size_t count) {
    CHECK(callCount == count);
    for (size_t i = 0; i < count; i++) {
        const Call* actual = &calls[i];
        const Call* want = &expected[i];
        if (actual->kind != want->kind || actual->ptr != want->ptr ||
            actual->a != want->a || actual->b != want->b || actual->c != want->c || actual->d != want->d) {
            fprintf(stderr, "Dialog call %zu: got %d %p (%d, %d, %d, %d), expected %d %p (%d, %d, %d, %d)\n",
                    i, actual->kind, (void*)actual->ptr, actual->a, actual->b, actual->c, actual->d,
                    want->kind, (void*)want->ptr, want->a, want->b, want->c, want->d);
            return 1;
        }
        checks++;
    }
    callCount = 0;
    return 0;
}

s32 freeHeap(void* ptr) {
    record((Call){ HEAP_FREE, ptr });
    return 0;
}

void traceNextAlloc(s32 tag) { record((Call){ HEAP_TAG, NULL, tag }); }
s32 pcHeapRequest(s32 nativeSize, s32 retailSize) { return nativeSize; }
s32 pcHeapRequestType(const char* name, s32 size) { return size; }

void* allocateHeap(s32 size, s32 flags) {
    if (size == sizeof(newLines)) {
        record((Call){ HEAP_ALLOC, newLines, size, flags });
        return newLines;
    }
    if (size == sizeof(newImage)) {
        record((Call){ HEAP_ALLOC, newImage, size, flags });
        return newImage;
    }
    fprintf(stderr, "Unexpected dialog allocation of %d bytes with flags %d\n", size, flags);
    abort();
}

void pcGlyphClearRAM(const void* image, int bytes, unsigned planes) {
    record((Call){ CLEAR_IMAGE, image, bytes, planes });
}

void SetSemiTrans(void* p, s32 enabled) { record((Call){ SEMI_TRANS, p, enabled }); }

u16 GetTPage(s32 tp, s32 abr, s32 x, s32 y) {
    record((Call){ TPAGE, NULL, tp, abr, x, y });
    return x / 64;
}

void SetDrawMode(DR_MODE* mode, s32 dfe, s32 dtd, s32 tpage, RECT* rect) {
    record((Call){ DRAW_MODE, mode, dfe, dtd, tpage, rect != NULL });
}

s32 getVariable(s32 index) {
    record((Call){ READ_VAR, NULL, index });
    return index;
}

/* Any sound or CD request is unexpected in this lifecycle. */
void playSoundEffectSub(u32 channel, s32 id, u32 volume, u16 pan) {
    record((Call){ SOUND, NULL, channel, id, volume, pan });
}

s32 setCurrentDirectory(s32 directory, s32 offset) {
    record((Call){ CD_DIRECTORY, NULL, directory, offset });
    return 0;
}

s32 batchStartLoadingFiles(LoadingBatchCommand* batch, s32 a, s32 b) {
    record((Call){ CD_LOAD, batch, a, b });
    return 0;
}

/* Mode 3 with no portrait and a raw bundle bypasses these paths. */
MATRIX* CompMatrix(MATRIX* a, MATRIX* b, MATRIX* out) { abort(); }
void SetRotMatrix(MATRIX* matrix) { abort(); }
void SetTransMatrix(MATRIX* matrix) { abort(); }
s32 RotTransPers(SVECTOR* v, s32* sxy, s32* depth, s32* flag) { abort(); }
u16 GetClut(s32 x, s32 y) { abort(); }
u8* pcGameTextString(u8* bundle, s32 index) { abort(); }

static struct {
    int calls;
    const void* window;
    const u8* text;
    s32 table, line;
} windowLineNote;
void pcGameTextWindowLine(const void* window, const u8* text, s32 table, s32 line) {
    windowLineNote.calls++;
    windowLineNote.window = window;
    windowLineNote.text = text;
    windowLineNote.table = table;
    windowLineNote.line = line;
}

int main(void) {
    enum { startPC = 4, slot = 0 };
    u8 script[startPC + 2] = { [startPC] = 0xF4, [startPC + 1] = 0 };
    sFieldScriptEntity scripts[] = {
        [oldOwner] = { .mCC_scriptPC = startPC },
        [oldDisplay] = { .mCC_scriptPC = startPC },
        [newOwner] = { .m80_dialogPortrait = 0xFF },
        [newDisplay] = { 0 },
    };
    sFieldEntity actors[] = {
        { .m4C_scriptEntity = &scripts[oldOwner] },
        { .m4C_scriptEntity = &scripts[oldDisplay] },
        { .m4C_scriptEntity = &scripts[newOwner] },
        { .m4C_scriptEntity = &scripts[newDisplay] },
    };
    u16 bundle[] = { 1, 0, 6, 0 }; /* One offset and a synthetic empty page. */
    u8 queuedText[2][2] = { { 0x20, 0 }, { 0x21, 0 } };
    DialogQueue tail = { .m4_dialogPointer = queuedText[1] };
    DialogQueue head = { .m0_pNext = &tail, .m4_dialogPointer = queuedText[0] };
    DialogWindow18Line oldLine = { 0 };
    u16 oldImage[1] = { 0 };
    DialogWindow* window = &gDialogWindows[slot];
    DialogWindow* neighbor = &gDialogWindows[1];
    DialogWindow18* text = &window->m18_text;
    s32 foundSlot = -1;

    fieldSceneState.m290_actorArray = actors;
    pCurrentFieldScriptFile = script;
    rawFieldDialogBundle = (u8*)bundle;
    for (int i = 2; i < 4; i++) {
        gDialogWindows[i] = (DialogWindow){ .m40E_state = -1, .m410_priority = 0xFFFF };
    }
    *neighbor = (DialogWindow){
        .m410_priority = 1, .m414_keepOpen = -1, .m416_fieldActorId = 4,
        .m18_text = { .m10_flags = 4 },
    };
    *window = (DialogWindow){
        .m408_openAnimationCounter = 2, .m412_onTop = 1, .m414_keepOpen = -1,
        .m416_fieldActorId = oldOwner, .m418_actorId = oldDisplay,
        .m18_text = {
            .m10_flags = 0x20E, .m84_delay = 5, .m6C_autoClose = 1,
            .m6B_stopReason = 1, .m6E_selectedLineForMultiChoice = 0,
            .m8C_queue = &head, .m82_queueCount = 2,
            .m28_perLineBuffer = &oldLine, .m2C_inRamDialogTextImage = oldImage,
        },
    };

    currentFieldActorId = oldDisplay;
    pCurrentFieldScriptActor = &scripts[oldDisplay];
    OP_CLOSE_CURRENT_ACTOR_DIALOG();
    CHECK(scripts[oldDisplay].mCC_scriptPC == 6);
    CHECK(g_breakCurrentScript == 1);
    CHECK(window->m414_keepOpen == -1);
    CHECK(neighbor->m414_keepOpen == -1);
    CHECK(window->m40E_state == 0);
    CHECK(callCount == 0);

    currentFieldActorId = oldOwner;
    pCurrentFieldScriptActor = &scripts[oldOwner];
    g_breakCurrentScript = 0;
    OP_CLOSE_CURRENT_ACTOR_DIALOG();
    CHECK(scripts[oldOwner].mCC_scriptPC == 6);
    CHECK(g_breakCurrentScript == 1);
    CHECK(window->m414_keepOpen == 0);
    CHECK(window->m40E_state == 0);
    CHECK(callCount == 0);

    stepDialogWindows();
    const Call releaseCalls[] = {
        { HEAP_FREE, &head }, { HEAP_FREE, &tail },
        { HEAP_FREE, &oldLine }, { HEAP_FREE, oldImage },
    };
    CHECK(checkCalls(releaseCalls, sizeof(releaseCalls) / sizeof(releaseCalls[0])) == 0);
    CHECK(window->m416_fieldActorId == 0xFF);
    CHECK(window->m418_actorId == oldDisplay);
    CHECK(window->m40E_state == -1);
    CHECK(window->m414_keepOpen == -1);
    CHECK(window->m410_priority == 0xFFFF);
    CHECK(window->m37C_cursor.m0_state == -1);
    CHECK(window->m412_onTop == 0);
    CHECK(window->m408_openAnimationCounter == 1);
    CHECK(text->m8C_queue == NULL);
    CHECK(text->m82_queueCount == 0);
    CHECK(text->m84_delay == 0);
    CHECK(text->m6C_autoClose == 0);
    CHECK(text->m10_flags == 2);
    CHECK(dialogWindowVar1[slot] == -1);
    CHECK(windowOpenBF[0] == 2);
    CHECK(neighbor->m40E_state == 0);
    CHECK(neighbor->m410_priority == 1);
    CHECK(neighbor->m414_keepOpen == -1);
    CHECK(neighbor->m18_text.m10_flags == 4);

    CHECK(allocateDialogWindow() == slot);
    CHECK(window->m410_priority == 0);
    CHECK(neighbor->m410_priority == 2);
    CHECK(callCount == 0);

    op9DVar1.m52_dialogWindowOpenAnimationNumFrames = 8;
    CHECK(createDialogWindow(24, 32, 0, slot, width, height, newOwner, newDisplay, 3, 0, 0) == 0);
    CHECK(windowOpenBF[0] == 2);
    flagWindowOpenBF(slot);
    const Call creationCalls[] = {
        { READ_VAR, NULL, 0x16 }, { READ_VAR, NULL, 0x18 },
        { READ_VAR, NULL, 0x1A }, { READ_VAR, NULL, 0x1C },
        { HEAP_TAG, NULL, 0x29 }, { HEAP_ALLOC, newLines, sizeof(newLines), 2 },
        { HEAP_TAG, NULL, 0x28 }, { HEAP_ALLOC, newImage, sizeof(newImage), 2 },
        { CLEAR_IMAGE, newImage, sizeof(newImage), 3 }, { SEMI_TRANS, &text->m48_textTile[0], 1 },
        { TPAGE, NULL, 0, 0, 0x140, 0x100 }, { DRAW_MODE, &text->m30_textTileDrawMode[0], 0, 0, 5, 0 },
        { TPAGE, NULL, 0, 0, 0x180, 0x100 }, { DRAW_MODE, &text->m30_textTileDrawMode[1], 0, 0, 6, 0 },
    };
    CHECK(checkCalls(creationCalls, sizeof(creationCalls) / sizeof(creationCalls[0])) == 0);
    CHECK(window->m40E_state == 0);
    CHECK(window->m416_fieldActorId == newOwner);
    CHECK(window->m418_actorId == newDisplay);
    CHECK(window->m414_keepOpen == -1);
    CHECK(window->m408_openAnimationCounter == 8);
    CHECK(window->m37C_cursor.m0_state == -1);
    CHECK(window->m494_hasPortrait == 0);
    CHECK(window->mA8_dialogPointer == (u8*)bundle + 6);
    CHECK(windowLineNote.calls == 1 && windowLineNote.window == text &&
          windowLineNote.text == (u8*)bundle + 6 && windowLineNote.table == 0 && windowLineNote.line == 0);
    CHECK(text->m6E_selectedLineForMultiChoice == 0xFF);
    CHECK(text->m6B_stopReason == 0);
    CHECK(text->m8C_queue == NULL);
    CHECK(text->m82_queueCount == 0);
    CHECK(text->m28_perLineBuffer == newLines);
    CHECK(text->m2C_inRamDialogTextImage == newImage);
    CHECK(dialogWindowVar1[slot] == 0);
    CHECK(createDialogWindowCounter == 1);
    CHECK(windowOpenBF[0] == 3);

    currentFieldActorId = oldOwner;
    CHECK(findDialogWindowForCurrentActor(&foundSlot) == -1);
    currentFieldActorId = newOwner;
    CHECK(findDialogWindowForCurrentActor(&foundSlot) == 0);
    CHECK(foundSlot == slot);
    CHECK(callCount == 0);

    /* Shared raw offsets (like US 619.54/.55/.56): createDialogWindow records the exact script index. */
    u16 sharedBundle[] = { 2, 0, 10, 10, 10, 0 };
    rawFieldDialogBundle = (u8*)sharedBundle;
    CHECK(createDialogWindow(24, 32, 2, 2, width, height, newOwner, newDisplay, 3, 0, 0) == 0);
    CHECK(gDialogWindows[2].mA8_dialogPointer == (u8*)sharedBundle + 10);
    CHECK(windowLineNote.calls == 2 && windowLineNote.window == &gDialogWindows[2].m18_text &&
          windowLineNote.text == (u8*)sharedBundle + 10 && windowLineNote.table == 0 && windowLineNote.line == 2);
    printf("field dialog reuse: %d checks passed\n", checks);
    return 0;
}
