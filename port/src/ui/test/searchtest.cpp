// Exercise the production Search page without a window or device.
#include "../options.cpp"

extern "C" void startKernel() { abort(); } // The fixture never starts the game.

namespace menu {
void queueSearchTestImport();
bool searchTestImportReady();
int searchTestImportCount();
void finishSearchTestImport();
void shaderPresetRows();
}

namespace {

int failures;

void expect(bool ok, const char* description) {
    printf("%s: %s\n", ok ? "PASS" : "FAIL", description);
    failures += !ok;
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
    frame(SEARCH, "tiling desktop");
    expect(matched(DISPLAY, "display\004Picture", "Window size"), "ordinary index: tiling desktop -> Window size");
    frame(SEARCH, "slangp presets");
    expect(matched(DISPLAY, "Shaders", "Shader folder"), "ordinary index: slangp presets -> Shader folder");
    frame(SEARCH, "replacement draws");
    expect(matched(PACKS, "Pack folders", "Texture pack"), "ordinary index: replacement draws -> Texture pack");
    frame(SEARCH, "gives way");
    expect(matched(DISPLAY, "Shaders", "Movie shader"), "ordinary index: gives way -> Movie shader");

#ifdef XG_UI_SEARCH_SHADER_PROBE
    const int unavailableEdits = visibleShaderEdits(0);
    const int availableEdits = visibleShaderEdits(1);
    printf("Shader picture chain edits, compiler unavailable=%d available=%d\n", unavailableEdits, availableEdits);
    // The lane tip selects the chain for the setting's current value and the
    // disabled path field too. Only the available case takes the extra edit paths.
    expect(unavailableEdits == 2 && availableEdits == 6, "visible Shader follows lane-tip compiler branches");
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
    frame(SEARCH, "invert");
    expect(matched(CAMERA, "Camera stick", "Invert horizontal"), "invert -> Invert horizontal");
    frame(SEARCH, "camera_invert_x");
    expect(matched(CAMERA, "Camera stick", "Invert horizontal"), "camera_invert_x -> Invert horizontal");
    frame(SEARCH, "qzxv-no-such-setting");
    expect(opt::matches == 0, "nonsense query has no matches");
}

int main(int argc, char** argv) {
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_SETTINGS", "none", true);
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
    if (!movieOnly) checkSearch();
    // Run last so the scripted settings and shader state cannot affect Search.
    checkMovieShader();
#else
    (void)argc;
    (void)argv;
    checkSearch();
#endif

    ImGui::DestroyContext();
    return failures != 0;
}
