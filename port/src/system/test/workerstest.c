/* The worker pool (system/workers.c): every part of a job runs exactly once,
 * over many jobs, and workersRun returns the parts it ran; part 0 runs on the
 * caller's thread; workersShutdown twice is harmless, and after it a job is
 * part 0 alone, on the caller's thread, with parts 1. The pool's size comes
 * from XG_WORKERS, clamped to 0..WORKERS_MAX-1 helpers before it becomes an
 * int, so a value past int's range gives the most helpers. poolStart reads
 * XG_WORKERS once per process, so the default is tried here and each other
 * value in a child run of this program, which checks the same things. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "system/workers.h"

static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

#define JOBS 300

/* What one job's parts saw. Helpers run at once with the caller, so every
 * field a part writes is an atomic; the caller resets them before workersRun
 * and reads them after it, which returns only once every part is done. */
static struct {
    SDL_AtomicInt runs[WORKERS_MAX];  /* each part's runs */
    SDL_AtomicInt parts[WORKERS_MAX]; /* the parts each part was told */
    SDL_AtomicInt outOfRange;         /* parts given a number outside 0..WORKERS_MAX-1 */
    SDL_AtomicInt part0Thread;        /* 1 when part 0 ran on the caller's thread */
} seen;
static SDL_ThreadID caller;

static void job(void* arg, int part, int parts) {
    (void)arg;
    if (part < 0 || part >= WORKERS_MAX) {
        SDL_AddAtomicInt(&seen.outOfRange, 1);
        return;
    }
    SDL_AddAtomicInt(&seen.runs[part], 1);
    SDL_SetAtomicInt(&seen.parts[part], parts);
    if (part == 0) SDL_SetAtomicInt(&seen.part0Thread, SDL_GetCurrentThreadID() == caller);
}

static void reset(void) {
    for (int i = 0; i < WORKERS_MAX; i++) {
        SDL_SetAtomicInt(&seen.runs[i], 0);
        SDL_SetAtomicInt(&seen.parts[i], 0);
    }
    SDL_SetAtomicInt(&seen.outOfRange, 0);
    SDL_SetAtomicInt(&seen.part0Thread, 0);
}

/* One job: parts 0..parts-1 ran once each, told parts, and no other ran. */
static int checkJob(int parts) {
    CHECK(SDL_GetAtomicInt(&seen.outOfRange) == 0);
    CHECK(SDL_GetAtomicInt(&seen.part0Thread) == 1);
    for (int i = 0; i < WORKERS_MAX; i++) {
        CHECK(SDL_GetAtomicInt(&seen.runs[i]) == (i < parts ? 1 : 0));
        if (i < parts) CHECK(SDL_GetAtomicInt(&seen.parts[i]) == parts);
    }
    return 0;
}

/* expected: the parts the pool must have, or 0 for any of 1..WORKERS_MAX. */
static int exercise(const char* label, int expected) {
    caller = SDL_GetCurrentThreadID();
    int parts = 0;
    for (int n = 0; n < JOBS; n++) {
        reset();
        int got = workersRun(job, NULL);
        if (n == 0) {
            parts = got;
            CHECK(parts >= 1 && parts <= WORKERS_MAX);
            if (expected) CHECK(parts == expected);
        }
        CHECK(got == parts);
        CHECK(checkJob(parts) == 0);
    }

    workersShutdown();
    workersShutdown();
    for (int n = 0; n < 3; n++) {
        reset();
        CHECK(workersRun(job, NULL) == 1);
        CHECK(checkJob(1) == 0);
    }
    printf("workerstest (%s): %d parts, %d checks passed\n", label, parts, checks);
    return 0;
}

static int child(const char* value, int expected) {
    CHECK(SDL_setenv_unsafe("XG_WORKERS", value, 1) == 0);
    char label[64];
    CHECK(SDL_snprintf(label, sizeof(label), "XG_WORKERS=%s", value) < (int)sizeof(label));
    return exercise(label, expected);
}

int main(int argc, char** argv) {
    if (argc == 3) {
        return child(argv[1], SDL_atoi(argv[2]));
    }
    CHECK(argc == 1);
    CHECK(SDL_unsetenv_unsafe("XG_WORKERS") == 0);
    CHECK(exercise("default", 0) == 0);

    static const struct {
        const char* value;
        int parts;
    } cases[] = {
        {"4294967296", WORKERS_MAX}, /* 2^32: its low 32 bits are 0 */
        {"99", WORKERS_MAX},
        {"0", 1},
        {"-5", 1},
    };
    for (unsigned i = 0; i < SDL_arraysize(cases); i++) {
        char expected[16];
        CHECK(SDL_snprintf(expected, sizeof(expected), "%d", cases[i].parts) < (int)sizeof(expected));
        const char* args[] = {argv[0], cases[i].value, expected, NULL};
        SDL_Process* proc = SDL_CreateProcess(args, false);
        CHECK(proc != NULL);
        int code = -1;
        bool exited = SDL_WaitProcess(proc, true, &code);
        SDL_DestroyProcess(proc);
        if (!exited || code != 0) fprintf(stderr, "workerstest: XG_WORKERS=%s child failed (exit %d)\n", cases[i].value, code);
        CHECK(exited && code == 0);
    }
    printf("workerstest: %d checks passed\n", checks);
    return 0;
}
