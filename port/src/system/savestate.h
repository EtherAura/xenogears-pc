#ifndef PORT_SYSTEM_SAVESTATE_H
#define PORT_SYSTEM_SAVESTATE_H

/*
 * Save states (savestate.c with stateusable.c, stateslots.c, stateanchor.c
 * and stateharness.c: savestate_internal.h; statefile.c, statecodec.c,
 * gamestack.c).
 *
 * A state is the virtual PS1 as the game code sees it, taken with the game
 * parked in its VSync wait (hw.c hwWaitVSync calls stateVBlankPoint right
 * after a vertical blank; gamestack.h parks it; with Speedup, battle's and
 * the field's main flip park later in the frame when the vblank came while
 * they drew, after its handlers: hwWaitVSyncSince): every game module's data
 * and BSS, the heap arena, the game's own stack, the scratchpad, and each
 * platform file's game-visible statics, which that file lists in its
 * xxxStateIo function. All of it sits at fixed addresses in the executable,
 * so a load puts the bytes back in place and every pointer in them holds,
 * in the same run or after a restart of the same build. Host things (SDL,
 * Vulkan, the menu, settings, card files on disk) are never in a state; the
 * xxxStateLoaded hooks rebuild the host side from the restored state.
 * savestate_inventory.txt classifies every platform static (a gate).
 *
 * Keys (pad.c): F7 save to the selected slot, F8 load it, F9 / Shift+F9 the
 * next / previous slot, Shift+F8 undo the last load (the game as it was
 * before it), Shift+F7 undo the last save over a slot (the state it replaced
 * is kept until the next such save). With state_buttons on (statepad.h),
 * Select+R1 saves and Select+L1 loads on a gamepad. F1 > Save states shows
 * the slots. `xenogears --state FILE`
 * starts from a state. Rewind (rewind.h, off by default) keeps the last
 * seconds as captures of the same kind: hold R or Select+L2 to go back.
 * States need the game on its own stack (gamestack.h): x86-64 (Linux, Windows,
 * FreeBSD) and AArch64 (Linux, Android) builds; elsewhere stateAvailable says
 * they are not available.
 *
 * Portable slots (stateportable.h): in a build with a state schema, a slot
 * is saved at a safe point (include/pc_state.h), normally the next frame, and
 * its file carries what another build needs to convert it at the load. With
 * no safe point near (a movie, a battle event, a prompt) it is saved at once
 * all the same, as two states in one file: the last safe point the game
 * passed, which it keeps a copy of (stateanchor.c: "the anchor"), portable as
 * any slot, and the moment of the save for this build (statefile.h
 * STATE_FLAG_EXACT). Another build loads the safe point, a little earlier.
 * Only before a run's first safe point does a slot save wait for one. Rewind,
 * the undo slot and netplay keep raw states.
 *
 * Harness (headless tests, tools/statecheck.py; stateharness.c):
 *   XG_STATE_SAVE=<vblank>:<file>[,<vblank>:<file>...]  save at the first
 *                     park at or after that vblank
 *   XG_STATE_SAVE_SAFE=<vblank>:<file>[,...]  the same at the first safe point
 *                     from that vblank (a canonical state's: statecanon.py)
 *   XG_STATE_LOAD=<file>   load at the first park (the boot's first VSync)
 *   XG_STATE_EVERY=<n>:<file>  save every n vblanks to that file (over the
 *                     last: a run that saves must equal one that does not)
 *   XG_STATE_RELOAD=1      load each harness save right back (in the same run)
 *   XG_STATE_LOG=1         a line per park served
 *   XG_STATE_SLOT_SAVE=<vblank>:<slot>[,...]  from that vblank, save to the
 *                     slot as F7 does (at a safe point, or at once with the anchor)
 *   XG_STATE_ANCHOR=0      no anchor: a slot save waits for a safe point
 *   XG_STATE_SLOT_LOAD=[<vblank>:]<slot>  load the slot as F8 does (another
 *                     build's converted), at the first park from that vblank
 *   XG_STATE_SCHEMA=<file>|none  this build's schema (stateportable.h)
 *   XG_STATE_KEY=<file>|none  the key of the MAC that lets a state load raw
 *                     (statefile.h; a harness gives its own test key, with
 *                     which tools/statecanon.py --key signs what it writes)
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "statefile.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the files' part: xxxStateIo(XgState*) ------------------------------ */

