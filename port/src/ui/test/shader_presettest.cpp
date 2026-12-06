#include "ui/shader_preset_action.h"

#include <chrono>
#include <cstdio>

static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

using menu::SavedShaderResult;
using menu::SaveShaderResult;
using menu::DeleteShaderResult;
using menu::chooseSavedShader;
using menu::deleteSavedShader;
using menu::modifyPictureShader;
using menu::savePictureShader;

static SlangParam params[] = {
    {"MASK", "", 0.75f, 0.25f, 0.0f, 1.0f, 0.0f},
    {"GAMMA", "", 2.75f, 1.5f, 1.0f, 3.0f, 0.0f},
};
static int native = 1;
static int chain = 1;
static bool loadSucceeds = true;
static std::string calls, requested, active = "previous.slangp";

const char* shaderChainPath() {
    return chain == 0 ? active.c_str() : "movie.slangp";
}

int shaderChainPasses() {
    return 1;
}

int shaderChainNative() {
    return chain == 0 ? native : 1;
}

void shaderChainEdit(int movie) {
    chain = movie;
    calls += 'E';
}

int shaderChainSetPath(const char* file) {
    calls += 'L';
    requested = file;
    if (!loadSucceeds) return 0;
    active = file;
    return 1;
}

void shaderChainResetParams() {
    calls += 'R';
    for (auto& param : params) param.value = param.def;
}

int shaderChainParamCount() {
    return SDL_arraysize(params);
}

const SlangParam* shaderChainParam(int i) {
    return &params[i];
}

void shaderChainSetParam(int i, float value) {
    calls += 'P';
    params[i].value = value;
}

void shaderChainSetNative(int on) {
    calls += 'N';
    native = on;
}

static int checkSelection(const std::string& folder, const std::string& file, const std::string& missing) {
    SettingsShaderPreset preset{};
    CHECK(settingsShaderPresetGet(0, &preset) == 1);
    CHECK(std::string(preset.name) == "Living room ### 50%");
    CHECK(preset.file == file);
    CHECK(chooseSavedShader(folder, preset) == SavedShaderResult::Loaded);
    CHECK(chain == 0 && requested == file && active == file);
    CHECK(calls == "ELRPN");
    CHECK(params[0].value == 1.0f && params[1].value == params[1].def && native == 0);
    settingsShaderPresetFree(&preset);

    calls.clear();
    CHECK(settingsShaderPresetGet(1, &preset) == 1);
    CHECK(chooseSavedShader(folder, preset) == SavedShaderResult::Loaded);
    CHECK(calls == "ELRN" && requested == file);
    CHECK(params[0].value == params[0].def && params[1].value == params[1].def && native == 1);
    settingsShaderPresetFree(&preset);

    calls.clear();
    CHECK(settingsShaderPresetGet(2, &preset) == 1);
    CHECK(std::string(preset.name) == "Moved" && preset.file == missing);
    unsigned revision = settingsRevision();
    CHECK(chooseSavedShader(folder, preset) == SavedShaderResult::Missing);
    CHECK(calls.empty() && active == file && settingsRevision() == revision);
    settingsShaderPresetFree(&preset);

    CHECK(settingsShaderPresetGet(0, &preset) == 1);
    CHECK(chooseSavedShader(folder + "/elsewhere", preset) == SavedShaderResult::Missing);
    CHECK(calls.empty() && active == file);
    loadSucceeds = false;
    CHECK(chooseSavedShader(folder, preset) == SavedShaderResult::LoadFailed);
    CHECK(calls == "EL" && requested == file);
    CHECK(params[0].value == params[0].def && params[1].value == params[1].def && native == 1);
    settingsShaderPresetFree(&preset);
    return 0;
}

