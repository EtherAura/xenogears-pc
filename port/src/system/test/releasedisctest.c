/* Each case starts with fresh engine and settings state. The quit starts this same file again,
 * as a recorder, through engineStartAfter. A recorder can make a second choice and restart too. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system/engine.h"
#include "system/net.h"
#include "system/settings.h"
#include "system/system.h"
#include "test/env.h"
#if EXEC_RESTART
#include <unistd.h>
#endif

static int checks, failures;
static const char* running = "releasedisctest";
#define CHECK_CONTEXT fprintf(stderr, "%s: ", running)
#include "test/check.h"

#ifdef VERSION_JP
#define OTHER "us"
#else
#define OTHER "jp"
#endif

static const char folder[] = "Disc images/日本語";
static const char old[] = "disc=old 1.cue\ndisc2=old 2.cue\n";
static const char later[] = "New choice/別の Disc 1.cue";
static const char later2[] = "New choice/別の Disc 2.cue";
static const char* program;
static const char* requested;

int netSelfPath(char* out, int size) {
    return SDL_strlcpy(out, program, size) < (size_t)size;
}

void quitRequestStart(const char* exe) {
    requested = exe;
}

static int restart(int release) {
    CHECK(release ? engineRestartRelease(folder) : engineRestart(ENGINE_ENHANCED));
    CHECK(requested != NULL);
    CHECK(engineStartAfter(requested));
    return 0;
}

static char ini[128], block[128], report[2][128], writing[2][128];

static void paths(const char* dir) {
    snprintf(ini, sizeof ini, "%s/settings.ini", dir);
    snprintf(block, sizeof block, "%s/settings.ini.lock", dir);
    for (int i = 0; i < 2; i++) {
        snprintf(report[i], sizeof report[i], "%s/child%d", dir, i);
        snprintf(writing[i], sizeof writing[i], "%s/child%d.tmp", dir, i);
    }
}

static const char* value(const char* s) {
    return s ? s : "(unset)";
}

/* No engineWaitForStarter here: the starter stays alive to check our report. Publish it only
 * once all writes are finished, including the settings for a possible second restart. */
static int record(int argc, char** argv, const char* dir) {
    paths(dir);
    CHECK(strcmp(value(SDL_getenv("XG_SETTINGS")), ini) == 0);
    const char* next = value(getenv("RELEASEDISCTEST_NEXT"));
    int second = !strcmp(next, "second");
    int release = !strcmp(next, "release");
    int again = release || !strcmp(next, "engine");
    engineInit(argc, argv);
    engineTakeReleaseDiscs();

    FILE* f = fopen(writing[second], "wb");
    CHECK(f != NULL);
    fprintf(f, "%s\n%s\n", value(settingsGet("disc")), value(settingsGet("disc2")));
    for (int i = 1; i < argc; i++) fprintf(f, "%s\n", argv[i]);
    fprintf(f, "(end)\n%s\n%s\n%s\n%s\n", value(getenv("XG_RELEASE_PICK")), value(getenv("XG_SETUP_FOLDER")),
            value(getenv("XG_ENGINE_PICK")), value(settingsGet("aspect")));
    const char* names[] = {"XG_DISC", "XG_DISC2", "XG_RELEASE_DISC", "XG_RELEASE_DISC2", "XG_ASPECT"};
    for (size_t i = 0; i < SDL_arraysize(names); i++)
        fprintf(f, "%s\n%s\n", value(getenv(names[i])), value(SDL_getenv(names[i])));
    if (again) {
        settingsSet("disc", later);
        settingsSet("disc2", later2);
        fprintf(f, "%s\n%s\n", value(settingsGet("disc")), value(settingsGet("disc2")));
    }
    CHECK(fclose(f) == 0);
    if (again) {
        CHECK(testSetEnv("RELEASEDISCTEST_NEXT", "second") == 0);
        CHECK(restart(release) == 0);
    }
    settingsAbandon(); /* no exit-time write after the parent removes the lock directory */
    CHECK(SDL_RenamePath(writing[second], report[second]));
    return 0;
}