typedef struct XgState XgState;

/* Weak where the files declare them: unit tests link single platform files
 * without savestate.c (their StateIo functions are never called there). Not
 * in savestate.c itself (XG_STATE_DEFINE), where it would make the definitions
 * weak too: a relocatable link with link-time optimisation loses a weak
 * definition on Windows (an engine's part of the executable with both,
 * port/CMakeLists.txt XG_ENGINE=both). */
#if defined(__GNUC__) && !defined(XG_STATE_DEFINE)
#define XG_STATE_WEAK __attribute__((weak))
#define XG_STATE_HAVE(fn) ((fn) != NULL)
#else
#define XG_STATE_WEAK
#define XG_STATE_HAVE(fn) 1
#endif

/* Whether this pass restores, or saves (a load first checks the whole state
 * in a pass that does neither: side effects belong under xgStateLoading). */
int xgStateLoading(const XgState* s) XG_STATE_WEAK;
int xgStateSaving(const XgState* s) XG_STATE_WEAK;
/* Whether this loading pass restores a state converted from another build or
 * installation (1), vs a raw same-build load or rewind (0). */
int xgStateConverted(const XgState* s) XG_STATE_WEAK;
/* Whether this saving pass is a rewind capture's list: its chunks are compared later, the game
 * going on, so what a module keeps aside for it stays until the list after next (xgStateIoAside).
 * A save's body has copied its bytes by the time the pass returns. */
int xgStateListing(const XgState* s) XG_STATE_WEAK;
/* VERIFY / LOAD have reached the end of a body or rewind list, before
 * a trailing part that earlier builds did not save. */
int xgStateAtEnd(const XgState* s) XG_STATE_WEAK;
/* n bytes at p, tagged: copied into the state, or back from it. */
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) XG_STATE_WEAK;
/* The same for a copy the module made aside, kept until its list after next
 * (vram.c's snapshot): a rewind capture lists it as stable (rewind's worker
 * compares it later, the game going on) rather than copying it. */
void xgStateIoAside(XgState* s, const char* tag, void* p, size_t n) XG_STATE_WEAK;
/* A length (or any value) that sizes what follows: saved as given, returned
 * as saved (in the checking pass too). */
size_t xgStateLen(XgState* s, const char* tag, size_t n) XG_STATE_WEAK;
/* Saving pixels the device holds (VRAM wide 0, the wide target wide 1) into
 * dst, pitch in pixels, before dst is saved: in a rewind capture the copy is
 * queued behind the frame and lands later (1); otherwise 0: read them now. */
int xgStateLate(XgState* s, int wide, int x, int y, int w, int h, uint16_t* dst, int pitch) XG_STATE_WEAK;
/* An optional trailing blob chunk (achievements.c):
 *   SAVE / LIST: writes a chunk of saveSize bytes if saveSize > 0 (omits it if 0).
 *   VERIFY:      consumes the chunk if present and <= maxSize (*loadSize = size, or 0 if absent).
 *   LOAD:        if present, allocates/copies into *loadData (caller frees) and sets *loadSize.
 * An absent chunk at the end of a state or rewind capture is valid (backward compatibility). */
int xgStateOptionalIo(XgState* s, const char* name, const void* saveData, size_t saveSize, size_t maxSize,
                      uint8_t** loadData, size_t* loadSize) XG_STATE_WEAK;
#define XG_STATE_VAR(s, v) xgStateIo((s), #v, (void*)&(v), sizeof(v))

/* What a state may say (docs/CANONICAL_STATES.md 20). A state made on another device, or a damaged file, may hold any
 * number at all, so a part holds each one it uses as an index, a count, a size, a shift or a divisor to the range its
 * own code keeps it in, at once after reading it: XG_STATE_RANGE(s, v, lo, hi) (0 for one outside, or lo where 0 is
 * outside too), XG_STATE_REAL for a float or a double. A state of a game saved here is always inside: they change
 * nothing then. They do nothing while a state is saved or checked. */
