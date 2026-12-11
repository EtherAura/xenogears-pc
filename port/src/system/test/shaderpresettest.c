/* The shader collection and settings file are disposable runner fixtures. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <unistd.h>
#endif

#include "system/settings.h"

static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

static const char* const names[] = {"Living Room (CRT) | 50%=on", "living Room (CRT) | 50%=on"};
static const char* const params[] = {"MASK=1;GAMMA=2.25", "MASK=0;SCANLINE=0.125"};
static const char renamed[] = "Evening (CRT) | 75%=on";
static const char edited[] = "MASK=0.5;GAMMA=1.75";
static const char firstKey[] = "present_shader_user_preset_0";
static const char lastKey[] = "present_shader_user_preset_2";
static const char lastName[] = "Late Night";
static const char shader[] = "# synthetic collection fixture\n";
static const char startupSettings[] = "window_width=1234\nwindow_height = 768\r\n";
static const char recoverySettings[] = "window_width=1234\n"
    "fixture_broken\n"
    "window_height=768\n";
static const char blankPresetSettings[] = "present_shader_user_preset_0=\n"
    "present_shader_user_preset_1=1\tLater\tlater.slangp\t\t0\n"
    "fixture_bool_true=YeS\n"
    "fixture_bool_false=oFf\n"
    "fixture_bool_unknown=maybe\n";
static const char legacy[] = "# keep this comment\n"
    "window_width=1234\n"
    "present_shader=active.slangp\n"
    "present_shader_params=GAMMA=1.5;MASK=3\n"
    "present_shader_preset_params=other.slangp>MASK=2\n"
    "present_shader_native=active.slangp|other.slangp\n";

static int settingEquals(const char* key, const char* expected) {
    const char* value = settingsGet(key);
    return value != NULL && strcmp(value, expected) == 0;
}

static int checkExistingSettings(void) {
    CHECK(settingEquals("window_width", "1234"));
    CHECK(settingEquals("present_shader", "active.slangp"));
    CHECK(settingEquals("present_shader_params", "GAMMA=1.5;MASK=3"));
    CHECK(settingEquals("present_shader_preset_params", "other.slangp>MASK=2"));
    CHECK(settingEquals("present_shader_native", "active.slangp|other.slangp"));
    return 0;
}

static int overrideEquals(const char* key, const char* expected) {
    const char* value = settingsOverride(key);
    return value != NULL && strcmp(value, expected) == 0;
}

static int checkPreset(unsigned index, const char* name, const char* file, const char* overrides, int native) {
    SettingsShaderPreset preset = {0};
    CHECK(settingsShaderPresetGet(index, &preset) == 1);
    CHECK(strcmp(preset.name, name) == 0);
    CHECK(strcmp(preset.file, file) == 0);
    CHECK(strcmp(preset.params, overrides) == 0);
    CHECK(preset.native == native);
    settingsShaderPresetFree(&preset);
    return 0;
}

static int checkFile(const char* path, const char* expected, size_t expectedBytes) {
    size_t bytes;
    char* contents = SDL_LoadFile(path, &bytes);
    CHECK(contents != NULL && bytes == expectedBytes && memcmp(contents, expected, bytes) == 0);
    SDL_free(contents);
    return 0;
}

static int deleteMiddle(const char* path, const char* present, const char* missing, const char* replacement) {
    CHECK(settingsShaderPresetAdd(lastName, present, "", 0));
    CHECK(settingsSave());
    size_t bytes;
    char* saved = SDL_LoadFile(path, &bytes);
    CHECK(saved != NULL);

    unsigned revision = settingsRevision();
    CHECK(!settingsShaderPresetDelete("evening (CRT) | 75%=on"));
    CHECK(settingsRevision() == revision);
    settingsPin(lastKey, "1\tPinned\tfile\t\t0");
    revision = settingsRevision();
    CHECK(!settingsShaderPresetDelete(names[1]));
    CHECK(settingsRevision() == revision);
    settingsUnpinAll();
    CHECK(checkPreset(0, renamed, replacement, edited, 1) == 0);
    CHECK(checkPreset(1, names[1], missing, params[1], 1) == 0);
    CHECK(checkPreset(2, lastName, present, "", 0) == 0);
    CHECK(settingsSave());
    CHECK(checkFile(path, saved, bytes) == 0);
    SDL_free(saved);

    CHECK(!SDL_GetPathInfo(missing, NULL));
    CHECK(settingsShaderPresetDelete(names[1]));
    CHECK(settingsSave());
    return 0;
}

static int reopenAfterDelete(const char* path, const char* present, const char* missing, const char* replacement,
                             int empty) {
    SettingsShaderPreset preset = {0};
    CHECK(checkExistingSettings() == 0);
    CHECK(checkFile(present, shader, sizeof(shader) - 1) == 0);
    CHECK(!SDL_GetPathInfo(missing, NULL));
    CHECK(!SDL_GetPathInfo(replacement, NULL));
    if (empty) {
        CHECK(settingsShaderPresetGet(0, &preset) == 0);
        CHECK(checkFile(path, legacy, sizeof(legacy) - 1) == 0);
    } else {
        CHECK(checkPreset(0, renamed, replacement, edited, 1) == 0);
        CHECK(checkPreset(1, lastName, present, "", 0) == 0);
        CHECK(settingsShaderPresetGet(2, &preset) == 0);
        CHECK(settingsShaderPresetDelete(renamed));
        CHECK(checkPreset(0, lastName, present, "", 0) == 0);
        CHECK(settingsShaderPresetDelete(lastName));
        CHECK(settingsShaderPresetGet(0, &preset) == 0);
        CHECK(settingsSave());
    }
    printf("shaderpresettest (reopen %s): %d checks passed\n", empty ? "empty" : "deleted", checks);
    return 0;
}

static int modifyPresets(const char* present, const char* replacement) {
    unsigned revision = settingsRevision();
    CHECK(!settingsShaderPresetUpdate(names[0], names[1], replacement, edited, 1));
    CHECK(!settingsShaderPresetUpdate("Unknown preset", renamed, replacement, edited, 1));
    CHECK(!settingsShaderPresetUpdate(names[0], "bad\nname", replacement, edited, 1));
    CHECK(!settingsShaderPresetUpdate(names[0], renamed, "", edited, 1));
    CHECK(!settingsShaderPresetUpdate(names[0], renamed, replacement, "MASK=1\tGAMMA=1", 1));
    CHECK(!settingsShaderPresetUpdate(names[0], renamed, replacement, edited, 2));
    CHECK(settingsRevision() == revision);

    settingsPin(firstKey, "1\tPinned\tfile\t\t0");
    revision = settingsRevision();
    CHECK(!settingsShaderPresetUpdate(names[0], renamed, replacement, edited, 1));
    CHECK(settingsRevision() == revision);
    settingsUnpinAll();
    CHECK(checkPreset(0, names[0], present, params[0], 0) == 0);

    CHECK(settingsShaderPresetUpdate(names[0], names[0], present, "", 0));
    CHECK(checkPreset(0, names[0], present, "", 0) == 0);
    CHECK(settingsShaderPresetUpdate(names[0], renamed, replacement, edited, 1));
    CHECK(settingsSave());
    return 0;
}

/* Replace the INI behind the loaded store, as a player editing it while the
 * game runs would, then require that a save with nothing pending succeeds
 * without rewriting it or leaving its temporary file behind. */
