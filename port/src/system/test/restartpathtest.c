/* Each case runs a fresh copy. Only that copy changes its own file, after setup has
 * asked for the other release. Its restart reports back through inherited stdout. */
#define _XOPEN_SOURCE 700
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system/engine.h"
#include "system/settings.h"
#include "system/system.h"

static int changes, saves, quits;
static char requested[RESTART_PATH_SIZE]; /* as in quit.c */

const char* settingsGet(const char* key) {
    (void)key;
    return NULL;
}

void settingsDescribe(const char* key, const char* comment) {
    (void)key;
    (void)comment;
    changes++;
}

void settingsSet(const char* key, const char* value) {
    (void)key;
    (void)value;
    changes++;
}

int settingsSave(void) {
    saves++;
    return 1;
}

void settingsAbandon(void) {}

void quitRequestStart(const char* exe) {
    quits++;
    snprintf(requested, sizeof requested, "%s", exe);
}

#ifndef __linux__
int main(void) {
    puts("restartpathtest: Linux only");
    return 0;
}
#else
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef VERSION_JP
#define OTHER "us"
#else
#define OTHER "jp"
#endif

static const char folder[] = "Disc images";
static const char* running;
static const char* choice;
static int checks, failures;
#define CHECK_CONTEXT fprintf(stderr, "%s %s: ", running, choice)
#include "test/check.h"

typedef struct {
    const char* name;
    const char* target; /* expected name, or NULL to refuse the restart */
    int move, noExec, deleted, deep;
    mode_t replacement; /* mode of a fresh copy at the old name, if any */
} Case;

static const Case cases[] = {
    {"unchanged", "copy", .move = 0},
    {"renamed", "moved", .move = 1},
    {"usable-replacement", "copy", .move = 1, .replacement = 0700},
    {"unusable-replacement", "moved", .move = 1, .replacement = 0600},
    {"no-exec", NULL, .noExec = 1},
    {"deleted", "/proc/self/exe", .deleted = 1},
    {"deleted-no-exec", NULL, .deleted = 1, .noExec = 1},
    {"long-path", "copy", .deep = 1},
};

static int picked(const char* key, const char* expected) {
    const char* value = getenv(key);
    return value && !strcmp(value, expected);
}

/* One byte for every start, including a start with the wrong arguments or environment. */
static int record(int argc, char** argv, const char* expected) {
    char result = '?';
    if (!strcmp(argv[0], expected)) {
        if (argc == 1 && picked("XG_ENGINE_PICK", "enhanced")) result = 'E';
        if (argc == 2 && !strcmp(argv[1], "--setup") && picked("XG_RELEASE_PICK", OTHER) &&
            picked("XG_SETUP_FOLDER", folder)) result = 'R';
    }
    putchar(result);
    return 0;
}

static int request(const Case* c, char** argv) {
    engineInit(1, argv);
    char* original = realpath("copy", NULL);
    const char* cached = engineOtherRelease();
    CHECK(original && cached && !strcmp(cached, original));
    free(original);
    if (c->move) CHECK(rename("copy", "moved") == 0);
    if (c->replacement) {
        CHECK(SDL_CopyFile("moved", "copy"));
        CHECK(chmod("copy", c->replacement) == 0);
    }
    if (c->noExec) CHECK(chmod("copy", 0600) == 0);
    if (c->deleted) CHECK(unlink("copy") == 0);

    char* expected = NULL;
    if (c->target) {
        expected = c->deleted ? strdup(c->target) : realpath(c->target, NULL);
        CHECK(expected != NULL);
    }
    CHECK(setenv("RESTARTPATHTEST_EXE", expected ? expected : "none", 1) == 0);
    int ok = !strcmp(choice, "release") ? engineRestartRelease(folder) : engineRestart(ENGINE_ENHANCED);
    if (!expected) {
        EXPECT(ok == 0);
        EXPECT(quits == 0);
        EXPECT(changes == 0 && saves == 0);
        EXPECT(engineOtherRelease() != NULL);
    } else {
        EXPECT(ok == 1);
        EXPECT(quits == 1);
        EXPECT(!strcmp(requested, expected));
        EXPECTF(engineStartAfter(requested), "%s", SDL_GetError());
    }
    free(expected);
    if (failures != 0) _exit(1); /* do not mask failures by execing record() */
    return 0;
}

