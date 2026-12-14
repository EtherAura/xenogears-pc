/* The game's own stack (gamestack.c): gameStackOnHost runs its function on the
 * host's stack, the thread's own, and the game goes on after it on its stack
 * (quit.c's Android shutdown and android.c's Java calls, xg-h6vcr, xg-yqfnu);
 * called with the game off its stack, or from another thread, it runs the
 * function there and then, on the caller's stack.
 *
 * Then the path save states use (savestate.c): gameStackPark from the host's
 * stack returns at once; from the game it switches to gameStackRun's loop,
 * which calls stateServe once (the test's strong one, over gamestack.c's weak
 * declaration) with the game parked, its stack pointer inside the game's
 * stack, and switches back to where the game parked, its locals intact.
 * gameStackSetParkedSp(gameStackParkedSp()) round-trips while parked, and
 * gameStackRestart from stateServe, as savestate.c's load does, starts a
 * second entry on a fresh stack: gameStackRun returns when it does, and the
 * first entry's code after its park is never reached. One thread throughout:
 * stateServe runs on the host side while the game is switched out, so the
 * statics it writes and the game reads are never touched at once.
 *
 * Last, on a target with the game's own stack: gameStackScrub zeroes the dead
 * frames a deep call left below its caller, gameStackLowWater is a page with
 * nothing but zeros below it, and gameStackSetLowWater refuses a pointer
 * outside [base, base + size]. */
#include "../gamestack.h"

#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>

static int checks;
#include "test/check.h"

static int onGameStack(const void* p) {
    uintptr_t a = (uintptr_t)p, base = (uintptr_t)gameStackBase();
    return a >= base && a < base + gameStackSize();
}

static int ran, hostActive, hostOnGame, failed;
static volatile int marker; /* a local's address taken in each function */

static int otherRan, otherOnGame;

static void onOther(void) {
    volatile int here = 0;
    otherRan++;
    otherOnGame = onGameStack((const void*)&here);
    marker = here;
}

/* Another thread, while the game is on its stack: its call runs on its own. */
static int SDLCALL other(void* unused) {
    (void)unused;
    gameStackOnHost(onOther);
    return 0;
}

static void onHost(void) {
    volatile int here = 0;
    ran++;
    hostActive = gameStackActive();
    hostOnGame = onGameStack((const void*)&here);
    marker = here;
}

static int game(void) {
    volatile int here = 0;
    CHECK(gameStackActive());
    CHECK(onGameStack((const void*)&here));
    gameStackOnHost(onHost);
    CHECK(ran == 1);
    CHECK(!hostActive);  /* the host side ran it, */
    CHECK(!hostOnGame);  /* off the game's stack */
    CHECK(gameStackActive()); /* and the game goes on, on its own */
    CHECK(onGameStack((const void*)&here));
    gameStackOnHost(onHost);
    CHECK(ran == 2 && !hostOnGame);
    SDL_Thread* t = SDL_CreateThread(other, "gamestacktest", NULL);
    CHECK(t != NULL);
    SDL_WaitThread(t, NULL);
    CHECK(otherRan == 1 && !otherOnGame);
    CHECK(ran == 2); /* the game thread did not switch for it */
    CHECK(gameStackActive() && onGameStack((const void*)&here));
    return 0;
}

static void entry(void) {
    failed = game();
}

/* What stateServe saw, on the host side of gameStackRun's loop. */
static int serveCalls, serveActive, serveSpIn, serveRoundTrip;
static void* serveSp;
static void (*restartWith)(void); /* set: the next stateServe restarts with it */

void stateServe(void); /* savestate.c's, which this test does not link */
void stateServe(void) {
    serveCalls++;
    serveActive = gameStackActive();
    serveSp = gameStackParkedSp();
    serveSpIn = onGameStack(serveSp);
    gameStackSetParkedSp(serveSp);
    serveRoundTrip = gameStackParkedSp() == serveSp;
    if (restartWith != NULL) {
        void (*fn)(void) = restartWith;
        restartWith = NULL;
        gameStackRestart(fn);
    }
}

static int parkFailed, afterRestart, secondRan, secondActive, secondOnGame;

static int parkGame(void) {
    volatile int keep = 0x5EED;
    CHECK(gameStackActive());
    CHECK(serveCalls == 0);
    gameStackPark();
    CHECK(serveCalls == 1);  /* one park, one stateServe, */
    CHECK(!serveActive);     /* on the host side, */
    CHECK(serveSpIn);        /* the parked sp inside the game's stack */
    CHECK((uintptr_t)serveSp < (uintptr_t)&keep); /* below this frame */
    CHECK(serveRoundTrip);   /* and set back as read */
    CHECK(keep == 0x5EED);   /* the game resumes where it parked */
    CHECK(gameStackActive() && onGameStack((const void*)&keep));
    gameStackOnHost(onHost); /* the host call alone: no stateServe */
    CHECK(serveCalls == 1);
    return 0;
}

static void second(void) {
    volatile int here = 0;
    secondRan++;
    secondActive = gameStackActive();
    secondOnGame = onGameStack((const void*)&here);
    marker = here;
}

static void parkEntry(void) {
    parkFailed = parkGame();
    if (parkFailed) {
        return;
    }
    restartWith = second;
    gameStackPark();  /* stateServe restarts: this frame is dropped */
    afterRestart = 1; /* never reached */
}

