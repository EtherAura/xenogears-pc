// Exercise the production Search page without a GPU.
#include "../options.cpp"
#include "../all_effects.h"
#include "../arena_saves.h"
#include "../browse_path.h"
#include "../diagnostics.h"
#include "../legend_input.h"
#include "../motion.h"
#include "../place_names.h"
#include "../pointer.h"
#include "../secondtext_controls.h"
#include "../settings_paging.h"
#ifdef XG_UI_SEARCH_EXTRAS
#include "extras/bookmarks.h"
#include "extras/picker.h"
#include "extras/viewer.h"
#include "system/start.h"
#include "pc_host.h"
#endif
#ifdef XG_UI_SEARCH_JUKEBOX
#include "extras/jukebox.cpp"
#endif
#include "imgui_impl_sdl3.h"
#include "system/fieldspeed.h"
#include "system/keyname.h"
#include "system/speedup.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#ifdef _WIN32
#include <process.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

extern "C" {
#include "card/card.h"
#include "card/saves.h"
#include "cd/cd_internal.h"
#include "cd/movievideo.h"
#include "cd/setup.h"
#include "extras/versus_list.h"
#include "gpu/gpu.h"
#include "gpu/notice.h"
#include "main/game_state.h"
#include "system/arena.h"
#include "system/arena_rules.h"
#include "system/engine.h"
#include "system/minigame.h"
#include "system/savestate.h"
#include "system/stateabout.h"
#include "system/statecodec.h"
#include "system/statefile.h"
#include "system/system.h"
#include "system/uihooks.h"
#include "ui/ui.h"
}

extern "C" void startKernel() { abort(); } // The fixture never starts the game.
extern "C" void pcFreeCameraSet(int on);
extern "C" int padCameraFeatures(void);

namespace menu {
extern const char* (*stateStoryName)(int);
bool arenaEnemyQuantity(ArenaEnemyTeam& team, int& quantity, int cap, const XgBeast* enemy);
bool arenaEnemyStats(ArenaEnemyTeam& team, int i, const char* name);
void queueSearchTestImport();
bool searchTestImportReady();
int searchTestImportCount();
void finishSearchTestImport();
void shaderPresetRows();
void movieShaderRows();
void resetSearchTestMenu();
void searchTestWithIme(SDL_Window* window, void (*check)(SDL_Window*));
void searchTestImeUpdate();
void searchTestOpenSetup(bool wizard);
void searchTestRestoreInputAfterExtras();
int searchTestMenuFrame(SDL_Window* window);
int searchTestToggleFrame(SDL_Window* window);
void searchTestSetup(int step);
void searchTestOpenAs(bool setup, bool backlog, bool ask);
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
std::string searchTestLegendText();
std::string searchTestHelpBoxText();
std::string searchTestExtrasTarget();
bool searchTestOpened();
bool searchTestCategoryHeader(std::string* title, std::string* count, ImVec2* prev, ImVec2* next,
                              bool* prevDim, bool* nextDim, float* titleRight, float* countLeft);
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
std::vector<std::string> searchTestTranslationNames(const std::vector<CdSetupImage>& images);
std::vector<std::string> searchTestStartingNames(const std::vector<CdSetupImage>& images);
void searchTestShowCard(int slot);
std::string searchTestSavePath(int slot);
void searchTestSetSavePath(int slot, const std::string& path);
std::string searchTestCardMessage(bool failed);
std::string searchTestImagePath(int slot);
std::string searchTestImageMessage(bool failed);
void resetSearchTestCards();
void finishSearchTestBrowse();
void searchTestSetStatePrompt(const StatePrompt* prompt, int* decidedCount, int* decidedAccept, int* decidedAlways);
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

void pushMouseMotion(SDL_Window* window, ImVec2 center) {
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = SDL_GetWindowID(window);
    motion.motion.x = center.x;
    motion.motion.y = center.y;
    expect(SDL_PushEvent(&motion), "queue SDL mouse motion");
}

template <typename Draw>
void clickAt(SDL_Window* window, ImVec2 center, Draw draw) {
    pushMouseMotion(window, center);
    draw();
    for (bool down : {true, false}) {
        SDL_Event button{};
        button.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        button.button.windowID = SDL_GetWindowID(window);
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
            expect(searchTestToggleFrame(window) == SAVES, "fresh menu starts at Saves");
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            searchTestToggleFrame(window);

            // Two fresh R1 presses step through Display to Audio on the full arc.
            for (int section : {DISPLAY, AUDIO}) {
                pushKey(window, SDL_SCANCODE_E, SDLK_E, true);
                searchTestToggleFrame(window);
                pushKey(window, SDL_SCANCODE_E, SDLK_E, false);
                expect(searchTestToggleFrame(window) == section,
                       section == DISPLAY ? "R1 selects Display" : "Audio is selected before closing");
            }

            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
            expect(searchTestToggleFrame(window) == -1, "F1 closes the menu");
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            expect(searchTestToggleFrame(window) == -1, "menu stays closed after F1 release");
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
            if (reopen) {
                expect(searchTestToggleFrame(window) == AUDIO, "F1 reopens at Audio with menu_reopen=1");
            } else {
                expect(searchTestToggleFrame(window) == SAVES, "F1 reopens at Saves with menu_reopen=0");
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

// The new setting clears queued notices and suppresses new ones, including the bitmap fallback.
void checkInterfaceMessages() {
    withMenuWindow([](SDL_Window*) {
        const KeepSettings keep{"interface_messages", "menu_note"};
        settingsSetInt("menu_note", 3);
        menu::searchTestOpenAs(false, false, false);
        expect(settingsInt("menu_note", -1) == 3, "obsolete startup counter ignored");
        presentSetMessages(1);
        presentShowNote("one");
        expect(presentNoticeGet(nullptr), "interface messages enabled");
        presentSetMessages(0);
        presentShowNote("two");
        expect(!presentNoticeGet(nullptr), "clears messages and suppresses later ones");
        presentSetMessages(1);
        expect(!presentNoticeGet(nullptr), "no stale messages after enabling");
    });
}

// L1/R1 (Q/E) step between sections from inside a category too, opening the next section's
// category list (or its page if it has none) and passing the Extras by. Earlier this guard
// blocked L1/R1 in categories as a side effect of its submenu check; now only real submenus
// hold them back.
void checkCategorySectionShortcut() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const KeepSettings keep{"menu_mode"};
        settingsSet("menu_mode", "full");
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto press = [&](SDL_Scancode sc, SDL_Keycode key) {
            pushKey(window, sc, key, true);
            const int section = draw();
            pushKey(window, sc, key, false);
            draw();
            return section;
        };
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

        // R1 from inside Display > Quality advances to Audio's category list and closes Quality.
        expect(press(SDL_SCANCODE_E, SDLK_E) == AUDIO && !opt::inSubmenu(DISPLAY) && !opt::inSubmenu(AUDIO),
               "R1 from inside Display Quality opens Audio at its category list");

        // L1 from inside Display > Quality steps back to Saves (a page without categories).
        showSetupSection(DISPLAY);
        draw();
        opt::openCategory(DISPLAY, "Quality");
        draw();
        expect(press(SDL_SCANCODE_Q, SDLK_Q) == SAVES && !opt::inSubmenu(DISPLAY) && !opt::inSubmenu(SAVES),
               "L1 from inside Display Quality opens Saves");

        // R1 from inside System > About passes the Extras by and lands on Search.
        showSetupSection(SYSTEM);
        draw();
        opt::openCategory(SYSTEM, "About");
        draw();
        expect(opt::inCategory(SYSTEM), "System About is open before pressing E");
        expect(press(SDL_SCANCODE_E, SDLK_E) == SEARCH && !opt::inSubmenu(SYSTEM),
               "R1 from inside System About skips Extras and opens Search");

        opt::opened(false);
        resetSearchTestMenu();
    });
}

// An open category's header shows "< 3/12 >" for the mode's visible categories; clicking < or >
// steps like L2/R2, the end arrow is dim, stepping past an end plays sfx::BUZZ, and a long
// section title shortens before the count in a 4:3 window.
void checkCategoryHeader() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const KeepSettings keep{"menu_mode", "menu_mouse", "menu_font_scale"};
        const int previousLang = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
        settingsSet("menu_mode", "advanced");
        settingsSetInt("menu_mouse", 1);
        resetSearchTestMenu();
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto press = [&](SDL_Scancode sc, SDL_Keycode key) {
            pushKey(window, sc, key, true);
            draw();
            pushKey(window, sc, key, false);
            draw();
        };

        SDL_SetWindowSize(window, 1280, 800);
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        draw();
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        showSetupSection(DISPLAY);
        draw();
        opt::openCategory(DISPLAY, "display\004Picture");
        draw();
        draw();

        std::string title, count;
        ImVec2 prev, next;
        bool prevDim = false, nextDim = false;
        float titleRight = 0, countLeft = 0;
        bool ok = searchTestCategoryHeader(&title, &count, &prev, &next, &prevDim, &nextDim, &titleRight, &countLeft);
        expect(ok && count == "1/13" && prevDim && !nextDim,
               ("Display Picture shows 1/13 with dim < and live > (got '" + count + "')").c_str());

        // Stepping before 1/13 with L2 key (1) or clicking < plays sfx::BUZZ and stays at 1/13.
        unsigned beforePlays = sfx::plays();
        press(SDL_SCANCODE_1, SDLK_1);
        expect(sfx::plays() == beforePlays + 1 && sfx::last() == sfx::BUZZ &&
                   opt::submenuTitle(DISPLAY) && strcmp(opt::submenuTitle(DISPLAY), tr("display\004Picture")) == 0,
               "stepping past 1/13 with L2 plays BUZZ and stays on Picture");
        if (ok) {
            beforePlays = sfx::plays();
            clickAt(window, prev, draw);
            expect(sfx::plays() == beforePlays + 1 && sfx::last() == sfx::BUZZ,
                   "clicking dim < at 1/13 plays BUZZ");
            int step = 1;
            for (const char* category : {"HDR", "Quality"}) {
                clickAt(window, next, draw);
                draw();
                const std::string wanted = std::to_string(++step) + "/13";
                ok = searchTestCategoryHeader(&title, &count, &prev, &next, &prevDim, &nextDim, &titleRight, &countLeft);
                expect(ok && count == wanted && !prevDim && !nextDim &&
                           opt::submenuTitle(DISPLAY) && strcmp(opt::submenuTitle(DISPLAY), tr(category)) == 0,
                       ("clicking > advances to " + wanted + " " + category + " (got '" + count + "')").c_str());
            }
            // Legend inside a category now includes section too.
            expect(searchTestLegendText().find(": section") != std::string::npos,
                   ("legend inside a category shows section (" + searchTestLegendText() + ")").c_str());
        }

        // At 13/13 (Atmosphere and colour): > is dim and stepping past it plays BUZZ.
        opt::openCategory(DISPLAY, "Atmosphere and colour");
        draw();
        draw();
        ok = searchTestCategoryHeader(&title, &count, &prev, &next, &prevDim, &nextDim, &titleRight, &countLeft);
        expect(ok && count == "13/13" && !prevDim && nextDim,
               ("Display Atmosphere and colour shows 13/13 with dim > (got '" + count + "')").c_str());
        beforePlays = sfx::plays();
        press(SDL_SCANCODE_3, SDLK_3);
        expect(sfx::plays() == beforePlays + 1 && sfx::last() == sfx::BUZZ,
               "stepping past 13/13 with R2 plays BUZZ");
        if (ok) {
            beforePlays = sfx::plays();
            clickAt(window, next, draw);
            expect(sfx::plays() == beforePlays + 1 && sfx::last() == sfx::BUZZ,
                   "clicking dim > at 13/13 plays BUZZ");
        }

        // Simple hides Performance, so Display has 12 categories (Quality is 3/12).
        settingsSet("menu_mode", "simple");
        opt::openCategory(DISPLAY, "Quality");
        draw();
        draw();
        ok = searchTestCategoryHeader(&title, &count, &prev, &next, &prevDim, &nextDim, &titleRight, &countLeft);
        expect(ok && count == "3/12", ("Simple mode Display Quality shows 3/12 (got '" + count + "')").c_str());

        // 4:3 window (960x720) with a long section and category name in EN, DE, RU: title shortens before the count.
        settingsSet("menu_mode", "advanced");
        SDL_SetWindowSize(window, 960, 720);
        showSetupSection(LANGUAGE);
        draw();
        opt::openCategory(LANGUAGE, "Individual text settings");
        for (int fontScale : {85, 125}) {
            settingsSetInt("menu_font_scale", fontScale);
            for (const char* code : {"en", "de", "ru"}) {
                for (int i = 0; i < l10nLanguageCount(); ++i)
                    if (strcmp(l10nLanguageCode(i), code) == 0) l10nSetLanguage(i);
                draw();
                draw();
                ok = searchTestCategoryHeader(&title, &count, &prev, &next, &prevDim, &nextDim, &titleRight, &countLeft);
                expect(ok && (count == "4/5" || count == "4/6") && titleRight <= countLeft + 1.0f,
                       (std::string(code) + " " + std::to_string(fontScale) + "% 960x720 header keeps title clear of " +
                        count + " (title='" + title + "')").c_str());
            }
        }

        l10nSetLanguage(previousLang);
        opt::opened(false);
        resetSearchTestMenu();
    });
}

// The header's < (step -1) or > (step 1) over an open page. Both are drawn with no item, > first, as the last text of
// the hints' colour above the content: four corners for each character.
ImVec2 headerArrow(const ImGuiWindow* pane, int step) {
    const ImU32 color = ImGui::GetColorU32(skin::textHint);
    std::vector<ImVec2> corners;
    for (const ImDrawVert& vertex : pane->DrawList->VtxBuffer) {
        if (vertex.pos.y < pane->Pos.y && vertex.col == color) corners.push_back(vertex.pos);
    }
    expect(corners.size() > 8, "locate the header's < and >");
    if (corners.size() <= 8) return ImVec2(-1, -1);
    const size_t first = corners.size() - (step < 0 ? 4 : 8);
    ImRect arrow(corners[first], corners[first]);
    for (size_t i = first; i < first + 4; ++i) arrow.Add(corners[i]);
    return arrow.GetCenter();
}

// The Extras start as soon as their page is open: L1/R1 and the header's < and > go past them from an open page, from
// both sides. On the list alone nothing starts, and the cursor stands on them as on any section.
void checkStepsPassExtras() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* keys[] = {"menu_mouse", "menu_mode"};
        std::optional<std::string> previous[2];
        for (int i = 0; i < 2; ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
        }
        settingsSetInt("menu_mouse", 1);
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto press = [&](SDL_Scancode scancode, SDL_Keycode key) {
            pushKey(window, scancode, key, true);
            draw();
            pushKey(window, scancode, key, false);
            return draw();
        };
        auto pageOpen = [] { return GImGui->NavWindow && strstr(GImGui->NavWindow->Name, "/content_") != nullptr; };
        // The pointer on the page itself: what it is on in the header has another colour, which headerArrow would miss.
        auto pointAtPage = [&] {
            const ImVec2 middle = GImGui->NavWindow->Rect().GetCenter();
            SDL_Event motion{};
            motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.motion.windowID = SDL_GetWindowID(window);
            motion.motion.x = middle.x;
            motion.motion.y = middle.y;
            expect(SDL_PushEvent(&motion), "queue SDL mouse motion");
            draw();
        };
        for (const char* mode : {"advanced", "simple"}) {
            const std::string which = std::string(mode) + ": ";
            settingsSet("menu_mode", mode);
            opt::opened(false);
            resetSearchTestMenu();
            expect(press(SDL_SCANCODE_F1, SDLK_F1) == SAVES && !pageOpen(), "F1 opens the list");
            // From the list's first section backwards, and forwards again.
            for (int section : {PRESETS, SEARCH, EXTRAS, SYSTEM}) {
                expect(press(SDL_SCANCODE_Q, SDLK_Q) == section && !pageOpen(),
                       (which + "L1 on the list goes to " + sectionNames[section]).c_str());
            }
            expect(press(SDL_SCANCODE_E, SDLK_E) == EXTRAS && !pageOpen(),
                   (which + "R1 on the list goes to Extras").c_str());
            for (const bool click : {false, true}) {
                for (const int step : {1, -1}) {
                    const int from = step > 0 ? SYSTEM : SEARCH, to = step > 0 ? SEARCH : SYSTEM;
                    const std::string how = which + (click ? (step > 0 ? "> " : "< ") : (step > 0 ? "R1 " : "L1 ")) +
                                            "on " + sectionNames[from] + "'s page opens " + sectionNames[to] + "'s";
                    showSetupSection(from);
                    for (int i = 0; i < 3; ++i) draw();
                    expect(draw() == from && pageOpen(), "open the page beside the Extras");
                    if (!pageOpen()) continue;
                    if (click) pointAtPage();
                    if (click) clickAt(window, headerArrow(GImGui->NavWindow, step), draw);
                    else if (step > 0) press(SDL_SCANCODE_E, SDLK_E);
                    else press(SDL_SCANCODE_Q, SDLK_Q);
                    expect(draw() == to && pageOpen(), how.c_str());
                }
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
            press(SDL_SCANCODE_RIGHT, SDLK_RIGHT); // Movies (row 3, col 1; Shaders is disabled without a GPU)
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
            expect(g.NavWindow == pane && g.NavId && g.NavId != firstTileId && g.NavIdIsAlive &&
                       opt::focusedCategory[DISPLAY] == "Quality" && opt::focusedCategory[DISPLAY] != firstCategory,
                   "Down focuses a live non-first Display category tile");
            press(SDL_SCANCODE_RIGHT, SDLK_RIGHT); // Textures and art, with more than one enabled row
            const ImGuiID tileId = g.NavId;
            const auto category = opt::focusedCategory[DISPLAY];
            expect(g.NavWindow == pane && tileId && tileId != firstTileId && g.NavIdIsAlive && category == "Textures and art",
                   "Right focuses the live Textures and art tile");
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

            // Back is drawn directly on the left of the header; restrict to the left half
            // so the category header's right-aligned "< 3/12 >" (also in textHint) is excluded.
            ImRect back(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
            const ImU32 color = ImGui::GetColorU32(skin::textHint);
            const float midX = pane->Rect().GetCenter().x;
            for (const ImDrawVert& vertex : pane->DrawList->VtxBuffer) {
                if (vertex.pos.y < pane->Pos.y && vertex.pos.x < midX && vertex.col == color) back.Add(vertex.pos);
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

// A made-up state of no build's: its slot is filled, and cannot be loaded. room: the field it was made in (-1: none).
// own: this build's, which the slot list takes for one that loads. mode: when outside a field.
bool writeState(const std::string& path, int number, const char* region, int engine, int disc, int room = -1,
                bool own = false, int mode = 0, const StateAbout* about = nullptr) {
    uint8_t body[512];
    memset(body, number, sizeof body);
    StateHeader h{};
    memcpy(h.region, region, 3);
    h.engine = (uint32_t)engine;
    h.disc = (uint32_t)disc;
    snprintf(h.label, sizeof h.label, "Made-up state %d", number);
    if (room >= 0) h.mode = 1, h.place = room;
    else h.mode = mode;
    if (own) memcpy(h.buildId, stateBuildId(), sizeof h.buildId);
    h.savedAt = 86400 * number;
    h.bodySize = sizeof body;
    h.bodyHash = stateHash(body, sizeof body, 0);
    char why[256] = "";
    StateSlotWrite slot{};
    if (!stateFileWriteSlot(path.c_str(), &h, nullptr, body, nullptr, nullptr, nullptr, &slot, why, sizeof why)) {
        printf("  %s: %s\n", path.c_str(), why);
        return false;
    }
    return !about || stateAboutWrite(stateDir(), path.c_str(), stateAboutKey(slot.header), about);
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

// One frame of the menu, and the text it drew.
template <typename Draw>
std::string menuText(SDL_Window* window, Draw draw) {
    ImGuiContextHook logHook{};
    logHook.Type = ImGuiContextHookType_NewFramePost;
    logHook.Callback = [](ImGuiContext* context, ImGuiContextHook*) {
        ImGui::LogToBuffer();
        context->LogWindow = nullptr; // Keep the buffer through the end of the frame.
    };
    const ImGuiID hookId = ImGui::AddContextHook(GImGui, &logHook);
    draw(window);
    ImGui::RemoveContextHook(GImGui, hookId);
    const std::string log = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
    return log;
}

std::string menuText(SDL_Window* window) {
    return menuText(window, menu::searchTestToggleFrame);
}

// The text without its spaces and line ends: a box breaks its lines where they are full.
std::string packed(std::string text) {
    text.erase(std::remove_if(text.begin(), text.end(), [](unsigned char c) { return isspace(c) != 0; }), text.end());
    return text;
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
    std::string text() const { return menuText(window); }
    void open() {
        for (int slot = 1; slot <= STATE_SLOTS; ++slot) SDL_RemovePath(stateFile(slot).c_str());
        expect(writeState(1) && writeState(2) && writeState(3), "fill slots 1 to 3");
        for (int slot = 1; slot <= STATE_SLOTS; ++slot) written[slot] = stateBytes(slot);
        stateSelectSlot(3);
        menu::resetSearchTestMenu();
        tap(SDL_SCANCODE_F1, SDLK_F1);
        menu::showSetupSection(menu::SAVES);
        expect(draw() == menu::SAVES, "enter Save states in the F1 pane");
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
        expect(draw() == menu::SAVES, "F1 opens the menu at Save states again");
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

// Read the state's file and its optional description through the page, including
// the case where the build has no chapter names. Slot 3 is the newest.
void checkStateDescriptions() {
    withStatesPage(1, [](StatesPage& page) {
        using namespace menu;
        const KeepSettings keep{"ui_language"};
        const int language = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
        const auto previousStory = stateStoryName;
#ifdef VERSION_JP
        const char* const here = "JP";
#else
        const char* const here = "US";
#endif
        const std::string path = stateFile(3);
        const int disc = cdBootDiscNumber();
        auto show = [&](int mode, const StateAbout* about, const std::string& place, const char* brief,
                        const std::string& extra, int fieldRoom = 1) {
            page.close();
            const int room = mode == 1 ? fieldRoom : -1;
            expect(writeState(path, 3, here, engineThis(), disc, room, true, mode, about),
                   "write slot 3 and its optional description");
            page.reopen();
            for (int n = 0; n < 3; ++n) page.draw();

            // Check up to the play time so a missing line cannot leave a blank or show old text.
            const std::string want = formatStateText(tr("Disc %d  %s"), disc, place.c_str()) + extra;
            const std::string lines = want + "\n" + formatStateText(tr("Play time %u:%02u:%02u"), 0u, 0u, 0u);
            const std::string what = std::string(l10nLanguageCode(l10nLanguage())) + " mode " + std::to_string(mode) +
                                     " " + oneLine(want);
            expect(searchTestHelpBoxText().find("\n" + lines) != std::string::npos &&
                       packed(page.text()).find(packed(lines)) != std::string::npos,
                   (what + " in the description").c_str());
            std::vector<PreviewLine> preview;
            expect(statesPreview(preview) && !preview.empty() && preview.front().name == formatStateText(tr("Slot %d"), 3) &&
                       preview.front().value == brief,
                   (what + " keeps the short place in the preview").c_str());
            page.openBox();
            expect(packed(page.text()).find(packed(lines)) != std::string::npos, (what + " in the slot box").c_str());
            page.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            page.draw();
            SDL_RemovePath(path.c_str());
            stateAboutSweep(stateDir()); // the next case can have the same header and no description
        };

        const StateAbout field{1, 123, {0, 1, 2}, {14, 13, 15}};
        const StateAbout battle{194, 123, {0, 1, 2}, {14, 13, 15}};
        const StateAbout world{-1, 123, {0, -1, 10}, {1, 0, 99}};
        const StateAbout menu{238, 123, {9, 3, 0}, {20, 19, 18}};
        const StateAbout chapterOnly{1, 123, {-1, -1, -1}, {0, 0, 0}};
        const StateAbout empty{1, 0, {-1, -1, -1}, {0, 0, 0}};
        const StateAbout title{490, 123, {0, 2, -1}, {1, 3, 0}};
        auto member = [](const char* name, int level) {
            return formatStateText(tr(NC_("save state", "%s %d")), tr(name), level);
        };
        for (int i = 0; i < l10nLanguageCount(); ++i) {
            l10nSetLanguage(i);
            stateStoryName = [](int step) { return step == 123 ? "Test chapter 100%" : ""; };
            const std::string chapter = "\nTest chapter 100%";
            const std::string join = "  \xC2\xB7  ";
            const std::string party = member("Fei", 14) + ", " + member("Elly", 13) + ", " + member("Citan", 15);
            const std::string pair = member("Fei", 1) + ", " + member("Emeralda (adult)", 99);
            const std::string village = tr("Lahan Village");
            show(1, &field, village, village.c_str(), chapter + join + party);
            show(2, &battle, formatStateText(tr("%s, in a battle"), tr("Nortune")), tr("In a battle"),
                 chapter + join + party);
            show(3, &world, tr("World map"), tr("World map"), chapter + join + pair);
            const std::string unnamed = formatStateText(tr("Field %s"), "238");
            show(5, &menu, formatStateText(tr("%s, in the menu"), unnamed.c_str()), tr("In the menu"),
                 chapter + join + member("Citan (sword)", 20) + ", " + member("Bart", 19) + ", " + member("Fei", 18));
            show(6, &world, formatStateText(tr("%s, during a movie"), tr("World map")), tr("During a movie"),
                 chapter + join + pair);
            show(1, &chapterOnly, village, village.c_str(), chapter);
            show(2, nullptr, tr("In a battle"), tr("In a battle"), "");
            show(0, &field, "Made-up state 3", "Made-up state 3", "");
            show(7, &field, "Made-up state 3", "Made-up state 3", "");
            show(1, &title, "Made-up state 3", "Made-up state 3", "", 490);
            show(1, &field, "Made-up state 3", "Made-up state 3", "", 490);
            show(2, &title, tr("In a battle"), tr("In a battle"), "");
            show(4, &title, tr("Gear arena"), tr("Gear arena"), "");
            show(5, &title, tr("In the menu"), tr("In the menu"), "");
            show(6, &title, tr("During a movie"), tr("During a movie"), "");
            show(1, &empty, village, village.c_str(), "");
            stateStoryName = nullptr;
            show(1, &field, village, village.c_str(), "\n" + party);
        }
        {
            const KeepSettings keepScale{"menu_font_scale"};
            settingsSetInt("menu_font_scale", 100);
            l10nSetLanguage(0);
            stateStoryName = [](int step) { return step == 209 ? "Into Solaris" : ""; };
            const StateAbout solaris{451, 209, {0, 2, 1}, {63, 62, 61}};
            page.close();
            expect(writeState(path, 3, here, engineThis(), disc, 451, true, 1, &solaris),
                   "write slot 3 for 100% three-line description check");
            page.reopen();
            for (int n = 0; n < 3; ++n) page.draw();
            const std::string help = searchTestHelpBoxText();
            const std::string play = "\n" + formatStateText(tr("Play time %u:%02u:%02u"), 0u, 0u, 0u);
            const size_t cut = help.find(play);
            const std::string lead = cut == std::string::npos ? "" : help.substr(0, cut);
            const int logicalLines = lead.empty() ? 0 : 1 + (int)std::count(lead.begin(), lead.end(), '\n');
            const std::string drawn = page.text();
            expect(logicalLines == 3 &&
                       drawn.find("Into Solaris  \xC2\xB7  Fei 63, Citan 62, Elly 61") != std::string::npos,
                   "slot, place, chapter and party fit in three lines at 100%");
            SDL_RemovePath(path.c_str());
            stateAboutSweep(stateDir());
        }
        stateStoryName = previousStory;
        l10nSetLanguage(language);
    });
}

// Save-state trust/other-engine prompt modal (debounce, default focus on Do not load / Cancel,
// immediate Escape cancel) and Accepted devices display/removal in F1 > Save states.
void checkStatePromptAndDevices() {
    using namespace menu;
    // 1. Trust modal variants and 300 ms confirm debounce.
    {
        ImGuiIO& io = ImGui::GetIO();
        io.DeltaTime = 1.0f / 60.0f;
        auto drawPromptFrame = [&](bool pressEsc, bool pressRight, bool pressEnter) {
            io.AddKeyEvent(ImGuiKey_Escape, pressEsc);
            io.AddKeyEvent(ImGuiKey_RightArrow, pressRight);
            io.AddKeyEvent(ImGuiKey_Enter, pressEnter);
            ImGui::NewFrame();
            bool done = drawStatePrompt();
            ImGui::Render();
            if (pressEsc) io.AddKeyEvent(ImGuiKey_Escape, false);
            if (pressRight) io.AddKeyEvent(ImGuiKey_RightArrow, false);
            if (pressEnter) io.AddKeyEvent(ImGuiKey_Enter, false);
            return done;
        };

        // Signed prompt: immediate Escape cancels even during 300 ms debounce.
        StatePrompt p{};
        p.kind = STATE_PROMPT_SIGNED;
        p.deviceKind = STATE_DEVICE_ANDROID_PHONE;
        snprintf(p.appVersion, sizeof p.appVersion, "2026.12.26.0");
        snprintf(p.safePlace, sizeof p.safePlace, "Field 14");
        p.playTime = 3661;
        int count = 0, acc = -1, always = -1;
        searchTestSetStatePrompt(&p, &count, &acc, &always);
        statePromptOpened();
        bool done1 = drawPromptFrame(false, false, false);
        expect(!done1 && count == 0, "Signed trust prompt stays open on first frame");
        bool done2 = drawPromptFrame(true, false, false);
        expect(done2 && count == 1 && acc == 0 && always == 0,
               "Signed trust prompt cancels immediately on Escape during debounce");

        // Unsigned prompt: renders without Always accept and cancels on Escape.
        p.kind = STATE_PROMPT_UNSIGNED;
        count = 0; acc = -1; always = -1;
        searchTestSetStatePrompt(&p, &count, &acc, &always);
        statePromptOpened();
        expect(!drawPromptFrame(false, false, false) && count == 0, "Unsigned trust prompt opens");
        expect(drawPromptFrame(true, false, false) && count == 1 && acc == 0 && always == 0,
               "Unsigned trust prompt cancels on Escape");

        // Damaged prompt: cancels cleanly on Escape.
        p.kind = STATE_PROMPT_DAMAGED;
        count = 0; acc = -1; always = -1;
        searchTestSetStatePrompt(&p, &count, &acc, &always);
        statePromptOpened();
        expect(!drawPromptFrame(false, false, false) && count == 0, "Damaged prompt opens");
        expect(drawPromptFrame(true, false, false) && count == 1 && acc == 0 && always == 0,
               "Damaged prompt closes on Escape");

        // Other-engine prompt: stays open during debounce and cancels on Escape.
        p.kind = STATE_PROMPT_OTHER_ENGINE;
        p.targetEngine = ENGINE_ENHANCED;
        count = 0; acc = -1; always = -1;
        searchTestSetStatePrompt(&p, &count, &acc, &always);
        statePromptOpened();
        expect(!drawPromptFrame(false, false, false) && count == 0, "Other-engine prompt opens");
        expect(drawPromptFrame(true, false, false) && count == 1 && acc == 0 && always == 0,
               "Other-engine prompt cancels on Escape");
        searchTestSetStatePrompt(nullptr, nullptr, nullptr, nullptr);
    }

    // 2. Accepted devices group in F1 > Save states shows an added device and removes it.
    withStatesPage(1, [](StatesPage& page) {
        static const uint8_t rfcPk1[32] = {
            0xd7, 0x5a, 0x98, 0x01, 0x82, 0xb1, 0x0a, 0xb7, 0xd5, 0x4b, 0xfe, 0xd3, 0xc9, 0x64, 0x07, 0x3a,
            0x0e, 0xe1, 0x72, 0xf3, 0xda, 0xa6, 0x23, 0x25, 0xaf, 0x02, 0x1a, 0x68, 0xf7, 0x07, 0x51, 0x1a,
        };
        expect(stateDevicesAdd(rfcPk1, STATE_DEVICE_ANDROID_PHONE, "2026.12.26.0") == 1,
               "add an accepted device for UI verification");
        stateSlotsInvalidateTrust();
        page.close();
        page.reopen();
        std::string shown = oneLine(page.text());
        expect(shown.find("d75a9801") != std::string::npos,
               "Accepted devices lists the added device's short ID");
        expect(stateDevicesRemove(rfcPk1) == 1 && stateDevicesHas(rfcPk1) == 0,
               "remove the test accepted device cleanly");
        stateSlotsInvalidateTrust();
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
            opt::jump.section = SAVES;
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
#ifdef XG_UI_SEARCH_EXTRAS
    withStatesPage(1, [](StatesPage& page) {
        page.close();
        expect(portRequestDebugMenu(), "queue the Debug menu");
        portStartPrepare();
        expect(portTakeDebugMenu() && portDebugMenuActive(), "enter the Debug menu");
        page.reopen();
        for (int i = 0; i < 3; ++i) page.draw();
        const auto shown = page.text();
        expect(!StatesPage::saysSave(shown, 4) && shown.find(tr("New save")) == std::string::npos &&
                   shown.find(tr("Last load")) == std::string::npos && shown.find(tr("Last save")) == std::string::npos,
               "the Debug menu offers neither saving nor Undo");
        page.openBox();
        page.confirm(); // This made-up slot cannot load. Back must be safe.
        page.draw();
        expect(!modalOpen("##stateask") && page.kept(3) && !stateBusy() && portDebugMenuActive(),
               "confirm on an unusable slot leaves the Debug menu and its files alone");
        portDebugMenuClear();
    });
#endif
    // Enter from the commands. With menu_reopen on, F1 deliberately restores
    // the old cursor, which need not be on the current F7/F8 slot.
    withStatesPage(0, [](StatesPage& page) {
        page.close();
        stateSelectSlot(1);
        page.tap(SDL_SCANCODE_F9, SDLK_F9, SDL_KMOD_LSHIFT);
        expect(stateSelectedSlot() == STATE_SLOTS, "Shift+F9 wraps to the final slot");
        page.tap(SDL_SCANCODE_F9, SDLK_F9);
        expect(stateSelectedSlot() == 1, "F9 wraps back to the first slot");
        page.tap(SDL_SCANCODE_F9, SDLK_F9, SDL_KMOD_LSHIFT);
        page.reopen();
        showSetupSection(SAVES);
        for (int i = 0; i < 30; ++i) page.draw();
        ImGuiWindow* pane = GImGui->NavWindow;
        expect(pane && pane->Scroll.y > 0 && pane->InnerRect.Contains(
                   ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]).GetCenter()),
               "entering Save states brings the final selected slot into view");
        page.confirm();
        page.draw();
        expect(modalOpen("##stateslot") && stateSelectedSlot() == STATE_SLOTS && page.kept(3),
               "confirm opens the last slot without disturbing earlier saves");
    });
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

#ifdef XG_UI_SEARCH_SHADER_PROBE
// The engines as the menu sees them (the __wrap_ functions below): no test starts another program.
struct {
    int running = -1;       // engineThis; -1: this build's own
    bool alone = false;     // the other engine is not there (engineExecutable)
    bool online = false;    // netplayActive
    int restarts = 0, into; // engineRestart's calls, and the last one's engine
} engines;
#endif

// System > Discs and BIOS > Setup: the question comes before the restart, Escape leaves it, and it is over when the
// menu that closed over it opens again, on its page or (menu_reopen=0) on the commands.
void checkSetupQuestion() {
#ifdef XG_UI_SEARCH_SHADER_PROBE
    // This test target can be built before the executable that Setup would restart.
    const auto savedEngines = engines;
    engines.running = ENGINE_ORIGINAL;
#endif
    for (int reopen : {1, 0}) {
        withMenuWindow([&](SDL_Window* window) {
            using namespace menu;
            auto draw = [&] { return searchTestToggleFrame(window); };
            auto tap = [&](SDL_Scancode scancode, SDL_Keycode key, SDL_Keymod mod = SDL_KMOD_NONE) {
                for (bool down : {true, false}) {
                    pushKey(window, scancode, key, down, mod);
                    draw();
                }
            };
            auto asks = [] { return modalOpen("##setup-question"); };
            const std::string when = reopen ? "menu_reopen=1: " : "menu_reopen=0: ";
            std::optional<std::string> previousReopen;
            if (const char* value = settingsGet("menu_reopen")) previousReopen = value;
            settingsSetInt("menu_reopen", reopen);

            resetSearchTestMenu();
            tap(SDL_SCANCODE_F1, SDLK_F1);
            showSetupSection(SYSTEM);
            draw();
            opt::jump = {}; // as Enter on the row in Search
            opt::jump.pending = true;
            opt::jump.section = SYSTEM;
            opt::jump.group = "Discs and BIOS";
            opt::jump.label = "Setup";
            for (int i = 0; i < 3; ++i) draw();
            tap(SDL_SCANCODE_RETURN, SDLK_RETURN);
            draw();
            expect(asks(), "Run the setup again asks first");
            tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            expect(!asks() && draw() == SYSTEM && opt::inCategory(SYSTEM), "Escape leaves the question, not its page");

            tap(SDL_SCANCODE_RETURN, SDLK_RETURN);
            draw();
            expect(asks(), "Run the setup again asks once more");
            tap(SDL_SCANCODE_F1, SDLK_F1);
            expect(draw() == -1, "F1 closes the menu over the question about the setup");
            tap(SDL_SCANCODE_F1, SDLK_F1);
            expect(draw() != -1 && !asks(), (when + "the question about the setup is not open after a reopen").c_str());
            pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, true, SDL_KMOD_LCTRL);
            tap(SDL_SCANCODE_F, SDLK_F, SDL_KMOD_LCTRL);
            pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, false);
            expect(draw() == SEARCH, (when + "Ctrl+F selects Search after the question about the setup").c_str());

            if (asks()) tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            opt::opened(false);
            resetSearchTestMenu();
            if (previousReopen) settingsSet("menu_reopen", previousReopen->c_str());
            else settingsUnset("menu_reopen");
        });
    }
#ifdef XG_UI_SEARCH_SHADER_PROBE
    engines = savedEngines;
#endif
}

// Unique suffix for scratch folders (PID + monotonic counter, never clock-only).
std::string uniqueScratchSuffix() {
    static std::atomic<uint64_t> counter{0};
    const uint64_t seq = ++counter;
#ifdef _WIN32
    const unsigned long pid = static_cast<unsigned long>(_getpid());
#else
    const unsigned long pid = static_cast<unsigned long>(getpid());
#endif
    return std::to_string(pid) + "-" + std::to_string(seq);
}

// The current folder, whole, its separator last.
std::string currentFolder() {
    char* current = SDL_GetCurrentDirectory();
    expect(current != nullptr, "read the current folder");
    const std::string folder = current ? current : "";
    SDL_free(current);
    return folder;
}

template <typename Check>
void withMenuGamepad(const char* name, Check check, int axes = 0);

// Start and finish with the question open. After each cancellation, use the control that got focus
// back to ask again (Browse opens through the folder picker fixture).
void checkDialogCancel(const StatesPage& page, SDL_Joystick* joystick, ImGuiWindow* pane, int section,
                       const char* modal, const std::function<void(const std::string&)>& checkKept,
                       const std::function<void()>& browse = {}) {
    using namespace menu;
    const SDL_JoystickID device = SDL_GetJoystickID(joystick);
    const int port = padProfileDevice(0) == device ? 0 : 1;
    expect(padProfileDevice(port) == device, "the menu registered the dialog controller");
    padSelectProfile(port); // withMenuGamepad restores the previous profile
    auto mapped = [](const char* name) {
        for (int i = 0; i < PAD_BUTTONS; ++i)
            if (!strcmp(padButtonName(i), name)) return padGamepadInput(i);
        return int(PAD_INPUT_NONE);
    };
    auto button = [&](int input, bool down) {
        expect(SDL_SetJoystickVirtualButton(joystick, input, down), "set the mapped dialog button");
        SDL_UpdateJoysticks();
    };

    enum Input { CrossConfirms, CircleConfirms, Escape, RightClick };
    for (Input input : {CrossConfirms, CircleConfirms, Escape, RightClick}) {
        const KeepSettings keep{"jp_controls_us", "us_controls_jp", "menu_mouse"};
        const bool pad = input == CrossConfirms || input == CircleConfirms;
        const std::string what = std::string(modal) + " with " +
            (input == CrossConfirms ? "Back (Cross confirms)" : input == CircleConfirms ? "Back (Circle confirms)" :
             input == Escape ? "Escape" : "right click");
        if (pad) {
#if VERSION_JP
            settingsSetInt("us_controls_jp", input == CrossConfirms);
#else
            settingsSetInt("jp_controls_us", input == CircleConfirms);
#endif
            expect(padJapaneseControls() == (input == CircleConfirms), (what + " uses the requested scheme").c_str());
        }
        if (input == RightClick) settingsSetInt("menu_mouse", 1);
        page.draw(); // let feedButtons see a scheme change with both buttons up
        expect(modalOpen(modal), (what + " waits for a fresh press").c_str());
        if (!modalOpen(modal)) return;
        const int back = mapped(padCancelButton()), confirm = mapped(padConfirmButton());
        if (pad) {
            const bool valid = back >= 0 && back < SDL_GAMEPAD_BUTTON_COUNT && confirm >= 0 &&
                               confirm < SDL_GAMEPAD_BUTTON_COUNT && confirm != back;
            expect(valid, (what + " has distinct Back and confirm buttons").c_str());
            if (!valid) return;
        }
        auto send = [&](bool down) {
            if (pad) button(back, down);
            else if (input == Escape) pushKey(page.window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, down);
            else {
                SDL_Event event{};
                event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                event.button.windowID = SDL_GetWindowID(page.window);
                event.button.button = SDL_BUTTON_RIGHT;
                event.button.down = down;
                expect(SDL_PushEvent(&event), "queue the right mouse button");
            }
        };
        const auto settings = opt::storedKeys();
        auto onPage = [&](bool down) {
            return page.draw() == section && uiIsOpen() && !searchTestClosing() && !ImGui::GetTopMostPopupModal() &&
                   GImGui->NavWindow == pane && ImGui::IsKeyDown(pad ? ImGuiKey_GamepadFaceRight : ImGuiKey_Escape) == down;
        };
        send(true);
        expect(onPage(true), (what + " dismisses only the dialog on the first frame").c_str());
        bool stayed = true;
        for (int i = 0; i < 40; ++i) stayed &= onPage(true);
        send(false);
        const bool released = onPage(false);
        expect(stayed && released, (what + " keeps the page focused through hold and release").c_str());
        expect(opt::storedKeys() == settings, (what + " leaves settings unchanged").c_str());
        checkKept(what);
        if (!released) continue; // never confirm a question that failed to close
        if (browse) browse();
        else if (pad) {
            for (bool down : {true, false}) {
                button(confirm, down);
                page.draw();
            }
        } else page.confirm();
        expect(page.draw() == section && !searchTestClosing() && modalOpen(modal),
               (what + " can be opened again without answering it").c_str());
    }
}

void checkHeldEscapeAfterBrowse() {
    withMenuGamepad("Browse fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        const std::string folder = "build/ui-search-browse-" + uniqueScratchSuffix();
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
        checkDialogCancel({window, {}}, joystick, pane, PACKS, "Browse", [&](const std::string& what) {
            const char* value = settingsGet("sprite_packs");
            expect(searchTestBrowserIdle() && packFolders() && value && value == original,
                   (what + " releases the picker in Pack folders without choosing a path").c_str());
        }, [&] {
            expect(searchTestBrowseFolder(spritePacks, (currentFolder() + folder).c_str()), "request Browse again");
        });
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
        const std::string scratch = "ui-search-relative-" + uniqueScratchSuffix();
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
        const std::string scratch = here + "ui-search-saves-" + uniqueScratchSuffix();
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
        showSetupSection(SAVES);
        expect(draw() == SAVES, "show Memory cards for Single save's filter");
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
        showSetupSection(SAVES);
        draw();
        expect(draw() == SAVES, "show Memory cards for the failed dialog");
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
    opt::jump.part = row.part;
    for (int i = 0; i < 4; ++i) draw();
}

// Save folder has a table of its own after the card controls. Save states above them can add tables.
ImGuiID cardControlsTable(ImGuiWindow* pane) {
    const auto& page = menu::opt::pg;
    expect(page.section == menu::SAVES && page.group == "Memory cards" && page.tables >= 2,
           "Memory cards is the last group on Saves");
    return ImHashStr(("##rows" + std::to_string(page.tables - 2)).c_str(), 0, pane->GetID("saves"));
}

// The Image row: a file chosen for one slot goes into it at once with the other slot shown, and the row itself says
// how an Insert went, also when Search shows it alone. The images are made up, in the check's own folder.
void checkImageRowAnswers() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const std::string scratch = currentFolder() + "ui-search-images-" + uniqueScratchSuffix();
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
        const auto previousFirst = opt::firstMatch;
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
        showSetupSection(SAVES);
        draw();
        expect(draw() == SAVES && holds(0, one) && holds(1, two), "show Memory cards with an image in each slot");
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
                if (result.section == SAVES && result.group == "Memory cards") rows += (rows.empty() ? "" : ", ") + std::string(result.label);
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
            showSetupSection(SAVES);
            searchTestShowCard(0);
            before = height();
            expect(draw() == SAVES && g.NavWindow == pane, "show Memory cards for a refused Insert");
            const ImGuiID table = cardControlsTable(pane);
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
        const std::string scratch = currentFolder() + "ui-search-cards-" + uniqueScratchSuffix();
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
        showSetupSection(SAVES);
        draw();
        expect(draw() == SAVES, "show Memory cards for its saves");
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && pane->ParentWindow, "Memory cards has a focused pane");
        if (pane) {
            const ImGuiID rows = cardControlsTable(pane);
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
    withMenuGamepad("Card fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        const std::string scratch = currentFolder() + "ui-search-replace-" + uniqueScratchSuffix();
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
        // An .mcs with the directory frame of the named save and a new block.
        auto writeSave = [&](const std::string& path, const std::string& name, char letter) {
            const int first = cardFindFile(cards[0].data, name.c_str());
            const std::string data =
                std::string(reinterpret_cast<const char*>(cards[0].data + first * CARD_FRAME), CARD_FRAME) + block(letter);
            expect(first != 0 && SDL_SaveFile(path.c_str(), data.data(), data.size()), "write a single save of that name");
            return data;
        };

        insert(image);
        const bool dealt = create(a, 'A') && create(b, 'B'); // each written: B's leaves a version with A alone
        expect(dealt && bytes(image) == inMemory() && saveOn(inMemory(), a) == block('A') &&
                   saveOn(inMemory(), b) == block('B') && versions() == 1,
               "put saves A and B on the card and in its image file");

        tap(SDL_SCANCODE_F1, SDLK_F1);
        jumpToRow({SAVES, "", "", "Memory cards", "Backups", "", "", ""}, draw);
        expect(draw() == SAVES, "show Memory cards for Replace");
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && pane->ParentWindow, "Memory cards has a focused pane for Replace");
        if (dealt && pane) {
            const ImGuiID rows = cardControlsTable(pane);
            const StatesPage page{window, {}}; // for its text()
            // Before each press that may write: the fixture's card is the one shown, and no other is in a slot.
            auto onFixture = [&](const std::string& press, const std::string& expected) {
                // After a swap outside the menu only the wrapped path shows the new card. The field still holds image.
                const bool shown = cards[0].present && expected == cards[0].path && !cards[1].present &&
                                   (expected == image ? page.text().find(image) : packed(page.text()).find(packed(expected)))
                                       != std::string::npos;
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
                if (setField(path) && onFixture("Import", image)) {
                    press(pane, ImHashStr(tr("Import"), 0, ImHashStr("mcs", 0, rows)), "Import");
                }
                expect(modalOpen("Replace"), "Import asks about the save of that name");
            };
            auto answer = [&](const char* button, const std::string& expected) {
                const bool asked = modalOpen("Replace");
                if (asked && onFixture(button, expected)) {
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

            const std::string incoming = scratch + "/incoming.mcs", save = writeSave(incoming, a, 'n');
            remember();
            auto keptCard = [&](const std::string& what) {
                expectSameCard("after " + what);
                expect(versions() == count, (what + " adds no backup").c_str());
            };
            const int latest = 0;
            const ImGuiID backups = ImHashStr("backups", 0, rows);
            press(pane, ImHashStr(tr("Latest"), 0, ImHashData(&latest, sizeof latest, backups)), "Latest");
            if (onFixture("Restore selected backup", image)) {
                press(pane, ImHashStr(tr("Restore selected backup"), 0, rows), "Restore selected backup");
            }
            checkDialogCancel(page, joystick, pane, SAVES, "Restore card", keptCard);
            if (modalOpen("Restore card")) {
                ImGuiWindow* question = ImGui::GetTopMostPopupModal();
                press(question, question->GetID(tr("Cancel")), "Cancel");
            }
            expect(!modalOpen("Restore card"), "Cancel closes Restore card");
            keptCard("Cancel");

            importFrom(incoming);
            expectSameCard("while Replace is asked");
            expect(versions() == count, "no version is added while Replace is asked");

            answer("Keep the one on the card", image);
            expectSameCard("after Keep the one on the card");
            expect(versions() == count, "Keep the one on the card adds no version");
            expect(!searchTestCardMessage(false).empty(), "Keep the one on the card leaves a message that is no failure");

            // The same row among Search's results. Its description alone has the word, so the page is drawn a second
            // time for it: the question is the first drawing's, and stays open.
            const std::string previousQuery = opt::query;
            searchTestShowCard(0); // no message yet
            showSetupSection(SEARCH);
            snprintf(opt::query, sizeof opt::query, ".mcs");
            draw();
            draw();
            const ImGuiID found = ImHashStr("##rows0", 0, ImHashStr("saves", 0, pane->GetID("##descriptions")));
            press(pane, ImHashStr(tr("Import"), 0, ImHashStr("mcs", 0, found)), "Import among Search's results");
            expect(modalOpen("Replace"), "Import among Search's results asks about the save of that name");
            if (modalOpen("Replace")) {
                ImGuiWindow* question = ImGui::GetTopMostPopupModal();
                expect(question->PopupId == ImHashStr("Replace", 0, pane->GetID("saves")), "the first drawing asks it");
                press(question, question->GetID(tr("Keep the one on the card")), "Keep the one on the card over Search");
            }
            const std::string kept1 = searchTestCardMessage(false), text = page.text();
            expect(!modalOpen("Replace") && !kept1.empty() && text.find(kept1) != std::string::npos &&
                       text.find(kept1, text.find(kept1) + 1) == std::string::npos,
                   "the answer closes the question, and Search shows its message once");
            expectSameCard("after Keep the one on the card in Search");
            snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
            jumpToRow({SAVES, "", "", "Memory cards", "Saves", "", "", ""}, draw);

            const int row = 0;
            const ImGuiID rowOfA = ImHashStr(a.c_str(), 0, ImHashData(&row, sizeof row, ImHashStr("saves", 0, rows)));
            press(pane, rowOfA, "the row of A");
            expect(searchTestSavePath(0).find(a + ".mcs") != std::string::npos, "choosing the row picks A before Import");
            importFrom(incoming);
            checkDialogCancel(page, joystick, pane, SAVES, "Replace", [&](const std::string& what) {
                keptCard(what);
                expect(searchTestCardMessage(false) == tr("Nothing imported"), (what + " reports nothing imported").c_str());
            });
            answer("Replace", image);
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
            writeSave(blocked, a, 'z');
            remember();
            expect(saveOn(memory, a) == block('n') && saveOn(file, a) == block('n'),
                   "the A to import differs from the card's");
            expect(SDL_CreateDirectory(inTheWay.c_str()), "put a folder in the image's way");
            importFrom(blocked);
            answer("Replace", image);
            expectSameCard("after a Replace that cannot be written");
            expect(!searchTestCardMessage(true).empty(), "a Replace that cannot be written leaves a failure's message");

            // The same file goes in without the folder: nothing else had stopped it.
            expect(SDL_RemovePath(inTheWay.c_str()), "take the folder out of the image's way");
            importFrom(blocked);
            answer("Replace", image);
            expect(saveOn(inMemory(), a) == block('z') && bytes(image) == inMemory(),
                   "the same Replace is written once the folder is gone");

            remember();
            auto expectFailure = [&](const std::string& what) {
                const std::string failure = searchTestCardMessage(true);
                expect(!failure.empty() && page.text().find(failure) != std::string::npos,
                       (what + " shows a failure message").c_str());
            };
            auto refuseChange = [&](const std::string& what) {
                answer("Replace", image);
                keptCard(what);
                expect(saveOn(inMemory(), a) == block('z') && saveOn(inMemory(), b) == block('B'),
                       (what + " keeps both saves").c_str());
                expectFailure(what);
            };

            importFrom(incoming);
            writeSave(incoming, a, 'y');
            refuseChange("Replace with different contents under A's name");

            importFrom(incoming);
            expect(SDL_RemovePath(incoming.c_str()), "remove the incoming file while Replace is open");
            refuseChange("Replace with the file gone");

            writeSave(incoming, a, 'n');
            importFrom(incoming);
            expect(SDL_RemovePath(incoming.c_str()) && SDL_CreateDirectory(incoming.c_str()),
                   "put a folder at the incoming file's path");
            refuseChange("Replace with an unreadable file");
            expect(SDL_RemovePath(incoming.c_str()), "remove the folder at the incoming file's path");

            // Even a byte-for-byte copy is a different card image.
            const std::string other = scratch + "/other.mcd";
            expect(SDL_SaveFile(other.c_str(), file.data(), file.size()), "copy the fixture's card to another image");
            writeSave(incoming, a, 'n');
            importFrom(incoming);
            insert(other);
            expect(inMemory() == memory && versions() == 0, "the other image has the same saves and no backups");
            answer("Replace", other);
            expectFailure("Replace with another image inserted");
            expectSameCard("with the other image inserted");
            expect(bytes(other) == file && versions() == 0, "the other image and its backup history are unchanged");
            insert(image);
            keptCard("putting the original image back");

            // Replace asked about A. The same path now holds a valid save for B.
            importFrom(incoming);
            writeSave(incoming, b, 'x');
            refuseChange("Replace when the file changes from A to B");

            importFrom(incoming);
            answer("Replace", image);
            expect(saveOn(inMemory(), a) == block('z') && saveOn(inMemory(), b) == block('x') && bytes(image) == inMemory(),
                   "a fresh Import asks about B and replaces B alone");
            expect(!searchTestCardMessage(false).empty() && versions() == count + 1 &&
                       bytes(image + ".backups/" + kept[0].name) == file,
                   "the fresh Replace succeeds and keeps the previous image once");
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

// Controls > Button bindings as it was drawn last: a name's box, where the name ends, its colour (sections.cpp).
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

// Text vertices include the font's side bearing and one pixel of rounding.
bool atBindingRight(const BindingName& at) {
    const float edge = at.right - ImGui::GetStyle().FramePadding.x;
    return at.name >= edge - ImGui::GetFontSize() * 0.4f && at.name <= edge + 1.0f;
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
    expect(atBindingRight(button[0]) && atBindingRight(button[1]), (shown + "reset names are right-aligned").c_str());
}

// Controls > Button bindings is an even grid at every size and in every language: the boxes of a column have one left
// edge and one width, all boxes one height, the rows one distance, and no box cuts its name. Each name ends at its box's
// right edge under its heading, and is purple exactly where it is not the default.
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
            return key == SDL_SCANCODE_UNKNOWN ? "-" : trc("key", padKeyDisplayName(key));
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
                    const float inset = ImGui::GetStyle().FramePadding.x;
                    BindingName first[PAD_KEYS + 1];
                    bool drawn = true, edge = true, colour = true, headed = true;
                    for (int column = 0; column <= PAD_KEYS; ++column) {
                        const char* table = layout == 1 && column == PAD_KEYS ? "pad" : "keys";
                        for (int button = 0; button < PAD_BUTTONS; ++button) {
                            drawn &= focusBinding(window, bindingBoxId(table, button, column), button, column);
                            const BindingName at = bindingName(button, column), heading = bindingName(-1, column);
                            if (button == 0) first[column] = at;
                            edge &= near(at.left, first[column].left) && near(at.right, first[column].right) &&
                                    atBindingRight(at);
                            if (heading.shown) headed &= near(heading.name, at.right - inset);
                            const bool changed = button == cross && column == 1; // (the long name)
                            colour &= (at.color == first[0].color) != changed;
                        }
                        const BindingName heading = bindingName(-1, column);
                        headed &= layout != 2 || !heading.shown;
                    }
                    expect(drawn, (shown + "every button has its boxes").c_str());
                    expect(edge, (shown + "the names end at their boxes' right edge").c_str());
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

// Rows with several boxes line up cleanly on every page, across all ten languages, six window sizes and four text
// scales: every box and text inside the pane, every line of boxes starting and ending at one pair of edges (1 px),
// path fields and button columns aligned across each page, plain values aligned with dropdown text, and no button
// name cut.
void checkRowBoxes() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        auto saveSetting = [](const char* key) -> std::optional<std::string> {
            const char* v = settingsGet(key);
            return v ? std::optional<std::string>(v) : std::nullopt;
        };
        const auto prevScale = saveSetting("menu_font_scale");
        const auto prevMode = saveSetting("menu_mode");
        const auto prevShaderDir = saveSetting("present_shader_dir");
        const int prevLang = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
        const float prevUnit = skin::unit();
        settingsSet("menu_mode", "advanced");
        settingsSet("present_shader_dir", "./build/ui-search-no-shader-folder");

        resetSearchTestMenu();
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(searchTestToggleFrame(window) != -1, "F1 opens settings for row box check");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);

        struct PageCheck {
            int section;
            const char* category;
            const char* name;
            std::vector<const char*> mustSee;
            bool alignPathCols = false;
            bool simple = false;
        };
        const PageCheck pages[] = {
            {SAVES, nullptr, "Saves",
             {"New save", "Last load", "Last save", "Image", "Backups", "Saves", "Single save", "Save folder"}, true, false},
            {SAVES, nullptr, "Saves (Simple)",
             {"New save", "Last load", "Last save", "Image", "Backups", "Saves", "Single save", "Save folder"}, true, true},
            {DISPLAY, "Shaders", "Display > Shaders", {"Shader folder", "Shader"}, true, false},
            {DISPLAY, "Shaders", "Display > Shaders (Simple)", {"Shader folder"}, false, true},
            {DISPLAY, "Performance", "Display > Performance > Diagnostics", {"Performance log", "Diagnostic ZIP", "Underruns"}, false, false},
            {LANGUAGE, "Translation sources", "Language > Translation sources", {"Text images", "Text packs"}, false, false},
            {PACKS, "Pack folders", "Packs > Pack folders", {"Texture pack", "Beetle PSX pack", "HUD packs", "Portrait packs", "Sprite packs", "Glyph packs"}, true, false},
            {PACKS, "For pack makers", "Packs > For pack makers", {"Discovery", "Uncompressed discovery PNGs"}, false, false},
            {SYSTEM, "Discs and BIOS", "System > Discs and BIOS", {"Current disc", "Other disc", "BIOS (kanji)"}, true, false},
            {SYSTEM, "This menu", "System > This menu", {"Settings file"}, false, false},
            {AUDIO, "Sound", "Audio > Sound", {"Output"}, false, false},
#ifndef VERSION_JP
            {AUDIO, "Japanese audio", "Audio > Japanese audio", {"Japanese Disc 1", "Japanese Disc 2"}, true, false},
#endif
            {GAMEPLAY, "60 Hz & motion", "Gameplay > 60 Hz & motion", {"60 Hz fields"}, false, false},
            {DISPLAY, "Effects", "Display > Effects", {engineThis() == ENGINE_ORIGINAL ? "Engine" : "HD-2D preset"}, false, false},
            {CONTROLS, "Vibration", "Controls > Vibration", {"Vibration strength"}, false, false},
            {CONTROLS, "Camera stick", "Controls > Camera stick", {"Horizontal speed", "Vertical speed"}, false, false},
            {GAMEPLAY, "Difficulty", "Gameplay > Difficulty", {"Reset difficulty"}, false, false},
            {GAMEPLAY, "Encounters and rewards", "Gameplay > Encounters and rewards", {"Reset rewards"}, false, false},
            {GAMEPLAY, "Cheats", "Gameplay > Cheats", {"Turn cheats off"}, false, false},
        };

        auto near = [](float a, float b, float tol = 1.0f) { return fabsf(a - b) <= tol; };
        const int sizes[][2] = {{1920, 1080}, {1440, 1080}, {1280, 800}, {960, 720}, {640, 480}, {2400, 1080}};
        int stackedTextPacks = 0;
        int combosChecked = 0;
        int faultLimit = 40;

        for (const auto& size : sizes) {
            for (int code = 0; code < l10nLanguageCount(); ++code) {
                l10nSetLanguage(code);
                for (int percent : {75, 85, 100, 150}) {
                    settingsSetInt("menu_font_scale", percent);
                    SDL_SetWindowSize(window, size[0], size[1]);
                    settingsSet("menu_mode", "advanced");
                    for (int i = 0; i < 2; ++i) searchTestToggleFrame(window);
                    const std::string tag = std::to_string(size[0]) + "x" + std::to_string(size[1]) + " " +
                                            l10nLanguageCode(code) + " " + std::to_string(percent) + "%: ";
                    bool allOk = true;
                    std::string firstFault;
                    auto fail = [&](const std::string& msg) {
                        allOk = false;
                        if (firstFault.empty()) firstFault = msg;
                        if (faultLimit > 0) {
                            --faultLimit;
                            fprintf(stderr, "checkRowBoxes fault: %s%s\n", tag.c_str(), msg.c_str());
                        }
                    };

                    for (const PageCheck& page : pages) {
                        settingsSet("menu_mode", page.simple ? "simple" : "advanced");
                        showSetupSection(page.section);
                        if (page.section == DISPLAY && page.category && !strcmp(page.category, "Performance"))
                            opt::openSubmenu(DISPLAY, {"diagnostics", "Diagnostics"});
                        else if (page.category != nullptr) opt::openCategory(page.section, page.category);
                        else opt::clearSubmenu(page.section);
                        searchTestToggleFrame(window); // switch section/category and reset scroll

                        ImGuiWindow* pane = GImGui->NavWindow;
                        if (pane == nullptr) {
                            fail(std::string(page.name) + ": no content pane");
                            continue;
                        }
                        const float gap = ImGui::GetStyle().ItemSpacing.x;
                        const float padX2 = ImGui::GetStyle().FramePadding.x * 2.0f;
                        const float padY2 = ImGui::GetStyle().FramePadding.y * 2.0f;
                        const float lineH = ImGui::GetTextLineHeight();
                        const float fontSz = ImGui::GetFontSize();

                        std::map<std::string, opt::SearchTestRowLayout> bestRow;
                        auto mergeCapture = [&]() {
                            for (const opt::SearchTestRowLayout& r : opt::searchTestRowLayouts) {
                                // Validate visible boxes and text on every scroll step so partially scrolled rows are covered too.
                                const std::string rowId = std::string(page.name) + " / " + (r.label.empty() ? "<nameless>" : r.label);
                                if (r.hasText && (r.textMinX < r.paneLeft - 1.5f || r.textMaxX > r.paneRight + 1.5f)) {
                                    fail(rowId + ": text [" + std::to_string(r.textMinX) + ", " + std::to_string(r.textMaxX) +
                                         "] outside pane [" + std::to_string(r.paneLeft) + ", " + std::to_string(r.paneRight) + "]");
                                }
                                if (r.hasPlainValue && r.hasText && !r.plainWrapped && r.boxes.empty()) {
                                    if (r.textMaxX > r.plainExpectedRight + 2.0f || r.textMaxX < r.plainExpectedRight - fontSz * 1.5f) {
                                        fail(rowId + ": plain value ends at " + std::to_string(r.textMaxX) +
                                             ", expected " + std::to_string(r.plainExpectedRight));
                                    }
                                }
                                // Group visible boxes into horizontal lines (same y0 within 2 px).
                                struct Line {
                                    float y0 = 0;
                                    std::vector<opt::SearchTestBox> items;
                                };
                                std::vector<Line> lines;
                                for (const opt::SearchTestBox& b : r.boxes) {
                                    if (b.x0 < r.paneLeft - 1.0f || b.x1 > r.paneRight + 1.0f) {
                                        fail(rowId + ": box [" + std::to_string(b.x0) + ", " + std::to_string(b.x1) +
                                             "] outside pane [" + std::to_string(r.paneLeft) + ", " + std::to_string(r.paneRight) + "]");
                                    }
                                    if (b.isButton && !b.label.empty()) {
                                        const float bw = b.x1 - b.x0, bh = b.y1 - b.y0;
                                        if (!b.wrapped) {
                                            const float need = drawnWidth(b.label.c_str()) + padX2;
                                            if (need > bw + 1.0f) {
                                                fail(rowId + ": button '" + b.label + "' needs " + std::to_string(need) +
                                                     " > width " + std::to_string(bw));
                                            }
                                        } else {
                                            if (b.wrappedLines.empty()) fail(rowId + ": wrapped button '" + b.label + "' has no lines");
                                            for (const std::string& wl : b.wrappedLines) {
                                                const float need = drawnWidth(wl.c_str()) + padX2;
                                                if (need > bw + 1.0f) {
                                                    fail(rowId + ": wrapped button line '" + wl + "' needs " + std::to_string(need) +
                                                         " > width " + std::to_string(bw));
                                                }
                                            }
                                            if ((float)b.wrappedLines.size() * lineH + padY2 > bh + 1.5f) {
                                                fail(rowId + ": wrapped button '" + b.label + "' height " + std::to_string(bh) + " too short");
                                            }
                                        }
                                    }
                                    bool placed = false;
                                    for (Line& ln : lines) {
                                        if (fabsf(ln.y0 - b.y0) <= 2.0f) {
                                            ln.items.push_back(b);
                                            placed = true;
                                            break;
                                        }
                                    }
                                    if (!placed) lines.push_back({b.y0, {b}});
                                }
                                for (Line& ln : lines) {
                                    std::sort(ln.items.begin(), ln.items.end(),
                                              [](const opt::SearchTestBox& a, const opt::SearchTestBox& b) { return a.x0 < b.x0; });
                                    const bool inFull = r.fullRow && ln.y0 >= r.fullRowY - 1.0f;
                                    const float expL = inFull ? r.fullLeft : r.colLeft;
                                    const float expR = inFull ? r.fullRight : r.colRight;
                                    const bool soloCombo = ln.items.size() == 1 && ln.items[0].isCombo;
                                    const bool prefixLine = r.label == "Text images" && ln.items.size() == 2 && !ln.items[0].isButton &&
                                                            ln.items[1].isButton;
                                    const bool prefixOnlyInput = r.label == "Text images" && ln.items.size() == 1 && !ln.items[0].isButton &&
                                                                 ln.items[0].x0 > expL + 2.0f;
                                    const bool reservedThird =
                                        r.hasPathLine && r.pathExtraReserved &&
                                        ((r.pathOneLine && ln.items.size() == 3) ||
                                         (!r.pathOneLine && ln.items.size() == 2 && ln.items[0].isButton && ln.items[1].isButton));
                                    const float lineExpR = reservedThird ? (expR - r.pathExtraWidth - gap) : expR;

                                    if (soloCombo) {
                                        // (One wider than its column starts further left, on its label's line.)
                                        const float comboL = inFull ? expL : std::min(expL, r.reachLeft);
                                        if (!near(ln.items[0].x1, expR, 1.5f) || ln.items[0].x0 < comboL - 1.5f) {
                                            fail(rowId + ": combo [" + std::to_string(ln.items[0].x0) + ", " +
                                                 std::to_string(ln.items[0].x1) + "] vs [" + std::to_string(comboL) + ", " +
                                                 std::to_string(expR) + "]");
                                        }
                                    } else if (prefixLine || prefixOnlyInput) {
                                        if (ln.items.front().x0 < expL - 1.5f || !near(ln.items.back().x1, expR, 1.5f)) {
                                            fail(rowId + ": prefixed path line [" + std::to_string(ln.items.front().x0) + ", " +
                                                 std::to_string(ln.items.back().x1) + "] vs right " + std::to_string(expR));
                                        }
                                    } else {
                                        if (!near(ln.items.front().x0, expL, 1.5f) || !near(ln.items.back().x1, lineExpR, 1.5f)) {
                                            fail(rowId + ": line [" + std::to_string(ln.items.front().x0) + ", " +
                                                 std::to_string(ln.items.back().x1) + "] vs expected [" +
                                                 std::to_string(expL) + ", " + std::to_string(lineExpR) + "]");
                                        }
                                        // Equal widths for side-by-side Rule 2 action button lines (non-path rows).
                                        bool allBtns = ln.items.size() >= 2 && !r.hasPathLine;
                                        for (const auto& it : ln.items) allBtns &= it.isButton;
                                        if (allBtns) {
                                            const float w0 = ln.items[0].x1 - ln.items[0].x0;
                                            for (size_t k = 1; k < ln.items.size(); ++k) {
                                                const float wk = ln.items[k].x1 - ln.items[k].x0;
                                                if (!near(wk, w0, 2.0f)) {
                                                    fail(rowId + ": action button widths differ (" + std::to_string(w0) +
                                                         " vs " + std::to_string(wk) + ")");
                                                }
                                            }
                                        }
                                    }
                                    for (size_t k = 0; k + 1 < ln.items.size(); ++k) {
                                        if (ln.items[k + 1].x0 < ln.items[k].x1 + gap - 1.5f) {
                                            fail(rowId + ": boxes overlap/too close (" + std::to_string(ln.items[k].x1) +
                                                 " vs " + std::to_string(ln.items[k + 1].x0) + ")");
                                        }
                                    }
                                }
                                // Keep the richest capture of each row (the scroll step where the most boxes/text are visible).
                                auto it = bestRow.find(r.label);
                                const bool better = it == bestRow.end() ||
                                                    r.boxes.size() > it->second.boxes.size() ||
                                                    (r.boxes.size() == it->second.boxes.size() && r.pathVisible && !it->second.pathVisible) ||
                                                    (r.boxes.size() == it->second.boxes.size() && r.hasText && !it->second.hasText);
                                if (better) bestRow[r.label] = r;
                            }
                        };

                        // Scroll through the entire page so every row is drawn unclipped at least once.
                        for (float sy = 0.0f;;) {
                            pane->Scroll.y = sy;
                            pane->ScrollTarget.y = FLT_MAX;
                            if (sy == 0.0f) searchTestToggleFrame(window); // settle row widths and ScrollMax at top
                            opt::searchTestRowLayouts.clear();
                            opt::searchTestCaptureRows = true;
                            searchTestToggleFrame(window);
                            opt::searchTestCaptureRows = false;
                            mergeCapture();
                            pane = GImGui->NavWindow;
                            if (pane == nullptr) break;
                            const float maxScroll = pane->ScrollMax.y;
                            if (sy >= maxScroll - 0.5f) break;
                            const float stepY = std::max(32.0f, pane->InnerRect.GetHeight() * 0.65f);
                            sy = std::min(maxScroll, sy + stepY);
                        }

                        // Verify every expected row was seen, and verify cross-row alignment on the page.
                        for (const char* need : page.mustSee) {
                            auto it = bestRow.find(need);
                            if (it == bestRow.end() || (it->second.boxes.empty() && !it->second.hasText)) {
                                fail(std::string(page.name) + ": missing visible row '" + need + "'");
                            }
                        }
                        if (page.alignPathCols) {
                            const opt::SearchTestRowLayout* ref = nullptr;
                            for (const auto& kv : bestRow) {
                                const opt::SearchTestRowLayout& r = kv.second;
                                if (!r.pathVisible) continue;
                                if (ref == nullptr) {
                                    ref = &r;
                                    continue;
                                }
                                const float refL = ref->fullRow ? ref->fullLeft : ref->colLeft;
                                const float refR = ref->fullRow ? ref->fullRight : ref->colRight;
                                const float curL = r.fullRow ? r.fullLeft : r.colLeft;
                                const float curR = r.fullRow ? r.fullRight : r.colRight;
                                if (!near(refL, curL, 1.5f) || !near(refR, curR, 1.5f)) continue;
                                if (ref->pathOneLine == r.pathOneLine) {
                                    if (!near(ref->pathFieldX1, r.pathFieldX1, 1.5f)) {
                                        fail(std::string(page.name) + ": path fields '" + ref->label + "' (" +
                                             std::to_string(ref->pathFieldX1) + ") vs '" + r.label + "' (" +
                                             std::to_string(r.pathFieldX1) + ")");
                                    }
                                    if (ref->pathBrowseX1 > ref->pathBrowseX0 && r.pathBrowseX1 > r.pathBrowseX0 &&
                                        (!near(ref->pathBrowseX0, r.pathBrowseX0, 1.5f) ||
                                         !near(ref->pathBrowseX1, r.pathBrowseX1, 1.5f))) {
                                        fail(std::string(page.name) + ": Browse... columns '" + ref->label + "' vs '" + r.label + "'");
                                    }
                                    if (ref->pathUseX1 > ref->pathUseX0 && r.pathUseX1 > r.pathUseX0 &&
                                        (!near(ref->pathUseX0, r.pathUseX0, 1.5f) ||
                                         !near(ref->pathUseX1, r.pathUseX1, 1.5f))) {
                                        fail(std::string(page.name) + ": Use columns '" + ref->label + "' vs '" + r.label + "'");
                                    }
                                }
                            }
                        }
                        if (page.section == DISPLAY && page.category != nullptr && strcmp(page.category, "Performance") == 0) {
                            auto a = bestRow.find("Performance log"), b = bestRow.find("");
                            if (a != bestRow.end() && b != bestRow.end() && !a->second.boxes.empty() && !b->second.boxes.empty()) {
                                if (!near(a->second.boxes[0].x0, b->second.boxes[0].x0, 1.5f) ||
                                    !near(a->second.boxes[0].x1, b->second.boxes[0].x1, 1.5f)) {
                                    fail("Display > Performance: Start recording and Save diagnostic ZIP edges differ");
                                }
                            }
                        }
                        if (page.section == LANGUAGE && page.category != nullptr &&
                            strcmp(page.category, "Translation sources") == 0) {
                            auto tp = bestRow.find("Text packs");
                            if (tp != bestRow.end() && tp->second.fullRow) ++stackedTextPacks;
                            auto ti = bestRow.find("Text images");
                            if (ti != bestRow.end()) {
                                // Check Disc 1 and Disc 2 prefixed path lines align with each other.
                                std::vector<std::pair<opt::SearchTestBox, opt::SearchTestBox>> discPairs;
                                std::vector<opt::SearchTestBox> sorted = ti->second.boxes;
                                std::sort(sorted.begin(), sorted.end(), [](const auto& x, const auto& y) {
                                    return fabsf(x.y0 - y.y0) > 2.0f ? x.y0 < y.y0 : x.x0 < y.x0;
                                });
                                for (size_t i = 0; i + 1 < sorted.size(); ++i) {
                                    if (fabsf(sorted[i].y0 - sorted[i + 1].y0) <= 2.0f && !sorted[i].isButton && sorted[i + 1].isButton) {
                                        discPairs.push_back({sorted[i], sorted[i + 1]});
                                    }
                                }
                                if (discPairs.size() == 2) {
                                    if (!near(discPairs[0].first.x0, discPairs[1].first.x0, 1.5f) ||
                                        !near(discPairs[0].first.x1, discPairs[1].first.x1, 1.5f) ||
                                        !near(discPairs[0].second.x0, discPairs[1].second.x0, 1.5f) ||
                                        !near(discPairs[0].second.x1, discPairs[1].second.x1, 1.5f)) {
                                        fail("Translation sources: Disc 1 and Disc 2 fields/Use buttons do not align");
                                    }
                                }
                            }
                        }
                    }

                    ++combosChecked;
                    expect(allOk, (tag + "every row's boxes and values line up cleanly").c_str());
                }
            }
        }
        expect(combosChecked == 6 * l10nLanguageCount() * 4, "checkRowBoxes ran all 6 sizes x 10 languages x 4 text scales");
        expect(stackedTextPacks > 0, "Text packs stacks to full width when its labels exceed column 1");

        opt::searchTestCaptureRows = false;
        opt::searchTestRowLayouts.clear();
        l10nSetLanguage(prevLang);
        if (prevScale) settingsSet("menu_font_scale", prevScale->c_str());
        else settingsUnset("menu_font_scale");
        if (prevMode) settingsSet("menu_mode", prevMode->c_str());
        else settingsUnset("menu_mode");
        if (prevShaderDir) settingsSet("present_shader_dir", prevShaderDir->c_str());
        else settingsUnset("present_shader_dir");
        for (int s = 0; s < SECTION_COUNT; ++s) opt::clearSubmenu(s);
        resetSearchTestMenu();
        skin::setUnit(prevUnit);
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

            // Reset gives Start's key back to the region's confirm button. Only a new press should open Bind.
            padResetKeys();
            const int confirm = padJapaneseControls() ? circle : cross;
            const SDL_Scancode held = padDefaultKey(confirm, 0);
            expect(!strcmp(padButtonName(start), "start"), "the button of the held reset key is the one it names");
            padSetKey(start, 0, held);
            padSetKey(confirm, 0, padDefaultKey(start, 0));
            focus(confirm, 0);
            const SDL_Keycode code = SDL_GetKeyFromScancode(held, SDL_KMOD_NONE, true);
            pushKey(window, held, code, true);
            draw(6);
            expect(padKey(confirm, 0) == held && !capturing() && !modalOpen("Bind"),
                   "the key held for the reset is no press of the button it now belongs to");
            pushKey(window, held, code, false);
            draw(3);
            expect(padKey(confirm, 0) == held && !capturing() && !modalOpen("Bind"), "nor is letting it go");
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

            // Button bindings' own description fits in the help box now that key lines are no longer appended to it;
            // open Gameplay > Difficulty, which overflows both the pane and the help box at 480x240.
            showSetupSection(GAMEPLAY);
            opt::openCategory(GAMEPLAY, "Difficulty");
            draw(2);
            pane = g.NavWindow;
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

            showSetupSection(CONTROLS);
            opt::openCategory(CONTROLS, "Camera stick");
            draw(2);
            const ImGuiID camera = ImHashStr("##rows0", 0, pane->GetID("controls"));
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
ImGuiWindow* drawSliderPage(Rows rows, std::string* description = nullptr) {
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
    if (description) *description = help.finish();
    else help.finish();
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

#ifdef XG_UI_SEARCH_SHADER_PROBE
// Drive the two Mixed teams pages with a small catalogue and already chosen saves.
// The editor still adds enemies, reads the item blocks and encodes each draft.
struct MixedTeams {
    int role = -1; // local, or the online side (host 0, guest 1)
    int enemy = 0;
    int combo = -1, index = 0;
    std::set<int> parties, pickers;
    uint8_t saves[2][CARD_BLOCK]{};
    std::string code;
};
MixedTeams* mixedTeams;

struct MinigameLaunch {
    bool disc1;
    int calls, kind, game, terms;
    const int* party;
    int fromSave;
};
MinigameLaunch* minigameLaunch;

constexpr XgVersusFormation testFormations[] = {{23, 4, 1, "Test pair"}, {71, 9, 2, "Test trio"}};

struct PracticeLaunch {
    bool scanning = true;
    bool emptyDisc = false, partyOk = true, available = true, accept = true;
    bool inMatch = false, practice = false;
    XgPartyRecord party{};
    int panels = 0;
    bool playerOne = false;
    int practiceStarts = 0, savedStarts = 0, kind = 0, resumes = 0, quits = 0;
    int table = 0, config = 0;
    bool fromPanel = false;

    int start(int t, int c, const XgPartyRecord* record) {
        table = t;
        config = c;
        fromPanel = record && !memcmp(record, &party, sizeof party);
        return accept;
    }
};
PracticeLaunch* practiceLaunch;

void checkMinigameStart() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const KeepSettings keep{"minigame", "minigame_side1", "minigame_side2", "minigame_player1",
                                "minigame_player2", "minigame_cards_opponent", "minigame_level"};
        const auto page = opt::pg;
        MinigameLaunch launch{};
        minigameLaunch = &launch;
        ImGuiLastItemData start;
        auto draw = [&] {
            return drawSliderPage([&] {
                arenaSection(ArenaPart::Minigames, [] {});
                start = GImGui->LastItemData; // Start ends the local page.
            });
        };
        auto press = [&](int game, int first, int second, bool disc1 = true) {
            settingsSet("minigame", pcMinigameId(game));
            settingsSetInt("minigame_side1", first);
            settingsSetInt("minigame_side2", second);
            launch = {};
            launch.disc1 = disc1;
            const ImGuiID part = draw()->GetID(static_cast<int>(ArenaPart::Minigames));
            const ImGuiID id = ImHashStr(tr("Start"), 0, ImHashStr("arena", 0, part));
            const bool disabled = (start.ItemFlags & ImGuiItemFlags_Disabled) != 0;
            expect(start.ID == id && disabled == !disc1,
                   disc1 ? "Start is enabled with Disc 1" : "Rock-paper-scissors disables Start without Disc 1");
            clickAt(window, start.Rect.GetCenter(), draw);
            if (!disc1) {
                expect(launch.calls == 0, "pressing disabled Start requests no match");
            } else {
                expect(launch.calls == 1 && launch.kind == ARENA_MATCH_MINIGAME && launch.game == game &&
                           launch.party == nullptr && launch.fromSave == 1,
                       "Start requests the selected local minigame once");
            }
        };

        constexpr int player = MINIGAME_SEAT_PLAYER, com = MINIGAME_SEAT_COM;
        const struct { int first, second, terms; } seats[] = {
            {player, com, 0}, {player, player, 16}, {com, com, 32}, {com, player, 48},
        };
        for (bool saved : {false, true}) {
            settingsSetInt("minigame_player1", saved ? 3 : -1);
            settingsSetInt("minigame_player2", saved ? 6 : -1);
            if (!saved) press(MINIGAME_RPS, player, com, false);
            for (const auto& s : seats) {
                press(MINIGAME_RPS, s.first, s.second);
                char description[160];
                snprintf(description, sizeof description, "Rock-paper-scissors %s/%s %s saved characters, terms %d, expected %d",
                         s.first == player ? "player" : "COM", s.second == player ? "player" : "COM",
                         saved ? "with" : "without", launch.terms, s.terms);
                expect(pcMinigameValid(MINIGAME_RPS, launch.terms) && launch.terms == s.terms, description);
            }
        }

        // The same saved choices apply on each side that has a character row.
        settingsSetInt("minigame_cards_opponent", 2);
        settingsSetInt("minigame_level", 1);
        for (int game : {MINIGAME_CARDS, MINIGAME_METRONOME, MINIGAME_POP, MINIGAME_BALLOONS}) {
            press(game, player, game == MINIGAME_CARDS ? com : player);
            const int second = game == MINIGAME_METRONOME ? -1 : 6;
            expect(pcMinigameValid(game, launch.terms) && MINIGAME_TERMS_CHARACTER(launch.terms, 0) == 3 &&
                       MINIGAME_TERMS_CHARACTER(launch.terms, 1) == second &&
                       pcMinigameOpponent(launch.terms) == pcMinigameOpponentSetting(game),
                   (std::string(pcMinigameId(game)) + " keeps the chosen characters and opponent or level").c_str());
        }
        // With no saved choices the card table still names both characters shown in its rows.
        settingsSetInt("minigame_player1", -1);
        settingsSetInt("minigame_player2", -1);
        press(MINIGAME_CARDS, player, com);
        expect(pcMinigameValid(MINIGAME_CARDS, launch.terms) && MINIGAME_TERMS_CHARACTER(launch.terms, 0) == 0 &&
                   MINIGAME_TERMS_CHARACTER(launch.terms, 1) == MINIGAME_CHARACTERS + 2,
               "the card game starts with the leader and the selected opponent");
        minigameLaunch = nullptr;
        opt::opened(false);
        opt::pg = page;
    });
}
#endif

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
        showSetupSection(CONTROLS);
        opt::openCategory(CONTROLS, "Camera stick");
        draw();
        draw();
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && opt::inCategory(CONTROLS), "show Camera stick for a mouse drag");
        if (pane) {
            const ImGuiID camera = ImHashStr("##rows0", 0, pane->GetID("controls"));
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
            expect(draw() == CONTROLS && unchanged(), "reopen Controls at the dragged speed");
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
        const char* keys[] = {"menu_mouse", "menu_mode", "menu_font_scale", "encounter_rate"};
        std::optional<std::string> saved[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) saved[i] = value;
        }
        settingsSetInt("menu_mouse", 1);
        settingsSet("menu_mode", "full");
        settingsSetInt("menu_font_scale", 150);
        expect(SDL_SetWindowSize(window, 480, 216), "size the dummy window for scrolling Encounters and rewards");
        resetSearchTestMenu();
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        expect(searchTestToggleFrame(window) != -1, "F1 opens settings for Encounters and rewards");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
        auto draw = [&](int frames = 1) {
            for (int i = 0; i < frames; ++i) searchTestToggleFrame(window);
        };
        // The category's sliders: Random encounters, then the rewards, Random EXP first.
        enum { ENCOUNTERS, RANDOM_EXP };
        auto rates = [] {
            std::array<int, 1 + GAMEPLAY_REWARD_COUNT> values{pcGameplayEncounterRate()};
            for (int i = 0; i < GAMEPLAY_REWARD_COUNT; ++i) values[1 + i] = pcGameplayRewardMultiplier(i);
            return values;
        };
        ImGuiContext& g = *GImGui;
        for (ImGuiKey key : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight}) {
            // A horizontal move can clear focus. Start every case on the first slider at the top.
            settingsSetInt("encounter_rate", 100);
            showSetupSection(GAMEPLAY);
            opt::openCategory(GAMEPLAY, "Encounters and rewards");
            draw(5);
            const MenuTouch mouse{window, std::string("Random encounters ") + ImGui::GetKeyName(key) + " - "};
            ImGuiWindow* pane = g.NavWindow;
            mouse.check(pane && opt::inCategory(GAMEPLAY) && pane->ScrollMax.y > 0,
                        "open scrollable Encounters and rewards");
            if (!pane) continue;
            const ImGuiID table = ImHashStr("##rows0", 0, pane->GetID("gameplay"));
            auto slider = [&](int row) {
                if (row == ENCOUNTERS) return ImHashStr("##encounter_rate", 0, table);
                const int id = 100 + row - RANDOM_EXP; // (sections.cpp's PushID)
                return ImHashStr("##reward", 0, ImHashData(&id, sizeof(id), table));
            };
            auto focused = [&] {
                return g.NavWindow == pane && g.NavId == slider(ENCOUNTERS) && g.NavIdIsAlive &&
                       g.NavCursorVisible && !g.ActiveId;
            };
            auto rect = [&] { return ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]); };
            mouse.pushMotion(pane->InnerClipRect.GetCenter(), {}, 0);
            draw();
            const float range = pane->ScrollMax.y;
            const float encountersBottom = rect().Max.y;
            auto expected = rates();
            mouse.check(focused() && pane->Scroll.y == 0 && pane->InnerClipRect.Contains(rect()) &&
                            expected[ENCOUNTERS] == 100, "focus visible Random encounters at 100%");
            SDL_Event wheel = wheelEvent(window, -3);
            mouse.check(SDL_PushEvent(&wheel), "queue wheel down over the pane");
            bool stable = true;
            for (int i = 0; i < 30; ++i) {
                draw();
                stable &= pane->ScrollMax.y == range;
            }
            mouse.check(stable && pane->Scroll.y > 0 && rect().GetHeight() > 0 && rect().Max.y <= pane->InnerClipRect.Min.y,
                        "wheel fully clips Random encounters above the pane with a constant scroll range");
            mouse.check(focused() && rates() == expected,
                        "Random encounters still has navigation focus and all rates are unchanged");
            for (bool down : {true, false}) {
                g.IO.AddKeyEvent(key, down);
                draw();
                printf("Hidden Random encounters %s %s, %d%%, focus %s\n", ImGui::GetKeyName(key),
                       down ? "press" : "release", pcGameplayEncounterRate(),
                       !g.NavId ? "cleared" : focused() ? "on it" : "elsewhere");
                mouse.check(ImGui::IsKeyDown(key) == down && pane->ScrollMax.y == range && rates() == expected,
                            down ? "hidden press leaves every rate alone" : "hidden release leaves every rate alone");
            }

            // Keyboard focus stays on Random encounters, so Down can reach the next hidden row.
            // A D-pad move clears focus, so select that row explicitly in those cases.
            const bool keyboard = key == ImGuiKey_LeftArrow || key == ImGuiKey_RightArrow;
            const float before = pane->Scroll.y;
            if (keyboard) {
                g.IO.AddKeyEvent(ImGuiKey_DownArrow, true);
                draw();
                g.IO.AddKeyEvent(ImGuiKey_DownArrow, false);
            } else {
                ImGui::SetNavID(slider(RANDOM_EXP), ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            }
            draw(30);
            mouse.check(g.NavId == slider(RANDOM_EXP) && g.NavIdIsAlive && pane->InnerClipRect.Contains(rect()) &&
                            encountersBottom - pane->Scroll.y <= pane->InnerClipRect.Min.y,
                        "focus Random EXP with Random encounters still clipped");
            if (keyboard)
                mouse.check(rect().Max.y + pane->Scroll.y - before <= pane->InnerClipRect.Min.y,
                            "Down revealed a Random EXP slider that was fully above the pane");
            const bool left = key == ImGuiKey_LeftArrow || key == ImGuiKey_GamepadDpadLeft;
            const ImGuiKey back = left ? ImGuiKey_UpArrow : ImGuiKey_PageUp;
            g.IO.AddKeyEvent(back, true);
            draw();
            g.IO.AddKeyEvent(back, false);
            draw(30);
            mouse.check(focused() && pane->InnerClipRect.Contains(rect()),
                        left ? "Up scrolls Random encounters back into view"
                             : "PageUp scrolls Random encounters back into view");
            expected = rates();
            // Random encounters steps by 10% (xg-zyrq1.8; was 1% before useful slider steps).
            expected[ENCOUNTERS] += left ? -10 : 10;
            for (bool down : {true, false}) {
                g.IO.AddKeyEvent(key, down);
                draw();
                mouse.check(focused() && rates() == expected,
                            down ? "visible press steps only Random encounters by ten" : "visible release keeps that step");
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

void checkSliderSteps() {
    withMenuWindow([](SDL_Window*) {
        using namespace menu;
        const char* keys[] = {"menu_mode", "volume", "audio_latency", "audio_latency_max",
                              "enemy_hp", "encounter_rate", "random_exp_multiplier", "deathblow_learning"};
        std::optional<std::string> saved[IM_COUNTOF(keys)];
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (const char* value = settingsGet(keys[i])) saved[i] = value;
        }
        const int prevHp = pcGameplayEnemyMultiplier(0);
        const int prevExp = pcGameplayRewardMultiplier(0);
        const int prevDb = pcGameplayDeathblowLearning();
        settingsSet("menu_mode", "full");
        ImGuiContext& g = *GImGui;
        auto tap = [&](auto draw, ImGuiID id, ImGuiKey key) {
            ImGuiWindow* pane = draw();
            ImGui::SetNavID(id, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            ImGui::SetNavCursorVisible(true);
            draw();
            g.IO.AddKeyEvent(key, true);
            draw();
            g.IO.AddKeyEvent(key, false);
            draw();
        };

        // Gameplay > Difficulty: Enemy HP (25..400%, step 10, landing on multiples, 25 reachable).
        opt::openCategory(GAMEPLAY, "Difficulty");
        auto drawBattles = [&] { return drawSliderPage([&] { drawSection(GAMEPLAY); }); };
        const ImGuiID battlesTable = ImHashStr("##rows0", 0, drawBattles()->GetID("gameplay"));
        const int hpStat = 0;
        const ImGuiID hpId = ImHashStr("##enemy_stat", 0, ImHashData(&hpStat, sizeof hpStat, battlesTable));
        pcGameplaySetEnemyMultiplier(0, 100);
        tap(drawBattles, hpId, ImGuiKey_RightArrow);
        expect(pcGameplayEnemyMultiplier(0) == 110, "Enemy HP steps from 100% to 110%");
        pcGameplaySetEnemyMultiplier(0, 103);
        tap(drawBattles, hpId, ImGuiKey_RightArrow);
        expect(pcGameplayEnemyMultiplier(0) == 110, "Enemy HP snaps up from 103% to 110%");
        pcGameplaySetEnemyMultiplier(0, 103);
        tap(drawBattles, hpId, ImGuiKey_LeftArrow);
        expect(pcGameplayEnemyMultiplier(0) == 100, "Enemy HP snaps down from 103% to 100%");
        pcGameplaySetEnemyMultiplier(0, 30);
        tap(drawBattles, hpId, ImGuiKey_LeftArrow);
        expect(pcGameplayEnemyMultiplier(0) == 25, "Enemy HP reaches non-multiple min 25%");
        pcGameplaySetEnemyMultiplier(0, 25);
        tap(drawBattles, hpId, ImGuiKey_RightArrow);
        expect(pcGameplayEnemyMultiplier(0) == 30, "Enemy HP steps up from 25% to 30%");

        // Gameplay > Encounters and rewards: Random EXP (0..1000%, step 25).
        opt::openCategory(GAMEPLAY, "Encounters and rewards");
        const ImGuiID rewardsTable = ImHashStr("##rows0", 0, drawBattles()->GetID("gameplay"));
        const int expReward = 100;
        const ImGuiID expId = ImHashStr("##reward", 0, ImHashData(&expReward, sizeof expReward, rewardsTable));
        pcGameplaySetRewardMultiplier(0, 103);
        tap(drawBattles, expId, ImGuiKey_RightArrow);
        expect(pcGameplayRewardMultiplier(0) == 125, "Random EXP snaps up from 103% to 125%");
        pcGameplaySetRewardMultiplier(0, 103);
        tap(drawBattles, expId, ImGuiKey_LeftArrow);
        expect(pcGameplayRewardMultiplier(0) == 100, "Random EXP snaps down from 103% to 100%");

        // Gameplay > In battle: Deathblow learning (0..1000%, step 25).
        opt::openCategory(GAMEPLAY, "In battle");
        const ImGuiID inBattleTable = ImHashStr("##rows0", 0, drawBattles()->GetID("gameplay"));
        const ImGuiID dbId = ImHashStr("##deathblow_learning", 0, inBattleTable);
        pcGameplaySetDeathblowLearning(100);
        tap(drawBattles, dbId, ImGuiKey_RightArrow);
        expect(pcGameplayDeathblowLearning() == 125, "Deathblow learning steps from 100% to 125%");

        // Audio > Sound: Volume (step 5), Latency (step 5), Latency ceiling (step 10).
        opt::openCategory(AUDIO, "Sound");
        auto drawAudio = [&] { return drawSliderPage([&] { drawSection(AUDIO); }); };
        const ImGuiID audioTable = ImHashStr("##rows0", 0, drawAudio()->GetID("audio"));
        settingsSetInt("volume", 73);
        tap(drawAudio, ImHashStr("##volume", 0, audioTable), ImGuiKey_RightArrow);
        expect(settingsInt("volume", -1) == 75, "Volume snaps up from 73% to 75%");
        settingsSetInt("volume", 73);
        tap(drawAudio, ImHashStr("##volume", 0, audioTable), ImGuiKey_LeftArrow);
        expect(settingsInt("volume", -1) == 70, "Volume snaps down from 73% to 70%");
        settingsSetInt("audio_latency", 43);
        tap(drawAudio, ImHashStr("##latency", 0, audioTable), ImGuiKey_RightArrow);
        expect(settingsInt("audio_latency", -1) == 45, "Audio latency snaps up from 43 ms to 45 ms");
        settingsSetInt("audio_latency_max", 153);
        tap(drawAudio, ImHashStr("##latency_max", 0, audioTable), ImGuiKey_RightArrow);
        expect(settingsInt("audio_latency_max", -1) == 160, "Audio latency ceiling snaps up from 153 ms to 160 ms");

        // Arena enemy stats: 25..400%, step 10, landing on multiples.
        {
            ArenaEnemyTeam team{};
            team.count = 1;
            team.multiplier[0][0] = 103;
            auto drawArena = [&] {
                return drawSliderPage([&] {
                    opt::beginPage("arena", EXTRAS);
                    ImGui::SetNextItemOpen(true);
                    arenaEnemyStats(team, 0, "Test enemy");
                    opt::endPage();
                });
            };
            const int slot = 0, stat = 0;
            const ImGuiID stats = ImHashStr("##rows0", 0, ImHashData(&slot, sizeof slot, drawArena()->GetID("arena")));
            const ImGuiID id = ImHashStr("##multiplier", 0, ImHashData(&stat, sizeof stat, stats));
            tap(drawArena, id, ImGuiKey_RightArrow);
            expect(team.multiplier[0][0] == 110, "Arena enemy stat snaps up from 103% to 110%");
            team.multiplier[0][0] = 30;
            tap(drawArena, id, ImGuiKey_LeftArrow);
            expect(team.multiplier[0][0] == 25, "Arena enemy stat reaches min 25%");
        }

        opt::opened(false);
        pcGameplaySetEnemyMultiplier(0, prevHp);
        pcGameplaySetRewardMultiplier(0, prevExp);
        pcGameplaySetDeathblowLearning(prevDb);
        for (int i = 0; i < IM_COUNTOF(keys); ++i) {
            if (saved[i]) settingsSet(keys[i], saved[i]->c_str());
            else settingsUnset(keys[i]);
        }
        spuOutputApplySettings();
    });
}

void checkDisplayLockStatus() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "display_lock", "display_lock_tolerance"};
    const char* prevHzEnv = SDL_getenv("XG_DISPLAY_HZ");
    const std::optional<std::string> savedHz = prevHzEnv ? std::optional<std::string>(prevHzEnv) : std::nullopt;
    const int prevStepped = hwSetSteppedClock(0, hwNow());
    settingsSet("menu_mode", "advanced");

    auto readStatus = [](const char* label, const char* key) {
        HelpRow row{DISPLAY, "frame-timing", "Performance", label, key, ""};
        HelpPage page{};
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(800, 650));
        ImGui::Begin("Display lock test");
        opt::readHelp(drawSection, row, false, page);
        ImGui::End();
        ImGui::EndFrame();
        std::string all;
        for (const PreviewLine& line : page.lines) {
            if (!all.empty()) all += "\n";
            all += line.name;
        }
        return all;
    };
    auto checkBoth = [&](const char* expected, const char* what) {
        const std::string lockText = readStatus("Display lock", "display_lock");
        const std::string tolText = readStatus("Lock tolerance", "display_lock_tolerance");
        if (expected == nullptr) {
            expect(lockText.find("Locked at") == std::string::npos && lockText.find("Not locked") == std::string::npos &&
                   tolText.find("Locked at") == std::string::npos && tolText.find("Not locked") == std::string::npos,
                   what);
        } else {
            expect(lockText.find(expected) != std::string::npos && tolText.find(expected) != std::string::npos, what);
        }
    };

    // Off: no status line under either row.
    settingsSetInt("display_lock", 0);
    SDL_setenv_unsafe("XG_DISPLAY_HZ", "60.00", 1);
    checkBoth(nullptr, "Display lock off shows no status line");

    // On, 60.00 Hz at 0.05 Hz tolerance: suggests 0.20 Hz; at 0.20 Hz: locked.
    settingsSetInt("display_lock", 1);
    settingsSet("display_lock_tolerance", "0.05");
    checkBoth("Not locked: display 60.00 Hz, 0.17 Hz away. Set Lock tolerance to 0.20 Hz.",
              "Display lock at 60.00 Hz / 0.05 Hz advises 0.20 Hz");
    settingsSet("display_lock_tolerance", "0.20");
    checkBoth("Locked at 60.00 Hz.", "Display lock at 60.00 Hz / 0.20 Hz reports locked");

    // 59.94 Hz: needs 0.15 Hz at 0.05, locked at 0.20.
    SDL_setenv_unsafe("XG_DISPLAY_HZ", "59.94", 1);
    settingsSet("display_lock_tolerance", "0.05");
    checkBoth("Not locked: display 59.94 Hz, 0.11 Hz away. Set Lock tolerance to 0.15 Hz.",
              "Display lock at 59.94 Hz / 0.05 Hz advises 0.15 Hz");
    settingsSet("display_lock_tolerance", "0.20");
    checkBoth("Locked at 59.94 Hz.", "Display lock at 59.94 Hz / 0.20 Hz reports locked");

    // 59.83 Hz: locked at default 0.05 Hz.
    SDL_setenv_unsafe("XG_DISPLAY_HZ", "59.83", 1);
    settingsSet("display_lock_tolerance", "0.05");
    checkBoth("Locked at 59.83 Hz.", "Display lock at 59.83 Hz / 0.05 Hz reports locked");

    // 144 Hz: too far to lock.
    SDL_setenv_unsafe("XG_DISPLAY_HZ", "144", 1);
    settingsSet("display_lock_tolerance", "0.20");
    checkBoth("Not locked: display 144.00 Hz, 84.17 Hz away, too far to lock.",
              "Display lock at 144 Hz reports too far to lock");

    // Unknown refresh rate: plain "Not locked.".
    SDL_unsetenv_unsafe("XG_DISPLAY_HZ");
    checkBoth("Not locked.", "Display lock with unknown refresh reports Not locked.");

    // Stepped clock: says stepped clock.
    SDL_setenv_unsafe("XG_DISPLAY_HZ", "59.83", 1);
    hwSetSteppedClock(1, hwNow());
    checkBoth("Not locked: stepped clock.", "Display lock on stepped clock reports reason");

    hwSetSteppedClock(prevStepped, hwNow());
    if (savedHz) SDL_setenv_unsafe("XG_DISPLAY_HZ", savedHz->c_str(), 1);
    else SDL_unsetenv_unsafe("XG_DISPLAY_HZ");
}

// Save states, Memory cards and Presets have no categories: their first group has the page's own name, which the
// page's title says already. No heading says it again, on the page or in a result's place on the Search page.
void checkTitleHeadings() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* mode = settingsGet("menu_mode");
        const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
        const std::string previousQuery = opt::query;
        const bool previousChangedOnly = opt::changedOnly;
        opt::changedOnly = false;
        auto has = [](const std::string& text, const std::string& words) { return text.find(words) != std::string::npos; };
        for (const bool simple : {false, true}) {
            settingsSet("menu_mode", simple ? "simple" : "advanced");
            const std::string which = simple ? "Simple: " : "Advanced: ";
            resetSearchTestMenu();
            opt::opened(false);
            for (bool down : {true, false}) {
                pushKey(window, SDL_SCANCODE_F1, SDLK_F1, down);
                searchTestToggleFrame(window);
            }
            auto page = [&](int section) {
                showSetupSection(section);
                for (int i = 0; i < 3; ++i) searchTestToggleFrame(window);
                expect(searchTestToggleFrame(window) == section, (which + "open " + sectionNames[section]).c_str());
                return menuText(window);
            };
            // (ImGui logs a heading as "--- its words")
            std::string text = page(SAVES);
            expect(has(text, "--- Save states") && has(text, "New save") && has(text, "--- Rewind") &&
                       has(text, "--- Memory cards") && has(text, "Card in") &&
                       text.find("New save") < text.find("--- Rewind") && text.find("--- Rewind") < text.find("--- Memory cards"),
                   (which + "Saves shows Save states, Rewind and Memory cards in order").c_str());
            text = page(PRESETS);
            expect(!has(text, "--- Presets") && has(text, "--- Reset"),
                   (which + "Presets has no heading of its own name, and Reset's").c_str());

            snprintf(opt::query, sizeof opt::query, simple ? "save folder" : "backups");
            text = page(SEARCH);
            expect(has(text, "Saves > Memory cards") && !has(text, "Memory cards > "),
                   (which + "a result on Memory cards has the page's name once").c_str());
            snprintf(opt::query, sizeof opt::query, "interface language");
            text = page(SEARCH);
            expect(has(text, "| Interface language |") && !has(text, "Language > Language"),
                   (which + "a result in the group Language has the page's name once").c_str());
            snprintf(opt::query, sizeof opt::query, simple ? "text speed" : "rewind_seconds");
            text = page(SEARCH);
            expect(has(text, simple ? "Language > Text speed and backlog" : "Saves > Rewind"),
                   (which + "a result in another group still names it").c_str());
        }
        opt::opened(false);
        resetSearchTestMenu();
        snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
        opt::changedOnly = previousChangedOnly;
        if (previousMode) settingsSet("menu_mode", previousMode->c_str());
        else settingsUnset("menu_mode");
        opt::invalidateSearchIndex();
    });
}

// F1 > Controls > Control scheme: one row, the running release's own setting, under the names of the two
// schemes. The other release's setting is no row and stays as it is.
void checkControlScheme() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
#if VERSION_JP
        constexpr char key[] = "us_controls_jp", otherKey[] = "jp_controls_us";
        const std::string own = tr("Japanese: Circle confirms"), swapped = tr("US: Cross confirms");
        const char* const confirm[] = {"circle", "cross"};
#else
        constexpr char key[] = "jp_controls_us", otherKey[] = "us_controls_jp";
        const std::string own = tr("US: Cross confirms"), swapped = tr("Japanese: Circle confirms");
        const char* const confirm[] = {"cross", "circle"};
#endif
        const char* keys[] = {"menu_mode", key, otherKey};
        std::optional<std::string> previous[3];
        for (int i = 0; i < 3; ++i) {
            if (const char* value = settingsGet(keys[i])) previous[i] = value;
        }
        settingsUnset(key);
        settingsUnset(otherKey);
        auto press = [&](SDL_Scancode scancode, SDL_Keycode code) {
            for (bool down : {true, false}) {
                pushKey(window, scancode, code, down);
                searchTestToggleFrame(window);
            }
            searchTestToggleFrame(window);
        };
        auto shows = [&](const std::string& text, const std::string& words) {
            const bool shown = packed(text).find(packed(words)) != std::string::npos;
            if (!shown) printf("  no \"%s\" in:\n%s\n", words.c_str(), text.c_str());
            return shown;
        };
        for (const char* mode : {"advanced", "simple"}) {
            const std::string which = std::string("Control scheme, ") + mode + ": ";
            settingsSet("menu_mode", mode);
            resetSearchTestMenu();
            press(SDL_SCANCODE_F1, SDLK_F1);
            showSetupSection(CONTROLS);
            opt::openCategory(CONTROLS, "Controller");
            opt::submenuEntered = true; // (the cursor on the category's first row)
            for (int i = 0; i < 5; ++i) searchTestToggleFrame(window);
            std::string text = menuText(window);
            const std::string label = tr("Control scheme");
            const size_t row = text.find(label);
            expect(searchTestToggleFrame(window) == CONTROLS && row != std::string::npos &&
                       text.find(label, row + 1) == std::string::npos && text.find("JP controls") == std::string::npos &&
                       text.find("US controls") == std::string::npos && strcmp(padConfirmButton(), confirm[0]) == 0,
                   (which + "one row, no row of the other release's setting").c_str());

            press(SDL_SCANCODE_RETURN, SDLK_RETURN); // its list
            text = menuText(window);
            expect(shows(text, label + "| {" + own + "}" + swapped),
                   (which + "its list has the two schemes by name, the release's own first").c_str());
            press(SDL_SCANCODE_DOWN, SDLK_DOWN);
            press(SDL_SCANCODE_RETURN, SDLK_RETURN);
            text = menuText(window);
            expect(settingsInt(key, 0) == 1 && settingsGet(otherKey) == nullptr &&
                       strcmp(padConfirmButton(), confirm[1]) == 0,
                   (which + "the other scheme is saved in the running release's setting alone and in use").c_str());
            char changed[200];
            snprintf(changed, sizeof changed, tr("Changed from the default (%s): %s resets it."), own.c_str(),
                     resetKeysText());
            expect(shows(text, changed), (which + "changed from the release's own scheme, by its name").c_str());

            press(SDL_SCANCODE_DELETE, SDLK_DELETE);
            expect(settingsInt(key, 0) == 0 && settingsGet(otherKey) == nullptr &&
                       strcmp(padConfirmButton(), confirm[0]) == 0 && !opt::cursorRowChanged(),
                   (which + "Delete brings the release's own buttons back").c_str());
            settingsUnset(key);
            opt::opened(false);
        }
        resetSearchTestMenu();
        for (int i = 0; i < 3; ++i) {
            if (previous[i]) settingsSet(keys[i], previous[i]->c_str());
            else settingsUnset(keys[i]);
        }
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
        expect(press(SDL_SCANCODE_F1, SDLK_F1) == SAVES && searchTestArcTop() == 0, "F1 starts at the top");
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
        touch.check(press(SDL_SCANCODE_E, SDLK_E) == DISPLAY, "change page with a fraction pending");
        touch.check(wheel(-0.25f) == 0, "changing page drops the fraction");
        touch.check(wheel(-0.5f) == 0, "leave a fraction before closing");
        touch.check(press(SDL_SCANCODE_F1, SDLK_F1) == -1, "close F1 with a fraction pending");
        touch.check(press(SDL_SCANCODE_F1, SDLK_F1) == DISPLAY, "resume F1 at Display");
        touch.check(wheel(-0.25f) == 0, "resuming drops the fraction");
        touch.check(wheel(-0.5f) == 0, "leave a fraction before opening a pane");
        ImGuiWindow* arc = GImGui->NavWindow;
        showSetupSection(DISPLAY);
        touch.check(draw() == DISPLAY && GImGui->NavWindow != arc, "open the selected pane");
        touch.check(press(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE) == DISPLAY && GImGui->NavWindow == arc, "return to the arc");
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

            // The pane is capped at 340 game pixels. Simple Controller fits in the
            // taller window while still overflowing in the short one.
            settingsSet("menu_mode", "simple");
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
            jumpToRow({CONTROLS, "", "", "Controller", zone.label, "", "", ""}, draw);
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
void withMenuGamepad(const char* name, Check check, int axes) {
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
            desc.naxes = axes;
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

template <typename Draw>
void checkStickFocus(SDL_Window* window, SDL_Joystick* joystick, const char* name, bool background, Draw draw) {
    const KeepSettings keep{"pad_background"};
    padSetBackgroundInput(background);
    const std::string label = std::string(name) + (background ? " (background on) " : " (background off) ");
    auto check = [&](bool ok, const char* what) { expect(ok, (label + what).c_str()); };
    auto focus = [&] {
        SDL_ShowWindow(window);
        SDL_RaiseWindow(window);
        check(SDL_GetKeyboardFocus() == window, "has keyboard focus");
    };
    auto blur = [&] {
        SDL_HideWindow(window);
        check(SDL_GetKeyboardFocus() == nullptr, "lost keyboard focus");
    };
    auto stick = [&](Sint16 y) {
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, y), "set right stick");
        SDL_UpdateJoysticks();
    };
    auto frames = [&](int count) {
        for (int i = 0; i < count; ++i) draw();
    };

    focus();
    stick(0);
    frames(4);
    ImGuiWindow* pane = GImGui->NavWindow;
    check(pane && pane->ScrollMax.y > pane->Scroll.y && padMenuInput(false).rightY == 0,
          "starts neutral with room to scroll");
    if (!pane) {
        blur();
        return;
    }
    const float start = pane->Scroll.y;
    stick(24576);
    frames(3);
    check(pane->Scroll.y > start && pane->Scroll.y < pane->ScrollMax.y, "scrolls before focus loss");
    blur();
    draw(); // Apply the last focused frame's SetScrollY request.
    const float lost = pane->Scroll.y;
    check(lost < pane->ScrollMax.y, "still has room after the last focused step");
    const float stickDown = ImGui::GetKeyData(ImGuiKey_GamepadRStickDown)->AnalogValue;
    check(background ? stickDown > 0 : stickDown == 0, "applies Background input on the first unfocused frame");
    frames(4);
    printf("%sRIGHTY %d, scroll %.0f -> %.0f -> %.0f of %.0f\n", label.c_str(),
           SDL_GetJoystickAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY), start, lost, pane->Scroll.y, pane->ScrollMax.y);
    check(background ? pane->Scroll.y > lost : pane->Scroll.y == lost, "respects Background input while unfocused");
    if (!background) {
        check(SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1") && padMenuInput(false).rightY > 0,
              "the live SDL hint alone enables the stick");
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "0");
    }

    const float away = pane->Scroll.y;
    focus();
    frames(2);
    check(pane->Scroll.y > away, "scrolls on return with the stick still held");
    stick(0);
    draw();
    const float stopped = pane->Scroll.y;
    frames(3);
    check(pane->Scroll.y == stopped && stopped < pane->ScrollMax.y, "stops on release");
    stick(-24576);
    frames(3);
    check(pane->Scroll.y < stopped, "a fresh deflection scrolls up");
    blur();
    draw();
    stick(0);
    frames(2);
    const float centred = pane->Scroll.y;
    focus();
    frames(3);
    check(centred > 0 && pane->Scroll.y == centred, "stays still after centring while unfocused");

    auto down = [&](bool pressed) {
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_DPAD_DOWN, pressed), "set D-pad Down");
        SDL_UpdateJoysticks();
        draw();
    };
    down(true);
    check(ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, false), "sees D-pad Down");
    blur();
    frames(2);
    check(!ImGui::IsKeyDown(ImGuiKey_GamepadDpadDown), "focus loss clears the digital key");
    focus();
    draw();
    check(!ImGui::IsKeyDown(ImGuiKey_GamepadDpadDown), "a held button does not press again on return");
    blur();
    down(false);
    focus();
    down(true);
    check(ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, false), "sees a fresh press after release while away");
    down(false);
    blur();
}

void checkF1StickFocus() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_font_scale", "menu_scale"};
    settingsSet("menu_mode", "advanced");
    settingsUnset("menu_font_scale");
    settingsUnset("menu_scale");
    for (bool background : {false, true}) {
        withMenuGamepad("F1 stick fixture", [&](SDL_Window* window, SDL_Joystick* joystick) {
            const float previousUnit = skin::unit();
            openControlsForKeyCapture(window);
            opt::openCategory(CONTROLS, "Button bindings");
            checkStickFocus(window, joystick, "F1", background, [&] { searchTestToggleFrame(window); });
            opt::opened(false);
            skin::setUnit(previousUnit);
        }, SDL_GAMEPAD_AXIS_COUNT);
    }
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

#ifdef XG_UI_SEARCH_SHADER_PROBE
// The dummy driver has no dead keys. Only a real SDL session stop (wrapped below)
// can cancel the pending acute before the next character arrives.
struct {
    SDL_Window* window;
    int starts, stops;
    int density;
    Sint64 type;
    bool acute;
} imeSession;

void checkFieldComposition(SDL_Window* window) {
    using namespace menu;
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);
    expect(SDL_GetKeyboardFocus() == window, "the text fields have keyboard focus");
    imeSession.window = window;
    struct Field {
        const char* label;
        char text[128]{};
        ImGuiID id = 0;
        ImVec2 point{};
    };
    Field first{"Starting disc"}, other{"Other disc"}, user{"Username"}, password{"Password"};
    ImGuiContext& g = *GImGui;
    auto draw = [&] {
        SDL_Event event;
        while (SDL_PollEvent(&event)) ImGui_ImplSDL3_ProcessEvent(&event);
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        requestTextInputKind(TextInputKind::Default);
        ImGui::SetNextWindowSize(ImVec2(400, 240));
        ImGui::Begin("Text fields");
        for (Field* field : {&first, &other, &user, &password}) {
            ImGui::SetNextItemWidth(100);
            ImGui::InputText(field->label, field->text, sizeof field->text,
                             field == &password ? ImGuiInputTextFlags_Password : 0);
            field->id = ImGui::GetItemID();
            const ImVec2 p = ImGui::GetItemRectMin();
            field->point = ImVec2(p.x + 10, p.y + 10);
            if (field == &user && ImGui::IsItemActive()) requestTextInputKind(TextInputKind::Username);
        }
        ImGui::End();
        ImGui::Render();
        searchTestImeUpdate();
    };
    auto editing = [&](const Field& field) {
        return field.id && g.ActiveId == field.id && ImGui::GetInputTextState(field.id) &&
               g.PlatformImeData.WantTextInput && SDL_TextInputActive(window);
    };
    auto type = [&](const char* text) {
        SDL_Event input{};
        input.type = SDL_EVENT_TEXT_INPUT;
        input.text.windowID = SDL_GetWindowID(window);
        input.text.text = text;
        expect(SDL_PushEvent(&input), "queue text for the active field");
        draw();
    };
    auto key = [&](SDL_Scancode scan, SDL_Keycode code) {
        for (bool down : {true, false}) {
            pushKey(window, scan, code, down);
            draw();
        }
    };
    auto switchTo = [&](const Field& from, const Field& to, SDL_TextInputType kind) {
        const auto before = imeSession;
        bool direct = false;
        clickAt(window, to.point, [&] {
            draw();
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                direct = g.ActiveIdPreviousFrame == from.id && editing(to);
        });
        const std::string label = std::string(from.label) + " to " + to.label;
        expect(direct && editing(to), (label + " transfers editing on mouse down").c_str());
        expect(imeSession.stops == before.stops + 1 && imeSession.starts == before.starts + 1 &&
                   imeSession.type == kind,
               (label + " restarts text input once with the requested type").c_str());
    };

    draw();
    clickAt(window, first.point, draw);
    const char* path = "folder/starting-disc.cue";
    type(path);
    const auto& edit = g.InputTextState;
    expect(editing(first) && g.IO.WantTextInput && !strcmp(first.text, path) && edit.Scroll.x > 0 &&
               imeSession.starts == 1 && !imeSession.stops && imeSession.type == SDL_TEXTINPUT_TYPE_TEXT,
           "Starting disc edits a long path in one ordinary text session");
    imeSession.acute = true; // No TEXT_EDITING event for this dead key.
    const int cursor = edit.GetCursorPos();
    const float caret = g.PlatformImeData.InputPos.x;
    key(SDL_SCANCODE_LEFT, SDLK_LEFT);
    expect(editing(first) && edit.GetCursorPos() == cursor - 1 && g.PlatformImeData.InputPos.x < caret &&
               imeSession.acute, "moving the caret in Starting disc preserves the dead key");
    const float scroll = edit.Scroll.x;
    key(SDL_SCANCODE_HOME, SDLK_HOME);
    expect(editing(first) && edit.GetCursorPos() == 0 && edit.Scroll.x < scroll && imeSession.acute &&
               imeSession.starts == 1 && !imeSession.stops, "scrolling Starting disc preserves the dead key");

    switchTo(first, other, SDL_TEXTINPUT_TYPE_TEXT);
    type(imeSession.acute ? "é" : "e");
    expect(!strcmp(first.text, path), "switching fields preserves Starting disc");
    expect(editing(other) && !strcmp(other.text, "e"),
           (std::string("Other disc gets plain e on the first keystroke, got ") + other.text).c_str());
    switchTo(other, user, SDL_TEXTINPUT_TYPE_TEXT_USERNAME);
    switchTo(user, password, SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN);

    const auto before = imeSession;
    SDL_HideWindow(window);
    searchTestImeUpdate();
    expect(!SDL_GetKeyboardFocus() && !SDL_TextInputActive(window) && imeSession.stops == before.stops + 1,
           "losing window focus ends the text session");
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);
    searchTestImeUpdate();
    searchTestImeUpdate();
    expect(editing(password) && imeSession.starts == before.starts + 1 && imeSession.stops == before.stops + 1 &&
               imeSession.type == SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN,
           "regaining focus restores the password session once");
    imeSession = {};
}
#endif

void checkSearchReopen() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const char* reopen = settingsGet("menu_reopen");
        const auto previousReopen = reopen ? std::optional<std::string>(reopen) : std::nullopt;
        const std::string previousQuery = opt::query;
        const int previousMatches = opt::matches;
        const auto previousFirst = opt::firstMatch;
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
        const auto previousFirst = opt::firstMatch;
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
        expect(results.size() == 2 && results[0].section == LANGUAGE && results[0].group == "Text speed and backlog" &&
                   results[1].section == DISPLAY && results[1].group == "display\004Picture",
               "Only changed shows Text speed and backlog followed by Display > Picture");

        ImGuiWindow* pane = g.NavWindow;
        expect(pane != nullptr, "Search has a navigation window");
        if (pane) {
            const ImGuiID language = pane->GetID("language"), display = pane->GetID("display");
            const ImGuiID hold = ImHashStr("##text_hold_fast", 0, ImHashStr("##rows0", 0, language));
            const ImGuiID pause = ImHashStr("##pause_minimized", 0, ImHashStr("##rows0", 0, display));
            const std::string title = std::string(tr(sectionNames[DISPLAY])) + " > " + tr("display\004Picture");
            // (That row has the word in its description alone: under "In descriptions", with ids of its own.)
            const ImGuiID descriptions = ImHashStr("display", 0, pane->GetID("##descriptions"));
            const ImGuiID heading = ImHashStr(title.c_str(), 0, ImHashStr(title.c_str(), 0, descriptions));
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
                   "the cursor on Display > Picture offers no reset");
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
                   "the mouse over Display > Picture offers no reset");
            reset(false, 4, "Delete over the heading leaves both settings changed");
            mouse.pushMotion(rowPoint, {}, 0);
            draw();
            expect(g.HoveredId == hold && opt::cursorRowChanged(), "the mouse over the text speed result offers reset");
            reset(false, 0, "Delete resets only the hovered text speed result");

            clickAt(window, headingPoint, draw);
            expect(draw() == DISPLAY && opt::inCategory(DISPLAY) && opt::sectionSubmenu[DISPLAY] == "display\004Picture",
                   "clicking the heading opens Display > Picture");
            expect(draw() == DISPLAY && focused(pause), "the heading jump focuses Pause when minimised");
        }

        opt::opened(false);
        snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
        opt::changedOnly = previousChangedOnly;
        opt::matches = previousMatches;
        opt::firstMatch = previousFirst;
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
        const char* category = opt::submenuTitle(DISPLAY);
        expect(strcmp(opt::query, "pause_minimiz") == 0 && !ImGui::GetIO().WantTextInput &&
                   section == DISPLAY && category && strcmp(category, tr("display\004Picture")) == 0,
               "Return opens Display > Picture for pause_minimiz and ends editing");
        auto focused = [] {
            ImGuiContext& g = *GImGui;
            if (!g.NavWindow || !g.NavIdIsAlive) return false;
            const ImGuiID table = ImHashStr("##rows0", 0, g.NavWindow->GetID("display"));
            return g.NavId == ImHashStr("##pause_minimized", 0, table);
        };
        expect(focused(), "Search focuses the Pause when minimised control");
        for (int i = 0; i < 4; ++i) {
            unchanged &= draw() == DISPLAY && focused() && pause() == 1;
        }
        expect(unchanged, "held typing Z leaves Pause when minimised on through the jump and four focused frames");
        pushKey(window, SDL_SCANCODE_Z, SDLK_Z, false);
        const bool releasedOn = draw() == DISPLAY && focused() && pause() == 1;
        expect(releasedOn, "releasing typing Z leaves Pause when minimised on");
        pushKey(window, SDL_SCANCODE_Z, SDLK_Z, true);
        expect(draw() == DISPLAY && focused() && releasedOn && pause() == 0,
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
        expect(draw() == DISPLAY && r1->Down, "E holds R1 before Search");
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

#ifdef XG_UI_SEARCH_EXTRAS
struct BookmarkPage {
    SDL_Window* window;
    extras::SearchTestExtras field{};
    bool confirm = false, cancel = false, stayedActive = false;
    int backs = 0;

    BookmarkPage(SDL_Window* window, const extras::Bookmarks& store, bool held = false) : window(window) {
        // SDL_PushEvent doesn't change SDL_GetKeyboardState. Supply the snapshot taken at open.
        bool keys[SDL_SCANCODE_COUNT]{};
        keys[SDL_SCANCODE_C] = held;
        extras::searchTestOpenBookmark(store, keys);
        draw();
        draw();
        expect(onPage(), "Extras opens the bookmark page");
    }
    ~BookmarkPage() {
        SDL_StopTextInput(window);
        extras::searchTestCloseBookmark();
    }
    bool onPage() const { return field.bookmarkId && !field.leaving; }
    bool editing() const { return onPage() && ImGui::GetActiveID() == field.bookmarkId; }
    void draw() {
        field = extras::searchTestExtrasFrame(window);
        applySearchTextInput(window);
        stayedActive &= editing();
        confirm |= ImGui::GetKeyData(ImGuiKey_GamepadFaceDown)->Down;
        const auto* back = ImGui::GetKeyData(ImGuiKey_GamepadFaceRight);
        cancel |= back->Down;
        backs += back->DownDuration == 0.0f;
    }
    void drain() {
        // ImGui can process text, a mapped button press and its release on separate frames.
        for (int i = 0; i < 4 && !GImGui->InputEventsQueue.empty(); ++i) draw();
        expect(GImGui->InputEventsQueue.empty(), "Extras drains the input queue");
    }
    void edit() {
        ImGui::ActivateItemByID(field.bookmarkId);
        draw();
        stayedActive = editing();
        expect(stayedActive && SDL_TextInputActive(window) && !ImGui::GetIO().WantTextInput &&
                   GImGui->WantTextInputNextFrame == 1,
               "Extras bookmark accepts text before ImGui publishes WantTextInput");
    }
    void type(SDL_Scancode scancode, SDL_Keycode key, const char* letter) {
        pushKey(window, scancode, key, true);
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.windowID = SDL_GetWindowID(window);
        text.text.text = letter;
        expect(SDL_PushEvent(&text), "queue the bookmark letter with its keydown");
        draw();
    }
};

#ifdef XG_UI_SEARCH_SHADER_PROBE
void checkExtrasIme(SDL_Window* window, const extras::Bookmarks& store) {
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);
    expect(SDL_GetKeyboardFocus() == window && !SDL_TextInputActive(window), "Extras has keyboard focus before editing");
    const auto backend = ImGui::GetPlatformIO().Platform_SetImeDataFn;
    imeSession.window = window;
    imeSession.density = 1;
    extras::searchTestOpenExtras(window, nullptr);
    extras::searchTestOpenBookmark(store, nullptr);
    auto draw = [&] { return extras::searchTestExtrasFrame(window); };
    draw();
    const ImGuiID id = draw().bookmarkId;
    ImGui::ActivateItemByID(id);
    draw();
    expect(SDL_TextInputActive(window) && imeSession.starts == 1, "activating the bookmark starts SDL text input");
    const auto& ime = GImGui->PlatformImeData;
    auto check = [&](const char* step) {
        const float density = (float)imeSession.density;
        const int x = (int)(ime.InputPos.x / density), y = (int)(ime.InputPos.y / density);
        const int h = (int)(ime.InputLineHeight / density);
        SDL_Rect area{};
        const bool read = SDL_GetTextInputArea(window, &area, nullptr);
        char label[160];
        snprintf(label, sizeof label, "Extras IME at %dx %s got (%d,%d) height %d, expected (%d,%d) height %d",
                 imeSession.density, step, area.x, area.y, area.h, x, y, h);
        expect(id && ImGui::GetActiveID() == id && ime.WantVisible && ime.WantTextInput && SDL_TextInputActive(window) &&
                   read && area.x == x && area.y == y && area.w == 1 && area.h == h, label);
    };
    auto edit = [&](const char* text) {
        SDL_Event input{};
        input.type = SDL_EVENT_TEXT_INPUT;
        input.text.windowID = SDL_GetWindowID(window);
        input.text.text = text;
        expect(SDL_PushEvent(&input), "queue text for the Extras bookmark name");
        const auto page = draw();
        expect(page.bookmarkName && strstr(page.bookmarkName, text), "the Extras bookmark name receives text");
        check("after typing");
        const float x = ime.InputPos.x;
        for (bool down : {true, false}) {
            pushKey(window, SDL_SCANCODE_LEFT, SDLK_LEFT, down);
            draw();
        }
        expect(ime.InputPos.x < x, "Left moves the Extras bookmark caret");
        check("after Left");
    };
    edit("note");
    // Halve the window size at 2x to keep the framebuffer and pixel caret unchanged.
    const auto before = ime;
    int w = 0, h = 0;
    expect(SDL_GetWindowSize(window, &w, &h) && SDL_SetWindowSize(window, w / 2, h / 2), "halve the Extras window");
    imeSession.density = 2;
    draw();
    expect(ime.InputPos.x == before.InputPos.x && ime.InputPos.y == before.InputPos.y &&
               ime.InputLineHeight == before.InputLineHeight, "changing density alone keeps the pixel caret fixed");
    check("with a stationary caret");
    edit("ab");
    expect(imeSession.starts == 1 && !imeSession.stops, "moving and rescaling the caret keep one text session");
    extras::searchTestCloseExtras(window, true);
    expect(!SDL_TextInputActive(window) && imeSession.stops == 1, "closing Extras stops bookmark text input");
    expect(ImGui::GetPlatformIO().Platform_SetImeDataFn == backend, "closing Extras restores the SDL IME callback");
    imeSession = {};
}
#endif

void checkExtrasTypingKeys(const std::string& scratch) {
    const KeepSettings keep{"jp_controls_us", "us_controls_jp"};
    settingsSetInt("jp_controls_us", 0);
    settingsSetInt("us_controls_jp", 1);
    expect(!padJapaneseControls(), "Extras bookmark uses Cross to confirm and Circle for Back");
    extras::Bookmarks store(scratch + "/bookmarks");
    extras::Bookmark bookmark{"Name", "sample.cue", "US", "sample", 1, 1,
                              {"maps", {{"image", "sample.cue"}, {"field", "1"}}}};
    size_t index;
    std::string why;
    if (!store.put(bookmark, index, why)) {
        expect(false, ("seed Extras bookmark: " + why).c_str());
        return;
    }

#ifdef XG_UI_SEARCH_SHADER_PROBE
    withMenuWindow([&](SDL_Window* window) { checkExtrasIme(window, store); });
#endif
    auto firstLetter = [&](SDL_Scancode scancode, SDL_Keycode key, const char* letter) {
        withMenuWindow([&](SDL_Window* window) {
            const std::string label = std::string("First ") + letter + " in Extras ";
            auto check = [&](bool ok, const char* what) { expect(ok, (label + what).c_str()); };
            BookmarkPage page(window, store);
            page.edit();
            page.type(scancode, key, letter);
            pushKey(window, scancode, key, false);
            page.draw();
            page.drain();
            check(page.onPage() && !strcmp(page.field.bookmarkName, letter), "remains in the bookmark name");
            check(page.stayedActive, "keeps the bookmark name active");
            check(!page.confirm, "sends no confirm");
            check(!page.cancel, "sends no cancel");
        });
    };
    firstLetter(SDL_SCANCODE_C, SDLK_C, "c");
    firstLetter(SDL_SCANCODE_X, SDLK_X, "x");

    withMenuWindow([&](SDL_Window* window) {
        BookmarkPage page(window, store, true);
        pushKey(window, SDL_SCANCODE_C, SDLK_C, true, SDL_KMOD_NONE, true);
        page.draw();
        pushKey(window, SDL_SCANCODE_C, SDLK_C, false);
        page.draw();
        page.drain();
        expect(page.onPage() && !page.cancel, "C held when Extras opens sends no Back");

        page.edit();
        page.draw();
        expect(page.editing() && ImGui::GetIO().WantTextInput, "Extras bookmark edit is established");
        page.type(SDL_SCANCODE_C, SDLK_C, "c");
        page.drain();
        expect(page.stayedActive && !strcmp(page.field.bookmarkName, "c"), "held C types in the bookmark name");
        for (bool down : {true, false}) {
            pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, down);
            page.draw();
        }
        page.drain();
        expect(!page.editing() && !ImGui::GetIO().WantTextInput && !SDL_TextInputActive(window),
               "Enter ends the Extras bookmark edit");
        page.draw(); // A held key could now become Back even before its first repeat.
        page.drain();
        expect(page.onPage() && !page.cancel, "held C after Enter sends no Back in Extras");
        pushKey(window, SDL_SCANCODE_C, SDLK_C, true, SDL_KMOD_NONE, true);
        page.draw();
        page.drain();
        expect(page.onPage() && !page.cancel, "repeated C after Enter sends no Back in Extras");
        pushKey(window, SDL_SCANCODE_C, SDLK_C, false);
        page.draw();
        page.drain();
        expect(page.onPage() && !page.cancel, "releasing the typing C stays on the bookmark page");
        for (bool down : {true, false}) {
            pushKey(window, SDL_SCANCODE_C, SDLK_C, down);
            page.draw();
        }
        page.drain();
        expect(page.backs == 1 && !page.field.bookmarkId && !page.field.leaving && menu::opt::inCategory(menu::EXTRAS),
               "fresh C goes Back exactly once to the Extras bookmark list");
        for (bool down : {true, false}) {
            pushKey(window, SDL_SCANCODE_X, SDLK_X, down);
            page.draw();
        }
        page.draw();
        page.drain();
        expect(page.confirm && page.onPage(), "X confirms outside editing and reopens the Extras bookmark");
    });

    withMenuGamepad("Extras bookmark fixture", [&](SDL_Window* window, SDL_Joystick* joystick) {
        BookmarkPage page(window, store);
        page.edit();
        for (bool down : {true, false}) {
            expect(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_EAST, down), "set Extras controller Back");
            SDL_UpdateJoysticks();
            page.draw();
        }
        page.drain();
        expect(page.backs == 1 && page.onPage() && !page.editing() && !SDL_TextInputActive(window),
               "controller Back cancels editing and stays on the Extras bookmark page");
    });
}

void checkExtrasPickerClose(SDL_Window* window, SDL_Joystick* joystick, const std::string& scratch) {
    const KeepSettings keep{"extras_export"};
    settingsSet("extras_export", scratch.c_str());
    extras::SearchTestExtras page{};
    auto draw = [&] {
        page = extras::searchTestExtrasFrame(window);
        applySearchTextInput(window);
    };
    auto open = [&](const char* target) {
        extras::searchTestOpenExtras(window, target);
        // The old input disappears, then ImGui releases its text request.
        for (int i = 0; i < 3; ++i) draw();
    };
    auto change = [&] {
        expect(page.change && !page.leaving, "Exports offers Change");
        ImGui::ActivateItemByID(page.change);
        draw();
        draw(); // Apply the picker's initial list focus.
        ImGuiWindow* picker = ImGui::FindWindowByName("##picker");
        expect(extras::pickerOpen() && picker && picker->Active, "Change opens the export picker");
        return picker;
    };
    auto noChoice = [] {
        // A still-open picker would draw, which needs an ImGui frame.
        std::string path;
        return !extras::pickerOpen() && !extras::picker("export", &path) && path.empty();
    };
    auto unchanged = [&](unsigned revision) {
        const char* folder = settingsGet("extras_export");
        return folder && scratch == folder && settingsRevision() == revision;
    };
    auto f1 = [&] {
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
        draw();
        expect(page.leaving && extras::pickerOpen() && !page.error, "F1 leaves Extras with the picker open");
        pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
    };

    for (bool pad : {false, true}) {
        open("exports");
        ImGuiWindow* picker = change();
        const ImGuiID path = picker ? picker->GetID("##path") : 0;
        ImGui::ActivateItemByID(path);
        draw();
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.windowID = SDL_GetWindowID(window);
        text.text.text = "edited";
        expect(SDL_PushEvent(&text), "queue text for the export path");
        draw();
        const auto* edit = ImGui::GetInputTextState(path);
        expect(edit && ImGui::GetActiveID() == path && ImGui::GetIO().WantTextInput && SDL_TextInputActive(window) &&
                   strstr(edit->TextA.Data, "edited"),
               "the export picker is editing ##path");
        const unsigned revision = settingsRevision();
        f1();
        const unsigned sounds = sfx::plays();
        extras::searchTestCloseExtras(window);
        expect(noChoice(), "F1 closes the export picker without returning a path");
        expect(unchanged(revision) && sfx::plays() == sounds && !SDL_TextInputActive(window),
               "leaving Extras silently stops editing and keeps extras_export");

        open(nullptr);
        expect(page.home && !page.leaving && !page.error, "Extras reopens at Home without an error");
        expect(extras::viewerShortcuts(), "Home accepts shortcuts after closing the picker with F1");
        for (bool down : {true, false}) {
            if (pad) {
                const auto back = padJapaneseControls() ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST;
                expect(SDL_SetJoystickVirtualButton(joystick, back, down), "set controller Back on Home");
                SDL_UpdateJoysticks();
            } else {
                pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, down);
            }
            draw();
            if (down) expect(page.leaving, pad ? "one fresh controller Back leaves Home after F1"
                                               : "one fresh Escape leaves Home after F1");
        }
        extras::searchTestCloseExtras(window);
    }

    open("exports");
    ImGuiWindow* picker = change();
    const unsigned revision = settingsRevision();
    if (picker) ImGui::ActivateItemByID(picker->GetID(tr("Cancel")));
    draw();
    expect(page.change && !page.leaving && noChoice() && unchanged(revision), "Cancel closes only the export picker");

    change();
    std::string choice;
    expect(extras::searchTestChooseFolder() && !extras::picker("bookmark-image", &choice) &&
               extras::picker("export", &choice) && choice == scratch && noChoice(),
           "a new picker returns the chosen folder once to its owner");

    change();
    f1();
    expect(extras::searchTestChooseFolder(), "an export choice awaits collection at teardown");
    extras::searchTestCloseExtras(window);
    open(nullptr);
    expect(page.home && noChoice() && unchanged(revision), "reopening Extras discards an uncollected export choice");
    extras::searchTestCloseExtras(window, true);
}

// Left on the rows of an Extras page, pressed once and held: a row that takes it itself (a slider, also at its left
// end; an open folded row) stays on the page, any other goes back.
void checkExtrasLeft(SDL_Window* window, SDL_Joystick* joystick) {
    using namespace menu;
    const ImGuiContext& g = *GImGui;
    auto draw = [&](int count) {
        for (int i = 0; i < count; ++i) extras::searchTestExtrasFrame(window);
    };
    auto open = [&] {
        opt::openCategory(EXTRAS, "online-formation");
        draw(3);
    };
    extras::searchTestOpenExtras(window, "versus-battle");
    open();
    ImGuiWindow* pane = g.NavWindow;
    expect(pane && opt::inSubmenu(EXTRAS), "Extras opens an online battle's page");
    if (!pane) return;
    ImGuiIO& io = ImGui::GetIO();
    const float delay = io.KeyRepeatDelay, rate = io.KeyRepeatRate;
    io.KeyRepeatDelay = io.KeyRepeatRate = 0.00001f; // a held key repeats in every frame
    const ImGuiID arena = ImHashStr("arena", 0, pane->GetID(static_cast<int>(ArenaPart::Versus)));
    const ImGuiID rows = ImHashStr("##rows0", 0, arena), folded = ImHashStr(tr("Use items from a save"), 0, arena);
    const ImGuiID teams = ImHashStr("##enemy-team", 0, rows), role = ImHashStr("##netplay-role", 0, rows);
    const ImGuiID slider = ImHashStr("##netplay-delay", 0, rows);
    auto key = [&](SDL_Scancode code, SDL_Keycode symbol, bool pad = false, int held = 1) {
        for (bool down : {true, false}) {
            if (pad) {
                expect(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_DPAD_LEFT, down), "set D-pad Left");
                SDL_UpdateJoysticks();
            } else {
                pushKey(window, code, symbol, down);
            }
            draw(down ? held : 2);
        }
    };
    auto cursor = [&](ImGuiID item, const char* row) {
        ImGui::SetNavID(item, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
        ImGui::SetNavCursorVisible(true);
        draw(1);
        ImGui::ScrollToRect(pane, ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]));
        draw(2);
        expect(g.NavWindow == pane && g.NavId == item && g.NavIdIsAlive && g.NavCursorVisible,
               (std::string("the cursor is on ") + row).c_str());
    };
    auto pick = [&](ImGuiID list, const char* row, SDL_Scancode code, SDL_Keycode symbol) {
        cursor(list, row);
        key(SDL_SCANCODE_RETURN, SDLK_RETURN);
        key(code, symbol);
        key(SDL_SCANCODE_RETURN, SDLK_RETURN);
    };
    // The host's page has the slider, that of custom teams the folded row.
    ImGui::SetNavID(slider, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
    draw(1);
    const bool joins = !g.NavIdIsAlive;
    if (joins) pick(role, "Connection", SDL_SCANCODE_UP, SDLK_UP);
    pick(teams, "Enemy team", SDL_SCANCODE_DOWN, SDLK_DOWN);
    for (bool pad : {false, true}) {
        for (int held : {1, 20}) {
            const std::string how = std::string(held > 1 ? "holding " : "") + (pad ? "D-pad Left" : "Left") + " on ";
            auto stays = [&](ImGuiID item, const char* row) {
                cursor(item, row);
                key(SDL_SCANCODE_LEFT, SDLK_LEFT, pad, held);
                return opt::inSubmenu(EXTRAS) && g.NavId == item;
            };
            cursor(slider, "Input delay");
            for (int i = 0; i < 2; ++i) key(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
            for (int i = 0; i < 6; ++i) // from 5 at most to its left end, 1, and there
                expect(stays(slider, "Input delay"), (how + "a slider stays on the page").c_str());
            pane->StateStorage.SetInt(folded, 1);
            expect(stays(folded, "the open items") && !pane->StateStorage.GetInt(folded, 1),
                   (how + "an open folded row folds it and stays on the page").c_str());
            expect(!stays(folded, "the folded items") && !opt::inSubmenu(EXTRAS), (how + "a folded row goes back").c_str());
            open();
            expect(!stays(teams, "Enemy team") && !opt::inSubmenu(EXTRAS), (how + "a closed list goes back").c_str());
            open();
        }
    }
    pick(teams, "Enemy team", SDL_SCANCODE_UP, SDLK_UP);
    if (joins) pick(role, "Connection", SDL_SCANCODE_DOWN, SDLK_DOWN);
    io.KeyRepeatDelay = delay;
    io.KeyRepeatRate = rate;
    extras::searchTestCloseExtras(window, true);
}

void checkExtrasInput(const std::string& scratch) {
    // The Extras home registers its categories in the same cache F1 uses for previews and help.
    auto categorySections = menu::opt::categorySections;
    auto lastCategories = menu::opt::lastCategories;
    auto submenus = menu::opt::sectionSubmenu;
    auto labels = menu::opt::sectionSubmenuLabel;
    auto returns = menu::opt::returnSubmenu;
    const bool entered = menu::opt::submenuEntered;
    checkExtrasTypingKeys(scratch);
    withMenuWindow([](SDL_Window* window) {
        expect(portRequestDebugMenu(), "queue a start before opening Extras");
        extras::searchTestOpenExtras(window, "debug-menu");
        const std::string text = menuText(window, extras::searchTestExtrasFrame);
        expect(portDebugMenuPending() && text.find(tr(PORT_START_WAITING)) != std::string::npos,
               "the Debug menu shows the waiting start and leaves it alone");
        extras::searchTestCloseExtras(window, true);
        portStartPrepare();
        portDebugMenuClear();
    });
    for (bool background : {false, true}) {
        withMenuGamepad("Extras stick fixture", [&](SDL_Window* window, SDL_Joystick* joystick) {
            expect(SDL_SetWindowSize(window, 480, 200), "give the Extras options a short pane");
            extras::searchTestOpenExtras(window, "battle-arena");
            checkStickFocus(window, joystick, "Extras", background, [&] { extras::searchTestExtrasFrame(window); });
            extras::searchTestCloseExtras(window, true);
        }, SDL_GAMEPAD_AXIS_COUNT);
    }
    withMenuWindow([](SDL_Window* window) {
        const KeepSettings keep{"menu_font_scale"};
        expect(SDL_SetWindowSize(window, 640, 480), "give Practice battle a small window");
        for (int scale : {85, 100, 125, 150}) {
            settingsSetInt("menu_font_scale", scale);
            extras::searchTestOpenExtras(window, "versus-battle");
            for (int i = 0; i < 3; ++i) extras::searchTestExtrasFrame(window);
            ImGuiWindow* pane = GImGui->NavWindow;
            expect(pane && pane->ParentWindow, "the Versus battle list has focus");
            if (pane && pane->ParentWindow) {
                // The untitled list starts one unit above the top of the submenu heading.
                const float top = pane->Pos.y + skin::unit();
                menu::opt::openCategory(menu::EXTRAS, "practice");
                for (int i = 0; i < 3; ++i) extras::searchTestExtrasFrame(window);
                expect(menu::opt::inSubmenu(menu::EXTRAS) && pane == GImGui->NavWindow &&
                           pane->InnerClipRect.Min.y >= top + ImGui::GetFontSize(),
                       "the scrolling rows start below the whole fixed heading");
            }
            extras::searchTestCloseExtras(window, true);
        }
    });
    withMenuGamepad("Extras Left fixture", checkExtrasLeft);
    withMenuGamepad("Extras picker fixture", [&](SDL_Window* window, SDL_Joystick* joystick) {
        checkExtrasPickerClose(window, joystick, scratch);
    });
    menu::opt::categorySections = std::move(categorySections);
    menu::opt::lastCategories = std::move(lastCategories);
    menu::opt::sectionSubmenu = std::move(submenus);
    menu::opt::sectionSubmenuLabel = std::move(labels);
    menu::opt::returnSubmenu = std::move(returns);
    menu::opt::submenuEntered = entered;
}
#endif

ImGuiID openResetQuestion(const StatesPage& page) {
    // The first Up can just reveal the cursor. Wrap from Save states to Quit, then Reset.
    const ImGuiID states = GImGui->NavId;
    page.tap(SDL_SCANCODE_UP, SDLK_UP);
    if (GImGui->NavId == states) page.tap(SDL_SCANCODE_UP, SDLK_UP);
    page.tap(SDL_SCANCODE_UP, SDLK_UP);
    const ImGuiID reset = GImGui->NavId;
    page.confirm();
    return reset;
}

void checkClosingConfirmations(const StatesPage& page, SDL_Joystick* joystick, int confirm) {
    using namespace menu;
    const bool mapped = confirm >= 0 && confirm < SDL_GAMEPAD_BUTTON_COUNT;
    expect(mapped, "the controller profile maps Confirm to a button");
    if (!mapped) return;
    const KeepSettings keep{"menu_mode", "menu_reopen", "upscale"};
    const int previous = hiresUpscale();
    settingsSet("menu_mode", "advanced");
    settingsSetInt("menu_reopen", 0);
    const ImGuiContext& g = *GImGui;
    for (bool restart : {true, false}) {
        for (bool pad : {false, true}) {
            const std::string name = std::string(restart ? "Restart game" : "Resolution") + (pad ? " with pad" : " with Enter");
            const ImGuiKey key = pad ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter;
            auto check = [&](bool ok, const char* what) { expect(ok, (name + ": " + what).c_str()); };
            auto press = [&](bool down) {
                if (!pad) return pushKey(page.window, SDL_SCANCODE_RETURN, SDLK_RETURN, down);
                expect(SDL_SetJoystickVirtualButton(joystick, confirm, down), "set mapped Confirm on the virtual controller");
                SDL_UpdateJoysticks();
            };
            resetSearchTestMenu();
            page.tap(SDL_SCANCODE_F1, SDLK_F1);
            for (bool confirmed : {false, true}) {
                hiresSetUpscale(4);
                if (restart) {
                    openResetQuestion(page);
                } else {
                    jumpToRow({DISPLAY, "", "", "Quality", "Resolution", "", "", ""}, [&] { page.draw(); });
                    page.confirm();
                    page.draw();
                    page.tap(SDL_SCANCODE_DOWN, SDLK_DOWN);
                }
                page.draw();
                const ImGuiID choice = g.NavId;
                auto highlighted = [&] {
                    return !g.OpenPopupStack.empty() && g.NavWindow == g.OpenPopupStack.back().Window &&
                           g.NavCursorVisible && g.NavId == choice;
                };
                check(highlighted() && g.NavWindow && choice == g.NavWindow->GetID(tr(restart ? "Restart game" : "5x")) &&
                          !ImGui::IsKeyDown(ImGuiKey_Enter) && !searchTestClosing() && !searchTestResetWanted() && hiresUpscale() == 4,
                      "the choice has focus with Enter released");

                const bool reset = confirmed && restart;
                const int resolution = confirmed && !restart ? 5 : 4;
                auto kept = [&] { return searchTestResetWanted() == reset && hiresUpscale() == resolution; };
                if (confirmed) {
                    press(true);
                    page.draw();
                    check(g.OpenPopupStack.empty() && searchTestClosing() == restart && kept(),
                          "confirm before closing takes the choice");
                    press(false);
                    if (!restart) page.draw();
                }
                if (!reset) pushKey(page.window, SDL_SCANCODE_F1, SDLK_F1, true);
                bool steady = true;
                for (unsigned i = 0; i < menuMotion::LEAVING_FRAMES; ++i) {
                    if (i == 1 && !reset) pushKey(page.window, SDL_SCANCODE_F1, SDLK_F1, false);
                    // The first press shares F1's event batch. A second arrives near the end of the turn.
                    const bool down = i == 0 || i == menuMotion::LEAVING_FRAMES - 2;
                    if (down || i == 1 || i == menuMotion::LEAVING_FRAMES - 1) {
                        if (!confirmed) press(down);
                        // With the dropdown closed, Delete resets the row directly.
                        else if (!restart) pushKey(page.window, SDL_SCANCODE_DELETE, SDLK_DELETE, down);
                    }
                    const bool drew = searchTestLeavingFrame(page.window);
                    if (steady && !kept())
                        printf("%s changed on exit frame %u (reset %d, resolution %dx)\n", name.c_str(), i,
                               searchTestResetWanted(), hiresUpscale());
                    steady &= drew && kept() && (confirmed || highlighted());
                }
                check(steady, confirmed ? "the confirmed choice survives every exit frame"
                                        : "both exit presses leave the choice highlighted");
                check(!ImGui::GetKeyData(key)->Down, "Confirm is released by the last exit frame");
                if (!confirmed) {
                    // The final event pump can queue a press and release without another frame to draw.
                    ImGui::GetIO().AddKeyEvent(key, true);
                    ImGui::GetIO().AddKeyEvent(key, false);
                }
                check(page.draw() == -1 && !uiIsOpen() && kept(), "the result survives the close");
                if (!reset) {
                    pushKey(page.window, SDL_SCANCODE_F1, SDLK_F1, true);
                    check(page.draw() == SAVES && !ImGui::GetKeyData(key)->Down && kept(),
                          "the first frame back has no queued press");
                    pushKey(page.window, SDL_SCANCODE_F1, SDLK_F1, false);
                    check(page.draw() == SAVES && g.OpenPopupStack.empty() && !searchTestClosing() && kept(),
                          "reopening takes no choice");
                    if (confirmed) page.tap(SDL_SCANCODE_F1, SDLK_F1);
                }
            }
        }
    }
    hiresSetUpscale(previous);
    opt::opened(false);
}

void checkHeldBackAfterReset() {
    withMenuGamepad("Reset fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        const StatesPage page{window, {}};
        auto draw = [&] { return searchTestToggleFrame(window); };
        page.tap(SDL_SCANCODE_F1, SDLK_F1);
        ImGuiWindow* commands = GImGui->NavWindow;
        expect(draw() == SAVES && commands, "F1 opens the commands for Reset");
        const SDL_JoystickID device = SDL_GetJoystickID(joystick);
        const int port = padProfileDevice(0) == device ? 0 : 1;
        const bool registered = padProfileDevice(port) == device;
        expect(registered, "pad event pump registers the Reset controller");
        if (!registered) return;
        padSelectProfile(port);
        int back = PAD_INPUT_NONE, confirm = PAD_INPUT_NONE;
        for (int i = 0; i < PAD_BUTTONS; ++i) {
            if (strcmp(padButtonName(i), padCancelButton()) == 0) back = padGamepadInput(i);
            if (strcmp(padButtonName(i), padConfirmButton()) == 0) confirm = padGamepadInput(i);
        }
        const bool mapped = back >= 0 && back < SDL_GAMEPAD_BUTTON_COUNT;
        expect(mapped, "the controller profile maps Back to a button");
        if (!mapped) return;
        auto setBack = [&](bool down) {
            expect(SDL_SetJoystickVirtualButton(joystick, back, down), "set mapped Back on the virtual controller");
            SDL_UpdateJoysticks();
        };

        const ImGuiID reset = openResetQuestion(page);
        const bool opened = modalOpen("##reset-ask");
        expect(opened, "Enter opens the Reset confirmation before Back");
        if (!opened) return;
        const std::string question = packed(menuText(window));
        expect(question.find(packed(tr("Restart the game now? It starts over from the beginning, and progress since your "
                                       "last save is lost."))) != std::string::npos &&
                   question.find("[" + packed(tr("Restart game")) + "]") != std::string::npos,
               "the question says that the game starts over and what is lost, its button Restart game");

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
        checkClosingConfirmations(page, joystick, confirm);
    });
}

#ifdef XG_UI_SEARCH_SHADER_PROBE
bool heroMenuActiveOverride = false;

void checkHeroMenuResetQuestion() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const StatesPage page{window, {}};
        resetSearchTestMenu();
        heroMenuActiveOverride = true;
        page.tap(SDL_SCANCODE_F1, SDLK_F1);
        openResetQuestion(page);
        const bool opened = modalOpen("##reset-ask");
        expect(opened, "Restart game opens its confirmation while the heroes' equipment menu is active");
        if (opened) {
            const std::string question = packed(menuText(window));
            expect(question.find(packed(tr("Leave the heroes' equipment menu now? Pending equipment changes are "
                                           "discarded, and your paused game resumes."))) != std::string::npos &&
                       question.find("[" + packed(tr("Discard changes")) + "]") != std::string::npos &&
                       question.find(packed(tr("progress since your last save"))) == std::string::npos,
                   "while the heroes' equipment menu is active, Restart game explains that pending changes are "
                   "discarded and the paused game resumes");
            page.draw();
            page.confirm();
            expect(searchTestResetWanted() && searchTestClosing(),
                   "confirming closes the heroes' equipment menu and requests the soft reset");
        }
        heroMenuActiveOverride = false;
        resetSearchTestMenu();
    });
}

constexpr const char* ENGINE_CATEGORY = "Engine and updates"; // System's category that has the setting

// F1 over a running game on the Original engine; settings and stubs as they were at the end.
template <typename Check>
void withEngines(Check check) {
    withMenuGamepad("Engine fixture", [&](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        std::map<std::string, std::optional<std::string>> saved;
        for (const char* key : {"menu_mode", "menu_reopen", "engine", "field60", "field60slow", "worldmap60", "battle60",
                                "preset_mine"}) {
            const char* value = settingsGet(key);
            saved[key] = value ? std::optional<std::string>(value) : std::nullopt;
        }
        engines = {};
        engines.running = ENGINE_ORIGINAL;
        StatesPage keys{window, {}};
        keys.tap(SDL_SCANCODE_F1, SDLK_F1);
        padSelectProfile(padProfileDevice(0) == SDL_GetJoystickID(joystick) ? 0 : 1);
        check(keys, joystick);
        if (uiIsOpen()) keys.tap(SDL_SCANCODE_F1, SDLK_F1);
        engines = {};
        opt::opened(false);
        for (const auto& [key, value] : saved) {
            if (value) settingsSet(key.c_str(), value->c_str());
            else settingsUnset(key.c_str());
        }
    });
}

// A section's category with the cursor on its first control.
void openPage(const StatesPage& keys, int section, const char* category) {
    menu::opt::openCategory(section, category);
    menu::showSetupSection(section);
    for (int i = 0; i < 3; ++i) keys.draw();
}

// The same page from Search, as choosing a result opens it: before a game too, where the cursor then is on the result.
void openResult(const StatesPage& keys, int section, const char* group, const char* label) {
    using namespace menu;
    opt::jump = {};
    opt::jump.pending = true;
    opt::jump.section = section;
    opt::jump.group = group;
    opt::jump.label = label;
    for (int i = 0; i < 4; ++i) keys.draw();
}

// A frame's text on one line, its spaces single: a sentence is found however the box breaks it.
std::string words(const StatesPage& keys) {
    std::string out;
    for (char c : keys.text()) {
        const char next = c == '\n' || c == '\r' ? ' ' : c;
        if (next != ' ' || out.empty() || out.back() != ' ') out += next;
    }
    return out;
}

// The question before the engine restarts: from System > Engine and after a preset, in Simple and Advanced.
// Nothing restarts without "Restart now", and Later keeps the choice for the next launch.
void checkEngineQuestion() {
    withEngines([](const StatesPage& keys, SDL_Joystick* joystick) {
        using namespace menu;
        int back = PAD_INPUT_NONE;
        for (int i = 0; i < PAD_BUTTONS; ++i) {
            if (strcmp(padButtonName(i), padCancelButton()) == 0) back = padGamepadInput(i);
        }
        const auto later = [](const char* how) {
            expect(!modalOpen("##engine-ask") && engines.restarts == 0 && engineSetting() == ENGINE_ENHANCED && uiIsOpen(), how);
        };
        for (const char* mode : {"simple", "advanced"}) {
            settingsSet("menu_mode", mode);
            engineSetSetting(ENGINE_ENHANCED);
            openPage(keys, SYSTEM, ENGINE_CATEGORY);
            expect(words(keys).find("[ Restart now... ]") != std::string::npos,
                   "System > Engine: the restart's button ends in three dots, as it asks");
            keys.tap(SDL_SCANCODE_DOWN, SDLK_DOWN); // from the drop-down to the button
            const auto ask = [&] {
                keys.confirm();
                keys.draw();
                expect(modalOpen("##engine-ask") && engines.restarts == 0, "System > Engine: the button asks, and restarts nothing");
            };
            ask();
            const std::string said = words(keys);
            expect(said.find("Restart into the Enhanced engine now? The game starts again from the beginning. Progress since "
                             "your last memory card save is lost. Save states work only in the engine that made them.") !=
                       std::string::npos, "the question says what a restart loses");
            keys.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            later("Esc in the question is Later");
            ask();
            keys.tap(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
            keys.confirm();
            later("Later restarts nothing and keeps the choice");
            ask();
            for (bool down : {true, false}) {
                expect(SDL_SetJoystickVirtualButton(joystick, back, down), "the controller's cancel button in the question");
                SDL_UpdateJoysticks();
                keys.draw();
            }
            later("the controller's cancel button in the question is Later");
            ask();
            keys.confirm();
            keys.draw();
            expect(!modalOpen("##engine-ask") && engines.restarts == 1 && engines.into == ENGINE_ENHANCED,
                   "Restart now restarts into the Enhanced engine once");
            engines.restarts = 0;

            // After a preset, and after My setup: the question opens once their own box has closed.
            settingsSet("preset_mine", "escaped;engine=1");
            int preset = 0;
            while (strcmp(opt::presets()[preset].name, "Enhanced 60 Hz") != 0) ++preset;
            showSetupSection(PRESETS);
            keys.draw();
            for (int chosen : {preset, (int)opt::presets().size()}) {
                const char* name = chosen == preset ? "a preset with the other engine: " : "My setup with the other engine: ";
                engineSetSetting(ENGINE_ORIGINAL);
                opt::askPreset(chosen);
                keys.draw();
                keys.draw();
                expect(modalOpen("##presetask") && engines.restarts == 0, (std::string(name) + "its own box first").c_str());
                keys.confirm(); // Apply
                keys.draw();
                expect(modalOpen("##engine-ask") && engines.restarts == 0 && engineSetting() == ENGINE_ENHANCED,
                       (std::string(name) + "applied, then the question").c_str());
                keys.confirm(); // as if Apply were pressed twice
                later((std::string(name) + "the question's cursor starts on Later").c_str());
            }
            // One that leaves the engine alone asks nothing.
            settingsSet("preset_mine", "escaped;field60=0;engine=1");
            settingsSet("field60", "1");
            opt::askPreset((int)opt::presets().size());
            keys.draw();
            keys.draw();
            keys.confirm();
            keys.draw();
            later("a preset that does not change the engine asks nothing");
        }

        // Reset all: the engine's default is the one running, so a restart is never needed.
        engineSetSetting(ENGINE_ENHANCED);
        opt::reset("engine");
        keys.draw();
        keys.draw();
        expect(engineSetting() == ENGINE_ORIGINAL && !modalOpen("##engine-ask"), "a reset chooses the running engine and asks nothing");
    });
}

// Where the question has no place: before a game, in an online session, without the other engine.
void checkEngineNotAsked() {
    withEngines([](const StatesPage& keys, SDL_Joystick*) {
        using namespace menu;
        const auto quiet = [&](const char* what) {
            askEngineRestart(ENGINE_ENHANCED, EngineAsk::PRESET);
            keys.draw();
            keys.draw();
            expect(!modalOpen("##engine-ask") && engines.restarts == 0, what);
        };
        settingsSet("menu_mode", "advanced");
        engineSetSetting(ENGINE_ENHANCED);
        engines.online = true;
        openPage(keys, SYSTEM, ENGINE_CATEGORY);
        quiet("an online session is not asked about a restart");
        const std::string online = words(keys);
        expect(online.find("Saved for the next launch.") != std::string::npos &&
                   online.find("Restart now") == std::string::npos,
               "an online session: System > Engine keeps the choice, without a button that would end the session");
        engines.online = false;
        engines.alone = true;
        quiet("without the other engine nothing is asked");
        expect(words(keys).find("Restart now") == std::string::npos, "without the other engine there is no restart button");
        engines.alone = false;
        engines.running = ENGINE_ENHANCED;
        quiet("the engine that runs already is not asked about");
        engines.running = ENGINE_ORIGINAL;

        // The settings before a game: nothing to lose, so its button restarts at once, as Start does.
        openPreGameSettings();
        openResult(keys, SYSTEM, ENGINE_CATEGORY, "Engine");
        quiet("before a game a preset asks nothing");
        expect(words(keys).find("[ Restart now ]") != std::string::npos, "before a game the restart's button has no dots");
        expect(words(keys).find("Saved for the next launch.") == std::string::npos &&
                   words(keys).find("Takes effect the next time the game starts.") == std::string::npos,
               "before a game Start uses the engine choice without a next-launch warning");
        keys.tap(SDL_SCANCODE_DOWN, SDLK_DOWN);
        keys.confirm();
        expect(!modalOpen("##engine-ask") && engines.restarts == 1 && engines.into == ENGINE_ENHANCED,
               "before a game the button restarts at once");
        engines.restarts = 0;

        // A question left open when the menu closes is over: at the next F1 it would take the first key pressed.
        for (int reopen : {1, 0}) {
            settingsSetInt("menu_reopen", reopen);
            showSetupSection(SYSTEM);
            askEngineRestart(ENGINE_ENHANCED, EngineAsk::BUTTON);
            keys.draw();
            keys.draw();
            expect(modalOpen("##engine-ask"), "the question is open");
            keys.tap(SDL_SCANCODE_F1, SDLK_F1);
            expect(!uiIsOpen(), "F1 closes the menu over the question");
            keys.tap(SDL_SCANCODE_F1, SDLK_F1);
            expect(uiIsOpen() && !modalOpen("##engine-ask"), reopen ? "menu_reopen=1: the question is not open after a reopen"
                                                                    : "menu_reopen=0: the question is not open after a reopen");
            keys.confirm();
            expect(engines.restarts == 0, "confirm after a reopen restarts nothing");
        }

        // The first setup: a preset there chooses the engine too, and Start hands over to it by itself (main.c).
        keys.tap(SDL_SCANCODE_F1, SDLK_F1);
        engineSetSetting(ENGINE_ORIGINAL);
        discSetupOpened("US", true, false);
        searchTestSetup(1);
        keys.draw();
        int preset = 0;
        while (strcmp(opt::presets()[preset].name, "Enhanced 60 Hz") != 0) ++preset;
        opt::askPreset(preset);
        keys.draw();
        keys.draw();
        expect(modalOpen("##presetask"), "the first setup's preset has its own box");
        keys.confirm();
        for (int i = 0; i < 3; ++i) keys.draw();
        expect(!modalOpen("##presetask") && !modalOpen("##engine-ask") && engines.restarts == 0 &&
                   engineSetting() == ENGINE_ENHANCED, "the first setup keeps the preset's engine and asks nothing");
        openPreGameSettings(); // its Configure
        quiet("nor do the settings opened from it");
        closeMenu();
        keys.draw();
        searchTestSetup(-1);
        expect(!uiIsOpen(), "the first setup is closed");
    });
}

void frame(int section, const char* query, bool clipped);
bool matched(int section, const char* group, const char* label);

// The Engine row: the first thing in the five pages of what the Enhanced engine has, while the Original runs.
void checkEngineRow() {
    withEngines([](const StatesPage& keys, SDL_Joystick*) {
        using namespace menu;
        using Pages = std::vector<std::pair<int, std::string>>;
        const Pages pages = {{DISPLAY, "Effects"}, {DISPLAY, "Depth of field"}, {DISPLAY, "Lighting and shadows"},
                             {DISPLAY, "Atmosphere and colour"}, {CONTROLS, "camera\004View"}};
        const auto says = [&](const char* text) { return words(keys).find(text) != std::string::npos; };
        for (const char* mode : {"simple", "advanced"}) {
            settingsSet("menu_mode", mode);
            for (int running : {ENGINE_ENHANCED, ENGINE_ORIGINAL}) {
                engines.running = running;
                engineSetSetting(running);
                Pages found;
                bool named = false; // by the description of a category in the list
                for (int section = 0; section < SECTION_COUNT; ++section) {
                    if (section == EXTRAS || section == SEARCH) continue;
                    opt::clearSubmenu(section);
                    showSetupSection(section);
                    keys.draw();
                    if (says("Switch to Enhanced")) found.emplace_back(section, "");
                    if (!opt::categoryPage(section)) continue;
                    const auto categories = opt::lastCategories[section];
                    for (const auto& category : categories) {
                        named |= section != SYSTEM && category.words.find("Engine") != std::string::npos;
                        if (category.rows == 0) continue;
                        openPage(keys, section, category.id.c_str());
                        if (says("Switch to Enhanced")) found.emplace_back(section, category.id);
                    }
                }
                const std::string where = std::string(mode) + (running == ENGINE_ORIGINAL ? ", Original: " : ", Enhanced: ");
                expect(found == (running == ENGINE_ORIGINAL ? pages : Pages()),
                       (where + "the Engine row is in the five pages of the Original engine only").c_str());
                expect(!named, (where + "no category's list of settings names it").c_str());
            }

            for (const auto& [section, category] : pages) {
                const std::string where = std::string(mode) + ", " + (section == CONTROLS ? "Controls > View" : category) + ": ";
                const auto kept = [&](int setting, const char* what) {
                    expect(!modalOpen("##engine-ask") && engines.restarts == 0 && engineSetting() == setting, (where + what).c_str());
                };
                const auto ask = [&](const char* buttons, const char* what) {
                    keys.confirm();
                    keys.draw();
                    expect(modalOpen("##engine-ask") && says(buttons) && engines.restarts == 0, (where + what).c_str());
                };
                const char *offer = "[ Restart now ] [ Later ] [ Cancel ]", *starts = "the cursor starts on its button, which asks";
                engineSetSetting(ENGINE_ORIGINAL);
                openPage(keys, section, category.c_str());
                expect(says("Engine | Original [ Switch to Enhanced... ]"), (where + "the engine that runs and the way to the other").c_str());
                expect(says(section == CONTROLS ? "Battle camera works, Free camera on the world map only"
                                              : "The Enhanced engine draws these effects"),
                       (where + "its description says what the engine means there").c_str());
                ask(offer, starts);
                keys.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
                kept(ENGINE_ORIGINAL, "Esc changes nothing");
                ask(offer, "it asks again");
                keys.tap(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
                keys.tap(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
                keys.confirm();
                kept(ENGINE_ORIGINAL, "Cancel changes nothing");
                ask(offer, "and again");
                keys.tap(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
                keys.confirm();
                kept(ENGINE_ENHANCED, "Later keeps the choice for the next launch");
                expect(says("Engine | Enhanced (at the next launch) [ Restart now... ]"), (where + "then the row says so").c_str());
                ask("[ Restart now ] [ Later ]", "the cursor is still on its button, which asks");
                expect(!says("[ Cancel ]"), (where + "without Cancel, as the choice is made").c_str());
                keys.confirm();
                expect(!modalOpen("##engine-ask") && engines.restarts == 1 && engines.into == ENGINE_ENHANCED,
                       (where + "Restart now restarts into the Enhanced engine").c_str());
                engines.restarts = 0;
            }
        }

        // In an online session a restart would end it: the choice is kept for the next launch, or taken back.
        engineSetSetting(ENGINE_ORIGINAL);
        engines.online = true;
        openPage(keys, DISPLAY, "Effects");
        for (int i = 0; i < 2; ++i) {
            expect(says("Engine | Original [ Switch to Enhanced ]"), "online: the button asks nothing");
            keys.confirm();
            expect(!modalOpen("##engine-ask") && engines.restarts == 0 && engineSetting() == ENGINE_ENHANCED &&
                       says("Engine | Enhanced (at the next launch) [ Cancel ]"),
                   "online: the choice is kept, without a way to end the session");
            keys.confirm();
            expect(engines.restarts == 0 && engineSetting() == ENGINE_ORIGINAL, "online: the same button takes it back");
        }
        engines.online = false;

        // The settings before a game: Start hands over to the choice by itself, so it is not for the next launch.
        openPreGameSettings();
        openResult(keys, DISPLAY, "Effects", "HD-2D preset");
        expect(says("Engine | Original [ Switch to Enhanced ]"), "before a game the button asks nothing");
        keys.confirm();
        expect(!modalOpen("##engine-ask") && engines.restarts == 0 && engineSetting() == ENGINE_ENHANCED &&
                   says("Engine | Enhanced [ Restart now ]"), "before a game the choice is kept for Start");
        keys.confirm();
        expect(!modalOpen("##engine-ask") && engines.restarts == 1 && engines.into == ENGINE_ENHANCED,
               "before a game Restart now restarts at once");
        engines.restarts = 0;

        // A search result greyed there opens its page with the cursor on the Engine row, which says why.
        openResult(keys, DISPLAY, "Lighting and shadows", "Glow");
        expect(opt::inCategory(DISPLAY) && opt::currentRow == 0 && says("The Enhanced engine draws these effects"),
               "from Search to a greyed effect: the cursor is on the Engine row");
    });

    // Search has the Engine of System alone.
    using namespace menu;
    engines.running = ENGINE_ORIGINAL;
    opt::invalidateSearchIndex();
    frame(SEARCH, "Engine", false);
    int indexed = 0, listed = 0;
    for (const auto& row : opt::entries) indexed += row.label == "Engine";
    for (const auto& row : opt::searchTestMatches) listed += row.label == "Engine";
    expect(indexed == 1 && listed == 1 && matched(SYSTEM, ENGINE_CATEGORY, "Engine"), "Search has one Engine row, System's");
    frame(SEARCH, "", false);
    engines = {};
    opt::invalidateSearchIndex();
}
#endif

#ifdef XG_UI_SEARCH_SHADER_PROBE
// What decides whether a row does anything now comes first in its description, whose box shows three lines; a row
// of the other engine says so in place of its value.
void checkEngineNotes() {
    withEngines([](const StatesPage& keys, SDL_Joystick*) {
        using namespace menu;
        const auto inOrder = [&](std::initializer_list<const char*> parts, const char* what) {
            const std::string text = words(keys);
            size_t at = 0;
            for (const char* part : parts) {
                at = text.find(part, at);
                if (at == std::string::npos) break;
                at += strlen(part);
            }
            expect(at != std::string::npos, what);
        };
        const auto says = [&](const char* text) { return words(keys).find(text) != std::string::npos; };
        const char *engine = "Only the Enhanced engine has this", *restart = "Takes effect the next time the game starts.";
#ifndef VERSION_JP
        const char* const voices = settingsGet("japanese_battle_voices");
        const auto voicesBefore = voices ? std::optional<std::string>(voices) : std::nullopt;
#endif
        settingsSet("menu_mode", "advanced");

        openPage(keys, CONTROLS, "camera\004View");
        keys.tap(SDL_SCANCODE_DOWN, SDLK_DOWN); // from Engine to Free camera,
        expect(says("Turn and tilt the camera") && !says(engine), "Original: Free camera works there, on the world map");
        keys.tap(SDL_SCANCODE_DOWN, SDLK_DOWN); // and to Battle camera
        expect(says("Turn and tilt the camera in battles") && !says(engine), "Original: Battle camera works too");
        keys.tap(SDL_SCANCODE_DOWN, SDLK_DOWN); // and to Wall transparency
        inOrder({engine, "Fade walls and scenery"}, "Original: a row of the Enhanced engine says so first");
        engineSetSetting(ENGINE_ENHANCED);
        openPage(keys, SYSTEM, ENGINE_CATEGORY);
        // Engine now starts with its plain description after the restart and changed lines.
        inOrder({restart, "Changed from the default (Original)", "Original plays as the PlayStation did."},
                "System > Engine says first when a change takes effect");
#ifndef VERSION_JP
        settingsSet("japanese_battle_voices", "1");
        openPage(keys, AUDIO, "Japanese audio");
        // Battle voices now uses English / Japanese instead of Off / On.
        inOrder({restart, "Changed from the default (English)", "Uses your Japanese discs."}, "Battle voices says it first");
        expect(!says("Restart the game"), "and once");
#endif
        openPage(keys, GAMEPLAY, "60 Hz & motion");
        int at = 0;
        for (const char* row : {"60 Hz fields", "20 and 15 fps rooms", "60 Hz world map", "60 Hz battles"}) {
            expect(says((std::string("| ") + row + " | Enhanced engine only |").c_str()),
                   (std::string("Original: there is nothing to choose in ") + row).c_str());
            expect(opt::currentRow == at++ && says(engine), "but the cursor stands on it, and its text says why");
            const std::string before = words(keys);
            keys.confirm();
            expect(words(keys) == before, "choosing it does nothing");
            keys.tap(SDL_SCANCODE_DOWN, SDLK_DOWN);
        }
        openPage(keys, GAMEPLAY, "Speed");
        expect(says("| PS1 frame rate |") && !says("engine only"), "Original: PS1 frame rate has its choice");

        engines.running = ENGINE_ENHANCED;
        openPage(keys, GAMEPLAY, "Speed");
        expect(says("| PS1 frame rate | Original engine only |"), "Enhanced: there is nothing to choose in PS1 frame rate");
        openPage(keys, GAMEPLAY, "60 Hz & motion");
        expect(says("| 20 and 15 fps rooms |") && !says("engine only"), "Enhanced: the 60 Hz rows have their choices");
        openPage(keys, CONTROLS, "camera\004View");
        keys.tap(SDL_SCANCODE_DOWN, SDLK_DOWN); // from Free camera to Battle camera
        expect(says("Turn and tilt the camera in battles") && !says(engine), "Enhanced: Battle camera works");
        keys.tap(SDL_SCANCODE_DOWN, SDLK_DOWN); // and to Wall transparency
        expect(says("Fade walls and scenery") && !says(engine), "Enhanced: a row of its own needs no such sentence");

#ifndef VERSION_JP
        if (voicesBefore) settingsSet("japanese_battle_voices", voicesBefore->c_str());
        else settingsUnset("japanese_battle_voices");
#endif
    });

    // Search shows its results so too, but its index leaves the sentences out: they are no setting's words.
    using namespace menu;
    engines.running = ENGINE_ORIGINAL;
    opt::invalidateSearchIndex();
    frame(SEARCH, "Wall transparency", false);
    expect(matched(CONTROLS, "camera\004View", "Wall transparency"), "Search finds a row of the Enhanced engine");
    bool indexed = false;
    for (const auto& row : opt::entries) {
        indexed |= row.text.find("Only the Enhanced engine has this") != std::string::npos ||
                   row.text.find("Takes effect the next time the game starts.") != std::string::npos;
    }
    expect(!opt::entries.empty() && !indexed, "the index leaves the two sentences out");
    frame(SEARCH, "", false);
    engines = {};
    opt::invalidateSearchIndex();
}
#endif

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

// How the player plays now, for the notes that name a control.
void checkPlayerInput() {
    withMenuGamepad("Player input fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        std::optional<std::string> touchPad;
        if (const char* value = settingsGet("touch_pad")) touchPad = value;
        settingsSet("touch_pad", "auto");
        padPumpEvents(); // opens the controller: its buttons count from here on
        for (bool down : {true, false}) {
            expect(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, down), "set virtual gamepad button");
            SDL_UpdateJoysticks();
            padPumpEvents();
        }
        expect(uiPlayerInput() == UI_INPUT_PAD, "a controller's button hides an automatic touch pad: a controller");
        settingsSet("touch_pad", "off");
        expect(uiPlayerInput() == UI_INPUT_PAD, "a controller with no touch pad: a controller");
        settingsSet("touch_pad", "on");
        expect(uiPlayerInput() == UI_INPUT_TOUCH, "the touch pad shown: touch");
        settingsSet("touch_pad", "auto");
        pushKey(window, SDL_SCANCODE_B, SDLK_B, true);
        pushKey(window, SDL_SCANCODE_B, SDLK_B, false);
        padPumpEvents();
        expect(uiPlayerInput() == UI_INPUT_TOUCH, "a key where the touch pad is used: touch");
        settingsSet("touch_pad", "off");
        expect(uiPlayerInput() == UI_INPUT_KEYS, "a key, the controller connected still: the keyboard");
        if (touchPad) settingsSet("touch_pad", touchPad->c_str());
        else settingsUnset("touch_pad");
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

struct ShaderPick {
    ImGuiID button;
    const char* answer;
    const char* field = nullptr; // pathRow passes its persistent, nonempty field as the starting path.
    int dialogs = 0, applications = 0;
};

ShaderPick* shaderPick;

struct RecommendedCombo {
    int rows = 0;
    std::string preview;
};

RecommendedCombo* recommendedCombo;
const char* loadedPreset;

struct SubtitleCombo {
    const char* pick = nullptr;
    bool open = false;
    bool enabled = false;
    int rows = 0;
    std::string preview;
    std::vector<std::string> items, selected;
};

SubtitleCombo* subtitleCombo;

// The drop-downs of Display > Textures and art as one frame draws them, each with its list open.
struct AppearanceCombo {
    std::string preview, selected;
    std::vector<std::string> items, grey;
    bool tall = false; // it shows more than the usual eight
};
std::vector<AppearanceCombo>* appearanceCombos;
bool appearanceOpen;
bool captionTextHidden; // As in a build without the caption tracks: Off can then be the row's only item.

struct ComboProbe {
    const char* id;
    std::string preview;
    ImGuiID rowId = 0;
    ImVec2 center{};
    bool open = false;
    std::vector<std::pair<std::string, ImVec2>> items;
};

ComboProbe* comboProbe;
bool observingComboItems;
std::string* focusedComboItem;

// The preset starts Display > Effects, reached directly and from Search.
void checkEffectsPreset() {
    using namespace menu;
    withEngines([](const StatesPage& keys, SDL_Joystick* joystick) {
        engines.running = ENGINE_ENHANCED;
        engineSetSetting(ENGINE_ENHANCED);
        KeepSettings keep{};
        std::map<std::string, int> previous;
        for (const char* key : allEffects) {
            previous[key] = sceneLevelSetting(key);
            const char* value = settingsGet(key);
            keep.before[key] = value ? std::optional<std::string>(value) : std::nullopt;
        }
        int confirm = PAD_INPUT_NONE;
        for (int i = 0; i < PAD_BUTTONS; ++i)
            if (!strcmp(padButtonName(i), padConfirmButton())) confirm = padGamepadInput(i);
        const auto tap = [&](int button) {
            for (bool down : {true, false}) {
                expect(SDL_SetJoystickVirtualButton(joystick, button, down), "send Effects controller input");
                SDL_UpdateJoysticks();
                keys.draw();
            }
            keys.draw();
        };
        for (const char* mode : {"simple", "advanced"}) {
            settingsSet("menu_mode", mode);
            for (const char* key : allEffects) sceneSetLevel(key, allEffectsSets(key, 2));
            ComboProbe preset{"##all_effects"};
            comboProbe = &preset;
            openPage(keys, DISPLAY, "Effects");
            comboProbe = nullptr;
            const auto& cats = opt::lastCategories[DISPLAY];
            expect(cats.size() == 13 && cats[9].id == "Effects" && cats[10].id == "Depth of field" &&
                       cats[11].id == "Lighting and shadows" && cats[12].id == "Atmosphere and colour" &&
                       preset.preview == "Medium",
                   "Medium is on Display with the three detail categories last");
            tap(confirm);
            tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
            tap(confirm);
            expect(opt::inCategory(DISPLAY) && allEffectsLevel(sceneLevelSetting) == 3,
                   "the controller selects Strong in Display > Effects");
            sceneSetLevel("lighting", 0);
            comboProbe = &preset;
            openResult(keys, DISPLAY, "Effects", "HD-2D preset");
            comboProbe = nullptr;
            expect(opt::inCategory(DISPLAY) && opt::currentRow == 0 && preset.preview == "Custom",
                   "Search focuses the Custom preset in Display > Effects");
        }
        for (const auto& [key, value] : previous) sceneSetLevel(key.c_str(), value);
    });
    for (const char* term : {"HD-2D preset", "all effects"}) {
        frame(SEARCH, term, false);
        expect(opt::firstMatch.section == DISPLAY && opt::firstMatch.group == "Effects" && opt::firstMatch.label == "HD-2D preset",
               (std::string("Search finds Display > Effects by ") + term).c_str());
    }
    frame(SEARCH, "", false);
}

// Battle music has the game's own choice followed by five scores. IDs differ from row numbers.
constexpr struct {
    const char* title;
    int id;
} musicRows[] = {{"Game's default", -1}, {"First", 17}, {"Second", 8}, {"Third", 25}, {"Fourth", 9}, {"Fifth", 41}};
int lastPreview;

void frame(int section, const char* query, bool clipped);

// With Pad 2 just picked by mouse, try the three lists with the keyboard.
void checkComboKeys(SDL_Window* window, const std::string& pad1, const std::string& pad2) {
    using namespace menu;
    const StatesPage page{window, {}};
    const ImGuiContext& g = *GImGui;
    const KeepSettings keep{"aspect", "cutscene_caption_language"};
    using Values = std::tuple<int, std::string, std::string>;
    auto values = []() -> Values { return {padProfilePort(), presentAspectText(), regionalCaptionLanguage()}; };
    auto select = [](const Values& wanted) {
        const auto& [profile, aspect, language] = wanted;
        if (padProfilePort() != profile) padSelectProfile(profile);
        if (presentAspectText() != aspect) presentSetAspectText(aspect.c_str());
        if (regionalCaptionLanguage() != language) regionalSetCaptionLanguage(language.c_str());
    };
    const Values before = values(), initial{1, "18:9", "en"};

    auto check = [&](int section, const char* group, const std::string& row, const std::string& current,
                     int up, const std::string& other, const Values& changed) {
        select(initial);
        jumpToRow({section, "", "", group, row, "", "", ""}, [&] { page.draw(); });
        auto focus = [&](const std::string& wanted) {
            std::string seen;
            focusedComboItem = &seen;
            page.draw();
            focusedComboItem = nullptr;
            expect(!g.OpenPopupStack.empty() && g.NavWindow == g.OpenPopupStack.back().Window && g.NavIdIsAlive &&
                       seen == wanted,
                   (row + " cursor on " + wanted + " (saw " + seen + ")").c_str());
        };
        auto open = [&] {
            page.confirm();
            page.draw(); // Enter released, let the popup's navigation settle.
            expect(!g.OpenPopupStack.empty() && !ImGui::IsKeyDown(ImGuiKey_Enter) && values() == initial,
                   (row + " opens on Enter without changing any value").c_str());
            focus(current);
        };
        auto move = [&] {
            for (int i = 0; i < up; ++i) page.tap(SDL_SCANCODE_UP, SDLK_UP);
            focus(other);
        };
        open();
        page.confirm();
        if (values() != initial)
            printf("  after Enter: profile %d, aspect %s, captions %s\n",
                   padProfilePort(), presentAspectText(), regionalCaptionLanguage());
        expect(g.OpenPopupStack.empty() && values() == initial, (row + " confirmed without moving keeps " + current).c_str());

        select(initial); // Start the movement checks from the same values even if Enter changed one.
        open();
        move();
        page.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        expect(g.OpenPopupStack.empty() && values() == initial, (row + " Escape after moving keeps " + current).c_str());

        open();
        move();
        page.confirm();
        expect(g.OpenPopupStack.empty() && values() == changed, (row + " alone changes to " + other).c_str());
    };
    check(CONTROLS, "Controller", "Controller profile", pad2, 1, pad1, {0, "18:9", "en"});
    check(LANGUAGE, "Subtitles", "Caption language", "English", 1, "Interface language", {1, "18:9", "auto"});
    check(DISPLAY, NC_("display", "Picture"), "Aspect", "Custom 18:9", 2, "21:9 wide", {1, "21:9", "en"});

    // The frame that switches from custom still draws its editor. Confirm the restored preset to close it.
    select(before);
    page.confirm();
    page.draw();
    page.confirm();
    expect(g.OpenPopupStack.empty() && values() == before, "restore the profile, aspect and caption language");
    opt::clearSubmenu(DISPLAY);
    opt::clearSubmenu(LANGUAGE);
    jumpToRow({CONTROLS, "", "", "Controller", "Controller profile", "", "", ""}, [&] { page.draw(); });
}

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
                ComboProbe combo{"##profile"};
                comboProbe = &combo;
                searchTestToggleFrame(window);
                comboProbe = nullptr;
                return combo;
            };
            auto click = [&](ImVec2 center) {
                clickAt(window, center, draw);
            };
            auto pick = [&](const ComboProbe& combo, const std::string& label) {
                for (const auto& [item, center] : combo.items) {
                    if (item == label) {
                        click(center);
                        return;
                    }
                }
                expect(false, "Controller profile option to click is present");
            };
            auto labels = [](const ComboProbe& combo) {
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

            checkComboKeys(window, pad1, pad2);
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

// Run with a preset of the movies' own in use so both Browse buttons are visible.
void checkShaderBrowse() {
    const KeepSettings keep{"present_shader", "present_shader_params", "present_shader_preset_params",
                            "present_shader_user_selection", "present_movie_shader"};
    const int edits = pictureEdits;
    const char* chosen = shaderChainPath();
    shaderChainEdit(0);
    const int previousChain = chosen != shaderChainPath();
    const std::string picture = shaderChainPath();
    shaderChainSetPath("browse-picture.slangp");
    shaderChainEdit(1);
    const std::string movie = shaderChainPath();
    const MovieCombo combo = drawMovieCombo();
    expect(combo.preview == "Its own" && combo.path == movie, "Browse shows the movies' own preset");
    const ImGuiID page = ImGui::FindWindowByName("Visible shader settings")->GetID("shader-test");
    const ImGuiID pictureScope = ImHashStr("shader", 0, ImHashStr("##rows0", 0, page));
    const char* keys[] = {"present_shader", "present_movie_shader"};
    const auto setting = [](const char* key) {
        const char* value = settingsGet(key);
        return std::string(value ? value : "(unset)");
    };
    for (int which : {0, 1}) {
        const ImGuiID button = ImHashStr("Browse...", 0, which ? combo.scope : pictureScope);
        const std::string other = setting(keys[1 - which]);
        auto pick = [&](const char* name, const std::string& path, bool accept) {
            const std::string label = std::string(keys[which]) + " Browse " + name;
            const std::string before = setting(keys[which]);
            const std::string& expected = accept ? path : before;
            ShaderPick probe{button, path.c_str()};
            shaderPick = &probe;
            ImGui::ActivateItemByID(button);
            drawShaderRows();
            expect(probe.dialogs == 1 && probe.field && before == probe.field && probe.applications == 0,
                   (label + " opens once and waits for the next draw").c_str());
            for (int frame : {1, 2}) {
                drawShaderRows();
                expect(probe.field && expected == probe.field && setting(keys[which]) == expected &&
                           setting(keys[1 - which]) == other && probe.applications == (accept ? 1 : 0),
                       (label + (accept ? " applied once" : " refused whole") + " after draw " +
                        std::to_string(frame)).c_str());
            }
            shaderPick = nullptr;
        };
        pick("1023 bytes", std::string(1023, 'a'), true);
        pick("1024 bytes", std::string(1024, 'b'), false);
        pick("UTF-8 across byte 1023", std::string(1022, 'c') + "\u3042.slangp", false);
        pick("after refusal", which ? "next-movie.slangp" : "next-picture.slangp", true);
    }
    shaderChainEdit(0);
    shaderChainSetPath(picture.c_str());
    shaderChainEdit(1);
    shaderChainSetPath(movie.c_str());
    drawShaderRows(); // Restore the fields as well as the chains, before KeepSettings restores the settings.
    shaderChainEdit(previousChain);
    pictureEdits = edits;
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
    checkShaderBrowse();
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
                            "present_shader_native", "present_shader_dir", "present_shader_next_key",
                            "present_shader_prev_key", "present_shader_user_selection", "present_movie_shader"}) {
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
        {"successive dot components still name the relative preset",
         "././/a.slangp", "TINT=0.75", "/a.slangp>TINT=0.25",
         "a.slangp", "TINT=0.75", "/a.slangp>TINT=0.25"},
        {"a dot at the end of a folder name and a parent component both count",
         "b.slangp", "", "lib./a.slangp>TINT=1|lib/../a.slangp>TINT=0",
         "lib/a.slangp", "", "lib./a.slangp>TINT=1|lib/../a.slangp>TINT=0"},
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
        {"off removes all spellings by their stored lengths", "lib/./a.slangp",
         "x.slangp|lib/a.slangp|y.slangp|./lib/./a.slangp", {0}, "x.slangp|y.slangp"},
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

    // Step through the window's folder list. The longer preset starts with the entire name of the first.
    const std::string root = "build/ui-search-paths-" + uniqueScratchSuffix();
    std::string folder = root;
    for (int i = 0; i < 4; ++i) folder += "/" + std::string(220, 'd');
    const std::string path = folder + "/" + std::string(1023 - folder.size() - sizeof(".slangp"), 'p') + ".slangp";
    const std::string longer = path + ".alt.slangp";
    expect(path.size() == 1023 && longer.size() == 1034, "folder preset paths are 1023 and 1034 bytes");
    const auto write = [](const std::string& file, const char* text) {
        return SDL_SaveFile(file.c_str(), text, strlen(text));
    };
    std::error_code error;
    const bool files = std::filesystem::create_directories(folder, error) &&
                       write(folder + "/p.slang", "#version 450\n#pragma parameter TINT \"Tint\" 0 0 1 0.25\n"
                                                  "#pragma stage vertex\nvoid main() {}\n"
                                                  "#pragma stage fragment\nvoid main() {}\n") &&
                       write(path, "shaders = 1\nshader0 = p.slang\nTINT = 0.25\n") &&
                       write(longer, "shaders = 1\nshader0 = p.slang\nTINT = 0.75\n");
    if (!files) {
#if defined(_WIN32) || defined(__APPLE__)
        printf("SKIP creating long preset files: %s\n", error ? error.message().c_str() : SDL_GetError());
#else
        expect(false, "create the long preset files");
#endif
    }
    const auto lengthError = [] {
        return strstr(shaderChainError(), "too long") && strstr(shaderChainError(), "1023 bytes");
    };
    const auto next = [&](const std::string& target) {
        if (files) expect(shaderPresetHotkey(SDL_SCANCODE_F5, SDL_KMOD_LSHIFT), "step to the next folder preset");
        else shaderChainSetPath(target.c_str());
    };
    const int available = compilerAvailable;
    compilerAvailable = 1;
    settingsSet("present_shader_dir", root.c_str());
    settingsSet("present_shader_next_key", "Shift+F5");
    shaderChainSetPath("");
    next(path);
    expect(path == shaderChainPath() && setting("present_shader") == path, "the 1023-byte preset is in use");
    shaderChainSetNative(1);
    settingsSet("present_shader_params", "TINT=0.5");
    settingsSet("present_shader_preset_params", "other.slangp>TINT=1");
    next(longer);
    expect(lengthError(), "the next folder preset reports the path limit");
    expect(path == shaderChainPath() && setting("present_shader") == path && shaderChainNative(),
           "the long sibling leaves the current preset and its resolution alone");
    expect(setting("present_shader_params") == "TINT=0.5" &&
               setting("present_shader_preset_params") == "other.slangp>TINT=1",
           "the long sibling leaves current and saved overrides alone");
    shaderChainSetPath("");
    expect(!*shaderChainPath() && !*shaderChainError(), "Off clears the refusal");
    next(path);
    expect(path == shaderChainPath() && setting("present_shader_params") == "TINT=0.5",
           "Off and back restores the 1023-byte preset's override");

    // A path read from settings before the device must not give its parameters to its prefix.
    shaderChainSetPath("");
    settingsSet("present_shader", longer.c_str());
    settingsSet("present_shader_params", "TINT=0.75");
    expect(!shaderChainSetPath(settingsGet("present_shader")) && lengthError() && !*shaderChainPath() &&
               setting("present_shader") == longer && setting("present_shader_params") == "TINT=0.75",
           "an overlong preset in settings stays whole and off");
    shaderChainSetPath(path.c_str());
    expect(path == shaderChainPath() && !*shaderChainError() && setting("present_shader_params") == "TINT=0.5" &&
               setting("present_shader_preset_params").find(path + ">") == std::string::npos,
           "choosing the prefix gets its own override after an overlong setting");

    shaderChainEdit(1);
    const int mode = shaderChainMovieMode();
    const std::string movie = mode == 2 ? shaderChainPath() : mode == 1 ? "none" : "same";
    shaderChainSetPath("none");
    expect(!shaderChainSetPath(longer.c_str()) && lengthError() && shaderChainMovieMode() == 1 &&
               !*shaderChainPath() && setting("present_movie_shader") == "none",
           "refusing an overlong movie preset preserves its mode, path and setting");
    shaderChainSetPath(movie.c_str());
    shaderChainEdit(0);
    expect(!*shaderChainError(), "the movie path error stays on the movie chain");

    // Type one spelling and step through the two files as the folder lists them.
    const std::string lib = root + "/lib", a = lib + "/a.slangp", b = lib + "/b.slangp";
    const std::string dotted = lib + "/./a.slangp";
    expect(std::filesystem::create_directories(lib, error) && write(a, "") && write(b, ""),
           "create the two folder presets");
    settingsSet("present_shader_dir", lib.c_str());
    settingsSet("present_shader_prev_key", "Ctrl+F5");
    settingsSet("present_shader_native", "");
    shaderChainSetPath(dotted.c_str());
    shaderChainSetNative(1);
    settingsSet("present_shader_params", "TINT=0.75");
    settingsSet("present_shader_preset_params", (a + ">TINT=0.25").c_str());
    expect(dotted == shaderChainPath() && setting("present_shader") == dotted, "keep the typed ./ spelling");
    expect(shaderPresetHotkey(SDL_SCANCODE_F5, SDL_KMOD_LSHIFT) && b == shaderChainPath() &&
               setting("present_shader") == b && !shaderChainNative() && setting("present_shader_params").empty() &&
               setting("present_shader_preset_params") == dotted + ">TINT=0.75",
           "Shift+F5 from lib/./a selects b and saves a's current override once");
    expect(shaderPresetHotkey(SDL_SCANCODE_F5, SDL_KMOD_LCTRL) && a == shaderChainPath() &&
               setting("present_shader") == a && shaderChainNative() && setting("present_shader_params") == "TINT=0.75" &&
               setting("present_shader_preset_params").empty(),
           "Ctrl+F5 restores a's override and PS1 resolution under the folder spelling");
    shaderChainSetNative(1);
    expect(setting("present_shader_native") == dotted, "the folder spelling adds no second PS1 entry");
    shaderChainSetPath(dotted.c_str());
    expect(dotted == shaderChainPath() && setting("present_shader") == dotted && shaderChainNative() &&
               setting("present_shader_params") == "TINT=0.75" && setting("present_shader_preset_params").empty(),
           "choosing the dotted spelling directly keeps the override in use");

    // Each step caches the index of the path it started on. A different file outside
    // the folder starts at the first entry, even when the cached path named a.
    shaderChainSetPath((".//" + a).c_str());
    expect(shaderPresetHotkey(SDL_SCANCODE_F5, SDL_KMOD_LSHIFT) && b == shaderChainPath(),
           "a leading .// keeps the relative preset's position");
    shaderChainSetPath(("/" + a).c_str());
    expect(shaderPresetHotkey(SDL_SCANCODE_F5, SDL_KMOD_LSHIFT) && a == shaderChainPath(),
           "an absolute path cannot reuse the relative preset's index");
#ifndef _WIN32
    expect(shaderPresetHotkey(SDL_SCANCODE_F5, SDL_KMOD_LSHIFT) && b == shaderChainPath(),
           "step from the folder spelling of a");
    shaderChainSetPath((lib + "\\a.slangp").c_str());
    expect(shaderPresetHotkey(SDL_SCANCODE_F5, SDL_KMOD_LSHIFT) && a == shaderChainPath(),
           "a literal backslash matches neither the cached path nor the folder entry");
#endif

    const auto distinct = [&](const std::string& first, const std::string& second) {
        const std::string pair = first + " and " + second;
        settingsSet("present_shader_native", "");
        shaderChainSetPath(first.c_str());
        shaderChainSetNative(1);
        settingsSet("present_shader_params", "TINT=0.75");
        settingsSet("present_shader_preset_params", (second + ">TINT=0.25").c_str());
        shaderChainSetPath(second.c_str());
        expect(second == shaderChainPath() && setting("present_shader") == second && !shaderChainNative() &&
                   setting("present_shader_params") == "TINT=0.25" &&
                   setting("present_shader_preset_params") == first + ">TINT=0.75",
               (pair + " keep separate overrides and PS1 resolution on the way out").c_str());
        shaderChainSetNative(1);
        expect(setting("present_shader_native") == first + "|" + second, (pair + " have two PS1 entries").c_str());
        shaderChainSetPath(first.c_str());
        expect(first == shaderChainPath() && setting("present_shader") == first && shaderChainNative() &&
                   setting("present_shader_params") == "TINT=0.75" &&
                   setting("present_shader_preset_params") == second + ">TINT=0.25",
               (pair + " restore separate overrides on the way back").c_str());
        shaderChainSetNative(0);
        expect(!shaderChainNative() && setting("present_shader_native") == second,
               (pair + " let the first PS1 entry be removed independently").c_str());
    };
    distinct(".//a.slangp", "/a.slangp");
    distinct("././/a.slangp", "/a.slangp");
#ifndef _WIN32
    distinct("lib/a.slangp", "lib\\a.slangp");
    distinct(".\\a.slangp", "a.slangp");
#endif
    compilerAvailable = available;
    std::filesystem::remove_all(root, error);
    expect(!error, "remove the long preset folder and files");

    shaderChainSetPath("a.slangp"); // The chain's own choice changes only with a path the list can hold.
    shaderChainSetNative(previousNative);
    shaderChainSetPath(previousPath.c_str());
    for (const auto& [key, value] : saved) put(key, value ? value->c_str() : nullptr);
    shaderChainEdit(previousChain);
}

// Without a device no preset loads: Recommended then has none in use, whatever the file's name.
void checkRecommendedUnloaded() {
    const std::string folder = "build/ui-search-shaders-" + uniqueScratchSuffix();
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
    const std::string folder = "build/ui-search-movies-" + uniqueScratchSuffix();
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
        opt::row("B note", nullptr, opt::SIMPLE | opt::PAGE_ONLY); // The page's alone: it does not count.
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
    expect(opt::lastCategories.at(section)[1].words == "B row", "B's list of settings leaves out the page's own row");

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

std::string spaced(const std::string& text) { // each run of spaces and line ends one space
    std::string words;
    for (char c : text) {
        if (c != ' ' && c != '\n' && c != '\r' && c != '\t') words += c;
        else if (!words.empty() && words.back() != ' ') words += ' ';
    }
    return words;
}

std::string searchPageText(int section = menu::SEARCH) { // (logging draws what the window clips too)
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(800, 650));
    ImGui::Begin("Settings");
    ImGui::LogToBuffer();
    menu::drawSection(section);
    const std::string words = spaced(GImGui->LogBuffer.c_str());
    ImGui::LogFinish();
    ImGui::End();
    ImGui::EndFrame();
    return words;
}

// The Search page while nothing is typed: common wishes, each with its setting's place, and choosing one
// opens that setting's row.
void checkSearchWishes() {
    using namespace menu;
    const char* mode = settingsGet("menu_mode");
    const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
    const std::string previousQuery = opt::query;
    const bool previousChangedOnly = opt::changedOnly;
#ifdef VERSION_JP
    constexpr size_t wishes = 10; // Its battles are in Japanese already.
#else
    constexpr size_t wishes = 11;
#endif
    expect(std::size(opt::wishes) == wishes, "the wishes of this release");

    auto forget = [] { // the first wish's row leaves the index
        const auto* row = opt::entryOf(opt::wishes[0].key);
        if (row) opt::entries.erase(opt::entries.begin() + (row - opt::entries.data()));
    };
    auto known = [] { return opt::entryOf(opt::wishes[0].key) != nullptr; };
    auto open = [] { // the page, nothing typed, till its index is made (a few sections a frame)
        frame(SEARCH, "");
        for (int i = 1; i < SECTION_COUNT && !opt::indexReady; ++i) frame(SEARCH);
        return opt::indexReady;
    };

    opt::changedOnly = false;
    for (const char* menuMode : {"simple", "advanced"}) {
        const std::string in = std::string(menuMode) + ": ";
        settingsSet("menu_mode", menuMode);
        opt::opened(false);
        expect(open(), (in + "the index is made as Search opens, with nothing typed").c_str());
        const std::string words = searchPageText();
        size_t at = 0;
        for (const auto& wish : opt::wishes) {
            const auto* row = opt::entryOf(wish.key);
            const auto* spec = opt::findSpec(wish.key);
            expect(row && spec && row->label == spec->label, (in + wish.key + " has its row in the index").c_str());
            if (!row) continue;
            const std::string place = opt::placeOf(row->section, row->submenuLabel, row->group);
            const std::string line = spaced(std::string(tr(wish.words)) + " " + place + " " + row->about);
            const size_t found = words.find(line, at);
            expect(!row->about.empty() && found != std::string::npos,
                   (in + "\"" + wish.words + "\" shows " + place + " and its setting's description, in its turn").c_str());
            if (found != std::string::npos) at = found;
        }
        expect(words.find(std::string(tr("Widescreen")) + " " + tr("Display") + " > " + tr("Picture") + " ") != std::string::npos,
               (in + "Widescreen stands beside Display > Picture").c_str());
        // A setting this build or mode does not show: its wish neither. The index is not made again each frame.
        forget();
        const std::string without = searchPageText();
        expect(!known() && without.find(tr(opt::wishes[0].words)) == std::string::npos &&
                   without.find(tr(opt::wishes[1].words)) != std::string::npos,
               (in + "a wish without its row is left out, the others stay").c_str());
        // Made again as the page opens again, and for translations read again.
        frame(DISPLAY);
        expect(open() && known(), (in + "the index is made again as Search opens again").c_str());
        forget();
        l10nReload();
        expect(open() && known(), (in + "the index is made again with the translations").c_str());
        opt::invalidateSearchIndex();
        frame(SEARCH, "aspect");
        expect(opt::indexReady && known(), (in + "typed words have the whole index in their first frame").c_str());
        expect(searchPageText().find(tr(opt::wishes[1].words)) == std::string::npos,
               (in + "no wishes while words are typed").c_str());
        opt::changedOnly = true;
        opt::invalidateSearchIndex();
        frame(SEARCH, "");
        expect(!opt::indexReady && searchPageText().find(tr(opt::wishes[1].words)) == std::string::npos,
               (in + "Only changed shows no wishes and needs no index").c_str());
        opt::changedOnly = false;
    }

    // Off and without a Japanese disc that row is grey: the cursor goes to the disc's row after it.
    const char* voices = settingsGet("japanese_battle_voices");
    const auto previousVoices = voices ? std::optional<std::string>(voices) : std::nullopt;
    settingsSetInt("japanese_battle_voices", 1);
    const char* menuMouse = settingsGet("menu_mouse");
    const auto previousMouse = menuMouse ? std::optional<std::string>(menuMouse) : std::nullopt;
    withMenuWindow([&](SDL_Window* window) {
        auto draw = [&] { return searchTestMenuFrame(window); };
        auto press = [&](SDL_Scancode scancode, SDL_Keycode key) {
            for (bool down : {true, false}) {
                pushKey(window, scancode, key, down);
                draw();
            }
        };
        for (const char* menuMode : {"simple", "advanced"}) {
            const std::string in = std::string(menuMode) + ": ";
            settingsSet("menu_mode", menuMode);
            opt::opened(false);
            for (const auto& wish : opt::wishes) {
                const ImGuiID queryId = activateSearchQuery(window);
                for (int i = 0; i < SECTION_COUNT && !opt::indexReady; ++i) draw();
                draw(); // (the wishes' first frame)
                ImGuiWindow* pane = GImGui->NavWindow;
                const ImGuiID show = pane->GetID("##search_show");
                std::vector<ImGuiID> path{queryId, show};
                for (const auto& before : opt::wishes) {
                    path.push_back(ImHashStr("###wish", 0, pane->GetID(before.key)));
                    if (&before == &wish) break;
                }
                bool walked = GImGui->NavId == queryId;
                for (size_t i = 1; i < path.size(); ++i) {
                    press(SDL_SCANCODE_DOWN, SDLK_DOWN);
                    walked &= GImGui->NavId == path[i];
                }
                expect(walked && GImGui->NavCursorVisible,
                       (in + "Down goes from the box over Show to \"" + wish.words + "\"").c_str());
                applySearchTextInput(window);
                const int section = opt::entryOf(wish.key)->section;
                press(SDL_SCANCODE_RETURN, SDLK_RETURN);
                draw();
                const auto& cursor = opt::searchTestCursor;
                expect(draw() == section && cursor.size() >= 1 && cursor[0]->key == wish.key,
                       (in + "Enter opens " + sectionNames[section] + " with the cursor on " + wish.key).c_str());
            }
            activateSearchQuery(window);
            for (int i = 0; i < SECTION_COUNT && !opt::indexReady; ++i) draw();
            draw();
            press(SDL_SCANCODE_DOWN, SDLK_DOWN);
            press(SDL_SCANCODE_DOWN, SDLK_DOWN);
            applySearchTextInput(window);
            ImGuiWindow* pane = GImGui->NavWindow;
            press(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            expect(draw() == SEARCH && GImGui->NavWindow != pane, (in + "Back leaves the wishes for the sections").c_str());
        }

        // The wish under the cursor, or under the mouse, is lit as a row's label is, and it alone.
        settingsSetInt("menu_mouse", 1);
        activateSearchQuery(window);
        for (int i = 0; i < SECTION_COUNT && !opt::indexReady; ++i) draw();
        draw();
        press(SDL_SCANCODE_DOWN, SDLK_DOWN);
        press(SDL_SCANCODE_DOWN, SDLK_DOWN);
        applySearchTextInput(window);
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        auto line = [&] { return ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[g.NavLayer]); };
        auto lit = [&](const ImRect& wish) {
            const ImU32 purple = ImGui::GetColorU32(ImVec4(1, 0.19f, 1, 1)); // (skin::pushOptionText)
            const auto& corners = pane->DrawList->VtxBuffer;
            return std::any_of(corners.begin(), corners.end(), [&](const ImDrawVert& corner) {
                return corner.col == purple && wish.Contains(corner.pos);
            });
        };
        const ImRect first = line();
        draw();
        const bool one = lit(first);
        press(SDL_SCANCODE_DOWN, SDLK_DOWN);
        const ImRect second = line();
        draw();
        expect(one && lit(second) && !lit(first), "the wish under the cursor is lit, and it alone");
        clickAt(window, ImVec2(pane->Pos.x + 1, first.GetCenter().y), draw); // beside them: the mouse is in charge
        const MenuTouch mouse{window, "Search - "};
        mouse.pushMotion(first.GetCenter(), {}, 0);
        draw();
        draw();
        expect(!g.NavCursorVisible && lit(first) && !lit(second), "the wish under the mouse is lit, and it alone");
        clickAt(window, first.GetCenter(), draw);
        draw();
        const auto& cursor = opt::searchTestCursor;
        expect(draw() == DISPLAY && cursor.size() >= 1 && cursor[0]->key == opt::wishes[0].key,
               "a click on a wish opens its setting");
        opt::opened(false);
        resetSearchTestMenu();
    });

    if (previousMouse) settingsSet("menu_mouse", previousMouse->c_str());
    else settingsUnset("menu_mouse");
    if (previousVoices) settingsSet("japanese_battle_voices", previousVoices->c_str());
    else settingsUnset("japanese_battle_voices");
    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    opt::changedOnly = previousChangedOnly;
    opt::rowsNow.clear(); // (frame() calls no finishPage)
    opt::opened(false);
}

// The words that find a setting: its name, its keys, its values' names, some that no page shows, and those of the
// wish it grants. Those results come first; what has the words in its description alone follows under a heading.
void checkSearchWords() {
    using namespace menu;
    const char* mode = settingsGet("menu_mode");
    const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
    const std::string previousQuery = opt::query;
    const bool previousChangedOnly = opt::changedOnly;
    opt::changedOnly = false;

    using Rows = std::vector<const opt::Entry*>;
    auto results = [](const std::string& words) {
        frame(SEARCH, words.c_str());
        Rows rows;
        for (const auto& r : opt::searchTestMatches) {
            rows.push_back(opt::entryFor(r.section, r.submenu, r.group, r.label.c_str(), r.part));
        }
        return rows;
    };
    auto byName = [](const opt::Entry* e) { return opt::matchOf(e, e->label.c_str()) == opt::NAME_MATCH; };
    auto at = [](const Rows& rows, const char* key) { // its row's place among them, or past the last
        const opt::Entry* row = opt::entryOf(key);
        return size_t(std::find(rows.begin(), rows.end(), row) - rows.begin());
    };
    auto first = [&](const Rows& rows, const char* key) {
        return !rows.empty() && rows[0] == opt::entryOf(key) && byName(rows[0]);
    };
    auto split = [](const std::string& text, const std::string& by) {
        std::vector<std::string> parts;
        for (size_t from = 0, end; from < text.size(); from = end + by.size()) {
            end = std::min(text.find(by, from), text.size());
            parts.push_back(text.substr(from, end - from));
        }
        return parts;
    };

    for (const char* menuMode : {"simple", "advanced"}) {
        const std::string in = std::string(menuMode) + ": ";
        const bool simple = strcmp(menuMode, "simple") == 0;
        settingsSet("menu_mode", menuMode);
        opt::opened(false);
        frame(SEARCH, "aspect");
        expect(simpleSettings() == simple && strcmp(presentAspectText(), "4:3tv") == 0, (in + "the picture is 4:3").c_str());

        // Each hidden word: the first result says it, and its setting is among those found by name.
        int settings = 0;
        for (const auto& spec : opt::table()) {
            const opt::Entry* row = spec.searched ? opt::entryOf(spec.key.c_str()) : nullptr;
            if (!row) continue; // no such words, or no such row in this build or mode
            ++settings;
            for (const std::string& words : split(spec.searched, ", ")) {
                const Rows rows = results(words);
                const bool says = !rows.empty() && byName(rows[0]) &&
                                  (rows[0]->lowHidden + "\n" + rows[0]->lowName + "\n" + rows[0]->lowValues).find(words) !=
                                      std::string::npos;
                expect(says && at(rows, spec.key.c_str()) < rows.size() && byName(row),
                       (in + "\"" + words + "\" finds " + spec.key + ", what it names first").c_str());
            }
        }
        expect(settings >= (simple ? 20 : 30), (in + "the settings with hidden words have their rows").c_str());
        for (const auto& wish : opt::wishes) {
            for (const char* words : {wish.words, wish.key}) {
                const Rows rows = results(words);
                const size_t found = at(rows, wish.key);
                expect(found < rows.size() && byName(rows[found]) && (words == wish.key || found == 0),
                       (in + "\"" + words + "\" finds " + wish.key).c_str());
            }
        }

        for (const char* words : {"second", "language", "swap languages", "Select+Triangle", "Ctrl+T"}) {
            const Rows rows = results(words);
            const size_t found = at(rows, "text_second");
            expect(found < rows.size() && byName(rows[found]), (in + words + " finds Second language").c_str());
        }

        // Every value's name finds its setting, whichever is chosen; those that many settings have are left out.
        std::string missed;
        for (const auto& entry : opt::entries) {
            for (const std::string& value : split(entry.values, "\n")) {
                snprintf(opt::query, sizeof opt::query, "%s", value.c_str());
                opt::readQuery();
                if (!byName(&entry)) missed += " " + entry.label + ": " + value;
            }
        }
        expect(missed.empty(), (in + "every value's name finds its setting" + missed).c_str());
        const std::pair<const char*, const char*> values[] = {
            {"16:9 widescreen", "aspect"}, {"16:9 wide", "aspect"}, {"21:9", "aspect"}, {"stretch", "scale"},
            {"bicubic", "present_filter"}, {"nintendo", "button_symbols"}, {"instant", "text_speed"},
            {"deutsch", "ui_language"}};
        for (const auto& [words, key] : values) {
            expect(first(results(words), key), (in + "\"" + words + "\" finds " + key + " first").c_str());
        }
        for (const char* words : {"off", "on", "original", "automatic", "4x", "60"}) {
            const Rows rows = results(words);
            size_t before = 0; // the rows with that word in their name, keys or descriptions
            for (const auto& entry : opt::entries) {
                before += (entry.lowName + "\n" + entry.lowText).find(words) != std::string::npos;
            }
            const size_t named = size_t(std::count_if(rows.begin(), rows.end(), byName));
            expect(rows.size() <= before + 4 && rows.size() < opt::entries.size(),
                   (in + "values' names add little to \"" + words + "\"").c_str());
            if (!strcmp(words, "off") || !strcmp(words, "original"))
                expect(rows.size() == before && named < 5, (in + "no value's name answers \"" + words + "\"").c_str());
        }

        // The order: by name, then by description, each part as the menu has it, and no row twice or lost.
        for (const char* words : {"widescreen", "xp", "lag", "speed", "colour", "the", "a", "save states", "aspect"}) {
            const Rows rows = results(words);
            const size_t names = size_t(std::find_if_not(rows.begin(), rows.end(), byName) - rows.begin());
            bool ordered = true;
            for (size_t i = 1; i < rows.size(); ++i) ordered &= i == names || rows[i - 1] < rows[i];
            for (size_t i = names; i < rows.size(); ++i) ordered &= !byName(rows[i]);
            const auto having = std::count_if(opt::entries.begin(), opt::entries.end(), [](const auto& entry) {
                return opt::matchOf(&entry, entry.label.c_str()) != opt::NO_MATCH;
            });
            expect(!rows.empty() && ordered && long(rows.size()) == long(having) && opt::matches == int(having),
                   (in + "\"" + words + "\": by name, then by description, each once").c_str());
            const std::string page = searchPageText();
            const size_t heading = page.find(tr("In descriptions"));
            expect((heading != std::string::npos) == (names < rows.size()) &&
                       (heading == std::string::npos || page.find(tr("In descriptions"), heading + 1) == std::string::npos),
                   (in + "\"" + words + "\": the heading stands once, over what matches in its description").c_str());
        }
        expect(first(results("widescreen"), "aspect"), (in + "widescreen lists Aspect first").c_str());
        Rows rows = results("lag");
        expect(first(rows, "upscale") && at(rows, "interpolation") < rows.size() && !byName(opt::entryOf("volume")),
               (in + "lag finds what costs and what delays").c_str());
        rows = results("xp");
        auto name = [](const char* key) { return std::string(tr(opt::entryOf(key)->label.c_str())); };
        const size_t framing = at(rows, "expanded_vertical");
        expect(first(rows, "exp_multiplier") && framing < rows.size() &&
                   (simple || at(rows, "scripted_exp_multiplier") < framing),
               (in + "xp lists the EXP rows before Vertical framing").c_str());
        const std::string page = searchPageText();
        const size_t heading = page.find(tr("In descriptions"));
        expect(page.find(name("exp_multiplier")) < heading && heading < page.find(name("expanded_vertical")),
               (in + "the heading stands between the EXP rows and Vertical framing").c_str());
        results("disable_battle_flashes");
        const std::string flashes = searchPageText();
        expect(flashes.find(name("disable_battle_flashes")) != std::string::npos &&
                   flashes.find("epilepsy") == std::string::npos,
               (in + "the hidden words are not shown").c_str());

        // Nothing found: Simple says where the other settings are.
        const opt::Entry* modeRow = nullptr;
        for (const auto& entry : opt::entries) {
            if (entry.label == "Settings mode") modeRow = &entry;
        }
        expect(modeRow && modeRow->section == SYSTEM, (in + "Settings mode has its row").c_str());
        const std::string place = std::string(tr(sectionNames[SYSTEM])) + " > " + tr(modeRow ? modeRow->group.c_str() : "") +
                                  " > " + tr("Settings mode");
        char more[256];
        snprintf(more, sizeof more, tr("Advanced settings show more: %s."), place.c_str());
        const std::string none = tr("No setting matches.");
        expect(results("qzxv-no-such-setting").empty(), (in + "nonsense finds nothing").c_str());
        const std::string empty = searchPageText();
        expect(simple ? empty.find(none + " " + more) != std::string::npos
                      : empty.find(none) != std::string::npos && empty.find(more) == std::string::npos,
               (in + (simple ? "nothing found says that Advanced settings show more" : "nothing found says only that")).c_str());
        opt::changedOnly = true;
        results("");
        expect(searchPageText().find(more) == std::string::npos, (in + "Only changed says nothing of Advanced settings").c_str());
        opt::changedOnly = false;
    }
    // Advanced chosen among the results, Search still open: its settings are found by all their words too.
    settingsSet("menu_mode", "simple");
    opt::opened(false);
    const bool none = results("stutter").empty();
    settingsSet("menu_mode", "advanced");
    expect(none && first(results("stutter"), "vsync_wait"), "the index follows the settings mode while Search is open");

    opt::Entry noted;
    for (const char* value : {"On: 60 frames per second", "Off", "144 Hz", "My pack: Spanish", "Small", "all", "Small"})
        opt::noteValue(noted, value);
    expect(noted.values == "60 frames per second\nMy pack: Spanish\nSmall\nall",
           "a value's name is noted once and whole, without the On before it");

    // Capitals of the menu's languages are the same letters.
    std::string letters = "ABC \u00C0\u00C9\u00D6\u00D8\u00DE\u00D7 \u0152 \u0410\u041F\u0420\u042F \u0401 \u00DF\u00FF \u65E5\u672C";
    opt::lower(letters);
    expect(letters == "abc \u00E0\u00E9\u00F6\u00F8\u00FE\u00D7 \u0153 \u0430\u043F\u0440\u044F \u0451 \u00DF\u00FF \u65E5\u672C",
           "accented and Cyrillic capitals become small letters");
    const int language = l10nIsAutomatic() ? L10N_AUTOMATIC : l10nLanguage();
    for (int i = 0; i < l10nLanguageCount(); ++i) {
        const std::string in = std::string(l10nLanguageCode(i)) + ": ";
        l10nSetLanguage(i);
        expect(first(results("widescreen"), "aspect"), (in + "widescreen lists Aspect first").c_str());
        std::string label = tr("Interface language");
        opt::lower(label);
        const Rows named = results(label);
        const size_t found = at(named, "ui_language");
        expect(found < named.size() && byName(named[found]), (in + "a name in small letters finds its row").c_str());
        if (!strcmp(l10nLanguageCode(i), "ru")) expect(label != tr("Interface language"), "ru: the name has a capital");
        bool wished = true;
        for (const auto& wish : opt::wishes) {
            const Rows granted = results(tr(wish.words));
            const size_t row = at(granted, wish.key);
            wished &= row < granted.size() && byName(granted[row]);
        }
        expect(wished, (in + "each wish typed finds its setting").c_str());
    }
    l10nSetLanguage(language);

    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    opt::changedOnly = previousChangedOnly;
    opt::rowsNow.clear(); // (frame() calls no finishPage)
    opt::opened(false);
}

// The categories a page last listed in the settings mode in use.
std::vector<std::string> shownCategories(int section) {
    std::vector<std::string> names;
    for (const auto& category : menu::opt::lastCategories[section]) {
        if (category.rows > 0) names.push_back(category.id);
    }
    return names;
}

const menu::opt::Category& listedCategory(int section, const std::string& name) {
    static const menu::opt::Category none;
    for (const auto& category : menu::opt::lastCategories[section]) {
        if (category.id == name) return category;
    }
    return none;
}

// Packs has three categories, the only ones L2/R2 step through. The pack libraries are parts of the last one:
// drawn when it is open, and told apart by Search, as each has a Folder, a Pack, Contents, an On/Off and a Reload.
void checkPackCategories() {
    using namespace menu;
    const char* mode = settingsGet("menu_mode");
    const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
    const std::string previousQuery = opt::query;
    const bool previousChangedOnly = opt::changedOnly;
    const std::string makers = "For pack makers";
    const std::vector<std::string> libraries = {"Field textures", "Field sprites", "Lettering", "Portraits",
                                                "Cel HUD and icons"};
    settingsSet("menu_mode", "advanced");
    opt::changedOnly = false;
    opt::opened(false);
    frame(PACKS);
    expect(shownCategories(PACKS) == std::vector<std::string>{"Pack folders", "Memory", makers},
           "Packs lists Pack folders, Memory and For pack makers");
    expect(listedCategory(PACKS, makers).words ==
               "Discovery, Uncompressed discovery PNGs, Compare replacements, Field textures, Field sprites, Lettering, "
               "Portraits, Cel HUD and icons",
           "the list describes For pack makers by its rows and its libraries' names");
    for (const std::string& name : shownCategories(PACKS)) {
        opt::openCategory(PACKS, name.c_str());
        size_t drawn = 0;
        opt::rowsNow.clear(); // (this harness calls no finishPage)
        withFrame(PACKS, nullptr, false, [&] { drawn = opt::rowsNow.size(); });
        expect(opt::inCategory(PACKS) && drawn > 0 && (int)drawn == listedCategory(PACKS, name).rows,
               ("Packs > " + name + " draws each of its rows").c_str());
    }

    // The rows the libraries share, each once a library.
    opt::invalidateSearchIndex();
    auto parts = [&](const char* label) {
        std::vector<std::string> found;
        for (const auto& result : opt::searchTestMatches) {
            if (result.section == PACKS && result.group == makers && result.label == label) found.push_back(result.part);
        }
        return found;
    };
    frame(SEARCH, "contents");
    expect(parts("Contents") == libraries, "contents finds the Contents of each library");
    frame(SEARCH, "folder");
    expect(parts("Folder") == libraries, "folder finds the Folder of each library");
    frame(SEARCH, "lettering contents");
    expect(parts("Contents") == std::vector<std::string>{"Lettering"}, "lettering contents finds that library's alone");
    frame(SEARCH, "compare replacements");
    expect(matched(PACKS, makers.c_str(), "Compare replacements"), "compare replacements -> Packs > For pack makers");

    settingsSet("menu_mode", "simple");
    opt::opened(false);
    frame(PACKS);
    expect(shownCategories(PACKS) == std::vector<std::string>{"Pack folders"}, "Simple Packs has Pack folders alone");
    opt::invalidateSearchIndex();
    frame(SEARCH, "texture pack");
    expect(matched(PACKS, "Pack folders", "Texture pack") && !matched(PACKS, makers.c_str(), "Texture pack"),
           "Simple Search finds no library of For pack makers");
    settingsSet("menu_mode", "advanced");
    opt::opened(false);

    withMenuWindow([&](SDL_Window* window) {
        resetSearchTestMenu();
        auto draw = [&] { return searchTestMenuFrame(window); };
        auto press = [&](SDL_Scancode scancode, SDL_Keycode key, SDL_Keymod mod = SDL_KMOD_NONE) {
            for (bool down : {true, false}) {
                pushKey(window, scancode, key, down, mod);
                draw();
            }
        };
        auto open = [] {
            const char* title = opt::submenuTitle(PACKS);
            return opt::inCategory(PACKS) && title ? std::string(title) : std::string();
        };
        draw(); // (the menu opens)
        showSetupSection(PACKS);
        opt::openCategory(PACKS, "Pack folders");
        draw();
        draw();
        pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, true, SDL_KMOD_LCTRL);
        draw();
        std::vector<std::string> steps;
        for (int i = 0; i < 3; ++i) press(SDL_SCANCODE_DOWN, SDLK_DOWN, SDL_KMOD_LCTRL), steps.push_back(open());
        for (int i = 0; i < 3; ++i) press(SDL_SCANCODE_UP, SDLK_UP, SDL_KMOD_LCTRL), steps.push_back(open());
        pushKey(window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, false);
        draw();
        expect(steps == std::vector<std::string>{"Memory", makers, makers, "Memory", "Pack folders", "Pack folders"},
               "Ctrl+Down and Ctrl+Up step through the three categories and stop at the ends");

        // A result opens at its own library's row, not at the first of that name.
        activateSearchQuery(window);
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.windowID = SDL_GetWindowID(window);
        text.text.text = "lettering reload";
        expect(SDL_PushEvent(&text), "queue the library's name and Reload");
        draw();
        pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, true);
        pushKey(window, SDL_SCANCODE_RETURN, SDLK_RETURN, false);
        for (int i = 0; i < 5; ++i) draw();
        applySearchTextInput(window);
        expect(open() == makers, "Return opens Packs > For pack makers for lettering reload");
        ImGuiContext& g = *GImGui;
        // Its rows' table is the fourth: the category's own rows, then a table a library.
        const ImGuiID table = g.NavWindow ? ImHashStr("##rows3", 0, g.NavWindow->GetID("packs")) : 0;
        const std::string button = std::string(tr("Read the files again")) + "##diag_reload2";
        expect(g.NavWindow && g.NavIdIsAlive && g.NavId == ImHashStr(button.c_str(), 0, table),
               "the cursor is on Lettering's Reload");
    });

    opt::opened(false);
    opt::changedOnly = previousChangedOnly;
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
}

std::string packDefault = "./ui-search-no-pack-folder"; // every pack's folder beside the executable (enginePackDir)

// What a pack's row in Packs > Pack folders says of it, a line each, as the Search page's index keeps its help.
std::vector<std::string> packHelp(const char* label) {
    menu::opt::invalidateSearchIndex();
    frame(menu::SEARCH, "pack");
    std::vector<std::string> lines;
    if (const auto* row = menu::opt::entryFor(menu::PACKS, "", "Pack folders", label)) {
        for (size_t at = 0, end; at < row->text.size(); at = end + 1) {
            end = std::min(row->text.find('\n', at), row->text.size());
            lines.push_back(row->text.substr(at, end - at));
        }
    }
    lines.resize(std::max<size_t>(lines.size(), 4));
    return lines;
}

// Every kind of picture with no choice of its own: it follows a chosen pack, as before the choices had names.
void resetPictures() {
    portraitPackSelect("original");
    portraitMenuPackSelect("original");
    portraitBattlePackSelect("original");
    textureSetAppearance(PC_TEX_TEXT, 0); // (HD letters off)
    for (int kind : {PC_TEX_3D, PC_TEX_SPRITE, PC_TEX_HUD, PC_TEX_BATTLE_HUD, PC_TEX_TEXT, PC_TEX_ICON,
                     PC_TEX_PORTRAIT, PC_TEX_MENU_PORTRAIT, PC_TEX_BATTLE_PORTRAIT}) {
        textureSetFilter(kind, TEXTURE_FILTER_NEAREST);
    }
}

// Every kind of picture on Original by choice: a chosen pack changes none of them.
void originalPictures() {
    resetPictures();
    for (int kind : {PC_TEX_3D, PC_TEX_SPRITE, PC_TEX_HUD, PC_TEX_BATTLE_HUD, PC_TEX_TEXT, PC_TEX_ICON}) {
        textureSetAppearance(kind, 0);
    }
}

void unsetPictures() {
    for (const char* key : {"texture_style_3d", "texture_style_sprite", "texture_style_hud", "texture_style_battle_hud",
                            "texture_style_text", "texture_style_icon", "texture_filter_3d", "texture_filter_sprite",
                            "texture_filter_hud", "texture_filter_battle_hud", "texture_filter_text",
                            "texture_filter_icon", "texture_filter_portrait", "texture_filter_menu_portrait",
                            "texture_filter_battle_portrait", "portrait_set", "menu_portrait_set",
                            "battle_portrait_set", "text_glyphs", "hud_upscale", "battle_hud_upscale"}) {
        settingsUnset(key);
    }
}

// The packs' rows with small packs of the test's own: each says first whether its pack is found and shown, and
// what keeps it from the picture. Off keeps the folder for On.
void checkPackStatus(const std::string& scratch) {
    using namespace menu;
    namespace fs = std::filesystem;
    const std::string previousQuery = opt::query, previousDefault = packDefault, disc = texturePackVersion();
    const std::string packs = scratch + "/packs/";
    auto folder = [](const std::string& path) {
        std::error_code error;
        fs::create_directories(path, error);
        expect(!error, "make a folder for the test's packs");
    };
    auto file = [](const std::string& path, const std::string& text) {
        expect(SDL_SaveFile(path.c_str(), text.data(), text.size()), "write a file for the test's packs");
    };
    folder(packs + "nothing");
    folder(packs + "textures/" + disc);
    file(packs + "textures/" + disc + "/pack.ini", "name=Plain textures\nauthor=Nobody\n");
    folder(packs + "beetle");
    file(packs + "beetle/1a2b3c-4d5e6f.png", "x");
    folder(packs + "hud/cel-4x/" + disc);
    file(packs + "hud/cel-4x/" + disc + "/sprites.txt", "4 2560 256 4 4 test\n");
    folder(packs + "portraits/plain/" + disc);
    file(packs + "portraits/plain/portrait.ini", "name=Plain\n");
    folder(packs + "sprites/" + disc);
    folder(packs + "glyphs/" + disc);
    const std::string portraits = "Dialogue portraits, Menu portraits, Battle portraits";
    const std::string all = "3D textures, Sprites, HUD, Battle HUD, Text, Battle icons, " + portraits;
    const struct {
        const char *key, *label;
        std::string folder, pictures;
        bool byDisc; // it holds a folder named after the disc
    } known[] = {{"texture_pack", "Texture pack", packs + "textures", all, true},
                 {"beetle_pack", "Beetle PSX pack", packs + "beetle", all, false},
                 {"ui_packs", "HUD packs", packs + "hud", "HUD, Battle HUD, Battle icons", false},
                 {"portrait_packs", "Portrait packs", packs + "portraits", portraits, false},
                 {"sprite_packs", "Sprite packs", packs + "sprites", "Sprites", true},
                 {"glyph_packs", "Glyph packs", packs + "glyphs", "Text", true}};
    const std::string off = "Now: none, the game's own.", unused = "Found, not shown: no picture uses it yet.",
                      at1x = "Found, not shown: Resolution is 1x. Set it higher in Display > Quality.",
                      hidden = "Found, not shown: Compare replacements hides it (hotkey: F12).";
    resetPictures();
    for (const auto& pack : known) {
        // Texture pack and HUD packs open with a one-line plain description so packStatus stays within the box's first three lines.
        const size_t status = !strcmp(pack.key, "texture_pack") || !strcmp(pack.key, "ui_packs") ? 1 : 0;
        auto is = [&](const std::string& line, const std::string& want, const char* what) {
            expect(line == want, (std::string(pack.label) + ", " + what + ": " + line).c_str());
        };
        const std::string kept = std::string(pack.key) + "_kept", beside = packDefaultFolder(pack.key);
        // As a settings file from before has it: off, and no folder kept.
        settingsSet(pack.key, "none");
        packReload(pack.key);
        std::vector<std::string> help = packHelp(pack.label);
        if (!strcmp(pack.key, "texture_pack"))
            is(help[0], "Shows a pack's redrawn textures in place of the game's.", "plain first sentence");
        if (!strcmp(pack.key, "ui_packs"))
            is(help[0], "Shows a pack's redrawn windows, gauges and icons.", "plain first sentence");
        is(help[status], off, "off in an older settings file");
        if (!beside.empty()) is(help[status + 1], "On: looks for packs in " + beside + ".", "what On would do");
        packSwitch(pack.key, true);
        expect(settingsGet(pack.key) == nullptr && settingsGet(kept.c_str()) == nullptr,
               "On with no folder kept is the default folder");
        is(packHelp(pack.label)[status], beside.empty() ? off : "No packs there: " + beside + ".", "an empty default folder");

        packUse(pack.key, (packs + "nothing").c_str());
        help = packHelp(pack.label);
        is(help[status],
           (pack.byDisc ? "Not found: no " + disc + " folder in " : "No packs there: ") + packs + "nothing.",
           "a folder with no pack in it");
        if (!strcmp(pack.key, "ui_packs"))
            expect(help[status + 1].find(disc) != std::string::npos, "HUD packs says which folder this disc reads");

        int before[PC_TEX_CLASSES], after[PC_TEX_CLASSES];
        for (int kind = 0; kind < PC_TEX_CLASSES; ++kind) before[kind] = textureAppearance(kind);
        packUse(pack.key, pack.folder.c_str());
        for (int kind = 0; kind < PC_TEX_CLASSES; ++kind) after[kind] = textureAppearance(kind);
        const std::string used = "Found, used for: " + pack.pictures + ".";
        help = packHelp(pack.label);
        is(help[status], at1x, "found, at 1x");
        if (!strcmp(pack.key, "beetle_pack")) {
            // It is picked to be seen: every kind that shows the original takes it at once.
            is(help[status + 1], "Now: " + pack.folder, "its folder");
            hiresSetUpscale(4);
            is(packHelp(pack.label)[status], used, "found, at 4x");
            expect(!packUnused(pack.key), "a Beetle PSX pack just picked is used for all pictures");
            for (int kind : {PC_TEX_3D, PC_TEX_SPRITE, PC_TEX_HUD, PC_TEX_BATTLE_HUD, PC_TEX_TEXT, PC_TEX_ICON})
                expect(textureAppearance(kind) == 5, "a Beetle PSX pack just picked is each kind's art");
            expect(!strcmp(portraitPackSelected(), PORTRAIT_TEXTURE_PACK) &&
                       !strcmp(portraitMenuPackSelected(), PORTRAIT_TEXTURE_PACK) &&
                       !strcmp(portraitBattlePackSelected(), PORTRAIT_TEXTURE_PACK),
                   "a Beetle PSX pack just picked gives every face");
        } else {
            expect(std::equal(before, before + PC_TEX_CLASSES, after),
                   "a new folder leaves every kind of picture as it was");
            is(help[status + 1], unused, "found, at 1x and used by no picture");
            is(help[status + 2], "Now: " + pack.folder, "its folder");
            hiresSetUpscale(4);
            is(packHelp(pack.label)[status], unused, "found, at 4x");
            expect(packUnused(pack.key), "a found pack no picture uses can be given to all");
        }
        packUseForAll(pack.key);
        is(packHelp(pack.label)[status], used, "given to all pictures");
        expect(!packUnused(pack.key), "a pack in use is not offered again");
        textureReplacementsShow(0);
        is(packHelp(pack.label)[status], hidden, "hidden by the comparison");
        textureReplacementsShow(1);

        packSwitch(pack.key, false);
        const char* set = settingsGet(pack.key);
        expect(set && strcmp(set, "none") == 0, "Off is none in the settings file, as every version reads it");
        help = packHelp(pack.label);
        is(help[status], off, "off");
        is(help[status + 1], "On: looks for packs in " + pack.folder + ".", "the folder kept");
        packSwitch(pack.key, true);
        set = settingsGet(pack.key);
        expect(set && pack.folder == set && settingsGet(kept.c_str()) == nullptr, "On brings the folder back");
        is(packHelp(pack.label)[status], used, "on again");
        if (!strcmp(pack.key, "texture_pack")) {
            frame(SEARCH, "replacement draws");
            expect(matched(PACKS, "Pack folders", "Texture pack"), "replacement draws -> Texture pack, while there is one");
        }
        packSwitch(pack.key, false);
        const int reloads = packReloads();
        const unsigned revision = settingsRevision();
        expect(!packUse(pack.key, "Results\nvolume=7"), "Use refuses a folder with a line break");
        set = settingsGet(pack.key);
        const char* saved = settingsGet(kept.c_str());
        expect(set && !strcmp(set, "none") && saved && pack.folder == saved && packReloads() == reloads &&
                   settingsRevision() == revision,
               "a refused folder leaves the pack off, its folder kept and nothing reloaded");
        packUse(pack.key, pack.folder.c_str());
        expect(settingsGet(kept.c_str()) == nullptr, "Use forgets the folder that was kept");
        resetPictures();
        if (!strcmp(pack.key, "beetle_pack")) {
            // Partial categories (e.g. 3D textures already using Cel 8x) still offer "Use it for all pictures",
            // and choosing it beside an active texture pack gives the Beetle pack precedence.
            textureSetAppearance(PC_TEX_3D, 9);
            expect(packUnused(pack.key), "partial categories still offer Use it for all pictures for a Beetle pack");
            packUse("texture_pack", (packs + "textures").c_str());
            texturePackBeetleSetFirst(0);
            packUseForAll(pack.key);
            expect(!packUnused(pack.key), "Beetle pack covers every picture after Use it for all pictures");
            expect(texturePackBeetleFirst() == 1, "Use it for all pictures gives a Beetle pack precedence over texture_pack");
            texturePackBeetleSetFirst(0);
            packSwitch("texture_pack", false);

            // Some kinds only: its help names the others. Another folder leaves the player's choices as they are.
            originalPictures();
            textureSetAppearance(PC_TEX_3D, 5);
            textureSetAppearance(PC_TEX_SPRITE, 5);
            textureSetAppearance(PC_TEX_TEXT, 6);
            packUse(pack.key, pack.folder.c_str());
            expect(textureAppearance(PC_TEX_HUD) == 0 && textureAppearance(PC_TEX_TEXT) == 6 &&
                       !strcmp(portraitPackSelected(), "original"),
                   "a folder picked while a picture uses a pack leaves the others as they are");
            help = packHelp(pack.label);
            is(help[status], "Found, used for: 3D textures, Sprites.", "used by two kinds");
            is(help[status + 1], "Not used for: HUD, Battle HUD, Text, Battle icons, " + portraits + ".",
               "the kinds it is not used for");
            is(help[status + 2], "Now: " + pack.folder, "its folder, below");
            expect(packUnused(pack.key), "used by two kinds, it can be given to all");

            // Art the player chose for a kind stays; the rest takes the pack.
            originalPictures();
            textureSetAppearance(PC_TEX_TEXT, 6);
            packUse(pack.key, pack.folder.c_str());
            expect(textureAppearance(PC_TEX_TEXT) == 6 && textureAppearance(PC_TEX_HUD) == 5 &&
                       !strcmp(portraitPackSelected(), PORTRAIT_TEXTURE_PACK),
                   "a kind with other art keeps it when a Beetle PSX pack is picked");
            is(packHelp(pack.label)[status + 1], "Not used for: Text.", "the kind with other art is named");
            // (Cel 8x for 3D textures is the port's own library: no picture uses this pack yet.)
            originalPictures();
            textureSetAppearance(PC_TEX_3D, 9);
            packUse(pack.key, pack.folder.c_str());
            expect(textureAppearance(PC_TEX_3D) == 9 && textureAppearance(PC_TEX_HUD) == 5 &&
                       !strcmp(portraitPackSelected(), PORTRAIT_TEXTURE_PACK),
                   "3D textures on Cel 8x keep it when a Beetle PSX pack is picked, the others take the pack");
            is(packHelp(pack.label)[status + 1], "Not used for: 3D textures.", "3D textures on Cel 8x are named");

            // The folder it was unpacked into: the pack is the folder in it.
            originalPictures();
            folder(packs + "unpacked/a-texture-replacements");
            file(packs + "unpacked/read me.txt", "x");
            file(packs + "unpacked/a-texture-replacements/1a2b3c-4d5e6f.png", "x");
            packUse(pack.key, (packs + "unpacked").c_str());
            set = settingsGet(pack.key);
            expect(set && !strcmp(set, (packs + "unpacked/a-texture-replacements").c_str()),
                   (std::string("a folder one too high is the pack's own: ") + (set ? set : "none")).c_str());
            is(packHelp(pack.label)[status], used, "found one folder down");
            resetPictures();

            // Picked as the texture pack, it goes to its own row, and the texture pack stays.
            packUse(pack.key, "");
            const std::string textures = packs + "textures";
            packUse("texture_pack", textures.c_str());
            expect(!strcmp(packTaker("texture_pack", pack.folder.c_str()), pack.key) &&
                       !strcmp(packTaker("texture_pack", (packs + "unpacked").c_str()), pack.key),
                   "a Beetle PSX pack picked as the texture pack is known for one");
            expect(!strcmp(packTaker("texture_pack", textures.c_str()), "texture_pack") &&
                       !strcmp(packTaker("texture_pack", (packs + "nothing").c_str()), "texture_pack") &&
                       !strcmp(packTaker("texture_pack", ""), "texture_pack") &&
                       !strcmp(packTaker("ui_packs", pack.folder.c_str()), "ui_packs"),
                   "no other folder is taken for one, and only the texture pack's row looks");
            packSwitch("texture_pack", false);
            packUse(pack.key, pack.folder.c_str());
            resetPictures();
        }
        if (!strcmp(pack.key, "portrait_packs")) {
            // A folder containing only a portrait set missing this disc's version folder is not found,
            // is not offered for "Use it for all pictures", and still reports regional unavailability if selected.
            folder(packs + "portraits-noversion/only");
            file(packs + "portraits-noversion/only/portrait.ini", "name=Missing region\n");
            packUse(pack.key, (packs + "portraits-noversion").c_str());
            is(packHelp(pack.label)[status], "No packs there: " + packs + "portraits-noversion.",
               "a portrait set missing its version folder is not found");
            expect(!packUnused(pack.key), "a portrait set missing its version folder is not offered to all");
            expect(portraitPackSelect("only") && !portraitPackEnabled(),
                   "selecting a portrait set without a version folder stays disabled");
            PortraitPackStats missingStats;
            portraitPackStats(&missingStats);
            expect(!strcmp(missingStats.message, "Regional set unavailable; using originals"),
                   "selecting a portrait set without a version folder keeps its regional message");
            portraitPackSelect("original");

            // Beside one valid set, a broken set missing its version folder is ignored for count and Use for all.
            packUse(pack.key, pack.folder.c_str());
            folder(packs + "portraits/aaa-broken");
            file(packs + "portraits/aaa-broken/portrait.ini", "name=Broken set\n");
            packReload(pack.key);
            is(packHelp(pack.label)[status], unused, "one valid set plus one missing its version folder");
            expect(packUnused(pack.key), "one valid portrait set is still offered even beside a broken set");
            packUseForAll(pack.key);
            expect(!strcmp(portraitPackSelected(), "plain") && portraitPackEnabled(),
                   "Use it for all pictures selects the valid portrait set, skipping the broken one");
            resetPictures();
            std::error_code rmErr;
            std::filesystem::remove_all(packs + "portraits/aaa-broken", rmErr);
            packReload(pack.key);

            // Calling portraitPackReload() directly (as Extras does) invalidates For pack makers > Portraits > Contents.
            auto readPortraitContents = [&] {
                HelpRow row{PACKS, "", "For pack makers", "Contents", "", "Portraits"};
                HelpPage page{};
                ImGui::NewFrame();
                ImGui::SetNextWindowSize(ImVec2(800, 650));
                ImGui::Begin("Portraits contents test");
                opt::readHelp(drawSection, row, false, page);
                ImGui::End();
                ImGui::EndFrame();
                return opt::readRows.empty() ? std::string() : opt::readRows[0].control.value;
            };
            const std::string beforeExtra = readPortraitContents();
            expect(beforeExtra == "plain: Plain, 0 pictures",
                   ("For pack makers > Portraits > Contents reads initial count (got '" + beforeExtra + "')").c_str());
            file(packs + "portraits/plain/" + disc + "/sample.png", "x");
            portraitPackReload(); // direct reload (Extras gallery.cpp), without bumping packReloads()
            const std::string afterExtra = readPortraitContents();
            expect(afterExtra == "plain: Plain, 1 pictures",
                   ("For pack makers > Portraits > Contents refreshes after direct portraitPackReload() (got '" +
                    afterExtra + "')")
                       .c_str());
            std::filesystem::remove(packs + "portraits/plain/" + disc + "/sample.png", rmErr);

            // Two valid sets (both with this disc's version folder): neither is auto-given to all.
            folder(packs + "portraits/second/" + disc);
            file(packs + "portraits/second/portrait.ini", "name=Second\n");
            packReload(pack.key);
            is(packHelp(pack.label)[status], unused, "two sets");
            expect(!packUnused(pack.key), "of two portrait sets neither is given to all");
        }
        if (!strcmp(pack.key, "texture_pack")) {
            for (int kind : {PC_TEX_3D, PC_TEX_SPRITE, PC_TEX_HUD, PC_TEX_BATTLE_HUD, PC_TEX_TEXT, PC_TEX_ICON})
                textureSetAppearance(kind, 0); // (with no choice of their own they follow the pack chosen)
            folder(packs + "textures/" + disc + "/movies");
            packReload(pack.key);
            is(packHelp(pack.label)[status], "Found, used for: Pack movies.", "movies alone");
            resetPictures();
        }
        hiresSetUpscale(1);
        settingsSet(pack.key, "none");
        packReload(pack.key);
    }

#ifdef XG_UI_SEARCH_SHADER_PROBE
    // A pack put beside the executable while the game runs: Reload finds it.
    packDefault = packs + "later";
    settingsUnset("texture_pack");
    packReload("texture_pack");
    expect(packHelp("Texture pack")[1] == "No packs there: " + packDefault + ".", "no pack beside the executable yet");
    folder(packDefault + "/" + disc);
    packReload("texture_pack");
    hiresSetUpscale(4);
    std::vector<std::string> help = packHelp("Texture pack");
    expect(help[1] == unused && help[2] == "Now: " + packDefault + " (the default).",
           "Reload finds a pack put beside the executable since");
    packUse("texture_pack", packDefault.c_str());
    expect(settingsGet("texture_pack") == nullptr, "the folder beside the executable is not written down");
#endif

    // The same by the row's own controls: the button, then Off and On by the keyboard.
    resetPictures();
    hiresSetUpscale(4);
    packUse("texture_pack", (packs + "textures").c_str());
    withMenuWindow([&](SDL_Window* window) {
        resetSearchTestMenu();
        auto draw = [&] { return searchTestMenuFrame(window); };
        auto press = [&](SDL_Scancode scancode, SDL_Keycode key) {
            for (bool down : {true, false}) {
                pushKey(window, scancode, key, down);
                draw();
            }
            draw();
        };
        draw(); // (the menu opens)
        showSetupSection(PACKS);
        opt::openCategory(PACKS, "Pack folders");
        draw();
        draw();
        ImGuiContext& g = *GImGui;
        if (!g.NavWindow) {
            expect(false, "Packs > Pack folders has the cursor");
            return;
        }
        const ImGuiID row = ImHashStr("texture_pack", 0, ImHashStr("##rows0", 0, g.NavWindow->GetID("packs")));
        const ImGuiID onOff = ImHashStr("##on", 0, row);
        ImGui::ActivateItemByID(ImHashStr(tr("Use it for all pictures"), 0, row));
        for (int i = 0; i < 3; ++i) draw();
        expect(textureAppearance(PC_TEX_HUD) == 5 && !strcmp(portraitPackSelected(), PORTRAIT_TEXTURE_PACK),
               "Use it for all pictures gives the pack to every kind");
        expect(g.NavIdIsAlive && g.NavId == onOff, "the cursor goes on at Off and On as that button goes");
        press(SDL_SCANCODE_RETURN, SDLK_RETURN);
        press(SDL_SCANCODE_UP, SDLK_UP);
        press(SDL_SCANCODE_RETURN, SDLK_RETURN);
        const char* set = settingsGet("texture_pack");
        expect(set && !strcmp(set, "none"), "Off, by the keyboard");
        press(SDL_SCANCODE_RETURN, SDLK_RETURN);
        press(SDL_SCANCODE_DOWN, SDLK_DOWN);
        press(SDL_SCANCODE_RETURN, SDLK_RETURN);
        set = settingsGet("texture_pack");
        expect(set && packs + "textures" == set, "On, by the keyboard, with the same folder");
    });

    resetPictures();
    hiresSetUpscale(1);
    settingsUnset("upscale");
    packDefault = previousDefault;
    for (const auto& pack : known) {
        settingsUnset((std::string(pack.key) + "_kept").c_str());
        settingsSet(pack.key, "none");
        packReload(pack.key);
    }
    unsetPictures();
    opt::opened(false);
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
}

#ifdef XG_UI_SEARCH_SHADER_PROBE
// Display > Textures and art: a choice nothing is installed for stays in the list, grey and with "(no pack)"
// after its name; saved, it is still the one shown, and the row says what shows now. (checkPackStatus made the packs.)
void checkPackChoices(const std::string& scratch) {
    using namespace menu;
    using Names = std::vector<std::string>;
    const std::string previousQuery = opt::query, packs = scratch + "/packs/";
    enum { SCENERY, SPRITES, HUD, BATTLE_HUD, TEXT, ICONS, DIALOGUE, MENU, BATTLE, ROWS };
    auto rows = [] {
        std::vector<AppearanceCombo> combos;
        opt::openCategory(DISPLAY, "Textures and art");
        appearanceCombos = &combos;
        frame(DISPLAY);
        appearanceCombos = nullptr;
        expect(combos.size() == ROWS, "Textures and art draws nine rows of choices");
        combos.resize(ROWS);
        return combos;
    };
    auto help = [](const char* label) {
        opt::invalidateSearchIndex();
        frame(SEARCH, "pack");
        const auto* row = opt::entryFor(DISPLAY, "", "Textures and art", label);
        return row ? row->text : std::string();
    };
    const std::string gone = "No pack for this choice: the game's own pictures show.";
    for (const char* label : {"3D textures", "Sprites", "HUD", "Battle HUD", "Text", "Battle icons", "Dialogue portraits",
                              "Menu portraits", "Battle portraits"}) {
        expect(!help(label).empty(), "each kind of picture has a text of its own (without one its neighbour's would show)");
    }
    const Names filters = {"Original", "Linear", "Edge"}, upscaled = {"Original", "Linear", "Edge", "Upscaled 2x", "Upscaled 4x"};
    resetPictures();
    opt::opened(false);
    auto combos = rows();
    expect(combos[SCENERY].items == filters && combos[SPRITES].items == filters && combos[HUD].items == upscaled &&
               combos[BATTLE_HUD].items == upscaled && combos[TEXT].items == upscaled && combos[ICONS].items == upscaled &&
               combos[DIALOGUE].items == filters && combos[MENU].items == filters && combos[BATTLE].items == filters,
           "with no pack every other choice can be chosen");
    const Names scenery = {"Texture pack (no pack)", "Cel 8x (no pack)"}, face = {"Texture pack (no pack)"},
                hud = {"Texture pack (no pack)", "Cel 2x (no pack)", "Cel 4x (no pack)", "Cel 8x (no pack)"},
                text = {"Texture pack (no pack)", "Enhanced text (no pack)"};
    expect(combos[SCENERY].grey == scenery && combos[SPRITES].grey == scenery && combos[HUD].grey == hud &&
               combos[BATTLE_HUD].grey == hud && combos[TEXT].grey == text && combos[ICONS].grey == hud &&
               combos[DIALOGUE].grey == face && combos[MENU].grey == face && combos[BATTLE].grey == face,
           "with no pack the choices that need one are grey, each still in the list");
    expect(combos[HUD].tall, "the HUD's nine choices show at once: the cursor cannot scroll to a grey one");

    packUse("ui_packs", (packs + "hud").c_str()); // (cel-4x alone)
    packUse("sprite_packs", (packs + "sprites").c_str());
    packUse("glyph_packs", (packs + "glyphs").c_str());
    combos = rows();
    expect(combos[HUD].items.back() == "Cel 4x" &&
               combos[HUD].grey == Names{"Texture pack (no pack)", "Cel 2x (no pack)", "Cel 8x (no pack)"},
           "HUD artwork at 4x: Cel 4x can be chosen, 2x and 8x are grey");
    expect(combos[SPRITES].items.back() == "Cel 8x" && combos[SPRITES].grey == face, "a sprite pack: Cel 8x for Sprites");
    expect(combos[TEXT].items.back() == "Enhanced text" && combos[TEXT].grey == face, "a glyph pack: Enhanced text");
    expect(combos[SCENERY].grey == scenery, "those packs give 3D textures nothing");
    packUse("texture_pack", (packs + "textures").c_str());
    combos = rows();
    expect(combos[SCENERY].grey.empty() && combos[SPRITES].grey.empty() && combos[DIALOGUE].grey.empty() &&
               combos[HUD].grey == Names{"Cel 2x (no pack)", "Cel 8x (no pack)"},
           "a texture pack: Texture pack for every kind, Cel 8x for 3D textures");

    // Portrait set missing its version folder shows grey with "(no pack)" in Display > Textures and art.
    packUse("portrait_packs", (packs + "portraits-noversion").c_str());
    combos = rows();
    expect(std::find(combos[DIALOGUE].grey.begin(), combos[DIALOGUE].grey.end(), "Missing region (no pack)") !=
               combos[DIALOGUE].grey.end() &&
               std::find(combos[DIALOGUE].items.begin(), combos[DIALOGUE].items.end(), "Missing region") ==
                   combos[DIALOGUE].items.end(),
           "Display > Textures and art disables a portrait set missing its version folder");
    packSwitch("portrait_packs", false);
    settingsUnset("portrait_packs_kept");
    settingsSet("portrait_packs", "none");
    packReload("portrait_packs");

    // Chosen, then the packs are turned off.
    textureSetAppearance(PC_TEX_HUD, 8);
    textureSetAppearance(PC_TEX_SPRITE, 9);
    textureSetAppearance(PC_TEX_3D, 5);
    portraitPackSelect(PORTRAIT_TEXTURE_PACK);
    combos = rows();
    expect(combos[HUD].preview == "Cel 4x" && combos[SPRITES].preview == "Cel 8x" && combos[SCENERY].preview == "Texture pack" &&
               combos[DIALOGUE].preview == "Texture pack",
           "each choice shown by its name while its pack is there");
    expect(help("HUD").find(gone) == std::string::npos, "nothing to say of a pack that is there");
    for (const char* key : {"texture_pack", "ui_packs", "sprite_packs", "glyph_packs"}) packSwitch(key, false);
    combos = rows();
    expect(combos[HUD].preview == "Cel 4x (no pack)" && combos[HUD].selected == combos[HUD].preview &&
               combos[SPRITES].preview == "Cel 8x (no pack)" && combos[SCENERY].preview == "Texture pack (no pack)" &&
               combos[DIALOGUE].preview == "Texture pack (no pack)" && combos[DIALOGUE].selected == combos[DIALOGUE].preview,
           "each choice still the one shown once its pack is gone");
    for (const char* label : {"HUD", "Sprites", "3D textures", "Dialogue portraits"}) {
        // (After the line every changed setting begins with.)
        std::string text = help(label);
        if (text.rfind("Changed from the default", 0) == 0) text.erase(0, text.find('\n') + 1);
        expect(text.rfind(gone, 0) == 0, "a choice whose pack is gone says first what shows now");
    }
    expect(help("Battle HUD").find(gone) == std::string::npos, "a choice that needs no pack does not");

    resetPictures();
    for (const char* key : {"texture_pack", "ui_packs", "sprite_packs", "glyph_packs"}) {
        settingsUnset((std::string(key) + "_kept").c_str());
        settingsSet(key, "none");
        packReload(key);
    }
    unsetPictures();
    opt::opened(false);
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
}
#endif

// Query the cached index on visible frames, even when the frame that built it was clipped.
void checkSaveStateShortcuts(bool clipped) {
    using namespace menu;
    frame(SEARCH, "Shift+F9");
    expect(matched(SAVES, "Save states", "New save"),
           clipped ? "clipped index: Shift+F9 -> New save" : "ordinary index: Shift+F9 -> New save");
    frame(SEARCH, "Shift+F8");
    expect(matched(SAVES, "Save states", "Last load"),
           clipped ? "clipped index: Shift+F8 includes Last load" : "ordinary index: Shift+F8 includes Last load");
    frame(SEARCH, "Shift+F7");
    expect(matched(SAVES, "Save states", "Last save"),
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

// The overlay, the log and the sound queue's measurements (diagnostics.cpp) are rows as the others are.
void checkDiagnosticsSearch(bool clipped) {
    using namespace menu;
    const std::string previousQuery = opt::query;
    const std::string index = std::string(simpleSettings() ? "Simple " : "Advanced ") +
                              (clipped ? "clipped index: " : "ordinary index: ");
    const char* const rows[][2] = {{"performance overlay", "Performance overlay"},
                                   {"performance log", "Performance log"},
                                   {"audio queue", "Audio queue"},
                                   {"audio target", "Audio target"},
                                   {"underruns", "Underruns"}};
    for (const auto& [query, label] : rows) {
        frame(SEARCH, query);
        const auto& result = opt::firstMatch; // where Enter goes
        const char* submenu = !strcmp(label, "Performance overlay") ? "" : "diagnostics";
        const bool found = matched(DISPLAY, "Performance", label) && result.section == DISPLAY &&
                           result.submenu == submenu && result.label == label;
        if (simpleSettings()) expect(!matched(DISPLAY, "Performance", label), (index + query + " is Advanced's").c_str());
        else expect(found, (index + query + " -> Display > Performance > " + label).c_str());
    }
    frame(SEARCH, "compare replacements");
    expect(!matched(DISPLAY, "Performance", "Compare replacements"),
           (index + "Compare replacements is not among Display's rows").c_str());

    if (!simpleSettings()) {
        // Audio target is measured: a changed Latency is Latency's alone, to show and to reset.
        const char* latency = settingsGet("audio_latency");
        const auto previous = latency ? std::optional<std::string>(latency) : std::nullopt;
        const bool previousChangedOnly = opt::changedOnly;
        settingsSetInt("audio_latency", 120);
        opt::changedOnly = true;
        frame(SEARCH, "audio");
        expect(matched(AUDIO, "Sound", "Latency") && !matched(DISPLAY, "Performance", "Audio target"),
               (index + "Only changed lists the changed Latency without Audio target").c_str());
        opt::changedOnly = previousChangedOnly;
        if (previous) settingsSet("audio_latency", previous->c_str());
        else settingsUnset("audio_latency");
    }
    frame(SEARCH, previousQuery.c_str());
}

// The words of a player with a problem find System's report, in Simple settings too. (Diagnostic ZIP, the facts alone, is
// a row of the Advanced ones.)
void checkReportSearch(bool clipped) {
    using namespace menu;
    const std::string index = std::string(simpleSettings() ? "Simple " : "Advanced ") +
                              (clipped ? "clipped index: " : "ordinary index: ");
    for (const char* words : {"bug", "report", "problem", "github", "zip"}) {
        frame(SEARCH, words);
        expect(matched(SYSTEM, "Report a problem", "Bug report"),
               (index + words + " -> System > Report a problem > Bug report").c_str());
    }
    frame(SEARCH, "diagnostic zip");
    expect(matched(DISPLAY, "Performance", "Diagnostic ZIP") == !simpleSettings(),
           (index + "diagnostic zip -> Display > Performance > Diagnostics > Diagnostic ZIP, of the Advanced settings only").c_str());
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

    // Count keys across all Saves groups and submenus, including rows with several keys.
    std::map<std::string, int> counts;
    for (const auto& entry : opt::entries) {
        if (entry.section != SAVES) continue;
        for (const auto* spec : opt::specsOf(entry.keys.c_str())) ++counts[spec->key];
    }
    auto check = [&](const char* key, const char* group, const char* label, const char* shortcut = nullptr) {
        const std::string destination = std::string(" -> Saves > ") + group + " > " + label;
        const auto* row = opt::entryFor(SAVES, "", group, label);
        expect(counts[key] == 1 && row && row->keys == key, (index + "one " + key + destination).c_str());

        const char* query = shortcut ? shortcut : key;
        frame(SEARCH, query);
        const auto& result = opt::firstMatch;
        expect(result.set && result.section == SAVES && result.submenu.empty() &&
                   result.group == group && result.label == label,
               (index + query + destination).c_str());
    };
    check("rewind", "Rewind", "Rewind", "Select+L2");
    check("rewind_seconds", "Rewind", "How far back");
    check("rewind_interval", "Rewind", "Rewind smoothness");
    check("rewind_interval", "Rewind", "Rewind smoothness", "capture every N frames");
    check("rewind_budget", "Rewind", "Rewind memory");
    check("rewind_lanes", "Rewind", "Compare threads");

    opt::changedOnly = previousChangedOnly;
    frame(SEARCH, previousQuery.c_str());
}

void checkPartyNameRows() {
    using namespace menu;
    for (const char* member : {"fei", "elly", "citan", "bart", "billy", "rico", "emeralda", "chuchu", "maria"}) {
        const std::string key = std::string("name_") + member;
        const auto* choice = opt::findSpec(key.c_str());
        const auto* custom = opt::findSpec((key + "_custom").c_str());
        expect(choice && choice->get && choice->set && choice->simple && custom && custom->simple,
               (key + " has both a choice and a custom spelling in Simple mode").c_str());
    }
}

void checkRewindRowReset() {
    using namespace menu;
    const auto* interval = opt::findSpec("rewind_interval");
    const auto* lanes = opt::findSpec("rewind_lanes");
    const bool ready = interval && interval->get && interval->set && lanes && lanes->get && lanes->set;
    expect(ready, "Rewind smoothness and Compare threads have spec callbacks");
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

    for (auto [frames, label] : {std::pair{1, "Smoothest"}, {2, "Balanced"}, {4, "Best performance"}}) {
        interval->set(interval->arg, frames);
        expect(interval->value() == frames && interval->words() == label, "Rewind smoothness preserves stored intervals");
    }
    interval->set(interval->arg, 1);
    lanes->set(lanes->arg, 2);
    expect(interval->value() == 1 && lanes->value() == 2, "The two rewind rows keep distinct choices");
    opt::changedOnly = true;
    opt::rowsNow.clear(); // Earlier search frames did not call finishPage.
    withFrame(SEARCH, "rewind_", false, [&] {
        expect(matched(SAVES, "Rewind", "Rewind smoothness") && matched(SAVES, "Rewind", "Compare threads"),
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
        expect(!matched(SAVES, "Rewind", "Compare threads") && !lanes->isChanged(),
               "Only changed drops Compare threads after reset");
        expect(matched(SAVES, "Rewind", "Rewind smoothness") && interval->value() == 1,
               "Only changed keeps Rewind smoothness at its chosen interval");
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
    frame(SEARCH, "on a gamepad"); // (both rows' words)
    expect(opt::entryFor(SAVES, "", "Save states", "Save state buttons") &&
               opt::entryFor(SAVES, "", "Rewind", "Rewind"),
           "Only changed keeps Save state buttons and Rewind indexed");
    expect(matched(SAVES, "Save states", "Save state buttons"), "Only changed finds Save state buttons");
    expect(!matched(SAVES, "Rewind", "Rewind"), "Only changed excludes Rewind");

    opt::changedOnly = false;
    frame(SEARCH);
    expect(matched(SAVES, "Save states", "Save state buttons"), "Every setting finds Save state buttons");
    expect(matched(SAVES, "Rewind", "Rewind"), "Every setting finds Rewind");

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
        {"Card in", 1}, {"Image", 1}, {"Backups", 1}, {"Saves", 1}, {"Single save", 1}, {"Save folder", 1}};
    auto cardCounts = [](const auto& rows) {
        std::map<std::string, int> counts;
        for (const auto& row : rows) {
            if (row.section == SAVES && row.group == "Memory cards") ++counts[row.label];
        }
        return counts;
    };

    opt::changedOnly = false;
    opt::invalidateSearchIndex();
    frame(SEARCH, "cards");
    expect(!simpleSettings() && opt::indexReady, "Advanced rebuilt the Search index for cards");
    expect(cardCounts(opt::entries) == expected, "Advanced indexes each Memory cards row once");
    expect(cardCounts(opt::searchTestMatches) == expected, "Every setting finds each Memory cards row once");
    const auto* image = opt::entryFor(SAVES, "", "Memory cards", "Image");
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
    expect(std::any_of(opt::entries.begin(), opt::entries.end(), [](const auto& row) { return row.section != SAVES; }),
           "Simple Search still indexes other sections");
    expect(cardCounts(opt::entries) == expected, "Simple Search indexes every Memory cards row");
    expect(cardCounts(opt::searchTestMatches) == expected, "Simple Search finds every Memory cards row for cards");

    opt::rowsNow.clear(); // Search frames do not call finishPage.
    frame(SAVES);
    // Memory cards closes the page. Its second row, Image, is the only setting among its six rows.
    std::vector<const opt::RowRecord*> drawn;
    for (const auto& row : opt::rowsNow)
        if (!row.plain) drawn.push_back(&row);
    bool cards = drawn.size() > expected.size();
    for (size_t i = 0; cards && i < expected.size(); ++i) {
        const auto& specs = drawn[drawn.size() - expected.size() + i]->specs;
        cards = i == 1 ? specs.size() == 1 && specs.front() == imageSpec : specs.empty();
    }
    expect(cards,
           "The Simple Memory cards group draws five keyless rows, Save folder too, and the selected slot's Image");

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
        const auto* row = opt::entryFor(SAVES, "", "Save states", "Save state buttons");
        if (!row || row->keys != key) return false;
        for (const auto& result : opt::searchTestMatches) {
            if (result.section == row->section && result.submenu.empty() &&
                result.group == row->group && result.label == row->label) return true;
        }
        return false;
    };
    expect(findsButtons(key), "state_buttons finds Saves > Save states > Save state buttons");
    expect(findsButtons("Select+R1"), "Select+R1 finds Saves > Save states > Save state buttons");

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

// Where the settings are: the categories of the pages below in their order, and the rows of those that name
// them. "(A)" after a row: only Advanced settings show it. The index lists what the pages draw, so a row
// moved, lost or drawn twice fails here: put a new row of these categories in the list too.
// Long labels wrap onto a second line of their column instead of clipping; one-line labels do not move.
// Search still finds renamed rows by their earlier names and terms.
void checkWrappedLabelsAndOldNames() {
    using namespace menu;
    const char* mode = settingsGet("menu_mode");
    const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
    const std::string previousQuery = opt::query;
    settingsSet("menu_mode", "advanced");
    opt::invalidateSearchIndex();

    const struct {
        const char* query;
        int section;
        const char* group;
        const char* label;
    } oldNames[] = {
        {"scene", DISPLAY, "Quality", "3D scene resolution"},
        {"render scale", DISPLAY, "Quality", "3D scene resolution"},
        {"scene render scale", DISPLAY, "Quality", "3D scene resolution"},
        {"scene msaa", DISPLAY, "Quality", "Smooth edges (MSAA)"},
        {"exact scene msaa", DISPLAY, "Quality", "Smooth edges (MSAA)"},
        {"vsync wait", DISPLAY, "Performance", "CPU wait"},
        {"auto gpu limit", DISPLAY, "Performance", "GPU budget"},
        {"gpu frame budget", DISPLAY, "Performance", "GPU budget"},
        {"subpixel geometry", DISPLAY, "Quality", "Steady 3D (subpixel)"},
        {"perspective textures", DISPLAY, "Quality", "Straight textures (perspective)"},
        {"texture swim", DISPLAY, "Quality", "Straight textures (perspective)"},
        {"random exp", GAMEPLAY, "Encounters and rewards", "EXP from random battles"},
        {"random gold", GAMEPLAY, "Encounters and rewards", "Gold from random battles"},
        {"scripted", GAMEPLAY, "Encounters and rewards", "EXP from story battles"},
        {"scripted exp", GAMEPLAY, "Encounters and rewards", "EXP from story battles"},
        {"scripted gold", GAMEPLAY, "Encounters and rewards", "Gold from story battles"},
    };
    for (const auto& check : oldNames) {
        frame(SEARCH, check.query);
        expect(matched(check.section, check.group, check.label),
               (std::string("old-name Search: ") + check.query + " -> " + check.label).c_str());
        if (!strcmp(check.label, "GPU budget"))
            expect(opt::firstMatch.label == check.label,
                   (std::string("Search opens GPU budget first for ") + check.query).c_str());
    }

    // Test wrapping within column 0 separately from a word too wide for it.
    // The latter starts a new full-width table, with its own cell padding.
    auto measureRows = [](const char* middle, bool fullWidth) {
        std::vector<float> ys;
        ImGui::GetIO().DisplaySize = ImVec2(960, 720);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(340, 600));
        ImGui::Begin("##wrap_test");
        opt::rowsNow.clear();
        opt::beginPage("wrap", DISPLAY);
        for (const char* label : {"Short", middle, "After"}) {
            if (opt::row(label)) {
                if (label == middle)
                    expect(!opt::pg.stacked && opt::pg.fullRow == fullWidth,
                           "only a label with a word wider than its column spans both columns");
                ImGui::TextUnformatted("Value");
            }
        }
        opt::endPage();
        for (const auto& r : opt::rowsNow) ys.push_back(r.y);
        opt::rowsNow.clear();
        ImGui::End();
        ImGui::EndFrame();
        return ys;
    };
    const std::vector<float> single = measureRows("One line", false);
    const std::vector<float> wrapped = measureRows("Straight textures on the field", false);
    const std::vector<float> wide = measureRows("Straight textures (perspective)", true);
    expect(single.size() == 3 && wide.size() == 3 && wide[2] - wide[1] > single[1] - single[0],
           "the next row clears the full-width label and its value");
    expect(single.size() == 3 && wrapped.size() == 3, "wrap test recorded all three rows");
    if (single.size() == 3 && wrapped.size() == 3) {
        const float oneLinePitch = single[1] - single[0];
        const float shortPitchInWrapped = wrapped[1] - wrapped[0];
        const float longPitch = wrapped[2] - wrapped[1];
        expect(shortPitchInWrapped == oneLinePitch && single[0] == wrapped[0],
               "one-line rows keep their exact pixel y and height");
        expect(longPitch > oneLinePitch + 4.0f,
               "a label wider than its column wraps onto a second line instead of clipping");
    }

    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    opt::invalidateSearchIndex();
}

// Battle voices and Cutscene audio use English and Japanese everywhere (dropdown, changed line, Search, presets).
void checkAudioLanguageWords() {
    using namespace menu;
    const char* mode = settingsGet("menu_mode");
    const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
    const std::string previousQuery = opt::query;
    const auto keepSetting = [](const char* key) {
        const char* v = settingsGet(key);
        return v ? std::optional<std::string>(v) : std::nullopt;
    };
    const auto prevBattle = keepSetting("japanese_battle_voices");
    const auto prevCutscene = keepSetting("japanese_cutscene_audio");
    const auto prevSubs = keepSetting("cutscene_subtitles");
    settingsSet("menu_mode", "advanced");
    settingsUnset("japanese_battle_voices");
    settingsUnset("japanese_cutscene_audio");
    settingsUnset("cutscene_subtitles");

    for (const char* key : {"japanese_battle_voices", "japanese_cutscene_audio"}) {
        const opt::Spec* s = opt::findSpec(key);
        expect(s && s->count == 2 && s->show(0) == "English" && s->show(1) == "Japanese" &&
                   s->showDefault() == "English",
               (std::string("Audio language values: ") + key + " uses English / Japanese").c_str());
    }

    opt::invalidateSearchIndex();
    for (const char* word : {"english", "japanese"}) {
        frame(SEARCH, word);
#ifdef VERSION_JP
        expect(!matched(AUDIO, "Japanese audio", "Battle voices") &&
                   !matched(AUDIO, "Japanese audio", "Cutscene audio"),
               (std::string("Audio language Search: ") + word + " leaves out the hidden Japanese audio page").c_str());
#else
        expect(matched(AUDIO, "Japanese audio", "Battle voices") &&
                   matched(AUDIO, "Japanese audio", "Cutscene audio"),
               (std::string("Audio language Search: ") + word + " finds Battle voices and Cutscene audio").c_str());
#endif
    }

    // Presets' review list shows English -> Japanese for Undub.
    const auto& all = opt::presets();
    int undub = -1;
    for (int i = 0; i < (int)all.size(); ++i)
        if (strcmp(all[i].name, "Enhanced (Normal Mode, Undub)") == 0) undub = i;
    expect(undub >= 0, "Audio language presets: Enhanced (Normal Mode, Undub) exists");
    if (undub >= 0) {
        std::string battleLine, cutsceneLine;
        for (const opt::Change& c : opt::changesOf(undub, false)) {
            const std::string line = std::string(c.spec->label) + ": " + c.spec->showNow() + " -> " + c.spec->show(c.value);
            if (c.spec->key == "japanese_battle_voices") battleLine = line;
            if (c.spec->key == "japanese_cutscene_audio") cutsceneLine = line;
        }
        expect(battleLine == "Battle voices: English -> Japanese" &&
                   cutsceneLine == "Cutscene audio: English -> Japanese",
               ("Audio language presets: " + battleLine + " | " + cutsceneLine).c_str());
    }

    if (prevBattle) settingsSet("japanese_battle_voices", prevBattle->c_str());
    else settingsUnset("japanese_battle_voices");
    if (prevCutscene) settingsSet("japanese_cutscene_audio", prevCutscene->c_str());
    else settingsUnset("japanese_cutscene_audio");
    if (prevSubs) settingsSet("cutscene_subtitles", prevSubs->c_str());
    else settingsUnset("cutscene_subtitles");
    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    opt::invalidateSearchIndex();
}

// Resolution, Smooth edges (MSAA), Close surface gaps and the HD-2D preset state their speed cost,
// and the Performance preset turns Smooth edges (MSAA) off.
void checkSpeedCostsAndPerformanceMsaa() {
    using namespace menu;
    const char* mode = settingsGet("menu_mode");
    const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
    const std::string previousQuery = opt::query;
    const int previousUpscale = hiresUpscale();
    const int previousMsaa = hiresSceneMsaa();
    const bool hadUpscale = settingsGet("upscale") != nullptr;
    const bool hadMsaa = settingsGet("scene_msaa") != nullptr;
    settingsSet("menu_mode", "advanced");

    // Performance preset disables Smooth edges (MSAA) and lists the change.
    hiresSetUpscale(4);
    hiresSetSceneMsaa(4);
    const auto& all = opt::presets();
    int perf = -1;
    for (int i = 0; i < (int)all.size(); ++i)
        if (strcmp(all[i].name, "Performance") == 0) perf = i;
    expect(perf >= 0, "Speed costs: Performance preset exists");
    if (perf >= 0) {
        bool listsMsaa = false;
        for (const opt::Change& c : opt::changesOf(perf, false)) {
            if (c.spec->key == "scene_msaa" && c.value == 0) listsMsaa = true;
        }
        expect(listsMsaa, "Performance preset lists Smooth edges (MSAA) -> Off");
        expect(opt::applyPresetNamed("Performance") && hiresSceneMsaa() == 0,
               "Performance preset turns Smooth edges (MSAA) off");
        opt::undoLast();
    }

    // Resolution's cost sentence shows for every value (1x, 4x, Auto, Fit).
    for (const int up : {1, 4, (int)HIRES_UPSCALE_AUTO, (int)HIRES_UPSCALE_FIT}) {
        hiresSetUpscale(up);
        opt::invalidateSearchIndex();
        frame(SEARCH, "graphics card");
        const auto* res = opt::entryFor(DISPLAY, "", "Quality", "Resolution");
        expect(res && res->about.find("The higher, the more work for the graphics card: the first setting to lower "
                                      "when the game is slow.") != std::string::npos,
               ("Resolution cost sentence shown at upscale=" + std::to_string(up)).c_str());
    }
    const auto* msaa = opt::entryFor(DISPLAY, "", "Quality", "Smooth edges (MSAA)");
    expect(msaa && msaa->about.find("Costs speed on a weak graphics card, 2x as much as 4x.") != std::string::npos,
           "Smooth edges (MSAA) carries its cost sentence");
    const auto* gaps = opt::entryFor(DISPLAY, "geometry", "Quality", "Close surface gaps");
    expect(gaps && gaps->about.find("Costs some speed at high resolutions.") != std::string::npos,
           "Close surface gaps carries its cost sentence");
    const auto* effects = opt::entryFor(DISPLAY, "", "Effects", "HD-2D preset");
    expect(effects && effects->about.find("Subtle costs as much as Strong") != std::string::npos,
           "The HD-2D preset carries its cost sentence");

    hiresSetUpscale(previousUpscale);
    if (!hadUpscale) settingsUnset("upscale");
    hiresSetSceneMsaa(previousMsaa);
    if (!hadMsaa) settingsUnset("scene_msaa");
    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    opt::invalidateSearchIndex();
}

void checkArrangement() {
    using namespace menu;
    struct Place {
        int section;
        const char* category;
        std::vector<std::string> rows; // none: only its place is checked
    };
    const std::vector<Place> places = {
        {DISPLAY, "display\004Picture",
         {"Aspect", "Vertical framing", "Scale", "Wide fill", "Field compass (A)", "Fullscreen", "Window size",
          "Pause when minimised (A)", "Second screen"}},
        {DISPLAY, "HDR", {}},
        // Quality and Encounters and rewards now use plain labels (Steady 3D, Smooth edges, EXP from random battles...).
        {DISPLAY, "Quality",
         {"Resolution", "3D scene resolution (A)", "Smooth edges (MSAA)",
          "Anisotropic filtering", "Colour (A)", "Filter", "Steady 3D (subpixel)", "Straight textures (perspective) (A)",
          "Restore thin surfaces (A)", "Close surface gaps (A)", "Pause blur (A)"}},
        {DISPLAY, "Textures and art", {}},
        {DISPLAY, "Pre-shader look", {}},
        {DISPLAY, "Shaders", {}},
        {DISPLAY, "Movies", {"Movie filter", "Movie shader"}},
        {DISPLAY, "TV colour", {}},
        {DISPLAY, "Performance",
         {"GPU budget (A)", "Large surfaces (A)", "Performance overlay (A)",
          "Performance log (A)", "Diagnostic ZIP (A)", "Audio queue (A)", "Audio target (A)", "Underruns (A)",
          "GPU ordering (A)", "CPU wait (A)", "Display lock (A)", "Lock tolerance (A)"}},
        {DISPLAY, "Effects", {"HD-2D preset"}},
        {DISPLAY, "Depth of field", {"Depth of field", "Focus range (A)", "Dialogue focus", "Battle focus", "Tilt-shift", "Bokeh"}},
        {DISPLAY, "Lighting and shadows", {}},
        {DISPLAY, "Atmosphere and colour",
         {"Fog", "Colour grade", "Adapt to the area (A)", "Vignette", "Keep contrast (A)", "True blacks",
          "Matte environments", "Matte characters", "Film grain environments", "Film grain characters",
          "Metal sheen", "Water glints", "Reflections", "Particles", "Particle size (A)", "Footstep dust", "Particles by place"}},
        // (the running release's Control scheme: checkControlScheme)
        {CONTROLS, "Controller",
         {"Control scheme", "Auto-run", "Page through equipment", "Comfort buttons", "Party change (experimental)",
          "Controller profile (A)", "Button symbols", "Menu shortcut", "Treasure shortcut", "Background input (A)",
          "Left stick as D-pad", "Stick dead zone (A)"}},
        {CONTROLS, "Hotkeys", {"Menu controls", "Shortcuts"}},
        {CONTROLS, "Vibration", {}},
        {CONTROLS, "Touch pad", {}},
        {CONTROLS, "Mouse", {}},
        {CONTROLS, "camera\004View", {}},
        {CONTROLS, "Camera stick", {}},
        {GAMEPLAY, "Speed", {"Battle speed", "Field speed", "Speedup", "Speedup transitions (A)", "PS1 frame rate (A)"}},
        {GAMEPLAY, "60 Hz & motion", {}},
        {GAMEPLAY, "Fixes", {}},
        {GAMEPLAY, "Difficulty",
         {"Difficulty", "Retry lost battles", "Enemy HP (A)", "Enemy attack (A)", "Enemy ether (A)",
          "Enemy defence (A)", "Enemy ether defence (A)", "Enemy agility (A)", "Reset difficulty (A)"}},
        {GAMEPLAY, "Encounters and rewards",
         {"Random encounters", "EXP from random battles", "Gold from random battles", "EXP from story battles (A)",
          "Gold from story battles (A)", "Reset rewards (A)"}},
        {GAMEPLAY, "In battle",
         {"Enemy info", "Turn order", "Turns shown", "Deathblow learning", "Deathblow hints", "Uninterrupted combos",
          "Disable battle flashes"}},
        {GAMEPLAY, "Cheats",
         {"Invincible party", "Infinite EP", "Infinite Gear fuel", "Items not used up", "One-hit kills",
          "Turn cheats off"}},
        {LANGUAGE, "Language", {"Interface language", "Game text language", "Second language"}},
        {LANGUAGE, "Subtitles", {}},
        {LANGUAGE, "Text speed and backlog",
         {"Text speed", "Text speed while holding confirm", "Auto-advance text", "Chest item messages", "Dialogue backlog"}},
        {LANGUAGE, "Individual text settings",
         {"Dialogue (A)", "Battle text (A)", "Battle pictures with text (A)", "Game menus (A)",
          "Menu pictures with text (A)", "Names, items (A)"}},
        {LANGUAGE, "Translation sources", {"Text images (A)", "Text packs (A)", "Menu translation files (A)"}},
        {LANGUAGE, "Names", {}},
        {PACKS, "Pack folders",
         {"Texture pack", "Beetle PSX pack", "HUD packs", "Portrait packs", "Sprite packs", "Glyph packs",
          "Pack movies"}},
        {PACKS, "Memory", {"Sprite preload (A)", "Pack GPU memory (A)"}},
        {PACKS, "For pack makers", {}},
        {SAVES, "Save states", {"New save", "Import", "Last load", "Last save", "Save state buttons"}},
        {SAVES, "Rewind",
         {"Rewind", "How far back", "Rewind smoothness (A)", "Rewind memory (A)", "Compare threads (A)"}},
        {SAVES, "Accepted devices", {"This device", "Accepted devices"}},
        {SAVES, "Memory cards", {"Card in", "Image", "Backups", "Saves", "Single save", "Save folder"}},
        {SYSTEM, "Engine and updates", {"Engine", "Check for updates"}},
        {SYSTEM, "Achievements", {"Achievements", "Account"}},
        {SYSTEM, "This menu",
         {"Settings mode", "Menu size", "Menu font size", "Preview pane", "Dark mode (A)", "Auto-scroll (A)",
          "Show setup at launch (A)", "Remember menu position (A)", "Interface messages", "Settings file (A)"}},
        {SYSTEM, "Discs and BIOS", {"Current disc", "Other disc", "Automatic disc swap", "BIOS (kanji)"}},
        {SYSTEM, "Report a problem", {"Bug report"}},
        {SYSTEM, "About", {}},
    };

    const char* mode = settingsGet("menu_mode");
    const auto previousMode = mode ? std::optional<std::string>(mode) : std::nullopt;
    const std::string previousQuery = opt::query;
    const int previousTexts[] = {gameTextSource(GT_BATTLE), gameTextSource(GT_MENUS)};
    gameTextSetSource(GT_BATTLE, GT_SOURCE_OTHER, nullptr); // (its pictures' row shows with a text that is not the disc's)
    gameTextSetSource(GT_MENUS, GT_SOURCE_OTHER, nullptr);
    for (const bool simple : {false, true}) {
        settingsSet("menu_mode", simple ? "simple" : "advanced");
        opt::invalidateSearchIndex();
        frame(SEARCH, "the");
        const std::string which = simple ? "Simple: " : "Advanced: ";
        std::map<int, std::string> wantedPages, pages; // section -> its categories, in order
        for (const Place& place : places) {
            std::string wanted, got;
            for (std::string row : place.rows) {
                const size_t advanced = row.rfind(" (A)");
                if (advanced != std::string::npos) row.resize(advanced);
                if (!simple || advanced == std::string::npos) wanted += row + "; ";
            }
            for (const auto& entry : opt::entries)
                if (entry.section == place.section && entry.group == place.category) got += entry.label + "; ";
            if (place.rows.empty()) wanted = got;
            // (a build with the updater has its rows there too; updatequestiontest.cpp has them all)
            if (!strcmp(place.category, "Engine and updates") && got.find("Last check") != std::string::npos)
                wanted += "Last check; ";
            if (!strcmp(place.category, "Engine and updates") && got.find("What changed") != std::string::npos)
                wanted += "What changed; ";
            if (!strcmp(place.category, "Discs and BIOS") && got.find("Setup") != std::string::npos)
                wanted += "Setup; ";
            const std::string name = std::string(sectionNames[place.section]) + " > " + tr(place.category);
            expect(got == wanted, (which + name + " holds its rows in their order").c_str());
            if (got != wanted) printf("  wanted: %s\n  got:    %s\n", wanted.c_str(), got.c_str());
            if (!got.empty() || !wanted.empty()) wantedPages[place.section] += std::string(place.category) + "; ";
        }
        std::map<int, std::string> last;
        for (const auto& entry : opt::entries) {
            if (!wantedPages.count(entry.section) || last[entry.section] == entry.group) continue;
            last[entry.section] = entry.group;
            pages[entry.section] += entry.group + "; ";
        }
        for (const auto& [section, wanted] : wantedPages) {
            expect(pages[section] == wanted,
                   (which + sectionNames[section] + " holds its categories in their order").c_str());
            if (pages[section] != wanted) printf("  wanted: %s\n  got:    %s\n", wanted.c_str(), pages[section].c_str());
        }
        // Two rows of one name on a page could not be told apart (unless their opt::part differs), and Search would match the second by the first's words.
        std::set<std::pair<int, std::string>> seen;
        std::string twice;
        for (const auto& entry : opt::entries)
            if (!seen.insert({entry.section, entry.part + "\n" + entry.label}).second)
                twice += std::string(sectionNames[entry.section]) + " > " + entry.group + " > " + entry.label + "; ";
        expect(twice.empty(), (which + "no two rows of a page have the same name").c_str());
        if (!twice.empty()) printf("  twice: %s\n", twice.c_str());

        frame(SEARCH, "turn order");
        expect(matched(GAMEPLAY, "In battle", "Turn order"), (which + "Search finds Turn order").c_str());
        expect(matched(GAMEPLAY, "In battle", "Turns shown"), (which + "Search finds Turns shown").c_str());
        for (const char* term : {"hints", "deathblow", "skills"}) {
            frame(SEARCH, term);
            expect(matched(GAMEPLAY, "In battle", "Deathblow hints"),
                   (which + "Search finds Deathblow hints by " + term).c_str());
        }
        for (const char* term : {"music", "battle", "song"}) {
            frame(SEARCH, term);
            expect(matched(AUDIO, "Sound", "Random battle music"),
                   (which + "Search finds Random battle music by " + term).c_str());
        }
        for (const char* term : {"Treasure shortcut", "Select+Cross", "item list"}) {
            frame(SEARCH, term);
            expect(matched(CONTROLS, "Controller", "Treasure shortcut"),
                   (which + "Search finds Treasure shortcut by " + term).c_str());
        }
        for (const char* term : {"Party change (experimental)", "party", "members", "swap", "L2"}) {
            frame(SEARCH, term);
            expect(matched(CONTROLS, "Controller", "Party change (experimental)"),
                   (which + "Search finds Party change by " + term).c_str());
        }
    }
    gameTextSetSource(GT_BATTLE, previousTexts[0], nullptr);
    gameTextSetSource(GT_MENUS, previousTexts[1], nullptr);
    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
    opt::opened();
    opt::invalidateSearchIndex();
    frame(SEARCH, previousQuery.c_str());
}

// Cleanup regressions (xg-1stk9.7): sticky right-alignment recovery, Original padCameraFeatures,
// Simple Search on Save states / Memory cards, non-activating Search jump onto normal & stacked
// path rows, endPage row highlight capping, wizard idle help, and Message refresh on language switch.
void checkCleanupEdges() {
    using namespace menu;

    // 1. padCameraFeatures() on Original engine reflects pcFreeCameraEnabled() (world map free camera).
    {
        const int prev = pcFreeCameraEnabled();
        pcFreeCameraSet(1);
        expect((padCameraFeatures() & 1) == 1, "padCameraFeatures reports free camera on Original engine when enabled");
        pcFreeCameraSet(0);
        expect(padCameraFeatures() == 0, "padCameraFeatures is 0 on Original engine when free camera is off");
        pcFreeCameraSet(prev);
    }

    // 2. endAligned() clears rowNoAlign when a 2-line row shrinks back to 1 line at the same width.
    {
        std::vector<float> xPositions;
        ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
        for (int f = 0; f < 6; ++f) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(640, 400));
            ImGui::Begin("##align_shrink_test");
            opt::rowsNow.clear();
            opt::beginPage("align_shrink", DISPLAY);
            if (opt::row("Dynamic value")) {
                xPositions.push_back(ImGui::GetCursorScreenPos().x);
                if (f < 2) {
                    ImGui::TextUnformatted("First line");
                    ImGui::TextUnformatted("Second line");
                } else {
                    ImGui::TextUnformatted("Short");
                }
            }
            opt::endPage();
            opt::rowsNow.clear();
            ImGui::End();
            ImGui::EndFrame();
        }
        expect(xPositions.size() == 6 && xPositions[1] == xPositions[2] && xPositions[3] > xPositions[1] + 10.0f &&
                   fabsf(xPositions[4] - xPositions[3]) < 0.5f && fabsf(xPositions[5] - xPositions[3]) < 0.5f,
               "endAligned re-aligns a row on the right after shrinking from 2 lines to 1 line without oscillation");
    }

    // 3. endPage() caps rowsNow.back().endY so focusing a button below the table clears currentRow.
    {
        ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(640, 400));
        ImGui::Begin("##endpage_cap_test");
        opt::rowsNow.clear();
        opt::beginPage("endpage_cap", -1);
        float rowY = 0.0f;
        if (opt::row("Last row")) {
            rowY = ImGui::GetCursorScreenPos().y + 4.0f;
            ImGui::Button("Action");
        }
        opt::endPage();
        ImGui::Spacing();
        ImGui::Button("Next");
        const float nextY = (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f;
        const float cappedEndY = opt::rowsNow.empty() ? FLT_MAX : opt::rowsNow.back().endY;
        opt::finishPage(nextY, false);
        const int rowOnNext = opt::currentRow;
        opt::rowsNow.clear();
        ImGui::End();
        ImGui::EndFrame();
        expect(cappedEndY < FLT_MAX && rowY < cappedEndY && nextY >= cappedEndY && rowOnNext == -1,
               "endPage caps rowsNow.back().endY so a button below the table does not keep the last row lit");
    }

    // 4. Simple Search finds the Camera, Save states and Memory cards rows shown in Simple mode.
    {
        const char* mode = settingsGet("menu_mode");
        const auto prevMode = mode ? std::optional<std::string>(mode) : std::nullopt;
        const std::string prevQuery = opt::query;
        settingsSet("menu_mode", "simple");
        opt::invalidateSearchIndex();
        frame(SEARCH, "photo");
        expect(matched(CONTROLS, "camera\004View", "Photo mode"), "Simple Search finds Controls > View > Photo mode");
        expect(matched(CONTROLS, "camera\004View", "Photo size"), "Simple Search finds Controls > View > Photo size");
        frame(SEARCH, "New save");
        expect(matched(SAVES, "Save states", "New save"), "Simple Search finds Saves > Save states > New save");
        frame(SEARCH, "Save state buttons");
        expect(matched(SAVES, "Save states", "Save state buttons"), "Simple Search finds Saves > Save states > Save state buttons");
        frame(SEARCH, "Rewind");
        expect(matched(SAVES, "Rewind", "Rewind"), "Simple Search finds Saves > Rewind");
        frame(SEARCH, "Single save");
        expect(matched(SAVES, "Memory cards", "Single save"), "Simple Search finds Saves > Memory cards > Single save");
        frame(SEARCH, "Backups");
        expect(matched(SAVES, "Memory cards", "Backups"), "Simple Search finds Saves > Memory cards > Backups");
        if (prevMode) settingsSet("menu_mode", prevMode->c_str());
        else settingsUnset("menu_mode");
        snprintf(opt::query, sizeof opt::query, "%s", prevQuery.c_str());
        opt::invalidateSearchIndex();
    }

    // 5. Search jump onto normal and fullWidth()-stacked path rows focuses InputText without activating text input.
    withMenuWindow([](SDL_Window* window) {
        const char* mode = settingsGet("menu_mode");
        const auto prevMode = mode ? std::optional<std::string>(mode) : std::nullopt;
        const char* fontScale = settingsGet("menu_font_scale");
        const auto prevFont = fontScale ? std::optional<std::string>(fontScale) : std::nullopt;
        const char* menuScale = settingsGet("menu_scale");
        const auto prevScale = menuScale ? std::optional<std::string>(menuScale) : std::nullopt;
        settingsSet("menu_mode", "advanced");

        auto checkJump = [&](int w, int h, int scalePct, int fontPct, const char* category, const char* label,
                             bool expectStacked) {
            settingsSetInt("menu_scale", scalePct);
            settingsSetInt("menu_font_scale", fontPct);
            SDL_SetWindowSize(window, w, h);
            resetSearchTestMenu();
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
            searchTestToggleFrame(window);
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            searchTestToggleFrame(window);
            showSetupSection(PACKS);
            opt::searchTestPathInputIds.clear();
            opt::searchTestPathStacked.clear();
            opt::jump = {};
            opt::jump.pending = true;
            opt::jump.section = PACKS;
            opt::jump.group = category;
            opt::jump.label = label;
            for (int i = 0; i < 4; ++i) searchTestToggleFrame(window);
            ImGuiContext& g = *GImGui;
            const ImGuiID inputId = opt::searchTestPathInputIds[label];
            const bool stacked = opt::searchTestPathStacked[label];
            const std::string tag = std::string("Search jump to ") + label + (expectStacked ? " (stacked)" : " (2-col)");
            expect(inputId != 0 && stacked == expectStacked,
                   (tag + ": path row rendered in expected layout").c_str());
            expect(g.NavId == inputId && !g.IO.WantTextInput && !ImGui::IsAnyItemActive(),
                   (tag + ": focuses InputText without activating text input").c_str());
        };
        checkJump(1920, 1080, 100, 100, "Pack folders", "Texture pack", false);
        checkJump(480, 360, 200, 150, "For pack makers", "Discovery", true);
        if (prevScale) settingsSet("menu_scale", prevScale->c_str());
        else settingsUnset("menu_scale");

        // 6. Wizard screen does not fall back to the pre-game startup menu's setupIdleHelp().
        SDL_SetWindowSize(window, 1280, 720);
        settingsSetInt("menu_font_scale", 100);
        settingsSet("menu_mode", "advanced");
        resetSearchTestMenu();
        discSetupOpened("US", true, false);
        searchTestOpenSetup(true);
        for (int i = 0; i < 3; ++i) searchTestMenuFrame(window);
        expect(searchTestHelpBoxText().find("Choose Presets, Settings, Discs or BIOS") == std::string::npos,
               "wizard screen does not show pre-game startup menu idle help");

        // 7. Switching interface language re-translates setup error messages (Message refreshes on l10nSerial change).
        const int prevLang = l10nIsAutomatic() ? L10N_AUTOMATIC : l10nLanguage();
        int en = -1, ja = -1;
        for (int i = 0; i < l10nLanguageCount(); ++i) {
            if (!strcmp(l10nLanguageCode(i), "en")) en = i;
            if (!strcmp(l10nLanguageCode(i), "ja")) ja = i;
        }
        if (en >= 0 && ja >= 0) {
            auto readDiscFolderHelp = [] {
                HelpRow row{-1, "", "", "Disc folder", "", ""};
                HelpPage page{};
                ImGui::NewFrame();
                ImGui::SetNextWindowSize(ImVec2(800, 650));
                ImGui::Begin("Wizard l10n message test");
                opt::readHelp([](int) { drawSetupSection(0, true); }, row, false, page);
                ImGui::End();
                ImGui::EndFrame();
                return opt::readRows.empty() ? std::string() : opt::readRows[0].text;
            };
            l10nSetLanguage(en);
            discSetupOpened("US", true, false);
            discSetupCommand("setup-folder", "/no-such-xg-folder-l10n-check");
            const std::string enHelp = readDiscFolderHelp();
            l10nSetLanguage(ja);
            const std::string jaHelp = readDiscFolderHelp();
            expect(enHelp.find("No Xenogears image in /no-such-xg-folder-l10n-check") != std::string::npos &&
                       jaHelp.find("/no-such-xg-folder-l10n-check") != std::string::npos &&
                       jaHelp.find("No Xenogears image") == std::string::npos,
                   "switching interface language re-translates setup error message");
#ifndef _WIN32
            // An image the check refuses: the screen has its name and the reason in the interface's language, the
            // log the check's own message in English; after a language change the screen alone says it again.
            const std::string folder = "build/ui-search-refused-" + uniqueScratchSuffix();
            std::error_code error;
            const bool made = std::filesystem::create_directories(folder, error);
            const std::string image = currentFolder() + folder + "/bad.pbp", log = folder + "/stderr.txt";
            const std::string empty = std::string("\0PBP", 4) + std::string(4092, '\0');
            expect(made && SDL_SaveFile(image.c_str(), empty.data(), empty.size()), "create the refused image fixture");
            const char* const reason = "the .pbp holds no PlayStation disc";
            // What `action` writes to stderr.
            auto logged = [&log](const std::function<void()>& action) {
                fflush(stderr);
                const int own = dup(STDERR_FILENO), file = ::open(log.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0600);
                if (own < 0 || file < 0 || dup2(file, STDERR_FILENO) < 0) return std::string("stderr was not redirected");
                close(file);
                action();
                fflush(stderr);
                dup2(own, STDERR_FILENO);
                close(own);
                std::ifstream in(log);
                return std::string(std::istreambuf_iterator<char>(in), {});
            };
            l10nSetLanguage(ja);
            discSetupOpened("US", true, false);
            const std::string refusal = logged([&] { discSetupCommand("setup-first", image.c_str()); });
            const std::string jaReason = tr(reason), jaStatus = readDiscFolderHelp();
            expect(refusal.find("ui: cd: " + image + ": " + reason + "\n") != std::string::npos,
                   "the log has a refused image's reason in English");
            expect(jaReason != reason && jaStatus.find("bad.pbp: " + jaReason) != std::string::npos &&
                       jaStatus.find("cd: ") == std::string::npos,
                   "the setup screen has a refused image's name and reason in the interface's language");
            std::string enStatus, jaAgain;
            const std::string switched = logged([&] {
                l10nSetLanguage(en);
                enStatus = readDiscFolderHelp();
                l10nSetLanguage(ja);
                jaAgain = readDiscFolderHelp();
            });
            expect(enStatus.find(std::string("bad.pbp: ") + reason) != std::string::npos && jaAgain == jaStatus,
                   "switching interface language re-translates a refused image's reason");
            expect(switched.find("ui: ") == std::string::npos, "switching interface language logs no refusal again");
            std::filesystem::remove_all(folder, error);
            expect(!error && !std::filesystem::exists(folder), "remove the refused image fixture");
#endif
            l10nSetLanguage(prevLang);
        }

        discSetupOpened("US", false, false);
        resetSearchTestMenu();
        if (prevScale) settingsSet("menu_scale", prevScale->c_str());
        else settingsUnset("menu_scale");
        if (prevFont) settingsSet("menu_font_scale", prevFont->c_str());
        else settingsUnset("menu_font_scale");
        if (prevMode) settingsSet("menu_mode", prevMode->c_str());
        else settingsUnset("menu_mode");
    });
}

// The setup's Preset row with its list closed: its help, gathered as the index gathers a row's.
std::string setupPresetHelp() {
    using namespace menu;
    ImGui::NewFrame();
    ImGui::Begin("Settings");
    opt::entries.clear();
    opt::mode = opt::MODE_INDEX;
    opt::beginPage("setup", -1);
    opt::presetRows(true, "", true);
    opt::endPage();
    opt::mode = opt::MODE_NORMAL;
    ImGui::End();
    ImGui::EndFrame();
    opt::invalidateSearchIndex();
    return opt::entries.empty() ? std::string() : opt::entries.front().text;
}

void checkPresetTexts() {
    using namespace menu;
    opt::resetAllToDefaults();
    opt::setupPreset = -1; // No preset chosen in this setup, regardless of earlier engine tests.
    opt::invalidateSearchIndex();
    frame(SEARCH, "television's colours");
    int briefs = 0;
    std::string enhanced60;
    for (const auto& preset : opt::presets()) {
        const auto* entry = opt::entryFor(PRESETS, "", "Presets", preset.name);
        const std::string text = preset.brief ? std::string(preset.brief) + "\n" + preset.about : preset.about;
        if (!strcmp(preset.name, "Enhanced 60 Hz")) enhanced60 = preset.about;
        briefs += preset.brief != nullptr;
        expect(entry && entry->text.compare(0, text.size(), text) == 0,
               (std::string("Presets: ") + preset.name + " is described by its short text first, then the whole one").c_str());
    }
    expect(briefs == 5, "Presets: the five presets with a long list of changes have a short text");
    expect(matched(PRESETS, "Presets", "Faithful"), "Search finds Faithful by its short text");

    const std::string choose = "Choose a preset to review its changes.", original = "The Original engine with every extra off.";
    const bool originalRuns = engineThis() == ENGINE_ORIGINAL;
    std::string help = setupPresetHelp();
    expect(help == (originalRuns ? original : enhanced60) + "\n" + choose,
           ("Setup: the closed list describes this engine's defaults: " + help).c_str());
    // Enhanced starts with Enhanced 60 Hz active. Change a setting that preset names.
    const char* key = originalRuns ? "auto_run" : "battle60";
    settingsSetInt(key, originalRuns ? 1 : 0);
    help = setupPresetHelp();
    expect(help == choose, ("Setup: custom settings have no preset description: " + help).c_str());
    settingsUnset(key);
    opt::applyPresetNamed("Performance");
    help = setupPresetHelp();
    expect(help.find("For handhelds and integrated graphics") == 0,
           ("Setup: the closed list describes the active preset: " + help).c_str());
    opt::resetAllToDefaults();
}

// F1 > Presets in the menu's own frames.
struct PresetsPage {
    StatesPage page; // its keys, frames and text

    void open() const {
        menu::resetSearchTestMenu();
        page.tap(SDL_SCANCODE_F1, SDLK_F1);
        menu::showSetupSection(menu::PRESETS);
        expect(page.draw() == menu::PRESETS, "show Presets in the F1 pane");
        for (int i = 0; i < 3; ++i) page.draw(); // Let the cursor settle.
    }
    // The page as a result of Search opens it, and confirm pressed: what the page then shows.
    std::string choose(const char* group, const char* label) const {
        using namespace menu;
        opt::jump = {};
        opt::jump.pending = true;
        opt::jump.section = PRESETS;
        opt::jump.group = group;
        opt::jump.label = label;
        for (int i = 0; i < 3; ++i) page.draw();
        page.confirm();
        page.draw();
        return page.text();
    }
    void escape() const { page.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE); }
};

// The page is the same in Simple and in Advanced settings, and Search finds all of it and opens it there.
void checkPresetsPage() {
    using namespace menu;
    const char* value = settingsGet("menu_mode");
    const auto previousMode = value ? std::optional<std::string>(value) : std::nullopt;
    const std::string previousQuery = opt::query;
    withMenuWindow([&](SDL_Window* window) {
        const PresetsPage presets{{window, {}}};
        opt::resetAllToDefaults();
        opt::presetMessage[0] = '\0'; // (an earlier test may have applied a preset)
        settingsSetInt("auto_run", 1); // (Reset all needs something to reset)
        std::string shown[2];
        for (int simple : {0, 1}) {
            const std::string mode = simple ? "Presets in Simple: " : "Presets in Advanced: ";
            settingsUnset("preset_mine");
            settingsSet("menu_mode", simple ? "simple" : "advanced");
            opt::opened();
            std::vector<std::pair<const char*, const char*>> rows; // group, label
            for (const auto& preset : opt::presets()) rows.push_back({"Presets", preset.name});
            rows.push_back({"Presets", "Save my current setup"});
            rows.push_back({"Reset", "Reset all to defaults"});
            for (const auto& [group, label] : rows) {
                frame(SEARCH, label);
                expect(matched(PRESETS, group, label), (mode + "Search finds " + label).c_str());
            }
            frame(SEARCH, "integrated graphics");
            expect(matched(PRESETS, "Presets", "Performance"), (mode + "Search finds Performance by its text").c_str());
            opt::query[0] = '\0';

            presets.open();
            shown[simple] = presets.page.text();
            // The full Enhanced presets select Advanced. In Simple, check
            // the extra change explicitly before comparing the two pages.
            if (simple) {
                for (int i = 0; i < (int)opt::presets().size(); ++i) {
                    const auto changes = opt::changesOf(i);
                    if (std::none_of(changes.begin(), changes.end(),
                                     [](const opt::Change& c) { return c.spec->key == "menu_mode"; })) continue;
                    const std::string label = tr(opt::presets()[i].name);
                    auto count = [](size_t n) { return "(" + std::to_string(n) + (n == 1 ? " change)" : " changes)"); };
                    const auto at = shown[simple].find(label);
                    const auto start = at == std::string::npos ? at : shown[simple].find('(', at + label.size());
                    const auto actual = count(changes.size());
                    const bool right = start != std::string::npos && shown[simple].compare(start, actual.size(), actual) == 0;
                    expect(right, (mode + label + " counts switching to Advanced").c_str());
                    if (right) shown[simple].replace(start, actual.size(), count(changes.size() - 1));
                }
            }
            for (const auto& [group, label] : rows)
                expect(shown[simple].find(tr(label)) != std::string::npos, (mode + "the page shows " + label).c_str());
            expect(shown[simple].find("(1 changed)") != std::string::npos, (mode + "the page counts what Reset all resets").c_str());
            for (const auto& preset : opt::presets()) {
                const std::string asked = presets.choose("Presets", preset.name);
                const bool active = engineThis() == ENGINE_ENHANCED && !strcmp(preset.name, "Enhanced 60 Hz");
                const std::string title = active ? std::string(preset.name) + ": every setting it names is already so."
                                                 : std::string("Apply ") + preset.name + "?";
                expect(modalOpen("##presetask") && asked.find(title) != std::string::npos,
                       (mode + "a result of Search has the cursor on " + preset.name).c_str());
                presets.escape();
                expect(!modalOpen("##presetask"), (mode + "Escape leaves the question about " + preset.name).c_str());
            }
            const std::string asked = presets.choose("Reset", "Reset all to defaults");
            expect(modalOpen("##resetallask") && asked.find("Reset 1 changed setting to defaults?") != std::string::npos,
                   (mode + "a result of Search has the cursor on Reset all").c_str());
            presets.escape();
            frame(SEARCH, "my setup");
            expect(!matched(PRESETS, "Presets", "My setup"), (mode + "no My setup before one is saved").c_str());
            opt::query[0] = '\0';
            const std::string saved = presets.choose("Presets", "Save my current setup");
            expect(settingsGet("preset_mine") && saved.find("My setup saved: ") != std::string::npos &&
                       saved.find("Save my current setup again") != std::string::npos,
                   (mode + "a result of Search has the cursor on the save button, which saves My setup").c_str());
            frame(SEARCH, "my setup");
            expect(matched(PRESETS, "Presets", "My setup"), (mode + "Search finds My setup once saved").c_str());
            frame(SEARCH, "as you saved them");
            expect(matched(PRESETS, "Presets", "My setup"), (mode + "Search finds My setup by its text").c_str());
            opt::query[0] = '\0';
            opt::presetMessage[0] = '\0';
        }
        expect(shown[0] == shown[1], "Presets: the page shows the same in Simple and in Advanced settings");
        settingsUnset("preset_mine");
        opt::resetAllToDefaults();
        opt::opened();
        resetSearchTestMenu();
    });
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
}

// Undo puts back every setting a preset, My setup or Reset all changed, and settings.ini's keys as they were: one that
// was not set is not set again.
void checkPresetUndo() {
    using namespace menu;
    using Values = std::map<std::string, std::string>;
    auto values = [] {
        Values out;
        for (const opt::Spec& s : opt::table()) {
            if (!s.tracked) continue;
            const opt::Change now = opt::Change::now(s);
            out[s.key] = s.text() ? now.text : std::to_string(now.value);
        }
        return out;
    };
    // The names that differ, for the report.
    auto differ = [](const Values& a, const Values& b) {
        std::string out;
        auto text = [](const Values& v, const std::string& key) {
            const auto it = v.find(key);
            return it == v.end() ? std::string("not set") : it->second;
        };
        Values all = a;
        all.insert(b.begin(), b.end());
        for (const auto& entry : all) {
            const std::string x = text(a, entry.first), y = text(b, entry.first);
            if (x != y) out += " " + entry.first + " (" + x + ", " + y + ")";
        }
        return out;
    };
    auto set = [](const char* key, int v) {
        const opt::Spec* s = opt::findSpec(key);
        expect(s && s->set, (std::string("Undo fixture: ") + key + " is a setting").c_str());
        if (s && s->set) s->set(s->arg, v);
    };
    const int count = (int)opt::presets().size();
    for (const auto& p : opt::presets()) {
        const std::string name = p.name;
        expect(p.initialGpuLimit(true, nullptr) == (name.rfind("Enhanced (", 0) == 0 ? HIRES_GPU_BUDGET_AUTO : 0),
               (name + " starts with an Auto GPU budget only for the four full Enhanced presets").c_str());
        expect(!p.initialGpuLimit(false, nullptr) && !p.initialGpuLimit(true, "auto") &&
                   !p.initialGpuLimit(true, "0") && !p.initialGpuLimit(true, "17"),
               (name + " leaves integrated graphics, Auto, Off and custom budgets alone").c_str());
    }
    const Values first = opt::storedKeys();
    // A legacy setup restores both mattes. Saving again records independent levels.
    settingsSet("preset_mine", "matte=2;film_grain=1");
    opt::applyChanges(count, opt::changesOf(count));
    expect(sceneLevelSetting("matte_environments") == 2 && sceneLevelSetting("matte_characters") == 2,
           "My setup restores the old whole-picture matte");
    expect(sceneLevelSetting("film_grain_environments") == 1 && sceneLevelSetting("film_grain_characters") == 1,
           "My setup restores the old whole-picture grain");
    settingsSet("preset_mine", "escaped;matte=1;matte_characters=0;film_grain_characters=0;film_grain=2");
    opt::applyChanges(count, opt::changesOf(count));
    expect(sceneLevelSetting("matte_environments") == 1 && sceneLevelSetting("matte_characters") == 0,
           "An explicit sprite setting overrides the old matte");
    expect(sceneLevelSetting("film_grain_environments") == 2 && sceneLevelSetting("film_grain_characters") == 0,
           "Explicit Off wins over a saved whole-picture grain");
    set("reflections", 2);
    set("depth_of_field_battle", 1);
    set("true_blacks", 1);
    set("matte_characters", 3);
    set("film_grain_environments", SCENE_GRAIN_MATTE);
    opt::saveMySetup();
    set("reflections", 0);
    set("depth_of_field_battle", 0);
    set("true_blacks", 0);
    set("film_grain_environments", 0);
    set("film_grain_characters", 3);
    set("matte_environments", 0);
    set("matte_characters", 0);
    opt::applyChanges(count, opt::changesOf(count));
    expect(sceneLevelSetting("matte_environments") == 1 && sceneLevelSetting("matte_characters") == 3,
           "My setup keeps the two matte levels separate");
    expect(sceneLevelSetting("film_grain_environments") == SCENE_GRAIN_MATTE && sceneLevelSetting("film_grain_characters") == 0,
           "My setup keeps Follow matte and Off separate");
    expect(sceneLevelSetting("reflections") == 2 && opt::storedKeys().at("reflections") == "medium",
           "My setup restores reflections independently of water glints");
    expect(sceneDofBattle() == 1, "My setup restores Battle focus");
    expect(sceneLevelSetting("true_blacks") == 1 && opt::storedKeys().at("true_blacks") == "gentle",
           "My setup restores Gentle independently of matte and grain");
    opt::resetAllToDefaults();
    expect(sceneLevelSetting("reflections") == 0, "Reflections default to Off");
    expect(!sceneDofBattle(), "Battle focus defaults to Off");
    expect(sceneLevelSetting("true_blacks") == 0, "True blacks defaults to Off");
    for (const auto& key : opt::storedKeys())
        if (first.count(key.first) == 0 || opt::findSpec(key.first.c_str())) settingsUnset(key.first.c_str());
    textureAppearanceReload();
    for (const auto& key : first)
        if (!opt::findSpec(key.first.c_str()) || !opt::findSpec(key.first.c_str())->tracked)
            settingsSet(key.first.c_str(), key.second.c_str());
    opt::undo = {};

    for (bool changed : {false, true}) {
        const std::string from = changed ? "Undo with custom settings: " : "Undo from fresh settings: ";
        if (changed) {
            set("upscale", 5); // (Subpixel geometry, not set, goes along)
            set("scene_msaa_exact", 1);
            set("lighting", 2);
            set("true_blacks", 1);
            set("matte_environments", 1);
            set("matte_characters", 2);
            set("film_grain_environments", 3);
            set("film_grain_characters", 0);
            set("volume", 70);
            set("difficulty", 1);
            set("turn_order", 2);
            set("turn_order_count", 4);
            set("menu_mode", 0);
            set("menu_shortcut", PAD_MENU_GUIDE);
            set("treasure_show_names", 1);
            set("exp_multiplier", 200);
            set("tv_white", 6500);
            opt::findSpec("aspect")->setText("16:9");
            opt::findSpec("present_shader")->setText("own.slangp");
            set("present_shader_native", 1); // (that preset's own choice)
            settingsShaderPresetSelect("Own"); // (the player's own of the saved ones: goes when the shader is changed)
            // A look only settings.ini can word, kept from an older version's options.
            settingsSet("texture_style_hud", "upscale2x+linear");
            textureAppearanceReload();
            expect(textureFilter(PC_TEX_HUD) == TEXTURE_FILTER_LINEAR && textureHudScale(PC_TEX_HUD) == 2,
                   "Undo fixture: the HUD is upscaled and filtered");
        }
        // A My setup that differs from all of them.
        const Values start = opt::storedKeys();
        set("battle_speed", 4);
        set("glow", 3);
        opt::saveMySetup();
        for (const auto& key : opt::storedKeys())
            if (key.first != "preset_mine" && start.count(key.first) == 0) settingsUnset(key.first.c_str());
        set("battle_speed", 0);
        set("glow", 0);
        settingsUnset("battle_speed");
        settingsUnset("glow");

        for (int i = 0; i <= count + 1; ++i) {
            const std::string name = i < count ? opt::presets()[i].name : i == count ? "My setup" : "Reset all to defaults";
            const Values keys = opt::storedKeys(), before = values();
            const float scale = (float)textureHudScale(PC_TEX_HUD), filter = (float)textureFilter(PC_TEX_HUD);
            const int changes = (int)(i <= count ? opt::changesOf(i) : opt::resetAllChanges()).size();
            if (i <= count) opt::applyChanges(i, opt::changesOf(i));
            else opt::resetAllToDefaults();
            expect((i <= count ? opt::changesOf(i) : opt::resetAllChanges()).empty(),
                   (from + name + " leaves nothing to change").c_str());
            if (i > count)
                expect(opt::storedKeys().count("geometry_precision") == keys.count("geometry_precision"),
                       (from + name + ": Subpixel geometry, not set, goes on following the Resolution").c_str());
            expect(opt::undoCount() == changes, (from + name + " can be undone, all of it").c_str());
            const Values made = values();
            expect(made.at("treasure_show_names") == (i > count ? "0" : changed ? "1" : "0"),
                   (from + name + (i > count ? " hides unfound items again" : " preserves the item name preference")).c_str());
            if (i < count) {
                const bool fullEnhanced = name.rfind("Enhanced (", 0) == 0;
                expect(made.at("treasure_shortcut") ==
                           (name == "Faithful" ? "0" : fullEnhanced ? "1" : before.at("treasure_shortcut")),
                       (from + name + " enables the Treasure shortcut only in full Enhanced presets").c_str());
                expect(made.at("turn_order") == (name == "Faithful" ? "0" : fullEnhanced ? "1" : before.at("turn_order")),
                       (from + name + " uses After Select in the four full Enhanced presets").c_str());
                expect(made.at("turn_order_count") == (name == "Faithful" ? "8" : before.at("turn_order_count")),
                       (from + name + " leaves Turns shown to the player unless restoring Faithful").c_str());
                // Achievements are the player's account, no part of a look: the preset stays the one in use.
                const KeepSettings account{"achievements"};
                const char* const shown = opt::activePreset();
                settingsSet("achievements", "casual");
                expect(shown != nullptr && opt::activePreset() == shown && opt::changesOf(i).empty(),
                       (from + name + " stays the preset in use with achievements switched on").c_str());
            }
            // The menu remembers the Enhanced look even when the running engine is still Original.
            if (name.rfind("Enhanced (", 0) == 0) {
                expect(made.at("upscale") == "0" && hiresSceneMsaa() == 4 && made.at("scene_msaa_exact") == "0",
                       (from + name + " uses Auto and 4x MSAA with the geometry fallback").c_str());
                expect(made.at("fullscreen") == "1" && made.at("menu_mode") == "1" && made.at("menu_shortcut") == "0" &&
                           made.at("text_second") == "other" && made.at("text_dialogue") == "disc" &&
                           made.at("photo_mode") == "1" && made.at("photo_size") == "4" &&
                           made.at("dialogue_backlog") == "1" && made.at("text_hold_fast") == "2",
                       (from + name + " sets the window, menu, languages, photo and dialogue options").c_str());
                expect(allEffectsLevel(sceneLevelSetting) == 2,
                       (from + name + " shows Medium for the HD-2D preset").c_str());
                expect(made.at("difficulty") == (name.find("Hard Mode") == std::string::npos ? "0" : "1") &&
                           made.at("encounter_rate") == "25" && made.at("enemy_info") == "2",
                       (from + name + " sets the difficulty, quarter encounters and HP once beaten").c_str());
                expect(made.at("exp_multiplier") == "400" && made.at("gold_multiplier") == "400" &&
                           made.at("scripted_exp_multiplier") == "100" && made.at("scripted_gold_multiplier") == "100" &&
                           made.at("deathblow_learning") == "400",
                       (from + name + " compensates random rewards and practice, keeping story rewards unchanged").c_str());
                expect(made.at("rewind") == "1" && made.at("rewind_seconds") == "120" &&
                           made.at("rewind_interval") == "2" && made.at("rewind_budget") == "1024" &&
                           made.at("achievements") == before.at("achievements"),
                       (from + name + " enables two minutes of rewind and leaves achievements as they are").c_str());
                expect(made.at("texture_style_3d") == "0" && made.at("texture_style_sprite") == "0" &&
                           made.at("portrait_set") == "original" && made.at("movie_replacements") == "0" &&
                           made.at("present_movie_filter") == "0",
                       (from + name + " uses original artwork and movies with the picture filter").c_str());
                expect(made.at("depth_of_field") == "3" && made.at("depth_of_field_focus") == "0" &&
                           made.at("tilt_shift") == "3" && made.at("contrast_keep") == "2",
                       (from + name + " sets the depth, focus range and contrast").c_str());
                expect(made.at("lamp_halos") == "2" && made.at("lamp_shadows") == "2" && made.at("leaf_shadows") == "2" &&
                           made.at("light_shafts") == "2" && made.at("water_glints") == "2" &&
                           made.at("particles") == "1" && made.at("particles_place") == "1",
                       (from + name + " sets the lighting and location particles").c_str());
                const int on = engineThis() == ENGINE_ENHANCED;
                expect(made.at("depth_of_field_battle") == "1" && sceneDofBattle() &&
                           made.at("reflections") == "2" && sceneReflections() == 2 * on &&
                           opt::storedKeys().at("depth_of_field_battle") == "on" &&
                           opt::storedKeys().at("reflections") == "medium",
                       (from + name + " enables Battle focus and Medium reflections").c_str());
                expect(made.at("true_blacks") == "2" && sceneTrueBlacks() == 2 * on &&
                           opt::storedKeys().at("true_blacks") == "deep",
                       (from + name + " uses Deep only when Enhanced is running").c_str());
                for (const char* key : {"matte_environments", "matte_characters",
                                        "film_grain_environments", "film_grain_characters"})
                    expect(made.at(key) == before.at(key), (from + name + " keeps the user's " + key).c_str());
                expect(sceneDof() == 3 * on && sceneTiltShift() == 3 * on && sceneContrastKeep() == 2 * on &&
                           sceneLampHalos() == 2 * on && sceneLampShadows() == 2 * on && sceneLeafShadows() == 2 * on &&
                           sceneLightShafts() == 2 * on && sceneWaterGlints() == 2 * on && sceneParticles() == on,
                       (from + name + " draws the effects only in the Enhanced engine").c_str());
            }
            const int back = opt::undoLast();
            const Values now = values(), stored = opt::storedKeys();
            expect(back == changes && now == before, (from + name + ": every setting has its value again" + differ(before, now)).c_str());
            expect(stored == keys, (from + name + ": settings.ini has the same keys again" + differ(keys, stored)).c_str());
            expect(textureHudScale(PC_TEX_HUD) == scale && textureFilter(PC_TEX_HUD) == filter,
                   (from + name + ": the HUD looks as before").c_str());
            expect(opt::undoCount() == 0 && opt::undoLast() == 0 && values() == before,
                   (from + name + " is undone once").c_str());
            if (changes == 0) continue;

            // A setting changed since keeps the newer choice, and Subpixel geometry follows the Resolution kept.
            if (i <= count) opt::applyChanges(i, opt::changesOf(i));
            else opt::resetAllToDefaults();
            const int upscale = made.at("upscale") == "8" ? 7 : 8;
            set("upscale", upscale);
            set("vibration_strength", 35);
            opt::undoLast();
            Values expected = before, wanted = keys;
            expected["upscale"] = wanted["upscale"] = std::to_string(upscale);
            expected["vibration_strength"] = wanted["vibration_strength"] = "35";
            if (keys.count("geometry_precision") == 0) expected["geometry_precision"] = "1";
            const Values kept = values(), keptStored = opt::storedKeys();
            expect(kept == expected, (from + name + ": a newer choice is kept, the rest put back" + differ(expected, kept)).c_str());
            expect(keptStored == wanted, (from + name + ": settings.ini has the newer choice alone" + differ(wanted, keptStored)).c_str());
            // As before again, for the next.
            set("upscale", atoi(before.at("upscale").c_str()));
            set("vibration_strength", atoi(before.at("vibration_strength").c_str()));
            for (const char* key : {"upscale", "vibration_strength"})
                if (keys.count(key) == 0) settingsUnset(key);
            expect(values() == before && opt::storedKeys() == keys, (from + "the fixture is as before " + name).c_str());
        }

        // The last change alone, and one that changed nothing is none.
        const Values before = values();
        opt::applyPresetNamed("Crisp Widescreen");
        const Values crisp = values();
        opt::applyPresetNamed("Performance");
        opt::applyPresetNamed("Performance");
        expect(opt::undoLast() > 0 && values() == crisp, (from + "only the last preset is undone").c_str());
        expect(opt::undoLast() == 0 && values() == crisp && crisp != before, (from + "not the one before it").c_str());
        opt::resetAllToDefaults();
        opt::undoLast();
        settingsUnset("preset_mine");
    }

    for (const auto& key : opt::storedKeys()) settingsUnset(key.first.c_str());
    opt::resetAllToDefaults();
    for (const auto& key : opt::storedKeys()) settingsUnset(key.first.c_str());
    for (const auto& key : first) settingsSet(key.first.c_str(), key.second.c_str());
    textureAppearanceReload();
    opt::undo = {};
}

// The page's Undo button and its questions, in Simple and in Advanced settings.
void checkPresetQuestions() {
    using namespace menu;
    const char* value = settingsGet("menu_mode");
    const auto previousMode = value ? std::optional<std::string>(value) : std::nullopt;
    const std::string previousQuery = opt::query;
    withMenuGamepad("Preset fixture", [&](SDL_Window* window, SDL_Joystick* joystick) {
        const PresetsPage presets{{window, {}}};
        for (const char* mode : {"advanced", "simple"}) {
            const std::string in = std::string("Presets (") + mode + "): ";
            settingsSet("menu_mode", mode);
            settingsUnset("preset_mine");
            opt::resetAllToDefaults();
            opt::undo = {};
            opt::opened();
            presets.open();
            expect(presets.page.text().find("Undo: ") == std::string::npos, (in + "no Undo before anything was changed").c_str());
            ImGuiWindow* pagePane = GImGui->NavWindow;

            const std::string asked = presets.choose("Presets", "Performance");
            expect(modalOpen("##presetask") && asked.find("Resolution: 1x (PS1 resolution) -> 2x") != std::string::npos,
                   (in + "the question lists what Performance changes").c_str());
            checkDialogCancel(presets.page, joystick, pagePane, PRESETS, "##presetask", [&](const std::string& what) {
                expect(hiresUpscale() == 1 && !opt::undoCount(), (what + " leaves Performance unapplied").c_str());
            });
            presets.page.confirm();
            const std::string applied = presets.page.text();
            expect(!modalOpen("##presetask") && hiresUpscale() == 2 && applied.find("Undo: Performance") != std::string::npos,
                   (in + "Undo is offered once a preset is applied").c_str());
            frame(SEARCH, "undo performance");
            expect(matched(PRESETS, "Reset", "Undo: Performance"), (in + "Search finds Undo").c_str());
            opt::query[0] = '\0';

            presets.choose("Reset", "Undo: Performance");
            const std::string undone = presets.page.text();
            expect(hiresUpscale() == 1 && undone.find("Performance undone: ") != std::string::npos &&
                       undone.find("Undo: ") == std::string::npos,
                   (in + "Undo puts the settings back, says so and is gone").c_str());

            // The cursor went on to the button after it.
            settingsSetInt("auto_run", 1);
            opt::findSpec("aspect")->setText("16:9");
            presets.page.draw();
            presets.page.confirm();
            presets.page.draw();
            const std::string reset = presets.page.text();
            expect(modalOpen("##resetallask") && reset.find("Auto-run: On -> Off") != std::string::npos &&
                       reset.find("Aspect: 16:9 wide -> 4:3 TV") != std::string::npos,
                   (in + "Reset all lists what it changes, and has the cursor after an Undo").c_str());
            checkDialogCancel(presets.page, joystick, pagePane, PRESETS, "##resetallask", [&](const std::string& what) {
                expect(settingsBool("auto_run", 0) && !opt::undoCount(), (what + " leaves Auto-run on").c_str());
            });
            opt::presetMessage[0] = '\0'; // (its line is new then, as Undo's button is)
            presets.page.confirm();
            expect(!settingsBool("auto_run", 0) && presets.page.text().find("Undo: Reset all to defaults") != std::string::npos,
                   (in + "Undo is offered after Reset all").c_str());
            for (int i = 0; i < 90; ++i) presets.page.draw(); // (the page glides)
            const ImGuiWindow* pane = GImGui->NavWindow;
            const ImRect cursor = ImGui::WindowRectRelToAbs(GImGui->NavWindow, pane->NavRectRel[0]);
            expect(cursor.Min.y >= pane->InnerRect.Min.y && cursor.Max.y <= pane->InnerRect.Max.y,
                   (in + "the cursor is in view after Reset all, whose lines moved it down").c_str());
            presets.choose("Reset", "Undo: Reset all to defaults");
            expect(settingsBool("auto_run", 0) != 0, (in + "Reset all is undone").c_str());
            frame(SEARCH, "undo");
            expect(!matched(PRESETS, "Reset", "Undo: Performance") && !matched(PRESETS, "Reset", "Undo: Reset all to defaults"),
                   (in + "Search finds no Undo once it is used").c_str());
            opt::query[0] = '\0';

            // My setup: the first save at once, one over a setup that differs after a question.
            presets.choose("Presets", "Save my current setup");
            const std::string saved = settingsGet("preset_mine") ? settingsGet("preset_mine") : "";
            expect(!saved.empty() && !modalOpen("##savemineask"), (in + "the first save asks nothing").c_str());
            settingsSetInt("auto_run", 0);
            const std::string over = presets.choose("Presets", "Save my current setup again");
            expect(modalOpen("##savemineask") && settingsGet("preset_mine") == saved &&
                       over.find("Save over My setup? 1 setting changed since it was saved.") != std::string::npos,
                   (in + "saving over a setup that differs asks").c_str());
            checkDialogCancel(presets.page, joystick, pagePane, PRESETS, "##savemineask", [&](const std::string& what) {
                expect(settingsGet("preset_mine") && settingsGet("preset_mine") == saved,
                       (what + " preserves My setup").c_str());
            });
            presets.escape();
            expect(!modalOpen("##savemineask") && settingsGet("preset_mine") == saved, (in + "Escape keeps the saved setup").c_str());
            presets.choose("Presets", "Save my current setup again");
            presets.page.confirm();
            expect(!modalOpen("##savemineask") && settingsGet("preset_mine") != saved, (in + "Save replaces it").c_str());

            // A long list scrolls with Up and Down, and the cursor stays on the button that makes the changes (the second
            // time too, when the list has something to scroll from the start).
            for (const auto& [group, label, list] : {std::array{"Presets", "Enhanced (Normal Mode)", "##presetchanges"},
                                                     std::array{"Reset", "Reset all to defaults", "##resetchanges"}}) {
                auto scroll = [name = list] {
                    for (const ImGuiWindow* child : GImGui->Windows)
                        if (child->Active && strstr(child->Name, name)) return child->Scroll.y;
                    return -1.0f;
                };
                presets.choose(group, label);
                const float top = scroll();
                for (int i = 0; i < 2; ++i) presets.page.tap(SDL_SCANCODE_DOWN, SDLK_DOWN);
                const float two = scroll();
                presets.page.tap(SDL_SCANCODE_UP, SDLK_UP);
                const float one = scroll();
                presets.page.confirm();
                expect(top == 0 && one > 0 && two > one &&
                           presets.page.text().find(std::string("Undo: ") + label) != std::string::npos,
                       (in + "the long list of " + label + " scrolls with Up and Down, and confirm still makes the changes")
                           .c_str());
            }
        }
        // The line after a preset that changes the engine, the longest there, is whole in every language.
        const int language = l10nIsAutomatic() ? L10N_AUTOMATIC : l10nLanguage();
        const bool chosen = settingsGet("ui_language") != nullptr;
        const char* preset = engineThis() == ENGINE_ORIGINAL ? "Enhanced (Normal Mode)" : "Faithful";
        for (int i = 0; i < l10nLanguageCount(); ++i) {
            l10nSetLanguage(i);
            opt::resetAllToDefaults();
            opt::presetMessage[0] = '\0';
            presets.choose("Presets", preset);
            presets.page.confirm();
            const size_t length = strlen(opt::presetMessage);
            expect(length > 0 && length + 1 < sizeof opt::presetMessage,
                   (std::string("Presets: the line after ") + preset + " is whole in " + l10nLanguageName(i)).c_str());
        }
        // In a large menu, whose lines wrap, a question is still no taller than the screen in any language: with few
        // changes, with the lines about missing Japanese discs, and Reset all's.
        for (int i = 0; i < l10nLanguageCount(); ++i) {
            l10nSetLanguage(i);
            opt::resetAllToDefaults();
            settingsSetInt("menu_scale", 150);
            for (const auto& [group, label] : {std::pair{"Presets", "Crisp Widescreen"},
                                               std::pair{"Presets", "Enhanced (Hard Mode, Undub)"},
                                               std::pair{"Reset", "Reset all to defaults"}}) {
                if (!strcmp(group, "Reset")) opt::applyPresetNamed("Crisp Widescreen");
                presets.choose(group, label);
                const ImGuiWindow* question = ImGui::GetTopMostPopupModal();
                expect(question && question->ScrollMax.y == 0 && question->Rect().Max.y <= ImGui::GetIO().DisplaySize.y,
                       (std::string("Presets: the buttons of the question of ") + label + " are on the screen in " +
                        l10nLanguageName(i))
                           .c_str());
                presets.escape();
            }
        }
        settingsUnset("menu_scale");
        l10nSetLanguage(language);
        if (!chosen) settingsUnset("ui_language");
        settingsUnset("preset_mine");
        settingsUnset("auto_run");
        opt::resetAllToDefaults();
        opt::undo = {};
        opt::presetMessage[0] = '\0';
        opt::opened();
        resetSearchTestMenu();
    });
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
}

// In the setup a preset leaves the voices and subtitles that are on, and is the active one all the same; one that
// switches them on (Undub) does, and the next gives back what the player had.
void checkSetupVoices() {
    using namespace menu;
    auto find = [](const char* name) {
        const auto& presets = opt::presets();
        for (int i = 0; i < (int)presets.size(); ++i)
            if (strcmp(presets[i].name, name) == 0) return i;
        expect(false, name);
        return 0;
    };
    const int count = (int)opt::presets().size(), faithful = find("Faithful"), normal = find("Enhanced (Normal Mode)"),
              undub = find("Enhanced (Normal Mode, Undub)"), hardUndub = find("Enhanced (Hard Mode, Undub)");
    auto fresh = [] {
        opt::resetAllToDefaults();
        opt::setupVoices.clear();
        opt::setupPreset = -1;
    };
    // Battle voices, cutscene audio, subtitles, caption language, sound captions, lyrics, invented language.
    auto voices = [] {
        std::string out;
        for (const char* key : opt::voiceKeys) {
            const opt::Change now = opt::Change::now(*opt::findSpec(key));
            out += now.spec->text() ? now.text : std::to_string(now.value);
        }
        return out;
    };
    auto choose = [](int battle, int movie, int subtitles) {
        settingsSetInt("japanese_battle_voices", battle);
        regionalSetMovie(movie);
        regionalSetSubtitles(subtitles);
    };
    auto namesVoices = [](const std::vector<opt::Change>& changes) {
        return std::any_of(changes.begin(), changes.end(), [](const opt::Change& c) { return opt::isVoice(*c.spec); });
    };
    auto apply = [](int preset) { opt::applyInSetup(preset, opt::changesOf(preset, true)); };
    auto active = [&](int preset) { return setupPresetHelp().find(tr(opt::presetText(preset))) == 0; };

    fresh();
    choose(1, 1, 2);
    regionalSetCaptionLanguage("de");
    regionalSetSoundCaptions(2);
    regionalSetLyrics(1);
    regionalSetInventedSpoken(1);
    const std::string chosen = voices();
    expect(chosen == "112de211", ("Setup: the voices and subtitles of the first page are on: " + chosen).c_str());
    expect(namesVoices(opt::changesOf(faithful)) && namesVoices(opt::changesOf(normal)),
           "Presets: once the game runs, Faithful and Enhanced switch the voices and subtitles off");
    for (int i = 0; i < count; ++i) {
        const std::string name = std::string("Setup: ") + opt::presets()[i].name;
        expect(!namesVoices(opt::changesOf(i, true)), (name + " does not list the voices and subtitles that are on").c_str());
        apply(i);
        expect(voices() == chosen, (name + " leaves them on: " + voices()).c_str());
        expect(opt::changesOf(i, true).empty() && active(i), (name + " is the active preset then").c_str());
    }

    fresh();
    expect(voices() == "000auto000", ("Setup: the voices are off: " + voices()).c_str());
    expect(namesVoices(opt::changesOf(undub, true)), "Setup: Undub lists the voices and subtitles it switches on");
    apply(undub);
    expect(voices() == "112auto000" && active(undub), ("Setup: Undub switches them on: " + voices()).c_str());
    apply(hardUndub);
    expect(voices() == "112auto000" && active(hardUndub), ("Setup: the other Undub keeps them: " + voices()).c_str());
    expect(namesVoices(opt::changesOf(normal, true)), "Setup: Enhanced after an Undub lists the voices it switches off again");
    apply(normal);
    expect(voices() == "000auto000" && active(normal), ("Setup: Enhanced after an Undub gives the English ones back: " + voices()).c_str());

    fresh();
    choose(0, 0, 1);
    apply(undub);
    expect(voices() == "112auto000", ("Setup: Undub replaces the subtitles chosen: " + voices()).c_str());
    apply(normal);
    expect(voices() == "001auto000" && active(normal), ("Setup: Enhanced then gives those back: " + voices()).c_str());

    // Chosen on the first page after a preset, a voice is the player's.
    fresh();
    apply(undub);
    choose(0, 1, 1);
    apply(normal);
    expect(voices() == "001auto000", ("Setup: a voice switched off after Undub stays off: " + voices()).c_str());

    // The voices of Undub chosen by the player: the preset applied is the active one, in a later run the one they fit.
    fresh();
    choose(1, 1, 2);
    apply(normal);
    expect(voices() == "112auto000" && active(normal), "Setup: Enhanced with Undub's voices chosen is the active preset");
    opt::setupPreset = -1;
    expect(active(undub), "Setup: with nothing applied in this run, Undub is, whose voices these are");

    // Phone performance changes the rendering path, leaving the player's voices and difficulty intact.
    fresh();
    choose(1, 1, 2);
    apply(hardUndub);
    const int phone = find("Phone performance");
    expect(hiresHasCopy() && !active(phone), "Setup: Enhanced has a display copy before Phone performance");
    apply(phone);
    expect(active(phone) && opt::activePreset() && !strcmp(opt::activePreset(), "Phone performance"),
           "Phone performance matches in setup and F1");
    expect(hiresUpscale() == 1 && !hiresHasCopy() && !hiresPrecision() && !hiresSlivers() &&
               !hiresSceneMsaa() && !hiresAnisotropy(),
           "Phone performance: 1x without a display copy, subpixel geometry, MSAA or anisotropic filtering");
    expect(voices() == "112auto000" && opt::Change::now(*opt::findSpec("difficulty")).value == 1,
           "Phone performance keeps Japanese voices, subtitles and Hard Mode");
    apply(normal);
    expect(active(normal) && hiresUpscale() == HIRES_UPSCALE_AUTO && hiresSceneMsaa() == 4 &&
               hiresPrecision() && hiresHasCopy(),
           "Setup: Enhanced restores Auto, 4x MSAA and the display copy after Phone performance");

    // My setup is the player's own: its voices come back as they were saved.
    fresh();
    opt::saveMySetup();
    apply(undub);
    expect(namesVoices(opt::changesOf(count, true)), "Setup: My setup lists the voices it switches off");
    apply(count);
    expect(voices() == "000auto000", ("Setup: My setup has the voices it was saved with: " + voices()).c_str());

    fresh();
    settingsUnset("preset_mine");
    for (const char* key : opt::voiceKeys) settingsUnset(key);
    opt::undo = {};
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
extern "C" int __real_shaderChainPasses();
extern "C" int __wrap_shaderChainPasses() {
    return loadedPreset && !strcmp(loadedPreset, shaderChainPath()) ? 1 : __real_shaderChainPasses();
}
extern "C" void __real_shaderChainEdit(int movie);
extern "C" void __wrap_shaderChainEdit(int movie) {
    if (movie == 0) ++pictureEdits;
    __real_shaderChainEdit(movie);
}
extern "C" int __real_shaderChainSetPath(const char* path);
extern "C" int __wrap_shaderChainSetPath(const char* path) {
    if (shaderPick) ++shaderPick->applications;
    return __real_shaderChainSetPath(path);
}
extern "C" decltype(SDL_ShowOpenFileDialog) __real_SDL_ShowOpenFileDialog;
extern "C" void SDLCALL __wrap_SDL_ShowOpenFileDialog(SDL_DialogFileCallback callback, void* user, SDL_Window* window,
                                                      const SDL_DialogFileFilter* filters, int count,
                                                      const char* start, bool many) {
    if (!shaderPick || ImGui::GetID("Browse...") != shaderPick->button) {
        __real_SDL_ShowOpenFileDialog(callback, user, window, filters, count, start, many);
        return;
    }
    ++shaderPick->dialogs;
    shaderPick->field = start;
    const char* files[] = {shaderPick->answer, nullptr};
    callback(user, files, 0);
}
#ifdef XG_UI_SEARCH_EXTRAS
extern "C" decltype(SDL_GetWindowSizeInPixels) __real_SDL_GetWindowSizeInPixels;
extern "C" bool SDLCALL __wrap_SDL_GetWindowSizeInPixels(SDL_Window* window, int* w, int* h) {
    if (!imeSession.density || window != imeSession.window) return __real_SDL_GetWindowSizeInPixels(window, w, h);
    if (!SDL_GetWindowSize(window, w, h)) return false;
    if (w) *w *= imeSession.density;
    if (h) *h *= imeSession.density;
    return true;
}
#endif
extern "C" decltype(SDL_StartTextInput) __real_SDL_StartTextInput;
extern "C" bool SDLCALL __wrap_SDL_StartTextInput(SDL_Window* window) {
    const bool ok = __real_SDL_StartTextInput(window);
    if (ok && window == imeSession.window) {
        ++imeSession.starts;
        imeSession.type = SDL_TEXTINPUT_TYPE_TEXT;
    }
    return ok;
}
extern "C" decltype(SDL_StartTextInputWithProperties) __real_SDL_StartTextInputWithProperties;
extern "C" bool SDLCALL __wrap_SDL_StartTextInputWithProperties(SDL_Window* window, SDL_PropertiesID props) {
    const bool ok = __real_SDL_StartTextInputWithProperties(window, props);
    if (ok && window == imeSession.window) {
        ++imeSession.starts;
        imeSession.type = SDL_GetNumberProperty(props, SDL_PROP_TEXTINPUT_TYPE_NUMBER, -1);
    }
    return ok;
}
extern "C" decltype(SDL_StopTextInput) __real_SDL_StopTextInput;
extern "C" bool SDLCALL __wrap_SDL_StopTextInput(SDL_Window* window) {
    const bool active = window == imeSession.window && SDL_TextInputActive(window);
    const bool ok = __real_SDL_StopTextInput(window);
    if (ok && active) {
        ++imeSession.stops;
        imeSession.acute = false;
    }
    return ok;
}
extern "C" char* __wrap_enginePackDir(const char*, char* out, unsigned long size) {
    snprintf(out, size, "%s", packDefault.c_str());
    return out;
}
extern "C" int __real_engineThis();
extern "C" int __wrap_engineThis() { return engines.running >= 0 ? engines.running : __real_engineThis(); }
extern "C" const char* __real_engineExecutable(int engine);
extern "C" const char* __wrap_engineExecutable(int engine) {
    return engines.running < 0 ? __real_engineExecutable(engine) : engines.alone ? nullptr : "the other engine";
}
extern "C" int __wrap_engineRestart(int engine) {
    ++engines.restarts;
    engines.into = engine;
    return 1;
}
extern "C" int __real_netplayActive();
extern "C" int __wrap_netplayActive() { return engines.online || __real_netplayActive(); }
extern "C" int __real_pcHeroMenuActive();
extern "C" int __wrap_pcHeroMenuActive() { return heroMenuActiveOverride ? 1 : __real_pcHeroMenuActive(); }

extern "C" decltype(xgBeastsRead) __real_xgBeastsRead;
extern "C" int __wrap_xgBeastsRead(XgDisc* disc, XgBeast** out, int count) {
    if (!mixedTeams) return __real_xgBeastsRead(disc, out, count);
    *out = static_cast<XgBeast*>(calloc(2, sizeof(XgBeast)));
    if (!*out) return -1;
    for (int i : {0, 1}) {
        XgBeast& enemy = (*out)[i];
        enemy.hp = 100;
        enemy.visual = 1;
        enemy.set = 17;
        enemy.type = i;
        snprintf(enemy.name, sizeof enemy.name, "Test enemy %d", i);
    }
    return 2;
}
extern "C" bool __real__ZN4menu15arenaSavesPanelEiP13XgPartyRecordbb(int, XgPartyRecord*, bool, bool);
extern "C" bool __wrap__ZN4menu15arenaSavesPanelEiP13XgPartyRecordbb(int player, XgPartyRecord* party, bool com,
                                                                      bool otherParty) {
    if (practiceLaunch) {
        ++practiceLaunch->panels;
        practiceLaunch->playerOne = player == 1 && !com;
        if (practiceLaunch->partyOk) *party = practiceLaunch->party;
        return practiceLaunch->partyOk;
    }
    if (!mixedTeams) return __real__ZN4menu15arenaSavesPanelEiP13XgPartyRecordbb(player, party, com, otherParty);
    mixedTeams->parties.insert(player); // 0 online, 1 and 2 local
    *party = {};
    party->m3_count = 1;
    party->m4_members[0] = player ? player : 3 + mixedTeams->role;
    party->m4_members[1] = party->m4_members[2] = XG_PARTY_NONE;
    party->m298_itemIds[0] = 1;
    party->m2C8_itemCounts[0] = 3;
    return true;
}
extern "C" const uint8_t* __real__ZN4menu19arenaItemSavePickerEi(int);
extern "C" const uint8_t* __wrap__ZN4menu19arenaItemSavePickerEi(int side) {
    if (!mixedTeams) return __real__ZN4menu19arenaItemSavePickerEi(side);
    mixedTeams->pickers.insert(side);
    return mixedTeams->saves[side];
}
extern "C" decltype(pcArenaLoadoutEncode) __real_pcArenaLoadoutEncode;
extern "C" int __wrap_pcArenaLoadoutEncode(const ArenaLoadout* loadout, const int party[3], char* code) {
    int size = __real_pcArenaLoadoutEncode(loadout, party, code);
    if (mixedTeams && size) mixedTeams->code = code;
    return size;
}

// The formation picker caches both the list and the selection by disc path.
extern "C" decltype(cdSwapPath) __real_cdSwapPath;
extern "C" const char* __wrap_cdSwapPath(int which) {
    if (!practiceLaunch || which != 0) return __real_cdSwapPath(which);
    return practiceLaunch->emptyDisc ? "practice-empty" : "practice-formations";
}
extern "C" decltype(xgVersusScanBegin) __real_xgVersusScanBegin;
extern "C" XgVersusScan* __wrap_xgVersusScanBegin() {
    if (!practiceLaunch) return __real_xgVersusScanBegin();
    return practiceLaunch->emptyDisc ? nullptr : reinterpret_cast<XgVersusScan*>(practiceLaunch);
}
extern "C" decltype(xgVersusScanStep) __real_xgVersusScanStep;
extern "C" int __wrap_xgVersusScanStep(XgVersusScan* scan, int budget) {
    return practiceLaunch ? !practiceLaunch->scanning : __real_xgVersusScanStep(scan, budget);
}
extern "C" decltype(xgVersusScanProgress) __real_xgVersusScanProgress;
extern "C" double __wrap_xgVersusScanProgress(const XgVersusScan* scan) {
    return practiceLaunch ? 0.5 : __real_xgVersusScanProgress(scan);
}
extern "C" decltype(xgVersusScanResult) __real_xgVersusScanResult;
extern "C" int __wrap_xgVersusScanResult(XgVersusScan* scan, XgVersusFormation** out) {
    if (!practiceLaunch) return __real_xgVersusScanResult(scan, out);
    *out = static_cast<XgVersusFormation*>(malloc(sizeof testFormations));
    if (!*out) return 0;
    memcpy(*out, testFormations, sizeof testFormations);
    return IM_COUNTOF(testFormations);
}
extern "C" decltype(xgVersusScanFree) __real_xgVersusScanFree;
extern "C" void __wrap_xgVersusScanFree(XgVersusScan* scan) {
    // The path change can also discard a real scan left in progress.
    if (!practiceLaunch || scan != reinterpret_cast<XgVersusScan*>(practiceLaunch)) __real_xgVersusScanFree(scan);
}

extern "C" decltype(pcArenaMatchAvailable) __real_pcArenaMatchAvailable;
extern "C" int __wrap_pcArenaMatchAvailable(const char** why) {
    if (!minigameLaunch && !practiceLaunch) return __real_pcArenaMatchAvailable(why);
    if (why) *why = nullptr;
    return !practiceLaunch || practiceLaunch->available;
}
extern "C" decltype(pcArenaMatchStartPractice) __real_pcArenaMatchStartPractice;
extern "C" int __wrap_pcArenaMatchStartPractice(int table, int config, const XgPartyRecord* party) {
    if (!practiceLaunch) return __real_pcArenaMatchStartPractice(table, config, party);
    ++practiceLaunch->practiceStarts;
    return practiceLaunch->start(table, config, party);
}
extern "C" decltype(pcArenaMatchStartSaved) __real_pcArenaMatchStartSaved;
extern "C" int __wrap_pcArenaMatchStartSaved(int kind, int table, int config, const XgPartyRecord* party) {
    if (!practiceLaunch) return __real_pcArenaMatchStartSaved(kind, table, config, party);
    ++practiceLaunch->savedStarts;
    practiceLaunch->kind = kind;
    return practiceLaunch->start(table, config, party);
}
extern "C" decltype(pcArenaMatchPhase) __real_pcArenaMatchPhase;
extern "C" int __wrap_pcArenaMatchPhase(int* kind) {
    if (!practiceLaunch) return __real_pcArenaMatchPhase(kind);
    if (kind) *kind = practiceLaunch->inMatch ? ARENA_MATCH_VERSUS : 0;
    return practiceLaunch->inMatch ? ARENA_PHASE_IN : ARENA_PHASE_IDLE;
}
extern "C" decltype(pcArenaPractice) __real_pcArenaPractice;
extern "C" int __wrap_pcArenaPractice() {
    return practiceLaunch ? practiceLaunch->practice : __real_pcArenaPractice();
}
extern "C" decltype(pcArenaMatchQuit) __real_pcArenaMatchQuit;
extern "C" void __wrap_pcArenaMatchQuit() {
    if (!practiceLaunch) return __real_pcArenaMatchQuit();
    ++practiceLaunch->quits;
}
extern "C" decltype(pcArenaMinigameReady) __real_pcArenaMinigameReady;
extern "C" int __wrap_pcArenaMinigameReady(int game) {
    if (!minigameLaunch) return __real_pcArenaMinigameReady(game);
    return minigameLaunch->disc1 || !pcMinigameDisc1(game);
}
extern "C" decltype(pcArenaMatchStart) __real_pcArenaMatchStart;
extern "C" int __wrap_pcArenaMatchStart(int kind, int game, int terms, const int party[3], int fromSave) {
    if (!minigameLaunch) return __real_pcArenaMatchStart(kind, game, terms, party, fromSave);
    ++minigameLaunch->calls;
    minigameLaunch->kind = kind;
    minigameLaunch->game = game;
    minigameLaunch->terms = terms;
    minigameLaunch->party = party;
    minigameLaunch->fromSave = fromSave;
    return pcMinigameValid(game, terms);
}

extern "C" int __wrap_extrasJukeboxSongCount() { return IM_COUNTOF(musicRows) - 1; }
extern "C" const char* __wrap_extrasJukeboxSongTitle(int i, int* musicId) {
    if (i < 0 || i >= __wrap_extrasJukeboxSongCount()) return nullptr;
    *musicId = musicRows[i + 1].id;
    return musicRows[i + 1].title;
}
extern "C" void __wrap_extrasJukeboxPreview(int musicId) { lastPreview = musicId; }

#ifdef XG_UI_SEARCH_JUKEBOX
// The picker test records requests. For playback itself use the real
// handler, a one-byte score per file, and an unbound SDL stream.
extern "C" void __real_extrasJukeboxPreview(int musicId);
extern "C" decltype(xgDiscReadFile) __real_xgDiscReadFile;
extern "C" uint8_t* __wrap_xgDiscReadFile(XgDisc* disc, int dir, int file, int cap, int* size) {
    if (disc) return __real_xgDiscReadFile(disc, dir, file, cap, size);
    auto* data = (uint8_t*)malloc(1);
    *size = 1;
    if (data) *data = (uint8_t)file;
    return data;
}

struct XgJbEngine {
    std::string plays;
    int current = 0, stops = 0, destroyed = 0;
};

extern "C" int __wrap_xgJbLoadBank(XgJbEngine*, const uint8_t*, int) { return 1; }
extern "C" void __wrap_xgJbMute(XgJbEngine*, uint32_t) {}
extern "C" int __wrap_xgJbPlay(XgJbEngine* player, const uint8_t* data, int size) {
    if (size != 1) return 0;
    player->current = data[0];
    player->plays += (char)data[0];
    return 1;
}
extern "C" void __wrap_xgJbStop(XgJbEngine* player) {
    player->current = 0;
    ++player->stops;
}
extern "C" void __wrap_xgJbStatus(XgJbEngine* player, XgJbStatus* status) {
    *status = {};
    status->music = player->current != 0;
}
extern "C" int __wrap_xgJbRender(XgJbEngine* player, int16_t* out, int frames, int, int) {
    std::fill_n(out, 2 * frames, (int16_t)player->current);
    return frames;
}
extern "C" void __wrap_xgJbDestroy(XgJbEngine* player) {
    if (player) ++player->destroyed;
}
#endif

extern "C" int __real_regionalCaptionsAvailable();
extern "C" int __wrap_regionalCaptionsAvailable() {
    return captionTextHidden ? 0 : __real_regionalCaptionsAvailable();
}

// Wrap the C++ skin entry points by their Linux linker symbols. Only the
// scripted Mixed teams, Movie shader and Subtitles combos bypass the real widgets. The combo probe
// records labels and positions so it can click the real widgets. The
// Recommended probe records its row's preview.
extern "C" bool __real__ZN4skin10beginComboEPKcS1_if(const char*, const char*, ImGuiComboFlags, float);
extern "C" bool __wrap__ZN4skin10beginComboEPKcS1_if(const char* id, const char* preview,
                                                   ImGuiComboFlags flags, float width) {
    if (mixedTeams && (!strcmp(id, "##enemy") || !strcmp(id, "##netplay-role"))) {
        mixedTeams->combo = !strcmp(id, "##enemy") ? mixedTeams->enemy : mixedTeams->role;
        mixedTeams->index = 0;
        return true;
    }
    if (comboProbe && strcmp(id, comboProbe->id) == 0) {
        const bool open = __real__ZN4skin10beginComboEPKcS1_if(id, preview, flags, width);
        comboProbe->preview = preview;
        comboProbe->open = open;
        observingComboItems = open;
        if (!open) {
            comboProbe->rowId = ImGui::GetItemID();
            comboProbe->center = GImGui->LastItemData.Rect.GetCenter();
        }
        return open;
    }
    if (appearanceCombos && strcmp(id, "##appearance") == 0) {
        appearanceCombos->push_back({preview, "", {}, {}, (flags & ImGuiComboFlags_HeightLarge) != 0});
        return appearanceOpen = true;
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
    if (mixedTeams && mixedTeams->combo >= 0) return mixedTeams->index++ == mixedTeams->combo;
    if (observingComboItems) {
        const bool pressed = __real__ZN4skin9comboItemEPKcb(label, selected);
        comboProbe->items.emplace_back(label, GImGui->LastItemData.Rect.GetCenter());
        return pressed;
    }
    if (appearanceOpen) {
        AppearanceCombo& combo = appearanceCombos->back();
        const bool grey = (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
        (grey ? combo.grey : combo.items).push_back(label);
        if (selected) combo.selected = label;
        return false;
    }
    if (subtitleCombo && subtitleCombo->open) {
        subtitleCombo->items.push_back(label);
        if (selected) subtitleCombo->selected.push_back(label);
        return subtitleCombo->pick && strcmp(label, subtitleCombo->pick) == 0;
    }
    if (!movieCombo || !movieCombo->open) {
        const bool pressed = __real__ZN4skin9comboItemEPKcb(label, selected);
        if (focusedComboItem && ImGui::IsItemFocused()) *focusedComboItem = label;
        return pressed;
    }
    if (selected) {
        ++movieCombo->selectedItems;
        movieCombo->selected = label;
    }
    return movieCombo->pick && strcmp(label, movieCombo->pick) == 0;
}

extern "C" bool __real__ZN4skin13comboItemNameEPKcib(const char*, int, bool);
extern "C" bool __wrap__ZN4skin13comboItemNameEPKcib(const char* name, int index, bool selected) {
    if (appearanceOpen) {
        AppearanceCombo& combo = appearanceCombos->back();
        const bool grey = (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
        (grey ? combo.grey : combo.items).push_back(name);
        if (selected) combo.selected = name;
        return false;
    }
    return __real__ZN4skin13comboItemNameEPKcib(name, index, selected);
}
extern "C" void __real__ZN4skin8endComboEv();
extern "C" void __wrap__ZN4skin8endComboEv() {
    observingComboItems = false;
    if (mixedTeams && mixedTeams->combo >= 0) mixedTeams->combo = -1;
    else if (appearanceOpen) appearanceOpen = false;
    else if (subtitleCombo && subtitleCombo->open) subtitleCombo->open = false;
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
    if (!baseline) {
        // Every indexed row with a setting's key has a description of its own, so OptionHelp::finish() never
        // walks up to an unrelated neighbour. name_* rows are exempted because they share Names preset's
        // explanation and are populated per name only when a disc's spelling table is loaded.
        int empty = 0;
        for (const auto& entry : opt::entries) {
            if (entry.keys.empty() || entry.keys.compare(0, 5, "name_") == 0) continue;
            if (!entry.text.empty() && !entry.about.empty()) continue;
            if (empty++ < 10) printf("  empty text: %s (%s)\n", entry.label.c_str(), entry.keys.c_str());
        }
        expect(empty == 0, "ordinary index: every keyed row has a description of its own");

        // Common art/display words should not flood Search now that each art row carries only its own description.
        frame(SEARCH, "cel");
        for (const char* row : {"3D textures", "Sprites", "HUD", "Battle HUD", "Battle icons"})
            expect(matched(DISPLAY, "Textures and art", row), (std::string("cel -> ") + row).c_str());
        for (const char* row : {"Text", "Interface art", "Dialogue portraits", "Menu portraits", "Battle portraits"})
            expect(!matched(DISPLAY, "Textures and art", row), (std::string("cel excludes ") + row).c_str());
        frame(SEARCH, "portraits");
        for (const char* row : {"Dialogue portraits", "Menu portraits", "Battle portraits"})
            expect(matched(DISPLAY, "Textures and art", row), (std::string("portraits -> ") + row).c_str());
        for (const char* row : {"3D textures", "Sprites", "HUD", "Battle HUD", "Text", "Battle icons", "Interface art"})
            expect(!matched(DISPLAY, "Textures and art", row), (std::string("portraits excludes ") + row).c_str());
        frame(SEARCH, "resolution");
        expect(opt::matches > 0 && opt::matches < 20,
               ("ordinary index: \"resolution\" matches fewer than 20 rows (got " + std::to_string(opt::matches) + ")")
                   .c_str());
        for (const char* row : {"3D textures", "Sprites", "HUD", "Battle HUD", "Text", "Battle icons",
                                "Dialogue portraits", "Menu portraits", "Battle portraits"})
            expect(!matched(DISPLAY, "Textures and art", row), (std::string("resolution excludes ") + row).c_str());
        frame(SEARCH, "threshold");
    }
    printEntry(SAVES, "Card in");
    printEntry(PACKS, "Texture pack");
    printEntry(DISPLAY, "Movie shader");
    frame(SEARCH, "memory card slot");
    expect(matched(SAVES, "Memory cards", "Card in"), "ordinary index: memory card slot -> Card in");
    frame(SEARCH, "previous card versions");
    expect(matched(SAVES, "Memory cards", "Backups"), "ordinary index: previous card versions -> Backups");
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
    frame(SEARCH, "gives way");
    expect(matched(DISPLAY, "Movies", "Movie shader"), "ordinary index: gives way -> Movie shader");
    checkSaveStateSearch();
    checkSaveStateShortcuts(false);
    checkDiscHints(false);
    checkDiagnosticsSearch(false);
    checkReportSearch(false);
    checkRewindSearch(false);
    checkPartyNameRows();
    checkRewindRowReset();
    checkStateButtons();

    expect(!opt::findSpec("deus_camera_fix") && !opt::entryFor(GAMEPLAY, "", "Fixes", "Boss camera fix"),
           "the mandatory boss camera fix has no option or Search result");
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

    frame(SAVES);
    expect(!searchTestImportReady() && searchTestImportCount() == 1,
           baseline ? "lane tip has no import left for the visible row" : "visible Single save consumes the import");
    frame(SAVES);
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
    checkDiagnosticsSearch(true);
    checkReportSearch(true);
    checkRewindSearch(true);
    frame(SEARCH, "threshold");
    expect(matched(CONTROLS, "Controller", "Stick dead zone") != baseline,
           baseline ? "clipped lane tip: threshold misses Stick dead zone" : "clipped index: threshold -> Stick dead zone");
    for (const char* term : {"size", "photo"}) {
        frame(SEARCH, term);
        expect(matched(CONTROLS, "camera\004View", "Photo size"), "size and photo each find Controls > View > Photo size");
    }
    frame(SEARCH, "battle camera");
    expect(matched(CONTROLS, "camera\004View", "Battle camera"), "battle camera -> Controls > View > Battle camera");
    for (const char* word : {"photo", "picture"}) {
        frame(SEARCH, word);
        expect(matched(CONTROLS, "camera\004View", "Photo mode"),
               (std::string(word) + " -> Controls > View > Photo mode").c_str());
    }
    frame(SEARCH, "L2 zoom R3");
    expect(matched(CONTROLS, "camera\004View", "Free camera") && matched(CONTROLS, "camera\004View", "Battle camera"),
           "L2 zoom R3 finds the zoom and reset controls on both camera rows");
    frame(SEARCH, "sensitivity");
    expect(matched(CONTROLS, "Camera stick", "Horizontal speed") != baseline,
           baseline ? "clipped lane tip: sensitivity misses Horizontal speed" : "clipped index: sensitivity -> Horizontal speed");
    expect(matched(CONTROLS, "Camera stick", "Vertical speed") != baseline,
           baseline ? "clipped lane tip: sensitivity misses Vertical speed" : "clipped index: sensitivity -> Vertical speed");
    frame(SEARCH, "horizontal speed");
    expect(matched(CONTROLS, "Camera stick", "Horizontal speed"), "horizontal speed -> Horizontal speed");
    // Every term must match: each of these rows holds only one of the two.
    expect(!matched(CONTROLS, "Camera stick", "Vertical speed"), "horizontal speed excludes Vertical speed");
    expect(!matched(CONTROLS, "Camera stick", "Invert horizontal"), "horizontal speed excludes Invert horizontal");
    // Terms match in any order; leading, trailing and repeated spaces add no empty terms.
    frame(SEARCH, "  speed   horizontal  ");
    expect(matched(CONTROLS, "Camera stick", "Horizontal speed"),
           "reversed, extra-spaced speed horizontal -> Horizontal speed");
    expect(!matched(CONTROLS, "Camera stick", "Vertical speed"),
           "reversed, extra-spaced query still excludes Vertical speed");
    // Each term is a substring, so partial words match.
    frame(SEARCH, "horiz spee");
    expect(matched(CONTROLS, "Camera stick", "Horizontal speed"), "partial horiz spee -> Horizontal speed");
    frame(SEARCH, "invert");
    expect(matched(CONTROLS, "Camera stick", "Invert horizontal"), "invert -> Invert horizontal");
    frame(SEARCH, "camera_invert_x");
    expect(matched(CONTROLS, "Camera stick", "Invert horizontal"), "camera_invert_x -> Invert horizontal");
    frame(SEARCH, "Camera_Invert_X");
    expect(matched(CONTROLS, "Camera stick", "Invert horizontal"), "mixed-case Camera_Invert_X matches Invert horizontal");
    expect(!matched(CONTROLS, "Camera stick", "Invert vertical"), "Camera_Invert_X excludes Invert vertical");
    frame(SEARCH, "qzxv-no-such-setting");
    expect(opt::matches == 0, "nonsense query has no matches");

    settingsSet("menu_mode", "simple");
    for (bool clipped : {false, true}) {
        opt::indexReady = false;
        frame(SEARCH, "disc", clipped);
        expect(simpleSettings() && opt::indexReady,
               clipped ? "Simple rebuilt the clipped index" : "Simple rebuilt the ordinary index");
        checkDiscHints(clipped);
        checkDiagnosticsSearch(clipped);
        checkReportSearch(clipped);
    }
    if (previousMode) settingsSet("menu_mode", previousMode->c_str());
    else settingsUnset("menu_mode");
    opt::invalidateSearchIndex();
}

// ---- the preview beside the section list, and changed values in purple (xg-8ps9k) ----------------

// F1's list in its order; Back, Reset and Quit follow.
constexpr int listSections[] = {
    menu::SAVES, menu::DISPLAY, menu::AUDIO,  menu::CONTROLS, menu::GAMEPLAY, menu::LANGUAGE,
    menu::PACKS, menu::SYSTEM,  menu::EXTRAS, menu::SEARCH,   menu::PRESETS};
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
    // Read the section summary as full help does, with a running ImGui frame.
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

// Only the description box belongs beside the list, clear of its names, cursor and legend.
// Check every entry against the same help area as an open page. A narrow list may hide it.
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
        const int at = SectionList::entry();
        list.draw();
        const std::string on = " (on entry " + std::to_string(at) + ")";
        if (at != (first + i) % entries) return "Down skips an entry" + on;
        const Drawn now = SectionList::drawn();
        if (const std::string wrong = legendMisplaced(now, help.Max.y); !wrong.empty()) return wrong + on;
        const size_t boxes = now.boxes.size();
        if (left < 0) left = boxes ? now.boxes[0].at.Min.x : 0;
        if (boxes != (left == 0 ? 0u : 1u)) return "a box too many or too few" + on;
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
        const auto& children = SectionList::screen()->DC.ChildWindows;
        if (children.empty()) return "no description" + on;
        const Drawn description(*children.back()->DrawList);
        if (description.letters.empty()) return "an empty description box" + on;
        for (const auto& letter : description.letters)
            if (!lower.Contains(letter.at)) return "text outside the description box" + on;
    }
    // A trailing narrow glyph ("i") leaves its right side-bearing between its drawn ink (`reach`) and
    // CalcTextSize() that previewLeft() measures (up to ~0.25 * pitch).
    if (left == 0) return sheet.Max.x - reach - 18 * u > 120 * u + 0.25f * pitch ? "no box where one has room" : "";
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

// The words of a slot (states.cpp details) in the window that shows them: every line inside it, none over `picture`
// (NULL: there is none). Empty: so they are.
std::string wordsMisplaced(ImGuiWindow* w, const ImRect* picture) {
    if (w == nullptr || !w->Active) return "it is not drawn";
    if (w->ContentSize.x > w->Size.x - w->WindowPadding.x * 2 + 1) return "a line is wider than its window";
    const Drawn drawn(*w->DrawList);
    if (drawn.letters.empty()) return "it has no letters";
    for (const auto& letter : drawn.letters) {
        if (letter.at.Min.x < w->Pos.x - 1 || letter.at.Max.x > w->Pos.x + w->Size.x + 1) return "a letter leaves it";
        if (letter.cut && w->ScrollMax.y <= 0) return "a letter is cut";
        if (picture != nullptr && picture->Overlaps(letter.at)) return "a letter is over the picture";
    }
    return "";
}

// The longest names of areas (place_names.h), in every language and at four sizes. A slot's words have all of the name in
// the description and in the slot's box, inside each, and leave the box's picture and the grid where a short name does.
// The corner note has every name whole: describe's buffer (stateslots.c) and the notice's (gpu.h, notice.h) hold it.
void checkLongPlaces() {
    withStatesPage(1, [](StatesPage& page) {
        using namespace menu;
        const KeepSettings keep{"menu_font_scale", "ui_language"};
        const int language = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
        const float previousUnit = skin::unit();
        const char* const intro = "A save state saves the game at any moment; loading it goes right back there.";
        // A previous slot hotkey may have posted "Empty" before the first
        // overlay frame. Draw it once so the first place can replace it.
        PresentNotice previous{};
        presentNoticeGet(&previous);
        char date[32]; // (as long as every other: stateslotstest.c checkDateText)
        stateDateText(86400, date, sizeof date);
#ifdef VERSION_JP
        const char* const here = "JP";
#else
        const char* const here = "US";
#endif
        auto roomOf = [](const char* area) {
            for (int room = 0; room < 730; ++room) {
                const char* its = placeAreaEnglish(room);
                if (its != nullptr && strcmp(its, area) == 0) return room;
            }
            return -1;
        };
        auto described = []() -> ImGuiWindow* {
            for (ImGuiWindow* w : GImGui->Windows) {
                if (w->Active && strstr(w->Name, "/description") != nullptr) return w;
            }
            return nullptr;
        };
        // The picture's place in the slot's box: these states have none, so a dark box of its size.
        auto pictureIn = [](ImGuiWindow* w, ImRect& at) {
            const ImVector<ImDrawVert>& v = w->DrawList->VtxBuffer;
            for (int i = 0; i + 2 < v.Size; ++i) {
                at = ImRect(v[i].pos, v[i + 2].pos);
                if (v[i].col == IM_COL32(0, 0, 0, 96) && v[i + 2].col == v[i].col &&
                    fabsf(at.GetWidth() - 64 * skin::unit()) < 1 && fabsf(at.GetHeight() - 48 * skin::unit()) < 1) return true;
            }
            return false;
        };
        struct Look {
            int width, height, font;
        };
        const Look looks[] = {{1280, 800, 100}, {960, 720, 150}, {640, 480, 100}, {640, 480, 150}};
        int scrolled = 0; // boxes that opened below their top
        for (int i = 0; i < l10nLanguageCount(); ++i) {
            l10nSetLanguage(i);
            for (int n = 0; n < 2; ++n) page.draw(); // (the language's letters)
            const std::string in = std::string(l10nLanguageCode(i)) + ": ";
            const char *widest = nullptr, *shortest = nullptr;
            size_t bytes = 0, line = 0;
            bool whole = true;
            for (int n = 0; const char* area = placeAreaListed(n); ++n) {
                if (widest == nullptr || drawnWidth(tr(area)) > drawnWidth(tr(widest))) widest = area;
                if (shortest == nullptr || drawnWidth(tr(area)) < drawnWidth(tr(shortest))) shortest = area;
                // The note of a slot that loads, with the last slot's number; the buffer is describe's.
                char place[128], want[512], english[512];
                uiPlaceOfState(1, roomOf(area), "Field 1", "Field 1", place, sizeof place);
                bytes = std::max(bytes, strlen(tr(area)));
                snprintf(want, sizeof want, tr("Slot %d: %s\n%s"), STATE_SLOTS, tr(area), date);
                line = std::max(line, (size_t)snprintf(english, sizeof english, "Slot %d: %s: %s", STATE_SLOTS, tr(area), date));
                presentNotice("Slot %d: %s\n%s", STATE_SLOTS, place, date);
                PresentNotice note{};
                const bool same = strcmp(place, tr(area)) == 0 && presentNoticeGet(&note) &&
                                  std::string(note.text) + "\n" + note.why == want;
                if (!same) printf("  %s%s: the note says \"%s\", \"%s\"\n", in.c_str(), area, note.text, note.why);
                whole &= same;
            }
            expect(whole, (in + "the corner note has every area's name whole").c_str());
            expect(bytes < 128 && line < sizeof(Notice::line), (in + "the longest name fits the note's buffers").c_str());
            printf("  %swidest name \"%s\"; longest %zu bytes of 127, its note's log line %zu of %zu\n", in.c_str(), tr(widest),
                   bytes, line, sizeof(Notice::line) - 1);

            // By size: the grid's cell and the box's picture with the shortest name.
            std::map<int, std::array<ImRect, 2>> places;
            for (const auto& [area, loads] : {std::pair(shortest, true), std::pair(widest, true), std::pair(shortest, false),
                                              std::pair(widest, false)}) {
                page.close();
                expect(writeState(stateFile(3), 3, here, engineThis(), cdBootDiscNumber(), roomOf(area), loads),
                       "write slot 3's state");
                page.reopen();
                XgStateInfo info{};
                expect(stateSlotInfo(3, &info) && (info.usable != 0) == loads, "slot 3's state loads, or does not, as wanted");
                stateInfoFree(&info);
                // The same through describe() itself: a slot that cannot be loaded says why under the place.
                stateNoteSlot();
                char want[256], when[32];
                stateDateText(info.savedAt, when, sizeof when);
                if (loads) snprintf(want, sizeof want, tr("Slot %d: %s\n%s"), 3, tr(area), when);
                else snprintf(want, sizeof want, tr(NC_("save state", "Slot %d: %s")), 3, tr(area));
                PresentNotice note{};
                expect(presentNoticeGet(&note) && note.text + (loads ? std::string("\n") + note.why : "") == want,
                       (in + "slot 3's note has its place").c_str());
                for (int at = 0; at < (int)IM_COUNTOF(looks); ++at) {
                    const Look& look = looks[at];
                    settingsSetInt("menu_font_scale", look.font);
                    SDL_SetWindowSize(page.window, look.width, look.height);
                    for (int n = 0; n < 3; ++n) page.draw();
                    const std::string on = in + std::to_string(look.width) + "x" + std::to_string(look.height) + " " +
                                           std::to_string(look.font) + "%, " + area + (loads ? ": " : " (cannot load): ");
                    auto okay = [&](const char* what, const std::string& wrong) {
                        if (!wrong.empty()) printf("  %s%s: %s\n", on.c_str(), what, wrong.c_str());
                        return wrong.empty();
                    };
                    const std::string help = searchTestHelpBoxText();
                    const std::string words = help.substr(0, help.find(std::string("\n") + tr(intro)));
                    bool right = words.size() < help.size() && packed(words).find(packed(tr(area))) != std::string::npos;
                    right &= packed(page.text()).find(packed(words)) != std::string::npos;
                    ImGuiWindow* description = described();
                    right &= okay("the description", wordsMisplaced(description, nullptr));
                    const float room = description != nullptr ? description->Size.x : 0;
                    const ImRect cell = GImGui->NavWindow->NavRectRel[ImGuiNavLayer_Main]; // slot 3's, however far the pane scrolled
                    right &= okay("the grid", cell.Min.x >= 0 && cell.Max.x <= GImGui->NavWindow->Size.x ? "" : "a slot leaves the pane");
                    expect(right, (on + "the description has the slot's words whole and inside it").c_str());

                    page.openBox();
                    for (int n = 0; n < 2; ++n) page.draw();
                    ImGuiWindow* box = GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
                    right = packed(page.text()).find(packed(words)) != std::string::npos;
                    // (As it opens: with large text the box can be higher than the screen, and is at its buttons then.)
                    scrolled += box != nullptr && box->Scroll.y > 0;
                    ImRect picture;
                    const bool pictured = box != nullptr && pictureIn(box, picture);
                    right &= okay("the slot's box", wordsMisplaced(box, pictured ? &picture : nullptr));
                    right &= okay("the slot's box", !pictured                          ? "no picture"
                                                    : !box->InnerRect.Contains(picture) ? "the picture leaves it"
                                                                                        : "");
                    if (area == shortest) places[at] = {cell, picture};
                    const float moved = fabsf(picture.Min.x - places[at][1].Min.x);
                    right &= okay("the slot's box", moved < 1 ? "" : "the picture is pushed aside");
                    right &= okay("the grid", cell.Min.x == places[at][0].Min.x && cell.Min.y == places[at][0].Min.y ? "" : "a slot is pushed aside");
                    expect(right, (on + "the slot's box has its words whole, beside its picture").c_str());
                    if (box != nullptr) {
                        printf("  %sthe name is %.0f pixels wide, the description %.0f, the box beside the picture %.0f; the box "
                               "is %.0f high, %.0f more to scroll, a line %.0f\n", on.c_str(), drawnWidth(tr(area)), room,
                               box->WorkRect.Max.x - picture.Max.x - 8 * skin::unit(), box->Size.y, box->ScrollMax.y,
                               ImGui::GetTextLineHeightWithSpacing());
                    }
                    page.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
                    page.draw();
                }
            }
        }
        expect(scrolled > 0, "some of the boxes were higher than the screen");
        l10nSetLanguage(language);
        skin::setUnit(previousUnit);
    });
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
        const opt::Entry longest{DISPLAY, "", "", "Textures and art", opt::findSpec("texture_style_3d")->label, "", "", ""};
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
                settingsSet("menu_mode", "simple");
                list.open();
                pane(listEntries, "in a game (Simple)");
                settingsSet("menu_mode", "advanced");
                list.open();
                pane(listEntries, "in a game (Advanced)");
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
        expect(SectionList::entry() == 0 && list.draw() == SAVES, "F1 starts on Saves");
        const unsigned saved = settingsRevision();
        opt::previewed.assign(1, {});
        opt::previewed[0].name = "none read";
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
        expect(opt::previewed.size() == 1 && opt::previewed[0].name == "none read",
               "Showing descriptions reads no page of settings");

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
        list.key(SDL_SCANCODE_LEFT, SDLK_LEFT);
        list.key(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        expect(SectionList::entry() == 1, "Left and Right stay on the list");
        const char* const display = "Picture, shaders, HDR, redrawn art, movies and HD-2D effects.";
        expect(list.says(tr(display)), "the help box says what Display is for");
        list.help();
        expect(SectionList::page().rfind("Display|" + std::string(display), 0) == 0, "H opens that as a full page");
        list.escape();
        list.draw();
        expect(SectionList::page().empty() && SectionList::entry() == 1, "Escape closes it, the cursor on Display");
        clickAt(window, SectionList::drawn().boxes.back().at.GetCenter(), [&] { list.draw(); });
        expect(!SectionList::page().empty(), "a click on the help box opens it too");
        list.escape();
        list.down();
        expect(SectionList::page().empty() && SectionList::entry() == 2, "Down goes on from Display after it");
        list.up();
        const ImRect description = SectionList::drawn().boxes.front().at;
        clickAt(window, ImVec2(description.GetCenter().x, description.Min.y / 2), [&] { list.draw(); });
        list.down();
        expect(GImGui->OpenPopupStack.empty() && SectionList::entry() == 2, "a click above the description does nothing");
        list.up();

        list.confirm();
        list.draw();
        expect(list.draw() == DISPLAY && GImGui->NavWindow && GImGui->NavWindow != SectionList::screen(), "Enter opens Display's page");
        list.escape();
        expect(SectionList::entry() == 1, "Escape comes back to the list");
        const char* const commands[] = {"Back to the game.", "Start the game again from the beginning. Asks first.",
                                        "Leave the game. Asks first."};
        for (int i = 0; i < 2; ++i) list.up(); // to Quit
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
                const SectionPreview plain = list.preview(section);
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
        const SectionList list{page};
        auto shows = [&](int section, const std::string& wanted) {
            const SectionPreview shown = list.preview(section);
            std::string all = std::to_string(shown.changed);
            for (const PreviewLine& line : shown.lines) all += "|" + line.name + "=" + line.value + (line.changed ? "*" : "");
            if (all != wanted) printf("  %s\n", all.c_str());
            return all == wanted;
        };
        auto readSaves = [&] {
            list.open();
            list.help();
            for (int i = 0; i < STATE_SLOTS; ++i) list.draw(); // (a slot a frame at the slowest)
        };
        const std::string cards = "|Slot 1=No card in this slot|Slot 2=No card in this slot";
        // The newest state in slot 1, none in slot 3.
        std::error_code error;
        std::filesystem::copy_file(stateFile(3), stateFile(1), std::filesystem::copy_options::overwrite_existing, error);
        SDL_RemovePath(stateFile(3).c_str());
        readSaves();
        expect(!error && shows(SAVES, "0|Slot 1=Made-up state 3|Slot 2=Made-up state 2" + cards),
               "Saves help lists the filled slots, the newest first, and both memory cards");
        for (int slot = 1; slot <= 2; ++slot) SDL_RemovePath(stateFile(slot).c_str());
        readSaves();
        std::string empty = "0";
        for (int slot = 1; slot <= STATE_SLOTS; ++slot) empty += "|Slot " + std::to_string(slot) + "=Empty";
        expect(shows(SAVES, empty + cards), "Saves help with no state lists all empty slots and both memory cards");
        list.escape();

        // The mock-up's settings.
        list.down();
        const int before = list.preview(SEARCH).changed; // (the checks' own settings)
        opt::findSpec("aspect")->setText("16:9");
        opt::findSpec("upscale")->set(0, 5);
        list.draw();
        const std::string others = "|Textures and art=Original|Pre-shader look=Defaults|Shaders=Off|Movies=Same as the filter"
                                   "|TV colour=Off|Performance=Defaults|Effects=Off|Depth of field=Off"
                                   "|Lighting and shadows=Off|Atmosphere and colour=Off";
        expect(shows(DISPLAY, "2|Picture=16:9 wide*|HDR=Off|Quality=5x*" + others),
               "Display with its shape and sharpness changed");
        const std::string all = std::to_string(before + 2), active = opt::activePreset() ? opt::activePreset() : "Custom";
        expect(shows(SEARCH, all) && shows(PRESETS, all + "|Active=" + active),
               "Search and Presets count the whole menu's");
        const opt::Spec* screen = opt::findSpec("second_screen");
        screen->set(0, SECOND_SCREEN_FULLSCREEN);
        list.draw();
        expect(screen->words() == "Fills the other display" &&
                   shows(DISPLAY, "3|Picture=16:9 wide*|HDR=Off|Quality=5x*" + others),
               "Second screen shows the saved choice even without another display");
        settingsSet("second_screen", "off"); // as when the player closes the window
        list.draw();
        expect(screen->words() == "Off" && shows(DISPLAY, "2|Picture=16:9 wide*|HDR=Off|Quality=5x*" + others),
               "Closing the second window updates the row and category at once");
        opt::findSpec("scene_msaa")->set(0, 1);
        opt::findSpec("texture_anisotropy")->set(0, 1);
        list.draw();
        expect(shows(DISPLAY, "4|Picture=16:9 wide*|HDR=Off|Quality=5x*" + others),
               "the main setting's value stands before the others'");
        restoreSetting(*opt::findSpec("upscale"));
        list.draw();
        expect(shows(DISPLAY, "3|Picture=16:9 wide*|HDR=Off|Quality=2 changed*" + others),
               "the others are counted once it is at its default");
        for (const char* key : {"aspect", "scene_msaa", "texture_anisotropy"}) restoreSetting(*opt::findSpec(key));
        list.draw();
        expect(list.preview(DISPLAY).changed == 0 && shows(EXTRAS, "0"), "nothing is counted once each is");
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
        expect(menuPreview() && shown.boxes.size() == 1, "the pane shows until Preview pane is Off");
        if (shown.boxes.size() != 1) return;
        const float left = shown.boxes[0].at.Min.x, bottom = shown.boxes[0].at.Max.y;
        const int before = list.preview(SYSTEM).changed; // (Remember menu position, which this check sets)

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
        expect(opens(1, "Display|Picture, shaders, HDR, redrawn art, movies and HD-2D effects.|\n|Picture=") &&
                   opens(listEntries - 1, "Quit|Leave the game. Asks first."),
               "Off: H opens the full page of a section, with its categories, and of a command");

        list.open();
        for (int i = 0; i < 2 * STATE_SLOTS; ++i) list.draw();
        SDL_RemovePath(stateFile(1).c_str());
        settingsSetInt("menu_preview", 1);
        for (int i = 0; i < STATE_SLOTS; ++i) list.draw();
        SDL_RemovePath(stateFile(2).c_str());
        list.help();
        for (int i = 0; i < STATE_SLOTS; ++i) list.draw();
        const std::string saved = SectionList::page();
        expect(saved.find("Made-up state 3") != std::string::npos && saved.find("Made-up state 1") == std::string::npos &&
                   saved.find("Made-up state 2") == std::string::npos,
               "Neither pane setting reads save slots before full help opens");
        SDL_RemovePath(stateFile(3).c_str());
        for (int i = 0; i < 40; ++i) list.draw();
        expect(SectionList::page() == saved, "Full help reads the save slots once");
        list.escape();
        settingsSetInt("menu_preview", 0);
        choose(true);
        expect(menuPreview() && SectionList::entry() == system && SectionList::drawn().boxes.size() == 1,
               "On: the pane is there when the list is back");

        bool named = false;
        for (const opt::Preset& preset : opt::presets()) {
            for (const auto& value : preset.values) named |= strcmp(value.key, "menu_preview") == 0;
        }
        expect(!named && pane.mine && pane.resetAll, "no built-in preset sets it; My setup keeps it and Reset all resets it");
    });
}

// One letter per entry in the open list: p purple, w white, m both.
std::string popupColors() {
    std::string entries;
    if (GImGui->OpenPopupStack.empty()) return entries;
    for (const auto& line : Drawn::lines(Drawn(*GImGui->OpenPopupStack.back().Window->DrawList).letters)) {
        const size_t purple = std::count_if(line.begin(), line.end(), [](const auto& letter) { return letter.purple; });
        entries += purple == 0 ? 'w' : purple == line.size() ? 'p' : 'm';
    }
    return entries;
}

#ifdef XG_UI_SEARCH_SHADER_PROBE
// The last built-in's three variants and two saved presets fit together at the bottom of Recommended.
void checkRecommendedHighlight(const std::string& folder) {
    using namespace menu;
    const KeepSettings keep{"present_shader_dir", "present_shader", "present_shader_params", "present_shader_preset_params",
                            "present_shader_native", "present_shader_user_selection", "present_shader_user_preset_0",
                            "present_shader_user_preset_1"};
    const std::string builtin = folder + "/newpixie-crt.slangp", saved = folder + "/own.slangp";
    expect(SDL_SaveFile(builtin.c_str(), "", 0) && SDL_SaveFile(saved.c_str(), "", 0), "create Recommended choices");
    const int available = compilerAvailable;
    const auto page = opt::pg;
    const char* path = shaderChainPath();
    shaderChainEdit(0);
    const int previousChain = path != shaderChainPath();
    const std::string previousPath = shaderChainPath();
    settingsSet("present_shader_dir", folder.c_str());
    settingsShaderPresetSelect(nullptr);
    settingsSet("present_shader_user_preset_0", ("1\tOwn##A\t" + builtin + "\t\t0").c_str());
    settingsSet("present_shader_user_preset_1", ("1\tOwn##B\t" + saved + "\t\t0").c_str());
    compilerAvailable = 1;
    loadedPreset = builtin.c_str(); // One pass for this path only. Picking another still changes the real setting.
    withMenuGamepad("Recommended fixture", [&](SDL_Window* window, SDL_Joystick* joystick) {
        SDL_Gamepad* pad = SDL_OpenGamepad(SDL_GetJoystickID(joystick));
        expect(pad != nullptr, "open the virtual gamepad for Recommended");
        if (!pad) return;
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, &pad, 1);
        ComboProbe combo{"##shader_recommended"};
        auto draw = [&] {
            combo.items.clear();
            comboProbe = &combo;
            drawSliderPage([] {
                opt::beginPage("shader-test", DISPLAY);
                shaderPresetRows();
                opt::endPage();
            });
            comboProbe = nullptr;
        };
        auto key = [&](SDL_Scancode code, SDL_Keycode symbol) {
            for (bool down : {true, false}) {
                pushKey(window, code, symbol, down);
                draw();
            }
        };
        drawSliderPage([] {
            HelpPage help{};
            opt::readHelp(drawSection, {DISPLAY, "", "Shaders", "Recommended", "", ""}, false, help);
            std::string choices;
            for (const auto& row : opt::readRows) {
                for (const auto& name : row.control.choices) choices += name;
            }
            expect(choices.find("NewPixie") != std::string::npos && choices.find("Own##") == std::string::npos,
                   "reading Recommended collects built-ins without adding saved names");
        });
        auto check = [&](float y, const char* name, const char* action) {
            draw();
            draw();
            bool onRow = combo.open && !GImGui->OpenPopupStack.empty();
            size_t purple = 0;
            if (onRow) {
                const Drawn drawn(*GImGui->OpenPopupStack.back().Window->DrawList);
                for (const auto& letter : drawn.letters) {
                    if (!letter.purple) continue;
                    ++purple;
                    onRow &= !letter.cut && fabsf(letter.at.GetCenter().y - y) < ImGui::GetTextLineHeight() / 2;
                }
            }
            if (!onRow || purple != strlen(name))
                printf("  colors %s, %zu purple letters (wanted '%s')\n", popupColors().c_str(), purple, name);
            expect(onRow && purple == strlen(name), action);
        };
        enum Action { Pick, PickFromDelete, EnterDelete, PadDelete, HoverDelete };
        for (Action action : {Pick, PickFromDelete, EnterDelete, PadDelete, HoverDelete}) {
            const bool pickSaved = action == Pick || action == PickFromDelete;
            shaderChainEdit(0);
            shaderChainSetPath(builtin.c_str());
            draw();
            draw();
            clickAt(window, combo.center, draw);
            draw();
            expect(combo.open && combo.preview == "NewPixie (Sharp)" && combo.items.size() >= 3 &&
                       !GImGui->NavCursorVisible, "open Recommended by mouse with Sharp in use");
            if (!combo.open || combo.items.size() < 3 || GImGui->OpenPopupStack.empty()) break;
            ImGuiWindow* list = GImGui->OpenPopupStack.back().Window;
            ImGui::SetScrollY(list, list->ScrollMax.y);
            draw();
            const float sharp = combo.items[combo.items.size() - 3].second.y;
            const float pitch = ImGui::GetTextLineHeightWithSpacing();
            const ImVec2 a(list->WorkRect.Max.x - 2, sharp + 3 * pitch), b(a.x, sharp + 4 * pitch);
            const ImVec2 button(list->WorkRect.Min.x + 5, a.y);
            check(sharp, "Sharp", "Recommended opens with only Sharp purple");
            if (action == Pick) {
                compilerAvailable = 0;
                clickAt(window, b, draw);
                expect(combo.open && builtin == shaderChainPath(), "clicking a disabled saved preset does nothing");
                compilerAvailable = 1;
                pushMouseMotion(window, button);
                check(0, "", "hovering Delete leaves no built-in purple");
            }
            pushMouseMotion(window, a);
            check(a.y, "Own##A", "hovering the far edge beside Delete highlights only the whole saved name");
            key(SDL_SCANCODE_DOWN, SDLK_DOWN);
            check(sharp + pitch, "Standard", "Down with the pointer parked highlights only Standard");
            if (action == HoverDelete) {
                pushMouseMotion(window, button);
                check(0, "", "moving onto Delete clears the highlight on Standard");
            } else if (action != Pick) {
                key(SDL_SCANCODE_DOWN, SDLK_DOWN);
                key(SDL_SCANCODE_DOWN, SDLK_DOWN);
                check(a.y, "Own##A", "navigation reaches the first saved preset");
                key(SDL_SCANCODE_LEFT, SDLK_LEFT);
                check(0, "", "navigation to Delete leaves no entry purple");
            }
            if (pickSaved) {
                pushMouseMotion(window, b);
                check(b.y, "Own##B", "moving back highlights only Own##B including its suffix");
            }
            if (action == PadDelete) {
                for (bool down : {true, false}) {
                    expect(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, down), "confirm Delete");
                    SDL_UpdateJoysticks();
                    draw();
                }
            } else {
                key(SDL_SCANCODE_RETURN, SDLK_RETURN);
            }
            if (pickSaved) {
                expect(GImGui->OpenPopupStack.empty() && saved == shaderChainPath(),
                       "Enter chooses Own##B without pressing Delete");
            } else if (action == HoverDelete) {
                expect(GImGui->OpenPopupStack.empty() && builtin == shaderChainPath() && shaderChainNative(),
                       "Enter on Standard never presses the hovered Delete button");
            } else {
                expect(modalOpen("##delete-slang-preset") && builtin == shaderChainPath(),
                       action == PadDelete ? "gamepad confirm on Delete asks before deleting and picks no preset"
                                           : "Enter on Delete asks before deleting and picks no preset");
            }
            if (ImGuiWindow* modal = ImGui::GetTopMostPopupModal()) {
                ImGui::ActivateItemByID(modal->GetID("Cancel"));
                draw();
                expect(GImGui->OpenPopupStack.empty(), "cancel the Delete question");
            }
        }
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
        SDL_CloseGamepad(pad);
    });
    loadedPreset = nullptr;
    compilerAvailable = available;
    shaderChainEdit(0);
    shaderChainSetPath(previousPath.c_str());
    shaderChainEdit(previousChain);
    opt::opened(false);
    opt::pg = page;
    expect(SDL_RemovePath(builtin.c_str()) && SDL_RemovePath(saved.c_str()), "remove Recommended choices");
}

// F1 > Display > Shaders, the cursor on Recommended.
struct ShadersPage {
    SDL_Window* window;

    int draw() const { return menu::searchTestToggleFrame(window); }
    void tap(SDL_Scancode scancode, SDL_Keycode key, SDL_Keymod mod = SDL_KMOD_NONE) const {
        for (bool down : {true, false}) {
            pushKey(window, scancode, key, down, mod);
            draw();
        }
    }
    void confirm() const {
        tap(SDL_SCANCODE_RETURN, SDLK_RETURN);
        draw();
    }
    bool shown() const { return draw() == menu::DISPLAY && menu::opt::inCategory(menu::DISPLAY); }
    void showRow(const char* label) const {
        using namespace menu;
        opt::jump = {}; // as Enter on the row in Search
        opt::jump.pending = true;
        opt::jump.section = DISPLAY;
        opt::jump.group = "Shaders";
        opt::jump.label = label;
        for (int i = 0; i < 3; ++i) draw();
        expect(!opt::jump.scroll && shown(), (std::string("show Display > Shaders at ") + label).c_str());
    }
    void open() const {
        menu::resetSearchTestMenu();
        tap(SDL_SCANCODE_F1, SDLK_F1);
        menu::showSetupSection(menu::DISPLAY);
        draw();
        showRow("Recommended");
    }
    void close() const {
        tap(SDL_SCANCODE_F1, SDLK_F1);
        expect(draw() == -1, "F1 closes the menu over Shaders");
    }
    void reopen() const {
        tap(SDL_SCANCODE_F1, SDLK_F1);
        const bool page = menu::menuReopen();
        expect(page ? shown() : draw() == menu::SAVES,
               page ? "F1 opens the menu at Shaders again" : "F1 opens the menu on the commands again");
    }
    // Open Recommended's list and press what `label` names on the line of saved entry `entry`.
    void pressSaved(int entry, const std::string& label) const {
        confirm();
        draw();
        expect(!GImGui->OpenPopupStack.empty(), "confirm opens the Recommended list");
        if (GImGui->OpenPopupStack.empty()) return;
        const ImGuiID saved = GImGui->OpenPopupStack.back().Window->GetID("saved");
        ImGui::ActivateItemByID(ImHashStr(label.c_str(), 0, ImHashData(&entry, sizeof entry, saved)));
        draw();
        draw();
    }
    // The Delete button of the first saved entry in Recommended's list.
    void askDelete() const {
        pressSaved(0, tr("Delete"));
        expect(modalOpen("##delete-slang-preset"), "Delete asks about the saved entry");
    }
    void chooseSaved(int entry, const char* name) const {
        pressSaved(entry, std::string("##") + name);
        expect(GImGui->OpenPopupStack.empty(), (std::string("choosing ") + name + " closes the Recommended list").c_str());
    }
    void nameNew() const {
        tap(SDL_SCANCODE_DOWN, SDLK_DOWN);
        confirm();
        expect(modalOpen("##save-slang-preset"), "Save slang preset asks for a name");
    }
};

// What changed in the shader folder while the menu was closed is seen when it opens again, and its boxes are over.
void checkShadersReopen() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "present_shader_dir", "present_shader", "present_shader_params",
                            "present_shader_preset_params", "present_shader_native", "present_shader_user_selection",
                            "present_shader_user_preset_0", "present_shader_user_preset_1", "present_shader_next_key"};
    const std::string folder = "build/ui-search-shaders-" + uniqueScratchSuffix();
    const std::string first = folder + "/first.slangp", second = folder + "/second.slangp";
    const std::string own = "1\tOwn\t" + first + "\t\t0";
    std::error_code error;
    expect(std::filesystem::create_directories(folder + "/more", error) && SDL_SaveFile(first.c_str(), "", 0),
           "create a shader folder of one preset");
    const int available = compilerAvailable;
    const char* path = shaderChainPath();
    shaderChainEdit(0);
    const int previousChain = path != shaderChainPath();
    const std::string previousPath = shaderChainPath();
    const auto setting = [](const char* key) {
        const char* value = settingsGet(key);
        return std::string(value ? value : "(unset)");
    };
    const auto next = [] { return shaderPresetHotkey(SDL_SCANCODE_F5, SDL_KMOD_LSHIFT) == 1; };
    settingsSet("menu_mode", "full");
    settingsSet("present_shader_dir", folder.c_str());
    settingsUnset("present_shader_next_key");
    settingsUnset("present_shader_user_preset_1");
    compilerAvailable = 1;
    loadedPreset = first.c_str(); // As if it had loaded, so that it can be saved.

    const auto withPage = [&](int reopen, auto check) {
        withMenuWindow([&](SDL_Window* window) {
            settingsSetInt("menu_reopen", reopen);
            settingsShaderPresetSelect(nullptr);
            settingsSet("present_shader_user_preset_0", own.c_str());
            shaderChainEdit(0);
            shaderChainSetPath(first.c_str());
            const ShadersPage page{window};
            page.open();
            check(page);
            if (ImGui::GetTopMostPopupModal()) page.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            opt::jump = {};
            opt::opened(false);
            resetSearchTestMenu();
        });
    };

    withPage(1, [&](const ShadersPage& page) {
        expect(next() && setting("present_shader") == first, "Shift+F5 stays on the folder's one preset");
        page.close();
        expect(SDL_SaveFile(second.c_str(), "", 0), "write a second preset with the menu closed");
        page.reopen();
        expect(next() && setting("present_shader") == second,
               "menu_reopen=1: Shift+F5 goes to the new preset after a reopen");
    });

    for (int reopen : {1, 0}) {
        const std::string when = reopen ? "menu_reopen=1: " : "menu_reopen=0: ";
        for (const char* box : {"##delete-slang-preset", "##save-slang-preset"}) {
            withPage(reopen, [&](const ShadersPage& page) {
                if (strcmp(box, "##delete-slang-preset") == 0) page.askDelete();
                else page.nameNew();
                page.close();
                page.reopen();
                expect(!modalOpen(box), (when + box + " is not open after a reopen").c_str());
                pushKey(page.window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, true, SDL_KMOD_LCTRL);
                page.tap(SDL_SCANCODE_F, SDLK_F, SDL_KMOD_LCTRL);
                pushKey(page.window, SDL_SCANCODE_LCTRL, SDLK_LCTRL, false);
                expect(page.draw() == SEARCH, (when + "Ctrl+F selects Search after " + box).c_str());
                expect(setting("present_shader_user_preset_0") == own &&
                           setting("present_shader_user_preset_1") == "(unset)" && setting("present_shader") == first,
                       (when + "the saved entry and the preset in use are as they were after " + box).c_str());
            });
        }
    }

    // The Subfolder row, set to a subfolder that does not hold the preset in use.
    expect(SDL_SaveFile((folder + "/more/third.slangp").c_str(), "", 0), "write a preset in a subfolder");
    withPage(1, [&](const ShadersPage& page) {
        ComboProbe subfolder{"##shader_group"};
        comboProbe = &subfolder;
        page.showRow("Subfolder");
        expect(subfolder.preview == "/", "Subfolder starts at the folder of the preset in use");
        page.confirm();
        page.tap(SDL_SCANCODE_DOWN, SDLK_DOWN);
        page.confirm();
        expect(subfolder.preview == "more" && setting("present_shader") == first, "choose the other subfolder");
        page.close();
        subfolder.preview.clear();
        page.reopen();
        expect(subfolder.preview == "more" && setting("present_shader") == first,
               "menu_reopen=1: Subfolder keeps its choice after a reopen");
        comboProbe = nullptr;
    });

    loadedPreset = nullptr;
    compilerAvailable = available;
    shaderChainEdit(0);
    shaderChainSetPath(previousPath.c_str());
    shaderChainEdit(previousChain);
    std::filesystem::remove_all(folder, error);
    expect(!error && !std::filesystem::exists(folder), "remove the shader folder");
}

// Escape and the gamepad's cancel button in the Delete and Save boxes of the saved entries: the box closes, the page
// behind it stays, and nothing is deleted or saved.
void checkSlangPresetCancel() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "present_shader_dir", "present_shader", "present_shader_params",
                            "present_shader_preset_params", "present_shader_native", "present_shader_user_selection",
                            "present_shader_user_preset_0", "present_shader_user_preset_1"};
    const std::string folder = "build/ui-search-shaders-" + uniqueScratchSuffix();
    const std::string first = folder + "/first.slangp", own = "1\tOwn\t" + first + "\t\t0";
    std::error_code error;
    expect(std::filesystem::create_directories(folder, error) && SDL_SaveFile(first.c_str(), "", 0),
           "create a shader folder for the slang preset boxes");
    const int available = compilerAvailable;
    const char* path = shaderChainPath();
    shaderChainEdit(0);
    const int previousChain = path != shaderChainPath();
    const std::string previousPath = shaderChainPath();
    settingsSet("menu_mode", "full");
    settingsSetInt("menu_reopen", 0);
    settingsSet("present_shader_dir", folder.c_str());
    compilerAvailable = 1;

    withMenuGamepad("Slang preset fixture", [&](SDL_Window* window, SDL_Joystick* joystick) {
        settingsShaderPresetSelect(nullptr);
        settingsSet("present_shader_user_preset_0", own.c_str());
        settingsUnset("present_shader_user_preset_1");
        shaderChainEdit(0);
        shaderChainSetPath(first.c_str());
        const ShadersPage page{window};
        page.open();
        ImGuiWindow* pane = GImGui->NavWindow;
        const auto kept = [&](const std::string& what) {
            const char* title = opt::submenuTitle(DISPLAY);
            expect(page.shown() && title && strcmp(title, tr("Shaders")) == 0, (what + " keeps the Shaders page").c_str());
            const char* entry = settingsGet("present_shader_user_preset_0");
            expect(entry && own == entry && !settingsGet("present_shader_user_preset_1"),
                   (what + " keeps the saved entry and adds none").c_str());
        };
        const auto pressCancel = [&](const char* box) {
            if (ImGuiWindow* modal = ImGui::GetTopMostPopupModal()) ImGui::ActivateItemByID(modal->GetID(tr("Cancel")));
            page.draw();
            page.draw();
            expect(!modalOpen(box), (std::string("Cancel closes ") + box).c_str());
        };
        const auto tapEscape = [&](const char* box) {
            const std::string what = std::string("Escape tapped in ") + box;
            page.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            expect(!modalOpen(box), (what + " closes it").c_str());
            kept(what);
            if (modalOpen(box)) pressCancel(box);
        };

        const char* box = "##delete-slang-preset";
        page.askDelete();
        tapEscape(box);
        page.askDelete();
        checkDialogCancel({window, {}}, joystick, pane, DISPLAY, box, kept, [&] {
            if (!modalOpen(box)) page.askDelete();
        });
        pressCancel(box);

        // Save needs a loaded preset: as if it had loaded.
        loadedPreset = first.c_str();
        box = "##save-slang-preset";
        page.showRow("Recommended");
        page.nameNew();
        ImGui::GetIO().AddInputCharactersUTF8("Typed");
        page.draw();
        page.draw();
        const ImGuiInputTextState& field = GImGui->InputTextState;
        expect(ImGui::GetIO().WantTextInput && field.ID != 0 && field.ID == ImGui::GetActiveID() &&
                   strcmp(field.TextA.Data, "Typed") == 0,
               "the Save box's name field has the keys and a name that could be saved");
        tapEscape(box);
        page.confirm(); // (the cursor is back on Save slang preset)
        checkDialogCancel({window, {}}, joystick, pane, DISPLAY, box, kept);
        pressCancel(box);
        loadedPreset = nullptr;

        opt::jump = {};
        opt::opened(false);
        resetSearchTestMenu();
    });

    compilerAvailable = available;
    shaderChainEdit(0);
    shaderChainSetPath(previousPath.c_str());
    shaderChainEdit(previousChain);
    std::filesystem::remove_all(folder, error);
    expect(!error && !std::filesystem::exists(folder), "remove the shader folder of the slang preset boxes");
}

// The red line under Recommended: a saved entry was chosen whose file is not in the shader folder. It goes when
// that entry leaves the list, when its file is in the folder and when another preset is chosen.
void checkSavedFileMissing() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "present_shader_dir", "present_shader", "present_shader_params",
                            "present_shader_preset_params", "present_shader_native", "present_shader_user_selection",
                            "present_shader_user_preset_0", "present_shader_user_preset_1"};
    const std::string root = "build/ui-search-shaders-" + uniqueScratchSuffix();
    const std::string folder = root + "/first", other = root + "/second";
    const std::string kept = folder + "/kept.slangp", lost = folder + "/lost.slangp", elsewhere = other + "/lost.slangp";
    std::error_code error;
    expect(std::filesystem::create_directories(folder, error) && std::filesystem::create_directories(other, error) &&
               SDL_SaveFile(kept.c_str(), "", 0) && SDL_SaveFile(elsewhere.c_str(), "", 0),
           "create two shader folders, a saved entry's file in each");
    const int available = compilerAvailable;
    const char* path = shaderChainPath();
    shaderChainEdit(0);
    const int previousChain = path != shaderChainPath();
    const std::string previousPath = shaderChainPath();
    settingsSet("menu_mode", "full");
    settingsSetInt("menu_reopen", 0);
    compilerAvailable = 1;

    // Two entries, so that the row stays when one is taken out.
    const auto entry = [](const char* name, const std::string& file) {
        return std::string("1\t") + name + "\t" + file + "\t\t0";
    };
    const auto withPage = [&](const std::string& lostFile, auto check) {
        settingsSet("present_shader_dir", folder.c_str());
        settingsShaderPresetSelect(nullptr);
        settingsSet("present_shader_user_preset_0", entry("Kept", kept).c_str());
        settingsSet("present_shader_user_preset_1", entry("Lost", lostFile).c_str());
        shaderChainEdit(0);
        shaderChainSetPath("");
        withMenuWindow([&](SDL_Window* window) {
            const ShadersPage page{window};
            page.open();
            check(page);
            opt::jump = {};
            opt::opened(false);
            resetSearchTestMenu();
        });
    };
    const auto says = [](const ShadersPage& page) {
        page.draw();
        const std::string line = tr("The saved slang preset's file is missing from the shader folder.");
        return packed(menuText(page.window)).find(packed(line)) != std::string::npos;
    };
    const auto chooseLost = [&](const ShadersPage& page) {
        page.chooseSaved(1, "Lost");
        expect(says(page), "choosing a saved entry whose file is not in the shader folder says so");
    };

    withPage(lost, [&](const ShadersPage& page) {
        expect(!says(page), "no missing-file line before a saved entry is chosen");
        chooseLost(page);
        // Taken out as a delete does it: the entries after it move up.
        settingsSet("present_shader_user_preset_0", entry("Lost", lost).c_str());
        settingsUnset("present_shader_user_preset_1");
        expect(says(page), "the missing-file line stays when another entry leaves the list");
    });
    withPage(lost, [&](const ShadersPage& page) {
        chooseLost(page);
        expect(SDL_SaveFile(lost.c_str(), "", 0), "write the missing file");
        expect(!says(page), "the missing-file line goes when the file is back");
        expect(SDL_RemovePath(lost.c_str()), "remove the file again");
    });
    withPage(elsewhere, [&](const ShadersPage& page) {
        chooseLost(page);
        settingsSet("present_shader_dir", other.c_str());
        expect(!says(page), "the missing-file line goes when the shader folder is the one that holds the file");
    });
    withPage(lost, [&](const ShadersPage& page) {
        chooseLost(page);
        settingsUnset("present_shader_user_preset_1");
        expect(!says(page), "the missing-file line goes when its entry leaves the list");
    });
    withPage(lost, [&](const ShadersPage& page) {
        chooseLost(page);
        page.chooseSaved(0, "Kept");
        expect(!says(page), "the missing-file line goes when another entry is chosen");
        shaderChainEdit(0); // (the page's last rows are the movies')
        expect(kept == shaderChainPath(), "the other entry's file is the picture's shader");
    });

    compilerAvailable = available;
    shaderChainEdit(0);
    shaderChainSetPath(previousPath.c_str());
    shaderChainEdit(previousChain);
    std::filesystem::remove_all(root, error);
    expect(!error && !std::filesystem::exists(root), "remove the two folders of saved entries' files");
}

// See the picture: with none of the folder's presets in use, the arrows start in the Subfolder row's subfolder.
void checkShaderLook() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "present_shader_dir", "present_shader", "present_shader_params",
                            "present_shader_preset_params", "present_shader_native", "present_shader_user_selection",
                            "present_shader_next_key", "present_shader_prev_key"};
    const std::string root = "build/ui-search-shaders-" + uniqueScratchSuffix();
    const std::string folder = root + "/first", other = root + "/second";
    const std::string crt = folder + "/crt", lcd = folder + "/lcd", ntsc = folder + "/ntsc", film = other + "/film";
    std::error_code error;
    bool created = true;
    for (const std::string& subfolder : {crt, lcd, ntsc, film, other + "/tv"}) {
        created = created && std::filesystem::create_directories(subfolder, error);
        for (const char* name : {"/a.slangp", "/b.slangp"})
            created = created && SDL_SaveFile((subfolder + name).c_str(), "", 0);
    }
    expect(created, "create two shader folders with subfolders");
    const int available = compilerAvailable;
    const char* path = shaderChainPath();
    shaderChainEdit(0);
    const int previousChain = path != shaderChainPath();
    const std::string previousPath = shaderChainPath();
    const auto use = [](const std::string& preset) {
        shaderChainEdit(0);
        shaderChainSetPath(preset.c_str());
    };
    const auto check = [](const std::string& wanted, const std::string& action) {
        shaderChainEdit(0);
        expect(wanted == shaderChainPath(), (action + " (in use: " + shaderChainPath() + ")").c_str());
    };
    settingsSet("menu_mode", "full");
    settingsSetInt("menu_reopen", 0);
    settingsUnset("present_shader_next_key");
    settingsUnset("present_shader_prev_key");
    settingsShaderPresetSelect(nullptr);
    compilerAvailable = 1;
    const std::string start = crt + "/a.slangp";
    loadedPreset = start.c_str(); // As if it had loaded, so that the page opens at Recommended.

    // The view over the Shaders page, Shader Off and Subfolder at lcd, the middle one of three: picked in its
    // list, or left there by a preset that was in use.
    const auto withLook = [&](bool picked, auto steps) {
        settingsSet("present_shader_dir", folder.c_str());
        use(start);
        withMenuWindow([&](SDL_Window* window) {
            ComboProbe subfolder{"##shader_group"};
            comboProbe = &subfolder;
            const ShadersPage page{window};
            page.open();
            expect(subfolder.preview == "crt", "Subfolder starts at the preset in use before See the picture");
            if (picked) {
                use("");
                page.showRow("Subfolder");
                page.confirm();
                page.tap(SDL_SCANCODE_DOWN, SDLK_DOWN);
                page.confirm();
            } else {
                use(lcd + "/b.slangp");
                page.draw();
                use("");
                page.draw();
            }
            expect(subfolder.preview == "lcd", "Subfolder is at the middle subfolder with Shader Off");
            check("", "no preset is in use before See the picture");
            lookAtPicture();
            page.draw();
            const ImGuiWindow* bar = ImGui::FindWindowByName("##shaderlook");
            expect(bar && bar->Active, "the picture is shown alone");
            steps(page);
            page.tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            expect(bar && !bar->Active && page.shown(), "Esc goes back to Shaders from the picture");
            comboProbe = nullptr;
            opt::jump = {};
            opt::opened(false);
            resetSearchTestMenu();
        });
    };
    const auto right = [](const ShadersPage& page) { page.tap(SDL_SCANCODE_RIGHT, SDLK_RIGHT); };
    const auto left = [](const ShadersPage& page) { page.tap(SDL_SCANCODE_LEFT, SDLK_LEFT); };

    for (bool picked : {true, false}) {
        const std::string when = picked ? "See the picture, Subfolder picked: " : "See the picture, a preset turned Off: ";
        withLook(picked, [&](const ShadersPage& page) {
            right(page);
            check(lcd + "/a.slangp", when + "right gives the subfolder's first preset");
            right(page);
            check(lcd + "/b.slangp", when + "right again gives the next one");
            right(page);
            check(ntsc + "/a.slangp", when + "right goes on into the next subfolder");
        });
        withLook(picked, [&](const ShadersPage& page) {
            left(page);
            check(lcd + "/b.slangp", when + "left gives the subfolder's last preset");
            left(page);
            check(lcd + "/a.slangp", when + "left again gives the previous one");
            left(page);
            check(crt + "/b.slangp", when + "left goes on into the previous subfolder");
        });
    }

    withLook(true, [&](const ShadersPage& page) {
        const auto hotkey = [](SDL_Keymod mod) {
            expect(shaderPresetHotkey(SDL_SCANCODE_F5, mod) == 1, "a preset hotkey is taken over the picture");
        };
        hotkey(SDL_KMOD_LSHIFT);
        check(crt + "/a.slangp", "Shift+F5 starts at the whole folder's first preset");
        use("");
        hotkey(SDL_KMOD_LCTRL);
        check(ntsc + "/b.slangp", "Ctrl+F5 starts at the whole folder's last preset");

        // The hotkey reads a folder set meanwhile: the Subfolder choice is then its first subfolder, not lcd's place.
        settingsSet("present_shader_dir", other.c_str());
        hotkey(SDL_KMOD_LSHIFT);
        check(film + "/a.slangp", "Shift+F5 reads another folder over the picture");
        use("");
        right(page);
        check(film + "/a.slangp", "right gives the first preset of the other folder's first subfolder");
        use("");
        left(page);
        check(film + "/b.slangp", "left gives the last preset of the other folder's first subfolder");
    });

    loadedPreset = nullptr;
    compilerAvailable = available;
    use(previousPath);
    shaderChainEdit(previousChain);
    std::filesystem::remove_all(root, error);
    expect(!error && !std::filesystem::exists(root), "remove the two shader folders");
}

#ifdef XG_UI_SEARCH_JUKEBOX
void checkJukeboxPreview() {
    const KeepSettings keep{"volume"};
    settingsSetInt("volume", 50);
    XgJbEngine player;
    S = new State;
    S->player = &player;
    S->discs.push_back(nullptr); // synthetic files, including the resident banks
    S->keepMenu = true;
    S->volume = 50;
    const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, XG_JB_RATE};
    S->stream = SDL_CreateAudioStream(&spec, &spec);
    expect(S->stream != nullptr, "create an unbound Jukebox stream");
    if (!S->stream) {
        extrasJukeboxEnd();
        return;
    }
    for (int i = 0; i < 3; ++i) {
        Song& song = S->songs.emplace_back();
        song.name = 'A' + i;
        song.at = {0, MUSIC_DIR, 'A' + i};
        song.ids.push_back(musicRows[i + 1].id);
        song.timed = 2;
    }
    constexpr int b = musicRows[2].id, c = musicRows[3].id;
    constexpr float normal = 0.0625f; // both volume controls at 50%, squared
    auto gain = [] { return SDL_GetAudioStreamGain(S->stream); };

    __real_extrasJukeboxPreview(b);
    extrasJukeboxTick();
    expect(player.current == 'B' && SDL_GetAudioStreamQueued(S->stream) > 0, "preview B from silence");
    __real_extrasJukeboxPreview(-1);
    extrasJukeboxTick();
    expect(!player.current && !S->musicRun && S->song == -1 && S->select == -1 &&
               SDL_GetAudioStreamQueued(S->stream) == 0, "cancel without prior music leaves silence and no selection");

    player.plays.clear();
    expect(playSong(0), "start Jukebox song A");
    S->select = 1; // the list cursor can move independently of the playing song
    closed();
    expect(S && player.current == 'A' && gain() == normal, "keep A at normal gain after leaving the Jukebox");
    if (!S) return;
    __real_extrasJukeboxPreview(b);
    expect(player.current == 'B' && gain() == normal * 0.25f, "Battle music previews B quietly over kept A");
    __real_extrasJukeboxPreview(c);
    expect(player.current == 'C' && gain() == normal * 0.25f, "moving to C keeps preview gain");
    __real_extrasJukeboxPreview(-1);
    expect(player.plays == "ABCA" && player.current == 'A' && S->musicRun && S->song == 0 && S->select == 1 &&
               gain() == normal, "cancel restores A at normal gain and the original Jukebox cursor");
    const int stops = player.stops;
    const size_t starts = player.plays.size();
    __real_extrasJukeboxPreview(-1);
    expect(player.stops == stops && player.plays.size() == starts && player.current == 'A' && gain() == normal,
           "another preview stop leaves A running uninterrupted");

    __real_extrasJukeboxPreview(b);
    expect(player.current == 'B', "preview B again before ending the menu");
    const size_t beforeEnd = player.plays.size();
    extrasJukeboxEnd();
    expect(!S && player.destroyed == 1 && player.plays.size() == beforeEnd,
           "ending the menu during a preview releases the player without restarting A");
}
#endif

void checkPracticeStart() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const auto page = opt::pg;
        opt::opened(false);
        PracticeLaunch launch;
        launch.party.m3_count = 2;
        launch.party.m4_members[0] = 5;
        launch.party.m4_members[1] = 3;
        launch.party.m4_members[2] = XG_PARTY_NONE;
        practiceLaunch = &launch;
        ComboProbe picker{"##versuslist"};
        ImGuiLastItemData button;
        std::string text, description;
        auto draw = [&] {
            launch.panels = 0;
            picker.items.clear();
            comboProbe = &picker;
            ImGuiWindow* pane = drawSliderPage([&] {
                if (opt::takeSubmenuEnter()) { // As drawOptions does on entering a battle mode.
                    ImGui::FocusWindow(ImGui::GetCurrentWindow());
                    ImGui::NavInitWindow(ImGui::GetCurrentWindow(), true);
                    ImGui::SetNavCursorVisible(true);
                }
                ImGui::LogToBuffer(0);
                arenaSection(ArenaPart::Versus, [] { ++practiceLaunch->resumes; });
                button = GImGui->LastItemData;
                text = oneLine(GImGui->LogBuffer.c_str());
                ImGui::LogFinish();
            }, &description);
            comboProbe = nullptr;
            arenaFinishMenuFrame(); // Consume the pending menu picture request with the GPU off.
            return pane;
        };
        auto shows = [&](const char* label) { return text.find(tr(label)) != std::string::npos; };
        ImGuiWindow* pane = draw();
        const ImGuiID arena = ImHashStr("arena", 0, pane->GetID(static_cast<int>(ArenaPart::Versus)));
        const ImGuiID rows = ImHashStr("##rows0", 0, arena);
        auto locate = [&](ImGuiID item, const char* label) {
            ImGui::SetNavID(item, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw();
            const ImRect rect = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
            expect(shows(label) && GImGui->NavWindow == pane && GImGui->NavId == item && GImGui->NavIdIsAlive &&
                       pane->InnerClipRect.Contains(rect), (std::string(label) + " has a visible control").c_str());
            return rect.GetCenter();
        };
        auto open = [&](const char* id, const char* label) {
            opt::clearSubmenu(EXTRAS);
            draw();
            const ImGuiID item = ImHashStr((std::string(tr("Open")) + "  >").c_str(), 0, ImHashStr(id, 0, rows));
            clickAt(window, locate(item, label), draw);
            draw();
            const char* title = opt::submenuTitle(EXTRAS);
            expect(title && !strcmp(title, tr(label)), (std::string("click opens ") + label).c_str());
        };
        auto choose = [&](int index) {
            clickAt(window, picker.center, draw);
            draw(); // Let the popup position its rows.
            expect(picker.open && picker.items.size() == IM_COUNTOF(testFormations),
                   "the formation picker lists both test formations");
            if (index < (int)picker.items.size()) clickAt(window, picker.items[index].second, draw);
            draw();
            expect(!picker.open && picker.preview == testFormations[index].label, "the picker shows the clicked formation");
        };
        auto press = [&](const char* label, bool disabled = false) {
            draw();
            expect(button.ID == ImHashStr(tr(label), 0, arena) && pane->InnerClipRect.Contains(button.Rect) &&
                       ((button.ItemFlags & ImGuiItemFlags_Disabled) != 0) == disabled,
                   (std::string(label) + (disabled ? " is disabled" : " is enabled")).c_str());
            clickAt(window, button.Rect.GetCenter(), draw);
        };
        auto blocked = [&](const char* reason) {
            press("Start", true);
            expect(!launch.practiceStarts && !launch.savedStarts && !launch.resumes, reason);
        };

        open("practice", "Practice battle");
        draw();
        expect(!picker.rowId && GImGui->NavId == ImHashStr("##versuslist", 0, rows),
               "Practice starts on the formation row while battles are being read");
        launch.scanning = false;
        draw();
        expect(picker.rowId && GImGui->NavId == picker.rowId && GImGui->NavIdIsAlive,
               "Practice keeps focus on the formation picker when the list appears");
        expect(shows("Enemy formation") && picker.preview == tr("Choose an enemy formation."),
               "Practice opens with no formation chosen");
        locate(ImHashStr("##party-gears", 0, rows), "Start in Gear");
        locate(ImHashStr("##call-gear", 0, rows), "Enable Gear");
        locate(ImHashStr("##exit-gear", 0, rows), "Allow dismounting");
        expect(launch.panels == 1 && launch.playerOne && !shows("Side 1 fights by") &&
                   !shows("Side 2 fights by") && !shows("COM level") && !shows("Show COM turns"),
               "Practice asks only for player 1's save and has no COM rows");
        blocked("Start requests nothing without a formation");
        choose(1);
        launch.partyOk = false;
        blocked("Start requests nothing with an unusable party");
        launch.partyOk = true;
        launch.available = false;
        blocked("Start requests nothing when a match is unavailable");
        launch.available = true;
        launch.accept = false;
        press("Start");
        expect(launch.practiceStarts == 1 && !launch.savedStarts && !launch.resumes,
               "a refused practice start leaves the menu open");
        launch.practiceStarts = launch.savedStarts = 0;
        launch.accept = true;
        launch.party.m358_ammoTable[7] = 13; // The panel's record changed since the refused attempt.
        press("Start");
        expect(launch.practiceStarts == 1 && !launch.savedStarts && launch.table == testFormations[1].table &&
                   launch.config == testFormations[1].config && launch.fromPanel && launch.resumes == 1,
               "Start requests practice once with the picked formation and panel record and resumes once");

        launch.inMatch = launch.practice = true;
        draw();
        expect(description == tr("Practice ends when you escape or leave the match. Escape always works, except inside "
                                 "a Gear with Allow dismounting on (Special replaces Escape: dismount first or leave "
                                 "here)."),
               "Practice explains that Escape works except inside a Gear with Allow dismounting on");
        launch.resumes = 0;
        press("Leave the match");
        expect(launch.quits == 1 && launch.resumes == 1, "leaving practice quits once and resumes once");

        launch.inMatch = launch.practice = false;
        launch.practiceStarts = launch.savedStarts = launch.resumes = 0;
        open("formation", "Enemy battle");
        draw();
        expect(GImGui->NavId == ImHashStr("##enemy-team", 0, rows), "Enemy battle starts on Enemy team");
        choose(0);
        press("Fight");
        expect(launch.savedStarts == 1 && launch.kind == ARENA_MATCH_VERSUS && !launch.practiceStarts &&
                   launch.table == testFormations[0].table && launch.config == testFormations[0].config &&
                   launch.fromPanel && launch.resumes == 1,
               "Fight requests an ordinary versus battle once with the chosen formation and save");
        launch.inMatch = true;
        draw();
        expect(description == tr("In a match: at its end both players choose Rematch or Leave. Leave brings your game "
                                 "back as it was."), "ordinary versus shows only the two-player hint");

        // Redraw on a different, empty disc to evict the synthetic list and choice.
        launch.inMatch = false;
        launch.emptyDisc = true;
        draw();
        expect(shows("Unavailable") && (button.ItemFlags & ImGuiItemFlags_Disabled), "the test formations are gone");
        practiceLaunch = nullptr;
        opt::opened(false);
        opt::pg = page;
    });
}

void checkMixedTeams(const std::string& scratch) {
    using namespace menu;
    const std::string disc = scratch + "/mixed.bin";
    const std::string previous = cdSwapPath(0) ? cdSwapPath(0) : "";
    expect(writeMovieImage(disc, 0), "Mixed teams has a synthetic disc for the enemy catalogue");
    cdSwapInit(disc.c_str());
    withMenuWindow([](SDL_Window*) {
        const auto page = opt::pg;
        MixedTeams teams;
        mixedTeams = &teams;
        for (int side : {0, 1}) {
            uint8_t* save = teams.saves[side];
            save[CARD_SAVE_AT(offsetof(GameState, m2026_inventory0Ids))] = 5 + side;
            save[CARD_SAVE_AT(offsetof(GameState, m1F90_inventory0Counts))] = 7 + side;
            save[CARD_BLOCK - 1] = (5 + side) + (7 + side); // checksum of the two nonzero bytes
        }
        std::string text;
        auto draw = [&](ImGuiID press = 0) {
            teams.parties.clear();
            teams.pickers.clear();
            teams.code.clear();
            opt::openCategory(EXTRAS, teams.role < 0 ? "local-mixed" : "online-mixed");
            if (press) ImGui::ActivateItemByID(press);
            return drawSliderPage([&] {
                ImGui::LogToBuffer(0); // Include clipped rows, even a header with no picker under it.
                arenaSection(ArenaPart::Versus, [] {});
                text = GImGui->LogBuffer.c_str();
                ImGui::LogFinish();
            });
        };
        auto shows = [&](const char* label) { return text.find(tr(label)) != std::string::npos; };
        auto noInventoryControls = [&] {
            return teams.pickers.empty() && !shows("Use items from a save") && !shows("Use this save's items") &&
                   !shows("Clear items");
        };
        ImGuiWindow* pane = draw();
        const ImGuiID arena = ImHashStr("arena", 0, pane->GetID(static_cast<int>(ArenaPart::Versus)));
        auto button = [&](int side, const char* label) {
            return ImHashStr(tr(label), 0, ImHashData(&side, sizeof side, arena));
        };
        auto toggle = [&](int side) {
            draw(ImHashStr(side ? "##p2-enemies-only" : "##p1-enemies-only", 0, ImHashStr("##rows0", 0, arena)));
        };
        auto reviewLocal = [&](int enemiesOnly) {
            draw(ImHashStr(tr("Review enemy stats"), 0, arena));
            ArenaLoadout loadout{};
            int party[3];
            uint8_t items[2][ARENA_ROSTER_ITEMS]{};
            if (enemiesOnly >= 0) items[enemiesOnly][4 + enemiesOnly] = 7 + enemiesOnly;
            const bool ok = pcArenaLoadoutDecode(teams.code.c_str(), &loadout, party) && loadout.mixed &&
                            loadout.side[0].count == 1 && loadout.side[1].count == 1 &&
                            !memcmp(loadout.side[0].items, items[0], sizeof items[0]) &&
                            !memcmp(loadout.side[1].items, items[1], sizeof items[1]);
            draw(ImHashStr(tr("Back to teams"), 0, arena));
            return ok;
        };
        for (int side : {0, 1}) {
            pane->StateStorage.SetInt(button(side, "Use items from a save"), 1);
            teams.enemy = side;
            draw(button(side, "Add"));
        }
        expect(teams.parties == std::set<int>{1, 2} && noInventoryControls(),
               "Mixed teams with two saved parties has no separate inventory");

        for (int local : {0, 1}) {
            const std::string label = "Mixed teams, Player " + std::to_string(local + 1) + " enemies only";
            auto chosen = [&] {
                return teams.parties == std::set<int>{2 - local} && teams.pickers == std::set<int>{local} &&
                       shows("Use items from a save") && shows("Use this save's items") && shows("Clear items");
            };
            toggle(local);
            draw(button(local, "Use this save's items"));
            draw();
            expect(chosen(), (label + " takes items from a separate save").c_str());
            for (int role : {0, 1}) {
                teams.role = teams.enemy = role;
                const std::string online = label + (role ? ", online guest" : ", online host");
                if (local == 0) draw(button(role, "Add")); // Each online draft keeps its enemy on the next visit.
                draw(button(role, "Use this save's items")); // A hidden button cannot add a second inventory.
                expect(teams.parties == std::set<int>{0} && noInventoryControls() && !shows("Player 1: enemies only") &&
                           !shows("Player 2: enemies only"),
                       (online + " shows just the online party picker").c_str());
                ArenaLoadout loadout{};
                int party[3];
                const bool decoded = pcArenaLoadoutDecode(teams.code.c_str(), &loadout, party) && loadout.mixed;
                expect(decoded && party[0] == 3 + role && loadout.side[role].count == 1 &&
                           loadout.side[role].enemy[0].type == role && !loadout.side[!role].count,
                       (online + " encodes its own saved party and enemy").c_str());
                const uint8_t empty[ARENA_ROSTER_ITEMS]{};
                expect(decoded && !memcmp(loadout.side[0].items, empty, sizeof empty) &&
                           !memcmp(loadout.side[1].items, empty, sizeof empty),
                       (online + " encodes no extra inventory").c_str());
            }
            teams.role = -1;
            draw();
            expect(chosen(), (label + " keeps the same party and inventory controls on return").c_str());
            expect(reviewLocal(local), (label + " keeps the imported items on that side alone in local review").c_str());
        }
        toggle(1);
        expect(teams.parties == std::set<int>{1, 2} && noInventoryControls() && reviewLocal(-1),
               "Mixed teams drops the separate inventory when both saved parties return");
        mixedTeams = nullptr;
        opt::opened(false);
        opt::pg = page;
    });
    cdSwapInit(previous.c_str());
    expect(SDL_RemovePath(disc.c_str()), "remove the Mixed teams fixture disc");
}

void checkArenaComboKeys() {
    withMenuGamepad("Arena lists fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        SDL_Gamepad* pad = SDL_OpenGamepad(SDL_GetJoystickID(joystick));
        expect(pad != nullptr, "open the virtual gamepad for the arena lists");
        if (!pad) return;
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, &pad, 1);
        const KeepSettings keep{"minigame"};
        settingsSet("minigame", pcMinigameId(MINIGAME_RPS));
        const auto page = opt::pg;
        const ImGuiContext& g = *GImGui;
        auto check = [&](ArenaPart part, const char* id, const std::string& first, const std::string& second) {
            ComboProbe combo{id};
            auto draw = [&] {
                combo = {id};
                comboProbe = &combo;
                ImGuiWindow* pane = drawSliderPage([&] { arenaSection(part, [] {}); });
                comboProbe = nullptr;
                return pane;
            };
            draw();
            ImGuiWindow* pane = draw();
            const std::string before = combo.preview;
            // Put the cursor on the closed row only. ImGui chooses the popup's initial item.
            ImGui::SetNavID(combo.rowId, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            ImGui::SetNavCursorVisible(true);
            draw();
            const bool found = g.NavCursorVisible && combo.rowId && g.NavWindow == pane && g.NavId == combo.rowId &&
                               g.NavIdIsAlive && (before == first || before == second);
            expect(found, (std::string("find arena list ") + id).c_str());
            if (!found) return;
            auto focused = [&](const std::string& item) {
                return combo.open && !g.OpenPopupStack.empty() && g.NavWindow == g.OpenPopupStack.back().Window &&
                       g.NavWindow && g.NavIdIsAlive && g.NavId == g.NavWindow->GetID(item.c_str());
            };
            for (bool gamepad : {false, true}) {
                const std::string name = std::string(id) + (gamepad ? " with gamepad " : " with Enter ");
                auto tap = [&](SDL_Scancode code, SDL_Keycode symbol, SDL_GamepadButton button) {
                    for (bool down : {true, false}) {
                        if (gamepad) {
                            expect(SDL_SetJoystickVirtualButton(joystick, button, down), "set the arena gamepad button");
                            SDL_UpdateJoysticks();
                        } else pushKey(window, code, symbol, down);
                        draw();
                    }
                    draw(); // Let navigation settle after release.
                };
                auto confirm = [&] { tap(SDL_SCANCODE_RETURN, SDLK_RETURN, SDL_GAMEPAD_BUTTON_SOUTH); };
                auto up = [&] { tap(SDL_SCANCODE_UP, SDLK_UP, SDL_GAMEPAD_BUTTON_DPAD_UP); };
                auto closed = [&](const std::string& item, const char* action) {
                    if (combo.preview != item) printf("  preview: %s\n", combo.preview.c_str());
                    expect(!combo.open && g.OpenPopupStack.empty() && combo.preview == item,
                           (name + action + item).c_str());
                };
                auto pick = [&](const std::string& item) {
                    if (combo.preview == item) return;
                    confirm();
                    if (!focused(item)) {
                        if (item == first) up();
                        else tap(SDL_SCANCODE_DOWN, SDLK_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
                    }
                    confirm();
                };
                pick(first);
                closed(first, "starts on ");
                pick(second);
                closed(second, "selects ");
                confirm();
                const ImGuiKey key = gamepad ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter;
                expect(combo.open && combo.preview == second && !ImGui::IsKeyDown(key),
                       (name + "reopens on release without changing " + second).c_str());
                if (focused(first)) printf("  cursor: %s\n", first.c_str());
                expect(focused(second), (name + "reopens with the cursor on " + second).c_str());
                confirm();
                closed(second, "confirm without moving keeps ");

                pick(second); // Start from the same choice even if immediate confirmation changed it.
                for (bool cancel : {true, false}) {
                    confirm();
                    up();
                    expect(focused(first), (name + "moves up to " + first).c_str());
                    if (cancel) tap(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, SDL_GAMEPAD_BUTTON_EAST);
                    else confirm();
                    closed(cancel ? second : first, cancel ? "cancel keeps " : "confirm changes to ");
                }
                pick(before);
                closed(before, "restores ");
            }
        };
        opt::openCategory(EXTRAS, "formation");
        check(ArenaPart::Versus, "##enemy-team", "Preset formation", "Custom teams");
        opt::openCategory(EXTRAS, "online-battling");
        check(ArenaPart::Versus, "##netplay-role", "Host (player 1)", "Join (player 2)");
        opt::clearSubmenu(EXTRAS);
        check(ArenaPart::Battling, "##arena-play-mode", "Local play", "Online play");
        check(ArenaPart::Minigames, "##minigame-play-mode", "Local play", "Online play");
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
        SDL_CloseGamepad(pad);
        opt::opened(false);
        opt::pg = page;
    });
}

void checkBattleMusic() {
    withMenuGamepad("Battle music fixture", [](SDL_Window* window, SDL_Joystick* joystick) {
        using namespace menu;
        const KeepSettings keep{"arena_music"};
        const auto page = opt::pg;
        // The SDL backend polls the buttons of its gamepads each frame.
        SDL_Gamepad* pad = SDL_OpenGamepad(SDL_GetJoystickID(joystick));
        expect(pad != nullptr, "open the virtual gamepad for Battle music");
        if (!pad) return;
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, &pad, 1);

        ComboProbe combo{"##arenamusic"};
        auto draw = [&] {
            combo.items.clear();
            comboProbe = &combo;
            drawSliderPage([] { arenaSection(ArenaPart::Battling, [] {}); });
            comboProbe = nullptr;
        };
        auto key = [&](SDL_Scancode code, SDL_Keycode symbol) {
            for (bool down : {true, false}) {
                pushKey(window, code, symbol, down);
                draw();
            }
        };
        auto button = [&](SDL_GamepadButton input) {
            for (bool down : {true, false}) {
                expect(SDL_SetJoystickVirtualButton(joystick, input, down), "set the Battle music gamepad button");
                SDL_UpdateJoysticks();
                draw();
            }
        };
        const int initial = musicRows[3].id + 1;
        auto check = [&](int row, const char* action) {
            draw();
            draw(); // The list takes a frame to position itself and pick up a hover.
            std::string wanted(IM_COUNTOF(musicRows), 'w');
            wanted[row] = 'p';
            const std::string seen = popupColors();
            if (seen != wanted || lastPreview != musicRows[row].id)
                printf("  colors %s, preview %d (wanted %s, %d)\n", seen.c_str(), lastPreview, wanted.c_str(), musicRows[row].id);
            expect(combo.open && seen == wanted && lastPreview == musicRows[row].id && pcArenaMusicSetting() == initial, action);
        };
        auto hover = [&](int row, const char* action) {
            if (row < (int)combo.items.size()) pushMouseMotion(window, combo.items[row].second);
            check(row, action);
        };
        auto closed = [&](int row, const char* action) {
            draw();
            expect(!combo.open && GImGui->OpenPopupStack.empty() && pcArenaMusicSetting() == musicRows[row].id + 1 &&
                       lastPreview == -1, action);
        };
        auto open = [&] {
            settingsSetInt("arena_music", initial);
            lastPreview = -2;
            draw();
            draw();
            clickAt(window, combo.center, draw);
            check(3, "Battle music opens by mouse with only the selected third song purple and playing");
            expect(combo.items.size() == IM_COUNTOF(musicRows), "Battle music lists the default and five songs");
        };
        auto navigate = [&](bool gamepad) {
            hover(5, "parking on the fifth song highlights and previews it");
            if (gamepad) button(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
            else key(SDL_SCANCODE_DOWN, SDLK_DOWN);
            check(4, gamepad ? "D-pad Down highlights and previews only the fourth song with the pointer on the fifth"
                             : "Down highlights and previews only the fourth song with the pointer on the fifth");
        };
        for (bool gamepad : {false, true}) {
            auto confirm = [&] {
                if (gamepad) button(SDL_GAMEPAD_BUTTON_SOUTH);
                else key(SDL_SCANCODE_RETURN, SDLK_RETURN);
            };
            open();
            hover(1, "hovering the first song highlights and previews it");
            hover(0, "hovering Game's default highlights it and stops the preview");
            navigate(gamepad);
            confirm();
            closed(4, gamepad ? "gamepad confirmation chooses the fourth song and stops the preview"
                              : "Enter chooses the fourth song and stops the preview");

            open();
            navigate(gamepad);
            hover(1, "moving back to the first song highlights and previews only it");
            confirm();
            closed(1, gamepad ? "gamepad confirmation after mouse movement chooses the first song"
                              : "Enter after mouse movement chooses the first song");
        }
        open();
        navigate(false);
        hover(1, "moving back to the first song highlights and previews only it");
        if (combo.items.size() > 1) clickAt(window, combo.items[1].second, draw);
        closed(1, "clicking chooses the first song and stops the preview");

        open();
        hover(5, "hovering the fifth song previews it before cancelling");
        key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        closed(3, "Escape keeps the third song and stops the preview");
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
        SDL_CloseGamepad(pad);
        opt::opened(false);
        opt::pg = page;
    });
}
#endif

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
            const std::string entries = popupColors();
            if (entries != "wpww") printf("  entries: %s\n", entries.c_str());
            expect(entries == "wpww", "an opened list has one entry in purple, the cursor's");
        }
        list.escape();
        restoreSetting(*opt::findSpec("texture_anisotropy"));

        openCategory(CONTROLS, "Camera stick");
        check("Camera stick", "camera_turn_speed", false, "nv", "a slider off the cursor is white");
        check("Camera stick", "camera_turn_speed", true, "Vn", "a changed slider's number is purple, its name white");
        restoreSetting(*opt::findSpec("camera_turn_speed"));

        openCategory(DISPLAY, "Performance");
        const opt::Spec* limit = opt::findSpec("upscale_gpu_ms");
        expect(!opt::showDependent("upscale_gpu_ms", false), "GPU budget is hidden at a fixed resolution");
        expect(limit->show(HIRES_GPU_BUDGET_AUTO) == "Auto" && limit->show(0) == "Off" &&
                   limit->show(1) == "1 ms" && limit->show(50) == "50 ms", "GPU budget names and bounds");
        jumpToRow({DISPLAY, "", "", "Performance", limit->label, "", "", ""}, [&] { list.draw(); });
        check("Performance", "upscale_gpu_ms", false, "n", "the disabled GPU budget found via Search is grey");
        check("Performance", "upscale_gpu_ms", true, "n", "changed, it stays grey");
        opt::findSpec("upscale")->set(0, HIRES_UPSCALE_AUTO); // (the row works with that resolution)
        check("Performance", "upscale_gpu_ms", false, "Vn", "it is purple once the row is not greyed");
        limit->set(0, 17);
        expect(limit->words() == "17 ms", "the slider shows a manual GPU budget in milliseconds");
        limit->restore();
        expect(!limit->isChanged() && limit->value() == (gvkDeviceIntegrated() > 0 ? HIRES_GPU_BUDGET_AUTO : 0),
               "reset follows the device's GPU budget policy");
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
    if (!row.part.empty() && row.label == "Folder" && !row.text.empty() &&
        SectionList::page().find(row.text) == std::string::npos)
        return "the page of another part";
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
            std::string wrong, longest, fieldFolder, letterFolder;
            int keyboard = 0, mouse = 0, changed = 0, checked = 0;
            for (const opt::Entry& row : rows) {
                if (row.section == EXTRAS) continue; // Search entries open the Extras hub directly, not an F1 pane
                ++checked;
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
                std::string plain = SectionList::page();
                list.help();
                if (fault == "no page" || fault.rfind("the page of", 0) == 0) {
                    const ImRect& page = pane->InnerRect;
                    settingsSetInt("menu_mouse", 1);
                    list.click(ImVec2(page.Min.x + 1, page.Max.y - 1));
                    for (float y = page.Min.y + 2; y < page.Max.y && !fault.empty(); y += skin::rowHeight() / 2) {
                        list.mouse(SDL_EVENT_MOUSE_MOTION, ImVec2(page.Min.x + 40, y));
                        list.help();
                        fault = helpFault(row);
                        if (fault.empty()) plain = SectionList::page();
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
                if (fault.empty()) {
                    if (row.section == PACKS && row.label == "Folder") {
                        if (row.part == "Field textures") fieldFolder = plain;
                        if (row.part == "Lettering") letterFolder = plain;
                    }
                    continue;
                }
                wrong += (wrong.empty() ? "" : ", ") + row.label;
                printf("  %s > %s > %s: %s\n", sectionNames[row.section], row.group.c_str(), row.label.c_str(), fault.c_str());
            }
            printf("  the longest, %zu letters: %s\n", longest.size(), longest.substr(0, longest.find('|')).c_str());
            const std::string all = std::to_string(keyboard) + " by key, " + std::to_string(mouse) + " greyed ones by mouse, " +
                                    std::to_string(changed) + " changed and put back";
            expect(wrong.empty() && keyboard + mouse == checked,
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
                if (section == DISPLAY) {
                    expect(!shown.empty() && shown.front() == "display\004Picture" &&
                               std::count(shown.begin(), shown.end(), "Effects") == 1,
                           "Display starts with Picture and includes Effects as a category in both engines");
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
            if (strcmp(mode, "advanced") == 0) {
                expect(fieldFolder.find("texture_pack") != std::string::npos &&
                           letterFolder.find("glyph_packs") != std::string::npos && fieldFolder != letterFolder,
                       "advanced: Folder's full page follows its part (Lettering does not show Field textures')");
            }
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
        const char* const names[listEntries] = {"Saves", "Display", "Audio", "Controls", "Gameplay", "Language",
                                                "Packs", "System", "Extras", "Search", "Presets",
                                                "Back", "Restart game", "Quit"};
        const SectionList list{{window, {}}};
        opt::findSpec("aspect")->setText("16:9");
        std::string shown[listEntries];
        for (int pane : {1, 0}) {
            settingsSetInt("menu_preview", pane);
            list.open();
            std::string wrong;
            for (int i = 0; i < listEntries; ++i, list.down()) {
                list.help();
                if (i == 0) for (int slot = 0; slot < STATE_SLOTS; ++slot) list.draw(); // one slot per frame at the slowest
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
                ok &= SectionList::page() == shown[i] || (!pane && i < SECTION_COUNT && listSections[i] == SYSTEM); // (Preview pane is one of its settings)
                size_t purple = 0;
                for (const auto& letter : Drawn(*SectionList::helpText()->DrawList).letters) purple += letter.purple;
                if (i == 1) ok &= purple == strlen("1changed") + strlen("16:9wide");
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

// A title says the same name once, not "Language > Language": for the page of a category called as its section is, for the full
// page of its help, and for that of a setting called as its category is (Subtitles). By the words shown: in Russian, Audio's
// category Sound has Audio's name.
void checkNameOnce() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "ui_language"};
    const int language = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
    settingsSet("menu_mode", "advanced");
    settingsSetInt("menu_reopen", 0);
    withMenuWindow([](SDL_Window* window) {
        const SectionList list{{window, {}}};
        for (const char* code : {"en", "de", "ja", "ru"}) {
            for (int i = 0; i < l10nLanguageCount(); ++i)
                if (strcmp(l10nLanguageCode(i), code) == 0) l10nSetLanguage(i);
            std::string wrong;
            auto title = [&](const char* where, const char* first, const char* second = nullptr) {
                std::string shown, wanted = tr(first);
                if (second != nullptr) wanted = wanted + " > " + tr(second);
                searchTestCategoryHeader(&shown, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
                if (shown != wanted) wrong += (wrong.empty() ? "" : ", ") + std::string(where) + " \"" + shown + "\"";
            };
            auto help = [&](const char* where, const char* first, const char* second = nullptr) {
                list.help();
                if (!searchTestHelpPage()) wrong += std::string(wrong.empty() ? "" : ", ") + where + " does not open";
                title(where, first, second);
                list.help();
            };
            list.open();
            list.openPage(LANGUAGE);
            title("the page", "Language");
            help("the help of the category Language", "Language");
            list.key(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
            help("the help of the category Subtitles", "Language", "Subtitles");
            list.confirm();
            list.draw();
            title("the category Subtitles", "Language", "Subtitles");
            help("the help of the setting Subtitles", "Subtitles");
            list.key(SDL_SCANCODE_1, SDLK_1); // the category before it
            list.draw();
            title("the category Language", "Language");
            help("the help of the setting Interface language", "Language", "Interface language");
            list.openPage(AUDIO);
            list.confirm();
            list.draw();
            title("Audio's first category", "Audio", strcmp(tr("Audio"), tr("Sound")) == 0 ? nullptr : "Sound");
            expect(wrong.empty(), (std::string(code) + ": a title says the same name once" +
                                   (wrong.empty() ? "" : ", wrong: " + wrong)).c_str());
            opt::opened(false);
            resetSearchTestMenu();
        }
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
            jumpToRow({section, "", "", group, label, "", "", ""}, [&] { list.draw(); });
        };
        auto option = [&] {
            resolution.set(0, 5);
            row(DISPLAY, "Quality", resolution.label);
        };
        const std::pair<const char*, std::function<void()>> places[] = {
            {"the list", [&] { list.open(); list.down(); }},
            {"a page's categories", [&] { list.open(); list.openPage(DISPLAY); }},
            {"an option", option},
            {"a save slot", [&] { list.open(); list.openPage(SAVES); }},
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
                           (reopen ? section == DISPLAY && opt::inCategory(DISPLAY) && g.NavId == cursor : section == SAVES),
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

        // A reset pressed as the drop-down closes belongs to the drop-down too.
        for (const Press& p : {deleteKey, startButton}) {
            option();
            const ImGuiID cursor = g.NavId;
            const auto* pane = g.NavWindow;
            const std::string keys = p.pad ? "Back and Start" : "Escape and Delete";
            list.confirm();
            list.draw();
            expect(!g.OpenPopupStack.empty() && !ImGui::IsKeyDown(ImGuiKey_Enter) && resolution.value() == 5,
                   ("Resolution is open at 5x before " + keys).c_str());
            auto cancelAndReset = [&](bool down) {
                if (p.pad) {
                    const auto back = padJapaneseControls() ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST;
                    expect(SDL_SetJoystickVirtualButton(joystick, back, down), "set Back on the virtual controller");
                } else {
                    pushKey(window, SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, down);
                }
                list.hold(p, down); // adds the second input and draws one frame
            };
            auto onRow = [&] { return g.OpenPopupStack.empty() && g.NavWindow == pane && g.NavId == cursor && g.NavCursorVisible; };
            cancelAndReset(true);
            expect(ImGui::IsKeyPressed(p.pad ? ImGuiKey_GamepadFaceRight : ImGuiKey_Escape, false) &&
                       ImGui::IsKeyPressed(p.pad ? ImGuiKey_GamepadStart : ImGuiKey_Delete, false),
                   (keys + " arrive in the same frame").c_str());
            expect(onRow(), (keys + " close the drop-down and return focus to Resolution").c_str());
            expect(resolution.value() == 5, (keys + " leave Resolution at 5x on cancellation").c_str());
            bool kept = true;
            for (int i = 0; i < 4; ++i) {
                list.draw();
                kept &= onRow() && resolution.value() == 5;
            }
            cancelAndReset(false);
            expect(kept && onRow() && resolution.value() == 5, ("holding and releasing " + keys + " keeps Resolution at 5x").c_str());
            const unsigned sounds = sfx::plays();
            list.hold(p, true);
            expect(onRow() && resolution.value() == 1 && sfx::plays() == sounds + 1,
                   (std::string("a fresh ") + p.name + " resets Resolution to 1x with one sound").c_str());
            list.hold(p, false);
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
        row(CONTROLS, "Camera stick", speed.label);
        ImGui::ActivateItemByID(g.NavId);
        GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        list.draw();
        list.draw();
        expect(ImGui::IsAnyItemActive() && g.IO.WantTextInput, "PreferInput enters slider typing mode");
        quiet(speed, "a slider being typed in keeps them");
        list.escape();
        const Press confirm{padConfirmButton(), padJapaneseControls() ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH, true};
        for (bool down : {true, false}) list.hold(confirm, down); // (held longer it types)
        expect(ImGui::IsAnyItemActive() && !g.IO.WantTextInput, "Confirm takes a slider");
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
// The bottom line names only what works where the cursor is; the help box holds the description alone.
void checkLegendAndHelpBox() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "menu_scale", "menu_font_scale", "upscale"};
    settingsSet("menu_mode", "advanced");
    settingsSetInt("menu_reopen", 0);
    withMenuGamepad("F1 legend probe", [](SDL_Window* window, SDL_Joystick* joystick) {
        const HelpKeys list{{{window, {}}}, joystick};
        auto has = [](const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; };

        SDL_SetWindowSize(window, 1920, 1080);
        list.open();
        // Send a keyboard key to select the keyboard legend.
        list.down();
        list.up();
        const std::string listLegend = searchTestLegendText();
        expect(has(listLegend, ": choose") && has(listLegend, ": close") && has(listLegend, ": move") &&
                   has(listLegend, ": help") && !has(listLegend, ": back") && !has(listLegend, ": section") &&
                   !has(listLegend, ": category") && !has(listLegend, ": reset") && !has(listLegend, "PageUp"),
               ("section list legend names choose, close, move, help only (" + listLegend + ")").c_str());

        // Pre-game Settings list of sections: Back returns to setup/startup, not close.
        searchTestOpenSetup(false);
        for (int i = 0; i < 4; ++i) list.draw();
        openPreGameSettings();
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string preGameLegend = searchTestLegendText();
        expect(has(preGameLegend, ": back") && !has(preGameLegend, ": close") && has(preGameLegend, ": move") &&
                   !has(preGameLegend, ": section"),
               ("pre-game section list legend says back instead of close (" + preGameLegend + ")").c_str());

        // A section's category list: choose, back, move, section (no category, no PageUp on a short list).
        list.open();
        list.openPage(DISPLAY);
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string catListLegend = searchTestLegendText();
        const std::string catListHelp = searchTestHelpBoxText();
        expect(has(catListLegend, ": choose") && has(catListLegend, ": back") && has(catListLegend, ": move") &&
                   has(catListLegend, ": section") && !has(catListLegend, ": category") &&
                   !has(catListLegend, ": reset") && !has(catListLegend, "PageUp"),
               ("category list legend names choose, back, move, section (" + catListLegend + ")").c_str());
        expect(!has(catListHelp, "PageUp") && !has(catListHelp, "previous/next group"),
               ("category list help box appends no key lines (" + catListHelp + ")").c_str());

        // Inside a short category at 1920x1080 (HDR fits on screen): no move, no PageUp, has 1/3: category.
        opt::openCategory(DISPLAY, "HDR");
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string shortCatLegend = searchTestLegendText();
        const std::string shortCatHelp = searchTestHelpBoxText();
        expect(has(shortCatLegend, ": choose") && has(shortCatLegend, ": back") &&
                   has(shortCatLegend, "1/3: category") && !has(shortCatLegend, ": move") &&
                   !has(shortCatLegend, "PageUp"),
               ("short category legend names 1/3: category without move or PageUp (" + shortCatLegend + ")").c_str());
        expect(!has(shortCatHelp, "PageUp") && !has(shortCatHelp, "previous/next group"),
               ("category row help box appends no key lines (" + shortCatHelp + ")").c_str());

        // Keyboard L2/R2 keys (1 and 3 by default) step between categories inside a category.
        list.key(SDL_SCANCODE_3, SDLK_3);
        for (int i = 0; i < 3; ++i) list.draw();
        expect(opt::submenuTitle(DISPLAY) && strcmp(opt::submenuTitle(DISPLAY), tr("Quality")) == 0,
               "3 (default R2 key) steps from HDR to Quality");
        list.key(SDL_SCANCODE_1, SDLK_1);
        for (int i = 0; i < 3; ++i) list.draw();
        expect(opt::submenuTitle(DISPLAY) && strcmp(opt::submenuTitle(DISPLAY), tr("HDR")) == 0,
               "1 (default L2 key) steps back from Quality to HDR");

        // Inside a long scrollable category on keyboard (Button bindings scrolls at 1920x1080):
        // when room fits (75% with the wider fallback test font), PageUp/PageDown appears last alongside section & category.
        SDL_SetWindowSize(window, 1920, 1080);
        settingsSetInt("menu_font_scale", 75);
        list.open();
        list.openPage(CONTROLS);
        opt::openCategory(CONTROLS, "Button bindings");
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string longCatLegend = searchTestLegendText();
        expect(has(longCatLegend, ": section") && has(longCatLegend, "1/3: category") &&
                   has(longCatLegend, "PageUp/PageDown: page up/down"),
               ("scrollable category on keyboard shows section, category and PageUp/PageDown (" + longCatLegend + ")").c_str());
        // When room is tighter (960x720), PageUp/PageDown drops while section and category stay.
        SDL_SetWindowSize(window, 960, 720);
        settingsUnset("menu_font_scale");
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string tightCatLegend = searchTestLegendText();
        expect(has(tightCatLegend, ": section") && has(tightCatLegend, "1/3: category") && !has(tightCatLegend, "PageUp"),
               ("tighter scrollable category drops PageUp before section and category (" + tightCatLegend + ")").c_str());
        SDL_SetWindowSize(window, 1920, 1080);

        // On a changed row in Display > Quality, reset appears in the legend.
        list.open();
        list.openPage(DISPLAY);
        opt::openCategory(DISPLAY, "Quality");
        const opt::Spec& resolution = *opt::findSpec("upscale");
        resolution.set(0, 5);
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string changedLegend = searchTestLegendText();
        expect(has(changedLegend, ": reset"),
               ("changed row adds reset to the legend (" + changedLegend + ")").c_str());
        restoreSetting(resolution);

        // With a controller on a scrollable category (Button bindings): PageUp never shows, L2/R2 category shows.
        list.open();
        list.openPage(CONTROLS);
        opt::openCategory(CONTROLS, "Button bindings");
        for (int i = 0; i < 4; ++i) list.draw();
        list.tap({"D-pad down", SDL_GAMEPAD_BUTTON_DPAD_DOWN, true});
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string padLegend = searchTestLegendText();
        expect(!has(padLegend, "PageUp") && has(padLegend, ": category"),
               ("controller legend never shows PageUp and shows category (" + padLegend + ")").c_str());

        // A page without categories (Save states, keyboard): no move, no category, has section.
        SDL_SetWindowSize(window, 1920, 1080);
        list.key(SDL_SCANCODE_DOWN, SDLK_DOWN);
        list.open();
        list.openPage(SAVES);
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string statesLegend = searchTestLegendText();
        expect(has(statesLegend, ": choose") && has(statesLegend, ": back") && has(statesLegend, ": section") &&
                   !has(statesLegend, ": move") && !has(statesLegend, ": category") && !has(statesLegend, "PageUp"),
               ("page without categories legend has section and no category or move (" + statesLegend + ")").c_str());

        opt::opened(false);
        resetSearchTestMenu();
    });
}

// While menu_mouse has never been set, the first real mouse click or wheel step in settings,
// the first setup, or the startup menu opens the question box; touch and scripted mouse never do,
// existing questions are not covered, and Mouse in F1 menu shows in Simple with its true hint.
void checkMouseOffPrompt() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const KeepSettings keep{"menu_mouse", "menu_pointer", "menu_mode", "menu_reopen"};
        settingsSet("menu_mode", "advanced");
        settingsSetInt("menu_reopen", 0);
        settingsUnset("menu_mouse");
        settingsUnset("menu_pointer");
        auto draw = [&](int n = 1) {
            int s = -1;
            for (int i = 0; i < n; ++i) s = searchTestToggleFrame(window);
            return s;
        };
        auto realClick = [&](ImVec2 at, SDL_MouseID which = 1) {
            SDL_Event m{};
            m.type = SDL_EVENT_MOUSE_MOTION;
            m.motion.windowID = SDL_GetWindowID(window);
            m.motion.which = which;
            m.motion.x = at.x;
            m.motion.y = at.y;
            SDL_PushEvent(&m);
            draw();
            for (bool down : {true, false}) {
                SDL_Event b{};
                b.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                b.button.windowID = m.motion.windowID;
                b.button.which = which;
                b.button.button = SDL_BUTTON_LEFT;
                b.button.down = down;
                b.button.clicks = 1;
                b.button.x = at.x;
                b.button.y = at.y;
                SDL_PushEvent(&b);
                draw();
            }
        };
        auto realWheel = [&](float y, SDL_MouseID which = 1) {
            SDL_Event w{};
            w.type = SDL_EVENT_MOUSE_WHEEL;
            w.wheel.windowID = SDL_GetWindowID(window);
            w.wheel.which = which;
            w.wheel.y = y;
            w.wheel.mouse_x = 200;
            w.wheel.mouse_y = 200;
            SDL_PushEvent(&w);
            draw(2);
        };
        auto press = [&](SDL_Scancode sc, SDL_Keycode key) {
            pushKey(window, sc, key, true);
            draw();
            pushKey(window, sc, key, false);
            draw();
        };
        auto openMenu = [&] {
            resetSearchTestMenu();
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
            draw();
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            draw(2);
        };

        SDL_SetWindowSize(window, 1280, 800);
        openMenu();

        // Touch and scripted (emulated) clicks and wheel never open the question box.
        realClick(ImVec2(200, 200), SDL_TOUCH_MOUSEID);
        realWheel(-1.0f, SDL_TOUCH_MOUSEID);
        realClick(ImVec2(200, 200), uiPointer::scriptId);
        realWheel(-1.0f, uiPointer::scriptId);
        expect(!modalOpen("##mouse-ask") && settingsGet("menu_mouse") == nullptr,
               "touch and emulated script mouse never trigger the mouse-off question");

        // First real mouse click in settings opens the question without pressing anything behind or inside it.
        const int sectionBefore = draw();
        realClick(ImVec2(120, 120), 1);
        draw(12); // let message box finish opening
        expect(modalOpen("##mouse-ask"), "first real mouse click in settings opens the mouse question");
        expect(draw() == sectionBefore && settingsGet("menu_mouse") == nullptr,
               "the opening click neither activates anything behind the box nor answers it");
        const ImGuiIO& io = ImGui::GetIO();
        expect(!(io.ConfigFlags & ImGuiConfigFlags_NoMouse) && !(io.ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange),
               "while the mouse question is open, mouse input and cursor visibility are enabled");

        // Esc cancels without saving menu_mouse, so a later real mouse event asks again.
        press(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        draw(2);
        expect(!modalOpen("##mouse-ask") && !skin::menuMouse() && settingsGet("menu_mouse") == nullptr,
               "Esc closes the mouse question and leaves menu_mouse unset");
        expect((io.ConfigFlags & ImGuiConfigFlags_NoMouse) != 0,
               "closing the mouse question without enabling mouse disables mouse again");

        // Real mouse wheel opens the question too; clicking "Keep it off" with the real mouse saves 0 and stops asking.
        realWheel(-1.0f, 1);
        draw(12);
        expect(modalOpen("##mouse-ask"), "real mouse wheel opens the mouse question");
        if (ImGuiWindow* modal = ImGui::GetTopMostPopupModal()) {
            // Move focus to the second button ("Keep it off") to read its screen position, then click it with real mouse.
            press(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
            const ImVec2 keepAt = ImGui::WindowRectRelToAbs(modal, modal->NavRectRel[ImGuiNavLayer_Main]).GetCenter();
            realClick(keepAt, 1);
            draw(2);
        }
        expect(!modalOpen("##mouse-ask") && !skin::menuMouse() && settingsGet("menu_mouse") != nullptr &&
                   strcmp(settingsGet("menu_mouse"), "0") == 0,
               "clicking Keep it off saves menu_mouse=0 and closes the question");
        realClick(ImVec2(200, 200), 1);
        realWheel(-1.0f, 1);
        expect(!modalOpen("##mouse-ask"), "after Keep it off, further clicks and wheel steps do not ask again");

        // In the first setup wizard: real click opens the question; clicking "Use the mouse" saves 1.
        settingsUnset("menu_mouse");
        searchTestOpenSetup(true);
        draw(4);
        realClick(ImVec2(200, 200), 1);
        draw(12);
        expect(modalOpen("##mouse-ask"), "real click in first setup opens the mouse question");
        if (ImGuiWindow* modal = ImGui::GetTopMostPopupModal()) {
            const ImVec2 useAt = ImGui::WindowRectRelToAbs(modal, modal->NavRectRel[ImGuiNavLayer_Main]).GetCenter();
            realClick(useAt, 1);
            draw(2);
        }
        expect(!modalOpen("##mouse-ask") && skin::menuMouse() && settingsGet("menu_mouse") != nullptr &&
                   strcmp(settingsGet("menu_mouse"), "1") == 0,
               "clicking Use the mouse in first setup saves menu_mouse=1");

        // In the startup menu: real click opens the question when menu_mouse is unset.
        settingsUnset("menu_mouse");
        searchTestOpenSetup(false);
        draw(4);
        realClick(ImVec2(200, 200), 1);
        draw(12);
        expect(modalOpen("##mouse-ask"), "real click in startup menu opens the mouse question");
        press(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        draw(2);

        // An existing question is not covered by the mouse-off question.
        settingsUnset("menu_mouse");
        openMenu();
        // Open Quit confirmation from the section list (Up wraps from Save states to Quit).
        press(SDL_SCANCODE_UP, SDLK_UP);
        press(SDL_SCANCODE_RETURN, SDLK_RETURN);
        draw(4);
        expect(modalOpen("##quit-ask"), "Quit confirmation is open before testing mouse click");
        realClick(ImVec2(200, 200), 1);
        draw(2);
        expect(modalOpen("##quit-ask") && !modalOpen("##mouse-ask"),
               "a real click while another question is open does not cover it with the mouse question");
        press(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
        draw(2);

        // Mouse in F1 menu shows in Simple and its hint describes only F1, Extras and startup screen.
        const opt::Spec* mouseSpec = opt::findSpec("menu_mouse");
        expect(mouseSpec && mouseSpec->simple, "menu_mouse is marked for Simple settings");
        settingsSet("menu_mode", "simple");
        opt::invalidateSearchIndex();
        frame(SEARCH, "Mouse in F1");
        const opt::Entry* entry = opt::entryOf("menu_mouse");
        expect(entry != nullptr && entry->text.find("battle targets") == std::string::npos &&
                   entry->text.find("camera rotation") == std::string::npos &&
                   entry->text.find("Extras") != std::string::npos,
               ("Simple Search has Mouse in F1 menu with its true hint (got '" +
                (entry ? entry->text : std::string("<missing>")) + "')").c_str());

        opt::opened(false);
        resetSearchTestMenu();
    });
}

// Controls > Hotkeys, this menu's (Menu controls) and the game's (Shortcuts): accurate rows, dynamic settings.ini
// keys, no false rows, and only the Enhanced engine shows the first-person shortcut.
void checkHotkeysPage() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "perf_overlay_key", "speed_key", "present_shader_next_key",
                            "effects_compare_key", "treasure_shortcut"};
    settingsSet("menu_mode", "advanced");
    bool inOrder = true;
    // One of the page's two rows, its table with it.
    auto drawRowText = [&](const char* row) {
        opt::openCategory(CONTROLS, "Hotkeys");
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(800, 650));
        ImGui::Begin("Settings");
        ImGui::LogToBuffer();
        drawSection(CONTROLS);
        const std::string text = spaced(GImGui->LogBuffer.c_str());
        ImGui::LogFinish();
        ImGui::End();
        ImGui::EndFrame();
        const size_t menu = text.find("Menu controls"), game = text.find("Shortcuts");
        inOrder &= menu != std::string::npos && game != std::string::npos && menu < game;
        if (!inOrder) return text;
        return strcmp(row, "Shortcuts") == 0 ? text.substr(game) : text.substr(menu, game - menu);
    };
    auto has = [](const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; };

    const std::string menuText = drawRowText("Menu controls");
    expect(has(menuText, "F1; Guide or both stick clicks") &&
               has(menuText, "open or close this menu (the game pauses)") &&
               has(menuText, "back one level; from the list of sections, close this menu (Start does that too, only there)") &&
               has(menuText, "Left and Right") && has(menuText, "move a slider") &&
               has(menuText, "L1/R1") && has(menuText, "the previous and next section") &&
               has(menuText, "L2/R2, Ctrl+Up/Down") && has(menuText, "the previous and next category") &&
               has(menuText, "PageUp/PageDown") && has(menuText, "a page up or down") &&
               has(menuText, "put the setting the cursor is on back to its default (purple: changed)") &&
               has(menuText, "the whole description of what the cursor is on, as a page") &&
               has(menuText, "Ctrl+F") && has(menuText, "search the settings") &&
               !has(menuText, "at an option's start") && !has(menuText, "gold:"),
           ("Hotkeys > Menu controls has every accurate row and no false rows (" + menuText + ")").c_str());

    settingsUnset("perf_overlay_key");
    settingsUnset("speed_key");
    settingsUnset("present_shader_next_key");
    settingsUnset("effects_compare_key");
    settingsSetInt("treasure_shortcut", 1);
    const std::string gameText = drawRowText("Shortcuts");
    expect(has(gameText, "Select+Cross") && has(gameText, "show or hide this area's items"),
           "Hotkeys lists Select+Cross when Treasure shortcut is enabled");
    settingsSetInt("treasure_shortcut", 0);
    expect(!has(drawRowText("Shortcuts"), "Select+Cross"),
           "Hotkeys hides Select+Cross when Treasure shortcut is disabled");
    expect(has(gameText, "Space") && has(gameText, "toggle Battle speed and Field speed together") &&
               !has(gameText, "(perf_overlay_key)") && !has(gameText, "(present_shader_next_key") &&
               has(gameText, "Shift+F2") &&
               has(gameText, "Some of these keys can be changed in settings.ini:") &&
               has(gameText, "speed_key") && has(gameText, "battle_speed_key") && has(gameText, "field_speed_key") &&
               has(gameText, "present_shader_next_key") && has(gameText, "present_shader_prev_key") &&
               has(gameText, "perf_overlay_key") && has(gameText, "perf_log_key") &&
               has(gameText, "replacements_ab_key"),
           ("Hotkeys > Shortcuts lists Space, moves settings.ini names to the end, and includes Shift+F2 (" + gameText + ")").c_str());
    expect(has(gameText, "P, Select+Circle") && has(gameText, "photo mode (Controls > View > Photo mode on)"),
           "Hotkeys > Shortcuts lists Photo mode for both engines");
    expect(has(gameText, "T, R2") && has(gameText, "Ctrl+T, Select+Triangle") &&
               has(gameText, "text_swap_key") && has(gameText, "text_swap_button"),
           "Hotkeys > Shortcuts lists the second language's hold and swap separately");
    const bool enhanced = engineThis() == ENGINE_ENHANCED;
    expect(has(gameText, "V, L2+L3") == enhanced && has(gameText, "J/L, I/K, U/O, Home") &&
               has(gameText, "L2, R3") && has(gameText, "R3 resets the view") &&
               has(gameText, "Battle camera") && has(gameText, "Free camera") == enhanced,
           "Hotkeys > Shortcuts lists the battle camera keys for both engines and V for Enhanced");

    expect(has(gameText, "Shift+F12") == enhanced && has(gameText, "hold to hide scene effects") == enhanced,
           "Only Enhanced offers the live effects comparison");
    auto key = [](SDL_Scancode code, bool down, SDL_Keymod mods, bool repeat = false) {
        SDL_Event e{};
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.scancode = code;
        e.key.mod = mods;
        e.key.down = down;
        e.key.repeat = repeat;
        return uiEvent(&e);
    };
    const unsigned revision = settingsRevision();
    const int blacks = sceneTrueBlacks();
    key(SDL_SCANCODE_F12, true, SDL_KMOD_NONE);
    expect(!sceneEffectsHidden(), "F12 alone stays with the art packs");
    key(SDL_SCANCODE_F12, false, SDL_KMOD_NONE);
    key(SDL_SCANCODE_F12, true, SDL_KMOD_SHIFT);
    expect(sceneEffectsHidden() == enhanced && sceneTrueBlacks() == blacks, "Shift+F12 preserves effects settings");
    key(SDL_SCANCODE_LSHIFT, false, SDL_KMOD_NONE);
    expect(!sceneEffectsHidden(), "Releasing Shift first restores the scene");
    key(SDL_SCANCODE_F12, true, SDL_KMOD_NONE, true);
    expect(!sceneEffectsHidden(), "A repeated F12 cannot restart the comparison");
    key(SDL_SCANCODE_F12, false, SDL_KMOD_NONE);
    key(SDL_SCANCODE_F12, true, SDL_KMOD_SHIFT);
    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    uiEvent(&lost);
    expect(!sceneEffectsHidden() && revision == settingsRevision(), "Focus loss ends comparison without settings writes");
    key(SDL_SCANCODE_F12, false, SDL_KMOD_NONE);
    settingsSet("effects_compare_key", "none");
    key(SDL_SCANCODE_F12, true, SDL_KMOD_SHIFT);
    expect(!sceneEffectsHidden(), "Comparison can be disabled");
    key(SDL_SCANCODE_F12, false, SDL_KMOD_NONE);
    settingsSet("effects_compare_key", "Ctrl+F12");
    key(SDL_SCANCODE_F12, true, SDL_KMOD_CTRL);
    expect(sceneEffectsHidden() == enhanced, "A custom key starts a comparison");
    key(SDL_SCANCODE_F12, false, SDL_KMOD_CTRL);
    expect(!sceneEffectsHidden(), "Releasing F12 first restores the scene");

    // Reconfigured settings.ini hotkeys show their live labels.
    settingsSet("perf_overlay_key", "F9");
    settingsSet("speed_key", "G");
    settingsSet("present_shader_next_key", "Ctrl+N");
    const std::string customText = drawRowText("Shortcuts");
    expect(has(customText, "| Ctrl+N, Ctrl+F5 |") && has(customText, "| G | toggle Battle speed") &&
               has(customText, "| F9 | performance overlay") && has(customText, "Ctrl+F12") == enhanced,
           ("Hotkeys > Shortcuts prints live reconfigured settings.ini hotkeys (" + customText + ")").c_str());

    // Disabled, rebound, or game-bound keys leave out what is off or unavailable
    // in both Hotkeys > Shortcuts and Second language's help.
    {
        const KeepSettings keepMore{"battle_speed_key", "battle_speed_button", "field_speed_key", "field_speed_button",
                                    "text_second_key", "text_second_button", "text_swap_key", "text_swap_button",
                                    "key_r2", "key_l2"};
        int r2 = -1, l2 = -1;
        for (int i = 0; i < PAD_BUTTONS; ++i) {
            if (strcmp(padButtonName(i), "r2") == 0) r2 = i;
            if (strcmp(padButtonName(i), "l2") == 0) l2 = i;
        }
        const SDL_Scancode origR2 = r2 >= 0 ? padKey(r2, 0) : SDL_SCANCODE_UNKNOWN;
        const SDL_Scancode origL2 = l2 >= 0 ? padKey(l2, 0) : SDL_SCANCODE_UNKNOWN;
        auto readSecondHelp = [] {
            HelpRow row{LANGUAGE, "", "Language", "", "", ""};
            HelpPage page{};
            ImGui::NewFrame();
            ImGui::SetNextWindowSize(ImVec2(800, 650));
            ImGui::Begin("Second language help test");
            opt::readHelp(drawSection, row, false, page);
            ImGui::End();
            ImGui::EndFrame();
            for (const auto& r : opt::readRows) {
                if (r.label == "Second language") return r.text;
            }
            return std::string();
        };

        // Speed button disabled or rebound, and speed_key disabled.
        settingsSet("speed_key", "none");
        settingsSet("battle_speed_key", "Tab");
        settingsSet("battle_speed_button", "none");
        settingsSet("field_speed_key", "none");
        settingsSet("field_speed_button", "l1+r1");
        const std::string speedText = drawRowText("Shortcuts");
        expect(!has(speedText, "toggle Battle speed and Field speed together") &&
                   has(speedText, "| Tab | in a battle: battle speed") &&
                   !has(speedText, "Select+R2") &&
                   has(speedText, "| L1+R1 | on the field and the world map: field speed"),
               ("Hotkeys > Shortcuts reflects battle/field speed button settings and omits off speed_key (" +
                speedText + ")")
                   .c_str());

        settingsSet("battle_speed_key", "none");
        settingsSet("field_speed_button", "none");
        const std::string speedOffText = drawRowText("Shortcuts");
        expect(!has(speedOffText, "in a battle: battle speed") &&
                   !has(speedOffText, "on the field and the world map: field speed"),
               ("Hotkeys > Shortcuts omits disabled battle and field speed rows (" + speedOffText + ")").c_str());

        // Second language help follows custom and disabled controls.
        settingsSet("text_second_key", "G");
        settingsSet("text_second_button", "l1");
        settingsSet("text_swap_key", "Alt+G");
        settingsSet("text_swap_button", "r1+triangle");
        const std::string customHelp = readSecondHelp();
        expect(has(customHelp, "G, L1") && has(customHelp, "Alt+G, R1+Triangle") &&
                   !has(customHelp, "R2") && !has(customHelp, "Ctrl+T") && !has(customHelp, "Select+Triangle"),
               ("Second language help names rebound controls (" + customHelp + ")").c_str());

        settingsSet("text_second_key", "none");
        settingsSet("text_second_button", "none");
        settingsSet("text_swap_key", "none");
        settingsSet("text_swap_button", "none");
        const std::string offHelp = readSecondHelp();
        expect(!offHelp.empty() && !has(offHelp, "hold ") && !has(offHelp, "R2") && !has(offHelp, "Select+Triangle") &&
                   !has(offHelp, "Ctrl+T") && !has(offHelp, "swap the two languages"),
               ("Second language help omits disabled hold and swap controls (" + offHelp + ")").c_str());

        // Keys bound to game actions yield to the game (pad.c) and are omitted from both lists.
        settingsUnset("text_second_key");
        settingsUnset("text_second_button");
        settingsUnset("text_swap_key");
        settingsUnset("text_swap_button");
        if (r2 >= 0 && l2 >= 0) {
            padSetKey(r2, 0, SDL_SCANCODE_T);
            padSetKey(l2, 0, SDL_SCANCODE_P);
            const std::string boundGameText = drawRowText("Shortcuts");
            const std::string boundHelp = readSecondHelp();
            expect(has(boundGameText, "| Select+Circle | photo mode") &&
                       !has(boundGameText, "P, Select+Circle") &&
                       has(boundGameText, "| R2 | held, while somebody speaks") &&
                       !has(boundGameText, "T, R2") &&
                       has(boundGameText, "| Select+Triangle | swap the two languages") &&
                       !has(boundGameText, "Ctrl+T"),
                   ("Hotkeys > Shortcuts omits game-bound P and T (" + boundGameText + ")").c_str());
            expect(has(boundHelp, "hold R2:") && !has(boundHelp, "T, R2") &&
                       has(boundHelp, "Press Select+Triangle to swap") && !has(boundHelp, "Ctrl+T"),
                   ("Second language help omits game-bound T (" + boundHelp + ")").c_str());
            // When R is bound to a game button, rewind falls back to End (rewindkey.c).
            padSetKey(r2, 0, SDL_SCANCODE_R);
            const std::string rewindFallbackText = drawRowText("Shortcuts");
            expect(has(rewindFallbackText, "| End, Select+L2 | held: rewind") &&
                       !has(rewindFallbackText, "| R, Select+L2 |") &&
                       !has(rewindFallbackText, "| F10, Select+L2 |"),
                   ("Hotkeys > Shortcuts shows End for rewind when R is bound to a game button (" +
                    rewindFallbackText + ")")
                       .c_str());
            padSetKey(l2, 0, SDL_SCANCODE_END);
            const std::string rewindPadOnlyText = drawRowText("Shortcuts");
            expect(has(rewindPadOnlyText, "| Select+L2 | held: rewind") &&
                       !has(rewindPadOnlyText, "| R, Select+L2 |") &&
                       !has(rewindPadOnlyText, "| End, Select+L2 |") &&
                       !has(rewindPadOnlyText, "| F10, Select+L2 |"),
                   ("Hotkeys > Shortcuts shows only Select+L2 for rewind when R and End are bound (" +
                    rewindPadOnlyText + ")")
                       .c_str());
            padSetKey(r2, 0, origR2);
            padSetKey(l2, 0, origL2);
            const std::string rewindDefaultText = drawRowText("Shortcuts");
            expect(has(rewindDefaultText, "| R, Select+L2 | held: rewind") &&
                       !has(rewindDefaultText, "| End, Select+L2 |") &&
                       !has(rewindDefaultText, "| F10, Select+L2 |"),
                   ("Hotkeys > Shortcuts restores R for rewind when R is unbound (" + rewindDefaultText + ")")
                       .c_str());
        }
    }

    expect(inOrder, "Controls > Hotkeys lists this menu's keys, then the game's");
    opt::clearSubmenu(CONTROLS);
}

// No row of Controls > Hotkeys takes the cursor: Up and Down scroll it by a page, and the description (and the full
// page of the help) is of the table in view.
void checkHotkeysDescription() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_font_scale", "menu_scale"};
    settingsSet("menu_mode", "simple"); // (both rows are there too)
    settingsUnset("menu_font_scale");
    settingsUnset("menu_scale");
    withMenuWindow([](SDL_Window* window) {
        const SectionList list{{window, {}}};
        auto settle = [&] {
            for (int i = 0; i < 60; ++i) list.draw();
        };
        const int previousLanguage = l10nLanguage();
        for (const auto& [width, height] : {std::pair(1920, 1080), std::pair(1280, 800), std::pair(960, 720)}) {
            SDL_SetWindowSize(window, width, height);
            for (int code = 0; code < l10nLanguageCount(); ++code) {
                const std::string language = l10nLanguageCode(code);
                if (language != "en" && language != "de" && language != "ja") continue;
                l10nSetLanguage(code);
                const std::string size = language + " at " + std::to_string(width) + "x" + std::to_string(height);
                const std::string menuKeys = tr("The keys and buttons that navigate this menu.");
                const std::string gameKeys = tr("Hotkeys and button chords that work while the game runs.");
                list.open();
                list.openPage(CONTROLS);
                opt::openCategory(CONTROLS, "Hotkeys");
                settle();
                const ImGuiWindow* page = GImGui->NavWindow;
                expect(page && page->Scroll.y == 0 && page->ScrollMax.y > 0 && searchTestHelpBoxText() == menuKeys,
                       ("Hotkeys opens with this menu's keys and their description (" + size + ")").c_str());
                if (!page) continue;
                // Down to the end: this menu's keys, then the game's.
                int pages = 0;
                bool right = true, game = false;
                while (page->Scroll.y < page->ScrollMax.y - 1 && pages < 20) {
                    list.down();
                    settle();
                    const std::string text = searchTestHelpBoxText();
                    right &= text == gameKeys || (!game && text == menuKeys);
                    game |= text == gameKeys;
                    ++pages;
                }
                expect(right && game && pages < 20,
                       ("Hotkeys scrolled to its end describes the game's shortcuts (" + size + ")").c_str());
                list.help();
                settle();
                const HelpPage* full = searchTestHelpPage();
                expect(full && full->name == tr("Shortcuts"), ("H opens the shortcuts' help there (" + size + ")").c_str());
                list.escape();
                settle();
                // Back at the top: this menu's again.
                for (int i = 0; i < pages + 1; ++i) {
                    list.up();
                    settle();
                }
                expect(page->Scroll.y == 0 && searchTestHelpBoxText() == menuKeys,
                       ("Hotkeys back at its top describes this menu's keys (" + size + ")").c_str());
                // From Search, whose query had the cursor: the shortcuts, scrolled to, and their description. Search is
                // a short page then, and the tables of this one are new: the same place again once it is laid out.
                opt::opened(false);
                list.openPage(SEARCH);
                settle();
                float at[2];
                bool theirs = true;
                for (float& y : at) {
                    jumpToRow({CONTROLS, "", "", "Hotkeys", "Shortcuts", "", "", ""}, [&] { list.draw(); });
                    settle();
                    y = page->Scroll.y;
                    theirs &= opt::inCategory(CONTROLS) && searchTestHelpBoxText() == gameKeys;
                }
                expect(theirs, ("Hotkeys opened from Search at the shortcuts describes them (" + size + ")").c_str());
                expect(at[0] > 0 && fabsf(at[0] - at[1]) < 1,
                       ("and has them in view (" + size + ": " + std::to_string(at[0]) + ", " + std::to_string(at[1]) + ")").c_str());
            }
        }
        l10nSetLanguage(previousLanguage);
        opt::opened(false);
        resetSearchTestMenu();
    });
}

// Bound menu keys (Backspace for Select, Space mapped to R2) must count for
// second-language holds and closing the dialogue backlog without leaking into
// F1 menu navigation.
void checkBoundMenuKeyHolds() {
    using namespace menu;
    const KeepSettings keep{"text_second_button", "text_second_key", "key_r2"};
    int r2 = -1;
    for (int i = 0; i < PAD_BUTTONS; ++i) {
        if (strcmp(padButtonName(i), "r2") == 0) r2 = i;
    }
    expect(r2 >= 0, "find r2 button index");
    if (r2 < 0) return;
    const SDL_Scancode origR2 = padKey(r2, 0);
    auto sendKey = [](SDL_Scancode code, bool down) {
        SDL_Event e{};
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.scancode = code;
        e.key.down = down;
        uiEvent(&e);
    };

    // Select bound to Backspace (default) holding the second-language line.
    settingsSet("text_second_button", "select");
    settingsSet("text_second_key", "none");
    sendKey(SDL_SCANCODE_BACKSPACE, true);
    expect(secondTextControlHeld(), "Backspace holds text_second_button=select");
    sendKey(SDL_SCANCODE_BACKSPACE, false);
    expect(!secondTextControlHeld(), "releasing Backspace ends text_second_button=select");

    // R2 mapped to Space holding the default second-language button.
    settingsSet("text_second_button", "r2");
    padSetKey(r2, 0, SDL_SCANCODE_SPACE);
    sendKey(SDL_SCANCODE_SPACE, true);
    expect(secondTextControlHeld(), "Space mapped to R2 holds text_second_button=r2");
    sendKey(SDL_SCANCODE_SPACE, false);
    expect(!secondTextControlHeld(), "releasing Space ends text_second_button=r2");
    padSetKey(r2, 0, origR2);

    // Backspace + Z (default Select + Square) opens the backlog without
    // immediately closing it, and a fresh Backspace + Z closes it.
    backlogOpened();
    auto backlogFrame = [] {
        ImGui::NewFrame();
        skin::beginFrame();
        const bool close = drawBacklog();
        skin::endFrame(0);
        ImGui::EndFrame();
        return close;
    };
    sendKey(SDL_SCANCODE_BACKSPACE, true);
    sendKey(SDL_SCANCODE_Z, true);
    expect(!backlogFrame(), "opening Backspace+Z hold does not close the backlog");
    expect(!backlogFrame(), "continued Backspace+Z hold stays open");
    sendKey(SDL_SCANCODE_BACKSPACE, false);
    sendKey(SDL_SCANCODE_Z, false);
    expect(!backlogFrame(), "releasing Backspace+Z keeps the backlog open");
    sendKey(SDL_SCANCODE_BACKSPACE, true);
    sendKey(SDL_SCANCODE_Z, true);
    expect(backlogFrame(), "fresh Backspace+Z closes the backlog");
    sendKey(SDL_SCANCODE_BACKSPACE, false);
    sendKey(SDL_SCANCODE_Z, false);

    // Menu navigation still keeps keyboardOwn keys out of ImGui gamepad events
    // (Backspace must not trigger Select/help in F1).
    withMenuWindow([](SDL_Window* window) {
        openControlsForKeyCapture(window);
        auto draw = [&] { return searchTestToggleFrame(window); };
        const opt::Spec& zone = *opt::findSpec("pad_stick_deadzone");
        jumpToRow({CONTROLS, "", "", "Controller", zone.label, "", "", ""}, draw);
        pushKey(window, SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, true);
        draw();
        expect(!searchTestHelpPage(), "Backspace does not trigger Select help navigation in F1");
        pushKey(window, SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, false);
        draw();
        opt::opened(false);
        resetSearchTestMenu();
    });
}

// Two quick cursor moves while smooth scrolling is still gliding: scrollToBlock must judge
// visibility against smooth.target, not the transient w->Scroll.y, or the second row ends up
// out of sight once the glide finishes.
void checkScrollToBlockTarget() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const KeepSettings keep{"menu_mode", "menu_font_scale", "menu_scale"};
        settingsSet("menu_mode", "advanced");
        settingsUnset("menu_font_scale");
        settingsUnset("menu_scale");
        SDL_SetWindowSize(window, 1280, 800);
        openControlsForKeyCapture(window);
        opt::openCategory(CONTROLS, "Button bindings");
        auto draw = [&](int n = 1) {
            for (int i = 0; i < n; ++i) searchTestToggleFrame(window);
        };
        draw(4);
        ImGuiContext& g = *GImGui;
        ImGuiWindow* pane = g.NavWindow;
        expect(pane && pane->ScrollMax.y > 100.0f, "Button bindings is a long scrollable page at 1280x800");
        if (pane) {
            const ImGuiID first = bindingBoxId("keys", 0, 0);
            const ImGuiID second = bindingBoxId("keys", 1, 0);
            const ImGuiID penult = bindingBoxId("keys", PAD_BUTTONS - 2, 0);
            const ImGuiID last = bindingBoxId("keys", PAD_BUTTONS - 1, 0);
            auto inView = [&](ImGuiID id) {
                const ImRect box = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
                return g.NavWindow == pane && g.NavId == id && g.NavIdIsAlive &&
                       box.Min.y >= pane->InnerClipRect.Min.y - 1.0f &&
                       box.Max.y <= pane->InnerClipRect.Max.y + 1.0f;
            };

            // Top -> last row -> one frame later second row -> settle 60 frames: second row stays in view.
            ImGui::SetNavID(first, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw(60);
            ImGui::SetNavID(last, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw(1);
            ImGui::SetNavID(second, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw(60);
            expect(inView(second), "moving to last row then one frame later to second row keeps second row in view");

            // Bottom -> first row -> one frame later second-to-last row -> settle 60 frames: it stays in view.
            ImGui::SetNavID(last, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw(60);
            ImGui::SetNavID(first, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw(1);
            ImGui::SetNavID(penult, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
            draw(60);
            expect(inView(penult), "moving to first row then one frame later to second-to-last row keeps it in view");
        }
        opt::opened(false);
        resetSearchTestMenu();
    });
}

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
        for (int page = WIZARD_STEPS; page < WIZARD_PAGES; ++page) {
            showSetupSection(page);
            list.draw();
            expect(list.draw() == page && reads(tr(wizardStepNames[page])), "each wizard submenu keeps its own page");
            list.key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            expect(list.draw() == wizardParent(page) && !searchTestClosing(), "Back returns to the parent setup step");
            list.draw();
            list.confirm();
            expect(list.draw() == page, "the focused Open button returns to exactly that submenu");
            list.key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE);
            list.draw();
        }
        opt::opened(false);
        resetSearchTestMenu();
    });
}

// What a bug report lists of the settings (opt::changedList): the preset in use, the changed settings it does not set,
// and never a path, a file, a key or a name. Run last: it puts every setting back to its default.
void checkChangedList() {
    using namespace menu;
    auto restore = [] {
        for (const opt::Spec& s : opt::table()) {
            if (s.isChanged() || (s.tracked && settingsGet(s.key.c_str()) != nullptr)) restoreSetting(s);
        }
    };
    auto set = [](const char* key, int value) {
        const opt::Spec* s = opt::findSpec(key);
        s->set(s->arg, value);
    };
    auto listed = [](const char* preset, const std::vector<std::string>& want, const char* about) {
        std::vector<std::string> got;
        const std::string name = opt::changedList(got);
        if (name != preset || got != want) {
            printf("  preset \"%s\"\n", name.c_str());
            for (const std::string& s : got) printf("  %s\n", s.c_str());
        }
        expect(name == preset && got == want, about);
    };
    // (The Enhanced engine starts with all that Enhanced 60 Hz sets.)
    const char* start = engineThis() == ENGINE_ENHANCED ? "Enhanced 60 Hz" : "";
    restore();
    listed(start, {}, "changed settings: none at the defaults");
    settingsSet("disc2", "/home/player/disc 2.cue");
    settingsSet("bios", "/home/player/bios.bin");
    settingsSet("speed_key", "F9");
    settingsSet("ui_language", "ja");
    listed(start, {}, "changed settings: files, keys and the language are not listed");

    presentSetAspectText("21:9");
    set("scene_msaa", 2);              // the table's number for 4x
    set("texture_anisotropy", 3);      // ... for 8x
    set("display_lock_tolerance", 20); // ... for 0.20 Hz
    set("difficulty", 1);
    settingsSet("volume", "+55"); // no number as settings.ini writes one: the table's
    expect(portraitPackSelect("players-own") == 1, "choose a portrait pack's set");
    settingsSet("present_shader_dir", "/home/player/shaders");
    listed(start, {"aspect=21:9", "scene_msaa=4", "texture_anisotropy=8", "display_lock_tolerance=0.20",
                   "portrait_set=(custom)", "present_shader_dir=(custom)", "volume=55", "difficulty=hard"},
           "changed settings: as settings.ini has them, a path or a name left out");

    expect(opt::applyPresetNamed("Crisp Widescreen"), "apply a built-in preset");
    const std::vector<std::string> beside = {"scene_msaa=4", "texture_anisotropy=8", "display_lock_tolerance=0.20",
                                             "portrait_set=(custom)", "present_shader_dir=(custom)", "volume=55",
                                             "difficulty=hard"};
    listed("Crisp Widescreen", beside, "changed settings: with a preset, those it does not set");
    opt::saveMySetup();
    listed("Crisp Widescreen", beside, "changed settings: My setup does not hide them");
    settingsUnset("preset_mine");

    const std::string report = diagnosticsReport();
    expect(report.rfind("Xenogears port diagnostic report v2\nrelease=", 0) == 0 && report.back() == '\n',
           "a bug report's text starts and ends as one");
    for (const char* line : {"\npreset=Crisp Widescreen\nsettings_changed=scene_msaa=4;texture_anisotropy=8;", "\nos=",
                             "\ngpu_driver=\n", "\nrelease_kind=", "\ndisc_cooked=0\n", "\ndisc_modified=0\n"}) {
        const bool found = report.find(line) != std::string::npos;
        if (!found) printf("  no \"%s\" in:\n%s\n", line, report.c_str());
        expect(found, "a bug report's text has its lines");
    }
    expect(report.find("player") == std::string::npos, "a bug report's text holds no path or name of the player's");
    restore();
}

void checkRequestExtras() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const KeepSettings keep{"menu_mode", "menu_reopen"};
        settingsSet("menu_mode", "full");
        auto draw = [&] { return searchTestToggleFrame(window); };
        auto f1 = [&] {
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, true);
            const int section = draw();
            pushKey(window, SDL_SCANCODE_F1, SDLK_F1, false);
            expect(draw() == section, "F1 release leaves the menu as it was");
            return section;
        };
        auto arena = [&] {
            return draw() == EXTRAS && searchTestOpened() && searchTestExtrasTarget() == "battle-arena";
        };

        resetSearchTestMenu();
        uiRequestExtras(nullptr);
        uiRequestExtras("");
        expect(draw() == -1 && !uiTextSwapBlocked(), "a missing Extras id queues nothing");
#ifdef XG_UI_SEARCH_SHADER_PROBE
        engines.online = true;
        uiRequestExtras("battle-arena");
        engines.online = false;
        expect(draw() == -1 && !uiTextSwapBlocked(), "an online Extras request stays ignored after disconnect");
#endif
        for (int reopen : {1, 0}) {
            settingsSetInt("menu_reopen", reopen);
            resetSearchTestMenu();
            expect(f1() == SAVES && !searchTestOpened(), "F1 starts at the list");
            showSetupSection(DISPLAY);
            expect(draw() == DISPLAY && searchTestOpened(), "open the Display pane before the arena");
            uiRequestExtras("gallery");
            expect(draw() == DISPLAY && searchTestExtrasTarget().empty(), "an open menu ignores an Extras request");
            expect(f1() == -1 && draw() == -1, "no ignored request opens after F1 closes the menu");

            char id[] = "battle-arena";
            uiRequestExtras(id);
            id[0] = 'X';
            expect(!uiIsOpen() && uiTextSwapBlocked() && arena(), "the next frame opens the copied arena id");
            uiRequestExtras("gallery");
            expect(arena(), "an open arena keeps its original target");
            expect(f1() == -1 && !uiTextSwapBlocked(), "closing the requested page leaves no request");
            expect(f1() == (reopen ? DISPLAY : SAVES) && searchTestOpened() == (reopen != 0) &&
                       searchTestExtrasTarget().empty(),
                   reopen ? "F1 resumes Display after the arena" : "F1 returns to the list after the arena");
            expect(f1() == -1, "close F1 before the next request");
        }

        settingsSetInt("menu_reopen", 1);
        resetSearchTestMenu();
        uiRequestExtras("battle-arena");
        uiRequestBacklog();
        expect(draw() == SAVES && !searchTestOpened() && searchTestExtrasTarget().empty() &&
                   ImGui::FindWindowByName("##backlog") != nullptr,
               "the backlog opens first without the Extras target");
        uiRequestBacklog();
        expect(draw() == -1 && uiTextSwapBlocked(), "the request still waits when the backlog closes");
        searchTestOpenAs(true, false, false);
        expect(searchTestExtrasTarget().empty(), "setup leaves the waiting target alone");
        searchTestOpenAs(false, false, true);
        expect(searchTestExtrasTarget().empty(), "a question leaves the waiting target alone");
        expect(arena(), "the next ordinary frame opens the waiting arena page");
        expect(f1() == -1 && f1() == SAVES && !searchTestOpened(), "a fresh F1 still starts at the list");
        resetSearchTestMenu();
    });
}

// F1 Search indexes Extras pages (in both Simple and Advanced, never online)
// and choosing a match sets EXTRAS opened with the exact extrasTarget.
void checkExtrasSearch() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "menu_mouse", "treasure_shortcut", "treasure_show_names"};
    settingsSetInt("treasure_shortcut", 0); // The viewer itself remains available.
    const std::string previousQuery = opt::query;
    const bool previousChangedOnly = opt::changedOnly;
    settingsSetInt("menu_reopen", 0);
    opt::changedOnly = false;

    const struct {
        const char* query;
        const char* group;
        const char* label;
        const char* target;
        bool firstByEnter;
    } cases[] = {
        {"jukebox", "Media", "Jukebox", "jukebox", true},
        {"bestiary", "Reference", "Bestiary", "bestiary", true},
        {"treasure", "Reference", "Treasure", "treasure", true},
        {"extras treasure", "Reference", "Treasure", "treasure", true},
        {"unfound", "Reference", "Show unfound item names", "treasure", true},
        {"spoilers", "Reference", "Show unfound item names", "treasure", true},
        {"extras hidden items", "Reference", "Show unfound item names", "treasure", true},
        {"party sprites", "Visual library", "Party sprites", "visuals/party", true},
        {"battle gear models", "Visual library", "Battle Gear models", "visuals/battle-models", true},
        {"map viewer", "Visual library", "Map viewer", "visuals/maps", true},
        {"attack viewer", "Visual library", "Attack viewer", "visuals/battle", true},
        {"gallery pictures", "Movies and pictures", "Pictures", "gallery/pictures", true},
        {"scenes", "Movies and pictures", "Scenes", "gallery/scenes", true},
        {"area completion", "Reference", "Treasure", "treasure", false},
        {"chests", "Reference", "Treasure", "treasure", false},
        {"gifts", "Reference", "Treasure", "treasure", false},
        {"percentage", "Reference", "Treasure", "treasure", false},
        {"movies", "Media", "Movies and pictures", "gallery", false},
        {"movies and pictures", "Media", "Movies and pictures", "gallery", true},
        {"minigames", "Minigames", "Minigames", "minigames", true},
        {"boss gauntlet", "Battle modes", "Boss gauntlet", "boss-gauntlet", true},
        {"debug menu", "", "Debug menu", "debug-menu", true},
    };

    for (const char* mode : {"simple", "advanced"}) {
        const std::string in = std::string(mode) + ": ";
        settingsSet("menu_mode", mode);
        opt::opened(false);
        for (const auto& c : cases) {
            frame(SEARCH, c.query);
            const auto found = std::find_if(opt::searchTestMatches.begin(), opt::searchTestMatches.end(),
                                            [&](const opt::Target& t) {
                                                return t.section == EXTRAS && t.group == c.group &&
                                                       t.label == c.label && t.extrasTarget == c.target;
                                            });
            expect(found != opt::searchTestMatches.end(),
                   (in + "Search \"" + c.query + "\" finds Extras > " + c.group + " > " + c.label +
                    " (target " + c.target + ")")
                       .c_str());
        }
        frame(SEARCH, "extras");
        expect(std::count_if(opt::searchTestMatches.begin(), opt::searchTestMatches.end(),
                             [](const opt::Target& t) { return t.section == EXTRAS && t.extrasTarget.find("visuals/") == 0; }) == 19,
               (in + "Extras includes the individual Visual library pages").c_str());
        expect(std::count_if(opt::searchTestMatches.begin(), opt::searchTestMatches.end(),
                             [](const opt::Target& t) { return t.section == EXTRAS && t.extrasTarget.find("gallery/") == 0; }) == 3,
               (in + "Extras includes each Movies and pictures tab").c_str());
        // Only changed excludes viewer links but includes settings changed inside Extras.
        opt::changedOnly = true;
        frame(SEARCH, "jukebox");
        expect(opt::searchTestMatches.empty(), (in + "Only changed excludes Extras pages").c_str());
        settingsSetInt("treasure_show_names", 1);
        opt::invalidateSearchIndex();
        frame(SEARCH, "");
        expect(!opt::indexReady && std::any_of(opt::searchTestMatches.begin(), opt::searchTestMatches.end(),
                   [](const opt::Target& t) { return t.extrasTarget == "treasure"; }),
               (in + "Only changed opens the Treasure setting without building a search index").c_str());
        frame(SEARCH, "spoilers");
        expect(matched(EXTRAS, "Reference", "Show unfound item names") &&
                   !matched(GAMEPLAY, "Treasure", "Show unfound item names"),
               (in + "Only changed finds the single Treasure switch in Extras").c_str());
        HelpPage page;
        const HelpRow setting{EXTRAS, "", "Reference", "Show unfound item names", "treasure_show_names", "Treasure"};
        ImGui::NewFrame();
        ImGui::Begin("Settings");
        opt::readHelp(drawSection, setting, false, page);
        expect(page.changed && !page.lines.empty(), (in + "Help on the Treasure result describes its setting").c_str());
        opt::readHelp(drawSection, setting, true, page);
        ImGui::End();
        ImGui::EndFrame();
        expect(!settingsBool("treasure_show_names", 0), (in + "Reset from Search restores hidden names").c_str());
        frame(SEARCH, "unfound");
        expect(opt::searchTestMatches.empty(), (in + "Only changed hides the default Treasure switch").c_str());
        opt::changedOnly = false;
    }

    // Pressing Enter in Search opens EXTRAS with the exact extrasTarget.
    withMenuWindow([&](SDL_Window* window) {
        auto draw = [&] { return searchTestMenuFrame(window); };
        auto press = [&](SDL_Scancode sc, SDL_Keycode key) {
            for (bool down : {true, false}) {
                pushKey(window, sc, key, down);
                draw();
            }
        };
        auto typeQuery = [&](const char* q) {
            activateSearchQuery(window);
            SDL_Event text{};
            text.type = SDL_EVENT_TEXT_INPUT;
            text.text.windowID = SDL_GetWindowID(window);
            text.text.text = q;
            expect(SDL_PushEvent(&text), "queue SDL text input for Extras search");
            draw();
        };
        for (const auto& c : cases) {
            if (!c.firstByEnter) continue;
            opt::opened(false);
            settingsSet("menu_mode", "advanced");
            typeQuery(c.query);
            press(SDL_SCANCODE_RETURN, SDLK_RETURN);
            const int section = draw();
            expect(section == EXTRAS && searchTestOpened() && searchTestExtrasTarget() == c.target,
                   (std::string("Enter on Search \"") + c.query + "\" opens Extras at " + c.target +
                    " (got section=" + std::to_string(section) + " opened=" + std::to_string(searchTestOpened()) +
                    " target='" + searchTestExtrasTarget() + "')")
                       .c_str());
        }
        // Navigating down to "Movies and pictures" in Search "movies" and choosing Open opens gallery.
        opt::opened(false);
        settingsSet("menu_mode", "advanced");
        typeQuery("movies");
        bool landed = false;
        for (int step = 0; step < 30; ++step) {
            press(SDL_SCANCODE_DOWN, SDLK_DOWN);
            if (step == 0) applySearchTextInput(window);
            if (searchTestHelpBoxText().find(tr("Movies, portraits, event pictures and cutscenes")) != std::string::npos) {
                landed = true;
                break;
            }
        }
        expect(landed, "Down in Search \"movies\" reaches Movies and pictures");
        if (landed) {
            press(SDL_SCANCODE_RETURN, SDLK_RETURN);
            const int section = draw();
            expect(section == EXTRAS && searchTestOpened() && searchTestExtrasTarget() == "gallery",
                   ("Choosing Movies and pictures in Search \"movies\" opens Extras at gallery (got target='" +
                    searchTestExtrasTarget() + "')")
                       .c_str());
        }
        opt::opened(false);
        resetSearchTestMenu();
    });

#ifdef XG_UI_SEARCH_SHADER_PROBE
    // Online sessions hide Extras from Search.
    engines.online = true;
    opt::opened(false);
    frame(SEARCH, "jukebox");
    expect(opt::searchTestMatches.empty(), "online session hides Extras from Search");
    engines.online = false;
    opt::opened(false);
#endif

    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    opt::changedOnly = previousChangedOnly;
}

// Save states hints put a plain "what is a save state" sentence up front and adapt shortcuts
// across keyboard, gamepad with Save state buttons on, and gamepad with Save state buttons off.
void checkSaveStatesHints() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "menu_reopen", "state_buttons"};
    const int previousButtons = stateButtonsOn();
    const std::string previousQuery = opt::query;
    settingsSet("menu_mode", "advanced");
    settingsSetInt("menu_reopen", 0);
    withMenuGamepad("Save states hints probe", [](SDL_Window* window, SDL_Joystick* joystick) {
        const HelpKeys list{{{window, {}}}, joystick};
        auto has = [](const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; };
        auto hasNoFKeys = [&](const std::string& text) {
            return !has(text, "F7") && !has(text, "F8") && !has(text, "F9");
        };
        const char* const intro = "A save state saves the game at any moment; loading it goes right back there.";
        const auto readRow = [&](const char* label) -> std::string {
            HelpPage page;
            HelpRow row;
            row.section = SAVES;
            row.group = "Save states";
            row.label = label;
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();
            opt::readHelp(drawSection, row, false, page);
            ImGui::EndFrame();
            std::string text;
            for (const PreviewLine& line : page.lines) {
                if (!text.empty()) text += "\n";
                text += line.name;
                if (!line.value.empty()) text += " " + line.value;
            }
            return text;
        };

        SDL_SetWindowSize(window, 1280, 800);

        // 1. Keyboard mode: plain intro up front + F7/F8/F9/Shift+F7/Shift+F8/Shift+F9.
        stateButtonsSet(0);
        list.open();
        list.key(SDL_SCANCODE_DOWN, SDLK_DOWN);
        list.openPage(SAVES);
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string kbGridHelp = searchTestHelpBoxText();
        expect(!menuUsesPad(), "keyboard input puts Save states in keyboard mode");
        expect(has(kbGridHelp, intro) && has(kbGridHelp, "F7") && has(kbGridHelp, "F8") && !has(kbGridHelp, "Select+R1"),
               ("Save states grid on keyboard shows intro and F7/F8 (" + kbGridHelp + ")").c_str());
        list.up(); // move from slot grid up to New save
        for (int i = 0; i < 3; ++i) list.draw();
        const std::string kbNewHelp = searchTestHelpBoxText();
        expect(kbNewHelp.rfind(intro, 0) == 0 && has(kbNewHelp, "F7") && has(kbNewHelp, "F8") &&
                   has(kbNewHelp, "F9") && has(kbNewHelp, "Shift+F9") && has(kbNewHelp, "Shift+F7") &&
                   has(kbNewHelp, "Shift+F8") && !has(kbNewHelp, "Select+R1"),
               ("Save states New save on keyboard leads with intro and keeps F7-F9 (" + kbNewHelp + ")").c_str());
        const std::string kbLastLoad = readRow("Last load");
        const std::string kbLastSave = readRow("Last save");
        expect(has(kbLastLoad, "Shift+F8") && has(kbLastSave, "Shift+F7"),
               ("Save states Last load and Last save keep Shift+F8 and Shift+F7 on keyboard (" + kbLastLoad + " | " +
                kbLastSave + ")")
                   .c_str());

        // 2. Gamepad + state_buttons=1: intro + Select+R1/Select+L1, no F7-F9, no "Turn on Save state buttons".
        stateButtonsSet(1);
        list.open();
        list.openPage(SAVES);
        for (int i = 0; i < 4; ++i) list.draw();
        list.tap({"D-pad right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT, true});
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string padOnGridHelp = searchTestHelpBoxText();
        expect(menuUsesPad(), "gamepad input puts Save states in gamepad mode");
        expect(has(padOnGridHelp, intro) && has(padOnGridHelp, "Select+R1") && has(padOnGridHelp, "Select+L1") &&
                   !has(padOnGridHelp, "Turn on Save state buttons") && hasNoFKeys(padOnGridHelp),
               ("Save states grid on gamepad with state_buttons=1 names Select+R1/Select+L1 without F7-F9 (" +
                padOnGridHelp + ")")
                   .c_str());
        list.tap({"D-pad up", SDL_GAMEPAD_BUTTON_DPAD_UP, true});
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string padOnNewHelp = searchTestHelpBoxText();
        expect(padOnNewHelp.rfind(intro, 0) == 0 && has(padOnNewHelp, "Select+R1") && has(padOnNewHelp, "Select+L1") &&
                   !has(padOnNewHelp, "Turn on Save state buttons") && hasNoFKeys(padOnNewHelp),
               ("Save states New save on gamepad with state_buttons=1 names Select+R1/Select+L1 without F7-F9 (" +
                padOnNewHelp + ")")
                   .c_str());
        const std::string padOnLastLoad = readRow("Last load");
        const std::string padOnLastSave = readRow("Last save");
        expect(menuUsesPad() && has(padOnLastLoad, "Loading a state keeps") && hasNoFKeys(padOnLastLoad) &&
                   has(padOnLastSave, "A save over a slot keeps") && hasNoFKeys(padOnLastSave),
               "Save states Last load and Last save omit F7-F9 on gamepad with state_buttons=1");

        // 3. Gamepad + state_buttons=0: intro + prompt to turn on Save state buttons for Select+R1/Select+L1, no F7-F9.
        stateButtonsSet(0);
        list.open();
        list.openPage(SAVES);
        for (int i = 0; i < 4; ++i) list.draw();
        list.tap({"D-pad right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT, true});
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string padOffGridHelp = searchTestHelpBoxText();
        expect(has(padOffGridHelp, intro) && has(padOffGridHelp, "Save state buttons") &&
                   has(padOffGridHelp, "Select+R1") && has(padOffGridHelp, "Select+L1") && hasNoFKeys(padOffGridHelp),
               ("Save states grid on gamepad with state_buttons=0 points to Save state buttons without F7-F9 (" +
                padOffGridHelp + ")")
                   .c_str());
        list.tap({"D-pad up", SDL_GAMEPAD_BUTTON_DPAD_UP, true});
        for (int i = 0; i < 4; ++i) list.draw();
        const std::string padOffNewHelp = searchTestHelpBoxText();
        expect(padOffNewHelp.rfind(intro, 0) == 0 && has(padOffNewHelp, "Turn on Save state buttons") &&
                   has(padOffNewHelp, "Select+R1") && has(padOffNewHelp, "Select+L1") && hasNoFKeys(padOffNewHelp),
               ("Save states New save on gamepad with state_buttons=0 points to Save state buttons without F7-F9 (" +
                padOffNewHelp + ")")
                   .c_str());
        const std::string padOffLastLoad = readRow("Last load");
        const std::string padOffLastSave = readRow("Last save");
        expect(menuUsesPad() && has(padOffLastLoad, "Loading a state keeps") && hasNoFKeys(padOffLastLoad) &&
                   has(padOffLastSave, "A save over a slot keeps") && hasNoFKeys(padOffLastSave),
               "Save states Last load and Last save omit F7-F9 on gamepad with state_buttons=0");

        // Rebuilding Search while a gamepad is active still indexes the keyboard save-state shortcuts.
        opt::invalidateSearchIndex();
        auto searchInPad = [&](const char* q) {
            opt::searchTestMatches.clear();
            snprintf(opt::query, sizeof opt::query, "%s", q);
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowSize(ImVec2(800, 650));
            ImGui::Begin("Settings");
            drawSection(SEARCH);
            ImGui::End();
            ImGui::EndFrame();
        };
        searchInPad("Shift+F9");
        expect(menuUsesPad() && matched(SAVES, "Save states", "New save"),
               "Search rebuilt in gamepad mode still indexes Shift+F9 -> New save");
        searchInPad("Shift+F8");
        expect(matched(SAVES, "Save states", "Last load"),
               "Search rebuilt in gamepad mode still indexes Shift+F8 -> Last load");
        searchInPad("Shift+F7");
        expect(matched(SAVES, "Save states", "Last save"),
               "Search rebuilt in gamepad mode still indexes Shift+F7 -> Last save");

        opt::opened(false);
        resetSearchTestMenu();
    });
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    stateButtonsSet(previousButtons);
}

// The setup's folder search lists every edition it found, and no two of them by the same name.
void checkFoundImageNames() {
    using namespace menu;
    discSetupOpened("US", true, true);
    auto image = [](const std::string& path, int disc, const char* mod) {
        CdSetupImage out = {};
        snprintf(out.path, sizeof out.path, "%s", path.c_str());
        snprintf(out.info.region, sizeof out.info.region, "US");
        out.info.disc = disc;
        out.info.mod = mod;
        return out;
    };
    // Both discs of an edition: `first` with its "1" the second one's "2".
    auto edition = [&](std::vector<CdSetupImage>& list, std::string first, const char* mod) {
        list.push_back(image(first, 1, mod));
        first[first.rfind('1')] = '2';
        list.push_back(image(first, 2, mod));
    };
    auto check = [](const char* what, const std::vector<std::string>& got, const std::vector<std::string>& want) {
        std::string listed;
        for (const std::string& name : got) listed += (listed.empty() ? "" : ", ") + name;
        expect(got == want, (std::string(what) + " (" + listed + ")").c_str());
    };

    std::vector<CdSetupImage> one, together, apart, alike, many;
    edition(one, "/t/mods/a-cd1.cue", "Some mod");
    check("a translation found once has its plain name", searchTestTranslationNames(one), {"Some mod"});
    edition(together, "/t/mods/a-cd1.cue", "Some mod");
    edition(together, "/t/mods/b-cd1.cue", "Some mod");
    check("two editions in one folder are told apart by their files", searchTestTranslationNames(together),
          {"Some mod (a-cd1)", "Some mod (b-cd1)"});
    edition(apart, "/t/x/a-cd1.cue", "Some mod");
    edition(apart, "/t/y/a-cd1.cue", "Some mod");
    check("two editions in folders of their own are told apart by those", searchTestTranslationNames(apart),
          {"Some mod (x)", "Some mod (y)"});
    edition(alike, "/t/x/Alpha/Disc 1.cue", nullptr);
    edition(alike, "/t/y/Alpha/Disc 1.cue", nullptr);
    check("the same files in folders of one name take the folder above too", searchTestTranslationNames(alike),
          {"Disc 1 (x/Alpha)", "Disc 1 (y/Alpha)"});
    std::vector<std::string> wanted;
    for (int i = 0; i < 40; i++) {
        const std::string name = "text" + std::to_string(100 + i);
        edition(many, "/t/" + name + "/" + name + "-cd1.cue", nullptr);
        wanted.push_back(name + "-cd1");
    }
    check("a folder of forty translations lists all of them", searchTestTranslationNames(many), wanted);

    std::vector<CdSetupImage> discs = together;
    edition(discs, "/t/us/Disc 1.cue", nullptr);
    check("starting discs of one folder are told apart by their files", searchTestStartingNames(discs),
          {"US Disc 1: Some mod (a-cd1)", "US Disc 2: Some mod (a-cd2)", "US Disc 1: Some mod (b-cd1)",
           "US Disc 2: Some mod (b-cd2)", "US Disc 1: Disc 1.cue", "US Disc 2: Disc 2.cue"});
    discSetupOpened("", false, false);
}

// Pre-game startup menu pages: Presets omits the duplicate Show setup at launch row, and Discs uses
// Disc folder / Starting disc / Other disc without the duplicate Engine row.
void checkPreGameSetupPages() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "achievements", "japanese_battle_voices", "update_check"};
    settingsSet("update_check", "off");
    settingsSet("menu_mode", "advanced");
    settingsSet("achievements", "off");
    checkFoundImageNames();
    discSetupOpened("US", true, true);
    auto drawSetupText = [](int section, bool wizard = false) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(800, 650));
        ImGui::Begin("Setup");
        ImGui::LogToBuffer();
        drawSetupSection(section, wizard);
        const std::string text = spaced(GImGui->LogBuffer.c_str());
        ImGui::LogFinish();
        ImGui::End();
        ImGui::EndFrame();
        return text;
    };
    auto has = [](const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; };

    // Closed combos draw their previews through the skin. ImGui logs
    // the label and hint, so check the selected option at its source.
    auto updatesOff = [&](const std::string& page) {
        const auto* spec = opt::findSpec("update_check");
        if (!spec || !spec->names || !has(page, spec->label)) return false;
        const int at = spec->indexOf(spec->value());
        return at >= 0 && !strcmp(spec->names[at], "Never") && !spec->mine && !spec->resetAll;
    };
    const std::string presetsText = drawSetupText(SETUP_PRESETS);
    expect(has(presetsText, "Presets") && !has(presetsText, "Show setup at launch") && !has(presetsText, "--- Startup"),
           ("Pre-game Presets page has no Show setup at launch row (" + presetsText + ")").c_str());
    expect(has(presetsText, "Achievements"), "pre-game Presets includes Achievements");
    expect(updatesOff(presetsText),
           "pre-game Presets shows the saved choice for update checks");

    const std::string discsText = drawSetupText(SETUP_DISCS);
    expect(has(discsText, "Disc folder") && has(discsText, "Starting disc") && has(discsText, "Other disc") &&
               !has(discsText, "Image folder") && !has(discsText, "Starting image") &&
               !has(discsText, "Other image") && !has(discsText, "Engine"),
           ("Pre-game Discs page uses Disc folder/Starting disc/Other disc with no Engine row (" + discsText + ")")
               .c_str());

    for (const char* mode : {"simple", "advanced"}) {
        settingsSet("menu_mode", mode);
        discSetupOpened("US", true, false);
        const std::string gameSetup = drawSetupText(1, true);
        expect(updatesOff(gameSetup),
               "Simple and Advanced setup both offer update checks without enabling them");
        expect(has(gameSetup, "Achievements") && has(gameSetup, "Start Game") && !has(gameSetup, "Account"),
               ("Game setup offers Achievements without requiring an account in " + std::string(mode) +
                " (" + gameSetup + ")").c_str());
    }
    // The US release can borrow the other disc's voices. The Japanese game
    // already has them, even if the US setting remains in a shared profile.
    settingsSet("japanese_battle_voices", "1");
#ifdef VERSION_JP
    discSetupOpened("JP", false, false);
#else
    discSetupOpened("US", false, false);
#endif
    const std::string root = drawSetupText(0, true);
    expect(has(root, "Accessibility") && has(root, "Language") && has(root, "Controls") &&
               !has(root, "Movie language"), "setup groups optional settings under named submenus");
    expect(has(drawSetupText(WIZARD_ACCESSIBILITY, true), "Interface messages"), "setup offers corner notices");
    expect(has(drawSetupText(WIZARD_CONTROLS, true), "Menu shortcut"), "setup offers the controller shortcut");
    const std::string languages = drawSetupText(WIZARD_LANGUAGE, true);
#ifdef VERSION_JP
    expect(has(languages, "Movie language") && !has(languages, "Battle voices") &&
               !has(languages, "Saved for the next launch"),
           ("Japanese setup needs no extra Battle voices selector (" + languages + ")").c_str());
#else
    expect(has(languages, "Battle voices") && !has(languages, "Saved for the next launch"),
           ("Discs and languages applies Battle voices without another launch (" + languages + ")").c_str());
#endif
    discSetupOpened("", false, false);
    sectionsOpened(false);
}

void checkTouchPolish() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const KeepSettings keep{"touch_pad", "menu_mode", "menu_reopen", "menu_mouse", "menu_dark", "menu_font_scale",
                                "camera_turn_speed", "difficulty", "enemy_hp"};
        const float prevUnit = skin::unit();
        settingsSet("menu_mode", "advanced");
        settingsSetInt("menu_reopen", 0);
        settingsSetInt("menu_mouse", 1);
        settingsSetInt("menu_dark", 0);
        settingsSetInt("menu_font_scale", 100);
        touchSetMode(0);

        const SectionList list{{window, {}}};
        auto draw = [&](int frames = 1) {
            for (int i = 0; i < frames; ++i) list.draw();
        };
        list.open();

        // 1. Vertical touch drag on a slider cancels it and restores its pre-touch value,
        //    while horizontal touch drag still adjusts it.
        {
            expect(SDL_SetWindowSize(window, 480, 240), "size window for vertical slider drag check");
            draw(2);
            const MenuTouch touch{window, "touch slider - "};
            ImGuiContext& g = *GImGui;
            showSetupSection(GAMEPLAY);
            opt::openCategory(GAMEPLAY, "Difficulty");
            draw(3);
            ImGuiWindow* pane = g.NavWindow;
            expect(pane != nullptr && pane->ScrollMax.y > 0.0f, "Gameplay > Difficulty scrolls at 480x240");
            if (pane) {
                const ImGuiID tableId = ImHashStr("##rows0", 0, pane->GetID("gameplay"));
                const int stat0 = 0;
                const ImGuiID statScope = ImHashData(&stat0, sizeof(stat0), tableId);
                const ImGuiID slider = ImHashStr("##enemy_stat", 0, statScope);
                ImGui::SetNavID(slider, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                draw(2);
                const ImRect r = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
                const int original = pcGameplayEnemyMultiplier(0);
                // Touch far to the right of the slider so touch-down mutates the value immediately.
                const ImVec2 downPt(r.Min.x + r.GetWidth() * 0.85f, r.GetCenter().y);
                const float scrollBefore = pane->Scroll.y;
                touch.pushMotion(downPt);
                touch.pushTouch(SDL_EVENT_FINGER_DOWN, 1, downPt);
                draw(2);
                expect(g.ActiveId == slider && pcGameplayEnemyMultiplier(0) != original,
                       "touch-down activates the slider and changes its value");
                const ImVec2 upPt(downPt.x, downPt.y - 16.0f);
                touch.pushMotion(upPt, ImVec2(0.0f, -16.0f));
                touch.pushTouch(SDL_EVENT_FINGER_MOTION, 1, upPt, ImVec2(0.0f, -16.0f));
                draw(2);
                touch.pushTouch(SDL_EVENT_FINGER_UP, 1, upPt);
                draw(2);
                expect(!ImGui::IsAnyItemActive() && pane->Scroll.y > scrollBefore,
                       "vertical touch drag releases the slider and scrolls the pane");
                expect(pcGameplayEnemyMultiplier(0) == original,
                       "vertical touch drag restores the slider's original value");

                // Horizontal touch drag on a slider still adjusts it cleanly.
                showSetupSection(CONTROLS);
                opt::openCategory(CONTROLS, "Camera stick");
                draw(3);
                pane = g.NavWindow;
                const ImGuiID camTable = ImHashStr("##rows0", 0, pane->GetID("controls"));
                const ImGuiID turnSlider = ImHashStr("##camera_turn_speed", 0, camTable);
                ImGui::SetNavID(turnSlider, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                draw(2);
                const ImRect trRect = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
                const ImVec2 mid = trRect.GetCenter();
                touch.pushMotion(mid);
                touch.pushTouch(SDL_EVENT_FINGER_DOWN, 2, mid);
                draw(2);
                const int startTurn = padCameraTurnSpeed();
                const ImVec2 side(mid.x + trRect.GetWidth() * 0.3f, mid.y - 4.0f);
                touch.pushMotion(side, ImVec2(trRect.GetWidth() * 0.3f, -4.0f));
                touch.pushTouch(SDL_EVENT_FINGER_MOTION, 2, side, ImVec2(trRect.GetWidth() * 0.3f, -4.0f));
                draw(2);
                expect(g.ActiveId == turnSlider && padCameraTurnSpeed() > startTurn,
                       "horizontal touch drag still adjusts the slider");
                touch.pushTouch(SDL_EVENT_FINGER_UP, 2, side);
                draw(2);
                expect(!ImGui::IsAnyItemActive(), "releasing horizontal slider drag leaves no active item");
            }
        }

        // 2. Touch tap on a row label opens its combo / activates single action / focuses slider,
        //    while desktop mouse click on the label does NOT open the combo.
        {
            expect(SDL_SetWindowSize(window, 960, 720), "size window for label-tap check");
            draw(2);
            const MenuTouch touch{window, "label tap - "};
            ImGuiContext& g = *GImGui;

            // Combo row: Display > Quality > Resolution
            showSetupSection(DISPLAY);
            opt::openCategory(DISPLAY, "Quality");
            draw(3);
            ImGuiWindow* pane = g.NavWindow;
            expect(pane != nullptr, "Display > Quality pane is open");
            if (pane) {
                const ImGuiID dispTable = ImHashStr("##rows0", 0, pane->GetID("display"));
                const ImGuiID upscale = ImHashStr("##upscale", 0, dispTable);
                ImGui::SetNavID(upscale, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                draw(2);
                const ImRect comboRect = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
                const ImVec2 labelPt(pane->WorkRect.Min.x + 20.0f, comboRect.GetCenter().y);

                // Desktop mouse click on label must NOT open the combo.
                list.click(labelPt);
                draw();
                expect(g.OpenPopupStack.empty(), "desktop mouse click on row label does not open its combo");

                // Dragged touch starting on label must NOT open the combo.
                touch.pushMotion(labelPt);
                touch.pushTouch(SDL_EVENT_FINGER_DOWN, 3, labelPt);
                draw(2);
                const ImVec2 dragged(labelPt.x, labelPt.y - 16.0f);
                touch.pushMotion(dragged, ImVec2(0.0f, -16.0f));
                touch.pushTouch(SDL_EVENT_FINGER_MOTION, 3, dragged, ImVec2(0.0f, -16.0f));
                draw(2);
                touch.pushTouch(SDL_EVENT_FINGER_UP, 3, dragged);
                draw(2);
                expect(g.OpenPopupStack.empty(), "dragged touch on row label does not open its combo");

                // Clean stationary touch tap on label opens the combo.
                touch.pushMotion(labelPt);
                touch.pushTouch(SDL_EVENT_FINGER_DOWN, 4, labelPt);
                draw();
                touch.pushTouch(SDL_EVENT_FINGER_UP, 4, labelPt);
                draw(2);
                expect(!g.OpenPopupStack.empty(), "touch tap on row label opens its combo");
                list.escape();
                draw(2);
                expect(g.OpenPopupStack.empty(), "Escape closes the touch-opened combo");

                // Single-action row: Gameplay > Difficulty > Reset difficulty
                pcGameplaySetEnemyMultiplier(0, 200);
                showSetupSection(GAMEPLAY);
                opt::openCategory(GAMEPLAY, "Difficulty");
                draw(3);
                pane = g.NavWindow;
                const ImGuiID bTable = ImHashStr("##rows0", 0, pane->GetID("gameplay"));
                const ImGuiID resetBtn = ImHashStr(tr("Reset difficulty"), 0, bTable);
                ImGui::SetNavID(resetBtn, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                draw(2);
                const ImRect btnRect = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
                const ImVec2 actLabel(pane->WorkRect.Min.x + 20.0f, btnRect.GetCenter().y);
                touch.pushMotion(actLabel);
                touch.pushTouch(SDL_EVENT_FINGER_DOWN, 5, actLabel);
                draw();
                touch.pushTouch(SDL_EVENT_FINGER_UP, 5, actLabel);
                draw(2);
                expect(pcGameplayEnemyMultiplier(0) == 100,
                       "touch tap on single-action row label activates its sole enabled button");

                // Slider row: Controls > Camera stick > Horizontal speed (focuses without jumping value)
                padSetCameraTurnSpeed(100);
                showSetupSection(CONTROLS);
                opt::openCategory(CONTROLS, "Camera stick");
                draw(3);
                pane = g.NavWindow;
                const ImGuiID cTable = ImHashStr("##rows0", 0, pane->GetID("controls"));
                const ImGuiID invX = ImHashStr("##camera_invert_x", 0, cTable);
                const ImGuiID speedId = ImHashStr("##camera_turn_speed", 0, cTable);
                ImGui::SetNavID(speedId, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                draw(2);
                const ImRect speedRect = ImGui::WindowRectRelToAbs(pane, pane->NavRectRel[ImGuiNavLayer_Main]);
                ImGui::SetNavID(invX, ImGuiNavLayer_Main, pane->NavRootFocusScopeId, ImRect());
                draw(2);
                const ImVec2 sliderLabel(pane->WorkRect.Min.x + 20.0f, speedRect.GetCenter().y);
                touch.pushMotion(sliderLabel);
                touch.pushTouch(SDL_EVENT_FINGER_DOWN, 6, sliderLabel);
                draw();
                touch.pushTouch(SDL_EVENT_FINGER_UP, 6, sliderLabel);
                draw(2);
                expect(g.NavId == speedId && padCameraTurnSpeed() == 100,
                       "touch tap on slider label focuses slider without changing its value");
            }

            // Submenu row: touch tap on submenu label enters the submenu.
            {
                opt::clearSubmenu(DISPLAY);
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = ImVec2(960, 720);
                ImVec2 subPt(0, 0);
                auto runSubFrame = [&](bool touchSrc, bool down) {
                    io.AddMouseSourceEvent(touchSrc ? ImGuiMouseSource_TouchScreen : ImGuiMouseSource_Mouse);
                    io.AddMousePosEvent(subPt.x, subPt.y);
                    io.AddMouseButtonEvent(0, down);
                    ImGui::NewFrame();
                    skin::beginFrame();
                    ImGui::SetNextWindowPos(ImVec2(0, 0));
                    ImGui::SetNextWindowSize(ImVec2(500, 300));
                    ImGui::Begin("##sub_touch_test");
                    opt::rowsNow.clear();
                    opt::beginPage("subtest", DISPLAY);
                    if (opt::beginSubmenu("child", "Child menu", nullptr, nullptr)) {
                        opt::endSubmenu();
                    }
                    if (subPt.x == 0.0f && subPt.y == 0.0f && !opt::rowsNow.empty()) {
                        subPt = ImVec2(opt::rowsNow.back().labelX + 12.0f, opt::rowsNow.back().y + 6.0f);
                    }
                    opt::endPage();
                    opt::rowsNow.clear();
                    ImGui::End();
                    ImGui::Render();
                };
                runSubFrame(true, false);
                runSubFrame(true, false);
                expect(!opt::inSubmenu(DISPLAY), "submenu starts closed before touch tap");
                runSubFrame(true, true);
                runSubFrame(true, false);
                expect(opt::inSubmenu(DISPLAY), "touch tap on submenu row label enters the submenu");
                opt::clearSubmenu(DISPLAY);
                io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
                io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            }
        }

        // 3. Touch pad active narrows L.help between pad halves without shrinking full-page Help.
        {
            expect(SDL_SetWindowSize(window, 960, 720), "size window for touch-pad help narrowing check");
            list.open();
            showSetupSection(DISPLAY);
            opt::openCategory(DISPLAY, "Quality");
            draw(3);
            const Drawn sheetOff(*GImGui->NavWindow->DrawList), belowOff = SectionList::drawn();
            expect(sheetOff.boxes.size() == 1 && belowOff.boxes.size() == 1,
                   "page draws sheet and help box with touch pad off");

            touchSetMode(1);
            draw(3);
            expect(touchShown(), "touch pad is shown");
            const Drawn sheetOn(*GImGui->NavWindow->DrawList), belowOn = SectionList::drawn();
            expect(sheetOn.boxes.size() == 1 && belowOn.boxes.size() == 1,
                   "page draws sheet and help box with touch pad on");
            if (sheetOn.boxes.size() == 1 && belowOn.boxes.size() == 1) {
                const ImRect sheet = sheetOn.boxes[0].at, help = belowOn.boxes[0].at;
                const float u = skin::unit();
                expect(help.Min.x > sheet.Min.x && help.Max.x < sheet.Max.x && help.GetWidth() >= 100.0f * u,
                       "touch pad narrows help box cleanly between pad halves");
                TouchControl cs[32];
                const int n = touchControls(cs, 32, ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
                bool clearOfPad = true;
                for (int i = 0; i < n; ++i) {
                    const TouchControl& c = cs[i];
                    if (c.kind == TOUCH_SELECT || c.kind == TOUCH_START) continue;
                    if (c.y + c.h * 0.5f <= help.Min.y - 8.0f * u || c.y - c.h * 0.5f >= help.Max.y + 8.0f * u) continue;
                    if (c.x < ImGui::GetIO().DisplaySize.x * 0.5f)
                        clearOfPad &= (c.x + c.w * 0.5f + 8.0f * u <= help.Min.x + 1.0f);
                    else
                        clearOfPad &= (c.x - c.w * 0.5f - 8.0f * u >= help.Max.x - 1.0f);
                }
                expect(clearOfPad, "narrowed help box clears left and right touch pad controls");

                // Full-page Help must keep full sheet width, not narrowed help width.
                list.help();
                draw(2);
                expect(searchTestHelpPage() != nullptr, "H opens full-page Help with touch pad shown");
                if (searchTestHelpPage() != nullptr) {
                    const Drawn full(*SectionList::helpText()->DrawList);
                    expect(full.boxes.size() == 1 &&
                               fabsf(full.boxes[0].at.Min.x - sheet.Min.x) <= 1.0f &&
                               fabsf(full.boxes[0].at.Max.x - sheet.Max.x) <= 1.0f &&
                               fabsf(full.boxes[0].at.Max.y - help.Max.y) <= 1.0f,
                           "full-page Help keeps full sheet width even when help box is narrowed for touch pad");
                    list.escape();
                    draw(2);
                }
            }
            uiVulkanShutdown();
            touchSetMode(0);
        }

        opt::opened(false);
        resetSearchTestMenu();
        skin::setUnit(prevUnit);
    });
}

void checkLargeTextLayout() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        const float prevUnit = skin::unit();
        {
            const KeepSettings keep{"touch_pad", "menu_mode", "menu_reopen", "menu_scale", "menu_font_scale",
                                    "menu_dark"};
            touchSetMode(0);
        settingsSet("menu_mode", "advanced");
        settingsSetInt("menu_reopen", 0);
        settingsSetInt("menu_dark", 0);
        settingsSetInt("menu_font_scale", 150);

        const SectionList list{{window, {}}};
        auto draw = [&](int frames = 1) {
            for (int i = 0; i < frames; ++i) list.draw();
        };

        // 1. At 150% text scale, section list entries never overlap vertically and footer stays unclipped.
        const struct {
            int w, h, scale;
        } cases[] = {{960, 720, 100}, {960, 720, 150}, {480, 240, 100}};
        for (const auto& c : cases) {
            settingsSetInt("menu_scale", c.scale);
            expect(SDL_SetWindowSize(window, c.w, c.h), "size window for 150% large-text check");
            list.open();
            list.openPage(DISPLAY);
            draw(2);
            const Drawn pageBelow = SectionList::drawn();
            expect(pageBelow.boxes.size() == 1, "150% page draws help box");
            if (pageBelow.boxes.size() != 1) continue;
            const ImRect help = pageBelow.boxes[0].at;
            expect(legendMisplaced(pageBelow, help.Max.y).empty(),
                   "150% footer stays unclipped and below the help box on a page");

            list.escape();
            draw(2);
            const Drawn arc = SectionList::drawn();
            expect(legendMisplaced(arc, help.Max.y).empty(),
                   "150% footer stays unclipped and below the help box on the section list");

            // Collect glyphs belonging to the section list entries (above help.Max.y and left of any preview box).
            const size_t limit = arc.boxes.empty() ? arc.letters.size() : arc.boxes[0].letters;
            std::vector<Drawn::Letter> listLetters;
            for (size_t i = 0; i < limit; ++i) {
                if (arc.letters[i].at.Max.y <= help.Max.y) listLetters.push_back(arc.letters[i]);
            }
            // Group into entry lines by horizontal baseline proximity (glyphs of one line share similar Y).
            std::sort(listLetters.begin(), listLetters.end(),
                      [](const Drawn::Letter& a, const Drawn::Letter& b) { return a.at.Min.y < b.at.Min.y; });
            struct Span {
                float minY, maxY;
            };
            std::vector<Span> lines;
            const float sameLineTol = ImGui::GetFontSize() * 0.45f;
            for (const Drawn::Letter& l : listLetters) {
                if (lines.empty() || l.at.Min.y > lines.back().minY + sameLineTol) {
                    lines.push_back({l.at.Min.y, l.at.Max.y});
                } else {
                    lines.back().minY = std::min(lines.back().minY, l.at.Min.y);
                    lines.back().maxY = std::max(lines.back().maxY, l.at.Max.y);
                }
            }
            expect(lines.size() >= 4, "150% section list shows at least 4 entries");
            bool nonOverlapping = true;
            for (size_t i = 1; i < lines.size(); ++i) {
                if (lines[i].minY < lines[i - 1].maxY - 0.5f) nonOverlapping = false;
            }
            expect(nonOverlapping, "150% section list entries do not overlap vertically");
        }

        // 2. Wide combo, slider, plainValue, and submenu rows auto-stack cleanly onto full width at 150%.
        {
            settingsSetInt("menu_scale", 100);
            settingsSetInt("menu_font_scale", 150);
            skin::setUnit(1.0f);
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(960, 720);
            int sliderVal = 250;
            static const char* const longChoices[] = {"A very long dropdown choice label that overflows column 1"};
            static const char* const widerChoices[] = {"A choice wider than column 1"};
            float subLabelY = 0.0f, subRightY = 0.0f;
            opt::clearSubmenu(DISPLAY);
            for (int f = 0; f < 2; ++f) {
                opt::searchTestRowLayouts.clear();
                opt::searchTestCaptureRows = (f == 1);
                ImGui::NewFrame();
                skin::beginFrame();
                ImGui::SetNextWindowPos(ImVec2(0, 0));
                ImGui::SetNextWindowSize(ImVec2(420, 500));
                ImGui::Begin("##auto_stack_test");
                if (f == 1) {
                    // The actual glyphs, not just their boxes. Slang parameters keep
                    // their name and value together in the middle of the track.
                    auto caption = [](auto draw, bool centred) {
                        const ImDrawList* dl = ImGui::GetWindowDrawList();
                        const int from = dl->VtxBuffer.Size;
                        draw();
                        const ImRect box(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
                        float left = FLT_MAX, right = -FLT_MAX;
                        for (int i = from; i < dl->VtxBuffer.Size; ++i) {
                            const auto& v = dl->VtxBuffer[i];
                            if (v.col != ImGui::GetColorU32(ImGuiCol_Text)) continue;
                            left = std::min(left, v.pos.x);
                            right = std::max(right, v.pos.x);
                        }
                        if (right <= left) return false;
                        if (centred) return fabsf((left + right) / 2 - box.GetCenter().x) < ImGui::GetFontSize();
                        return fabsf(right - box.Max.x + ImGui::GetStyle().FramePadding.x) < ImGui::GetFontSize();
                    };
                    expect(caption([] { opt::actionButton("Open", 280); }, false), "boxed action text is flush right");
                    ImGui::SetNextItemWidth(280);
                    expect(caption([&] { skin::sliderInt("##level", &sliderVal, 80, 1000); }, false),
                           "boxed integer setting is flush right");
                    float param = 1;
                    ImGui::SetNextItemWidth(280);
                    expect(caption([&] { skin::sliderFloat("##p", &param, 0, 2, "Tone %.1f", 0.1f); }, true),
                           "Slang parameter caption stays centred");
                }
                opt::rowsNow.clear();
                opt::beginPage("autostack", DISPLAY);
                if (opt::row("Combo")) {
                    opt::listChoice("##auto_c", longChoices, 1, 0);
                }
                if (opt::row("Slider")) {
                    ImGui::SetNextItemWidth(skin::valueWidth());
                    skin::sliderInt("##auto_s", &sliderVal, 80, 1000, "%d very long slider unit text");
                }
                if (opt::row("Plain")) {
                    opt::plainValue("UnbreakableSuperLongIdentifierThatOverflowsColumnOne");
                }
                static const char* const shortChoices[] = {"4:3 TV"};
                if (opt::row("SuperLongUnbreakableLabelWord")) {
                    opt::listChoice("##auto_lbl", shortChoices, 1, 0);
                }
                if (opt::row("Two short words")) {
                    opt::listChoice("##auto_multi", shortChoices, 1, 0);
                }
                if (opt::row("Go")) {
                    opt::listChoice("##auto_wider", widerChoices, 1, 0);
                }
                if (opt::beginSubmenu("auto_sub", "Submenu", "A very long submenu summary overflowing column 1",
                                      nullptr)) {
                    opt::endSubmenu();
                } else if (!opt::rowsNow.empty()) {
                    subLabelY = opt::rowsNow.back().y;
                    subRightY = ImGui::GetItemRectMin().y;
                }
                opt::endPage();
                opt::rowsNow.clear();
                ImGui::End();
                ImGui::Render();
            }
            opt::searchTestCaptureRows = false;
            expect(opt::searchTestRowLayouts.size() == 6,
                   "auto-stack test captured combo, slider, plain, wide-word label, multi-word label, and reaching rows");
            if (opt::searchTestRowLayouts.size() == 6) {
                const auto& comboRow = opt::searchTestRowLayouts[0];
                const auto& sliderRow = opt::searchTestRowLayouts[1];
                const auto& plainRow = opt::searchTestRowLayouts[2];
                const auto& wideLabelRow = opt::searchTestRowLayouts[3];
                const auto& multiWordRow = opt::searchTestRowLayouts[4];
                const auto& reachRow = opt::searchTestRowLayouts[5];
                expect(comboRow.fullRow && !comboRow.boxes.empty() &&
                           fabsf(comboRow.boxes[0].x1 - comboRow.fullRight) <= 1.5f &&
                           fabsf(comboRow.boxes[0].x0 - comboRow.fullLeft) <= 1.5f,
                       "wide combo auto-stacks onto full width and fills [fullLeft, fullRight]");
                expect(sliderRow.fullRow && !sliderRow.boxes.empty() &&
                           fabsf(sliderRow.boxes[0].x1 - sliderRow.fullRight) <= 1.5f &&
                           fabsf(sliderRow.boxes[0].x0 - sliderRow.fullLeft) <= 1.5f,
                       "wide slider auto-stacks onto full width and fills [fullLeft, fullRight]");
                expect(plainRow.fullRow, "unbreakable plainValue auto-stacks onto full width");
                expect(wideLabelRow.fullRow && !wideLabelRow.boxes.empty() &&
                           fabsf(wideLabelRow.boxes[0].x1 - wideLabelRow.fullRight) <= 1.5f &&
                           fabsf(wideLabelRow.boxes[0].x0 - wideLabelRow.fullLeft) <= 1.5f,
                       "unbreakable wide label word auto-stacks onto full width instead of splitting mid-word");
                expect(!multiWordRow.fullRow, "multi-word label whose words fit stays two-column");
                expect(!reachRow.fullRow && reachRow.boxes.size() == 1 && reachRow.reachLeft < reachRow.colLeft - 1.5f &&
                           fabsf(reachRow.boxes[0].x0 - reachRow.reachLeft) <= 1.5f &&
                           fabsf(reachRow.boxes[0].x1 - reachRow.colRight) <= 1.5f,
                       "combo wider than its column stays on its short label's line, further left");
            }
            expect(subRightY > subLabelY + 4.0f, "submenu with wide summary stacks below its label");
        }

        opt::opened(false);
        resetSearchTestMenu();
        }
        skin::setUnit(prevUnit);
    });
}

void checkHeroLevelSlider() {
    withMenuWindow([](SDL_Window* window) {
        using namespace menu;
        auto saveSetting = [](const char* key) -> std::optional<std::string> {
            const char* v = settingsGet(key);
            return v ? std::optional<std::string>(v) : std::nullopt;
        };
        const auto prevScale = saveSetting("menu_scale");
        const auto prevFont = saveSetting("menu_font_scale");
        const auto prevHeroes = saveSetting("arena_heroes_gauntlet");
        const int prevLang = l10nIsAutomatic() ? (int)L10N_AUTOMATIC : l10nLanguage();
        const float prevUnit = skin::unit();

        settingsSetInt("menu_scale", 100);
        // Fei already has an own level so the party-level "Same level for all" button stays steady while Elly moves.
        settingsSet("arena_heroes_gauntlet", "heroes 50 few 0:45 1 -");

        // Phone (2400x1080) at 100%, 150% (menu_font_scale), and 200% (menu_scale), plus narrow 640x480 at 150%.
        const struct {
            int w;
            int h;
            int menuScale;
            int fontScale;
        } cases[] = {{2400, 1080, 100, 100}, {2400, 1080, 100, 150}, {2400, 1080, 200, 100}, {640, 480, 100, 150}};
        int faultLimit = 12;
        bool allFit = true, allSteady = true, allMoved = true;

        auto drawOnce = [&](const char* winId, int winW, float u, bool capture) -> const opt::SearchTestRowLayout* {
            ImGuiIO& io = ImGui::GetIO();
            const float cw = std::min(floorf((float)winW / u), 560.0f);
            const float paneW = (cw - 24.0f) * u;
            const float paneH = std::max(3000.0f * u, 6000.0f);
            io.DisplaySize = ImVec2((float)winW, paneH);
            if (!io.Fonts->IsBuilt()) {
                unsigned char* px = nullptr;
                int fw = 0, fh = 0;
                io.Fonts->GetTexDataAsRGBA32(&px, &fw, &fh);
            }
            opt::searchTestRowLayouts.clear();
            opt::searchTestCaptureRows = capture;
            ImGui::NewFrame();
            skin::beginFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(paneW, paneH));
            ImGui::SetNextWindowScroll(ImVec2(0.0f, 0.0f));
            ImGui::Begin(winId, nullptr, ImGuiWindowFlags_NoDecoration);
            OptionHelp help;
            help.begin();
            opt::rowsNow.clear();
            opt::clearSubmenu(EXTRAS);
            opt::beginPage(winId, EXTRAS);
            ImGui::PushID("gauntletparty");
            ImGui::PushID(1); // Elly
            ImGui::GetStateStorage()->SetInt(ImGui::GetID("###hero"), 1);
            ImGui::PopID();
            ImGui::PopID();
            gauntletPartyPicker(nullptr);
            opt::endPage();
            opt::rowsNow.clear();
            help.finish();
            ImGui::End();
            ImGui::Render();
            opt::searchTestCaptureRows = false;
            const opt::SearchTestRowLayout* found = nullptr;
            int levelRows = 0;
            for (const auto& r : opt::searchTestRowLayouts) {
                if (r.label == "Level") {
                    ++levelRows;
                    found = &r;
                }
            }
            return levelRows >= 2 ? found : nullptr;
        };

        for (const auto& c : cases) {
            settingsSetInt("menu_scale", c.menuScale);
            settingsSetInt("menu_font_scale", c.fontScale);
            const float u = skin::menuUnitFor(c.w, c.h);
            skin::setUnit(u);
            char winId[64];
            snprintf(winId, sizeof winId, "##hero_level_%d_%d_%d", c.w, c.menuScale, c.fontScale);
            for (int code = 0; code < l10nLanguageCount(); ++code) {
                l10nSetLanguage(code);
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(-1000.0f, -1000.0f);
                io.AddMouseButtonEvent(0, false);

                drawOnce(winId, c.w, u, false);
                drawOnce(winId, c.w, u, false);
                const opt::SearchTestRowLayout* atZero = drawOnce(winId, c.w, u, true);
                const std::string tag = std::to_string(c.w) + "x" + std::to_string(c.h) + " " +
                                        l10nLanguageCode(code) + " " + std::to_string(c.menuScale) + "/" +
                                        std::to_string(c.fontScale) + "%: ";
                if (atZero == nullptr || atZero->boxes.empty()) {
                    allFit = false;
                    if (faultLimit-- > 0) fprintf(stderr, "hero level slider missing: %s\n", tag.c_str());
                    continue;
                }
                const opt::SearchTestRowLayout row0 = *atZero;
                const opt::SearchTestBox box0 = row0.boxes[0];
                const float boxW0 = box0.x1 - box0.x0;
                char asParty[128];
                snprintf(asParty, sizeof asParty, tr("As the party (%d)"), 50);
                const float textW = ImGui::CalcTextSize(asParty).x;
                const float grabSz = std::max((boxW0 - 4.0f) / 100.0f, ImGui::GetStyle().GrabMinSize);
                const float minSliderW = ceilf(textW) + 2.0f * (2.0f + grabSz);
                if (boxW0 + 0.5f < minSliderW || box0.x0 < row0.paneLeft - 1.0f || box0.x1 > row0.paneRight + 1.0f) {
                    allFit = false;
                    if (faultLimit-- > 0) {
                        fprintf(stderr, "hero level slider clips: %sboxW=%.1f need>=%.1f (textW=%.1f grab=%.1f) pane=[%.1f,%.1f] box=[%.1f,%.1f]\n",
                                tag.c_str(), boxW0, minSliderW, textW, grabSz, row0.paneLeft, row0.paneRight, box0.x0, box0.x1);
                    }
                }

                // Drag Elly's slider to the middle (~level 50), verify layout does not jump, then drag back to 0.
                const float midY = (box0.y0 + box0.y1) * 0.5f;
                io.AddMousePosEvent((box0.x0 + box0.x1) * 0.5f, midY);
                io.AddMouseButtonEvent(0, true);
                drawOnce(winId, c.w, u, false);
                io.AddMouseButtonEvent(0, false);
                drawOnce(winId, c.w, u, false);
                const opt::SearchTestRowLayout* atMid = drawOnce(winId, c.w, u, true);
                const char* savedMid = settingsGet("arena_heroes_gauntlet");
                if (savedMid == nullptr || strstr(savedMid, " 1:") == nullptr) {
                    allMoved = false;
                    if (faultLimit-- > 0)
                        fprintf(stderr, "hero level slider did not move off zero: %s saved=%s\n", tag.c_str(),
                                savedMid ? savedMid : "(null)");
                }
                if (atMid == nullptr || atMid->boxes.empty()) {
                    allSteady = false;
                } else {
                    const opt::SearchTestBox box1 = atMid->boxes[0];
                    const float boxW1 = box1.x1 - box1.x0;
                    if (atMid->fullRow != row0.fullRow || fabsf(box1.y0 - box0.y0) > 1.0f ||
                        fabsf(boxW1 - boxW0) > 1.0f) {
                        allSteady = false;
                        if (faultLimit-- > 0) {
                            fprintf(stderr, "hero level slider jumped: %sfull %d->%d y %.1f->%.1f w %.1f->%.1f\n",
                                    tag.c_str(), row0.fullRow, atMid->fullRow, box0.y0, box1.y0, boxW0, boxW1);
                        }
                    }
                    // Return Elly's slider to 0 ("As the party (50)").
                    io.AddMousePosEvent(box1.x0 + 2.0f, (box1.y0 + box1.y1) * 0.5f);
                    io.AddMouseButtonEvent(0, true);
                    drawOnce(winId, c.w, u, false);
                    io.AddMouseButtonEvent(0, false);
                    drawOnce(winId, c.w, u, false);
                }
                const char* savedBack = settingsGet("arena_heroes_gauntlet");
                if (savedBack == nullptr || strstr(savedBack, " 1:") != nullptr) {
                    allMoved = false;
                    if (faultLimit-- > 0)
                        fprintf(stderr, "hero level slider did not return to zero: %s saved=%s\n", tag.c_str(),
                                savedBack ? savedBack : "(null)");
                }
            }
        }
        expect(allFit, "hero level slider fits As the party text without handle overlap at 100/150/200% in all languages");
        expect(allSteady, "hero level slider keeps its row layout steady when moving off As the party");
        expect(allMoved, "hero level slider moved to an explicit level and back to As the party");

        ImGui::GetIO().AddMousePosEvent(-1000.0f, -1000.0f);
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        l10nSetLanguage(prevLang);
        if (prevScale) settingsSet("menu_scale", prevScale->c_str());
        else settingsUnset("menu_scale");
        if (prevFont) settingsSet("menu_font_scale", prevFont->c_str());
        else settingsUnset("menu_font_scale");
        if (prevHeroes) settingsSet("arena_heroes_gauntlet", prevHeroes->c_str());
        else settingsUnset("arena_heroes_gauntlet");
        opt::clearSubmenu(EXTRAS);
        resetSearchTestMenu();
        skin::setUnit(prevUnit);
    });
}

void checkDisplaySubmenus() {
    using namespace menu;
    const KeepSettings keep{"menu_mode"};
    const std::string previousQuery = opt::query;
    const bool previousChangedOnly = opt::changedOnly;
    opt::changedOnly = false;
    settingsSet("menu_mode", "simple");
    opt::opened(false);
    frame(SEARCH, "rewind");
    expect(opt::entryOf("rewind") && opt::entryOf("rewind_seconds") && !opt::entryOf("rewind_budget") &&
               !opt::entryOf("rewind_interval") && !opt::entryOf("rewind_lanes"),
           "Simple shows rewind and its duration, without capture tuning");
    frame(SEARCH, "geometry");
    expect(opt::entryOf("geometry_precision") && !opt::entryOf("perspective_textures") &&
               !opt::entryOf("geometry_slivers") && !opt::entryOf("geometry_seam_guard") &&
               !opt::entryOf("vsync_wait"), "Simple keeps Steady 3D without the advanced controls");
    settingsSet("menu_mode", "advanced");
    for (auto [term, label] : {std::pair{"menu opens", "Remember menu position"},
                               {"startup menu", "Show setup at launch"}}) {
        frame(SEARCH, term);
        expect(opt::firstMatch.section == SYSTEM && opt::firstMatch.label == label,
               (std::string(term) + " finds the renamed preference").c_str());
    }
    HelpPage page;
    ImGui::NewFrame();
    ImGui::Begin("Frame timing help");
    opt::readHelp(drawSection, {DISPLAY, "frame-timing", "Performance", "CPU wait", "vsync_wait", ""}, false, page);
    ImGui::End();
    ImGui::EndFrame();
    const auto* wait = opt::findSpec("vsync_wait");
    expect(wait && wait->brief && strlen(wait->brief) < strlen(wait->about.front()) && !opt::readRows.empty() &&
               opt::readRows[0].text.find("busy-waiting") != std::string::npos,
           "CPU wait uses a short hint and keeps its full explanation in Help");
    for (auto [term, key, child, parent] : {
             std::array<const char*, 4>{"texture swim", "perspective_textures", "geometry", "Quality"},
             {"vsync wait", "vsync_wait", "frame-timing", "Performance"},
             {"performance log", "perf_log_key", "diagnostics", "Performance"}}) {
        frame(SEARCH, term);
        const auto* e = opt::entryOf(key);
        expect(e && e->submenu == child && e->group == parent && opt::firstMatch.label == e->label,
               (std::string(term) + " finds the nested control first").c_str());
        if (!e) continue;
        opt::jumpTo(e->section, e->submenu, e->submenuLabel, e->group, e->label, e->part);
        int section = -1;
        expect(opt::takeJump(&section) && section == DISPLAY, "the nested setting opens Display");
        frame(DISPLAY);
        expect(opt::openedSubmenu(DISPLAY).id == child && !opt::jump.scroll,
               (std::string(term) + " opens the right submenu and finds its row").c_str());
        expect(opt::popSubmenu(DISPLAY) && opt::openedSubmenu(DISPLAY).id == parent,
               (std::string("Back returns to ") + parent).c_str());
        opt::clearSubmenu(DISPLAY);
    }
    snprintf(opt::query, sizeof opt::query, "%s", previousQuery.c_str());
    opt::changedOnly = previousChangedOnly;
    opt::opened(false);
}

void checkTouchSubmenu() {
    using namespace menu;
    const KeepSettings keep{"menu_mode", "touch_pad"};
    for (const char* mode : {"simple", "advanced"}) {
        const std::string in = std::string(mode) + ": ";
        settingsSet("menu_mode", mode);
        touchSetMode(1);
        opt::opened(false);
        opt::openCategory(CONTROLS, "Touch pad");
        std::string parent = searchPageText(CONTROLS);
        expect(parent.find(tr("Customize buttons")) != std::string::npos &&
                   parent.find(tr("Shortcut position")) == std::string::npos,
               (in + "Touch pad keeps button assignments in their submenu").c_str());
        opt::openSubmenu(CONTROLS, {"touch-buttons", "Customize buttons"});
        std::string child = searchPageText(CONTROLS);
        expect(child.find(tr("Shortcut position")) != std::string::npos &&
                   child.find(tr("Touch size")) == std::string::npos,
               (in + "Customize buttons shows assignments without repeating the parent page").c_str());
        expect(opt::popSubmenu(CONTROLS) && opt::openedSubmenu(CONTROLS).id == "Touch pad",
               (in + "Back from Customize buttons returns to Touch pad").c_str());
        touchSetMode(0);
        parent = searchPageText(CONTROLS);
        expect(parent.find(tr("Touch pad")) != std::string::npos &&
                   parent.find(tr("Customize buttons")) == std::string::npos &&
                   parent.find(tr("Touch size")) == std::string::npos,
               (in + "turning touch off leaves just its switch").c_str());
    }
    opt::opened(false);
}

void checkPreShaderLook() {
    using namespace menu;
    // Display > Pre-shader look exposes All elements + all 11 independent visual element classes,
    // defaults everything off (including pre_3d_edge_snap), gives every repeated row a scoped
    // title for preset/reset confirmations, supports Search jumps, and round-trips preset + undo.
    const char* keys[] = {
        "pre_pixelate_3d", "pre_blur_3d", "pre_ps1_color_3d",
        "pre_pixelate_sprite", "pre_blur_sprite", "pre_ps1_color_sprite",
        "pre_pixelate_battle_sprite", "pre_blur_battle_sprite", "pre_ps1_color_battle_sprite",
        "pre_pixelate_portrait", "pre_blur_portrait", "pre_ps1_color_portrait",
        "pre_pixelate_menu_portrait", "pre_blur_menu_portrait", "pre_ps1_color_menu_portrait",
        "pre_pixelate_battle_portrait", "pre_blur_battle_portrait", "pre_ps1_color_battle_portrait",
        "pre_pixelate_hud", "pre_blur_hud", "pre_ps1_color_hud",
        "pre_pixelate_battle_hud", "pre_blur_battle_hud", "pre_ps1_color_battle_hud",
        "pre_pixelate_icon", "pre_blur_icon", "pre_ps1_color_icon",
        "pre_pixelate_text", "pre_blur_text", "pre_ps1_color_text",
        "pre_pixelate_battle_text", "pre_blur_battle_text", "pre_ps1_color_battle_text",
        "pre_3d_edge_snap",
    };
    std::set<std::string> scopedTitles;
    for (const char* k : keys) {
        const opt::Spec* sp = opt::findSpec(k);
        expect(sp != nullptr, (std::string("Pre-shader look registers ") + k).c_str());
        if (sp && strcmp(k, "pre_3d_edge_snap") != 0) {
            expect(sp->title != nullptr && sp->title[0] != '\0',
                   (std::string("Pre-shader look row has distinct confirmation title: ") + k).c_str());
            if (sp->title) scopedTitles.insert(sp->title);
        }
    }
    expect(scopedTitles.size() == 33, "all 33 per-element Pixelate/Blur/PS1 colour rows have unique confirmation titles");
    expect(texturePreEdgeSnap3d() == 0, "pre_3d_edge_snap defaults to Off (0)");

    opt::opened(false);
    frame(SEARCH, "pixelate");
    expect(opt::entryOf("pre_pixelate_3d") != nullptr && opt::entryOf("pre_pixelate_battle_sprite") != nullptr &&
               opt::entryOf("pre_pixelate_portrait") != nullptr && opt::entryOf("pre_3d_edge_snap") != nullptr,
           "Pre-shader look rows are indexed under Display > Pre-shader look");
    for (auto [term, label] : {std::pair{"blur", "Blur"}, {"pixelate", "Pixelate"}, {"dither", "PS1 colour"}}) {
        for (const char* element : {"Battle portraits", "Battle text"}) {
            const std::string query = std::string(element) + " " + term;
            frame(SEARCH, query.c_str());
            expect(opt::firstMatch.set && opt::firstMatch.submenu == "pre-elements" &&
                       opt::firstMatch.part == element && opt::firstMatch.label == label,
                   (query + " opens the requested effect, not another one for the same element").c_str());
        }
    }
    // Search jump to Battle sprites Pixelate opens Display > Pre-shader look.
    const opt::Entry* batEntry = opt::entryOf("pre_pixelate_battle_sprite");
    expect(batEntry != nullptr && batEntry->section == DISPLAY &&
               batEntry->group == "Pre-shader look" && batEntry->submenu == "pre-elements",
           "Battle sprites Pixelate indexes under Customize by element");
    if (batEntry) {
        opt::jumpTo(DISPLAY, batEntry->submenu, batEntry->submenuLabel, batEntry->group, batEntry->label, batEntry->part);
        int section = -1;
        expect(opt::takeJump(&section) && section == DISPLAY, "Search jumps to Display");
        frame(DISPLAY);
        expect(opt::openedSubmenu(DISPLAY).id == "pre-elements" && !opt::inCategory(DISPLAY),
               "Search opens the nested element controls");
        expect(opt::popSubmenu(DISPLAY) && opt::openedSubmenu(DISPLAY).id == "Pre-shader look",
               "Back from an element returns to the global controls");
        expect(opt::popSubmenu(DISPLAY) && !opt::inSubmenu(DISPLAY), "Back again returns to the list of categories");
    }

    textureSetPrePixelate(PC_TEX_3D, PRE_PIXELATE_1X);
    textureSetPreBlur(PC_TEX_SPRITE, PRE_BLUR_SOFT);
    textureSetPrePs1Color(PC_TEX_BATTLE_SPRITE, PRE_PS1_COLOR_AUTHENTIC);
    textureSetPreEdgeSnap3d(1);
    expect(opt::changed("pre_pixelate_3d") && opt::changed("pre_blur_sprite") &&
               opt::changed("pre_ps1_color_battle_sprite") && opt::changed("pre_3d_edge_snap"),
           "Pre-shader modifiers report changed state independently per class");

    // The four full Enhanced presets smooth portraits and the battle HUD and leave text crisp, a battle's too. Undo
    // restores the custom values for each class.
    const auto smoothed = [](int blur) {
        return texturePreBlur(PC_TEX_PORTRAIT) == blur && texturePreBlur(PC_TEX_MENU_PORTRAIT) == blur &&
               texturePreBlur(PC_TEX_BATTLE_PORTRAIT) == blur && texturePreBlur(PC_TEX_BATTLE_HUD) == blur;
    };
    const auto allText = [](int blur) {
        return texturePreBlur(PC_TEX_TEXT) == blur && texturePreBlur(PC_TEX_BATTLE_TEXT) == blur;
    };
    for (int kind : {PC_TEX_PORTRAIT, PC_TEX_MENU_PORTRAIT, PC_TEX_BATTLE_PORTRAIT, PC_TEX_BATTLE_HUD, PC_TEX_TEXT,
                     PC_TEX_BATTLE_TEXT})
        textureSetPreBlur(kind, PRE_BLUR_SOFT);
    for (const char* preset : {"Enhanced (Normal Mode)", "Enhanced (Hard Mode)", "Enhanced (Normal Mode, Undub)",
                               "Enhanced (Hard Mode, Undub)", "Faithful", "Crisp Widescreen", "Performance",
                               "Phone performance"}) {
        const bool enhanced = std::string(preset).find("Enhanced (") == 0;
        const auto& all = opt::presets();
        int i = 0;
        while (i < (int)all.size() && strcmp(all[i].name, preset)) ++i;
        expect(i < (int)all.size(), (std::string("Pre-shader look finds preset ") + preset).c_str());
        if (i == (int)all.size()) continue;
        opt::undo = {};
        // Exercise the confirmed changes directly so both Undub presets can be tested without disc images.
        opt::applyChanges(i, opt::changesOf(i));
        expect(texturePrePixelate(PC_TEX_3D) == PRE_PIXELATE_OFF && texturePreBlur(PC_TEX_SPRITE) == PRE_BLUR_NEAREST &&
                   texturePrePs1Color(PC_TEX_BATTLE_SPRITE) == PRE_PS1_COLOR_OFF && texturePreEdgeSnap3d() == 0,
               (std::string(preset) + " preset clears sprite and 3D modifiers and edge snap").c_str());
        expect(smoothed(enhanced ? PRE_BLUR_BILINEAR : PRE_BLUR_NEAREST),
               (std::string(preset) + " sets portrait and Battle HUD filters").c_str());
        expect(allText(PRE_BLUR_NEAREST), (std::string(preset) + " leaves text and Battle text crisp").c_str());
        expect(opt::undoLast() > 0, (std::string("Undo restores previous Pre-shader look state after ") + preset).c_str());
        expect(texturePrePixelate(PC_TEX_3D) == PRE_PIXELATE_1X && texturePreBlur(PC_TEX_SPRITE) == PRE_BLUR_SOFT &&
                   texturePrePs1Color(PC_TEX_BATTLE_SPRITE) == PRE_PS1_COLOR_AUTHENTIC && texturePreEdgeSnap3d() == 1,
               (std::string("Undo restored every custom Pre-shader look modifier after ") + preset).c_str());
        expect(smoothed(PRE_BLUR_SOFT) && allText(PRE_BLUR_SOFT),
               (std::string("Undo restores portrait, Battle HUD and text filters after ") + preset).c_str());
    }
    // Non-visual presets (frame rate only, audio only) keep custom Pre-shader look settings intact.
    for (const char* preset : {"Enhanced 60 Hz", "Streaming"}) {
        opt::undo = {};
        expect(opt::applyPresetNamed(preset), (std::string(preset) + " preset applies over custom Pre-shader look").c_str());
        expect(texturePrePixelate(PC_TEX_3D) == PRE_PIXELATE_1X && texturePreBlur(PC_TEX_SPRITE) == PRE_BLUR_SOFT &&
                   texturePrePs1Color(PC_TEX_BATTLE_SPRITE) == PRE_PS1_COLOR_AUTHENTIC && texturePreEdgeSnap3d() == 1,
               (std::string(preset) + " preset keeps custom Pre-shader look modifiers intact").c_str());
        expect(smoothed(PRE_BLUR_SOFT) && allText(PRE_BLUR_SOFT),
               (std::string(preset) + " preserves custom portrait, Battle HUD and text filters").c_str());
        if (opt::undoCount() > 0) opt::undoLast();
    }

    for (const char* k : keys) opt::reset(k);
    opt::undo = {};
    expect(!opt::changed("pre_pixelate_3d") && !opt::changed("pre_blur_sprite") &&
               !opt::changed("pre_ps1_color_battle_sprite") && !opt::changed("pre_3d_edge_snap"),
           "Pre-shader modifiers reset back to defaults");

    // A battle's words had Text's look before Battle text had settings: a settings.ini and a My setup from then give
    // all of Battle text that look, crisp beside a smooth Battle HUD too, until a look is changed.
    const auto older = [&](const char* hud, const char* text) {
        for (const char* k : keys) settingsUnset(k);
        if (hud) settingsSet("pre_blur_battle_hud", hud);
        if (text) settingsSet("pre_blur_text", text);
        textureAppearanceReload();
    };
    const auto battleText = [](int pixelate, int blur, bool own) {
        return texturePrePixelate(PC_TEX_BATTLE_TEXT) == pixelate && texturePreBlur(PC_TEX_BATTLE_TEXT) == blur &&
               (settingsGet("pre_blur_battle_text") != nullptr) == own;
    };
    older(nullptr, nullptr);
    expect(battleText(PRE_PIXELATE_OFF, PRE_BLUR_NEAREST, false), "Battle text starts without a look");
    older("bilinear", nullptr);
    expect(battleText(PRE_PIXELATE_OFF, PRE_BLUR_NEAREST, false) && texturePreBlur(PC_TEX_BATTLE_HUD) == PRE_BLUR_BILINEAR,
           "older settings: Battle text is crisp beside a smooth Battle HUD");
    older("bilinear", "soft");
    expect(battleText(PRE_PIXELATE_OFF, PRE_BLUR_SOFT, false), "older settings: Battle text looks as Text does");
    settingsSet("pre_pixelate_text", "2x");
    textureAppearanceReload();
    expect(battleText(PRE_PIXELATE_2X, PRE_BLUR_SOFT, false), "older settings: Battle text has all of Text's look");
    textureSetPreBlur(PC_TEX_TEXT, PRE_BLUR_NEAREST);
    textureSetPrePixelate(PC_TEX_TEXT, PRE_PIXELATE_OFF);
    textureSetPreBlur(PC_TEX_BATTLE_HUD, PRE_BLUR_NEAREST);
    expect(battleText(PRE_PIXELATE_2X, PRE_BLUR_SOFT, true), "a change of Text or Battle HUD leaves Battle text as it was");
    textureAppearanceReload();
    expect(battleText(PRE_PIXELATE_2X, PRE_BLUR_SOFT, true), "and so it is at the next start");
    older("bilinear", "soft");
    textureSetPreBlur(PC_TEX_BATTLE_TEXT, PRE_BLUR_NEAREST);
    textureAppearanceReload();
    expect(battleText(PRE_PIXELATE_OFF, PRE_BLUR_NEAREST, true) && texturePreBlur(PC_TEX_TEXT) == PRE_BLUR_SOFT,
           "Battle text switched off beside a smooth Text stays off");
    older("bilinear", "soft");
    expect(opt::applyPresetNamed("Crisp Widescreen") && battleText(PRE_PIXELATE_OFF, PRE_BLUR_NEAREST, true) &&
               opt::undoLast() > 0 && battleText(PRE_PIXELATE_OFF, PRE_BLUR_SOFT, false),
           "Undo gives Battle text back the look older settings had");
    older("nearest", "nearest");
    settingsSet("pre_blur_battle_text", "bilinear");
    textureAppearanceReload();
    expect(battleText(PRE_PIXELATE_OFF, PRE_BLUR_BILINEAR, true) && texturePreBlur(PC_TEX_TEXT) == PRE_BLUR_NEAREST &&
               texturePreBlur(PC_TEX_BATTLE_HUD) == PRE_BLUR_NEAREST,
           "a look set for Battle text stays, whatever Text and Battle HUD have");

    // An Enhanced preset chosen before Battle text had settings: still the one in use, its text crisp.
    for (int i = 0; i < (int)opt::presets().size(); i++) {
        const std::string preset = opt::presets()[i].name;
        if (preset.find("Enhanced (") != 0) continue;
        older(nullptr, nullptr);
        opt::undo = {};
        opt::applyChanges(i, opt::changesOf(i));
        const size_t left = opt::changesOf(i).size();
        for (const char* k : {"pre_pixelate_battle_text", "pre_blur_battle_text", "pre_ps1_color_battle_text"})
            settingsUnset(k);
        textureAppearanceReload();
        expect(battleText(PRE_PIXELATE_OFF, PRE_BLUR_NEAREST, false) && smoothed(PRE_BLUR_BILINEAR) &&
                   opt::changesOf(i).size() == left,
               (preset + " from before Battle text's settings is the one in use, with crisp Battle text").c_str());
        opt::undoLast();
    }

    const std::string mineBefore = settingsGet("preset_mine") ? settingsGet("preset_mine") : "";
    for (const char* text : {"nearest", "soft"}) {
        older("bilinear", text);
        opt::saveMine();
        std::string saved = settingsGet("preset_mine");
        for (const char* effect : {"pre_pixelate", "pre_blur", "pre_ps1_color"}) {
            const size_t at = saved.find(std::string(";") + effect + "_battle_text=");
            expect(at != std::string::npos, "My setup keeps Battle text's look");
            if (at != std::string::npos) saved.erase(at, saved.find(';', at + 1) - at);
        }
        settingsSet("preset_mine", saved.c_str()); // as an older one is
        const int mine = (int)opt::presets().size();
        expect(opt::changesOf(mine).empty(), "a My setup from before Battle text's settings is the one in use");
        for (int kind : {PC_TEX_TEXT, PC_TEX_BATTLE_HUD, PC_TEX_BATTLE_TEXT}) textureSetPreBlur(kind, PRE_BLUR_SOFT_STRONG);
        opt::applyChanges(mine, opt::changesOf(mine));
        expect(texturePreBlur(PC_TEX_BATTLE_TEXT) == (strcmp(text, "soft") ? PRE_BLUR_NEAREST : PRE_BLUR_SOFT) &&
                   texturePreBlur(PC_TEX_BATTLE_HUD) == PRE_BLUR_BILINEAR && opt::changesOf(mine).empty(),
               "that My setup gives Battle text Text's look");
    }
    mineBefore.empty() ? settingsUnset("preset_mine") : settingsSet("preset_mine", mineBefore.c_str());
    for (const char* k : keys) settingsUnset(k);
    textureAppearanceReload();
    opt::undo = {};
}

#ifdef XG_UI_SEARCH_SHADER_PROBE
int cardSide; // the largest picture the card makes, for how fine a Resolution it has room for (0: ask the card)
extern "C" void __real_gvkHiLimits(int* maxDim, uint64_t* heapBytes);
extern "C" void __wrap_gvkHiLimits(int* maxDim, uint64_t* heapBytes) {
    if (cardSide == 0) return __real_gvkHiLimits(maxDim, heapBytes);
    *maxDim = cardSide;
    *heapBytes = 8ull << 30;
}

// settings.ini for the packs' first start: this program keeps none (XG_SETTINGS=none), so what a save would write is
// kept here, or the save fails, as with a file that cannot be written.
enum class Saves { NOWHERE, WRITTEN, REFUSED } saves = Saves::NOWHERE;
std::map<std::string, std::string> disk, diskOnceGiven; // the last save's; the first save's that says it is done
std::set<std::string> overridden; // the keys an XG_ variable sets for this run
extern "C" int __real_settingsSave();
extern "C" int __wrap_settingsSave() {
    if (saves == Saves::NOWHERE) return __real_settingsSave();
    if (saves == Saves::REFUSED) return 0;
    disk.clear();
    settingsEach([](void*, const char* key, const char* value) { disk[key] = value; }, nullptr);
    if (diskOnceGiven.empty() && disk["beetle_pack_given"] == "1") diskOnceGiven = disk;
    return 1;
}
extern "C" const char* __real_settingsOverride(const char* key);
extern "C" const char* __wrap_settingsOverride(const char* key) {
    return overridden.count(key) ? "original" : __real_settingsOverride(key);
}

const int packKinds[] = {PC_TEX_3D, PC_TEX_SPRITE, PC_TEX_HUD, PC_TEX_BATTLE_HUD, PC_TEX_TEXT, PC_TEX_ICON};
const char* const higher = "Resolution is now 4x, so the pack shows";
// The columns a card has room for, and the Resolution up to 4x that fits them (0: none above 1x).
const struct { int side, wanted; } rooms[] = {{16384, 4}, {3072, 3}, {2048, 2}, {1024, 0}};

std::string setTo(const char* key) { return settingsGet(key) ? settingsGet(key) : "(not set)"; }

// Every kind of picture shows that: 0 the original, 5 a pack.
bool allShow(int appearance) {
    const char* set = appearance == 5 ? PORTRAIT_TEXTURE_PACK : "original";
    return std::all_of(std::begin(packKinds), std::end(packKinds), [&](int kind) { return textureAppearance(kind) == appearance; }) &&
           !strcmp(portraitPackSelected(), set) && !strcmp(portraitMenuPackSelected(), set) &&
           !strcmp(portraitBattlePackSelected(), set);
}

bool noted(const char* what, const char* why) {
    PresentNotice note{};
    return presentNoticeGet(&note) && !strcmp(note.text, what) && !strcmp(note.why, why);
}

// Every picture on Original, with these folders ("": none was ever chosen) and that Resolution.
void packsLeft(const std::string& beetle, const std::string& textures, int upscale) {
    originalPictures();
    hiresSetUpscale(upscale);
    settingsUnset("beetle_pack_given");
    beetle.empty() ? settingsUnset("beetle_pack") : settingsSet("beetle_pack", beetle.c_str());
    textures.empty() ? settingsUnset("texture_pack") : settingsSet("texture_pack", textures.c_str());
    texturePackReload();
    diskOnceGiven.clear();
}

void packsGone() {
    cardSide = 0;
    packsLeft("none", "none", 1);
    for (const char* key : {"beetle_pack_given", "beetle_pack_kept", "texture_pack_kept", "beetle_pack_order", "upscale"}) settingsUnset(key);
    unsetPictures();
    texturePackReload();
}

// At 1x no pack shows: Resolution goes up when a Beetle PSX pack is picked, and when one is given to the pictures.
// (checkPackStatus made the packs.)
void checkPackAt1x(const std::string& scratch) {
    using namespace menu;
    const std::string beetle = scratch + "/packs/beetle", textures = scratch + "/packs/textures";
    const char* const way = "To change this: F1 > Display > Quality";
    for (const auto& card : rooms) {
        cardSide = card.side;
        packsLeft("", "none", 1);
        expect(packUse("beetle_pack", beetle.c_str()) && allShow(5) && hiresUpscale() == (card.wanted ? card.wanted : 1),
               ("a pack picked at 1x, a card with room for " + std::to_string(card.side) + " columns: Resolution " +
                std::to_string(hiresUpscale())).c_str());
    }
    cardSide = 16384;
    packsLeft("", "none", 1);
    presentNotice("-");
    expect(packUse("beetle_pack", beetle.c_str()) && allShow(5) && hiresUpscale() == 4 && noted(higher, way),
           "a pack picked at 1x shows at once, and a note says why Resolution is 4x");
    for (int upscale : {(int)HIRES_UPSCALE_AUTO, (int)HIRES_UPSCALE_FIT, 2, 8}) {
        packsLeft("", "none", upscale);
        presentNotice("-");
        expect(packUse("beetle_pack", beetle.c_str()) && hiresUpscale() == upscale && noted("-", ""), "any other Resolution stays");
    }
    hiresSetUpscale(1);
    texturePackReload();
    packUse("ui_packs", "");
    expect(hiresUpscale() == 1 && noted("-", ""), "1x chosen after it stays");
    packSwitch("beetle_pack", false);
    expect(hiresUpscale() == 1 && noted("-", ""), "Off changes no Resolution");
    packSwitch("beetle_pack", true);
    expect(hiresUpscale() == 4 && noted(higher, way), "On again at 1x: seen again");
    hiresSetUpscale(1);
    originalPictures();
    packUseForAll("beetle_pack");
    expect(allShow(5) && hiresUpscale() == 4, "Use it for all pictures at 1x shows them");
    hiresSetUpscale(1);
    packSwitch("beetle_pack", false);
    originalPictures();
    expect(packUse("texture_pack", textures.c_str()) && hiresUpscale() == 1, "a pack no picture uses raises nothing");
    packsGone();
}

// A Beetle PSX pack that an older version was given while pictures stayed on Original: the first start that finds it
// switches them on, once.
void checkPackOnce(const std::string& scratch) {
    using namespace menu;
    const std::string packs = scratch + "/packs/", beetle = packs + "beetle", textures = packs + "textures";
    int raised = -1;
    auto start = [&] {
        raised = -1;
        return uiPackGiveOnce(&raised);
    };
    cardSide = 16384;
    saves = Saves::WRITTEN;

    // Nobody chose a pack, or one of the port's own kind alone: nothing changes, and one chosen later is still new.
    for (const std::string& other : {std::string("none"), std::string(), textures}) {
        packsLeft("", other, 4);
        expect(start() == 0 && raised == 0 && allShow(0) && setTo("beetle_pack_given") == "(not set)" &&
                   setTo("texture_pack") == (other.empty() ? "(not set)" : other),
               "a start without a Beetle PSX pack changes nothing");
    }
    packsLeft(packs + "gone", "none", 4);
    expect(start() == 0 && allShow(0) && setTo("beetle_pack_given") == "(not set)", "nor does one whose folder is not there today");

    // One chosen, every kind on Original.
    packsLeft(beetle, "none", 4);
    expect(allShow(0), "an older version left every picture on Original");
    expect(start() == 1 && raised == 0 && allShow(5) && setTo("beetle_pack_given") == "1", "the first start switches all of them on");
    expect(disk["beetle_pack_given"] == "1" && diskOnceGiven["texture_style_3d"] == "pack" &&
               diskOnceGiven["texture_style_icon"] == "pack" && diskOnceGiven["battle_portrait_set"] == PORTRAIT_TEXTURE_PACK,
           "settings.ini says that it is done only with all of it in there");
    textureSetAppearance(PC_TEX_HUD, 0);
    portraitPackSelect("original");
    expect(start() == 0 && raised == 0 && textureAppearance(PC_TEX_HUD) == 0 && !strcmp(portraitPackSelected(), "original"),
           "one set back to Original afterwards stays there");
    // Only those on Original: a filter or other art is a choice.
    packsLeft(beetle, "none", 4);
    textureSetAppearance(PC_TEX_3D, 1);
    textureSetAppearance(PC_TEX_TEXT, 6);
    textureSetAppearance(PC_TEX_SPRITE, 5);
    expect(start() == 1 && textureAppearance(PC_TEX_3D) == 1 && textureAppearance(PC_TEX_TEXT) == 6 &&
               textureAppearance(PC_TEX_SPRITE) == 5 && textureAppearance(PC_TEX_HUD) == 5 &&
               !strcmp(portraitBattlePackSelected(), PORTRAIT_TEXTURE_PACK),
           "a kind with a filter or other art keeps it, the others take the pack");
    packsLeft(beetle, "none", 4);
    textureSetAppearance(PC_TEX_3D, 9);
    expect(start() == 1 && textureAppearance(PC_TEX_3D) == 9 && textureAppearance(PC_TEX_HUD) == 5,
           "3D textures on Cel 8x keep it, the others take the pack");
    // What an XG_ variable sets is for this run, and says nothing of the player's choice.
    packsLeft(beetle, "none", 1);
    overridden = {"texture_style_hud", "portrait_set", "upscale"};
    expect(start() == 1 && raised == 0 && hiresUpscale() == 1 && textureAppearance(PC_TEX_HUD) == 0 &&
               !strcmp(portraitPackSelected(), "original") && textureAppearance(PC_TEX_ICON) == 5 &&
               !strcmp(portraitMenuPackSelected(), PORTRAIT_TEXTURE_PACK),
           "a kind or Resolution set by an XG_ variable is left alone");
    packsLeft(beetle, "none", 4);
    overridden = {"beetle_pack"};
    expect(start() == 0 && allShow(0) && setTo("beetle_pack_given") == "(not set)", "a folder set by one switches nothing on");
    packSwitch("beetle_pack", false);
    expect(setTo("beetle_pack") == "none" && setTo("beetle_pack_kept") == "(not set)", "and Off does not keep it");
    overridden.clear();

    // A settings file that cannot be written: every start would do it again, so nothing changes.
    for (const std::string& own : {beetle, std::string()}) {
        const std::string other = own.empty() ? beetle : "none";
        packsLeft(own, other, 1);
        saves = Saves::REFUSED;
        expect(start() == 0 && raised == 0 && allShow(0) && hiresUpscale() == 1 && setTo("texture_pack") == other &&
                   setTo("beetle_pack") == (own.empty() ? "(not set)" : own) && setTo("beetle_pack_given") == "(not set)",
               "a start that can save nothing changes nothing");
        saves = Saves::WRITTEN;
        expect(start() == 1 && raised == 4 && allShow(5) && disk["beetle_pack"] == beetle && diskOnceGiven["upscale"] == "4",
               "the next that can switches them on");
    }

    // Where older versions showed nothing of it: chosen as the texture pack, or a folder too high.
    packsLeft("", beetle, 4);
    expect(start() == 1 && allShow(5) && setTo("beetle_pack") == beetle && setTo("texture_pack") == "(not set)",
           "one chosen in the Texture pack row goes to its own");
    packsLeft("none", beetle, 4);
    settingsSet("beetle_pack_kept", (packs + "gone").c_str());
    expect(start() == 1 && allShow(5) && setTo("beetle_pack") == beetle && setTo("texture_pack") == "(not set)" &&
               setTo("beetle_pack_kept") == "(not set)",
           "also where its own row was once switched off");
    packsLeft("", beetle, 4);
    textureSetFilter(PC_TEX_SPRITE, TEXTURE_FILTER_LINEAR); // (as a settings file from before the choices had names)
    expect(textureAppearance(PC_TEX_SPRITE) == 1 && start() == 1 && textureAppearance(PC_TEX_SPRITE) == 1 &&
               textureAppearance(PC_TEX_HUD) == 5,
           "a kind with a filter alone keeps it as the folder goes there");
    packsLeft(packs + "unpacked", "none", 4);
    expect(start() == 1 && allShow(5) && setTo("beetle_pack") == packs + "unpacked/a-texture-replacements",
           "one chosen a folder too high is found");
    // One of our own too: the player chose the other for these pictures, so its pictures go first.
    texturePackBeetleSetFirst(0);
    settingsUnset("beetle_pack_order");
    packsLeft(beetle, textures, 4);
    expect(start() == 1 && allShow(5) && setTo("texture_pack") == textures && texturePackBeetleFirst() == 1,
           "beside a texture pack, the pictures switched on are the Beetle PSX pack's");
    packsLeft(beetle, textures, 4);
    texturePackBeetleSetFirst(0);
    expect(start() == 1 && allShow(5) && texturePackBeetleFirst() == 0 && setTo("beetle_pack_order") == "ours",
           "an order the player chose stays");

    // At 1x Resolution goes up with it.
    for (const auto& card : rooms) {
        cardSide = card.side;
        packsLeft(beetle, "none", 1);
        expect(start() == 1 && raised == card.wanted && hiresUpscale() == (card.wanted ? card.wanted : 1),
               ("a card with room for " + std::to_string(card.side) + " columns: Resolution " + std::to_string(raised)).c_str());
    }
    cardSide = 16384;
    packsLeft(beetle, "none", 1);
    for (int kind : packKinds) textureSetAppearance(kind, 5);
    for (auto select : {portraitPackSelect, portraitMenuPackSelect, portraitBattlePackSelect}) select(PORTRAIT_TEXTURE_PACK);
    expect(start() == 0 && raised == 4 && hiresUpscale() == 4, "a pack in use for all of them, at 1x: Resolution alone");
    hiresSetUpscale(1);
    expect(start() == 0 && raised == 0 && hiresUpscale() == 1, "1x chosen afterwards stays");
    for (int upscale : {(int)HIRES_UPSCALE_AUTO, (int)HIRES_UPSCALE_FIT, 2, 8}) {
        packsLeft(beetle, "none", upscale);
        expect(start() == 1 && raised == 0 && hiresUpscale() == upscale, "any other Resolution stays");
    }

    // Picked in the menu: that was the once.
    packsLeft("", "none", 4);
    packUse("beetle_pack", beetle.c_str());
    textureSetAppearance(PC_TEX_HUD, 0);
    hiresSetUpscale(1);
    expect(start() == 0 && raised == 0 && textureAppearance(PC_TEX_HUD) == 0 && hiresUpscale() == 1,
           "after a pack was picked in the menu, a start changes nothing");
    saves = Saves::NOWHERE;
    packsGone();
}

// The built-in presets leave the pictures a pack draws alone; Faithful gives them all back.
void checkPackPresets(const std::string& scratch) {
    using namespace menu;
    const std::string beetle = scratch + "/packs/beetle";
    opt::undo = {};
    packsLeft(beetle, "none", 4);
    textureSetAppearance(PC_TEX_HUD, 5);
    portraitMenuPackSelect(PORTRAIT_TEXTURE_PACK);
    textureSetAppearance(PC_TEX_SPRITE, 1);
    for (const char* preset : {"Enhanced (Normal Mode)", "Enhanced (Hard Mode)", "Performance"}) {
        if (!opt::applyPresetNamed(preset)) continue;
        expect(textureAppearance(PC_TEX_HUD) == 5 && !strcmp(portraitMenuPackSelected(), PORTRAIT_TEXTURE_PACK),
               (std::string(preset) + " leaves the pictures a pack draws").c_str());
        expect(opt::activePreset() && !strcmp(opt::activePreset(), preset),
               (std::string(preset) + " is the active one with them").c_str());
    }
    opt::applyPresetNamed("Enhanced (Normal Mode)");
    expect(textureAppearance(PC_TEX_SPRITE) == 0, "Enhanced sets the others back to Original");
    std::vector<std::string> list;
    const char* based = opt::changedList(list);
    expect(based && !strcmp(based, "Enhanced (Normal Mode)") &&
               std::find(list.begin(), list.end(), "texture_style_hud=pack") != list.end() &&
               std::find(list.begin(), list.end(), std::string("menu_portrait_set=") + PORTRAIT_TEXTURE_PACK) != list.end(),
           "a problem report still names the pictures the pack draws");
    for (const std::string& line : list) printf("  changed: %s\n", line.c_str());
    opt::applyPresetNamed("Faithful");
    expect(allShow(0) && opt::activePreset() && !strcmp(opt::activePreset(), "Faithful") && setTo("beetle_pack") == beetle,
           "Faithful goes back to the game's own pictures, the pack's folder stays");
    packUseForAll("beetle_pack");
    texturePackBeetleSetRoot("");
    opt::applyPresetNamed("Enhanced (Normal Mode)");
    expect(allShow(0), "without a pack Enhanced is the original artwork, as before");
    while (opt::undoLast() > 0) {
    }
    opt::undo = {};
    packsGone();
}
#endif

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
    const std::string scratch = currentFolder() + "ui-search-scratch-" + uniqueScratchSuffix();
    if (SDL_GetPathInfo(scratch.c_str(), nullptr) || !SDL_CreateDirectory(scratch.c_str()) ||
        SDL_setenv_unsafe("XG_STATE_DIR", scratch.c_str(), 1) != 0 ||
        SDL_setenv_unsafe("XG_STATE_KEY", (scratch + "/key").c_str(), 1) != 0) {
        expect(false, "give the save states a folder of their own");
        return 1;
    }
    // Run the team editor with synthetic entries before even the blank disc is inserted.
#ifdef XG_UI_SEARCH_SHADER_PROBE
    const bool movieOnly = argc == 2 && strcmp(argv[1], "--movie-shader") == 0;
    if (!movieOnly) checkMinigameStart();
    if (!movieOnly) checkPracticeStart();
    if (!movieOnly) checkMixedTeams(scratch);
    if (!movieOnly) checkArenaComboKeys();
    if (!movieOnly) checkBattleMusic();
#ifdef XG_UI_SEARCH_JUKEBOX
    if (!movieOnly) checkJukeboxPreview();
#endif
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
        checkHeroMenuResetQuestion();
        checkEngineQuestion();
        checkEngineNotAsked();
        checkEngineRow();
        checkEffectsPreset();
        checkEngineNotes();
        checkEnterRepeatsAfterBind();
        checkEnterReleaseDuringBind();
        checkBindingBoxes();
        checkRowBoxes();
        checkBindingReset();
        checkBindingLayoutFollows();
        checkBindingResetsWithController();
        checkAltEnterRelease();
        checkGameplayMouseAfterMenu();
        checkTouchAfterExtras();
        checkTouchScroll();
        checkTouchPolish();
        checkLargeTextLayout();
        checkHeroLevelSlider();
        checkSliderClose();
        checkHiddenSliderArrows();
        checkSliderSteps();
        checkDisplayLockStatus();
        checkControlScheme();
        checkTitleHeadings();
        checkArcWheel();
        checkScrollRange();
        checkF1StickFocus();
        checkPopupWheel();
        checkTouchAfterLifecycle();
        checkExtrasReopenKeys();
        checkHeldMenuArrow();
        checkHeldMenuKeyAfterBind();
        checkGuideKeepsGamepadCapture();
        checkStickChordTogglesMenu();
        checkPlayerInput();
        checkStickChordCompletesGamepadCapture();
        checkDefaultGamepadCaptureFromSecondPort();
        checkControllerProfileCombo();
        checkCategoryStepping();
        checkPackCategories();
        checkPackStatus(scratch);
        checkPackChoices(scratch);
        checkCategorySectionShortcut();
        checkCategoryHeader();
        checkStepsPassExtras();
        checkCategoryEscapeRestoresTile();
        checkCategoryHeaderBackRestoresTile();
        checkCategorySwitchResetsPane();
        checkSearchShortcuts();
        checkSearchFirstLetters();
#ifdef XG_UI_SEARCH_EXTRAS
        checkExtrasInput(scratch);
#endif
        checkSearchHeldStart();
        checkSearchHeldR1();
        checkSearchHeadingReset();
        withMenuWindow([](SDL_Window* window) { menu::searchTestWithIme(window, checkFieldComposition); });
        checkSearchReopen();
        checkSearchWishes();
        checkSearchWords();
        checkSearch();
        checkExtrasSearch();
        checkWrappedLabelsAndOldNames();
        checkAudioLanguageWords();
        checkSpeedCostsAndPerformanceMsaa();
        checkArrangement();
        checkCleanupEdges();
    }
    // Run after Search so the scripted settings and shader state cannot affect its probes.
    checkMovieShader();
    checkPresetLists();
    checkRecommendedUnloaded();
    if (!movieOnly) checkRecommendedHighlight(scratch);
    checkSubtitlesOff();
    if (!movieOnly) {
        checkMenuReopen();
        checkRequestExtras();
        checkInterfaceMessages();
        checkStatePromptAndDevices();
        checkStateDelete();
        checkOtherVersionsStates();
        checkStatesReopen();
        checkStateDescriptions();
        checkLongPlaces();
        checkShadersReopen();
        checkSlangPresetCancel();
        checkSavedFileMissing();
        checkShaderLook();
        checkPreviewPlace();
        checkPreviewKeys();
        checkPreviewValues();
        checkPreviewLists();
        checkPreviewSetting();
        checkPurpleValues();
        checkHelpRows();
        checkHelpEntries();
        checkNameOnce();
        checkHelpKeys();
        checkLegendAndHelpBox();
        checkMouseOffPrompt();
        checkHotkeysPage();
        checkHotkeysDescription();
        checkBoundMenuKeyHolds();
        checkScrollToBlockTarget();
        checkHelpSetup();
        checkSaveStatesHints();
        checkPreGameSetupPages();
        checkSetupQuestion();
        checkPresetTexts();
        checkPresetsPage();
        checkPresetUndo();
        checkPresetQuestions();
        checkSetupVoices();
        checkChangedList();
        checkDisplaySubmenus();
        checkTouchSubmenu();
        checkPreShaderLook();
        checkPackAt1x(scratch);
        checkPackOnce(scratch);
        checkPackPresets(scratch);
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
    checkRowBoxes();
    checkBindingReset();
    checkBindingLayoutFollows();
    checkBindingResetsWithController();
    checkAltEnterRelease();
    checkGameplayMouseAfterMenu();
    checkTouchAfterExtras();
    checkTouchScroll();
    checkTouchPolish();
    checkLargeTextLayout();
    checkHeroLevelSlider();
    checkSliderClose();
    checkHiddenSliderArrows();
    checkSliderSteps();
    checkDisplayLockStatus();
    checkControlScheme();
    checkTitleHeadings();
    checkArcWheel();
    checkScrollRange();
    checkF1StickFocus();
    checkPopupWheel();
    checkTouchAfterLifecycle();
    checkExtrasReopenKeys();
    checkHeldMenuArrow();
    checkHeldMenuKeyAfterBind();
    checkGuideKeepsGamepadCapture();
    checkStickChordTogglesMenu();
    checkPlayerInput();
    checkStickChordCompletesGamepadCapture();
    checkDefaultGamepadCaptureFromSecondPort();
    checkCategoryStepping();
    checkPackCategories();
    checkPackStatus(scratch);
    checkCategorySectionShortcut();
    checkStepsPassExtras();
    checkCategoryEscapeRestoresTile();
    checkCategoryHeaderBackRestoresTile();
    checkCategorySwitchResetsPane();
    checkSearchShortcuts();
    checkSearchFirstLetters();
#ifdef XG_UI_SEARCH_EXTRAS
    checkExtrasInput(scratch);
#endif
    checkSearchHeldStart();
    checkSearchHeldR1();
    checkSearchHeadingReset();
    checkSearchReopen();
    checkSearchWishes();
    checkSearchWords();
    checkSearch();
    checkExtrasSearch();
    checkWrappedLabelsAndOldNames();
    checkAudioLanguageWords();
    checkSpeedCostsAndPerformanceMsaa();
    checkArrangement();
    checkCleanupEdges();
    checkMenuReopen();
    checkRequestExtras();
    checkInterfaceMessages();
    checkStatePromptAndDevices();
    checkStateDelete();
    checkOtherVersionsStates();
    checkStatesReopen();
    checkStateDescriptions();
    checkLongPlaces();
    checkPreviewPlace();
    checkPreviewKeys();
    checkPreviewValues();
    checkPreviewLists();
    checkPreviewSetting();
    checkPurpleValues();
    checkHelpRows();
    checkHelpEntries();
    checkNameOnce();
    checkHelpKeys();
    checkBoundMenuKeyHolds();
    checkHelpSetup();
    checkSaveStatesHints();
    checkPreGameSetupPages();
    checkSetupQuestion();
    checkPresetTexts();
    checkPresetsPage();
    checkPresetUndo();
    checkPresetQuestions();
    checkSetupVoices();
    checkChangedList();
    checkDisplaySubmenus();
    checkTouchSubmenu();
    checkPreShaderLook();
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