static int checkHandEditKept(const char* path, const char* tmp, const char* edit, size_t editBytes) {
    CHECK(SDL_SaveFile(path, edit, editBytes));
    CHECK(checkFile(path, edit, editBytes) == 0);
    CHECK(settingsSave() == 1);
    CHECK(checkFile(path, edit, editBytes) == 0);
    CHECK(!SDL_GetPathInfo(tmp, NULL));
    return 0;
}

static int checkStoreOverrides(const char* scratch) {
    static const char seeded[] = "fixture_alpha=10\nfixture_beta=20\n";
    static const char saved[] = "fixture_alpha=12\nfixture_beta=20\n";
    static const char handEdit1[] = "fixture_alpha=10\nfixture_beta=20\n; hand edit 1\n";
    static const char handEdit2[] = "fixture_alpha=10\nfixture_beta=20\n; hand edit 2\n";
    static const char handEdit3[] = "fixture_alpha=12\nfixture_beta=20\n; hand edit 3\n";
    char directory[1024], path[1024], tmp[1100];
    CHECK(SDL_snprintf(directory, sizeof(directory), "%s/store-overrides", scratch) < (int)sizeof(directory));
    CHECK(SDL_CreateDirectory(directory));
    CHECK(SDL_snprintf(path, sizeof(path), "%s/settings.ini", directory) < (int)sizeof(path));
    CHECK(SDL_snprintf(tmp, sizeof(tmp), "%s.tmp", path) < (int)sizeof(tmp));
    CHECK(SDL_SaveFile(path, seeded, sizeof(seeded) - 1));
    CHECK(checkFile(path, seeded, sizeof(seeded) - 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", path, 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_FIXTURE_ALPHA", "11", 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_FIXTURE_BETA", "21", 1) == 0);

    CHECK(settingEquals("fixture_alpha", "11"));
    CHECK(overrideEquals("fixture_alpha", "11"));
    CHECK(settingEquals("fixture_beta", "21"));
    CHECK(overrideEquals("fixture_beta", "21"));
    /* The store has loaded (the reads above); nothing is pending yet. */
    CHECK(checkHandEditKept(path, tmp, handEdit1, sizeof(handEdit1) - 1) == 0);

    /* Setting the stored value still suppresses this key's launch override. */
    settingsSet("fixture_alpha", "10");
    CHECK(settingEquals("fixture_alpha", "10"));
    CHECK(settingsOverride("fixture_alpha") == NULL);
    CHECK(settingEquals("fixture_beta", "21"));
    CHECK(overrideEquals("fixture_beta", "21"));
    /* ...but leaves nothing to save, as F1 re-picking the current value does. */
    CHECK(checkHandEditKept(path, tmp, handEdit2, sizeof(handEdit2) - 1) == 0);

    settingsSet("fixture_alpha", "12");
    CHECK(settingsSave() == 1);
    size_t bytes;
    char* contents = SDL_LoadFile(path, &bytes);
    CHECK(contents != NULL && bytes == sizeof(saved) - 1 && memcmp(contents, saved, bytes) == 0);
    SDL_free(contents);
    CHECK(!SDL_GetPathInfo(tmp, NULL));
    /* Once that real change is written, the next save has nothing pending. */
    CHECK(checkHandEditKept(path, tmp, handEdit3, sizeof(handEdit3) - 1) == 0);
    printf("shaderpresettest (store overrides): %d checks passed\n", checks);
    return 0;
}

#ifdef __linux__
static const char sentinelKey[] = "fixture_fileless";
static const char sentinelIni[] = "fixture_fileless=from-disk\n";

static int checkFilelessChild(const char* directory, int fileless) {
    char home[1024], data[1024], cwd[1024], path[1024];
    CHECK(SDL_snprintf(home, sizeof(home), "%s/home", directory) < (int)sizeof(home));
    CHECK(SDL_snprintf(data, sizeof(data), "%s/data", directory) < (int)sizeof(data));
    CHECK(SDL_snprintf(cwd, sizeof(cwd), "%s/cwd", directory) < (int)sizeof(cwd));
    CHECK(SDL_snprintf(path, sizeof(path), "%s/xenogears/settings.ini", data) < (int)sizeof(path));
    CHECK(SDL_setenv_unsafe("HOME", home, 1) == 0);
    CHECK(SDL_setenv_unsafe("XDG_DATA_HOME", data, 1) == 0);
    CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_FILELESS") == 0);
    CHECK(chdir(cwd) == 0);

    if (fileless) {
        CHECK(SDL_setenv_unsafe("XG_SETTINGS", "none", 1) == 0);
        CHECK(settingsPath() == NULL);
        CHECK(settingsGet(sentinelKey) == NULL);
        settingsSet(sentinelKey, "transient");
        CHECK(settingsSave() == 0);
        CHECK(settingEquals(sentinelKey, "transient"));
    } else {
        CHECK(SDL_unsetenv_unsafe("XG_SETTINGS") == 0);
        const char* resolved = settingsPath();
        CHECK(resolved != NULL && strcmp(resolved, path) == 0);
        CHECK(settingEquals(sentinelKey, "from-disk"));
    }
    printf("shaderpresettest (%s): %d checks passed\n", fileless ? "fileless" : "default path", checks);
    return 0;
}

static SDL_EnumerationResult SDLCALL countEntries(void* userdata, const char* dirname, const char* fname) {
    (void)dirname;
    (void)fname;
    ++*(unsigned*)userdata;
    return SDL_ENUM_CONTINUE;
}

static int checkFilelessStartup(const char* executable, const char* scratch) {
    char directory[1024], path[1024], sentinel[1024];
    char* absoluteScratch = realpath(scratch, NULL);
    CHECK(absoluteScratch != NULL);
    int length = SDL_snprintf(directory, sizeof(directory), "%s/fileless", absoluteScratch);
    free(absoluteScratch);
    CHECK(length >= 0 && length < (int)sizeof(directory));
    const char* dirs[] = {"", "/home", "/data", "/cwd", "/data/xenogears"};
    for (unsigned i = 0; i < SDL_arraysize(dirs); i++) {
        CHECK(SDL_snprintf(path, sizeof(path), "%s%s", directory, dirs[i]) < (int)sizeof(path));
        CHECK(SDL_CreateDirectory(path));
    }
    CHECK(SDL_snprintf(sentinel, sizeof(sentinel), "%s/data/xenogears/settings.ini", directory) <
          (int)sizeof(sentinel));
    CHECK(SDL_SaveFile(sentinel, sentinelIni, sizeof(sentinelIni) - 1));

    const char* modes[] = {"default-path", "fileless", "fileless"};
    for (unsigned i = 0; i < SDL_arraysize(modes); i++) {
        const char* args[] = {executable, directory, modes[i], NULL};
        SDL_Process* child = SDL_CreateProcess(args, false);
        CHECK(child != NULL);
        int code;
        CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
        SDL_DestroyProcess(child);

        unsigned expectedEntries[] = {3, 0, 1, 0, i < 2 ? 1 : 0};
        for (unsigned j = 0; j < SDL_arraysize(dirs); j++) {
            CHECK(SDL_snprintf(path, sizeof(path), "%s%s", directory, dirs[j]) < (int)sizeof(path));
            unsigned entries = 0;
            CHECK(SDL_EnumerateDirectory(path, countEntries, &entries));
            CHECK(entries == expectedEntries[j]);
        }
        if (i < 2) {
            CHECK(checkFile(sentinel, sentinelIni, sizeof(sentinelIni) - 1) == 0);
        } else {
            CHECK(!SDL_GetPathInfo(sentinel, NULL));
        }
        if (i == 1) {
            CHECK(SDL_RemovePath(sentinel));
        }
    }
    return 0;
}
#endif

int main(int argc, char** argv) {
#ifdef __linux__
    if (argc == 3 && strcmp(argv[2], "default-path") == 0) {
        return checkFilelessChild(argv[1], 0);
    }
    if (argc == 3 && strcmp(argv[2], "fileless") == 0) {
        return checkFilelessChild(argv[1], 1);
    }
#endif
    if (argc == 3 && strcmp(argv[2], "store-overrides") == 0) {
        return checkStoreOverrides(argv[1]);
    }
    if (argc == 3 && strcmp(argv[2], "startup-crlf") == 0) {
        CHECK(SDL_setenv_unsafe("XG_SETTINGS", argv[1], 1) == 0);
        CHECK(SDL_unsetenv_unsafe("XG_WINDOW_WIDTH") == 0);
        CHECK(SDL_unsetenv_unsafe("XG_WINDOW_HEIGHT") == 0);
        CHECK(settingEquals("window_width", "1234"));
        CHECK(settingEquals("window_height", "768"));
        printf("shaderpresettest (startup CRLF): %d checks passed\n", checks);
        return 0;
    }
    if (argc == 3 && strcmp(argv[2], "startup-ini-recovery") == 0) {
        CHECK(SDL_setenv_unsafe("XG_SETTINGS", argv[1], 1) == 0);
        CHECK(SDL_unsetenv_unsafe("XG_WINDOW_WIDTH") == 0);
        CHECK(SDL_unsetenv_unsafe("XG_WINDOW_HEIGHT") == 0);
        CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_BROKEN") == 0);
        CHECK(settingEquals("window_width", "1234"));
        CHECK(settingEquals("window_height", "768"));
        CHECK(settingsGet("fixture_broken") == NULL);
        printf("shaderpresettest (startup INI recovery): %d checks passed\n", checks);
        return 0;
    }
    if (argc == 3 && strcmp(argv[2], "startup-blank-preset") == 0) {
        CHECK(SDL_setenv_unsafe("XG_SETTINGS", argv[1], 1) == 0);
        /* Clear slots 0, 1 and 2's overrides (XG_<KEY>, settings.h). */
        for (int slot = 0; slot < 3; slot++) {
            char override[64];
            CHECK(SDL_snprintf(override, sizeof(override), "XG_PRESENT_SHADER_USER_PRESET_%d", slot)
                  < (int)sizeof(override));
            CHECK(SDL_unsetenv_unsafe(override) == 0);
        }
        CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_BOOL_TRUE") == 0);
        CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_BOOL_FALSE") == 0);
        CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_BOOL_UNKNOWN") == 0);

        SettingsShaderPreset preset = {0};
        CHECK(settingsShaderPresetGet(0, &preset) == -1);
        CHECK(checkPreset(1, "Later", "later.slangp", "", 0) == 0);
        CHECK(settingsShaderPresetGet(2, &preset) == 0);
        CHECK(settingsBool("fixture_bool_true", 0) == 1);
        CHECK(settingsBool("fixture_bool_false", 1) == 0);
        CHECK(settingEquals("fixture_bool_unknown", "maybe"));
        CHECK(settingsBool("fixture_bool_unknown", 0) == 0);
        CHECK(settingsBool("fixture_bool_unknown", 1) == 1);
        printf("shaderpresettest (startup blank preset): %d checks passed\n", checks);
        return 0;
    }
    int modified = argc == 3 && strcmp(argv[2], "reopen-modified") == 0;
    int deleted = argc == 3 && strcmp(argv[2], "reopen-deleted") == 0;
    int empty = argc == 3 && strcmp(argv[2], "reopen-empty") == 0;
    CHECK(argc == 2 || modified || deleted || empty || (argc == 3 && strcmp(argv[2], "reopen") == 0));
    char path[1024], present[1024], missing[1024], collection[1024], replacement[1024];
    CHECK(SDL_snprintf(path, sizeof(path), "%s/settings.ini", argv[1]) < (int)sizeof(path));
    CHECK(SDL_snprintf(collection, sizeof(collection), "%s/collection", argv[1]) < (int)sizeof(collection));
    CHECK(SDL_snprintf(present, sizeof(present), "%s/collection/Picture = Soft.slangp", argv[1]) < (int)sizeof(present));
    /* Keep the identifier verbatim, including the relative component. */
    CHECK(SDL_snprintf(missing, sizeof(missing), "%s/collection/./Missing.slangp", argv[1]) < (int)sizeof(missing));
    CHECK(SDL_snprintf(replacement, sizeof(replacement), "%s/collection/./Replacement = Missing.slangp", argv[1]) <
          (int)sizeof(replacement));
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", path, 1) == 0);
    if (deleted || empty) {
        return reopenAfterDelete(path, present, missing, replacement, empty);
    }

    SettingsShaderPreset preset = {0};
    if (argc == 2) {
#ifdef __linux__
        CHECK(checkFilelessStartup(argv[0], argv[1]) == 0);
#endif
        CHECK(SDL_CreateDirectory(collection));
        CHECK(SDL_SaveFile(present, shader, sizeof(shader) - 1));
        CHECK(SDL_SaveFile(path, legacy, sizeof(legacy) - 1));
        CHECK(settingsShaderPresetGet(0, &preset) == 0);
        CHECK(checkExistingSettings() == 0);
        CHECK(settingsShaderPresetAdd(names[0], present, params[0], 0));
        CHECK(settingsShaderPresetAdd(names[1], missing, params[1], 1));
        CHECK(!settingsShaderPresetAdd(names[0], missing, params[1], 1));
        CHECK(!settingsShaderPresetAdd("bad\nname", present, params[0], 0));
        CHECK(!settingsShaderPresetAdd("Bad override", present, "MASK=1\tGAMMA=1", 0));
        CHECK(checkExistingSettings() == 0);
        CHECK(settingsSave());

        const char* childArgs[] = {argv[0], argv[1], "reopen", NULL};
        SDL_Process* child = SDL_CreateProcess(childArgs, false);
        CHECK(child != NULL);
        int code;
        CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
        SDL_DestroyProcess(child);

        CHECK(modifyPresets(present, replacement) == 0);
        const char* modifiedArgs[] = {argv[0], argv[1], "reopen-modified", NULL};
        child = SDL_CreateProcess(modifiedArgs, false);
        CHECK(child != NULL);
        CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
        SDL_DestroyProcess(child);

        const char* storeArgs[] = {argv[0], argv[1], "store-overrides", NULL};
        child = SDL_CreateProcess(storeArgs, false);
        CHECK(child != NULL);
        CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
        SDL_DestroyProcess(child);

        char startupPath[1024];
        CHECK(SDL_snprintf(startupPath, sizeof(startupPath), "%s/startup-crlf.ini", argv[1]) <
              (int)sizeof(startupPath));
        CHECK(SDL_SaveFile(startupPath, startupSettings, sizeof(startupSettings) - 1));
        const char* startupArgs[] = {argv[0], startupPath, "startup-crlf", NULL};
        child = SDL_CreateProcess(startupArgs, false);
        CHECK(child != NULL);
        CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
        SDL_DestroyProcess(child);

        CHECK(SDL_snprintf(startupPath, sizeof(startupPath), "%s/startup-blank-preset.ini", argv[1]) <
              (int)sizeof(startupPath));
        CHECK(SDL_SaveFile(startupPath, blankPresetSettings, sizeof(blankPresetSettings) - 1));
        const char* blankPresetArgs[] = {argv[0], startupPath, "startup-blank-preset", NULL};
        child = SDL_CreateProcess(blankPresetArgs, false);
        CHECK(child != NULL);
        CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
        SDL_DestroyProcess(child);

        CHECK(SDL_snprintf(startupPath, sizeof(startupPath), "%s/startup-ini-recovery.ini", argv[1]) <
              (int)sizeof(startupPath));
        CHECK(SDL_SaveFile(startupPath, recoverySettings, sizeof(recoverySettings) - 1));
        const char* recoveryArgs[] = {argv[0], startupPath, "startup-ini-recovery", NULL};
        child = SDL_CreateProcess(recoveryArgs, false);
        CHECK(child != NULL);
        CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
        SDL_DestroyProcess(child);

        CHECK(deleteMiddle(path, present, missing, replacement) == 0);
        const char* phases[] = {"reopen-deleted", "reopen-empty"};
        for (unsigned i = 0; i < SDL_arraysize(phases); i++) {
            const char* args[] = {argv[0], argv[1], phases[i], NULL};
            child = SDL_CreateProcess(args, false);
            CHECK(child != NULL);
            CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
            SDL_DestroyProcess(child);
        }
    } else {
        if (modified) {
            CHECK(checkPreset(0, renamed, replacement, edited, 1) == 0);
            CHECK(!SDL_GetPathInfo(replacement, NULL));
        } else {
            CHECK(checkPreset(0, names[0], present, params[0], 0) == 0);
        }
        CHECK(checkPreset(1, names[1], missing, params[1], 1) == 0);
        CHECK(settingsShaderPresetGet(2, &preset) == 0);
        CHECK(!SDL_GetPathInfo(missing, NULL));
        size_t bytes;
        char* text = SDL_LoadFile(present, &bytes);
        CHECK(text != NULL && bytes == sizeof(shader) - 1 && memcmp(text, shader, bytes) == 0);
        SDL_free(text);
        text = SDL_LoadFile(path, &bytes);
        CHECK(text != NULL && bytes >= sizeof(legacy) - 1 && memcmp(text, legacy, sizeof(legacy) - 1) == 0);
        SDL_free(text);
        CHECK(checkExistingSettings() == 0);

        if (!modified) {
            settingsShaderPresetSelect(names[1]);
            CHECK(settingsShaderPresetSelected(names[1]));
            CHECK(!settingsShaderPresetSelected(names[0]));
            CHECK(!settingsShaderPresetSelected("living Room (CRT)"));
            CHECK(!settingsShaderPresetSelected(NULL));
            settingsShaderPresetSelect(NULL);
            CHECK(!settingsShaderPresetSelected(names[1]));

            settingsShaderPresetSelect("Stale pick");
            CHECK(settingsShaderPresetSelected("Stale pick"));
            CHECK(settingsShaderPresetAdd("Stale pick", present, "", 0));
            CHECK(checkPreset(2, "Stale pick", present, "", 0) == 0);
            CHECK(!settingsShaderPresetSelected("Stale pick"));

            settingsSet("present_shader_user_preset_2", "2\tUnknown version\tfile\tMASK=1\t0");
            CHECK(settingsShaderPresetGet(2, &preset) == -1 && preset.name == NULL);
            unsigned revision = settingsRevision();
            CHECK(!settingsShaderPresetUpdate(names[0], renamed, replacement, edited, 1));
            CHECK(!settingsShaderPresetDelete(names[0]));
            CHECK(settingsRevision() == revision);
            settingsSet("present_shader_user_preset_2", "1\tTruncated\tfile\tMASK=1");
            CHECK(settingsShaderPresetGet(2, &preset) == -1 && preset.name == NULL);
            CHECK(!settingsShaderPresetAdd("After a malformed record", present, "", 0));
            revision = settingsRevision();
            CHECK(!settingsShaderPresetUpdate(names[0], renamed, replacement, edited, 1));
            CHECK(!settingsShaderPresetDelete(names[0]));
            CHECK(settingsRevision() == revision);
            settingsSet(lastKey, settingsGet(firstKey));
            revision = settingsRevision();
            CHECK(!settingsShaderPresetDelete(names[0]));
            CHECK(settingsRevision() == revision);
            settingsSet("present_shader_user_preset_3", settingsGet(lastKey));
            settingsUnset(lastKey);
            revision = settingsRevision();
            CHECK(!settingsShaderPresetDelete(names[0]));
            CHECK(settingsRevision() == revision);
            CHECK(checkPreset(0, names[0], present, params[0], 0) == 0);
            CHECK(checkExistingSettings() == 0);
            settingsAbandon();
        } else {
            size_t savedBytes;
            char* saved = SDL_LoadFile(path, &savedBytes);
            CHECK(saved != NULL);
            settingsAbandon();
            unsigned revision = settingsRevision();
            CHECK(!settingsShaderPresetDelete(renamed));
            CHECK(settingsRevision() == revision);
            CHECK(checkPreset(0, renamed, replacement, edited, 1) == 0);
            CHECK(checkPreset(1, names[1], missing, params[1], 1) == 0);
            CHECK(!settingsSave());
            CHECK(checkFile(path, saved, savedBytes) == 0);
            SDL_free(saved);
        }
    }
    printf("shaderpresettest: %d checks passed\n", checks);
    return 0;
}
