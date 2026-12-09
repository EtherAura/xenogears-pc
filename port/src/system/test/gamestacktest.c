/* The game's own stack (gamestack.c): gameStackOnHost runs its function on the
 * host's stack, the thread's own, and the game goes on after it on its stack
 * (quit.c's Android shutdown and android.c's Java calls, xg-h6vcr, xg-yqfnu);
 * called with the game off its stack, or from another thread, it runs the
 * function there and then, on the caller's stack. */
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

int main(void) {
    /* Off the game's stack: run there and then. */
    gameStackOnHost(onHost);
    CHECK(ran == 1 && !hostActive);
    ran = 0;
    gameStackRun(entry);
    CHECK(!failed);
    CHECK(!gameStackActive());
    printf("gamestacktest: %d checks passed\n", checks);
    return 0;
}
