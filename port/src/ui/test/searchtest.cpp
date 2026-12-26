// Exercise the production Search page without a GPU.
#include "../options.cpp"
#include "../browse_path.h"
#include "../legend_input.h"
#include "../motion.h"
#include "../settings_paging.h"
#include "imgui_impl_sdl3.h"
#include "system/fieldspeed.h"
#include "system/speedup.h"
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>

extern "C" {
#include "card/card.h"
#include "cd/cd_internal.h"
#include "cd/movievideo.h"
#include "system/arena_rules.h"
#include "system/savestate.h"
#include "system/statecodec.h"
#include "system/statefile.h"
#include "system/system.h"
#include "system/uihooks.h"
#include "ui/ui.h"
}

extern "C" void startKernel() { abort(); } // The fixture never starts the game.

namespace menu {
bool arenaEnemyQuantity(ArenaEnemyTeam& team, int& quantity, int cap, const XgBeast* enemy);
bool arenaEnemyStats(ArenaEnemyTeam& team, int i, const char* name);
void queueSearchTestImport();
bool searchTestImportReady();
int searchTestImportCount();
void finishSearchTestImport();
void shaderPresetRows();
void movieShaderRows();
void resetSearchTestMenu();
void searchTestOpenSetup(bool wizard);
void searchTestRestoreInputAfterExtras();
int searchTestMenuFrame(SDL_Window* window);
int searchTestToggleFrame(SDL_Window* window);
bool searchTestLeavingFrame(SDL_Window* window);
void searchTestSetReady(bool ready);
bool searchTestTogglePending();
bool searchTestClosing();
const HelpPage* searchTestHelpPage();
bool searchTestResetWanted();
int searchTestArcTop();
ImGuiID searchTestQueryId();
ImVec2 searchTestScrollbarPoint(bool description);
LegendFamily searchTestLegendFamily();
void startSearchTestKeyCapture(int button);
void startSearchTestGamepadCapture(int button);
bool searchTestDrawnName(int button, int column, float* left, float* right, float* name, unsigned* color);
int searchTestBindingLayout();
bool searchTestBrowseFolder(int tag, const char* folder);
std::string searchTestBrowseFrom(int tag, const char* start);
std::string searchTestBrowseAs(int field, int tag, const char* start);
std::string searchTestBrowserDir();
std::vector<std::string> searchTestBrowserFiles();
std::string searchTestExportKinds();
std::string searchTestBrowsed(int tag);
bool searchTestBrowserIdle();
bool searchTestDialogEnds(int tag, const char* why);
bool searchTestDialogAnswers(int tag, const char* path);
std::string searchTestDialogFailure(int tag);
void searchTestShowCard(int slot);
std::string searchTestSavePath(int slot);
void searchTestSetSavePath(int slot, const std::string& path);
std::string searchTestCardMessage(bool failed);
std::string searchTestImagePath(int slot);
std::string searchTestImageMessage(bool failed);
void resetSearchTestCards();
void finishSearchTestBrowse();
}

namespace {

int failures;

void expect(bool ok, const char* description) {
    printf("%s: %s\n", ok ? "PASS" : "FAIL", description);
    failures += !ok;
}

// Settings a check changes, put back when it ends.
struct KeepSettings {
    std::map<std::string, std::optional<std::string>> before;

    explicit KeepSettings(std::initializer_list<const char*> keys) {
        for (const char* key : keys) {
            const char* value = settingsGet(key);
            before[key] = value ? std::optional<std::string>(value) : std::nullopt;
        }
    }
    ~KeepSettings() {
        for (const auto& [key, value] : before) {
            if (value) settingsSet(key.c_str(), value->c_str());
            else settingsUnset(key.c_str());
        }
    }
};

// A setting at its default and not kept as chosen (Subpixel geometry's default follows the resolution only then).
void restoreSetting(const menu::opt::Spec& s) {
    s.restore();
    if (s.tracked) settingsUnset(s.key.c_str());
}

void pushKey(SDL_Window* window, SDL_Scancode scancode, SDL_Keycode key,
             bool down, SDL_Keymod mod = SDL_KMOD_NONE, bool repeat = false) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.windowID = SDL_GetWindowID(window);
    event.key.scancode = scancode;
    event.key.key = key;
    event.key.mod = mod;
    event.key.down = down;
    event.key.repeat = repeat;
    expect(SDL_PushEvent(&event), "queue SDL keyboard event");
}

template <typename Draw>
void clickAt(SDL_Window* window, ImVec2 center, Draw draw) {
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = SDL_GetWindowID(window);
    motion.motion.x = center.x;
    motion.motion.y = center.y;
    expect(SDL_PushEvent(&motion), "queue SDL mouse motion");
    draw();
    for (bool down : {true, false}) {
        SDL_Event button{};
        button.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        button.button.windowID = motion.motion.windowID;
        button.button.button = SDL_BUTTON_LEFT;
        button.button.down = down;
        button.button.x = center.x;
        button.button.y = center.y;
        expect(SDL_PushEvent(&button), "queue SDL mouse button");
        draw();
    }
}

void pushGamepadButton(SDL_JoystickID device, SDL_GamepadButton button, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
    event.gbutton.which = device;
    event.gbutton.button = button;
    event.gbutton.down = down;
    expect(SDL_PushEvent(&event), "queue SDL gamepad button event");
}

template <typename Check>
void withMenuContext(SDL_Window* window, Check check) {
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
        withMenuContext(window, check);
        SDL_DestroyWindow(window);
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

void checkSearchShortcuts() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const ImGuiIO& io = ImGui::GetIO();
        searchTestMenuFrame(window);
        // Hold B before switching to the pad so the later repeat has a preceding keydown.
        pushKey(window, SDL_SCANCODE_B, SDLK_B, true);
        searchTestMenuFrame(window);
        expect(searchTestLegendFamily() == LegendFamily::KeyboardMouse, "fresh B starts with the keyboard legend");
        constexpr SDL_JoystickID syntheticPad = 1;
        pushGamepadButton(syntheticPad, SDL_GAMEPAD_BUTTON_WEST, true);
        pushGamepadButton(syntheticPad, SDL_GAMEPAD_BUTTON_WEST, false);
        searchTestMenuFrame(window);
        expect(searchTestLegendFamily() == LegendFamily::Controller, "gamepad button selects the controller legend");

        pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, true, SDL_KMOD_LCTRL);
        searchTestMenuFrame(window);
        expect(searchTestLegendFamily() == LegendFamily::Controller, "Ctrl alone keeps the controller legend");
        pushKey(window, SDL_SCANCODE_B, SDLK_B, true, SDL_KMOD_LCTRL, true);
        searchTestMenuFrame(window);
        expect(searchTestLegendFamily() == LegendFamily::Controller, "a repeated keydown keeps the controller legend");

        pushKey(window, SDL_SCANCODE_F, SDLK_F, true, SDL_KMOD_LCTRL);
        expect(searchTestMenuFrame(window) == SEARCH, "Ctrl+F selects Search");
        expect(searchTestLegendFamily() == LegendFamily::KeyboardMouse, "fresh Ctrl+F selects the keyboard legend");
        pushKey(window, SDL_SCANCODE_F, SDLK_F, false, SDL_KMOD_LCTRL);
        pushKey(window, SDL_SCANCODE_B, SDLK_B, false, SDL_KMOD_LCTRL);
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
        for (int reopen : {1, 0}) {
            settingsSetInt("menu_reopen", reopen);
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
            if (reopen) {
                expect(searchTestToggleFrame(window) == DISPLAY, "F1 reopens at Display with menu_reopen=1");
            } else {
                expect(searchTestToggleFrame(window) == STATES, "F1 reopens at States with menu_reopen=0");
            }
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            searchTestToggleFrame(window);
        }
        resetSearchTestMenu();
        for (int i = 0; i < 2; ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
    });
}

void checkCategorySectionShortcut() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* mode = settingsGet("menu_mode");
        const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
        settingsSet("menu_mode", "full");
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(draw() != -1, "F1 opens settings for the category shortcut test");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        showSetupSection(DISPLAY);
        expect(draw() == DISPLAY, "enter Display in the F1 pane");
        opt::openCategory(DISPLAY, "Quality");
        draw();
        auto qualityOpen = [] {
            const char* title = opt::submenuTitle(DISPLAY);
            return opt::inSubmenu(DISPLAY) && title && strcmp(title, tr("Quality")) == 0;
        };
        expect(qualityOpen(), "Display Quality is open before pressing E");

        pushKey(window, SDL_SCANCODE_E, SDLK_E, true);
        const int categorySection = draw();
        expect(ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false), "E synthesizes R1 inside Display Quality");
        expect(categorySection == DISPLAY && qualityOpen(), "R1 keeps Display Quality open");
        pushKey(window, SDL_SCANCODE_E, SDLK_E, false);
        draw();

        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
        draw();
        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
        expect(draw() == DISPLAY && !opt::inSubmenu(DISPLAY), "Escape returns to the Display section root");
        pushKey(window, SDL_SCANCODE_E, SDLK_E, true);
        expect(draw() == EFFECTS && ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false),
               "fresh E synthesizes R1 and advances from Display to Effects");
        pushKey(window, SDL_SCANCODE_E, SDLK_E, false);
        draw();

        opt::opened(false);
        resetSearchTestMenu();
        if (previousMode) settingsSet("menu_mode", previousMode->c_str());
        else settingsUnset("menu_mode");
    });
}

void checkCategoryEscapeRestoresTile() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* mode = settingsGet("menu_mode");
        const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
        const char* scale = settingsGet("menu_font_scale");
        const auto previousScale = scale ? std::optional<std::string>(scale) : std::nullopt;
        settingsSet("menu_mode", "full");
        settingsSetInt("menu_font_scale", 150);
        expect(SDL_SetWindowSize(window, 480, 180), "size the dummy window for a scrolling category grid");
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto press = [&](SDL_Scancode scancode, SDL_Keycode key) {
            pushKey(window, scancode, key, true);
            draw();
            pushKey(window, scancode, key, false);
            draw();
        };
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(draw() != -1, "F1 opens settings for the category Escape test");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        showSetupSection(DISPLAY);
        expect(draw() == DISPLAY, "enter the Display category grid");
        draw();

        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane != nullptr, "the Display category grid has a navigation pane");
        if (pane) {
            for (int i = 0; i < 3; ++i) press(SDL_SCANCODE_DOWN, SDLK_DOWN);
            for (int i = 0; i < 40; ++i) draw();
            const ImGuiID tileId = g.NavId;
            const auto category = opt::focusedCategory[DISPLAY];
            const ImRect tile = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
            expect(!category.empty() && g.NavWindow == pane && tileId && g.NavIdIsAlive,
                   "Down focuses a live Display category tile");
            expect(tile.Max.y + pane->Scroll.y > pane->InnerClipRect.Max.y,
                   "the lower category tile cannot fit in the pane at zero scroll");

            press(SDL_SCANCODE_RETURN, SDLK_RETURN);
            for (int i = 0; i < 40; ++i) draw();
            const char* title = opt::submenuTitle(DISPLAY);
            expect(opt::inSubmenu(DISPLAY) && title && strcmp(title, tr(category.c_str())) == 0,
                   "Enter opens the focused category from the grid");
            expect(g.NavWindow == pane && g.NavId && g.NavId != tileId && g.NavIdIsAlive,
                   "navigation settles on a live row inside the category");

            press(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            for (int i = 0; i < 40; ++i) draw();
            expect(!opt::inSubmenu(DISPLAY), "one Escape closes the category");
            expect(draw() == DISPLAY, "one Escape leaves the Display section open");
            expect(g.NavWindow == pane, "Escape returns navigation to the same pane");
            expect(g.NavId == tileId, "Escape restores the recorded category tile ID");
            expect(g.NavIdIsAlive, "the restored navigation ID is alive");
            const ImRect restored = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
            expect(pane->InnerClipRect.Contains(restored), "the restored category tile is fully visible");
            expect(pane->Scroll.y > 0.0f, "the pane scrolls down to reveal the restored tile");
        }
        opt::opened(false);
        resetSearchTestMenu();
        if (previousScale) settingsSet("menu_font_scale", previousScale->c_str());
        else settingsUnset("menu_font_scale");
        if (previousMode) settingsSet("menu_mode", previousMode->c_str());
        else settingsUnset("menu_mode");
    });
}

void checkCategoryHeaderBackRestoresTile() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* keys[] = {"menu_mouse", "menu_mode"};
        std::optional<std::string> previous[2];
        for (int i = 0; i < 2; ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
        }
        settingsSetInt("menu_mouse", 1);
        settingsSet("menu_mode", "full");
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto press = [&](SDL_Scancode scancode, SDL_Keycode key) {
            pushKey(window, scancode, key, true);
            draw();
            pushKey(window, scancode, key, false);
            draw();
        };

        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(draw() != -1, "F1 opens settings for the header Back test");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        showSetupSection(DISPLAY);
        expect(draw() == DISPLAY, "enter Display for the header Back test");
        draw();

        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        const ImGuiID firstTileId = g.NavId;
        const auto firstCategory = opt::focusedCategory[DISPLAY];
        expect(pane && firstTileId && g.NavIdIsAlive && !firstCategory.empty(),
               "the Display grid starts on a live category tile");
        if (pane) {
            press(SDL_SCANCODE_DOWN, SDLK_DOWN);
            const ImGuiID tileId = g.NavId;
            const auto category = opt::focusedCategory[DISPLAY];
            expect(g.NavWindow == pane && tileId && tileId != firstTileId && g.NavIdIsAlive &&
                       !category.empty() && category != firstCategory,
                   "Down focuses a live non-first Display category tile");
            press(SDL_SCANCODE_RETURN, SDLK_RETURN);
            draw();
            const char* title = opt::submenuTitle(DISPLAY);
            expect(opt::inCategory(DISPLAY) && title && strcmp(title, tr(category.c_str())) == 0,
                   "Enter opens the recorded Display category");
            const ImGuiID firstRowId = g.NavId;
            expect(g.NavWindow == pane && firstRowId && firstRowId != tileId && g.NavIdIsAlive,
                   "the opened category starts on a live row");
            press(SDL_SCANCODE_DOWN, SDLK_DOWN);
            expect(g.NavWindow == pane && g.NavId && g.NavId != firstRowId && g.NavIdIsAlive,
                   "Down moves to another live row inside the category");

            // Back is drawn directly, so it has no LastItemData. In a category,
            // Back is the only hint-colored text drawn above the content child.
            ImRect back(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
            const ImU32 color = ImGui::GetColorU32(skin::textHint);
            for (const ImDrawVert& vertex : pane->DrawList->VtxBuffer) {
                if (vertex.pos.y < pane->Pos.y && vertex.col == color) back.Add(vertex.pos);
            }
            const bool foundBack = back.GetWidth() > 0 && back.GetHeight() > 0;
            expect(foundBack, "locate the rendered header Back label");
            if (foundBack) {
                clickAt(window, back.GetCenter(), draw);
                expect(draw() == DISPLAY && !opt::inSubmenu(DISPLAY),
                       "header Back returns to the Display category grid");
                expect(g.NavWindow == pane && g.NavId == tileId && g.NavIdIsAlive,
                       "header Back restores the live navigation ID of the closed category tile");
            }
        }
        opt::opened(false);
        resetSearchTestMenu();
        for (int i = 0; i < 2; ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
    });
}

void checkCategorySwitchResetsPane() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* fontScale = settingsGet("menu_font_scale");
        const auto previousScale = fontScale ? std::optional<std::string>(fontScale) : std::nullopt;
        settingsSetInt("menu_font_scale", 150); // Keep both categories scrollable in the dummy window.
        expect(SDL_SetWindowSize(window, 480, 240), "size the dummy window for scrolling categories");
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(draw() != -1, "F1 opens settings for category switching");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        showSetupSection(DISPLAY);
        opt::openCategory(DISPLAY, "Quality");
        expect(draw() == DISPLAY, "open Display Quality in the F1 pane");
        draw();

        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane != nullptr, "Display has a focused settings pane");
        if (pane) {
            const ImGuiID tableId = ImHashStr("##rows0", 0, pane->GetID("display"));
            const ImGuiID geometryId = ImHashStr("##geometry_precision", 0, tableId);
            const int textureKind = PC_TEX_3D;
            const ImGuiID textureScope = ImHashData(&textureKind, sizeof(textureKind), tableId);
            const ImGuiID textureId = ImHashStr("##appearance", 0, textureScope);
            ImGui::SetNavID(geometryId, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw();
            const ImRect rect = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
            ImGui::ScrollToRectEx(pane, rect, ImGuiScrollFlags_AlwaysCenterY | ImGuiScrollFlags_NoScrollParent);
            for (int i = 0; i < 40 && pane->Scroll.y == 0.0f; ++i) {
                draw();
            }
            expect(pane->Scroll.y > 0.0f && g.NavWindow == pane && g.NavId == geometryId && g.NavIdIsAlive,
                   "Display starts scrolled with Subpixel geometry focused");

            pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, true, SDL_KMOD_LCTRL);
            draw();
            pushKey(window, SDL_SCANCODE_DOWN, SDLK_DOWN, true, SDL_KMOD_LCTRL);
            draw();
            pushKey(window, SDL_SCANCODE_DOWN, SDLK_DOWN, false, SDL_KMOD_LCTRL);
            pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, false);
            // Let the shared pane apply the scroll target and ImGui's deferred navigation result.
            for (int i = 0; i < 40; ++i) draw();
            const char* category = opt::submenuTitle(DISPLAY);
            expect(category && strcmp(category, tr("Textures and art")) == 0, "Ctrl+Down opens Textures and art");
            expect(pane->ScrollMax.y > 0.0f && pane->Scroll.y == 0.0f,
                   "category switch returns the scrollable shared pane to its top");
            expect(g.NavWindow == pane && g.NavId == textureId && g.NavIdIsAlive,
                   "category switch focuses 3D textures, the first enabled control");
        }
        opt::opened(false);
        resetSearchTestMenu();
        if (previousScale) settingsSet("menu_font_scale", previousScale->c_str());
        else settingsUnset("menu_font_scale");
    });
}

bool modalOpen(const char* name) {
    ImGuiWindow* modal = ImGui::GetTopMostPopupModal();
    return modal && strcmp(modal->Name, name) == 0;
}

void openControlsForKeyCapture(SDL_Window* window) {
    using namespace menu;
    resetSearchTestMenu();
    pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
    expect(searchTestToggleFrame(window) != -1, "F1 opens settings for keyboard capture");
    pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
    showSetupSection(CONTROLS);
    expect(searchTestToggleFrame(window) == CONTROLS, "show Controls for keyboard capture");
    searchTestToggleFrame(window); // Let the cursor settle before opening Bind.
}

void checkEscapeRepeatsAfterBind() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        constexpr int cross = 4;
        const auto original = padKey(cross, 0);
        openControlsForKeyCapture(window);
        auto draw = [&] { return searchTestToggleFrame(window); };
        ImGuiWindow* pane = GImGui->NavWindow;
        ImGuiWindow* commands = pane ? pane->ParentWindow : nullptr;
        expect(commands && GImGui->NavIdIsAlive, "Controls has focus before Escape capture");
        startSearchTestKeyCapture(cross);
        draw();
        expect(capturing() && modalOpen("Bind"), "Bind is open before Escape");

        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
        draw();
        expect(!capturing() && !modalOpen("Bind") && padKey(cross, 0) == original,
               "Escape cancels Bind without changing Cross");
        bool stayed = true;
        for (int i = 0; i < 4; ++i) {
            pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true, SDL_KMOD_NONE, true);
            stayed &= draw() == CONTROLS && GImGui->NavWindow == pane;
        }
        const ImGuiID tile = GImGui->NavId;
        pushKey(window, SDL_SCANCODE_RIGHT, SDLK_RIGHT, true);
        draw();
        pushKey(window, SDL_SCANCODE_RIGHT, SDLK_RIGHT, false);
        expect(draw() == CONTROLS && GImGui->NavWindow == pane && GImGui->NavIdIsAlive && GImGui->NavId != tile,
               "Right still moves between Controls categories while Escape is held");
        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
        stayed &= draw() == CONTROLS && GImGui->NavWindow == pane;
        expect(stayed, "Escape repeats after Bind keep the Controls pane open through release");

        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
        draw();
        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
        expect(draw() == CONTROLS && pane && GImGui->NavWindow == commands && !pane->Active,
               "fresh Escape returns from Controls to the commands");
        resetSearchTestMenu();
    });
}

// A slot's file, in the folder main() gives the save states.
std::string stateFile(int slot) {
    char path[1100];
    return stateSlotPath(slot, path, sizeof path) ? path : "";
}

std::string stateBytes(int slot) {
    std::ifstream file(stateFile(slot), std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// A made-up state of no build's: its slot is filled, and cannot be loaded.
bool writeState(const std::string& path, int number, const char* region, int engine, int disc) {
    uint8_t body[512];
    memset(body, number, sizeof body);
    StateHeader h{};
    memcpy(h.region, region, 3);
    h.engine = (uint32_t)engine;
    h.disc = (uint32_t)disc;
    snprintf(h.label, sizeof h.label, "Made-up state %d", number);
    h.savedAt = 86400 * number;
    h.bodySize = sizeof body;
    h.bodyHash = stateHash(body, sizeof body, 0);
    char why[256] = "";
    const bool written = stateFileWrite(path.c_str(), &h, nullptr, body, why, sizeof why) != 0;
    if (!written) printf("  %s: %s\n", path.c_str(), why);
    return written;
}

bool writeState(int slot) {
    return writeState(stateFile(slot), slot, "US", 0, 0);
}

// Every state file there is, by its name.
std::map<std::string, std::string> stateFiles() {
    std::map<std::string, std::string> found;
    for (const auto& entry : std::filesystem::directory_iterator(stateDir())) {
        if (entry.path().extension() != ".xgs") continue;
        std::ifstream file(entry.path(), std::ios::binary);
        found[entry.path().filename().string()] = {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }
    return found;
}

// A text as one line, however it was wrapped.
std::string oneLine(const std::string& text) {
    std::string line;
    for (const char c : text) {
        const bool space = c == ' ' || c == '\n' || c == '\r' || c == '\t';
        if (!space) line += c;
        else if (!line.empty() && line.back() != ' ') line += ' ';
    }
    return line;
}

// F1 > Save states with slots 1 to 3 filled, the cursor on slot 3.
struct StatesPage {
    SDL_Window* window;
    std::string written[STATE_SLOTS + 1]; // each slot's file as the page first showed it

    int draw() const { return menu::searchTestToggleFrame(window); }
    void tap(SDL_Scancode scancode, SDL_Keycode key, SDL_Keymod mod = SDL_KMOD_NONE) const {
        for (bool down : {true, false}) {
            pushKey(window, scancode, key, down, mod);
            draw();
        }
    }
    void confirm() const { tap(SDL_SCANCODE_RETURN, SDLK_RETURN); }
    // One frame, and the text it drew.
    std::string text() const {
        ImGuiContextHook logHook{};
        logHook.Type = ImGuiContextHookType_NewFramePost;
        logHook.Callback = [](ImGuiContext* context, ImGuiContextHook*) {
            ImGui::LogToBuffer();
            context->LogWindow = nullptr; // Keep the buffer through the end of the frame.
        };
        const ImGuiID hookId = ImGui::AddContextHook(GImGui, &logHook);
        draw();
        ImGui::RemoveContextHook(GImGui, hookId);
        const std::string log = GImGui->LogBuffer.c_str();
        ImGui::LogFinish();
        return log;
    }
    void open() {
        for (int slot = 1; slot <= STATE_SLOTS; ++slot) SDL_RemovePath(stateFile(slot).c_str());
        expect(writeState(1) && writeState(2) && writeState(3), "fill slots 1 to 3");
        for (int slot = 1; slot <= STATE_SLOTS; ++slot) written[slot] = stateBytes(slot);
        stateSelectSlot(3);
        menu::resetSearchTestMenu();
        tap(SDL_SCANCODE_F1, SDLK_F1);
        menu::showSetupSection(menu::STATES);
        expect(draw() == menu::STATES, "enter Save states in the F1 pane");
        for (int i = 0; i < 3; ++i) draw(); // Let the cursor settle on the selected slot.
        expect(saysSave(text(), 4), "Save states offers slot 4 with slots 1 to 3 filled");
    }
    void close() const {
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(draw() == -1, "F1 closes the menu over Save states");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        draw();
    }
    // F1 again: the text of the menu's first frame.
    std::string reopen() const {
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        const std::string first = text();
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        expect(draw() == menu::STATES, "F1 opens the menu at Save states again");
        return first;
    }
    void openBox() const {
        confirm();
        draw();
        expect(modalOpen("##stateslot"), "confirm on slot 3 opens its box");
    }
    void askDelete() const {
        openBox();
        tap(SDL_SCANCODE_RIGHT, SDLK_RIGHT); // from Save, as the state cannot be loaded
        confirm();
        draw();
        expect(modalOpen("##stateask"), "Delete asks about slot 3");
    }
    // Whether slots 1 to `last` still hold what was written there.
    bool kept(int last) const {
        for (int slot = 1; slot <= last; ++slot) {
            if (written[slot].empty() || stateBytes(slot) != written[slot]) return false;
        }
        return true;
    }
    static bool saysSave(const std::string& shown, int slot) {
        char label[96];
        snprintf(label, sizeof label, tr("Save to slot %d"), slot);
        return shown.find(std::string(label) + " ") != std::string::npos;
    }
    static bool saysDeleted(const std::string& shown) {
        char line[200];
        snprintf(line, sizeof line, tr("Slot %d deleted."), 3);
        return shown.find(line) != std::string::npos;
    }
};

template <typename Check>
void withStatesPage(int reopen, Check check) {
    withMenuWindow([&](SDL_Window* window) {
        using namespace menu;
        const char* keys[] = {"menu_mode", "menu_reopen"};
        std::optional<std::string> previous[2];
        for (int i = 0; i < 2; ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
        }
        const int previousSlot = stateSelectedSlot();
        settingsSet("menu_mode", "full");
        settingsSetInt("menu_reopen", reopen);

        StatesPage page{window, {}};
        page.open();
        check(page);

        if (modalOpen("##stateslot") || modalOpen("##stateask")) page.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        for (int slot = 1; slot <= STATE_SLOTS; ++slot) SDL_RemovePath(stateFile(slot).c_str());
        opt::opened(false);
        resetSearchTestMenu();
        stateSelectSlot(previousSlot);
        for (int i = 0; i < 2; ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
    });
}

void checkStateDelete() {
    withStatesPage(1, [](StatesPage& page) {
        page.askDelete();
        page.tap(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        page.confirm();
        expect(!modalOpen("##stateask") && page.kept(3), "Delete then No leaves slots 1 to 3 as they were");

        page.askDelete();
        page.confirm();
        expect(!modalOpen("##stateask") && !SDL_GetPathInfo(stateFile(3).c_str(), nullptr),
               "Delete then Yes removes slot 3's file");
        expect(page.kept(2), "Delete then Yes leaves slots 1 and 2 as they were");
        expect(StatesPage::saysDeleted(page.text()), "Delete then Yes says that slot 3 was deleted");
    });
}

// "Other versions' states" (the Android app's row, and this fixture's) counts and deletes the states that only the
// version that made them loads, savestate.h's otherVersionOnly: here slot 1's and the one kept from slot 4. Every
// other is refused for a reason of its own, or is the undo state.
void checkOtherVersionsStates() {
    using namespace menu;
#ifdef VERSION_JP
    const char* const here = "JP";
    const char* const elsewhere = "US";
#else
    const char* const here = "US";
    const char* const elsewhere = "JP";
#endif
    withStatesPage(1, [&](StatesPage& page) {
        const int engine = engineThis(), other = engine == ENGINE_ORIGINAL ? ENGINE_ENHANCED : ENGINE_ORIGINAL;
        const int disc = cdBootDiscNumber(), missing = disc == 2 ? 1 : 2;
        const std::string kept = std::string(stateDir()) + "/slot4.replaced.xgs";
        const char* const row = "Other versions' states";
        auto says = [](const std::string& shown, const char* label, int count) {
            char line[200];
            snprintf(line, sizeof line, tr(label), count);
            return oneLine(shown).find(line) != std::string::npos;
        };
        auto ask = [&] {
            opt::jump.section = STATES;
            opt::jump.label = row;
            opt::jump.scroll = true;
            page.draw();
            page.draw();
            const bool there = !opt::jump.scroll;
            opt::jump = {};
            if (there) page.confirm();
            page.draw();
            expect(there && modalOpen("##stateask"), "the button of Other versions' states asks");
        };
        page.close();
        expect(writeState(stateFile(1), 1, here, engine, disc) && writeState(stateFile(2), 2, here, other, disc) &&
                   writeState(stateFile(3), 3, elsewhere, engine, disc) &&
                   writeState(stateFile(5), 5, here, engine, missing) &&
                   writeState(stateFile(6), 6, here, engine, disc) && writeState(kept, 4, here, engine, disc) &&
                   writeState(stateFile(STATE_UNDO), 7, here, engine, disc),
               "write states that cannot be loaded, each for its reason");
        std::string damaged = stateBytes(6);
        damaged.back() ^= 1;
        expect(SDL_SaveFile(stateFile(6).c_str(), damaged.data(), damaged.size()), "damage slot 6's state");

        auto files = stateFiles();
        expect(files.size() == 7, "seven state files");
        expect(says(page.reopen(), "Delete %d that load only there", 2),
               "Other versions' states counts the two states that only another version loads");
        ask();
        expect(says(page.text(), "Delete every state that only another version can load? Your other states are kept.", 0),
               "it asks whether to delete those");
        page.tap(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        page.confirm();
        expect(!modalOpen("##stateask") && stateFiles() == files, "No deletes none");
        ask();
        page.confirm();
        files.erase("slot1.xgs");
        files.erase("slot4.replaced.xgs");
        expect(!modalOpen("##stateask") && stateFiles() == files, "Yes deletes those two and leaves the others as they were");
        std::string shown = page.text();
        expect(says(shown, "%d states deleted.", 2), "Yes says that two states were deleted");
        expect(!says(shown, row, 0), "Other versions' states is gone with the last of them");

        page.close();
        expect(writeState(stateFile(1), 1, here, engine, disc), "write slot 1's state again");
        expect(says(page.reopen(), "Delete 1 that loads only there", 1), "Other versions' states counts the one state");
        ask();
        page.confirm();
        expect(stateFiles() == files, "Yes deletes the one");
        expect(says(page.text(), "One state deleted.", 1), "Yes says that one state was deleted");
        SDL_RemovePath(stateFile(STATE_UNDO).c_str());
    });
}

// What the Save states page was doing when the menu closed is over when it opens again.
void checkStatesReopen() {
    using namespace menu;
    withStatesPage(1, [](StatesPage& page) {
        page.askDelete();
        page.close();
        page.tap(SDL_SCANCODE_F9, SDLK_F9, SDL_KMOD_LSHIFT);
        expect(stateSelectedSlot() == 2, "Shift+F9 selects slot 2 with the menu closed");
        page.reopen();
        expect(!modalOpen("##stateask"), "menu_reopen=1: the delete question is not open after a reopen");
        page.confirm(); // on whatever has the cursor: with the question open, its Yes
        expect(page.kept(3), "menu_reopen=1: confirm after a reopen deletes no state");
    });
    withStatesPage(0, [](StatesPage& page) {
        const std::string previousQuery = opt::query;
        opt::query[0] = '\0';
        page.askDelete();
        page.close();
        page.tap(SDL_SCANCODE_F9, SDLK_F9, SDL_KMOD_LSHIFT);
        page.reopen();
        expect(!modalOpen("##stateask"), "menu_reopen=0: the delete question is not open over the commands");
        pushKey(page.window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, true, SDL_KMOD_LCTRL);
        pushKey(page.window, SDL_SCANCODE_F, SDLK_F, true, SDL_KMOD_LCTRL);
        expect(page.draw() == SEARCH, "menu_reopen=0: Ctrl+F selects Search after a reopen");
        pushKey(page.window, SDL_SCANCODE_F, SDLK_F, false, SDL_KMOD_LCTRL);
        pushKey(page.window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, false);
        page.draw();
        SDL_Event letter{};
        letter.type = SDL_EVENT_TEXT_INPUT;
        letter.text.windowID = SDL_GetWindowID(page.window);
        letter.text.text = "s";
        expect(SDL_PushEvent(&letter), "queue one letter for Search");
        page.draw();
        expect(strcmp(opt::query, "s") == 0, "one letter is typed in Search");
        expect(!modalOpen("##stateask"), "menu_reopen=0: the delete question is not open over Search");
        expect(page.kept(3), "menu_reopen=0: slots 1 to 3 are as they were");
        if (modalOpen("##stateask")) page.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE); // (its page is still Search's)
        snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    });
    withStatesPage(1, [](StatesPage& page) {
        page.askDelete();
        page.confirm();
        expect(StatesPage::saysDeleted(page.text()), "slot 3 is said to be deleted before the menu closes");
        page.close();
        expect(writeState(3), "write slot 3 again with the menu closed");
        const std::string shown = page.reopen();
        expect(shown.find(tr("New save")) != std::string::npos && !StatesPage::saysDeleted(shown),
               "the page is shown without 'Slot 3 deleted.' after a reopen");
    });
    withStatesPage(1, [](StatesPage& page) {
        page.close();
        const int serial = stateSerial();
        expect(SDL_CopyFile(stateFile(3).c_str(), stateFile(4).c_str()) && stateSerial() == serial,
               "copy a state to slot 4 with the menu closed, unseen by stateSerial");
        const std::string shown = page.reopen();
        expect(StatesPage::saysSave(shown, 5) && !StatesPage::saysSave(shown, 4),
               "New save offers slot 5 after a state was copied to slot 4");
    });
    for (int reopen : {1, 0}) {
        withStatesPage(reopen, [&](StatesPage& page) {
            page.openBox();
            page.close();
            page.reopen();
            expect(!modalOpen("##stateslot") && !modalOpen("##stateask"),
                   reopen ? "menu_reopen=1: a slot's box is not open after a reopen"
                          : "menu_reopen=0: a slot's box is not open after a reopen");
            expect(page.kept(3), "a slot's box left open changes no state");
        });
    }
}

// The current folder, whole, its separator last.
std::string currentFolder() {
    char* current = SDL_GetCurrentDirectory();
    expect(current != nullptr, "read the current folder");
    const std::string folder = current ? current : "";
    SDL_free(current);
    return folder;
}

void checkHeldEscapeAfterBrowse() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const std::string folder = "build/ui-search-browse-" + std::to_string(SDL_GetTicksNS());
        std::error_code error;
        const bool created = std::filesystem::create_directories(folder, error);
        expect(created, "create a local Browse fixture folder");
        if (!created) return;

        const char* mode = settingsGet("menu_mode");
        const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
        settingsSet("menu_mode", "full");
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(draw() != -1, "F1 opens settings for Browse");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        showSetupSection(PACKS);
        opt::openCategory(PACKS, "Pack folders");
        draw();
        draw();
        ImGuiWindow* pane = GImGui->NavWindow;
        auto packFolders = [&] {
            const char* title = opt::submenuTitle(PACKS);
            return opt::inSubmenu(PACKS) && title && strcmp(title, tr("Pack folders")) == 0;
        };
        expect(pane && pane->ParentWindow && packFolders(), "Pack folders has focus before Browse");

        constexpr int spritePacks = 906; // packsSection's sprite_packs folder field.
        const std::string original = settingsGet("sprite_packs");
        expect(searchTestBrowseFolder(spritePacks, (currentFolder() + folder).c_str()),
               "request the sprite library picker in the fixture");
        expect(draw() == PACKS && modalOpen("Browse"), "Browse is open over Pack folders before Escape");
        auto drawFolders = [&] {
            const int section = draw();
            const char* value = settingsGet("sprite_packs");
            return section == PACKS && !searchTestClosing() && packFolders() && GImGui->NavWindow == pane &&
                   !modalOpen("Browse") && searchTestBrowserIdle() && value && value == original;
        };
        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
        expect(drawFolders() && ImGui::IsKeyDown(ImGuiKey_Escape),
               "Escape closes Browse and releases the picker without a path");
        bool stayed = true;
        for (int i = 0; i < 60; ++i) {
            pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true, SDL_KMOD_NONE, true);
            stayed &= drawFolders() && ImGui::IsKeyDown(ImGuiKey_Escape);
        }
        expect(stayed, "Escape repeats keep Pack folders open without a selection for 60 frames");
        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
        expect(drawFolders() && !ImGui::IsKeyDown(ImGuiKey_Escape), "Escape release keeps Pack folders open");
        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
        draw();
        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
        expect(draw() == PACKS && !opt::inSubmenu(PACKS) && GImGui->NavWindow == pane && !searchTestClosing(),
               "fresh Escape returns to the Packs section root");

        finishSearchTestBrowse();
        opt::opened(false);
        resetSearchTestMenu();
        settingsSet("sprite_packs", original.c_str());
        if (previousMode) settingsSet("menu_mode", previousMode->c_str());
        else settingsUnset("menu_mode");
        expect(SDL_RemovePath(folder.c_str()), "remove the Browse fixture folder");
    });
}

void expectPath(const std::string& got, const std::string& want, const std::string& description) {
    if (got != want) printf("  \"%s\", not \"%s\"\n", got.c_str(), want.c_str());
    expect(got == want, description.c_str());
}

void checkBrowseFromRelativeFolder() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const std::string here = currentFolder();
        const std::string scratch = "ui-search-relative-" + std::to_string(SDL_GetTicksNS());
        const std::string discs = scratch + "/discs", file = discs + "/disc1.cue";
        const bool created = !here.empty() && SDL_CreateDirectory(discs.c_str()) && SDL_SaveFile(file.c_str(), "", 0);
        expect(created, "create the relative Browse fixture");
        if (!created) return;
        const std::string current = here.substr(0, here.size() - 1);
        const std::string above = std::filesystem::path(current).parent_path().string();

        const char* mode = settingsGet("menu_mode");
        const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
        settingsSet("menu_mode", "full");
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto tap = [&](SDL_Scancode scancode, SDL_Keycode key) {
            pushKey(window, scancode, key, true);
            draw();
            pushKey(window, scancode, key, false);
            draw();
        };
        tap(SDL_SCANCODE_F1, SDLK_F1);
        showSetupSection(PACKS);
        expect(draw() == PACKS, "show Packs for the relative Browse");

        constexpr int tag = 990; // no field's: a pick stays for searchTestBrowsed
        auto open = [&](const std::string& start) {
            const std::string dir = searchTestBrowseFrom(tag, start.c_str());
            draw();
            draw(); // the cursor on the first entry
            expect(modalOpen("Browse"), "Browse is open for its start");
            return dir;
        };
        auto close = [&] {
            if (modalOpen("Browse")) tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            searchTestBrowsed(tag);
            expect(!modalOpen("Browse") && searchTestBrowserIdle(), "Browse is closed and released");
        };
        auto check = [&](const std::string& start, const std::string& dir, const std::string& up, const std::string& what) {
            expectPath(open(start), dir, "Browse starts at the whole path from " + what);
            tap(SDL_SCANCODE_RETURN, SDLK_RETURN); // the first entry
            expectPath(searchTestBrowserDir(), up, "'..' is the first entry and goes up from " + what);
            close();
            open(start);
            tap(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE);
            expectPath(searchTestBrowserDir(), up, "Backspace goes up from " + what);
            close();
        };
        check(discs, here + discs, here + scratch, "a relative folder");
        check("./" + discs, here + discs, here + scratch, "a relative folder after ./");
        check(file, here + discs, here + scratch, "a file in a relative folder");
        check(".", current, above, "'.'");
        check(scratch + "/..", current, above, "a folder and '..'");
        check(here + discs, here + discs, here + scratch, "a whole path");
        check(here + discs + "/", here + discs + "/", here + scratch, "a whole path ending in a slash");
        check(here + discs + "/missing", here + discs, here + scratch, "a missing folder below a whole path");

        // A file in the current folder, by its name alone.
        std::error_code error;
        std::filesystem::current_path(discs, error);
        expect(!error, "enter the relative Browse fixture");
        const std::string start = searchTestBrowseFrom(tag, "disc1.cue");
        std::filesystem::current_path(current, error);
        expect(!error, "leave the relative Browse fixture");
        expectPath(start, here + discs, "Browse starts at the current folder from a file in it");
        draw();
        draw();
        close();

        open(discs);
        tap(SDL_SCANCODE_UP, SDLK_UP); // from the first entry to the button above the list
        tap(SDL_SCANCODE_RETURN, SDLK_RETURN);
        expect(!modalOpen("Browse"), "'Use this folder' closes Browse");
        expectPath(searchTestBrowsed(tag), here + discs, "'Use this folder' gives the whole path");
        close();

        finishSearchTestBrowse();
        opt::opened(false);
        resetSearchTestMenu();
        if (previousMode) settingsSet("menu_mode", previousMode->c_str());
        else settingsUnset("menu_mode");
        expect(SDL_RemovePath(file.c_str()) && SDL_RemovePath(discs.c_str()) && SDL_RemovePath(scratch.c_str()),
               "remove the relative Browse fixture");
    });
}

// Memory cards is drawn only for the filter its Single save field gives Browse. It would import a pick
// made for its own tag, so the browser opens over Packs with another.
void checkSingleSaveBrowse() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const std::string here = currentFolder();
        const std::string scratch = here + "ui-search-saves-" + std::to_string(SDL_GetTicksNS());
        const char* const names[] = {"a.mcs", "B.MCS", "c.psx", "D.PSX", "e.mcd", "f.txt"};
        bool created = !here.empty() && SDL_CreateDirectory(scratch.c_str());
        for (const char* name : names) created = created && SDL_SaveFile((scratch + "/" + name).c_str(), "", 0);
        expect(created, "create the single saves' Browse fixture");
        if (!created) return;

        const char* mode = settingsGet("menu_mode");
        const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
        settingsSet("menu_mode", "full");
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto tap = [&](SDL_Scancode scancode, SDL_Keycode key) {
            pushKey(window, scancode, key, true);
            draw();
            pushKey(window, scancode, key, false);
            draw();
        };
        tap(SDL_SCANCODE_F1, SDLK_F1);
        showSetupSection(CARDS);
        expect(draw() == CARDS, "show Memory cards for Single save's filter");
        showSetupSection(PACKS);
        expect(draw() == PACKS, "show Packs for the single saves' Browse");

        constexpr int singleSave = 20; // cardsSection's Single save field.
        constexpr int tag = 990;       // no field's: a pick stays for searchTestBrowsed
        expectPath(searchTestBrowseAs(singleSave, tag, scratch.c_str()), scratch, "Browse starts at the single saves");
        draw();
        draw(); // the cursor on the first entry
        expect(modalOpen("Browse"), "Browse is open for the single saves");
        const std::vector<std::string> files = searchTestBrowserFiles();
        std::string listed;
        for (const std::string& file : files) listed += (listed.empty() ? "" : " ") + file;
        expectPath(listed, "a.mcs B.MCS c.psx D.PSX", "Single save's Browse lists the .mcs and .psx files");

        const auto save = std::find(files.begin(), files.end(), "c.psx");
        if (save != files.end()) { // else the keys would reach "System dialog..." below the list
            for (auto file = files.begin(); file <= save; ++file) tap(SDL_SCANCODE_DOWN, SDLK_DOWN); // from ".."
            tap(SDL_SCANCODE_RETURN, SDLK_RETURN);
        }
        expect(!modalOpen("Browse"), "choosing c.psx closes Browse");
        expectPath(searchTestBrowsed(tag), scratch + "/c.psx", "choosing c.psx gives its whole path");
        expectPath(searchTestBrowsed(tag), "", "c.psx is given once");
        expectPath(searchTestExportKinds(), "mcs", "Export to... offers .mcs alone");

        if (modalOpen("Browse")) tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        expect(!modalOpen("Browse") && searchTestBrowserIdle(), "the single saves' Browse is closed and released");
        finishSearchTestBrowse();
        opt::opened(false);
        resetSearchTestMenu();
        if (previousMode) settingsSet("menu_mode", previousMode->c_str());
        else settingsUnset("menu_mode");
        bool removed = true;
        for (const char* name : names) removed &= SDL_RemovePath((scratch + "/" + name).c_str());
        expect(removed && SDL_RemovePath(scratch.c_str()), "remove the single saves' Browse fixture");
    });
}

// A desktop dialog that cannot open says why at its row, until a picker starts again. No desktop dialog opens here.
void checkFailedDialog() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* mode = settingsGet("menu_mode");
        const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
        settingsSet("menu_mode", "full");
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto tap = [&](SDL_Scancode scancode, SDL_Keycode key) {
            pushKey(window, scancode, key, true);
            draw();
            pushKey(window, scancode, key, false);
            draw();
        };
        tap(SDL_SCANCODE_F1, SDLK_F1);
        showSetupSection(PACKS);
        opt::openCategory(PACKS, "Pack folders");
        draw();
        expect(draw() == PACKS && opt::inSubmenu(PACKS), "show Pack folders for the failed dialog");
        ImGuiWindow* pane = GImGui->NavWindow;
        expect(pane && pane->ParentWindow, "Pack folders has focus for the failed dialog");
        if (!pane) return;
        auto height = [&] { // The page's: a window has the size of the rows its last frame drew.
            draw();
            draw();
            return pane->ContentSize.y;
        };

        constexpr int spritePacks = 906, glyphPacks = 907; // packsSection's folder fields.
        const char* const why = "No dialog driver (fixture)";
        const std::string original = settingsGet("sprite_packs");
        const float before = height();

        expect(searchTestDialogEnds(spritePacks, nullptr), "cancel the sprite library's dialog");
        expectPath(searchTestDialogFailure(spritePacks), "", "a cancelled dialog leaves no text");
        expect(height() == before, "a cancelled dialog leaves Pack folders as it was");

        expect(searchTestDialogEnds(spritePacks, why), "fail the sprite library's dialog");
        const char* value = settingsGet("sprite_packs");
        expect(searchTestBrowserIdle() && value && value == original,
               "a failed dialog frees the picker and keeps sprite_packs");
        expect(height() > before, "a failed dialog adds its line to Pack folders");
        expectPath(searchTestDialogFailure(spritePacks), why, "the failed dialog's row has SDL's reason");
        expectPath(searchTestDialogFailure(glyphPacks), "", "another row has no reason");

        expect(searchTestBrowseFolder(spritePacks, currentFolder().c_str()), "Browse again after the failed dialog");
        expectPath(searchTestDialogFailure(spritePacks), "", "the next Browse clears the reason");
        draw();
        expect(modalOpen("Browse"), "Browse is open after the failed dialog");
        tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        expect(!modalOpen("Browse") && searchTestBrowserIdle(), "Browse after the failed dialog is closed and released");
        expect(height() == before, "Pack folders has its old height after the next Browse");

        // Memory cards: Single save's own field, and Export to..., which has the desktop's dialog alone.
        showSetupSection(CARDS);
        draw();
        expect(draw() == CARDS, "show Memory cards for the failed dialog");
        pane = GImGui->NavWindow;
        constexpr int singleSave = 20, exportTo = 21;
        for (int tag : {singleSave, exportTo}) {
            const std::string name = tag == singleSave ? "Single save's Browse" : "Export to...";
            expect(searchTestDialogEnds(tag, nullptr), ("cancel the dialog of " + name).c_str());
            const float cards = height();
            expect(searchTestDialogEnds(tag, why), ("fail the dialog of " + name).c_str());
            expectPath(searchTestDialogFailure(tag), why, "SDL's reason is kept for " + name);
            expect(height() > cards, ("Memory cards shows the reason for " + name).c_str());
        }

        finishSearchTestBrowse();
        opt::opened(false);
        resetSearchTestMenu();
        if (previousMode) settingsSet("menu_mode", previousMode->c_str());
        else settingsUnset("menu_mode");
    });
}

// The Image row: a file chosen for one slot goes into it at once with the other slot shown, and the row itself says
// how an Insert went, also when Search shows it alone. The images are made up, in the check's own folder.
void checkImageRowAnswers() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const std::string scratch = currentFolder() + "ui-search-images-" + std::to_string(SDL_GetTicksNS());
        // Names of one length: the row shows the path, which must wrap alike for each.
        const std::string one = scratch + "/one.mcd", two = scratch + "/two.mcd", third = scratch + "/new.mcd",
                          bad = scratch + "/bad.mcd";
        std::map<std::string, std::vector<unsigned char>> images;
        bool created = SDL_CreateDirectory(scratch.c_str());
        for (const std::string& path : {one, two, third}) {
            std::vector<unsigned char>& data = images[path];
            data.resize(CARD_SIZE);
            cardFormatImage(data.data());
            const std::string save = "BASLUS-00999" + path.substr(path.size() - 7, 3); // each its own
            created = created && cardCreateFile(data.data(), save.c_str(), 1, nullptr) == 1 &&
                      SDL_SaveFile(path.c_str(), data.data(), data.size());
        }
        const std::vector<unsigned char> tooShort(1000);
        created = created && SDL_SaveFile(bad.c_str(), tooShort.data(), tooShort.size());
        expect(created, "create the card images' fixture");

        const char* const keys[] = {"menu_mode", "card1", "card2"};
        std::optional<std::string> previous[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
        }
        const std::string previousQuery = opt::query;
        const bool previousChangedOnly = opt::changedOnly;
        const int previousMatches = opt::matches;
        const auto previousFirst = opt::firstMatch, previousName = opt::firstNameMatch;
        auto previousResults = std::move(opt::searchTestMatches);
        const int previousRow = opt::currentRow;
        const bool previousChanged = opt::currentChanged;
        settingsSet("menu_mode", "full");
        resetSearchTestCards();
        resetSearchTestMenu();
        auto draw = [&] {
            opt::searchTestMatches.clear();
            return searchTestToggleFrame(window);
        };
        auto tap = [&](SDL_Scancode scancode, SDL_Keycode key) {
            pushKey(window, scancode, key, true);
            draw();
            pushKey(window, scancode, key, false);
            draw();
        };
        auto insert = [&](int slot, const std::string& path) {
            char msg[1200];
            expect(cardSetSlot(slot, path.c_str(), msg, sizeof msg) != 0, "put a card in its slot");
        };
        auto holds = [&](int slot, const std::string& path) {
            const char* setting = settingsGet(slot == 0 ? "card1" : "card2");
            const std::vector<unsigned char>& data = images[path];
            return cards[slot].present && path == cards[slot].path && setting && path == setting &&
                   std::equal(data.begin(), data.end(), cards[slot].data);
        };

        constexpr int image = 10; // the Image field of Slot 1; Slot 2's is the next
        insert(0, one);
        insert(1, two);
        tap(SDL_SCANCODE_F1, SDLK_F1);
        showSetupSection(CARDS);
        draw();
        expect(draw() == CARDS && holds(0, one) && holds(1, two), "show Memory cards with an image in each slot");
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && pane->ParentWindow, "Memory cards has a focused pane for its images");
        if (created && pane) {
            auto height = [&] { // The page's, as checkFailedDialog measures it.
                draw();
                draw();
                return pane->ContentSize.y;
            };
            // How many times the page's last frame drew `text` as a message: nothing else there has its colour.
            auto timesDrawn = [&](const std::string& text, bool failed) {
                const ImU32 colour = failed ? ImGui::GetColorU32(skin::textError) : ImGui::GetColorU32(skin::textGood);
                const auto glyphs = std::count_if(text.begin(), text.end(), [](char c) { return c != ' '; });
                const auto& corners = pane->DrawList->VtxBuffer;
                const auto drawn = std::count_if(corners.begin(), corners.end(),
                                                 [&](const ImDrawVert& corner) { return corner.col == colour; });
                return glyphs == 0 ? 0.0 : drawn / (4.0 * glyphs);
            };
            auto browseForSlot1 = [&] {
                expectPath(searchTestBrowseAs(image, image, scratch.c_str()), scratch, "Browse starts at the card images");
                draw();
                draw(); // the cursor on the first entry
            };
            // By keys; the last frame here is the second after the choice at most.
            auto choose = [&](const std::string& path) {
                const std::vector<std::string> files = searchTestBrowserFiles();
                const auto file = std::find(files.begin(), files.end(), path.substr(scratch.size() + 1));
                const bool listed = modalOpen("Browse") && file != files.end();
                expect(listed, "Browse lists the card image");
                if (listed) { // else the keys would reach "System dialog..." below the list
                    for (auto at = files.begin(); at <= file; ++at) tap(SDL_SCANCODE_DOWN, SDLK_DOWN); // from ".."
                    tap(SDL_SCANCODE_RETURN, SDLK_RETURN);
                    draw();
                }
                expect(!modalOpen("Browse"), "choosing the card image closes Browse");
            };

            // Chosen for Slot 1, answered with Slot 2 shown.
            browseForSlot1();
            searchTestShowCard(1);
            choose(third);
            expect(holds(0, third), "an image chosen for Slot 1 goes into it with Slot 2 shown");
            expect(holds(1, two), "Slot 2 keeps its image");
            expect(searchTestBrowserIdle(), "the answer for Slot 1 does not wait for Slot 1 to be shown");
            expectPath(searchTestImagePath(0), third, "Slot 1's field has the image chosen for it");
            expectPath(searchTestImagePath(1), two, "Slot 2's field stays as it was");
            expect(searchTestImageMessage(false).find("slot 1: " + third) != std::string::npos,
                   "the Image row says what went into Slot 1");

            // Search with Image as its only cards row.
            searchTestShowCard(0);
            opt::changedOnly = false;
            snprintf(opt::query, sizeof opt::query, "card1");
            opt::invalidateSearchIndex();
            showSetupSection(SEARCH);
            draw();
            expect(draw() == SEARCH && g.NavWindow == pane, "show Search for the Image row");
            std::string rows;
            for (const auto& result : opt::searchTestMatches) {
                if (result.section == CARDS) rows += (rows.empty() ? "" : ", ") + std::string(result.label);
            }
            expectPath(rows, "Image", "card1 finds the Image row alone of Memory cards");

            const std::string held = cards[0].path;
            float before = height();
            browseForSlot1();
            choose(bad);
            const float refusedAlone = height() - before;
            expect(!held.empty() && holds(0, held), "a refused image leaves Slot 1 and card1 as they were");
            std::string message = searchTestImageMessage(true);
            expect(message.find(bad) != std::string::npos, "the Image row's message is a failure and names the file");
            expect(refusedAlone > 0.0f, "Search shows why the image was refused");
            expect(timesDrawn(message, true) == 1.0, "Search draws the refusal once");

            searchTestShowCard(0);
            before = height();
            browseForSlot1();
            choose(one);
            expect(holds(0, one), "Search inserts a good image into Slot 1");
            message = searchTestImageMessage(false);
            expect(message.find(one) != std::string::npos, "the Image row's message is a success and names the file");
            expect(height() > before, "Search shows that the image was inserted");
            expect(timesDrawn(message, false) == 1.0, "Search draws the success once");

            // The whole page: the field's own Insert, refused, then an Import's result and the Insert's again.
            browseForSlot1();
            choose(bad);
            showSetupSection(CARDS);
            searchTestShowCard(0);
            before = height();
            expect(draw() == CARDS && g.NavWindow == pane, "show Memory cards for a refused Insert");
            const ImGuiID table = ImHashStr("##rows0", 0, pane->GetID("cards"));
            auto press = [&](const char* field, const char* button) {
                const ImGuiID id = ImHashStr(tr(button), 0, ImHashStr(field, 0, table));
                ImGui::SetNavID(id, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                draw();
                const bool reached = g.NavWindow == pane && g.NavId == id && g.NavIdIsAlive;
                expect(reached, (std::string("the cursor is on ") + button).c_str());
                if (reached) tap(SDL_SCANCODE_RETURN, SDLK_RETURN);
            };
            press("image", "Insert");
            const float refused = height() - before;
            message = searchTestImageMessage(true);
            expect(holds(0, one) && message.find(bad) != std::string::npos, "Insert refuses the short file");
            expect(refused > 0.0f && refused == refusedAlone, "a refused Insert adds its message once to the whole page");

            searchTestSetSavePath(0, scratch + "/none.mcs");
            press("mcs", "Import");
            draw();
            expect(!searchTestCardMessage(true).empty() && searchTestImageMessage(true).empty(),
                   "a failed Import's message replaces the Image row's");
            press("image", "Insert");
            draw();
            expect(searchTestCardMessage(true).empty() && !searchTestImageMessage(true).empty(),
                   "a refused Insert's message replaces the Import's");
            expect(height() - before == refused, "the whole page has the refused Insert's message alone");
            if (modalOpen("Browse")) tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        }

        insert(0, "none");
        insert(1, "none");
        finishSearchTestBrowse();
        resetSearchTestCards();
        opt::opened(false);
        resetSearchTestMenu();
        snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
        opt::changedOnly = previousChangedOnly;
        opt::matches = previousMatches;
        opt::firstMatch = previousFirst;
        opt::firstNameMatch = previousName;
        opt::searchTestMatches = std::move(previousResults);
        opt::currentRow = previousRow;
        opt::currentChanged = previousChanged;
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
        std::error_code error;
        std::filesystem::remove_all(scratch, error);
        expect(!error && !std::filesystem::exists(scratch, error), "remove the card images' fixture");
    });
}

// Memory cards keeps the picked save by its name, and Export to... writes the save it was asked for. Slot 1's card
// is in memory alone, with made-up saves; every export goes to the check's own folder.
void checkCardPickByName() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const std::string scratch = currentFolder() + "ui-search-cards-" + std::to_string(SDL_GetTicksNS());
        const bool created = SDL_CreateDirectory(scratch.c_str());
        expect(created, "create the card fixture folder");
        if (!created) return;

        const char* const keys[] = {"menu_mode", "card1"};
        std::optional<std::string> previous[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
        }
        settingsSet("menu_mode", "full");
        resetSearchTestCards();
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto tap = [&](SDL_Scancode scancode, SDL_Keycode key) {
            pushKey(window, scancode, key, true);
            draw();
            pushKey(window, scancode, key, false);
            draw();
        };

        const std::string a = "BASLUS-00999AAA", b = "BASLUS-00999BBB", n = "BASLUS-00999NNN";
        auto insert = [&](const std::string& path) {
            char msg[1200];
            const bool ok = cardSetSlot(0, path.c_str(), msg, sizeof msg) != 0;
            expect(ok, "change the card in Slot 1");
        };
        // A save of one block, all of it its name's last letter; the block it took, the lowest free one.
        auto create = [&](const std::string& name) {
            const int block = cardCreateFile(cards[0].data, name.c_str(), 1, nullptr);
            if (block) memset(cards[0].data + block * CARD_BLOCK, name.back(), CARD_BLOCK);
            return block;
        };
        auto erase = [&](const std::string& name) {
            const int block = cardFindFile(cards[0].data, name.c_str());
            if (block) cardDeleteFile(cards[0].data, block, nullptr);
            return block;
        };
        // A new card with A and B from block `first`, 1 or 2, on.
        auto deal = [&](int first) {
            insert(scratch + "/card.mcd");
            if (first == 2) create(n);
            const bool dealt = create(a) == first && create(b) == first + 1 && (first == 1 || erase(n) == 1);
            expect(dealt, "put saves A and B on the card");
            searchTestShowCard(0);
            draw();
        };
        // What an exported file holds: its save's name and the letter its block is full of; "" for no file.
        auto held = [](const std::string& file) {
            size_t size = 0;
            auto* data = static_cast<unsigned char*>(SDL_LoadFile(file.c_str(), &size));
            if (!data) return std::string();
            std::string what = "not one save of one block";
            if (size == CARD_FRAME + CARD_BLOCK) {
                const unsigned char letter = data[CARD_FRAME];
                const bool whole = std::all_of(data + CARD_FRAME, data + size, [&](unsigned char c) { return c == letter; });
                what = std::string(reinterpret_cast<char*>(data) + 0x0A) + (whole ? " " : " not all ") + char(letter);
            }
            SDL_free(data);
            return what;
        };
        const std::string wantA = a + " A";

        tap(SDL_SCANCODE_F1, SDLK_F1);
        showSetupSection(CARDS);
        draw();
        expect(draw() == CARDS, "show Memory cards for its saves");
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && pane->ParentWindow, "Memory cards has a focused pane");
        if (pane) {
            const ImGuiID rows = ImHashStr("##rows0", 0, pane->GetID("cards"));
            auto press = [&](ImGuiID id, const std::string& what) {
                ImGui::SetNavID(id, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                draw();
                const bool reached = g.NavWindow == pane && g.NavId == id && g.NavIdIsAlive;
                expect(reached, ("the cursor is on " + what).c_str());
                if (reached) tap(SDL_SCANCODE_RETURN, SDLK_RETURN);
            };
            auto pick = [&](int row, const std::string& name) {
                const ImGuiID saves = ImHashStr("saves", 0, rows);
                press(ImHashStr(name.c_str(), 0, ImHashData(&row, sizeof row, saves)), "the row of " + name);
                const std::string field = searchTestSavePath(0), file = name + ".mcs";
                expect(field.size() >= file.size() && field.compare(field.size() - file.size(), file.size(), file) == 0,
                       ("choosing the row picks " + name).c_str());
            };
            // The field first: a pick suggests a file in the player's own folder.
            auto exportHere = [&](const std::string& file) {
                searchTestSetSavePath(0, file);
                draw();
                const bool safe = searchTestSavePath(0) == file;
                expect(safe, "the field holds the fixture's file");
                if (safe) press(ImHashStr(tr("Export to this file"), 0, rows), "Export to this file");
            };
            auto askExport = [&] { press(ImHashStr(tr("Export to..."), 0, rows), "Export to..."); };
            auto answer = [&](const std::string& file) {
                expect(searchTestDialogAnswers(21, file.c_str()), "answer the dialog of Export to...");
                draw();
                draw();
                expect(searchTestBrowserIdle(), "the answer is taken");
            };

            deal(2);
            pick(0, a);
            expect(create(n) == 1, "save N appears in block 1, before A");
            draw();
            std::string file = scratch + "/moved.mcs";
            exportHere(file);
            expectPath(held(file), wantA, "Export to this file writes A after another save moved its row");

            deal(1);
            pick(0, a);
            expect(erase(a) == 1 && create(n) == 1, "save N takes A's block");
            draw();
            file = scratch + "/replaced.mcs";
            exportHere(file);
            expectPath(held(file), "", "Export to this file writes nothing once A is gone");
            pick(0, n);
            exportHere(file);
            expectPath(held(file), n + " N", "Export to this file writes N once it is picked");

            for (const bool again : {false, true}) {
                const std::string when = again ? "after B is picked and asked for too" : "after B is picked";
                deal(2);
                pick(0, a);
                askExport();
                pick(1, b);
                if (again) askExport(); // refused: the first dialog is still open
                file = scratch + (again ? "/again.mcs" : "/asked.mcs");
                answer(file);
                expectPath(held(file), wantA, "Export to... writes A " + when);
                expectPath(searchTestSavePath(0), file, "the chosen file is in the field " + when);
            }

            deal(2);
            pick(0, a);
            askExport();
            searchTestShowCard(1);
            const std::string other = scratch + "/slot2.mcs";
            searchTestSetSavePath(1, other);
            draw();
            file = scratch + "/slot1.mcs";
            answer(file);
            expectPath(held(file), wantA, "Export to... writes Slot 1's A with Slot 2 shown");
            expectPath(searchTestSavePath(0), file, "the chosen file is in Slot 1's field");
            expectPath(searchTestSavePath(1), other, "Slot 2's field stays as it was");

            // The card or the save gone when the answer comes: nothing to write, and the menu says so.
            const char* const gone[] = {"another image", "no card", "no such save"};
            for (int i = 0; i < IM_COUNTOF(gone); ++i) {
                const std::string with = std::string(" with ") + gone[i];
                deal(2);
                pick(0, a);
                askExport();
                if (i == 0) {
                    insert(scratch + "/other.mcd");
                    expect(create(a) == 1, "the other image has a save of A's name");
                } else if (i == 1) {
                    insert("none");
                } else {
                    expect(erase(a) == 2, "A leaves the card");
                }
                draw();
                file = scratch + "/gone" + std::to_string(i) + ".mcs";
                answer(file);
                expectPath(held(file), "", "Export to... writes nothing" + with);
                expect(!searchTestCardMessage(true).empty(), ("Export to... says it failed" + with).c_str());
            }
        }

        insert("none");
        finishSearchTestBrowse();
        resetSearchTestCards();
        opt::opened(false);
        resetSearchTestMenu();
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
        std::error_code error;
        std::filesystem::remove_all(scratch, error);
        expect(!error && !std::filesystem::exists(scratch, error), "remove the card fixture folder");
    });
}

// Import of a save whose name is on the card asks before it replaces that save, and a replace that cannot be written
// changes nothing. The card is an image file in the check's own folder, with made-up saves.
void checkImportReplace() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const std::string scratch = currentFolder() + "ui-search-replace-" + std::to_string(SDL_GetTicksNS());
        const bool created = SDL_CreateDirectory(scratch.c_str());
        expect(created, "create the Replace fixture folder");
        if (!created) return;

        const char* const keys[] = {"menu_mode", "card1"};
        std::optional<std::string> previous[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
        }
        settingsSet("menu_mode", "full");
        resetSearchTestCards();
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto tap = [&](SDL_Scancode scancode, SDL_Keycode key) {
            pushKey(window, scancode, key, true);
            draw();
            pushKey(window, scancode, key, false);
            draw();
        };

        const std::string image = scratch + "/card.mcd", a = "BASLUS-00999AAA", b = "BASLUS-00999BBB";
        auto insert = [&](const std::string& path) {
            char msg[1200];
            expect(cardSetSlot(0, path.c_str(), msg, sizeof msg) != 0, "change the card in Slot 1 for Replace");
        };
        // A save's one block: "SC", then all of it one letter.
        auto block = [](char letter) { return "SC" + std::string(CARD_BLOCK - 2, letter); };
        auto create = [&](const std::string& name, char letter) {
            const int first = cardCreateFile(cards[0].data, name.c_str(), 1, nullptr);
            if (first) memcpy(cards[0].data + first * CARD_BLOCK, block(letter).data(), CARD_BLOCK);
            return first != 0 && cardChangedByMenu(0) != 0;
        };
        auto bytes = [](const std::string& path) {
            std::ifstream file(path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        };
        auto inMemory = [] { return std::string(reinterpret_cast<const char*>(cards[0].data), CARD_SIZE); };
        // The block of a card's save; "" without one.
        auto saveOn = [](const std::string& card, const std::string& name) {
            const int first = card.size() != CARD_SIZE ? 0 :
                cardFindFile(reinterpret_cast<const uint8_t*>(card.data()), name.c_str());
            return first ? card.substr(size_t(first) * CARD_BLOCK, CARD_BLOCK) : std::string();
        };
        CardBackup kept[CARD_BACKUPS];
        auto versions = [&] { return cardListBackups(0, kept, CARD_BACKUPS); };
        // An .mcs of the name A; the bytes written.
        auto writeA = [&](const std::string& path, char letter) {
            const int first = cardFindFile(cards[0].data, a.c_str());
            const std::string data =
                std::string(reinterpret_cast<const char*>(cards[0].data + first * CARD_FRAME), CARD_FRAME) + block(letter);
            expect(first != 0 && SDL_SaveFile(path.c_str(), data.data(), data.size()), "write a single save of A's name");
            return data;
        };

        insert(image);
        const bool dealt = create(a, 'A') && create(b, 'B'); // each written: B's leaves a version with A alone
        expect(dealt && bytes(image) == inMemory() && saveOn(inMemory(), a) == block('A') &&
                   saveOn(inMemory(), b) == block('B') && versions() == 1,
               "put saves A and B on the card and in its image file");

        tap(SDL_SCANCODE_F1, SDLK_F1);
        showSetupSection(CARDS);
        draw();
        expect(draw() == CARDS, "show Memory cards for Replace");
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && pane->ParentWindow, "Memory cards has a focused pane for Replace");
        if (dealt && pane) {
            const ImGuiID rows = ImHashStr("##rows0", 0, pane->GetID("cards"));
            const StatesPage page{window, {}}; // for its text()
            // Before each press that may write: the fixture's card is the one shown, and no other is in a slot.
            auto onFixture = [&](const std::string& press) {
                const bool shown = cards[0].present && image == cards[0].path && !cards[1].present &&
                                   page.text().find(image) != std::string::npos;
                expect(shown, ("the page shows the fixture's card before " + press).c_str());
                return shown;
            };
            auto press = [&](ImGuiWindow* in, ImGuiID id, const std::string& what) {
                ImGui::SetNavID(id, ImGuiNavLayer_Main, in->NavRootFocusScopeId, ImRect());
                draw();
                const bool reached = g.NavWindow == in && g.NavId == id && g.NavIdIsAlive;
                expect(reached, ("the cursor is on " + what).c_str());
                if (!reached) return;
                tap(SDL_SCANCODE_RETURN, SDLK_RETURN);
                draw();
            };
            // The field first: a pick suggests a file in the player's own folder.
            auto setField = [&](const std::string& path) {
                searchTestSetSavePath(0, path);
                draw();
                const bool set = searchTestSavePath(0) == path;
                expect(set, "the field holds the Replace fixture's file");
                return set;
            };
            auto importFrom = [&](const std::string& path) {
                searchTestShowCard(0); // no message yet
                if (setField(path) && onFixture("Import")) {
                    press(pane, ImHashStr(tr("Import"), 0, ImHashStr("mcs", 0, rows)), "Import");
                }
                expect(modalOpen("Replace"), "Import asks about the save of that name");
            };
            auto answer = [&](const char* button) {
                const bool asked = modalOpen("Replace");
                if (asked && onFixture(button)) {
                    ImGuiWindow* question = ImGui::GetTopMostPopupModal();
                    press(question, question->GetID(tr(button)), button);
                }
                expect(asked && !modalOpen("Replace"), (std::string(button) + " closes the question").c_str());
            };
            std::string memory, file;
            int count = 0;
            auto remember = [&] {
                memory = inMemory();
                file = bytes(image);
                count = versions();
            };
            auto expectSameCard = [&](const std::string& when) {
                expect(inMemory() == memory, ("the card in memory is unchanged " + when).c_str());
                expect(bytes(image) == file, ("the image file is unchanged " + when).c_str());
            };

            const std::string incoming = scratch + "/incoming.mcs", save = writeA(incoming, 'n');
            remember();
            importFrom(incoming);
            expectSameCard("while Replace is asked");
            expect(versions() == count, "no version is added while Replace is asked");

            answer("Keep the one on the card");
            expectSameCard("after Keep the one on the card");
            expect(versions() == count, "Keep the one on the card adds no version");
            expect(!searchTestCardMessage(false).empty(), "Keep the one on the card leaves a message that is no failure");

            const int row = 0;
            const ImGuiID rowOfA = ImHashStr(a.c_str(), 0, ImHashData(&row, sizeof row, ImHashStr("saves", 0, rows)));
            press(pane, rowOfA, "the row of A");
            expect(searchTestSavePath(0).find(a + ".mcs") != std::string::npos, "choosing the row picks A before Import");
            importFrom(incoming);
            answer("Replace");
            const std::pair<std::string, std::string> written[] = {{"in memory", inMemory()},
                                                                   {"in the image file", bytes(image)}};
            for (const auto& [where, card] : written) {
                expect(saveOn(card, a) == block('n'), ("Replace puts the file's A on the card " + where).c_str());
                expect(saveOn(card, b) == block('B'), ("Replace leaves B as it was " + where).c_str());
            }
            expect(!searchTestCardMessage(false).empty(), "Replace leaves a message that is no failure");
            expect(versions() == count + 1, "Replace adds one version");
            const std::string newest = bytes(image + ".backups/" + kept[0].name);
            expect(newest == memory && saveOn(newest, a) == block('A'), "the newest version holds the old A");
            const std::string exported = scratch + "/exported.mcs";
            if (setField(exported)) press(pane, ImHashStr(tr("Export to this file"), 0, rows), "Export to this file");
            expect(bytes(exported) == save, "Export to this file writes the new A, picked before the Import");

            // A folder in the way of the file the image is written through.
            const std::string blocked = scratch + "/blocked.mcs", inTheWay = image + ".tmp";
            writeA(blocked, 'z');
            remember();
            expect(saveOn(memory, a) == block('n') && saveOn(file, a) == block('n'),
                   "the A to import differs from the card's");
            expect(SDL_CreateDirectory(inTheWay.c_str()), "put a folder in the image's way");
            importFrom(blocked);
            answer("Replace");
            expectSameCard("after a Replace that cannot be written");
            expect(!searchTestCardMessage(true).empty(), "a Replace that cannot be written leaves a failure's message");

            // The same file goes in without the folder: nothing else had stopped it.
            expect(SDL_RemovePath(inTheWay.c_str()), "take the folder out of the image's way");
            importFrom(blocked);
            answer("Replace");
            expect(saveOn(inMemory(), a) == block('z') && bytes(image) == inMemory(),
                   "the same Replace is written once the folder is gone");
            if (modalOpen("Replace")) tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        }

        insert("none");
        resetSearchTestCards();
        opt::opened(false);
        resetSearchTestMenu();
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
        std::error_code error;
        std::filesystem::remove_all(scratch, error);
        expect(!error && !std::filesystem::exists(scratch, error), "remove the Replace fixture folder");
    });
}

// Both systems' rules, whichever the test runs on.
void checkBrowseDotParts() {
    const struct { bool windows; const char *path, *want; } cases[] = {
        {false, "/", "/"},
        {false, "/a/b", "/a/b"},
        {false, "/a//b/", "/a//b/"},
        {false, "/a/.", "/a"},
        {false, "/a/./b/", "/a/b/"},
        {false, "/a/b/..", "/a"},
        {false, "/a/b/../", "/a/"},
        {false, "/a//../b", "/b"},
        {false, "/a/..", "/"},
        {false, "/../../a", "/a"},
        {false, "/..", "/"},
        {false, "/a/..x/.b/a.b/...", "/a/..x/.b/a.b/..."},
        {false, "/a/..x/../y..", "/a/y.."},
        {false, "/a/b\\..", "/a/b\\.."},
        {false, "/a/b\\c/..", "/a"},
        {false, "a/..", "a/.."},
        {false, "", ""},
        {true, "C:\\", "C:\\"},
        {true, "C:\\a\\b\\", "C:\\a\\b\\"},
        {true, "C:\\a\\b\\..", "C:\\a"},
        {true, "C:\\a\\./b/../c", "C:\\a\\c"},
        {true, "C:\\a\\..", "C:\\"},
        {true, "C:/..\\..\\a", "C:/a"},
        {true, "C:\\..x\\a.b", "C:\\..x\\a.b"},
        {true, "C:a\\..", "C:a\\.."},
        {true, "\\\\server\\share", "\\\\server\\share"},
        {true, "\\\\server\\share\\a\\..", "\\\\server\\share\\"},
        {true, "\\\\server\\share\\..\\..\\a", "\\\\server\\share\\a"},
        {true, "//server/share/a/./b", "//server/share/a/b"},
    };
    for (const auto& c : cases) {
        expectPath(menu::withoutDotParts(c.path, c.windows), c.want,
                   std::string("dot parts of ") + (c.windows ? "Windows " : "") + "\"" + c.path + "\"");
    }
}

void checkEnterRepeatsAfterBind() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        constexpr int start = 12; // Clear Enter's default slot so Bind must fill it again.
        const auto original = padKey(start, 0);
        expect(original == SDL_SCANCODE_RETURN, "Enter starts bound to Start");
        if (original != SDL_SCANCODE_RETURN) return;
        const char* value = settingsGet("key_start");
        const auto saved = value ? std::optional<std::string>(value) : std::nullopt;
        padSetKey(start, 0, SDL_SCANCODE_UNKNOWN);
        openControlsForKeyCapture(window);
        auto draw = [&] { return searchTestToggleFrame(window); };
        const auto category = opt::focusedCategory[CONTROLS];
        const ImGuiID tile = GImGui->NavId;
        expect(tile && GImGui->NavIdIsAlive && !category.empty(), "Controls has a focused category before Enter capture");
        startSearchTestKeyCapture(start);
        draw();
        expect(capturing() && modalOpen("Bind"), "Bind is open before Enter");

        pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, true);
        draw();
        expect(!capturing() && !modalOpen("Bind") && padKey(start, 0) == SDL_SCANCODE_RETURN,
               "Enter closes Bind and becomes Start");
        bool stayed = true;
        for (int i = 0; i < 4; ++i) {
            pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, true, SDL_KMOD_NONE, true);
            stayed &= draw() == CONTROLS && !opt::inCategory(CONTROLS);
        }
        pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, false);
        stayed &= draw() == CONTROLS && !opt::inCategory(CONTROLS);
        expect(stayed, "Enter repeats after Bind leave the focused category closed through release");

        pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, true);
        draw();
        const bool activated = GImGui->NavActivatePressedId == tile;
        pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, false);
        draw();
        const char* title = opt::submenuTitle(CONTROLS);
        expect(activated && !GImGui->NavActivatePressedId && title && strcmp(title, tr(category.c_str())) == 0,
               "fresh Enter opens the focused Controls category once");

        padSetKey(start, 0, original);
        if (saved) settingsSet("key_start", saved->c_str());
        else settingsUnset("key_start");
        opt::clearSubmenu(CONTROLS);
        resetSearchTestMenu();
    });
}

void checkEnterReleaseDuringBind() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        constexpr int cross = 4, slot = 0;
        const auto original = padKey(cross, slot);
        openControlsForKeyCapture(window);
        auto draw = [&] { return searchTestToggleFrame(window); };
        opt::openCategory(CONTROLS, "Button bindings");
        draw();

        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && opt::inCategory(CONTROLS), "Button bindings has a focused pane");
        if (pane) {
            // Follow bindingTable's ID stack to Cross's first keyboard button.
            const ImGuiID table = ImHashStr("keys", 0, pane->GetID("controls"));
            const ImGuiID row = ImHashData(&cross, sizeof(cross), table);
            const ImGuiID column = ImHashData(&slot, sizeof(slot), row);
            const ImGuiID cell = ImHashStr("###box", 0, column); // (the box's own id, whatever its name)
            ImGui::SetNavID(cell, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw();
            expect(g.NavId == cell && g.NavIdIsAlive, "Cross's first key has the cursor");

            auto cancel = [&] {
                pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
                draw();
                pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
                draw();
                expect(!capturing() && !modalOpen("Bind") && padKey(cross, slot) == original,
                       "Escape closes Bind without changing Cross");
            };
            pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, true);
            draw();
            expect(g.NavActivatePressedId == cell && ImGui::IsKeyDown(ImGuiKey_Enter) &&
                       capturing() && modalOpen("Bind"), "Enter on Cross's key opens Bind");
            pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, false);
            draw();
            expect(capturing() && modalOpen("Bind") && padKey(cross, slot) == original,
                   "releasing Enter keeps Bind open and Cross unchanged");
            expect(!ImGui::IsKeyDown(ImGuiKey_Enter), "ImGui releases Enter during Bind");
            cancel();
            expect(g.NavWindow == pane && g.NavId == cell && g.NavIdIsAlive,
                   "cancelling Bind returns the cursor to Cross's key");

            pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, true);
            draw();
            const bool activated = g.NavActivatePressedId == cell && capturing() && modalOpen("Bind");
            pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, false);
            draw();
            expect(activated && !g.NavActivatePressedId && capturing() && modalOpen("Bind"),
                   "the first fresh Enter reopens Bind exactly once");
            cancel();
        }
        opt::clearSubmenu(CONTROLS);
        resetSearchTestMenu();
    });
}

// Controls > Button bindings as it was drawn last: a name's box, where the name starts, its colour (sections.cpp).
struct BindingName {
    float left = 0, right = 0, name = 0;
    unsigned color = 0;
    bool shown = false;
};

BindingName bindingName(int button, int column) {
    BindingName at;
    at.shown = menu::searchTestDrawnName(button, column, &at.left, &at.right, &at.name, &at.color);
    return at;
}

// The cursor put on a box or button of that page by its id, until it has scrolled into sight; first the scrolling that an
// earlier step began has to end.
bool focusBinding(SDL_Window* window, ImGuiID id, int button, int column) {
    ImGuiContext& g = *GImGui;
    float scroll = -1.0f;
    for (int i = 0; i < 120 && g.NavWindow->Scroll.y != scroll; ++i) {
        scroll = g.NavWindow->Scroll.y;
        menu::searchTestToggleFrame(window);
    }
    ImGui::SetNavID(id, ImGuiNavLayer_Main, g.NavWindow->NavRootFocusScopeId, ImRect());
    for (int i = 0; i < 60; ++i) {
        menu::searchTestToggleFrame(window);
        if (g.NavId != id || !g.NavIdIsAlive) return false;
        if (i > 0 && bindingName(button, column).shown) return true;
    }
    return false;
}

ImGuiID bindingBoxId(const char* table, int button, int column) {
    ImGuiID id = ImHashStr(table, 0, GImGui->NavWindow->GetID("controls"));
    id = ImHashData(&button, sizeof(button), id);
    if (column < PAD_KEYS) id = ImHashData(&column, sizeof(column), id);
    return ImHashStr("###box", 0, id);
}

// As wide as the page draws it: the letters locked as in a frame, or this backend makes a second size of them.
float drawnWidth(const char* text) {
    ImFontAtlas* letters = ImGui::GetIO().Fonts;
    const bool locked = letters->Locked;
    letters->Locked = true;
    const float width = ImGui::CalcTextSize(text).x;
    letters->Locked = locked;
    return width;
}

// The two buttons that put the keys and the gamepad back: whole, and under the boxes they are for or, one above the
// other, as long as each other and to the boxes' right edge.
void checkBindingResets(SDL_Window* window, const std::string& shown, bool* beside) {
    using namespace menu;
    const char* names[] = {tr("Default keys"), padProfilePort() < 0 ? tr("Default gamepad") : tr("Reset controller profile")};
    const float inset = ImGui::GetStyle().FramePadding.x * 2;
    constexpr int resets = -2, last = PAD_BUTTONS - 1;
    const char* padTable = searchTestBindingLayout() == 1 ? "pad" : "keys";
    BindingName box[PAD_KEYS + 1], button[2];
    bool found = true;
    for (int column = 0; column <= PAD_KEYS; ++column) {
        found &= focusBinding(window, bindingBoxId(column == PAD_KEYS ? padTable : "keys", last, column), last, column);
        box[column] = bindingName(last, column);
    }
    for (int i = 0; i < 2; ++i) {
        const int column = i ? PAD_KEYS : 0;
        found &= focusBinding(window, ImHashStr(names[i], 0, GImGui->NavWindow->GetID("controls")), resets, column);
        button[i] = bindingName(resets, column);
    }
    expect(found, (shown + "the last boxes and the two reset buttons are there").c_str());
    auto near = [](float a, float b) { return fabsf(a - b) <= 1.0f; };
    *beside = button[1].left > button[0].left + 1.0f;
    expect(*beside ? near(button[0].left, box[0].left) && near(button[0].right, box[1].right) &&
                         near(button[1].left, box[PAD_KEYS].left) && near(button[1].right, box[PAD_KEYS].right)
                   : near(button[0].left, button[1].left) && near(button[0].right, button[1].right) &&
                         near(button[0].right, box[PAD_KEYS].right),
           (shown + "the reset buttons line up with the boxes").c_str());
    bool whole = true;
    for (int i = 0; i < 2; ++i) whole &= drawnWidth(names[i]) + inset <= button[i].right - button[i].left + 1.0f;
    expect(whole, (shown + "no reset button cuts its name").c_str());
}

// Controls > Button bindings is an even grid at every size and in every language: the boxes of a column have one left
// edge and one width, all boxes one height, the rows one distance, and no box cuts its name; each name starts at its box's
// left edge, under its heading, and is purple exactly where it is not the default.
void checkBindingBoxes() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* value = settingsGet("menu_font_scale");
        const auto text = value ? std::optional<std::string>(value) : std::nullopt;
        const int language = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
        const float previousUnit = skin::unit();
        constexpr int cross = 4;
        padSetKey(cross, 1, SDL_SCANCODE_KP_ENTER); // a long name
        openControlsForKeyCapture(window);
        opt::openCategory(CONTROLS, "Button bindings");
        auto name = [](int button, int column) -> const char* {
            if (column == PAD_KEYS) return trc("pad", padInputLabel(padGamepadInput(button)));
            const SDL_Scancode key = padKey(button, column);
            return key == SDL_SCANCODE_UNKNOWN ? "-" : trc("key", SDL_GetScancodeName(key));
        };
        // The box itself, wherever the page is scrolled to: the cursor is put on it.
        auto box = [&](int button, int column, bool& found) {
            ImGuiContext& g = *GImGui;
            ImGuiWindow* pane = g.NavWindow;
            for (const char* table : {"keys", "pad"}) {
                const ImGuiID id = bindingBoxId(table, button, column);
                ImGui::SetNavID(id, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                searchTestToggleFrame(window);
                if (g.NavId == id && g.NavIdIsAlive) return pane->NavRectRel[ImGuiNavLayer_Main];
            }
            found = false;
            return ImRect();
        };
        const int sizes[][2] = {{1920, 1080}, {1440, 1080}, {1280, 800}, {960, 720}, {640, 480}, {2400, 1080}};
        std::set<int> layouts;
        for (const auto& size : sizes) {
            for (int code = 0; code < l10nLanguageCount(); ++code) {
                l10nSetLanguage(code);
                for (int percent : {75, 85, 100, 150}) {
                    settingsSetInt("menu_font_scale", percent);
                    SDL_SetWindowSize(window, size[0], size[1]);
                    for (int i = 0; i < 3; ++i) searchTestToggleFrame(window);
                    const std::string shown = std::to_string(size[0]) + "x" + std::to_string(size[1]) + " " +
                                              l10nLanguageCode(code) + " " + std::to_string(percent) + "%: ";
                    bool found = true, even = true, whole = true;
                    auto near = [](float a, float b) { return fabsf(a - b) <= 1.0f; };
                    ImRect top[PAD_KEYS + 1];
                    float pitch = 0;
                    for (int row = 0; row < 3; ++row) {
                        for (int column = 0; column <= PAD_KEYS; ++column) {
                            const ImRect at = box(row, column, found);
                            if (row == 0) top[column] = at;
                            even &= near(at.Min.x, top[column].Min.x) && near(at.GetWidth(), top[column].GetWidth()) &&
                                    near(at.GetHeight(), top[0].GetHeight());
                            if (row == 1 && column == 0) pitch = at.Min.y - top[0].Min.y;
                            even &= near(at.Min.y, top[column].Min.y + pitch * (float)row);
                        }
                    }
                    even &= near(top[0].GetWidth(), top[1].GetWidth());
                    for (int button = 0; button < PAD_BUTTONS; ++button)
                        for (int column = 0; column <= PAD_KEYS; ++column)
                            whole &= drawnWidth(name(button, column)) + ImGui::GetStyle().FramePadding.x * 2 <= top[column].GetWidth();
                    expect(found, (shown + "the first buttons have their boxes").c_str());
                    expect(even, (shown + "the binding boxes line up").c_str());
                    expect(whole, (shown + "no binding box cuts its name").c_str());
                    if (percent != 85 && percent != 150) continue;
                    // Every button's names as they were drawn, a box at a time.
                    const int layout = searchTestBindingLayout();
                    layouts.insert(layout);
                    const float inset = ImGui::GetStyle().FramePadding.x, letter = ImGui::GetFontSize() * 0.4f;
                    BindingName first[PAD_KEYS + 1];
                    bool drawn = true, edge = true, colour = true, headed = true;
                    for (int column = 0; column <= PAD_KEYS; ++column) {
                        const char* table = layout == 1 && column == PAD_KEYS ? "pad" : "keys";
                        for (int button = 0; button < PAD_BUTTONS; ++button) {
                            drawn &= focusBinding(window, bindingBoxId(table, button, column), button, column);
                            const BindingName at = bindingName(button, column), heading = bindingName(-1, column);
                            if (button == 0) first[column] = at;
                            edge &= near(at.left, first[column].left) && near(at.right, first[column].right) &&
                                    at.name >= at.left + inset - 1.0f && at.name <= at.left + inset + letter;
                            if (heading.shown) headed &= near(heading.name, at.left + inset);
                            const bool changed = button == cross && column == 1; // (the long name)
                            colour &= (at.color == first[0].color) != changed;
                        }
                        const BindingName heading = bindingName(-1, column);
                        headed &= layout != 2 || !heading.shown;
                    }
                    expect(drawn, (shown + "every button has its boxes").c_str());
                    expect(edge, (shown + "the names start at their boxes' left edge").c_str());
                    expect(headed, (shown + "the headings stand over the names").c_str());
                    expect(colour, (shown + "only the changed key is purple").c_str());
                    bool beside;
                    checkBindingResets(window, shown, &beside);
                }
            }
        }
        expect(layouts == std::set<int>{0, 1, 2}, "the sizes and languages show each layout of the bindings");
        padResetKeys();
        l10nSetLanguage(language);
        if (text) settingsSet("menu_font_scale", text->c_str());
        else settingsUnset("menu_font_scale");
        opt::clearSubmenu(CONTROLS);
        resetSearchTestMenu();
        skin::setUnit(previousUnit);
    });
}

// The reset key on a box of Button bindings puts that key or input alone back to its default, taken from whichever button
// has it now; the cursor stays on the box, there and after a new key was bound.
void checkBindingReset() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        constexpr int cross = 4, l1 = 8, r1 = 9;
        expect(!strcmp(padButtonName(cross), "cross") && !strcmp(padButtonName(l1), "l1") && !strcmp(padButtonName(r1), "r1"),
               "the buttons of the reset check are the ones it names");
        padResetKeys();
        padResetGamepad();
        const SDL_Scancode standard = padDefaultKey(cross, 0), left = padDefaultKey(l1, 0), right = padDefaultKey(r1, 0);
        padSetKey(cross, 0, SDL_SCANCODE_SPACE);
        padSetKey(r1, 0, left); // taken from L1
        openControlsForKeyCapture(window);
        opt::openCategory(CONTROLS, "Button bindings");
        auto draw = [&](int frames = 1) { for (int i = 0; i < frames; ++i) searchTestToggleFrame(window); };
        draw(2);
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && opt::inCategory(CONTROLS), "Button bindings has a focused pane for the reset check");
        auto press = [&](SDL_Scancode code, SDL_Keycode key) {
            pushKey(window, code, key, true);
            draw();
            pushKey(window, code, key, false);
            draw(2);
        };
        auto focus = [&](int button, int column) {
            ImGuiID id = ImHashData(&button, sizeof(button), ImHashStr("keys", 0, pane->GetID("controls")));
            if (column < PAD_KEYS) id = ImHashData(&column, sizeof(column), id);
            id = ImHashStr("###box", 0, id);
            ImGui::SetNavID(id, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw(2);
            return id;
        };
        auto reset = [&](int button, int column, const char* what) {
            const ImGuiID id = focus(button, column);
            expect(g.NavId == id && g.NavIdIsAlive && opt::cursorRowChanged(), what);
            press(SDL_SCANCODE_DELETE, SDLK_DELETE);
            expect(g.NavId == id && g.NavIdIsAlive && !opt::cursorRowChanged(), what);
        };
        if (pane) {
            reset(cross, 0, "Delete on Cross's changed key: its box keeps the cursor and is the default again");
            expect(padKey(cross, 0) == standard && padKey(r1, 0) == left && padKey(l1, 0) == SDL_SCANCODE_UNKNOWN,
                   "one key was put back, the other changes stay");
            press(SDL_SCANCODE_DELETE, SDLK_DELETE);
            expect(padKey(cross, 0) == standard && padKey(r1, 0) == left, "Delete on a default key changes nothing");
            reset(l1, 0, "Delete on L1's empty key gives it its key back");
            expect(padKey(l1, 0) == left && padKey(r1, 0) == SDL_SCANCODE_UNKNOWN, "taken from R1, which had it");
            reset(r1, 0, "Delete on R1's key, now empty");
            expect(padKey(r1, 0) == right && !strcmp(settingsGet("key_r1"), SDL_GetScancodeName(right)),
                   "every key is its default again, and saved");
            padSetKey(cross, 1, SDL_SCANCODE_SPACE);
            reset(cross, 1, "Delete on a second key that is none by default");
            expect(padKey(cross, 0) == standard && padKey(cross, 1) == SDL_SCANCODE_UNKNOWN, "leaves the first key alone");

            const int input = padDefaultGamepadInput(cross);
            padSetGamepadInput(cross, SDL_GAMEPAD_BUTTON_MISC1);
            reset(cross, PAD_KEYS, "Delete on a changed gamepad input");
            expect(padGamepadInput(cross) == input, "puts the gamepad input back");

            // Select has a second key by default, Right Shift: put back beside the first, which comes back too where the
            // button has none left or has Right Shift there.
            constexpr int circle = 5, start = 12, select = 13;
            const SDL_Scancode first = padDefaultKey(select, 0), second = padDefaultKey(select, 1);
            expect(!strcmp(padButtonName(select), "select") && second != SDL_SCANCODE_UNKNOWN, "Select has two keys");
            padSetKey(circle, 0, first); // taken from Select, whose Right Shift moves up
            reset(select, 1, "Delete on Select's second key while its first box has that key");
            expect(padKey(select, 0) == first && padKey(select, 1) == second, "gives Select both its keys back");
            padSetKey(select, 1, SDL_SCANCODE_UNKNOWN);
            padSetKey(select, 0, SDL_SCANCODE_UNKNOWN);
            reset(select, 1, "Delete on Select's second key while it has none");
            expect(padKey(select, 0) == first && padKey(select, 1) == second, "gives Select both its keys back too");

            // Start's key puts it back, and becomes this very button's: still the one press, not Cross's on the box.
            padResetKeys();
            const SDL_Scancode held = padDefaultKey(cross, 0);
            expect(!strcmp(padButtonName(start), "start"), "the button of the held reset key is the one it names");
            padSetKey(start, 0, held);
            padSetKey(cross, 0, padDefaultKey(start, 0));
            focus(cross, 0);
            const SDL_Keycode code = SDL_GetKeyFromScancode(held, SDL_KMOD_NONE, true);
            pushKey(window, held, code, true);
            draw(6);
            expect(padKey(cross, 0) == held && !capturing() && !modalOpen("Bind"),
                   "the key held for the reset is no press of the button it now belongs to");
            pushKey(window, held, code, false);
            draw(3);
            expect(padKey(cross, 0) == held && !capturing() && !modalOpen("Bind"), "nor is letting it go");
            pushKey(window, held, code, true);
            draw(2);
            pushKey(window, held, code, false);
            draw(2);
            expect(capturing() && modalOpen("Bind"), "its next press is");
            press(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            expect(!capturing() && !modalOpen("Bind"), "Escape closes Bind again");
            padResetKeys();

            // A new key bound: the cursor is still on its box.
            const ImGuiID id = focus(cross, 0);
            press(SDL_SCANCODE_RETURN, SDLK_RETURN);
            expect(capturing() && modalOpen("Bind"), "Enter opens Bind for a new key");
            press(SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER);
            expect(!capturing() && padKey(cross, 0) == SDL_SCANCODE_KP_ENTER, "the new key is bound");
            expect(g.NavWindow == pane && g.NavId == id && g.NavIdIsAlive && opt::cursorRowChanged(),
                   "the cursor stays on the box whose key was bound");
        }
        padResetKeys();
        padResetGamepad();
        opt::clearSubmenu(CONTROLS);
        resetSearchTestMenu();
    });
}

// A long name just bound can turn the bindings' one table into two, or into the list: the page then scrolls to the
// cursor's box, wherever it is now.
void checkBindingLayoutFollows() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* value = settingsGet("menu_font_scale");
        const auto text = value ? std::optional<std::string>(value) : std::nullopt;
        const int language = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
        const float previousUnit = skin::unit();
        constexpr int r3 = PAD_BUTTONS - 1;
        padResetKeys();
        openControlsForKeyCapture(window);
        opt::openCategory(CONTROLS, "Button bindings");
        int seen = 0;
        const int sizes[][2] = {{1920, 1080}, {1440, 1080}, {1280, 800}, {960, 720}, {640, 480}};
        for (const auto& size : sizes) {
            for (int code = 0; code < l10nLanguageCount(); ++code) {
                l10nSetLanguage(code);
                for (int percent : {75, 85, 100, 125, 150}) {
                    settingsSetInt("menu_font_scale", percent);
                    SDL_SetWindowSize(window, size[0], size[1]);
                    padSetKey(r3, 0, SDL_SCANCODE_UNKNOWN);
                    for (int i = 0; i < 3; ++i) searchTestToggleFrame(window);
                    focusBinding(window, bindingBoxId("keys", 0, 0), 0, 0); // (away from the box to come to)
                    const int before = searchTestBindingLayout();
                    padSetKey(r3, 0, SDL_SCANCODE_KP_1);
                    searchTestToggleFrame(window);
                    if (searchTestBindingLayout() == before) continue;
                    padSetKey(r3, 0, SDL_SCANCODE_UNKNOWN);
                    searchTestToggleFrame(window);
                    const ImGuiID id = bindingBoxId("keys", r3, 0);
                    bool there = focusBinding(window, id, r3, 0);
                    for (int i = 0; i < 60; ++i) searchTestToggleFrame(window);
                    padSetKey(r3, 0, SDL_SCANCODE_KP_1);
                    for (int i = 0; i < 60; ++i) searchTestToggleFrame(window);
                    ImGuiContext& g = *GImGui;
                    ImGuiWindow* pane = g.NavWindow;
                    const ImRect box = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
                    there &= g.NavId == id && g.NavIdIsAlive && box.Min.y >= pane->InnerClipRect.Min.y - 1.0f &&
                             box.Max.y <= pane->InnerClipRect.Max.y + 1.0f;
                    ++seen;
                    expect(there, (std::to_string(size[0]) + "x" + std::to_string(size[1]) + " " + l10nLanguageCode(code) + " " +
                                   std::to_string(percent) + "%: the page follows the cursor's box into the new layout").c_str());
                }
            }
        }
        expect(seen > 0, "a long key name changes the bindings' layout somewhere");
        padResetKeys();
        l10nSetLanguage(language);
        if (text) settingsSet("menu_font_scale", text->c_str());
        else settingsUnset("menu_font_scale");
        opt::clearSubmenu(CONTROLS);
        resetSearchTestMenu();
        skin::setUnit(previousUnit);
    });
}

// The same page while a controller is connected: the second reset button is that controller's, with a longer name.
void checkBindingResetsWithController() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
        SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0xc0de/0x0007");
        const bool gamepads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        expect(gamepads, "initialize SDL gamepads for the reset buttons");
        if (!gamepads) return;
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.vendor_id = 0xc0de;
        desc.product_id = 0x0007;
        desc.name = "Reset buttons fixture";
        const SDL_JoystickID device = SDL_AttachVirtualJoystick(&desc);
        const char* value = settingsGet("menu_font_scale");
        const auto text = value ? std::optional<std::string>(value) : std::nullopt;
        const int language = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
        const float previousUnit = skin::unit();
        const int previousProfile = padProfilePort();
        openControlsForKeyCapture(window);
        opt::openCategory(CONTROLS, "Button bindings");
        searchTestToggleFrame(window);
        padSelectProfile(padProfileDevice(0) == device ? 0 : 1);
        expect(device != 0 && padProfilePort() >= 0, "the controller's own profile is the one that Button bindings shows");
        const int sizes[][2] = {{1920, 1080}, {1600, 900}, {1440, 1080}, {1280, 800}, {1280, 720}, {1024, 768}, {960, 720}, {640, 480}};
        for (const auto& size : sizes) {
            for (int code = 0; code < l10nLanguageCount(); ++code) {
                l10nSetLanguage(code);
                for (int percent : {85, 100, 150}) {
                    settingsSetInt("menu_font_scale", percent);
                    SDL_SetWindowSize(window, size[0], size[1]);
                    for (int i = 0; i < 3; ++i) searchTestToggleFrame(window);
                    const std::string shown = std::to_string(size[0]) + "x" + std::to_string(size[1]) + " " +
                                              l10nLanguageCode(code) + " " + std::to_string(percent) + "%, a controller: ";
                    bool beside = false;
                    checkBindingResets(window, shown, &beside);
                    if (size[0] == 1920 && percent == 85 && !strcmp(l10nLanguageCode(code), "en"))
                        expect(beside, "the controller's reset button stands under its own column in English");
                }
            }
        }
        padSelectProfile(previousProfile);
        if (device) expect(SDL_DetachVirtualJoystick(device), "detach the reset buttons' controller");
        searchTestToggleFrame(window);
        l10nSetLanguage(language);
        if (text) settingsSet("menu_font_scale", text->c_str());
        else settingsUnset("menu_font_scale");
        opt::clearSubmenu(CONTROLS);
        resetSearchTestMenu();
        skin::setUnit(previousUnit);
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    });
}

void checkAltEnterRelease() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        bool keys[SDL_SCANCODE_COUNT]{};
        keys[SDL_SCANCODE_RETURN] = true;
        auto returnStarts = [&] { return (padKeyboardButtons(keys) & 0x0800) != 0; };
        auto toggle = [window] {
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            return searchTestToggleFrame(window);
        };
        auto pushFocus = [window](SDL_EventType type) {
            SDL_Event event{};
            event.type = type;
            event.window.windowID = SDL_GetWindowID(window);
            expect(SDL_PushEvent(&event), "queue SDL focus event");
        };

        for (bool loseFocus : {false, true}) {
            resetSearchTestMenu();
            expect(returnStarts(), "Return is bound to Start before Alt+Enter");
            expect(toggle() != -1, "F1 opens settings for Alt+Enter");
            pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, true, SDL_KMOD_LALT);
            expect(searchTestToggleFrame(window) != -1, "Alt+Enter keeps settings open");
            expect(!returnStarts(), "held Alt+Enter suppresses Start");

            // Alt was released first, so the menu takes the unmodified Return release.
            if (loseFocus) pushFocus(SDL_EVENT_WINDOW_FOCUS_LOST);
            pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, false);
            if (loseFocus) pushFocus(SDL_EVENT_WINDOW_FOCUS_GAINED);
            expect(searchTestToggleFrame(window) != -1, "Return release keeps settings open");
            expect(toggle() == -1, "F1 closes settings after Alt+Enter");

            pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, true);
            padPumpEvents();
            expect(returnStarts(), loseFocus ? "first Return after focus loss in F1 presses Start"
                                             : "first Return after Alt+Enter in F1 presses Start");
            pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, false);
            padPumpEvents();
        }
        resetSearchTestMenu();
    });
}

SDL_Event wheelEvent(SDL_Window* window, float notches) {
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_WHEEL;
    e.wheel.windowID = SDL_GetWindowID(window);
    e.wheel.y = notches;
    return e;
}

void checkGameplayMouseAfterMenu() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* keys[] = {"mouse_game", "mouse_camera"};
        std::optional<std::string> previous[2];
        for (int i = 0; i < 2; ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
            settingsSetInt(keys[i], 1);
        }
        const int oldMode = pcWideSetMode(PC_WIDE_FIELD);
        resetSearchTestMenu();
        padPumpEvents();
        int width = 0;
        expect(SDL_GetWindowSize(window, &width, nullptr) && width > 0, "get the dummy window's drag width");
        const float turn = width / 6.0f;
        constexpr Uint16 r1 = 0x0008, up = 0x1000;

        // Start beyond the previous focus guard. Keep the menu visit short on
        // the mouse's clock even if drawing a frame takes longer than a second.
        const Uint64 now = SDL_GetTicksNS() + SDL_NS_PER_SECOND;
        auto samples = [now](int count, Uint16 bits) {
            bool ok = true;
            for (int i = 0; i < count; ++i) ok &= mouseVBlankAt(now) == bits;
            return ok;
        };
        auto send = [&](SDL_Event& e) {
            e.common.timestamp = now;
            expect(SDL_PushEvent(&e), "queue SDL gameplay mouse event");
            padPumpEvents();
        };
        float x = 0;
        auto right = [&](bool down) {
            if (down) x = 0;
            SDL_Event e{};
            e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.windowID = SDL_GetWindowID(window);
            e.button.button = SDL_BUTTON_RIGHT;
            e.button.down = down;
            e.button.x = x;
            send(e);
        };
        auto move = [&](float dx, bool held) {
            x += dx;
            SDL_Event e{};
            e.type = SDL_EVENT_MOUSE_MOTION;
            e.motion.windowID = SDL_GetWindowID(window);
            e.motion.state = held ? SDL_BUTTON_RMASK : 0;
            e.motion.xrel = dx;
            e.motion.x = x;
            send(e);
        };
        auto wheel = [&](float notches) {
            SDL_Event e = wheelEvent(window, notches);
            send(e);
        };
        auto toggle = [&](bool open) {
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            expect((searchTestToggleFrame(window) != -1) == open,
                   open ? "F1 takes mouse input" : "F1 returns mouse input to the game");
        };
        auto visit = [&] {
            toggle(true);
            toggle(false);
        };
        auto startDrag = [&] {
            mouseCancelInput();
            right(true);
            move(12, true);
            expect(samples(1, 0), "12 units start a field drag without turning yet");
        };

        // A request that never opens the menu must leave this same drag live.
        startDrag();
        searchTestSetReady(false);
        uiRequestToggle();
        expect(uiVBlank() == 0 && !uiIsOpen() && !searchTestTogglePending(), "unavailable menu declines the toggle");
        searchTestSetReady(true);
        move(turn, true);
        expect(samples(2, r1) && samples(2, 0), "the drag still turns after a declined toggle");
        right(false);

        auto checkDrag = [&](bool extras, const char* disable, const char* description) {
            startDrag();
            toggle(true);
            if (extras) {
                // Extras took the release. Neither F1 nor the game saw it.
                searchTestRestoreInputAfterExtras();
            } else {
                right(false);
            }
            if (disable) settingsSetInt(disable, 0);
            toggle(false);
            expect(mouseVBlank() == 0, "the first sample after closing is neutral");
            move(turn, false);
            bool neutral = samples(4, 0);
            move(turn, false);
            neutral &= samples(8, 0);
            expect(neutral, description);
            if (disable) settingsSetInt(disable, 1);
        };
        checkDrag(false, nullptr, "buttonless motion stays neutral after F1 takes the release");
        checkDrag(true, nullptr, "buttonless motion stays neutral after Extras takes the release");
        checkDrag(false, "mouse_game", "buttonless motion stays neutral with mouse_game disabled in F1");
        checkDrag(false, "mouse_camera", "buttonless motion stays neutral with mouse_camera disabled in F1");
        checkDrag(true, "mouse_game", "buttonless motion stays neutral with mouse_game disabled after Extras");
        checkDrag(true, "mouse_camera", "buttonless motion stays neutral with mouse_camera disabled after Extras");

        for (bool open : {false, true}) {
            mouseCancelInput();
            wheel(2);
            expect(samples(1, up), "the first wheel press starts before F1");
            if (open) visit();
            expect(samples(3, open ? 0 : up), open ? "F1 cancels the current wheel press"
                                                   : "wheel holds Up for four samples");
            expect(samples(4, 0), "no wheel press during the gap");
            expect(samples(4, open ? 0 : up), open ? "F1 discards the queued wheel press"
                                                   : "the second Up follows the gap");

            mouseCancelInput();
            wheel(0.5f);
            expect(samples(1, 0), "half a notch gives no press");
            if (open) visit();
            wheel(0.5f);
            expect(samples(4, open ? 0 : up), open ? "a later half notch does not complete one from before F1"
                                                   : "two half notches give one Up press");

            mouseCancelInput();
            pcWideSetMode(PC_WIDE_WORLDMAP);
            right(true);
            move(width / 8.0f, true);
            right(false);
            expect(mouseVBlank() == r1, "the world turn has started before F1");
            if (open) visit();
            expect(samples(10, open ? 0 : r1), open ? "F1 cancels the remaining world hold"
                                                    : "the world turn holds R1 for ten more samples");
            pcWideSetMode(PC_WIDE_FIELD);
        }

        mouseCancelInput();
        wheel(1);
        expect(samples(4, up), "the wheel press reaches its gap before F1");
        visit();
        right(true);
        move(turn, true);
        right(false);
        expect(samples(2, r1) && samples(4, 0), "a fresh drag turns immediately after F1 without the old gap");

        mouseCancelInput();
        pcWideSetMode(oldMode);
        resetSearchTestMenu();
        for (int i = 0; i < 2; ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
    });
}

struct MenuTouch {
    SDL_Window* window;
    std::string label;
    ImVec2 size = ImGui::GetIO().DisplaySize; // F1 uses pixels, SDL's mouse uses window coordinates.
    float density = SDL_GetWindowPixelDensity(window);
    const char* confirm = padConfirmButton();
    bool circle = strcmp(confirm, "circle") == 0;
    Uint16 bit = circle ? 0x0020 : 0x0040;

    void check(bool ok, const char* description) const {
        expect(ok, (label + description).c_str());
    }

    void pushMotion(ImVec2 point, ImVec2 delta = {}, SDL_MouseID which = SDL_TOUCH_MOUSEID) const {
        SDL_Event motion{};
        motion.type = SDL_EVENT_MOUSE_MOTION;
        motion.motion.windowID = SDL_GetWindowID(window);
        motion.motion.which = which;
        motion.motion.state = delta.x != 0 || delta.y != 0 ? SDL_BUTTON_LMASK : 0;
        motion.motion.x = point.x / density;
        motion.motion.y = point.y / density;
        motion.motion.xrel = delta.x / density;
        motion.motion.yrel = delta.y / density;
        check(SDL_PushEvent(&motion), "queue mouse motion");
    }

    void pushButton(bool down, ImVec2 point, SDL_MouseID which) const {
        SDL_Event mouse{};
        mouse.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        mouse.button.windowID = SDL_GetWindowID(window);
        mouse.button.which = which;
        mouse.button.button = SDL_BUTTON_LEFT;
        mouse.button.down = down;
        mouse.button.x = point.x / density;
        mouse.button.y = point.y / density;
        check(SDL_PushEvent(&mouse), down ? "queue mouse down" : "queue mouse up");
    }

    void pushTouch(SDL_EventType type, SDL_FingerID id, ImVec2 point, ImVec2 delta = {}) const {
        // SDL sends the touch's mouse button before the finger event.
        if (type != SDL_EVENT_FINGER_MOTION) pushButton(type == SDL_EVENT_FINGER_DOWN, point, SDL_TOUCH_MOUSEID);
        pushFinger(type, id, point, delta);
    }

    void pushFinger(SDL_EventType type, SDL_FingerID id, ImVec2 point, ImVec2 delta = {}) const {
        SDL_Event finger{};
        finger.type = type;
        finger.tfinger.windowID = SDL_GetWindowID(window);
        finger.tfinger.fingerID = id;
        finger.tfinger.x = point.x / size.x;
        finger.tfinger.y = point.y / size.y;
        finger.tfinger.dx = delta.x / size.x;
        finger.tfinger.dy = delta.y / size.y;
        check(SDL_PushEvent(&finger), type == SDL_EVENT_FINGER_DOWN ? "queue finger down" :
                                      type == SDL_EVENT_FINGER_UP ? "queue finger up" :
                                      type == SDL_EVENT_FINGER_CANCELED ? "queue finger cancel" : "queue finger motion");
    }
};

template <typename Check>
void withTouchConfirm(const char* label, Check check) {
    withMenuWindow([&](SDL_Window* window) {
        using namespace menu;
        std::optional<std::string> previous;
        if (const char* value = settingsGet("touch_pad")) previous = value;
        touchSetMode(1);
        resetSearchTestMenu();
        searchTestMenuFrame(window);

        const MenuTouch touch{window, label};
        touch.check(uiIsOpen() && touchShown(), "F1 is open with the touch pad shown");
        const int kind = touch.circle ? TOUCH_CIRCLE : TOUCH_CROSS;
        TouchControl controls[32];
        const int n = touchControls(controls, IM_COUNTOF(controls), touch.size.x, touch.size.y);
        const auto* button = std::find_if(controls, controls + n, [kind](const TouchControl& c) {
            return c.kind == kind;
        });
        touch.check(button != controls + n, "find the touch pad's confirm button");
        if (button != controls + n) {
            const ImVec2 point(button->x, button->y);
            touch.pushTouch(SDL_EVENT_FINGER_DOWN, 1, point);
            searchTestMenuFrame(window);
            touch.check(touchButtonHeld(touch.confirm) && touchVBlank() == touch.bit, "touch holds confirm");
            touch.check(ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown), "F1 receives confirm");
            touch.check(!ImGui::IsAnyMouseDown(), "confirm sends no mouse click to ImGui");
            check(touch, point);
        }
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        touch.check(searchTestToggleFrame(window) == -1 && touchVBlank() == 0, "F1 closes with no touch input held");
        uiVulkanShutdown(); // Free the touch pad's draw list before the dummy ImGui context goes away.
        resetSearchTestMenu();
        touchSetMode(0); // Leave no fingers for the next case even if a release failed.
        if (previous) settingsSet("touch_pad", previous->c_str());
        else settingsUnset("touch_pad");
    });
}

void checkTouchAfterExtras() {
    withTouchConfirm("F1 Extras - ", [](const MenuTouch& touch, ImVec2 point) {
        using namespace menu;
        SDL_Window* window = touch.window;
        const char* confirm = touch.confirm;
        // Extras owns the events until this handoff. F1 saw no release.
        SDL_CaptureMouse(true);
        if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_MOUSE_CAPTURE))
            printf("Dummy window could not establish mouse capture before the handoff\n");
        searchTestRestoreInputAfterExtras();
        expect(!touchButtonHeld(confirm), "return from Extras releases F1 touch confirm");
        expect(touchVBlank() == 0, "return from Extras leaves the gameplay touch pad neutral");
        expect(!(SDL_GetWindowFlags(window) & SDL_WINDOW_MOUSE_CAPTURE), "return from Extras leaves no mouse capture");

        touch.pushTouch(SDL_EVENT_FINGER_MOTION, 1, point);
        padPumpEvents();
        expect(!touchButtonHeld(confirm) && touchVBlank() == 0, "late motion cannot press confirm again");
        touch.pushTouch(SDL_EVENT_FINGER_UP, 1, point);
        padPumpEvents();
        expect(!touchButtonHeld(confirm) && touchVBlank() == 0, "late release leaves the touch pad neutral");

        touch.pushTouch(SDL_EVENT_FINGER_DOWN, 2, point);
        searchTestMenuFrame(window);
        expect(touchButtonHeld(confirm) && touchVBlank() == touch.bit &&
                   ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false),
               "the first fresh touch after Extras presses confirm in F1");
        touch.pushTouch(SDL_EVENT_FINGER_UP, 2, point);
        searchTestMenuFrame(window);
        expect(!touchButtonHeld(confirm) && touchVBlank() == 0 && !ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown),
               "lifting the fresh finger releases confirm");
    });
}

void checkScrollbarDrags(const MenuTouch& touch, ImGuiWindow* pane) {
    using namespace menu;
    ImGuiContext& g = *GImGui;
    auto draw = [&] { searchTestToggleFrame(touch.window); };
    const ImGuiID paneId = pane->ParentWindow->GetID("##scroll");
    const ImVec2 end = searchTestScrollbarPoint(false);
    const ImVec2 start(end.x, end.y - 20), intoPane(end.x + 20, end.y);
    auto dragPane = [&](bool finger, bool queued) {
        // Start both devices at the same scroll position with the pointer already on the track.
        clickAt(touch.window, start, draw);
        const float before = pane->Scroll.y;
        const SDL_MouseID which = finger ? SDL_TOUCH_MOUSEID : 0;
        touch.pushButton(true, start, which);
        if (finger) touch.pushFinger(SDL_EVENT_FINGER_DOWN, 1, start);
        if (!queued) {
            draw();
            draw();
            expect(g.ActiveId == paneId, "pane scrollbar owns the press before motion");
        }
        touch.pushMotion(intoPane, ImVec2(20, 20), which);
        if (finger) touch.pushFinger(SDL_EVENT_FINGER_MOTION, 1, intoPane, ImVec2(20, 20));
        std::array<float, 8> positions;
        for (int i = 0; i < (int)positions.size(); ++i) {
            if (i == 3) {
                expect(g.ActiveId == paneId && pane->InnerClipRect.Contains(g.IO.MousePos),
                       "pane scrollbar keeps the drag off the track");
                touch.pushButton(false, intoPane, which);
                if (finger) touch.pushFinger(SDL_EVENT_FINGER_UP, 1, intoPane);
            }
            draw();
            positions[i] = pane->Scroll.y;
        }
        expect(positions.front() == before && positions.back() > before && !g.ActiveId && !g.IO.MouseDown[0],
               "pane scrollbar moves down and releases");
        return positions;
    };
    for (bool queued : {false, true}) {
        const auto mouse = dragPane(false, queued);
        const auto finger = dragPane(true, queued);
        expect(finger == mouse, queued ? "queued pane press and move match the mouse on every frame" :
                                         "pane touch drag matches the mouse on every frame");
    }

    const ImGuiID helpId = pane->ParentWindow->GetID("##desc_scroll");
    const ImVec2 bar = searchTestScrollbarPoint(true);
    const ImVec2 content(bar.x + 70, 110), text(content.x, bar.y);
    for (bool queued : {false, true}) {
        const float before = pane->Scroll.y;
        bool steady = true, closed = true;
        auto sample = [&](int frames) {
            for (int i = 0; i < frames; ++i) {
                draw();
                steady &= pane->Scroll.y == before;
                closed &= !searchTestHelpPage();
            }
        };
        auto move = [&](ImVec2 from, ImVec2 to) {
            const ImVec2 delta(to.x - from.x, to.y - from.y);
            touch.pushMotion(to, delta);
            touch.pushTouch(SDL_EVENT_FINGER_MOTION, 1, to, delta);
        };
        touch.pushMotion(bar);
        touch.pushTouch(SDL_EVENT_FINGER_DOWN, 1, bar);
        if (!queued) sample(2);
        move(bar, content);
        sample(queued ? 3 : 1);
        expect(g.ActiveId == helpId && pane->InnerClipRect.Contains(g.IO.MousePos),
               "help scrollbar owns the drag inside the pane");
        if (!queued) {
            sample(3);
            move(content, text);
        }
        // The last motion and the release can both be waiting for ImGui.
        touch.pushTouch(SDL_EVENT_FINGER_UP, 1, queued ? content : text);
        sample(6);
        expect(steady, queued ? "queued help drag and release never scroll the pane" :
                                "help drag and release never scroll the pane");
        expect(closed && !g.ActiveId && !g.IO.MouseDown[0], "releasing the help drag leaves the full page closed");
    }
    clickAt(touch.window, text, draw);
    expect(searchTestHelpPage(), "a fresh click on the description opens its full page");
    pushKey(touch.window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
    draw();
    pushKey(touch.window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
    draw();
    expect(!searchTestHelpPage(), "Escape closes the full page");
}

void checkTouchScroll() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const float previousUnit = skin::unit();
        const char* keys[] = {"touch_pad", "menu_font_scale", "menu_mouse", "menu_mode", "camera_turn_speed"};
        std::optional<std::string> saved[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) saved[i] = value;
        }
        touchSetMode(0);
        settingsSetInt("menu_font_scale", 100);
        settingsSetInt("menu_mouse", 0);
        settingsSet("menu_mode", "full");
        expect(SDL_SetWindowSize(window, 480, 240), "size the dummy window for touch scrolling");
        openControlsForKeyCapture(window);
        auto draw = [&](int frames = 1) {
            for (int i = 0; i < frames; ++i) searchTestToggleFrame(window);
        };
        opt::openCategory(CONTROLS, "Button bindings");
        draw(2);
        const MenuTouch touch{window, "F1 scroll - "};
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && opt::inCategory(CONTROLS) && !touchShown() && pane->ScrollMax.y > pane->Scroll.y,
               "Button bindings can scroll with the touch pad off");
        if (pane) {
            auto rect = [&] { return ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]); };
            auto focus = [&](ImGuiID id) {
                ImGui::SetNavID(id, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                draw();
                expect(g.NavWindow == pane && g.NavId == id && g.NavIdIsAlive, "find the target control in the pane");
            };
            auto press = [&](ImGuiID id, ImVec2 point) {
                touch.pushMotion(point);
                touch.pushTouch(SDL_EVENT_FINGER_DOWN, 1, point);
                draw(2);
                expect(g.ActiveId == id && g.IO.MouseDown[0], "touch presses the intended control");
            };
            auto move = [&](ImVec2 point, ImVec2 delta) {
                const ImVec2 end(point.x + delta.x, point.y + delta.y);
                touch.pushMotion(end, delta);
                touch.pushTouch(SDL_EVENT_FINGER_MOTION, 1, end, delta);
                draw(2);
                return end;
            };
            auto scroll = [&](ImGuiID id) {
                const ImVec2 point = rect().GetCenter();
                const float before = pane->Scroll.y;
                press(id, point);
                const ImVec2 end = move(point, ImVec2(0, -12));
                touch.pushTouch(SDL_EVENT_FINGER_UP, 1, end);
                draw();
                expect(pane->Scroll.y > before, "upward touch drag scrolls the pane by release");
                expect(!capturing() && !modalOpen("Bind"), "touch scroll release does not start binding capture");
                expect(!ImGui::IsAnyItemActive() && !ImGui::IsAnyMouseDown(), "touch scroll releases the item and mouse");
                bool idle = true;
                for (int i = 0; i < 4; ++i) {
                    draw();
                    idle &= pane->Scroll.y > before && !capturing() && !ImGui::IsAnyItemActive() && !ImGui::IsAnyMouseDown();
                }
                expect(idle, "pane stays scrolled without delayed capture or a held press");
            };

            constexpr int button = 1, slot = 0;
            const auto original = padKey(button, slot);
            const ImGuiID table = ImHashStr("keys", 0, pane->GetID("controls"));
            const ImGuiID row = ImHashData(&button, sizeof(button), table);
            const ImGuiID column = ImHashData(&slot, sizeof(slot), row);
            const ImGuiID cell = ImHashStr("###box", 0, column); // (the box's own id, whatever its name)
            focus(cell);
            expect(pane->InnerClipRect.Contains(rect().GetCenter()), "Down's first binding button is in view");
            scroll(cell);
            auto cancel = [&] {
                pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
                draw();
                pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
                draw();
                expect(!capturing() && !modalOpen("Bind") && padKey(button, slot) == original,
                       "Escape cancels capture without changing the binding");
            };
            if (capturing()) cancel();
            draw(20); // Let the pane finish scrolling.
            for (int jitter : {0, 2}) {
                ImVec2 point = rect().GetCenter();
                press(cell, point);
                if (jitter) point = move(point, ImVec2(0, -jitter));
                touch.pushTouch(SDL_EVENT_FINGER_UP, 1, point);
                draw();
                expect(capturing() && modalOpen("Bind"), jitter ? "slight jitter still taps the binding button" :
                                                                "a fresh stationary tap starts binding capture");
                if (capturing()) cancel();
            }
            settingsSetInt("menu_mouse", 1);
            clickAt(window, rect().GetCenter(), draw);
            expect(capturing() && modalOpen("Bind"), "an ordinary mouse click starts binding capture");
            if (capturing()) cancel();

            // Only the first finger has a mouse. An interruption can lose its mouse up.
            const ImVec2 key = rect().GetCenter();
            press(cell, key);
            touch.pushFinger(SDL_EVENT_FINGER_DOWN, 2, key);
            touch.pushFinger(SDL_EVENT_FINGER_CANCELED, 2, key);
            draw();
            expect(g.ActiveId == cell && g.IO.MouseDown[0], "cancelling a second finger leaves the first press alone");
            touch.pushFinger(SDL_EVENT_FINGER_CANCELED, 1, key);
            draw(2);
            expect(!capturing() && !ImGui::IsAnyItemActive() && !ImGui::IsAnyMouseDown(),
                   "cancelling the pressing finger releases the button without capture");
            touch.pushMotion(key);
            touch.pushTouch(SDL_EVENT_FINGER_DOWN, 1, key);
            touch.pushTouch(SDL_EVENT_FINGER_CANCELED, 1, key);
            draw(4);
            expect(!capturing() && !ImGui::IsAnyItemActive() && !ImGui::IsAnyMouseDown(),
                   "cancellation before the next frame discards the queued touch press");
            if (capturing()) cancel();

            for (bool description : {false, true}) {
                const ImVec2 bar = searchTestScrollbarPoint(description);
                const ImGuiID id = pane->ParentWindow->GetID(description ? "##desc_scroll" : "##scroll");
                press(id, bar);
                const ImVec2 end = move(bar, ImVec2(0, -12));
                expect(g.ActiveId == id, description ? "a touch keeps dragging the help scrollbar" :
                                                      "a touch keeps dragging the pane scrollbar");
                touch.pushTouch(SDL_EVENT_FINGER_UP, 1, end);
                draw(2);
            }
            checkScrollbarDrags(touch, pane);

            showSetupSection(SYSTEM);
            opt::openCategory(SYSTEM, "About");
            draw(2);
            const ImGuiID about = ImHashStr("##rows0", 0, pane->GetID("system"));
            const ImGuiID heading = ImHashStr(tr("Xenogears PC port (GNU GPL v3 or later)"), 0, about);
            focus(heading);
            ImGui::ScrollToRectEx(pane, rect(), ImGuiScrollFlags_AlwaysCenterY | ImGuiScrollFlags_NoScrollParent);
            draw(30);
            expect(!pane->StateStorage.GetBool(heading), "the licence starts collapsed");
            scroll(heading);
            expect(!pane->StateStorage.GetBool(heading), "scrolling over the licence does not toggle it");

            showSetupSection(CAMERA);
            opt::openCategory(CAMERA, "Camera stick");
            draw(2);
            const ImGuiID camera = ImHashStr("##rows0", 0, pane->GetID("camera"));
            const ImGuiID slider = ImHashStr("##camera_turn_speed", 0, camera);
            focus(slider);
            const ImVec2 point = rect().GetCenter();
            press(slider, point);
            const int start = padCameraTurnSpeed();
            const ImVec2 end = move(point, ImVec2(rect().GetWidth() * 0.3f, -8));
            expect(g.ActiveId == slider && padCameraTurnSpeed() > start, "a sideways touch drag adjusts the slider");
            touch.pushTouch(SDL_EVENT_FINGER_UP, 1, end);
            draw();
            expect(!ImGui::IsAnyItemActive() && !ImGui::IsAnyMouseDown(), "the touch releases the slider");
        }
        opt::opened(false);
        resetSearchTestMenu();
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (saved[i]) settingsSet(keys[i], saved[i]->c_str());
            else settingsUnset(keys[i]);
        }
        skin::setUnit(previousUnit);
    });
}

template <typename Rows>
ImGuiWindow* drawSliderPage(Rows rows) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) ImGui_ImplSDL3_ProcessEvent(&event);
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(800, 650));
    ImGui::Begin("Slider edits");
    ImGuiWindow* pane = ImGui::GetCurrentWindow();
    menu::opt::rowsNow.clear();
    menu::OptionHelp help;
    help.begin();
    rows();
    help.finish();
    ImGui::End();
    ImGui::EndFrame();
    return pane;
}

template <typename Draw, typename Read>
void typeSlider(SDL_Window* window, Draw draw, ImGuiID id, const std::string& label, int typed, int expected, Read read) {
    // Use navigation only to find the widget. Ctrl+click opens its real temporary text input.
    ImGuiWindow* pane = draw();
    ImGui::SetNavID(id, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
    draw();
    const ImRect rect = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
    if (GImGui->NavWindow != pane || GImGui->NavId != id || !GImGui->NavIdIsAlive || !pane->InnerClipRect.Contains(rect)) {
        expect(false, (label + " slider is visible").c_str());
        return;
    }
    pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, true, SDL_KMOD_LCTRL);
    clickAt(window, rect.GetCenter(), draw);
    pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, false);
    draw();
    const auto* input = ImGui::GetInputTextState(id);
    expect(ImGui::TempInputIsActive(id) && input && input->HasSelection(), (label + " Ctrl+click selects text").c_str());
    ImGui::GetIO().AddInputCharactersUTF8(std::to_string(typed).c_str());
    draw();
    pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, true);
    draw();
    const int stored = read(); // Before the next frame can reduce a quantity to a smaller team cap.
    pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, false);
    draw();
    char description[160];
    snprintf(description, sizeof description, "%s typed %d, stored %d on Enter, expected %d",
             label.c_str(), typed, stored, expected);
    expect(ImGui::GetActiveID() != id && stored == expected && read() == expected, description);
}

void checkTypedSettingsSliders(SDL_Window* window) {
    using namespace menu;
    const struct {
        int section;
        const char *key, *id;
        int below, low, above, high, inside;
    } sliders[] = {
        {AUDIO, "volume", "##volume", -1, 0, 150, 100, 37},
        {AUDIO, "audio_latency", "##latency", 5, 10, 900, 250, 63},
        {AUDIO, "audio_latency_max", "##latency_max", 20, 40, 600, 500, 187},
        {CONTROLS, "touch_pad_opacity", "##touch_opacity", 5, 10, 150, 100, 43},
        {CONTROLS, "touch_pad_size", "##touch_size", 50, 60, 555, 140, 93},
    };
    settingsSet("menu_mode", "full");
    touchSetMode(1);
    opt::openCategory(AUDIO, "Sound");
    opt::openCategory(CONTROLS, "Touch pad");
    for (const auto& s : sliders) {
        auto draw = [&] { return drawSliderPage([&] { drawSection(s.section); }); };
        auto read = [&] { return settingsInt(s.key, -999); }; // Touch readers clamp even a bad stored value.
        settingsSetInt(s.key, s.above);
        ImGuiWindow* pane = draw();
        expect(read() == s.above, (std::string(s.key) + " is unchanged on display").c_str());
        const ImGuiID page = pane->GetID(s.section == AUDIO ? "audio" : "controls");
        const ImGuiID id = ImHashStr(s.id, 0, ImHashStr("##rows0", 0, page));
        typeSlider(window, draw, id, s.key, s.below, s.low, read);
        typeSlider(window, draw, id, s.key, s.above, s.high, read);
        typeSlider(window, draw, id, s.key, s.inside, s.inside, read);
    }
}

void checkTypedArenaSliders(SDL_Window* window) {
    using namespace menu;
    XgBeast enemy{};
    enemy.set = 17;
    enemy.type = 3;
    ArenaLoadout loadout{};
    for (int side : {0, 1}) {
        ArenaEnemyTeam& team = loadout.side[side];
        int quantity = 1;
        const int cap = pcArenaSideCap(side, side == 0 ? 2 : 0); // One slot left, then a full five.
        ImVec2 add;
        auto draw = [&] {
            return drawSliderPage([&] {
                opt::beginPage("arena", EXTRAS);
                arenaEnemyQuantity(team, quantity, cap, &enemy);
                add = GImGui->LastItemData.Rect.GetCenter();
                if (team.count) {
                    ImGui::SetNextItemOpen(true);
                    arenaEnemyStats(team, 0, "Test enemy");
                }
                opt::endPage();
            });
        };
        const ImGuiID page = draw()->GetID("arena");
        const ImGuiID slider = ImHashStr("##quantity", 0, ImHashStr("##rows0", 0, page));
        auto copies = [&](int typed, int expected) {
            typeSlider(window, draw, slider, "Quantity cap " + std::to_string(cap), typed, expected,
                       [&] { return quantity; });
        };
        copies(0, 1);
        clickAt(window, add, draw);
        expect(team.count == 1 && team.enemy[0].bank == enemy.set && team.enemy[0].type == enemy.type,
               "Add after typing 0 adds one chosen enemy");
        copies(8, cap);
        clickAt(window, add, draw);
        expect(team.count == 1, "Add cannot exceed the team cap");
        if (cap == 1) {
            copies(1, 1);
            continue;
        }
        copies(2, 2);
        clickAt(window, add, draw);
        expect(team.count == 3, "Add uses the in-range quantity");

        const int slot = 0;
        const ImGuiID stats = ImHashStr("##rows1", 0, ImHashData(&slot, sizeof slot, page));
        const int party[] = {1, 3, 255};
        char code[ARENA_LOADOUT_CODE];
        for (int stat = 0; stat < ARENA_ROSTER_STATS; ++stat) {
            const ImGuiID id = ImHashStr("##multiplier", 0, ImHashData(&stat, sizeof stat, stats));
            auto edit = [&](int typed, int expected) {
                typeSlider(window, draw, id, "Multiplier " + std::to_string(stat), typed, expected,
                           [&] { return team.multiplier[slot][stat]; });
                expect(pcArenaLoadoutEncode(&loadout, party, code) > 0, "edited enemy stats encode in the loadout");
            };
            edit(-1, 25);
            edit(555, 400);
            edit(137, 137);
        }
    }
}

void checkTypedSliders() {
    withMenuWindow([](SDL_Window* window) {
        const char* keys[] = {"menu_mode", "touch_pad", "volume", "audio_latency", "audio_latency_max",
                              "touch_pad_opacity", "touch_pad_size"};
        std::optional<std::string> saved[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) saved[i] = value;
        }
        checkTypedSettingsSliders(window);
        checkTypedArenaSliders(window);
        menu::opt::opened(false);
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (saved[i]) settingsSet(keys[i], saved[i]->c_str());
            else settingsUnset(keys[i]);
        }
        spuOutputApplySettings();
    });
}

void checkSliderClose() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* keys[] = {"menu_mouse", "menu_mode", "menu_reopen", "camera_turn_speed", "camera_tilt_speed",
                              "camera_invert_x", "camera_invert_y", "camera_stick_deadzone"};
        std::optional<std::string> saved[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) saved[i] = value;
        }
        settingsSetInt("menu_mouse", 1);
        settingsSet("menu_mode", "full");
        settingsSetInt("menu_reopen", 1);
        auto neighbours = [] {
            return std::array{padCameraInvertX(), padCameraInvertY(), padCameraTiltSpeed(), padCameraDeadzone()};
        };
        const auto before = neighbours();
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(draw() != -1, "F1 opens settings for a slider drag");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        showSetupSection(CAMERA);
        opt::openCategory(CAMERA, "Camera stick");
        draw();
        draw();
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && opt::inCategory(CAMERA), "show Camera stick for a mouse drag");
        if (pane) {
            const ImGuiID camera = ImHashStr("##rows0", 0, pane->GetID("camera"));
            const ImGuiID slider = ImHashStr("##camera_turn_speed", 0, camera);
            ImGui::SetNavID(slider, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw();
            expect(g.NavWindow == pane && g.NavId == slider && g.NavIdIsAlive, "locate Horizontal speed");
            const ImRect rect = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
            const ImVec2 centre = rect.GetCenter();
            const MenuTouch mouse{window, "F1 slider - "};
            auto drag = [&](float distance) {
                mouse.pushMotion(centre, {}, 0);
                draw();
                mouse.pushButton(true, centre, 0);
                draw();
                const int start = padCameraTurnSpeed();
                const ImVec2 end(centre.x + distance, centre.y);
                mouse.pushMotion(end, ImVec2(distance, 0), 0);
                draw();
                const int speed = padCameraTurnSpeed();
                expect(g.ActiveId == slider && g.IO.MouseDown[0] && speed > 25 && speed < 300 &&
                           (distance > 0 ? speed > start : speed < start),
                       "drag Horizontal speed to an interior value with the button held");
                return end;
            };
            const ImVec2 end = drag(rect.GetWidth() * 0.2f);
            const int dragged = padCameraTurnSpeed();
            auto unchanged = [&] { return padCameraTurnSpeed() == dragged && neighbours() == before; };
            // IsAnyItemHovered also counts the frame before F1.
            auto leave = [&] {
                return searchTestLeavingFrame(window) && !g.HoveredId && !g.HoveredWindow && !g.ActiveId;
            };
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
            expect(leave() && g.IO.MouseDown[0] && !ImGui::IsMousePosValid(),
                   "F1 ends the drag and hides the pointer with the mouse still down");
            if (padCameraTurnSpeed() != dragged)
                printf("Horizontal speed changed from %d%% to %d%% on the first leaving frame\n",
                       dragged, padCameraTurnSpeed());
            expect(unchanged(), "first leaving frame keeps the dragged speed");
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            bool steady = true;
            for (unsigned i = 1; i < menuMotion::LEAVING_FRAMES - 3; ++i)
                steady &= leave() && g.IO.MouseDown[0] && unchanged();
            expect(steady, "holding the button through the turn leaves the camera settings unchanged");
            mouse.pushButton(false, end, 0);
            expect(leave() && !g.IO.MouseDown[0] && unchanged(), "release during closing keeps the dragged speed");
            mouse.pushMotion(centre, {}, 0);
            mouse.pushButton(true, centre, 0);
            expect(leave() && unchanged(), "the leaving slider ignores a new mouse click");
            mouse.pushButton(false, centre, 0);
            expect(leave() && !g.IO.MouseDown[0] && unchanged(), "camera settings survive the last leaving frame");
            expect(draw() == -1 && !uiIsOpen() && unchanged(), "finish closing at the dragged speed");

            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
            expect(draw() == CAMERA && unchanged(), "reopen Camera at the dragged speed");
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            draw();
            const ImVec2 fresh = drag(-rect.GetWidth() * 0.2f);
            const int changed = padCameraTurnSpeed();
            mouse.pushButton(false, fresh, 0);
            draw();
            expect(!g.ActiveId && !g.IO.MouseDown[0] && changed != dragged && padCameraTurnSpeed() == changed &&
                       neighbours() == before, "a fresh drag after reopening changes only Horizontal speed");
        }
        opt::opened(false);
        resetSearchTestMenu();
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (saved[i]) settingsSet(keys[i], saved[i]->c_str());
            else settingsUnset(keys[i]);
        }
    });
}

void checkHiddenSliderArrows() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const float previousUnit = skin::unit();
        const char* keys[] = {"menu_mouse", "menu_mode", "menu_font_scale", "enemy_hp"};
        std::optional<std::string> saved[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) saved[i] = value;
        }
        settingsSetInt("menu_mouse", 1);
        settingsSet("menu_mode", "full");
        settingsSetInt("menu_font_scale", 150);
        expect(SDL_SetWindowSize(window, 480, 216), "size the dummy window for scrolling Enemy stats");
        resetSearchTestMenu();
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(searchTestToggleFrame(window) != -1, "F1 opens settings for Enemy stats");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        auto draw = [&](int frames = 1) {
            for (int i = 0; i < frames; ++i) searchTestToggleFrame(window);
        };
        auto stats = [] {
            std::array<int, GAMEPLAY_ENEMY_STAT_COUNT> values;
            for (int i = 0; i < GAMEPLAY_ENEMY_STAT_COUNT; ++i) values[i] = pcGameplayEnemyMultiplier(i);
            return values;
        };
        ImGuiContext& g = *GImGui;
        for (ImGuiKey key : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight}) {
            // A horizontal move can clear focus. Start every case on the first slider at the top.
            settingsSetInt("enemy_hp", 100);
            showSetupSection(BATTLES);
            opt::openCategory(BATTLES, "Enemy stats");
            draw(5);
            const MenuTouch mouse{window, std::string("Enemy HP ") + ImGui::GetKeyName(key) + " - "};
            ImGuiWindow* pane = g.NavWindow;
            mouse.check(pane && opt::inCategory(BATTLES) && pane->ScrollMax.y > 0, "open scrollable Enemy stats");
            if (!pane) continue;
            const ImGuiID table = ImHashStr("##rows0", 0, pane->GetID("battles"));
            auto slider = [&](int stat) { return ImHashStr("##enemy_stat", 0, ImHashData(&stat, sizeof(stat), table)); };
            auto focused = [&] {
                return g.NavWindow == pane && g.NavId == slider(GAMEPLAY_ENEMY_HP) && g.NavIdIsAlive &&
                       g.NavCursorVisible && !g.ActiveId;
            };
            auto rect = [&] { return ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]); };
            mouse.pushMotion(pane->InnerClipRect.GetCenter(), {}, 0);
            draw();
            const float range = pane->ScrollMax.y;
            const float hpBottom = rect().Max.y;
            auto expected = stats();
            mouse.check(focused() && pane->Scroll.y == 0 && pane->InnerClipRect.Contains(rect()) &&
                            expected[GAMEPLAY_ENEMY_HP] == 100, "focus visible HP at 100%");
            SDL_Event wheel = wheelEvent(window, -3);
            mouse.check(SDL_PushEvent(&wheel), "queue wheel down over the pane");
            bool stable = true;
            for (int i = 0; i < 30; ++i) {
                draw();
                stable &= pane->ScrollMax.y == range;
            }
            mouse.check(stable && pane->Scroll.y > 0 && rect().GetHeight() > 0 && rect().Max.y <= pane->InnerClipRect.Min.y,
                        "wheel fully clips HP above the pane with a constant scroll range");
            mouse.check(focused() && stats() == expected, "HP still has navigation focus and all stats are unchanged");
            for (bool down : {true, false}) {
                g.IO.AddKeyEvent(key, down);
                draw();
                printf("Hidden HP %s %s, %d%%, focus %s\n", ImGui::GetKeyName(key), down ? "press" : "release",
                       pcGameplayEnemyMultiplier(GAMEPLAY_ENEMY_HP), !g.NavId ? "cleared" : focused() ? "on HP" : "elsewhere");
                mouse.check(ImGui::IsKeyDown(key) == down && pane->ScrollMax.y == range && stats() == expected,
                            down ? "hidden press leaves every stat alone" : "hidden release leaves every stat alone");
            }

            // Keyboard focus stays on HP, so Down can reach the next hidden row.
            // A D-pad move clears focus, so select that row explicitly in those cases.
            const bool keyboard = key == ImGuiKey_LeftArrow || key == ImGuiKey_RightArrow;
            const float before = pane->Scroll.y;
            if (keyboard) {
                g.IO.AddKeyEvent(ImGuiKey_DownArrow, true);
                draw();
                g.IO.AddKeyEvent(ImGuiKey_DownArrow, false);
            } else {
                ImGui::SetNavID(slider(GAMEPLAY_ENEMY_ATTACK), ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            }
            draw(30);
            mouse.check(g.NavId == slider(GAMEPLAY_ENEMY_ATTACK) && g.NavIdIsAlive && pane->InnerClipRect.Contains(rect()) &&
                            hpBottom - pane->Scroll.y <= pane->InnerClipRect.Min.y, "focus Attack with HP still clipped");
            if (keyboard)
                mouse.check(rect().Max.y + pane->Scroll.y - before <= pane->InnerClipRect.Min.y,
                            "Down revealed an Attack slider that was fully above the pane");
            const bool left = key == ImGuiKey_LeftArrow || key == ImGuiKey_GamepadDpadLeft;
            const ImGuiKey back = left ? ImGuiKey_UpArrow : ImGuiKey_PageUp;
            g.IO.AddKeyEvent(back, true);
            draw();
            g.IO.AddKeyEvent(back, false);
            draw(30);
            mouse.check(focused() && pane->InnerClipRect.Contains(rect()),
                        left ? "Up scrolls HP back into view" : "PageUp scrolls HP back into view");
            expected = stats();
            expected[GAMEPLAY_ENEMY_HP] += left ? -1 : 1;
            for (bool down : {true, false}) {
                g.IO.AddKeyEvent(key, down);
                draw();
                mouse.check(focused() && stats() == expected,
                            down ? "visible press steps only HP by one" : "visible release keeps that step");
            }
        }
        opt::opened(false);
        resetSearchTestMenu();
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (saved[i]) settingsSet(keys[i], saved[i]->c_str());
            else settingsUnset(keys[i]);
        }
        skin::setUnit(previousUnit);
    });
}

void checkArcWheel() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const float previousUnit = skin::unit();
        const char* keys[] = {"touch_pad", "menu_font_scale", "menu_mouse", "menu_mode", "menu_reopen"};
        std::optional<std::string> saved[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) saved[i] = value;
        }
        touchSetMode(0);
        settingsSetInt("menu_font_scale", 100);
        settingsSetInt("menu_mouse", 1);
        settingsSet("menu_mode", "full");
        settingsSetInt("menu_reopen", 1);
        expect(SDL_SetWindowSize(window, 480, 240), "size the dummy window for a clipped commands arc");
        resetSearchTestMenu();
        auto draw = [&] {
            // ImGui can split a finger's mouse motion and wheel across frames.
            int section = searchTestToggleFrame(window);
            for (int i = 0; i < 4 && section != -1 && !GImGui->InputEventsQueue.empty(); ++i)
                section = searchTestToggleFrame(window);
            expect(section == -1 || GImGui->InputEventsQueue.empty(), "drain input before the next arc event");
            return section;
        };
        auto press = [&](SDL_Scancode code, SDL_Keycode key) {
            pushKey(window, code, key, true);
            draw();
            pushKey(window, code, key, false);
            return draw();
        };
        expect(press(SDL_SCANCODE_F1, SDLK_F1) == STATES && searchTestArcTop() == 0, "F1 starts at the top");
        const MenuTouch touch{window, "F1 arc - "};
        auto wheel = [&](float notches) {
            SDL_Event event = wheelEvent(window, notches);
            touch.check(SDL_PushEvent(&event), "queue physical wheel");
            draw();
            return searchTestArcTop();
        };
        for (bool finger : {false, true}) {
            auto scroll = [&](float notches, int parts) {
                ImVec2 point(400, 120);
                if (finger) {
                    touch.pushMotion(point);
                    touch.pushTouch(SDL_EVENT_FINGER_DOWN, 1, point);
                    draw();
                    touch.check(ImGui::IsMouseDown(0) && !ImGui::IsAnyItemHovered(), "press empty menu space");
                }
                const int start = searchTestArcTop();
                for (int i = 0; i < parts; ++i) {
                    if (finger) {
                        const ImVec2 delta(0, 40 * notches / parts);
                        point.y += delta.y;
                        touch.pushMotion(point, delta);
                        touch.pushTouch(SDL_EVENT_FINGER_MOTION, 1, point, delta);
                        draw();
                    } else {
                        wheel(notches / parts);
                    }
                    if (i + 1 < parts) touch.check(searchTestArcTop() == start, "no step before a full notch");
                }
                if (finger) {
                    touch.pushTouch(SDL_EVENT_FINGER_UP, 1, point);
                    draw();
                }
                return searchTestArcTop() - start;
            };
            const int down = scroll(-1, 1);
            const int up = scroll(1, 1);
            touch.check(down == 1 && up == -1, finger ? "40-pixel drags move one entry" : "whole notches move one entry");
            touch.check(scroll(-1, 4) == down, finger ? "four upward motions match one 40-pixel drag" :
                                                        "four quarter notches down match one whole notch");
            touch.check(scroll(1, 4) == up, finger ? "four downward motions match one 40-pixel drag" :
                                                     "four quarter notches up match one whole notch");
        }

        touch.check(wheel(0.75f) == 0, "overscrolling stays at the top");
        touch.check(wheel(-1) == 1, "one notch leaves the top after overscrolling");
        touch.check(wheel(-1.25f) == 2, "take the whole row from a larger movement");
        touch.check(wheel(-0.75f) == 3, "keep the fraction after a whole row");
        const int bottom = wheel(-SECTION_COUNT);
        touch.check(bottom > 3 && wheel(-0.75f) == bottom, "overscrolling stays at the bottom");
        touch.check(wheel(1) == bottom - 1, "one notch leaves the bottom after overscrolling");
        touch.check(wheel(SECTION_COUNT) == 0, "return to the first command");

        touch.check(wheel(-0.75f) == 0, "leave a fraction before changing page");
        touch.check(press(SDL_SCANCODE_E, SDLK_E) == CARDS, "change page with a fraction pending");
        touch.check(wheel(-0.25f) == 0, "changing page drops the fraction");
        touch.check(wheel(-0.5f) == 0, "leave a fraction before closing");
        touch.check(press(SDL_SCANCODE_F1, SDLK_F1) == -1, "close F1 with a fraction pending");
        touch.check(press(SDL_SCANCODE_F1, SDLK_F1) == CARDS, "resume F1 at Cards");
        touch.check(wheel(-0.25f) == 0, "resuming drops the fraction");
        touch.check(wheel(-0.5f) == 0, "leave a fraction before opening a pane");
        ImGuiWindow* arc = GImGui->NavWindow;
        showSetupSection(CARDS);
        touch.check(draw() == CARDS && GImGui->NavWindow != arc, "open the selected pane");
        touch.check(press(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE) == CARDS && GImGui->NavWindow == arc, "return to the arc");
        touch.check(wheel(-0.25f) == 0, "opening a pane drops the fraction");
        touch.check(wheel(-0.5f) == 0, "leave a fraction before opening help");
        press(SDL_SCANCODE_H, SDLK_H);
        touch.check(searchTestHelpPage() && wheel(-1) == 0, "help takes the wheel");
        press(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        touch.check(!searchTestHelpPage() && wheel(-0.25f) == 0, "opening help drops the fraction");
        touch.check(wheel(-0.75f) == 1, "the arc counts only fractions since closing help");

        opt::opened(false);
        resetSearchTestMenu();
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (saved[i]) settingsSet(keys[i], saved[i]->c_str());
            else settingsUnset(keys[i]);
        }
        skin::setUnit(previousUnit);
    });
}

void checkScrollRange() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const float previousUnit = skin::unit();
        const char* keys[] = {"menu_font_scale", "menu_mouse", "menu_mode"};
        std::optional<std::string> saved[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) saved[i] = value;
        }
        settingsSetInt("menu_font_scale", 100);
        settingsSetInt("menu_mouse", 1);
        settingsSet("menu_mode", "full");
        auto resize = [&](int height) {
            expect(SDL_SetWindowSize(window, 480, height), "resize the dummy window for pane scrolling");
        };
        auto draw = [&](int frames = 1) {
            for (int i = 0; i < frames; ++i) searchTestToggleFrame(window);
        };
        resize(240);
        openControlsForKeyCapture(window);
        opt::openCategory(CONTROLS, "Button bindings");
        draw(5);
        const MenuTouch mouse{window, "F1 scroll range - "};
        auto wheel = [&](float notches) {
            SDL_Event event = wheelEvent(window, notches);
            mouse.check(SDL_PushEvent(&event), "queue wheel input");
            draw();
        };
        ImGuiWindow* pane = GImGui->NavWindow;
        mouse.check(pane && opt::inCategory(CONTROLS) && pane->Scroll.y == 0, "start at the top of Button bindings");
        if (pane) {
            mouse.pushMotion(pane->InnerClipRect.GetCenter(), {}, 0);
            draw();
            wheel(-1);
            draw(30);
            const float step = pane->Scroll.y;
            mouse.check(step > 0 && 3 * step < pane->ScrollMax.y, "room for two more whole wheel steps");
            wheel(-1);
            mouse.check(pane->Scroll.y > step && pane->Scroll.y < 2 * step, "the next step is still gliding");
            wheel(-1);
            draw(30);
            const float pair = pane->Scroll.y - step;
            mouse.check(pair == 2 * step, "two consecutive notches travel two steps");

            wheel(-4);
            draw(30);
            const float bottom = pane->ScrollMax.y;
            mouse.check(pane->Scroll.y == bottom, "settle at the bottom of Button bindings");
            resize(360);
            draw(5);
            const float reduced = pane->ScrollMax.y;
            mouse.check(reduced > 0 && bottom - reduced > step && pane->Scroll.y == reduced,
                        "the pane still overflows after losing more than one step at the bottom");
            wheel(1);
            const float first = pane->Scroll.y;
            draw(30);
            const float settled = pane->Scroll.y;
            mouse.check(first < reduced && settled == std::max(0.0f, reduced - step),
                        "the first upward notch moves one step from the new bottom");
            wheel(1);
            draw(30);
            printf("F1 range: step %.0f, pair %.0f, bottom %.0f -> %.0f, up %.0f -> %.0f, second up %.0f\n",
                   step, pair, bottom, reduced, first, settled, pane->Scroll.y);

            // Controller fits in the taller window. Resize both ways without leaving the page.
            resize(240);
            showSetupSection(CONTROLS);
            opt::openCategory(CONTROLS, "Controller");
            draw(5);
            mouse.pushMotion(pane->InnerClipRect.GetCenter(), {}, 0);
            draw();
            wheel(-1);
            draw(30);
            const float before = pane->Scroll.y;
            mouse.check(before > 0, "scroll Controller before enlarging the window");
            resize(360);
            draw(5);
            mouse.check(pane->ScrollMax.y == 0 && pane->Scroll.y == 0, "Controller now fits entirely");
            resize(240);
            bool steady = true;
            for (int i = 0; i < 30; ++i) {
                draw();
                steady &= pane->Scroll.y == 0;
            }
            printf("F1 fit: before %.0f, restored %.0f of %.0f\n", before, pane->Scroll.y, pane->ScrollMax.y);
            mouse.check(pane->ScrollMax.y > 0 && steady, "no old glide resumes when overflow returns");
        }
        opt::opened(false);
        resetSearchTestMenu();
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (saved[i]) settingsSet(keys[i], saved[i]->c_str());
            else settingsUnset(keys[i]);
        }
        skin::setUnit(previousUnit);
    });
}

void checkPopupWheel() {
    using namespace menu;
    const float previousUnit = skin::unit();
    const char* keys[] = {"menu_font_scale", "menu_mouse", "menu_mode"};
    std::optional<std::string> saved[IM_COUNTOF(keys)];
    for (int i = 0; i < IM_COUNTOF(keys); ++i) {
        if (const char* value = settingsGet(keys[i])) saved[i] = value;
    }
    settingsSetInt("menu_font_scale", 150);
    settingsSetInt("menu_mouse", 1);
    settingsSet("menu_mode", "advanced");

    enum Case { OpenHelp, CloseHelp, CloseDropdown };
    for (Case test : {OpenHelp, CloseHelp, CloseDropdown}) {
        withMenuWindow([&](SDL_Window* window) {
            const bool dropdown = test == CloseDropdown;
            expect(SDL_SetWindowSize(window, 300, 216), "size the dummy window for scrollable popups and help");
            openControlsForKeyCapture(window);
            showSetupSection(DISPLAY);
            opt::openCategory(DISPLAY, dropdown ? "Quality" : "Textures and art"); // (that one has the longest descriptions)
            auto draw = [&](int frames = 1) {
                for (int i = 0; i < frames; ++i) searchTestToggleFrame(window);
            };
            draw(5);
            ImGuiContext& g = *GImGui;
            ImGuiWindow* pane = g.NavWindow;
            const MenuTouch mouse{window, dropdown ? "F1 dropdown - " : "F1 help - "};
            auto wheel = [&] {
                SDL_Event event = wheelEvent(window, -1);
                mouse.check(SDL_PushEvent(&event), "queue one notch down");
                draw();
                return g.FrameCount;
            };
            auto withinLock = [&](int start) {
                mouse.check(g.FrameCount - start < 0.70f * 60, "next notch precedes the old lock's expiry");
            };
            mouse.check(pane && pane->ScrollMax.y > pane->Scroll.y, "settings pane can scroll");
            if (!pane) return;
            if (dropdown) {
                // Render scale is the first control in Quality.
                clickAt(window, ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]).GetCenter(), draw);
                draw(4);
                mouse.check(!g.OpenPopupStack.empty(), "open Render scale");
                if (g.OpenPopupStack.empty()) return;
                ImRect overlap = g.OpenPopupStack.back().Window->InnerClipRect;
                overlap.ClipWith(pane->InnerClipRect);
                mouse.check(!overlap.IsInverted(), "the dropdown overlaps the pane");
                mouse.pushMotion(overlap.GetCenter(), {}, 0);
            } else {
                mouse.pushMotion(pane->InnerClipRect.GetCenter(), {}, 0);
            }
            draw();
            const ImVec2 pointer = g.IO.MousePos;
            int lastNotch = 0;
            if (test == OpenHelp) {
                const float top = pane->Scroll.y;
                const int first = wheel();
                draw(21);
                const float step = pane->Scroll.y - top;
                mouse.check(step > 0 && g.WheelingWindow == pane && g.WheelingWindowReleaseTimer > 0,
                            "the pane keeps its wheel lock between notches");
                lastNotch = wheel();
                withinLock(first);
                draw(21);
                mouse.check(pane->Scroll.y == top + 2 * step && g.WheelingWindow == pane &&
                            g.WheelingWindowReleaseTimer > 0, "a second notch adds one step and renews the lock");
            }
            const float before = pane->Scroll.y;
            if (!dropdown) {
                pushKey(window, SDL_SCANCODE_H, SDLK_H, true);
                draw();
                pushKey(window, SDL_SCANCODE_H, SDLK_H, false);
                draw(4);
                mouse.check(searchTestHelpPage(), "H opens the full page of the help");
            }
            ImGuiWindow* over = g.HoveredWindow; // the dropdown's list, or the full page's text
            const bool there = over && (dropdown ? over == g.OpenPopupStack.back().Window : over != pane);
            mouse.check(there && over->ScrollMax.y > over->Scroll.y, "the pointer is over what scrolls");
            if (!there) return;
            const float start = over->Scroll.y;
            const int scrolled = wheel();
            mouse.check(over->Scroll.y > start && g.WheelingWindow == over && pane->Scroll.y == before,
                        "the notch scrolls that alone on its input frame");
            if (test == OpenHelp) {
                withinLock(lastNotch);
                bool steady = true;
                for (int i = 0; i < 21; ++i) {
                    draw();
                    steady &= pane->Scroll.y == before;
                }
                mouse.check(steady, "the pane stays still through smooth scrolling");
            } else {
                pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
                draw();
                mouse.check(g.OpenPopupStack.empty() && !searchTestHelpPage(), "Escape closes it, scrolled");
                pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
                if (!dropdown) draw(); // (the page was not drawn meanwhile: a frame until the pointer is over it)
                wheel();
                withinLock(scrolled);
                mouse.check(g.HoveredWindow == pane && g.WheelingWindow == pane && pane->Scroll.y > before,
                            "the first notch after Escape scrolls the pane");
            }
            mouse.check(g.IO.MousePos.x == pointer.x && g.IO.MousePos.y == pointer.y, "the pointer stayed still");
        });
        opt::opened(false);
        resetSearchTestMenu();
    }
    for (int i = 0; i < IM_COUNTOF(keys); ++i) {
        if (saved[i]) settingsSet(keys[i], saved[i]->c_str());
        else settingsUnset(keys[i]);
    }
    skin::setUnit(previousUnit);
}

void checkTouchAfterLifecycle() {
    for (bool background : {false, true}) {
        const char* label = background ? "F1 background - " : "F1 focus loss - ";
        withTouchConfirm(label, [background](const MenuTouch& touch, ImVec2) {
            using namespace menu;
            SDL_Window* window = touch.window;
            auto push = [&](SDL_EventType type, const char* description) {
                SDL_Event event{};
                event.type = type;
                if (!background) event.window.windowID = SDL_GetWindowID(window);
                touch.check(SDL_PushEvent(&event), description);
            };
            // The old finger and its mouse never lift. Resume before drawing again.
            if (background) {
                push(SDL_EVENT_WILL_ENTER_BACKGROUND, "queue will enter background");
                push(SDL_EVENT_DID_ENTER_BACKGROUND, "queue did enter background");
                padPumpEvents();
                push(SDL_EVENT_WILL_ENTER_FOREGROUND, "queue will enter foreground");
                push(SDL_EVENT_DID_ENTER_FOREGROUND, "queue did enter foreground");
            } else {
                push(SDL_EVENT_WINDOW_FOCUS_LOST, "queue focus lost");
                padPumpEvents();
                push(SDL_EVENT_WINDOW_FOCUS_GAINED, "queue focus gained");
            }
            auto draw = [&] {
                searchTestMenuFrame(window);
                // ImGui can spread queued events over several frames.
                for (int i = 0; i < 3 && GImGui->InputEventsQueue.Size; ++i) searchTestMenuFrame(window);
            };
            draw();
            touch.check(!touchButtonHeld(touch.confirm), "resume releases touch confirm");
            touch.check(touchVBlank() == 0, "resume leaves the gameplay touch pad neutral");
            touch.check(!ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown), "resume releases F1 confirm");

            // The empty left margin, clear of even the controls' hit margins.
            const ImVec2 point(2, floorf(touch.size.y / 3));
            TouchControl controls[32];
            const int n = touchControls(controls, IM_COUNTOF(controls), touch.size.x, touch.size.y);
            const bool offPad = std::none_of(controls, controls + n, [point](const TouchControl& c) {
                return fabsf(point.x - c.x) <= c.w && fabsf(point.y - c.y) <= c.h;
            });
            touch.check(offPad, "fresh click is outside every touch control");
            if (!offPad) return;

            const ImGuiIO& io = ImGui::GetIO();
            SDL_Event motion{};
            motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.motion.windowID = SDL_GetWindowID(window);
            motion.motion.which = SDL_TOUCH_MOUSEID;
            motion.motion.x = point.x / touch.density;
            motion.motion.y = point.y / touch.density;
            touch.check(SDL_PushEvent(&motion), "queue buttonless touch mouse motion");
            draw();
            touch.check(io.MousePos.x == point.x && io.MousePos.y == point.y && !io.MouseDown[0],
                        "ImGui receives the buttonless motion at the fresh click point");
            touch.pushTouch(SDL_EVENT_FINGER_DOWN, 2, point);
            draw();
            touch.check(io.MouseDown[0], "ImGui receives the fresh touch mouse press");
            touch.pushTouch(SDL_EVENT_FINGER_UP, 2, point);
            draw();
            touch.check(!io.MouseDown[0], "ImGui receives the fresh touch mouse release");
        });
    }
}

void checkExtrasReopenKeys() {
    withMenuWindow([](SDL_Window* window) {
        ImGuiContext& extras = *ImGui::GetCurrentContext();
        constexpr ImGuiKey down = ImGuiKey_DownArrow;
        constexpr ImGuiKey mapped = ImGuiKey_GamepadDpadDown;
        bool wasDown = false;
        auto feed = [&](bool held, bool quiet = false) {
            menu::feedNavButton(extras.IO, mapped, held, wasDown, quiet, false);
        };
        auto frame = [] {
            SDL_Event event;
            bool released = false;
            while (SDL_PollEvent(&event)) {
                if (ImGui_ImplSDL3_ProcessEvent(&event) && event.type == SDL_EVENT_KEY_UP &&
                    event.key.scancode == SDL_SCANCODE_DOWN) released = true;
            }
            ImGui_ImplSDL3_NewFrame();
            ImGuiIO& io = ImGui::GetIO();
            io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
            menu::setFrameTiming(io, 1.0f / 60.0f);
            ImGui::NewFrame();
            ImGui::EndFrame();
            return released;
        };

        pushKey(window, SDL_SCANCODE_DOWN, SDLK_DOWN, true);
        feed(true);
        frame();
        expect(ImGui::IsKeyDown(down) && ImGui::IsKeyDown(mapped), "Extras holds Down and D-pad Down");
        // Leave a press in the queue. After the last frame releaseButtons()
        // sends a mapped release even though the button is physically held.
        extras.IO.AddMousePosEvent(12, 34);
        extras.IO.AddKeyEvent(ImGuiKey_Tab, true);
        feed(false);
        extras.IO.AddFocusEvent(false);
        extras.IO.AddFocusEvent(true);
        withMenuContext(window, [&](SDL_Window* window) {
            pushKey(window, SDL_SCANCODE_DOWN, SDLK_DOWN, false);
            expect(frame(), "the settings SDL backend receives the Down release");
        });
        expect(ImGui::IsKeyDown(down), "Extras missed the Down release while F1 was active");

        menu::resetExtrasKeys(extras);
        const auto& queue = extras.InputEventsQueue;
        expect(queue.Size == 3 && queue[0].Type == ImGuiInputEventType_MousePos &&
               queue[1].Type == ImGuiInputEventType_Focus && !queue[1].AppFocused.Focused &&
               queue[2].Type == ImGuiInputEventType_Focus && queue[2].AppFocused.Focused,
               "reopening leaves only the queued mouse and focus events in order");
        feed(true, true);
        expect(wasDown && !ImGui::IsKeyDown(mapped), "reopening quietly records the held D-pad button");

        float delay, rate;
        ImGui::GetTypematicRepeatRate(ImGuiInputFlags_RepeatRateNavMove, &delay, &rate);
        auto presses = [&](ImGuiKey key) { return ImGui::GetKeyPressedAmount(key, delay, rate); };
        bool held = false, tab = false, pad = false;
        int downPresses = 0;
        for (int i = 0; i < 40; ++i) {
            feed(true);
            frame();
            held |= ImGui::IsKeyDown(down);
            downPresses += presses(down);
            tab |= ImGui::IsKeyDown(ImGuiKey_Tab) || presses(ImGuiKey_Tab);
            pad |= ImGui::IsKeyDown(mapped) || presses(mapped);
        }
        expect(!held, "Down stays up for 40 frames after reopening");
        expect(downPresses == 0, "Down gives no presses or navigation repeats after reopening");
        expect(!tab, "the queued Tab press never reaches the reopened Extras");
        expect(!pad, "holding D-pad Down through reopening makes no press or repeat");

        feed(false);
        frame();
        expect(!wasDown && !ImGui::IsKeyDown(mapped) && !presses(mapped), "the held D-pad button releases quietly");
        pushKey(window, SDL_SCANCODE_DOWN, SDLK_DOWN, true);
        feed(true);
        frame();
        expect(ImGui::IsKeyPressed(down, false) && presses(down) == 1, "fresh Down presses once on its first frame");
        expect(ImGui::IsKeyPressed(mapped, false), "fresh D-pad Down presses after release");
        pushKey(window, SDL_SCANCODE_DOWN, SDLK_DOWN, false);
        feed(false);
        frame();
        expect(!ImGui::IsKeyDown(down) && !ImGui::IsKeyDown(mapped), "fresh Down and D-pad Down both release");
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    });
}

void checkHeldMenuArrow() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(draw() != -1, "F1 opens settings for held Down");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        draw();
        int section = draw();
        pushKey(window, SDL_SCANCODE_DOWN, SDLK_DOWN, true);
        bool stepped = true;
        for (int age = 0; age <= 36; ++age) {
            if (age == 30 || age == 34) pushKey(window, SDL_SCANCODE_DOWN, SDLK_DOWN, true, SDL_KMOD_NONE, true);
            const int next = draw();
            // The cursor shows from the start: the first Down moves it at once.
            stepped &= (next != section) == (age == 0 || age == 32 || age == 36);
            section = next;
        }
        pushKey(window, SDL_SCANCODE_DOWN, SDLK_DOWN, false);
        expect(draw() == section && stepped, "held keyboard Down repeats through commands at ages 32 and 36");
        resetSearchTestMenu();
    });
}

// The cursor on a setting's row, as from a result of the Search.
template <typename Draw>
void jumpToRow(const menu::opt::Entry& row, Draw draw) {
    using namespace menu;
    opt::jump = {};
    opt::jump.pending = true;
    opt::jump.section = row.section;
    opt::jump.submenu = row.submenu;
    opt::jump.group = row.group;
    opt::jump.label = row.label;
    for (int i = 0; i < 4; ++i) draw();
}

// The press that binds Start or Select is only that, held or let go: it resets nothing and opens no help. Pressed again it does.
void checkHeldMenuKeyAfterBind() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        for (int button = 0; button < PAD_BUTTONS; ++button) {
            const std::string name = padButtonName(button), setting = "key_" + name;
            if (name != "start" && name != "select") continue;
            bool unused = true;
            for (int b = 0; b < PAD_BUTTONS; ++b)
                for (int slot = 0; slot < PAD_KEYS; ++slot) unused &= padKey(b, slot) != SDL_SCANCODE_J;
            expect(unused, "J starts unbound");
            if (!unused) return;
            const auto original = padKey(button, 0);
            const KeepSettings keep{setting.c_str(), "pad_stick_deadzone"};
            const opt::Spec& zone = *opt::findSpec("pad_stick_deadzone");
            const int before = zone.value(), changed = zone.fallback() + 10;
            zone.set(zone.arg, changed);
            openControlsForKeyCapture(window);
            auto draw = [&] { return searchTestToggleFrame(window); };
            jumpToRow({CONTROLS, "", "Controller", zone.label, "", ""}, draw);
            expect(opt::inCategory(CONTROLS) && opt::cursorRowChanged(), "the cursor is on a changed row");
            startSearchTestKeyCapture(button);
            draw();
            expect(capturing() && modalOpen("Bind"), ("Bind asks for a key of " + name).c_str());

            auto quiet = [&] { return !searchTestHelpPage() && zone.value() == changed && !searchTestClosing(); };
            pushKey(window, SDL_SCANCODE_J, SDLK_J, true);
            draw();
            expect(!capturing() && !modalOpen("Bind") && padKey(button, 0) == SDL_SCANCODE_J,
                   ("J closes Bind and becomes " + name).c_str());
            bool still = quiet();
            for (int i = 0; i < 40; ++i) still &= draw() == CONTROLS && quiet();
            expect(still, ("the key held after binding " + name + " does nothing for 40 frames").c_str());
            pushKey(window, SDL_SCANCODE_J, SDLK_J, false);
            draw();
            const bool let = quiet();
            pushKey(window, SDL_SCANCODE_J, SDLK_J, true);
            draw();
            expect(let && (name == "start" ? zone.value() == zone.fallback() && !searchTestHelpPage() :
                                             searchTestHelpPage() && zone.value() == changed),
                   name == "start" ? "a fresh Start key resets the row" : "a fresh Select key opens the row's full page");
            pushKey(window, SDL_SCANCODE_J, SDLK_J, false);
            draw();

            zone.set(zone.arg, before);
            padSetKey(button, 0, original);
            opt::opened(false);
            resetSearchTestMenu();
        }
    });
}

void checkHeldDpadAfterBind(SDL_Window* window, SDL_Joystick* joystick) {
    using namespace menu;
    openControlsForKeyCapture(window);
    auto draw = [&] { return searchTestToggleFrame(window); };
    auto down = [&](bool held) {
        expect(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_DPAD_DOWN, held),
               "set virtual D-pad Down state");
        SDL_UpdateJoysticks();
        draw();
    };
    ImGuiContext& g = *GImGui;
    const ImGuiID cursor = g.NavId;
    expect(cursor && g.NavIdIsAlive, "Controls starts on a live item before Bind");
    constexpr int cross = 4; // PS1 Cross in pad.h's button order.
    const auto original = padKey(cross, 0);
    startSearchTestKeyCapture(cross);
    draw();
    expect(capturing() && modalOpen("Bind"), "Bind asks for a Cross key");

    down(true);
    expect(!capturing() && !modalOpen("Bind") && padKey(cross, 0) == original,
           "D-pad Down cancels Bind without changing the key");
    bool stayed = g.NavId == cursor;
    for (int i = 0; i < 40; ++i) {
        stayed &= draw() == CONTROLS && g.NavId == cursor;
    }
    expect(stayed, "held D-pad Down leaves the Controls cursor in place for 40 frames");
    down(false);
    const ImGuiID released = g.NavId;
    down(true);
    draw(); // Apply ImGui's navigation request.
    expect(g.NavId && g.NavIdIsAlive && g.NavId != released, "fresh D-pad Down moves the cursor after release");
    down(false);
    resetSearchTestMenu();
}

void checkGuideKeepsGamepadCapture() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
        SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0xc0de/0x0007");
        const bool gamepads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        expect(gamepads, "initialize SDL gamepads for Guide capture");
        if (gamepads) {
            SDL_VirtualJoystickDesc desc;
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            desc.vendor_id = 0xc0de;
            desc.product_id = 0x0007;
            desc.name = "Guide capture fixture";
            const SDL_JoystickID device = SDL_AttachVirtualJoystick(&desc);
            expect(device != 0, "attach virtual gamepad for Guide capture");
            if (device) {
                resetSearchTestMenu();
                const int previousProfile = padProfilePort();
                pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
                expect(searchTestToggleFrame(window) != -1, "F1 opens settings for Guide capture");
                pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
                showSetupSection(CONTROLS);
                expect(searchTestToggleFrame(window) == CONTROLS, "show Controls for Guide capture");

                const int port = padProfileDevice(0) == device ? 0 : 1;
                const bool registered = padProfileDevice(port) == device;
                expect(registered, "pad event pump registers the virtual controller");
                if (registered) {
                    padSelectProfile(port);
                    constexpr int cross = 4; // PS1 Cross in pad.h's button order.
                    const int before = padGamepadInput(cross);
                    const auto replacement = before == SDL_GAMEPAD_BUTTON_SOUTH
                        ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH;

                    // A bind saves the entire device profile, including any displaced binding.
                    char guid[33];
                    SDL_GUIDToString(SDL_GetGamepadGUIDForID(device), guid, sizeof(guid));
                    std::vector<std::pair<std::string, std::optional<std::string>>> saved;
                    auto saveSetting = [&](const char* suffix) {
                        std::string key = std::string("pad_") + guid + "_" + suffix;
                        const char* value = settingsGet(key.c_str());
                        saved.emplace_back(key, value ? std::optional<std::string>(value) : std::nullopt);
                    };
                    for (int button = 0; button < PAD_BUTTONS; ++button) saveSetting(padButtonName(button));
                    saveSetting("stick_dpad");
                    saveSetting("stick_deadzone");

                    startSearchTestGamepadCapture(cross);
                    searchTestToggleFrame(window);
                    constexpr auto anyPopup = ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel;
                    expect(capturing() && ImGui::IsPopupOpen(nullptr, anyPopup),
                           "gamepad Bind prompt starts capture");

                    // Queue the controller events directly so Guide release is independent of SDL's hold delay.
                    pushGamepadButton(device, SDL_GAMEPAD_BUTTON_GUIDE, true);
                    expect(searchTestToggleFrame(window) != -1, "Guide down keeps the F1 menu open");
                    expect(capturing(), "Guide down keeps gamepad capture active");
                    expect(ImGui::IsPopupOpen(nullptr, anyPopup), "Guide down keeps the Bind prompt open");
                    expect(padGamepadInput(cross) == before, "Guide down preserves the selected binding");

                    pushGamepadButton(device, SDL_GAMEPAD_BUTTON_GUIDE, false);
                    searchTestToggleFrame(window);
                    expect(capturing(), "Guide up keeps gamepad capture active");
                    pushGamepadButton(device, replacement, true);
                    searchTestToggleFrame(window);
                    pushGamepadButton(device, replacement, false);
                    searchTestToggleFrame(window);
                    expect(!capturing(), "a valid button completes gamepad capture after Guide");
                    expect(padGamepadInput(cross) == replacement, "capture binds the valid button after Guide");

                    pushGamepadButton(device, SDL_GAMEPAD_BUTTON_GUIDE, true);
                    expect(searchTestToggleFrame(window) == -1, "Guide closes the F1 menu after capture ends");
                    pushGamepadButton(device, SDL_GAMEPAD_BUTTON_GUIDE, false);
                    if (capturing()) {
                        SDL_Event cancel{};
                        cancel.type = SDL_EVENT_KEY_DOWN;
                        cancel.key.scancode = SDL_SCANCODE_ESCAPE;
                        captureEvent(&cancel);
                    }
                    for (const auto& [key, value] : saved) {
                        if (value) settingsSet(key.c_str(), value->c_str());
                        else settingsUnset(key.c_str());
                    }
                }
                expect(SDL_DetachVirtualJoystick(device), "detach virtual gamepad after Guide capture");
                padPumpEvents();
                padSelectProfile(previousProfile);
                resetSearchTestMenu();
            }
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
        SDL_ResetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT);
        SDL_ResetHint(SDL_HINT_JOYSTICK_HIDAPI);
    });
}

void checkStickChordWithMenuUnavailable(SDL_Window* window, SDL_Joystick* joystick) {
    using namespace menu;
    resetSearchTestMenu();
    searchTestSetReady(false);
    auto click = [&](SDL_GamepadButton stick, bool down) {
        expect(SDL_SetJoystickVirtualButton(joystick, stick, down),
               "set virtual stick button state for unavailable menu");
        SDL_UpdateJoysticks();
        padPumpEvents();
    };

    constexpr auto left = SDL_GAMEPAD_BUTTON_LEFT_STICK;
    constexpr auto right = SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    click(left, true);
    expect(!searchTestTogglePending(), "L3 alone queues no toggle while the menu is unavailable");
    click(right, true);
    expect(searchTestTogglePending(), "L3+R3 queues a toggle while the menu is unavailable");
    expect(uiVBlank() == 0, "vblank declines to open the unavailable menu");
    expect(!uiIsOpen(), "unavailable menu stays closed");
    expect(!searchTestTogglePending(), "vblank consumes the unavailable menu toggle");

    searchTestSetReady(true);
    for (int i = 0; i < 3; ++i) {
        expect(searchTestToggleFrame(window) == -1, "held chord leaves the now-ready menu closed");
    }
    click(right, false);
    expect(searchTestToggleFrame(window) == -1, "releasing R3 leaves the now-ready menu closed");
    click(right, true);
    expect(searchTestToggleFrame(window) != -1, "fresh R3 opens the now-ready menu while L3 is held");
    click(right, false);
    click(left, false);
}

template <typename Check>
void withMenuGamepad(const char* name, Check check) {
    withMenuWindow([&](SDL_Window* window) {
        using namespace menu;
        // The hidden dummy window cannot take focus.
        const char* hints[] = {SDL_HINT_JOYSTICK_HIDAPI, SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT,
                               SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS};
        const char* values[] = {"0", "0xc0de/0x0007", "1"};
        std::optional<std::string> previousHints[3];
        for (int i = 0; i < 3; ++i) {
            if (const char* value = SDL_GetHint(hints[i])) previousHints[i] = value;
            SDL_SetHint(hints[i], values[i]);
        }
        const bool gamepads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        expect(gamepads, "initialize SDL gamepads for menu input");
        if (gamepads) {
            SDL_VirtualJoystickDesc desc;
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            desc.vendor_id = 0xc0de;
            desc.product_id = 0x0007;
            desc.name = name;
            const SDL_JoystickID device = SDL_AttachVirtualJoystick(&desc);
            expect(device != 0, "attach virtual gamepad for menu input");
            if (device) {
                const int previousProfile = padProfilePort();
                resetSearchTestMenu();
                SDL_Joystick* joystick = SDL_OpenJoystick(device);
                expect(joystick != nullptr, "open virtual joystick for menu input");
                if (joystick) {
                    check(window, joystick);
                    SDL_CloseJoystick(joystick);
                }
                expect(SDL_DetachVirtualJoystick(device), "detach virtual gamepad after menu input");
                padPumpEvents();
                padSelectProfile(previousProfile);
                resetSearchTestMenu();
            }
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
        for (int i = 0; i < 3; ++i) {
            if (previousHints[i]) SDL_SetHint(hints[i], previousHints[i]->c_str());
            else SDL_ResetHint(hints[i]);
        }
    });
}

// The SDL backend targets the window with keyboard focus. Apply ImGui's request
// directly to the hidden dummy window, which cannot take that focus.
void applySearchTextInput(SDL_Window* window) {
    if (GImGui->PlatformImeData.WantTextInput) SDL_StartTextInput(window);
    else SDL_StopTextInput(window);
}

ImGuiID pressSearchShortcut(SDL_Window* window) {
    using namespace menu;
    pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, true, SDL_KMOD_LCTRL);
    pushKey(window, SDL_SCANCODE_F, SDLK_F, true, SDL_KMOD_LCTRL);
    expect(searchTestMenuFrame(window) == SEARCH, "Ctrl+F selects Search");
    pushKey(window, SDL_SCANCODE_F, SDLK_F, false, SDL_KMOD_LCTRL);
    pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, false);
    searchTestMenuFrame(window); // Apply the focus request. The next frame must see the first key.
    const ImGuiID queryId = searchTestQueryId();
    expect(queryId && ImGui::GetActiveID() == queryId, "the query takes focus on Ctrl+F release");
    applySearchTextInput(window);
    expect(SDL_TextInputActive(window) && !ImGui::GetIO().WantTextInput,
           "SDL accepts text before ImGui publishes WantTextInput");
    return queryId;
}

ImGuiID activateSearchQuery(SDL_Window* window) {
    using namespace menu;
    resetSearchTestMenu();
    opt::query[0] = '\0';
    searchTestMenuFrame(window);
    return pressSearchShortcut(window);
}

void checkSearchReopen() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* reopen = settingsGet("menu_reopen");
        const auto previousReopen = reopen ? std::optional<std::string>(reopen) : std::nullopt;
        const std::string previousQuery = opt::query;
        const int previousMatches = opt::matches;
        const auto previousFirst = opt::firstMatch, previousName = opt::firstNameMatch;
        auto previousResults = std::move(opt::searchTestMatches);
        const int previousRow = opt::currentRow;
        const bool previousChanged = opt::currentChanged;
        settingsSetInt("menu_reopen", 1);
        resetSearchTestMenu();
        opt::query[0] = '\0';

        // Let the SDL backend control text input on its focused window.
        SDL_ShowWindow(window);
        SDL_RaiseWindow(window);
        expect(SDL_GetKeyboardFocus() == window, "Search window has keyboard focus");
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto f1 = [&](bool down) {
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, down);
            return draw();
        };
        expect(f1(true) != -1, "F1 opens settings for Search");
        f1(false);
        pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, true, SDL_KMOD_LCTRL);
        pushKey(window, SDL_SCANCODE_F, SDLK_F, true, SDL_KMOD_LCTRL);
        expect(draw() == SEARCH, "Ctrl+F opens Search before closing with F1");
        pushKey(window, SDL_SCANCODE_F, SDLK_F, false, SDL_KMOD_LCTRL);
        pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, false);
        draw();
        ImGui::GetIO().AddInputCharactersUTF8("audio");
        for (int i = 0; i < 4; ++i) draw(); // Let the caret settle after the edit.
        const ImGuiID queryId = searchTestQueryId();
        const ImVec2 caret = GImGui->PlatformImeData.InputPos;
        auto editing = [&] {
            return queryId && ImGui::GetActiveID() == queryId && ImGui::GetIO().WantTextInput &&
                   strcmp(opt::query, "audio") == 0;
        };
        expect(editing(), "Search is editing audio before closing");
        expect(SDL_TextInputActive(window), "SDL text input is active before closing Search");

        expect(f1(true) == -1, "F1 closes Search");
        expect(f1(false) == -1, "Search stays closed on F1 release");
        expect(!SDL_TextInputActive(window), "SDL text input is off while Search is closed");
        expect(f1(true) == SEARCH, "F1 restores Search");
        const ImVec2 restored = GImGui->PlatformImeData.InputPos;
        expect(editing() && restored.x == caret.x && restored.y == caret.y,
               "Search restores the active query and unchanged caret");
        expect(SDL_TextInputActive(window), "SDL text input restarts on the first restored Search frame");
        f1(false);

        opt::opened(false);
        resetSearchTestMenu();
        snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
        opt::matches = previousMatches;
        opt::firstMatch = previousFirst;
        opt::firstNameMatch = previousName;
        opt::searchTestMatches = std::move(previousResults);
        opt::currentRow = previousRow;
        opt::currentChanged = previousChanged;
        if (previousReopen) settingsSet("menu_reopen", previousReopen->c_str());
        else settingsUnset("menu_reopen");
    });
}

void checkSearchHeadingReset() {
    withMenuGamepad("Search heading fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        const char* keys[] = {"menu_mode", "menu_mouse", "text_hold_fast", "pause_minimized"};
        std::optional<std::string> previous[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
        }
        const std::string previousQuery = opt::query;
        const bool previousChangedOnly = opt::changedOnly;
        const int previousMatches = opt::matches;
        const auto previousFirst = opt::firstMatch, previousName = opt::firstNameMatch;
        auto previousResults = std::move(opt::searchTestMatches);
        const int previousRow = opt::currentRow;
        const bool previousChanged = opt::currentChanged;
        settingsSet("menu_mode", "advanced");
        settingsSetInt("menu_mouse", 1);
        settingsSetInt("text_hold_fast", 4);
        settingsSetInt("pause_minimized", 1);

        auto draw = [&] {
            opt::searchTestMatches.clear();
            return searchTestMenuFrame(window);
        };
        auto press = [&](SDL_Scancode scancode, SDL_Keycode key) {
            for (bool down : {true, false}) {
                pushKey(window, scancode, key, down);
                draw();
            }
        };
        const ImGuiID queryId = activateSearchQuery(window);
        opt::changedOnly = true;
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.windowID = SDL_GetWindowID(window);
        text.text.text = "while";
        expect(SDL_PushEvent(&text), "queue the shared Search word");
        ImGuiContext& g = *GImGui;
        expect(draw() == SEARCH && g.ActiveId == queryId && g.IO.WantTextInput, "Search is editing the query");
        press(SDL_SCANCODE_TAB, SDLK_TAB);
        applySearchTextInput(window);
        expect(draw() == SEARCH && !g.IO.WantTextInput && !ImGui::IsAnyItemActive() && !SDL_TextInputActive(window),
               "Tab finishes editing before the Search resets");
        const auto& results = opt::searchTestMatches;
        expect(results.size() == 2 && results[0].section == LANGUAGE && results[0].group == "Text" &&
                   results[1].section == SYSTEM && results[1].group == "Advanced",
               "Only changed shows Text followed by System > Advanced");

        ImGuiWindow* pane = g.NavWindow;
        expect(pane != nullptr, "Search has a navigation window");
        if (pane) {
            const ImGuiID language = pane->GetID("language"), system = pane->GetID("system");
            const ImGuiID hold = ImHashStr("##text_hold_fast", 0, ImHashStr("##rows0", 0, language));
            const ImGuiID pause = ImHashStr("##pause_minimized", 0, ImHashStr("##rows0", 0, system));
            const std::string title = std::string(tr(sectionNames[SYSTEM])) + " > " + tr("Advanced");
            const ImGuiID heading = ImHashStr(title.c_str(), 0, ImHashStr(title.c_str(), 0, system));
            auto focused = [&](ImGuiID id) { return g.NavWindow == pane && g.NavId == id && g.NavIdIsAlive; };
            auto center = [&] { return ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[g.NavLayer]).GetCenter(); };
            auto reset = [&](bool start, int expectedHold, const char* description) {
                for (bool down : {true, false}) {
                    if (start) {
                        expect(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_START, down),
                               "set Start on the virtual controller");
                        SDL_UpdateJoysticks();
                    } else {
                        pushKey(window, SDL_SCANCODE_DELETE, SDLK_DELETE, down);
                    }
                    draw();
                }
                expect(settingsInt("text_hold_fast", -1) == expectedHold && settingsInt("pause_minimized", -1) == 1,
                       description);
                // Keep both results in Only changed for the next input.
                settingsSetInt("text_hold_fast", 4);
                draw();
            };

            for (int i = 0; i < 4 && !focused(hold); ++i) press(SDL_SCANCODE_DOWN, SDLK_DOWN);
            expect(focused(hold) && opt::cursorRowChanged(), "the first Search result offers reset");
            const ImVec2 rowPoint = center();
            press(SDL_SCANCODE_DOWN, SDLK_DOWN);
            const ImVec2 headingPoint = center();
            expect(focused(heading) && g.NavCursorVisible && !opt::cursorRowChanged(),
                   "the cursor on System > Advanced offers no reset");
            reset(false, 4, "Delete on the focused heading leaves both settings changed");
            reset(true, 4, "Start on the focused heading leaves both settings changed");
            press(SDL_SCANCODE_UP, SDLK_UP);
            expect(focused(hold) && opt::cursorRowChanged(), "Up returns to the changed text speed result");
            reset(true, 0, "Start resets only the focused text speed result");

            // Click the label to put the mouse in charge without opening the combo.
            clickAt(window, ImVec2(pane->WorkRect.Min.x, rowPoint.y), draw);
            const MenuTouch mouse{window, "Search - "};
            mouse.pushMotion(headingPoint, {}, 0);
            draw();
            expect(!g.NavCursorVisible && g.HoveredId == heading && !opt::cursorRowChanged(),
                   "the mouse over System > Advanced offers no reset");
            reset(false, 4, "Delete over the heading leaves both settings changed");
            mouse.pushMotion(rowPoint, {}, 0);
            draw();
            expect(g.HoveredId == hold && opt::cursorRowChanged(), "the mouse over the text speed result offers reset");
            reset(false, 0, "Delete resets only the hovered text speed result");

            clickAt(window, headingPoint, draw);
            expect(draw() == SYSTEM && opt::inCategory(SYSTEM) && opt::sectionSubmenu[SYSTEM] == "Advanced",
                   "clicking the heading opens System > Advanced");
            expect(draw() == SYSTEM && focused(pause), "the heading jump focuses Pause when minimised");
        }

        opt::opened(false);
        snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
        opt::changedOnly = previousChangedOnly;
        opt::matches = previousMatches;
        opt::firstMatch = previousFirst;
        opt::firstNameMatch = previousName;
        opt::searchTestMatches = std::move(previousResults);
        opt::currentRow = previousRow;
        opt::currentChanged = previousChanged;
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
    });
}

void checkSearchHeldStart() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* keys[] = {"menu_mode", "pause_minimized", "key_start", "key_square"};
        std::optional<std::string> previous[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
        }
        constexpr int square = 6, start = 12; // pad.h's button order: Z, Square's own key, is Start's here
        padSetKey(start, 1, SDL_SCANCODE_Z);
        settingsSet("menu_mode", "advanced");
        settingsSetInt("pause_minimized", 1);
        auto pause = [] { return settingsInt("pause_minimized", -1); };
        auto draw = [&] { return searchTestMenuFrame(window); };
        const ImGuiID queryId = activateSearchQuery(window);
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.windowID = SDL_GetWindowID(window);
        text.text.text = "pause_minimi";
        expect(SDL_PushEvent(&text), "queue the Search prefix");
        expect(draw() == SEARCH && ImGui::GetActiveID() == queryId && ImGui::GetIO().WantTextInput &&
                   strcmp(opt::query, "pause_minimi") == 0 && pause() == 1,
               "Search is editing pause_minimi with Pause when minimised on");

        // One event pump. ImGui can process the text and Return on separate frames.
        pushKey(window, SDL_SCANCODE_Z, SDLK_Z, true);
        text.text.text = "z";
        expect(SDL_PushEvent(&text), "queue z with Z down");
        pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, true);
        pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, false);
        bool unchanged = true;
        int section = SEARCH;
        for (int i = 0; i < 5; ++i) {
            section = draw();
            unchanged &= pause() == 1;
        }
        applySearchTextInput(window);
        const char* category = opt::submenuTitle(SYSTEM);
        expect(strcmp(opt::query, "pause_minimiz") == 0 && !ImGui::GetIO().WantTextInput &&
                   section == SYSTEM && category && strcmp(category, tr("Advanced")) == 0,
               "Return opens System > Advanced for pause_minimiz and ends editing");
        auto focused = [] {
            ImGuiContext& g = *GImGui;
            if (!g.NavWindow || !g.NavIdIsAlive) return false;
            const ImGuiID table = ImHashStr("##rows0", 0, g.NavWindow->GetID("system"));
            return g.NavId == ImHashStr("##pause_minimized", 0, table);
        };
        expect(focused(), "Search focuses the Pause when minimised control");
        for (int i = 0; i < 4; ++i) {
            unchanged &= draw() == SYSTEM && focused() && pause() == 1;
        }
        expect(unchanged, "held typing Z leaves Pause when minimised on through the jump and four focused frames");
        pushKey(window, SDL_SCANCODE_Z, SDLK_Z, false);
        const bool releasedOn = draw() == SYSTEM && focused() && pause() == 1;
        expect(releasedOn, "releasing typing Z leaves Pause when minimised on");
        pushKey(window, SDL_SCANCODE_Z, SDLK_Z, true);
        expect(draw() == SYSTEM && focused() && releasedOn && pause() == 0,
               "the first fresh Z resets Pause when minimised from on to off");
        pushKey(window, SDL_SCANCODE_Z, SDLK_Z, false);
        draw();

        padSetKey(start, 1, SDL_SCANCODE_UNKNOWN);
        padSetKey(square, 0, SDL_SCANCODE_Z);
        opt::query[0] = '\0';
        opt::opened(false);
        resetSearchTestMenu();
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
    });
}

void checkSearchHeldR1() {
    withMenuGamepad("Search R1 fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        auto draw = [&] { return searchTestMenuFrame(window); };
        const auto* r1 = ImGui::GetKeyData(ImGuiKey_GamepadR1);
        draw();
        pushKey(window, SDL_SCANCODE_E, SDLK_E, true);
        expect(draw() == CARDS && r1->Down, "E holds R1 before Search");
        pressSearchShortcut(window);
        expect(draw() == SEARCH && ImGui::GetIO().WantTextInput && !r1->Down,
               "starting text capture releases the held R1 in ImGui");
        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
        draw();
        pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
        draw();
        applySearchTextInput(window);
        expect(draw() == SEARCH && !ImGui::GetIO().WantTextInput && !r1->Down,
               "ending text capture with E held leaves R1 up in ImGui");
        pushKey(window, SDL_SCANCODE_E, SDLK_E, true, SDL_KMOD_NONE, true);
        expect(draw() == SEARCH && !r1->Down, "a repeated E after editing cannot press R1");

        auto shoulder = [&](bool down) {
            expect(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, down),
                   "set controller R1 with E still held");
            SDL_UpdateJoysticks();
            return draw();
        };
        expect(shoulder(true) == PRESETS && ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false),
               "controller R1 selects Presets with E still held");
        expect(shoulder(false) == PRESETS && !r1->Down, "controller R1 releases with E still held");
        pushKey(window, SDL_SCANCODE_E, SDLK_E, false);
        draw();
        opt::opened(false);
    });
}

void checkSearchFirstLetter(SDL_Scancode scancode, SDL_Keycode key, const char* letter) {
    withMenuWindow([&](SDL_Window* window) {
        using namespace menu;
        const std::string label = std::string("First ") + letter + " in Search ";
        auto check = [&](bool ok, const char* what) { expect(ok, (label + what).c_str()); };
        const ImGuiID queryId = activateSearchQuery(window);
        pushKey(window, scancode, key, true);
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.windowID = SDL_GetWindowID(window);
        text.text.text = letter;
        expect(SDL_PushEvent(&text), "queue the first letter with its keydown");

        // ImGui can defer a gamepad press until after the text, then its release to another frame.
        bool active = true, jumped = false, confirm = false, cancel = false;
        auto draw = [&] {
            const int section = searchTestMenuFrame(window);
            active &= ImGui::GetActiveID() == queryId;
            jumped |= section != SEARCH || opt::jump.pending;
            confirm |= ImGui::GetKeyData(ImGuiKey_GamepadFaceDown)->Down;
            cancel |= ImGui::GetKeyData(ImGuiKey_GamepadFaceRight)->Down;
        };
        draw();
        check(strcmp(opt::query, letter) == 0, "appears on the keydown frame");
        pushKey(window, scancode, key, false);
        draw();
        for (int i = 0; i < 3 && GImGui->InputEventsQueue.Size; ++i) draw();
        check(GImGui->InputEventsQueue.empty(), "drains the input queue");
        check(strcmp(opt::query, letter) == 0, "remains in the query");
        check(active, "keeps the query active");
        check(!jumped, "opens no result");
        check(!confirm, "sends no confirm");
        check(!cancel, "sends no cancel");
        opt::opened(false);
        resetSearchTestMenu();
    });
}

void checkSearchFirstLetters() {
    checkSearchFirstLetter(SDL_SCANCODE_X, SDLK_X, "x");
    checkSearchFirstLetter(SDL_SCANCODE_C, SDLK_C, "c");
    withMenuGamepad("Search fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        const ImGuiID queryId = activateSearchQuery(window);
        const bool circleConfirms = padJapaneseControls();
        const auto back = circleConfirms ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST;
        for (bool down : {true, false}) {
            expect(SDL_SetJoystickVirtualButton(joystick, back, down), "set controller Back while editing");
            SDL_UpdateJoysticks();
            searchTestMenuFrame(window);
            expect(ImGui::GetKeyData(ImGuiKey_GamepadFaceRight)->Down == down && ImGui::GetActiveID() != queryId,
                   "controller Back cancels editing on the first input frame");
        }
        applySearchTextInput(window);
        expect(!ImGui::GetIO().WantTextInput && !SDL_TextInputActive(window), "text capture ends after controller Back");

        // Back to the commands, then reopen Search with the default keyboard bindings.
        for (bool confirm : {false, true}) {
            const bool cross = confirm != circleConfirms;
            const auto scancode = cross ? SDL_SCANCODE_X : SDL_SCANCODE_C;
            const auto key = cross ? SDLK_X : SDLK_C;
            pushKey(window, scancode, key, true);
            searchTestMenuFrame(window);
            expect(ImGui::IsKeyPressed(confirm ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight, false),
                   cross ? "X sends its mapped button outside editing" : "C sends its mapped button outside editing");
            pushKey(window, scancode, key, false);
            searchTestMenuFrame(window);
        }
        expect(enteredSection() && searchTestQueryId() == queryId,
               "keyboard confirm reopens Search after keyboard cancel");
        opt::opened(false);
    });
}

void checkHeldBackAfterReset() {
    withMenuGamepad("Reset fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto press = [&](SDL_Scancode scancode, SDL_Keycode key) {
            pushKey(window, scancode, key, true);
            draw();
            pushKey(window, scancode, key, false);
            draw();
        };
        press(SDL_SCANCODE_F1, SDLK_F1);
        ImGuiWindow* commands = GImGui->NavWindow;
        expect(draw() == STATES && commands, "F1 opens the commands for Reset");
        const SDL_JoystickID device = SDL_GetJoystickID(joystick);
        const int port = padProfileDevice(0) == device ? 0 : 1;
        const bool registered = padProfileDevice(port) == device;
        expect(registered, "pad event pump registers the Reset controller");
        if (!registered) return;
        padSelectProfile(port);
        int back = PAD_INPUT_NONE;
        for (int i = 0; i < PAD_BUTTONS; ++i) {
            if (strcmp(padButtonName(i), padCancelButton()) == 0) back = padGamepadInput(i);
        }
        const bool mapped = back >= 0 && back < SDL_GAMEPAD_BUTTON_COUNT;
        expect(mapped, "the controller profile maps Back to a button");
        if (!mapped) return;
        auto setBack = [&](bool down) {
            expect(SDL_SetJoystickVirtualButton(joystick, back, down), "set mapped Back on the virtual controller");
            SDL_UpdateJoysticks();
        };

        // The first Up can just reveal the cursor. Wrap from Save states to Quit, then Reset.
        const ImGuiID states = GImGui->NavId;
        press(SDL_SCANCODE_UP, SDLK_UP);
        if (GImGui->NavId == states) press(SDL_SCANCODE_UP, SDLK_UP);
        press(SDL_SCANCODE_UP, SDLK_UP);
        const ImGuiID reset = GImGui->NavId;
        press(SDL_SCANCODE_RETURN, SDLK_RETURN);
        const bool opened = modalOpen("##reset-ask");
        expect(opened, "Enter opens the Reset confirmation before Back");
        if (!opened) return;

        auto drawCommands = [&] {
            return draw() != -1 && !modalOpen("##reset-ask") && GImGui->NavWindow == commands &&
                   GImGui->NavId == reset && !searchTestResetWanted() && !searchTestClosing();
        };
        setBack(true);
        expect(drawCommands() && ImGui::IsKeyDown(ImGuiKey_GamepadFaceRight), "mapped Back cancels only Reset");
        bool stayed = true;
        for (int i = 0; i < 60; ++i) {
            stayed &= drawCommands() && ImGui::IsKeyDown(ImGuiKey_GamepadFaceRight);
        }
        expect(stayed, "held Back leaves the commands open without requesting Reset for 60 frames");
        setBack(false);
        expect(drawCommands() && !ImGui::IsKeyDown(ImGuiKey_GamepadFaceRight), "Back release keeps the commands open");
        setBack(true);
        expect(draw() != -1 && searchTestClosing() && !searchTestResetWanted(),
               "fresh Back at the commands requests close without Reset");
        setBack(false);
        expect(draw() == -1 && !uiIsOpen() && !searchTestResetWanted(), "fresh Back closes F1 without Reset");
        searchTestRestoreInputAfterExtras(); // The closing frame did not sample the release.
    });
}

void checkStickChordTogglesMenu() {
    withMenuGamepad("Stick chord fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        auto click = [&](SDL_GamepadButton stick, bool down) {
            expect(SDL_SetJoystickVirtualButton(joystick, stick, down),
                   "set virtual stick button state");
            SDL_UpdateJoysticks();
            return searchTestToggleFrame(window) != -1;
        };

        constexpr auto left = SDL_GAMEPAD_BUTTON_LEFT_STICK;
        constexpr auto right = SDL_GAMEPAD_BUTTON_RIGHT_STICK;
        expect(searchTestToggleFrame(window) == -1, "menu starts closed before stick clicks");
        for (auto first : {left, right}) {
            const auto second = first == left ? right : left;
            expect(!click(first, true), first == left ? "L3 alone leaves the menu closed"
                                                      : "R3 alone leaves the menu closed");
            expect(click(second, true), second == right ? "R3 opens the menu while L3 is held"
                                                        : "L3 opens the menu while R3 is held");
            for (int i = 0; i < 3; ++i)
                expect(searchTestToggleFrame(window) != -1, "both sticks held leave the menu open");

            expect(click(second, false), "releasing one stick leaves the menu open");
            expect(!click(second, true), second == right ? "fresh R3 closes the menu while L3 is held"
                                                         : "fresh L3 closes the menu while R3 is held");
            for (int i = 0; i < 3; ++i)
                expect(searchTestToggleFrame(window) == -1, "both sticks held leave the menu closed");
            expect(!click(second, false), "releasing one stick leaves the menu closed");
            expect(!click(first, false), "releasing the other stick leaves the menu closed");
        }
        checkStickChordWithMenuUnavailable(window, joystick);
        checkHeldDpadAfterBind(window, joystick);
    });
}

void checkStickChordCompletesGamepadCapture() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
        SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0xc0de/0x0007");
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        const bool gamepads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        expect(gamepads, "initialize SDL gamepads for stick chord capture");
        if (gamepads) {
            SDL_VirtualJoystickDesc desc;
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            desc.vendor_id = 0xc0de;
            desc.product_id = 0x0007;
            desc.name = "Stick chord capture fixture";
            const SDL_JoystickID device = SDL_AttachVirtualJoystick(&desc);
            expect(device != 0, "attach virtual gamepad for stick chord capture");
            if (device) {
                const int previousProfile = padProfilePort();
                resetSearchTestMenu();
                SDL_Joystick* joystick = SDL_OpenJoystick(device);
                expect(joystick != nullptr, "open virtual joystick for stick chord capture");
                if (joystick) {
                    auto click = [&](SDL_GamepadButton stick, bool down) {
                        expect(SDL_SetJoystickVirtualButton(joystick, stick, down),
                               "set virtual stick button state during capture test");
                        SDL_UpdateJoysticks();
                        return searchTestToggleFrame(window) != -1;
                    };

                    pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
                    expect(searchTestToggleFrame(window) != -1, "F1 opens settings for stick chord capture");
                    pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
                    showSetupSection(CONTROLS);
                    expect(searchTestToggleFrame(window) == CONTROLS, "show Controls for stick chord capture");

                    const int port = padProfileDevice(0) == device ? 0 : 1;
                    const bool registered = padProfileDevice(port) == device;
                    expect(registered, "pad event pump registers the stick chord capture device");
                    if (registered) {
                        padSelectProfile(port);
                        constexpr int cross = 4; // PS1 Cross in pad.h's button order.
                        constexpr auto left = SDL_GAMEPAD_BUTTON_LEFT_STICK;
                        constexpr auto right = SDL_GAMEPAD_BUTTON_RIGHT_STICK;
                        expect(padGamepadInput(cross) != right, "Cross starts with a different binding");

                        // Binding R3 can also displace its previous PS1 binding.
                        char guid[33];
                        SDL_GUIDToString(SDL_GetGamepadGUIDForID(device), guid, sizeof(guid));
                        std::vector<std::pair<std::string, std::optional<std::string>>> saved;
                        auto saveSetting = [&](const char* suffix) {
                            std::string key = std::string("pad_") + guid + "_" + suffix;
                            const char* value = settingsGet(key.c_str());
                            saved.emplace_back(key, value ? std::optional<std::string>(value) : std::nullopt);
                        };
                        for (int button = 0; button < PAD_BUTTONS; ++button) saveSetting(padButtonName(button));
                        saveSetting("stick_dpad");
                        saveSetting("stick_deadzone");

                        // Pump L3 before capture so only the chord-completing R3 is captured.
                        expect(click(left, true), "holding L3 alone keeps the F1 menu open");
                        startSearchTestGamepadCapture(cross);
                        searchTestToggleFrame(window);
                        expect(capturing(), "Cross gamepad capture starts while L3 is held");

                        expect(click(right, true), "R3 with L3 held keeps the F1 menu open during capture");
                        expect(!capturing(), "the chord-completing R3 ends gamepad capture");
                        expect(padGamepadInput(cross) == right, "the chord-completing R3 binds to Cross");

                        expect(click(right, false), "releasing R3 leaves the F1 menu open");
                        expect(!click(right, true), "fresh R3 with L3 held closes the F1 menu after capture");
                        click(right, false);
                        click(left, false);
                        if (capturing()) {
                            SDL_Event cancel{};
                            cancel.type = SDL_EVENT_KEY_DOWN;
                            cancel.key.scancode = SDL_SCANCODE_ESCAPE;
                            captureEvent(&cancel);
                        }
                        for (const auto& [key, value] : saved) {
                            if (value) settingsSet(key.c_str(), value->c_str());
                            else settingsUnset(key.c_str());
                        }
                    }
                    SDL_CloseJoystick(joystick);
                }
                expect(SDL_DetachVirtualJoystick(device), "detach virtual gamepad after stick chord capture");
                padPumpEvents();
                padSelectProfile(previousProfile);
                resetSearchTestMenu();
            }
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
        SDL_ResetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS);
        SDL_ResetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT);
        SDL_ResetHint(SDL_HINT_JOYSTICK_HIDAPI);
    });
}

void checkDefaultGamepadCaptureFromSecondPort() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
        SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0xc0de/0x0008,0xc0df/0x0009");
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        const bool gamepads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        expect(gamepads, "initialize SDL gamepads for Default mapping capture");
        if (gamepads) {
            const int previousProfile = padProfilePort();
            SDL_VirtualJoystickDesc desc;
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            desc.vendor_id = 0xc0de;
            desc.product_id = 0x0008;
            desc.name = "Default mapping first fixture";
            const SDL_JoystickID first = SDL_AttachVirtualJoystick(&desc);
            desc.vendor_id = 0xc0df;
            desc.product_id = 0x0009;
            desc.name = "Default mapping second fixture";
            const SDL_JoystickID second = SDL_AttachVirtualJoystick(&desc);
            expect(first != 0 && second != 0, "attach both virtual gamepads for Default mapping capture");

            if (first && second) {
                constexpr int cross = 4; // PS1 Cross in pad.h's button order.
                constexpr auto firstOverride = SDL_GAMEPAD_BUTTON_WEST;
                constexpr auto secondOverride = SDL_GAMEPAD_BUTTON_NORTH;
                std::vector<std::pair<std::string, std::optional<std::string>>> saved;
                auto saveSetting = [&](const std::string& key) {
                    const char* value = settingsGet(key.c_str());
                    saved.emplace_back(key, value ? std::optional<std::string>(value) : std::nullopt);
                };
                auto deviceKey = [&](SDL_JoystickID device) {
                    char guid[33];
                    SDL_GUIDToString(SDL_GetGamepadGUIDForID(device), guid, sizeof(guid));
                    return std::string("pad_") + guid + "_" + padButtonName(cross);
                };
                const auto firstKey = deviceKey(first);
                const auto secondKey = deviceKey(second);
                expect(firstKey != secondKey, "the virtual gamepads have distinct profile keys");
                saveSetting(firstKey);
                saveSetting(secondKey);
                settingsSet(firstKey.c_str(), padInputName(firstOverride));
                settingsSet(secondKey.c_str(), padInputName(secondOverride));
                // Capture saves the entire shared profile and can displace another binding.
                for (int button = 0; button < PAD_BUTTONS; ++button)
                    saveSetting(std::string("pad_") + padButtonName(button));
                saveSetting("pad_stick_dpad");
                saveSetting("pad_stick_deadzone");

                resetSearchTestMenu();
                pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
                expect(searchTestToggleFrame(window) != -1, "F1 opens settings for Default mapping capture");
                pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
                showSetupSection(CONTROLS);
                expect(searchTestToggleFrame(window) == CONTROLS, "show Controls for Default mapping capture");

                const SDL_JoystickID port2 = padProfileDevice(1);
                const SDL_JoystickID port1 = padProfileDevice(0);
                const bool registered = (port1 == first && port2 == second) ||
                                        (port1 == second && port2 == first);
                expect(registered, "pad event pump registers both virtual controllers");
                if (registered) {
                    padSelectProfile(-1);
                    int original[PAD_BUTTONS];
                    for (int button = 0; button < PAD_BUTTONS; ++button)
                        original[button] = padGamepadInput(button);
                    const auto replacement = original[cross] == SDL_GAMEPAD_BUTTON_SOUTH
                        ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH;
                    startSearchTestGamepadCapture(cross);
                    searchTestToggleFrame(window);
                    constexpr auto anyPopup = ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel;
                    expect(capturing() && ImGui::IsPopupOpen(nullptr, anyPopup),
                           "Default mapping Bind prompt starts capture");

                    SDL_Joystick* joystick = SDL_GetJoystickFromID(port2);
                    expect(joystick && SDL_SetJoystickVirtualButton(joystick, replacement, true),
                           "press the replacement button on the virtual pad in port 2");
                    SDL_UpdateJoysticks();
                    expect(searchTestToggleFrame(window) == CONTROLS, "port 2 capture keeps Controls open");
                    expect(joystick && SDL_SetJoystickVirtualButton(joystick, replacement, false),
                           "release the replacement button on the virtual pad in port 2");
                    SDL_UpdateJoysticks();
                    searchTestToggleFrame(window);
                    expect(!capturing(), "port 2 button completes Default mapping capture");
                    expect(!ImGui::IsPopupOpen(nullptr, anyPopup), "Default mapping Bind popup closes");
                    expect(padProfilePort() == -1 && padGamepadInput(cross) == replacement,
                           "port 2 button changes the shared Cross binding");

                    padSelectProfile(port1 == first ? 0 : 1);
                    const char* firstValue = settingsGet(firstKey.c_str());
                    expect(padGamepadInput(cross) == firstOverride && firstValue &&
                               strcmp(firstValue, padInputName(firstOverride)) == 0,
                           "Default mapping capture preserves the first device override");
                    padSelectProfile(port2 == second ? 1 : 0);
                    const char* secondValue = settingsGet(secondKey.c_str());
                    expect(padGamepadInput(cross) == secondOverride && secondValue &&
                               strcmp(secondValue, padInputName(secondOverride)) == 0,
                           "Default mapping capture preserves the second device override");
                    if (capturing()) {
                        SDL_Event cancel{};
                        cancel.type = SDL_EVENT_KEY_DOWN;
                        cancel.key.scancode = SDL_SCANCODE_ESCAPE;
                        captureEvent(&cancel);
                    }
                    // Restore the live mapping before restoring the original settings entries.
                    padSelectProfile(-1);
                    padSetGamepadInput(cross, original[cross]);
                    for (int button = 0; button < PAD_BUTTONS; ++button) {
                        if (padGamepadInput(button) != original[button])
                            padSetGamepadInput(button, original[button]);
                    }
                }
                for (const auto& [key, value] : saved) {
                    if (value) settingsSet(key.c_str(), value->c_str());
                    else settingsUnset(key.c_str());
                }
            }
            if (second) expect(SDL_DetachVirtualJoystick(second), "detach second Default mapping fixture");
            if (first) expect(SDL_DetachVirtualJoystick(first), "detach first Default mapping fixture");
            padPumpEvents();
            padSelectProfile(previousProfile);
            resetSearchTestMenu();
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
        SDL_ResetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS);
        SDL_ResetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT);
        SDL_ResetHint(SDL_HINT_JOYSTICK_HIDAPI);
    });
}

#ifdef XG_UI_SEARCH_SHADER_PROBE
int compilerAvailable;
int pictureEdits;

struct MovieCombo {
    const char* pick = nullptr;
    bool open = false;
    int rows = 0;
    int selectedItems = 0;
    std::string preview;
    std::string selected;
    ImGuiID scope = 0;               // The ID the row's other widgets are under.
    std::optional<std::string> path; // The path field's text, when the row has one.
};

MovieCombo* movieCombo;

struct RecommendedCombo {
    int rows = 0;
    std::string preview;
};

RecommendedCombo* recommendedCombo;

struct SubtitleCombo {
    const char* pick = nullptr;
    bool open = false;
    bool enabled = false;
    int rows = 0;
    std::string preview;
    std::vector<std::string> items, selected;
};

SubtitleCombo* subtitleCombo;
bool captionTextHidden; // As in a build without the caption tracks: Off can then be the row's only item.

struct ProfileCombo {
    std::string preview;
    ImVec2 center{};
    bool open = false;
    std::vector<std::pair<std::string, ImVec2>> items;
};

ProfileCombo* profileCombo;
bool observingProfileItems;

void frame(int section, const char* query, bool clipped);

void checkControllerProfileCombo() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* hints[] = {SDL_HINT_JOYSTICK_HIDAPI, SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT,
                               SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS};
        const char* values[] = {"0", "0xc0de/0x000a,0xc0df/0x000b", "1"};
        std::optional<std::string> previousHints[3];
        for (int i = 0; i < 3; ++i) {
            if (const char* value = SDL_GetHint(hints[i])) previousHints[i] = value;
            SDL_SetHint(hints[i], values[i]);
        }
        const bool gamepads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        expect(gamepads, "initialize SDL gamepads for Controller profile");
        if (gamepads) {
            constexpr char firstName[] = "Profile fixture one";
            constexpr char secondName[] = "Profile fixture two";
            constexpr char defaultName[] = "Default mapping";
            const int previousProfile = padProfilePort();
            const char* keys[] = {"menu_mouse", "menu_mode"};
            std::optional<std::string> previous[2];
            for (int i = 0; i < 2; ++i) {
                if (const char* value = settingsGet(keys[i])) previous[i] = value;
            }
            settingsSetInt("menu_mouse", 1);
            settingsSet("menu_mode", "full");

            resetSearchTestMenu();
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
            expect(searchTestToggleFrame(window) != -1, "F1 opens settings for Controller profile");
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            showSetupSection(CONTROLS);
            expect(searchTestToggleFrame(window) == CONTROLS, "show Controls for Controller profile");
            opt::openCategory(CONTROLS, "Controller");

            auto draw = [&]() {
                ProfileCombo combo;
                profileCombo = &combo;
                searchTestToggleFrame(window);
                profileCombo = nullptr;
                return combo;
            };
            auto click = [&](ImVec2 center) {
                clickAt(window, center, draw);
            };
            auto pick = [&](const ProfileCombo& combo, const std::string& label) {
                for (const auto& [item, center] : combo.items) {
                    if (item == label) {
                        click(center);
                        return;
                    }
                }
                expect(false, "Controller profile option to click is present");
            };
            auto labels = [](const ProfileCombo& combo) {
                std::vector<std::string> result;
                for (const auto& item : combo.items) result.push_back(item.first);
                return result;
            };
            auto profileIndexText = []() -> std::string {
                const std::string previousQuery = opt::query;
                opt::indexReady = false;
                frame(SEARCH, "Controller profile", false);
                snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
                expect(opt::indexReady, "Controller profile Search index was rebuilt");
                for (const auto& entry : opt::entries) {
                    if (entry.section == CONTROLS && entry.group == "Controller" &&
                        entry.label == "Controller profile") return entry.text;
                }
                expect(false, "Search index contains the Controls Controller profile entry");
                return {};
            };
            auto padHint = [](int port, const char* name) {
                char text[256];
                snprintf(text, sizeof(text), tr("Pad %d: %s"), port, name);
                return std::string(text);
            };
            const auto noDeviceHint = opt::hintText(tr(
                "No gamepad connected. The first one is pad 1 (with the keyboard), the second pad 2."));
            const auto twoPlayerHint = opt::hintText(tr(
                "The controller you last pressed a button on is pad 1 (with the keyboard). While player 2 plays "
                "(Battling, versus battles), each pad keeps its controller."));

            expect(padProfileDevice(0) == 0 && padProfileDevice(1) == 0,
                   "Controller profile starts with no pads registered");
            const auto initial = draw();
            expect(initial.preview == defaultName, "Controller profile previews Default mapping with no pads");
            click(initial.center);
            // The popup takes a frame to size and position itself before its rows can be clicked.
            const auto empty = draw();
            expect(empty.open && labels(empty) == std::vector<std::string>{defaultName},
                   "Controller profile offers only Default mapping with no pads");
            pick(empty, defaultName);
            expect(!draw().open, "selecting Default mapping closes the no-pad dropdown");
            const auto noPads = profileIndexText();
            expect(noPads.find(noDeviceHint) != std::string::npos,
                   "Controller profile index has the no-device hint with zero pads");
            expect(noPads.find(padHint(1, "")) == std::string::npos &&
                   noPads.find(padHint(2, "")) == std::string::npos,
                   "Controller profile index omits numbered pad hints with zero pads");
            expect(noPads.find(twoPlayerHint) == std::string::npos,
                   "Controller profile index omits last-button and two-player guidance with zero pads");

            SDL_VirtualJoystickDesc desc;
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            desc.vendor_id = 0xc0de;
            desc.product_id = 0x000a;
            desc.name = firstName;
            const SDL_JoystickID first = SDL_AttachVirtualJoystick(&desc);
            padPumpEvents();
            desc.vendor_id = 0xc0df;
            desc.product_id = 0x000b;
            desc.name = secondName;
            const SDL_JoystickID second = SDL_AttachVirtualJoystick(&desc);
            expect(first != 0 && second != 0, "attach both Controller profile fixtures");
            const auto connected = draw();
            expect(first && second && padProfileDevice(0) == first && padProfileDevice(1) == second,
                   "pad event pump registers each fixture in its expected port");
            const std::string pad1 = std::string("Pad 1: ") + firstName;
            const std::string pad2 = std::string("Pad 2: ") + secondName;
            click(connected.center);
            const auto options = draw();
            expect(options.open && labels(options) == std::vector<std::string>{defaultName, pad1, pad2},
                   "Controller profile offers Default mapping and both named pads");
            pick(options, pad2);
            const auto selected = draw();
            expect(!selected.open && selected.preview == secondName,
                   "Controller profile previews the second pad name on the next frame");
            expect(second && padProfilePort() == 1 && padProfileDevice(1) == second,
                   "selecting Pad 2 selects the second fixture's device");

            click(selected.center);
            pick(draw(), defaultName);
            const auto restored = draw();
            expect(!restored.open && restored.preview == defaultName,
                   "Controller profile previews Default mapping again on the next frame");
            expect(padProfilePort() < 0, "selecting Default mapping clears the device profile");

            const auto twoPads = profileIndexText();
            expect(twoPads.find(padHint(1, firstName)) != std::string::npos,
                   "Controller profile index names Pad 1 with two pads");
            expect(twoPads.find(padHint(2, secondName)) != std::string::npos,
                   "Controller profile index names Pad 2 with two pads");
            expect(twoPads.find(twoPlayerHint) != std::string::npos,
                   "Controller profile index has last-button and two-player guidance with two pads");
            expect(twoPads.find(noDeviceHint) == std::string::npos,
                   "Controller profile index omits the no-device hint with two pads");

            if (first && second && padProfileDevice(0) == first && padProfileDevice(1) == second) {
                std::vector<std::pair<std::string, std::optional<std::string>>> saved;
                auto saveSetting = [&](const std::string& key) {
                    const char* value = settingsGet(key.c_str());
                    saved.emplace_back(key, value ? std::optional<std::string>(value) : std::nullopt);
                };
                auto saveProfile = [&](const std::string& prefix) {
                    for (int button = 0; button < PAD_BUTTONS; ++button)
                        saveSetting(prefix + padButtonName(button));
                    saveSetting(prefix + "stick_dpad");
                    saveSetting(prefix + "stick_deadzone");
                };
                for (const SDL_JoystickID device : {first, second}) {
                    char guid[33];
                    SDL_GUIDToString(SDL_GetGamepadGUIDForID(device), guid, sizeof(guid));
                    saveProfile(std::string("pad_") + guid + "_");
                }

                constexpr char deadzoneLabel[] = "Stick dead zone";
                auto showsDeadzone = [&](int value) {
                    ImGuiContextHook logHook{};
                    logHook.Type = ImGuiContextHookType_NewFramePost;
                    logHook.Callback = [](ImGuiContext* context, ImGuiContextHook*) {
                        ImGui::LogToBuffer();
                        context->LogWindow = nullptr; // Keep the buffer through the end of the frame.
                    };
                    const ImGuiID hookId = ImGui::AddContextHook(GImGui, &logHook);
                    draw();
                    ImGui::RemoveContextHook(GImGui, hookId);
                    const std::string log = GImGui->LogBuffer.c_str();
                    ImGui::LogFinish();
                    const auto row = log.find(deadzoneLabel);
                    const auto start = row == std::string::npos ? row :
                        log.find_first_not_of(" |\t\r\n", row + strlen(deadzoneLabel));
                    const std::string renderedValue = "{ " + std::to_string(value) + "% }";
                    if (start != std::string::npos && log.compare(start, renderedValue.size(), renderedValue) == 0)
                        return true;
                    printf("Expected %s after %s in the Controls text log:\n%s\n",
                           renderedValue.c_str(), deadzoneLabel, log.c_str());
                    return false;
                };

                padSelectProfile(0);
                padSetStickDpad(1);
                padSetStickDeadzone(30);
                padSelectProfile(1);
                padSetStickDpad(0);
                padSetStickDeadzone(70);
                padSelectProfile(0);
                expect(showsDeadzone(30), "Controls renders 30% for the first pad's stick dead zone");
                padSelectProfile(1);
                expect(showsDeadzone(70), "Controls renders 70% for the second pad's stick dead zone");

                // Use the menu's row focus to locate the real slider without fixed screen coordinates.
                padSelectProfile(0);
                opt::jump.section = CONTROLS;
                opt::jump.label = deadzoneLabel;
                opt::jump.scroll = true;
                draw();
                draw();
                const ImGuiContext& g = *GImGui;
                if (g.NavWindow && !opt::jump.scroll) {
                    const ImRect slider = ImGui::WindowRectRelToAbs(g.NavWindow, g.NavWindow->NavRectRel[g.NavLayer]);
                    const ImVec2 target(slider.Min.x + slider.GetWidth() * 0.2f, slider.GetCenter().y);
                    const ImGuiID sliderId = g.NavId;
                    ImGui::ClearActiveID(); // Row focus can open ImGui's temporary numerical input.
                    padSelectProfile(1);
                    click(target);
                    expect(g.HoveredId == sliderId && g.HoveredIdIsDisabled,
                           "mouse edit targets the disabled stick dead zone slider");
                    expect(padStickDeadzone() == 70, "disabled slider leaves the selected pad at 70%");
                    padSelectProfile(0);
                    expect(padStickDeadzone() == 30, "disabled slider leaves the other pad at 30%");

                    padSelectProfile(1);
                    padSetStickDpad(1);
                    click(target);
                    expect(g.HoveredId == sliderId && padStickDeadzone() < 30,
                           "enabled slider changes the selected pad towards the clicked end");
                    padSelectProfile(0);
                    expect(padStickDeadzone() == 30, "enabled slider leaves the other pad at 30%");
                } else {
                    expect(false, "focus the Controls stick dead zone slider");
                }
                opt::jump = {};

                struct Mapping {
                    std::array<int, PAD_BUTTONS> buttons;
                    int stickDpad;
                    int deadzone;
                    bool operator==(const Mapping& other) const {
                        return buttons == other.buttons && stickDpad == other.stickDpad && deadzone == other.deadzone;
                    }
                };
                auto mapping = [] {
                    Mapping result;
                    for (int button = 0; button < PAD_BUTTONS; ++button)
                        result.buttons[button] = padGamepadInput(button);
                    result.stickDpad = padStickDpad();
                    result.deadzone = padStickDeadzone();
                    return result;
                };
                constexpr int cross = 4; // PS1 Cross in pad.h's button order.
                saveProfile("pad_");
                saveSetting(std::string("key_") + padButtonName(cross));
                padSelectProfile(-1);
                const auto original = mapping();
                const auto originalKey = padKey(cross, 0);
                constexpr auto testKey = SDL_SCANCODE_F24;
                bool keyUnused = true;
                for (int button = 0; button < PAD_BUTTONS; ++button) {
                    for (int slot = 0; slot < PAD_KEYS; ++slot)
                        keyUnused &= padKey(button, slot) != testKey;
                }
                expect(keyUnused, "Reset controller profile fixture has an unused keyboard key");
                if (keyUnused) padSetKey(cross, 0, testKey);
                padSetGamepadInput(cross, PAD_INPUT_NONE);
                padSetStickDpad(0);
                padSetStickDeadzone(42);
                const auto customizedDefault = mapping();
                expect(customizedDefault.buttons != original.buttons,
                       "Reset controller profile fixture customizes the default buttons");

                padSelectProfile(0);
                padSetGamepadInput(cross, SDL_GAMEPAD_BUTTON_WEST);
                padSetStickDpad(0);
                padSetStickDeadzone(25);
                const auto firstOverride = mapping();

                padSelectProfile(1);
                padSetGamepadInput(cross, SDL_GAMEPAD_BUTTON_NORTH);
                padSetStickDpad(1);
                padSetStickDeadzone(75);
                const auto secondOverride = mapping();
                expect(secondOverride.buttons != customizedDefault.buttons &&
                           secondOverride.stickDpad != customizedDefault.stickDpad &&
                           secondOverride.deadzone != customizedDefault.deadzone &&
                           secondOverride.buttons != firstOverride.buttons &&
                           secondOverride.stickDpad != firstOverride.stickDpad &&
                           secondOverride.deadzone != firstOverride.deadzone,
                       "Reset controller profile starts with distinct device overrides");

                // Read the button's rectangle from ImGui's navigation data, then click it with SDL events.
                ImGuiWindow* pane = GImGui->NavWindow;
                opt::openCategory(CONTROLS, "Button bindings");
                draw();
                if (pane) {
                    const ImGuiID pageId = pane->GetID("controls");
                    const ImGuiID resetId = ImHashStr(tr("Reset controller profile"), 0, pageId);
                    ImGui::FocusWindow(pane);
                    ImGui::SetNavID(resetId, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                    draw();
                    const bool found = GImGui->NavId == resetId && GImGui->NavIdIsAlive;
                    expect(found, "Controls renders Reset controller profile for the second device");
                    if (found) {
                        auto buttonRect = [&] {
                            return ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
                        };
                        const float target = pane->Scroll.y + ImGui::ScrollToRectEx(
                            pane, buttonRect(), ImGuiScrollFlags_AlwaysCenterY | ImGuiScrollFlags_NoScrollParent).y;
                        // The menu eases toward ImGui's scroll target over several frames.
                        for (int i = 0; i < 40 && fabsf(pane->Scroll.y - target) > 1.0f; ++i) {
                            SDL_Delay(16);
                            draw();
                        }
                        click(buttonRect().GetCenter());
                        expect(GImGui->HoveredId == resetId, "SDL click targets the Reset controller profile button");
                    }
                } else {
                    expect(false, "find the Controls pane for Reset controller profile");
                }
                expect(padProfilePort() == 1 && padProfileDevice(1) == second && mapping() == customizedDefault,
                       "Reset controller profile gives the second device the customized default buttons and stick settings");
                padSelectProfile(0);
                expect(mapping() == firstOverride, "Reset controller profile preserves the first device overrides");
                padSelectProfile(-1);
                expect(mapping() == customizedDefault, "Reset controller profile preserves the customized default mapping");
                expect(padKey(cross, 0) == testKey, "Reset controller profile preserves the customized keyboard binding");

                for (int button = 0; button < PAD_BUTTONS; ++button) {
                    if (padGamepadInput(button) != original.buttons[button])
                        padSetGamepadInput(button, original.buttons[button]);
                }
                padSetStickDpad(original.stickDpad);
                padSetStickDeadzone(original.deadzone);
                if (keyUnused) padSetKey(cross, 0, originalKey);
                for (const auto& [key, value] : saved) {
                    if (value) settingsSet(key.c_str(), value->c_str());
                    else settingsUnset(key.c_str());
                }
            }

            if (second) expect(SDL_DetachVirtualJoystick(second), "detach second Controller profile fixture");
            if (first) expect(SDL_DetachVirtualJoystick(first), "detach first Controller profile fixture");
            padPumpEvents();
            opt::indexReady = false;
            padSelectProfile(previousProfile);
            for (int i = 0; i < 2; ++i) {
                if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
                else settingsUnset(keys[i]);
            }
            opt::clearSubmenu(CONTROLS);
            resetSearchTestMenu();
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
        for (int i = 0; i < 3; ++i) {
            if (previousHints[i]) SDL_SetHint(hints[i], previousHints[i]->c_str());
            else SDL_ResetHint(hints[i]);
        }
    });
}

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

MovieCombo drawMovieCombo(const char* pick = nullptr) {
    MovieCombo combo;
    combo.pick = pick;
    movieCombo = &combo;
    drawShaderRows();
    movieCombo = nullptr;
    const std::string log = GImGui->LogBuffer.c_str(); // From the combo on: a text field is logged as { text }.
    ImGui::LogFinish();
    const size_t open = log.find('{'), close = log.find('}', open);
    if (open != std::string::npos && close != std::string::npos) {
        const std::string field = log.substr(open + 1, close - open - 1);
        const size_t first = field.find_first_not_of(' ');
        combo.path = first == std::string::npos ? "" : field.substr(first, field.find_last_not_of(' ') + 1 - first);
    }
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

    drawMovieCombo("None");
    const char* movieSetting = settingsGet("present_movie_shader");
    expect(movieSetting && strcmp(movieSetting, "none") == 0,
           "selecting None writes present_movie_shader=none");
    const char* pictureSetting = settingsGet("present_shader");
    expect(pictureSetting && strcmp(pictureSetting, picture) == 0,
           "selecting None preserves present_shader=fixture-picture.slangp");

    const MovieCombo next = drawMovieCombo();
    expect(next.rows == 1 && next.preview == "None", "##movie_shader next previews None");

    // "Its own" picked from the list, and the setting changed elsewhere. The row keeps its pick and its path field
    // from case to case: no preset of the movies' own is in use before the third.
    constexpr char ownLabel[] = "Its own", smoothLabel[] = "Smooth (built in)", pictureLabel[] = "As the picture";
    constexpr char own[] = "fixture-movie.slangp", typed[] = "fixture-typed.slangp";
    const auto setElsewhere = [](const char* value) {
        shaderChainEdit(1);
        shaderChainSetPath(value);
    };
    const auto check = [](const MovieCombo& combo, const char* preview, const char* setting,
                          std::optional<std::string> path, const char* name) {
        const char* value = settingsGet("present_movie_shader");
        const std::string is = value ? value : "(unset)";
        const std::string description = std::string("Movie shader, ") + name + " (preview: " + combo.preview +
                                        ", setting: " + is + ", path field: " + combo.path.value_or("(none)") + ")";
        expect(combo.rows == 1 && combo.preview == preview && combo.selectedItems == 1 && combo.selected == preview &&
                   is == setting && combo.path == path, description.c_str());
    };
    const auto press = [](const MovieCombo& combo, const char* button) {
        ImGui::ActivateItemByID(ImHashStr(button, 0, combo.scope));
        drawMovieCombo();
    };
    const auto type = [](const MovieCombo& combo, const char* text) {
        ImGui::ActivateItemByID(ImHashStr("##path", 0, combo.scope));
        drawMovieCombo();
        ImGui::GetIO().AddInputCharactersUTF8(text);
        drawMovieCombo();
        ImGui::ClearActiveID(); // Active, the field shows its own copy of the text.
        drawMovieCombo();
    };

    setElsewhere(smooth);
    check(drawMovieCombo(ownLabel), smoothLabel, smooth, "", "Its own picked over Smooth: an empty path field at once");
    check(drawMovieCombo(), ownLabel, smooth, "", "Its own picked over Smooth: the next frame");
    MovieCombo combo = drawMovieCombo();
    check(combo, ownLabel, smooth, "", "Its own picked over Smooth: the frame after");
    type(combo, typed);
    check(drawMovieCombo(), ownLabel, smooth, typed, "Its own picked over Smooth: text typed in the path field stays");

    menu::opt::reset("present_movie_shader");
    check(drawMovieCombo(), pictureLabel, "same", std::nullopt, "a reset ends the pick");
    setElsewhere(smooth);
    check(drawMovieCombo(), smoothLabel, smooth, std::nullopt, "Smooth again after the reset: the pick stays ended");

    setElsewhere(own);
    check(drawMovieCombo(), ownLabel, own, own, "a preset of their own set elsewhere");
    setElsewhere("none");
    check(drawMovieCombo(), "None", "none", std::nullopt, "none set elsewhere after it");

    setElsewhere(own);
    drawMovieCombo();
    drawMovieCombo("None");
    check(drawMovieCombo(), "None", "none", std::nullopt, "None picked over a preset of their own");
    drawMovieCombo(ownLabel);
    check(drawMovieCombo(), ownLabel, own, own, "Its own picked again: their preset is back");
    setElsewhere("none");
    check(drawMovieCombo(), "None", "none", std::nullopt, "none set elsewhere ends a pick that brought a preset back");

    drawMovieCombo(ownLabel);
    combo = drawMovieCombo();
    press(combo, "Clear");
    check(drawMovieCombo(), ownLabel, "none", "", "Clear after Its own was picked: the row stays for another preset");
    setElsewhere("same");
    check(drawMovieCombo(), pictureLabel, "same", std::nullopt, "same set elsewhere after Clear");

    setElsewhere(smooth);
    drawMovieCombo(ownLabel);
    check(drawMovieCombo(), ownLabel, smooth, "", "Its own picked over Smooth again");
    drawMovieCombo(smoothLabel);
    check(drawMovieCombo(), smoothLabel, smooth, std::nullopt, "Smooth picked over Its own");
    drawMovieCombo(ownLabel);
    combo = drawMovieCombo();
    type(combo, typed);
    press(combo, "Use");
    check(drawMovieCombo(), ownLabel, typed, typed, "Use takes the path typed over Smooth");

    drawMovieCombo("None"); // As the cases before these left it.
    check(drawMovieCombo(), "None", "none", std::nullopt, "None picked at the end");
}

// What the settings keep for each preset: the changed parameters of those not in use, and which take the PS1's
// resolution. Without a device no preset loads, but the settings change as they do with one.
void checkPresetLists() {
    const auto put = [](const char* key, const char* value) {
        if (value) settingsSet(key, value);
        else settingsUnset(key);
    };
    const auto setting = [](const char* key) {
        const char* value = settingsGet(key);
        return std::string(value ? value : "(unset)");
    };
    std::vector<std::pair<const char*, std::optional<std::string>>> saved;
    for (const char* key : {"present_shader", "present_shader_params", "present_shader_preset_params",
                            "present_shader_native"}) {
        const char* value = settingsGet(key);
        saved.emplace_back(key, value ? std::optional<std::string>(value) : std::nullopt);
    }
    const char* chosenPath = shaderChainPath();
    shaderChainEdit(0);
    const int previousChain = chosenPath != shaderChainPath(); // Each chain holds its path in its own buffer.
    const std::string previousPath = shaderChainPath();
    const int previousNative = shaderChainNative();

    const struct {
        const char *name, *from, *params, *kept, *to, *newParams, *newKept;
    } changes[] = {
        {"another preset: the old one's parameters go in the list, the new one's come out, the others stay",
         "a.slangp", "glow=0.5;tint=2", "x.slangp>mask=1|b.slangp>glow=2;curve=1|y.slangp>mask=3",
         "b.slangp", "glow=2;curve=1", "x.slangp>mask=1|y.slangp>mask=3|a.slangp>glow=0.5;tint=2"},
        {"another preset without an entry, no list yet: it starts without parameters",
         "a.slangp", "glow=0.5", nullptr, "b.slangp", "", "a.slangp>glow=0.5"},
        {"a preset without changed parameters gets no entry",
         "a.slangp", "", "x.slangp>mask=1|b.slangp>glow=2|y.slangp>mask=3",
         "b.slangp", "glow=2", "x.slangp>mask=1|y.slangp>mask=3"},
        {"the same path again changes nothing",
         "a.slangp", "glow=0.5", "x.slangp>mask=1|y.slangp>mask=3",
         "a.slangp", "glow=0.5", "x.slangp>mask=1|y.slangp>mask=3"},
        {"no preset: the old one's parameters are kept",
         "a.slangp", "glow=0.5", "x.slangp>mask=1", "", "", "x.slangp>mask=1|a.slangp>glow=0.5"},
        {"from no preset back: the parameters kept come out",
         "", "", "x.slangp>mask=1|a.slangp>glow=0.5", "a.slangp", "glow=0.5", "x.slangp>mask=1"},
        {"a path holding '>' is kept whole",
         "looks>old/a.slangp", "glow=0.5", "x.slangp>mask=1",
         "b.slangp", "", "x.slangp>mask=1|looks>old/a.slangp>glow=0.5"},
        {"a path holding '>' has its parameters back",
         "b.slangp", "", "looks>old/a.slangp>glow=0.5|x.slangp>mask=1",
         "looks>old/a.slangp", "glow=0.5", "x.slangp>mask=1"},
        {"a path holding '>' is not taken for its part before the first '>'",
         "b.slangp", "", "looks>old/a.slangp>glow=0.5|x.slangp>mask=1",
         "looks", "", "looks>old/a.slangp>glow=0.5|x.slangp>mask=1"},
        {"a path holding '|' is not kept, the others stay",
         "a|b.slangp", "glow=0.5", "x.slangp>mask=1|y.slangp>mask=3",
         "c.slangp", "", "x.slangp>mask=1|y.slangp>mask=3"},
        {"paths that begin or end like the old and the new one keep their entries",
         "a.slangp", "glow=0.5", "my-a.slangp>mask=1|a.slangp.old>mask=2|my-b.slangp>mask=3|b.slangp.old>mask=4",
         "b.slangp", "",
         "my-a.slangp>mask=1|a.slangp.old>mask=2|my-b.slangp>mask=3|b.slangp.old>mask=4|a.slangp>glow=0.5"},
    };
    for (const auto& c : changes) {
        put("present_shader", c.from);
        put("present_shader_params", c.params);
        put("present_shader_preset_params", c.kept);
        shaderChainSetPath(c.to);
        const std::string path = setting("present_shader"), params = setting("present_shader_params"),
                          kept = setting("present_shader_preset_params");
        const std::string description = std::string("preset parameters, ") + c.name + " (preset: " + path +
                                        ", parameters: " + params + ", kept: " + kept + ")";
        expect(path == c.to && params == c.newParams && kept == c.newKept, description.c_str());
    }

    const struct {
        const char *name, *path, *list;
        std::vector<int> choices;
        const char* newList;
    } natives[] = {
        {"on adds the path", "a.slangp", "x.slangp|y.slangp", {1}, "x.slangp|y.slangp|a.slangp"},
        {"on starts the list", "a.slangp", nullptr, {1}, "a.slangp"},
        {"on twice adds the path once", "a.slangp", "x.slangp|y.slangp", {1, 1}, "x.slangp|y.slangp|a.slangp"},
        {"off takes out the first entry", "a.slangp", "a.slangp|x.slangp|y.slangp", {0}, "x.slangp|y.slangp"},
        {"off takes out a middle entry", "a.slangp", "x.slangp|a.slangp|y.slangp", {0}, "x.slangp|y.slangp"},
        {"off takes out the last entry", "a.slangp", "x.slangp|y.slangp|a.slangp", {0}, "x.slangp|y.slangp"},
        {"off takes out the only entry", "a.slangp", "a.slangp", {0}, ""},
        {"on adds a path others begin or end like", "a.slangp", "my-a.slangp|a.slangp.old", {1},
         "my-a.slangp|a.slangp.old|a.slangp"},
        {"off leaves the paths that begin or end like it", "a.slangp", "my-a.slangp|a.slangp.old", {0},
         "my-a.slangp|a.slangp.old"},
        {"off takes out the path itself, not those before it that begin or end like it", "a.slangp",
         "my-a.slangp|a.slangp.old|a.slangp", {0}, "my-a.slangp|a.slangp.old"},
        {"on leaves the list alone for a path holding '|'", "a|b.slangp", "x.slangp|y.slangp", {1},
         "x.slangp|y.slangp"},
        {"off leaves the list alone for a path holding '|'", "a|b.slangp", "x.slangp|a|b.slangp|y.slangp", {0},
         "x.slangp|a|b.slangp|y.slangp"},
    };
    for (const auto& c : natives) {
        shaderChainSetPath(c.path);
        put("present_shader_native", c.list);
        for (int on : c.choices) shaderChainSetNative(on);
        const std::string list = setting("present_shader_native");
        const std::string description = std::string("PS1 resolution, ") + c.name + " (list: " + list + ")";
        expect(list == c.newList, description.c_str());
    }

    shaderChainSetPath("a.slangp"); // The chain's own choice changes only with a path the list can hold.
    shaderChainSetNative(previousNative);
    shaderChainSetPath(previousPath.c_str());
    for (const auto& [key, value] : saved) put(key, value ? value->c_str() : nullptr);
    shaderChainEdit(previousChain);
}

// Without a device no preset loads: Recommended then has none in use, whatever the file's name.
void checkRecommendedUnloaded() {
    const std::string folder = "build/ui-search-shaders-" + std::to_string(SDL_GetTicksNS());
    const std::string file = folder + "/crt-geom.slangp";
    std::error_code error;
    const bool created = std::filesystem::create_directories(folder, error);
    SDL_IOStream* stream = created ? SDL_IOFromFile(file.c_str(), "wb") : nullptr;
    expect(stream && SDL_CloseIO(stream), "create the Recommended fixture preset");

    std::vector<std::pair<const char*, std::optional<std::string>>> saved;
    for (const char* key : {"present_shader_dir", "present_shader", "present_shader_params", "present_shader_preset_params"}) {
        const char* value = settingsGet(key);
        saved.emplace_back(key, value ? std::optional<std::string>(value) : std::nullopt);
    }
    shaderChainEdit(0);
    const std::string previousPath = shaderChainPath();
    settingsSet("present_shader_dir", folder.c_str());
    compilerAvailable = 1;

    const std::pair<const char*, std::string> cases[] = {
        {"a preset that did not load", file},
        {"a preset whose folder is gone", folder + "/gone/crt-geom.slangp"},
        {"no shader", ""},
    };
    for (const auto& [name, path] : cases) {
        shaderChainEdit(0);
        shaderChainSetPath(path.c_str());
        RecommendedCombo combo;
        recommendedCombo = &combo;
        drawShaderRows();
        recommendedCombo = nullptr;
        const std::string description = std::string("##shader_recommended previews None chosen with ") + name +
                                        " (rows: " + std::to_string(combo.rows) + ", preview: " + combo.preview + ")";
        expect(combo.rows == 1 && combo.preview == "None chosen", description.c_str());
    }

    shaderChainEdit(0);
    shaderChainSetPath(previousPath.c_str());
    for (const auto& [key, value] : saved) {
        if (value) settingsSet(key, value->c_str());
        else settingsUnset(key);
    }
    expect(SDL_RemovePath(file.c_str()) && SDL_RemovePath(folder.c_str()), "remove the Recommended fixture folder");
    drawShaderRows(); // The rows read the earlier folder again and leave the movies' chain chosen, as before.
}

SubtitleCombo drawSubtitles(const char* pick = nullptr) {
    using namespace menu;
    SubtitleCombo combo;
    combo.pick = pick;
    subtitleCombo = &combo;
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(800, 650));
    ImGui::Begin("Visible subtitle setting");
    opt::beginPage("subtitle-test", LANGUAGE);
    subtitleTrackRow();
    opt::endPage();
    ImGui::End();
    ImGui::EndFrame();
    subtitleCombo = nullptr;
    return combo;
}

// The least the port reads as a US Disc 1: a volume whose SYSTEM.CNF names the executable, the disc's identity, its
// file and directory tables, and one movie of one sector filled with `picture`. Every byte is made here.
bool writeMovieImage(const std::string& path, unsigned char picture) {
    enum { VOLUME = 16, ROOT = 17, CNF = 18, IDENTITY = 23, FILES = 24, DIRECTORIES = 40, MOVIE = 41, SECTORS = 44 };
    std::vector<unsigned char> image(SECTORS * CD_RAW_SECTOR);
    for (int lba = 0; lba < SECTORS; ++lba) discWriteHeader(image.data() + lba * CD_RAW_SECTOR, lba, 2);
    const auto user = [&](int lba) { return image.data() + lba * CD_RAW_SECTOR + 24; };
    const auto put = [](unsigned char* at, unsigned value, int bytes) {
        for (int i = 0; i < bytes; ++i) at[i] = (unsigned char)(value >> (8 * i));
    };
    const std::string name = "SYSTEM.CNF;1", boot = "BOOT=cdrom:\\SLUS_006.64;1\r\n", identity = "DS01_XENOGEARS";
    memcpy(user(VOLUME), "\1CD001", 6);
    put(user(VOLUME) + 158, ROOT, 4);
    put(user(VOLUME) + 166, 2048, 4);
    put(user(ROOT), 46, 1);
    put(user(ROOT) + 2, CNF, 4);
    put(user(ROOT) + 10, (unsigned)boot.size(), 4);
    put(user(ROOT) + 32, (unsigned)name.size(), 1);
    memcpy(user(ROOT) + 33, name.data(), name.size());
    memcpy(user(CNF), boot.data(), boot.size());
    memcpy(user(IDENTITY), identity.data(), identity.size());
    put(user(FILES) + 3, (unsigned)-1, 4); // The movie directory's header: minus its clip count.
    put(user(FILES) + 7, MOVIE, 3);
    put(user(FILES) + 10, 2336, 4);
    put(user(FILES) + 14, 0xFFFFFF, 3); // The table's end.
    for (int i = 0; i < 61; ++i) put(user(DIRECTORIES) + 2 * i, 1, 2); // The last is the disc's number.
    memset(user(MOVIE), picture, 2048);
    std::ofstream out(path, std::ios::binary);
    out.write((const char*)image.data(), (std::streamsize)image.size());
    out.close();
    return !out.fail();
}

// After Off there are no captions and both discs' movies are the disc's own, whatever the row showed.
void checkSubtitlesOff() {
    std::vector<std::pair<const char*, std::optional<std::string>>> saved;
    for (const char* key : {"cutscene_subtitles", "cutscene_sound_captions", "movie_video", "movie_image1", "movie_image2",
                            "text_dialogue", "text_battle", "text_menus", "text_names", "text_battle_pictures",
                            "text_menus_pictures", "text_image1", "text_image2", "text_library_0_name",
                            "text_library_0_disc1", "text_library_0_disc2"}) {
        const char* value = settingsGet(key);
        saved.emplace_back(key, value ? std::optional<std::string>(value) : std::nullopt);
    }
    int sources[GT_CATEGORIES], pictures[GT_CATEGORIES];
    std::string textPacks[GT_CATEGORIES];
    for (int c = 0; c < GT_CATEGORIES; ++c) {
        sources[c] = gameTextSource(c);
        textPacks[c] = gameTextPack(c);
        pictures[c] = gameTextPictures(c);
    }
    const auto original = [] { return movieVideoSource(1) == nullptr && movieVideoSource(2) == nullptr; };

    for (bool offOnly : {false, true}) {
        captionTextHidden = offOnly;
        const size_t items = offOnly ? 1 : 3;
        const auto check = [&](bool ok, const char* what) {
            const std::string description = std::string(offOnly ? "##subtitles with Off alone: " : "##subtitles: ") + what;
            expect(ok, description.c_str());
        };

        settingsSet("cutscene_subtitles", "0");
        movieVideoSetImages("ui-search-unlisted-1", "ui-search-unlisted-2");
        const unsigned revision = settingsRevision();
        SubtitleCombo shown = drawSubtitles();
        check(shown.rows == 1 && shown.preview == "Off", "previews Off while an image not listed supplies the movies");
        check(shown.enabled && shown.items.size() == items && shown.selected == std::vector<std::string>{"Off"},
              "is enabled while an image not listed supplies the movies");
        check(settingsRevision() == revision && movieVideoSource(1) && movieVideoSource(2), "drawing it writes nothing");
        drawSubtitles("Off");
        check(original(), "Off takes the movies from an image not listed back to the disc's");

        settingsSet("cutscene_subtitles", "5");
        movieVideoSetMode(MOVIE_VIDEO_ORIGINAL);
        shown = drawSubtitles();
        check(shown.preview == "Off" && shown.enabled, "previews Off, enabled, for a pack's track without its pack");
        drawSubtitles("Off");
        check(settingsInt("cutscene_subtitles", -1) == 0, "Off clears a pack's track without its pack");

        settingsSet("cutscene_subtitles", "5");
        movieVideoSetImages("ui-search-unlisted-1", "");
        drawSubtitles("Off");
        check(regionalSubtitlesEnabled() == 0 && original(), "one Off clears that track and the image's movies under it");

        settingsSet("cutscene_subtitles", "0");
        movieVideoSetMode(MOVIE_VIDEO_ORIGINAL);
        check(drawSubtitles().enabled == !offOnly, "with nothing for Off to do, is enabled only for its other items");
    }
    captionTextHidden = false;

    // The running disc in a folder of its own: the search for its Disc 2 stays inside the fixture.
    const std::string folder = "build/ui-search-movies-" + std::to_string(SDL_GetTicksNS());
    const std::string running = folder + "/drive/running.bin", translated = folder + "/translated.bin";
    std::error_code error;
    expect(std::filesystem::create_directories(folder + "/drive", error) && writeMovieImage(running, 1) &&
               writeMovieImage(translated, 2),
           "create the subtitled movie fixture");
    const std::string previousDisc = cdSwapPath(0) ? cdSwapPath(0) : "";
    cdSwapInit(running.c_str());
    char message[256] = "";
    const auto useTranslation = [&] {
        return menu::gameTextUseTranslation("Movie fixture", translated.c_str(), "", message, sizeof message);
    };
    const bool used = useTranslation();
    int differ = movieVideoProbe(translated.c_str()); // Compared on a thread of its own.
    for (int wait = 0; wait < 1000 && differ < 0; ++wait) {
        SDL_Delay(10);
        differ = movieVideoProbe(translated.c_str());
    }
    expect(used && differ == 1, "the fixture translation is in use and its movies are not the running disc's");

    constexpr char inPicture[] = "Movie fixture (in the picture)";
    for (bool picked : {false, true}) {
        const auto check = [&](bool ok, const char* what) {
            const std::string description = std::string(picked ? "##subtitles, translation picked in the row: "
                                                               : "##subtitles, translation as the text image: ") + what;
            expect(ok, description.c_str());
        };
        if (picked) {
            gameTextSetLanguage(GT_SOURCE_DISC, nullptr);
            drawSubtitles(inPicture);
        }
        const std::string source = movieVideoSource(1) ? movieVideoSource(1) : "";
        check(drawSubtitles().preview == inPicture && source == translated, "previews it, its movies in use");
        drawSubtitles("US dialogue");
        const unsigned revision = settingsRevision();
        check(drawSubtitles("US dialogue").preview == "US dialogue" && regionalSubtitlesEnabled() == 1,
              "US dialogue turns the captions on");
        check(settingsRevision() == revision, "US dialogue picked again writes nothing");
        drawSubtitles("Off");
        check(regionalSubtitlesEnabled() == 0 && original(), "one Off after US dialogue gives the disc's own movies");
        check(drawSubtitles().preview == "Off", "previews Off afterwards");
    }
    drawSubtitles(inPicture);
    drawSubtitles("Off");
    expect(regionalSubtitlesEnabled() == 0 && original(), "##subtitles: Off straight after a translation's movies");

    useTranslation(); // The menu then reads its saved translations again when it next draws them.
    cdSwapInit(previousDisc.c_str());
    for (int c = 0; c < GT_CATEGORIES; ++c) {
        gameTextSetSource(c, sources[c], textPacks[c].c_str());
        gameTextSetPictures(c, pictures[c]);
    }
    for (const auto& [key, value] : saved) {
        if (value) settingsSet(key, value->c_str());
        else settingsUnset(key);
    }
    gameTextImageChanged();
    std::filesystem::remove_all(folder, error);
    expect(!error && !std::filesystem::exists(folder), "remove the subtitled movie fixture");
}
#endif

void checkCategoryStepping() {
    using namespace menu;
    constexpr int section = -1; // A fixture page outside the real menu sections.
    auto drawCategories = []() -> char {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(800, 650));
        ImGui::Begin("Category stepping");
        opt::beginPage("category-step-test", section);
        opt::categories();
        opt::group("A");
        const bool aVisible = opt::row("A row", nullptr, opt::SIMPLE);
        opt::group("B");
        const bool bVisible = opt::row("B row"); // Simple settings filter out B's only row.
        opt::group("C");
        const bool cVisible = opt::row("C row", nullptr, opt::SIMPLE);
        opt::endPage();
        ImGui::End();
        ImGui::EndFrame();
        if (aVisible) return 'A';
        if (bVisible) return 'B';
        if (cVisible) return 'C';
        return '\0';
    };

    opt::filterSimple(true);
    drawCategories();
    opt::openCategory(section, "A");
    expect(drawCategories() == 'A' && opt::inCategory(section), "category fixture starts in A");

    expect(opt::stepCategory(section, +1), "A can step forward");
    expect(opt::takeSubmenuEnter(), "forward step requests submenu entry");
    expect(!opt::takeSubmenuEnter(), "forward step entry request is consumed");
    expect(drawCategories() == 'C', "forward step skips filtered B and opens C");

    expect(!opt::stepCategory(section, +1), "C cannot step forward");
    expect(!opt::takeSubmenuEnter(), "step past C requests no submenu entry");
    expect(drawCategories() == 'C', "step past C preserves C");

    expect(opt::stepCategory(section, -1), "C can step backward");
    expect(opt::takeSubmenuEnter(), "backward step requests submenu entry");
    expect(!opt::takeSubmenuEnter(), "backward step entry request is consumed");
    expect(drawCategories() == 'A', "backward step skips filtered B and opens A");

    expect(!opt::stepCategory(section, -1), "A cannot step backward");
    expect(!opt::takeSubmenuEnter(), "step past A requests no submenu entry");
    expect(drawCategories() == 'A', "step past A preserves A");

    opt::filterSimple(false);
    opt::openCategory(section, "B");
    expect(drawCategories() == 'B' && opt::inCategory(section), "Advanced opens B and shows its row");
    const char* title = opt::submenuTitle(section);
    expect(title && strcmp(title, tr("B")) == 0, "B has a submenu title before filtering");

    opt::filterSimple(true);
    expect(drawCategories() == '\0', "Simple hides the open category's row");
    expect(!opt::inCategory(section), "hiding B clears the open category");
    expect(opt::submenuTitle(section) == nullptr, "hiding B clears the submenu title");

    const auto rowsBeforeGrid = opt::rowsNow.size();
    expect(drawCategories() == '\0', "the next frame draws the grid instead of category rows");
    std::vector<std::string> visibleCategories;
    for (const auto& category : opt::lastCategories.at(section)) {
        if (category.rows > 0) visibleCategories.push_back(category.id);
    }
    expect(visibleCategories == std::vector<std::string>{"A", "C"}, "the recovered grid lists A and C only");
    expect(opt::rowsNow.size() == rowsBeforeGrid + 2, "the recovered grid draws two tiles");

    opt::openCategory(section, "A");
    expect(drawCategories() == 'A' && opt::inCategory(section), "opening A from the recovered grid shows its row");

    opt::filterSimple(false);
    opt::opened(false);
}

template <typename AfterDraw>
void withFrame(int section, const char* query, bool clipped, AfterDraw afterDraw) {
    menu::opt::searchTestMatches.clear();
    if (query) snprintf(menu::opt::query, sizeof menu::opt::query, "%s", query);
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(800, 650));
    ImGui::Begin("Settings");
    if (clipped) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.0f);
    menu::drawSection(section);
    if (clipped) ImGui::PopStyleVar();
    afterDraw();
    ImGui::End();
    ImGui::EndFrame();
}

void frame(int section, const char* query = nullptr, bool clipped = false) {
    withFrame(section, query, clipped, [] {});
}

bool matched(int section, const char* group, const char* label) {
    for (const auto& result : menu::opt::searchTestMatches) {
        if (result.section == section && result.group == group && result.label == label) return true;
    }
    return false;
}

// Query the cached index on visible frames, even when the frame that built it was clipped.
void checkSaveStateShortcuts(bool clipped) {
    using namespace menu;
    frame(SEARCH, "Shift+F9");
    expect(matched(STATES, "Save states", "New save"),
           clipped ? "clipped index: Shift+F9 -> New save" : "ordinary index: Shift+F9 -> New save");
    frame(SEARCH, "Shift+F8");
    expect(matched(STATES, "Save states", "Last load"),
           clipped ? "clipped index: Shift+F8 includes Last load" : "ordinary index: Shift+F8 includes Last load");
    frame(SEARCH, "Shift+F7");
    expect(matched(STATES, "Save states", "Last save"),
           clipped ? "clipped index: Shift+F7 includes Last save" : "ordinary index: Shift+F7 includes Last save");
}

void checkDiscHints(bool clipped) {
    using namespace menu;
    const std::string mode = simpleSettings() ? "Simple " : "Advanced ";
    const std::string index = mode + (clipped ? "clipped index: " : "ordinary index: ");
    frame(SEARCH, "save titles");
    expect(matched(SYSTEM, "Discs and BIOS", "BIOS (kanji)"),
           (index + "save titles -> System > Discs and BIOS > BIOS (kanji)").c_str());
    frame(SEARCH, "opening the lid");
    expect(matched(SYSTEM, "Discs and BIOS", "Other disc"),
           (index + "opening the lid -> System > Discs and BIOS > Other disc").c_str());
}

void checkRewindSearch(bool clipped) {
    using namespace menu;
    const std::string previousQuery = opt::query;
    const bool previousChangedOnly = opt::changedOnly;
    opt::changedOnly = false;
    const std::string index = clipped ? "clipped index: " : "ordinary index: ";
    RewindStats stats;
    rewindStats(&stats);
    expect(!simpleSettings() && !stats.on, (index + "Advanced settings with Rewind off").c_str());

    // Count keys across all States groups and submenus, including rows with several keys.
    std::map<std::string, int> counts;
    for (const auto& entry : opt::entries) {
        if (entry.section != STATES) continue;
        for (const auto* spec : opt::specsOf(entry.keys.c_str())) ++counts[spec->key];
    }
    auto check = [&](const char* key, const char* group, const char* label, const char* shortcut = nullptr) {
        const std::string destination = std::string(" -> States > ") + group + " > " + label;
        const auto* row = opt::entryFor(STATES, "", group, label);
        expect(counts[key] == 1 && row && row->keys == key, (index + "one " + key + destination).c_str());

        const char* query = shortcut ? shortcut : key;
        frame(SEARCH, query);
        const auto& result = opt::firstMatch;
        expect(result.set && result.section == STATES && result.submenu.empty() &&
                   result.group == group && result.label == label,
               (index + query + destination).c_str());
    };
    check("rewind", "Save states", "Rewind", "Select+L2");
    check("rewind_seconds", "Advanced", "How far back");
    check("rewind_interval", "Advanced", "Capture every N frames");
    check("rewind_budget", "Advanced", "Rewind memory");
    check("rewind_lanes", "Advanced", "Compare threads");

    opt::changedOnly = previousChangedOnly;
    frame(SEARCH, previousQuery.c_str());
}

void checkRewindRowReset() {
    using namespace menu;
    const auto* interval = opt::findSpec("rewind_interval");
    const auto* lanes = opt::findSpec("rewind_lanes");
    const bool ready = interval && interval->get && interval->set && lanes && lanes->get && lanes->set;
    expect(ready, "Capture every N frames and Compare threads have spec callbacks");
    if (!ready) return;

    const std::string previousQuery = opt::query;
    const bool previousChangedOnly = opt::changedOnly;
    RewindStats previous;
    rewindStats(&previous);
    const char* keys[] = {interval->key.c_str(), lanes->key.c_str()};
    std::optional<std::string> previousSettings[2];
    for (int i = 0; i < 2; ++i) {
        if (const char* value = settingsGet(keys[i])) previousSettings[i] = value;
    }

    interval->set(interval->arg, 1);
    lanes->set(lanes->arg, 2);
    expect(interval->value() == 1 && lanes->value() == 2, "The two rewind rows keep distinct choices");
    opt::changedOnly = true;
    opt::rowsNow.clear(); // Earlier search frames did not call finishPage.
    withFrame(SEARCH, "rewind_", false, [&] {
        expect(matched(STATES, "Advanced", "Capture every N frames") && matched(STATES, "Advanced", "Compare threads"),
               "Only changed shows both rewind choices before reset");
        float lanesY = -FLT_MAX;
        for (const auto& row : opt::rowsNow) {
            if (row.specs.size() == 1 && row.specs.front() == lanes) lanesY = row.y;
        }
        expect(lanesY != -FLT_MAX, "Compare threads has a recorded row");
        expect(opt::finishPage(lanesY, true), "Reset succeeds at the Compare threads row");
        expect(opt::rowsNow.empty(), "Reset clears the frame's row records");
    });
    withFrame(SEARCH, nullptr, false, [&] {
        expect(!matched(STATES, "Advanced", "Compare threads") && !lanes->isChanged(),
               "Only changed drops Compare threads after reset");
        expect(matched(STATES, "Advanced", "Capture every N frames") && interval->value() == 1,
               "Only changed keeps Capture every N frames at its chosen interval");
        opt::finishPage(-FLT_MAX, false);
    });

    // The setters update both the live rewind configuration and the in-memory settings.
    rewindSetInterval(previous.interval);
    rewindSetLanes(previous.lanes);
    for (int i = 0; i < 2; ++i) {
        if (previousSettings[i]) settingsSet(keys[i], previousSettings[i]->c_str());
        else settingsUnset(keys[i]);
    }
    opt::changedOnly = previousChangedOnly;
    frame(SEARCH, previousQuery.c_str());
}

void checkSaveStateSearch() {
    using namespace menu;
    const std::string previousQuery = opt::query;
    const bool previousChangedOnly = opt::changedOnly;
    const char* buttons = settingsGet("state_buttons");
    const auto previousButtons = buttons ? std::optional<std::string>(buttons) : std::nullopt;

    settingsSetInt("state_buttons", 1);
    expect(opt::changed("state_buttons") && !opt::changed("rewind"),
           "Save state buttons is changed and Rewind is at its default");
    opt::changedOnly = true;
    frame(SEARCH, "save states");
    expect(opt::entryFor(STATES, "", "Save states", "Save state buttons") &&
               opt::entryFor(STATES, "", "Save states", "Rewind"),
           "Only changed keeps Save state buttons and Rewind indexed");
    expect(matched(STATES, "Save states", "Save state buttons"), "Only changed finds Save state buttons");
    expect(!matched(STATES, "Save states", "Rewind"), "Only changed excludes Rewind");

    opt::changedOnly = false;
    frame(SEARCH);
    expect(matched(STATES, "Save states", "Save state buttons"), "Every setting finds Save state buttons");
    expect(matched(STATES, "Save states", "Rewind"), "Every setting finds Rewind");

    if (previousButtons) settingsSet("state_buttons", previousButtons->c_str());
    else settingsUnset("state_buttons");
    opt::changedOnly = previousChangedOnly;
    frame(SEARCH, previousQuery.c_str());
}

void checkCardSearch() {
    using namespace menu;
    const char* mode = settingsGet("menu_mode");
    const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
    const std::string previousQuery = opt::query;
    const bool previousChangedOnly = opt::changedOnly;
    auto previousRows = std::move(opt::rowsNow);
    auto previousResults = std::move(opt::searchTestMatches);

    const std::map<std::string, int> expected = {
        {"Card in", 1}, {"Image", 1}, {"Backups", 1}, {"Saves", 1}, {"Single save", 1}};
    auto cardCounts = [](const auto& rows) {
        std::map<std::string, int> counts;
        for (const auto& row : rows) {
            if (row.section == CARDS) ++counts[row.label];
        }
        return counts;
    };

    opt::changedOnly = false;
    opt::invalidateSearchIndex();
    frame(SEARCH, "cards");
    expect(!simpleSettings() && opt::indexReady, "Advanced rebuilt the Search index for cards");
    expect(cardCounts(opt::entries) == expected, "Advanced indexes each Memory cards row once");
    expect(cardCounts(opt::searchTestMatches) == expected, "Every setting finds each Memory cards row once");
    const auto* image = opt::entryFor(CARDS, "", "Memory cards", "Image");
    const auto* imageSpec = image ? opt::findSpec(image->keys.c_str()) : nullptr;
    expect(imageSpec && (imageSpec->key == "card1" || imageSpec->key == "card2"),
           "Image is indexed under a memory card slot");

    opt::changedOnly = true;
    frame(SEARCH);
    expect(cardCounts(opt::entries) == expected, "Only changed keeps each Memory cards row indexed once");
    expect(cardCounts(opt::searchTestMatches).empty(), "Only changed excludes all Memory cards results");
    opt::changedOnly = false;
    frame(SEARCH);
    expect(cardCounts(opt::searchTestMatches) == expected, "Clearing Only changed restores each Memory cards row once");

    settingsSet("menu_mode", "simple");
    opt::opened();
    expect(!opt::indexReady, "Switching to Simple invalidates the Advanced index");
    frame(SEARCH, "cards");
    expect(simpleSettings() && opt::indexReady, "Simple rebuilt the Search index for cards");
    expect(std::any_of(opt::entries.begin(), opt::entries.end(), [](const auto& row) { return row.section != CARDS; }),
           "Simple Search still indexes other sections");
    expect(cardCounts(opt::entries).empty(), "Simple Search indexes no Memory cards rows");
    expect(cardCounts(opt::searchTestMatches).empty(), "Simple Search finds no Memory cards results");

    opt::rowsNow.clear(); // Search frames do not call finishPage.
    frame(CARDS);
    int rows = 0, keyless = 0, images = 0;
    for (const auto& row : opt::rowsNow) {
        if (row.plain) continue;
        ++rows;
        if (row.specs.empty()) ++keyless;
        if (row.specs.size() == 1 && row.specs.front() == imageSpec) ++images;
    }
    expect(rows == 5 && keyless == 4 && images == 1,
           "The Simple Memory cards pane draws four keyless rows and the selected slot's Image");

    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
    opt::opened();
    opt::changedOnly = previousChangedOnly;
    frame(SEARCH, previousQuery.c_str());
    opt::rowsNow = std::move(previousRows);
    opt::searchTestMatches = std::move(previousResults);
    opt::invalidateSearchIndex();
}

void checkStateButtons() {
    using namespace menu;
    constexpr char key[] = "state_buttons";
    auto findsButtons = [&](const char* query) {
        frame(SEARCH, query);
        const auto* row = opt::entryFor(STATES, "", "Save states", "Save state buttons");
        if (!row || row->keys != key) return false;
        for (const auto& result : opt::searchTestMatches) {
            if (result.section == row->section && result.submenu.empty() &&
                result.group == row->group && result.label == row->label) return true;
        }
        return false;
    };
    expect(findsButtons(key), "state_buttons finds States > Save states > Save state buttons");
    expect(findsButtons("Select+R1"), "Select+R1 finds States > Save states > Save state buttons");

    const auto* buttons = opt::findSpec(key);
    expect(buttons && buttons->get && buttons->set, "Save state buttons has spec callbacks");
    if (!buttons || !buttons->get || !buttons->set) return;
    const bool inMemory = settingsPath() == nullptr; // The input setter calls settingsSave().
    expect(inMemory, "Save state buttons uses in-memory settings");
    if (!inMemory) return;

    const char* value = settingsGet(key);
    const auto previous = value ? std::optional<std::string>(value) : std::nullopt;
    if (previous) settingsUnset(key);
    expect(buttons->showNow() == "Off" && buttons->showDefault() == "Off" && !stateButtonsOn(),
           "Save state buttons starts at its Off default");
    buttons->set(buttons->arg, 1);
    expect(buttons->showNow() == "On" && opt::changed(key), "Save state buttons reads On and is changed");
    expect(stateButtonsOn() != 0, "Save state buttons spec setter enables the gamepad shortcuts");
    opt::reset(key);
    expect(buttons->showNow() == "Off" && !opt::changed(key), "Save state buttons resets to Off and is unchanged");
    expect(stateButtonsOn() == 0, "Save state buttons reset disables the gamepad shortcuts");

    if (previous) settingsSet(key, previous->c_str());
    else settingsUnset(key);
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

extern "C" int __real_regionalCaptionsAvailable();
extern "C" int __wrap_regionalCaptionsAvailable() {
    return captionTextHidden ? 0 : __real_regionalCaptionsAvailable();
}

// Wrap the C++ skin entry points by their Linux linker symbols. Only the
// scripted Movie shader and Subtitles combos bypass the real widgets. The profile probe
// records labels and positions so it can click the real widgets. The
// Recommended probe records its row's preview.
extern "C" bool __real__ZN4skin10beginComboEPKcS1_if(const char*, const char*, ImGuiComboFlags, float);
extern "C" bool __wrap__ZN4skin10beginComboEPKcS1_if(const char* id, const char* preview,
                                                   ImGuiComboFlags flags, float width) {
    if (profileCombo && strcmp(id, "##profile") == 0) {
        const bool open = __real__ZN4skin10beginComboEPKcS1_if(id, preview, flags, width);
        profileCombo->preview = preview;
        profileCombo->open = open;
        observingProfileItems = open;
        if (!open) profileCombo->center = GImGui->LastItemData.Rect.GetCenter();
        return open;
    }
    if (recommendedCombo && strcmp(id, "##shader_recommended") == 0) {
        ++recommendedCombo->rows;
        recommendedCombo->preview = preview;
    }
    if (subtitleCombo && strcmp(id, "##subtitles") == 0) {
        ++subtitleCombo->rows;
        subtitleCombo->preview = preview;
        subtitleCombo->enabled = (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) == 0;
        subtitleCombo->open = subtitleCombo->enabled; // As the real one: disabled, it does not open.
        return subtitleCombo->open;
    }
    if (!movieCombo || strcmp(id, "##movie_shader") != 0)
        return __real__ZN4skin10beginComboEPKcS1_if(id, preview, flags, width);
    ++movieCombo->rows;
    movieCombo->preview = preview;
    movieCombo->open = true;
    movieCombo->scope = ImGui::GetCurrentWindow()->IDStack.back();
    ImGui::LogToBuffer();
    GImGui->LogWindow = nullptr; // Keep the buffer through the end of the frame.
    return true;
}

extern "C" bool __real__ZN4skin9comboItemEPKcb(const char*, bool);
extern "C" bool __wrap__ZN4skin9comboItemEPKcb(const char* label, bool selected) {
    if (observingProfileItems) {
        const bool pressed = __real__ZN4skin9comboItemEPKcb(label, selected);
        profileCombo->items.emplace_back(label, GImGui->LastItemData.Rect.GetCenter());
        return pressed;
    }
    if (subtitleCombo && subtitleCombo->open) {
        subtitleCombo->items.push_back(label);
        if (selected) subtitleCombo->selected.push_back(label);
        return subtitleCombo->pick && strcmp(label, subtitleCombo->pick) == 0;
    }
    if (!movieCombo || !movieCombo->open) return __real__ZN4skin9comboItemEPKcb(label, selected);
    if (selected) {
        ++movieCombo->selectedItems;
        movieCombo->selected = label;
    }
    return movieCombo->pick && strcmp(label, movieCombo->pick) == 0;
}

extern "C" void __real__ZN4skin8endComboEv();
extern "C" void __wrap__ZN4skin8endComboEv() {
    observingProfileItems = false;
    if (subtitleCombo && subtitleCombo->open) subtitleCombo->open = false;
    else if (movieCombo && movieCombo->open) movieCombo->open = false;
    else __real__ZN4skin8endComboEv();
}
#endif

void checkSearch() {
    using namespace menu;
    const bool baseline = SDL_getenv("XG_SEARCH_TEST_BASELINE") != nullptr;
    const char* mode = settingsGet("menu_mode");
    const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
    settingsSet("menu_mode", "advanced");
    shaderChainEdit(1);
    shaderChainSetPath("builtin:movie-smooth.slangp"); // No device, so this only updates the in-memory selection.

    queueSearchTestImport();
    opt::indexReady = false;
    frame(SEARCH, "threshold");
    expect(opt::indexReady, "ordinary frame rebuilt the index");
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
    checkSaveStateSearch();
    checkSaveStateShortcuts(false);
    checkDiscHints(false);
    checkRewindSearch(false);
    checkRewindRowReset();
    checkStateButtons();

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

    constexpr char transitionSpeedKey[] = "speedup_transitions";
    frame(SEARCH, transitionSpeedKey);
    const auto* transitionSpeedRow = opt::entryFor(GAMEPLAY, "", "Speed", "Speedup transitions");
    expect(transitionSpeedRow && transitionSpeedRow->keys == transitionSpeedKey &&
               matched(GAMEPLAY, "Speed", "Speedup transitions"),
           "ui-transition-speed-row: speedup_transitions finds Gameplay > Speed > Speedup transitions");
    const auto* transitionSpeed = opt::findSpec(transitionSpeedKey);
    expect(transitionSpeed && transitionSpeed->get && transitionSpeed->set,
           "ui-transition-speed-row: spec has get and set callbacks");
    if (transitionSpeed && transitionSpeed->get && transitionSpeed->set) {
        expect(transitionSpeed->count == 2 && transitionSpeed->show(0) == "Off" && transitionSpeed->show(1) == "On",
               "ui-transition-speed-row: spec offers exactly Off and On");
        expect(transitionSpeed->showNow() == "Off", "ui-transition-speed-row: spec starts Off");
        expect(transitionSpeed->showDefault() == "Off", "ui-transition-speed-row: spec defaults to Off");
        transitionSpeed->set(transitionSpeed->arg, 1);
        expect(transitionSpeed->showNow() == "On", "ui-transition-speed-row: spec reads On after enabling");
        expect(transitionSpeedChosen() != 0, "ui-transition-speed-row: spec setter enables transition speedup");
        opt::reset(transitionSpeedKey);
        expect(transitionSpeed->showNow() == "Off", "ui-transition-speed-row: spec reads Off after reset");
        expect(transitionSpeedChosen() == 0, "ui-transition-speed-row: reset disables transition speedup");
        settingsUnset(transitionSpeedKey);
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
    if (!baseline) checkCardSearch();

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
    checkSaveStateShortcuts(true);
    checkDiscHints(true);
    checkRewindSearch(true);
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

    settingsSet("menu_mode", "simple");
    for (bool clipped : {false, true}) {
        opt::indexReady = false;
        frame(SEARCH, "disc", clipped);
        expect(simpleSettings() && opt::indexReady,
               clipped ? "Simple rebuilt the clipped index" : "Simple rebuilt the ordinary index");
        checkDiscHints(clipped);
    }
    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
    opt::invalidateSearchIndex();
}

// ---- the preview beside the section list, and changed values in purple (xg-8ps9k) ----------------

// F1's list in its order; Back, Reset and Quit follow.
constexpr int listSections[] = {
    menu::STATES,   menu::CARDS,   menu::DISPLAY,  menu::EFFECTS, menu::AUDIO,  menu::CONTROLS, menu::CAMERA, menu::HOTKEYS,
    menu::GAMEPLAY, menu::BATTLES, menu::LANGUAGE, menu::PACKS,   menu::SYSTEM, menu::EXTRAS,   menu::SEARCH, menu::PRESETS};
static_assert(IM_COUNTOF(listSections) == menu::SECTION_COUNT);
constexpr int listEntries = menu::SECTION_COUNT + 3;

// What a window drew, read back from its vertices: its letters, and the backgrounds of its boxes (skin::box).
struct Drawn {
    struct Letter {
        ImRect at;
        bool purple;
        bool cut; // its head or its foot is not drawn
    };
    struct Box {
        ImRect at;
        size_t letters; // how many were drawn before it
        float right;    // and how far right anything had reached
    };
    std::vector<Letter> letters;
    std::vector<ImRect> back; // the letters of "< Back" and the steppers
    std::vector<Box> boxes;

    explicit Drawn(const ImDrawList& list) {
        const ImU32 background = IM_COL32(0x68, 0x68, 0x68, 128), text = ImGui::GetColorU32(ImGuiCol_Text),
                    hint = ImGui::GetColorU32(skin::textHint);
        auto purple = [](ImU32 col) { return (col & ~IM_COL32_A_MASK) == IM_COL32(255, 48, 255, 0); }; // greyed too
        const ImVector<ImDrawVert>& v = list.VtxBuffer;
        std::vector<ImVec4> clip(v.Size); // where each vertex is drawn
        for (const ImDrawCmd& cmd : list.CmdBuffer) {
            for (unsigned i = 0; i < cmd.ElemCount; ++i) clip[cmd.VtxOffset + list.IdxBuffer[cmd.IdxOffset + i]] = cmd.ClipRect;
        }
        float right = 0;
        for (int i = 0; i < v.Size;) {
            const bool quad = i + 3 < v.Size && v[i].col == v[i + 2].col && v[i].pos.y == v[i + 1].pos.y &&
                              v[i + 1].pos.x == v[i + 2].pos.x && v[i + 2].pos.y == v[i + 3].pos.y &&
                              v[i + 3].pos.x == v[i].pos.x && v[i].pos.x < v[i + 2].pos.x && v[i].pos.y < v[i + 2].pos.y;
            const ImRect at(v[i].pos, quad ? v[i + 2].pos : v[i].pos);
            if (quad && v[i].col == background) boxes.push_back({at, letters.size(), right});
            else if (quad && (v[i].col == text || purple(v[i].col))) letters.push_back({at, purple(v[i].col), at.Min.y < clip[i].y || at.Max.y > clip[i].w});
            else if (quad && v[i].col == hint) back.push_back(at);
            right = std::max(right, at.Max.x);
            i += quad ? 4 : 1;
        }
    }
    // Letters in the lines they are on, from the top.
    static std::vector<std::vector<Letter>> lines(std::vector<Letter> letters) {
        std::sort(letters.begin(), letters.end(),
                  [](const Letter& a, const Letter& b) { return a.at.GetCenter().y < b.at.GetCenter().y; });
        std::vector<std::vector<Letter>> out;
        for (const Letter& letter : letters) {
            if (out.empty() || letter.at.GetCenter().y > out.back()[0].at.GetCenter().y + 0.6f * skin::rowHeight())
                out.emplace_back();
            out.back().push_back(letter);
        }
        return out;
    }
};

// F1's section list, its keys pressed as a player does.
struct SectionList : StatesPage {
    void press(SDL_Scancode scancode, SDL_Keycode code, bool down) const {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.windowID = SDL_GetWindowID(window);
        event.key.scancode = scancode;
        event.key.key = code;
        event.key.down = down;
        if (!SDL_PushEvent(&event)) expect(false, "queue SDL keyboard event");
        draw();
    }
    // A key pressed and let go, a frame each.
    void key(SDL_Scancode scancode, SDL_Keycode code) const {
        for (bool down : {true, false}) press(scancode, code, down);
    }
    void help() const { key(SDL_SCANCODE_H, SDLK_H); }
    void reset() const { key(SDL_SCANCODE_DELETE, SDLK_DELETE); }
    void mouse(SDL_EventType type, ImVec2 at, Uint8 button = SDL_BUTTON_LEFT) const {
        SDL_Event event{};
        event.type = type;
        if (type == SDL_EVENT_MOUSE_MOTION) {
            event.motion.windowID = SDL_GetWindowID(window);
            event.motion.x = at.x;
            event.motion.y = at.y;
        } else {
            event.button.windowID = SDL_GetWindowID(window);
            event.button.button = button;
            event.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            event.button.x = at.x;
            event.button.y = at.y;
        }
        if (!SDL_PushEvent(&event)) expect(false, "queue SDL mouse event");
        draw();
    }
    void click(ImVec2 at, Uint8 button = SDL_BUTTON_LEFT) const {
        for (SDL_EventType type : {SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP}) mouse(type, at, button);
    }
    void down() const { key(SDL_SCANCODE_DOWN, SDLK_DOWN); }
    void up() const { key(SDL_SCANCODE_UP, SDLK_UP); }
    void confirm() const { key(SDL_SCANCODE_RETURN, SDLK_RETURN); }
    void escape() const { key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE); }
    void open() const {
        menu::resetSearchTestMenu();
        key(SDL_SCANCODE_F1, SDLK_F1);
    }
    void openPage(int section) const {
        menu::showSetupSection(section);
        draw();
        draw();
    }
    static ImGuiWindow* screen() { return ImGui::FindWindowByName("Settings"); }
    // The full page of the help: its window, with the legend, and in it that of its box and its text.
    static ImGuiWindow* helpScreen() { return ImGui::FindWindowByName("Help"); }
    static ImGuiWindow* helpText() { return helpScreen()->DC.ChildWindows.back(); }
    static Drawn drawn() { return Drawn(*screen()->DrawList); }
    // The entry the cursor is on (-1: none).
    static int entry() {
        ImGuiWindow* list = screen();
        for (int i = 0; list && GImGui->NavWindow == list && i < listEntries; ++i) {
            if (GImGui->NavId == ImHashStr("##entry", 0, list->GetID(i))) return i;
        }
        return -1;
    }
    // What the box shows of a section, read in a frame as the list reads it (with Preview pane off it reads none).
    menu::SectionPreview preview(int section) const {
        static int wanted;
        static menu::SectionPreview shown;
        wanted = section;
        ImGuiContextHook hook{};
        hook.Type = ImGuiContextHookType_EndFramePre;
        hook.Callback = [](ImGuiContext*, ImGuiContextHook*) { shown = menu::sectionPreview(wanted); };
        const ImGuiID id = ImGui::AddContextHook(GImGui, &hook);
        draw();
        ImGui::RemoveContextHook(GImGui, id);
        return shown;
    }
    // All the help's full page says: its title, then each line's name=value, a * for purple. "": it is not open.
    static std::string page() {
        const menu::HelpPage* page = menu::searchTestHelpPage();
        if (!page) return "";
        std::string all = page->name.empty() ? page->page : page->page + " > " + page->name;
        for (const auto& line : page->lines) all += "|" + line.name + (line.value.empty() ? "" : "=" + line.value) + (line.changed ? "*" : "");
        return all;
    }
    // The help box says this, whatever lines it is on.
    bool says(const char* sentence) const {
        std::string shown = text(), wanted = sentence;
        for (std::string* s : {&shown, &wanted}) s->erase(std::remove_if(s->begin(), s->end(), isspace), s->end());
        return shown.find(wanted) != std::string::npos;
    }
};

// The legend's letters are whole, under the boxes (bottom) and on the screen. Empty: so they are.
std::string legendMisplaced(const Drawn& screen, float bottom) {
    bool any = false;
    for (const auto& letter : screen.letters) {
        if (letter.at.Max.y <= bottom) continue;
        any = true;
        if (letter.at.Min.y < bottom) return "the legend is over a box";
        if (letter.cut || letter.at.Max.y > ImGui::GetIO().DisplaySize.y) return "the legend is cut";
    }
    return any ? "" : "no legend";
}

// Wherever the list's cursor and its scrolling are, the boxes beside it are clear of its names, its arrow and the legend,
// where a page's own boxes end (panel: both of those), and stay in their place; each line in the upper one is inside it,
// its value off its name. Empty: so it is, on every one of its entries. left: the boxes' left edge (0: none are drawn).
std::string previewMisplaced(const SectionList& list, int entries, float& left, ImRect& panel) {
    using namespace menu;
    const float u = skin::unit(), pitch = skin::rowHeight();
    for (int i = 0; i < entries && list.draw() != DISPLAY; ++i) list.down(); // (before a game the order is another)
    list.confirm();
    list.draw();
    const Drawn page(*GImGui->NavWindow->DrawList), below = SectionList::drawn();
    list.escape();
    if (page.boxes.size() != 1 || below.boxes.size() != 1) return "a page draws other boxes than its own and the help box";
    const ImRect sheet = page.boxes[0].at, help = below.boxes[0].at;
    panel = ImRect(sheet.Min, help.Max);
    if (const std::string wrong = legendMisplaced(below, help.Max.y); !wrong.empty()) return wrong + " (on a page)";
    left = -1;
    float reach = 0; // how far right the list's names go
    const int first = SectionList::entry();
    for (int i = 0; i < entries; ++i, list.down()) {
        const int at = SectionList::entry(), section = list.draw();
        const std::string on = " (on entry " + std::to_string(at) + ")";
        if (at != (first + i) % entries) return "Down skips an entry" + on;
        const Drawn now = SectionList::drawn();
        if (const std::string wrong = legendMisplaced(now, help.Max.y); !wrong.empty()) return wrong + on;
        const size_t boxes = now.boxes.size();
        if (left < 0) left = boxes ? now.boxes[0].at.Min.x : 0;
        if (boxes != (left == 0 ? 0u : at < SECTION_COUNT ? 2u : 1u)) return "a box too many or too few" + on;
        for (size_t n = 0; n < (boxes ? now.boxes[0].letters : now.letters.size()); ++n) {
            const ImRect& letter = now.letters[n].at;
            if (!boxes && letter.Min.y > help.Max.y) break; // the legend
            reach = std::max(reach, letter.Max.x);
            // The red arrow's point is 2 game pixels left of a name's first letter; it reaches 30 to the right.
            const bool first = n == 0 || letter.Min.x < now.letters[n - 1].at.Min.x;
            if (boxes && first && letter.Min.x + 28 * u > left) return "the arrow is over a box" + on;
        }
        if (!boxes) continue;
        // (A box's frame is drawn 8 game pixels wider than the box.)
        if (now.boxes[0].right + 8 * u > left) return "a name is at a box" + on;
        const ImRect& lower = now.boxes[boxes - 1].at;
        if (lower.Min.x != left || lower.Min.y != help.Min.y || lower.Max.x != help.Max.x || lower.Max.y != help.Max.y)
            return "the help box is elsewhere" + on;
        if (boxes < 2) continue;
        const ImRect& upper = now.boxes[0].at;
        if (upper.Min.x != left || upper.Min.y != sheet.Min.y || upper.Max.x != sheet.Max.x || upper.Max.y != sheet.Max.y)
            return "the upper box is elsewhere" + on;
        std::map<int, std::vector<ImRect>> lines;
        for (size_t n = now.boxes[0].letters; n < now.boxes[1].letters; ++n) {
            const ImRect& letter = now.letters[n].at;
            if (!upper.Contains(letter)) return "a line leaves its box" + on;
            std::vector<ImRect>& line = lines[(int)((letter.GetCenter().y - upper.Min.y - 4 * u) / pitch)];
            if (!line.empty() && letter.Min.x < line.back().Max.x - u) return "a value is over its name" + on;
            line.push_back(letter);
        }
        if (lines.empty()) return "a box without its title" + on;
        const bool full = upper.Max.y - upper.Min.y - 4 * u - (lines.size() + 1) * pitch < 2 * u;
        if (lines.size() < sectionPreview(section).lines.size() + 1 && !(full && lines.rbegin()->second.size() == 3))
            return "lines are missing without \"...\"" + on;
    }
    if (left == 0) return sheet.Max.x - reach - 16 * u > 122 * u ? "no box where one has room" : "";
    return sheet.Max.x - left < 120 * u ? "the boxes are too narrow to read" : "";
}

// The full page of the help as it shows: its box where a page's and the help box are (panel), its letters inside and off
// each other, the title between "< Back" and the edge, the legend below, and nothing else on the screen. Empty: so it is.
std::string helpMisplaced(const ImRect& panel) {
    const float u = skin::unit(), pitch = skin::rowHeight(), head = panel.Min.y + std::max(16 * u, pitch);
    if (!menu::searchTestHelpPage()) return "it is not open";
    const ImDrawList *text = SectionList::helpText()->DrawList, *screen = SectionList::helpScreen()->DrawList;
    const Drawn page(*text);
    if (page.boxes.size() != 1 || memcmp(&page.boxes[0].at, &panel, sizeof panel) != 0) return "its box is elsewhere";
    float back = 0, title = panel.Max.x, end = 0, count = panel.Max.x;
    for (const ImRect& letter : page.back) {
        if (!panel.Contains(letter)) return "\"< Back\" leaves the box";
        back = std::max(back, letter.Max.x);
    }
    std::map<int, float> reach; // how far right the letters of each line go
    for (const auto& letter : page.letters) {
        const ImRect& at = letter.at;
        if (!panel.Contains(at) || at.Max.x > panel.Max.x - 8 * u) return "a letter leaves the box";
        if (letter.cut) return "a letter is cut";
        if (at.GetCenter().y < head) {
            if (letter.purple) count = std::min(count, at.Min.x); // ("1 changed")
            else title = std::min(title, at.Min.x), end = std::max(end, at.Max.x);
            continue;
        }
        float& right = reach[(int)((at.GetCenter().y - head - 4 * u) / pitch)];
        if (at.Min.x < right - u) return "a letter is over another";
        right = std::max(right, at.Max.x);
    }
    if (!back || !end || reach.empty()) return "a part of it is missing";
    if (title < back + 4 * u || end > count - 4 * u) return "the title is at \"< Back\" or the edge";
    if (const std::string wrong = legendMisplaced(Drawn(*screen), panel.Max.y); !wrong.empty()) return wrong;
    for (const ImDrawList* other : ImGui::GetDrawData()->CmdLists) {
        if (other == text || other == screen) continue;
        for (const ImDrawVert& v : other->VtxBuffer) {
            if ((v.col & IM_COL32_A_MASK) && ImRect(ImVec2(), ImGui::GetIO().DisplaySize).Contains(v.pos)) return "something else is drawn";
        }
    }
    return "";
}

void checkPreviewPlace() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const KeepSettings keep{"touch_pad", "menu_mode", "menu_reopen", "menu_scale", "menu_font_scale", "menu_dark", "ui_language"};
        const float previousUnit = skin::unit();
        const int language = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
        touchSetMode(0);
        settingsSet("menu_mode", "advanced");
        settingsSetInt("menu_reopen", 0);
        settingsSetInt("menu_dark", 0);
        const SectionList list{{window, {}}};
        // Every language as it comes, with either size larger and with both at their largest; every size once more in English.
        struct Look {
            int language, scale, font;
        };
        std::vector<Look> looks;
        for (int i = 0; i < l10nLanguageCount(); ++i) {
            for (const auto& [scale, font] : {std::pair(100, 100), std::pair(150, 100), std::pair(100, 150), std::pair(200, 150)})
                looks.push_back({i, scale, font});
        }
        for (int scale : {50, 75, 125, 200}) looks.push_back({0, scale, 100});
        for (int font : {75, 85}) looks.push_back({0, 100, font});
        const opt::Entry longest{DISPLAY, "", "Textures and art", opt::findSpec("texture_style_3d")->label, "", ""};
        const int sizes[][2] = {{1920, 1080}, {1440, 1080}, {1280, 800}, {960, 720}, {2400, 1080}};
        for (const auto& size : sizes) {
            const std::string at = std::to_string(size[0]) + "x" + std::to_string(size[1]);
            int panes = 0, pages = 0;
            bool clear = true, whole = true;
            for (const Look& look : looks) {
                l10nSetLanguage(look.language);
                settingsSetInt("menu_scale", look.scale);
                settingsSetInt("menu_font_scale", look.font);
                SDL_SetWindowSize(window, size[0], size[1]);
                const std::string shown = "  " + at + " " + l10nLanguageCode(look.language) + " menu_scale=" +
                                          std::to_string(look.scale) + " menu_font_scale=" + std::to_string(look.font);
                ImRect panel;
                auto pane = [&](int entries, const char* where) {
                    float left = 0;
                    const std::string wrong = previewMisplaced(list, entries, left, panel);
                    if (!wrong.empty()) printf("%s, %s: %s\n", shown.c_str(), where, wrong.c_str());
                    clear &= wrong.empty();
                    panes += wrong.empty() && left > 0;
                };
                auto page = [&](const char* of) {
                    list.help();
                    list.draw();
                    const std::string wrong = helpMisplaced(panel);
                    if (!wrong.empty()) printf("%s, the full page of %s: %s\n", shown.c_str(), of, wrong.c_str());
                    whole &= wrong.empty();
                    pages += wrong.empty();
                    list.help();
                };
                if (look.scale != 150) { // (the setup screen's Settings, before a game)
                    list.open();
                    openPreGameSettings();
                    list.draw();
                    pane(SECTION_COUNT + 1, "before a game");
                }
                list.open();
                pane(listEntries, "in a game");
                opt::findSpec("aspect")->setText("16:9");
                page("a section");
                list.openPage(DISPLAY);
                page("a category");
                jumpToRow(longest, [&] { list.draw(); });
                page("an option");
                restoreSetting(*opt::findSpec("aspect"));
            }
            expect(clear, (at + ": the pane is clear of the list and the legend where it is drawn (" + std::to_string(panes) + " times)").c_str());
            expect(whole, (at + ": the full page of the help is whole, and alone on the screen (" + std::to_string(pages) + " times)").c_str());
        }
        l10nSetLanguage(language);
        opt::opened(false);
        resetSearchTestMenu();
        skin::setUnit(previousUnit);
    });
}

// The list's keys do what they did without the preview; the help box opens its text; looking at every section opens
// nothing, moves nothing and saves nothing.
void checkPreviewKeys() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const KeepSettings keep{"menu_mode", "menu_reopen", "menu_mouse"};
        settingsSet("menu_mode", "advanced");
        settingsSetInt("menu_reopen", 0);
        settingsSetInt("menu_mouse", 1);
        const SectionList list{{window, {}}};
        list.open();
        expect(SectionList::entry() == 0 && list.draw() == STATES, "F1 starts on Save states");
        const unsigned saved = settingsRevision();
        bool order = true, still = true, closed = true;
        auto walk = [&](void (SectionList::*step)() const, int by) {
            for (int i = 1; i <= listEntries; ++i) {
                (list.*step)();
                const int at = ((i * by) % listEntries + listEntries) % listEntries;
                // (A command leaves the section last looked at.)
                order &= SectionList::entry() == at && (at >= SECTION_COUNT || list.draw() == listSections[at]);
                for (int n = 0; n < 40; ++n) list.draw(); // past the preview's next reading
                still &= SectionList::entry() == at;
                closed &= GImGui->OpenPopupStack.empty() && !ImGui::IsAnyItemActive();
            }
        };
        walk(&SectionList::down, 1);
        walk(&SectionList::up, -1);
        expect(order, "Up and Down go from entry to entry, around both ends");
        expect(still && closed, "a section looked at moves no cursor and opens nothing");
        expect(settingsRevision() == saved, "a section looked at changes no setting");

        order = true;
        for (int i = 1; i <= SECTION_COUNT; ++i) {
            list.key(SDL_SCANCODE_E, SDLK_E);
            order &= SectionList::entry() == i % SECTION_COUNT && list.draw() == listSections[i % SECTION_COUNT];
        }
        for (int i = SECTION_COUNT - 1; i >= 0; --i) {
            list.key(SDL_SCANCODE_Q, SDLK_Q);
            order &= SectionList::entry() == i && list.draw() == listSections[i];
        }
        expect(order, "L1 and R1 go from section to section");

        list.down();
        list.down();
        list.key(SDL_SCANCODE_LEFT, SDLK_LEFT);
        list.key(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        expect(SectionList::entry() == 2, "Left and Right stay on the list");
        const char* const display = "The picture: shape, sharpness, screen shaders, TV colours, HDR, redrawn art and movies.";
        expect(list.says(tr(display)), "the help box says what Display is for");
        list.help();
        expect(SectionList::page().rfind("Display|" + std::string(display), 0) == 0, "H opens that as a full page");
        list.escape();
        list.draw();
        expect(SectionList::page().empty() && SectionList::entry() == 2, "Escape closes it, the cursor on Display");
        clickAt(window, SectionList::drawn().boxes.back().at.GetCenter(), [&] { list.draw(); });
        expect(!SectionList::page().empty(), "a click on the help box opens it too");
        list.escape();
        list.down();
        expect(SectionList::page().empty() && SectionList::entry() == 3, "Down goes on from Display after it");
        list.up();
        clickAt(window, SectionList::drawn().boxes.front().at.GetCenter(), [&] { list.draw(); });
        list.down();
        expect(GImGui->OpenPopupStack.empty() && SectionList::entry() == 3, "a click on the upper box does nothing");
        list.up();

        list.confirm();
        list.draw();
        expect(list.draw() == DISPLAY && GImGui->NavWindow && GImGui->NavWindow != SectionList::screen(), "Enter opens Display's page");
        list.escape();
        expect(SectionList::entry() == 2, "Escape comes back to the list");
        const char* const commands[] = {"Back to the game.", "Start the game again from the beginning. Asks first.",
                                        "Leave the game. Asks first."};
        for (int i = 0; i < 3; ++i) list.up(); // to Quit
        for (int i = 2; i >= 0; --i, list.up()) expect(list.says(tr(commands[i])), commands[i]);
        expect(SectionList::entry() == SECTION_COUNT - 1, "Up goes from Back to Presets");
        list.escape();
        expect(searchTestClosing(), "Escape on the list goes back to the game");

        list.open();
        openPreGameSettings();
        list.draw();
        list.up();
        expect(list.says(tr("Back to the startup menu.")) && SectionList::drawn().boxes.size() == 1,
               "before a game the list ends with Back to start");
        opt::opened(false);
        resetSearchTestMenu();
    });
}

// A value of a setting that is not its default (false: this build takes none).
bool changeSetting(const menu::opt::Spec& s) {
    static const std::map<std::string, const char*> typed = {{"aspect", "16:9"},
                                                             {"present_shader", "builtin:movie-smooth.slangp"},
                                                             {"present_shader_dir", "./build/ui-search-no-shader-folder"},
                                                             {"cutscene_caption_language", "ja"}};
    if (s.text()) {
        const auto value = typed.find(s.key);
        if (value != typed.end()) s.setText(value->second);
        for (int i = 0; s.texts && i < s.count && !s.isChanged(); ++i) s.setText(s.texts[i]);
        return s.isChanged();
    }
    const int def = s.fallback();
    for (int i = 0; s.names && i < s.count && !s.isChanged(); ++i) s.set(s.arg, s.values ? s.values[i] : i);
    for (int v : {def + 10, def - 10, def + 1, def - 1}) {
        if (!s.names && !s.isChanged()) s.set(s.arg, v);
    }
    return s.isChanged();
}

// A word that only settings.ini has: a setting's key, or a value it stores under another name than its row shows.
bool storedWord(const std::string& shown) {
    std::set<std::string> stored, named;
    for (const menu::opt::Spec& s : menu::opt::table()) {
        stored.insert(s.key);
        if (s.text()) stored.insert(s.defText);
        for (int i = 0; i < s.count; ++i) {
            if (s.texts) stored.insert(s.texts[i]);
            if (s.names) named.insert(tr(s.names[i]));
        }
    }
    return !shown.empty() && stored.count(shown) && !named.count(shown);
}

bool samePreview(const menu::SectionPreview& a, const menu::SectionPreview& b) {
    return a.changed == b.changed && a.lines.size() == b.lines.size() &&
           std::equal(a.lines.begin(), a.lines.end(), b.lines.begin(), [](const auto& x, const auto& y) {
               return x.name == y.name && x.value == y.value && x.changed == y.changed;
           });
}

// The rows the pages show in a settings mode, as the Search finds them.
std::vector<menu::opt::Entry> pageRows(const char* mode) {
    using namespace menu;
    settingsSet("menu_mode", mode);
    opt::indexReady = false;
    frame(SEARCH, "sound");
    opt::query[0] = '\0';
    return opt::entries;
}

// Each section's lines are its page's categories, in either settings mode. Each setting a page shows, changed alone, turns
// its category's line purple: with its own value if it is the main one, else "1 changed"; put back, the line is as it was.
void checkPreviewValues() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "present_shader_dir"};
    settingsSetInt("menu_reopen", 0);
    for (const opt::Spec& s : opt::table()) restoreSetting(s); // (as the checks before this one left them)
    char oneChanged[64];
    snprintf(oneChanged, sizeof oneChanged, tr("%d changed"), 1);
    for (const char* mode : {"advanced", "simple"}) {
        const std::vector<opt::Entry> rows = pageRows(mode);
        expect(std::any_of(rows.begin(), rows.end(), [](const opt::Entry& e) { return e.section == SYSTEM && e.keys == "menu_preview"; }),
               (std::string(mode) + ": System has the Preview pane").c_str());
        withMenuWindow([&](SDL_Window* window) {
            const SectionList list{{window, {}}};
            list.open();
            for (int place = 0; place < SECTION_COUNT; ++place, list.down()) {
                const int section = listSections[place];
                if (!opt::categoryPage(section)) continue;
                const std::string at = std::string(mode) + " " + sectionNames[section] + ": ";
                list.openPage(section);
                std::vector<std::string> categories;
                for (const auto& category : opt::lastCategories[section]) {
                    if (category.rows > 0) categories.push_back(category.id);
                }
                list.escape();
                const SectionPreview plain = sectionPreview(section);
                bool same = SectionList::entry() == place && plain.changed == 0 && plain.lines.size() == categories.size();
                for (size_t i = 0; same && i < categories.size(); ++i) {
                    same = plain.lines[i].name == tr(categories[i].c_str()) && !plain.lines[i].changed;
                }
                expect(same, (at + "a line for each of its page's categories, white").c_str());

                int tried = 0, skipped = 0;
                std::string wrong;
                for (const opt::Entry& row : rows) {
                    const size_t i = std::find(categories.begin(), categories.end(), row.group) - categories.begin();
                    if (row.section != section) continue;
                    for (const opt::Spec* s : opt::specsOf(row.keys.c_str())) {
                        if (!s->tracked) continue;
                        const bool changed = changeSetting(*s);
                        const SectionPreview now = list.preview(section);
                        bool main = false;
                        for (const auto& c : opt::previewed) {
                            if (c.name != row.group) continue;
                            main = c.worded ? std::count(c.wordedSpecs.begin(), c.wordedSpecs.end(), s) != 0 :
                                              c.main == s && !(c.flags & opt::NO_MAIN);
                        }
                        bool ok = i < now.lines.size() && now.lines[i].changed == changed;
                        if (ok && changed) {
                            const std::string& value = now.lines[i].value;
                            // (On the Original engine 60 Hz fields says that only the Enhanced one has it, whatever its value.)
                            const bool said = engineThis() != ENGINE_ENHANCED && s->key == "field60" && value == plain.lines[i].value;
                            ok = main ? value != oneChanged && (said || value != plain.lines[i].value) : value == oneChanged;
                            // Counted once in each category with a row of it. (All effects shows other rows' settings.)
                            std::set<std::string> shownIn;
                            for (const opt::Entry& other : rows) {
                                const auto specs = opt::specsOf(other.keys.c_str());
                                if (other.section == section && std::count(specs.begin(), specs.end(), s)) shownIn.insert(other.group);
                            }
                            ok &= now.changed == (int)shownIn.size();
                        }
                        for (const PreviewLine& line : now.lines) ok &= !storedWord(line.value);
                        restoreSetting(*s);
                        ok &= samePreview(list.preview(section), plain);
                        ++(changed ? tried : skipped);
                        if (ok) continue;
                        wrong += (wrong.empty() ? "" : ", ") + s->key;
                        printf("  %s: %s\n", s->key.c_str(), i < now.lines.size() ? now.lines[i].value.c_str() : "no line");
                    }
                }
                const std::string counted = std::to_string(tried) + " settings changed one by one and put back" +
                                            (skipped ? " (" + std::to_string(skipped) + " take no other value here)" : "");
                expect(wrong.empty(), (at + (wrong.empty() ? counted : "wrong for " + wrong)).c_str());
            }
            opt::opened(false);
            resetSearchTestMenu();
        });
    }
}

// The sections whose lines are no categories, and the values of a category with more than one setting changed.
void checkPreviewLists() {
    withStatesPage(0, [](StatesPage& page) {
        using namespace menu;
        const KeepSettings keep{"ui_language", "present_shader_dir"};
        const int language = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
        l10nSetLanguage(0); // English
        settingsUnset("present_shader_dir"); // (a changed setting, as main() has it)
        // How many changed, then the lines: name=value, a * for purple.
        auto shows = [](int section, const std::string& wanted) {
            const SectionPreview& shown = sectionPreview(section);
            std::string all = std::to_string(shown.changed);
            for (const PreviewLine& line : shown.lines) all += "|" + line.name + "=" + line.value + (line.changed ? "*" : "");
            if (all != wanted) printf("  %s\n", all.c_str());
            return all == wanted;
        };
        const SectionList list{page};
        // The newest state in slot 1, none in slot 3.
        std::error_code error;
        std::filesystem::copy_file(stateFile(3), stateFile(1), std::filesystem::copy_options::overwrite_existing, error);
        SDL_RemovePath(stateFile(3).c_str());
        list.open();
        for (int i = 0; i < STATE_SLOTS; ++i) list.draw(); // (a slot a frame at the slowest)
        expect(!error && shows(STATES, "0|Slot 1=Made-up state 3|Slot 2=Made-up state 2"),
               "Save states lists the filled slots, the newest first");
        for (int slot = 1; slot <= 2; ++slot) SDL_RemovePath(stateFile(slot).c_str());
        list.open();
        for (int i = 0; i < STATE_SLOTS; ++i) list.draw();
        std::string empty = "0";
        for (int slot = 1; slot <= STATE_SLOTS; ++slot) empty += "|Slot " + std::to_string(slot) + "=Empty";
        expect(shows(STATES, empty), "Save states with no state lists every slot, empty");
        list.down();
        expect(shows(CARDS, "0|Slot 1=No card in this slot|Slot 2=No card in this slot"), "Memory cards lists its two slots");

        // The mock-up's settings.
        list.down();
        const int before = sectionPreview(SEARCH).changed; // (the checks' own settings)
        opt::findSpec("aspect")->setText("16:9");
        opt::findSpec("upscale")->set(0, 5);
        list.draw();
        const std::string others = "|Textures and art=Original|Shaders=Off|Movies=Same as the filter|TV colour=Off|Advanced=Defaults";
        expect(shows(DISPLAY, "2|Picture=16:9 wide*|HDR=Off|Quality=5x*" + others), "Display with its shape and sharpness changed");
        const std::string all = std::to_string(before + 2), active = opt::activePreset() ? opt::activePreset() : "Custom";
        expect(shows(SEARCH, all) && shows(PRESETS, all + "|Active=" + active),
               "Search and Presets count the whole menu's");
        opt::findSpec("scene_msaa")->set(0, 1);
        opt::findSpec("texture_anisotropy")->set(0, 1);
        list.draw();
        expect(shows(DISPLAY, "4|Picture=16:9 wide*|HDR=Off|Quality=5x*" + others), "the main setting's value stands before the others'");
        restoreSetting(*opt::findSpec("upscale"));
        list.draw();
        expect(shows(DISPLAY, "3|Picture=16:9 wide*|HDR=Off|Quality=2 changed*" + others), "the others are counted once it is at its default");
        for (const char* key : {"aspect", "scene_msaa", "texture_anisotropy"}) restoreSetting(*opt::findSpec(key));
        list.draw();
        expect(sectionPreview(DISPLAY).changed == 0 && shows(EXTRAS, "0"), "nothing is counted once each is");
        l10nSetLanguage(language);
    });
}

// System > This menu > Preview pane, chosen as a player does. Off: nothing is at the right of the list, no page and no save
// slot is read for it, and H still opens the full page of the entry under the cursor. On: the pane again, at once.
void checkPreviewSetting() {
    withStatesPage(0, [](StatesPage& page) {
        using namespace menu;
        const KeepSettings keep{"menu_preview"};
        settingsUnset("menu_preview");
        const SectionList list{page};
        const opt::Spec& pane = *opt::findSpec("menu_preview");
        const int system = (int)(std::find(std::begin(listSections), std::end(listSections), SYSTEM) - listSections);
        auto choose = [&](bool on) {
            showSetupSection(SYSTEM);
            opt::openCategory(SYSTEM, "This menu");
            for (int i = 0; i < 4; ++i) list.draw();
            for (int i = 0; i < 20 && !list.says(tr(pane.about[0])); ++i) list.down();
            list.confirm();
            list.draw();
            on ? list.down() : list.up();
            list.confirm();
            for (int i = 0; i < 2; ++i) list.escape(); // the category, the page
        };
        list.open();
        const Drawn shown = SectionList::drawn();
        expect(menuPreview() && shown.boxes.size() == 2, "the pane shows until Preview pane is Off");
        if (shown.boxes.size() != 2) return;
        const float left = shown.boxes[0].at.Min.x, bottom = shown.boxes[1].at.Max.y;
        const int before = list.preview(SYSTEM).changed; // (Menu opens, which this check sets)

        choose(false);
        expect(!menuPreview() && SectionList::entry() == system && SectionList::drawn().boxes.empty(),
               "Off: the pane is gone when the list is back");
        const SectionPreview counted = list.preview(SYSTEM);
        const auto line = std::find_if(counted.lines.begin(), counted.lines.end(),
                                       [](const PreviewLine& l) { return l.name == tr("This menu"); });
        char oneMore[64];
        snprintf(oneMore, sizeof oneMore, tr("%d changed"), before + 1);
        expect(counted.changed == before + 1 && line != counted.lines.end() && line->changed && line->value == oneMore,
               "Off counts as a changed setting of System");

        opt::previewed.assign(1, {});
        opt::previewed[0].name = "none read"; // (a page read for the pane replaces it)
        list.open();
        bool alone = true, order = true;
        for (int i = 0; i < listEntries; ++i, list.down()) {
            for (int n = 0; n < 40; ++n) list.draw();
            order &= SectionList::entry() == i;
            for (const ImDrawVert& v : SectionList::screen()->DrawList->VtxBuffer) alone &= v.pos.x < left || v.pos.y > bottom;
        }
        expect(alone && order, "Off: only the list is drawn, on every entry");
        expect(opt::previewed.size() == 1 && opt::previewed[0].name == "none read", "Off: no page is read");
        auto opens = [&](int entry, const char* wanted) {
            while (SectionList::entry() != entry) list.down();
            list.help();
            const bool said = SectionList::page().rfind(wanted, 0) == 0;
            list.escape();
            list.draw();
            return said && SectionList::page().empty() && SectionList::entry() == entry;
        };
        expect(opens(2, "Display|The picture: shape, sharpness, screen shaders, TV colours, HDR, redrawn art and movies.|\n|Picture=") &&
                   opens(listEntries - 1, "Quit|Leave the game. Asks first."),
               "Off: H opens the full page of a section, with its categories, and of a command");

        list.open();
        for (int i = 0; i < 2 * STATE_SLOTS; ++i) list.draw();
        SDL_RemovePath(stateFile(1).c_str());
        settingsSetInt("menu_preview", 1);
        for (int i = 0; i < STATE_SLOTS; ++i) list.draw();
        expect(sectionPreview(STATES).lines.size() == 2, "Off: no save slot is read (one deleted meanwhile is not listed)");
        SDL_RemovePath(stateFile(2).c_str());
        for (int i = 0; i < 40; ++i) list.draw();
        expect(sectionPreview(STATES).lines.size() == 2, "On: the save slots are read once");
        settingsSetInt("menu_preview", 0);
        choose(true);
        expect(menuPreview() && SectionList::entry() == system && SectionList::drawn().boxes.size() == 2,
               "On: the pane is there when the list is back");

        bool named = false;
        for (const opt::Preset& preset : opt::presets()) {
            for (const auto& value : preset.values) named |= strcmp(value.key, "menu_preview") == 0;
        }
        expect(!named && pane.mine && pane.resetAll, "no built-in preset sets it; My setup keeps it and Reset all resets it");
    });
}

// On a page a changed setting's value is purple, its name is not; on the cursor's row both are. A greyed value stays grey,
// and an opened list has only its cursor's entry in purple.
void checkPurpleValues() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "menu_dark"};
    settingsSetInt("menu_reopen", 0);
    settingsSetInt("menu_dark", 0);
    pageRows("advanced"); // (opt::entries: the rows of each page, in their order)
    withMenuWindow([](SDL_Window* window) {
        const SectionList list{{window, {}}};
        list.open();
        // A row's letters in white (n: its name's, v: its value's) and in purple (N, V). The category open has a line for
        // each of its rows.
        auto row = [](const char* category, const char* key) {
            const ImGuiWindow* pane = GImGui->NavWindow;
            std::vector<Drawn::Letter> letters;
            for (const auto& letter : Drawn(*pane->DrawList).letters) {
                if (letter.at.Min.y > pane->Pos.y) letters.push_back(letter); // (not the pane's header)
            }
            const auto lines = Drawn::lines(letters);
            size_t rows = 0, place = 0;
            for (const opt::Entry& e : opt::entries) {
                if (e.group != category || e.section != opt::pg.section) continue;
                if (e.keys == key) place = rows;
                ++rows;
            }
            if (place >= lines.size()) return "lines: " + std::to_string(lines.size()) + ", rows: " + std::to_string(rows);
            std::set<char> seen;
            for (const auto& letter : lines[place]) {
                const bool value = letter.at.GetCenter().x > pane->InnerRect.GetCenter().x;
                seen.insert(letter.purple ? (value ? 'V' : 'N') : value ? 'v' : 'n');
            }
            return std::string(seen.begin(), seen.end());
        };
        auto openCategory = [&](int section, const char* category) {
            showSetupSection(section);
            opt::openCategory(section, category);
            for (int i = 0; i < 4; ++i) list.draw();
        };
        // The row as it is (or, changed, as it becomes).
        auto check = [&](const char* category, const char* key, bool change, const char* wanted, const char* what) {
            if (change) expect(changeSetting(*opt::findSpec(key)), "change the setting");
            for (int i = 0; i < 2; ++i) list.draw();
            const std::string seen = row(category, key);
            if (seen != wanted) printf("  %s: %s\n", key, seen.c_str());
            expect(seen == wanted, what);
        };
        openCategory(DISPLAY, "Quality");
        check("Quality", "upscale", false, "NV", "the cursor's drop-down is purple");
        check("Quality", "texture_anisotropy", false, "nv", "another one is white");
        check("Quality", "texture_anisotropy", true, "Vn", "a changed drop-down's value is purple, its name white");
        for (int i = 0; i < 20 && row("Quality", "texture_anisotropy") != "NV"; ++i) {
            list.down();
            for (int n = 0; n < 2; ++n) list.draw(); // (the name's colour follows a frame later)
        }
        check("Quality", "texture_anisotropy", false, "NV", "both are purple under the cursor");
        list.confirm();
        for (int i = 0; i < 4; ++i) list.draw();
        expect(!GImGui->OpenPopupStack.empty(), "Enter opens the drop-down");
        if (!GImGui->OpenPopupStack.empty()) {
            std::string entries; // a letter for each: p purple, w white, m both
            for (const auto& line : Drawn::lines(Drawn(*GImGui->OpenPopupStack.back().Window->DrawList).letters)) {
                const size_t purple = std::count_if(line.begin(), line.end(), [](const auto& letter) { return letter.purple; });
                entries += purple == 0 ? 'w' : purple == line.size() ? 'p' : 'm';
            }
            if (entries != "wpww") printf("  entries: %s\n", entries.c_str());
            expect(entries == "wpww", "an opened list has one entry in purple, the cursor's");
        }
        list.escape();
        restoreSetting(*opt::findSpec("texture_anisotropy"));

        openCategory(CAMERA, "Camera stick");
        check("Camera stick", "camera_turn_speed", false, "nv", "a slider off the cursor is white");
        check("Camera stick", "camera_turn_speed", true, "Vn", "a changed slider's number is purple, its name white");
        restoreSetting(*opt::findSpec("camera_turn_speed"));

        openCategory(DISPLAY, "Advanced");
        check("Advanced", "upscale_gpu_ms", false, "n", "a greyed row's number is grey");
        check("Advanced", "upscale_gpu_ms", true, "n", "changed, it stays grey");
        opt::findSpec("upscale")->set(0, HIRES_UPSCALE_AUTO); // (the row works with that resolution)
        check("Advanced", "upscale_gpu_ms", false, "Vn", "it is purple once the row is not greyed");
        for (const char* key : {"upscale", "upscale_gpu_ms"}) restoreSetting(*opt::findSpec(key));
        opt::opened(false);
        resetSearchTestMenu();
    });
}

// ---- the full page of the help (xg-8ps9k) --------------------------------------------------------

// What is wrong with the full page as it shows for this row, whose settings are at their defaults ("": nothing).
std::string helpFault(const menu::opt::Entry& row) {
    using namespace menu;
    const HelpPage* page = searchTestHelpPage();
    if (!page) return "no page";
    const bool option = row.label == "Preset" || (row.section != PRESETS && row.label != "Licences"); // (else what the help box says)
    if (page->name != (option ? tr(row.label.c_str()) : "")) return "the page of \"" + page->name + "\"";
    if (page->page != tr(opt::categoryPage(row.section) ? row.group.c_str() : sectionNames[row.section])) return "on \"" + page->page + "\"";
    if (page->changed) return "changed";
    const std::string choices = tr("Choices: %s"), before = choices.substr(0, choices.find("%s"));
    bool told = false;
    for (const PreviewLine& line : page->lines) {
        const bool list = line.name.rfind(before, 0) == 0;
        if (storedWord(line.value)) return "the word \"" + line.value + "\"";
        told |= line.value.empty() && !line.indent && !list && line.name != "\n" && !line.name.empty();
        for (size_t from = before.size(), to = 0; list && to != std::string::npos; from = to + 2) {
            to = line.name.find(", ", from);
            const std::string choice = line.name.substr(from, to == std::string::npos ? to : to - from);
            if (choice.empty() || storedWord(choice)) return "the choice \"" + choice + "\"";
        }
    }
    if (!told) return "no description";
    if (page->lines[0].name == tr(NC_("value", "Now")) &&
        (page->lines[0].changed || page->lines[1].name != tr("Default") || page->lines[0].value != page->lines[1].value))
        return page->lines[0].value + " now, " + page->lines[1].value + " by default";
    return "";
}

// H on every row of every page opens its full page: its name in the title, what there is to say of it, no word that only
// settings.ini has. Closed, the cursor and the page's scrolling are as they were. With a setting changed the page says so, and
// Delete puts it back, there and on the page itself: all as before; again, it refuses. (A greyed row takes no cursor, only the
// mouse.) The same for every category: a line for each of its rows.
void checkHelpRows() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_mouse", "present_shader_dir"};
    for (const opt::Spec& s : opt::table()) restoreSetting(s); // (as the checks before this one left them)
    for (const char* mode : {"advanced", "simple"}) {
        const std::vector<opt::Entry> rows = pageRows(mode);
        withMenuWindow([&](SDL_Window* window) {
            const SectionList list{{window, {}}};
            const ImGuiContext& g = *GImGui;
            list.open();
            std::string wrong, longest;
            int keyboard = 0, mouse = 0, changed = 0;
            for (const opt::Entry& row : rows) {
                jumpToRow(row, [&] { list.draw(); });
                if (ImGui::IsAnyItemActive()) list.escape(); // (a slider or a text it went to is being typed in)
                ImGuiWindow* pane = g.NavWindow;
                float still = pane->Scroll.y;
                for (int n = 0; n < 4; n = pane->Scroll.y == still ? n + 1 : 0) { // (it scrolls there; its last pixels take a few frames each)
                    still = pane->Scroll.y;
                    list.draw();
                }
                const ImGuiID cursor = g.NavId;
                const float scroll = pane->Scroll.y;
                auto back = [&] { return !searchTestHelpPage() && list.draw() == row.section && g.NavWindow == pane && g.NavId == cursor; };
                list.help();
                std::string fault = helpFault(row);
                const std::string plain = SectionList::page();
                list.help();
                if (fault.rfind("the page of", 0) == 0) {
                    const ImRect& page = pane->InnerRect;
                    settingsSetInt("menu_mouse", 1);
                    list.click(ImVec2(page.Min.x + 1, page.Max.y - 1));
                    for (float y = page.Min.y + 2; y < page.Max.y && !fault.empty(); y += skin::rowHeight() / 2) {
                        list.mouse(SDL_EVENT_MOUSE_MOTION, ImVec2(page.Min.x + 40, y));
                        list.help();
                        fault = helpFault(row);
                        list.help();
                    }
                    settingsUnset("menu_mouse");
                    mouse += fault.empty();
                } else if (fault.empty()) {
                    if (plain.size() > longest.size()) longest = plain;
                    if (!back() || pane->Scroll.y != scroll) fault = "the cursor or the page moved";
                    keyboard += fault.empty();
                    const opt::Spec* setting = nullptr;
                    for (const opt::Spec* s : opt::specsOf(row.keys.c_str())) {
                        if (!setting && s->tracked && s->key != "menu_mode") setting = s;
                    }
                    for (bool full : {true, false}) {
                        if (!fault.empty() || !setting || !changeSetting(*setting)) break;
                        list.draw();
                        list.draw();
                        if (!full && !opt::cursorRowChanged()) fault = "not changed on its page";
                        if (full) {
                            list.help();
                            const HelpPage* page = searchTestHelpPage();
                            const bool now = page && page->changed && page->name == tr(row.label.c_str());
                            if (!now) fault = "not changed";
                            else if (page->lines[0].name == tr(NC_("value", "Now")) && (!page->lines[0].changed || SectionList::page() == plain))
                                fault = "its value is not in purple";
                        }
                        const unsigned sounds = sfx::plays();
                        list.reset();
                        const unsigned saved = settingsRevision();
                        if (setting->isChanged() || sfx::plays() != sounds + 1) fault = "not put back";
                        list.reset();
                        if (settingsRevision() != saved || sfx::plays() != sounds + 2) fault = "put back twice";
                        if (full && SectionList::page() != plain) fault = "not as it was: " + SectionList::page();
                        if (full) list.help();
                        if (!back()) fault = "the cursor moved";
                        changed += full && fault.empty();
                    }
                    if (setting) restoreSetting(*setting);
                }
                if (fault.empty()) continue;
                wrong += (wrong.empty() ? "" : ", ") + row.label;
                printf("  %s > %s > %s: %s\n", sectionNames[row.section], row.group.c_str(), row.label.c_str(), fault.c_str());
            }
            printf("  the longest, %zu letters: %s\n", longest.size(), longest.substr(0, longest.find('|')).c_str());
            const std::string all = std::to_string(keyboard) + " by key, " + std::to_string(mouse) + " greyed ones by mouse, " +
                                    std::to_string(changed) + " changed and put back";
            expect(wrong.empty() && keyboard + mouse == (int)rows.size(),
                   (std::string(mode) + ": the full page of every row, " + (wrong.empty() ? all : "wrong for " + wrong)).c_str());

            int categories = 0;
            wrong.clear();
            for (int section : listSections) {
                if (!opt::categoryPage(section)) continue;
                list.open();
                list.openPage(section);
                std::vector<std::string> shown;
                for (const auto& c : opt::lastCategories[section]) {
                    if (c.rows > 0) shown.push_back(c.id);
                }
                for (size_t i = 0; i < shown.size(); ++i, ++categories) {
                    const ImGuiID cursor = g.NavId;
                    list.help();
                    // (The Search has not all of them: diagnostics.cpp's, a drop-down of several settings' values.)
                    std::vector<std::string> wanted;
                    for (const opt::Entry& row : rows) {
                        if (row.section == section && row.group == shown[i]) wanted.push_back(tr(row.label.c_str()));
                    }
                    const HelpPage* page = searchTestHelpPage();
                    std::string got = SectionList::page();
                    bool ok = opt::focusedCategory[section] == shown[i] && page && page->page == tr(sectionNames[section]) &&
                              page->name == tr(shown[i].c_str()) && !page->lines.empty() && !page->lines[0].name.empty();
                    size_t found = 0;
                    for (size_t n = 0; page && n < page->lines.size(); ++n) {
                        found += found < wanted.size() && page->lines[n].name == wanted[found];
                        ok &= !storedWord(page->lines[n].value) && !page->lines[n].changed;
                    }
                    if (found < wanted.size()) got += ", without " + wanted[found];
                    const unsigned saved = settingsRevision();
                    list.reset(); // (nothing there to put back)
                    ok &= found == wanted.size() && searchTestHelpPage() && settingsRevision() == saved;
                    list.help();
                    ok &= !searchTestHelpPage() && list.draw() == section && !opt::inSubmenu(section) && g.NavId == cursor;
                    if (!ok) {
                        wrong += (wrong.empty() ? "" : ", ") + shown[i];
                        printf("  %s\n", got.c_str());
                    }
                    if (i % 2 == 0) {
                        list.key(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
                    } else {
                        list.key(SDL_SCANCODE_LEFT, SDLK_LEFT);
                        list.down();
                    }
                }
            }
            expect(wrong.empty() && categories > 20, (std::string(mode) + ": the full page of " + std::to_string(categories) + " categories" +
                                                      (wrong.empty() ? "" : ", wrong for " + wrong)).c_str());
            opt::opened(false);
            resetSearchTestMenu();
        });
    }
}

// The full page of each entry of the list: its name, its sentence as in the help box, and the lines beside a section.
void checkHelpEntries() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "menu_preview", "ui_language", "present_shader_dir"};
    for (const opt::Spec& s : opt::table()) restoreSetting(s); // (as the checks before this one left them)
    const int language = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
    l10nSetLanguage(0); // English
    settingsSet("menu_mode", "advanced");
    settingsSetInt("menu_reopen", 0);
    withMenuWindow([](SDL_Window* window) {
        const char* const names[listEntries] = {"Save states", "Memory cards", "Display",  "Effects", "Audio",  "Controls", "Camera",
                                                "Hotkeys",     "Gameplay",     "Battles",  "Language", "Packs", "System",   "Extras",
                                                "Search",      "Presets",      "Back",     "Reset",    "Quit"};
        const SectionList list{{window, {}}};
        opt::findSpec("aspect")->setText("16:9");
        std::string shown[listEntries];
        for (int pane : {1, 0}) {
            settingsSetInt("menu_preview", pane);
            list.open();
            for (int i = 0; i < STATE_SLOTS; ++i) list.draw(); // (a slot a frame at the slowest)
            std::string wrong;
            for (int i = 0; i < listEntries; ++i, list.down()) {
                list.help();
                const HelpPage* page = searchTestHelpPage();
                bool ok = page && page->page == names[i] && page->name.empty() && !page->changed && !page->lines.empty();
                const std::string sentence = ok ? page->lines[0].name : "";
                if (ok && pane) {
                    shown[i] = SectionList::page();
                    std::string beside = std::string(names[i]) + "|" + sentence;
                    if (i < SECTION_COUNT && !sectionPreview(listSections[i]).lines.empty()) {
                        beside += "|\n";
                        for (const PreviewLine& line : sectionPreview(listSections[i]).lines)
                            beside += "|" + line.name + (line.value.empty() ? "" : "=" + line.value) + (line.changed ? "*" : "");
                    }
                    ok = shown[i] == beside;
                }
                ok &= SectionList::page() == shown[i] || (!pane && listSections[i] == SYSTEM); // (Preview pane is one of its settings)
                size_t purple = 0;
                for (const auto& letter : Drawn(*SectionList::helpText()->DrawList).letters) purple += letter.purple;
                if (i == 2) ok &= purple == strlen("1changed") + strlen("16:9wide");
                list.help();
                list.draw();
                ok &= !searchTestHelpPage() && SectionList::entry() == i && (!pane || (!sentence.empty() && list.says(sentence.c_str())));
                if (!ok) wrong += (wrong.empty() ? "" : ", ") + std::string(names[i]) + " (" + shown[i] + ")";
            }
            expect(wrong.empty(), (std::string("the full page of every entry of the list, the pane ") + (pane ? "on" : "off") +
                                   (wrong.empty() ? "" : ", wrong for " + wrong)).c_str());
        }
        restoreSetting(*opt::findSpec("aspect"));
        opt::opened(false);
        resetSearchTestMenu();
    });
    l10nSetLanguage(language);
}

// F1's list and pages with the keys and a gamepad's buttons, held as long as a check likes.
struct HelpKeys : SectionList {
    SDL_Joystick* joystick;

    struct Press {
        const char* name;
        int input;        // a key's scancode
        bool pad = false; // or a gamepad's button
    };
    void hold(const Press& p, bool down) const {
        const SDL_Scancode code = (SDL_Scancode)p.input;
        if (!p.pad) return press(code, SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false), down);
        SDL_SetJoystickVirtualButton(joystick, p.input, down);
        SDL_UpdateJoysticks();
        draw();
    }
    // Pressed, held for 40 frames and let go.
    void tap(const Press& p) const {
        hold(p, true);
        for (int i = 0; i < 40; ++i) draw();
        hold(p, false);
        draw();
    }
    // All that a key without a job here leaves as it is.
    auto state() const {
        const int section = draw();
        const ImGuiContext& g = *GImGui;
        return std::make_tuple(section, menu::opt::inSubmenu(section), entry(), g.NavWindow, g.NavId, g.NavCursorVisible, g.NavWindow ? g.NavWindow->Scroll.y : 0.0f,
                               g.OpenPopupStack.Size, page(), page().empty() ? 0.0f : helpText()->Scroll.y, settingsRevision(),
                               menu::searchTestClosing());
    }
};
constexpr HelpKeys::Press helpKey{"H", SDL_SCANCODE_H}, selectButton{"Select", SDL_GAMEPAD_BUTTON_BACK, true},
    startButton{"Start", SDL_GAMEPAD_BUTTON_START, true}, deleteKey{"Delete", SDL_SCANCODE_DELETE};

// Select and H open the full page and close it, as Back and confirm do; so does the mouse. Held, each does no more than that, and
// the menu is as it was. Start and Delete put an option back to its default, there and on its page; on the list Start leaves.
// Whatever else the menu has a key for does nothing there, and Triangle, Square, Right Shift and Backspace do nothing anywhere.
void checkHelpKeys() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "menu_mouse", "menu_scale", "menu_font_scale", "upscale", "camera_turn_speed"};
    settingsSet("menu_mode", "advanced");
    settingsSetInt("menu_mouse", 1);
    withMenuGamepad("F1 help probe", [](SDL_Window* window, SDL_Joystick* joystick) {
        const HelpKeys list{{{window, {}}}, joystick};
        const ImGuiContext& g = *GImGui;
        using Press = HelpKeys::Press;
        const Press closing[] = {helpKey, selectButton, {"Escape", SDL_SCANCODE_ESCAPE}, {"Enter", SDL_SCANCODE_RETURN},
                                 {"the keypad's Enter", SDL_SCANCODE_KP_ENTER}, {"Space", SDL_SCANCODE_SPACE},
                                 {"Cross", SDL_GAMEPAD_BUTTON_SOUTH, true}, {"Circle", SDL_GAMEPAD_BUTTON_EAST, true},
                                 {"Cross's key", SDL_SCANCODE_X}, {"Circle's key", SDL_SCANCODE_C}};
        const std::vector<Press> idle = {{"Triangle", SDL_GAMEPAD_BUTTON_NORTH, true}, {"Square", SDL_GAMEPAD_BUTTON_WEST, true},
                                         {"Triangle's key", SDL_SCANCODE_S}, {"Square's key", SDL_SCANCODE_Z},
                                         {"Right Shift", SDL_SCANCODE_RSHIFT}, {"Backspace", SDL_SCANCODE_BACKSPACE}};
        std::vector<Press> idleThere = {{"L1", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true}, {"R1", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, true},
                                        {"L1's key", SDL_SCANCODE_Q}, {"R1's key", SDL_SCANCODE_E}, {"L2's key", SDL_SCANCODE_1},
                                        {"R2's key", SDL_SCANCODE_3}, {"Left", SDL_SCANCODE_LEFT}, {"Right", SDL_SCANCODE_RIGHT},
                                        {"the D-pad's Left", SDL_GAMEPAD_BUTTON_DPAD_LEFT, true},
                                        {"the D-pad's Right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT, true}, {"Tab", SDL_SCANCODE_TAB}};
        idleThere.insert(idleThere.end(), idle.begin(), idle.end());
        const opt::Spec &resolution = *opt::findSpec("upscale"), &speed = *opt::findSpec("camera_turn_speed");
        auto row = [&](int section, const char* group, const char* label) {
            settingsSetInt("menu_reopen", 0);
            list.open();
            jumpToRow({section, "", group, label, "", ""}, [&] { list.draw(); });
        };
        auto option = [&] {
            resolution.set(0, 5);
            row(DISPLAY, "Quality", resolution.label);
        };
        const std::pair<const char*, std::function<void()>> places[] = {
            {"the list", [&] { list.open(); list.down(); list.down(); }},
            {"a page's categories", [&] { list.open(); list.openPage(DISPLAY); }},
            {"an option", option},
            {"a save slot", [&] { list.open(); list.openPage(STATES); }},
        };
        for (const auto& [name, go] : places) {
            go();
            for (int i = 0; i < 10; ++i) list.draw();
            const auto before = list.state();
            std::string wrong;
            auto still = [&](const auto& as, const Press& p, const char* where) {
                if (list.state() != as) wrong += std::string(wrong.empty() ? "" : ", ") + p.name + where;
            };
            for (const Press& p : idle) list.tap(p), still(before, p, "");
            for (int i = 0; i < IM_COUNTOF(closing); ++i) {
                const unsigned sounds = sfx::plays();
                list.tap(i % 2 ? selectButton : helpKey);
                const auto open = list.state();
                if (SectionList::page().empty()) wrong += " (not opened)";
                for (const Press& p : idleThere) {
                    if (i == 0) list.tap(p), still(open, p, " on the full page");
                }
                if (i == 0) {
                    list.StatesPage::tap(SDL_SCANCODE_F, SDLK_F, SDL_KMOD_LCTRL);
                    still(open, {"Ctrl+F", 0}, " on the full page");
                }
                list.tap(closing[i]);
                still(before, closing[i], " to close it");
                if (sfx::plays() != sounds + 2) wrong += " (" + std::to_string(sfx::plays() - sounds) + " sounds)";
            }
            expect(wrong.empty(), (std::string("on ") + name + " each key of the full page does its one job" +
                                   (wrong.empty() ? "" : ", but not " + wrong)).c_str());
        }

        // The mouse: the help box and the legend's help open it, "< Back", the legend's back and the right button close it.
        for (int n = 0; n < 3; ++n) {
            places[n].second();
            const ImGuiID cursor = g.NavId;
            const int entry = SectionList::entry(), section = list.draw();
            bool ok = true;
            for (int i = 0; i < 3; ++i) {
                const Drawn shown = SectionList::drawn();
                list.click((i == 1 ? shown.letters.back().at : shown.boxes.back().at).GetCenter());
                list.draw();
                const HelpPage* page = searchTestHelpPage();
                ok &= page && (n != 2 || page->name == tr(resolution.label));
                if (!page) break;
                const ImRect back = i == 0 ? Drawn(*SectionList::helpText()->DrawList).back.front() :
                                             Drawn(*SectionList::helpScreen()->DrawList).letters.front().at;
                list.click(i == 2 ? ImVec2(300, 300) : back.GetCenter(), i == 2 ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT);
                for (int k = 0; k < 3; ++k) list.draw();
                ok &= !searchTestHelpPage() && list.draw() == section && SectionList::entry() == entry && g.NavId == cursor;
            }
            expect(ok, (std::string("on ") + places[n].first + " the mouse opens it and closes it").c_str());
        }

        // It scrolls, and each time from its top.
        settingsSetInt("menu_scale", 150);
        settingsSetInt("menu_font_scale", 150);
        row(DISPLAY, "Textures and art", opt::findSpec("texture_style_3d")->label);
        list.help();
        list.draw();
        const float pitch = skin::rowHeight();
        auto at = [&] { // the line at the top
            list.draw();
            return (int)lroundf(SectionList::helpText()->Scroll.y / pitch);
        };
        const int most = (int)lroundf(SectionList::helpText()->ScrollMax.y / pitch);
        std::string lines = std::to_string(most) + " more lines:";
        auto note = [&] { lines += " " + std::to_string(at()); return at(); };
        list.down();
        bool ok = most > 2 && note() == 1;
        list.tap({"Down", SDL_GAMEPAD_BUTTON_DPAD_DOWN, true});
        ok &= note() > 2;
        list.key(SDL_SCANCODE_PAGEUP, SDLK_PAGEUP);
        ok &= note() == 0;
        list.key(SDL_SCANCODE_PAGEDOWN, SDLK_PAGEDOWN);
        const int leaf = note();
        list.up();
        ok &= leaf > 2 && note() == leaf - 1;
        for (int i = 0; i < 2; ++i) list.help();
        ok &= note() == 0;
        const MenuTouch finger{window, "a finger on the full page - "};
        const ImVec2 from = SectionList::helpText()->Rect().GetCenter(), to(from.x, from.y - 3 * pitch), by(0, to.y - from.y);
        finger.pushMotion(from);
        finger.pushTouch(SDL_EVENT_FINGER_DOWN, 1, from);
        list.draw();
        finger.pushMotion(to, by);
        finger.pushTouch(SDL_EVENT_FINGER_MOTION, 1, to, by);
        list.draw();
        finger.pushTouch(SDL_EVENT_FINGER_UP, 1, to);
        ok &= note() > 0;
        expect(ok, ("Up, Down, Page Up, Page Down and a finger scroll it, and it opens at its top (" + lines + ")").c_str());
        list.help();
        for (const char* key : {"menu_scale", "menu_font_scale"}) settingsUnset(key);

        // F1, Guide and both sticks close the menu from there; it opens again without it, where it was.
        for (int reopen : {0, 1}) {
            for (int with = 0; with < 3; ++with) {
                option();
                settingsSetInt("menu_reopen", reopen);
                const ImGuiID cursor = g.NavId;
                auto toggle = [&] {
                    const Press sticks[] = {{"L3", SDL_GAMEPAD_BUTTON_LEFT_STICK, true}, {"R3", SDL_GAMEPAD_BUTTON_RIGHT_STICK, true}};
                    for (bool down : {true, false}) {
                        if (with == 0) list.hold({"F1", SDL_SCANCODE_F1}, down);
                        if (with == 1) pushGamepadButton(SDL_GetJoystickID(joystick), SDL_GAMEPAD_BUTTON_GUIDE, down); // (SDL delays its release)
                        for (const Press& p : sticks) {
                            if (with == 2) list.hold(p, down);
                        }
                        list.draw();
                    }
                };
                list.help();
                const bool open = searchTestHelpPage() != nullptr;
                toggle();
                const bool closed = list.draw() == -1 && !uiIsOpen();
                toggle();
                const int section = list.draw();
                expect(open && closed && uiIsOpen() && !searchTestHelpPage() &&
                           (reopen ? section == DISPLAY && opt::inCategory(DISPLAY) && g.NavId == cursor : section == STATES),
                       (std::string(with == 0 ? "F1" : with == 1 ? "Guide" : "L3+R3") +
                        " closes the menu from the full page, and opens it without" + (reopen ? " where it was" : "")).c_str());
            }
        }

        // A button already held when the menu opens is no press.
        settingsSetInt("menu_reopen", 0);
        for (const Press& p : {selectButton, startButton}) {
            resetSearchTestMenu();
            list.hold(p, true);
            list.key(SDL_SCANCODE_F1, SDLK_F1);
            const auto before = list.state();
            for (int i = 0; i < 40; ++i) list.draw();
            list.hold(p, false);
            const bool quiet = list.state() == before && SectionList::entry() == 0 && SectionList::page().empty();
            list.hold(p, true);
            const bool pressed = p.input == selectButton.input ? searchTestHelpPage() != nullptr : searchTestClosing();
            expect(quiet && pressed, (std::string(p.name) + " held when the menu opens does nothing until it is pressed again").c_str());
            list.hold(p, false);
        }

        // Start and Delete, on the page and on its full page.
        for (const Press& p : {startButton, deleteKey}) {
            for (bool full : {false, true}) {
                option();
                if (full) list.help();
                const ImGuiID cursor = g.NavId;
                const unsigned sounds = sfx::plays();
                list.tap(p);
                const bool put = !resolution.isChanged() && sfx::plays() == sounds + 1;
                const auto after = list.state();
                list.tap(p);
                expect(put && list.state() == after && sfx::plays() == sounds + 2 && g.NavId == cursor &&
                           (searchTestHelpPage() != nullptr) == full && opt::inCategory(DISPLAY),
                       (std::string(p.name) + " puts a changed option back to its default and stays, then refuses" +
                        (full ? ", on its full page" : "")).c_str());
            }
        }

        // Not while a list, a slider or a text has the keys.
        auto quiet = [&](const opt::Spec& setting, const char* what) {
            const int value = setting.value();
            bool ok = true;
            for (const Press& p : {selectButton, helpKey, startButton, deleteKey}) {
                list.tap(p);
                ok &= !searchTestHelpPage() && setting.value() == value && !searchTestClosing();
            }
            expect(ok, what);
        };
        option();
        list.confirm();
        list.draw();
        expect(!g.OpenPopupStack.empty(), "Enter opens the drop-down of Resolution");
        quiet(resolution, "an open drop-down keeps Select, H, Start and Delete");
        expect(!g.OpenPopupStack.empty(), "it stays open");
        list.escape();
        speed.set(0, speed.fallback() + 10);
        row(CAMERA, "Camera stick", speed.label);
        quiet(speed, "a slider being typed in keeps them");
        list.escape();
        for (bool down : {true, false}) list.hold({"Cross", SDL_GAMEPAD_BUTTON_SOUTH, true}, down); // (held longer it types)
        expect(ImGui::IsAnyItemActive() && !g.IO.WantTextInput, "Cross takes a slider");
        quiet(speed, "a slider being set keeps them");
        list.escape();
        activateSearchQuery(window);
        quiet(resolution, "the Search's text keeps them");
        list.escape();
        applySearchTextInput(window);
        opt::query[0] = '\0';

        list.open();
        list.tap(startButton);
        expect(!uiIsOpen(), "Start on the list leaves the menu");
        restoreSetting(resolution);
        restoreSetting(speed);
        opt::opened(false);
        resetSearchTestMenu();
    });
}

// Before a game: Start on the setup screen's list is that list's own Start (a blank disc is refused, on the page of the discs); in an
// open page and in the first start's wizard it does nothing; on the list of the Settings there it goes back. Select shows the full
// page in all of them, and closed, all is as it was.
void checkHelpSetup() {
    using namespace menu;
    const KeepSettings keep{"menu_mode"};
    withMenuGamepad("F1 setup probe", [](SDL_Window* window, SDL_Joystick* joystick) {
        const HelpKeys list{{{window, {}}}, joystick};
        auto open = [&](bool wizard) {
            opt::opened(false);
            searchTestOpenSetup(wizard);
            for (int i = 0; i < 4; ++i) list.draw();
        };
        // Select opens the page headed `title` and closes it.
        auto reads = [&](const std::string& title) {
            const auto before = list.state();
            list.tap(selectButton);
            const HelpPage* page = searchTestHelpPage();
            const bool said = page && page->page == title && !page->lines.empty() && !page->lines[0].name.empty();
            if (!said) printf("  %s\n", SectionList::page().c_str());
            list.tap(selectButton);
            return said && list.state() == before;
        };
        auto quiet = [&] {
            const auto before = list.state();
            list.tap(startButton);
            return list.state() == before;
        };
        settingsSet("menu_mode", "advanced");
        open(false);
        expect(SectionList::entry() == SETUP_SECTIONS + 1 && reads(""), "Select reads the setup screen's list");
        list.confirm();
        list.draw();
        const auto refused = list.state();
        expect(list.draw() == SETUP_DISCS && SectionList::entry() == -1 && !searchTestClosing(), "its Start refuses a blank disc on the page of the discs");
        expect(quiet() && reads(tr(setupSectionNames[SETUP_DISCS])), "there Start does nothing, and Select reads that page");
        open(false);
        list.down();
        list.tap(startButton);
        expect(std::get<0>(list.state()) == std::get<0>(refused) && SectionList::entry() == -1 && !searchTestClosing(),
               "the Start button on that list, from any entry, is the same");
        open(false);
        openPreGameSettings();
        list.draw();
        list.help();
        const bool shown = searchTestHelpPage() != nullptr;
        list.key(SDL_SCANCODE_F1, SDLK_F1);
        list.draw();
        expect(shown && !searchTestHelpPage() && SectionList::entry() == SETUP_SECTIONS && !searchTestClosing(),
               "F1 on the full page of the Settings there goes back to the setup screen");
        openPreGameSettings();
        list.draw();
        list.tap(startButton);
        expect(SectionList::entry() == SETUP_SECTIONS && !searchTestClosing(), "Start on their list goes back to it");
        for (bool choose : {true, false}) {
            if (choose) settingsUnset("menu_mode");
            else settingsSet("menu_mode", "advanced");
            open(true);
            expect(quiet() && reads(tr(choose ? "Settings mode" : wizardStepNames[0])),
                   choose ? "in the wizard Start does nothing, and Select reads the choice of the settings mode" :
                            "in the wizard Start does nothing, and Select reads its step");
        }
        opt::opened(false);
        resetSearchTestMenu();
    });
}

int main(int argc, char** argv) {
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_SETTINGS", "none", true);
    // Earlier menu frames can read and cache the input setting before the callback test.
    std::optional<std::string> previousStateButtonsEnv;
    if (const char* value = SDL_getenv("XG_STATE_BUTTONS")) previousStateButtonsEnv = value;
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_STATE_BUTTONS");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_ORIGINAL_BUG_FIXES");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_REWIND");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_SPEEDUP");
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_PACK_DIR", "none", true);
    // The save states' folder and key, this run's own: set before the first frame, as stateDir reads it once.
    const std::string scratch = currentFolder() + "ui-search-scratch-" + std::to_string(SDL_GetTicksNS());
    if (SDL_GetPathInfo(scratch.c_str(), nullptr) || !SDL_CreateDirectory(scratch.c_str()) ||
        SDL_setenv_unsafe("XG_STATE_DIR", scratch.c_str(), 1) != 0 ||
        SDL_setenv_unsafe("XG_STATE_KEY", (scratch + "/key").c_str(), 1) != 0) {
        expect(false, "give the save states a folder of their own");
        return 1;
    }
    // Run the team editor with synthetic entries before even the blank disc is inserted.
#ifdef XG_UI_SEARCH_SHADER_PROBE
    const bool movieOnly = argc == 2 && strcmp(argv[1], "--movie-shader") == 0;
    if (!movieOnly)
#endif
        checkTypedSliders();
    // F1 opens over a game, its disc in the drive: Memory cards and Save states have no rows without one.
    const std::string disc = scratch + "/blank.bin", sector(CD_RAW_SECTOR, '\0');
    expect(SDL_SaveFile(disc.c_str(), sector.data(), sector.size()) && cdInsertDisc(disc.c_str()),
           "put a blank disc in the drive");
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
    if (!movieOnly) {
        checkEscapeRepeatsAfterBind();
        checkHeldEscapeAfterBrowse();
        checkBrowseFromRelativeFolder();
        checkSingleSaveBrowse();
        checkFailedDialog();
        checkImageRowAnswers();
        checkCardPickByName();
        checkImportReplace();
        checkBrowseDotParts();
        checkHeldBackAfterReset();
        checkEnterRepeatsAfterBind();
        checkEnterReleaseDuringBind();
        checkBindingBoxes();
        checkBindingReset();
        checkBindingLayoutFollows();
        checkBindingResetsWithController();
        checkAltEnterRelease();
        checkGameplayMouseAfterMenu();
        checkTouchAfterExtras();
        checkTouchScroll();
        checkSliderClose();
        checkHiddenSliderArrows();
        checkArcWheel();
        checkScrollRange();
        checkPopupWheel();
        checkTouchAfterLifecycle();
        checkExtrasReopenKeys();
        checkHeldMenuArrow();
        checkHeldMenuKeyAfterBind();
        checkGuideKeepsGamepadCapture();
        checkStickChordTogglesMenu();
        checkStickChordCompletesGamepadCapture();
        checkDefaultGamepadCaptureFromSecondPort();
        checkControllerProfileCombo();
        checkCategoryStepping();
        checkCategorySectionShortcut();
        checkCategoryEscapeRestoresTile();
        checkCategoryHeaderBackRestoresTile();
        checkCategorySwitchResetsPane();
        checkSearchShortcuts();
        checkSearchFirstLetters();
        checkSearchHeldStart();
        checkSearchHeldR1();
        checkSearchHeadingReset();
        checkSearchReopen();
        checkSearch();
    }
    // Run after Search so the scripted settings and shader state cannot affect its probes.
    checkMovieShader();
    checkPresetLists();
    checkRecommendedUnloaded();
    checkSubtitlesOff();
    if (!movieOnly) {
        checkMenuReopen();
        checkStateDelete();
        checkOtherVersionsStates();
        checkStatesReopen();
        checkPreviewPlace();
        checkPreviewKeys();
        checkPreviewValues();
        checkPreviewLists();
        checkPreviewSetting();
        checkPurpleValues();
        checkHelpRows();
        checkHelpEntries();
        checkHelpKeys();
        checkHelpSetup();
    }
#else
    (void)argc;
    (void)argv;
    checkEscapeRepeatsAfterBind();
    checkHeldEscapeAfterBrowse();
    checkBrowseFromRelativeFolder();
    checkSingleSaveBrowse();
    checkFailedDialog();
    checkImageRowAnswers();
    checkCardPickByName();
    checkImportReplace();
    checkBrowseDotParts();
    checkHeldBackAfterReset();
    checkEnterRepeatsAfterBind();
    checkEnterReleaseDuringBind();
    checkBindingBoxes();
    checkBindingReset();
    checkBindingLayoutFollows();
    checkBindingResetsWithController();
    checkAltEnterRelease();
    checkGameplayMouseAfterMenu();
    checkTouchAfterExtras();
    checkTouchScroll();
    checkSliderClose();
    checkHiddenSliderArrows();
    checkArcWheel();
    checkScrollRange();
    checkPopupWheel();
    checkTouchAfterLifecycle();
    checkExtrasReopenKeys();
    checkHeldMenuArrow();
    checkHeldMenuKeyAfterBind();
    checkGuideKeepsGamepadCapture();
    checkStickChordTogglesMenu();
    checkStickChordCompletesGamepadCapture();
    checkDefaultGamepadCaptureFromSecondPort();
    checkCategoryStepping();
    checkCategorySectionShortcut();
    checkCategoryEscapeRestoresTile();
    checkCategoryHeaderBackRestoresTile();
    checkCategorySwitchResetsPane();
    checkSearchShortcuts();
    checkSearchFirstLetters();
    checkSearchHeldStart();
    checkSearchHeldR1();
    checkSearchHeadingReset();
    checkSearchReopen();
    checkSearch();
    checkMenuReopen();
    checkStateDelete();
    checkOtherVersionsStates();
    checkStatesReopen();
    checkPreviewPlace();
    checkPreviewKeys();
    checkPreviewValues();
    checkPreviewLists();
    checkPreviewSetting();
    checkPurpleValues();
    checkHelpRows();
    checkHelpEntries();
    checkHelpKeys();
    checkHelpSetup();
#endif

    ImGui::DestroyContext();
    // Swapped with an empty drive, the disc is closed: Windows removes no open file.
    std::vector<char> drive(drivePartSize());
    drivePartInit(drive.data(), nullptr);
    drivePartSwap(drive.data());
    drivePartFree(drive.data());
    std::error_code error;
    std::filesystem::remove_all(scratch, error);
    expect(!error && !SDL_GetPathInfo(scratch.c_str(), nullptr), "remove the save states' folder");
    if (previousStateButtonsEnv) {
        expect(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_STATE_BUTTONS",
                                          previousStateButtonsEnv->c_str(), true),
               "restore XG_STATE_BUTTONS");
    }
    return failures != 0;
}