#define XG_STATE_RANGE(s, v, lo, hi) ((v) = xgStateWithin((s), #v, (int64_t)(v), (int64_t)(lo), (int64_t)(hi)))
#define XG_STATE_REAL(s, v, lo, hi) ((v) = xgStateReal((s), #v, (double)(v), (lo), (hi)))
/* The state is no good: refused in the checking pass, before anything of it is in place. */
void xgStateRefuse(XgState* s, const char* why) XG_STATE_WEAK;
/* Whether n bytes from p are the game's own memory: a module's data, its heap, the scratchpad (xgStatePoints). */
int xgStateMemory(const void* p, size_t n) XG_STATE_WEAK;

static inline void xgStateStrange(const char* name) {
    fprintf(stderr, "savestate: %s: the state's value is outside what this build keeps there: not taken\n", name);
}

#ifdef XG_STATE_UNHELD /* a test's control: what the parts do with numbers nothing holds (tools/test_state_parts.py) */
#define XG_STATE_LEFT(s) 1
#else
#define XG_STATE_LEFT(s) (!XG_STATE_HAVE(xgStateLoading) || !xgStateLoading(s)) /* (weak: a test may link a part with xgStateIo alone) */
#endif

static inline int64_t xgStateWithin(const XgState* s, const char* name, int64_t v, int64_t lo, int64_t hi) {
    if (XG_STATE_LEFT(s) || (v >= lo && v <= hi)) return v;
    xgStateStrange(name);
    return lo <= 0 && hi >= 0 ? 0 : lo;
}

static inline double xgStateReal(const XgState* s, const char* name, double v, double lo, double hi) {
    if (XG_STATE_LEFT(s) || (v >= lo && v <= hi)) return v; /* (not a number: neither) */
    xgStateStrange(name);
    return lo <= 0 && hi >= 0 ? 0 : lo;
}

/* Whether the pointer p a state brought back has n bytes from there in the game's own memory: what the port goes on to
 * read or write by it. (The guard over a state from elsewhere sees to it that p names something of the game's.) */
static inline int xgStatePoints(const XgState* s, const void* p, size_t n) {
    return XG_STATE_LEFT(s) || !XG_STATE_HAVE(xgStateMemory) || xgStateMemory(p, n);
}

/* xgStateLen of what can be `most` at the most: a state with more is refused. */
static inline size_t xgStateLenMost(XgState* s, const char* tag, size_t n, size_t most) {
    size_t v = xgStateLen(s, tag, n);
#ifndef XG_STATE_UNHELD
    if (v > most) {
        if (XG_STATE_HAVE(xgStateRefuse)) xgStateRefuse(s, tag);
        return 0;
    }
#endif
    return v;
}

/* Each file's game-visible statics (savestate.c's parts[] has the order). */
void hwStateIo(XgState* s);
void apiStateIo(XgState* s);
void etcStateIo(XgState* s);
void libcStateIo(XgState* s);
void padStateIo(XgState* s);
void memoryStateIo(XgState* s);
void gameplayStateIo(XgState* s);
void gauntletStateIo(XgState* s);
void bossLevelStateIo(XgState* s);
void gameIdStateIo(XgState* s);
void arenaStateIo(XgState* s);
void optionsStateIo(XgState* s);
void gteStateIo(XgState* s);
void libgteStateIo(XgState* s);
void cardStateIo(XgState* s);
void cardImageStateIo(XgState* s);
void spuStateIo(XgState* s);
void spuCoreStateIo(XgState* s);
void spuCdStateIo(XgState* s);
void driveStateIo(XgState* s);
void libcdStateIo(XgState* s);
void streamStateIo(XgState* s);
void swapStateIo(XgState* s);
void xaStateIo(XgState* s);
void bootStateIo(XgState* s);
void regionalStateIo(XgState* s);
void movieVideoStateIo(XgState* s);
void pressStateIo(XgState* s);
void mdecStateIo(XgState* s);
void vlcStateIo(XgState* s);
void gpuStateIo(XgState* s);
void vramStateIo(XgState* s);
void gp0StateIo(XgState* s);
void wideStateIo(XgState* s);
int wideStateNeedsFallback(void);
void wideStateIoFallback(XgState* s); /* portable save only: the older reader's wide chunks */
void primStateIo(XgState* s);
void quitAtStateIo(XgState* s);
void gametextStateIo(XgState* s);
void gametextFontStateIo(XgState* s);
void moviePackStateIo(XgState* s);
void battleSpeedStateIo(XgState* s);
void achievementsStateIo(XgState* s);
void storyEndStateIo(XgState* s);
void gametextLinesStateIo(XgState* s);
void vramStampsStateIo(XgState* s);

