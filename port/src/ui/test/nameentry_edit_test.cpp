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

std::string spelling;
int choice;
int buzzes;

void check(bool ok, const char* message) {
    if (ok) return;
    std::fprintf(stderr, "ui_nameentry_edit_test: %s\n", message);
    std::exit(1);
}

struct Fixture {
    explicit Fixture(const char* initial) {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = ImVec2(640, 480);
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        io.Fonts->Build();
        spelling = initial;
        choice = GT_NAME_DISC;
        buzzes = 0;
        menu::nameEntryOpen(0);
        check(frame() && frame(), "editor closed during setup");
        check(ImGui::GetInputTextState(ImGui::GetActiveID()), "name text field did not get focus");
    }

    ~Fixture() { ImGui::DestroyContext(); }

    bool frame() {
        ImGui::NewFrame();
        const bool open = menu::nameEntryFrame();
        ImGui::EndFrame();
        return open;
    }

    void press(ImGuiKey key) {
        ImGui::GetIO().AddKeyEvent(key, true);
        check(frame(), "controller edit closed the editor");
        ImGui::GetIO().AddKeyEvent(key, false);
        check(frame(), "controller release closed the editor");
    }

    int cursor() {
        const ImGuiInputTextState* input = ImGui::GetInputTextState(ImGui::GetActiveID());
        check(input, "name text field lost focus");
        return input->GetCursorPos();
    }

    void save(const char* expected, const char* message) {
        ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadStart, true);
        check(!frame() && choice == GT_NAME_CUSTOM, "Start did not save the name");
        if (spelling != expected)
            std::fprintf(stderr, "expected \"%s\", got \"%s\"\n", expected, spelling.c_str());
        check(spelling == expected, message);
    }
};

} // namespace

extern "C" {
int gtNamesCount() { return 1; }
const char* gtNameCustom(int) { return spelling.c_str(); }
const char* gtNameSpelling(int, int) { return "Test"; }
void gtNameLabel(int, char* out, size_t size) { std::snprintf(out, size, "Test"); }
void gtNameSetCustom(int, const char* value) { spelling = value; }
void gtNameSetChoice(int, int value) { choice = value; }
int gameTextFontSpells(const char* value) {
    return (value[0] >= 'A' && value[0] <= 'Z' && value[1] == '\0') ||
           std::strcmp(value, "é") == 0 || std::strcmp(value, "ñ") == 0 || std::strcmp(value, "あ") == 0;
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
void play(Sound sound) {
    if (sound == BUZZ) ++buzzes;
}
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
    {
        Fixture f("Aé");
        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Shift, true);
        io.AddKeyEvent(ImGuiKey_LeftArrow, true);
        check(f.frame(), "Shift+Left closed the editor");
        io.AddKeyEvent(ImGuiKey_LeftArrow, false);
        io.AddKeyEvent(ImGuiMod_Shift, false);
        check(f.frame(), "key release closed the editor");
        const ImGuiInputTextState* input = ImGui::GetInputTextState(ImGui::GetActiveID());
        check(input, "name text field lost focus");
        const int start = input->GetSelectionStart();
        const int end = input->GetSelectionEnd();
        check((start == 1 && end == 3) || (start == 3 && end == 1),
              "keyboard selection did not span UTF-8 bytes 1 through 3 after key release");
        io.AddInputCharactersUTF8("B");
        check(f.frame(), "typing over the selection closed the editor");
        f.save("AB", "typing did not replace the selected character");
    }
    {
        Fixture f("A");
        ImGuiIO& io = ImGui::GetIO();
        io.AddInputCharactersUTF8("Ω");
        check(f.frame(), "typing an unsupported glyph closed the editor");
        check(f.cursor() == 1, "typing an unsupported glyph moved the cursor");
        check(buzzes == 1, "typing an unsupported glyph did not buzz exactly once");
        io.AddInputCharactersUTF8("B");
        check(f.frame(), "typing a supported glyph closed the editor");
        f.save("AB", "the rejected glyph changed the saved name");
        check(buzzes == 1, "typing a supported glyph or saving changed the buzz count");
    }
    {
        Fixture f("ABCDEFGHIJKLMNO");
        ImGui::GetIO().AddInputCharactersUTF8("éñ");
        const bool open = f.frame();
        check(open, "typing closed the editor");
        f.save("ABCDEFGHIJKLMNOé", "queued keyboard input exceeded the 16-character limit");
    }
    {
        Fixture f("ééééééééééééééé"); // 15 characters, 30 bytes.
        ImGui::GetIO().AddInputCharactersUTF8("ñA");
        check(f.frame(), "typing closed the editor");
        f.save("éééééééééééééééA", "a rejected keystroke consumed the remaining character slot");
    }
    {
        // Fewer than 16 characters, so the byte limit alone prevents insertion.
        const char full[] = "Aああああああああああ";
        static_assert(sizeof full - 1 == GT_NAME_CUSTOM_MAX);
        Fixture f(full);
        f.press(ImGuiKey_GamepadFaceDown);
        check(buzzes == 1, "full byte buffer did not reject controller insertion");
        f.save(full, "controller insertion changed the full UTF-8 name");
    }
    {
        Fixture f("Aéñ");
        check(f.cursor() == 5, "initial cursor was not at the end of the name");
        f.press(ImGuiKey_GamepadL1);
        check(f.cursor() == 3, "L1 did not move left across the whole character");
        f.press(ImGuiKey_GamepadR1);
        check(f.cursor() == 5, "R1 did not move right across the whole character");
        f.press(ImGuiKey_GamepadL1);
        f.press(ImGuiKey_GamepadFaceRight);
        check(f.cursor() == 1, "controller backspace did not move across the whole character");
        f.save("Añ", "controller backspace did not remove exactly one multibyte character");
    }
    std::puts("ui_nameentry_edit_test: keyboard selection, batch limit and controller UTF-8 editing passed");
}
