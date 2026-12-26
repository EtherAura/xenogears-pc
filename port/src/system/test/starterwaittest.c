/* A launcher controls the starter and reaps it independently of the new game's wait. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>

#if !defined(__linux__) || defined(__ANDROID__)
int main(void) {
    puts("starterwaittest: Linux only");
    return 0;
}
#else
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "system/engine.h"

static int checks, failures;
static const char* running;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", running)
#include "test/check.h"

enum { EXITED, LIVE, WORKER };
static int release[2], written[2];

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* In the worker case require the leader to be a zombie before starting the wait.
 * The waiter's only blocking operation is engineWaitForStarter itself. */
static int awaitState(pid_t pid, char wanted) {
    char path[64], line[128];
    snprintf(path, sizeof path, "/proc/%ld/status", (long)pid);
    double deadline = now() + 5;
    do {
        FILE* f = fopen(path, "r");
        if (!f) return 0;
        char state = 0;
        while (fgets(line, sizeof line, f))
            if (sscanf(line, "State: %c", &state) == 1) break;
        fclose(f);
        if (state == wanted) return 1;
        if (!state || state == 'Z') return 0;
        nanosleep(&(struct timespec){0, 1000000}, NULL);
    } while (now() < deadline);
    return 0;
}

static void* lastWrite(void* unused) {
    (void)unused;
    char byte;
    if (read(release[0], &byte, 1) != 0) _exit(2);
    _exit(write(written[1], "W", 1) == 1 ? 0 : 3);
}

static void start(int which) {
    alarm(10);
    close(release[1]);
    close(written[0]);
    if (which == EXITED) _exit(0);
    if (which == WORKER) {
        pthread_t worker;
        if (pthread_create(&worker, NULL, lastWrite, NULL)) _exit(4);
        pthread_exit(NULL);
    }
    lastWrite(NULL);
}

static int waitFor(pid_t starter, int which) {
    alarm(30);
    close(release[1]);
    char pid[32];
    snprintf(pid, sizeof pid, "%ld", (long)starter);
    CHECK(setenv("XG_WAIT_FOR_PID", pid, 1) == 0);
    double before = now();
    engineWaitForStarter();
    if (which == EXITED) {
        double seconds = now() - before;
        EXPECTF(seconds < 1, "waited %.3f seconds for an unreaped child", seconds);
    } else {
        /* Nonblocking so a write made after the wait cannot rescue an early return. */
        char byte;
        EXPECT(read(written[0], &byte, 1) == 1 && byte == 'W');
    }
    EXPECT(getenv("XG_WAIT_FOR_PID") == NULL);
    return failures != 0;
}

static int reap(pid_t pid) {
    int status;
    pid_t result;
    do {
        result = waitpid(pid, &status, 0);
    } while (result < 0 && errno == EINTR);
    return result == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static int run(int which, const char* name) {
    running = name;
    CHECK(pipe(release) == 0 && pipe(written) == 0);
    CHECK(fcntl(written[0], F_SETFL, O_NONBLOCK) == 0);
    pid_t starter = fork();
    if (starter == 0) start(which);
    CHECK(starter > 0);
    close(release[0]);
    close(written[1]);
    if (which == EXITED) {
        siginfo_t info;
        EXPECT(waitid(P_PID, starter, &info, WEXITED | WNOWAIT) == 0 && info.si_code == CLD_EXITED);
    } else if (which == WORKER) {
        EXPECT(awaitState(starter, 'Z'));
    }

    pid_t waiter = fork();
    if (waiter == 0) _exit(waitFor(starter, which));
    close(written[0]);
    if (which != EXITED) EXPECT(waiter > 0 && awaitState(waiter, 'S'));
    close(release[1]); /* EOF lets the starter finish its write. */
    if (which != EXITED) EXPECT(reap(starter));
    EXPECT(waiter > 0 && reap(waiter));
    if (which == EXITED) EXPECT(reap(starter));
    return failures != 0;
}

int main(void) {
    running = "starterwaittest";
    CHECK(signal(SIGCHLD, SIG_DFL) != SIG_ERR);
    CHECK(run(EXITED, "unreaped") == 0);
    CHECK(run(LIVE, "live") == 0);
    CHECK(run(WORKER, "worker") == 0);
    puts("starterwaittest: 3 cases passed");
    return 0;
}
#endif