/* Before a save: the device's drawing read back into the CPU copy of VRAM,
 * owed texture-cache walks done (gp0.c; output-identical). */
void gp0StateFlush(void);
/* After a load, in this order (savestate.c loadedHooks). */
void precisionStateLoaded(void);
void etcStateLoaded(void);
void mouseStateLoaded(void);
void mouseBattleStateLoaded(void);
void rumbleGameStateLoaded(void);
void spuOutputStateLoaded(uint64_t dumpFrames);
void gpuStateLoaded(void);
void dumpStateLoaded(void);
void achievementsStateLoaded(void);
/* spu/output.c: frames written to XG_AUDIO_DUMP so far (a state keeps it). */
uint64_t spuOutputDumpFrames(void);

/* ---- the park point and the host side ---------------------------------- */

/* hw.c hwWaitVSync, after the vblank: parks the game when a request or a
 * rewind capture is due (one flag test otherwise). */
void stateVBlankPoint(void);
/* A main loop's safe point, between frames (include/pc_state.h pcSafePoint): parks
 * for a save that must be taken at one (a canonical state's: XG_STATE_SAVE_SAFE). */
void stateSafePark(void);
/* gamestack.c, on the host side of a park. */
void stateServe(void);

/* A photo asks only at the start of a frame. A request already waiting
 * gets its usual park first. Only the host side touches the copy. */
enum { STATE_PHOTO_BUSY = -1, STATE_PHOTO_REFUSED, STATE_PHOTO_PARKED };
int statePhotoPark(void);
int statePhotoTake(void);
void statePhotoPutBack(void);
void statePhotoDrop(void);
/* Quitting (at exit; a shutdown step before SDL_Quit may call it first): a save's file still being
 * written is waited for, a bounded time, so that its slot holds the whole new state or still the one
 * before (stateslots.c). */
void stateWriteQuit(void);

/* ---- requests (keys, F1 > States, the harness) ------------------------- */

#define STATE_UNDO 0 /* the slot "Before the last load" */
/* "Before the last save": the state the last save over a slot replaced, kept until the next
 * one. Known to stateSlotInfo and stateDeleteSlot; never saved to or loaded from. */
#define STATE_REPLACED (STATE_SLOTS + 1)

void stateRequestSave(int slot) XG_STATE_WEAK;         /* 1..STATE_SLOTS */
void stateRequestLoad(int slot) XG_STATE_WEAK;         /* 1..STATE_SLOTS, or STATE_UNDO */
void stateRequestLoadFile(const char* path) XG_STATE_WEAK;
/* Explicit CLI --state FILE: allows a symlink at path (still blocking FIFOs and device nodes). */
void stateRequestLoadFileCli(const char* path) XG_STATE_WEAK;
/* Startup handoff after an engine restart (main.c statePendingConsume): one-shot approval pinned to
 * the raw BLAKE2b-256 file digest so TOCTOU cannot swap the file across the restart. */
void stateRequestApprovedLoad(const StatePendingLoad* pending) XG_STATE_WEAK;
int stateSelectedSlot(void) XG_STATE_WEAK;
void stateSelectSlot(int slot) XG_STATE_WEAK;          /* wraps around (F9 past the last slot is 1) */
void stateNoteSlot(void) XG_STATE_WEAK;                /* a corner note: the selected slot's contents */
/* Captures (saving, rewind, anchors) and Undo require stateAvailable.
 * The Debug menu also allows loading a numbered slot, without Undo. */
int stateAvailable(const char** why);
int stateLoadAvailable(const char** why);
/* A save, load or restart is pending. Portable slot saves wait for a safe point. While one is, another
 * save or load asked is refused with a note (a restart or the return to the kept game is never replaced;
 * a restart replaces a pending save or load, saying so). */
int stateBusy(void);

/* A trust, damaged-signature, or other-engine restart prompt raised by serveLoad() for uiVBlank(). */
typedef enum {
    STATE_PROMPT_NONE = 0,
    STATE_PROMPT_SIGNED = 1,       /* valid XGSIGN from an unknown device */
    STATE_PROMPT_UNSIGNED = 2,     /* unsigned foreign state */
    STATE_PROMPT_DAMAGED = 3,      /* invalid XGSIGN or malformed STATE_FLAG_SIGNED */
    STATE_PROMPT_OTHER_ENGINE = 4  /* trusted state saved by the other engine: ask to restart */
} StatePromptKind;