/* gameStackLowWater: a page of the game's stack, every byte below it zero. */
static int lowWaterSound(void) {
    unsigned char* base = gameStackBase();
    unsigned char* low = gameStackLowWater();
    CHECK(low >= base && low <= base + gameStackSize());
    CHECK(((uintptr_t)low - (uintptr_t)base) % 4096u == 0);
    unsigned any = 0;
    for (const volatile unsigned char* p = base; p < low; p++) {
        any |= *p;
    }
    CHECK(any == 0);
    return 0;
}

/* gameStackScrub: a recursive filler writes a volatile array in each frame,
 * several pages deep; the deepest's offset from gameStackBase() is kept, and
 * once the filler returns, those bytes are dead frames below the caller. */
#define FILL_DEPTH 16
#define FILL_BYTES 1024
static size_t fillOffset;

static __attribute__((noinline)) int fill(int depth) {
    volatile unsigned char buf[FILL_BYTES];
    for (int i = 0; i < FILL_BYTES; i++) {
        buf[i] = 0xA5;
    }
    if (depth == 0) {
        fillOffset = (size_t)((uintptr_t)buf - (uintptr_t)gameStackBase());
        return buf[0];
    }
    return fill(depth - 1) + buf[FILL_BYTES - 1]; /* not a tail call */
}

static int scrubFailed;

static int scrubGame(void) {
    volatile int keep = 0x5C0B;
    CHECK(gameStackActive());
    CHECK(fill(FILL_DEPTH) == 0xA5 * (FILL_DEPTH + 1));
    const volatile unsigned char* dead = gameStackBase() + fillOffset;
    CHECK(onGameStack((const void*)dead));
    CHECK((uintptr_t)dead + FILL_BYTES + 4096u <= (uintptr_t)&keep); /* a page below */
    for (int i = 0; i < FILL_BYTES; i++) {
        CHECK(dead[i] != 0); /* the filler's bytes, left behind */
    }
    gameStackScrub();
    for (int i = 0; i < FILL_BYTES; i++) {
        CHECK(dead[i] == 0); /* dead frames zeroed */
    }
    CHECK(keep == 0x5C0B); /* the caller's own frame kept */
    CHECK(gameStackLowWater() <= (unsigned char*)dead);
    CHECK(!lowWaterSound());
    return 0;
}

static void scrubEntry(void) {
    scrubFailed = scrubGame();
}

/* gameStackSetLowWater takes only a pointer within the game's stack, its top
 * included (savestate.c feeds it a loaded state's value). */
static int lowWaterBounds(void) {
    unsigned char* base = gameStackBase();
    uintptr_t b = (uintptr_t)base;
    size_t size = gameStackSize();
    CHECK(!lowWaterSound());
    unsigned char* saved = gameStackLowWater();
    CHECK(saved > base && saved < base + size); /* the stack has been used */
    gameStackSetLowWater((unsigned char*)(b - 1));
    CHECK(gameStackLowWater() == saved);  /* below the stack: refused */
    gameStackSetLowWater((unsigned char*)(b + size + 1));
    CHECK(gameStackLowWater() == saved);  /* above its top: refused */
    gameStackSetLowWater(base);
    CHECK(gameStackLowWater() == base);   /* its bottom: taken (no scan below it) */
    gameStackSetLowWater((unsigned char*)(b + size + 1));
    CHECK(gameStackLowWater() == base);   /* refused again, still the bottom */
    gameStackSetLowWater((unsigned char*)(b - 1));
    CHECK(gameStackLowWater() == base);
    /* The page holding the lowest nonzero byte: the scrub zeroed saved's own
     * page, so a scan from the top stops at or above it. */
    const volatile unsigned char* used = base;
    while (used < base + size && *used == 0) {
        used++;
    }
    unsigned char* usedPage = base + (((uintptr_t)used - b) & ~(uintptr_t)4095u);
    CHECK(usedPage >= saved && usedPage < base + size);
    gameStackSetLowWater(base + size);
    CHECK(gameStackLowWater() == usedPage); /* its top: taken, and the scan finds the used page */
    gameStackSetLowWater(saved);
    CHECK(gameStackLowWater() == saved);
    CHECK(!lowWaterSound());
    return 0;
}

int main(void) {
    /* Off the game's stack: run there and then. */
    gameStackOnHost(onHost);
    CHECK(ran == 1 && !hostActive);
    ran = 0;
    gameStackPark(); /* off the game's stack: nothing */
    CHECK(serveCalls == 0);
    gameStackRun(entry);
    CHECK(!failed);
    CHECK(!gameStackActive());
    CHECK(serveCalls == 0); /* gameStackOnHost never serves */

    ran = 0;
    gameStackRun(parkEntry);
    CHECK(!parkFailed);
    CHECK(serveCalls == 2);  /* the restarting park's, and none after second */
    CHECK(restartWith == NULL);
    CHECK(secondRan == 1 && secondActive && secondOnGame);
    CHECK(!afterRestart);
    CHECK(!gameStackActive());

    if (gameStackBase() != NULL) { /* a target with the game's own stack */
        gameStackScrub(); /* off the game's stack: nothing */
        gameStackRun(scrubEntry);
        CHECK(!scrubFailed);
        CHECK(!gameStackActive());
        CHECK(!lowWaterBounds());
    }
    printf("gamestacktest: %d checks passed\n", checks);
    return 0;
}
