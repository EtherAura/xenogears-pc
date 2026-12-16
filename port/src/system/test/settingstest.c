/* A described key's comment (settingsDescribe) across settingsUnset and settingsSet (xg-qxfak): the file keeps one
 * copy of it, and a comment of the user's own stays where it is. The settings files are disposable runner fixtures.
 *
 *   settingstest DIR check   set/save, unset/save, set/save in one run, with a user's own comment in the file
 *   settingstest DIR write   describe and set a key, save (the first run)
 *   settingstest DIR read    unset it, save, set it again, save (a later run), one copy of the comment */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "system/settings.h"

static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

static const char docKey[] = "fixture_doc";
static const char docComment[] = "fixture_doc: a described fixture key";
static const char docLine[] = "# fixture_doc: a described fixture key";
static const char userKey[] = "fixture_user";
static const char userComment[] = "fixture_user: a described fixture key";
static const char userLine[] = "# fixture_user: a described fixture key";
static const char ownLine[] = "# my own note about fixture_user";
static const char deadzoneKey[] = "pad_stick_deadzone";
static const char seeded[] = "# my own note about fixture_user\nfixture_user=1\npad_stick_deadzone=50\n";

/* How many lines of the file are exactly `line` (-1: no file); with a key, lines starting "key=". */
static int countLines(const char* path, const char* line, int isKey) {
    size_t bytes;
    char* text = SDL_LoadFile(path, &bytes);
    if (text == NULL) {
        return -1;
    }
    int count = 0;
    size_t want = strlen(line);
    for (char* at = text; *at != '\0';) {
        char* end = strchr(at, '\n');
        size_t n = end != NULL ? (size_t)(end - at) : strlen(at);
        size_t len = n > 0 && at[n - 1] == '\r' ? n - 1 : n;
        if (isKey ? len > want && memcmp(at, line, want) == 0 && at[want] == '='
                  : len == want && memcmp(at, line, want) == 0) {
            count++;
        }
        at += n + (end != NULL);
    }
    SDL_free(text);
    return count;
}

static void describe(void) {
    settingsDescribe(docKey, docComment);
    settingsDescribe(userKey, userComment);
}

static int checkOneRun(const char* path) {
    CHECK(SDL_SaveFile(path, seeded, sizeof(seeded) - 1));
    describe();

    settingsSet(docKey, "1");
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 1);
    CHECK(countLines(path, docKey, 1) == 1);

    settingsUnset(docKey);
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 0); /* the described comment went with its key */
    CHECK(countLines(path, docKey, 1) == 0);

    settingsSet(docKey, "2");
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 1);
    CHECK(countLines(path, docKey, 1) == 1);

    /* A comment above the key that is not its described one is the user's: it stays. */
    settingsUnset(userKey);
    CHECK(settingsSave());
    CHECK(countLines(path, ownLine, 0) == 1);
    CHECK(countLines(path, userKey, 1) == 0);
    CHECK(countLines(path, userLine, 0) == 0);

    settingsSet(userKey, "3");
    CHECK(settingsSave());
    CHECK(countLines(path, ownLine, 0) == 1);
    CHECK(countLines(path, userLine, 0) == 1);
    CHECK(countLines(path, userKey, 1) == 1);
    CHECK(countLines(path, docLine, 0) == 1);

    /* Saving the stored value should clear the active environment override. */
    CHECK(settingsInt(deadzoneKey, 0) == 75);
    const char* override = settingsOverride(deadzoneKey);
    CHECK(override != NULL && strcmp(override, "75") == 0);
    settingsSetInt(deadzoneKey, 50);
    CHECK(settingsInt(deadzoneKey, 0) == 50);
    CHECK(settingsOverride(deadzoneKey) == NULL);
    CHECK(settingsSave());
    CHECK(countLines(path, deadzoneKey, 1) == 1);
    CHECK(countLines(path, "pad_stick_deadzone=50", 0) == 1);
    return 0;
}

static int checkWrite(const char* path) {
    describe();
    settingsSet(docKey, "1");
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 1);
    return 0;
}

static int checkRead(const char* path) {
    describe();
    CHECK(countLines(path, docLine, 0) == 1);
    const char* value = settingsGet(docKey);
    CHECK(value != NULL && strcmp(value, "1") == 0);
    settingsUnset(docKey);
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 0);
    settingsSet(docKey, "2");
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 1);
    CHECK(countLines(path, docKey, 1) == 1);
    return 0;
}

int main(int argc, char** argv) {
    CHECK(argc == 3);
    char path[1024];
    CHECK(SDL_snprintf(path, sizeof(path), "%s/settings.ini", argv[1]) < (int)sizeof(path));
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", path, 1) == 0);
    CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_DOC") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_USER") == 0);
    int failed;
    if (strcmp(argv[2], "check") == 0) {
        CHECK(SDL_setenv_unsafe("XG_PAD_STICK_DEADZONE", "75", 1) == 0);
        failed = checkOneRun(path);
    } else if (strcmp(argv[2], "write") == 0) {
        failed = checkWrite(path);
    } else if (strcmp(argv[2], "read") == 0) {
        failed = checkRead(path);
    } else {
        fprintf(stderr, "settingstest: unknown mode '%s'\n", argv[2]);
        return 2;
    }
    if (failed) {
        return 1;
    }
    printf("settingstest %s: %d checks passed\n", argv[2], checks);
    return 0;
}
