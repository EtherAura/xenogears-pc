/* Quitting (system/quit.c) without a game, a GPU or a thread: the shutdown's
 * order, quitShutdown without the GPU, the start-after handoff, the guard
 * that makes a quitNow made during the shutdown a no-op, and when the
 * watchdog ends a quit.
 *
 * quitInit is never called: no signal handler, no watchdog thread
 * (hostThreadCreate is cores.h's inline, reached only from quitInit). Only
 * the dummy windows case waits for quitPoll's pump interval.
 * The shutdown's hooks are weak in quit.c; the strong ones here record each
 * call. The exiting path comes last: quitPoll ends the process with exit(0),
 * and the atexit handler checks what it recorded then, ending in _exit(1) on
 * a mismatch.
 *
 * The watchdog's cases (cases[]) come first, each in a process of its own (this
 * test with the case's number), since most end their process. Time there is a
 * number the hooks add to, and the watchdog's rule (quitStuckStep) is asked at
 * every poll its loop would have made meanwhile. A case ends in verdict()
 * alone, with a status nothing else gives: a process that ended any other way,
 * exit(0) included, has failed. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "system/system.h"
#include "test/env.h"

static int checks, failures;
#include "test/check.h"

static char record[512]; /* "state rewind parcopy ..." in call order */
static int nestedSeen;   /* the quitNow inside gpuShutdown returned with the record unchanged */
static int writing;
int cardSaveActive(void) { return writing; }
static int exiting;      /* the exiting path has begun: the atexit handler checks it */
static const char* log;  /* a file the run writes, as a log or dump of it: its last line is still in its stream */
static int logWhole;     /* what gpuShutdown found in it: 1 all of it, -1 not */

static void note(const char* what) {
    if (record[0] != '\0') strncat(record, " ", sizeof record - strlen(record) - 1);
    strncat(record, what, sizeof record - strlen(record) - 1);
}

#define THROUGH_BACKUP "state rewind parcopy workers backup"
#define HOOKS THROUGH_BACKUP " update settings second shaders"

/* The watchdog's cases */
#define GRACE_MS 3000 /* quit.c's QUIT_GRACE_MS */
#define BACKUP_GRACE_MS 30000 /* the backup's time without progress */
#define POLL_MS 100   /* quit.c's WATCH_PERIOD_MS */
#define CASE_OK 10    /* a case's process: as it should be */

/* The rewind and the copy helpers are one step. A backup can finish three blocks (BLOCK ms
 * each) and then spend BACKUP ms without any further progress. */
enum { STATE, REWIND, PARCOPY, WORKERS, BLOCK, BACKUP, UPDATE, SETTINGS, GPU, RUMBLE, START, HANDLERS, WORK_N };

typedef enum {
    CLOSE,      /* the window closed: quitNow, nothing requested */
    PUMP_CLOSE, /* vblanks held back: quitPoll finds the main window's close */
    ASK,        /* a request, and the safe point it is acted on at; something to start after */
    NO_POINT,   /* a request, and no safe point */
    MAIN,       /* main returns: quitShutdown, nothing requested */
    MAIN_ASKED, /* main returns with a request not acted on */
} How;

typedef struct {
    const char* name;
    How how;
    unsigned takes[WORK_N]; /* ms */
    const char* ended;      /* the step the watchdog ends the process in; NULL: it never does */
    const char* record;
    size_t pathLength;      /* ASK: generate and check a path of this many bytes instead of "x" */
} Case;

