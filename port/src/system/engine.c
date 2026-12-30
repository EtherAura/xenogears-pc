/*
 * The engine choice (engine.h). The two executables are the same platform
 * around two game trees, so the choice is a setting both read at start:
 *
 *   engine=original|enhanced   settings.ini (XG_ENGINE=... for one run); unset
 *                              means "this executable", so a build run on its
 *                              own never hands over
 *   XG_ENGINE_LAUNCHED=1       set in the process started by a hand-over, so
 *                              two executables never pass a start back and forth
 *
 * The other executable is looked for beside this one (SDL_GetBasePath: a
 * distributed folder holds both), then, for a build run from the repository,
 * in the sibling build directory (build/pc/release and build/pc/enhanced,
 * -jp for the JP builds). At the start, with nothing of the game running yet,
 * POSIX replaces the process (execv: same pid, same standard streams, the
 * harness's timeouts and signals still land); Windows starts the other
 * executable with the launch arguments and inherited streams, waits for it and
 * exits with its code. A restart later (the setup screen, F1 > System >
 * Engine and updates, Discs and BIOS > Setup, a cross-engine save state, an
 * update) is a quit (quit.c): what runs is shut down, the exit handlers write
 * what they keep, and on Linux and FreeBSD the process replaces itself with
 * execve at the end of its exit handlers (same pid, same standard streams,
 * same terminal job; engineStartAfter prepares the arguments and environment
 * and the atexit handler registered at the start of main runs execve). On
 * Windows (which has no in-place exec) and macOS (where a process that used
 * the windowing system must not exec), engineStartAfter spawns a new process
 * with XG_WAIT_FOR_PID that waits for this one's end in engineWaitForStarter.
 * What each passes on is engine.h's carry list.
 *
 * One executable with both engines (port/CMakeLists.txt XG_ENGINE=both, the
 * build that is handed out; XG_ENGINE_BOTH here): each engine is a part of the
 * same file, with this platform layer compiled into each, and the file's own
 * main (port/src/launcher/engines.c) calls one part's entry. It starts with
 * the Original's, whose main returns ENGINE_PASS at once when the setting
 * names the other engine (enginePass, before anything of the game has
 * started), and main then calls the Enhanced's: no second process. A change
 * of engine later (the setup screen, the engine's row in F1 > System) starts
 * this same file again with XG_ENGINE_PICK=original|enhanced, which main
 * obeys without asking, whatever the setting names (engineRedirect then only
 * says so). The engine that runs sets it in its own process too,
 * so what the game starts from there (netplay's child, an update's restart)
 * runs the same engine. Read and set through the C library, not SDL's copy
 * of the environment: main has no SDL.
 *
 * With both releases, a restart into the other release's setup carries
 * --setup and any PS1 state request. XG_RELEASE_PICK chooses the release and XG_SETUP_FOLDER
 * keeps the search folder. XG_RELEASE_DISC and XG_RELEASE_DISC2 replace
 * the old disc overrides for this start, even if settings.ini could not
 * be written. Only the part that stays takes them into its settings.
 *
 * Android (xg-mrj.3.21) has no executables: the app's loader picks the game
 * library of the engine the setting asks for (port/android/loader/xgloader.c:
 * libxenogears-<region>.so or libxenogears-enhanced-<region>.so) and says
 * which engines the app carries (XG_ANDROID_ENGINES) and which one it was
 * asked for (XG_ANDROID_ENGINE_ASKED). A change of engine restarts the app:
 * a new process, whose loader then loads the other library.
 */
#if defined(__linux__) && !defined(__ANDROID__) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE 1 /* syscall */
#endif
/* Do not restrict FreeBSD headers with _POSIX_C_SOURCE: close_range and CLOSE_RANGE_CLOEXEC need __BSD_VISIBLE. */
#if !defined(__FreeBSD__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "engine.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#if EXEC_RESTART
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/resource.h>
#endif
#if defined(__linux__) && !defined(__ANDROID__)
#include <poll.h>
#include <stdint.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#if defined(__has_include)
#if __has_include(<linux/close_range.h>)
#include <linux/close_range.h>
#endif
#endif
#ifndef CLOSE_RANGE_CLOEXEC
#define CLOSE_RANGE_CLOEXEC (1U << 2)
#endif
#endif
#endif

