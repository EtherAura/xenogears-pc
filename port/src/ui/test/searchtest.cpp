// Exercise the production Search page without a GPU.
#include "../options.cpp"
#include "imgui_impl_sdl3.h"
#include "system/speedup.h"
#include <optional>

extern "C" void startKernel() { abort(); } // The fixture never starts the game.

namespace menu {
void queueSearchTestImport();
bool searchTestImportReady();
int searchTestImportCount();
void finishSearchTestImport();
void shaderPresetRows();
void movieShaderRows();
void resetSearchTestMenu();
int searchTestMenuFrame(SDL_Window* window);
int searchTestToggleFrame(SDL_Window* window);
ImGuiID searchTestQueryId();
}

namespace {

int failures;

void expect(bool ok, const char* description) {
    printf("%s: %s\n", ok ? "PASS" : "FAIL", description);
    failures += !ok;
}

void pushKey(SDL_Window* window, SDL_Scancode scancode, SDL_Keycode key,
             bool down, SDL_Keymod mod = SDL_KMOD_NONE) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.windowID = SDL_GetWindowID(window);
    event.key.scancode = scancode;
    event.key.key = key;
    event.key.mod = mod;
    event.key.down = down;
    expect(SDL_PushEvent(&event), "queue SDL keyboard event");
}

template <typename Check>
void withMenuWindow(Check check) {
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    const bool video = SDL_InitSubSystem(SDL_INIT_VIDEO);
    expect(video, "initialize dummy SDL video");
    if (!video) return;
    SDL_Window* window = SDL_CreateWindow("F1 Search test", 1024, 768, SDL_WINDOW_HIDDEN);
    expect(window != nullptr, "create dummy SDL window");
    if (window) {
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(ImGui::CreateContext());
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        unsigned char* pixels;
        int width, height;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ImGui_ImplSDL3_InitForOther(window);
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);

        check(window);
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        ImGui::SetCurrentContext(previous);
        SDL_DestroyWindow(window);
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

void checkSearchShortcuts() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const ImGuiIO& io = ImGui::GetIO();
        searchTestMenuFrame(window);
        pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, true, SDL_KMOD_LCTRL);
        pushKey(window, SDL_SCANCODE_F, SDLK_F, true, SDL_KMOD_LCTRL);
        expect(searchTestMenuFrame(window) == SEARCH, "Ctrl+F selects Search");
        pushKey(window, SDL_SCANCODE_F, SDLK_F, false, SDL_KMOD_LCTRL);
        pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, false);
        searchTestMenuFrame(window); // Apply the input's focus request.
        expect(searchTestMenuFrame(window) == SEARCH, "Search stays selected as capture settles");
        const ImGuiID queryId = searchTestQueryId();
        expect(queryId != 0 && ImGui::GetActiveID() == queryId && io.WantTextInput,
               "the Search query owns text input");
        expect(opt::query[0] == '\0', "the Search query starts empty");

        pushKey(window, SDL_SCANCODE_E, SDLK_E, true);
        expect(searchTestMenuFrame(window) == SEARCH, "E keydown keeps Search selected while editing");
        expect(!ImGui::IsKeyDown(ImGuiKey_GamepadR1), "editing suppresses E's synthesized R1");
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.windowID = SDL_GetWindowID(window);
        text.text.text = "e";
        expect(SDL_PushEvent(&text), "queue SDL text input");
        expect(searchTestMenuFrame(window) == SEARCH && strcmp(opt::query, "e") == 0,
               "SDL text input inserts e while Search stays selected");
        pushKey(window, SDL_SCANCODE_E, SDLK_E, false);
        searchTestMenuFrame(window);

        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
        expect(searchTestMenuFrame(window) == SEARCH && ImGui::GetActiveID() != queryId,
               "Escape ends query editing and keeps Search selected");
        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
        searchTestMenuFrame(window);
        expect(searchTestMenuFrame(window) == SEARCH && !io.WantTextInput,
               "Search stays selected after text capture clears");
        pushKey(window, SDL_SCANCODE_E, SDLK_E, true);
        expect(searchTestMenuFrame(window) == PRESETS && ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false),
               "fresh E synthesizes R1 and selects Presets after editing");
        pushKey(window, SDL_SCANCODE_E, SDLK_E, false);
        searchTestMenuFrame(window);

        // Let the existing import probe exercise a fresh Search index.
        opt::opened(false);
    });
}