static int checkSave(const std::string& folder, const std::string& file) {
    loadSucceeds = true;
    settingsSet("present_movie_shader_params", "MASK=0");
    for (int ps1 = 0; ps1 <= 1; ps1++) {
        const char* name = ps1 ? "PS1 defaults" : "My upscaled preset";
        const char* overrides = ps1 ? "" : "MASK=0.75;GAMMA=2.25";
        settingsSet("present_shader_params", overrides);
        params[0].value = ps1 ? params[0].def : 0.75f;
        params[1].value = ps1 ? params[1].def : 2.25f;
        native = ps1;
        chain = 1;
        calls.clear();
        CHECK(savePictureShader(name) == SaveShaderResult::Saved);
        CHECK(calls == "E" && active == file && native == ps1);
        CHECK(params[0].value == (ps1 ? params[0].def : 0.75f));
        CHECK(params[1].value == (ps1 ? params[1].def : 2.25f));

        // Read the new row just as Recommended does, then select it.
        SettingsShaderPreset preset{};
        CHECK(settingsShaderPresetGet(3 + ps1, &preset) == 1);
        CHECK(std::string(preset.name) == name && preset.file == file);
        CHECK(std::string(preset.params) == overrides && preset.native == ps1);
        params[0].value = 0;
        params[1].value = 3;
        native = !ps1;
        CHECK(chooseSavedShader(folder, preset) == SavedShaderResult::Loaded);
        CHECK(active == file && native == ps1);
        CHECK(params[0].value == (ps1 ? params[0].def : 0.75f));
        CHECK(params[1].value == (ps1 ? params[1].def : 2.25f));
        settingsShaderPresetFree(&preset);
    }

    const unsigned revision = settingsRevision();
    CHECK(savePictureShader("   ") == SaveShaderResult::Rejected);
    CHECK(savePictureShader("Bad\tname") == SaveShaderResult::Rejected);
    CHECK(savePictureShader("Living room ### 50%") == SaveShaderResult::Rejected);
    CHECK(savePictureShader("My upscaled preset") == SaveShaderResult::Rejected);
    active.clear();
    chain = 1;
    CHECK(savePictureShader("No picture") == SaveShaderResult::NoPicture);
    CHECK(settingsRevision() == revision);
    SettingsShaderPreset preset{};
    CHECK(settingsShaderPresetGet(5, &preset) == 0);
    CHECK(settingsShaderPresetGet(0, &preset) == 1);
    CHECK(std::string(preset.name) == "Living room ### 50%" && preset.file == file);
    CHECK(std::string(preset.params) == "MASK=4" && preset.native == 0);
    settingsShaderPresetFree(&preset);
    CHECK(settingsShaderPresetGet(3, &preset) == 1);
    CHECK(std::string(preset.name) == "My upscaled preset" && preset.file == file);
    CHECK(std::string(preset.params) == "MASK=0.75;GAMMA=2.25" && preset.native == 0);
    settingsShaderPresetFree(&preset);
    return 0;
}

static int checkModifiedEntry(unsigned index, const char* name, const std::string& file,
                              const char* overrides, int ps1) {
    SettingsShaderPreset entry{};
    CHECK(settingsShaderPresetGet(index, &entry) == 1);
    CHECK(std::string(entry.name) == name && entry.file == file);
    CHECK(std::string(entry.params) == overrides && entry.native == ps1);
    settingsShaderPresetFree(&entry);
    return 0;
}

static int checkModify(const std::string& ini, const std::string& file) {
    const char* originalName = "My upscaled preset";
    const char* renamed = "My revised picture";
    const char* overrides = "MASK=0.5;GAMMA=2.5";
    SettingsShaderPreset original{};
    CHECK(settingsShaderPresetGet(3, &original) == 1);
    active = file;
    chain = 1;
    native = 1;
    params[0].value = 0.5f;
    params[1].value = 2.5f;
    settingsSet("present_shader_params", overrides);
    calls.clear();
    CHECK(modifyPictureShader(original, originalName) == SaveShaderResult::Saved);
    CHECK(calls == "E" && active == file && native == 1);
    CHECK(params[0].value == 0.5f && params[1].value == 2.5f);
    CHECK(checkModifiedEntry(3, originalName, file, overrides, 1) == 0);
    settingsShaderPresetFree(&original);
    CHECK(settingsShaderPresetGet(3, &original) == 1);

    settingsSet("present_shader_params", "");
    params[0].value = params[0].def;
    params[1].value = params[1].def;
    native = 0;
    const unsigned revision = settingsRevision();
    CHECK(modifyPictureShader(original, "PS1 defaults") == SaveShaderResult::Rejected);
    CHECK(modifyPictureShader(original, "   ") == SaveShaderResult::Rejected);
    CHECK(modifyPictureShader(original, "Bad\tname") == SaveShaderResult::Rejected);
    CHECK(settingsRevision() == revision);
    CHECK(checkModifiedEntry(3, originalName, file, overrides, 1) == 0);
    CHECK(checkModifiedEntry(4, "PS1 defaults", file, "", 1) == 0);

    const std::string temp = ini + ".tmp";
    CHECK(SDL_CreateDirectory(temp.c_str()));
    CHECK(modifyPictureShader(original, renamed) == SaveShaderResult::WriteFailed);
    CHECK(checkModifiedEntry(3, originalName, file, overrides, 1) == 0);
    CHECK(SDL_RemovePath(temp.c_str()));

    chain = 1;
    calls.clear();
    CHECK(modifyPictureShader(original, renamed) == SaveShaderResult::Saved);
    CHECK(calls == "E" && active == file && native == 0);
    CHECK(params[0].value == params[0].def && params[1].value == params[1].def);
    CHECK(checkModifiedEntry(3, renamed, file, "", 0) == 0);
    CHECK(checkModifiedEntry(4, "PS1 defaults", file, "", 1) == 0);
    CHECK(modifyPictureShader(original, "Stale identity") == SaveShaderResult::Rejected);
    SettingsShaderPreset extra{};
    CHECK(settingsShaderPresetGet(5, &extra) == 0);
    settingsShaderPresetFree(&original);
    return 0;
}