#include "android.h"
#include "cores.h"
#include "net.h"
#include "settings.h"
#include "system.h"
#include "env.h"

/* This part's release and the other one's (XG_RELEASE_PICK's words). */
#ifdef VERSION_JP
#define OTHER_RELEASE "us"
#define THIS_RELEASE "jp"
#else
#define OTHER_RELEASE "jp"
#define THIS_RELEASE "us"
#endif

#ifndef XG_ENGINE_ENHANCED
#define XG_ENGINE_ENHANCED 0
#endif

static int launchCount;       /* engineInit: the launch arguments as given (the start's hand-over) */
static char** launchArgs;
static int carryCount;        /* the same without the one-shot options (a restart's) */
static char** carryArgs;
static int carryDisc;         /* where the disc is among them, last; 0: none, or after --netplay's options */
static int restartInto = -1;  /* engineRestart, engineRestartSetup: the engine the quit then starts */
static int restartSetup;      /* engineRestartSetup, engineRestartRelease: on the setup screen (--setup) */
static int restartRelease;    /* engineRestartRelease: the other release's, on this folder */
static char restartFolder[4096];
static char found[RESTART_PATH_SIZE];

#if EXEC_RESTART
/* The quit prepares one replacement. Publish its complete, immutable arguments and
 * environment to the watchdog at once. Nothing here borrows storage from a subsystem
 * that might have been torn down by the time the exit handlers finish. */
enum { EXEC_IDLE, EXEC_READY, EXEC_RUNNING, EXEC_FAILED };
static atomic_int execState;
static char **execArgs, **execEnv;
static sigset_t startSigMask;
static int execRegistered;
#ifdef __linux__
static int ptracerChanged;
static int startTimerSlack;

void engineNotePtracer(void) {
    ptracerChanged = 1;
}
#endif

static int prepareExec(const char** args, SDL_Environment* env) {
    if (!execRegistered || atomic_load(&execState) != EXEC_IDLE) return 0;
    size_t n = 0;
    while (args[n] != NULL) n++;
    execArgs = calloc(n + 1, sizeof *execArgs);
    if (execArgs == NULL) return 0;
    size_t i = 0;
    while (i < n && (execArgs[i] = strdup(args[i])) != NULL) i++;
    /* SDL_GetEnvironmentVariables returns a self-contained copy in one allocation. */
    if (i != n || (execEnv = SDL_GetEnvironmentVariables(env)) == NULL) {
        while (i > 0) free(execArgs[--i]);
        free(execArgs);
        return 0;
    }
    atomic_store(&execState, EXEC_READY);
    return 1;
}

/* Close locks, discs, logs and GPU device files on exec. Keep them available for
 * error reporting until then. The fallback covers high descriptors too. */
static void markCloseOnExec(void) {
#if defined(__linux__) && defined(SYS_close_range)
    /* Call the syscall directly to avoid a dependency on close_range@GLIBC_2.34.
     * A private table also keeps a stuck worker from opening a new fd in ours. */
#ifdef CLOSE_RANGE_UNSHARE
    if (syscall(SYS_close_range, 3u, ~0u, CLOSE_RANGE_UNSHARE | CLOSE_RANGE_CLOEXEC) == 0) return;
#endif
    if (syscall(SYS_close_range, 3u, ~0u, CLOSE_RANGE_CLOEXEC) == 0) return;
#elif defined(__FreeBSD__) && defined(CLOSE_RANGE_CLOEXEC)
    if (close_range(3u, ~0u, CLOSE_RANGE_CLOEXEC) == 0) return;
#endif
    struct rlimit rl;
    int limit = 1 << 20;
    if (getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur < INT_MAX) limit = (int)rl.rlim_cur;
    for (int fd = 3; fd < limit; fd++) {
        int flags = fcntl(fd, F_GETFD);
        if (flags >= 0 && !(flags & FD_CLOEXEC)) (void)fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }
}

/* The watchdog may arrive while an exit handler holds a stdio or allocator
 * lock. It needs only the prepared data and system calls. Whichever gets here
 * second must not end the process just as the other thread enters execve. */
