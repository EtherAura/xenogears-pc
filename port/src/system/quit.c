/*
 * Quitting: the window's close button, SIGINT and SIGTERM (Ctrl+C or the
 * console closing on Windows), and SIGHUP elsewhere (the terminal closing).
 *
 * The game never polls for a quit (the PS1 had nothing to poll), so a request
 * (a signal, the menu's Quit) only sets a flag, and the game thread acts on it
 * at its next safe point, whatever the game is doing: in any mode, inside an
 * interrupt callback, with interrupts masked, in a movie or a load. A closed
 * window needs no request: the game thread's own event pump finds it and quits
 * there. The quit finishes a save state being written, stops the helper
 * threads, finishes any saves backup or restore, writes the settings, shuts
 * the GPU down, quits SDL (which closes the audio output) and exits with status 0.
 *
 * Where no safe point comes (the game stuck in a loop that calls nothing), a
 * watchdog thread ends the process QUIT_GRACE_MS after the request, and names
 * the step it was stuck in. The shutdown is watched too, requested or not,
 * from its first step to the exit handlers, and each step gets as long again
 * (a loaded machine can take a while to write a state or to idle the GPU): one
 * stuck step ends the process, a slow quit whose steps all end does not. A
 * backup or restore on slow storage gets a longer grace after each advance.
 * A second signal (half a second or more after the first) ends it at once.
 *
 * The watchdog keeps its own clock: SDL_Quit resets SDL's tick count, and an
 * SDL_GetTicksNS difference taken across it wrapped around and forced exit 1
 * whenever the watchdog woke between SDL_Quit and the end of the process.
 *
 * A quit may start something once the rest has shut down (quitAndStart: an
 * update's executable; quitRequestStart: the game again, engine.c
 * engineRestart and its kin). The shutdown itself is one sequence, which main's own
 * returns end with too (quitShutdown, main.c mainEnd).
 */

#include <SDL3/SDL.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#define write _write
#else
#include <unistd.h>
#endif

#include "cores.h"
#include "engine.h"
#include "gamestack.h"
#include "gpu/gpu.h"
#include "rumble.h"
#include "system.h"
#ifdef __ANDROID__
#include <sys/ioctl.h>

#include "android.h"

/* The exit handlers and static destructors this library registered (bionic keys
 * each atexit() to its caller's library), and only those. */
extern void __cxa_finalize(void* dso);
extern void* __dso_handle;
#endif

#define QUIT_GRACE_MS 3000 /* request to forced exit, and again for each ordinary step */
#define BACKUP_GRACE_MS 30000 /* without progress on a backup or restore */
#define WATCH_PERIOD_MS 100
#define PUMP_PERIOD_NS 50000000ull   /* window events while vblanks are held back */
#define SECOND_SIGNAL_MS 500         /* a signal this soon after the first is the same request */

void rewindShutdown(void) __attribute__((weak));
void parCopyShutdown(void) __attribute__((weak)); /* system/parcopy.h: the captures' copy helpers */
void stateWriteQuit(void) __attribute__((weak)); /* stateslots.c: a save's file still being written */
void pictureWriteQuit(void) __attribute__((weak)); /* picturefile.c: a picture's file still being written */
void shaderWordsShutdown(void) __attribute__((weak)); /* gpu/spv_pack.c: a start that ended before gpuInit */
void workersShutdown(void) __attribute__((weak)); /* workers.c: the helper threads, before SDL_Quit */
void backupShutdown(void) __attribute__((weak)); /* backup.c: the saves backup or restore, before settingsSave */
unsigned backupProgress(void) __attribute__((weak));
int cardSaveActive(void) __attribute__((weak)); /* card/bu.c */
void updateShutdown(void) __attribute__((weak));  /* update/update_check.c (XG_UPDATER): its check's thread */
void achievementsShutdown(void) __attribute__((weak)); /* achievements.c: its HTTP worker thread */
extern int settingsSave(void) __attribute__((weak)); /* settings.c, absent from standalone tests */
extern SDL_Window* presentWindow(void) __attribute__((weak));
extern void secondWindowClose(void) __attribute__((weak));

