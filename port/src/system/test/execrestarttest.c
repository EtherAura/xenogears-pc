/* Restart on Linux and FreeBSD replaces the running process with execve after its exit handlers finish
 * (system/quit.c and system/engine.c together):
 *   - the parent's waitpid returns only once the second run has ended, with its exit status;
 *   - the process number and standard streams stay the same, with no XG_WAIT_FOR_PID;
 *   - an exit handler registered after engineInit runs and finishes before the second run starts;
 *   - descriptors from 3 up opened in the first run are closed in the second;
 *   - the launch signal mask and CPU affinity mask are restored, ignored signals stay ignored, and SIGINT
 *     reaches the restarted process;
 *   - crashlog/runlog rotates the log for a same-PID restart without treating it as a crash or the same run;
 *   - a stuck exit handler still hands over to the second run via the quit watchdog;
 *   - a failed execve logs on standard error and ends normally with status 0. */
#if !(defined(__linux__) && !defined(__ANDROID__)) && !defined(__FreeBSD__)
#include <stdio.h>
int main(void) {
    puts("execrestarttest: Linux and FreeBSD only");
    return 0;
}
#else
#if defined(__linux__)
#define _GNU_SOURCE 1
#include <sched.h>
#include <sys/prctl.h>
#endif
#include <SDL3/SDL.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "system/cores.h"
#include "system/crashlog.h"
#include "system/engine.h"
#include "system/settings.h"
#include "system/system.h"

/* Stubs for quit.c: no GPU or rumble in this test. */
void gpuShutdown(void) {}
void rumbleStopAll(void) {}

static int checks, failures;
static const char* running = "execrestarttest";
#define CHECK_CONTEXT fprintf(stderr, "%s: ", running)
#include "test/check.h"

static char lateFilePath[1024];

static void writeLateFile(void) {
    if (lateFilePath[0] == '\0') return;
    /* Pause briefly so a second process spawned before exit handlers finish would race past this write. */
    struct timespec ms50 = {0, 50000000};
    nanosleep(&ms50, NULL);
    char tmp[1088];
    snprintf(tmp, sizeof tmp, "%s.tmp", lateFilePath);
    FILE* f = fopen(tmp, "wb");
    if (f == NULL) return;
    fputs("late-handler-ok\n", f);
    if (fclose(f) == 0) (void)rename(tmp, lateFilePath);
}

static void hangAtExit(void) {
    for (;;) pause();
}

static int fileContains(const char* path, const char* needle) {
    size_t n = 0;
    char* text = SDL_LoadFile(path, &n);
    int found = text != NULL && strstr(text, needle) != NULL;
    SDL_free(text);
    return found;
}

static int fileExists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0;
}

#if defined(__linux__)
static void formatCpuMask(const cpu_set_t* set, char* out, size_t size) {
    size_t len = 0;
    out[0] = '\0';
    for (int cpu = 0; cpu < CPU_SETSIZE && len + 12 < size; cpu++) {
        if (!CPU_ISSET(cpu, set)) continue;
        len += (size_t)snprintf(out + len, size - len, "%s%d", len ? "," : "", cpu);
    }
}
#endif

