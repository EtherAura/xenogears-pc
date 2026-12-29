/* The wait between asking for a match and its first picture (matchwait.h). */

#include <stdint.h>

#include "arena.h"
#include "hw.h"
#include "matchwait.h"

#include "spu/output.h"

/* In vblanks: a game that was asked to stop for a match does so within a few,
 * and a match's glass shatters after about 900. Past these the game is shown
 * and heard as it is, whatever it waits for. */
#define LONGEST_ASK 60
#define LONGEST_BOOT 3600

enum { WAIT_NONE, WAIT_ASKED, WAIT_BOOT, WAIT_NOTE, WAIT_REAL };

static struct {
    int phase;        /* WAIT_* */
    int fast;         /* the clock is stepped, and the sound output held, for this wait */
    int frames;       /* matchWaitFrames: those still to come */
    uint32_t vblanks; /* since the ask, and again since the boot */
} W;

int matchWaitHeld(void) {
    return W.phase != WAIT_NONE;
}

/* From here on every vblank comes at its time. */
static void realTime(void) {
    if (!W.fast) return;
    W.fast = 0;
    spuOutputHold(0);
    hwSetSteppedClock(0, hwNow());
}

void matchWaitBegin(void) {
    if (!hwSteppedClock()) {
        W.fast = 1;
        spuOutputHold(1);
        hwSetSteppedClock(1, hwNow());
    }
    W.phase = WAIT_ASKED;
    W.frames = 0;
    W.vblanks = 0;
}

void matchWaitBooted(void) {
    if (W.phase == WAIT_NONE) return;
    W.phase = WAIT_BOOT;
    W.vblanks = 0;
}

/* A frame is drawn into the buffer that isn't shown, and seen with the next. */
void matchWaitFrames(void) {
    W.frames = 2;
}

void matchWaitFrame(void) {
    if (W.phase == WAIT_NONE || W.frames == 0 || --W.frames > 0) return;
    pcArenaLog("arena intro: the match's own picture at vblank %u", hwVSyncCount());
    matchWaitEnd();
}

/* Inside the SPU's sync, between the samples before the note and its own. The
 * clock is left alone here: what the vblank counts from it goes on until the
 * next one. */
void matchWaitNote(void) {
    if (W.phase != WAIT_BOOT) return;
    W.phase = WAIT_NOTE;
    if (W.fast) spuOutputHold(0);
}

void matchWaitVBlank(void) {
    if (W.phase == WAIT_NONE) return;
    W.vblanks++;
    if (W.phase == WAIT_NOTE) {
        W.phase = WAIT_REAL;
        pcArenaLog("arena intro: the first note at vblank %u%s", hwVSyncCount(), W.fast ? ", real time from here" : "");
        realTime();
    } else if (W.vblanks > (W.phase == WAIT_ASKED ? LONGEST_ASK : LONGEST_BOOT)) {
        pcArenaLog("arena intro: no picture for %u vblanks: held no longer", W.vblanks);
        matchWaitEnd();
    }
}

void matchWaitEnd(void) {
    W.phase = WAIT_NONE;
    realTime();
}
