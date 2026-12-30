#ifndef PORT_CORES_H
#define PORT_CORES_H

/*
 * The game thread on a hybrid CPU's fast cores (cores.c, xg-hyd0).
 *
 * A scheduler that sees every core as equal (Intel's P- and E-cores report
 * the same cpu_capacity to Linux; sched_ext schedulers such as scx_lavd use
 * it) moves the game thread onto a slow core for seconds at a time, where a
 * busy room's drawing takes about 1.4 times as long and vblanks come late
 * (the picture stutters). coresPinGameThread keeps the calling thread on the
 * fast cores; threads started with hostThreadCreate begin on every core the
 * process had, so the pin never crowds the background work onto the fast
 * cores too, and those started with hostThreadCreateFast (helpers the game
 * thread waits for: its work split in parts) on the game thread's cores.
 * Linux desktops only; elsewhere all are plain.
 */

#include <SDL3/SDL.h>

/* main.c, on the game thread before the game starts. The setting fast_cores
 * (auto, the default, or off; XG_FAST_CORES for one run). */
void coresPinGameThread(void);

/* A player's run asks for a little more than its share: nice CORES_PLAYER_NICE
 * for every thread the process has, where the system lets a user's process go
 * below 0 (cores.c coresPlayerPriority; the setting process_priority: auto, the
 * default, or off; XG_PROCESS_PRIORITY for one run). main.c, with the pin.
 * Linux desktops only; elsewhere nothing. */
void coresPlayerPriority(void);

#define CORES_PLAYER_NICE (-5)
/* Whether a run asks. Not one nobody watches (headless, or on the stepped
 * clock: the tests', the tools'), nor one started at another nice than 0
 * (its starter chose: tools/yield.sh's 19, a launcher's own), nor where the
 * system would refuse: `limit` is RLIMIT_NICE's soft value, and the lowest
 * nice it allows a user's process is 20 - limit. */
static inline int coresAsksPriority(int off, int headless, int stepped, int nice, long limit) {
    return !off && !headless && !stepped && nice == 0 && limit >= 20 - CORES_PLAYER_NICE;
}

#if defined(__linux__) && !defined(__ANDROID__)
/* CPU time on the game thread excludes sleeps, GPU waits and time spent
 * waiting for a core. Two full ticks of work within half a second start
 * the hint. Keep it while a tick still costs at least 3/4 of its budget
 * at the higher clock, then let it expire after 30 light ticks. */
typedef struct {
    int recent, active;
} CoreHint;

static inline int coreHintTick(CoreHint* hint, uint64_t work) {
    const uint64_t tick = 1000000000 / 60;
    if (hint->active) {
        hint->active = work >= tick * 3 / 4 ? 30 : hint->active - 1;
    } else if (work >= tick) {
        if (hint->recent) {
            hint->active = 30;
            hint->recent = 0;
        } else {
            hint->recent = 30;
        }
    } else if (hint->recent) {
        hint->recent--;
    }
    return hint->active != 0;
}

/* A new worker would inherit the game thread's temporary utilization
 * minimum. Let the next burst ask for it again after creating the worker.
 * Like coresPlace, the hook is optional for standalone tests. */
#ifdef CORES_DEFINE
void coresHintVBlank(int realtime);
#else
void coresHintVBlank(int realtime) __attribute__((weak));
#endif

static inline void coresBeforeThread(void) {
#ifdef CORES_DEFINE
    coresHintVBlank(0);
#else
    if (coresHintVBlank != NULL) coresHintVBlank(0);
#endif
}

/* The calling thread on the game thread's cores (fast) or on every core the
 * process had before the pin; nothing before it (weak: the programs that link
 * a worker's file without cores.c start it as is; not in cores.c itself,
 * CORES_DEFINE, where it would make the definition weak). */
#ifdef CORES_DEFINE
void coresPlace(int fast);
void coresRestorePriority(void);
#else
void coresPlace(int fast) __attribute__((weak));
void coresRestorePriority(void) __attribute__((weak));
#endif

typedef struct {
    SDL_ThreadFunction fn;
    void* data;
    int fast;
} CoresThreadStart;

static inline int coresThreadStart(void* p) {
    CoresThreadStart s = *(CoresThreadStart*)p;
    SDL_free(p);
    coresPlace(s.fast);
    return s.fn(s.data);
}

static inline SDL_Thread* coresThreadCreate(SDL_ThreadFunction fn, const char* name, void* data, int fast) {
    CoresThreadStart* s;
    SDL_Thread* t;
    coresBeforeThread();
    if (coresPlace == NULL || (s = (CoresThreadStart*)SDL_malloc(sizeof(*s))) == NULL) {
        return SDL_CreateThread(fn, name, data);
    }
    s->fn = fn;
    s->data = data;
    s->fast = fast;
    t = SDL_CreateThread(coresThreadStart, name, s);
    if (t == NULL) {
        SDL_free(s);
    }
    return t;
}

/* SDL_CreateThread for the port's own threads: the new thread on every core
 * the process had, whichever thread starts it. */
static inline SDL_Thread* hostThreadCreate(SDL_ThreadFunction fn, const char* name, void* data) {
    return coresThreadCreate(fn, name, data, 0);
}
/* The same for a helper the game thread waits for: on the game thread's cores. */
static inline SDL_Thread* hostThreadCreateFast(SDL_ThreadFunction fn, const char* name, void* data) {
    return coresThreadCreate(fn, name, data, 1);
}
/* Around a call on the game thread that makes threads of SDL's own (the sound device's): 1
 * before, the calling thread on every core so they start there too; 0 after, back on the fast
 * cores. A sound thread kept to busy fast cores ran the device dry (the 4x battle's real-clock
 * test, xg-hyd0). */
static inline void hostLibraryThreadsAnywhere(int begin) {
    if (begin) coresBeforeThread();
    if (coresPlace != NULL) coresPlace(begin ? 0 : 1);
}
/* Before replacing the process image with execve: put back the nice value the process started
 * with if coresPlayerPriority lowered it. */
static inline void hostRestorePriorityForExec(void) {
#ifdef CORES_DEFINE
    coresRestorePriority();
#else
    if (coresRestorePriority != NULL) coresRestorePriority();
#endif
}
#else
#define hostThreadCreate(fn, name, data) SDL_CreateThread(fn, name, data)
#define hostThreadCreateFast(fn, name, data) SDL_CreateThread(fn, name, data)
#define hostLibraryThreadsAnywhere(begin) ((void)0)
#define hostRestorePriorityForExec() ((void)0)
#endif

#endif