void checkMenuReopen() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        // The settings store is in memory (XG_SETTINGS=none).
        const char* keys[] = {"menu_mode", "menu_reopen"};
        std::optional<std::string> previous[2];
        for (int i = 0; i < 2; ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
        }
        settingsSet("menu_mode", "full");
        settingsSetInt("menu_reopen", 1);
        resetSearchTestMenu();
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(searchTestToggleFrame(window) == STATES, "fresh menu starts at States");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        searchTestToggleFrame(window);

        // Two fresh R1 presses step through Cards to Display on the full arc.
        for (int section : {CARDS, DISPLAY}) {
            pushKey(window, SDL_SCANCODE_E, SDLK_E, true);
            searchTestToggleFrame(window);
            pushKey(window, SDL_SCANCODE_E, SDLK_E, false);
            expect(searchTestToggleFrame(window) == section,
                   section == CARDS ? "R1 selects Cards" : "Display is selected before closing");
        }

        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(searchTestToggleFrame(window) == -1, "F1 closes the menu");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        expect(searchTestToggleFrame(window) == -1, "menu stays closed after F1 release");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(searchTestToggleFrame(window) == DISPLAY, "F1 reopens at Display with menu_reopen=1");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        searchTestToggleFrame(window);
        resetSearchTestMenu();
        for (int i = 0; i < 2; ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
    });
}

#ifdef XG_UI_SEARCH_SHADER_PROBE
int compilerAvailable;
int pictureEdits;

struct MovieCombo {
    bool pickNone = false;
    bool open = false;
    int rows = 0;
    int selectedItems = 0;
    std::string preview;
    std::string selected;
};

MovieCombo* movieCombo;

void drawShaderRows() {
    using namespace menu;
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(800, 650));
    ImGui::Begin("Visible shader settings");
    opt::beginPage("shader-test", DISPLAY);
    shaderPresetRows();
    movieShaderRows();
    opt::endPage();
    ImGui::End();
    ImGui::EndFrame();
}

int visibleShaderEdits(int available) {
    compilerAvailable = available;
    pictureEdits = 0;
    drawShaderRows();
    return pictureEdits;
}

MovieCombo drawMovieCombo(bool pickNone = false) {
    MovieCombo combo;
    combo.pickNone = pickNone;
    movieCombo = &combo;
    drawShaderRows();
    movieCombo = nullptr;
    return combo;
}

void checkMovieShader() {
    constexpr char picture[] = "fixture-picture.slangp";
    constexpr char smooth[] = "builtin:movie-smooth.slangp";
    settingsSet("present_shader", picture);
    shaderChainEdit(1);
    shaderChainSetPath(smooth);
    compilerAvailable = 1;

    const char* initialSetting = settingsGet("present_movie_shader");
    expect(initialSetting && strcmp(initialSetting, smooth) == 0,
           "Movie shader starts with the built-in preset setting");
    const MovieCombo initial = drawMovieCombo();
    expect(initial.rows == 1 && initial.preview == "Smooth (built in)",
           "##movie_shader initially previews Smooth (built in)");
    expect(initial.selectedItems == 1 && initial.selected == "Smooth (built in)",
           "##movie_shader initially marks Smooth (built in) selected");

    drawMovieCombo(true);
    const char* movieSetting = settingsGet("present_movie_shader");
    expect(movieSetting && strcmp(movieSetting, "none") == 0,
           "selecting None writes present_movie_shader=none");
    const char* pictureSetting = settingsGet("present_shader");
    expect(pictureSetting && strcmp(pictureSetting, picture) == 0,
           "selecting None preserves present_shader=fixture-picture.slangp");

    const MovieCombo next = drawMovieCombo();
    expect(next.rows == 1 && next.preview == "None", "##movie_shader next previews None");
}
#endif

void frame(int section, const char* query = nullptr, bool clipped = false) {
    if (query) snprintf(menu::opt::query, sizeof menu::opt::query, "%s", query);
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(800, 650));
    ImGui::Begin("Settings");
    if (clipped) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.0f);
    menu::drawSection(section);
    if (clipped) ImGui::PopStyleVar();
    ImGui::End();
    ImGui::EndFrame();
}

bool matched(int section, const char* group, const char* label) {
    for (const auto& entry : menu::opt::entries) {
        if (entry.section == section && entry.group == group && entry.label == label &&
            menu::opt::matchesQuery(&entry, entry.label.c_str())) return menu::opt::matches > 0;
    }
    return false;
}

