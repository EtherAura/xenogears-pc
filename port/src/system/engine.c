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
 * -jp for the JP builds). POSIX replaces the process (execv: same pid, same
 * standard streams, the harness's timeouts and signals still land); Windows
 * starts the other executable with the same arguments and inherited streams,
 * waits for it and exits with its code.
 *
 * One executable with both engines (port/CMakeLists.txt XG_ENGINE=both, the
 * build that is handed out; XG_ENGINE_BOTH here): each engine is a part of the
 * same file, with this platform layer compiled into each, and the file's own
 * main (port/src/launcher/engines.c) calls one part's entry. It starts with
 * the Original's, whose main returns ENGINE_PASS at once when the setting
 * names the other engine (enginePass, before anything of the game has
 * started), and main then calls the Enhanced's: no second process. A change
 * of engine later (the setup screen, F1 > System > Engine's restart) starts
 * this same file again with XG_ENGINE_PICK=original|enhanced, which main
 * obeys without asking. The engine that runs sets it in its own process too,
 * so what the game starts from there (netplay's child, an update's restart)
 * runs the same engine. Read and set through the C library, not SDL's copy
 * of the environment: main has no SDL.
 *
 * Android (xg-mrj.3.21) has no executables: the app's loader picks the game
 * library of the engine the setting asks for (port/android/loader/xgloader.c:
 * libxenogears-<region>.so or libxenogears-enhanced-<region>.so) and says
 * which engines the app carries (XG_ANDROID_ENGINES) and which one it was
 * asked for (XG_ANDROID_ENGINE_ASKED). A change of engine restarts the app:
 * a new process, whose loader then loads the other library.
 */
#define _POSIX_C_SOURCE 200809L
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
#endif

#include "engine.h"
#include "android.h"
#include "net.h"
#include "settings.h"

#ifndef XG_ENGINE_ENHANCED
#define XG_ENGINE_ENHANCED 0
#endif

static int argcSaved;
static char** argvSaved;
static char note[1024];
static char found[4096];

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

#if defined(XG_ENGINE_BOTH) && !defined(__ANDROID__)
/* This executable's own file: both engines are in it. By its real name where the system has one
 * (Linux: /proc/self/exe's target; started as /proc/self/exe the process would be called "exe"). */
static const char* selfExecutable(void) {
    static char self[4096];
    if (self[0] != '\0') return self;
#if defined(__linux__)
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) {
        self[n] = '\0';
        if (exists(self)) return self;
    }
    self[0] = '\0';
#endif
    if (!netSelfPath(self, sizeof self)) self[0] = '\0';
    return self[0] != '\0' ? self : NULL;
}
#endif

const char* engineExecutable(int e) {
#ifdef __ANDROID__
    /* The engine's game library, when the app carries it. */
    const char* carried = SDL_getenv("XG_ANDROID_ENGINES");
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

void engineInit(int argc, char** argv) {
    argcSaved = argc;
    argvSaved = argv;
}

const char* engineNote(void) {
    return note;
}

/* Start the executable in this process's place, as engine e. Returns only on failure. */
static void handOver(const char* exe, int e) {
    fflush(stdout);
    fflush(stderr);
#ifndef XG_ENGINE_BOTH
    (void)e; /* the executable is the engine */
#endif
#ifdef __ANDROID__
    (void)exe;
    androidRestart(); /* the app again, in a new process: its loader picks the library */
#elif defined(_WIN32)
    const char** args = calloc((size_t)argcSaved + 1, sizeof *args);
    if (args == NULL) return;
    args[0] = exe;
    for (int i = 1; i < argcSaved; i++) args[i] = argvSaved[i];
    SDL_Environment* env = SDL_CreateEnvironment(true);
    SDL_PropertiesID props = SDL_CreateProperties();
    if (env == NULL || props == 0) {
        free(args);
        return;
    }
    SDL_SetEnvironmentVariable(env, "XG_ENGINE_LAUNCHED", "1", true);
#ifdef XG_ENGINE_BOTH
    SDL_SetEnvironmentVariable(env, "XG_ENGINE_PICK", engineName(e), true);
#endif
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
    char** args = calloc((size_t)argcSaved + 1, sizeof *args);
    if (args == NULL) return;
    args[0] = (char*)exe;
    for (int i = 1; i < argcSaved; i++) args[i] = argvSaved[i];
    setenv("XG_ENGINE_LAUNCHED", "1", 1);
#ifdef XG_ENGINE_BOTH
    char picked[32] = "";
    const char* pick = getenv("XG_ENGINE_PICK");
    if (pick != NULL) snprintf(picked, sizeof picked, "%s", pick);
    setenv("XG_ENGINE_PICK", engineName(e), 1);
#endif
    execv(exe, args);
#ifdef XG_ENGINE_BOTH
    if (picked[0] != '\0') setenv("XG_ENGINE_PICK", picked, 1);
    else unsetenv("XG_ENGINE_PICK");
#endif
    unsetenv("XG_ENGINE_LAUNCHED");
    free(args);
#endif
}

int enginePass(void) {
#if defined(XG_ENGINE_BOTH) && !defined(__ANDROID__)
    int want = engineSetting();
    /* Whoever picked this engine on purpose (XG_ENGINE_PICK: a restart into it, a game's child)
     * is not passed on; engineRedirect then says why the setting's engine is not running. */
    const char* pick = getenv("XG_ENGINE_PICK");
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
    return 0;
#else
    const char** args = calloc((size_t)argcSaved + 1, sizeof *args);
    if (args == NULL) return 0;
    args[0] = exe;
    for (int i = 1; i < argcSaved; i++) args[i] = argvSaved[i];
    char pid[32];
#ifdef _WIN32
    snprintf(pid, sizeof pid, "%lu", (unsigned long)GetCurrentProcessId());
#else
    snprintf(pid, sizeof pid, "%ld", (long)getpid());
#endif
    SDL_Environment* env = SDL_CreateEnvironment(true);
    SDL_PropertiesID props = SDL_CreateProperties();
    int ok = 0;
    if (env != NULL && props != 0) {
        SDL_SetEnvironmentVariable(env, "XG_ENGINE_LAUNCHED", "1", true);
        SDL_SetEnvironmentVariable(env, "XG_WAIT_FOR_PID", pid, true);
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void*)args);
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_INHERITED);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
        SDL_Process* proc = SDL_CreateProcessWithProperties(props);
        if (proc != NULL) {
            SDL_DestroyProcess(proc); /* it runs on; this process ends */
            ok = 1;
        }
    }
    if (props != 0) SDL_DestroyProperties(props);
    if (env != NULL) SDL_DestroyEnvironment(env);
    free(args);
    return ok;