static void replaceProcess(int watchdog) {
    int expected = EXEC_READY;
    if (!atomic_compare_exchange_strong(&execState, &expected, EXEC_RUNNING)) {
        while (atomic_load(&execState) == EXEC_RUNNING) {
            struct timespec ms10 = {0, 10000000};
            nanosleep(&ms10, NULL);
        }
        return;
    }
    markCloseOnExec();
    hostLibraryThreadsAnywhere(1);
    hostRestorePriorityForExec();
#ifdef __linux__
    if (ptracerChanged) (void)prctl(PR_SET_PTRACER, 0, 0, 0, 0);
    if (startTimerSlack > 0) (void)prctl(PR_SET_TIMERSLACK, (unsigned long)startTimerSlack, 0, 0, 0);
#endif
    sigset_t oldMask;
    int changedMask = pthread_sigmask(SIG_SETMASK, &startSigMask, &oldMask) == 0;
    execve(execArgs[0], execArgs, execEnv);
    int err = errno;
    if (changedMask) pthread_sigmask(SIG_SETMASK, &oldMask, NULL);
    hostLibraryThreadsAnywhere(0);
    if (watchdog) {
        static const char prefix[] = "xenogears: could not start ";
        (void)!write(2, prefix, sizeof prefix - 1);
        (void)!write(2, execArgs[0], strlen(execArgs[0]));
        (void)!write(2, "\n", 1);
    }
    atomic_store(&execState, EXEC_FAILED);
    if (!watchdog) fprintf(stderr, "xenogears: could not start %s (%s)\n", execArgs[0], strerror(err));
}

static void execAtExit(void) {
    if (atomic_load(&execState) == EXEC_IDLE) return;
    fflush(NULL);
    replaceProcess(0);
}

void engineExecNow(void) {
    replaceProcess(1);
}
#endif

int engineThis(void) {
    return XG_ENGINE_ENHANCED ? ENGINE_ENHANCED : ENGINE_ORIGINAL;
}

const char* engineName(int e) {
    return e == ENGINE_ENHANCED ? "enhanced" : "original";
}

const char* engineTitle(int e) {
    return e == ENGINE_ENHANCED ? "Enhanced" : "Original";
}

int engineSetting(void) {
    const char* s = settingsGet("engine");
    if (s == NULL || s[0] == '\0') return -1;
    if (SDL_strcasecmp(s, "enhanced") == 0) return ENGINE_ENHANCED;
    if (SDL_strcasecmp(s, "original") == 0) return ENGINE_ORIGINAL;
    return -1;
}

void engineSetSetting(int e) {
    settingsDescribe("engine", "engine: original (the game as the PS1 ran it) or enhanced (the port's Enhanced "
                               "engine); XG_ENGINE overrides for one run");
    settingsSet("engine", engineName(e));
}

static int exists(const char* path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE;
}

#if EXEC_RESTART
static int executable(const char* path) {
    return exists(path) && access(path, X_OK) == 0;
}
#endif

#if defined(XG_ENGINE_BOTH) && !defined(__ANDROID__)
/* Both engines (and with XG_BOTH_RELEASES both releases) are in this file. Prefer
 * its real name: started as /proc/self/exe the process would be called "exe".
 * A move can invalidate the name cached during setup. Even without execute
 * permission the file still holds both parts, so only a restart needs to fail. */
static const char* selfExecutable(void) {
    static char self[RESTART_PATH_SIZE];
#if defined(__linux__)
    if (self[0] != '\0' && executable(self)) return self;
    ssize_t n = readlink("/proc/self/exe", self, sizeof self);
    if (n > 0 && (size_t)n < sizeof self) {
        self[n] = '\0';
        if (exists(self)) return self;
    }
#else
    if (self[0] != '\0') return self;
#endif
    if (!netSelfPath(self, sizeof self)) self[0] = '\0';
    return self[0] != '\0' ? self : NULL;
}
#endif

