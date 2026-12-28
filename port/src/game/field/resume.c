/*
 * The field main loop's safe point (include/pc_state.h): fieldEntryPoint's
 * loop keeps its locals here at the top of each frame, where a canonical
 * state is saved, and takes them back when a stackless load starts the game
 * again there. Part of the field module: saved with its BSS.
 */
#include "common.h"
#include "pc_state.h"
#include "pc_game.h"
#include "partychange.h"

extern u16 g_padButtonForField;
void pcDiscardQueuedFieldStart(void);
void pcFieldStoryCopy(void) __attribute__((weak));

static struct {
    s32 firstFrame;
    s32 comboHeld;
} fieldLoop;

void pcFieldSafePoint(s32 firstFrame, s32 comboHeld) {
    if (pcFieldStoryCopy) pcFieldStoryCopy();
    fieldLoop.firstFrame = firstFrame;
    fieldLoop.comboHeld = comboHeld;
    pcSafePoint(PC_SAFE_FIELD);
}

/*
 * The loop's two waits (the pause; US only, the wait for a controller) go
 * round DrawSync(0), VSync(2), updateFieldInputs, checkSoftReboot until they
 * end, and never reach the loop's top meanwhile: each pass has this safe
 * point between its DrawSync and its VSync (the GPU idle, no field frame or
 * script step running, the music paused in the sound state). Which wait, the
 * play time it puts back when it ends, and the loop's locals.
 */
static struct {
    s32 kind; /* PC_FIELD_WAIT_PAUSE or PC_FIELD_WAIT_PAD */
    s32 playTime;
    s32 firstFrame;
    s32 comboHeld;
} fieldWait;

void pcFieldWaitSafePoint(s32 kind, s32 playTime, s32 firstFrame, s32 comboHeld) {
    pcFieldPartyChangeWait();
    fieldWait.kind = kind;
    fieldWait.playTime = playTime;
    fieldWait.firstFrame = firstFrame;
    fieldWait.comboHeld = comboHeld;
    pcSafePoint(PC_SAFE_FIELD_WAIT);
}

/* 1: the loop's top; 2: its call of openFieldMenu (a menu loop is the safe point);
 * PC_FIELD_WAIT_PAUSE, PC_FIELD_WAIT_PAD: that wait, with its play time to put back */
s32 pcFieldResume(s32* firstFrame, s32* comboHeld, s32* playTime) {
    if (PC_SAFE_MODE(pcResumeAt()) != PC_SAFE_MODE(PC_SAFE_FIELD)) {
        return 0;
    }
    if (pcResumeAt() == PC_SAFE_FIELD_WAIT) {
        *firstFrame = fieldWait.firstFrame;
        *comboHeld = fieldWait.comboHeld;
        *playTime = fieldWait.playTime;
        /* As at the top: a stale Start does not end the pause it was saved in. */
        pcDiscardQueuedFieldStart();
        g_padButtonForField &= (u16)~0x0800;
        pcResumeDone();
        return fieldWait.kind;
    }
    *firstFrame = fieldLoop.firstFrame;
    *comboHeld = fieldLoop.comboHeld;
    if (pcResumeMenu()) {
        return 2;
    }
    /* Ignore stale pause presses while keeping movement and action inputs. */
    pcDiscardQueuedFieldStart();
    g_padButtonForField &= (u16)~0x0800;
    pcResumeDone();
    return 1;
}

/* openFieldMenu's locals that outlive the menu (src/field/f_80078B5C.c) */
static struct {
    void* menuBuffer;
    uptr heapTop;
    void* walkMeshCopy;
    void* mechaState;
    u32 sfxLoops;
    s32 wideKind;
} fieldMenu;

void pcFieldMenuKeep(void* menuBuffer, uptr heapTop, void* walkMeshCopy, void* mechaState, u32 sfxLoops, s32 wideKind) {
    fieldMenu.menuBuffer = menuBuffer;
    fieldMenu.heapTop = heapTop;
    fieldMenu.walkMeshCopy = walkMeshCopy;
    fieldMenu.mechaState = mechaState;
    fieldMenu.sfxLoops = sfxLoops;
    fieldMenu.wideKind = wideKind;
}

s32 pcFieldMenuTake(void** menuBuffer, uptr* heapTop, void** walkMeshCopy, void** mechaState, u32* sfxLoops, s32* wideKind) {
    if (PC_SAFE_MODE(pcResumeAt()) != PC_SAFE_MODE(PC_SAFE_FIELD) || !pcResumeMenu()) {
        return 0;
    }
    *menuBuffer = fieldMenu.menuBuffer;
    *heapTop = fieldMenu.heapTop;
    *walkMeshCopy = fieldMenu.walkMeshCopy;
    *mechaState = fieldMenu.mechaState;
    *sfxLoops = fieldMenu.sfxLoops;
    *wideKind = fieldMenu.wideKind;
    return 1;
}