const char* gpuShutdownStage(void) __attribute__((weak)); /* libgpu.c, absent from standalone tests */
void crashLogSay(const char* text) __attribute__((weak)); /* crashlog.h; none on Android */

#if EXEC_RESTART
#pragma weak engineExecNow /* tests also link quit.c without engine.c */
#endif
static _Atomic sig_atomic_t requested;  /* 0, or the signal number (-1: the window) */
static char startAfter[RESTART_PATH_SIZE]; /* quitAndStart, quitRequestStart: started once the rest has shut down */
static volatile sig_atomic_t quitting;  /* the shutdown has come to the settings' save: no quitNow begins another */
static atomic_int endsNext;             /* the shutdown has begun and the process ends after it: for the watchdog */
static uint64_t lastPump;
static const char backupStep[] = "saves backup";
static const char cardStep[] = "memory card save";
static const char gpuStep[] = "GPU shutdown";
static _Atomic(const char*) step = "the game thread reaching a safe point"; /* for the watchdog's message */

static void say(const char* msg) {
    /* async-signal-safe: no stdio */
    if (crashLogSay != NULL) {
        crashLogSay(msg); /* the run's log file too, before an _exit */
        return;
    }
    size_t n = 0;
    while (msg[n] != '\0') {
        n++;
    }
    (void)!write(2, msg, (unsigned)n);
}

/* Monotonic milliseconds, async-signal-safe and independent of SDL's state. */
static uint64_t monotonicMs(void) {
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
#endif
}

static void onSignal(int sig) {
    static volatile uint64_t firstMs;

    if (requested != 0) {
        /* timeout(1) signals the process and then its group: a copy that
         * soon after is the same request. */
        if (monotonicMs() - firstMs >= SECOND_SIGNAL_MS) {
            say("xenogears: second signal, exiting now\n");
            _exit(128 + sig);
        }
        return;
    }
    firstMs = monotonicMs();
    requested = sig;
#ifdef _WIN32
    signal(sig, onSignal); /* the CRT resets the handler before calling it */
#endif
}

/* The watchdog's rule (system.h): a step that outlasts its grace is stuck. For a backup that
 * grace runs from the last progress seen. The time is the caller's, and ending the process too. */
const char* quitStuckStep(uint64_t nowMs) {
    static const char* watched; /* the step the grace runs for; NULL before anything is watched */
    static const char* watchedGpuStage;
    static uint64_t since;
    static unsigned lastProgress;

    int active = requested != 0 || endsNext;
    const char* current = step;
    if (!active && current != backupStep) return NULL;
    if (active && cardSaveActive && cardSaveActive()) current = cardStep;
    unsigned progress = current == backupStep && backupProgress ? backupProgress() : 0;
    const char* gpuStage = current == gpuStep && gpuShutdownStage ? gpuShutdownStage() : NULL;
    if (current != watched || progress != lastProgress || gpuStage != watchedGpuStage) {
        watched = current;
        watchedGpuStage = gpuStage;
        lastProgress = progress;
        since = nowMs;
        return NULL;
    }
    return nowMs - since > (current == backupStep || current == cardStep ? BACKUP_GRACE_MS : QUIT_GRACE_MS) ? watched : NULL;
}

static int watchdog(void* arg) {
    (void)arg;
    for (;;) {
        SDL_Delay(WATCH_PERIOD_MS);
        const char* stuck = quitStuckStep(monotonicMs());
        if (stuck != NULL) {
            /* Keep the existing watchdog line intact for save-state tools. */
            if (stuck == gpuStep && gpuShutdownStage) {
                const char* stage = gpuShutdownStage();
                if (stage) {
                    say("xenogears: GPU shutdown stage: ");
                    say(stage);
                    say("\n");
                }
            }
            say("xenogears: quit did not finish in time (stuck in: ");
            say(stuck);
            say("), exiting now\n");
#if EXEC_RESTART
            /* A restart prepared before the exit handlers still goes ahead if one hangs. */
            if (engineExecNow != NULL) engineExecNow();
#endif
            _exit(requested > 0 ? 128 + requested : 1);
        }
    }
    return 0;
}