const char* engineExecutable(int e) {
#ifdef __ANDROID__
    /* The engine's game library, when the app carries it. */
    const char* carried = envTextOf(SDL_getenv("XG_ANDROID_ENGINES"));
    if (carried == NULL || strstr(carried, engineName(e)) == NULL) return NULL;
#ifdef VERSION_JP
    snprintf(found, sizeof found, "libxenogears-%sjp.so", e == ENGINE_ENHANCED ? "enhanced-" : "");
#else
    snprintf(found, sizeof found, "libxenogears-%sus.so", e == ENGINE_ENHANCED ? "enhanced-" : "");
#endif
    return found;
#endif
#ifdef XG_ENGINE_BOTH
    (void)e;
    return selfExecutable(); /* either engine: this file */
#else
    const char* name = e == ENGINE_ENHANCED ? "xenogears-enhanced" : "xenogears";
#ifdef _WIN32
    const char* ext = ".exe";
#else
    const char* ext = "";
#endif
    const char* base = SDL_GetBasePath();
    if (base != NULL) {
        snprintf(found, sizeof found, "%s%s%s", base, name, ext);
        if (exists(found)) return found;
    }
#ifdef XG_ROOT
    /* Run from the repository: the sibling build directory. */
#ifdef VERSION_JP
    const char* dir = e == ENGINE_ENHANCED ? "enhanced-jp" : "release-jp";
#else
    const char* dir = e == ENGINE_ENHANCED ? "enhanced" : "release";
#endif
    snprintf(found, sizeof found, "%s/build/pc/%s/%s%s", XG_ROOT, dir, name, ext);
    if (exists(found)) return found;
#endif
    return NULL;
#endif
}

static int isDir(const char* path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

char* enginePackDir(const char* name, char* out, unsigned long size) {
#ifdef __ANDROID__
    /* The app's packs folder (system/android.c): an app has no folder of its own beside its code. */
    snprintf(out, size, "%s/%s", androidPacksRoot(), name);
    return out;
#endif
    const char* base = SDL_GetBasePath();
    snprintf(out, size, "%s%s", base != NULL ? base : "", name);
    if (isDir(out)) return out;
#ifdef XG_ENGINE_BOTH
#ifdef XG_ROOT
    /* Run from the repository: where a build of this engine alone finds it, its own build
     * directory, then the other engine's. */
    for (int i = 0; i < 2; i++) {
        int enhanced = (engineThis() == ENGINE_ENHANCED) != (i == 1);
#ifdef VERSION_JP
        const char* dir = enhanced ? "enhanced-jp" : "release-jp";
#else
        const char* dir = enhanced ? "enhanced" : "release";
#endif
        char candidate[4096];
        snprintf(candidate, sizeof candidate, "%s/build/pc/%s/%s", XG_ROOT, dir, name);
        if (isDir(candidate)) {
            snprintf(out, size, "%s", candidate);
            return out;
        }
    }
#endif
    return out;
#else
    /* beside the other engine's executable */
    const char* other = engineExecutable(engineThis() == ENGINE_ENHANCED ? ENGINE_ORIGINAL : ENGINE_ENHANCED);
    if (other != NULL) {
        const char* slash = strrchr(other, '/');
#ifdef _WIN32
        const char* bslash = strrchr(other, '\\');
        if (bslash != NULL && (slash == NULL || bslash > slash)) slash = bslash;
#endif
        if (slash != NULL) {
            char candidate[4096];
            snprintf(candidate, sizeof candidate, "%.*s%s", (int)(slash + 1 - other), other, name);
            if (isDir(candidate)) {
                snprintf(out, size, "%s", candidate);
                return out;
            }
        }
    }
    snprintf(out, size, "%s%s", base != NULL ? base : "", name);
    return out;
#endif
}

/* main's options that act once (main.c): --setup opens the setup screen, --menu the pre-game menu. */
static int oneShot(const char* arg) {
    return strcmp(arg, "--setup") == 0 || strcmp(arg, "--menu") == 0;
}

void engineInit(int argc, char** argv) {
#if EXEC_RESTART
    /* Capture the launch signal mask and register the execve handler before any subsystem
     * registers its own atexit handler so this part's restart runs last. */
    if (!execRegistered && pthread_sigmask(SIG_SETMASK, NULL, &startSigMask) == 0) {
#ifdef __linux__
        startTimerSlack = prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0);
#endif
        execRegistered = atexit(execAtExit) == 0;
    }
#endif
    /* Copies of the pointers: main takes its options off its own (netplayArgs writes into it), and an
     * executable with both engines frees the copy it gave this entry (launcher/engines.c). */
    char** both = argc > 0 ? calloc(2 * ((size_t)argc + 1), sizeof *both) : NULL;
    if (both == NULL) return; /* a hand-over then passes no arguments */
    launchArgs = both;
    carryArgs = both + argc + 1;
    launchArgs[launchCount++] = carryArgs[carryCount++] = argv[0];
    /* main's options come first, before the disc (main.c), and none come after --netplay's
     * (netplayArgs refuses them): the carry list leaves only main's one-shot ones out. */
    int options = argc > 1 && strcmp(argv[1], "--netplay") != 0;
    for (int i = 1; i < argc; i++) {
        launchArgs[launchCount++] = argv[i];
        if (options && oneShot(argv[i])) continue;
        if (options && (strcmp(argv[i], "--state") == 0 || strcmp(argv[i], "--ps1-state") == 0) && i + 1 < argc) {
            carryArgs[carryCount++] = argv[i++];
            launchArgs[launchCount++] = argv[i];
        } else if (options && strcmp(argv[i], "--extras") != 0) {
            options = 0; /* the disc, or what main refuses */
            carryDisc = carryCount;
        }
        carryArgs[carryCount++] = argv[i];
    }
}