static int secondRun(const char* mode, const char* dir) {
    alarm(15);
    char path[1100];
    int ok = 1;

    /* (c) Late atexit handler must have run before the second run started (not for watchdog, where it hung). */
    if (strcmp(mode, "basic") == 0) {
        snprintf(path, sizeof path, "%s/atexit.txt", dir);
        if (!fileContains(path, "late-handler-ok\n")) {
            fprintf(stderr, "second(%s): late atexit file missing or wrong\n", mode);
            ok = 0;
        }
    }

    /* (d) Extra descriptor >= 3 opened without O_CLOEXEC in first run must be closed now. */
    const char* fdStr = getenv("EXECRESTARTTEST_FD");
    if (fdStr != NULL && fdStr[0] != '\0') {
        int fd = atoi(fdStr);
        errno = 0;
        if (fd < 3 || fcntl(fd, F_GETFD) != -1 || errno != EBADF) {
            fprintf(stderr, "second(%s): descriptor %d stayed open across restart\n", mode, fd);
            ok = 0;
        }
    }

    /* No XG_WAIT_FOR_PID, no stale XG_RUN_LOG_PASS; carry/pick variables intact. */
    if (getenv("XG_WAIT_FOR_PID") != NULL) {
        fprintf(stderr, "second(%s): XG_WAIT_FOR_PID is set (%s)\n", mode, getenv("XG_WAIT_FOR_PID"));
        ok = 0;
    }
    if (getenv("XG_RUN_LOG_PASS") != NULL) {
        fprintf(stderr, "second(%s): XG_RUN_LOG_PASS leaked across restart (%s)\n", mode, getenv("XG_RUN_LOG_PASS"));
        ok = 0;
    }
    const char* pick = getenv("XG_ENGINE_PICK");
    if (pick == NULL || strcmp(pick, "enhanced") != 0) {
        fprintf(stderr, "second(%s): XG_ENGINE_PICK=%s, expected enhanced\n", mode, pick ? pick : "(unset)");
        ok = 0;
    }

    /* (e) Launch signal mask restored: SIGUSR1 blocked, SIGUSR2 and SIGINT unblocked. */
    sigset_t nowMask;
    if (pthread_sigmask(SIG_SETMASK, NULL, &nowMask) != 0 || !sigismember(&nowMask, SIGUSR1) ||
        sigismember(&nowMask, SIGUSR2) || sigismember(&nowMask, SIGINT)) {
        fprintf(stderr, "second(%s): signal mask not restored (USR1=%d USR2=%d INT=%d)\n", mode,
                sigismember(&nowMask, SIGUSR1), sigismember(&nowMask, SIGUSR2), sigismember(&nowMask, SIGINT));
        ok = 0;
    }

    /* Ignored signals stay ignored; caught signals reset to default. */
    struct sigaction sa;
    if (sigaction(SIGPIPE, NULL, &sa) != 0 || sa.sa_handler != SIG_IGN) {
        fprintf(stderr, "second(%s): SIGPIPE is no longer SIG_IGN\n", mode);
        ok = 0;
    }
    if (sigaction(SIGINT, NULL, &sa) != 0 || sa.sa_handler != SIG_DFL) {
        fprintf(stderr, "second(%s): SIGINT is not SIG_DFL after exec\n", mode);
        ok = 0;
    }

#if defined(__linux__)
    /* A timer change by a library in the old run must not carry over. */
    if (getenv("EXECRESTARTTEST_SLACK") && prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0) != 123456) {
        fprintf(stderr, "second(%s): launch timer slack was not restored\n", mode);
        ok = 0;
    }
    /* (e) CPU affinity mask matches the launch mask. */
    const char* wantCpu = getenv("EXECRESTARTTEST_CPUS");
    if (wantCpu != NULL && wantCpu[0] != '\0') {
        cpu_set_t nowCpu;
        char gotCpu[512];
        if (sched_getaffinity(0, sizeof nowCpu, &nowCpu) != 0) {
            fprintf(stderr, "second(%s): sched_getaffinity failed\n", mode);
            ok = 0;
        } else {
            formatCpuMask(&nowCpu, gotCpu, sizeof gotCpu);
            if (strcmp(gotCpu, wantCpu) != 0) {
                fprintf(stderr, "second(%s): CPU mask '%s', expected '%s'\n", mode, gotCpu, wantCpu);
                ok = 0;
            }
        }
    }
