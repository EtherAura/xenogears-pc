/* The shader collection and settings file are disposable runner fixtures. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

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

static int checkStoreOverrides(const char* scratch) {
    static const char seeded[] = "fixture_alpha=10\nfixture_beta=20\n";
    static const char saved[] = "fixture_alpha=12\nfixture_beta=20\n";
    char directory[1024], path[1024];
    CHECK(SDL_snprintf(directory, sizeof(directory), "%s/store-overrides", scratch) < (int)sizeof(directory));
    CHECK(SDL_CreateDirectory(directory));
    CHECK(SDL_snprintf(path, sizeof(path), "%s/settings.ini", directory) < (int)sizeof(path));
    CHECK(SDL_SaveFile(path, seeded, sizeof(seeded) - 1));
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", path, 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_FIXTURE_ALPHA", "11", 1) == 0);
    CHECK(SDL_setenv_unsafe("XG_FIXTURE_BETA", "21", 1) == 0);

    CHECK(settingEquals("fixture_alpha", "11"));
    CHECK(overrideEquals("fixture_alpha", "11"));
    CHECK(settingEquals("fixture_beta", "21"));
    CHECK(overrideEquals("fixture_beta", "21"));

    /* Setting the stored value still suppresses this key's launch override. */
    settingsSet("fixture_alpha", "10");
    CHECK(settingEquals("fixture_alpha", "10"));
    CHECK(settingsOverride("fixture_alpha") == NULL);
    CHECK(settingEquals("fixture_beta", "21"));
    CHECK(overrideEquals("fixture_beta", "21"));

    settingsSet("fixture_alpha", "12");
    CHECK(settingsSave() == 1);
    size_t bytes;
    char* contents = SDL_LoadFile(path, &bytes);
    CHECK(contents != NULL && bytes == sizeof(saved) - 1 && memcmp(contents, saved, bytes) == 0);
    SDL_free(contents);
    printf("shaderpresettest (store overrides): %d checks passed\n", checks);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3 && strcmp(argv[2], "store-overrides") == 0) {
        return checkStoreOverrides(argv[1]);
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