static const Case cases[] = {
    {"main window closed behind another close", PUMP_CLOSE, {0}, NULL, "queued " HOOKS " gpu rumble"},
    {"window close, the first step stuck", CLOSE, {[STATE] = 60000}, "save state write", "state"},
    {"window close, backup stuck after progress", CLOSE, {[BLOCK] = 20000, [BACKUP] = 60000},
     "saves backup", THROUGH_BACKUP},
    {"window close, the update check stuck", CLOSE, {[STATE] = 1950, [UPDATE] = 60000}, "update check shutdown",
     THROUGH_BACKUP " update"},
    {"window close, slow before the settings' save", CLOSE,
     {[STATE] = 2000, [REWIND] = 1000, [PARCOPY] = 1000, [WORKERS] = 2000, [UPDATE] = 2000}, NULL,
     HOOKS " gpu rumble"},
    {"window close, slow from the settings' save on", CLOSE,
     {[SETTINGS] = 2000, [GPU] = 2000, [RUMBLE] = 2000, [HANDLERS] = 2000}, NULL, HOOKS " gpu rumble"},
    {"window close, the GPU stuck", CLOSE, {[GPU] = 60000}, "GPU shutdown", HOOKS " gpu"},
    {"window close, the exit handlers stuck", CLOSE, {[HANDLERS] = 60000}, "exit handlers", HOOKS " gpu rumble"},
    {"request, slow steps", ASK, {[STATE] = 1950, [REWIND] = 500, [WORKERS] = 300, [UPDATE] = 500}, NULL,
     HOOKS " gpu rumble start:x"},
    {"request, backup still progressing", ASK, {[BLOCK] = 20000, [BACKUP] = 20000}, NULL,
     HOOKS " gpu rumble start:x"},
    {"request, the workers stuck", ASK, {[STATE] = 1950, [WORKERS] = 60000}, "workers shutdown",
     "state rewind parcopy workers"},
    {"request, the GPU stuck", ASK, {[GPU] = 60000}, "GPU shutdown", HOOKS " gpu"},
    {"request, no safe point", NO_POINT, {0}, "the game thread reaching a safe point", ""},
    {"main's return, every step stuck a while", MAIN,
     {[STATE] = 9000, [REWIND] = 9000, [PARCOPY] = 9000, [WORKERS] = 9000, [UPDATE] = 9000, [SETTINGS] = 9000,
      [RUMBLE] = 9000}, NULL, HOOKS " rumble"},
    {"main's return without a request, backup stuck", MAIN, {[BACKUP] = 60000}, "saves backup", THROUGH_BACKUP},
    {"main's return with a request, slow steps", MAIN_ASKED,
     {[STATE] = 1950, [REWIND] = 500, [WORKERS] = 300, [UPDATE] = 500}, NULL, HOOKS " rumble"},
    {"main's return with a request, the first step stuck", MAIN_ASKED, {[STATE] = 60000}, "save state write", "state"},
    {"request, 2047-byte path", ASK, {0}, NULL, HOOKS " gpu rumble start:path", 2047},
    {"request, 2048-byte path", ASK, {0}, NULL, HOOKS " gpu rumble start:path", 2048},
    {"request, 4095-byte path", ASK, {0}, NULL, HOOKS " gpu rumble start:path", 4095},
};

static const Case* the;            /* the case this process runs; NULL in the test's own */
static char expectedPath[4096];
static int starts;
static uint64_t clockMs = 5000;    /* the watchdog's clock */
static uint64_t pollMs = 5030;     /* its next poll */
static uint64_t begunMs;           /* when what takes the time now began */
static uint64_t quitMs;            /* when the quit began; 0 before it */

/* The end of a case's process: the watchdog's, in the step stuck, or its own (NULL). */
static void verdict(const char* stuck) {
    unsigned long long took = clockMs - begunMs;
    unsigned grace = stuck && strcmp(stuck, "saves backup") == 0 ? BACKUP_GRACE_MS : GRACE_MS;
    int ok = quitMs != 0 && strcmp(record, the->record) == 0 &&
             (stuck != NULL ? the->ended != NULL && strcmp(stuck, the->ended) == 0 && took > grace &&
                                  took <= grace + 2 * POLL_MS
                            : the->ended == NULL);
    if (!ok) {
        fprintf(stderr, "quittest: %s: ", the->name);
        if (stuck != NULL) {
            fprintf(stderr, "ended in \"%s\", %llu ms into it and %llu ms into the quit", stuck, took,
                    quitMs != 0 ? (unsigned long long)(clockMs - quitMs) : 0);
        } else {
            fprintf(stderr, "not ended");
        }
        fprintf(stderr, " (record \"%s\"); want ended in: %s (record \"%s\")\n", record,
                the->ended != NULL ? the->ended : "none", the->record);
    }
    if (the->pathLength) EXPECTF(starts == 1, "%s: %d starts", the->name, starts);
    fflush(NULL);
    _exit(ok && failures == 0 ? CASE_OK : 1);
}

