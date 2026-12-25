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
    settingsSet("present_shader", file);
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

static int checkPresetHelpers() {
    params[0].value = params[0].max;
    params[1].value = params[1].def;
    calls.clear();
    const char* overrides = "MASK;GAMMA=x;GAMMA=inf;GAMMA=nan;NOPE=2;;MASK=4;GAMMA=0";

    CHECK(menu::paramsDiffer(overrides, false) == 1);
    CHECK(calls.empty());
    CHECK(params[0].value == params[0].max && params[1].value == params[1].def);

    CHECK(menu::paramsDiffer(overrides, true) == 1);
    CHECK(calls == "P");
    CHECK(params[0].value == params[0].max && params[1].value == params[1].min);

    CHECK(menu::samePath("a/b\\c", "a\\b/c"));
    CHECK(!menu::samePath("a/b", "a/b/"));
    CHECK(!menu::samePath("a/b", "a/bc"));
#ifndef _WIN32
    CHECK(!menu::samePath("a/B", "a/b"));
#endif

    for (auto& param : params) param.value = param.def;
    calls.clear();
    return 0;
}

// Whether the value's %.Ng is the format's only conversion: printf reads an argument nobody passed for another.
static bool onlyNumber(const std::string& format) {
    int numbers = 0;
    for (size_t i = 0; i < format.size(); i++) {
        if (format[i] != '%') continue;
        if (format[i + 1] == '%') {
            i++;
            continue;
        }
        if (format[i + 1] != '.' || !isdigit((unsigned char)format[i + 2]) || format[i + 3] != 'g') return false;
        numbers++;
    }
    return numbers == 1;
}

// A slider's whole text, in a buffer of the size ImGui prints it into.
static int checkParamFormat() {
    const std::string percents(48, '%'), over(49, 'a'), longest(127, 'b');
    const struct {
        const char* what;
        std::string name, desc;
        float value, min, max, step;
        std::string want;
    } cases[] = {
        {"1: % at the end", "P", "Overscan %", 50, 0, 100, 1, "Overscan %: 50"},
        {"1: % n", "P", "100% normal", 50, 0, 100, 1, "100% normal: 50"},
        {"1: % s", "P", "Mask 50% strength", 50, 0, 100, 1, "Mask 50% strength: 50"},
        {"1: two %", "P", "%%", 50, 0, 100, 1, "%%: 50"},
        {"1: 48 %", "P", percents, 50, 0, 100, 1, percents + ": 50"},
        {"2: four digits", "P", "Width", 1234, 0, 2000, 1, "Width: 1234"},
        {"2: a half", "P", "Shift", 100.5f, -125, 125, 0.5f, "Shift: 100.5"},
        {"2: thousandths", "P", "Radius", 12.345f, 0, 20, 0.001f, "Radius: 12.345"},
        {"3: 49 characters", "P", over, 1234, 0, 2000, 1, "1234"},
        {"3: 127 characters", "P", longest, 100.5f, -125, 125, 0.5f, "100.5"},
        {"4: hundredths", "P", "Mask strength", 0.55f, 0, 1, 0.05f, "Mask strength: 0.55"},
        {"4: between two steps", "P", "Mask strength", 0.5678f, 0, 1, 0.05f, "Mask strength: 0.568"},
        {"4: no step", "P", "Glow", 123.4f, 0, 2000, 0, "Glow: 123"},
        {"4: no description", "GAMMA_OUT", "", 2.35f, 1, 3, 0.05f, "GAMMA_OUT: 2.35"},
    };
    int wrong = 0;
    for (const auto& c : cases) {
        SlangParam p{};
        SDL_strlcpy(p.name, c.name.c_str(), sizeof(p.name));
        SDL_strlcpy(p.desc, c.desc.c_str(), sizeof(p.desc));
        p.value = p.def = c.value;
        p.min = c.min;
        p.max = c.max;
        p.step = c.step;
        const std::string format = menu::paramFormat(p);
        char got[64];
        if (onlyNumber(format)) {
            std::snprintf(got, sizeof(got), format.c_str(), p.value);
            if (got == c.want) continue;
            std::fprintf(stderr, "case %s: got \"%s\", wanted \"%s\"\n", c.what, got, c.want.c_str());
        } else {
            std::fprintf(stderr, "case %s: not printed, a stray conversion in the format \"%s\", wanted \"%s\"\n", c.what,
                         format.c_str(), c.want.c_str());
        }
        wrong++;
    }
    CHECK(wrong == 0);
    return 0;
}

