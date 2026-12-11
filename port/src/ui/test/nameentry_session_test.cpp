#include "imgui_internal.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/sfx.h"
#include "ui/skin.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {
#include "system/gametext.h"
}

namespace {

constexpr char discSpelling[] = "DISC";
std::string spelling = "A";
int choice = GT_NAME_DISC;
int spellingWrites = 0;
int choiceWrites = 0;

void check(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "ui_nameentry_session_test: %s\n", message);
    std::exit(1);
}

struct Fixture {
    Fixture() {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = ImVec2(640, 480);
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        io.Fonts->Build();
    }

    ~Fixture() { ImGui::DestroyContext(); }

    bool frame() {
        ImGui::NewFrame();
        const bool open = menu::nameEntryFrame();
        ImGui::EndFrame();
        return open;
    }

    void open() {
        menu::nameEntryOpen(0);
        check(frame() && frame(), "editor closed during setup");
    }

    void press(ImGuiKey key, bool expectedOpen, const char* message) {
        ImGui::GetIO().AddKeyEvent(key, true);
        check(frame() == expectedOpen, message);
        ImGui::GetIO().AddKeyEvent(key, false);
        check(frame() == expectedOpen, "key release changed whether the editor was open");
        if (!expectedOpen) {
            // Allow ImGui to retire the omitted field and its deactivation data
            // during the frames that would draw the parent menu.
            check(!frame() && !frame(), "editor reopened without an open request");
        }
    }

    void type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        check(frame(), "typing closed the editor");
    }

    void expectText(const char* expected, const char* message) {
        ImGuiInputTextState* input = ImGui::GetInputTextState(ImGui::GetActiveID());
        check(input, "name text field did not get focus");
        if (std::strcmp(input->GetText(), expected) != 0)
            std::fprintf(stderr, "expected \"%s\", got \"%s\"\n", expected, input->GetText());
        check(std::strcmp(input->GetText(), expected) == 0, message);
    }
};

} // namespace

extern "C" {
int gtNamesCount() { return 1; }
const char* gtNameCustom(int) { return spelling.c_str(); }
const char* gtNameSpelling(int, int variant) {
    check(variant == GT_NAME_DISC, "editor requested the wrong fallback spelling");
    return discSpelling;
}
void gtNameLabel(int, char* out, size_t size) { std::snprintf(out, size, "%s", discSpelling); }
void gtNameSetCustom(int name, const char* value) {
    check(name == 0, "custom spelling write targeted the wrong name");
    ++spellingWrites;
    spelling = value;
}
void gtNameSetChoice(int name, int value) {
    check(name == 0, "spelling choice write targeted the wrong name");
    ++choiceWrites;
    choice = value;
}
int gameTextFontSpells(const char* value) {
    return value[0] >= 'A' && value[0] <= 'Z' && value[1] == '\0';
}
const char* l10nText(const char* value) {
    const char* contextEnd = std::strchr(value, '\004');
    return contextEnd ? contextEnd + 1 : value;
}
}

namespace menu {
void showNameEntry() {}
bool menuUsesPad() { return true; }
const char* menuButtonLegend(const char* button) { return button; }
}

namespace sfx {
void play(Sound) {}
}

namespace skin {
ImFont* dialogueFont() { return nullptr; }
void setUnit(float) {}
float unit() { return 1.0f; }
void box(ImDrawList*, ImVec2, ImVec2) {}
void sprite(ImDrawList*, int, ImVec2, ImU32, float) {}
ImVec2 spriteSize(int) { return ImVec2(0, 0); }
void pointer(ImDrawList*, ImVec2) {}
}

int main() {
    Fixture f;
    f.open();
    f.type("B");
    f.expectText("AB", "typing did not change the draft");
    f.press(ImGuiKey_Escape, false, "Escape did not close the editor");
    check(spelling == "A" && choice == GT_NAME_DISC, "Escape changed the saved spelling or choice");
    check(spellingWrites == 0 && choiceWrites == 0, "Escape wrote to name storage");

    f.open();
    f.expectText("A", "reopening did not use the saved custom spelling");
    f.press(ImGuiKey_GamepadFaceRight, true, "controller backspace closed a nonempty editor");
    f.expectText("", "controller backspace did not empty the name");
    f.press(ImGuiKey_GamepadStart, true, "Start closed the editor with an empty name");
    f.expectText("", "empty confirmation changed the draft");
    check(spellingWrites == 0 && choiceWrites == 0, "empty confirmation wrote to name storage");
    f.press(ImGuiKey_GamepadFaceRight, false, "controller cancel did not close the empty editor");
    check(spellingWrites == 0 && choiceWrites == 0, "empty cancel wrote to name storage");

    f.open();
    f.expectText("A", "reopening after empty cancel did not restore the saved spelling");
    f.press(ImGuiKey_End, true, "moving to the end of the draft closed the editor");
    f.type("NEW");
    f.expectText("ANEW", "typing did not prepare a nonempty draft");
    f.press(ImGuiKey_GamepadStart, false, "Start did not close the editor after confirming a name");
    check(spellingWrites == 1 && spelling == "ANEW", "Start did not commit the draft exactly once");
    check(choiceWrites == 1 && choice == GT_NAME_CUSTOM, "Start did not select the custom spelling exactly once");

    f.open();
    f.expectText("ANEW", "reopening did not show the committed spelling");
    f.press(ImGuiKey_Escape, false, "Escape did not close the reopened editor");
    spelling.clear();
    choice = GT_NAME_DISC;
    f.open();
    f.expectText(discSpelling, "reopening without a custom spelling did not show the disc spelling");
    f.press(ImGuiKey_Escape, false, "Escape did not close the disc-seeded editor");

    std::puts("ui_nameentry_session_test: cancel, confirm and spelling on reopen passed");
}