static void expectLine(FILE* f, const char* field, const char* expected) {
    char line[4096 + 2];
    if (!fgets(line, sizeof line, f)) {
        EXPECTF(0, "%s missing", field);
        return;
    }
    line[strcspn(line, "\n")] = '\0';
    EXPECTF(!strcmp(line, value(expected)), "%s read '%.64s', wanted '%.64s'", field, line, value(expected));
}

static int checkChild(int second, int release, int again, const char* disc, const char* disc2) {
    int ordinary = !release && !second;
    Uint64 deadline = SDL_GetTicks() + 5000;
    while (!SDL_GetPathInfo(report[second], NULL) && SDL_GetTicks() < deadline) SDL_Delay(10);
    FILE* f = fopen(report[second], "rb");
    CHECK(f != NULL);
    expectLine(f, second ? "next disc" : "disc", disc);
    expectLine(f, second ? "next disc2" : "disc2", disc2);
    if (release) expectLine(f, "argument", "--setup");
    expectLine(f, "end of arguments", "(end)");
    expectLine(f, "release", ordinary ? NULL : OTHER);
    expectLine(f, "folder", ordinary ? NULL : folder);
    expectLine(f, "engine", release ? NULL : "enhanced");
    expectLine(f, "aspect", "16:9");
    for (int i = 0; i < 2; i++) expectLine(f, "XG_DISC", ordinary ? disc : NULL);
    for (int i = 0; i < 2; i++) expectLine(f, "XG_DISC2", ordinary ? disc2 : NULL);
    for (int i = 0; i < 2; i++) expectLine(f, "XG_RELEASE_DISC", NULL);
    for (int i = 0; i < 2; i++) expectLine(f, "XG_RELEASE_DISC2", NULL);
    for (int i = 0; i < 2; i++) expectLine(f, "XG_ASPECT", "16:9");
    if (again) {
        expectLine(f, "new disc in setup", later);
        expectLine(f, "new disc2 in setup", later2);
    }
    EXPECT(fgetc(f) == EOF);
    fclose(f);
    return 0;
}

typedef struct {
    const char* name;
    int stale, blocked, single, ordinary;
    const char* next;
} Case;

static const Case cases[] = {
    {"saved",           1, 0, 0, 0, NULL},
    {"blocked-stale",   1, 1, 0, 0, NULL},
    {"blocked",         0, 1, 0, 0, NULL},
    {"no-partner",      1, 1, 1, 0, NULL},
    {"second-release",  1, 0, 0, 0, "release"},
    {"second-engine",   1, 0, 0, 0, "engine"},
    {"ordinary-engine", 1, 0, 0, 1, NULL},
};

/* Fill the setup buffer right to its last byte with a space and UTF-8 in both names. */
static void image(char path[4096], const char* name) {
    size_t n = 4095 - strlen(name);
    memset(path, 'a', n);
    for (size_t i = 0; i < n; i += 100) path[i] = '/';
    strcpy(path + n, name);
}

static int checkCase(const Case* c) {
    if (c->ordinary) {
        return checkChild(0, 0, 0, "override 1.cue", "override 2.cue");
    }
    char first[4096], partner[4096];
    image(first, "/日本語 Disc 1.cue");
    image(partner, "/日本語 Disc 2.cue");
    if (c->single) partner[0] = '\0';
    CHECK(checkChild(0, 1, c->next != NULL, first, partner) == 0);
    if (c->next) CHECK(checkChild(1, !strcmp(c->next, "release"), 0, later, later2) == 0);
    if (c->blocked) {
        char* contents = SDL_LoadFile(ini, NULL);
        EXPECT(contents && !strcmp(contents, old));
        SDL_free(contents);
    }
    return 0;
}