void quitInit(void) {
    static int done;

    if (done) {
        return;
    }
    done = 1;
    /* Ours replace SDL's (which turn the signals into an SDL_EVENT_QUIT that
     * only an event pump would see). */
#ifdef _WIN32
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
#else
    struct sigaction sa = {0};
    sa.sa_handler = onSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
#endif
    SDL_Thread* t = hostThreadCreate(watchdog, "quit watchdog", NULL);
    if (t != NULL) {
        SDL_DetachThread(t);
    }
}

void quitRequest(void) {
    if (requested == 0) {
        requested = -1;
    }
}

int quitRequested(void) {
    return requested != 0 || quitting;
}

/* What the quit starts (startAfter), with what has shut down by then: on Linux and FreeBSD this
 * prepares the arguments and environment for execve after the exit handlers finish (engine.c
 * engineStartAfter); on Windows and macOS the new process waits for this one's end
 * (engineWaitForStarter), so it spawns here before the exit handlers; on Android the app's restart
 * ends this process (system/android.c androidRestart), so it comes after them. */
static void startNext(void) {
    if (startAfter[0] == '\0') {
        return;
    }
    step = "start after";
    fprintf(stderr, "xenogears: starting %s\n", startAfter);
    if (!engineStartAfter(startAfter)) fprintf(stderr, "xenogears: could not start %s\n", startAfter);
}

/* The end of the process. On a desktop, exit(): the exit handlers the port
 * registers (settings, save states, the timing summaries) run and the process
 * is gone.
 *
 * An Android app is not alone in its process (xg-mrj.3.16): the activity's own
 * threads (RenderThread, hwui's workers) are still running, and exit() would
 * also run the exit handlers and static destructors of every other library in
 * it under their feet. About one quit in four then died in
 * "FORTIFY: pthread_mutex_lock called on a destroyed mutex" (SIGABRT) after
 * the game had finished. So here only this library's handlers run
 * (__cxa_finalize of its own handle: what unloading it would do), the log's
 * pipe (the loader sends stdout and stderr to logcat through one) is given a
 * moment to empty, and the process ends without running anyone else's. */
static void processEnd(void) {
#ifdef __ANDROID__
    __cxa_finalize(&__dso_handle);
    fflush(NULL);
    startNext();
    for (int i = 0; i < 50; i++) { /* at most half a second */
        int unread = 0;
        if (ioctl(2, FIONREAD, &unread) != 0 || unread == 0) {
            break;
        }
        usleep(10000);
    }
    usleep(20000); /* the pump's last line on its way to logcat */
    _exit(0);
#else
    exit(0);
#endif
}

#ifdef __ANDROID__
static int endTask; /* androidLeave ends the activity's task too */

static void androidLeave(void) {
    if (endTask) androidEndTask();
    SDL_Quit();
}
#endif

/* Finish a save state's write, stop rewind's packing, the copy helpers (parcopy) and the helper
 * threads, finish a saves backup or restore and stop the update check. Then save the settings,
 * close the second window, join the shader worker, shut down the GPU if started, stop rumble and quit SDL,
 * which closes the window and the audio output. The steps do nothing for what never started.
 * ending: the process ends next (quitNow), so the watchdog times every step from the first on, each
 * with a grace of its own. On main's return (quitShutdown) only the backup is timed unless a
 * request is pending. */
