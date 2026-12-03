#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "imgui.h"
#include "imgui_internal.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/options.h"
#include "ui/sfx.h"
#include "ui/skin.h"
#include "ui/wrapped.h"

extern "C" {
#include "system/settings.h"
#include "update/update_check.h"
}

static int checks, failures;
#include "test/check.h"

static int backSounds;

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
void hint(const char*, ...) { EXPECT(false); }
void closeMenu() { EXPECT(false); }

namespace opt {
void group(const char*, int) { EXPECT(false); }
bool indexing() { EXPECT(false); return false; }
bool row(const char*, const char*, int) { EXPECT(false); return false; }
bool specRow(const char*, bool, bool) { EXPECT(false); return false; }
bool settingRow(const char*, const char*, bool) { EXPECT(false); return false; }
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

int main() {
    SDL_setenv_unsafe("XG_SETTINGS", "none", 1);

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

    std::printf("update question: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