static int start(const Case* c, const char* dir) {
    CHECK(testSetEnv("RELEASEDISCTEST_DIR", dir) == 0);
    CHECK(testSetEnv("RELEASEDISCTEST_NEXT", c->next ? c->next : "none") == 0);
    CHECK(testSetEnv("XG_SETTINGS", ini) == 0);
    CHECK(testSetEnv("XG_ASPECT", "16:9") == 0);
    if (c->stale) {
        CHECK(testSetEnv("XG_DISC", "override 1.cue") == 0);
        CHECK(testSetEnv("XG_DISC2", "override 2.cue") == 0);
    }
    CHECK(SDL_SaveFile(ini, old, sizeof old - 1));
    if (c->blocked) CHECK(SDL_CreateDirectory(block));
    char* args[] = {(char*)program, "--menu", "previous.cue", NULL};
    engineInit(c->ordinary ? 2 : 3, args);
    CHECK(!strcmp(value(settingsGet("disc")), c->stale ? "override 1.cue" : "old 1.cue"));
    CHECK(!strcmp(value(settingsGet("disc2")), c->stale ? "override 2.cue" : "old 2.cue"));
    if (c->ordinary) {
        CHECK(restart(0) == 0);
#if EXEC_RESTART
        if (failures != 0) _exit(1);
        return 0; /* execve runs on exit; the parent checks the report once wait finishes */
#else
        return checkCase(c);
#endif
    }
    char first[4096], partner[4096];
    image(first, "/日本語 Disc 1.cue");
    image(partner, "/日本語 Disc 2.cue");
    if (c->single) partner[0] = '\0';
    settingsSet("disc", first);
    settingsSet("disc2", partner);
    CHECK(settingsSave() == !c->blocked);
    CHECK(restart(1) == 0);
#if EXEC_RESTART
    if (failures != 0) _exit(1);
    return 0;
#else
    return checkCase(c);
#endif
}

int main(int argc, char** argv) {
    program = argv[0];
    const char* dir = getenv("RELEASEDISCTEST_DIR");
    if (dir) return record(argc, argv, dir);
    if (argc == 3) {
        running = argv[1];
        paths(argv[2]);
        for (size_t i = 0; i < SDL_arraysize(cases); i++) {
            if (!strcmp(running, cases[i].name)) return start(&cases[i], argv[2]) || failures;
        }
        return 1;
    }
    CHECK(argc == 1);
    /* No picks or overrides from outside the test in the fresh case processes. */
    const char* clear[] = {"XG_DISC", "XG_DISC2", "XG_RELEASE_DISC", "XG_RELEASE_DISC2",
                           "XG_RELEASE_PICK", "XG_ENGINE_PICK", "XG_SETUP_FOLDER"};
    for (size_t i = 0; i < SDL_arraysize(clear); i++) {
        CHECK(SDL_unsetenv_unsafe(clear[i]) == 0);
        SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), clear[i]);
    }
    for (size_t i = 0; i < SDL_arraysize(cases); i++) {
        running = cases[i].name;
        char scratch[96];
        snprintf(scratch, sizeof scratch, "releasedisctest-%llu-%zu", (unsigned long long)SDL_GetTicksNS(), i);
        CHECK(!SDL_GetPathInfo(scratch, NULL) && SDL_CreateDirectory(scratch));
        paths(scratch);
        const char* args[] = {program, running, scratch, NULL};
        SDL_Process* p = SDL_CreateProcess(args, false);
        int code = -1;
        EXPECT(p && SDL_WaitProcess(p, true, &code) && code == 0);
        if (p) SDL_DestroyProcess(p);
#if EXEC_RESTART
        if (code == 0) EXPECT(checkCase(&cases[i]) == 0);
#endif
        for (int j = 0; j < 2; j++) {
            SDL_RemovePath(writing[j]);
            SDL_RemovePath(report[j]);
        }
        SDL_RemovePath(block);
        SDL_RemovePath(ini);
        EXPECT(SDL_RemovePath(scratch));
    }
    printf("releasedisctest: %zu cases, %d failures\n", SDL_arraysize(cases), failures);
    return failures != 0;
}