typedef struct {
    int kind;             /* StatePromptKind */
    int slot;             /* 1..STATE_SLOTS, STATE_UNDO, or -1 for explicit path */
    char path[1100];
    int targetEngine;     /* STATE_PROMPT_OTHER_ENGINE: ENGINE_ORIGINAL or ENGINE_ENHANCED */
    uint32_t deviceKind;  /* StateDeviceKind (0..7) */
    uint8_t devicePk[STATE_PK_SIZE];
    char appVersion[16];  /* releaseVersionValid() version, or "" */
    char safePlace[64];   /* numeric-derived place from mode & place (never raw header.label) */
    int mode, room;       /* where it was made (stateMadeIn) */
    uint32_t playTime;    /* seconds */
    int thumbW, thumbH;
    const unsigned char* thumb; /* RGB888, owned by savestate.c while prompt is active; NULL if none */
} StatePrompt;

/* 1 if a load prompt is waiting for the player (fills *out if non-NULL), 0 otherwise. */
int statePromptPending(StatePrompt* out) XG_STATE_WEAK;
/* Resolves the active prompt. accept == 0 cancels ("Do not load" / "Cancel" / "Back").
 * For signed trust prompts, alwaysAccept == 1 persists the device to MAC'd devices and caches any
 * embedded schema on load. For unsigned prompts it remembers only the approved file digest.
 * alwaysAccept == 0 loads once without persisting. For OTHER_ENGINE,
 * accept == 1 writes MAC'd pending-load.bin and calls engineRestart(targetEngine). */
void statePromptDecide(int accept, int alwaysAccept) XG_STATE_WEAK;

/* Numeric-derived place text from header.mode and header.place (never raw untrusted header.label). */
void stateFormatSafePlace(int32_t mode, int32_t place, char* out, size_t size);
/* Where a state was made, from the same two numbers: the game's mode (system.h portGameMode) and the
 * room (a field's number), -1 when it was not made in one. They are the file's own: any mode, and a room
 * up to 0x3FF, may come out. ui/place_names.h has the words for them. */
void stateMadeIn(int32_t headerMode, int32_t headerPlace, int* mode, int* room);

/* A slot as F1 > States shows it. thumb: RGB888 thumbW x thumbH, malloc'd. */
typedef struct {
    int exists;        /* a file is there */
    int usable;        /* this build can load it */
    char why[160];     /* !usable: why not */
    const char* refusal; /* ... and in a few words, marked N_() (the slot keys' notice) */
    int64_t savedAt;   /* Unix seconds */
    int disc;
    uint32_t vblank;
    uint32_t playTime; /* seconds, the game's own clock */
    char label[96];
    char safePlace[64]; /* numeric-derived place (shown for untrusted slots instead of raw label) */
    int mode, room;    /* where the moment it loads was made (stateMadeIn), as label has it: numbers, so an
                        * untrusted slot has them too */
    /* Optional unsigned facts beside the file, about the moment pictured even when only its earlier
     * safe point loads. With no description all are unknown. */
    int aboutRoom;     /* 0..1023, -1 on the world map or when unknown */
    int aboutWorld;    /* 1 on the world map, 0 in a room or when unknown */
    int step;          /* story step, -1 when unknown */
    int party[3];      /* members 0..10 in party order, -1 for an empty place or when unknown */
    int level[3];      /* corresponding levels 1..99, 0 for an empty place or when unknown */
    int thumbW, thumbH;
    unsigned char* thumb;
    int otherBuild;        /* saved by another build (an update, a rebuild), or by this build elsewhere (another
                            * machine, an older state: without this installation's MAC, statefile.h): loads here
                            * only by converting */
    int otherVersionOnly;  /* another version of the port made it and only that one loads it: saved during a movie,
                            * a prompt or a card access, or before states carried over (no safe point in it to
                            * convert from). It is !usable for that alone: never a state of the other engine or
                            * region, of a disc that is not there, of another disc image, a damaged file, or one
                            * whose version's schema is missing or not trusted. Not the undo state (STATE_UNDO),
                            * which no update carries over and the next load replaces. The note after an update
                            * (stateUpdateNote) and the menu's "Other versions' states" go by it. */
    char appVersion[16];   /* the app's version that saved it, "" if unknown */
    int portable;          /* saved at a safe point: other builds convert it (else this build only) */
    int exact;             /* saved between safe points by this build: it loads that very moment */
    int earlier;           /* ... and another build the safe point before it: this many seconds earlier (else 0) */
    int ownMac;            /* valid XGMAC from this installation */
    int signStatus;        /* StateSignStatus */
    uint32_t deviceKind;   /* StateDeviceKind */
    uint8_t devicePk[STATE_PK_SIZE];
    int deviceAccepted;    /* valid XGSIGN from a device in MAC-verified devices */
    int fileAccepted;      /* remembered unsigned file; never used to authorize loads */
    int otherEngine;       /* saved by the other engine (Original vs Enhanced) */
    int canSwitchEngine;   /* otherEngine && portable && other engine executable available */
    int canShare;          /* own portable slot OR clean foreign shared file safe to forward */
} XgStateInfo;
int stateSlotInfo(int slot, XgStateInfo* out); /* 1 if a file is there */
void stateInfoFree(XgStateInfo* info);
/* Sanitized cross-platform filename for sharing a slot (e.g. "Xenogears - Field 14, 3h12.xgs"). */
void stateSuggestedFilename(const XgStateInfo* info, char* out, size_t size);
/* Exports slot (1..STATE_SLOTS) to destPath, scrubbing host-private chunks and embedding its schema
 * (or forwarding verbatim if already a clean foreign shared file). 0 with plain why on failure. */
