/* Quitting (system/quit.c) without a game, a GPU or a thread: the shutdown's
 * order, quitShutdown without the GPU, the start-after handoff and the guard
 * that makes a quitNow made during the shutdown a no-op.
 *
 * quitInit is never called: no signal handler, no watchdog thread
 * (hostThreadCreate is cores.h's inline, reached only from quitInit), no sleep.
 * The shutdown's hooks are weak in quit.c; the strong ones here record each
 * call. The exiting path comes last: quitPoll ends the process with exit(0),
 * and the atexit handler checks what it recorded then, ending in _exit(1) on
 * a mismatch. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "system/system.h"

static int checks;
#include "test/check.h"

static char record[512]; /* "state rewind parcopy ..." in call order */
static int nestedSeen;   /* the quitNow inside gpuShutdown returned with the record unchanged */
static int exiting;      /* the exiting path has begun: the atexit handler checks it */
static const char* log;  /* a file the run writes, as a log or dump of it: its last line is still in its stream */
static int logWhole;     /* what gpuShutdown found in it: 1 all of it, -1 not */

static void note(const char* what) {
    if (record[0] != '\0') strncat(record, " ", sizeof record - strlen(record) - 1);
    strncat(record, what, sizeof record - strlen(record) - 1);
}

/* quit.c's weak hooks, made strong */
void stateWriteQuit(void) { note("state"); }
void rewindShutdown(void) { note("rewind"); }
void parCopyShutdown(void) { note("parcopy"); }
void workersShutdown(void) { note("workers"); }
void updateShutdown(void) { note("update"); }

/* What quit.c calls in the rest of the port */
void gpuShutdown(void) {
    char before[sizeof record];
    note("gpu");
    memcpy(before, record, sizeof record);
    quitNow(); /* during the shutdown: must return at once */
    nestedSeen = strcmp(before, record) == 0 ? 1 : -1;
    /* the file as the watchdog's _exit would leave it, should this step hang */
    char text[32] = "";
    FILE* f = log != NULL ? fopen(log, "r") : NULL;
    if (f != NULL) {
        if (fgets(text, sizeof text, f) == NULL) text[0] = '\0';
        fclose(f);
    }
    logWhole = strcmp(text, "the last line\n") == 0 ? 1 : -1;
}
void rumbleStopAll(void) { note("rumble"); }
int engineStartAfter(const char* exe) {
    char s[256];
    snprintf(s, sizeof s, "start:%s", exe);
    note(s);
    return 1;
}

#define HOOKS "state rewind parcopy workers update"

static void atExit(void) {
    static const char want[] = HOOKS " gpu rumble start:x";
    if (!exiting) return; /* main returned: its own status stands */
    if (strcmp(record, want) != 0) {
        fprintf(stderr, "quittest: exit path recorded \"%s\", want \"%s\"\n", record, want);
        _exit(1);
    }
    if (nestedSeen != 1) {
        fprintf(stderr, "quittest: quitNow inside the shutdown %s\n",
                nestedSeen == 0 ? "never ran" : "ran a hook again");
        _exit(1);
    }
    if (logWhole != 1) {
        fprintf(stderr, "quittest: a file's last line was not written before the GPU's shutdown\n");
        _exit(1);
    }
    remove(log);
    if (!quitRequested()) {
        fprintf(stderr, "quittest: quitRequested() is 0 while quitting\n");
        _exit(1);
    }
    printf("quittest: %d checks passed, and the exit path's record\n", checks);
    fflush(stdout);
}

int main(int argc, char** argv) {
    if (atexit(atExit) != 0) {
        fprintf(stderr, "quittest: atexit failed\n");
        return 1;
    }

    /* 1 (first half): nothing requested yet */
    CHECK(quitRequested() == 0);

    /* 2: quitPoll with nothing requested returns, and runs nothing */
    quitPoll(0);
    CHECK(record[0] == '\0');

    /* 3: main's returns: the five hooks in order, the pads stopped, no GPU, nothing started */
    quitShutdown(0);
    CHECK(strcmp(record, HOOKS " rumble") == 0);
    CHECK(strstr(record, "gpu") == NULL);
    CHECK(strstr(record, "start:") == NULL);
    CHECK(nestedSeen == 0);
    CHECK(quitRequested() == 0); /* quitShutdown is not a quit request */
    record[0] = '\0';

    /* 1 (second half): a request is seen, and stays seen */
    quitRequest();
    CHECK(quitRequested() == 1);
    quitRequest();
    CHECK(quitRequested() == 1);

    /* 4 (with 5 inside gpuShutdown): the start-after handoff at the next safe point; exits 0 */
    quitRequestStart("x");
    CHECK(quitRequested() == 1);
    CHECK(record[0] == '\0'); /* only asked: nothing runs before the poll */
    char path[1024];
    snprintf(path, sizeof path, "%s.log", argc > 0 ? argv[0] : "quittest");
    FILE* f = fopen(path, "w");
    CHECK(f != NULL && fputs("the last line\n", f) >= 0);
    log = path;
    exiting = 1;
    quitPoll(0);
    exiting = 0;
    fprintf(stderr, "quittest: quitPoll returned with a quit requested (record \"%s\")\n", record);
    return 1;
}
