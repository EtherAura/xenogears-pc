/* What a restart starts (system/engine.c, included whole as the file with both engines and both releases builds it):
 * the arguments and the variables of the new process, for a change of engine, the setup screen again, the other
 * release's setup screen and an update. Each is really started: this test once more, which writes down what it was
 * given and ends. */
#if defined(PLATFORM_PC) && defined(__linux__) && !defined(__ANDROID__)
#define _GNU_SOURCE 1
#include <errno.h>
#include <sched.h>
#include <unistd.h>

/* Exercise coresPlace with a simulated calling thread, independent of the host's CPUs. */
static cpu_set_t currentMask, spawnMask;
static int setAffinity(pid_t thread, size_t size, const cpu_set_t* mask) {
    if (thread != 0 || size != sizeof currentMask) return -1;
    currentMask = *mask;
    return 0;
}
#define sched_setaffinity setAffinity
#include "../cores.c"
#undef sched_setaffinity
#undef _POSIX_C_SOURCE /* engine.c sets its own after the GNU CPU macros above */

/* Record what the replacement process inherits at execve, even when simulating a failed execve. */
static int failExec;
static int fakeExecve(const char* path, char* const argv[], char* const envp[]) {
    spawnMask = currentMask;
    if (failExec) {
        errno = EACCES;
        return -1;
    }
    return execve(path, argv, envp);
}
#define execve fakeExecve
#endif
#include "../engine.c"
#undef execve
#if EXEC_RESTART
#include <sys/wait.h>
#endif

#if defined(PLATFORM_PC) && defined(__linux__) && !defined(__ANDROID__)
/* Only this test can ask for another restart after a failed execve. */
static void clearFailedExec(void) {
    for (size_t i = 0; execArgs[i]; i++) free(execArgs[i]);
    free(execArgs);
    SDL_free(execEnv);
    atomic_store(&execState, EXEC_IDLE);
}
#endif

static int checks, failures;
#include "test/check.h"

static char* self;       /* this file, as it was started */
static char asked[4096]; /* the file the quit was asked to start */

/* What engine.c takes from the rest of the port. */
void quitRequestStart(const char* exe) {
    snprintf(asked, sizeof asked, "%s", exe);
}
int netSelfPath(char* out, int size) {
    snprintf(out, (size_t)size, "%s", self);
    return 1;
}

static void setVariable(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value); /* an empty value removes it */
#else
    if (value[0] != '\0') setenv(name, value, 1);
    else unsetenv(name);
#endif
}

/* Where a process started from this file writes what it was given. */
static const char* noteOf(const char* exe) {
    static char path[4200];
    snprintf(path, sizeof path, "%s.note", exe);
    return path;
}

/* The process started: its arguments between bars, then the variables a hand-over sets. */
static int writeNote(int argc, char** argv) {
    char whole[4200];
    snprintf(whole, sizeof whole, "%s.part", argv[0]);
    FILE* f = fopen(whole, "wb");
    if (f == NULL) return 1;
    for (int i = 1; i < argc; i++) fprintf(f, "%s|", argv[i]);
    static const char* const names[] = {"XG_ENGINE_PICK", "XG_RELEASE_PICK", "XG_SETUP_FOLDER", "XG_WAIT_FOR_PID"};
    for (int i = 0; i < 4; i++) {
        const char* value = getenv(names[i]);
        fprintf(f, " %s", value != NULL ? value : "-");
    }
    return fclose(f) != 0 || rename(whole, noteOf(argv[0])) != 0;
}

/* A launch with these arguments, as main hands them over. */
static void launch(char** argv) {
    free(launchArgs);
    launchArgs = carryArgs = NULL;
    launchCount = carryCount = carryDisc = restartSetup = restartRelease = 0;
    restartInto = -1;
    restartFolder[0] = asked[0] = '\0';
    int argc = 0;
    while (argv[argc] != NULL) argc++;
    engineInit(argc, argv);
}

/* The end of its quit: what the process it starts was given, less the wait field at its end
 * (on Windows/macOS, this process's PID; on Linux/FreeBSD, unset "-"). */