#endif

    /* Same-PID log rotation: previous-run.log has the first run, last-run.log is a fresh run, no crash. */
    if (strcmp(mode, "basic") == 0) {
        crashLogStart(dir, "", "second run");
        if (crashLogLastCrashed()) {
            fprintf(stderr, "second(%s): same-PID restart falsely flagged as crash\n", mode);
            ok = 0;
        }
        snprintf(path, sizeof path, "%s/previous-run.log", dir);
        if (!fileContains(path, "first-run-marker\n")) {
            fprintf(stderr, "second(%s): previous-run.log missing first run's output\n", mode);
            ok = 0;
        }
        snprintf(path, sizeof path, "%s/last-run.log", dir);
        if (!fileContains(path, "xenogears: second run\n") || fileContains(path, "first-run-marker\n")) {
            fprintf(stderr, "second(%s): last-run.log was not opened anew for second run\n", mode);
            ok = 0;
        }
        snprintf(path, sizeof path, "%s/last-crash.log", dir);
        if (fileExists(path)) {
            fprintf(stderr, "second(%s): last-crash.log should not exist\n", mode);
            ok = 0;
        }
    }

    if (!ok) return 50;

    printf("READY %ld\n", (long)getpid());
    fflush(stdout);

    if (strcmp(mode, "basic") == 0 || strcmp(mode, "sigint") == 0) {
        /* Wait for parent to either close stdin (basic) or send SIGINT (sigint). */
        char ch;
        while (read(0, &ch, 1) > 0) {}
        return 42;
    }
    return 43;
}

static int firstRun(int argc, char** argv, const char* mode, const char* dir) {
    alarm(20);
    char ini[1100];
    snprintf(ini, sizeof ini, "%s/settings.ini", dir);
    setenv("XG_SETTINGS", ini, 1);
    setenv("EXECRESTARTTEST_MODE", mode, 1);
    setenv("EXECRESTARTTEST_DIR", dir, 1);
    unsetenv("XG_ENGINE");
    unsetenv("XG_ENGINE_LAUNCHED");
    unsetenv("XG_ENGINE_PICK");
    unsetenv("XG_RELEASE_PICK");
    setenv("XG_WAIT_FOR_PID", "99999", 1);

    /* Establish known launch signal mask, default SIGINT (a background shell may ignore it),
     * and ignored SIGPIPE BEFORE engineInit. */
    sigset_t launchMask;
    sigemptyset(&launchMask);
    sigaddset(&launchMask, SIGUSR1);
    if (pthread_sigmask(SIG_SETMASK, &launchMask, NULL) != 0) _exit(60);
    if (signal(SIGINT, SIG_DFL) == SIG_ERR) _exit(61);
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) _exit(61);

#if defined(__linux__)
    if (prctl(PR_SET_TIMERSLACK, 123456UL, 0, 0, 0) == 0) setenv("EXECRESTARTTEST_SLACK", "1", 1);
    cpu_set_t launchCpu;
    if (sched_getaffinity(0, sizeof launchCpu, &launchCpu) == 0) {
        char buf[512];
        formatCpuMask(&launchCpu, buf, sizeof buf);
        setenv("EXECRESTARTTEST_CPUS", buf, 1);
    }
#endif

    engineInit(argc, argv);

    if (strcmp(mode, "basic") == 0) {
        crashLogStart(dir, "", "first run");
        fprintf(stderr, "first-run-marker\n");
    }

    /* Open a plain descriptor >= 3 without O_CLOEXEC. */
    int extraFd = open("/dev/null", O_RDONLY);
    if (extraFd < 3 || (fcntl(extraFd, F_GETFD) & FD_CLOEXEC) != 0) _exit(62);
    char fdBuf[32];
    snprintf(fdBuf, sizeof fdBuf, "%d", extraFd);
    setenv("EXECRESTARTTEST_FD", fdBuf, 1);

    /* Register a late atexit handler (after engineInit). */
    snprintf(lateFilePath, sizeof lateFilePath, "%s/atexit.txt", dir);
    if (strcmp(mode, "watchdog") == 0) {
        if (atexit(hangAtExit) != 0) _exit(63);
    } else {
        if (atexit(writeLateFile) != 0) _exit(64);
    }

    if (strcmp(mode, "sigint") == 0 || strcmp(mode, "watchdog") == 0) {
        quitInit();
    }