static int checkDeleteSurvivors(const std::string& file, bool deleted) {
    CHECK(checkModifiedEntry(0, "Living room ### 50%", file, "MASK=4", 0) == 0);
    CHECK(checkModifiedEntry(1, "Defaults", file, "", 1) == 0);
    unsigned next = deleted ? 2 : 3;
    CHECK(checkModifiedEntry(next++, "My revised picture", file, "", 0) == 0);
    CHECK(checkModifiedEntry(next++, "PS1 defaults", file, "", 1) == 0);
    SettingsShaderPreset extra{};
    CHECK(settingsShaderPresetGet(next, &extra) == 0);
    return 0;
}

static int checkDelete(const char* executable, const std::string& ini, const std::string& folder,
                       const std::string& file, const std::string& missing) {
    chain = 1;
    calls.clear();
    SettingsShaderPreset target{};
    CHECK(settingsShaderPresetGet(2, &target) == 1);
    CHECK(chooseSavedShader(folder, target) == SavedShaderResult::Missing);
    const unsigned revision = settingsRevision();
    CHECK(deleteSavedShader("Unknown preset") == DeleteShaderResult::Rejected);
    const std::string temp = ini + ".tmp";
    CHECK(SDL_CreateDirectory(temp.c_str()));
    CHECK(deleteSavedShader(target.name) == DeleteShaderResult::WriteFailed);
    CHECK(settingsRevision() == revision);
    CHECK(checkModifiedEntry(2, "Moved", missing, "MASK=0", 0) == 0);
    CHECK(checkDeleteSurvivors(file, false) == 0);
    CHECK(SDL_RemovePath(temp.c_str()));
    CHECK(deleteSavedShader(target.name) == DeleteShaderResult::Deleted);
    settingsShaderPresetFree(&target);
    CHECK(checkDeleteSurvivors(file, true) == 0);
    CHECK(calls.empty() && chain == 1 && active == file && native == 0);
    CHECK(params[0].value == params[0].def && params[1].value == params[1].def);
    CHECK(std::string(settingsGet("present_shader_params")) == "");
    CHECK(std::string(settingsGet("present_movie_shader_params")) == "MASK=0");
    CHECK(!SDL_GetPathInfo(missing.c_str(), nullptr));
    size_t bytes = 0;
    void* contents = SDL_LoadFile(file.c_str(), &bytes);
    CHECK(contents != nullptr && bytes == 7 && memcmp(contents, "fixture", bytes) == 0);
    SDL_free(contents);

    // Reopen before this process exits or performs another settings write.
    const char* args[] = {executable, "--reopen-deleted", ini.c_str(), file.c_str(), nullptr};
    SDL_Process* child = SDL_CreateProcess(args, false);
    CHECK(child != nullptr);
    int code;
    CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
    SDL_DestroyProcess(child);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "--reopen-deleted") {
        CHECK(SDL_setenv_unsafe("XG_SETTINGS", argv[2], 1) == 0);
        CHECK(checkDeleteSurvivors(argv[3], true) == 0);
        std::printf("ui_shader_presettest (reopen deleted): %d checks passed\n", checks);
        return 0;
    }
    // The runner uses a disposable working directory. Keep parallel runs independent.
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string folder = "xg-ui-shader-presettest-" + std::to_string(stamp);
    const std::string ini = folder + "/settings.ini";
    const std::string shader = folder + "/Picture = Soft.slangp";
    const std::string file = folder + "/./Picture = Soft.slangp";
    const std::string missing = folder + "/Moved.slangp";
    const std::string seed = "present_shader_user_preset_0=1\tLiving room ### 50%\t" + file + "\tMASK=4\t0\n" +
                             "present_shader_user_preset_1=1\tDefaults\t" + file + "\t\t1\n" +
                             "present_shader_user_preset_2=1\tMoved\t" + missing + "\tMASK=0\t0\n";
    CHECK(SDL_CreateDirectory(folder.c_str()));
    CHECK(SDL_SaveFile(shader.c_str(), "fixture", 7));
    CHECK(SDL_SaveFile(ini.c_str(), seed.data(), seed.size()));
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", ini.c_str(), 1) == 0);
    int result = checkSelection(folder, file, missing);
    if (result == 0) result = checkSave(folder, file);
    if (result == 0) result = checkModify(ini, file);
    if (result == 0) result = checkDelete(argv[0], ini, folder, file, missing);
    CHECK(SDL_RemovePath(ini.c_str()));
    CHECK(SDL_RemovePath(shader.c_str()));
    CHECK(SDL_RemovePath(folder.c_str()));
    if (result == 0) std::printf("ui_shader_presettest: %d checks passed\n", checks);
    return result;
}