void engineForgetDisc(void) {
    if (carryDisc > 0) carryCount = carryDisc;
}

#ifndef __ANDROID__ /* the app's restart takes its arguments from its intent */
static int carriesPs1State(void) {
    return carryCount >= 3 && !strcmp(carryArgs[1], "--ps1-state");
}

/* A new process's argument list: exe, option (unless NULL), then args after its first (count in all;
 * none when engineInit had none). NULL without memory; the caller frees it. */
static const char** argumentsFor(const char* exe, const char* option, char* const* args, int count) {
    if (args == NULL) count = 1;
    const char** list = calloc((size_t)count + 2, sizeof *list);
    if (list == NULL) return NULL;
    int n = 0;
    list[n++] = exe;
    if (option != NULL) list[n++] = option;
    for (int i = 1; i < count; i++) list[n++] = args[i];
    return list;
}
#endif

#if !defined(XG_ENGINE_BOTH) || defined(__ANDROID__) /* a file with both engines passes the start on in enginePass */
/* Start the other engine's executable in this process's place. Returns only on failure. */
static void handOver(const char* exe) {
    fflush(stdout);
    fflush(stderr);
#ifdef __ANDROID__
    (void)exe;
    androidRestart(); /* the app again, in a new process: its loader picks the library */
#elif defined(_WIN32)
    const char** args = argumentsFor(exe, NULL, launchArgs, launchCount);
    if (args == NULL) return;
    SDL_Environment* env = SDL_CreateEnvironment(true);
    SDL_PropertiesID props = SDL_CreateProperties();
    if (env == NULL || props == 0) {
        free(args);
        return;
    }
    SDL_SetEnvironmentVariable(env, "XG_ENGINE_LAUNCHED", "1", true);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void*)args);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_Process* p = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    SDL_DestroyEnvironment(env);
    free(args);
    if (p == NULL) return;
    int code = 1;
    SDL_WaitProcess(p, true, &code);
    SDL_DestroyProcess(p);
    exit(code);
#else
    const char** args = argumentsFor(exe, NULL, launchArgs, launchCount);
    if (args == NULL) return;
    setenv("XG_ENGINE_LAUNCHED", "1", 1);
    execv(exe, (char* const*)args);
    unsetenv("XG_ENGINE_LAUNCHED");
    free(args);
#endif
}
#endif

int enginePass(void) {
#if defined(XG_ENGINE_BOTH) && !defined(__ANDROID__)
    int want = engineSetting();
    /* Whoever picked this engine on purpose (XG_ENGINE_PICK: a restart into it, a game's child)
     * is not passed on; engineRedirect then says why the setting's engine is not running. */
    const char* pick = envText("XG_ENGINE_PICK");
    int picked = pick != NULL && SDL_strcasecmp(pick, engineName(engineThis())) == 0;
    if (want < 0 || want == engineThis() || picked) {
        if (!picked) { /* staying: what this game starts runs this engine too */
#ifdef _WIN32
            _putenv_s("XG_ENGINE_PICK", engineName(engineThis()));
#else
            setenv("XG_ENGINE_PICK", engineName(engineThis()), 1);
#endif
        }
        return 0;
    }
    settingsAbandon(); /* the other engine's part reads and keeps the settings from here on */
    return 1;
#else
    return 0;
#endif
}