#if defined(__linux__)
    if (getenv("EXECRESTARTTEST_SLACK")) (void)prctl(PR_SET_TIMERSLACK, 54321UL, 0, 0, 0);
#endif
    /* Flip the signal mask away from the launch mask after engineInit. */
    sigset_t dirtyMask;
    sigemptyset(&dirtyMask);
    sigaddset(&dirtyMask, SIGUSR2);
    sigaddset(&dirtyMask, SIGINT);
    if (pthread_sigmask(SIG_SETMASK, &dirtyMask, NULL) != 0) _exit(65);

    /* Leave a stale XG_RUN_LOG_PASS equal to our PID to ensure restart clears it. */
    char pidBuf[32];
    snprintf(pidBuf, sizeof pidBuf, "%ld", (long)getpid());
    setenv("XG_RUN_LOG_PASS", pidBuf, 1);

    if (strcmp(mode, "execfail") == 0) {
        char missing[1100];
        snprintf(missing, sizeof missing, "%s/no-such-xenogears", dir);
        quitAndStart(missing);
        _exit(66);
    }

    if (!engineRestart(ENGINE_ENHANCED)) _exit(67);
    quitPoll(0);
    _exit(68);
}

static int readLineTimeout(int fd, char* buf, size_t size, int timeoutMs) {
    size_t n = 0;
    uint64_t deadline = SDL_GetTicks() + (uint64_t)timeoutMs;
    while (n + 1 < size) {
        uint64_t now = SDL_GetTicks();
        if (now >= deadline) break;
        struct pollfd p = {fd, POLLIN, 0};
        int r = poll(&p, 1, (int)(deadline - now));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        ssize_t k = read(fd, buf + n, 1);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        if (buf[n] == '\n') {
            buf[n + 1] = '\0';
            return 1;
        }
        n++;
    }
    buf[n] = '\0';
    return 0;
}