// A moved slider's value: its nearest step, exactly as a file's text for it reads, or the maximum.
static int checkParamStepped() {
    int wrong = 0;
    auto check = [&](const char* what, float min, float max, float step, float given, float want) {
        SlangParam p{};
        p.min = min;
        p.max = max;
        p.step = step;
        const float got = menu::paramStepped(p, given);
        if (got == want && std::signbit(got) == std::signbit(want)) return;
        std::fprintf(stderr, "case %s: given %.9g, got %.9g, wanted %.9g\n", what, given, got, want);
        wrong++;
    };
    check("1: 80..2000 by 100", 80, 2000, 100, 2000, 2000);
    check("1: 80..2000 by 100", 80, 2000, 100, 1995, 2000);
    check("1: 80..2000 by 100", 80, 2000, 100, 1985, 1980);
    check("1: 0..1 by 0.3", 0, 1, 0.3f, 1, 1);

    // Every step of a range, all counted in units of the last decimal.
    const struct {
        const char* what;
        int min, max, step, decimals;
    } ranges[] = {
        {"2: 0..1 by 0.1", 0, 10, 1, 1},
        {"2: 0..1 by 0.05", 0, 100, 5, 2},
        {"2: 0..5 by 0.01", 0, 500, 1, 2},
        {"2: -0.3..0.3 by 0.01", -30, 30, 1, 2},
        {"2: 0..0.0002 by 0.00001", 0, 20, 1, 5},
    };
    for (const auto& r : ranges) {
        auto decimal = [&](int units) {
            char text[32];
            std::snprintf(text, sizeof(text), "%.*f", r.decimals, units / std::pow(10.0, r.decimals));
            return strtof(text, nullptr);
        };
        const float min = decimal(r.min), max = decimal(r.max), step = decimal(r.step);
        for (int units = r.min, i = 0; units <= r.max; units += r.step, i++) {
            // A drag stops beside the step: 0.4 of one below it to 0.4 above, in turn.
            const float want = decimal(units);
            const float given = std::clamp(want + (float)(i % 5 - 2) * 0.2f * step, min, max);
            check(r.what, min, max, step, given, want);
        }
    }

    check("3: 0..0.125 by 0.01", 0, 0.125f, 0.01f, 0.125f, 0.125f);
    check("3: 0.0000001..0.5 by 0.005", 0.0000001f, 0.5f, 0.005f, 0, 0.0000001f);
    check("4: no step", 0, 2000, 0, 123.456f, 123.456f);
    check("4: no step", -1, 1, 0, -0.1234567f, -0.1234567f);
    CHECK(wrong == 0);
    return 0;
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
    CHECK(!settingsShaderPresetSelected(preset.name) && !settingsShaderPresetSelected("Defaults"));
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
    // The last row chosen stays the one in use; the Modify and Delete checks act on other rows.
    CHECK(settingsShaderPresetSelected("PS1 defaults") && !settingsShaderPresetSelected("My upscaled preset"));
    return 0;
}

