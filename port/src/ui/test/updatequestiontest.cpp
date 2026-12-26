#include <SDL3/SDL.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>

#include "imgui.h"
#include "imgui_internal.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/options.h"
#include "ui/sfx.h"
#include "ui/skin.h"
#include "ui/wrapped.h"

extern "C" {
#include "system/release.h"
#include "system/settings.h"
#include "update/update_check.h"
}

static int checks, failures;
#include "test/check.h"

static int backSounds;
static bool drawingRows; // the settings menu's rows, which the question has none of
static std::string rows; // those asked for, by key or name

// System's rows (updatesRows), while listing is set: the rows of no setting, all in Simple settings, the help of the
// last one, where its controls start, and the page a button opened.
static struct {
    bool listing;
    std::string names, help, opened;
    ImVec2 controls;
} page;
bool SDL_OpenURL(const char* url) {
    page.opened = url;
    return true;
}

// Supply the menu services that surround the dialog without the game or renderer.
const char* l10nText(const char* english) { return english; }
void wrappedText(const char*, ...) { EXPECT(false); }

namespace skin {
const ImVec4 textDimmed, textGood, textWarning;
void frameWindow(bool) {}
}

namespace sfx {
void play(Sound sound) {
    EXPECT(sound == BACK);
    ++backSounds;
}
}

namespace menu {
void nextModal() {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(display.x / 2, display.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(360, 0), ImVec2(360, display.y - 16));
}
void modalStyleEnd() {}
void textLines(const char* text) { ImGui::TextWrapped("%s", text); }
void hint(const char* format, ...) {
    EXPECT(page.listing);
    char text[256];
    va_list ap;
    va_start(ap, format);
    std::vsnprintf(text, sizeof text, format, ap);
    va_end(ap);
    page.help = text;
}
void closeMenu() { EXPECT(false); }

namespace opt {
static bool drawRow(const char* name) {
    EXPECT(drawingRows);
    rows += name;
    rows += "; ";
    return false;
}
void group(const char*, int) { EXPECT(false); }
bool indexing() { EXPECT(false); return false; }
bool row(const char* label, const char*, int flags) {
    if (!page.listing) return drawRow(label);
    EXPECT(flags & SIMPLE);
    page.names += std::string(label) + "\n";
    page.controls = ImGui::GetCursorScreenPos();
    return std::strcmp(label, "What changed") == 0;
}
bool specRow(const char* key, bool, bool) { return page.listing ? false : drawRow(key); }
bool settingRow(const char* key, const char*, bool) { return drawRow(key); }
int actionRow(std::initializer_list<Action> actions) {
    int clicked = -1, i = 0;
    for (const Action& a : actions) {
        if (i > 0) ImGui::SameLine();
        if (a.disabled) ImGui::BeginDisabled(true);
        if (ImGui::Button(a.label)) clicked = i;
        if (a.disabled) ImGui::EndDisabled();
        ++i;
    }
    return clicked;
}
}
}

static bool frame() {
    ImGui::NewFrame();
    bool closed = menu::drawUpdateQuestion();
    ImGui::EndFrame();
    return closed;
}

static void focusIs(const char* button) {
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* question = ImGui::FindWindowByName("##updates-question");
    EXPECT(question && g.NavWindow == question && g.NavId == question->GetID(button));
}

static ImGuiIO& openQuestion() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(640, 480);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    settingsSet("update_check", "ask");
    backSounds = 0;
    menu::updateQuestionOpened();
    EXPECT(!frame());
    EXPECT(!frame());
    focusIs("Once a day");
    return io;
}

static void move(ImGuiIO& io, ImGuiKey direction) {
    io.AddKeyEvent(direction, true);
    EXPECT(!frame());
    io.AddKeyEvent(direction, false);
    EXPECT(!frame());
}

static void finish(const char* preference, int expectedBackSounds) {
    const char* saved = settingsGet("update_check");
    EXPECT(saved && std::strcmp(saved, preference) == 0);
    EXPECT(backSounds == expectedBackSounds);
    ImGui::DestroyContext();
}

