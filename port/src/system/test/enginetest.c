/* Which engine and which release a start stays with (system/engine.c, included whole as the file with both engines and
 * both releases builds it): enginePass, engineRedirect and engineReleasePass for the setting and the picks, and a
 * restart into the other release with no folder to search. (What the other restarts pass on: enginerestarttest.)
 * Each case is a process of its own: settingsAbandon ends the writing of settings for the whole of one. A case that
 * starts this file again, in its place or beside it, is seen by what that process writes to the output read here. */
#include "../engine.c"

static int checks, failures;
#include "test/check.h"
#include "test/env.h"

static const char* self;  /* this file, as it was started */
static const char* asked; /* the file the quit was asked to start */

/* What engine.c takes from the rest of the port. */
void quitRequestStart(const char* exe) {
    asked = exe;
}
int netSelfPath(char* out, int size) {
    return SDL_strlcpy(out, self, (size_t)size) < (size_t)size;
}

typedef struct Case {
    const char* name;
    int (*run)(const struct Case* c);
    const char* setting;  /* settings.ini's engine; NULL: unset */
    const char* pick;     /* XG_ENGINE_PICK, XG_RELEASE_PICK and XG_ENGINE_LAUNCHED at the start; NULL: unset */
    const char* release;
    const char* launched;
    int passes;           /* what enginePass or engineReleasePass gives */
    const char* after;    /* XG_ENGINE_PICK once enginePass has answered */
    const char* says;     /* how the one line of engine.c starts, after "engine: "; NULL: it says nothing */
    const char* starts;   /* what this file started again was given; NULL: nothing starts */
} Case;

static const char* variable(const char* name) {
    const char* value = getenv(name);
    return value != NULL && value[0] != '\0' ? value : "-";
}

static void launch(void) {
    static char* args[] = {(char*)"xenogears", (char*)"--menu", (char*)"My Disc.cue", NULL};
    engineInit(3, args);
}

/* main's order: the engine that passes ends at once, the one that stays goes on through engineRedirect. */
static int engineCase(const Case* c) {
    launch();
    EXPECT(enginePass() == c->passes);
    EXPECTF(strcmp(variable("XG_ENGINE_PICK"), c->after) == 0, "%s", variable("XG_ENGINE_PICK"));
    EXPECT((settingsPath() == NULL) == c->passes); /* left to the other engine, or kept */
    if (c->passes) return failures != 0;
    engineRedirect();
    EXPECTF(strcmp(variable("XG_ENGINE_PICK"), c->after) == 0, "%s", variable("XG_ENGINE_PICK"));
    EXPECT(settingsPath() != NULL);
    return failures != 0;
}

static int releaseCase(const Case* c) {
    launch();
    EXPECT(engineReleasePass() == c->passes);
    EXPECT((settingsPath() == NULL) == c->passes);
    return failures != 0;
}

/* Setup chose the other release with no folder to search: the one this process was started on goes no further. */
static int restartCase(const Case* c) {
    launch();
    EXPECT(enginePass() == c->passes);
    CHECK(testSetEnv("XG_SETUP_FOLDER", "/before") == 0);
    CHECK(engineRestartRelease(NULL) == 1 && asked != NULL);
    CHECK(engineStartAfter(asked) == 1);
#if EXEC_RESTART
    if (failures != 0) _exit(1); /* do not mask failures by execing startedAgain */
#endif
    return failures != 0;
}

#define PICKED "running the Original engine, as XG_ENGINE_PICK asks, not the setting's Enhanced engine"

static const Case cases[] = {
    /* This engine picked on purpose: it stays whatever the setting names, and nothing starts. */
    {"picked, the setting names the other", engineCase, "enhanced", "original", NULL, NULL, 0, "original", PICKED, NULL},
    {"the same in capitals", engineCase, "enhanced", "ORIGINAL", NULL, NULL, 0, "ORIGINAL", PICKED, NULL},
    {"the same after a restart", engineCase, "enhanced", "original", NULL, "1", 0, "original", PICKED, NULL},
    {"picked, the setting names it too", engineCase, "original", "original", NULL, NULL, 0, "original", NULL, NULL},
    /* No pick: the setting decides, and the engine that stays is the pick for what the game starts. */
    {"the setting names the other", engineCase, "enhanced", NULL, NULL, NULL, 1, "-", NULL, NULL},
    {"the setting names this one", engineCase, "original", NULL, NULL, NULL, 0, "original", NULL, NULL},
    {"no setting", engineCase, NULL, NULL, NULL, NULL, 0, "original", NULL, NULL},
    /* The other engine picked: no reason for this one to stay against the setting. */
    {"the other picked and set", engineCase, "enhanced", "enhanced", NULL, NULL, 1, "enhanced", NULL, NULL},
    {"the other picked, this one set", engineCase, "original", "enhanced", NULL, NULL, 0, "original", NULL, NULL},
    {"the other picked, no setting", engineCase, NULL, "enhanced", NULL, NULL, 0, "original", NULL, NULL},
    /* The starting disc is the other release's. */
    {"no release picked", releaseCase, NULL, NULL, NULL, NULL, 1, NULL,
     "the starting disc is the " OTHER_RELEASE " release's", NULL},
    {"this release picked", releaseCase, NULL, NULL, THIS_RELEASE, NULL, 0, NULL, NULL, NULL},
    {"the other release picked", releaseCase, NULL, NULL, OTHER_RELEASE, NULL, 1, NULL,
     "the starting disc is the " OTHER_RELEASE " release's", NULL},
    {"a restart into the other release", restartCase, NULL, NULL, NULL, NULL, 0, NULL,
     "the " OTHER_RELEASE " release's setup, ", "--setup| original " OTHER_RELEASE " - 1;"},
};