// Modifying or deleting an unselected row leaves the selected one alone.
static int checkOtherSelected() {
    CHECK(settingsShaderPresetSelected("PS1 defaults"));
    CHECK(!settingsShaderPresetSelected("My upscaled preset") && !settingsShaderPresetSelected("My revised picture"));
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

// A failed save leaves the list as it was, and the same name can be saved again.
static int checkFailedSave(const std::string& ini, const std::string& file) {
    const char* const results[] = {"NoPicture", "Rejected", "WriteFailed", "Saved"}; // SaveShaderResult's order
    const std::string name = "After a full disk", unsaved = "Never written", overrides = "MASK=0.25;GAMMA=1.75";
    const std::string temp = ini + ".tmp";
    int wrong = 0;
    auto check = [&](int point, const std::string& what, const std::string& got, const std::string& want) {
        if (got == want) return;
        std::fprintf(stderr, "point %d: %s: got \"%s\", wanted \"%s\"\n", point, what.c_str(), got.c_str(), want.c_str());
        wrong++;
    };
    auto save = [&](const std::string& as) { return std::string(results[(int)savePictureShader(as.c_str())]); };
    auto row = [](unsigned index) -> std::string {
        SettingsShaderPreset entry{};
        const int status = settingsShaderPresetGet(index, &entry);
        if (status != 1) return status == 0 ? "no row" : "unreadable";
        std::string text = std::string(entry.name) + " | " + entry.file + " | " + entry.params + " | " +
                           std::to_string(entry.native);
        if (settingsShaderPresetSelected(entry.name)) text += " | selected";
        settingsShaderPresetFree(&entry);
        return text;
    };

    CHECK(checkOtherSelected() == 0);
    std::string before[5];
    for (unsigned i = 0; i < 5; i++) before[i] = row(i);
    CHECK(row(5) == "no row");
    active = file;
    chain = 1;
    native = 0;
    settingsSet("present_shader_params", overrides.c_str());

    CHECK(SDL_CreateDirectory(temp.c_str()));
    check(1, "save without room", save(name), "WriteFailed");
    check(1, "row 5", row(5), "no row");
    for (unsigned i = 0; i < 5; i++) check(2, "row " + std::to_string(i), row(i), before[i]);
    CHECK(SDL_RemovePath(temp.c_str()));

    check(3, "save again", save(name), "Saved");
    int listed = 0;
    SettingsShaderPreset entry{};
    for (unsigned i = 0; settingsShaderPresetGet(i, &entry) == 1; i++) {
        listed += entry.name == name;
        settingsShaderPresetFree(&entry);
    }
    check(3, "times listed", std::to_string(listed), "1");
    check(3, "row 5", row(5), name + " | " + file + " | " + overrides + " | 0");

    CHECK(SDL_CreateDirectory(temp.c_str()));
    check(4, "save without room", save(unsaved), "WriteFailed");
    CHECK(SDL_RemovePath(temp.c_str()));
    // Another setting changes, so the file is written again.
    settingsSet("present_shader_params", "MASK=0.125");
    CHECK(settingsSave());
    char* contents = (char*)SDL_LoadFile(ini.c_str(), nullptr);
    CHECK(contents != nullptr);
    const std::string text = contents;
    SDL_free(contents);
    auto holds = [&](const std::string& part) { return text.find(part) != std::string::npos ? "in the file" : "not there"; };
    check(4, "the other setting", holds("present_shader_params=MASK=0.125\n"), "in the file");
    check(4, "the saved name", holds(name), "in the file");
    check(4, "the unsaved name", holds(unsaved), "not there");

    settingsShaderPresetDelete(unsaved.c_str()); // there only after a failure above
    CHECK(settingsShaderPresetDelete(name.c_str()));
    CHECK(settingsSave());
    for (unsigned i = 0; i < 5; i++) CHECK(row(i) == before[i]);
    CHECK(row(5) == "no row");
    CHECK(wrong == 0);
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
    CHECK(checkOtherSelected() == 0);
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
    CHECK(checkOtherSelected() == 0);
    CHECK(modifyPictureShader(original, "   ") == SaveShaderResult::Rejected);
    CHECK(checkOtherSelected() == 0);
    CHECK(modifyPictureShader(original, "Bad\tname") == SaveShaderResult::Rejected);
    CHECK(checkOtherSelected() == 0);
    CHECK(settingsRevision() == revision);
    CHECK(checkModifiedEntry(3, originalName, file, overrides, 1) == 0);
    CHECK(checkModifiedEntry(4, "PS1 defaults", file, "", 1) == 0);

    const std::string temp = ini + ".tmp";
    CHECK(SDL_CreateDirectory(temp.c_str()));
    CHECK(modifyPictureShader(original, renamed) == SaveShaderResult::WriteFailed);
    CHECK(checkOtherSelected() == 0);
    CHECK(checkModifiedEntry(3, originalName, file, overrides, 1) == 0);
    CHECK(SDL_RemovePath(temp.c_str()));

    chain = 1;
    calls.clear();
    CHECK(modifyPictureShader(original, renamed) == SaveShaderResult::Saved);
    CHECK(checkOtherSelected() == 0);
    CHECK(calls == "E" && active == file && native == 0);
    CHECK(params[0].value == params[0].def && params[1].value == params[1].def);
    CHECK(checkModifiedEntry(3, renamed, file, "", 0) == 0);
    CHECK(checkModifiedEntry(4, "PS1 defaults", file, "", 1) == 0);
    CHECK(modifyPictureShader(original, "Stale identity") == SaveShaderResult::Rejected);
    CHECK(checkOtherSelected() == 0);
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

static int checkReopenedSelection(const char* ini, const char* folder, const char* expected) {
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", ini, 1) == 0);
    // Stand in for the already initialized picture chain, using the live settings.
    active = settingsGet("present_shader");
    CHECK(std::string(settingsGet("present_shader_params")) == "MASK=0.5");
    CHECK(active == settingsGet("present_shader_native"));
    params[0].value = 0.5f;
    native = 1;
    const unsigned revision = settingsRevision();
    for (unsigned i = 0; i < 2; i++) {
        SettingsShaderPreset entry{};
        CHECK(settingsShaderPresetGet(i, &entry) == 1);
        const bool selected = std::string(entry.name) == expected;
        CHECK(menu::savedShaderInUse(folder, entry) == selected);
        if (selected) {
            CHECK(std::string(entry.params) != "MASK=0.5" && entry.native == 0);
            CHECK(!menu::savedShaderInUse("missing-folder", entry));
            active = "different.slangp";
            CHECK(!menu::savedShaderInUse(folder, entry));
            active = settingsGet("present_shader");
        }
        settingsShaderPresetFree(&entry);
    }
    CHECK(settingsRevision() == revision && calls.find_first_not_of('E') == std::string::npos);
    CHECK(params[0].value == 0.5f && native == 1);
    std::printf("ui_shader_presettest (reopen selection): %d checks passed\n", checks);
    return 0;
}

static int reopenSelection(const char* executable, const std::string& ini, const std::string& folder,
                           const char* expected) {
    const char* args[] = {executable, "--reopen-selection", ini.c_str(), folder.c_str(), expected, nullptr};
    SDL_Process* child = SDL_CreateProcess(args, false);
    CHECK(child != nullptr);
    int code;
    CHECK(SDL_WaitProcess(child, true, &code) && code == 0);
    SDL_DestroyProcess(child);
    return 0;
}

static int checkRestart(const char* executable, const std::string& ini, const std::string& folder,
                        const std::string& file) {
    SettingsShaderPreset entry{};
    CHECK(settingsShaderPresetGet(0, &entry) == 1);
    CHECK(chooseSavedShader(folder, entry) == SavedShaderResult::Loaded);
    settingsSet("present_shader_params", "MASK=0.5");
    settingsSet("present_shader_native", file.c_str());
    CHECK(settingsSave());
    CHECK(reopenSelection(executable, ini, folder, entry.name) == 0);
    CHECK(SDL_RemovePath(file.c_str()));
    CHECK(reopenSelection(executable, ini, folder, "") == 0);
    CHECK(SDL_SaveFile(file.c_str(), "fixture", 7));

    // The real picture setter writes this key even when reselecting the same file.
    settingsSet("present_shader", file.c_str());
    CHECK(settingsSave());
    CHECK(reopenSelection(executable, ini, folder, "") == 0);

    CHECK(chooseSavedShader(folder, entry) == SavedShaderResult::Loaded);
    const char* renamed = " Renamed ### 50% ";
    settingsSet("present_shader_params", "MASK=1");
    CHECK(modifyPictureShader(entry, renamed) == SaveShaderResult::Saved);
    CHECK(!settingsShaderPresetSelected(entry.name) && settingsShaderPresetSelected(renamed));
    settingsShaderPresetFree(&entry);
    // Retain runtime edits made after Modify, independent of the saved snapshot.
    settingsSet("present_shader_params", "MASK=0.5");
    CHECK(settingsSave());
    CHECK(reopenSelection(executable, ini, folder, renamed) == 0);
    const std::string temp = ini + ".tmp";
    CHECK(SDL_CreateDirectory(temp.c_str()));
    CHECK(deleteSavedShader(renamed) == DeleteShaderResult::WriteFailed);
    CHECK(settingsShaderPresetSelected(renamed));
    CHECK(SDL_RemovePath(temp.c_str()));
    CHECK(deleteSavedShader(renamed) == DeleteShaderResult::Deleted);
    CHECK(!settingsShaderPresetSelected(renamed));
    CHECK(reopenSelection(executable, ini, folder, "") == 0);
    // A settings file can still contain an identity whose row was removed by hand.
    settingsShaderPresetSelect(renamed);
    CHECK(settingsSave());
    CHECK(reopenSelection(executable, ini, folder, "") == 0);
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
    CHECK(settingsShaderPresetSelected("PS1 defaults"));
    CHECK(settingsRevision() == revision);
    CHECK(checkModifiedEntry(2, "Moved", missing, "MASK=0", 0) == 0);
    CHECK(checkDeleteSurvivors(file, false) == 0);
    CHECK(SDL_RemovePath(temp.c_str()));
    CHECK(deleteSavedShader(target.name) == DeleteShaderResult::Deleted);
    CHECK(settingsShaderPresetSelected("PS1 defaults"));
    settingsShaderPresetFree(&target);
    CHECK(checkDeleteSurvivors(file, true) == 0);
    CHECK(calls.empty() && chain == 1 && active == file && native == 0);
    // Recommended still shows the moved row in use (this reads the picture chain, so it comes after).
    SettingsShaderPreset kept{};
    CHECK(settingsShaderPresetGet(3, &kept) == 1);
    CHECK(std::string(kept.name) == "PS1 defaults" && menu::savedShaderInUse(folder, kept));
    settingsShaderPresetFree(&kept);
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
    if (argc == 5 && std::string(argv[1]) == "--reopen-selection") {
        return checkReopenedSelection(argv[2], argv[3], argv[4]);
    }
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
    int result = checkPresetHelpers();
    if (result == 0) result = checkParamFormat();
    if (result == 0) result = checkParamStepped();
    if (result == 0) result = checkSelection(folder, file, missing);
    if (result == 0) result = checkSave(folder, file);
    if (result == 0) result = checkFailedSave(ini, file);
    if (result == 0) result = checkModify(ini, file);
    if (result == 0) result = checkDelete(argv[0], ini, folder, file, missing);
    if (result == 0) result = checkRestart(argv[0], ini, folder, file);
    CHECK(SDL_RemovePath(ini.c_str()));
    CHECK(SDL_RemovePath(shader.c_str()));
    CHECK(SDL_RemovePath(folder.c_str()));
    if (result == 0) std::printf("ui_shader_presettest: %d checks passed\n", checks);
    return result;
}