int engineStartAfter(const char* exe) {
#ifdef __ANDROID__
    (void)exe;
    androidRestart(); /* the app again, in a new process: this one ends there */
    return 0;
#else
    /* The other release's setup gets its discs in the environment. Keep
     * a PS1 start and its path together when dropping the old disc. */
    int count = carryCount;
    if (restartRelease) count = carriesPs1State() ? 3 : 1;
    const char** args = argumentsFor(exe, restartSetup ? "--setup" : NULL, carryArgs, count);
    if (args == NULL) return 0;
    SDL_Environment* env = SDL_CreateEnvironment(true);
    int ok = 0;
    if (env != NULL) {
        SDL_SetEnvironmentVariable(env, "XG_ENGINE_LAUNCHED", "1", true);
#if EXEC_RESTART
        /* This is a fresh run even though the process number stays the same. */
        SDL_UnsetEnvironmentVariable(env, "XG_RUN_LOG_PASS");
        /* Linux and FreeBSD replace this process with execve after the exit handlers finish, so
         * there is no old process left to wait for. */
        SDL_UnsetEnvironmentVariable(env, "XG_WAIT_FOR_PID");
#else
        /* Windows has no in-place exec, and on macOS a process that used the windowing system must
         * not exec: start a new process that waits for this one's exit handlers to finish. */
        char pid[32];
#ifdef _WIN32
        snprintf(pid, sizeof pid, "%lu", (unsigned long)GetCurrentProcessId());
#else
        snprintf(pid, sizeof pid, "%ld", (long)getpid());
#endif
        SDL_SetEnvironmentVariable(env, "XG_WAIT_FOR_PID", pid, true);
#endif
#ifdef XG_ENGINE_BOTH
        /* A restart into the other engine: this file again, as that engine (launcher/engines.c);
         * anything else started here runs this one (enginePass set it in this process). */
        if (restartInto >= 0) SDL_SetEnvironmentVariable(env, "XG_ENGINE_PICK", engineName(restartInto), true);
#endif
        /* The folder of a setup screen before this one, which this process may have been started with. */
        if (restartSetup) SDL_UnsetEnvironmentVariable(env, "XG_SETUP_FOLDER");
        if (restartRelease) {
            /* switchRelease set both keys in memory. Its settingsSet dropped the overrides
             * here, but a fresh settings store would see them again. */
            const char* disc = settingsGet("disc");
            const char* disc2 = settingsGet("disc2");
            SDL_UnsetEnvironmentVariable(env, "XG_DISC");
            SDL_UnsetEnvironmentVariable(env, "XG_DISC2");
            SDL_SetEnvironmentVariable(env, "XG_RELEASE_DISC", disc ? disc : "", true);
            SDL_SetEnvironmentVariable(env, "XG_RELEASE_DISC2", disc2 ? disc2 : "", true);
            SDL_SetEnvironmentVariable(env, "XG_RELEASE_PICK", OTHER_RELEASE, true);
            if (restartFolder[0]) SDL_SetEnvironmentVariable(env, "XG_SETUP_FOLDER", restartFolder, true);
        }
#if EXEC_RESTART
        ok = prepareExec(args, env);
#else
        SDL_PropertiesID props = SDL_CreateProperties();
        if (props != 0) {
            SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void*)args);
            SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
            SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
            SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_INHERITED);
            SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
            /* Pass on the launch mask, then restore the game thread's pin even if the start failed. */
            hostLibraryThreadsAnywhere(1);
            SDL_Process* proc = SDL_CreateProcessWithProperties(props);
            hostLibraryThreadsAnywhere(0);
            if (proc != NULL) {
                SDL_DestroyProcess(proc); /* it runs on; this process ends */
                ok = 1;
            }
            SDL_DestroyProperties(props);
        }
#endif
    }
    if (env != NULL) SDL_DestroyEnvironment(env);
    free(args);
    return ok;
#endif
}