void printEntry(int section, const char* label) {
    for (const auto& entry : menu::opt::entries) {
        if (entry.section == section && entry.label == label) {
            printf("ENTRY %s / %s [%s]\n%s\n", entry.group.c_str(), label, entry.keys.c_str(), entry.text.c_str());
        }
    }
}

} // namespace

#ifdef XG_UI_SEARCH_SHADER_PROBE
extern "C" int __wrap_shaderChainAvailable() { return compilerAvailable; }
extern "C" void __real_shaderChainEdit(int movie);
extern "C" void __wrap_shaderChainEdit(int movie) {
    if (movie == 0) ++pictureEdits;
    __real_shaderChainEdit(movie);
}
extern "C" char* __wrap_enginePackDir(const char*, char* out, unsigned long size) {
    snprintf(out, size, "./ui-search-no-pack-folder");
    return out;
}

// Wrap the C++ skin entry points by their Linux linker symbols. Only the
// scripted Movie shader combo bypasses the real widgets.
extern "C" bool __real__ZN4skin10beginComboEPKcS1_if(const char*, const char*, ImGuiComboFlags, float);
extern "C" bool __wrap__ZN4skin10beginComboEPKcS1_if(const char* id, const char* preview,
                                                   ImGuiComboFlags flags, float width) {
    if (!movieCombo || strcmp(id, "##movie_shader") != 0)
        return __real__ZN4skin10beginComboEPKcS1_if(id, preview, flags, width);
    ++movieCombo->rows;
    movieCombo->preview = preview;
    movieCombo->open = true;
    return true;
}

extern "C" bool __real__ZN4skin9comboItemEPKcb(const char*, bool);
extern "C" bool __wrap__ZN4skin9comboItemEPKcb(const char* label, bool selected) {
    if (!movieCombo || !movieCombo->open) return __real__ZN4skin9comboItemEPKcb(label, selected);
    if (selected) {
        ++movieCombo->selectedItems;
        movieCombo->selected = label;
    }
    return movieCombo->pickNone && strcmp(label, "None") == 0;
}

extern "C" void __real__ZN4skin8endComboEv();
extern "C" void __wrap__ZN4skin8endComboEv() {
    if (movieCombo && movieCombo->open) movieCombo->open = false;
    else __real__ZN4skin8endComboEv();
}
#endif

