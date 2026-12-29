/* The wait between asking for a match and its first picture (system/matchwait.c): while it lasts the picture is held;
 * until the match's own first note its vblanks run on the stepped clock and the sound output is held; and what it
 * changed is as before afterwards, however the match goes on. A clock that is stepped anyway is left alone, and the
 * sound with it. The clock and the sound output are the test's own and write down, in order, what is asked of them:
 *
 *   step, real    the clock's kind, changed at the time it had
 *   quiet, sound  the sound output held, and heard again */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "common.h"

#include "../arena.h"
#include "../hw.h"
#include "../matchwait.h"
#include "spu/output.h"

static int checks, failures;
#include "test/check.h"

static char asked[256];
static int stepped;
static double now = 12.5;

static void note(const char* what) {
    size_t n = strlen(asked);
    snprintf(asked + n, sizeof asked - n, "%s%s", n ? " " : "", what);
}

/* What was asked for since the last look. */
static int did(const char* what) {
    int same = strcmp(asked, what) == 0;
    if (!same) fprintf(stderr, "asked for \"%s\", not \"%s\"\n", asked, what);
    asked[0] = 0;
    return same;
}

int hwSteppedClock(void) { return stepped; }
double hwNow(void) { return now; }
uint32_t hwVSyncCount(void) { return 0; }
int hwSetSteppedClock(int on, double at) {
    int before = stepped;
    note(at != now ? "another time" : on ? "step" : "real");
    stepped = on;
    return before;
}
void spuOutputHold(int on) { note(on ? "quiet" : "sound"); }
void pcArenaLog(const char* fmt, ...) { (void)fmt; }

enum { SHOWN, HELD, HELD_FAST };
static int is(int state) {
    return matchWaitHeld() == (state != SHOWN) && stepped == (state == HELD_FAST);
}

static void vblanks(int n) {
    while (n-- > 0) {
        now += 1.0 / 60;
        matchWaitVBlank();
    }
}

/* A match with a glass: asked for, started, its first note, its glass. */
static void wait(void) {
    matchWaitBegin();
    EXPECT(did("quiet step") && is(HELD_FAST));
    matchWaitNote(); /* the game left behind still plays */
    vblanks(3);
    EXPECT(did("") && is(HELD_FAST));
    matchWaitBooted();
    vblanks(800);
    for (int i = 0; i < 9; i++) matchWaitFrame(); /* the staging field's: the glass is still to come */
    EXPECT(did("") && is(HELD_FAST));
    /* The note itself is heard; the clock changes with the next vblank. */
    matchWaitNote();
    EXPECT(did("sound") && is(HELD_FAST));
    matchWaitNote();
    EXPECT(did(""));
    vblanks(1);
    EXPECT(did("sound real") && is(HELD));
    matchWaitNote();
    vblanks(60);
    EXPECT(did("") && is(HELD));
    matchWaitEnd();
    EXPECT(did("") && is(SHOWN));
    matchWaitEnd();
    matchWaitNote();
    vblanks(2);
    EXPECT(did("") && is(SHOWN));
}

int main(void) {
    /* An ordinary start of the game, its notes and its vblanks: nothing of this. */
    matchWaitBooted();
    matchWaitNote();
    vblanks(5000);
    matchWaitEnd();
    EXPECT(did("") && is(SHOWN));

    wait();
    wait(); /* the next one */

    /* Without a glass, but with pictures of its own at once. */
    matchWaitBegin();
    matchWaitBooted();
    vblanks(300);
    EXPECT(did("quiet step") && is(HELD_FAST));
    matchWaitEnd();
    EXPECT(did("sound real") && is(SHOWN));

    /* Shown with the second frame of its main loop, whether a note came before it or none. The frames of the game left
     * behind don't count. */
    for (int note = 0; note < 2; note++) {
        matchWaitBegin();
        matchWaitFrame();
        matchWaitFrame();
        matchWaitBooted();
        matchWaitFrames();
        vblanks(300);
        EXPECT(did("quiet step") && is(HELD_FAST));
        if (note) {
            matchWaitNote();
            vblanks(1);
            EXPECT(did("sound sound real") && is(HELD));
        }
        matchWaitFrame();
        vblanks(2);
        EXPECT(did("") && is(note ? HELD : HELD_FAST));
        matchWaitFrame();
        EXPECT(did(note ? "" : "sound real") && is(SHOWN));
        matchWaitFrame();
        EXPECT(did("") && is(SHOWN));
    }

    /* A rematch chosen, then the player's own reset before it starts: the clock is still known to have been real. */
    matchWaitBegin();
    matchWaitBegin();
    EXPECT(did("quiet step") && is(HELD_FAST));
    matchWaitBooted();
    matchWaitNote();
    vblanks(1);
    EXPECT(did("sound sound real") && is(HELD));
    /* A reset while the glass is awaited: once more from the start. */
    matchWaitBegin();
    EXPECT(did("quiet step") && is(HELD_FAST));
    matchWaitEnd();
    EXPECT(did("sound real") && is(SHOWN));

    /* A clock that is stepped anyway (an online session's) stays so, and the sound is heard. */
    stepped = 1;
    matchWaitBegin();
    EXPECT(matchWaitHeld());
    matchWaitBooted();
    matchWaitNote();
    vblanks(80);
    EXPECT(matchWaitHeld());
    matchWaitEnd();
    EXPECT(!matchWaitHeld() && did("") && stepped);
    stepped = 0;

    /* A match that never starts, or never shows anything, holds nothing for good. */
    matchWaitBegin();
    vblanks(60);
    EXPECT(did("quiet step") && is(HELD_FAST));
    vblanks(1);
    EXPECT(did("sound real") && is(SHOWN));
    matchWaitBegin();
    vblanks(50);
    matchWaitBooted();
    vblanks(3600);
    EXPECT(did("quiet step") && is(HELD_FAST));
    vblanks(1);
    EXPECT(did("sound real") && is(SHOWN));

    printf("matchwaittest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