#if defined(__linux__) && !defined(__ANDROID__)
static int64_t monotonicMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void waitForLinuxStarter(pid_t pid) {
    int64_t deadline = monotonicMs() + 15000;
#ifdef SYS_pidfd_open
    /* A launcher can leave the starter unreaped while it drains our output. With
     * flags 0, the pidfd becomes readable when the last thread exits, even if
     * the main thread exited earlier and kill(pid, 0) still succeeds. */
    int fd;
    do {
        fd = (int)syscall(SYS_pidfd_open, pid, 0);
    } while (fd < 0 && errno == EINTR && monotonicMs() < deadline);
    if (fd >= 0) {
        struct pollfd starter = {fd, POLLIN, 0};
        int ready;
        do {
            int ms = (int)(deadline - monotonicMs());
            ready = ms > 0 ? poll(&starter, 1, ms) : 0;
        } while (ready < 0 && errno == EINTR);
        close(fd);
        if (ready == 0 || (ready > 0 && (starter.revents & (POLLIN | POLLHUP)))) return;
    }
#endif
    /* Older kernels and sandboxes: keep waiting for the PID to disappear,
     * counting time already spent in poll against the same limit. */
    while (kill(pid, 0) == 0 || errno == EPERM) {
        int ms = (int)(deadline - monotonicMs());
        if (ms <= 0) break;
        struct timespec delay = {0, (ms < 50 ? ms : 50) * 1000000L};
        nanosleep(&delay, NULL);
    }
}
#endif

void engineWaitForStarter(void) {
    long pid = envInt("XG_WAIT_FOR_PID", -1);
    if (pid < 0) return;
#ifdef _WIN32
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)pid);
    if (h != NULL) {
        WaitForSingleObject(h, 15000);
        CloseHandle(h);
    }
    _putenv_s("XG_WAIT_FOR_PID", "");
#else
#if defined(__linux__) && !defined(__ANDROID__)
    if (pid > 1) waitForLinuxStarter((pid_t)pid);
#else
    for (int i = 0; i < 300 && pid > 1 && (kill((pid_t)pid, 0) == 0 || errno == EPERM); i++) {
        struct timespec ms50 = {0, 50000000};
        nanosleep(&ms50, NULL);
    }
#endif
    unsetenv("XG_WAIT_FOR_PID");
#endif
}

void engineRedirect(void) {
    int want = engineSetting();
    if (want < 0 || want == engineThis()) return;
    const char* here = engineTitle(engineThis());
#if defined(XG_ENGINE_BOTH) && !defined(__ANDROID__)
    /* enginePass stayed against the setting: only for a pick of this engine, which holds. */
    fprintf(stderr, "engine: running the %s engine, as XG_ENGINE_PICK asks, not the setting's %s engine\n", here,
            engineTitle(want));
#else
#ifdef __ANDROID__
    /* The loader was asked for this engine and loaded the other: a restart would do the same. */
    const char* asked = envTextOf(SDL_getenv("XG_ANDROID_ENGINE_ASKED"));
    if (asked != NULL && SDL_strcasecmp(asked, engineName(want)) == 0) {
        fprintf(stderr, "engine: The %s engine is not part of this app; running the %s engine\n", engineTitle(want), here);
        return;
    }
#endif
    if (envFlagOf(SDL_getenv("XG_ENGINE_LAUNCHED"))) {
        fprintf(stderr, "engine: Started by the %s engine: staying here\n", here);
        return;
    }
    const char* exe = engineExecutable(want);
    if (exe == NULL) {
#ifdef __ANDROID__
        fprintf(stderr, "engine: The %s engine is not part of this app; running the %s engine\n", engineTitle(want), here);
#else
        fprintf(stderr, "engine: The %s engine's executable (%s) was not found beside this one; running the %s engine\n",
                engineTitle(want), want == ENGINE_ENHANCED ? "xenogears-enhanced" : "xenogears", here);
#endif
        return;
    }
    fprintf(stderr, "engine: starting the %s engine, %s\n", engineTitle(want), exe);
    handOver(exe);
    fprintf(stderr, "engine: Could not start %s; running the %s engine\n", exe, here);
#endif
}

/* quit.c's quitRequestStart (system.h), weak: tests link this file without the quit
 * (updateinstalltest, the pack tests). */
#pragma weak quitRequestStart

/* ---- the other release (US <-> JP) ------------------------------------------------------------ */