static void drainFd(int fd, char* out, size_t size, int timeoutMs) {
    size_t n = 0;
    uint64_t deadline = SDL_GetTicks() + (uint64_t)timeoutMs;
    while (n + 1 < size) {
        uint64_t now = SDL_GetTicks();
        if (now >= deadline) break;
        struct pollfd p = {fd, POLLIN, 0};
        int r = poll(&p, 1, (int)(deadline - now));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        ssize_t k = read(fd, out + n, size - 1 - n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        n += (size_t)k;
    }
    out[n] = '\0';
}

static int runCase(const char* self, const char* baseDir, const char* mode) {
    running = mode;
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/%s", baseDir, mode);
    CHECK(mkdir(dir, 0700) == 0);

    int inPipe[2], outPipe[2], errPipe[2];
    CHECK(pipe(inPipe) == 0 && pipe(outPipe) == 0 && pipe(errPipe) == 0);

    fflush(NULL);
    pid_t child = fork();
    CHECK(child >= 0);
    if (child == 0) {
        close(inPipe[1]);
        close(outPipe[0]);
        close(errPipe[0]);
        dup2(inPipe[0], 0);
        dup2(outPipe[1], 1);
        dup2(errPipe[1], 2);
        if (inPipe[0] > 2) close(inPipe[0]);
        if (outPipe[1] > 2) close(outPipe[1]);
        if (errPipe[1] > 2) close(errPipe[1]);
        execl(self, self, "--first", mode, dir, (char*)NULL);
        _exit(127);
    }

    close(inPipe[0]);
    close(outPipe[1]);
    close(errPipe[1]);

    int before = failures;
    char outLine[256] = "";
    char errText[8192] = "";
    int status = 0;

    if (strcmp(mode, "execfail") == 0) {
        close(inPipe[1]);
        inPipe[1] = -1;
        drainFd(errPipe[0], errText, sizeof errText, 5000);
        pid_t w;
        do {
            w = waitpid(child, &status, 0);
        } while (w < 0 && errno == EINTR);
        EXPECT(w == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
        EXPECTF(strstr(errText, "xenogears: could not start ") != NULL, "stderr: %s", errText);
        char late[1100];
        snprintf(late, sizeof late, "%s/atexit.txt", dir);
        EXPECT(fileContains(late, "late-handler-ok\n"));
    } else {
        int waitMs = strcmp(mode, "watchdog") == 0 ? 10000 : 5000;
        int gotReady = readLineTimeout(outPipe[0], outLine, sizeof outLine, waitMs);
        long pid2 = -1;
        EXPECTF(gotReady && sscanf(outLine, "READY %ld", &pid2) == 1, "line='%s'", outLine);
        /* (b) Same process number. */
        EXPECTF(pid2 == (long)child, "pid2=%ld child=%ld", pid2, (long)child);

        if (strcmp(mode, "basic") == 0) {
            /* (a) While second run still waits on stdin, waitpid must say child is still alive. */
            int probe = 0;
            pid_t early = waitpid(child, &probe, WNOHANG);
            EXPECTF(early == 0, "waitpid returned early: %ld (status %d)", (long)early, probe);
            close(inPipe[1]);
            inPipe[1] = -1;
        } else if (strcmp(mode, "sigint") == 0) {
            int probe = 0;
            pid_t early = waitpid(child, &probe, WNOHANG);
            EXPECT(early == 0);
            if (early == 0) EXPECT(kill(child, SIGINT) == 0);
            close(inPipe[1]);
            inPipe[1] = -1;
        } else {
            close(inPipe[1]);
            inPipe[1] = -1;
        }

        drainFd(errPipe[0], errText, sizeof errText, 5000);
        pid_t w;
        do {
            w = waitpid(child, &status, 0);
        } while (w < 0 && errno == EINTR);
        if (strcmp(mode, "sigint") == 0) {
            EXPECTF(w == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGINT, "status=0x%x", status);
        } else {
            int wantCode = strcmp(mode, "watchdog") == 0 ? 43 : 42;
            EXPECTF(w == child && WIFEXITED(status) && WEXITSTATUS(status) == wantCode, "status=0x%x want=%d",
                    status, wantCode);
        }
    }

    if (failures > before && errText[0] != '\0') {
        fprintf(stderr, "---- %s stderr:\n%s----\n", mode, errText);
    }
    if (inPipe[1] >= 0) close(inPipe[1]);
    close(outPipe[0]);
    close(errPipe[0]);
    return 0;
}

static void removeTree(const char* dir) {
    int n = 0;
    char** items = SDL_GlobDirectory(dir, NULL, 0, &n);
    for (int i = 0; items != NULL && i < n; i++) {
        char path[1200];
        snprintf(path, sizeof path, "%s/%s", dir, items[i]);
        SDL_RemovePath(path);
    }
    SDL_free(items);
    SDL_RemovePath(dir);
}

int main(int argc, char** argv) {
    const char* mode = getenv("EXECRESTARTTEST_MODE");
    const char* dir = getenv("EXECRESTARTTEST_DIR");
    if (mode != NULL && dir != NULL && getenv("XG_ENGINE_LAUNCHED") != NULL) {
        return secondRun(mode, dir);
    }
    if (argc == 4 && strcmp(argv[1], "--first") == 0) {
        return firstRun(argc, argv, argv[2], argv[3]);
    }
    CHECK(argc == 1);
    char baseDir[] = "execrestarttest-XXXXXX";
    CHECK(mkdtemp(baseDir) != NULL);

    static const char* const modes[] = {"basic", "sigint", "watchdog", "execfail"};
    for (size_t i = 0; i < SDL_arraysize(modes); i++) {
        CHECK(runCase(argv[0], baseDir, modes[i]) == 0);
    }

    for (size_t i = 0; i < SDL_arraysize(modes); i++) {
        char sub[1024];
        snprintf(sub, sizeof sub, "%s/%s", baseDir, modes[i]);
        removeTree(sub);
    }
    rmdir(baseDir);

    printf("execrestarttest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
#endif