#define AGAIN "started again: "

/* This file started by a case: its arguments between bars, then the variables a hand-over sets. */
static int startedAgain(int argc, char** argv) {
    printf(AGAIN);
    for (int i = 1; i < argc; i++) printf("%s|", argv[i]);
    printf(" %s %s %s %s;\n", variable("XG_ENGINE_PICK"), variable("XG_RELEASE_PICK"), variable("XG_SETUP_FOLDER"),
           variable("XG_ENGINE_LAUNCHED"));
    return 3; /* in a case's place it is that case's status */
}

/* The case's process, with only the variables and settings of the case. What it and any process it started wrote (to
 * the end of the last one), or NULL. */
static char* outputOf(const Case* c, const char* ini, int* code) {
    char text[64];
    snprintf(text, sizeof text, c->setting != NULL ? "engine=%s\n" : "# no engine%s\n", c->setting ? c->setting : "");
    if (!SDL_SaveFile(ini, text, strlen(text))) return NULL;
    SDL_Environment* env = SDL_CreateEnvironment(true);
    SDL_PropertiesID props = SDL_CreateProperties();
    if (env == NULL || props == 0) return NULL;
    const struct {
        const char *name, *value;
    } set[] = {{"XG_SETTINGS", ini}, {"XG_ENGINE_PICK", c->pick}, {"XG_RELEASE_PICK", c->release},
               {"XG_ENGINE_LAUNCHED", c->launched}, {"XG_ENGINE", NULL}, {"XG_SETUP_FOLDER", NULL}};
    for (size_t i = 0; i < SDL_arraysize(set); i++) {
        if (set[i].value != NULL) SDL_SetEnvironmentVariable(env, set[i].name, set[i].value, true);
        else SDL_UnsetEnvironmentVariable(env, set[i].name);
    }
    const char* args[] = {self, c->name, NULL};
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void*)args);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    SDL_Process* p = SDL_CreateProcessWithProperties(props);
    char* out = p != NULL ? SDL_ReadProcess(p, NULL, code) : NULL;
    SDL_DestroyProcess(p);
    SDL_DestroyProperties(props);
    SDL_DestroyEnvironment(env);
    return out;
}

static void check(const Case* c, const char* ini) {
    int code = -1, lines = 0;
    char* out = outputOf(c, ini, &code);
    EXPECTF(out != NULL, "%s: %s", c->name, SDL_GetError());
    if (out == NULL) return;
    int before = failures;
    const char* line = NULL; /* engine.c's last */
    for (const char* at = out; at != NULL; at = strchr(at, '\n')) {
        if (*at == '\n') at++;
        if (strncmp(at, "engine: ", 8) == 0) lines++, line = at + 8;
        if (*at == '\0') break;
    }
    const char* again = strstr(out, AGAIN);
    int wantCode = EXEC_RESTART && c->starts != NULL ? 3 : 0;
    EXPECTF(code == wantCode, "%s: status %d", c->name, code);
    if (c->starts == NULL) EXPECTF(again == NULL, "%s: this file was started again", c->name);
    else EXPECTF(again != NULL && strncmp(again + strlen(AGAIN), c->starts, strlen(c->starts)) == 0, "%s", c->name);
    EXPECTF(lines == (c->says != NULL), "%s: %d lines", c->name, lines);
    if (c->says != NULL) EXPECTF(line != NULL && strncmp(line, c->says, strlen(c->says)) == 0, "%s: not said", c->name);
    if (failures != before) fprintf(stderr, "---- %s wrote:\n%s----\n", c->name, out);
    SDL_free(out);
}

int main(int argc, char** argv) {
    if (getenv("ENGINETEST_CASE") != NULL) return startedAgain(argc, argv);
    self = argv[0];
    if (argc == 2) {
        CHECK(testSetEnv("ENGINETEST_CASE", argv[1]) == 0); /* a start from here on is a second one */
        for (size_t i = 0; i < SDL_arraysize(cases); i++) {
            if (strcmp(argv[1], cases[i].name) == 0) return cases[i].run(&cases[i]);
        }
        return 2;
    }
    char ini[64];
    SDL_Time now;
    CHECK(SDL_GetCurrentTime(&now));
    snprintf(ini, sizeof ini, "system_enginetest-%lld.ini", (long long)now);
    CHECK(!SDL_GetPathInfo(ini, NULL));
    for (size_t i = 0; i < SDL_arraysize(cases); i++) check(&cases[i], ini);
    EXPECT(SDL_RemovePath(ini));
    printf("system_enginetest: %zu cases, %d failures\n", SDL_arraysize(cases), failures);
    return failures != 0;
}