static const char* next(const char* exe) {
    static char text[8192];
    remove(noteOf(exe));
#if EXEC_RESTART
    fflush(NULL);
    pid_t child = fork();
    if (child < 0) return "fork failed";
    if (child == 0) {
        if (!engineStartAfter(exe)) _exit(2);
        exit(0);
    }
    int status = 0;
    pid_t w;
    do {
        w = waitpid(child, &status, 0);
    } while (w < 0 && errno == EINTR);
    if (w != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return WIFEXITED(status) && WEXITSTATUS(status) == 2 ? "nothing started" : "execve child failed";
    }
    FILE* f = fopen(noteOf(exe), "rb");
    if (f == NULL) return "the process started wrote nothing";
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    remove(noteOf(exe));
    text[n] = '\0';
    static const char noWait[] = " -";
    size_t end = sizeof noWait - 1;
    if (n < end || strcmp(text + n - end, noWait) != 0) return "XG_WAIT_FOR_PID should be unset";
    text[n - end] = '\0';
    return text;
#else
    char waits[32];
#ifdef _WIN32
    snprintf(waits, sizeof waits, " %lu", (unsigned long)GetCurrentProcessId());
#else
    snprintf(waits, sizeof waits, " %ld", (long)getpid());
#endif
    if (!engineStartAfter(exe)) return "nothing started";
    for (int i = 0; i < 6000; i++) { /* a minute: a loaded machine starts it late */
        FILE* f = fopen(noteOf(exe), "rb");
        if (f != NULL) {
            size_t n = fread(text, 1, sizeof text - 1, f);
            fclose(f);
            remove(noteOf(exe));
            text[n] = '\0';
            size_t end = strlen(waits);
            if (n < end || strcmp(text + n - end, waits) != 0) return "it waits for another process";
            text[n - end] = '\0';
            return text;
        }
        SDL_Delay(10);
    }
    return "the process started wrote nothing";
#endif
}

#define GIVEN(exe, expected)                                                                                           \
    do {                                                                                                               \
        const char* was = next(exe);                                                                                   \
        EXPECTF(strcmp(was, expected) == 0, "%s; not %s", was, expected);                                              \
    } while (0)
#define ARGS(...) ((char*[]){(char*)"xenogears", __VA_ARGS__, NULL})