/* ms go by, with the watchdog's polls in them */
static void pass(unsigned ms) {
    uint64_t until = clockMs + ms;
    begunMs = clockMs;
    while (pollMs <= until) {
        clockMs = pollMs;
        pollMs += POLL_MS;
        const char* stuck = quitStuckStep(clockMs);
        if (stuck != NULL) verdict(stuck);
    }
    clockMs = until;
}

static void work(int what) {
    if (the != NULL) pass(the->takes[what]);
}

/* quit.c's weak hooks, made strong */
static SDL_Window* game;
static SDL_Window* second;
SDL_Window* presentWindow(void) { return game; }
void secondWindowClose(void) {
    note("second");
    if (second) {
        if (!SDL_WasInit(SDL_INIT_VIDEO)) note("SDL already gone");
        SDL_DestroyWindow(second);
        second = NULL;
    }
}
void stateWriteQuit(void) { note("state"); work(STATE); }
void rewindShutdown(void) { note("rewind"); work(REWIND); }
void parCopyShutdown(void) { note("parcopy"); work(PARCOPY); }
void shaderWordsShutdown(void) { note("shaders"); }
void workersShutdown(void) { note("workers"); work(WORKERS); }
static unsigned blocks;
unsigned backupProgress(void) { return blocks; }
void backupShutdown(void) {
    note("backup");
    if (the && the->takes[BLOCK]) {
        for (int i = 0; i < 3; i++) {
            work(BLOCK);
            blocks++;
        }
    }
    work(BACKUP);
}
void updateShutdown(void) { note("update"); work(UPDATE); }
int settingsSave(void) {
    note("settings");
    work(SETTINGS);
    return 1;
}

/* What quit.c calls in the rest of the port */
void gpuShutdown(void) {
    char before[sizeof record];
    note("gpu");
    memcpy(before, record, sizeof record);
    quitNow(); /* during the shutdown: must return at once */
    nestedSeen = strcmp(before, record) == 0 ? 1 : -1;
    work(GPU);
    /* the file as the watchdog's _exit would leave it, should this step hang */
    char text[32] = "";
    FILE* f = log != NULL ? fopen(log, "r") : NULL;
    if (f != NULL) {
        if (fgets(text, sizeof text, f) == NULL) text[0] = '\0';
        fclose(f);
    }
    logWhole = strcmp(text, "the last line\n") == 0 ? 1 : -1;
}
void rumbleStopAll(void) { note("rumble"); work(RUMBLE); }
int engineStartAfter(const char* exe) {
    if (the && the->pathLength) {
        starts++;
        size_t n = strlen(exe);
        EXPECTF(n == the->pathLength && !memcmp(exe, expectedPath, n), "%s: received %zu bytes", the->name, n);
        EXPECT(!SDL_WasInit(SDL_INIT_EVENTS));
        exe = "path"; /* Only a marker goes into the short record. */
    }
    char s[256];
    snprintf(s, sizeof s, "start:%s", exe);
    note(s);
    work(START);
    return 1;
}