// A release has a row that opens the page of its own version, a development build none.
static void ownPage(const char* release, const char* version) {
    const char* file = "updatequestiontest-release.txt";
    SDL_RemovePath(file);
    if (release != nullptr) EXPECT(SDL_SaveFile(file, release, std::strlen(release)));
    SDL_setenv_unsafe("XG_RELEASE_FILE", file, 1);
    releaseForget();
    page = {};
    page.listing = true;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(640, 480);
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    auto draw = [] {
        page.names.clear();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(640, 480));
        ImGui::Begin("rows");
        menu::updatesRows();
        ImGui::End();
        ImGui::EndFrame();
    };
    draw();
    EXPECT(page.names == (version != nullptr ? "Last check\nWhat changed\n" : "Last check\n"));
    if (version != nullptr) {
        EXPECT(page.help == "The page of this version, " + std::string(version) + ", lists what is new.");
        io.AddMousePosEvent(page.controls.x + 4, page.controls.y + 4); // on the button
        for (bool down : {true, false}) {
            draw();
            EXPECT(page.opened.empty());
            io.AddMouseButtonEvent(0, down);
        }
        draw();
        EXPECT(page.opened == "https://github.com/EtherAura/xenogears-pc/releases/tag/v" + std::string(version));
    }
    ImGui::DestroyContext();
    SDL_RemovePath(file);
    page.listing = false;
}

int main() {
    SDL_setenv_unsafe("XG_SETTINGS", "none", 1);
    SDL_setenv_unsafe("XG_HEADLESS", "0", 1); // (this test stubs SDL_OpenURL, so openWebAddress reaches it)
    ownPage("version=2026.12.2400\nrelease=2026.12.24.0\nkind=tarball\n", "2026.12.24.0");
    ownPage(nullptr, nullptr);

    ImGuiIO& pad = openQuestion();
    move(pad, ImGuiKey_GamepadDpadRight);
    focusIs("Never");
    move(pad, ImGuiKey_GamepadDpadRight);
    focusIs("Cancel");
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    EXPECT(g.NavCursorVisible);
    ImGuiWindow* question = ImGui::FindWindowByName("##updates-question");
    if (question == nullptr) return 1;
    const ImVec2 cancel = ImGui::WindowRectRelToAbs(question, question->NavRectRel[ImGuiNavLayer_Main]).GetCenter();
    pad.AddKeyEvent(ImGuiKey_GamepadFaceDown, true);
    EXPECT(frame());
    finish("ask", 1);

    // SDL delivers touch taps as left-button events with the touchscreen source.
    for (ImGuiMouseSource source : {ImGuiMouseSource_Mouse, ImGuiMouseSource_TouchScreen}) {
        ImGuiIO& pointer = openQuestion();
        pointer.AddMouseSourceEvent(source);
        pointer.AddMousePosEvent(cancel.x, cancel.y);
        EXPECT(!frame());
        pointer.AddMouseButtonEvent(0, true);
        EXPECT(!frame());
        pointer.AddMouseButtonEvent(0, false);
        EXPECT(frame());
        finish("ask", 1);
    }

    for (ImGuiKey back : {ImGuiKey_Escape, ImGuiKey_GamepadFaceRight}) {
        ImGuiIO& io = openQuestion();
        io.AddKeyEvent(back, true);
        EXPECT(frame());
        finish("ask", 1);
    }

    ImGuiIO& daily = openQuestion();
    move(daily, ImGuiKey_GamepadDpadRight);
    move(daily, ImGuiKey_GamepadDpadLeft);
    focusIs("Once a day");
    daily.AddKeyEvent(ImGuiKey_GamepadFaceDown, true);
    EXPECT(frame());
    finish("on", 0);

    ImGuiIO& never = openQuestion();
    move(never, ImGuiKey_GamepadDpadRight);
    focusIs("Never");
    never.AddKeyEvent(ImGuiKey_GamepadFaceDown, true);
    EXPECT(frame());
    finish("off", 0);

    // System > Engine and updates, under the engine's row: a newer version, the setting, the last check. No group of
    // their own: they belong to the category the engine's row opened.
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_UPDATE_SHOW", "2099.12.31.0", true);
    updateReset();
    drawingRows = true;
    menu::updatesRows();
    EXPECT(rows == "update_skip; update_check; Last check; ");

    std::printf("update question: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