const char* engineOtherRelease(void) {
#if defined(XG_BOTH_RELEASES) && !defined(__ANDROID__)
    return selfExecutable(); /* both releases are parts of this file (launcher/engines.c) */
#else
    return NULL;
#endif
}

int engineReleasePass(void) {
#if defined(XG_BOTH_RELEASES) && !defined(__ANDROID__)
    /* Whoever picked this release on purpose (XG_RELEASE_PICK: a restart into it, the launcher's
     * hand-over) is not passed on: this release's setup then says the disc is not its own. */
    const char* pick = envText("XG_RELEASE_PICK");
    if (pick != NULL && SDL_strcasecmp(pick, THIS_RELEASE) == 0) return 0;
    /* The selected release gives the single diagnostic for a refused PS1 start. */
    if (!carriesPs1State()) fprintf(stderr, "engine: the starting disc is the %s release's\n", OTHER_RELEASE);
    settingsAbandon(); /* the other release's part reads and keeps the settings from here on */
    return 1;
#else
    return 0;
#endif
}

/* Later children inherit the process environment. SDL_getenv reads a separate snapshot. */
static void clearHandoff(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name);
}

void engineTakeReleaseDiscs(void) {
    const char* disc = envTextOf(SDL_getenv("XG_RELEASE_DISC"));
    if (disc == NULL) return;
    /* The starting image marks a complete choice. An empty or absent partner clears any saved one. */
    const char* disc2 = envTextOf(SDL_getenv("XG_RELEASE_DISC2"));
    settingsSet("disc", disc);
    settingsSet("disc2", disc2 ? disc2 : "");
    clearHandoff("XG_RELEASE_DISC");
    clearHandoff("XG_RELEASE_DISC2");
}

/* Check before changing settings or what the quit will start. On Linux the
 * /proc/self/exe fallback for an unlinked file must pass the same check. */
static int canRestart(const char* exe) {
    if (exe == NULL || quitRequestStart == NULL) {
        fprintf(stderr, "engine: cannot restart, %s\n", exe == NULL ? "target not found" : "quit unavailable");
        return 0;
    }
#if EXEC_RESTART
    if (strlen(exe) >= RESTART_PATH_SIZE) { /* quit.c's startAfter needs room for the terminator */
        fprintf(stderr, "engine: cannot restart, executable path too long\n");
        return 0;
    }
    if (!executable(exe)) {
        fprintf(stderr, "engine: cannot restart, %s is not an executable file\n", exe);
        return 0;
    }
#endif
    return 1;
}

int engineRestartRelease(const char* setupFolder) {
    const char* exe = engineOtherRelease();
    if (!canRestart(exe)) return 0;
    settingsSave();
    fprintf(stderr, "engine: the %s release's setup, %s\n", OTHER_RELEASE, exe);
    restartSetup = restartRelease = 1;
    snprintf(restartFolder, sizeof restartFolder, "%s", setupFolder ? setupFolder : "");
    quitRequestStart(exe);
    return 1;
}

int engineRestartSetup(void) {
#ifdef __ANDROID__
    return 0;
#else
    /* As the engine the setting asks for (chosen in the menu for the next start), else as this one. */
    int e = engineSetting() >= 0 && engineExecutable(engineSetting()) != NULL ? engineSetting() : engineThis();
    const char* exe = engineExecutable(e);
    if (!canRestart(exe)) return 0;
    /* An online session given on the command line is over by now, and main takes no other option beside its. */
    if (carryCount > 1 && strcmp(carryArgs[1], "--netplay") == 0) carryCount = 1;
    settingsSave();
    fprintf(stderr, "engine: restarting on the setup screen, %s\n", exe);
    restartSetup = 1;
    restartRelease = 0;
    restartInto = e;
    quitRequestStart(exe);
    return 1;
#endif
}

int engineRestart(int e) {
    const char* exe = engineExecutable(e);
    if (!canRestart(exe)) return 0;
    engineSetSetting(e);
    settingsSave(); /* now: should the quit not come, the choice still holds at the next launch */
    fprintf(stderr, "engine: restarting into the %s engine, %s\n", engineTitle(e), exe);
    restartInto = e;
    quitRequestStart(exe);
    return 1;
}