/* Read through the end of the replacement process. A second start cannot
 * arrive after the count. */
static int run(const Case* c, int release) {
    CHECK(SDL_CopyFile("/proc/self/exe", "copy"));
    CHECK(chmod("copy", 0700) == 0);
    const char* args[] = {"./copy", running, choice, NULL};
    SDL_Process* p = SDL_CreateProcess(args, true);
    CHECK(p != NULL);
    SDL_IOStream* out = SDL_GetProcessOutput(p);
    char starts[2];
    size_t n = 0;
    Uint64 deadline = SDL_GetTicks() + 5000;
    while (out && n < sizeof starts && SDL_GetTicks() < deadline) {
        n += SDL_ReadIO(out, starts + n, sizeof starts - n);
        if (SDL_GetIOStatus(out) == SDL_IO_STATUS_EOF) break;
        SDL_Delay(5);
    }
    EXPECT(out && SDL_GetIOStatus(out) == SDL_IO_STATUS_EOF);
    int code = -1;
    bool done = SDL_WaitProcess(p, false, &code);
    while (!done && SDL_GetTicks() < deadline) {
        SDL_Delay(5);
        done = SDL_WaitProcess(p, false, &code);
    }
    if (!done) SDL_KillProcess(p, true);
    SDL_DestroyProcess(p);
    EXPECT(done && code == 0);
    if (!c->target) EXPECT(n == 0);
    else EXPECT(n == 1 && starts[0] == (release ? 'R' : 'E'));
    return 0;
}

int main(int argc, char** argv) {
    const char* expected = getenv("RESTARTPATHTEST_EXE");
    if (expected) return record(argc, argv, expected);
    if (argc == 3 && !strcmp(argv[0], "./copy")) {
        running = argv[1];
        choice = argv[2];
        for (size_t i = 0; i < SDL_arraysize(cases); i++)
            if (!strcmp(running, cases[i].name)) return request(&cases[i], argv);
        return 1;
    }
    running = "restartpathtest";
    choice = "setup";
    CHECK(argc == 1);
    CHECK(unsetenv("XG_ENGINE_PICK") == 0 && unsetenv("XG_RELEASE_PICK") == 0 && unsetenv("XG_SETUP_FOLDER") == 0);
    char dir[] = "restartpathtest-XXXXXX";
    CHECK(mkdtemp(dir) && chdir(dir) == 0);
    /* Ten legal directory names put the absolute path beyond the old 2048-byte limit. */
    char part[211];
    memset(part, 'a', sizeof part - 1);
    part[sizeof part - 1] = '\0';
    for (size_t i = 0; i < SDL_arraysize(cases); i++) {
        running = cases[i].name;
        int depth = cases[i].deep ? 10 : 0;
        for (int j = 0; j < depth; j++) CHECK(mkdir(part, 0700) == 0 && chdir(part) == 0);
        for (int release = 0; release < 2; release++) {
            choice = release ? "release" : "engine";
            EXPECT(run(&cases[i], release) == 0);
            EXPECT(unlink("copy") == 0 || errno == ENOENT);
            EXPECT(unlink("moved") == 0 || errno == ENOENT);
        }
        for (int j = 0; j < depth; j++) CHECK(chdir("..") == 0 && rmdir(part) == 0);
    }
    CHECK(chdir("..") == 0 && rmdir(dir) == 0);
    printf("restartpathtest: %zu cases, %d failures\n", 2 * SDL_arraysize(cases), failures);
    return failures != 0;
}
#endif
