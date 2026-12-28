/* Memory copied by several threads at once (system/parcopy.c): every byte
 * of every job arrives, nothing beside a destination is touched, whoever
 * copies which piece; a small call stays on the caller alone, before the
 * helpers start and while they run; a shutdown before any call, or twice in
 * a row, does nothing more; the helpers come back after a shutdown. */
#if defined(__linux__) && !defined(__ANDROID__)
#define _GNU_SOURCE 1
#include <sched.h>
#endif

#include <SDL3/SDL.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system/parcopy.h"

static int checks;
#include "test/check.h"

#define PIECE ((size_t)256 << 10) /* parcopy.c's */
#define GUARD 64

static uint32_t seed = 0x5eed1234u;
static uint32_t next(void) {
    seed = seed * 1664525u + 1013904223u;
    return seed;
}

/* Copies `count` jobs of these sizes out of one source into one destination
 * with GUARD bytes round each, and checks all of it. */
static int copyAndCheck(const size_t* sizes, int count, int* pieces) {
    size_t all = 0;
    for (int i = 0; i < count; i++) all += sizes[i];
    uint8_t* src = malloc(all + 1);
    uint8_t* dst = malloc(all + (size_t)(count + 1) * GUARD);
    ParCopyJob* jobs = malloc((size_t)(count ? count : 1) * sizeof(*jobs));
    CHECK(src != NULL && dst != NULL && jobs != NULL);
    for (size_t i = 0; i < all; i += 4) {
        uint32_t v = next();
        memcpy(src + i, &v, all - i < 4 ? all - i : 4);
    }
    memset(dst, 0xA5, all + (size_t)(count + 1) * GUARD);
    size_t from = 0, to = GUARD;
    *pieces = 0;
    for (int i = 0; i < count; i++) {
        jobs[i] = (ParCopyJob){dst + to, src + from, sizes[i]};
        from += sizes[i];
        to += sizes[i] + GUARD;
        *pieces += (int)((sizes[i] + PIECE - 1) / PIECE);
    }
    parCopy(jobs, count);
    from = 0;
    to = 0;
    for (int i = 0; i < count; i++) {
        for (int g = 0; g < GUARD; g++) CHECK(dst[to + (size_t)g] == 0xA5);
        to += GUARD;
        CHECK(memcmp(dst + to, src + from, sizes[i]) == 0);
        from += sizes[i];
        to += sizes[i];
    }
    for (int g = 0; g < GUARD; g++) CHECK(dst[to + (size_t)g] == 0xA5);
    free(jobs);
    free(dst);
    free(src);
    return 0;
}

#if defined(__linux__) && !defined(__ANDROID__)
/* Pass through to the host except during the affinity cases. Even a test
 * confined to one CPU can then exercise every mask without changing it. */
static int maskCpus, sdlCpus;

int __real_sched_getaffinity(pid_t pid, size_t size, cpu_set_t* mask);
int __wrap_sched_getaffinity(pid_t pid, size_t size, cpu_set_t* mask) {
    if (!maskCpus) return __real_sched_getaffinity(pid, size, mask);
    if (maskCpus < 0 || pid != 0 || size < sizeof(*mask)) return -1;
    CPU_ZERO(mask);
    for (int i = 0; i < maskCpus; i++) CPU_SET(2 * i + 1, mask);
    return 0;
}

int SDLCALL __real_SDL_GetNumLogicalCPUCores(void);
int SDLCALL __wrap_SDL_GetNumLogicalCPUCores(void) {
    return sdlCpus ? sdlCpus : __real_SDL_GetNumLogicalCPUCores();
}

static int checkAffinity(void) {
    const struct { int allowed, sdl, limit, want; } cases[] = {
        {1, 24, PARCOPY_HELPERS, 0},
        {2, 24, PARCOPY_HELPERS, 1},
        {8, 24, PARCOPY_HELPERS, PARCOPY_HELPERS},
        {8, 24, 1, 1},
        {-1, 2, PARCOPY_HELPERS, 1}, /* failed query falls back to SDL */
    };
    const size_t bytes = 1u << 20;
    int pieces, failures = 0;
    for (size_t i = 0; i < SDL_arraysize(cases); i++) {
        parCopyShutdown();
        maskCpus = cases[i].allowed;
        sdlCpus = cases[i].sdl;
        parCopyLimit(cases[i].limit);
        CHECK(copyAndCheck(&bytes, 1, &pieces) == 0);
        EXPECTF(parCopyHelpers() == cases[i].want, "%d allowed, SDL %d, limit %d: got %d helpers, expected %d",
                maskCpus, sdlCpus, cases[i].limit, parCopyHelpers(), cases[i].want);
    }
    parCopyShutdown();
    maskCpus = sdlCpus = 0;
    return failures != 0;
}
#endif

int main(void) {
    int cores = SDL_GetNumLogicalCPUCores();
#if defined(__linux__) && !defined(__ANDROID__)
    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof allowed, &allowed) == 0) cores = CPU_COUNT(&allowed);
#endif
    int pieces, byCaller, byHelpers;
    int spare = cores - 1 > 0 ? cores - 1 : 0;