static void shutdownAll(int gpu, int ending) {
    step = "save state write";
    if (ending) endsNext = 1; /* (after the step: the watchdog's first look finds this one) */
    if (stateWriteQuit) stateWriteQuit();
    step = "picture write";
    if (pictureWriteQuit) pictureWriteQuit();
    step = "rewind shutdown";
    if (rewindShutdown) rewindShutdown();
    if (parCopyShutdown) parCopyShutdown();
    step = "workers shutdown";
    if (workersShutdown) workersShutdown();
    /* A restore must reach settingsReplaced before this run tries to save its settings. */
    step = backupStep;
    if (backupShutdown) backupShutdown();
    step = "update check shutdown";
    if (updateShutdown) updateShutdown();
    step = "achievements shutdown";
    if (achievementsShutdown) achievementsShutdown();
    if (ending) {
        quitting = 1;
        fprintf(stderr, "xenogears: quit\n");
        /* The run's logs and dumps whole before the GPU's shutdown and SDL's: on a busy machine one can
         * take longer than the watchdog waits, whose _exit writes no stream's last lines (xg-u1u1). */
        fflush(NULL);
    }
    /* What is only set so far (the window's size and position) goes to the file here for the same
     * reason: a forced exit runs no exit handler. The one in settings.c stays as a second try. */
    step = "settings save";
    if (settingsSave) settingsSave();
    step = "second window";
    if (secondWindowClose) secondWindowClose();
    step = "shader unpacking";
    if (shaderWordsShutdown) shaderWordsShutdown();
    if (gpu) {
        step = gpuStep;
        gpuShutdown();
    }
    step = "stopping rumble";
    rumbleStopAll(); /* no pad left vibrating */
#ifdef __ANDROID__
    /* While SDL can still reach the activity: it finishes and takes its task out of the
     * recent apps, so nothing of a game that has quit is left to come back to. Not for a
     * restart: the app's new task takes this one's place (XgActivity.restartApp).
     * Both on the thread's own stack (xg-h6vcr): a quit from the game comes here on the game's
     * stack, and SDL_Quit's cursor reset calls Java (View.setPointerIcon), which passes a string
     * to a native method; CheckJNI (debuggable builds, emulators) refused that string's reference
     * on Android 13 because it was not on the thread's stack, and aborted the quit, so the next
     * start showed a crash report. */
    endTask = ending && startAfter[0] == '\0';
    step = "SDL_Quit";
    gameStackOnHost(androidLeave);
#else
    step = "SDL_Quit";
    SDL_Quit();
#endif
}

/* main's returns (main.c mainEnd): the same shutdown, and the process goes on to main's caller. */
void quitShutdown(int gpu) {
    if (!quitting) {
        shutdownAll(gpu, 0);
    }
}

void quitNow(void) {
    if (quitting) {
        return; /* a platform call made while shutting down */
    }
    if (cardSaveActive && cardSaveActive()) {
        quitRequest(); /* quitPoll takes it again after the rename */
        return;
    }
    shutdownAll(1, 1);
#ifndef __ANDROID__
    startNext();
#endif
    step = "exit handlers";
    fflush(NULL);
    processEnd();
}

void quitAndStart(const char* exe) {
    snprintf(startAfter, sizeof startAfter, "%s", exe);
    quitNow();
}

/* The settings menu's button runs inside the menu's frame: the quit comes at the game thread's next
 * safe point (the menu's own between its frames, hwPausedFrame), as its Quit's does. */
void quitRequestStart(const char* exe) {
    snprintf(startAfter, sizeof startAfter, "%s", exe);
    quitRequest();
}

/* SDL_FilterEvents walks the current queue synchronously. Keep every event,
 * including a second window's close ahead of the main window's. */
typedef struct {
    SDL_WindowID id;
    int found;
} CloseCheck;

static bool SDLCALL checkClose(void* data, SDL_Event* e) {
    CloseCheck* check = data;
    if (e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && e->window.windowID == check->id) check->found = 1;
    return true;
}

void quitPoll(int pump) {
    if (requested != 0) {
        quitNow();
    }
    if (!pump || quitting) {
        return;
    }
    /* Vblanks are held back (a callback running, interrupts masked), so
     * padVBlank's event pump does not run: look for the window closing. */
    uint64_t now = SDL_GetTicksNS();
    if (now - lastPump < PUMP_PERIOD_NS) {
        return;
    }
    lastPump = now;
    /* (on the thread's own stack where SDL's pump runs Java, as pad.c's poll: gamestack.h, xg-loou) */
    gameStackForJava(SDL_PumpEvents);
    if (SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_QUIT, SDL_EVENT_QUIT) > 0) {
        quitNow();
    }
    /* With another window open SDL sends only CLOSE_REQUESTED. */
    if (presentWindow && SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED)) {
        SDL_Window* main = presentWindow();
        if (main) {
            CloseCheck check = {SDL_GetWindowID(main), 0};
            SDL_FilterEvents(checkClose, &check);
            if (check.found) quitNow();
        }
    }
}
