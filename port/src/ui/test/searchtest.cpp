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

#ifdef XG_UI_SEARCH_SHADER_PROBE
int compilerAvailable;
int pictureEdits;

int visibleShaderEdits(int available) {
    using namespace menu;
    compilerAvailable = available;
    pictureEdits = 0;
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(800, 650));
    ImGui::Begin("Visible shader settings");
    opt::beginPage("shader-test", DISPLAY);
    shaderPresetRows();
    opt::endPage();
    ImGui::End();
    ImGui::EndFrame();
    return pictureEdits;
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
#endif

int main() {
    using namespace menu;
    const bool baseline = SDL_getenv("XG_SEARCH_TEST_BASELINE") != nullptr;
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
    shaderChainEdit(1);
    shaderChainSetPath("builtin:movie-smooth.slangp"); // No device, so this only updates the in-memory selection.
    int failures = 0;
    auto expect = [&](bool ok, const char* description) {
        printf("%s: %s\n", ok ? "PASS" : "FAIL", description);
        failures += !ok;
    };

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

    ImGui::DestroyContext();
    return failures != 0;
}