#define WANT(n) ((n) < spare ? (n) : spare)

    /* A shutdown before any call (quit.c may shut a pool never started): nothing to join, nothing started. */
    parCopyShutdown();
    CHECK(parCopyHelpers() == 0);

    /* Small: the caller alone, and no helper is started for it. */
    const size_t small[] = {0, 1, 4095, 70000, 0, 300000};
    CHECK(copyAndCheck(small, 6, &pieces) == 0);
    CHECK(parCopyHelpers() == 0);
    parCopyLast(&byCaller, &byHelpers);
    CHECK(byHelpers == 0);
    CHECK(copyAndCheck(small, 0, &pieces) == 0); /* (and none at all) */

    /* A capture's shape: a few large chunks among small ones, sizes on and round the piece's. */
    const size_t large[] = {8u << 20, 0, PIECE - 1, PIECE, PIECE + 1, 1, (2u << 20) + 12345, 64u << 10, 5u << 20, 3 * PIECE};
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    int helpers = parCopyHelpers();
    CHECK(helpers >= 0 && helpers <= PARCOPY_HELPERS);
    if (cores > 1) CHECK(helpers >= 1);
    parCopyLast(&byCaller, &byHelpers);
    CHECK(byCaller >= 1 || helpers > 0);
    if (helpers > 0) CHECK(byCaller + byHelpers == pieces); /* every piece once */
    CHECK(helpers == WANT(PARCOPY_HELPERS)); /* (the early shutdown kept nothing from starting) */

    /* Many calls one after another, of any shape: a helper that wakes late finds the next call or nothing. */
    for (int round = 0; round < 200; round++) {
        size_t sizes[12];
        int count = 1 + (int)(next() % 12);
        for (int i = 0; i < count; i++) {
            uint32_t r = next();
            sizes[i] = (r & 3) == 0 ? (size_t)(r >> 8) % (3u << 20) : (size_t)(r >> 8) % 200000;
        }
        CHECK(copyAndCheck(sizes, count, &pieces) == 0);
    }

    /* After a shutdown the helpers are started again by the next large call. */
    parCopyShutdown();
    CHECK(parCopyHelpers() == 0);
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    CHECK(parCopyHelpers() == helpers);

    /* Small with the helpers running: still the caller alone, one per job, and the helpers left as they are. */
    CHECK(copyAndCheck(small, 6, &pieces) == 0);
    parCopyLast(&byCaller, &byHelpers);
    CHECK(byHelpers == 0);
    CHECK(byCaller == 6);
    CHECK(parCopyHelpers() == helpers);
    parCopyShutdown();
    CHECK(parCopyHelpers() == 0);

    /* A second shutdown right after one: nothing left to join, and the next large call starts them all again. */
    parCopyShutdown();
    CHECK(parCopyHelpers() == 0);
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    CHECK(parCopyHelpers() == WANT(PARCOPY_HELPERS));
    parCopyShutdown();

    /* parCopyLimit: clamped to 0..PARCOPY_HELPERS, and taken from the next
     * start of the helpers on. Every start and shutdown here is on this
     * thread (parCopy starts them, parCopyShutdown joins them), so no helper
     * runs when a limit is expected to take effect. */
    CHECK(helpers == WANT(PARCOPY_HELPERS));

    /* 0: the caller alone, on every large call. */
    parCopyLimit(0);
    for (int i = 0; i < 2; i++) {
        CHECK(copyAndCheck(large, 10, &pieces) == 0);
        CHECK(parCopyHelpers() == 0);
        parCopyLast(&byCaller, &byHelpers);
        CHECK(byHelpers == 0);
        CHECK(byCaller == 10); /* (one per job: no pieces without helpers) */
    }
    parCopyShutdown();

    /* Below 0 acts as 0. */
    parCopyLimit(-3);
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    CHECK(parCopyHelpers() == 0);
    parCopyLast(&byCaller, &byHelpers);
    CHECK(byHelpers == 0);
    parCopyShutdown();

    /* Above PARCOPY_HELPERS acts as PARCOPY_HELPERS (pool.thread[] holds no more). */
    parCopyLimit(99);
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    CHECK(parCopyHelpers() == WANT(PARCOPY_HELPERS));

#if LONG_MAX > INT_MAX
    /* Past int's range (XG_STATE_COPY_HELPERS read as a long): clamped, not
     * wrapped (INT_MAX + 2 would wrap to a small number, LONG_MAX to -1). */
    parCopyShutdown();
    parCopyLimit((long)INT_MAX + 2);
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    CHECK(parCopyHelpers() == WANT(PARCOPY_HELPERS));
    parCopyShutdown();
    parCopyLimit(LONG_MAX);
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    CHECK(parCopyHelpers() == WANT(PARCOPY_HELPERS));
    parCopyShutdown();
    parCopyLimit(LONG_MIN);
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    CHECK(parCopyHelpers() == 0);
    parCopyLast(&byCaller, &byHelpers);
    CHECK(byHelpers == 0);
    parCopyShutdown();
    parCopyLimit(99);
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    CHECK(parCopyHelpers() == WANT(PARCOPY_HELPERS));
#endif

    /* A new limit leaves the helpers already running until the next shutdown. */
    parCopyLimit(1);
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    CHECK(parCopyHelpers() == WANT(PARCOPY_HELPERS));
    parCopyLast(&byCaller, &byHelpers);
    if (parCopyHelpers() > 0) CHECK(byCaller + byHelpers == pieces);
    parCopyShutdown();
    CHECK(parCopyHelpers() == 0);
    CHECK(copyAndCheck(large, 10, &pieces) == 0);
    CHECK(parCopyHelpers() == WANT(1));
    parCopyLast(&byCaller, &byHelpers);
    if (parCopyHelpers() > 0) CHECK(byCaller + byHelpers == pieces);
    parCopyShutdown();
    CHECK(parCopyHelpers() == 0);
#undef WANT

#if defined(__linux__) && !defined(__ANDROID__)
    CHECK(checkAffinity() == 0);
#endif

    /* The default back, as the rest of the port expects it. */
    parCopyLimit(PARCOPY_HELPERS);
    CHECK(parCopyHelpers() == 0);
    printf("parcopytest: %d checks passed (%d helper%s on %d cores)\n", checks, helpers, helpers == 1 ? "" : "s", cores);
    return 0;
}
