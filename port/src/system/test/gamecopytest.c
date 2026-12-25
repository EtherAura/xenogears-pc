/* Another copy of the game (gamecopy.c, xg-g9gcl), told from real processes: this test started again beside itself
 * is one while it runs, and none once it has ended, collected or not; another program is none, nor is this process
 * itself, nor a number no process has. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "system/gamecopy.h"

static int checks;
#include "test/check.h"

/* Waits until the process is, or is no longer, a copy (0 when it does not come to that in ten seconds). */
static int becomes(long process, int copy) {
    for (int i = 0; i < 1000; i++) {
        if (gameCopyRuns(process) == copy) return 1;
        SDL_Delay(10);
    }
    return 0;
}

static long number(SDL_Process* p) {
    return (long)SDL_GetNumberProperty(SDL_GetProcessProperties(p), SDL_PROP_PROCESS_PID_NUMBER, 0);
}

int main(int argc, char** argv) {
    if (argc > 1) { /* the copy: it waits to be ended */
        SDL_Delay(60000);
        return 0;
    }
    CHECK(gameCopyRuns(0) == 0);
    CHECK(gameCopyRuns(-1) == 0);
    CHECK(gameCopyRuns(999999999L) == 0);

    const char* self[] = {argv[0], "copy", NULL};
    SDL_Process* copy = SDL_CreateProcess(self, false);
    CHECK(copy != NULL);
    long id = number(copy);
    CHECK(id > 0);
    CHECK(becomes(id, 1));
    CHECK(SDL_KillProcess(copy, true));
    CHECK(becomes(id, 0)); /* (ended, and not collected yet) */
    int code = 0;
    SDL_WaitProcess(copy, true, &code);
    SDL_DestroyProcess(copy);
    CHECK(gameCopyRuns(id) == 0);

#ifndef _WIN32
    const char* other[] = {"sleep", "60", NULL};
    SDL_Process* sleeper = SDL_CreateProcess(other, false);
    CHECK(sleeper != NULL);
    id = number(sleeper);
    CHECK(id > 0);
    SDL_Delay(200); /* (its program loaded: until then it is still this one's copy) */
    CHECK(gameCopyRuns(id) == 0);
    SDL_KillProcess(sleeper, true);
    SDL_WaitProcess(sleeper, true, &code);
    SDL_DestroyProcess(sleeper);
    CHECK(gameCopyRuns(1) == 0);
#endif
    printf("gamecopytest: %d checks passed\n", checks);
    return 0;
}