void checkSearch() {
    using namespace menu;
    const bool baseline = SDL_getenv("XG_SEARCH_TEST_BASELINE") != nullptr;
    shaderChainEdit(1);
    shaderChainSetPath("builtin:movie-smooth.slangp"); // No device, so this only updates the in-memory selection.

    queueSearchTestImport();
    frame(SEARCH, "threshold");
    expect(baseline ? !searchTestImportReady() && searchTestImportCount() == 1
                    : searchTestImportReady() && searchTestImportCount() == 0,
           baseline ? "lane tip consumes unmatched import during first search"
                    : "first search leaves unmatched import queued");
    printEntry(CARDS, "Card in");
    printEntry(PACKS, "Texture pack");
    printEntry(DISPLAY, "Movie shader");
    frame(SEARCH, "memory card slot");
    expect(matched(CARDS, "Memory cards", "Card in"), "ordinary index: memory card slot -> Card in");
    frame(SEARCH, "previous card versions");
    expect(matched(CARDS, "Memory cards", "Backups"), "ordinary index: previous card versions -> Backups");
    frame(SEARCH, "system's sound driver");
    expect(matched(AUDIO, "Sound", "Output"), "ordinary index: system's sound driver -> Output");
    frame(SEARCH, "queue may grow");
    const auto& latencyResult = opt::firstMatch;
    expect(latencyResult.set && latencyResult.section == AUDIO && latencyResult.submenu.empty() &&
               latencyResult.group == "Sound" && latencyResult.label == "Latency ceiling",
           "ordinary index: queue may grow -> Audio > Sound > Latency ceiling");
    frame(SEARCH, "tiling desktop");
    expect(matched(DISPLAY, "display\004Picture", "Window size"), "ordinary index: tiling desktop -> Window size");
    frame(SEARCH, "slangp presets");
    expect(matched(DISPLAY, "Shaders", "Shader folder"), "ordinary index: slangp presets -> Shader folder");
    frame(SEARCH, "replacement draws");
    expect(matched(PACKS, "Pack folders", "Texture pack"), "ordinary index: replacement draws -> Texture pack");
    frame(SEARCH, "gives way");
    expect(matched(DISPLAY, "Movies", "Movie shader"), "ordinary index: gives way -> Movie shader");

    constexpr char bugFixKey[] = "original_bug_fixes";
    frame(SEARCH, bugFixKey);
    const auto* bugFixRow = opt::entryFor(GAMEPLAY, "", "Fixes", "Original-game bug fixes");
    expect(bugFixRow && bugFixRow->keys == bugFixKey && matched(GAMEPLAY, "Fixes", "Original-game bug fixes"),
           "ordinary index: original_bug_fixes -> Gameplay > Fixes > Original-game bug fixes");
    const auto* bugFixes = opt::findSpec(bugFixKey);
    expect(bugFixes && bugFixes->get && bugFixes->set, "Original-game bug fixes has spec callbacks");
    if (bugFixes && bugFixes->get && bugFixes->set) {
        expect(bugFixes->showNow() == "Off", "Original-game bug fixes starts Off");
        expect(bugFixes->showDefault() == "Off", "Original-game bug fixes defaults to Off");
        bugFixes->set(bugFixes->arg, 1);
        expect(bugFixes->showNow() == "On", "Original-game bug fixes spec reads On after enabling");
        expect(pcGameplayOriginalBugFixes() == 1, "Original-game bug fixes spec setter enables gameplay fixes");
        opt::reset(bugFixKey);
        expect(bugFixes->showNow() == "Off", "Original-game bug fixes spec reads Off after reset");
        expect(pcGameplayOriginalBugFixes() == 0, "Original-game bug fixes reset disables gameplay fixes");
    }

    constexpr char speedupKey[] = "speedup";
    frame(SEARCH, speedupKey);
    const auto* speedupRow = opt::entryFor(GAMEPLAY, "", "Speed", "Speedup");
    expect(speedupRow && speedupRow->keys == speedupKey && matched(GAMEPLAY, "Speed", "Speedup"),
           "ordinary index: speedup -> Gameplay > Speed > Speedup");
    const auto* speedup = opt::findSpec(speedupKey);
    expect(speedup && speedup->get && speedup->set, "Speedup has spec callbacks");
    if (speedup && speedup->get && speedup->set) {
        expect(speedup->count == 2 && speedup->show(0) == "Off" && speedup->show(1) == "On",
               "Speedup offers exactly Off and On");
        expect(speedup->showNow() == "Off", "Speedup starts Off");
        expect(speedup->showDefault() == "Off", "Speedup defaults to Off");
        speedup->set(speedup->arg, 1);
        expect(speedup->showNow() == "On", "Speedup spec reads On after enabling");
        expect(speedupEnabled() != 0, "Speedup spec setter enables gameplay speedup");
        opt::reset(speedupKey);
        expect(speedup->showNow() == "Off", "Speedup spec reads Off after reset");
        expect(speedupEnabled() == 0, "Speedup reset disables gameplay speedup");
        settingsUnset(speedupKey); // Restore the fixture's unset setting after checking reset.
    }

#ifdef XG_UI_SEARCH_SHADER_PROBE
    const int unavailableEdits = visibleShaderEdits(0);
    const int availableEdits = visibleShaderEdits(1);
    printf("Shader picture chain edits, compiler unavailable=%d available=%d\n", unavailableEdits, availableEdits);
    // Both branches select the chain for the setting value and path field.
    // Compiler support adds Recommended's save-eligibility check, the preset
    // status check and three selections in stateAndParams().
    expect(unavailableEdits == 2 && availableEdits == 7, "visible Shader follows compiler branches");
    compilerAvailable = 0;
#endif

    frame(CARDS);
    expect(!searchTestImportReady() && searchTestImportCount() == 1,
           baseline ? "lane tip has no import left for the visible row" : "visible Single save consumes the import");
    frame(CARDS);
    expect(searchTestImportCount() == 1, "visible Single save consumes the import exactly once");
    finishSearchTestImport();

    opt::indexReady = false;
    frame(SEARCH, "threshold", true);
    expect(opt::indexReady, "forced clipping rebuilt the index");
    if (!baseline) {
        // Every indexed row carries its settings' descriptions from the table, though no row's table
        // opened in this pass (xg-lnkr).
        int missing = 0;
        for (const auto& entry : opt::entries) {
            for (const opt::Spec* s : opt::specsOf(entry.keys.c_str())) {
                for (const char* text : s->about) {
                    if (entry.text.find(opt::hintText(tr(text))) != std::string::npos) continue;
                    if (missing++ < 5) printf("  no description: %s (%s)\n", entry.label.c_str(), s->key.c_str());
                }
            }
        }
        expect(missing == 0, "clipped index: every row carries its settings' descriptions");
        frame(SEARCH, "shimmer"); // only in Anisotropic filtering's description
        expect(matched(DISPLAY, "Quality", "Anisotropic filtering"), "clipped index: shimmer -> Anisotropic filtering");
    }
    frame(SEARCH, "threshold");
    expect(matched(CONTROLS, "Controller", "Stick dead zone") != baseline,
           baseline ? "clipped lane tip: threshold misses Stick dead zone" : "clipped index: threshold -> Stick dead zone");
    frame(SEARCH, "sensitivity");
    expect(matched(CAMERA, "Camera stick", "Horizontal speed") != baseline,
           baseline ? "clipped lane tip: sensitivity misses Horizontal speed" : "clipped index: sensitivity -> Horizontal speed");
    expect(matched(CAMERA, "Camera stick", "Vertical speed") != baseline,
           baseline ? "clipped lane tip: sensitivity misses Vertical speed" : "clipped index: sensitivity -> Vertical speed");
    frame(SEARCH, "horizontal speed");
    expect(matched(CAMERA, "Camera stick", "Horizontal speed"), "horizontal speed -> Horizontal speed");
    // Every term must match: each of these rows holds only one of the two.
    expect(!matched(CAMERA, "Camera stick", "Vertical speed"), "horizontal speed excludes Vertical speed");
    expect(!matched(CAMERA, "Camera stick", "Invert horizontal"), "horizontal speed excludes Invert horizontal");
    // Terms match in any order; leading, trailing and repeated spaces add no empty terms.
    frame(SEARCH, "  speed   horizontal  ");
    expect(matched(CAMERA, "Camera stick", "Horizontal speed"),
           "reversed, extra-spaced speed horizontal -> Horizontal speed");
    expect(!matched(CAMERA, "Camera stick", "Vertical speed"),
           "reversed, extra-spaced query still excludes Vertical speed");
    // Each term is a substring, so partial words match.
    frame(SEARCH, "horiz spee");
    expect(matched(CAMERA, "Camera stick", "Horizontal speed"), "partial horiz spee -> Horizontal speed");
    frame(SEARCH, "invert");
    expect(matched(CAMERA, "Camera stick", "Invert horizontal"), "invert -> Invert horizontal");
    frame(SEARCH, "camera_invert_x");
    expect(matched(CAMERA, "Camera stick", "Invert horizontal"), "camera_invert_x -> Invert horizontal");
    frame(SEARCH, "Camera_Invert_X");
    expect(matched(CAMERA, "Camera stick", "Invert horizontal"), "mixed-case Camera_Invert_X matches Invert horizontal");
    expect(!matched(CAMERA, "Camera stick", "Invert vertical"), "Camera_Invert_X excludes Invert vertical");
    frame(SEARCH, "qzxv-no-such-setting");
    expect(opt::matches == 0, "nonsense query has no matches");
}

int main(int argc, char** argv) {
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_SETTINGS", "none", true);
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_ORIGINAL_BUG_FIXES");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_SPEEDUP");
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_PACK_DIR", "none", true);
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1024, 768);
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    settingsSet("card1", "none");
    settingsSet("card2", "none");
    for (const char* key : {"texture_pack", "beetle_pack", "ui_packs", "portrait_packs", "glyph_packs", "sprite_packs"}) {
        settingsSet(key, "none");
    }
    settingsSet("present_shader_dir", "./build/ui-search-no-shader-folder");

#ifdef XG_UI_SEARCH_SHADER_PROBE
    const bool movieOnly = argc == 2 && strcmp(argv[1], "--movie-shader") == 0;
    if (!movieOnly) {
        checkSearchShortcuts();
        checkSearch();
    }
    // Run after Search so the scripted settings and shader state cannot affect its probes.
    checkMovieShader();
    if (!movieOnly) checkMenuReopen();
#else
    (void)argc;
    (void)argv;
    checkSearchShortcuts();
    checkSearch();
    checkMenuReopen();
#endif

    ImGui::DestroyContext();
    return failures != 0;
}