#endif
}

void engineWaitForStarter(void) {
    const char* v = getenv("XG_WAIT_FOR_PID");
    if (v == NULL || v[0] == '\0') return;
    long pid = strtol(v, NULL, 10);
#ifdef _WIN32
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)pid);
    if (h != NULL) {
        WaitForSingleObject(h, 15000);
        CloseHandle(h);
    }
    _putenv_s("XG_WAIT_FOR_PID", "");
#else
    for (int i = 0; i < 300 && pid > 1 && (kill((pid_t)pid, 0) == 0 || errno == EPERM); i++) {
        struct timespec ms50 = {0, 50000000};
        nanosleep(&ms50, NULL);
    }
    unsetenv("XG_WAIT_FOR_PID");
#endif
}

void engineRedirect(void) {
    note[0] = '\0';
    int want = engineSetting();
    if (want < 0 || want == engineThis()) return;
#ifdef __ANDROID__
    /* The loader was asked for this engine and loaded the other: a restart would do the same. */
    const char* asked = SDL_getenv("XG_ANDROID_ENGINE_ASKED");
    if (asked != NULL && SDL_strcasecmp(asked, engineName(want)) == 0) {
        snprintf(note, sizeof note, "The %s engine is not part of this app", engineTitle(want));
        fprintf(stderr, "engine: %s; running the %s engine\n", note, engineTitle(engineThis()));
        return;
    }
#endif
    if (SDL_getenv("XG_ENGINE_LAUNCHED") != NULL) {
        snprintf(note, sizeof note, "Started by the %s engine: staying here", engineTitle(engineThis()));
        fprintf(stderr, "engine: %s\n", note);
        return;
    }
    const char* exe = engineExecutable(want);
    if (exe == NULL) {
#ifdef __ANDROID__
        snprintf(note, sizeof note, "The %s engine is not part of this app", engineTitle(want));
#elif defined(XG_ENGINE_BOTH)
        snprintf(note, sizeof note, "This executable's own file was not found: it cannot start again as the %s engine",
                 engineTitle(want));
#else
        snprintf(note, sizeof note, "The %s engine's executable (%s) was not found beside this one",
                 engineTitle(want), want == ENGINE_ENHANCED ? "xenogears-enhanced" : "xenogears");
#endif
        fprintf(stderr, "engine: %s; running the %s engine\n", note, engineTitle(engineThis()));
        return;
    }
    fprintf(stderr, "engine: starting the %s engine, %s\n", engineTitle(want), exe);
    handOver(exe, want);
    snprintf(note, sizeof note, "Could not start %s", exe);
    fprintf(stderr, "engine: %s; running the %s engine\n", note, engineTitle(engineThis()));
}

int engineRestart(int e) {
    const char* exe = engineExecutable(e);
    if (exe == NULL) return 0;
    engineSetSetting(e);
    settingsSave();
    fprintf(stderr, "engine: restarting into the %s engine, %s\n", engineTitle(e), exe);
    handOver(exe, e);
    return 0;
}