int main(int argc, char** argv) {
#if EXEC_RESTART
    if (getenv("ENGINERESTARTTEST_CHILD") != NULL && getenv("XG_ENGINE_LAUNCHED") != NULL) {
        return writeNote(argc, argv); /* one of those started below */
    }
    setVariable("ENGINERESTARTTEST_CHILD", "1");
    setVariable("XG_ENGINE_LAUNCHED", "");
#else
    if (getenv("XG_WAIT_FOR_PID") != NULL) return writeNote(argc, argv); /* one of those started below */
#endif
    setVariable("XG_SETTINGS", "none");
    self = argv[0];
    setVariable("XG_RELEASE_PICK", "");
    setVariable("XG_SETUP_FOLDER", "");
    setVariable("XG_ENGINE_PICK", "original"); /* as enginePass leaves it in the process of this engine */

    /* The setup screen again: --setup, then what this start had been given, less what acts once. */
    launch((char*[]){(char*)"xenogears", NULL});
    CHECK(engineRestartSetup() == 1);
    GIVEN(asked, "--setup| original - -");
    launch(ARGS("--setup", "--menu", "--extras", "--state", "a.state", "My Disc.cue"));
    CHECK(engineRestartSetup() == 1);
    GIVEN(asked, "--setup|--extras|--state|a.state|My Disc.cue| original - -");
    /* An online session's options stay behind: it is over, and main takes no other option beside them. */
    launch(ARGS("--netplay", "host", "My Disc.cue"));
    CHECK(engineRestartSetup() == 1);
    GIVEN(asked, "--setup| original - -");
    /* Not on the folder a release's setup had handed this process, and as the engine chosen for the next start. */
    setVariable("XG_SETUP_FOLDER", "/before");
    engineSetSetting(ENGINE_ENHANCED);
    launch(ARGS("My Disc.cue"));
    CHECK(engineRestartSetup() == 1);
    GIVEN(asked, "--setup|My Disc.cue| enhanced - -");
    engineSetSetting(ENGINE_ORIGINAL);
    setVariable("XG_SETUP_FOLDER", "");

    /* The process that starts there opens no setup screen after this one. */
    launch(ARGS("--setup", "My Disc.cue"));
    CHECK(engineRestart(ENGINE_ENHANCED) == 1);
    GIVEN(asked, "My Disc.cue| enhanced - -");
    /* Its setup screen saved the discs: the one on its command line no longer starts. */
    launch(ARGS("--setup", "--state", "a.state", "My Disc.cue"));
    engineForgetDisc();
    CHECK(engineRestart(ENGINE_ENHANCED) == 1);
    GIVEN(asked, "--state|a.state| enhanced - -");
    launch(ARGS("--ps1-state", "My Room.state", "My Disc.cue"));
    CHECK(engineRestart(ENGINE_ENHANCED) == 1);
    GIVEN(asked, "--ps1-state|My Room.state|My Disc.cue| enhanced - -");
    launch(ARGS("--setup", "--ps1-state", "My Room.state", "My Disc.cue"));
    engineForgetDisc();
    GIVEN(self, "--ps1-state|My Room.state| original - -");
    launch(ARGS("--ps1-state", "My Room.state"));
    engineForgetDisc();
    GIVEN(self, "--ps1-state|My Room.state| original - -");
    launch(ARGS("--setup"));
    engineForgetDisc();
    GIVEN(self, " original - -");
    /* (netplay's options end with the disc both players agreed on) */
    launch(ARGS("--netplay", "host", "My Disc.cue"));
    engineForgetDisc();
    GIVEN(self, "--netplay|host|My Disc.cue| original - -");

    /* The other release's setup screen: --setup alone, on the folder searched. */
    launch(ARGS("--extras", "My Disc.cue"));
    CHECK(engineRestartRelease("/discs") == 1);
    GIVEN(asked, "--setup| original " OTHER_RELEASE " /discs");
    launch(ARGS("--ps1-state", "My Room.state", "My Disc.cue"));
    CHECK(engineRestartRelease("/discs") == 1);
    GIVEN(asked, "--setup|--ps1-state|My Room.state| original " OTHER_RELEASE " /discs");

    /* An update's start. */
    launch(ARGS("--menu", "--extras", "My Disc.cue"));
    GIVEN(self, "--extras|My Disc.cue| original - -");

#if defined(PLATFORM_PC) && defined(__linux__) && !defined(__ANDROID__)
    /* The pin and the launch mask both include CPUs above 63. */
    cpu_set_t game, restricted, original;
    CPU_ZERO(&game);
    CPU_SET(2, &game);
    CPU_SET(67, &game);
    CPU_ZERO(&restricted);
    CPU_SET(9, &restricted);
    CPU_SET(73, &restricted);
    CPU_OR(&original, &game, &restricted);
    startMask = original;
    currentMask = fastMask = game;
    pinnedToFast = 1;
    launch(ARGS("My Disc.cue"));
    CHECK(engineRestart(ENGINE_ENHANCED) == 1);
    EXPECT(CPU_EQUAL(&currentMask, &game));
    GIVEN(asked, "My Disc.cue| enhanced - -");
    EXPECT(CPU_EQUAL(&currentMask, &game));

    failExec = 1;
    CPU_ZERO(&spawnMask);
    EXPECT(engineStartAfter(asked) == 1);
    EXPECT(CPU_EQUAL(&currentMask, &game));
    execAtExit();
    EXPECT(CPU_EQUAL(&spawnMask, &original));
    EXPECT(CPU_EQUAL(&currentMask, &game));
    clearFailedExec();

    /* With no game pin, leave the launcher's own restriction alone. */
    failExec = 0;
    pinnedToFast = 0;
    currentMask = restricted;
    GIVEN(asked, "My Disc.cue| enhanced - -");
    failExec = 1;
    CPU_ZERO(&spawnMask);
    EXPECT(engineStartAfter(asked) == 1);
    execAtExit();
    EXPECT(CPU_EQUAL(&spawnMask, &restricted));
    EXPECT(CPU_EQUAL(&currentMask, &restricted));
    clearFailedExec();
#endif

    if (failures == 0) printf("enginerestarttest: %d checks passed\n", checks);
    return failures != 0;
}