int stateSlotExport(int slot, const char* destPath, char* why, size_t whySize);
/* Background export worker (desktop save dialog or Android Share / Save as file).
 * androidAction: 0 desktop, 1 Android Share, 2 Android Save as file. */
int stateSlotExportStart(int slot, const char* destPath, int androidAction, const char* displayName);
int stateSlotExportStatus(char* text, size_t size, int* error);
void stateSlotExportClear(void);
/* Validates and copies an external .xgs file into targetSlot (or first free slot when targetSlot == 0,
 * returning the chosen slot in *outSlot). Never loads automatically and never trusts the device. */
int stateSlotImport(const char* srcPath, int targetSlot, int* outSlot, char* why, size_t whySize);
/* Invalidates cached per-slot device trust after devices changes and bumps stateSerial(). */
void stateSlotsInvalidateTrust(void);
/* After an update from version `before` to `now`: how many of the slots' states (and the kept one) only another
 * version loads (otherVersionOnly), with what to tell the player of them in `out` ("" when there are none:
 * every other state loads as before). translate: the interface's language (ui/l10n.h l10nText), or NULL for
 * English. The discs must be open, or every state would be one of a missing disc. */
int stateUpdateNote(const char* before, const char* now, char* out, size_t size,
                    const char* (*translate)(const char* english));
/* savedAt as the player's clock shows it ("YYYY-MM-DD HH:MM"), or "-" when it is no date (a damaged or
 * hand-made file: a slot is listed without a check of its header's values). */
void stateDateText(int64_t savedAt, char* out, size_t size);
int stateDeleteSlot(int slot);
/* Every state that only another version loads (otherVersionOnly) deleted: how many were. */
int stateDeleteOtherVersions(void);
/* The slot the kept state (STATE_REPLACED) was in; 0 when none is kept. */
int stateReplacedSlot(void);
/* Undo the last save over a slot (Shift+F7): the kept state and the slot's change places, so the
 * same again puts the newer one back. The slot when it now holds the earlier state, minus the
 * slot when the newer one is back, or 0 with a note when nothing is kept. */
int stateUndoSave(void) XG_STATE_WEAK;
/* Changes whenever a slot's file changed (the menu reads the slots again). */
int stateSerial(void);
/* Whether this build saves portable slots (it has a state schema: stateportable.h). */
int stateSlotsPortable(void);
/* Whether this process's image sits somewhere new at every start (address randomisation of a
 * position-independent build, xg-89ft.12): its build id holds the load bias (statefile.h), so a state
 * of this build loads as it is only in the run that saved it; in a later run it converts, and one saved
 * without a safe point (portable 0 above) is refused. 0 at fixed addresses (stateImageBias 0, or
 * randomisation off for this process: XG_FIXED_ADDRESSES). */
int stateAddressesMove(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_SAVESTATE_H */
