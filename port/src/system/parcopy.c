/*
 * Memory copied by several threads at once (parcopy.h, xg-mnkt).
 *
 * One lock guards the list of what is left; a piece is taken under it and
 * copied outside it. The helpers sleep on `work` until there is a piece to
 * take, so one that wakes after a call has ended finds nothing and sleeps
 * again: no call waits for a helper to wake, only (on `done`) for the pieces
 * helpers have in hand. Pieces are PIECE bytes: small enough that waiting
 * for the last ones in hand is tens of microseconds, large enough that the
 * lock is taken a hundred times for a whole capture.
 */

#if defined(__linux__) && !defined(__ANDROID__)
#define _GNU_SOURCE 1
#include <sched.h>
#endif

#include "parcopy.h"

#include <SDL3/SDL.h>
#include <string.h>

#include "cores.h"

#define PIECE ((size_t)256 << 10)
#define WORTH ((size_t)1 << 20) /* less than this in all: the caller alone (no thread is woken for it) */

static int limit = PARCOPY_HELPERS;

static struct {
    SDL_Mutex* lock;
    SDL_Condition* work; /* a call has pieces */
    SDL_Condition* done; /* the last piece in a helper's hand is copied */
    SDL_Thread* thread[PARCOPY_HELPERS];
    int threads, tried, stop;
    const ParCopyJob* jobs; /* the call under way */
    int count, job;
    size_t off;       /* into jobs[job] */
    int inHand;       /* pieces helpers are copying */
    int byCaller, byHelpers;
} pool;

/* The next piece of the call under way (the lock held); 0 when none is left. */
static int take(ParCopyJob* piece) {
    while (pool.job < pool.count && pool.off >= pool.jobs[pool.job].n) {
        pool.job++;
        pool.off = 0;
    }
    if (pool.job >= pool.count) return 0;
    const ParCopyJob* j = &pool.jobs[pool.job];
    size_t n = j->n - pool.off < PIECE ? j->n - pool.off : PIECE;
    piece->dst = (char*)j->dst + pool.off;
    piece->src = (const char*)j->src + pool.off;
    piece->n = n;
    pool.off += n;
    return 1;
}

static int SDLCALL helper(void* unused) {
    (void)unused;
    SDL_LockMutex(pool.lock);
    for (;;) {
        ParCopyJob piece;
        int have;
        while (!(have = take(&piece)) && !pool.stop) SDL_WaitCondition(pool.work, pool.lock);
        if (!have) break; /* (stopped, with nothing left to take) */
        pool.inHand++;
        pool.byHelpers++;
        SDL_UnlockMutex(pool.lock);
        memcpy(piece.dst, piece.src, piece.n);
        SDL_LockMutex(pool.lock);
        if (--pool.inHand == 0) SDL_SignalCondition(pool.done);
    }
    SDL_UnlockMutex(pool.lock);
    return 0;
}

/* hostThreadCreateFast puts the helpers on the game thread's cores, which
 * may be restricted by the launcher or by coresPinGameThread. */
static int copyCores(void) {
#if defined(__linux__) && !defined(__ANDROID__)
    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof allowed, &allowed) == 0) return CPU_COUNT(&allowed);
#endif
    return SDL_GetNumLogicalCPUCores();
}

/* Start the helpers on the first large call, leaving one core for the
 * caller. If no helper can start, the caller copies alone. Only
 * parCopyShutdown clears the pool for another start. */
static void start(void) {
    pool.tried = 1;
    int want = copyCores() - 1;
    want = want > limit ? limit : want;
    if (want <= 0) return;
    pool.lock = SDL_CreateMutex();
    pool.work = SDL_CreateCondition();
    pool.done = SDL_CreateCondition();
    if (pool.lock == NULL || pool.work == NULL || pool.done == NULL) {
        if (pool.lock != NULL) SDL_DestroyMutex(pool.lock);
        if (pool.work != NULL) SDL_DestroyCondition(pool.work);
        if (pool.done != NULL) SDL_DestroyCondition(pool.done);
        pool.lock = NULL;
        pool.work = pool.done = NULL;
        return;
    }
    for (int i = 0; i < want; i++) {
        SDL_Thread* t = hostThreadCreateFast(helper, "state copy", NULL);
        if (t == NULL) break;
        pool.thread[pool.threads++] = t;
    }
}

void parCopy(const ParCopyJob* jobs, int count) {
    size_t all = 0;
    for (int i = 0; i < count; i++) all += jobs[i].n;
    if (!pool.tried && all >= WORTH) start();
    pool.byCaller = pool.byHelpers = 0;
    if (pool.threads == 0 || all < WORTH) {
        for (int i = 0; i < count; i++) {
            if (jobs[i].n > 0) memcpy(jobs[i].dst, jobs[i].src, jobs[i].n);
            pool.byCaller++;
        }
        return;
    }
    SDL_LockMutex(pool.lock);
    pool.jobs = jobs;
    pool.count = count;
    pool.job = 0;
    pool.off = 0;
    SDL_BroadcastCondition(pool.work);
    ParCopyJob piece;
    while (take(&piece)) {
        pool.byCaller++;
        SDL_UnlockMutex(pool.lock);
        memcpy(piece.dst, piece.src, piece.n);
        SDL_LockMutex(pool.lock);
    }
    while (pool.inHand > 0) SDL_WaitCondition(pool.done, pool.lock);
    pool.jobs = NULL;
    pool.count = pool.job = 0;
    SDL_UnlockMutex(pool.lock);
}

void parCopyShutdown(void) {
    if (pool.threads > 0) {
        SDL_LockMutex(pool.lock);
        pool.stop = 1;
        SDL_BroadcastCondition(pool.work);
        SDL_UnlockMutex(pool.lock);
        for (int i = 0; i < pool.threads; i++) SDL_WaitThread(pool.thread[i], NULL);
    }
    if (pool.lock != NULL) {
        SDL_DestroyMutex(pool.lock);
        SDL_DestroyCondition(pool.work);
        SDL_DestroyCondition(pool.done);
    }
    memset(&pool, 0, sizeof pool);
}

void parCopyLimit(long helpers) {
    /* Clamped while still long, so a value past int's range clamps instead of wrapping. */
    limit = helpers < 0 ? 0 : helpers > PARCOPY_HELPERS ? PARCOPY_HELPERS : (int)helpers;
}

int parCopyHelpers(void) {
    return pool.threads;
}

void parCopyLast(int* byCaller, int* byHelpers) {
    *byCaller = pool.byCaller;
    *byHelpers = pool.byHelpers;
}