static void atExit(void) {
    static const char want[] = HOOKS " gpu rumble start:x";
    if (writing) {
        fprintf(stderr, "quittest: exited in the middle of a memory card save\n");
        _exit(1);
    }
    if (the != NULL) {
        if (quitMs == 0) return; /* the case never began: main's own status stands */
        work(HANDLERS);
        verdict(NULL);
    }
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

/* No QUIT is posted for the main window when two windows are open. A close
 * of just the second must wait in the queue for the ordinary event pump. */
static int pumpClose(void) {
    CHECK(testSetEnv("SDL_VIDEO_DRIVER", "dummy") == 0);
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    game = SDL_CreateWindow("game", 320, 224, 0);
    second = SDL_CreateWindow("second", 640, 448, SDL_WINDOW_NOT_FOCUSABLE);
    CHECK(game && second);
    Uint32 close = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    SDL_Event e = {.window = {.type = close, .windowID = SDL_GetWindowID(second)}};
    CHECK(SDL_PushEvent(&e));
    SDL_Delay(60);
    quitPoll(1);
    CHECK(SDL_PeepEvents(&e, 1, SDL_PEEKEVENT, close, close) == 1);
    CHECK(e.window.windowID == SDL_GetWindowID(second));
    e.window.windowID = SDL_GetWindowID(game);
    CHECK(SDL_PushEvent(&e));
    CHECK(!SDL_HasEvent(SDL_EVENT_QUIT));
    note("queued");
    SDL_Delay(60);
    quitPoll(1);
    fprintf(stderr, "quittest: quitPoll missed the main window close\n");
    return 1;
}

/* One case, in its own process: every way through ends in verdict(). */
static int runCase(const char* number) {
    int n = atoi(number);
    CHECK(n >= 0 && n < (int)SDL_arraysize(cases));
    the = &cases[n];
    pass(2 * GRACE_MS); /* the game plays: polls, and nothing to end */
    quitMs = begunMs = clockMs;
    switch (the->how) {
    case CLOSE:
        quitNow();
        break;
    case PUMP_CLOSE:
        return pumpClose();
    case ASK:
        if (the->pathLength) {
            CHECK(SDL_Init(SDL_INIT_EVENTS)); /* the start must follow SDL_Quit too */
            CHECK(the->pathLength < sizeof expectedPath);
            for (size_t i = 0; i < the->pathLength; i++) {
                expectedPath[i] = i % 200 == 0 ? '/' : (char)('a' + i % 26);
            }
            expectedPath[the->pathLength] = '\0';
            quitRequestStart(expectedPath);
        } else {
            quitRequestStart("x");
        }
        pass(250);
        quitPoll(0);
        break;
    case NO_POINT:
        quitRequest();
        pass(60000);
        verdict(NULL);
        break;
    case MAIN_ASKED:
        quitRequest();
        quitShutdown(0);
        verdict(NULL);
        break;
    case MAIN:
        quitShutdown(0);
        pass(9000); /* what main's caller still does */
        verdict(NULL);
        break;
    }
    fprintf(stderr, "quittest: %s: the quit returned\n", the->name);
    fflush(NULL);
    _exit(1);
}

int main(int argc, char** argv) {
    if (atexit(atExit) != 0) {
        fprintf(stderr, "quittest: atexit failed\n");
        return 1;
    }
    if (argc == 2) {
        return runCase(argv[1]);
    }

    /* 0: the watchdog's cases, all of them whatever fails */
    for (int i = 0; i < (int)SDL_arraysize(cases); i++) {
        char number[16];
        snprintf(number, sizeof number, "%d", i);
        const char* args[] = {argv[0], number, NULL};
        SDL_Process* child = SDL_CreateProcess(args, false);
        CHECK(child != NULL);
        int code = -1;
        bool ended = SDL_WaitProcess(child, true, &code);
        SDL_DestroyProcess(child);
        EXPECTF(ended && code == CASE_OK, "%s (status %d)", cases[i].name, code);
    }
    if (failures != 0) {
        fprintf(stderr, "quittest: %d of the watchdog's %d cases failed\n", failures, (int)SDL_arraysize(cases));
        return 1;
    }

    /* 1 (first half): nothing requested yet */
    CHECK(quitRequested() == 0);

    /* 2: quitPoll with nothing requested returns, and runs nothing */
    quitPoll(0);
    CHECK(record[0] == '\0');

    /* 3: main's returns: the hooks in order, the pads stopped, no GPU, nothing started */
    quitShutdown(0);
    CHECK(strcmp(record, HOOKS " rumble") == 0);
    CHECK(strstr(record, "gpu") == NULL);
    CHECK(strstr(record, "start:") == NULL);
    CHECK(nestedSeen == 0);
    CHECK(quitRequested() == 0); /* quitShutdown is not a quit request */
    record[0] = '\0';

    /* A close in the middle of a card save waits, even if the write
     * takes longer than the normal quit grace. */
    writing = 1;
    quitNow();
    quitPoll(0);
    CHECK(quitRequested() && record[0] == '\0');
    CHECK(!quitStuckStep(1000) && !quitStuckStep(1000 + 2 * GRACE_MS));
    writing = 0;
    CHECK(!quitStuckStep(1001 + 2 * GRACE_MS));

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
